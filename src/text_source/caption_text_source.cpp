// This is basically a copy of stock plugins/obs-text/gdiplus/obs-text.cpp but with but rendering on a separate thread
// as that is pretty slow and CPU bound and frequent updates can cause render lag apparently.
// Source settings and properties derived from OBS Studio (GPL v2 or later).

#include "caption_text_source.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <objidl.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <memory>

namespace Gdiplus {
    using std::min;
    using std::max;
}

#include <gdiplus.h>

#include <obs.h>
#include <util/threading.h>

#include "gdi_text_renderer.h"
#include "text_render_core.h"
#include "log.h"

#define S_FONT "font"
#define S_TEXT "text"
#define S_COLOR "color"
#define S_GRADIENT "gradient"
#define S_GRADIENT_COLOR "gradient_color"
#define S_GRADIENT_DIR "gradient_dir"
#define S_GRADIENT_OPACITY "gradient_opacity"
#define S_ALIGN "align"
#define S_VALIGN "valign"
#define S_OPACITY "opacity"
#define S_BKCOLOR "bk_color"
#define S_BKOPACITY "bk_opacity"
#define S_VERTICAL "vertical"
#define S_OUTLINE "outline"
#define S_OUTLINE_SIZE "outline_size"
#define S_OUTLINE_COLOR "outline_color"
#define S_OUTLINE_OPACITY "outline_opacity"
#define S_CHATLOG_MODE "chatlog"
#define S_CHATLOG_LINES "chatlog_lines"
#define S_EXTENTS "extents"
#define S_EXTENTS_WRAP "extents_wrap"
#define S_EXTENTS_CX "extents_cx"
#define S_EXTENTS_CY "extents_cy"
#define S_TRANSFORM "transform"
#define S_ANTIALIASING "antialiasing"

#define S_ALIGN_LEFT "left"
#define S_ALIGN_CENTER "center"
#define S_ALIGN_RIGHT "right"
#define S_VALIGN_TOP "top"
#define S_VALIGN_CENTER S_ALIGN_CENTER
#define S_VALIGN_BOTTOM "bottom"

#define SOURCE_DISPLAY_NAME "Caption Text (GDI+)"

class ObsTextGpu : public TextGpu {
public:
    void enter() override { obs_enter_graphics(); }

    void leave() override { obs_leave_graphics(); }

    void *create(uint32_t cx, uint32_t cy) override {
        return gs_texture_create(cx, cy, GS_BGRA, 1, nullptr, GS_DYNAMIC);
    }

    void destroy(void *texture) override {
        gs_texture_destroy((gs_texture_t *) texture);
    }

    bool map(void *texture, uint8_t **data, uint32_t *linesize) override {
        return gs_texture_map((gs_texture_t *) texture, data, linesize);
    }

    void unmap(void *texture) override {
        gs_texture_unmap((gs_texture_t *) texture);
    }
};

struct CaptionTextSource {
    std::shared_ptr<TextRenderService> service;
    std::shared_ptr<TextRenderSource> render;
};

// never destroyed: a static destructor would join the worker at process exit
static std::shared_ptr<TextRenderService> &text_service = *new std::shared_ptr<TextRenderService>();
static ULONG_PTR gdip_token = 0;
static std::atomic<bool> loss_callbacks_registered{false};

static void device_loss_release(void *data) {
    reinterpret_cast<TextRenderService *>(data)->device_lost();
}

static void device_loss_rebuild(void *device, void *data) {
    (void) device;
    reinterpret_cast<TextRenderService *>(data)->device_rebuilt();
}

static void register_loss_callbacks(TextRenderService *service) {
    if (loss_callbacks_registered.load(std::memory_order_relaxed) || loss_callbacks_registered.exchange(true))
        return;

    gs_device_loss callbacks = {};
    callbacks.device_loss_release = device_loss_release;
    callbacks.device_loss_rebuild = device_loss_rebuild;
    callbacks.data = service;

    obs_enter_graphics();
    gs_register_loss_callbacks(&callbacks);
    obs_leave_graphics();
}

// translations come from the stock Text (GDI+) module when it is loaded
static const char *label(const char *key, const char *fallback) {
    obs_module_t *module = obs_get_module("obs-text");
    const char *translated = nullptr;
    if (module && obs_module_get_locale_string(module, key, &translated) && translated)
        return translated;

    return fallback;
}

static uint32_t get_uint32(obs_data_t *settings, const char *name) {
    return (uint32_t) obs_data_get_int(settings, name);
}

static void read_params(obs_data_t *s, TextRenderParams &params) {
    params.text = obs_data_get_string(s, S_TEXT);

    const char *locale = obs_get_locale();
    params.locale = locale ? locale : "";

    obs_data_t *font_obj = obs_data_get_obj(s, S_FONT);
    const int64_t font_flags = obs_data_get_int(font_obj, "flags");
    params.face = obs_data_get_string(font_obj, "face");
    params.face_size = (int) obs_data_get_int(font_obj, "size");
    params.bold = (font_flags & OBS_FONT_BOLD) != 0;
    params.italic = (font_flags & OBS_FONT_ITALIC) != 0;
    params.underline = (font_flags & OBS_FONT_UNDERLINE) != 0;
    params.strikeout = (font_flags & OBS_FONT_STRIKEOUT) != 0;
    obs_data_release(font_obj);

    params.color = get_uint32(s, S_COLOR);
    params.opacity = get_uint32(s, S_OPACITY);
    params.gradient = obs_data_get_bool(s, S_GRADIENT);
    params.gradient_color = get_uint32(s, S_GRADIENT_COLOR);
    params.gradient_opacity = get_uint32(s, S_GRADIENT_OPACITY);
    params.gradient_dir = (float) obs_data_get_double(s, S_GRADIENT_DIR);

    params.bk_color = get_uint32(s, S_BKCOLOR);
    params.bk_opacity = get_uint32(s, S_BKOPACITY);

    const char *align = obs_data_get_string(s, S_ALIGN);
    if (strcmp(align, S_ALIGN_CENTER) == 0)
        params.align = TEXT_ALIGN_CENTER;
    else if (strcmp(align, S_ALIGN_RIGHT) == 0)
        params.align = TEXT_ALIGN_RIGHT;
    else
        params.align = TEXT_ALIGN_LEFT;

    const char *valign = obs_data_get_string(s, S_VALIGN);
    if (strcmp(valign, S_VALIGN_CENTER) == 0)
        params.valign = TEXT_VALIGN_CENTER;
    else if (strcmp(valign, S_VALIGN_BOTTOM) == 0)
        params.valign = TEXT_VALIGN_BOTTOM;
    else
        params.valign = TEXT_VALIGN_TOP;

    params.vertical = obs_data_get_bool(s, S_VERTICAL);
    params.antialiasing = obs_data_get_bool(s, S_ANTIALIASING);

    params.outline = obs_data_get_bool(s, S_OUTLINE);
    params.outline_size = get_uint32(s, S_OUTLINE_SIZE);
    params.outline_color = get_uint32(s, S_OUTLINE_COLOR);
    params.outline_opacity = get_uint32(s, S_OUTLINE_OPACITY);

    params.extents = obs_data_get_bool(s, S_EXTENTS);
    params.extents_wrap = obs_data_get_bool(s, S_EXTENTS_WRAP);
    params.extents_cx = get_uint32(s, S_EXTENTS_CX);
    params.extents_cy = get_uint32(s, S_EXTENTS_CY);

    params.transform = (int) obs_data_get_int(s, S_TRANSFORM);
    params.chatlog = obs_data_get_bool(s, S_CHATLOG_MODE);
    params.chatlog_lines = (int) obs_data_get_int(s, S_CHATLOG_LINES);
}

static void set_visible(obs_properties_t *props, const char *name, bool visible) {
    obs_property_set_visible(obs_properties_get(props, name), visible);
}

static bool outline_changed(obs_properties_t *props, obs_property_t *, obs_data_t *s) {
    const bool outline = obs_data_get_bool(s, S_OUTLINE);
    set_visible(props, S_OUTLINE_SIZE, outline);
    set_visible(props, S_OUTLINE_COLOR, outline);
    set_visible(props, S_OUTLINE_OPACITY, outline);
    return true;
}

static bool chatlog_mode_changed(obs_properties_t *props, obs_property_t *, obs_data_t *s) {
    set_visible(props, S_CHATLOG_LINES, obs_data_get_bool(s, S_CHATLOG_MODE));
    return true;
}

static bool gradient_changed(obs_properties_t *props, obs_property_t *, obs_data_t *s) {
    const bool gradient = obs_data_get_bool(s, S_GRADIENT);
    set_visible(props, S_GRADIENT_COLOR, gradient);
    set_visible(props, S_GRADIENT_OPACITY, gradient);
    set_visible(props, S_GRADIENT_DIR, gradient);
    return true;
}

static bool extents_modified(obs_properties_t *props, obs_property_t *, obs_data_t *s) {
    const bool extents = obs_data_get_bool(s, S_EXTENTS);
    set_visible(props, S_EXTENTS_WRAP, extents);
    set_visible(props, S_EXTENTS_CX, extents);
    set_visible(props, S_EXTENTS_CY, extents);
    return true;
}

static obs_properties_t *get_properties(void *) {
    obs_properties_t *props = obs_properties_create();
    obs_property_t *p;

    obs_properties_add_font(props, S_FONT, label("Font", "Font"));
    obs_properties_add_text(props, S_TEXT, label("Text", "Text"), OBS_TEXT_MULTILINE);
    obs_properties_add_bool(props, S_ANTIALIASING, label("Antialiasing", "Enable Antialiasing"));

    p = obs_properties_add_list(props, S_TRANSFORM, label("Transform", "Text Transform"), OBS_COMBO_TYPE_LIST,
                                OBS_COMBO_FORMAT_INT);
    obs_property_list_add_int(p, label("Transform.None", "None"), TEXT_TRANSFORM_NONE);
    obs_property_list_add_int(p, label("Transform.Uppercase", "Uppercase"), TEXT_TRANSFORM_UPPERCASE);
    obs_property_list_add_int(p, label("Transform.Lowercase", "Lowercase"), TEXT_TRANSFORM_LOWERCASE);
    obs_property_list_add_int(p, label("Transform.Startcase", "Start Case"), TEXT_TRANSFORM_STARTCASE);

    obs_properties_add_bool(props, S_VERTICAL, label("Vertical", "Vertical"));

    obs_properties_add_color(props, S_COLOR, label("Color", "Color"));
    p = obs_properties_add_int_slider(props, S_OPACITY, label("Opacity", "Opacity"), 0, 100, 1);
    obs_property_int_set_suffix(p, "%");

    p = obs_properties_add_bool(props, S_GRADIENT, label("Gradient", "Gradient"));
    obs_property_set_modified_callback(p, gradient_changed);

    obs_properties_add_color(props, S_GRADIENT_COLOR, label("Gradient.Color", "Gradient Color"));
    p = obs_properties_add_int_slider(props, S_GRADIENT_OPACITY, label("Gradient.Opacity", "Gradient Opacity"), 0,
                                      100, 1);
    obs_property_int_set_suffix(p, "%");
    obs_properties_add_float_slider(props, S_GRADIENT_DIR, label("Gradient.Direction", "Gradient Direction"), 0, 360,
                                    0.1);

    obs_properties_add_color(props, S_BKCOLOR, label("BkColor", "Background Color"));
    p = obs_properties_add_int_slider(props, S_BKOPACITY, label("BkOpacity", "Background Opacity"), 0, 100, 1);
    obs_property_int_set_suffix(p, "%");

    p = obs_properties_add_list(props, S_ALIGN, label("Alignment", "Alignment"), OBS_COMBO_TYPE_LIST,
                                OBS_COMBO_FORMAT_STRING);
    obs_property_list_add_string(p, label("Alignment.Left", "Left"), S_ALIGN_LEFT);
    obs_property_list_add_string(p, label("Alignment.Center", "Center"), S_ALIGN_CENTER);
    obs_property_list_add_string(p, label("Alignment.Right", "Right"), S_ALIGN_RIGHT);

    p = obs_properties_add_list(props, S_VALIGN, label("VerticalAlignment", "Vertical Alignment"),
                                OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_STRING);
    obs_property_list_add_string(p, label("VerticalAlignment.Top", "Top"), S_VALIGN_TOP);
    obs_property_list_add_string(p, label("Alignment.Center", "Center"), S_VALIGN_CENTER);
    obs_property_list_add_string(p, label("VerticalAlignment.Bottom", "Bottom"), S_VALIGN_BOTTOM);

    p = obs_properties_add_bool(props, S_OUTLINE, label("Outline", "Outline"));
    obs_property_set_modified_callback(p, outline_changed);

    obs_properties_add_int(props, S_OUTLINE_SIZE, label("Outline.Size", "Outline Size"), 1, 20, 1);
    obs_properties_add_color(props, S_OUTLINE_COLOR, label("Outline.Color", "Outline Color"));
    p = obs_properties_add_int_slider(props, S_OUTLINE_OPACITY, label("Outline.Opacity", "Outline Opacity"), 0, 100,
                                      1);
    obs_property_int_set_suffix(p, "%");

    p = obs_properties_add_bool(props, S_CHATLOG_MODE, label("ChatlogMode", "Chatlog Mode"));
    obs_property_set_modified_callback(p, chatlog_mode_changed);

    obs_properties_add_int(props, S_CHATLOG_LINES, label("ChatlogMode.Lines", "Chatlog Line Limit"), 1, 1000, 1);

    p = obs_properties_add_bool(props, S_EXTENTS, label("UseCustomExtents", "Use Custom Text Extents"));
    obs_property_set_modified_callback(p, extents_modified);

    obs_properties_add_int(props, S_EXTENTS_CX, label("Width", "Width"), 32, 8000, 1);
    obs_properties_add_int(props, S_EXTENTS_CY, label("Height", "Height"), 32, 8000, 1);
    obs_properties_add_bool(props, S_EXTENTS_WRAP, label("UseCustomExtents.Wrap", "Wrap"));

    return props;
}

static void get_defaults(obs_data_t *settings) {
    obs_data_t *font_obj = obs_data_create();
    obs_data_set_default_string(font_obj, "face", "Arial");
    obs_data_set_default_int(font_obj, "size", 256);

    obs_data_set_default_obj(settings, S_FONT, font_obj);
    obs_data_set_default_string(settings, S_ALIGN, S_ALIGN_LEFT);
    obs_data_set_default_string(settings, S_VALIGN, S_VALIGN_TOP);
    obs_data_set_default_int(settings, S_COLOR, 0xFFFFFF);
    obs_data_set_default_int(settings, S_OPACITY, 100);
    obs_data_set_default_int(settings, S_GRADIENT_COLOR, 0xFFFFFF);
    obs_data_set_default_int(settings, S_GRADIENT_OPACITY, 100);
    obs_data_set_default_double(settings, S_GRADIENT_DIR, 90.0);
    obs_data_set_default_int(settings, S_BKCOLOR, 0x000000);
    obs_data_set_default_int(settings, S_BKOPACITY, 0);
    obs_data_set_default_int(settings, S_OUTLINE_SIZE, 2);
    obs_data_set_default_int(settings, S_OUTLINE_COLOR, 0xFFFFFF);
    obs_data_set_default_int(settings, S_OUTLINE_OPACITY, 100);
    obs_data_set_default_int(settings, S_CHATLOG_LINES, 6);
    obs_data_set_default_bool(settings, S_EXTENTS_WRAP, true);
    obs_data_set_default_int(settings, S_EXTENTS_CX, 100);
    obs_data_set_default_int(settings, S_EXTENTS_CY, 100);
    obs_data_set_default_int(settings, S_TRANSFORM, TEXT_TRANSFORM_NONE);
    obs_data_set_default_bool(settings, S_ANTIALIASING, true);

    obs_data_release(font_obj);
}

static const char *source_get_name(void *) {
    return SOURCE_DISPLAY_NAME;
}

// libobs is C: no exception may leave a callback
static void *source_create(obs_data_t *, obs_source_t *source) {
    try {
        std::shared_ptr<TextRenderService> service = text_service;
        if (!service)
            return nullptr;

        std::unique_ptr<CaptionTextSource> text_source(new CaptionTextSource());
        text_source->service = service;
        text_source->render = service->add_source();

        // video sources get no update call after create, this queues one for the next tick
        obs_source_update(source, nullptr);
        return text_source.release();
    } catch (...) {
        return nullptr;
    }
}

static void source_destroy(void *data) {
    CaptionTextSource *text_source = reinterpret_cast<CaptionTextSource *>(data);
    text_source->service->remove_source(text_source->render);
    delete text_source;
}

static void source_update(void *data, obs_data_t *settings) {
    CaptionTextSource *text_source = reinterpret_cast<CaptionTextSource *>(data);

    try {
        TextRenderParams params;
        read_params(settings, params);
        text_source->service->submit(text_source->render, params);
    } catch (...) {
    }
}

static void source_video_tick(void *data, float) {
    CaptionTextSource *text_source = reinterpret_cast<CaptionTextSource *>(data);
    register_loss_callbacks(text_source->service.get());
    text_source->service->tick(*text_source->render);
}

static void source_video_render(void *data, gs_effect_t *) {
    CaptionTextSource *text_source = reinterpret_cast<CaptionTextSource *>(data);
    const TextFront front = text_source->service->front(*text_source->render);
    if (!front.texture)
        return;

    gs_texture_t *tex = (gs_texture_t *) front.texture;
    gs_effect_t *effect = obs_get_base_effect(OBS_EFFECT_DEFAULT);
    gs_technique_t *tech = gs_effect_get_technique(effect, "Draw");

    const bool previous = gs_framebuffer_srgb_enabled();
    gs_enable_framebuffer_srgb(true);

    gs_technique_begin(tech);
    gs_technique_begin_pass(tech, 0);

    gs_effect_set_texture_srgb(gs_effect_get_param_by_name(effect, "image"), tex);
    gs_draw_sprite_subregion(tex, 0, 0, 0, front.cx, front.cy);

    gs_technique_end_pass(tech);
    gs_technique_end(tech);

    gs_enable_framebuffer_srgb(previous);
}

static uint32_t source_get_width(void *data) {
    return reinterpret_cast<CaptionTextSource *>(data)->render->width();
}

static uint32_t source_get_height(void *data) {
    return reinterpret_cast<CaptionTextSource *>(data)->render->height();
}

void caption_text_source_load() {
    if (text_service)
        return;

    const Gdiplus::GdiplusStartupInput gdip_input;
    if (Gdiplus::GdiplusStartup(&gdip_token, &gdip_input, nullptr) != Gdiplus::Ok) {
        error_log("GdiplusStartup failed, " SOURCE_DISPLAY_NAME " source not available");
        return;
    }

    text_service = std::make_shared<TextRenderService>(std::make_shared<ObsTextGpu>(), []() {
        os_set_thread_name("caption text source");
        return create_gdi_text_renderer();
    });

    obs_source_info info = {};
    info.id = CAPTION_TEXT_SOURCE_ID;
    info.type = OBS_SOURCE_TYPE_INPUT;
    info.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB;
    info.icon_type = OBS_ICON_TYPE_TEXT;
    info.get_name = source_get_name;
    info.create = source_create;
    info.destroy = source_destroy;
    info.get_width = source_get_width;
    info.get_height = source_get_height;
    info.get_defaults = get_defaults;
    info.get_properties = get_properties;
    info.update = source_update;
    info.video_tick = source_video_tick;
    info.video_render = source_video_render;
    obs_register_source(&info);
}

void caption_text_source_unload() {
    if (!text_service)
        return;

    text_service->stop();

    if (loss_callbacks_registered.exchange(false)) {
        obs_enter_graphics();
        gs_unregister_loss_callbacks(text_service.get());
        obs_leave_graphics();
    }

    text_service.reset();
    Gdiplus::GdiplusShutdown(gdip_token);
}
