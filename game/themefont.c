/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "themefont.h"

#include "common.h"
#include "fsutil.h"
#include "glview.h"
#include "third_party/stb_truetype.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* The atlas: pages of PAGE_SIDE x PAGE_SIDE texels (white, the glyph's coverage in alpha), filled shelf by shelf; a page
   changed since it was last sent is sent again whole before it is drawn from (glyphs are added mostly when a page or a
   language is first shown). When the pages are all full the atlas starts again, empty. */
#define PAGE_SIDE 512
#define PAGES 6
#define GLYPH_SLOTS 4096

struct ThemeFont {
    stbtt_fontinfo info;
    uint8_t *data;
    size_t size;
    int id;
};

typedef struct Page {
    uint8_t *rgba;
    unsigned tex;
    int dirty;
    int shelf_y, shelf_h, x;
} Page;

typedef struct Glyph {
    int font, size;   /* the font's id, the pixel size (rounded) */
    unsigned cp;
    short page, x, y, w, h, xoff, yoff;
    float advance;
    char used;
} Glyph;

static Page g_pages[PAGES];
static int g_page_n;
/* Allocated at the first glyph (a theme drawing): nothing of it while no theme runs. */
static Glyph *g_glyphs;
static int g_glyph_n;
static int g_font_ids;
static size_t g_font_bytes;

unsigned utf8_next(const char **p) {
    const unsigned char *s = (const unsigned char *)*p;
    unsigned c = s[0], cp;
    int n, i;
    if (!c) return 0;
    if (c < 0x80) {
        *p += 1;
        return c;
    }
    if ((c & 0xE0) == 0xC0) n = 1, cp = c & 0x1F;
    else if ((c & 0xF0) == 0xE0) n = 2, cp = c & 0x0F;
    else if ((c & 0xF8) == 0xF0) n = 3, cp = c & 0x07;
    else {
        *p += 1;
        return 0xFFFD;
    }
    for (i = 1; i <= n; i++) {
        if ((s[i] & 0xC0) != 0x80) {
            *p += i;
            return 0xFFFD;
        }
        cp = (cp << 6) | (s[i] & 0x3F);
    }
    *p += n + 1;
    return cp;
}

int utf8_put(unsigned cp, char *out) {
    if (cp < 0x80) {
        out[0] = (char)cp;
        return 1;
    }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

ThemeFont *themefont_load(const char *path) {
    ThemeFont *f;
    uint8_t *data = 0;
    size_t size = 0;
    int offset;
    if (!read_file(path, &data, &size) || size < 12) {
        free(data);
        return 0;
    }
    offset = stbtt_GetFontOffsetForIndex(data, 0);
    f = (ThemeFont *)calloc(1, sizeof(*f));
    if (!f || offset < 0 || !stbtt_InitFont(&f->info, data, offset)) {
        free(f);
        free(data);
        return 0;
    }
    f->data = data;
    f->size = size;
    f->id = ++g_font_ids;
    g_font_bytes += size;
    return f;
}

void themefont_free(ThemeFont *f) {
    int i;
    if (!f) return;
    /* Its glyphs stay in the atlas until it starts again; they are never found again (another id). */
    for (i = 0; i < g_glyph_n; i++) {
        if (g_glyphs[i].font == f->id) g_glyphs[i].used = 0;
    }
    g_font_bytes -= f->size;
    free(f->data);
    free(f);
}

void themefont_reset(void) {
    int i;
    for (i = 0; i < g_page_n; i++) {
        if (g_pages[i].tex) glview_free_tex(g_pages[i].tex);
        free(g_pages[i].rgba);
    }
    memset(g_pages, 0, sizeof(g_pages));
    g_page_n = 0;
    g_glyph_n = 0;
}

unsigned themefont_bytes(void) {
    return (unsigned)(g_font_bytes + (size_t)g_page_n * PAGE_SIDE * PAGE_SIDE * 4u * 2u + (g_glyphs ? GLYPH_SLOTS * sizeof(Glyph) : 0));
}

static float font_scale(ThemeFont *f, float size) {
    return stbtt_ScaleForMappingEmToPixels(&f->info, size);
}

void themefont_metrics(ThemeFont *f, float size, float *ascent, float *line_h) {
    int a, d, g;
    float s;
    if (!f) {
        *ascent = size * 0.8f;
        *line_h = size * 1.2f;
        return;
    }
    stbtt_GetFontVMetrics(&f->info, &a, &d, &g);
    s = font_scale(f, size);
    *ascent = (float)a * s;
    *line_h = (float)(a - d + g) * s;
}

int themefont_has(ThemeFont *f, unsigned cp) {
    return f && stbtt_FindGlyphIndex(&f->info, (int)cp) != 0;
}

/* A place of w x h in a page (a shelf), its page; -1 when the atlas is full. */
static int atlas_place(int w, int h, int *x, int *y) {
    int i;
    if (w > PAGE_SIDE || h > PAGE_SIDE) return -1;
    for (i = 0; i <= g_page_n && i < PAGES; i++) {
        Page *p = &g_pages[i];
        if (i == g_page_n) {
            p->rgba = (uint8_t *)calloc((size_t)PAGE_SIDE * PAGE_SIDE, 4);
            if (!p->rgba) return -1;
            g_page_n++;
        }
        if (p->x + w > PAGE_SIDE) {
            p->shelf_y += p->shelf_h;
            p->shelf_h = 0;
            p->x = 0;
        }
        if (p->shelf_y + h > PAGE_SIDE) continue;
        *x = p->x;
        *y = p->shelf_y;
        p->x += w;
        if (h > p->shelf_h) p->shelf_h = h;
        return i;
    }
    return -1;
}

static Glyph *glyph_get(ThemeFont *f, int size, unsigned cp) {
    int i, gx = 0, gy = 0, x0, y0, x1, y1, w, h, page, adv, lsb, glyph;
    float s;
    Glyph *g;
    uint8_t *mono;
    if (!g_glyphs && (g_glyphs = (Glyph *)calloc(GLYPH_SLOTS, sizeof(Glyph))) == 0) return 0;
    for (i = 0; i < g_glyph_n; i++) {
        g = &g_glyphs[i];
        if (g->used && g->cp == cp && g->size == size && g->font == f->id) return g;
    }
    if (g_glyph_n >= GLYPH_SLOTS) themefont_reset();
    glyph = stbtt_FindGlyphIndex(&f->info, (int)cp);
    s = font_scale(f, (float)size);
    stbtt_GetGlyphHMetrics(&f->info, glyph, &adv, &lsb);
    stbtt_GetGlyphBitmapBox(&f->info, glyph, s, s, &x0, &y0, &x1, &y1);
    w = x1 - x0;
    h = y1 - y0;
    page = -1;
    if (w > 0 && h > 0) {
        page = atlas_place(w + 1, h + 1, &gx, &gy);
        if (page < 0) {
            /* Full: the atlas starts again (the glyphs of this frame drawn so far keep their quads). */
            themefont_reset();
            page = atlas_place(w + 1, h + 1, &gx, &gy);
            if (page < 0) return 0;
        }
    }
    g = &g_glyphs[g_glyph_n++];
    memset(g, 0, sizeof(*g));
    g->font = f->id;
    g->size = size;
    g->cp = cp;
    g->page = (short)page;
    g->x = (short)gx;
    g->y = (short)gy;
    g->w = (short)w;
    g->h = (short)h;
    g->xoff = (short)x0;
    g->yoff = (short)y0;
    g->advance = (float)adv * s;
    g->used = 1;
    if (page >= 0 && (mono = (uint8_t *)malloc((size_t)w * (size_t)h)) != 0) {
        Page *p = &g_pages[page];
        int r, c;
        stbtt_MakeGlyphBitmap(&f->info, mono, w, h, w, s, s, glyph);
        for (r = 0; r < h; r++) {
            uint8_t *dst = p->rgba + ((size_t)(gy + r) * PAGE_SIDE + (size_t)gx) * 4;
            for (c = 0; c < w; c++) {
                dst[c * 4 + 0] = 255;
                dst[c * 4 + 1] = 255;
                dst[c * 4 + 2] = 255;
                dst[c * 4 + 3] = mono[r * w + c];
            }
        }
        free(mono);
        p->dirty = 1;
    }
    return g;
}

static unsigned page_tex(int page) {
    Page *p = &g_pages[page];
    if (p->dirty || !p->tex) {
        int was = glview_mem_category(GLM_UI);
        if (p->tex) glview_free_tex(p->tex);
        p->tex = glview_upload_rgba(p->rgba, PAGE_SIDE, PAGE_SIDE, 0).tex;
        glview_mem_category(was);
        p->dirty = 0;
    }
    return p->tex;
}

float themefont_width(ThemeFont *f, float size, const char *utf8, int *lines) {
    const char *p = utf8 ? utf8 : "";
    float w = 0.0f, best = 0.0f, s;
    unsigned cp, prev = 0;
    int n = 1;
    if (!f) return (float)strlen(p) * size * 0.5f;
    s = font_scale(f, size);
    while ((cp = utf8_next(&p)) != 0) {
        int adv, lsb;
        if (cp == '\n') {
            if (!lines) break;
            if (w > best) best = w;
            w = 0.0f;
            prev = 0;
            n++;
            continue;
        }
        stbtt_GetCodepointHMetrics(&f->info, (int)cp, &adv, &lsb);
        if (prev) w += (float)stbtt_GetCodepointKernAdvance(&f->info, (int)prev, (int)cp) * s;
        w += (float)adv * s;
        prev = cp;
    }
    if (w > best) best = w;
    if (lines) *lines = n;
    return best;
}

void themefont_draw(ThemeFont *f, float size, float x, float y, unsigned color, const char *utf8) {
    const char *p = utf8 ? utf8 : "";
    float ascent, line_h, pen, s;
    int px = (int)(size + 0.5f);
    unsigned cp, prev = 0;
    if (!f || px < 1) return;
    themefont_metrics(f, (float)px, &ascent, &line_h);
    s = font_scale(f, (float)px);
    pen = x;
    y = floorf(y + ascent + 0.5f);
    while ((cp = utf8_next(&p)) != 0) {
        Glyph *g;
        if (cp == '\n') {
            pen = x;
            y += floorf(line_h + 0.5f);
            prev = 0;
            continue;
        }
        if (prev) pen += (float)stbtt_GetCodepointKernAdvance(&f->info, (int)prev, (int)cp) * s;
        prev = cp;
        g = glyph_get(f, px, cp);
        if (!g) continue;
        if (g->page >= 0 && g->w > 0) {
            unsigned tex = page_tex(g->page);
            float gx = floorf(pen + 0.5f) + (float)g->xoff, gy = y + (float)g->yoff;
            if (tex)
                glview_draw_sub(tex, gx, gy, (float)g->w, (float)g->h, (float)g->x / PAGE_SIDE, (float)g->y / PAGE_SIDE,
                                (float)(g->x + g->w) / PAGE_SIDE, (float)(g->y + g->h) / PAGE_SIDE, color);
        }
        pen += g->advance;
    }
}
