#ifndef CAPTION_TEXT_SOURCE_H
#define CAPTION_TEXT_SOURCE_H

// keys the sources in saved scene collections, never rename
#define CAPTION_TEXT_SOURCE_ID "captions_plugin_rat_text_gdiplus"

#ifdef _WIN32

void caption_text_source_load();

void caption_text_source_unload();

#else

inline void caption_text_source_load() {}

inline void caption_text_source_unload() {}

#endif

#endif //CAPTION_TEXT_SOURCE_H
