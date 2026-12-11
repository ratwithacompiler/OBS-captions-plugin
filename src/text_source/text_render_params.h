#ifndef CAPTION_TEXT_RENDER_PARAMS_H
#define CAPTION_TEXT_RENDER_PARAMS_H

#include <cstdint>
#include <string>

enum TextAlign {
    TEXT_ALIGN_LEFT = 0,
    TEXT_ALIGN_CENTER = 1,
    TEXT_ALIGN_RIGHT = 2,
};

enum TextVAlign {
    TEXT_VALIGN_TOP = 0,
    TEXT_VALIGN_CENTER = 1,
    TEXT_VALIGN_BOTTOM = 2,
};

enum TextTransform {
    TEXT_TRANSFORM_NONE = 0,
    TEXT_TRANSFORM_UPPERCASE = 1,
    TEXT_TRANSFORM_LOWERCASE = 2,
    TEXT_TRANSFORM_STARTCASE = 3,
};

struct TextRenderParams {
    std::string text;
    std::string locale;

    std::string face;
    int face_size = 0;
    bool bold = false;
    bool italic = false;
    bool underline = false;
    bool strikeout = false;

    uint32_t color = 0xFFFFFF;
    uint32_t opacity = 100;
    bool gradient = false;
    uint32_t gradient_color = 0xFFFFFF;
    uint32_t gradient_opacity = 100;
    float gradient_dir = 0.0f;

    uint32_t bk_color = 0;
    uint32_t bk_opacity = 0;

    int align = TEXT_ALIGN_LEFT;
    int valign = TEXT_VALIGN_TOP;
    bool vertical = false;
    bool antialiasing = true;

    bool outline = false;
    uint32_t outline_size = 0;
    uint32_t outline_color = 0;
    uint32_t outline_opacity = 100;

    bool extents = false;
    bool extents_wrap = false;
    uint32_t extents_cx = 0;
    uint32_t extents_cy = 0;

    int transform = TEXT_TRANSFORM_NONE;
    bool chatlog = false;
    int chatlog_lines = 6;

    bool operator==(const TextRenderParams &rhs) const {
        return text == rhs.text &&
               locale == rhs.locale &&
               face == rhs.face &&
               face_size == rhs.face_size &&
               bold == rhs.bold &&
               italic == rhs.italic &&
               underline == rhs.underline &&
               strikeout == rhs.strikeout &&
               color == rhs.color &&
               opacity == rhs.opacity &&
               gradient == rhs.gradient &&
               gradient_color == rhs.gradient_color &&
               gradient_opacity == rhs.gradient_opacity &&
               gradient_dir == rhs.gradient_dir &&
               bk_color == rhs.bk_color &&
               bk_opacity == rhs.bk_opacity &&
               align == rhs.align &&
               valign == rhs.valign &&
               vertical == rhs.vertical &&
               antialiasing == rhs.antialiasing &&
               outline == rhs.outline &&
               outline_size == rhs.outline_size &&
               outline_color == rhs.outline_color &&
               outline_opacity == rhs.outline_opacity &&
               extents == rhs.extents &&
               extents_wrap == rhs.extents_wrap &&
               extents_cx == rhs.extents_cx &&
               extents_cy == rhs.extents_cy &&
               transform == rhs.transform &&
               chatlog == rhs.chatlog &&
               chatlog_lines == rhs.chatlog_lines;
    }

    bool operator!=(const TextRenderParams &rhs) const {
        return !(rhs == *this);
    }
};

#endif //CAPTION_TEXT_RENDER_PARAMS_H
