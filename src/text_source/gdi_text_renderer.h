#ifndef CAPTION_GDI_TEXT_RENDERER_H
#define CAPTION_GDI_TEXT_RENDERER_H

#include <memory>

#include "text_render_core.h"

// GdiplusStartup must have been called; create, use and destroy on one thread
std::unique_ptr<TextRenderer> create_gdi_text_renderer();

#endif //CAPTION_GDI_TEXT_RENDERER_H
