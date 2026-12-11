// Derived from OBS Studio plugins/obs-text/gdiplus/obs-text.cpp (GPL v2 or later).

#include "gdi_text_renderer.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <objidl.h>

#include <algorithm>
#include <cmath>
#include <cwctype>
#include <locale>
#include <map>
#include <string>

namespace Gdiplus {
    using std::min;
    using std::max;
}

#include <gdiplus.h>

#include "log.h"

using namespace Gdiplus;

#define warn_stat(call) \
    do { \
        if (stat != Ok) \
            warn_log("caption text source: %s failed (%d)", call, (int) stat); \
    } while (false)

static const float SIZE_EPSILON = 1e-4f;

static const LONG MIN_SIZE_CX = 2;
static const LONG MIN_SIZE_CY = 2;
static const LONG MAX_SIZE_CX = 16384;
static const LONG MAX_SIZE_CY = 16384;
static const int64_t MAX_AREA = 4096LL * 4096LL;

static inline DWORD get_alpha_val(uint32_t opacity) {
    return ((opacity * 255 / 100) & 0xFF) << 24;
}

static inline DWORD calc_color(uint32_t color, uint32_t opacity) {
    return (color & 0xFFFFFF) | get_alpha_val(opacity);
}

static inline uint32_t rgb_to_bgr(uint32_t rgb) {
    return ((rgb & 0xFF) << 16) | (rgb & 0xFF00) | ((rgb & 0xFF0000) >> 16);
}

static inline LONG clamp_size(LONG val, LONG min_val, LONG max_val) {
    if (val < min_val)
        return min_val;
    if (val > max_val)
        return max_val;
    return val;
}

static std::wstring to_wide(const char *utf8, size_t len) {
    std::wstring text;
    if (!len)
        return text;

    const int wide_len = MultiByteToWideChar(CP_UTF8, 0, utf8, (int) len, nullptr, 0);
    if (wide_len <= 0)
        return text;

    text.resize((size_t) wide_len);
    MultiByteToWideChar(CP_UTF8, 0, utf8, (int) len, &text[0], wide_len);
    return text;
}

static const char *chatlog_start(const std::string &text, bool chatlog, int chatlog_lines) {
    const char *str = text.c_str();
    if (!chatlog || !chatlog_lines)
        return str;

    int lines = chatlog_lines;
    size_t len = text.size();
    if (!len)
        return str;

    const char *temp = str + len;
    while (temp != str) {
        temp--;

        if (temp[0] == '\n' && temp[1] != 0) {
            if (!--lines)
                break;
        }
    }

    return *temp == '\n' ? temp + 1 : temp;
}

struct GdiFont {
    std::wstring face;
    int face_size = 0;
    bool bold = false;
    bool italic = false;
    bool underline = false;
    bool strikeout = false;
    bool created = false;

    HFONT hfont = nullptr;
    std::unique_ptr<Font> font;

    ~GdiFont() {
        font.reset();
        if (hfont)
            DeleteObject(hfont);
    }

    void update(HDC hdc, const std::wstring &new_face, const TextRenderParams &params) {
        if (created && new_face == face && params.face_size == face_size && params.bold == bold &&
            params.italic == italic && params.underline == underline && params.strikeout == strikeout)
            return;

        face = new_face;
        face_size = params.face_size;
        bold = params.bold;
        italic = params.italic;
        underline = params.underline;
        strikeout = params.strikeout;
        created = true;

        font.reset();
        if (hfont) {
            DeleteObject(hfont);
            hfont = nullptr;
        }

        LOGFONTW lf = {};
        lf.lfHeight = face_size;
        lf.lfWeight = bold ? FW_BOLD : FW_DONTCARE;
        lf.lfItalic = italic;
        lf.lfUnderline = underline;
        lf.lfStrikeOut = strikeout;
        lf.lfQuality = ANTIALIASED_QUALITY;
        lf.lfCharSet = DEFAULT_CHARSET;

        if (!face.empty()) {
            lstrcpynW(lf.lfFaceName, face.c_str(), LF_FACESIZE);
            create(hdc, lf);
        }

        // GDI+ only takes TrueType fonts, an unknown face name can map to one that is not
        if (!font) {
            lstrcpynW(lf.lfFaceName, L"Arial", LF_FACESIZE);
            create(hdc, lf);
        }
    }

    void create(HDC hdc, const LOGFONTW &lf) {
        hfont = CreateFontIndirectW(&lf);
        if (!hfont)
            return;

        font.reset(new Font(hdc, hfont));
        if (font->IsAvailable())
            return;

        font.reset();
        DeleteObject(hfont);
        hfont = nullptr;
    }
};

struct GdiTextJob {
    Graphics &graphics;
    const Font *font;

    std::wstring text;
    int face_size = 0;
    uint32_t color = 0xFFFFFF;
    uint32_t color2 = 0xFFFFFF;
    float gradient_dir = 0;
    uint32_t opacity = 100;
    uint32_t opacity2 = 100;
    uint32_t bk_color = 0;
    uint32_t bk_opacity = 0;
    int align = TEXT_ALIGN_LEFT;
    int valign = TEXT_VALIGN_TOP;
    bool antialiasing = true;
    bool vertical = false;

    bool use_outline = false;
    float outline_size = 0.0f;
    uint32_t outline_color = 0;
    uint32_t outline_opacity = 100;

    bool use_extents = false;
    bool wrap = false;
    uint32_t extents_cx = 0;
    uint32_t extents_cy = 0;

    GdiTextJob(Graphics &graphics, const Font *font) : graphics(graphics), font(font) {}

    void get_string_format(StringFormat &format) const;

    void remove_newline_padding(const StringFormat &format, RectF &box) const;

    void calculate_text_sizes(const StringFormat &format, RectF &bounding_box, SIZE &text_size) const;

    void render_outline_text(Graphics &graphics_bitmap, const GraphicsPath &path, const Brush &brush) const;

    void set_antialiasing(Graphics &graphics_bitmap) const;

    bool render(TextBitmap &out) const;
};

void GdiTextJob::get_string_format(StringFormat &format) const {
    UINT flags = StringFormatFlagsNoFitBlackBox;

    if (!use_extents)
        flags |= StringFormatFlagsMeasureTrailingSpaces;

    if (vertical)
        flags |= StringFormatFlagsDirectionVertical | StringFormatFlagsDirectionRightToLeft;

    format.SetFormatFlags(flags);
    format.SetTrimming(StringTrimmingWord);

    switch (align) {
        case TEXT_ALIGN_LEFT:
            if (vertical)
                format.SetLineAlignment(StringAlignmentFar);
            else
                format.SetAlignment(StringAlignmentNear);
            break;
        case TEXT_ALIGN_CENTER:
            if (vertical)
                format.SetLineAlignment(StringAlignmentCenter);
            else
                format.SetAlignment(StringAlignmentCenter);
            break;
        case TEXT_ALIGN_RIGHT:
            if (vertical)
                format.SetLineAlignment(StringAlignmentNear);
            else
                format.SetAlignment(StringAlignmentFar);
            break;
    }

    switch (valign) {
        case TEXT_VALIGN_TOP:
            if (vertical)
                format.SetAlignment(StringAlignmentNear);
            else
                format.SetLineAlignment(StringAlignmentNear);
            break;
        case TEXT_VALIGN_CENTER:
            if (vertical)
                format.SetAlignment(StringAlignmentCenter);
            else
                format.SetLineAlignment(StringAlignmentCenter);
            break;
        case TEXT_VALIGN_BOTTOM:
            if (vertical)
                format.SetAlignment(StringAlignmentFar);
            else
                format.SetLineAlignment(StringAlignmentFar);
            break;
    }
}

// GDI+ gives '\n' a render size of its own, and the text always ends with one
void GdiTextJob::remove_newline_padding(const StringFormat &format, RectF &box) const {
    RectF before;
    RectF after;
    Status stat;

    stat = graphics.MeasureString(L"W", 2, font, PointF(0.0f, 0.0f), &format, &before);
    warn_stat("MeasureString (without newline)");

    stat = graphics.MeasureString(L"W\n", 3, font, PointF(0.0f, 0.0f), &format, &after);
    warn_stat("MeasureString (with newline)");

    float offset_cx = after.Width - before.Width;
    float offset_cy = after.Height - before.Height;

    if (!vertical) {
        if (offset_cx >= 1.0f)
            offset_cx -= 1.0f;

        if (valign == TEXT_VALIGN_CENTER)
            box.Y -= offset_cy * 0.5f;
        else if (valign == TEXT_VALIGN_BOTTOM)
            box.Y -= offset_cy;
    } else {
        if (offset_cy >= 1.0f)
            offset_cy -= 1.0f;

        if (align == TEXT_ALIGN_CENTER)
            box.X -= offset_cx * 0.5f;
        else if (align == TEXT_ALIGN_RIGHT)
            box.X -= offset_cx;
    }

    box.Width -= offset_cx;
    box.Height -= offset_cy;
}

void GdiTextJob::calculate_text_sizes(const StringFormat &format, RectF &bounding_box, SIZE &text_size) const {
    RectF layout_box;
    RectF temp_box;
    Status stat;

    if (!text.empty()) {
        if (use_extents && wrap) {
            layout_box.X = layout_box.Y = 0;
            layout_box.Width = float(extents_cx);
            layout_box.Height = float(extents_cy);

            if (use_outline) {
                layout_box.Width -= outline_size;
                layout_box.Height -= outline_size;
            }

            stat = graphics.MeasureString(text.c_str(), (int) text.size() + 1, font, layout_box, &format,
                                          &bounding_box);
            warn_stat("MeasureString (wrapped)");

            temp_box = bounding_box;
        } else {
            stat = graphics.MeasureString(text.c_str(), (int) text.size() + 1, font, PointF(0.0f, 0.0f),
                                          &format, &bounding_box);
            warn_stat("MeasureString (non-wrapped)");

            temp_box = bounding_box;

            bounding_box.X = 0.0f;
            bounding_box.Y = 0.0f;

            remove_newline_padding(format, bounding_box);

            if (use_outline) {
                bounding_box.Width += outline_size;
                bounding_box.Height += outline_size;
            }
        }
    }

    if (vertical) {
        if (bounding_box.Width < face_size) {
            text_size.cx = face_size;
            bounding_box.Width = float(face_size);
        } else {
            text_size.cx = LONG(bounding_box.Width + SIZE_EPSILON);
        }

        text_size.cy = LONG(bounding_box.Height + SIZE_EPSILON);
    } else {
        if (bounding_box.Height < face_size) {
            text_size.cy = face_size;
            bounding_box.Height = float(face_size);
        } else {
            text_size.cy = LONG(bounding_box.Height + SIZE_EPSILON);
        }

        text_size.cx = LONG(bounding_box.Width + SIZE_EPSILON);
    }

    if (use_extents) {
        text_size.cx = (LONG) extents_cx;
        text_size.cy = (LONG) extents_cy;

        if (!wrap) {
            if (align == TEXT_ALIGN_CENTER)
                bounding_box.X += (extents_cx - bounding_box.Width) / 2;
            else if (align == TEXT_ALIGN_RIGHT)
                bounding_box.X += extents_cx - bounding_box.Width;

            if (valign == TEXT_VALIGN_CENTER)
                bounding_box.Y += (extents_cy - bounding_box.Height) / 2;
            else if (valign == TEXT_VALIGN_BOTTOM)
                bounding_box.Y += extents_cy - bounding_box.Height;
        }
    }

    text_size.cx += text_size.cx % 2;
    text_size.cy += text_size.cy % 2;

    int64_t total_size = int64_t(text_size.cx) * int64_t(text_size.cy);

    text_size.cx = clamp_size(text_size.cx, MIN_SIZE_CX, MAX_SIZE_CX);
    text_size.cy = clamp_size(text_size.cy, MIN_SIZE_CY, MAX_SIZE_CY);

    if (total_size > MAX_AREA) {
        if (text_size.cx > text_size.cy)
            text_size.cx = (LONG) MAX_AREA / text_size.cy;
        else
            text_size.cy = (LONG) MAX_AREA / text_size.cx;

        text_size.cx = clamp_size(text_size.cx, MIN_SIZE_CX, MAX_SIZE_CX);
        text_size.cy = clamp_size(text_size.cy, MIN_SIZE_CY, MAX_SIZE_CY);
    }

    bounding_box.Width = temp_box.Width;
    bounding_box.Height = temp_box.Height;
}

void GdiTextJob::render_outline_text(Graphics &graphics_bitmap, const GraphicsPath &path, const Brush &brush) const {
    DWORD outline_rgba = calc_color(outline_color, outline_opacity);
    Status stat;

    Pen pen(Color(outline_rgba), outline_size);
    stat = pen.SetLineJoin(LineJoinRound);
    warn_stat("pen.SetLineJoin");

    stat = graphics_bitmap.DrawPath(&pen, &path);
    warn_stat("graphics.DrawPath");

    stat = graphics_bitmap.FillPath(&brush, &path);
    warn_stat("graphics.FillPath");
}

void GdiTextJob::set_antialiasing(Graphics &graphics_bitmap) const {
    if (!antialiasing) {
        graphics_bitmap.SetTextRenderingHint(TextRenderingHintSingleBitPerPixel);
        graphics_bitmap.SetSmoothingMode(SmoothingModeNone);
        return;
    }

    graphics_bitmap.SetTextRenderingHint(TextRenderingHintAntiAlias);
    graphics_bitmap.SetSmoothingMode(SmoothingModeAntiAlias);
}

bool GdiTextJob::render(TextBitmap &out) const {
    StringFormat format(StringFormat::GenericTypographic());
    Status stat;

    RectF box;
    SIZE size = {};

    get_string_format(format);
    calculate_text_sizes(format, box, size);

    if (size.cx <= 0 || size.cy <= 0)
        return false;

    out.cx = (uint32_t) size.cx;
    out.cy = (uint32_t) size.cy;
    out.pixels.resize((size_t) size.cx * (size_t) size.cy * 4);

    Bitmap bitmap(size.cx, size.cy, 4 * size.cx, PixelFormat32bppARGB, out.pixels.data());

    Graphics graphics_bitmap(&bitmap);
    LinearGradientBrush brush(RectF(0, 0, (float) size.cx, (float) size.cy), Color(calc_color(color, opacity)),
                              Color(calc_color(color2, opacity2)), gradient_dir, 1);
    DWORD full_bk_color = bk_color & 0xFFFFFF;

    if (!text.empty() || use_extents)
        full_bk_color |= get_alpha_val(bk_opacity);

    if ((size.cx > box.Width || size.cy > box.Height) && !use_extents) {
        stat = graphics_bitmap.Clear(Color(0));
        warn_stat("graphics_bitmap.Clear");

        const Color bk_fill(full_bk_color);
        SolidBrush bk_brush(bk_fill);
        stat = graphics_bitmap.FillRectangle(&bk_brush, box);
        warn_stat("graphics_bitmap.FillRectangle");
    } else {
        stat = graphics_bitmap.Clear(Color(full_bk_color));
        warn_stat("graphics_bitmap.Clear");
    }

    graphics_bitmap.SetCompositingMode(CompositingModeSourceOver);
    set_antialiasing(graphics_bitmap);

    if (!text.empty() && font) {
        if (use_outline) {
            box.Offset(outline_size / 2, outline_size / 2);

            FontFamily family;
            GraphicsPath path;

            font->GetFamily(&family);
            stat = path.AddString(text.c_str(), (int) text.size(), &family, font->GetStyle(), font->GetSize(), box,
                                  &format);
            warn_stat("path.AddString");

            render_outline_text(graphics_bitmap, path, brush);
        } else {
            stat = graphics_bitmap.DrawString(text.c_str(), (int) text.size(), font, box, &format, &brush);
            warn_stat("graphics_bitmap.DrawString");
        }
    }

    return true;
}

class GdiTextRenderer : public TextRenderer {
public:
    GdiTextRenderer() : hdc(CreateCompatibleDC(nullptr)), graphics(hdc.dc) {}

    ~GdiTextRenderer() override {
        fonts.clear();
    }

    bool render(uint64_t source_id, const TextRenderParams &params, TextBitmap &out) override;

    void forget(uint64_t source_id) override {
        fonts.erase(source_id);
    }

private:
    struct DcHolder {
        HDC dc;

        explicit DcHolder(HDC dc) : dc(dc) {}

        ~DcHolder() {
            if (dc)
                DeleteDC(dc);
        }
    };

    void transform_text(std::wstring &text, int transform, const std::string &locale_name);

    DcHolder hdc;
    Graphics graphics;
    std::map<uint64_t, GdiFont> fonts;

    bool have_locale = false;
    std::string cached_locale_name;
    std::locale cached_locale;
};

void GdiTextRenderer::transform_text(std::wstring &text, int transform, const std::string &locale_name) {
    if (transform == TEXT_TRANSFORM_NONE || text.empty())
        return;

    if (!have_locale || cached_locale_name != locale_name) {
        try {
            cached_locale = std::locale(locale_name.c_str());
        } catch (...) {
            cached_locale = std::locale::classic();
        }
        cached_locale_name = locale_name;
        have_locale = true;
    }

    const std::ctype<wchar_t> &f = std::use_facet<std::ctype<wchar_t>>(cached_locale);
    if (transform == TEXT_TRANSFORM_UPPERCASE) {
        f.toupper(&text[0], &text[0] + text.size());
    } else if (transform == TEXT_TRANSFORM_LOWERCASE) {
        f.tolower(&text[0], &text[0] + text.size());
    } else if (transform == TEXT_TRANSFORM_STARTCASE) {
        bool upper = true;
        for (std::wstring::iterator it = text.begin(); it != text.end(); ++it) {
            const wchar_t upper_char = f.toupper(*it);
            const wchar_t lower_char = f.tolower(*it);
            if (upper && lower_char != upper_char) {
                upper = false;
                *it = upper_char;
            } else if (lower_char != upper_char) {
                *it = lower_char;
            } else {
                upper = iswspace(*it) != 0;
            }
        }
    }
}

bool GdiTextRenderer::render(uint64_t source_id, const TextRenderParams &params, TextBitmap &out) {
    GdiFont &font = fonts[source_id];
    font.update(hdc.dc, to_wide(params.face.data(), params.face.size()), params);

    GdiTextJob job(graphics, font.font.get());

    const char *start = chatlog_start(params.text, params.chatlog, params.chatlog_lines);
    job.text = to_wide(start, params.text.size() - (size_t) (start - params.text.c_str()));
    if (!job.text.empty())
        job.text.push_back('\n');
    transform_text(job.text, params.transform, params.locale);

    job.face_size = params.face_size;
    job.color = rgb_to_bgr(params.color);
    job.opacity = params.opacity;
    job.color2 = params.gradient ? rgb_to_bgr(params.gradient_color) : job.color;
    job.opacity2 = params.gradient ? params.gradient_opacity : job.opacity;
    job.gradient_dir = params.gradient_dir;
    job.bk_color = rgb_to_bgr(params.bk_color);
    job.bk_opacity = params.bk_opacity;
    job.align = params.align;
    job.valign = params.valign;
    job.antialiasing = params.antialiasing;
    job.vertical = params.vertical;

    job.use_outline = params.outline;
    job.outline_size = roundf(float(params.outline_size));
    job.outline_color = rgb_to_bgr(params.outline_color);
    job.outline_opacity = params.outline_opacity;

    job.use_extents = params.extents;
    job.wrap = params.extents_wrap;
    job.extents_cx = params.extents_cx;
    job.extents_cy = params.extents_cy;

    return job.render(out);
}

std::unique_ptr<TextRenderer> create_gdi_text_renderer() {
    return std::unique_ptr<TextRenderer>(new GdiTextRenderer());
}
