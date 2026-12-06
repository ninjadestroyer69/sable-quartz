/* SPDX-License-Identifier: GPL-3.0-or-later */
/* Menu themes: the interface a theme's Lua scripts call (docs/MODDING_THEMES.md, "The interface"): gfx (2D drawing,
   pictures, text), car (the 3D car), ui (the page's model and its actions), game (what the game knows), lang (the
   game's dictionary, the theme's texts), sys (the screen, the clock, the theme's files). Every action goes through the
   main loop's functions (ThemeHost) and apps.c's, the ones the OSC pages use; every drawing through glview.h. */
#include "theme_int.h"

#include "ai.h"
#include "apps.h"
#include "career.h"
#include "credits.h"
#include "common.h"
#include "controls.h"
#include "display.h"
#include "drone.h"
#include "fsutil.h"
#include "garage.h"
#include "glview.h"
#include "image.h"
#include "lang.h"
#include "loadbar.h"
#include "nav.h"
#include "physics.h"
#include "plat.h"
#include "port.h"
#include "porttext.h"
#include "race.h"
#include "replay.h"
#include "results.h"
#include "rfm.h"
#include "settings.h"
#include "spin.h"
#include "textinput.h"
#include "themefont.h"
#include "themestore.h"
#include "ui.h"
#include "weather_fx.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

/* The smallest text a theme draws (docs/MODDING_THEMES.md, "Screen classes"): below it, lists scroll. */
#define TEXT_MIN_PX 11.0f

/* A host's call within a theme's call: its time is not the theme's (a press may load a series). */
#define HOST(expr)                                                                                                     \
    do {                                                                                                               \
        uint64_t host_t0_ = thread_now_us();                                                                           \
        expr;                                                                                                          \
        if (g_theme.call_start) g_theme.call_start += thread_now_us() - host_t0_;                                     \
    } while (0)

/* ---- code page 850 and UTF-8 ---- */

void cp850_to_utf8(const char *in, char *out, size_t cap) {
    size_t n = 0;
    const unsigned char *p = (const unsigned char *)(in ? in : "");
    if (!cap) return;
    for (; *p && n + 4 < cap; p++) {
        unsigned u = *p < 128 ? *p : cp850_to_unicode(*p);
        n += (size_t)utf8_put(u ? u : '?', out + n);
    }
    out[n] = 0;
}

void utf8_to_cp850(const char *in, char *out, size_t cap) {
    size_t n = 0;
    const char *p = in ? in : "";
    unsigned cp;
    if (!cap) return;
    while (n + 1 < cap && (cp = utf8_next(&p)) != 0) {
        int b = cp < 128 ? (int)cp : cp850_from_unicode(cp);
        out[n++] = (char)(b ? b : '?');
    }
    out[n] = 0;
}

/* Every text the pages' model and the game's readers hand a theme passes here (the widgets' captions, the texts their
   own drawing writes, tooltips, labels, the message line, names): translate 1 where the model translates through the
   game's dictionary (lang_tr), 0 for a text the page already shows as it is (a widget's drawing, its caption). One place
   for a later translation of the port's own texts. */
const char *theme_text_tr(const char *text, int translate) {
    /* the game's dictionary where the model translated, then the port's own texts in the game's language (porttext.h;
       one of them only when it matches exactly, ~Translated Port Texts) */
    return port_ui_tr(translate ? lang_tr(text) : text);
}

static void push_cp850(lua_State *L, const char *s) {
    char buf[1024];
    cp850_to_utf8(s, buf, sizeof(buf));
    lua_pushstring(L, buf);
}

/* The theme's text for key (its language's file, "key = text"): the start of the text, its end in *end; 0: none. */
static const char *theme_text_find(const char *key, const char **end) {
    size_t kl = strlen(key);
    const char *p = g_theme.texts;
    while (p && *p) {
        const char *e = strchr(p, '\n');
        size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n > kl && strncmp(p, key, kl) == 0) {
            const char *q = p + kl;
            while (q < p + n && (*q == ' ' || *q == '\t')) q++;
            if (q < p + n && *q == '=') {
                const char *v = q + 1, *ve = p + n;
                while (v < ve && (*v == ' ' || *v == '\t')) v++;
                while (ve > v && (ve[-1] == '\r' || ve[-1] == ' ')) ve--;
                *end = ve;
                return v;
            }
        }
        p = e ? e + 1 : 0;
    }
    return 0;
}

/* A game's text the dictionaries left in English, in the theme's words: its "game.<text>" (the text trimmed, as the
   game writes it, e.g. "game.RACE WEEKEND = Závodní víkend") when the game's language is not English and the text is
   plain ASCII. The Czech and Spanish dictionaries have no entry for the navigation bar ("  PLAYER", "  RACE WEEKEND"...):
   the game's own menus show those in English, a theme in its words. UTF-8 into out; 0: the theme has none. */
static int theme_game_word(const char *text, char *out, size_t cap) {
    char key[136];
    const char *s = text ? text : "", *f = lang_file(), *v, *e;
    size_t n, k;
    if (!g_theme.texts || cap == 0 || !f[0] || strncasecmp(f, "English", 7) == 0) return 0;
    while (*s == ' ' || *s == '\t') s++;
    n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n')) n--;
    if (n == 0 || n > 120) return 0;
    for (k = 0; k < n; k++)
        if ((unsigned char)s[k] >= 128 || s[k] == '=') return 0;
    snprintf(key, sizeof(key), "game.%.*s", (int)n, s);
    if ((v = theme_text_find(key, &e)) == 0) return 0;
    n = (size_t)(e - v);
    if (n >= cap) n = cap - 1;
    memcpy(out, v, n);
    out[n] = 0;
    return 1;
}

/* A game's text as a theme receives it (theme_text_tr, then the theme's word where the game's stayed English), UTF-8. */
static void game_text_utf8(const char *text, int translate, char *out, size_t cap) {
    const char *t = theme_text_tr(text, translate);
    if (!theme_game_word(t, out, cap)) cp850_to_utf8(t, out, cap);
}

static void push_game_text(lua_State *L, const char *text, int translate) {
    char buf[1024];
    game_text_utf8(text, translate, buf, sizeof(buf));
    lua_pushstring(L, buf);
}

/* A text already through theme_text_tr (cp850), with the theme's word where it stayed English. */
static void push_game_cp850(lua_State *L, const char *cp) {
    char buf[1024];
    if (!theme_game_word(cp, buf, sizeof(buf))) cp850_to_utf8(cp, buf, sizeof(buf));
    lua_pushstring(L, buf);
}

/* Capitals that keep their accents (Latin-1, Latin Extended-A, Greek and Cyrillic's basic letters): string.upper of Lua
   knows the ASCII letters only. */
static unsigned upper_cp(unsigned c) {
    if (c >= 'a' && c <= 'z') return c - 32;
    if (c == 0xB5) return 0x39C;
    if (c >= 0xE0 && c <= 0xFE && c != 0xF7) return c - 32;
    if (c == 0xFF) return 0x178;
    if (c >= 0x100 && c <= 0x137 && (c & 1)) return c - 1;
    if (c >= 0x139 && c <= 0x148 && !(c & 1)) return c - 1;
    if (c >= 0x14A && c <= 0x177 && (c & 1)) return c - 1;
    if (c >= 0x179 && c <= 0x17E && !(c & 1)) return c - 1;
    if (c == 0x17F) return 'S';
    if (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2) return c - 32;
    if (c >= 0x430 && c <= 0x44F) return c - 32;
    if (c >= 0x450 && c <= 0x45F) return c - 80;
    return c;
}

/* ---- colours ---- */

static unsigned check_color(lua_State *L, int idx, unsigned def) {
    if (lua_isnoneornil(L, idx)) return def;
    if (lua_type(L, idx) == LUA_TSTRING) {
        const char *s = lua_tostring(L, idx);
        unsigned v = 0, n = 0;
        if (*s == '#') s++;
        for (; *s && n < 8; s++, n++) {
            int d = *s >= '0' && *s <= '9' ? *s - '0' : *s >= 'a' && *s <= 'f' ? *s - 'a' + 10 : *s >= 'A' && *s <= 'F' ? *s - 'A' + 10 : -1;
            if (d < 0) luaL_argerror(L, idx, "a colour is \"#RRGGBB\" or \"#RRGGBBAA\"");
            v = (v << 4) | (unsigned)d;
        }
        if (n == 6) return RGBA8(v >> 16, v >> 8, v, 255);
        if (n == 8) return RGBA8(v >> 24, v >> 16, v >> 8, v);
        luaL_argerror(L, idx, "a colour is \"#RRGGBB\" or \"#RRGGBBAA\"");
    }
    return (unsigned)luaL_checkinteger(L, idx);
}

static int l_rgba(lua_State *L) {
    int r = (int)luaL_checknumber(L, 1), g = (int)luaL_checknumber(L, 2), b = (int)luaL_checknumber(L, 3);
    int a = (int)luaL_optnumber(L, 4, 255);
    lua_pushinteger(L, (lua_Integer)RGBA8(r, g, b, a));
    return 1;
}

/* gfx.alpha(colour, a): the colour with its alpha times a (0..1). */
static int l_alpha(lua_State *L) {
    unsigned c = check_color(L, 1, 0xFFFFFFFFu);
    float a = (float)luaL_checknumber(L, 2);
    unsigned al = (unsigned)((float)(c >> 24) * (a < 0 ? 0 : a > 1 ? 1 : a) + 0.5f);
    lua_pushinteger(L, (lua_Integer)((c & 0x00FFFFFFu) | (al << 24)));
    return 1;
}

/* ---- pictures of the theme (PNG, TGA, BMP, JPEG, DDS), kept while they are used ---- */

#define IMAGES 64
static struct {
    char rel[160];
    unsigned tex;
    int w, h, ok;
    unsigned stamp;
} g_img[IMAGES];
static unsigned g_img_stamp;

static int image_slot(const char *rel) {
    int i, slot = 0;
    for (i = 0; i < IMAGES; i++) {
        if (g_img[i].rel[0] && strcmp(g_img[i].rel, rel) == 0) {
            g_img[i].stamp = ++g_img_stamp;
            return i;
        }
        if (g_img[i].stamp < g_img[slot].stamp) slot = i;
    }
    if (g_img[slot].tex) glview_free_tex(g_img[slot].tex);
    memset(&g_img[slot], 0, sizeof(g_img[slot]));
    str_copy(g_img[slot].rel, sizeof(g_img[slot].rel), rel);
    g_img[slot].stamp = ++g_img_stamp;
    {
        char path[600];
        uint8_t *data = 0;
        size_t size = 0;
        Image im;
        memset(&im, 0, sizeof(im));
        if (theme_path(rel, path, sizeof(path)) && read_file(path, &data, &size) && image_decode_plain(path, data, size, &im)) {
            int was = glview_mem_category(GLM_UI);
            g_img[slot].tex = glview_upload_rgba(im.rgba, im.width, im.height, 0).tex;
            glview_mem_category(was);
            g_img[slot].w = im.width;
            g_img[slot].h = im.height;
            g_img[slot].ok = g_img[slot].tex != 0;
            image_free(&im);
        } else if (data) {
            theme_logf("theme: %s: the picture %s cannot be read", g_theme.name, rel);
        }
        free(data);
    }
    return slot;
}

/* Gradients: a 2 x 2 texture per pair of colours, its texels' middles stretched over the rectangle (bilinear). */
#define GRADIENTS 48
static struct {
    unsigned a, b, tex, stamp;
    int vertical;
} g_grad[GRADIENTS];
static unsigned g_grad_stamp;

static unsigned gradient_tex(unsigned a, unsigned b, int vertical) {
    int i, slot = 0;
    uint8_t px[16];
    for (i = 0; i < GRADIENTS; i++) {
        if (g_grad[i].tex && g_grad[i].a == a && g_grad[i].b == b && g_grad[i].vertical == vertical) {
            g_grad[i].stamp = ++g_grad_stamp;
            return g_grad[i].tex;
        }
        if (g_grad[i].stamp < g_grad[slot].stamp) slot = i;
    }
    if (g_grad[slot].tex) glview_free_tex(g_grad[slot].tex);
    for (i = 0; i < 4; i++) {
        unsigned c = vertical ? (i < 2 ? a : b) : ((i & 1) ? b : a);
        memcpy(px + i * 4, &c, 4);
    }
    {
        int was = glview_mem_category(GLM_UI);
        g_grad[slot].tex = glview_upload_rgba(px, 2, 2, 0).tex;
        glview_mem_category(was);
    }
    g_grad[slot].a = a;
    g_grad[slot].b = b;
    g_grad[slot].vertical = vertical;
    g_grad[slot].stamp = ++g_grad_stamp;
    return g_grad[slot].tex;
}

/* ---- fonts ---- */

#define FONTS 16
static struct {
    char rel[128];
    ThemeFont *f;
} g_fonts[FONTS];

static ThemeFont *font_of(lua_State *L, const char *name) {
    int i, free_slot = -1;
    char path[600];
    for (i = 0; i < FONTS; i++) {
        if (g_fonts[i].f && strcmp(g_fonts[i].rel, name) == 0) return g_fonts[i].f;
        if (!g_fonts[i].f && free_slot < 0) free_slot = i;
    }
    if (free_slot < 0) luaL_error(L, "more than %d fonts", FONTS);
    if (!theme_path(name, path, sizeof(path))) luaL_error(L, "the font \"%s\" is no file of the theme", name);
    g_fonts[free_slot].f = themefont_load(path);
    if (!g_fonts[free_slot].f) luaL_error(L, "the font \"%s\" cannot be read (a TrueType file of the theme)", name);
    str_copy(g_fonts[free_slot].rel, sizeof(g_fonts[free_slot].rel), name);
    return g_fonts[free_slot].f;
}

/* A text in a font: "game:<OptionsFont>" a menu font of the game (its bytes in the code page 850), else a font file of
   the theme. Its width; *h its line's height; drawn when draw. */
static float text_run(lua_State *L, const char *font, float size, float x, float y, unsigned color, const char *utf8, int draw, float *h,
                      int *lines) {
    if (strncmp(font, "game:", 5) == 0) {
        char cp[1024];
        float cell = 0.0f, w, scale;
        utf8_to_cp850(utf8, cp, sizeof(cp));
        ui_font_px(font + 5, 0, 0, 1.0f, 0, "Ag", 0, &cell);
        scale = cell > 0.0f ? size / cell : 1.0f;
        w = ui_font_px(font + 5, x, y, scale, color, cp, draw, h);
        if (lines) *lines = 1;
        return w;
    } else {
        ThemeFont *f = font_of(L, font);
        float asc, lh, w;
        int n = 1;
        themefont_metrics(f, size, &asc, &lh);
        w = themefont_width(f, size, utf8, &n);
        if (h) *h = lh * (float)n;
        if (lines) *lines = n;
        if (draw) themefont_draw(f, size, x, y, color, utf8);
        return w;
    }
}

/* ---- gfx ---- */

static int l_rect(lua_State *L) {
    float x = (float)luaL_checknumber(L, 1), y = (float)luaL_checknumber(L, 2), w = (float)luaL_checknumber(L, 3),
          h = (float)luaL_checknumber(L, 4);
    if (w > 0 && h > 0) glview_rect(x, y, w, h, check_color(L, 5, 0xFFFFFFFFu));
    return 0;
}

static int l_gradient(lua_State *L) {
    float x = (float)luaL_checknumber(L, 1), y = (float)luaL_checknumber(L, 2), w = (float)luaL_checknumber(L, 3),
          h = (float)luaL_checknumber(L, 4);
    unsigned a = check_color(L, 5, 0xFFFFFFFFu), b = check_color(L, 6, 0xFFFFFFFFu);
    int vertical = lua_isnoneornil(L, 7) ? 1 : lua_toboolean(L, 7);
    unsigned tex;
    if (w <= 0 || h <= 0) return 0;
    tex = gradient_tex(a, b, vertical);
    if (tex) glview_draw_sub(tex, x, y, w, h, 0.25f, 0.25f, 0.75f, 0.75f, 0xFFFFFFFFu);
    return 0;
}

/* gfx.poly({x1, y1, x2, y2, ...}, colour): a convex polygon (a fan of quads). */
static int l_poly(lua_State *L) {
    float pts[64];
    int n, i, k;
    unsigned c = check_color(L, 2, 0xFFFFFFFFu);
    luaL_checktype(L, 1, LUA_TTABLE);
    n = (int)lua_rawlen(L, 1);
    if (n > 64) n = 64;
    for (i = 0; i < n; i++) {
        lua_rawgeti(L, 1, i + 1);
        pts[i] = (float)lua_tonumber(L, -1);
        lua_pop(L, 1);
    }
    n /= 2;
    for (k = 1; k + 1 < n; k += 2) {
        float q[8];
        int c3 = k + 2 < n ? k + 2 : k + 1;
        q[0] = pts[0], q[1] = pts[1];
        q[2] = pts[k * 2], q[3] = pts[k * 2 + 1];
        q[4] = pts[(k + 1) * 2], q[5] = pts[(k + 1) * 2 + 1];
        q[6] = pts[c3 * 2], q[7] = pts[c3 * 2 + 1];
        glview_draw_quad_flat(q, c);
    }
    return 0;
}

static int l_line(lua_State *L) {
    float x0 = (float)luaL_checknumber(L, 1), y0 = (float)luaL_checknumber(L, 2), x1 = (float)luaL_checknumber(L, 3),
          y1 = (float)luaL_checknumber(L, 4), w = (float)luaL_optnumber(L, 5, 1.0);
    unsigned c = check_color(L, 6, 0xFFFFFFFFu);
    float dx = x1 - x0, dy = y1 - y0, len = sqrtf(dx * dx + dy * dy), q[8], nx, ny;
    if (len <= 0.0f) return 0;
    nx = -dy / len * w * 0.5f;
    ny = dx / len * w * 0.5f;
    q[0] = x0 + nx, q[1] = y0 + ny, q[2] = x1 + nx, q[3] = y1 + ny;
    q[4] = x1 - nx, q[5] = y1 - ny, q[6] = x0 - nx, q[7] = y0 - ny;
    glview_draw_quad_flat(q, c);
    return 0;
}

/* gfx.image(file, x, y, w, h [, colour [, u0, v0, u1, v1]]): a picture of the theme; w, h nil its own size. */
static int l_image(lua_State *L) {
    const char *rel = luaL_checkstring(L, 1);
    float x = (float)luaL_checknumber(L, 2), y = (float)luaL_checknumber(L, 3);
    int i;
    HOST(i = image_slot(rel));
    if (g_img[i].ok) {
        float w = (float)luaL_optnumber(L, 4, g_img[i].w), h = (float)luaL_optnumber(L, 5, g_img[i].h);
        unsigned c = check_color(L, 6, 0xFFFFFFFFu);
        float u0 = (float)luaL_optnumber(L, 7, 0), v0 = (float)luaL_optnumber(L, 8, 0), u1 = (float)luaL_optnumber(L, 9, 1),
              v1 = (float)luaL_optnumber(L, 10, 1);
        if (w > 0 && h > 0) glview_draw_sub(g_img[i].tex, x, y, w, h, u0, v0, u1, v1, c);
    }
    lua_pushboolean(L, g_img[i].ok);
    return 1;
}

static int l_image_size(lua_State *L) {
    int i;
    HOST(i = image_slot(luaL_checkstring(L, 1)));
    if (!g_img[i].ok) return 0;
    lua_pushinteger(L, g_img[i].w);
    lua_pushinteger(L, g_img[i].h);
    return 2;
}

/* gfx.game_image(name, x, y, w, h [, colour]): a picture of the game's menus (a MAS image of UIData by its name), or a
   file of the game's folders a widget of the page shows (its path as ui.page() gives it in images). */
static int l_game_image(lua_State *L) {
    const char *name = luaL_checkstring(L, 1);
    float x = (float)luaL_checknumber(L, 2), y = (float)luaL_checknumber(L, 3), w = (float)luaL_checknumber(L, 4),
          h = (float)luaL_checknumber(L, 5);
    unsigned c = check_color(L, 6, 0xFFFFFFFFu);
    int ok;
    if (strchr(name, '/') || strchr(name, '\\')) HOST(ok = ui_picture_px(name, x, y, w, h, c, 0, 0));
    else HOST(ok = ui_surface_px(name, x, y, w, h, c));
    lua_pushboolean(L, ok);
    return 1;
}

static int l_clip(lua_State *L) {
    glview_clip((float)luaL_checknumber(L, 1), (float)luaL_checknumber(L, 2), (float)luaL_checknumber(L, 3), (float)luaL_checknumber(L, 4));
    return 0;
}

static int l_unclip(lua_State *L) {
    (void)L;
    glview_unclip();
    return 0;
}

static float text_size(lua_State *L, int idx) {
    float s = (float)luaL_checknumber(L, idx);
    return s < TEXT_MIN_PX ? TEXT_MIN_PX : s;
}

/* gfx.text(font, size, x, y, text [, colour [, align [, w]]]): align "left" (x the left), "center" or "right" (in the box
   x .. x + w when w is given, else about x or ending at x). Its width. */
static int l_text(lua_State *L) {
    const char *font = luaL_checkstring(L, 1);
    float size = text_size(L, 2), x = (float)luaL_checknumber(L, 3), y = (float)luaL_checknumber(L, 4);
    const char *text = luaL_checkstring(L, 5);
    unsigned c = check_color(L, 6, 0xFFFFFFFFu);
    const char *align = luaL_optstring(L, 7, "left");
    float w = 0.0f, h;
    if (align[0] == 'c' || align[0] == 'r') {
        float box = (float)luaL_optnumber(L, 8, 0);
        w = text_run(L, font, size, 0, 0, c, text, 0, &h, 0);
        if (align[0] == 'c') x = box > 0 ? x + (box - w) * 0.5f : x - w * 0.5f;
        else x = box > 0 ? x + box - w : x - w;
    }
    w = text_run(L, font, size, floorf(x + 0.5f), floorf(y + 0.5f), c, text, 1, &h, 0);
    lua_pushnumber(L, w);
    return 1;
}

/* gfx.measure(font, size, text): width, height (its lines'), lines. */
static int l_measure(lua_State *L) {
    float h = 0.0f, w;
    int lines = 1;
    w = text_run(L, luaL_checkstring(L, 1), text_size(L, 2), 0, 0, 0, luaL_checkstring(L, 3), 0, &h, &lines);
    lua_pushnumber(L, w);
    lua_pushnumber(L, h);
    lua_pushinteger(L, lines);
    return 3;
}

/* gfx.fit(font, size, text, w): the text cut with "…" to fit w (whole when it fits). */
static int l_fit(lua_State *L) {
    const char *font = luaL_checkstring(L, 1);
    float size = text_size(L, 2), w = (float)luaL_checknumber(L, 4), h;
    const char *text = luaL_checkstring(L, 3);
    char buf[1024];
    size_t n;
    if (text_run(L, font, size, 0, 0, 0, text, 0, &h, 0) <= w) {
        lua_pushvalue(L, 3);
        return 1;
    }
    str_copy(buf, sizeof(buf) - 4, text);
    n = strlen(buf);
    while (n > 0) {
        do {
            n--;
        } while (n > 0 && ((unsigned char)buf[n] & 0xC0) == 0x80);
        memcpy(buf + n, "\xE2\x80\xA6", 4);
        if (text_run(L, font, size, 0, 0, 0, buf, 0, &h, 0) <= w) break;
    }
    lua_pushstring(L, buf);
    return 1;
}

/* gfx.has(font, text): every character of the text has a glyph in the font (a theme checks its languages). */
static int l_has(lua_State *L) {
    const char *font = luaL_checkstring(L, 1), *p = luaL_checkstring(L, 2);
    unsigned cp;
    int ok = 1;
    if (strncmp(font, "game:", 5) == 0) {
        while (ok && (cp = utf8_next(&p)) != 0) ok = cp < 128 || cp850_from_unicode(cp) != 0;
    } else {
        ThemeFont *f = font_of(L, font);
        while (ok && (cp = utf8_next(&p)) != 0) ok = cp == ' ' || cp == '\n' || themefont_has(f, cp);
    }
    lua_pushboolean(L, ok);
    return 1;
}

/* gfx.view(x, y, w, h): the session's 3D view the monitor shows (its camera), in that rectangle. */
static int l_view(lua_State *L) {
    float x = (float)luaL_checknumber(L, 1), y = (float)luaL_checknumber(L, 2), w = (float)luaL_checknumber(L, 3),
          h = (float)luaL_checknumber(L, 4);
    if (!race_active() || w < 8 || h < 8) {
        lua_pushboolean(L, 0);
        return 1;
    }
    HOST(race_draw(x, y, w, h, 1));
    {
        float bar = race_monitor_letterbox() * 0.1f * h;
        if (bar > 0) {
            glview_rect(x, y, w, bar, RGBA8(0, 0, 0, 255));
            glview_rect(x, y + h - bar, w, bar, RGBA8(0, 0, 0, 255));
        }
    }
    drone_draw();
    lua_pushboolean(L, 1);
    return 1;
}

/* gfx.loading_picture(x, y, w, h [, "cover" | "contain"]): the track's loading picture while a load shows. */
static int l_loading_picture(lua_State *L) {
    float x = (float)luaL_checknumber(L, 1), y = (float)luaL_checknumber(L, 2), w = (float)luaL_checknumber(L, 3),
          h = (float)luaL_checknumber(L, 4);
    const char *fit = luaL_optstring(L, 5, "cover");
    unsigned tex;
    int iw, ih;
    if (!loadbar_picture(&tex, &iw, &ih) || iw <= 0 || ih <= 0 || w <= 0 || h <= 0) {
        lua_pushboolean(L, 0);
        return 1;
    }
    {
        float sx = w / (float)iw, sy = h / (float)ih, s = fit[0] == 'c' && fit[1] == 'o' && fit[2] == 'n' ? (sx < sy ? sx : sy) : (sx > sy ? sx : sy);
        float dw = (float)iw * s, dh = (float)ih * s;
        glview_clip(x, y, w, h);
        glview_draw_sub(tex, x + (w - dw) * 0.5f, y + (h - dh) * 0.5f, dw, dh, 0, 0, 1, 1, 0xFFFFFFFFu);
        glview_unclip();
    }
    lua_pushboolean(L, 1);
    return 1;
}

/* ---- the screen ---- */

void theme_api_push_screen(lua_State *L) {
    float w = (float)g_theme.sw, h = (float)g_theme.sh, ratio = h > 0 ? w / h : 1.0f;
    float sx = 0, sw = w, s;
    int screens = (int)port_value(PORT_THEME_SCREENS);
    const char *cls;
    if (screens != 1 && screens != 3) screens = ratio >= 4.2f ? 3 : 1;
    if (screens == 3) cls = "triple";
    else if (ratio < 1.0f) cls = "stacked";
    else if (ratio < 1.55f) cls = "compact";
    else if (ratio < 1.95f) cls = "standard";
    else if (ratio < 2.7f) cls = "wide";
    else cls = "ultrawide";
    /* The zone the interface lives in: the screen, the middle one of three, at most 2.4 x H wide (very wide). */
    if (screens == 3) {
        sw = w / 3.0f;
        sx = sw;
    } else if (ratio >= 2.7f && w > 2.4f * h) {
        sw = floorf(2.4f * h);
        sx = floorf((w - sw) * 0.5f);
    }
    s = h / 900.0f < sw / 1200.0f ? h / 900.0f : sw / 1200.0f;
    lua_createtable(L, 0, 10);
    lua_pushinteger(L, (lua_Integer)w);
    lua_setfield(L, -2, "w");
    lua_pushinteger(L, (lua_Integer)h);
    lua_setfield(L, -2, "h");
    lua_pushnumber(L, ratio);
    lua_setfield(L, -2, "ratio");
    lua_pushnumber(L, s);
    lua_setfield(L, -2, "s");
    lua_pushstring(L, cls);
    lua_setfield(L, -2, "class");
    lua_pushinteger(L, screens);
    lua_setfield(L, -2, "screens");
    lua_createtable(L, 0, 4);
    lua_pushnumber(L, sx);
    lua_setfield(L, -2, "x");
    lua_pushnumber(L, 0);
    lua_setfield(L, -2, "y");
    lua_pushnumber(L, sw);
    lua_setfield(L, -2, "w");
    lua_pushnumber(L, h);
    lua_setfield(L, -2, "h");
    lua_setfield(L, -2, "safe");
    lua_pushstring(L, plat_id() == PLAT_VITA ? "vita" : "pc");
    lua_setfield(L, -2, "platform");
}

static int l_screen(lua_State *L) {
    theme_api_push_screen(L);
    return 1;
}

/* ---- the page's model ---- */

typedef struct Item {
    const Gizmo *g;
    int type, state, w, h;
    int layer;  /* a widget of the page's layer (not of the page) */
    int under;  /* of the page under a modal one (drawn, never pressed) */
} Item;

static Item *g_items;
static int g_item_n, g_item_cap;
static unsigned g_model_frame = ~0u;
/* The regions the theme declared (ui.region): this frame's and the last whole frame's. */
typedef struct Region {
    int id;
    float x, y, w, h;
    char tag[16]; /* a theme's own button named for the tests ("go", "drive", "leave", "exit"), id 0 */
} Region;
static Region *g_reg[2];
static int g_reg_n[2], g_reg_cap[2];
static int g_car_drawn, g_car_drawn_last;

static const char *const k_types[THEME_W_TYPES] = {"text",     "button", "list", "spinner", "slider", "check",    "toggle",
                                                   "textbox",  "picture", "showroom", "view", "video", "timeline", "navbar"};

void theme_api_frame(void) {
    Region *t = g_reg[1];
    int cap = g_reg_cap[1];
    /* The regions of the frame drawn become the last whole frame's. */
    g_reg[1] = g_reg[0];
    g_reg_n[1] = g_reg_n[0];
    g_reg_cap[1] = g_reg_cap[0];
    g_reg[0] = t;
    g_reg_cap[0] = cap;
    g_reg_n[0] = 0;
    g_car_drawn_last = g_car_drawn;
    g_car_drawn = 0;
}

static void add_item(const Gizmo *g, int layer, int under, int navbar) {
    Item it;
    memset(&it, 0, sizeof(it));
    it.g = g;
    it.layer = layer;
    it.under = under;
    if (navbar) {
        it.type = THEME_W_NAVBAR;
    } else if (!g_theme.host->widget(g, &it.type, &it.w, &it.h, &it.state)) {
        return;
    }
    if (g_item_n == g_item_cap) {
        g_item_cap = g_item_cap ? g_item_cap * 2 : 128;
        g_items = (Item *)xrealloc(g_items, (size_t)g_item_cap * sizeof(*g_items));
    }
    g_items[g_item_n++] = it;
}

static void add_page(const Layer *layer, const Page *page, int under) {
    int i;
    if (!page) return;
    for (i = 0; i < page->gizmo_count; i++) add_item(&page->gizmos[i], 0, under, 0);
    if (!layer) return;
    for (i = 0; i < layer->gizmo_count; i++) add_item(&layer->gizmos[i], 1, under, 0);
    if (layer->has_navbar) add_item((const Gizmo *)&layer->navbar, 1, under, 1);
}

static void model_build(void) {
    Layer *under_layer = 0;
    const Page *under;
    if (g_model_frame == g_theme.frame) return;
    g_model_frame = g_theme.frame;
    g_item_n = 0;
    under = nav_under(&under_layer);
    HOST(add_page(nav_layer(), nav_page(), 0); if (under) add_page(under_layer, under, 1));
}

/* The model's widget of an id (1-based), 0 when it is gone (another page since) or one of the page under a modal. */
static const Item *item_of(lua_State *L, int idx, int must_act) {
    lua_Integer id = luaL_checkinteger(L, idx);
    const Item *it;
    Layer *layer = nav_layer();
    const Page *page = nav_page();
    if (id < 1 || id > g_item_n) return 0;
    it = &g_items[id - 1];
    if (!must_act) return it;
    if (it->under || it->type == THEME_W_NAVBAR) return 0;
    if (it->layer) {
        if (!layer || it->g < layer->gizmos || it->g >= layer->gizmos + layer->gizmo_count) return 0;
    } else if (!page || it->g < page->gizmos || it->g >= page->gizmos + page->gizmo_count) {
        return 0;
    }
    return it;
}

/* The captured texts and pictures of a widget (ui_capture around its own drawing). */
typedef struct Cap {
    lua_State *L;
    int texts, images; /* the tables' stack indices */
    int nt, ni;
    char joined[512];
} Cap;

static void cap_fn(void *ctx, int kind, const char *name, float x, float y, float w, float h, const char *text) {
    Cap *c = (Cap *)ctx;
    lua_State *L = c->L;
    if (kind == UI_CAP_TEXT) {
        char u[512];
        char t[512];
        str_copy(t, sizeof(t), theme_text_tr(text, 0));
        str_trim(t);
        if (!t[0]) return;
        if (!theme_game_word(t, u, sizeof(u))) cp850_to_utf8(t, u, sizeof(u));
        lua_pushstring(L, u);
        lua_rawseti(L, c->texts, ++c->nt);
        if (strlen(c->joined) + strlen(u) + 2 < sizeof(c->joined)) {
            if (c->joined[0]) strcat(c->joined, " ");
            strcat(c->joined, u);
        }
    } else {
        lua_createtable(L, 0, 6);
        lua_pushstring(L, name);
        lua_setfield(L, -2, "name");
        lua_pushnumber(L, x);
        lua_setfield(L, -2, "x");
        lua_pushnumber(L, y);
        lua_setfield(L, -2, "y");
        lua_pushnumber(L, w);
        lua_setfield(L, -2, "w");
        lua_pushnumber(L, h);
        lua_setfield(L, -2, "h");
        lua_pushboolean(L, kind == UI_CAP_FILE);
        lua_setfield(L, -2, "file");
        lua_rawseti(L, c->images, ++c->ni);
    }
}

static void set_str(lua_State *L, const char *k, const char *v) {
    lua_pushstring(L, v);
    lua_setfield(L, -2, k);
}

static void set_num(lua_State *L, const char *k, double v) {
    lua_pushnumber(L, v);
    lua_setfield(L, -2, k);
}

static void set_int(lua_State *L, const char *k, lua_Integer v) {
    lua_pushinteger(L, v);
    lua_setfield(L, -2, k);
}

static void set_bool(lua_State *L, const char *k, int v) {
    lua_pushboolean(L, v);
    lua_setfield(L, -2, k);
}

static void push_navbar(lua_State *L, const Navbar *nb) {
    int b, i, n = 0;
    lua_newtable(L);
    for (b = 0; b < 4; b++) {
        for (i = 0; i < nb->branch_count[b]; i++) {
            const Tab *t = &nb->branches[b][i];
            char label[64];
            str_copy(label, sizeof(label), t->label);
            str_trim(label);
            lua_createtable(L, 0, 5);
            set_int(L, "branch", b);
            set_int(L, "index", i);
            push_game_text(L, label, 1);
            lua_setfield(L, -2, "label");
            set_str(L, "page", t->do_page);
            set_str(L, "code", t->run_code);
            lua_rawseti(L, -2, ++n);
        }
    }
}

static int list_row_count(const Item *it, int *sel, int *first, int *vis) {
    int n;
    HOST(n = apps_list_model(it->g, it->w, it->h, 0, 0, sel, first, vis));
    return n;
}

/* ---- the lists' places in the theme (ui.first, ui.scroll, the wheel) ----
   The game scrolls a list by whole rows of its own box (apps.c's place, as many rows as its font gives in the page's
   800 x 600); a theme draws its own rows, as many as its layout holds. The place of a list the theme draws through
   ui.first(id, shown) is kept here, in the theme's rows: the wheel and ui.scroll move it from the first row to the place
   that shows the last one, and it brings the selection (or the row the theme keeps, its third argument) into view when
   that row changes, as the game's list does when its rows are filled again or the pad moves its selection
   (ensure_selected_visible). A scroll moves the game's own place too (apps_scroll), so that the game's menus find their
   list where it was if the theme stops. */
#define VIEWS 32
typedef struct View {
    const Gizmo *g;
    int first; /* the first row shown, 0-based */
    int shown; /* the rows the theme shows */
    int keep;  /* the row kept in view when last seen, 0-based (-1 none) */
    unsigned used;
} View;
static View g_views[VIEWS];
static unsigned g_view_clock;

static View *view_find(const Gizmo *g) {
    int i;
    for (i = 0; i < VIEWS; i++) {
        if (g_views[i].g == g) return &g_views[i];
    }
    return 0;
}

/* The list's place, made at the game's own place the first time (its row kept in view then). */
static View *view_of(const Gizmo *g, int game_first) {
    View *v = view_find(g);
    int i, old = 0;
    if (v) return v;
    for (i = 1; i < VIEWS; i++) {
        if (g_views[i].used < g_views[old].used) old = i;
    }
    v = &g_views[old];
    v->g = g;
    v->first = game_first;
    v->shown = 0;
    v->keep = -2;
    return v;
}

static void view_clamp(View *v, int rows) {
    int most = rows - v->shown;
    if (v->first > most) v->first = most;
    if (v->first < 0) v->first = 0;
}

/* The controls' last reading (controls_last: what the controls pages' input test shows, in the menus too). */
static float input_of(const char *what) {
    const ControlState *cs = controls_last();
    if (str_eq(what, "STEERING")) return cs->value[CTL_STEER_RIGHT] - cs->value[CTL_STEER_LEFT];
    if (str_eq(what, "THROTTLE")) return cs->value[CTL_ACCELERATE];
    if (str_eq(what, "BRAKE")) return cs->value[CTL_BRAKE];
    if (str_eq(what, "CLUTCH")) return cs->value[CTL_CLUTCH];
    if (str_eq(what, "HANDBRAKE")) return cs->value[CTL_HANDBRAKE];
    return 0;
}

/* One widget's table. */
static void push_item(lua_State *L, int id) {
    const Item *it = &g_items[id - 1];
    const Gizmo *g = it->g;
    char buf[256];
    lua_createtable(L, 0, 24);
    set_int(L, "id", id);
    set_str(L, "type", k_types[it->type]);
    set_bool(L, "layer", it->layer);
    if (it->type == THEME_W_NAVBAR) {
        const Navbar *nb = (const Navbar *)(const void *)g;
        set_str(L, "kind", "APP_NAVBAR");
        set_str(L, "state", "shown");
        set_num(L, "x", nb->x);
        set_num(L, "y", nb->y);
        set_num(L, "w", nb->w);
        set_num(L, "h", nb->h);
        set_int(L, "open", g_theme.host->branch());
        push_navbar(L, nb);
        lua_setfield(L, -2, "tabs");
        {
            /* the branches' own labels (the navbar's first level), 1..3 */
            int b;
            lua_createtable(L, 3, 0);
            for (b = 1; b <= 3; b++) {
                char lb[40];
                str_copy(lb, sizeof(lb), nb->branch_label[b]);
                str_trim(lb);
                push_game_text(L, lb, 1);
                lua_rawseti(L, -2, b);
            }
            lua_setfield(L, -2, "branches");
        }
        return;
    }
    set_str(L, "kind", g->kind);
    set_str(L, "name", g->name);
    set_str(L, "state", it->state == WIDGET_DISABLED ? "disabled" : "shown");
    set_num(L, "x", g->x);
    set_num(L, "y", g->y);
    set_num(L, "w", it->w);
    set_num(L, "h", it->h);
    str_copy(buf, sizeof(buf), theme_text_tr(g->caption, 0));
    str_trim(buf);
    push_game_cp850(L, buf);
    lua_setfield(L, -2, "caption");
    if (g->tooltip[0]) {
        push_game_text(L, g->tooltip, 1);
        lua_setfield(L, -2, "tooltip");
    }
    if (g->branch) {
        /* A branch of the navbar: its top tab's label (the navbar's first level: Customize, Race, ...). */
        Layer *lay = nav_layer();
        set_int(L, "branch", g->branch);
        if (lay && lay->has_navbar && g->branch >= 1 && g->branch <= 3) {
            str_copy(buf, sizeof(buf), lay->navbar.branch_label[g->branch]);
            str_trim(buf);
            push_game_text(L, buf, 1);
            lua_setfield(L, -2, "label");
        }
    }
    {
        /* Where its actions lead (Do_Page, Run_Code, Do_Last_Page). */
        int k, np = 0, nc = 0, back = 0;
        lua_newtable(L);
        lua_newtable(L);
        for (k = 0; k < g->action_count; k++) {
            const GizmoAction *a = &g->actions[k];
            if (a->type == GIZMO_DO_PAGE) {
                lua_pushstring(L, a->value);
                lua_rawseti(L, -3, ++np);
            } else if (a->type == GIZMO_RUN_CODE) {
                lua_pushstring(L, a->value);
                lua_rawseti(L, -2, ++nc);
            } else if (a->type == GIZMO_LAST_PAGE) {
                back = 1;
            }
        }
        lua_setfield(L, -3, "codes");
        lua_setfield(L, -2, "targets");
        set_bool(L, "back", back);
    }
    {
        const Attribute *a = menu_gizmo_attribute(nav_menu(), g);
        set_str(L, "font", ui_attr_font(a, 0));
    }
    /* What its own drawing writes and shows (the page's logic, not copied): its texts and pictures. */
    if (it->type != THEME_W_SHOWROOM && it->type != THEME_W_VIEW && it->type != THEME_W_VIDEO && it->type != THEME_W_LIST &&
        it->type != THEME_W_TIMELINE) {
        Cap c;
        memset(&c, 0, sizeof(c));
        c.L = L;
        lua_newtable(L);
        c.texts = lua_gettop(L);
        lua_newtable(L);
        c.images = lua_gettop(L);
        ui_capture(cap_fn, &c);
        HOST(g_theme.host->capture(g));
        ui_capture(0, 0);
        lua_setfield(L, -3, "images");
        lua_setfield(L, -2, "texts");
        set_str(L, "text", c.joined);
    }
    {
        AppsValue v;
        if (apps_widget_value(g, &v) || it->type == THEME_W_TEXTBOX) {
            if (it->type == THEME_W_TEXTBOX) {
                push_cp850(L, textinput_text(g->kind));
                lua_setfield(L, -2, "value");
                set_bool(L, "typing", textinput_active() && str_eq(textinput_kind(), g->kind));
            } else {
                push_game_cp850(L, v.text);
                lua_setfield(L, -2, "value");
                set_num(L, "share", v.share);
                set_bool(L, "on", v.on);
                set_bool(L, "locked", v.locked);
            }
        }
    }
    if (strncmp(g->kind, "APP_PICTURE_TEST", 16) == 0) {
        /* The controls' test (its fill is the game's own drawing): steering -1..1, the pedals 0..1 (game.inputs). */
        set_num(L, "share", input_of(g->kind + 16));
    }
    if (str_eq(g->kind, "APP_ANIMATION_CREDITS")) {
        /* The credits the game scrolls up its box: the game's, or the mod's after Toggle Credits (mod true). */
        static const char *const kinds[4] = {"text", "title", "subtitle", "picture"};
        int mod = 0, n, i;
        HOST(n = credits_lines(&mod));
        set_bool(L, "mod", mod);
        lua_createtable(L, n, 0);
        for (i = 0; i < n; i++) {
            int kind = 0, w = 0, h = 0;
            const char *t = credits_line(i, &kind, &w, &h);
            lua_createtable(L, 0, 4);
            set_str(L, "kind", kinds[kind & 3]);
            if (kind == 3) {
                set_str(L, "picture", t);
                set_int(L, "w", w);
                set_int(L, "h", h);
            } else {
                push_cp850(L, t);
                lua_setfield(L, -2, "text");
            }
            lua_rawseti(L, -2, i + 1);
        }
        lua_setfield(L, -2, "lines");
    }
    if (it->type == THEME_W_LIST) {
        int sel = -1, first = 0, vis = 0, n = list_row_count(it, &sel, &first, &vis);
        const View *v = view_find(g);
        set_int(L, "count", n);
        set_int(L, "selected", sel >= 0 ? sel + 1 : 0);
        /* its place in the theme's rows when the theme draws it through ui.first, else the game's */
        set_int(L, "first", (v && v->shown > 0 ? v->first : first) + 1);
        set_int(L, "visible", vis);
    }
}

static int l_page_table(lua_State *L, int under) {
    int i, n = 0;
    Layer *layer = 0;
    const Page *page;
    model_build();
    page = under ? nav_under(&layer) : nav_page();
    if (!under) layer = nav_layer();
    if (!page) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 8);
    set_str(L, "name", page->name);
    set_str(L, "layer", layer ? layer->name : "");
    set_bool(L, "modal", page->modal);
    set_str(L, "enter", page->enter_target);
    set_str(L, "escape", page->esc_target);
    lua_newtable(L);
    for (i = 0; i < g_item_n; i++) {
        if (g_items[i].under != under) continue;
        push_item(L, i + 1);
        lua_rawseti(L, -2, ++n);
    }
    lua_setfield(L, -2, "controls");
    return 1;
}

static int l_page(lua_State *L) {
    return l_page_table(L, 0);
}

static int l_under(lua_State *L) {
    return l_page_table(L, 1);
}

/* ui.control(name_or_kind): the current page's widget whose Name, else whose kind, is that; nil without. */
static int l_control(lua_State *L) {
    const char *key = luaL_checkstring(L, 1);
    int i, pass;
    model_build();
    for (pass = 0; pass < 2; pass++) {
        for (i = 0; i < g_item_n; i++) {
            const Item *it = &g_items[i];
            if (it->under || it->type == THEME_W_NAVBAR) continue;
            if (str_eq(pass == 0 ? it->g->name : it->g->kind, key)) {
                push_item(L, i + 1);
                return 1;
            }
        }
    }
    lua_pushnil(L);
    return 1;
}

typedef struct RowCtx {
    lua_State *L;
    int n;
} RowCtx;

static void row_fn(void *ctx, const AppsRow *r) {
    RowCtx *c = (RowCtx *)ctx;
    lua_State *L = c->L;
    char u[600];
    const char *p, *tab;
    int k = 0;
    lua_createtable(L, 0, 9);
    game_text_utf8(r->text, 0, u, sizeof(u));
    set_str(L, "text", u);
    lua_newtable(L);
    for (p = u; p; p = tab ? tab + 1 : 0) {
        tab = strchr(p, '\t');
        lua_pushlstring(L, p, tab ? (size_t)(tab - p) : strlen(p));
        lua_rawseti(L, -2, ++k);
    }
    lua_setfield(L, -2, "cols");
    set_int(L, "depth", r->depth);
    set_str(L, "kind", r->type == APPS_ROW_FOLDER ? "folder" : r->type == APPS_ROW_ITEM ? "item" : "text");
    set_bool(L, "open", r->open);
    set_bool(L, "owned", r->owned);
    set_bool(L, "selected", r->selected);
    set_bool(L, "icon", r->icon);
    if (r->color) set_int(L, "color", r->color);
    lua_rawseti(L, -2, ++c->n);
}

/* ui.rows(id): a list's rows (all of them). */
static int l_rows(lua_State *L) {
    const Item *it;
    RowCtx c;
    model_build();
    it = item_of(L, 1, 0);
    lua_newtable(L);
    if (!it || it->type != THEME_W_LIST) return 1;
    c.L = L;
    c.n = 0;
    HOST(apps_list_model(it->g, it->w, it->h, row_fn, &c, 0, 0, 0));
    return 1;
}

/* ---- actions ---- */

static int act_done(lua_State *L, int ok) {
    lua_pushboolean(L, ok);
    return 1;
}

/* ui.press(id [, fx, fy]): a press of the widget (at that fraction of its rectangle, its middle without). */
static int l_press(lua_State *L) {
    const Item *it;
    int ok = 0;
    model_build();
    it = item_of(L, 1, 1);
    if (!it || it->state != WIDGET_SHOWN) return act_done(L, 0);
    {
        int x = -1, y = -1;
        if (!lua_isnoneornil(L, 2)) {
            x = it->g->x + (int)((float)it->w * (float)luaL_checknumber(L, 2));
            y = it->g->y + (int)((float)it->h * (float)luaL_optnumber(L, 3, 0.5));
        }
        HOST(ok = g_theme.host->press(it->g, x, y));
    }
    g_model_frame = ~0u;
    return act_done(L, ok);
}

static int l_adjust(lua_State *L) {
    const Item *it;
    int ok = 0, dir = (int)luaL_checkinteger(L, 2);
    model_build();
    it = item_of(L, 1, 1);
    if (!it || it->state != WIDGET_SHOWN) return act_done(L, 0);
    apps_input_source("theme");
    HOST(ok = apps_adjust(it->g, dir < 0 ? -1 : 1); if (ok) g_theme.host->sound(it->g, 1));
    g_model_frame = ~0u;
    return act_done(L, ok);
}

/* ui.select(id, row): row (1-based) of a list picked. */
static int l_select(lua_State *L) {
    const Item *it;
    int ok = 0, row = (int)luaL_checkinteger(L, 2);
    model_build();
    it = item_of(L, 1, 1);
    if (!it || it->type != THEME_W_LIST || it->state != WIDGET_SHOWN) return act_done(L, 0);
    HOST(ok = g_theme.host->list_select(it->g, row - 1));
    g_model_frame = ~0u;
    return act_done(L, ok);
}

/* The rows of a list a theme scrolled (its place in the theme's rows when it has one, the game's always). */
static void list_scroll(const Item *it, int rows) {
    View *v = view_find(it->g);
    HOST(apps_scroll(it->g, it->h, rows));
    if (v && v->shown > 0) {
        int sel = -1, first = 0, vis = 0, n = list_row_count(it, &sel, &first, &vis);
        v->first += rows;
        view_clamp(v, n);
    }
    g_model_frame = ~0u;
}

/* ui.first(id, shown [, keep]): the first row (1-based) a theme showing `shown` rows of the list draws. */
static int l_first(lua_State *L) {
    const Item *it;
    View *v;
    int shown = (int)luaL_checkinteger(L, 2), sel = -1, first = 0, vis = 0, n, keep;
    model_build();
    it = item_of(L, 1, 0);
    if (!it || it->type != THEME_W_LIST) {
        lua_pushinteger(L, 1);
        return 1;
    }
    n = list_row_count(it, &sel, &first, &vis);
    keep = lua_isnoneornil(L, 3) ? sel : (int)luaL_checkinteger(L, 3) - 1;
    v = view_of(it->g, first);
    v->used = ++g_view_clock;
    v->shown = shown < 1 ? 1 : shown;
    if (keep != v->keep) {
        /* the row followed changed (another selection, the rows filled again): into view */
        if (keep >= 0 && keep < v->first) v->first = keep;
        if (keep >= 0 && keep >= v->first + v->shown) v->first = keep - v->shown + 1;
        v->keep = keep;
    }
    view_clamp(v, n);
    lua_pushinteger(L, v->first + 1);
    return 1;
}

/* ui.scroll(id, rows): a list scrolled (the wheel's way: rows > 0 down). */
static int l_scroll(lua_State *L) {
    const Item *it;
    model_build();
    it = item_of(L, 1, 1);
    if (!it || it->type != THEME_W_LIST) return act_done(L, 0);
    list_scroll(it, (int)luaL_checkinteger(L, 2));
    return act_done(L, 1);
}

/* ui.set(id, share): a slider placed (0..1), as a press on its track there. */
static int l_set(lua_State *L) {
    const Item *it;
    float s = (float)luaL_checknumber(L, 2);
    int l, t, r, b, ok = 0;
    model_build();
    it = item_of(L, 1, 1);
    if (!it || it->type != THEME_W_SLIDER || it->state != WIDGET_SHOWN) return act_done(L, 0);
    apps_slider_track(it->g, &l, &t, &r, &b);
    if (s < 0) s = 0;
    if (s > 1) s = 1;
    HOST(ok = g_theme.host->press(it->g, l + (int)((float)(r - l) * s + 0.5f), (t + b) / 2));
    g_model_frame = ~0u;
    return act_done(L, ok);
}

/* ui.set_text(id, text): a text box's text (as its page proposes one). */
static int l_set_text(lua_State *L) {
    const Item *it;
    char cp[TEXTINPUT_LEN];
    model_build();
    it = item_of(L, 1, 1);
    if (!it || it->type != THEME_W_TEXTBOX) return act_done(L, 0);
    utf8_to_cp850(luaL_checkstring(L, 2), cp, sizeof(cp));
    textinput_set(it->g->kind, cp);
    return act_done(L, 1);
}

static int l_tab(lua_State *L) {
    int b = (int)luaL_checkinteger(L, 1), i = (int)luaL_checkinteger(L, 2);
    Layer *layer = nav_layer();
    if (!layer || !layer->has_navbar || b < 0 || b > 3 || i < 0 || i >= layer->navbar.branch_count[b]) return act_done(L, 0);
    HOST(g_theme.host->tab(b, i));
    g_model_frame = ~0u;
    return act_done(L, 1);
}

static int l_open(lua_State *L) {
    int ok;
    HOST(ok = g_theme.host->open(luaL_checkstring(L, 1)));
    g_model_frame = ~0u;
    return act_done(L, ok);
}

static int l_back(lua_State *L) {
    HOST(g_theme.host->back());
    g_model_frame = ~0u;
    return act_done(L, 1);
}

static int l_code(lua_State *L) {
    HOST(g_theme.host->code(luaL_checkstring(L, 1)));
    g_model_frame = ~0u;
    return act_done(L, 1);
}

static int l_exit(lua_State *L) {
    HOST(g_theme.host->exit());
    g_model_frame = ~0u;
    return act_done(L, 1);
}

static int l_enter(lua_State *L) {
    int ok;
    HOST(ok = g_theme.host->key_target(lua_toboolean(L, 1)));
    g_model_frame = ~0u;
    return act_done(L, ok);
}

static int l_message(lua_State *L) {
    const char *s = g_theme.host->status();
    if (s[0]) push_game_text(L, s, 0);
    else push_game_text(L, apps_message(), 1);
    return 1;
}

/* ui.typing(): the text box being typed ("" when none); ui.typing(false): its keyboard closed as the player's cancel
   (the port's or the system's keyboard; the game's keyboard gives the box back, its text kept). */
static int l_typing(lua_State *L) {
    if (lua_isboolean(L, 1) && !lua_toboolean(L, 1) && textinput_active()) {
        HOST(textinput_cancel());
        g_model_frame = ~0u;
    }
    lua_pushstring(L, textinput_active() ? textinput_kind() : "");
    return 1;
}

/* ui.region(id, x, y, w, h): where the theme drew the widget this frame (ui.at finds it; the tests press it there). */
static int l_region(lua_State *L) {
    Region r;
    memset(&r, 0, sizeof(r));
    if (lua_type(L, 1) == LUA_TSTRING) str_copy(r.tag, sizeof(r.tag), lua_tostring(L, 1));
    else r.id = (int)luaL_checkinteger(L, 1);
    r.x = (float)luaL_checknumber(L, 2);
    r.y = (float)luaL_checknumber(L, 3);
    r.w = (float)luaL_checknumber(L, 4);
    r.h = (float)luaL_checknumber(L, 5);
    if (g_reg_n[0] == g_reg_cap[0]) {
        g_reg_cap[0] = g_reg_cap[0] ? g_reg_cap[0] * 2 : 128;
        g_reg[0] = (Region *)xrealloc(g_reg[0], (size_t)g_reg_cap[0] * sizeof(Region));
    }
    g_reg[0][g_reg_n[0]++] = r;
    return 0;
}

/* ui.at(x, y): the widget whose region (of the last frame drawn) holds the point, the last declared first; nil. */
static int l_at(lua_State *L) {
    float x = (float)luaL_checknumber(L, 1), y = (float)luaL_checknumber(L, 2);
    int i;
    for (i = g_reg_n[1] - 1; i >= 0; i--) {
        const Region *r = &g_reg[1][i];
        if (x >= r->x && y >= r->y && x < r->x + r->w && y < r->y + r->h) {
            if (r->tag[0]) lua_pushstring(L, r->tag);
            else lua_pushinteger(L, r->id);
            lua_pushnumber(L, r->w > 0 ? (x - r->x) / r->w : 0);
            lua_pushnumber(L, r->h > 0 ? (y - r->y) / r->h : 0);
            return 3;
        }
    }
    lua_pushnil(L);
    return 1;
}

static int l_sound(lua_State *L) {
    const Item *it;
    model_build();
    it = item_of(L, 1, 0);
    if (it && it->type != THEME_W_NAVBAR) g_theme.host->sound(it->g, lua_toboolean(L, 2));
    return 0;
}

/* ui.pages(): every page of the menus: {name, layer, modal}. */
static int l_pages(lua_State *L) {
    Menu *m = nav_menu();
    int li, pi, n = 0;
    lua_newtable(L);
    for (li = 0; m && li < m->layer_count; li++) {
        for (pi = 0; pi < m->layers[li].page_count; pi++) {
            lua_createtable(L, 0, 3);
            set_str(L, "name", m->layers[li].pages[pi].name);
            set_str(L, "layer", m->layers[li].name);
            set_bool(L, "modal", m->layers[li].pages[pi].modal);
            lua_rawseti(L, -2, ++n);
        }
    }
    return 1;
}

/* ui.download(): the port's box of the files a server asks for, nil while closed: {text, yes, no}. */
static int l_download(lua_State *L) {
    char text[1600], yes[64], no[64];
    if (!g_theme.host->download(text, sizeof(text), yes, no, sizeof(yes))) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 3);
    push_cp850(L, text);
    lua_setfield(L, -2, "text");
    set_str(L, "yes", yes);
    set_str(L, "no", no);
    return 1;
}

static int l_download_answer(lua_State *L) {
    HOST(g_theme.host->download_answer(lua_toboolean(L, 1)));
    return 0;
}

/* ---- the car ---- */

static void push_car(lua_State *L) {
    AppsCar c;
    char money[32];
    if (!apps_car_model(&c)) {
        lua_pushnil(L);
        return;
    }
    lua_createtable(L, 0, 14);
    push_cp850(L, c.label);
    lua_setfield(L, -2, "name");
    push_cp850(L, c.team);
    lua_setfield(L, -2, "team");
    push_cp850(L, c.classes);
    lua_setfield(L, -2, "classes");
    push_cp850(L, c.category);
    lua_setfield(L, -2, "category");
    push_cp850(L, c.number ? c.number : "");
    lua_setfield(L, -2, "number");
    set_str(L, "path", c.path);
    set_str(L, "state", c.state == SHOWROOM_PURCHASED ? "owned" : c.state == SHOWROOM_NOT_PURCHASED ? "buy" : "locked");
    set_bool(L, "owned", c.owned);
    set_bool(L, "allowed", c.allowed);
    set_int(L, "price", c.price);
    apps_money_text(c.price, money, sizeof(money));
    set_str(L, "price_text", money);
    set_int(L, "unlock", c.unlock);
    set_int(L, "skins", c.skins);
    set_int(L, "skin", c.skin + 1);
    push_cp850(L, c.skin_label ? c.skin_label : "");
    lua_setfield(L, -2, "skin_name");
}

static int l_car_info(lua_State *L) {
    push_car(L);
    return 1;
}

static int l_car_skin(lua_State *L) {
    int ok;
    HOST(ok = apps_car_skin_step((int)luaL_checkinteger(L, 1) < 0 ? -1 : 1));
    return act_done(L, ok);
}

static float opt_field(lua_State *L, int t, const char *k, float def, int *has) {
    float v = def;
    if (has) *has = 0;
    if (lua_istable(L, t) && lua_getfield(L, t, k) != LUA_TNIL) {
        v = (float)lua_tonumber(L, -1);
        if (has) *has = 1;
    }
    if (lua_istable(L, t)) lua_pop(L, 1);
    return v;
}

/* car.view(x, y, w, h [, {yaw=deg, auto=true, dist=m, height=m, elev=rad}]): the 3D car of the menus, alone (no scene of
   the showroom), over what the theme drew. */
static int l_car_view(lua_State *L) {
    float x = (float)luaL_checknumber(L, 1), y = (float)luaL_checknumber(L, 2), w = (float)luaL_checknumber(L, 3),
          h = (float)luaL_checknumber(L, 4);
    SpinCarView cv;
    int has_yaw, ok;
    memset(&cv, 0, sizeof(cv));
    cv.yaw = opt_field(L, 5, "yaw", 0, &has_yaw);
    cv.auto_turn = !has_yaw;
    if (lua_istable(L, 5) && lua_getfield(L, 5, "auto") != LUA_TNIL) cv.auto_turn = lua_toboolean(L, -1);
    if (lua_istable(L, 5)) lua_pop(L, 1);
    cv.dist = opt_field(L, 5, "dist", 0, 0);
    cv.height = opt_field(L, 5, "height", 0.5f, 0);
    cv.elev = opt_field(L, 5, "elev", 0, &cv.has_elev);
    if (race_replay_mode_on() || w < 8 || h < 8) return act_done(L, 0);
    HOST(ok = spin_car_view(x, y, w, h, &cv));
    if (ok) g_car_drawn = 1;
    return act_done(L, ok);
}

/* car.turn(held, x, y): the pointer turning the car as the game's mouse turns the showroom (pixels of the screen). */
static int l_car_turn(lua_State *L) {
    int mx = 0, my = 0;
    display_mouse_to_menu((int)luaL_checknumber(L, 2), (int)luaL_checknumber(L, 3), &mx, &my);
    g_theme.host->car_turn(lua_toboolean(L, 1), mx, my);
    return 0;
}

/* ---- what the game knows ---- */

static int l_profile(lua_State *L) {
    char money[32];
    lua_createtable(L, 0, 4);
    push_cp850(L, apps_player_name());
    lua_setfield(L, -2, "name");
    set_int(L, "money", apps_career_money());
    apps_money_text(apps_career_money(), money, sizeof(money));
    set_str(L, "money_text", money);
    set_int(L, "experience", apps_career_experience());
    return 1;
}

static int l_series(lua_State *L) {
    const struct Rfm *r = apps_rfm();
    if (!r) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 3);
    push_cp850(L, r->name);
    lua_setfield(L, -2, "name");
    set_str(L, "file", r->file);
    push_cp850(L, apps_season_name());
    lua_setfield(L, -2, "season");
    return 1;
}

static int l_track(lua_State *L) {
    static const char *const pics[3][2] = {{"thumb", "thmb.tga"}, {"map", "mini.tga"}, {"event", "event.tga"}};
    char path[PATH_CAP];
    int k;
    lua_createtable(L, 0, 5);
    push_cp850(L, apps_track_label());
    lua_setfield(L, -2, "name");
    set_str(L, "path", apps_track_path());
    /* its pictures of the menus (gfx.game_image draws them): the thumbnail, the map, the event's */
    for (k = 0; k < 3; k++) {
        if (apps_track_picture(pics[k][1], path, sizeof(path))) set_str(L, pics[k][0], path);
    }
    return 1;
}

/* game.opponents(): the opponents the next session's field takes (the opponents' filter and the mode's count). */
static int l_opponents(lua_State *L) {
    lua_pushinteger(L, apps_ai_count());
    return 1;
}

static int l_mode(lua_State *L) {
    static const char *const modes[7] = {"none", "testday", "quickrace", "weekend", "championship", "multiplayer", "replay"};
    int m = nav_game_mode();
    lua_pushstring(L, m >= 0 && m < 7 ? modes[m] : "none");
    return 1;
}

static int l_session(lua_State *L) {
    char clock[64];
    lua_createtable(L, 0, 8);
    set_bool(L, "active", race_active());
    set_bool(L, "driving", race_driving());
    set_bool(L, "replay", replay_file_active());
    if (race_active()) {
        char name[64];
        str_copy(name, sizeof(name), race_session_name());
        push_game_text(L, name, 1);
        lua_setfield(L, -2, "name");
        set_str(L, "key", race_session_name());
        race_session_clock(clock, sizeof(clock));
        set_str(L, "clock", clock);
        set_bool(L, "race", race_session_is_race());
        set_int(L, "laps", race_lap_limit());
        set_bool(L, "green", race_green());
    }
    return 1;
}

static void push_hud(lua_State *L, const RaceHud *h) {
    lua_createtable(L, 0, 20);
    set_int(L, "session", h->session);
    set_int(L, "laps", h->laps);
    set_int(L, "laps_total", h->laps_total);
    set_int(L, "sector", h->sector + 1);
    set_num(L, "lap_time", h->lap_time);
    set_num(L, "last_lap", h->last_lap);
    set_num(L, "s1", h->split_now[1]);
    set_num(L, "s2", h->split_now[2] > 0 && h->split_now[1] > 0 ? h->split_now[2] - h->split_now[1] : 0);
    set_num(L, "best_s1", h->best_split[1]);
    set_num(L, "speed", h->speed);
    set_num(L, "rpm", h->rpm);
    set_int(L, "gear", h->gear);
    set_num(L, "fuel", h->fuel_frac);
    set_int(L, "pit_state", h->pit_state);
    set_int(L, "in_pits", h->in_pits);
    set_num(L, "lap_dist", h->lap_dist);
    set_num(L, "tod", h->tod);
    set_num(L, "time_shown", h->time_shown);
    set_int(L, "time_kind", h->time_kind);
    set_int(L, "watched", h->watched_ai);
}

/* game.hud(): the watched car's numbers (race_hud), nil outside a session. */
static int l_hud(lua_State *L) {
    RaceHud h;
    if (!race_active()) {
        lua_pushnil(L);
        return 1;
    }
    memset(&h, 0, sizeof(h));
    race_hud(&h);
    push_hud(L, &h);
    set_num(L, "s3", h.split_now[0] > 0 && h.split_now[2] > 0 ? h.split_now[0] - h.split_now[2] : 0);
    set_num(L, "best_s2", h.best_split[2] > 0 && h.best_split[1] > 0 ? h.best_split[2] - h.best_split[1] : 0);
    set_num(L, "best_s3", h.best_split[0] > 0 && h.best_split[2] > 0 ? h.best_split[0] - h.best_split[2] : 0);
    if (h.watched_ai < 0) {
        /* the player's car: its inputs, its tyres (the three tread zones, inside to outside as the game stores them),
           pressures, wear, brakes, its engine's temperatures, its fuel, its damage */
        PhysProbe pr;
        float wear[4], grip[4];
        int w, k, wing[2] = {0, 0};
        float susp = 0;
        phys_probe(&pr);
        phys_tyre_wear(wear, grip);
        set_num(L, "best_lap", race_best_lap());
        set_num(L, "throttle", phys_throttle_input());
        set_num(L, "brake", phys_brake_input());
        set_num(L, "steer", phys_steer_fraction());
        set_num(L, "clutch", controls_last()->value[CTL_CLUTCH]);
        set_num(L, "fuel_l", pr.fuel);
        set_num(L, "oil", pr.oil_temp);
        set_num(L, "water", pr.water_temp);
        lua_createtable(L, 4, 0);
        for (w = 0; w < 4; w++) {
            lua_createtable(L, 0, 5);
            lua_createtable(L, 3, 0);
            for (k = 0; k < 3; k++) {
                lua_pushnumber(L, pr.tread_zone[w][k]);
                lua_rawseti(L, -2, k + 1);
            }
            lua_setfield(L, -2, "temps");
            set_num(L, "pressure", pr.pressure[w]);
            set_num(L, "wear", wear[w]);
            set_num(L, "brake_temp", pr.brake_temp[w]);
            lua_rawseti(L, -2, w + 1);
        }
        lua_setfield(L, -2, "tyres");
        {
            int off = phys_damage_state(&wing[0], &susp);
            set_int(L, "wheels_off", off);
            set_num(L, "suspension_damage", susp);
            set_bool(L, "body_damaged", phys_body_damaged());
        }
    } else {
        AiDash d;
        if (ai_dash(h.watched_ai, &d)) {
            set_num(L, "throttle", d.throttle);
            set_num(L, "brake", d.brake);
            set_num(L, "steer", d.steer);
            set_num(L, "fuel_l", d.fuel);
            set_num(L, "oil", d.oil_c);
            set_num(L, "water", d.water_c);
        }
    }
    return 1;
}

static int map_car_xy(int ai, float *x, float *y);

/* game.standings(): the session's order as the monitor's grid has it, with each car's last lap and sectors. */
static int l_standings(lua_State *L) {
    int n, i, cap;
    RaceStanding *st;
    lua_newtable(L);
    if (!race_active()) return 1;
    cap = race_field_n();
    if (cap <= 0) return 1;
    st = (RaceStanding *)xmalloc((size_t)cap * sizeof(*st));
    n = race_standings(st, cap);
    for (i = 0; i < n; i++) {
        RaceHud h;
        memset(&h, 0, sizeof(h));
        race_hud_car(st[i].ai, &h);
        lua_createtable(L, 0, 16);
        set_int(L, "pos", i + 1);
        push_cp850(L, st[i].name);
        lua_setfield(L, -2, "name");
        push_cp850(L, st[i].team);
        lua_setfield(L, -2, "team");
        push_cp850(L, st[i].cls);
        lua_setfield(L, -2, "class");
        set_int(L, "laps", st[i].laps);
        set_num(L, "best", st[i].best);
        set_num(L, "gap", st[i].gap);
        set_int(L, "laps_down", st[i].laps_down);
        set_bool(L, "player", st[i].player);
        set_int(L, "ai", st[i].ai);
        set_int(L, "status", st[i].status);
        set_num(L, "last", h.last_lap);
        set_num(L, "s1", h.split_now[1]);
        set_num(L, "s2", h.split_now[2] > 0 && h.split_now[1] > 0 ? h.split_now[2] - h.split_now[1] : 0);
        set_num(L, "s3", h.split_now[0] > 0 && h.split_now[2] > 0 ? h.split_now[0] - h.split_now[2] : 0);
        set_int(L, "sector", h.sector + 1);
        set_bool(L, "in_pits", h.in_pits);
        set_bool(L, "watched", st[i].ai == race_watched_ai());
        set_num(L, "best_s1", h.best_split[1]);
        set_num(L, "best_s2", h.best_split[2] > 0 && h.best_split[1] > 0 ? h.best_split[2] - h.best_split[1] : 0);
        set_num(L, "best_s3", h.best_split[0] > 0 && h.best_split[2] > 0 ? h.best_split[0] - h.best_split[2] : 0);
        set_num(L, "lap_dist", h.lap_dist);
        set_num(L, "finish_t", st[i].finish_t);
        set_int(L, "dnf_why", st[i].dnf_why);
        {
            /* its stops: the laps its results mark as a pit lap; its last five laps' times, the latest first */
            const ResultsLap *laps;
            int slot = st[i].ai < 0 ? 0 : ai_slot(st[i].ai), nl = results_laps(slot, &laps), k, pits = 0, m = 0;
            for (k = 0; k < nl; k++) pits += laps[k].pit != 0;
            set_int(L, "pits", pits);
            lua_createtable(L, 5, 0);
            for (k = nl - 1; k >= 0 && m < 5; k--) {
                if (laps[k].time <= 0) continue;
                lua_pushnumber(L, laps[k].time);
                lua_rawseti(L, -2, ++m);
            }
            lua_setfield(L, -2, "last_laps");
            set_str(L, "number", results_car_number(slot));
        }
        {
            float mx, my;
            if (map_car_xy(st[i].ai, &mx, &my)) {
                set_num(L, "x", mx);
                set_num(L, "y", my);
            }
        }
        lua_rawseti(L, -2, i + 1);
    }
    free(st);
    return 1;
}

/* game.watch(pos): the monitor's camera on that row of the standings (as a press on the grid's row). */
static int l_watch(lua_State *L) {
    if (race_active()) race_watch_row((int)luaL_checkinteger(L, 1) - 1);
    return 0;
}

static int l_weather(lua_State *L) {
    static const char *const k[4][2] = {{"APP_TEXTVALUE_WEATHERAMBIENTTEMP", "air"}, {"APP_TEXTVALUE_WEATHERTRACKTEMP", "track"},
                                        {"APP_TEXTVALUE_WEATHERCURRENT", "now"},      {"APP_TEXTVALUE_WEATHERPROJECTED", "forecast"}};
    int i;
    lua_newtable(L);
    for (i = 0; race_active() && i < 4; i++) {
        char t[96];
        if (wfx_monitor_text(k[i][0], settings_value("Measurement Units", 0) > 0.5f, t, sizeof(t))) {
            push_game_cp850(L, t);
            lua_setfield(L, -2, k[i][1]);
        }
    }
    return 1;
}

/* game.cameras(): the monitor's camera groups {name, ok} and the current one; game.camera(i) presses one. */
static int l_cameras(lua_State *L) {
    static const char *const names[RACE_CAM_GROUPS] = {"Driving", "Onboard", "Swingman", "Spectator", "Tracking"};
    int i;
    lua_createtable(L, RACE_CAM_GROUPS, 1);
    for (i = 0; i < RACE_CAM_GROUPS; i++) {
        lua_createtable(L, 0, 2);
        push_game_text(L, names[i], 1);
        lua_setfield(L, -2, "name");
        set_bool(L, "ok", race_active() && race_camera_group_ok(i));
        lua_rawseti(L, -2, i + 1);
    }
    set_int(L, "current", race_active() ? race_camera_group() + 1 : 0);
    return 1;
}

static int l_camera(lua_State *L) {
    int g = (int)luaL_checkinteger(L, 1) - 1;
    if (race_active() && g >= 0 && g < RACE_CAM_GROUPS && race_camera_group_ok(g)) HOST(g_theme.host->camera(g));
    return 0;
}

/* game.laptime(seconds): "m:ss.mmm" as the monitor writes a lap ("" for none). */
static int l_laptime(lua_State *L) {
    double t = luaL_checknumber(L, 1);
    char buf[32];
    if (!(t > 0)) {
        lua_pushstring(L, "");
        return 1;
    }
    {
        long ms = (long)(t * 1000.0 + 0.5);
        snprintf(buf, sizeof(buf), "%ld:%02ld.%03ld", ms / 60000, ms / 1000 % 60, ms % 1000);
    }
    lua_pushstring(L, buf);
    return 1;
}

/* ---- languages ---- */

static int l_tr(lua_State *L) {
    char cp[512];
    utf8_to_cp850(luaL_checkstring(L, 1), cp, sizeof(cp));
    push_game_text(L, cp, 1);
    return 1;
}

static int l_upper(lua_State *L) {
    const char *p = luaL_checkstring(L, 1);
    luaL_Buffer b;
    unsigned cp;
    luaL_buffinit(L, &b);
    while ((cp = utf8_next(&p)) != 0) {
        char u[8];
        int n = utf8_put(upper_cp(cp), u);
        luaL_addlstring(&b, u, (size_t)n);
    }
    luaL_pushresult(&b);
    return 1;
}

/* The theme's own texts: lang/<the dictionary's name>.txt, else its language (before '-'), else English. */
void theme_api_language(void) {
    char stem[64], path[600], rel[128];
    const char *tries[4];
    char lang_only[64];
    int k;
    uint8_t *data = 0;
    size_t size = 0;
    char *dot;
    free(g_theme.texts);
    g_theme.texts = 0;
    g_theme.texts_file[0] = 0;
    str_copy(stem, sizeof(stem), lang_file());
    dot = strrchr(stem, '.');
    if (dot) *dot = 0;
    str_copy(lang_only, sizeof(lang_only), stem);
    if ((dot = strchr(lang_only, '-')) != 0) *dot = 0;
    tries[0] = stem;
    tries[1] = lang_only;
    tries[2] = "English-UK";
    tries[3] = "English";
    for (k = 0; k < 4 && !g_theme.texts; k++) {
        if (!tries[k][0]) continue;
        snprintf(rel, sizeof(rel), "lang/%s.txt", tries[k]);
        if (theme_path(rel, path, sizeof(path)) && read_file(path, &data, &size)) {
            g_theme.texts = (char *)realloc(data, size + 1);
            if (g_theme.texts) g_theme.texts[size] = 0;
            str_copy(g_theme.texts_file, sizeof(g_theme.texts_file), tries[k]);
        }
    }
}

/* lang.t(key [, default]): the theme's text for key ("key = text" in its language's file), else default, else key. */
static int l_t(lua_State *L) {
    const char *key = luaL_checkstring(L, 1), *v, *end;
    if ((v = theme_text_find(key, &end)) != 0) {
        /* "\n" in a text is a line feed. */
        luaL_Buffer b;
        luaL_buffinit(L, &b);
        for (; v < end; v++) {
            if (v[0] == '\\' && v + 1 < end && v[1] == 'n') {
                luaL_addchar(&b, '\n');
                v++;
            } else {
                luaL_addchar(&b, *v);
            }
        }
        luaL_pushresult(&b);
        return 1;
    }
    if (!lua_isnoneornil(L, 2)) lua_pushvalue(L, 2);
    else lua_pushvalue(L, 1);
    return 1;
}

static int l_lang_file(lua_State *L) {
    char stem[64], *dot;
    str_copy(stem, sizeof(stem), lang_file());
    dot = strrchr(stem, '.');
    if (dot) *dot = 0;
    lua_pushstring(L, stem[0] ? stem : "English");
    lua_pushstring(L, g_theme.texts_file);
    return 2;
}

/* ---- sys ---- */

static int l_time(lua_State *L) {
    lua_pushnumber(L, (lua_Number)thread_now_us() * 1e-6);
    return 1;
}

static int l_frame(lua_State *L) {
    lua_pushinteger(L, g_theme.frame);
    return 1;
}

static int l_log(lua_State *L) {
    theme_logf("theme: %s: %s", g_theme.name, luaL_checkstring(L, 1));
    return 0;
}

/* sys.read(file): a text file of the theme (nil when it is not there). */
static int l_read(lua_State *L) {
    char path[600];
    uint8_t *data = 0;
    size_t size = 0;
    if (!theme_path(luaL_checkstring(L, 1), path, sizeof(path)) || !read_file(path, &data, &size)) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushlstring(L, (const char *)data, size);
    free(data);
    return 1;
}

static int l_mouse(lua_State *L) {
    PlatMouse m;
    memset(&m, 0, sizeof(m));
    plat_mouse(&m);
    lua_pushinteger(L, m.x);
    lua_pushinteger(L, m.y);
    lua_pushboolean(L, (m.buttons & PLAT_MOUSE_LEFT) != 0);
    lua_pushboolean(L, (m.buttons & PLAT_MOUSE_RIGHT) != 0);
    return 4;
}

static int l_cursor(lua_State *L) {
    g_theme.cursor_hidden = !lua_toboolean(L, 1);
    display_cursor_show(!g_theme.cursor_hidden);
    return 0;
}

/* sys.shot(name): in a test only (autotest.txt), the frame drawn written as <run folder>/themeshots/<name>.tga at its
   end; false outside a test. */
static int l_shot(lua_State *L) {
    const char *name = luaL_checkstring(L, 1);
    char clean[64], path[PATH_CAP];
    size_t i, n = 0;
    if (!theme_test_on()) return act_done(L, 0);
    for (i = 0; name[i] && n + 1 < sizeof(clean); i++) {
        char c = name[i];
        clean[n++] = (char)((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' ? c : '_');
    }
    clean[n] = 0;
    if (!n) return act_done(L, 0);
    snprintf(path, sizeof(path), "%s/themeshots", plat_port_dir());
    plat_mkdir(path);
    snprintf(path, sizeof(path), "%s/themeshots/%s.tga", plat_port_dir(), clean);
    glview_shot(path);
    theme_logf("theme: %s: sys.shot %s", g_theme.name, path);
    return act_done(L, 1);
}

static int l_memory(lua_State *L) {
    lua_pushinteger(L, (lua_Integer)g_theme.mem_used);
    lua_pushinteger(L, (lua_Integer)g_theme.mem_limit);
    return 2;
}

/* ---- the second lot (compatible with Api 1): read-only accessors, nothing written to the simulation ---- */

/* game.setup(): every line of the garage object, whatever page of the garage shows: {index, group ("GENERAL", "FL",
   "FR", "RL", "RR"), label, text (as its spinner writes it), value, count, factory (steps of the setting), live (the
   session lets it change)}; the vehicle's lines only. */
static int l_setup(lua_State *L) {
    int i, n = 0;
    lua_newtable(L);
    for (i = 0;; i++) {
        char label[64], text[64];
        int live = 0, cur, count, factory, present;
        if (!garage_line(i, label, sizeof(label), text, sizeof(text), &live)) break;
        if (!garage_line_set(i, &cur, &count, &factory, &present) || !present) continue;
        lua_createtable(L, 0, 9);
        set_int(L, "index", i);
        {
            /* "FL CAMBER": its corner, then the setting's own label */
            const char *grp = "GENERAL";
            const char *lab = label;
            if ((label[0] == 'F' || label[0] == 'R') && (label[1] == 'L' || label[1] == 'R') && label[2] == ' ') {
                static char g4[3];
                g4[0] = label[0], g4[1] = label[1], g4[2] = 0;
                grp = g4;
                lab = label + 3;
            }
            set_str(L, "group", grp);
            push_game_text(L, lab, 1);
            lua_setfield(L, -2, "label");
            set_str(L, "key", lab);
        }
        push_cp850(L, text);
        lua_setfield(L, -2, "text");
        set_int(L, "value", cur);
        set_int(L, "count", count);
        set_int(L, "factory", factory);
        set_bool(L, "live", live);
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}

/* The standings' row pos (1-based) as its car's results slot (0 the player), -1 none. */
static int slot_of_pos(int pos, int *ai_out) {
    int cap = race_field_n(), n, slot = -1;
    RaceStanding *st;
    if (!race_active() || cap <= 0 || pos < 1) return -1;
    st = (RaceStanding *)xmalloc((size_t)cap * sizeof(*st));
    n = race_standings(st, cap);
    if (pos <= n) {
        slot = st[pos - 1].ai < 0 ? 0 : ai_slot(st[pos - 1].ai);
        if (ai_out) *ai_out = st[pos - 1].ai;
    }
    free(st);
    return slot;
}

/* game.laps(pos): the laps the session's results keep for that car of the standings: {lap, time, s1, s2, s3, pit, place,
   fuel}. */
static int l_laps(lua_State *L) {
    int slot = slot_of_pos((int)luaL_checkinteger(L, 1), 0), n, k;
    const ResultsLap *laps;
    lua_newtable(L);
    if (slot < 0) return 1;
    n = results_laps(slot, &laps);
    for (k = 0; k < n; k++) {
        const ResultsLap *l = &laps[k];
        lua_createtable(L, 0, 8);
        set_int(L, "lap", k + 1);
        set_num(L, "time", l->time);
        set_num(L, "s1", l->s1);
        set_num(L, "s2", l->s2 > 0 && l->s1 > 0 ? l->s2 - l->s1 : 0);
        set_num(L, "s3", l->time > 0 && l->s2 > 0 ? l->time - l->s2 : 0);
        set_bool(L, "pit", l->pit != 0);
        set_int(L, "place", l->place);
        set_num(L, "fuel", l->fuel);
        lua_rawseti(L, -2, k + 1);
    }
    return 1;
}

/* game.map(): the track's outline from its AIW (the main path, wp_branchID 0; the pit lane, branch 1), seen from above
   and normalised into 0..1 keeping its proportions ({x, y} points, y down), the lines of its sectors (where the main
   path's wp_score sector changes: the start line first) and the cars where they are now: {x, y, pos, player, in_pits}.
   nil without the track's AIW. */
#define MAP_POINTS 4096
static struct {
    char gdb[PATH_CAP];
    int n[2];
    float *pt[2]; /* x, z pairs */
    float x0, z0, scale, w, h;
    int ok;
    int sec_at[3]; /* the main path's first point of each sector (wp_score's 0, 1, 2), -1 none */
} g_map;

static void map_read(const char *gdb) {
    char dir[PATH_CAP], name[PATH_CAP], path[PATH_CAP];
    const char *slash, *dot;
    uint8_t *data = 0;
    size_t size = 0;
    int b;
    for (b = 0; b < 2; b++) {
        free(g_map.pt[b]);
        g_map.pt[b] = 0;
        g_map.n[b] = 0;
    }
    g_map.ok = 0;
    g_map.sec_at[0] = g_map.sec_at[1] = g_map.sec_at[2] = -1;
    str_copy(g_map.gdb, sizeof(g_map.gdb), gdb);
    slash = strrchr(gdb, '/');
    if (!slash) slash = strrchr(gdb, '\\');
    if (!slash) return;
    snprintf(dir, sizeof(dir), "%.*s", (int)(slash - gdb), gdb);
    dot = strrchr(slash + 1, '.');
    snprintf(name, sizeof(name), "%.*s.AIW", (int)(dot ? dot - (slash + 1) : (long)strlen(slash + 1)), slash + 1);
    if (!find_ci(dir, name, path, sizeof(path)) || !read_file(path, &data, &size)) return;
    for (b = 0; b < 2; b++) g_map.pt[b] = (float *)malloc(MAP_POINTS * 2 * sizeof(float));
    {
        /* each waypoint: its wp_pos=(x, y, z), then its wp_score=(sector, distance) and wp_branchID=(b) */
        const char *p = (const char *)data, *end = (const char *)data + size;
        float x = 0, z = 0;
        int have = 0, branch = 0, sector = -1, last_sector = -1;
        for (;;) {
            const char *e = p < end ? memchr(p, '\n', (size_t)(end - p)) : 0;
            size_t n = p < end ? (e ? (size_t)(e - p) : (size_t)(end - p)) : 0;
            while (n && (*p == ' ' || *p == '\t')) p++, n--;
            if (p >= end || (n > 8 && strncmp(p, "wp_pos=(", 8) == 0)) {
                /* the waypoint before is whole */
                if (have && branch >= 0 && branch < 2 && g_map.n[branch] < MAP_POINTS && g_map.pt[branch]) {
                    if (branch == 0 && sector >= 0 && sector < 3 && sector != last_sector) {
                        /* a sector's start where the sector before ends (the first point counts for the first sector) */
                        if (g_map.sec_at[sector] < 0 && (last_sector >= 0 || sector == 0)) g_map.sec_at[sector] = g_map.n[0];
                        last_sector = sector;
                    }
                    g_map.pt[branch][g_map.n[branch] * 2] = x;
                    g_map.pt[branch][g_map.n[branch] * 2 + 1] = z;
                    g_map.n[branch]++;
                }
                if (p >= end) break;
                {
                    float y;
                    have = sscanf(p + 8, "%f,%f,%f", &x, &y, &z) == 3;
                }
                branch = 0;
                sector = -1;
            } else if (n > 12 && strncmp(p, "wp_branchID=", 12) == 0) {
                branch = atoi(p + 12 + (p[12] == '('));
            } else if (n > 10 && strncmp(p, "wp_score=(", 10) == 0) {
                sector = atoi(p + 10);
            }
            p = e ? e + 1 : end;
        }
    }
    free(data);
    if (g_map.n[0] > 2) {
        float x1, z1;
        int k;
        g_map.x0 = x1 = g_map.pt[0][0];
        g_map.z0 = z1 = g_map.pt[0][1];
        for (b = 0; b < 2; b++) {
            for (k = 0; k < g_map.n[b]; k++) {
                float px = g_map.pt[b][k * 2], pz = g_map.pt[b][k * 2 + 1];
                if (px < g_map.x0) g_map.x0 = px;
                if (px > x1) x1 = px;
                if (pz < g_map.z0) g_map.z0 = pz;
                if (pz > z1) z1 = pz;
            }
        }
        g_map.scale = (x1 - g_map.x0) > (z1 - g_map.z0) ? x1 - g_map.x0 : z1 - g_map.z0;
        if (g_map.scale <= 0) g_map.scale = 1;
        g_map.w = (x1 - g_map.x0) / g_map.scale;
        g_map.h = (z1 - g_map.z0) / g_map.scale;
        g_map.ok = 1;
    }
}

/* A world point on the map: x to the right, z up on the screen (the game's world is left-handed, y up). */
static void map_point(float x, float z, float *mx, float *my) {
    *mx = (x - g_map.x0) / g_map.scale;
    *my = g_map.h - (z - g_map.z0) / g_map.scale;
}

/* A car's place on the map last read by game.map() (the same track), 0 without one. */
static int map_car_xy(int ai, float *x, float *y) {
    float pos[3], rot[9];
    const char *gdb = apps_track_path();
    if (!g_map.ok || !gdb || strcmp(gdb, g_map.gdb) != 0) return 0;
    if (ai < 0) phys_pose(pos, rot);
    else ai_pose(ai, pos, rot);
    map_point(pos[0], pos[2], x, y);
    return 1;
}

static int l_map(lua_State *L) {
    const char *gdb = apps_track_path();
    int b, k;
    if (!gdb || !gdb[0]) {
        lua_pushnil(L);
        return 1;
    }
    if (strcmp(gdb, g_map.gdb) != 0) HOST(map_read(gdb));
    if (!g_map.ok) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 5);
    set_num(L, "w", g_map.w);
    set_num(L, "h", g_map.h);
    set_num(L, "metres", g_map.scale);
    for (b = 0; b < 2; b++) {
        lua_createtable(L, g_map.n[b], 0);
        for (k = 0; k < g_map.n[b]; k++) {
            float mx, my;
            map_point(g_map.pt[b][k * 2], g_map.pt[b][k * 2 + 1], &mx, &my);
            lua_createtable(L, 2, 0);
            lua_pushnumber(L, mx);
            lua_rawseti(L, -2, 1);
            lua_pushnumber(L, my);
            lua_rawseti(L, -2, 2);
            lua_rawseti(L, -2, k + 1);
        }
        lua_setfield(L, -2, b == 0 ? "path" : "pit");
    }
    {
        /* the sectors' lines: {x, y, sector (1..3)}, the start line the first */
        int s, m = 0;
        lua_newtable(L);
        for (s = 0; s < 3; s++) {
            float mx, my;
            int at = g_map.sec_at[s];
            if (at < 0 || at >= g_map.n[0]) continue;
            map_point(g_map.pt[0][at * 2], g_map.pt[0][at * 2 + 1], &mx, &my);
            lua_createtable(L, 0, 3);
            set_num(L, "x", mx);
            set_num(L, "y", my);
            set_int(L, "sector", s + 1);
            lua_rawseti(L, -2, ++m);
        }
        lua_setfield(L, -2, "sectors");
    }
    lua_newtable(L);
    if (race_active()) {
        int cap = race_field_n(), n, i;
        RaceStanding *st = cap > 0 ? (RaceStanding *)xmalloc((size_t)cap * sizeof(*st)) : 0;
        n = st ? race_standings(st, cap) : 0;
        for (i = 0; i < n; i++) {
            float pos[3], rot[9], mx, my;
            RaceHud h;
            if (st[i].ai < 0) phys_pose(pos, rot);
            else ai_pose(st[i].ai, pos, rot);
            memset(&h, 0, sizeof(h));
            race_hud_car(st[i].ai, &h);
            map_point(pos[0], pos[2], &mx, &my);
            lua_createtable(L, 0, 5);
            set_num(L, "x", mx);
            set_num(L, "y", my);
            set_int(L, "pos", i + 1);
            set_bool(L, "player", st[i].player);
            set_bool(L, "in_pits", h.in_pits);
            lua_rawseti(L, -2, i + 1);
        }
        free(st);
    }
    lua_setfield(L, -2, "cars");
    return 1;
}

/* game.next(): the next session as the game keeps it: the current mode's options of the player file (the season's in a
   championship, MULTI in multiplayer: settings_value's bare names), nothing computed. The spinners' own texts (start
   time, weather, the race's end) from the mode's pages; the practice, qualifying and warm-up lengths are the track's
   and the series' (GDB, rFm), not kept by the profile: nil. */
static void next_text(lua_State *L, const char *field, const char *kind) {
    const SettingDef *def = kind ? settings_find(kind) : 0;
    char text[96];
    if (!def) return;
    settings_text(def, text, sizeof(text));
    push_game_text(L, text, 1);
    lua_setfield(L, -2, field);
}

static int l_next(lua_State *L) {
    static const char *const modes[7] = {"none", "testday", "quickrace", "weekend", "championship", "multiplayer", "replay"};
    int m = nav_game_mode(), champ = settings_is_champ(), multi = m == 5;
    lua_createtable(L, 0, 14);
    lua_pushstring(L, m >= 0 && m < 7 ? modes[m] : "none");
    lua_setfield(L, -2, "mode");
    set_int(L, "opponents", (int)settings_value("Opponents", 9));
    set_bool(L, "practice", settings_value("Run Practice1", 1) > 0.5f);
    set_bool(L, "qualifying", settings_value("Run Qualify", 1) > 0.5f);
    set_bool(L, "warmup", settings_value("Run Warmup", 1) > 0.5f);
    set_int(L, "race_laps", (int)settings_value("Race Laps", 5));
    set_int(L, "race_minutes", (int)settings_value("Race Time", 120));
    set_num(L, "race_length", settings_value("Race Length", 0.1f));
    set_int(L, "finish_index", (int)settings_value("Race Finish Criteria", 1));
    set_int(L, "start_minutes", (int)settings_value("RaceStartingTime", 840));
    set_num(L, "time_scale", settings_value("RaceTimeScale", 1));
    next_text(L, "start_time", champ ? "APP_SPINBOX_GAMEOPT_CH_STARTINGTIME" : multi ? "APP_SPINBOX_GAMEOPT_MP_STARTINGTIME" : "APP_SPINBOX_GAMEOPT_STARTINGTIME");
    next_text(L, "finish", champ ? "APP_SPINBOX_GAMEOPT_CH_RACEFINISHCRITERIA"
                           : multi ? "APP_SPINBOX_GAMEOPT_MP_RACEFINISHCRITERIA" : "APP_SPINBOX_GAMEOPT_RACEFINISHCRITERIA");
    if (!champ && !multi) next_text(L, "weather", "APP_SPINBOX_RACECOND_WEATHER");
    else set_int(L, "weather_index", (int)settings_value("Weather", 0));
    {
        /* the circuit chosen: its GDB's name (game.track() has the rest) */
        const char *t = apps_track_path(), *slash = t ? strrchr(t, '/') : 0, *dot;
        char stem[96];
        if (t && strrchr(t, '\\') > slash) slash = strrchr(t, '\\');
        t = slash ? slash + 1 : t ? t : "";
        dot = strrchr(t, '.');
        snprintf(stem, sizeof(stem), "%.*s", (int)(dot ? dot - t : (long)strlen(t)), t);
        set_str(L, "track", stem);
    }
    return 1;
}

/* game.records([track]): the profile's records by track and class, as its stats page lists them: {{track, records =
   {{class ("*" every class), laps, best, qual, race}, ...}}, ...}; one track's (its file name without case) with a name. */
typedef struct RecCtx {
    lua_State *L;
    const char *only;
    int n, k, open;
} RecCtx;

static void rec_cb(void *ctx, const char *track, const CareerClassRecord *rec) {
    RecCtx *c = (RecCtx *)ctx;
    lua_State *L = c->L;
    if (c->only && strcasecmp(c->only, track) != 0) return;
    if (!rec) {
        if (c->open) {
            lua_setfield(L, -2, "records");
            lua_rawseti(L, -2, ++c->n);
        }
        lua_createtable(L, 0, 2);
        set_str(L, "track", track);
        lua_newtable(L);
        c->open = 1;
        c->k = 0;
        return;
    }
    if (!c->open) return;
    lua_createtable(L, 0, 5);
    set_str(L, "class", rec->cls);
    set_int(L, "laps", rec->laps);
    set_num(L, "best", rec->best);
    set_num(L, "qual", rec->qual);
    set_num(L, "race", rec->race);
    lua_rawseti(L, -2, ++c->k);
}

static int l_records(lua_State *L) {
    RecCtx c;
    memset(&c, 0, sizeof(c));
    c.L = L;
    c.only = luaL_optstring(L, 1, 0);
    lua_newtable(L);
    HOST(apps_track_records(rec_cb, &c));
    if (c.open) {
        lua_setfield(L, -2, "records");
        lua_rawseti(L, -2, ++c.n);
    }
    return 1;
}

/* game.controllers(): the game controllers the system gives ({slot (1..), name, buttons, axes, ffb, lost}); the three
   first are the game's slots (the controller file's Joy 0..2). */
static int l_controllers(lua_State *L) {
    int s, n = 0;
    lua_newtable(L);
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) {
        PlatJoyInfo info;
        PlatJoyState state;
        int a, axes = 0;
        if (!plat_joy_info(s, &info)) continue;
        for (a = 0; a < PLAT_JOY_AXES; a++) axes += (info.axes >> a) & 1u;
        memset(&state, 0, sizeof(state));
        plat_joy_state(s, &state);
        lua_createtable(L, 0, 6);
        set_int(L, "slot", s + 1);
        set_str(L, "name", info.name);
        set_int(L, "buttons", info.buttons);
        set_int(L, "axes", axes);
        set_bool(L, "ffb", info.ffb);
        set_bool(L, "lost", state.lost);
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}

/* game.inputs(): the player's controls as the controls pages' test reads them (APP_PICTURE_TESTSTEERING, THROTTLE, BRAKE,
   CLUTCH): steer -1 (left) .. 1 (right), throttle, brake, clutch, handbrake 0..1; in the menus and in a session. */
static int l_inputs(lua_State *L) {
    lua_createtable(L, 0, 5);
    set_num(L, "steer", input_of("STEERING"));
    set_num(L, "throttle", input_of("THROTTLE"));
    set_num(L, "brake", input_of("BRAKE"));
    set_num(L, "clutch", input_of("CLUTCH"));
    set_num(L, "handbrake", input_of("HANDBRAKE"));
    return 1;
}

/* ---- sys.save, sys.load: the theme's own store (themestore.h) ----
   One file per theme under the port's own folder, <port folder>/themes_data/<the theme's folder>.txt (plat_port_dir:
   run/ beside rfpc.exe or the copy's, ux0:data/rfvita on the Vita), never in the game's folder nor in the theme's; its
   name is the running theme's folder, never one the theme gives: no theme reaches another's. Read once, at the first
   sys.save or sys.load (a file above 2 x 64 KiB is not read); each sys.save writes it whole beside, then in its place
   (write_file). During the tests (themetest, themeflow) nothing is written: the store stays in memory. */
static ThemeStore *g_store;
static int g_store_read, g_store_test_said;

static void store_path(char *out, size_t cap, int dir_only) {
    char name[THEME_NAME];
    size_t i;
    str_copy(name, sizeof(name), g_theme.name);
    for (i = 0; name[i]; i++) {
        char c = name[i];
        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' || c == '.') ||
            (c == '.' && i == 0))
            name[i] = '_';
    }
    if (dir_only) snprintf(out, cap, "%s/themes_data", plat_port_dir());
    else snprintf(out, cap, "%s/themes_data/%s.txt", plat_port_dir(), name[0] ? name : "_");
}

static ThemeStore *store(void) {
    if (!g_store) g_store = (ThemeStore *)calloc(1, sizeof(*g_store));
    if (!g_store) return 0;
    if (!g_store_read) {
        char path[PATH_CAP];
        PlatStat st;
        uint8_t *data = 0;
        size_t size = 0;
        g_store_read = 1;
        store_path(path, sizeof(path), 0);
        if (plat_stat(path, &st) == 0) {
            if (st.size > 2u * THEMESTORE_BYTES) {
                theme_logf("theme: %s: %s is above %u KiB: not read (sys.load gives nothing)", g_theme.name, path, 2u * THEMESTORE_BYTES / 1024u);
            } else if (read_file(path, &data, &size)) {
                if (!themestore_parse(g_store, data, size))
                    theme_logf("theme: %s: %s is damaged: %d keys read before the fault", g_theme.name, path, g_store->n);
                free(data);
            }
        }
    }
    return g_store;
}

/* sys.save(key, text): text kept under key for the next runs (nil or "" takes the key out); true, or false and why. */
static int l_save(lua_State *L) {
    size_t len = 0;
    const char *key = luaL_checkstring(L, 1), *text = lua_isnoneornil(L, 2) ? "" : luaL_checklstring(L, 2, &len), *why = 0;
    ThemeStore *s = store();
    if (!s) why = "no memory";
    else if (!themestore_key_ok(key)) why = "a key is 1 to 32 of A-Z a-z 0-9 _ -";
    else if (!themestore_utf8_ok(text, len)) why = "the text is not UTF-8";
    else if (!themestore_set(s, key, text, len)) why = "over the theme's 64 KiB or 256 keys";
    if (why) {
        theme_logf("theme: %s: sys.save(\"%.32s\") refused: %s", g_theme.name, key, why);
        lua_pushboolean(L, 0);
        lua_pushstring(L, why);
        return 2;
    }
    if (theme_testing()) {
        if (!g_store_test_said) theme_logf("theme: %s: sys.save during a test: kept in memory, nothing written", g_theme.name);
        g_store_test_said = 1;
    } else {
        char path[PATH_CAP];
        size_t n = 0;
        uint8_t *bytes = themestore_write(s, &n);
        int ok;
        store_path(path, sizeof(path), 1);
        plat_mkdir(path);
        store_path(path, sizeof(path), 0);
        HOST(ok = bytes && write_file(path, bytes, n));
        free(bytes);
        if (!ok) {
            theme_logf("theme: %s: sys.save: %s could not be written", g_theme.name, path);
            lua_pushboolean(L, 0);
            lua_pushstring(L, "the file could not be written");
            return 2;
        }
    }
    lua_pushboolean(L, 1);
    return 1;
}

/* sys.load(key): the text kept under key, nil without. */
static int l_load(lua_State *L) {
    const char *key = luaL_checkstring(L, 1), *text;
    size_t len = 0;
    ThemeStore *s;
    HOST(s = store());
    text = s ? themestore_get(s, key, &len) : 0;
    if (text) lua_pushlstring(L, text, len);
    else lua_pushnil(L);
    return 1;
}

/* sys.date(): the local date and time {year, month, day, wday (1 Sunday), hour, min, sec}. */
static int l_date(lua_State *L) {
    time_t now = time(0);
    struct tm *t = localtime(&now);
    lua_createtable(L, 0, 7);
    if (!t) return 1;
    set_int(L, "year", t->tm_year + 1900);
    set_int(L, "month", t->tm_mon + 1);
    set_int(L, "day", t->tm_mday);
    set_int(L, "wday", t->tm_wday + 1);
    set_int(L, "hour", t->tm_hour);
    set_int(L, "min", t->tm_min);
    set_int(L, "sec", t->tm_sec);
    return 1;
}

/* car.sheet(): the menus' car's sheet: {name, engine, manufacturer, classes, category, power (W), power_rpm, torque
   (N m), torque_rpm, mass (kg), units ("metric" / "imperial", the profile's Measurement Units)}. */
static int l_car_sheet(lua_State *L) {
    PhysSheet ps;
    char engine[96], maker[96];
    AppsCar c;
    int ok;
    HOST(ok = apps_car_sheet(&ps, engine, sizeof(engine), maker, sizeof(maker)));
    if (!apps_car_model(&c)) {
        lua_pushnil(L);
        return 1;
    }
    lua_createtable(L, 0, 12);
    push_cp850(L, c.label);
    lua_setfield(L, -2, "name");
    push_cp850(L, engine);
    lua_setfield(L, -2, "engine");
    push_cp850(L, maker);
    lua_setfield(L, -2, "manufacturer");
    push_cp850(L, c.classes);
    lua_setfield(L, -2, "classes");
    push_cp850(L, c.category);
    lua_setfield(L, -2, "category");
    set_str(L, "units", settings_value("Measurement Units", 0.0f) == 1.0f ? "imperial" : "metric");
    {
        /* its VEH's facts and, owned, the career's figures */
        static const char *const keys[][2] = {{"number", "Number"}, {"driver", "Driver"}, {"team", "Team"}, {"description", "Description"},
                                              {"full_team", "FullTeamName"}, {"founded", "TeamFounded"}, {"headquarters", "TeamHeadquarters"},
                                              {"starts", "TeamStarts"}, {"poles", "TeamPoles"}, {"wins", "TeamWins"},
                                              {"championships", "TeamWorldChampionships"}, {"price", "BaseVehiclePrice"},
                                              {"unlock", "UnlockExperience"}};
        int k, meters, spent, sell, owned;
        for (k = 0; k < (int)(sizeof(keys) / sizeof(keys[0])); k++) {
            push_cp850(L, apps_car_field(keys[k][1]));
            lua_setfield(L, -2, keys[k][0]);
        }
        HOST(owned = apps_car_owned(&meters, &spent, &sell));
        set_bool(L, "owned", owned);
        if (owned) {
            set_num(L, "odometer", meters);
            set_int(L, "money_spent", spent);
            set_int(L, "sell_price", sell);
        }
    }
    if (ok) {
        set_num(L, "power", ps.power);
        set_num(L, "power_rpm", ps.power_at * 60.0 / 6.283185307179586);
        set_num(L, "torque", ps.torque);
        set_num(L, "torque_rpm", ps.torque_at * 60.0 / 6.283185307179586);
        set_num(L, "mass", ps.mass);
        set_num(L, "fuel_max", ps.fuel_max);
        set_int(L, "gears", ps.gears);
        set_num(L, "rev_limit", ps.rev_limit);
        {
            int k;
            lua_createtable(L, ps.curve_n, 0);
            for (k = 0; k < ps.curve_n; k++) {
                lua_createtable(L, 2, 0);
                lua_pushnumber(L, ps.curve_rpm[k]);
                lua_rawseti(L, -2, 1);
                lua_pushnumber(L, ps.curve_torque[k]);
                lua_rawseti(L, -2, 2);
                lua_rawseti(L, -2, k + 1);
            }
            lua_setfield(L, -2, "curve");
        }
    }
    return 1;
}

/* car.upgrades(): the menus' car's upgrade types {type, level (installed), levels}. */
static int l_car_upgrades(lua_State *L) {
    const char *types[64];
    int levels[64], counts[64], n, i;
    HOST(n = apps_car_upgrades(types, levels, counts, 64));
    lua_createtable(L, n, 0);
    for (i = 0; i < n; i++) {
        lua_createtable(L, 0, 3);
        push_game_text(L, types[i], 1);
        lua_setfield(L, -2, "type");
        set_int(L, "level", levels[i]);
        set_int(L, "levels", counts[i]);
        lua_rawseti(L, -2, i + 1);
    }
    return 1;
}

/* ---- game.trace(): the player's laps recorded while driving (theme_trace_frame, main.c's driving frames: on_frame does
   not run in the car) ---- */
#define TRACE_SAMPLES 6000
typedef struct TraceSample {
    float d, t, speed, throttle, brake, steer, rpm;
    short gear;
} TraceSample;
typedef struct TraceLap {
    int lap, n;
    float time;
    TraceSample *s;
} TraceLap;
static TraceLap g_tr[3]; /* the running lap, the last whole one, the session's best */
static char g_tr_session[64];
static uint64_t g_tr_us;

static void trace_clear(void) {
    int i;
    for (i = 0; i < 3; i++) g_tr[i].n = 0, g_tr[i].lap = 0, g_tr[i].time = 0;
}

void theme_trace_frame(void) {
    TraceLap *cur = &g_tr[0];
    PhysProbe pr;
    float d, t;
    int lap;
    uint64_t now;
    if (!g_theme.active || !race_active()) return;
    if (!cur->s) {
        int i;
        for (i = 0; i < 3; i++) g_tr[i].s = (TraceSample *)calloc(TRACE_SAMPLES, sizeof(TraceSample));
        if (!g_tr[2].s) return;
    }
    if (strcmp(g_tr_session, race_session_name()) != 0) {
        str_copy(g_tr_session, sizeof(g_tr_session), race_session_name());
        trace_clear();
    }
    lap = race_lap();
    d = race_player_lap_dist();
    t = race_lap_time();
    if (lap != cur->lap) {
        /* a line crossed: the lap ended becomes the last one, and the best when it is */
        float last = race_last_lap();
        if (cur->n > 10 && last > 0) {
            TraceSample *keep = g_tr[1].s;
            g_tr[1] = *cur;
            g_tr[1].time = last;
            cur->s = keep;
            if (g_tr[2].time <= 0 || last < g_tr[2].time) {
                memcpy(g_tr[2].s, g_tr[1].s, (size_t)g_tr[1].n * sizeof(TraceSample));
                g_tr[2].n = g_tr[1].n;
                g_tr[2].lap = g_tr[1].lap;
                g_tr[2].time = last;
            }
        }
        cur->n = 0;
        cur->lap = lap;
    }
    now = thread_now_us();
    if (t < 0 || cur->n >= TRACE_SAMPLES) return;
    if (cur->n > 0 && d - cur->s[cur->n - 1].d < 10.0f && now - g_tr_us < 50000u) return;
    g_tr_us = now;
    phys_probe(&pr);
    {
        TraceSample *s = &cur->s[cur->n++];
        s->d = d;
        s->t = t;
        s->speed = sqrtf(pr.local_vel[0] * pr.local_vel[0] + pr.local_vel[1] * pr.local_vel[1] + pr.local_vel[2] * pr.local_vel[2]);
        s->throttle = phys_throttle_input();
        s->brake = phys_brake_input();
        s->steer = phys_steer_fraction();
        s->rpm = pr.rpm;
        s->gear = (short)pr.gear;
    }
}

static void push_trace_lap(lua_State *L, const TraceLap *l) {
    int k;
    if (!l->s || l->n <= 0) {
        lua_pushnil(L);
        return;
    }
    lua_createtable(L, 0, 3);
    set_int(L, "lap", l->lap);
    set_num(L, "time", l->time);
    lua_createtable(L, l->n, 0);
    for (k = 0; k < l->n; k++) {
        const TraceSample *s = &l->s[k];
        lua_createtable(L, 0, 8);
        set_num(L, "d", s->d);
        set_num(L, "t", s->t);
        set_num(L, "speed", s->speed);
        set_num(L, "throttle", s->throttle);
        set_num(L, "brake", s->brake);
        set_num(L, "steer", s->steer);
        set_int(L, "gear", s->gear);
        set_num(L, "rpm", s->rpm);
        lua_rawseti(L, -2, k + 1);
    }
    lua_setfield(L, -2, "samples");
}

/* game.trace(): {current, last, best} laps of the player recorded while driving ({lap, time, samples = {{d, t, speed,
   throttle, brake, steer, gear, rpm}, ...}}, a sample every 10 m or 50 ms), emptied at each session; nil ones not yet. */
static int l_trace(lua_State *L) {
    lua_createtable(L, 0, 3);
    push_trace_lap(L, &g_tr[0]);
    lua_setfield(L, -2, "current");
    push_trace_lap(L, &g_tr[1]);
    lua_setfield(L, -2, "last");
    push_trace_lap(L, &g_tr[2]);
    lua_setfield(L, -2, "best");
    return 1;
}

/* ---- opening ---- */

#define reg(L, name, fns) (luaL_newlib(L, fns), lua_setglobal(L, name))

void theme_api_open(lua_State *L) {
    static const luaL_Reg gfx[] = {
        {"rect", l_rect},       {"gradient", l_gradient},     {"poly", l_poly},        {"line", l_line},
        {"image", l_image},     {"image_size", l_image_size}, {"game_image", l_game_image}, {"clip", l_clip},
        {"unclip", l_unclip},   {"text", l_text},             {"measure", l_measure},  {"fit", l_fit},
        {"has", l_has},         {"view", l_view},             {"loading_picture", l_loading_picture},
        {"rgba", l_rgba},       {"alpha", l_alpha},           {0, 0}};
    static const luaL_Reg car[] = {{"view", l_car_view}, {"info", l_car_info}, {"skin", l_car_skin}, {"turn", l_car_turn},
                                   {"sheet", l_car_sheet}, {"upgrades", l_car_upgrades}, {0, 0}};
    static const luaL_Reg ui[] = {
        {"page", l_page},         {"under", l_under},     {"control", l_control}, {"rows", l_rows},         {"press", l_press},
        {"adjust", l_adjust},     {"select", l_select},   {"scroll", l_scroll},   {"set", l_set},           {"set_text", l_set_text},
        {"tab", l_tab},           {"open", l_open},       {"back", l_back},       {"code", l_code},         {"exit", l_exit},
        {"enter", l_enter},       {"message", l_message}, {"typing", l_typing},   {"region", l_region},     {"at", l_at},
        {"sound", l_sound},       {"pages", l_pages},     {"download", l_download}, {"download_answer", l_download_answer},
        {"first", l_first},       {0, 0}};
    static const luaL_Reg game[] = {
        {"profile", l_profile},   {"series", l_series}, {"track", l_track},     {"car", l_car_info},   {"mode", l_mode},
        {"session", l_session},   {"hud", l_hud},       {"standings", l_standings}, {"watch", l_watch}, {"weather", l_weather},
        {"cameras", l_cameras},   {"camera", l_camera}, {"laptime", l_laptime}, {"opponents", l_opponents},
        {"setup", l_setup},       {"laps", l_laps},     {"map", l_map},         {"trace", l_trace},    {"inputs", l_inputs},
        {"records", l_records},   {"controllers", l_controllers}, {"next", l_next}, {0, 0}};
    static const luaL_Reg lang[] = {{"tr", l_tr}, {"t", l_t}, {"upper", l_upper}, {"file", l_lang_file}, {0, 0}};
    static const luaL_Reg sys[] = {{"screen", l_screen}, {"time", l_time}, {"frame", l_frame}, {"log", l_log}, {"read", l_read},
                                   {"mouse", l_mouse},   {"cursor", l_cursor}, {"memory", l_memory}, {"shot", l_shot}, {"date", l_date},
                                   {"save", l_save},     {"load", l_load},     {0, 0}};
    reg(L, "gfx", gfx);
    reg(L, "car", car);
    reg(L, "ui", ui);
    reg(L, "game", game);
    reg(L, "lang", lang);
    reg(L, "sys", sys);
    lua_getglobal(L, "sys");
    lua_pushinteger(L, THEME_API_VERSION);
    lua_setfield(L, -2, "api");
    lua_pushstring(L, g_theme.name);
    lua_setfield(L, -2, "theme");
    lua_pop(L, 1);
}

void theme_api_close(void) {
    int i;
    if (g_store) themestore_free(g_store);
    free(g_store);
    g_store = 0;
    g_store_read = g_store_test_said = 0;
    for (i = 0; i < IMAGES; i++) {
        if (g_img[i].tex) glview_free_tex(g_img[i].tex);
    }
    memset(g_img, 0, sizeof(g_img));
    for (i = 0; i < GRADIENTS; i++) {
        if (g_grad[i].tex) glview_free_tex(g_grad[i].tex);
    }
    memset(g_grad, 0, sizeof(g_grad));
    for (i = 0; i < FONTS; i++) {
        themefont_free(g_fonts[i].f);
    }
    memset(g_fonts, 0, sizeof(g_fonts));
    free(g_items);
    g_items = 0;
    g_item_n = g_item_cap = 0;
    g_model_frame = ~0u;
    memset(g_views, 0, sizeof(g_views));
}

/* ---- the tests' view ---- */

int theme_api_region_of(const Gizmo *g, float *x, float *y, float *w, float *h) {
    int i;
    for (i = g_reg_n[1] - 1; i >= 0; i--) {
        const Region *r = &g_reg[1][i];
        if (r->id >= 1 && r->id <= g_item_n && g_items[r->id - 1].g == g) {
            *x = r->x, *y = r->y, *w = r->w, *h = r->h;
            return 1;
        }
    }
    return 0;
}

/* A point of the widget's region that no region declared after it covers: the region moved to a cell of it there (a 5 x 5
   grid of its points), 0 when it is covered everywhere. */
int theme_api_free_point(const Gizmo *g, float *x, float *y, float *w, float *h) {
    int i, me = -1, gx, gy;
    for (i = g_reg_n[1] - 1; i >= 0 && me < 0; i--) {
        const Region *r = &g_reg[1][i];
        if (r->id >= 1 && r->id <= g_item_n && g_items[r->id - 1].g == g) me = i;
    }
    if (me < 0) return 0;
    for (gy = 0; gy < 5; gy++) {
        for (gx = 0; gx < 5; gx++) {
            static const float f[5] = {0.5f, 0.3f, 0.7f, 0.15f, 0.85f};
            float px = g_reg[1][me].x + g_reg[1][me].w * f[gx], py = g_reg[1][me].y + g_reg[1][me].h * f[gy];
            int covered = 0;
            for (i = me + 1; i < g_reg_n[1] && !covered; i++) {
                const Region *r = &g_reg[1][i];
                covered = px >= r->x && py >= r->y && px < r->x + r->w && py < r->y + r->h;
            }
            if (!covered) {
                *w = 2.0f;
                *h = 2.0f;
                *x = px - 1.0f;
                *y = py - 1.0f;
                return 1;
            }
        }
    }
    return 0;
}

int theme_api_region_tag(const char *tag, float *x, float *y, float *w, float *h) {
    int i;
    for (i = g_reg_n[1] - 1; i >= 0; i--) {
        const Region *r = &g_reg[1][i];
        if (r->tag[0] && str_eq(r->tag, tag)) {
            *x = r->x, *y = r->y, *w = r->w, *h = r->h;
            return 1;
        }
    }
    return 0;
}

int theme_api_model_count(void) {
    model_build();
    return g_item_n;
}

const Gizmo *theme_api_model_gizmo(int i, int *type, int *state) {
    if (i < 0 || i >= g_item_n) return 0;
    *type = g_items[i].type;
    *state = g_items[i].under ? -1 : g_items[i].state;
    return g_items[i].g;
}

int theme_api_car_drawn(void) {
    return g_car_drawn_last;
}

/* ---- what the theme leaves of the input (theme.c): the widget under the pointer ----
   The page's widget (not one of a page under a dialog) of a type of the mask whose region of the last frame drawn holds
   the point, the last declared first: a list under a button the page puts over it is still found. */
static const Item *item_at(float x, float y, unsigned types) {
    Layer *layer = nav_layer();
    const Page *page = nav_page();
    int i;
    model_build();
    for (i = g_reg_n[1] - 1; i >= 0; i--) {
        const Region *r = &g_reg[1][i];
        const Item *it;
        if (r->id < 1 || r->id > g_item_n || x < r->x || y < r->y || x >= r->x + r->w || y >= r->y + r->h) continue;
        it = &g_items[r->id - 1];
        if (it->under || it->type == THEME_W_NAVBAR || it->state != WIDGET_SHOWN || !(types & (1u << it->type))) continue;
        if (it->layer ? !layer || it->g < layer->gizmos || it->g >= layer->gizmos + layer->gizmo_count
                      : !page || it->g < page->gizmos || it->g >= page->gizmos + page->gizmo_count)
            continue;
        return it;
    }
    return 0;
}

int theme_api_scroll_at(float x, float y, int rows) {
    const Item *it = item_at(x, y, 1u << THEME_W_LIST);
    if (!it || !rows) return 0;
    list_scroll(it, rows);
    return 1;
}

int theme_api_move_at(float x, float y, int delta) {
    const Item *it = item_at(x, y, 1u << THEME_W_LIST);
    int ok = 0;
    if (!it) return 0;
    apps_input_source("theme pad");
    HOST(ok = apps_list_move(it->g, delta));
    if (ok) g_theme.host->sound(it->g, 1);
    g_model_frame = ~0u;
    return 1;
}

int theme_api_adjust_at(float x, float y, int dir, int fresh) {
    const Item *it = item_at(x, y, (1u << THEME_W_SPINNER) | (1u << THEME_W_SLIDER));
    int ok = 0;
    /* a spinner that rewrites many settings at once (BASIC PAGE's presets) steps only for a press of its own, never the
       repeat of a button held (as the game's pad) */
    if (!it || (!fresh && apps_spinner_heavy(it->g))) return 0;
    apps_input_source("theme pad");
    HOST(ok = apps_adjust(it->g, dir < 0 ? -1 : 1); if (ok) g_theme.host->sound(it->g, 1));
    g_model_frame = ~0u;
    return 1;
}

int theme_api_list_first(const Gizmo *g) {
    const View *v = view_find(g);
    return v && v->shown > 0 ? v->first : -1;
}
