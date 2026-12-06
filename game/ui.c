/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ui.h"

#include "display.h"
#include "fsutil.h"
#include "glview.h"
#include "image.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <strings.h>

#define TEX_CACHE 40
#define SHEETS 8
#define GLYPHS 224

typedef struct TexNode {
    char name[MENU_NAME];
    unsigned tex;
    int w;
    int h;
    int iw, ih; /* the picture's own size (w, h: the texture's, smaller when the GPU was short) */
    struct TexNode *prev;
    struct TexNode *next;
} TexNode;

/* A menu font is an ISI bitmap font sheet (sub_5E3370, sub_5E30F0; PORTING "Fonts of the menus (ISI bitmap)"): a grid of
   cells from the space in code page 850 order, each cell's width given by a marker pixel on its top row. */
typedef struct FontSheet {
    char file[48];
    unsigned tex;
    int cell_w, cell_h; /* the grid's pitch: a cell plus its one-pixel grid line */
    int cols;
    int tex_w;
    int tex_h;
    unsigned char advance[GLYPHS];
    int glyphs; /* cells of the sheet: its columns times its rows, GLYPHS at most */
    int loaded;
} FontSheet;

static const Menu *g_menu;
static const MasLibrary *g_lib;
/* The menus' space on the screen (ui_set_view; display.h): origin, one scale per axis, the game's text roundings. */
static float g_ox, g_oy, g_sx = 1.0f, g_sy = 1.0f;
static int g_zone;
static TexNode *g_tex_head;
static int g_tex_count;
static FontSheet g_sheets[SHEETS];
static int g_sheet_count;
/* The menu themes' capture (ui_capture): while set, nothing is drawn and each text is handed to it. */
static void (*g_cap_fn)(void *ctx, int kind, const char *name, float x, float y, float w, float h, const char *text);
static void *g_cap_ctx;

int ui_capturing(void) {
    return g_cap_fn != 0;
}

void ui_capture(void (*fn)(void *ctx, int kind, const char *name, float x, float y, float w, float h, const char *text), void *ctx) {
    g_cap_fn = fn;
    g_cap_ctx = ctx;
}

void ui_init(const Menu *menu, const MasLibrary *lib) {
    g_menu = menu;
    g_lib = lib;
}

void ui_set_view(float ox, float oy, float sx, float sy, int zone) {
    g_ox = ox;
    g_oy = oy;
    g_sx = sx;
    g_sy = sy;
    g_zone = zone;
}

void ui_to_screen(float x, float y, float *sx, float *sy) {
    *sx = g_ox + x * g_sx;
    *sy = g_oy + y * g_sy;
}

/* A menu point's pixel as the game places a 2D line's ends (sub_4DE920): x times the zone's width, times 1/800 (a
   float), plus the zone's left, truncated; the same with the height and 1/600. */
void ui_menu_to_px(int x, int y, int *px, int *py) {
    int zw = (int)lroundf(g_sx * 800.0f), zh = (int)lroundf(g_sy * 600.0f);
    *px = (int)((double)(x * zw) * (double)0.00125f + (double)(int)lroundf(g_ox));
    *py = (int)((double)(y * zh) * (double)0.0016666667f + (double)(int)lroundf(g_oy));
}

void ui_rect_to_screen(int x, int y, int w, int h, float *sx, float *sy, float *sw, float *sh) {
    ui_to_screen((float)x, (float)y, sx, sy);
    *sw = (float)w * g_sx;
    *sh = (float)h * g_sy;
}

static void tex_evict(void) {
    TexNode *node = g_tex_head;
    if (!node) {
        return;
    }
    while (node->next) {
        node = node->next;
    }
    if (node->prev) {
        node->prev->next = 0;
    } else {
        g_tex_head = 0;
    }
    glview_free_tex(node->tex);
    free(node);
    g_tex_count--;
}

void ui_shutdown(void) {
    int i;
    while (g_tex_head) {
        tex_evict();
    }
    for (i = 0; i < g_sheet_count; i++) {
        glview_free_tex(g_sheets[i].tex);
    }
    g_sheet_count = 0;
}

static TexNode *texture_for(const char *name) {
    TexNode *node;
    const MasFile *file;
    Image image;
    char key[MENU_NAME];
    if (!name || !name[0] || !g_lib) {
        return 0;
    }
    str_copy(key, sizeof(key), name);
    str_tolower(key);
    for (node = g_tex_head; node; node = node->next) {
        if (str_eq(node->name, key)) {
            if (node != g_tex_head) {
                if (node->prev) node->prev->next = node->next;
                if (node->next) node->next->prev = node->prev;
                node->prev = 0;
                node->next = g_tex_head;
                g_tex_head->prev = node;
                g_tex_head = node;
            }
            return node;
        }
    }
    file = mas_find(g_lib, key);
    if (!file || !image_decode(key, file->data, file->size, &image)) {
        mas_release(file);
        return 0;
    }
    mas_release(file);
    while (g_tex_count >= TEX_CACHE) {
        tex_evict();
    }
    node = xmalloc(sizeof(*node));
    memset(node, 0, sizeof(*node));
    str_copy(node->name, sizeof(node->name), key);
    {
        GlTex uploaded;
        /* Low Detail UI: the menus' images as the game's compressed textures (display.h). */
        display_ui_image(image.rgba, image.width, image.height);
        uploaded = glview_upload_rgba(image.rgba, image.width, image.height, 0);
        node->tex = uploaded.tex;
        node->w = uploaded.w;
        node->h = uploaded.h;
        node->iw = image.width;
        node->ih = image.height;
    }
    image_free(&image);
    if (!node->tex) {
        free(node);
        return 0;
    }
    node->next = g_tex_head;
    if (g_tex_head) {
        g_tex_head->prev = node;
    }
    g_tex_head = node;
    g_tex_count++;
    return node;
}

int ui_surface_size(const char *name, int *w, int *h) {
    TexNode *tex = texture_for(name);
    *w = tex ? tex->w : 0;
    *h = tex ? tex->h : 0;
    return tex != 0;
}

int ui_surface(const char *name, int x, int y, int w, int h) {
    TexNode *tex;
    float sx, sy;
    if (g_cap_fn) {
        if (name && name[0] && w && h) g_cap_fn(g_cap_ctx, UI_CAP_SURFACE, name, (float)x, (float)y, (float)w, (float)h, 0);
        return 0;
    }
    tex = texture_for(name);
    if (!tex || w == 0 || h == 0) {
        return 0;
    }
    ui_to_screen((float)x, (float)y, &sx, &sy);
    glview_draw_tex(tex->tex, sx, sy, (float)w * g_sx, (float)h * g_sy);
    return 1;
}

int ui_surface_part(const char *name, int x, int y, int w, int h, int u, int v) {
    TexNode *tex = g_cap_fn ? 0 : texture_for(name);
    if (g_cap_fn && name && name[0] && w > 0 && h > 0) g_cap_fn(g_cap_ctx, UI_CAP_SURFACE, name, (float)x, (float)y, (float)w, (float)h, 0);
    float sx, sy;
    if (!tex || w <= 0 || h <= 0 || tex->iw <= 0 || tex->ih <= 0) {
        return 0;
    }
    ui_to_screen((float)x, (float)y, &sx, &sy);
    glview_draw_sub(tex->tex, sx, sy, (float)w * g_sx, (float)h * g_sy, (float)u / (float)tex->iw, (float)v / (float)tex->ih,
                    (float)(u + w) / (float)tex->iw, (float)(v + h) / (float)tex->ih, 0xFFFFFFFFu);
    return 1;
}

int ui_surface_tint(const char *name, float x, float y, float w, float h, unsigned color) {
    TexNode *tex = name && name[0] && !g_cap_fn ? texture_for(name) : 0;
    if (g_cap_fn && name && name[0] && w > 0 && h > 0) g_cap_fn(g_cap_ctx, UI_CAP_SURFACE, name, x, y, w, h, 0);
    float sx, sy;
    if (!tex || w <= 0 || h <= 0) {
        return 0;
    }
    ui_to_screen(x, y, &sx, &sy);
    glview_draw_sub(tex->tex, sx, sy, w * g_sx, h * g_sy, 0.0f, 0.0f, 1.0f, 1.0f, color);
    return 1;
}

/* Pictures read from the game folders (track thumbnails, the rFm's icon and logo, team pictures, flags): a menu page
   shows a few at once (VEHICLE_PAGE: logo, team, number, and the layer's rFm icon), so the cache holds more than a page
   needs and nothing is decoded again while the page stays. */
#define FILE_PICTURES 12

static struct {
    char path[PATH_CAP];
    unsigned tex;
    int w, h; /* the image's own size */
    unsigned stamp;
} g_pictures[FILE_PICTURES];
static unsigned g_picture_stamp;

static int picture_slot(const char *path) {
    int i, slot = 0;
    for (i = 0; i < FILE_PICTURES && strcmp(g_pictures[i].path, path) != 0; i++) {
    }
    if (i == FILE_PICTURES) {
        uint8_t *data = 0;
        size_t size = 0;
        Image image;
        for (i = 1; i < FILE_PICTURES; i++) {
            if (g_pictures[i].stamp < g_pictures[slot].stamp) {
                slot = i;
            }
        }
        i = slot;
        if (g_pictures[i].tex) {
            glview_free_tex(g_pictures[i].tex);
        }
        str_copy(g_pictures[i].path, sizeof(g_pictures[i].path), path);
        g_pictures[i].tex = 0;
        g_pictures[i].w = g_pictures[i].h = 0;
        if (read_file(path, &data, &size)) {
            if (image_decode(path, data, size, &image)) {
                display_ui_image(image.rgba, image.width, image.height);
                g_pictures[i].tex = glview_upload_rgba(image.rgba, image.width, image.height, 0).tex;
                g_pictures[i].w = image.width;
                g_pictures[i].h = image.height;
                image_free(&image);
            }
            free(data);
        }
    }
    g_pictures[i].stamp = ++g_picture_stamp;
    return i;
}

void ui_pictures_forget(void) {
    int i;
    for (i = 0; i < FILE_PICTURES; i++) {
        if (g_pictures[i].tex) glview_free_tex(g_pictures[i].tex);
    }
    memset(g_pictures, 0, sizeof(g_pictures));
}

int ui_picture_file(const char *path, int x, int y, int w, int h) {
    int i;
    float sx, sy;
    if (!path || !path[0] || w == 0 || h == 0 || g_cap_fn) {
        if (g_cap_fn && path && path[0] && w && h) g_cap_fn(g_cap_ctx, UI_CAP_FILE, path, (float)x, (float)y, (float)w, (float)h, 0);
        return 0;
    }
    i = picture_slot(path);
    if (!g_pictures[i].tex) {
        return 0;
    }
    ui_to_screen((float)x, (float)y, &sx, &sy);
    glview_draw_tex(g_pictures[i].tex, sx, sy, (float)w * g_sx, (float)h * g_sy);
    return 1;
}

int ui_picture_file_own(const char *path, int x, int y, int max_w, int max_h) {
    int i, w, h;
    if (!path || !path[0] || g_cap_fn) {
        if (g_cap_fn && path && path[0]) g_cap_fn(g_cap_ctx, UI_CAP_FILE, path, (float)x, (float)y, (float)max_w, (float)max_h, 0);
        return 0;
    }
    i = picture_slot(path);
    if (!g_pictures[i].tex) {
        return 0;
    }
    w = g_pictures[i].w;
    h = g_pictures[i].h;
    if (max_w > 0 && max_h > 0 && (w > max_w || h > max_h)) {
        ui_clip(x, y, max_w, max_h);
        ui_picture_file(path, x, y, w, h);
        ui_unclip();
        return 1;
    }
    return ui_picture_file(path, x, y, w, h);
}
void ui_attr_frame(const Attribute *attr, int index, int x, int y) {
    const FrameInfo *f;
    if (!attr || index < 0 || index >= attr->frame_count) {
        return;
    }
    f = &attr->frames[index];
    ui_surface(f->surface, x + f->x, y + f->y, f->w, f->h);
}

void ui_attr_frame_sub(const Attribute *attr, int index, int sub, int x, int y) {
    const FrameInfo *f;
    char name[MENU_NAME];
    char *dot;
    if (!attr || index < 0 || index >= attr->frame_count) {
        return;
    }
    f = &attr->frames[index];
    if (sub <= 0 || sub > f->sub_count) {
        ui_attr_frame(attr, index, x, y);
        return;
    }
    str_copy(name, sizeof(name), f->surface);
    dot = strrchr(name, '.');
    if (!dot || dot - name < 2 || !isdigit((unsigned char)dot[-1]) || !isdigit((unsigned char)dot[-2])) {
        ui_attr_frame(attr, index, x, y);
        return;
    }
    dot[-2] = (char)('0' + sub / 10);
    dot[-1] = (char)('0' + sub % 10);
    ui_surface(name, x + f->x, y + f->y, f->w, f->h);
}

void ui_rect(int x, int y, int w, int h, unsigned color) {
    float sx, sy;
    if (g_cap_fn) return;
    ui_to_screen((float)x, (float)y, &sx, &sy);
    glview_rect(sx, sy, (float)w * g_sx, (float)h * g_sy, color);
}

void ui_rectf(float x, float y, float w, float h, unsigned color) {
    float sx, sy;
    if (g_cap_fn) return;
    ui_to_screen(x, y, &sx, &sy);
    glview_rect(sx, sy, w * g_sx, h * g_sy, color);
}

/* A line between two screen pixels, one pixel thick, as the game's 2D line list draws it (sub_4C5790, sub_510480): one
   pixel per step along the longer axis, from the first point's pixel up to the last one's, which is left out. Drawn
   as a quad one pixel wide across the shorter axis. */
void ui_line_px(int x0, int y0, int x1, int y1, unsigned color) {
    float xy[8], ax, ay, bx, by, ux, uy, ox, oy;
    int dx = x1 - x0, dy = y1 - y0;
    if ((dx == 0 && dy == 0) || g_cap_fn) return;
    if (abs(dx) >= abs(dy)) {
        ux = dx > 0 ? 0.5f : -0.5f;
        uy = 0.5f * (float)dy / (float)abs(dx);
        ox = 0.0f;
        oy = 0.5f;
    } else {
        ux = 0.5f * (float)dx / (float)abs(dy);
        uy = dy > 0 ? 0.5f : -0.5f;
        ox = 0.5f;
        oy = 0.0f;
    }
    /* Pixel centres, moved back half a step so that the quad covers the centres of the first pixel to the one before
       the last. */
    ax = (float)x0 + 0.5f - ux;
    ay = (float)y0 + 0.5f - uy;
    bx = (float)x1 + 0.5f - ux;
    by = (float)y1 + 0.5f - uy;
    xy[0] = ax - ox; xy[1] = ay - oy;
    xy[2] = bx - ox; xy[3] = by - oy;
    xy[4] = bx + ox; xy[5] = by + oy;
    xy[6] = ax + ox; xy[7] = ay + oy;
    glview_draw_quad_flat(xy, color);
}

void ui_clip(int x, int y, int w, int h) {
    float sx, sy;
    if (g_cap_fn) return;
    ui_to_screen((float)x, (float)y, &sx, &sy);
    glview_clip(sx, sy, (float)w * g_sx, (float)h * g_sy);
}

void ui_unclip(void) {
    if (g_cap_fn) return;
    glview_unclip();
}

/* ---- fonts ---- */

/* The game's fonts take no code page (sub_5E2E70, sub_5E2980; spec_langue 3.1): byte c is the sheet's cell c - 32, from
   the space; a byte under the space or past the sheet's last cell has no glyph and no width. The sheets are drawn in
   the order of the code page 850, the dictionaries' (spec_langue 1.9). -1: none. */
static int glyph_index(const FontSheet *sheet, unsigned char c) {
    return c >= 32 && c - 32 < sheet->glyphs ? c - 32 : -1;
}

static uint32_t sheet_px(const Image *im, int x, int y) {
    const uint8_t *p = &im->rgba[((size_t)y * (size_t)im->width + (size_t)x) * 4];
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* The game's reading of a font sheet (sub_5E3370 for 32-bit texels, sub_5E30F0 for 16-bit ones), the same as the HUD's
   and the cockpit's: the three key colours on the last row but one (from the right: grid line, background, end of
   glyph); the cell width is where row 1 meets the grid colour from x = 1, the cell height where column 1 meets it from
   y = 1; columns and rows are the sheet's size over these. Glyph g sits at (g % cols * cell_w + 1, g / cols * cell_h +
   1); its width is the x of the first end-of-glyph pixel on its top row (cell_w - 1 without one). The three key
   colours become transparent black; every other texel is kept as the file gives it. */
static FontSheet *load_sheet(const char *file) {
    static const char *const exts[] = {".tga", ".bmp", ".dds"};
    FontSheet *sheet;
    const MasFile *mas = 0;
    Image image;
    char key[64];
    size_t e;
    int i, g, x, y;
    uint32_t grid, back, mark;
    for (i = 0; i < g_sheet_count; i++) {
        if (strcasecmp(g_sheets[i].file, file) == 0) {
            return g_sheets[i].loaded ? &g_sheets[i] : 0;
        }
    }
    if (g_sheet_count >= SHEETS || !g_lib) {
        return 0;
    }
    sheet = &g_sheets[g_sheet_count++];
    memset(sheet, 0, sizeof(*sheet));
    str_copy(sheet->file, sizeof(sheet->file), file);
    for (e = 0; e < 3 && !mas; e++) {
        snprintf(key, sizeof(key), "%s%s", file, exts[e]);
        str_tolower(key);
        mas = mas_find(g_lib, key);
    }
    if (!mas || !image_decode(key, mas->data, mas->size, &image)) {
        mas_release(mas);
        return 0;
    }
    mas_release(mas);
    if (image.width < 8 || image.height < 8) {
        image_free(&image);
        return 0;
    }
    grid = sheet_px(&image, image.width - 1, image.height - 2);
    back = sheet_px(&image, image.width - 2, image.height - 2);
    mark = sheet_px(&image, image.width - 3, image.height - 2);
    for (x = 1; x < image.width && sheet_px(&image, x, 1) != grid; x++) {
    }
    for (y = 1; y < image.height && sheet_px(&image, 1, y) != grid; y++) {
    }
    sheet->cell_w = x;
    sheet->cell_h = y;
    if (sheet->cell_w < 2 || sheet->cell_h < 2 || sheet->cell_w >= image.width || sheet->cell_h >= image.height) {
        image_free(&image);
        return 0;
    }
    sheet->cols = image.width / sheet->cell_w;
    sheet->tex_w = image.width;
    sheet->tex_h = image.height;
    sheet->glyphs = sheet->cols * (image.height / sheet->cell_h);
    if (sheet->glyphs > GLYPHS) sheet->glyphs = GLYPHS;
    for (g = 0; g < sheet->glyphs; g++) {
        int x0 = (g % sheet->cols) * sheet->cell_w + 1, y0 = (g / sheet->cols) * sheet->cell_h + 1;
        sheet->advance[g] = (unsigned char)(sheet->cell_w - 1);
        for (x = 0; x < sheet->cell_w - 1 && x0 + x < image.width; x++) {
            if (sheet_px(&image, x0 + x, y0) == mark) {
                sheet->advance[g] = (unsigned char)x;
                break;
            }
        }
    }
    for (i = 0; i < image.width * image.height; i++) {
        uint32_t c = sheet_px(&image, i % image.width, i / image.width);
        if (c == grid || c == back || c == mark) memset(&image.rgba[(size_t)i * 4], 0, 4);
    }
    {
        GlTex tex;
        /* Low Detail UI: the game's 16-bit font textures, the glyphs measured before (display.h). */
        display_ui_font(image.rgba, image.width, image.height);
        tex = glview_upload_rgba(image.rgba, image.width, image.height, 0);
        sheet->tex = tex.tex;
    }
    image_free(&image);
    sheet->loaded = sheet->tex != 0;
    return sheet->loaded ? sheet : 0;
}

/* The texels of glyph g: from its cell's corner inside the grid line, cell - 1 wide and high (sub_5E3370). */
static void glyph_uv(const FontSheet *sheet, int g, float *u0, float *v0, float *u1, float *v1) {
    int x0 = (g % sheet->cols) * sheet->cell_w + 1, y0 = (g / sheet->cols) * sheet->cell_h + 1;
    *u0 = (float)x0 / (float)sheet->tex_w;
    *v0 = (float)y0 / (float)sheet->tex_h;
    *u1 = (float)(x0 + sheet->cell_w - 1) / (float)sheet->tex_w;
    *v1 = (float)(y0 + sheet->cell_h - 1) / (float)sheet->tex_h;
}

static const FontDef *font_def(const char *font) {
    const FontDef *def = g_menu ? menu_font(g_menu, font) : 0;
    if (!def && g_menu) {
        def = menu_font(g_menu, "12fonttest");
    }
    return def;
}

static FontSheet *font_sheet(const FontDef *def) {
    return def ? load_sheet(def->file[0] ? def->file : def->name) : 0;
}

float ui_text_width(const char *font, const char *text) {
    const FontDef *def = font_def(font);
    FontSheet *sheet = font_sheet(def);
    float w = 0;
    const unsigned char *p;
    if (!sheet || !text) {
        return text ? (float)strlen(text) * 7.0f : 0.0f;
    }
    for (p = (const unsigned char *)text; *p; p++) {
        int g = glyph_index(sheet, *p);
        if (g >= 0) w += sheet->advance[g];
    }
    return w * def->scale;
}

float ui_font_height(const char *font) {
    const FontDef *def = font_def(font);
    FontSheet *sheet = font_sheet(def);
    return sheet ? (float)sheet->cell_h * def->scale : 16.0f;
}

float ui_text_height(const char *font) {
    const FontDef *def = font_def(font);
    FontSheet *sheet = font_sheet(def);
    return sheet ? (float)(sheet->cell_h - 2) * def->scale : 14.0f;
}

int ui_text_fit(const char *font, const char *text, float max_w) {
    const FontDef *def = font_def(font);
    FontSheet *sheet = font_sheet(def);
    float w = 0;
    int n = 0;
    if (!text) {
        return 0;
    }
    while (text[n]) {
        int g = sheet ? glyph_index(sheet, (unsigned char)text[n]) : 0;
        float a = sheet ? (g >= 0 ? sheet->advance[g] * def->scale : 0.0f) : 7.0f;
        if (w + a > max_w) {
            break;
        }
        w += a;
        n++;
    }
    return n;
}

/* A line of a sheet at x, y (menu units) with the total scales sx, sy (the font's times the menus'): each glyph's quad
   is its cell (cell_w x cell_h at the scales) over its cell - 1 texels, set at the pen (sub_5E2980). In the game's zone
   (spec_pc_video 9.1) the start is at fraction x size + 0.5 truncated and each glyph advances by its width x scale
   rounded the same way, the pen staying on whole pixels. */
static void sheet_draw(const FontSheet *sheet, float x, float y, float sx, float sy, unsigned color, const char *text) {
    const unsigned char *p;
    float cx, cy;
    ui_to_screen(x, y, &cx, &cy);
    if (g_zone) {
        cx = floorf(cx + 0.5f);
        cy = floorf(cy + 0.5f);
    }
    for (p = (const unsigned char *)text; *p; p++) {
        int g = glyph_index(sheet, *p);
        float u0, v0, u1, v1;
        if (g < 0) continue;
        if (*p != ' ') {
            glyph_uv(sheet, g, &u0, &v0, &u1, &v1);
            glview_draw_sub(sheet->tex, cx, cy, (float)sheet->cell_w * sx, (float)sheet->cell_h * sy, u0, v0, u1, v1, color);
        }
        if (g_zone) cx += floorf((float)sheet->advance[g] * sx + 0.5f);
        else cx += (float)sheet->advance[g] * sx;
    }
}

void ui_text(const char *font, float x, float y, unsigned color, const char *text) {
    const FontDef *def = font_def(font);
    FontSheet *sheet = font_sheet(def);
    float cx, sy;
    if (!text || !text[0]) {
        return;
    }
    if (g_cap_fn) {
        g_cap_fn(g_cap_ctx, UI_CAP_TEXT, font, x, y, ui_text_width(font, text), ui_font_height(font), text);
        return;
    }
    if (!sheet) {
        ui_to_screen(x, y, &cx, &sy);
        glview_text(cx, sy, color ? color : RGBA8(255, 255, 255, 255), text);
        return;
    }
    if (!color) {
        color = def->color;
    }
    /* The OSC font's Scale times the menus' scale on each axis (spec_pc_video 4.3: sx Wz / 800, sy Hz / 600). */
    sheet_draw(sheet, x, y, def->scale * g_sx, def->scale * g_sy, color, text);
}

/* A sheet by its file (spec_pc_video 9.8.13: the floating tooltips' font, no OptionsFont): widths at scale 1, in the
   menus' units; drawn at x, y with the scales given (times the menus' own), the game's roundings in its zone. */
int ui_sheet_has(const char *file) {
    return load_sheet(file) != 0;
}

float ui_sheet_width(const char *file, const char *text) {
    FontSheet *sheet = load_sheet(file);
    float w = 0;
    const unsigned char *p;
    if (!sheet || !text) return 0.0f;
    for (p = (const unsigned char *)text; *p; p++) {
        int g = glyph_index(sheet, *p);
        if (g >= 0) w += sheet->advance[g];
    }
    return w;
}

float ui_sheet_height(const char *file) {
    FontSheet *sheet = load_sheet(file);
    return sheet ? (float)sheet->cell_h : 0.0f;
}

void ui_sheet_text(const char *file, float x, float y, float sx, float sy, unsigned color, const char *text) {
    FontSheet *sheet = load_sheet(file);
    if (!sheet || !text) return;
    if (g_cap_fn) {
        g_cap_fn(g_cap_ctx, UI_CAP_TEXT, file, x, y, ui_sheet_width(file, text) * sx, ui_sheet_height(file) * sy, text);
        return;
    }
    sheet_draw(sheet, x, y, sx * g_sx, sy * g_sy, color, text);
}
void ui_text_measure(const char *font, const char *text, int *w, int *h) {
    *w = (int)ui_text_width(font, text);
    *h = (int)ui_text_height(font);
}

void ui_text_place(const char *font, int x0, int y0, int x1, int y1, int just, unsigned color, const char *text) {
    int w, h, x, y;
    if (!text || !text[0]) return;
    ui_text_measure(font, text, &w, &h);
    if (just == 'c') {
        /* sub_513260: centred both ways, whatever the box's height. */
        x = x0 + (x1 - x0) / 2 - w / 2;
        y = y0 + (y1 - y0) / 2 - h / 2;
    } else {
        /* sub_513320 (left) and sub_5133C0 (right): centred vertically only in a box taller than the line. */
        x = just == 'r' ? x1 - w : x0;
        y = y1 - y0 <= h ? y0 : y0 + (y1 - y0) / 2 - h / 2;
    }
    ui_text(font, (float)x, (float)y, color, text);
}

void ui_caption_text(const Attribute *attr, const char *font, int x, int y, int w, int h, int just, unsigned color, const char *text) {
    int x0 = x, y0 = y, x1 = x + w, y1 = y + h, tw, th, pass;
    if (!text || !text[0]) return;
    ui_text_measure(font, text, &tw, &th);
    /* A box narrower or lower than its text is set again around it (sub_4FDED0, each frame, the widget keeping the new
       rectangle): the text's width, from the left edge (left), the right edge (right) or about the middle (centred);
       its top kept when the box is lower than the line, else moved down by half the difference; its bottom at the old
       top plus the line. The second pass settles it (the width then fits; a lowered top leaves a box lower than the
       line, whose top stays), as the game's rectangle is after two frames. */
    for (pass = 0; pass < 2 && (x1 - x0 < tw || y1 - y0 < th); pass++) {
        int bw = x1 - x0, bh = y1 - y0, ny0;
        if (just == 'c') {
            x0 = x1 - (int)((float)bw * 0.5f + 0.5f) - (int)((float)tw * 0.5f + 0.5f);
            x1 = x0 + tw;
        } else if (just == 'r') {
            x0 = x1 - tw;
        } else {
            x1 = x0 + tw;
        }
        ny0 = bh / 2 <= th / 2 ? y0 : y0 + bh / 2 - th / 2;
        y1 = y0 + th;
        y0 = ny0;
    }
    /* The attribute's first Offset_Pair, when it has one, moves the text by its x and y. */
    if (attr && attr->offset_count >= 1) {
        x0 += attr->offsets[0][0];
        x1 += attr->offsets[0][0];
        y0 += attr->offsets[0][1];
        y1 += attr->offsets[0][1];
    }
    ui_text_place(font, x0, y0, x1, y1, just, color, text);
}

void ui_caption_button(const Attribute *attr, const char *font, int x, int y, int w, int h, unsigned color, const char *text) {
    int tw, th, tx, ty;
    if (!text || !text[0]) return;
    ui_text_measure(font, text, &tw, &th);
    if (attr && attr->offset_count >= 1) {
        tx = x + attr->offsets[0][0];
        ty = y + attr->offsets[0][1];
    } else {
        tx = x + (w - tw) / 2;
        ty = y + (h - th) / 2;
    }
    ui_text(font, (float)tx, (float)ty, color, text);
}

void ui_text_box(const char *font, int x, int y, int w, int h, int align, unsigned color, const char *text) {
    float tw = ui_text_width(font, text);
    float th = ui_font_height(font);
    float tx = (float)x;
    float ty = (float)y + ((float)h - th) * 0.5f;
    if (align == 'c') {
        tx += ((float)w - tw) * 0.5f;
    } else if (align == 'r') {
        tx += (float)w - tw - 2.0f;
    } else {
        tx += 2.0f;
    }
    ui_text(font, tx, ty, color, text);
}

const char *ui_attr_font(const Attribute *attr, int index) {
    if (!attr) {
        return "12fonttest";
    }
    if (index >= 0 && index < 4 && attr->fonts[index][0]) {
        return attr->fonts[index];
    }
    return attr->fonts[0][0] ? attr->fonts[0] : "12fonttest";
}

void ui_release_pictures(void) {
    /* GPU memory budget (port): the menu's pictures (up to 40 of its pages' maps and 12 files, kept for the pages
       last shown) go before a track is loaded; a page shown again reads its own back. The fonts stay. */
    int i;
    while (g_tex_head) {
        tex_evict();
    }
    for (i = 0; i < FILE_PICTURES; i++) {
        if (g_pictures[i].tex) glview_free_tex(g_pictures[i].tex);
        memset(&g_pictures[i], 0, sizeof(g_pictures[i]));
    }
}

/* A menu font (its OptionsFont name) at a pixel of the screen, scale times the font's own Scale, its bytes in the code
   page 850 (the menu themes, theme_api.c): the width it takes, drawn when draw is set; *h the cell's height. */
float ui_font_px(const char *font, float x, float y, float scale, unsigned color, const char *text, int draw, float *h) {
    const FontDef *def = font_def(font);
    FontSheet *sheet = font_sheet(def);
    const unsigned char *p;
    float s, cx = x, w = 0.0f;
    if (h) *h = 0.0f;
    if (!sheet || !text) return 0.0f;
    s = def->scale * scale;
    if (h) *h = (float)sheet->cell_h * s;
    for (p = (const unsigned char *)text; *p; p++) {
        int g = glyph_index(sheet, *p);
        float u0, v0, u1, v1;
        if (g < 0) continue;
        if (draw && *p != ' ') {
            glyph_uv(sheet, g, &u0, &v0, &u1, &v1);
            glview_draw_sub(sheet->tex, floorf(cx + 0.5f), floorf(y + 0.5f), (float)sheet->cell_w * s, (float)sheet->cell_h * s, u0, v0, u1, v1,
                            color ? color : def->color);
        }
        cx += (float)sheet->advance[g] * s;
        w += (float)sheet->advance[g] * s;
    }
    return w;
}

/* A picture read from the game's folders (ui_picture_file's) over a pixel rectangle of the screen (the menu themes): 0
   without it; w, h its own size. */
int ui_picture_px(const char *path, float x, float y, float w, float h, unsigned color, int *iw, int *ih) {
    int i;
    if (!path || !path[0]) return 0;
    i = picture_slot(path);
    if (iw) *iw = g_pictures[i].w;
    if (ih) *ih = g_pictures[i].h;
    if (!g_pictures[i].tex || w <= 0 || h <= 0) return g_pictures[i].tex != 0;
    glview_draw_sub(g_pictures[i].tex, x, y, w, h, 0.0f, 0.0f, 1.0f, 1.0f, color);
    return 1;
}

/* A menus' image (a MAS file of UIData) at a pixel rectangle of the screen (the menu themes): 0 without it. */
int ui_surface_px(const char *name, float x, float y, float w, float h, unsigned color) {
    TexNode *tex = name && name[0] ? texture_for(name) : 0;
    if (!tex || w <= 0 || h <= 0) return 0;
    glview_draw_sub(tex->tex, x, y, w, h, 0.0f, 0.0f, 1.0f, 1.0f, color);
    return 1;
}
