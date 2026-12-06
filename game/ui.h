/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "mas.h"
#include "menu.h"

/* Everything here works in the 800x600 menu space of UI.OSC. */
void ui_init(const Menu *menu, const MasLibrary *lib);
/* The menus' space on the screen (display.h, once a frame): screen = origin + menu x scale, one scale per axis.
   zone 1: the game's zone, the text placed with the game's roundings (spec_pc_video 9.1): its start at the nearest
   pixel, each glyph's advance rounded; 0 (the Vita's 4:3 box): no rounding, as before. */
void ui_set_view(float ox, float oy, float sx, float sy, int zone);
void ui_shutdown(void);
/* Frees the pictures the menu keeps (not its fonts): a page shown again loads its own. */
void ui_release_pictures(void);
void ui_to_screen(float x, float y, float *sx, float *sy);
/* A rectangle of the menus' space on the screen: its origin as ui_to_screen, its size times the scales (the game's way
   for the widgets' pictures, spec_pc_video 9.1). */
void ui_rect_to_screen(int x, int y, int w, int h, float *sx, float *sy, float *sw, float *sh);

int ui_surface(const char *name, int x, int y, int w, int h);
/* The texels (u, v)..(u + w, v + h) of a menus' image, one texel a menu unit, at (x, y): a part of a picture as the
   game's widgets draw one (sub_506C20, a slider's bar up to its thumb); 0 without it. */
int ui_surface_part(const char *name, int x, int y, int w, int h, int u, int v);
/* A menus' image stretched over (x, y, w, h) in menu units (floats), its texels modulated by color; 0 without it. */
int ui_surface_tint(const char *name, float x, float y, float w, float h, unsigned color);
/* The size of a menu image (a MAS file), 0 when it is not there. */
int ui_surface_size(const char *name, int *w, int *h);
/* A .tga/.bmp read from the game folders rather than the menu MAS files. */
int ui_picture_file(const char *path, int x, int y, int w, int h);
/* The pictures read from the game folders forgotten (their textures freed): read again at their next drawing (port
   choice ~Series Refresh, a series' archive that gives another file under the same path). */
void ui_pictures_forget(void);
/* The same at the image's own size, clipped to max_w x max_h when larger. */
int ui_picture_file_own(const char *path, int x, int y, int max_w, int max_h);
void ui_attr_frame(const Attribute *attr, int index, int x, int y);
void ui_attr_frame_sub(const Attribute *attr, int index, int sub, int x, int y);
void ui_rect(int x, int y, int w, int h, unsigned color);
/* The same in floating menu units (the game's 2D objects, placed in fractions of the zone). */
void ui_rectf(float x, float y, float w, float h, unsigned color);
/* A one-pixel line between two screen pixels (not menu units), the last pixel left out, as the game's 2D lines.
   ui_menu_to_px gives a menu point's pixel as the game truncates it. */
void ui_line_px(int x0, int y0, int x1, int y1, unsigned color);
void ui_menu_to_px(int x, int y, int *px, int *py);
void ui_clip(int x, int y, int w, int h);
void ui_unclip(void);

/* Fonts are the OptionsFont entries; color 0 keeps the font's own ColorARGB. */
float ui_text_width(const char *font, const char *text);
/* The height of the font's cell (its grid pitch) times its Scale. */
float ui_font_height(const char *font);
/* The game's measured height of a line (sub_5E2E70): the cell's height less 2, times the Scale. */
float ui_text_height(const char *font);
void ui_text(const char *font, float x, float y, unsigned color, const char *text);
/* A menu text measured as the game measures it (sub_511EC0 -> sub_5E2E70): the glyphs' widths times the Scale,
   truncated; the line's height (the cell less 2) times the Scale, truncated. */
void ui_text_measure(const char *font, const char *text, int *w, int *h);
/* The game's three ways of putting a text in a box x0..x1, y0..y1 (sub_513320 'l', sub_5133C0 'r', sub_513260 'c'; whole
   units, C divisions): left at x0 or right at x1 - width, its top at y0 unless the box is taller than the line, then
   centred in it; centred: at the box's middle less half the text in both directions. */
void ui_text_place(const char *font, int x0, int y0, int x1, int y1, int just, unsigned color, const char *text);
/* A text widget's caption (Generic_Text_Align_* and the classes built on it, APP_TextValue_*: sub_4FDED0) in its
   rectangle, just 'l', 'c' or 'r'; the box grown around a longer text, the attribute's first Offset_Pair added. */
void ui_caption_text(const Attribute *attr, const char *font, int x, int y, int w, int h, int just, unsigned color, const char *text);
/* A button's caption (Generic_Button_Normal and the classes built on it: sub_4FD4C0): at the attribute's first
   Offset_Pair when it has one, else centred on the button in both directions; Caption2 plays no part. */
void ui_caption_button(const Attribute *attr, const char *font, int x, int y, int w, int h, unsigned color, const char *text);
/* align: 'l', 'c' or 'r'; the line is vertically centred in h (the port's own boxes). */
void ui_text_box(const char *font, int x, int y, int w, int h, int align, unsigned color, const char *text);
/* Longest prefix of text (in bytes) that fits in max_w. */
int ui_text_fit(const char *font, const char *text, float max_w);
const char *ui_attr_font(const Attribute *attr, int index);
/* A font sheet by its file in the menus' archives (no OptionsFont: the floating tooltips' FTIM14BLKOUTLINED): there or
   not, a text's width and the sheet's height at scale 1 in the menus' units, a text drawn at x, y with these scales. */
int ui_sheet_has(const char *file);
float ui_sheet_width(const char *file, const char *text);
float ui_sheet_height(const char *file);
void ui_sheet_text(const char *file, float x, float y, float sx, float sy, unsigned color, const char *text);
/* The menu themes' capture (theme_api.c; port choice ~Menu Theme): while fn is set nothing is drawn (no picture, rectangle,
   line or clip) and every text a widget would write is handed to fn (its font, its place in the menus' space, its bytes in
   the code page 850), so that a theme shows what the page shows without any of its logic copied. 0 ends it. */
enum { UI_CAP_TEXT, UI_CAP_SURFACE, UI_CAP_FILE };
void ui_capture(void (*fn)(void *ctx, int kind, const char *name, float x, float y, float w, float h, const char *text), void *ctx);
/* 1 while a capture runs (nothing is drawn: a widget's drawing that moves on by itself, the credits, stays still). */
int ui_capturing(void);
/* A picture of the game's folders (as ui_picture_file reads it) over a pixel rectangle of the screen; its own size. */
int ui_picture_px(const char *path, float x, float y, float w, float h, unsigned color, int *iw, int *ih);
/* A menu font (its OptionsFont name) at a pixel of the screen, scale times the font's own Scale (code page 850 bytes): the
   width it takes, drawn when draw is set (color 0 the font's), *h the cell's height (the menu themes). */
float ui_font_px(const char *font, float x, float y, float scale, unsigned color, const char *text, int draw, float *h);
/* A menus' image (a MAS file of UIData) stretched over a pixel rectangle of the screen, modulated by color; 0 without it. */
int ui_surface_px(const char *name, float x, float y, float w, float h, unsigned color);
