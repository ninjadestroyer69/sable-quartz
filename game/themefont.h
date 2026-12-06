/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The menu themes' fonts (port choice ~Menu Theme, docs/MODDING_THEMES.md): a TrueType or OpenType (TrueType outlines)
   file of a theme's folder, drawn through glview.h (stb_truetype rasterises each glyph once, at the pixel size asked,
   into pages of a glyph atlas). Texts are UTF-8. Nothing here is used while no theme is chosen. */

typedef struct ThemeFont ThemeFont;

/* The file read whole (it stays in memory while the font is used); 0 when it is no font stb_truetype reads. */
ThemeFont *themefont_load(const char *path);
void themefont_free(ThemeFont *f);
/* The line of a size (pixels per em, as CSS's font-size): its ascent and its height (ascent - descent + line gap). */
void themefont_metrics(ThemeFont *f, float size, float *ascent, float *line_h);
/* The width of a line (up to its end or a line feed), in pixels; the text's lines' widest with lines != 0, and their
   count there. */
float themefont_width(ThemeFont *f, float size, const char *utf8, int *lines);
/* A text at (x, y), y its line's top, colour RGBA8 (glview.h); every line feed starts a line one line height lower. */
void themefont_draw(ThemeFont *f, float size, float x, float y, unsigned color, const char *utf8);
/* 1 when the font has a glyph for that character (a theme checks its languages). */
int themefont_has(ThemeFont *f, unsigned codepoint);
/* The atlas pages given back (their glyphs drawn again when asked): a change of theme, a memory report. */
void themefont_reset(void);
/* Bytes the fonts and the atlas take (the files, the pages' texels). */
unsigned themefont_bytes(void);

/* UTF-8: the character at *p (its code point, *p moved past it); 0xFFFD for a broken sequence, 0 at the end. */
unsigned utf8_next(const char **p);
/* The code point written as UTF-8 at out (4 bytes at most); its length. */
int utf8_put(unsigned cp, char *out);
