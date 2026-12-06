/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "hud.h"
#include "net.h"

#include "ai.h"
#include "display.h"
#include "fsutil.h"
#include "glview.h"
#include "image.h"
#include "lang.h"
#include "physics.h"
#include "plat.h"
#include "port.h"
#include "race.h"
#include "replay.h"
#include "rfm.h"
#include "settings.h"

#include <math.h>
#include <stdio.h>
#include <strings.h>

/* Behaviour notes: docs/specs/spec_hud.md (section numbers in the comments). Landmarks of the exe:
   sub_519AE0 (HUD init), sub_517930 (backgrounds), sub_51AFC0 (stats bar), sub_51C120 (tachometer), sub_51C600 (MFD
   pages), sub_51B690 (pit page), sub_519290 (icons), sub_4B5960 / sub_4B4BC0 (message centre), sub_4B9E70 (Automap). */

/* Colours of the game are ARGB; glview takes RGBA8. */
#define ARGB(c) RGBA8(((c) >> 16) & 255, ((c) >> 8) & 255, (c)&255, ((c) >> 24) & 255)
#define C_LABEL 0xFFC0C000u
#define C_VALUE 0xFFFFFF00u
#define C_GREEN 0xFF00FF00u
#define C_DARK 0xC0202020u
#define C_LIGHT 0xC0FFFFFFu

typedef struct HudFont {
    unsigned tex;
    int tex_w, tex_h, cell_w, cell_h, cols, glyphs;
    unsigned char width[256];
} HudFont;

static HudFont g_font;  /* RFACTORFTHUD, the HUD's font 1 */
static HudFont g_icons; /* FTINGAME01, font 3: icons and the Automap's numbered dots */
static HudFont g_font0; /* FTFU30WH, font 0 (UIfont.mas): Show Seating's status */
/* NetProblem.bmp (sub_4B82xx's second picture, 32 x 32): a laggy label's mark (sub_4B7D20); tried once. */
static GlTex g_netproblem;
static int g_netproblem_tried;
static GlTex g_atlas;   /* HUDTEXTURE.TGA */
static GlTex g_needle;  /* NEEDLE.TGA, loaded at the first tachometer draw */
static GlTex g_damage[14];
/* RGBA of the atlas and the damage layers, decoded when the cockpit's LCD draws them on the CPU (hud_art). */
static uint8_t *g_art_px[HUD_ART_COUNT];
static int g_art_w[HUD_ART_COUNT], g_art_h[HUD_ART_COUNT];
static unsigned g_art_serial;
static int g_loaded, g_needle_tried;
/* RFACTOR_LOGO.TGA of rFHUD.mas (Logo Seconds, spec_affichage_restes 6), read at its first picture. */
static GlTex g_logo;
static int g_logo_tried;
static char g_dirs[3][320]; /* loose files: game folder, track folder, VehiclesDir */
static int g_dir_count;
static MasIndex g_mas, g_font_mas;
static int g_have_mas, g_have_font_mas;

/* HUD zone (spec_hud 2) and the text scales. */
static float g_zx, g_zy, g_zw, g_zh, g_bsx = 1.0f, g_bsy = 1.0f, g_fsx = 1.0f, g_fsy = 1.0f;

/* MFD state (spec_hud 6). */
static int g_page;
static int g_mfd_forced;  /* the automatic pit menu opened the MFD */
static int g_stand_off;   /* standings scroll */
static float g_stand_t;   /* auto-scroll timer */
static float g_time;

/* ---------- files: rFHUD.mas as the game finds it (spec_hud 1) ---------- */

/* A loose file first (game folder, track folder, VehiclesDir), then the HUD's MAS. */
static int hud_file(const char *name, int font, uint8_t **data, size_t *size) {
    int i;
    char path[PATH_CAP];
    for (i = 0; i < g_dir_count; i++) {
        if (find_ci(g_dirs[i], name, path, sizeof(path)) && read_file(path, data, size)) return 1;
    }
    if (font && g_have_font_mas && mas_index_extract(&g_font_mas, name, data, size)) return 1;
    return g_have_mas && mas_index_extract(&g_mas, name, data, size);
}

static GlTex hud_texture(const char *name) {
    GlTex t = {0, 0, 0};
    uint8_t *data = 0;
    size_t size = 0;
    Image im;
    if (!hud_file(name, 0, &data, &size)) return t;
    if (image_decode(name, data, size, &im)) {
        t = glview_upload_rgba(im.rgba, im.width, im.height, 0);
        image_free(&im);
    }
    free(data);
    return t;
}

/* ISI bitmap font (spec_hud 1): key colours on the last row but one, cells measured to the grid colour, glyphs from
   the space, widths from the end marker; the three key colours become transparent. */
static uint32_t px32(const Image *im, int x, int y) {
    const uint8_t *p = &im->rgba[((size_t)y * (size_t)im->width + (size_t)x) * 4];
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int font_build(HudFont *f, const char *name, const uint8_t *data, size_t size) {
    Image im;
    uint32_t grid, bg, end;
    int x, y, g, rows;
    memset(f, 0, sizeof(*f));
    if (!image_decode(name, data, size, &im)) return 0;
    if (im.width < 8 || im.height < 8) {
        image_free(&im);
        return 0;
    }
    grid = px32(&im, im.width - 1, im.height - 2);
    bg = px32(&im, im.width - 2, im.height - 2);
    end = px32(&im, im.width - 3, im.height - 2);
    for (x = 1; x < im.width && px32(&im, x, 1) != grid; x++) {
    }
    for (y = 1; y < im.height && px32(&im, 1, y) != grid; y++) {
    }
    f->cell_w = x;
    f->cell_h = y;
    if (f->cell_w < 2 || f->cell_h < 2 || f->cell_w >= im.width || f->cell_h >= im.height) {
        image_free(&im);
        return 0;
    }
    f->cols = im.width / f->cell_w;
    rows = im.height / f->cell_h;
    f->glyphs = f->cols * rows;
    if (f->glyphs > 224) f->glyphs = 224;
    for (g = 0; g < f->glyphs; g++) {
        int x0 = (g % f->cols) * f->cell_w + 1, y0 = (g / f->cols) * f->cell_h + 1;
        f->width[g] = (unsigned char)(f->cell_w - 1);
        for (x = 0; x < f->cell_w - 1 && x0 + x < im.width; x++) {
            if (px32(&im, x0 + x, y0) == end) {
                f->width[g] = (unsigned char)x;
                break;
            }
        }
    }
    for (y = 0; y < im.height; y++) {
        for (x = 0; x < im.width; x++) {
            uint32_t c = px32(&im, x, y);
            if (c == grid || c == bg || c == end) im.rgba[((size_t)y * (size_t)im.width + (size_t)x) * 4 + 3] = 0;
        }
    }
    {
        GlTex t;
        /* Low Detail UI: the HUD's fonts as the game's 16-bit font textures (sub_4B5800, sub_519810; display.h). */
        display_ui_font(im.rgba, im.width, im.height);
        t = glview_upload_rgba(im.rgba, im.width, im.height, 0);
        f->tex = t.tex;
        f->tex_w = im.width;
        f->tex_h = im.height;
    }
    image_free(&im);
    return f->tex != 0;
}

/* The game takes no code page (sub_5E2E70, sub_5E2980; spec_langue 3.1): byte c is the sheet's cell c - 32 (the
   sheets are drawn in the code page 850 order, the dictionaries'); none under the space or past the sheet. */
int hud_glyph(unsigned char c, int glyphs) {
    return c >= 32 && c - 32 < glyphs ? c - 32 : -1;
}

static int glyph_of(const HudFont *f, unsigned char c) {
    return hud_glyph(c, f->glyphs);
}

static float text_w(const HudFont *f, const char *s, float sx) {
    float w = 0;
    if (!f->tex || !s) return 0;
    for (; *s; s++) {
        int g = glyph_of(f, (unsigned char)*s);
        if (g >= 0) w += floorf(f->width[g] * sx + 0.5f);
    }
    return floorf(w);
}

/* A glyph is its whole cell scaled, put at the pen + 0.5; the pen moves by the rounded scaled width. */
static void text_draw(const HudFont *f, float x, float y, float sx, float sy, unsigned argb, const char *s) {
    float pen = x;
    unsigned color = ARGB(argb);
    if (!f->tex || !s) return;
    for (; *s; s++) {
        int g = glyph_of(f, (unsigned char)*s);
        float u0, v0;
        if (g < 0) continue;
        u0 = (float)((g % f->cols) * f->cell_w + 1) / (float)f->tex_w;
        v0 = (float)((g / f->cols) * f->cell_h + 1) / (float)f->tex_h;
        if (*s != ' ') {
            glview_draw_sub(f->tex, pen + 0.5f, y + 0.5f, f->cell_w * sx, f->cell_h * sy, u0, v0,
                            u0 + (float)(f->cell_w - 1) / (float)f->tex_w, v0 + (float)(f->cell_h - 1) / (float)f->tex_h, color);
        }
        pen += floorf(f->width[g] * sx + 0.5f);
    }
}

/* An icon of FTINGAME01 by its character code (no code page mapping); returns its advance. */
static float icon_draw(int code, float x, float y, float sx, float sy, unsigned argb) {
    const HudFont *f = &g_icons;
    int g = code - 32;
    float u0, v0;
    if (!f->tex || g < 0 || g >= f->glyphs) return 0;
    u0 = (float)((g % f->cols) * f->cell_w + 1) / (float)f->tex_w;
    v0 = (float)((g / f->cols) * f->cell_h + 1) / (float)f->tex_h;
    glview_draw_sub(f->tex, x + 0.5f, y + 0.5f, f->cell_w * sx, f->cell_h * sy, u0, v0, u0 + (float)(f->cell_w - 1) / (float)f->tex_w,
                    v0 + (float)(f->cell_h - 1) / (float)f->tex_h, ARGB(argb));
    return floorf(f->width[g] * sx + 0.5f);
}

static float zx(float fx) {
    return g_zx + (float)(int)(g_zw * fx);
}

static float zy(float fy) {
    return g_zy + (float)(int)(g_zh * fy);
}

/* Label right-aligned on xl, value left-aligned on xv, both at y (sub_4B8250); a scale factor of the base text scale
   when given. */
static void line_lv(float xl, float xv, float y, const char *label, const char *value, unsigned lc, unsigned vc, float k) {
    if (k > 0) {
        g_fsx = k * g_bsx;
        g_fsy = k * g_bsy;
    }
    if (label && label[0]) text_draw(&g_font, zx(xl) - text_w(&g_font, label, g_fsx), zy(y), g_fsx, g_fsy, lc, label);
    if (value && value[0]) text_draw(&g_font, zx(xv), zy(y), g_fsx, g_fsy, vc, value);
}

/* A quad of the atlas: pixel UVs of the 512x512 sheet. */
static void atlas_quad(float x, float y, float w, float h, float u0, float v0, float u1, float v1, unsigned argb) {
    if (!g_atlas.tex) return;
    glview_draw_sub(g_atlas.tex, x, y, w, h, u0 / (float)g_atlas.w, v0 / (float)g_atlas.h, u1 / (float)g_atlas.w,
                    v1 / (float)g_atlas.h, ARGB(argb));
}

static void zone_quad(float fx, float fy, float fw, float fh, float u0, float v0, float u1, float v1, unsigned argb) {
    atlas_quad(g_zx + fx * g_zw, g_zy + fy * g_zh, fw * g_zw, fh * g_zh, u0, v0, u1, v1, argb);
}

/* ---------- loading ---------- */

static void free_tex(GlTex *t) {
    if (t->tex) glview_free_tex(t->tex);
    memset(t, 0, sizeof(*t));
}

static void dmg_free(void);

void hud_unload(void) {
    int i;
    dmg_free();
    if (g_font.tex) glview_free_tex(g_font.tex);
    if (g_icons.tex) glview_free_tex(g_icons.tex);
    if (g_font0.tex) glview_free_tex(g_font0.tex);
    if (g_netproblem.tex) glview_free_tex(g_netproblem.tex);
    memset(&g_font0, 0, sizeof(g_font0));
    memset(&g_netproblem, 0, sizeof(g_netproblem));
    g_netproblem_tried = 0;
    memset(&g_font, 0, sizeof(g_font));
    memset(&g_icons, 0, sizeof(g_icons));
    free_tex(&g_atlas);
    free_tex(&g_needle);
    free_tex(&g_logo);
    g_logo_tried = 0;
    for (i = 0; i < 14; i++) free_tex(&g_damage[i]);
    for (i = 0; i < HUD_ART_COUNT; i++) {
        free(g_art_px[i]);
        g_art_px[i] = 0;
    }
    g_art_serial++;
    if (g_have_mas) mas_index_free(&g_mas);
    if (g_have_font_mas) mas_index_free(&g_font_mas);
    g_have_mas = g_have_font_mas = 0;
    g_loaded = g_needle_tried = 0;
    hud_clear_messages();
}

int hud_load(const char *root, const char *track_dir, const MasLibrary *ui_lib) {
    char vrel[160] = "GameData\\Vehicles\\", vdir[PATH_CAP], path[PATH_CAP];
    uint8_t *data = 0;
    size_t size = 0;
    int i, k;
    hud_unload();
    /* VehiclesDir: the rFm's ConfigOverrides, else Config.ini, default GameData\Vehicles\ (spec_reglages E.4). */
    rfm_config_value(root, "VehiclesDir", "GameData\\Vehicles\\", vrel, sizeof(vrel));
    for (k = 0; vrel[k]; k++) {
        if (vrel[k] == '\\') vrel[k] = '/';
    }
    while (k > 0 && vrel[k - 1] == '/') vrel[--k] = 0;
    if (!resolve_from(root, vrel, vdir, sizeof(vdir))) snprintf(vdir, sizeof(vdir), "%s/%s", root, vrel);
    g_dir_count = 0;
    str_copy(g_dirs[g_dir_count++], sizeof(g_dirs[0]), root);
    if (track_dir && track_dir[0]) str_copy(g_dirs[g_dir_count++], sizeof(g_dirs[0]), track_dir);
    str_copy(g_dirs[g_dir_count++], sizeof(g_dirs[0]), vdir);
    /* RFHUD.MAS: the first one that opens, in the same order. */
    for (i = 0; i < g_dir_count && !g_have_mas; i++) {
        if (find_ci(g_dirs[i], "RFHUD.MAS", path, sizeof(path))) g_have_mas = mas_index_open(&g_mas, path);
    }
    /* The fonts come from <VehiclesDir>rfhud.mas by its full path (sub_519810). */
    if (find_ci(vdir, "rfhud.mas", path, sizeof(path))) g_have_font_mas = mas_index_open(&g_font_mas, path);
    g_atlas = hud_texture("HUDTEXTURE.TGA");
    for (i = 0; i < 14; i++) {
        char name[32];
        snprintf(name, sizeof(name), "DAMAGE_%02d.TGA", i);
        g_damage[i] = hud_texture(name);
    }
    if (hud_file("RFACTORFTHUD.TGA", 1, &data, &size)) {
        font_build(&g_font, "RFACTORFTHUD.TGA", data, size);
        free(data);
        data = 0;
    }
    if (ui_lib) {
        const MasFile *f = mas_find(ui_lib, "ftingame01.bmp");
        if (f) {
            font_build(&g_icons, "FTINGAME01.BMP", f->data, f->size);
            {
                char line[160];
                snprintf(line, sizeof(line), "hud: FTINGAME01 %d glyphs (codes 32 to %d), cells %dx%d, sheet %dx%d", g_icons.glyphs, 31 + g_icons.glyphs,
                         g_icons.cell_w, g_icons.cell_h, g_icons.tex_w, g_icons.tex_h);
                glview_log(line);
            }
            mas_release(f);
        }
        f = mas_find(ui_lib, "ftfu30wh.bmp");
        if (f) {
            font_build(&g_font0, "FTFU30WH.BMP", f->data, f->size);
            mas_release(f);
        }
        if (!g_netproblem_tried) {
            /* The laggy label's mark, from the HUD's archive, else the interface's. */
            g_netproblem_tried = 1;
            g_netproblem = hud_texture("NetProblem.bmp");
            f = g_netproblem.tex ? 0 : mas_find(ui_lib, "netproblem.bmp");
            if (f) {
                Image im;
                if (image_decode("NetProblem.bmp", f->data, f->size, &im)) {
                    g_netproblem = glview_upload_rgba(im.rgba, im.width, im.height, 0);
                    image_free(&im);
                }
                mas_release(f);
            }
            {
                char line[160];
                if (g_netproblem.tex)
                    snprintf(line, sizeof(line), "hud: NetProblem.bmp %dx%d (the mark of a laggy car's label)", g_netproblem.w, g_netproblem.h);
                else
                    snprintf(line, sizeof(line), "hud: NetProblem.bmp found nowhere (a laggy car's label without its mark)");
                glview_log(line);
            }
        }
    }
    /* HUD MFD (spec_hud 6): 0 hides the MFD, v opens on page v - 1. */
    {
        int v = (int)settings_value("HUD MFD", 1);
        g_page = v > 0 && v <= 7 ? v - 1 : 0;
    }
    g_mfd_forced = 0;
    g_stand_off = 0;
    g_loaded = g_atlas.tex != 0 && g_font.tex != 0;
    return g_loaded;
}

int hud_loaded(void) {
    return g_loaded;
}

static unsigned dmg_current(const uint8_t **px, int *w, int *h);

unsigned hud_art(int which, const uint8_t **px, int *w, int *h) {
    const GlTex *t = which == HUD_ART_ATLAS ? &g_atlas : which > 0 && which < HUD_ART_COUNT ? &g_damage[which - HUD_ART_DAMAGE] : 0;
    if (which == HUD_ART_PICTURE) return dmg_current(px, w, h);
    if (px) *px = 0;
    if (!t || !t->tex) return 0;
    if (w) *w = t->w;
    if (h) *h = t->h;
    if (px) {
        if (!g_art_px[which]) {
            /* The same file the texture came from, decoded again (the HUD keeps only the texture). */
            char name[32];
            uint8_t *data = 0;
            size_t size = 0;
            Image im;
            if (which == HUD_ART_ATLAS) str_copy(name, sizeof(name), "HUDTEXTURE.TGA");
            else snprintf(name, sizeof(name), "DAMAGE_%02d.TGA", which - HUD_ART_DAMAGE);
            if (hud_file(name, 0, &data, &size)) {
                if (image_decode(name, data, size, &im)) {
                    if (im.width == t->w && im.height == t->h) {
                        g_art_px[which] = im.rgba;
                        g_art_w[which] = im.width;
                        g_art_h[which] = im.height;
                        im.rgba = 0;
                    }
                    image_free(&im);
                }
                free(data);
            }
        }
        *px = g_art_px[which];
    }
    return t->tex;
}

unsigned hud_art_serial(void) {
    return g_art_serial;
}

void hud_zone_origin(float *x, float *y) {
    *x = g_zx;
    *y = g_zy;
}

/* ---------- message centre (spec_hud 10) ---------- */

#define MSG_SLOTS 8
typedef struct HudMsg {
    char text[160];
    char key[16];
    float t;
    unsigned color;
} HudMsg;
static HudMsg g_msg[MSG_SLOTS];
static int g_msg_n;

void hud_clear_messages(void) {
    g_msg_n = 0;
}

static void msg_drop(int i) {
    if (i < 0 || i >= g_msg_n) return;
    memmove(&g_msg[i], &g_msg[i + 1], sizeof(HudMsg) * (size_t)(g_msg_n - i - 1));
    g_msg_n--;
}

void hud_message_remove(const char *text) {
    int i;
    for (i = g_msg_n - 1; i >= 0; i--) {
        if (strcmp(g_msg[i].text, text) == 0) msg_drop(i);
    }
}

void hud_message_remove_containing(const char *part) {
    int i;
    for (i = g_msg_n - 1; i >= 0; i--) {
        if (strstr(g_msg[i].text, part)) msg_drop(i);
    }
}

int hud_message_find(const char *text) {
    int i;
    for (i = 0; i < g_msg_n; i++) {
        if (strcmp(g_msg[i].text, text) == 0) return 1;
    }
    return 0;
}

static void msg_add(const char *key, const char *text, unsigned color) {
    int i;
    for (i = 0; i < g_msg_n; i++) {
        if ((key && key[0] && strcmp(g_msg[i].key, key) == 0) || (!(key && key[0]) && strcmp(g_msg[i].text, text) == 0)) {
            str_copy(g_msg[i].text, sizeof(g_msg[i].text), text);
            g_msg[i].t = 5.0f;
            return;
        }
    }
    if (g_msg_n == MSG_SLOTS) msg_drop(0);
    str_copy(g_msg[g_msg_n].text, sizeof(g_msg[0].text), text);
    str_copy(g_msg[g_msg_n].key, sizeof(g_msg[0].key), key ? key : "");
    g_msg[g_msg_n].t = 5.0f;
    g_msg[g_msg_n].color = color;
    g_msg_n++;
}

/* Long texts break at spaces at 0.425 of the HUD width, each piece its own line. */
void hud_message_keyed(const char *key, const char *text, int level) {
    unsigned color = level == 1 ? 0xFFFF0000u : level == 2 ? 0xFFFFFF00u : 0xFFFFFFFFu;
    float max_w = 0.425f * (g_zw > 0 ? g_zw : 960.0f);
    char piece[160];
    const char *p = text;
    if (!text || !text[0] || level > (int)settings_value("Message Center Detail", 3)) return;
    if (key && key[0]) {
        /* A keyed message keeps one line: it is replaced as a whole. */
        msg_add(key, text, color);
        return;
    }
    while (*p) {
        int n = 0, cut = -1;
        while (p[n] && n < (int)sizeof(piece) - 1) {
            piece[n] = p[n];
            piece[n + 1] = 0;
            if (g_font.tex && text_w(&g_font, piece, g_bsx) > max_w) break;
            if (p[n] == ' ') cut = n;
            n++;
        }
        if (p[n] && cut > 0) n = cut;
        if (n <= 0) n = 1;
        memcpy(piece, p, (size_t)n);
        piece[n] = 0;
        msg_add(0, str_trim(piece), color);
        p += n;
        while (*p == ' ') p++;
    }
}

void hud_message(const char *text, int level) {
    hud_message_keyed(0, text, level);
}

static void draw_messages(float dt) {
    int i, shown = g_msg_n < 4 ? g_msg_n : 4;
    if (shown <= 0) return;
    /* The box: the dark fill, then the blue frame, both from the atlas. */
    zone_quad(0, 0.84f, 0.44f, 0.10f, 154, 216, 506, 275, C_DARK);
    zone_quad(0, 0.84f, 0.44f, 0.10f, 154, 278, 506, 337, 0xFFFFFFFFu);
    for (i = 0; i < shown; i++) {
        /* Left-aligned, centred on the line (alignment 6). */
        float y = zy(0.857f) + (float)i * (float)(int)(0.022f * g_zh) - 0.5f * (float)(g_font.cell_h - 2) * g_bsy;
        text_draw(&g_font, zx(0.006f), y, g_bsx, g_bsy, g_msg[i].color, g_msg[i].text);
    }
    /* Only the lines shown count their time down. */
    for (i = shown - 1; i >= 0; i--) {
        g_msg[i].t -= dt;
        if (g_msg[i].t <= 0) msg_drop(i);
    }
}

/* ---------- MFD commands (spec_hud 6) ---------- */

static int lcd_page_on(int page) {
    int modes = (int)settings_value("LCD Display Modes", 31);
    static const int bit[7] = {0, 16, 0, 1, 2, 4, 8};
    return bit[page] == 0 || (modes & bit[page]) != 0;
}

static int mfd_shown(void) {
    return (int)settings_value("HUD MFD", 1) > 0;
}

static void set_mfd(int value) {
    settings_put("HUD MFD", (float)value);
    {
        int hud = (int)settings_value("HUD", 7);
        settings_put("HUD", (float)(value > 0 ? (hud | 4) : (hud & ~4)));
    }
}

/* Display Mode: the next page, skipping the ones LCD Display Modes leaves out; the MFD follows if it is shown. */
static void step_page(int dir) {
    int k;
    for (k = 0; k < 7; k++) {
        g_page = (g_page + dir + 7) % 7;
        if (lcd_page_on(g_page)) break;
    }
    if (mfd_shown()) set_mfd(g_page + 1);
}

int hud_page(void) {
    return g_page;
}

void hud_display_mode(void) {
    step_page(1);
}

void hud_pit_event(int request) {
    int mode = (int)settings_value("Automatic Pit Menu", 4);
    if (!(request ? (mode == 3 || mode == 4) : (mode == 1 || mode == 2))) return;
    if ((mode == 2 || mode == 4) && !mfd_shown()) {
        g_mfd_forced = 1;
        set_mfd(3);
    }
    g_page = 2;
    if (mfd_shown()) set_mfd(3);
}

void hud_pit_exit(void) {
    if (g_mfd_forced && g_page == 2) set_mfd(0);
    g_mfd_forced = 0;
}

static void hud_commands(const HudInput *in, int visible) {
    /* The toggles and the direct page keys are read while the HUD is shown (sub_51E260). */
    if (visible) {
        static const int page_value[7] = {1, 7, 2, 4, 3, 5, 6}; /* HUD MFD each direct key writes, by page */
        if (in->toggle_stats) {
            int v = settings_value("HUD Race Stats", 1) > 0.5f ? 0 : 1, hud = (int)settings_value("HUD", 7);
            settings_put("HUD Race Stats", (float)v);
            settings_put("HUD", (float)(v ? hud | 1 : hud & ~1));
        }
        if (in->toggle_tach) {
            int v = settings_value("HUD Tachometer", 1) > 0.5f ? 0 : 1, hud = (int)settings_value("HUD", 7);
            settings_put("HUD Tachometer", (float)v);
            settings_put("HUD", (float)(v ? hud | 2 : hud & ~2));
        }
        if (in->toggle_mfd) set_mfd(mfd_shown() ? 0 : g_page + 1);
        if (in->page_key >= 0 && in->page_key < 7) {
            /* The same key again closes the MFD; with the MFD hidden only the page changes. */
            if (mfd_shown()) {
                if ((int)settings_value("HUD MFD", 1) == page_value[in->page_key]) {
                    set_mfd(0);
                } else {
                    set_mfd(page_value[in->page_key]);
                    g_page = in->page_key;
                }
            } else {
                g_page = in->page_key;
            }
        }
    }
    if (in->display_mode) step_page(1);
    /* Port addition: a long press on Pit Menu Dec / Inc turns the page like Display Mode, both ways. */
    if (in->page_step) step_page(in->page_step > 0 ? 1 : -1);
    /* Up / Down / Inc / Dec by page (sub_4B9B00), one key per frame. */
    if (g_page == 2) {
        race_pit_key(in->menu_up, in->menu_down && !in->menu_up, in->menu_inc && !in->menu_up && !in->menu_down,
                     in->menu_dec && !in->menu_up && !in->menu_down && !in->menu_inc);
    } else if (g_page == 0 || g_page == 1) {
        /* Pages 0 and 1 (spec_commandes 5, 18 point 2): Up and Down move the standings each on its own, in the
           automatic scroll too; Inc turns Standings Func; Dec, apart, Realtime Splits. */
        int func = (int)settings_value("Standings Func", 0);
        if (in->menu_up && g_page == 1) g_stand_off--;
        if (in->menu_down && g_page == 1) g_stand_off++;
        if (in->menu_inc && g_page == 1) {
            func = (func + 1) % 3;
            settings_put("Standings Func", (float)func);
            g_stand_off = 0;
            hud_message_remove(lang_tr("Standings Wraparound Off"));
            hud_message_remove(lang_tr("Standings Wraparound On"));
            hud_message_remove(lang_tr("Standings Autoscroll On"));
            hud_message(lang_tr(func == 0 ? "Standings Wraparound Off" : func == 1 ? "Standings Wraparound On" : "Standings Autoscroll On"), 3);
        }
        if (in->menu_dec) {
            int v = settings_value("Realtime Splits", 1) > 0.5f ? 0 : 1;
            settings_put("Realtime Splits", (float)v);
            hud_message_remove(lang_tr("Realtime Splits"));
            hud_message_remove(lang_tr("Sector Splits"));
            hud_message(lang_tr(v ? "Realtime Splits" : "Sector Splits"), 3);
        }
    }
}

/* ---------- texts of the pages ----------
   Built apart from the drawing (spec_lcd_tableau 9.1): the HUD below and the cockpit's LCD (cockpit.c, through race.c)
   show the same strings, each in its own layout. */

static void fmt_time(char *out, size_t cap, float t, const char *sign) {
    int m;
    float s;
    if (!(t > 0)) {
        str_copy(out, cap, " --:--.---");
        return;
    }
    m = (int)((float)(int)t / 60.0f);
    s = t - (float)m * 60.0f;
    snprintf(out, cap, "%s%.2d:%06.3f", sign, m, s);
}

static void fmt_gap(char *out, size_t cap, float d) {
    float a = fabsf(d);
    int m = (int)((float)(int)a / 60.0f);
    snprintf(out, cap, "%s%.2d:%06.3f", d < 0 ? "-" : "+", m, a - (float)m * 60.0f);
}

/* The standings rows. The HUD's parts and the LCD read them several times in one frame (stats bar, Automap, MFD page,
   LCD page): they are taken once per frame (vitaGL's frame number), nothing moves in between, into a block grown to the
   session's field (race_field_n, at least one row). me is the player's row. */
static RaceStanding *g_st_rows;
static int g_st_room, g_st_n, g_st_me;
static unsigned g_st_frame = ~0u;

static int standings(const RaceStanding **st, int *me) {
    int i;
    unsigned f = glview_frame_number();
    if (g_st_frame != f || !g_st_rows) {
        int want = race_field_n();
        if (want < 1) want = 1;
        if (want > g_st_room) {
            g_st_rows = xrealloc(g_st_rows, sizeof(RaceStanding) * (size_t)want);
            memset(g_st_rows, 0, sizeof(RaceStanding) * (size_t)want);
            g_st_room = want;
        }
        g_st_n = race_standings(g_st_rows, g_st_room);
        g_st_me = 0;
        for (i = 0; i < g_st_n; i++) {
            if (g_st_rows[i].player) g_st_me = i;
        }
        g_st_frame = f;
    }
    *st = g_st_rows;
    *me = g_st_me < g_st_n ? g_st_me : 0;
    return g_st_n;
}

/* The row of the watched car: the player (ai -1) or that AI. */
static int watched_row(const RaceStanding *st, int n, int ai) {
    int i;
    for (i = 0; i < n; i++) {
        if (st[i].ai == ai) return i;
    }
    return 0;
}

/* The gap between two rows in a race, the ahead one first (sub_4B8A60, race_hud_gap): 1 with seconds or whole laps. */
static int race_gap(const RaceStanding *ahead, const RaceStanding *behind, float *secs, int *laps) {
    return race_hud_gap(ahead->ai, behind->ai, secs, laps);
}

static void name_colon(char *out, size_t cap, const char *name) {
    snprintf(out, cap, "%s:", name);
}

/* Page 0, Standard (spec_hud 7.1, spec_lcd_tableau 4.1), for the watched car. */
static void text_standard(const RaceHud *h, int ai, HudPageText *t) {
    const RaceStanding *st;
    HudLine *L = t->line;
    int me0, n = standings(&st, &me0), me = watched_row(st, n, ai), cur = h->sector;
    t->lines = 4;
    /* CURRENT: the lap just done for 15 s after the line, else the running timed lap. */
    str_copy(L[0].label, sizeof(L[0].label), lang_tr("CURRENT:"));
    if (h->since_line < 15.0f && h->last_lap > 0) fmt_time(L[0].value, sizeof(L[0].value), h->last_lap, " ");
    else if (h->timed) fmt_time(L[0].value, sizeof(L[0].value), h->lap_time, " ");
    else str_copy(L[0].value, sizeof(L[0].value), " --:--.---");
    if (h->session != 7) {
        int next = (cur + 1) % 3;
        float ref = 0;
        static const char *const sector_label[3] = {"SECTOR 3:", "SECTOR 1:", "SECTOR 2:"};
        /* SECTOR n: the best lap's time at the end of the sector the car is in. */
        str_copy(L[1].label, sizeof(L[1].label), lang_tr(sector_label[next]));
        fmt_time(L[1].value, sizeof(L[1].value), h->best_split[next], " ");
        /* SELF SPLIT: the last point crossed against the same point of the best lap (at the line, against the best
           lap before this one when this lap became the best). */
        str_copy(L[2].label, sizeof(L[2].label), lang_tr("SELF SPLIT:"));
        str_copy(L[2].value, sizeof(L[2].value), " --:--.---");
        if (h->timed && h->split_now[cur] > 0) {
            float best = h->best_split[cur];
            if (cur == 0 && best == h->split_now[0]) best = h->prev_best;
            if (best > 0) fmt_gap(L[2].value, sizeof(L[2].value), h->split_now[cur] - best);
        }
        /* BEST SPLIT: against the session leader's best lap at the same point (at the line, the next best when the
           reference is this very lap). */
        str_copy(L[3].label, sizeof(L[3].label), lang_tr("BEST SPLIT:"));
        str_copy(L[3].value, sizeof(L[3].value), " --:--.---");
        if (n > 0) {
            float s[3] = {0, 0, 0};
            race_best_splits(st[0].ai, s);
            ref = s[cur];
            str_copy(t->name, sizeof(t->name), st[0].name);
            if (cur == 0 && ref > 0 && ref == h->split_now[0]) {
                int i;
                ref = 0;
                for (i = 0; i < n; i++) {
                    float b = st[i].best;
                    if (b > 0 && b != h->split_now[0] && (ref <= 0 || b < ref)) {
                        ref = b;
                        str_copy(t->name, sizeof(t->name), st[i].name);
                    }
                }
                if (h->prev_best > 0 && (ref <= 0 || h->prev_best < ref)) {
                    ref = h->prev_best;
                    str_copy(t->name, sizeof(t->name), st[me].name);
                }
            }
            if (h->timed && h->split_now[cur] > 0 && ref > 0) fmt_gap(L[3].value, sizeof(L[3].value), h->split_now[cur] - ref);
        }
    } else {
        int i, laps;
        float secs, best = 0;
        /* The car ahead and the car behind with the gaps. */
        for (i = -1; i <= 1; i += 2) {
            HudLine *l = &L[i < 0 ? 1 : 2];
            int row = me + i;
            str_copy(l->label, sizeof(l->label), " --------");
            str_copy(l->value, sizeof(l->value), i < 0 ? " -----" : " +----");
            if (h->green && h->finish_status == 0 && row >= 0 && row < n && st[row].status == 0) {
                name_colon(l->label, sizeof(l->label), st[row].name);
                if (i < 0 ? race_gap(&st[row], &st[me], &secs, &laps) : race_gap(&st[me], &st[row], &secs, &laps)) {
                    if (laps > 0) snprintf(l->value, sizeof(l->value), " %c%d %s", i < 0 ? '-' : '+', laps, lang_tr(laps == 1 ? "LAP" : "LAPS"));
                    else fmt_gap(l->value, sizeof(l->value), i < 0 ? -fabsf(secs) : fabsf(secs));
                }
            }
        }
        /* BEST LAP: the fastest lap of the race and its driver. */
        for (i = 0; i < n; i++) {
            if (st[i].best > 0 && (best <= 0 || st[i].best < best)) {
                best = st[i].best;
                str_copy(t->name, sizeof(t->name), st[i].name);
            }
        }
        str_copy(L[3].label, sizeof(L[3].label), lang_tr("BEST LAP:"));
        fmt_time(L[3].value, sizeof(L[3].value), best, " ");
    }
}

/* The standings window (sub_4B9260), one for the HUD and the LCD: Standings Func 0 starts at place - 3 + the scroll,
   held in [0, N - 5]; 1 the same start modulo N; 2 the scroll modulo N, one row more each second when N > 5 while the
   page is shown (the timer runs once per frame whoever asks). */
static unsigned g_stand_frame = ~0u;
static uint64_t g_stand_us;

static int stand_window(int n, int me) {
    int func = (int)settings_value("Standings Func", 0), first;
    if (func == 2) {
        unsigned f = glview_frame_number();
        uint64_t now = glview_now();
        if (f != g_stand_frame) {
            if (n > 5 && f == g_stand_frame + 1u) {
                g_stand_t += (float)(now - g_stand_us) / 1e6f;
                while (g_stand_t >= 1.0f) {
                    g_stand_t -= 1.0f;
                    g_stand_off++;
                }
            }
            g_stand_frame = f;
            g_stand_us = now;
        }
        first = ((g_stand_off % n) + n) % n;
    } else if (func == 1) {
        first = (((me - 2 + g_stand_off) % n) + n) % n;
    } else {
        int base = me - 2;
        if (base > n - 5) base = n - 5;
        if (base < 0) base = 0;
        first = base + g_stand_off;
        if (first > (n > 5 ? n - 5 : 0)) {
            g_stand_off--;
            first--;
        }
        if (first < 0) {
            g_stand_off++;
            first = 0;
        }
    }
    return first;
}

/* Page 1, Standings (spec_hud 7.2, spec_lcd_tableau 4.2): five rows around the watched car. */
static void text_standings(const RaceHud *h, int ai, HudPageText *t) {
    const RaceStanding *st;
    int me0, n = standings(&st, &me0), me = watched_row(st, n, ai), k, first;
    if (n <= 0) return;
    first = stand_window(n, me);
    t->rows = n < 5 ? n : 5;
    for (k = 0; k < t->rows; k++) {
        HudStandRow *r = &t->row[k];
        int row = (first + k) % n;
        snprintf(r->place, sizeof(r->place), "%d", row + 1);
        str_copy(r->name, sizeof(r->name), st[row].name);
        r->watched = row == me;
        r->value[0] = 0;
        if (row == me) {
            /* Its own best lap. */
            fmt_time(r->value, sizeof(r->value), st[row].best, " ");
        } else if (h->session != 7) {
            /* The gap of best laps, nothing for a disqualified car or one without a time. */
            if (st[row].status != 3 && st[me].best > 0 && st[row].best > 0) {
                float d = st[row].best - st[me].best;
                if (d == 0) str_copy(r->value, sizeof(r->value), " 00:00.000");
                else fmt_gap(r->value, sizeof(r->value), row > me ? fabsf(d) : -fabsf(d));
            }
        } else if (h->green) {
            float secs;
            int laps;
            if (row > me ? race_gap(&st[me], &st[row], &secs, &laps) : race_gap(&st[row], &st[me], &secs, &laps)) {
                if (laps > 0) snprintf(r->value, sizeof(r->value), " %c%d %s", row > me ? '+' : '-', laps, lang_tr(laps == 1 ? "LAP" : "LAPS"));
                else fmt_gap(r->value, sizeof(r->value), row > me ? fabsf(secs) : -fabsf(secs));
            }
        } else {
            str_copy(r->value, sizeof(r->value), " --:--.---");
        }
    }
}

static void temp_text(char *out, size_t cap, float c) {
    if (settings_value("Measurement Units", 0) > 0.5f) snprintf(out, cap, "%d", (int)floorf((c + 40.0f) * 1.8f - 40.0f + 0.5f));
    else snprintf(out, cap, "%d", (int)floorf(c + 0.5f));
}

/* Fuel as "litres/laps" (sub_4B9110). */
static void fuel_text(char *out, size_t cap, const RaceHud *h) {
    float f = phys_fuel();
    char laps[16];
    if (h->fuel_k > 0) snprintf(laps, sizeof(laps), "/%d", (int)(f * h->fuel_k));
    else str_copy(laps, sizeof(laps), "/-");
    if (settings_value("Measurement Units", 0) > 0.5f) snprintf(out, cap, "%.1f%s", f * 0.26417205f, laps);
    else snprintf(out, cap, "%ld%s", lrintf(f), laps);
}

/* Page 3, Vehicle status (spec_hud 7.3, spec_lcd_tableau 4.4): FUEL only when the watched car is the player's
   (sub_47FC20); the tyres are the player's. */
static void text_status(const RaceHud *h, int ai, HudPageText *t) {
    PhysProbe pr;
    int k;
    t->lines = 2;
    str_copy(t->line[0].label, sizeof(t->line[0].label), lang_tr("FUEL:"));
    if (ai < 0) fuel_text(t->line[0].value, sizeof(t->line[0].value), h);
    str_copy(t->line[1].label, sizeof(t->line[1].label), lang_tr("PIT:"));
    if (h->next_pit_lap > 0) snprintf(t->line[1].value, sizeof(t->line[1].value), "%d", h->next_pit_lap);
    else str_copy(t->line[1].value, sizeof(t->line[1].value), "-");
    phys_probe(&pr);
    for (k = 0; k < 4; k++) temp_text(t->tyre[k], sizeof(t->tyre[k]), pr.tread_temp[k]);
}

/* Page 4, Driving aids (spec_hud 7.5): twelve icons of the atlas, tinted by the level of each aid. The car's effective
   levels (spec_aides 1.4, phys_aid_level): the PLR's keys held to their ranges, ABS at 2 with Stability Control or
   Brake Help, the auto clutch with the automatic box (Shift Mode, 0..3: off, upshifts, downshifts, both; traction
   control is Throttle Control, 0..3). The levels Autopit forces in the pit lane are not shown, as in the game; the
   Reverse icon is Auto Reverse of the controller file. */
static const struct {
    const char *label;
    int aid, levels;
} k_aid[12] = {
    {"Invulnerable", PHYS_AID_INVULNERABLE, 2}, {"Stability", PHYS_AID_STABILITY, 3}, {"Steer", PHYS_AID_STEERING, 4},
    {"ABS", PHYS_AID_ABS, 3},                   {"Brake", PHYS_AID_BRAKING, 3},       {"Traction", PHYS_AID_TC, 4},
    {"Opposite", PHYS_AID_OPPOSITE, 2},         {"Shift", PHYS_AID_SHIFT, 4},         {"Spin", PHYS_AID_SPIN, 2},
    {"Clutch", PHYS_AID_CLUTCH, 2},             {"Pit", PHYS_AID_AUTOPIT, 2},         {"Reverse", -1, 2},
};

static void text_aids(HudPageText *t) {
    int k;
    for (k = 0; k < 12; k++) {
        int max = k_aid[k].levels - 1;
        int level = k_aid[k].aid >= 0 ? phys_aid_level(k_aid[k].aid) : (int)settings_value("Auto Reverse", 0);
        t->aid_tint[k] = level <= 0 ? 0xFF343434u : level >= max ? 0xFF00FF00u : (max == 3 && level == 1) ? 0xFF007800u : 0xFF00A400u;
    }
}

/* An integer with a comma every three digits (sub_5BD6C0: 8500 is "8,500"). */
static void thousands(char *out, size_t cap, int v) {
    char d[16];
    int n, i, k = 0, neg = v < 0;
    snprintf(d, sizeof(d), "%d", neg ? -v : v);
    n = (int)strlen(d);
    if (neg && k + 1 < (int)cap) out[k++] = '-';
    for (i = 0; i < n && k + 1 < (int)cap; i++) {
        if (i > 0 && (n - i) % 3 == 0 && k + 1 < (int)cap) out[k++] = ',';
        if (k + 1 < (int)cap) out[k++] = d[i];
    }
    out[k] = 0;
}

/* Page 5, Extra info (spec_hud 7.6, spec_lcd_tableau 4.6): the player's engine and brakes, read on the full model (frozen
   while the AI drives the car, spec_controle_ia 10.4). */
static void text_extra(HudPageText *t) {
    PhysProbe pr;
    HudLine *L = t->line;
    const char *unit = lang_tr(settings_value("Measurement Units", 0) > 0.5f ? "F." : "C.");
    char n[24];
    int k;
    phys_probe_full(&pr);
    t->lines = 6;
    str_copy(L[0].label, sizeof(L[0].label), lang_tr("RPM:"));
    thousands(n, sizeof(n), (int)floorf(pr.rpm + 0.5f));
    snprintf(L[0].value, sizeof(L[0].value), "%6s", n);
    str_copy(L[1].label, sizeof(L[1].label), lang_tr("WATER:"));
    temp_text(n, sizeof(n), pr.water_temp);
    snprintf(L[1].value, sizeof(L[1].value), "%4s %s", n, unit);
    str_copy(L[2].label, sizeof(L[2].label), lang_tr("OIL:"));
    temp_text(n, sizeof(n), pr.oil_temp);
    snprintf(L[2].value, sizeof(L[2].value), "%4s %s", n, unit);
    str_copy(L[3].label, sizeof(L[3].label), lang_tr("BRAKES:"));
    for (k = 0; k < 4; k++) {
        HudLine *l = &L[4 + k / 2];
        temp_text(n, sizeof(n), pr.brake_temp[k]);
        if (k & 1) snprintf(l->value, sizeof(l->value), "%4s %s", n, unit);
        else snprintf(l->label, sizeof(l->label), "%4s %s", n, unit);
    }
}

/* Page 6, Race info (spec_hud 7.7, spec_lcd_tableau 4.7). */
static void text_race(const RaceHud *h, HudPageText *t) {
    const RaceStanding *st;
    HudLine *L = t->line;
    int me, n = standings(&st, &me), extra = settings_value("Show Extra Lap", 0) > 0.5f;
    t->lines = 4;
    str_copy(L[0].label, sizeof(L[0].label), lang_tr("CLOCK:"));
    if (h->tod >= 0) {
        int mins = (int)h->tod / 60, hours = mins / 60 % 24, hh = hours == 0 ? 12 : hours > 12 ? hours - 12 : hours;
        snprintf(L[0].value, sizeof(L[0].value), "%d:%02d %s", hh, mins % 60, lang_tr(hours <= 11 ? "AM" : "PM"));
    }
    str_copy(L[1].label, sizeof(L[1].label), lang_tr("LEADER:"));
    if (n > 0 && (h->session == 7 || st[0].best > 0)) str_copy(L[1].value, sizeof(L[1].value), st[0].name);
    str_copy(L[2].label, sizeof(L[2].label), lang_tr(extra ? "LDR LAP:" : "LDR LAPS:"));
    if (n > 0 && (h->session == 7 || st[0].best > 0)) {
        int laps = st[0].laps + extra;
        if (h->laps_total > 0 && laps > h->laps_total) laps = h->laps_total;
        if (h->laps_total > 0) snprintf(L[2].value, sizeof(L[2].value), "%d/%d", laps, h->laps_total);
        else snprintf(L[2].value, sizeof(L[2].value), "%d", laps);
    }
    str_copy(L[3].label, sizeof(L[3].label), lang_tr(h->time_kind == 0 ? "TEST TIME:" : h->time_kind == 2 ? "RACE TIME:" : "TIME LEFT:"));
    if (h->time_shown >= 0) {
        int s = (int)h->time_shown;
        snprintf(L[3].value, sizeof(L[3].value), "%d:%02d:%02d", s / 3600, s / 60 % 60, s % 60);
    }
}

void hud_page_text(int page, const RaceHud *h, int ai, HudPageText *out) {
    memset(out, 0, sizeof(*out));
    out->page = page;
    switch (page) {
    case 0: text_standard(h, ai, out); break;
    case 1: text_standings(h, ai, out); break;
    case 3: text_status(h, ai, out); break;
    case 4: text_aids(out); break;
    case 5: text_extra(out); break;
    case 6: text_race(h, out); break;
    default: break;
    }
}

/* ---------- the pages on the HUD ---------- */

/* Page 0, Standard: labels right-aligned on 0.885, values on 0.893, the name of line 5 on the values' column. */
static void page_standard(const RaceHud *h) {
    HudPageText t;
    static const float y[4] = {0.856f, 0.882f, 0.908f, 0.934f};
    int k;
    hud_page_text(0, h, h->watched_ai, &t);
    for (k = 0; k < 4; k++) line_lv(0.885f, 0.893f, y[k], t.line[k].label, t.line[k].value, C_LABEL, C_VALUE, k == 0 ? 1.0f : 0);
    line_lv(0.893f, 0.893f, 0.960f, 0, t.name, 0, C_VALUE, 0);
}

/* A name cut until its width fits max_w (the loop of sub_51C600 and sub_5654E0): the first cut takes two characters
   off, the next ones one each. */
static void cut_name(char *name, float max_w, float sx) {
    size_t len = strlen(name);
    int first = 1;
    while (len > 0 && text_w(&g_font, name, sx) > max_w) {
        len = len > (size_t)(first ? 2 : 1) ? len - (first ? 2 : 1) : 0;
        name[len] = 0;
        first = 0;
    }
}

/* Page 1, Standings: five rows, y = 0.856 + k 0.026; the place right-aligned on 0.794, the name (cut to 0.095 of the
   width) with its colon right-aligned on 0.900, the value on 0.904; the watched car in green. */
static void page_standings(const RaceHud *h) {
    HudPageText t;
    int k;
    g_fsx = g_bsx;
    g_fsy = g_bsy;
    hud_page_text(1, h, h->watched_ai, &t);
    for (k = 0; k < t.rows; k++) {
        const HudStandRow *r = &t.row[k];
        char label[52];
        unsigned lc = r->watched ? C_GREEN : C_LABEL, vc = r->watched ? C_GREEN : C_VALUE;
        float y = 0.856f + (float)k * 0.026f;
        str_copy(label, sizeof(label), r->name);
        cut_name(label, 0.095f * g_zw, g_fsx);
        strncat(label, ":", sizeof(label) - strlen(label) - 1);
        line_lv(0.794f, 0.794f, y, r->place, 0, lc, 0, 0);
        line_lv(0.900f, 0.904f, y, label, r->value, lc, vc, 0);
    }
}

/* ---------- The damage picture HUDDAMAGEBKGD (spec_hud 7.4; sub_4B92F0, sub_4B8570, sub_4B7170, sub_517930) ----------
   The game composes it in a target of DAMAGE_00's size at each frame of page 3: the target cleared, then DAMAGE_13 into
   which the four tyres' polygons were drawn (without blending), then the thirteen part layers DAMAGE_00..12 tinted by
   their state, each blended (SRC_ALPHA / INV_SRC_ALPHA on the colour and the alpha); the HUD draws it with 0xC0FFFFFF,
   the cockpit's LCD in white. The port composes it on the CPU, again only where something changed (the tyres' strips
   change with their temperatures), and writes it into the next of three textures. */
#define DMG_LAYERS 14
static uint8_t *g_pic;           /* the composed picture, RGBA */
static int g_pic_w, g_pic_h;
static GlTex g_pic_tex[3];       /* written in turn: one the GPU no longer reads */
static unsigned g_pic_used[3];   /* frame each one was last given */
static int g_pic_cur = -1;
static unsigned g_pic_serial;    /* changes with the picture */
static int g_pic_ok;             /* composed at least once */
static int g_pic_dirty;          /* composed, not yet written into a texture */
/* What the picture shows: the layers' states, then per wheel the bar's colour and height and the strips' colours. */
typedef struct DmgState {
    unsigned char state[13];
    unsigned bar[4], strip[4][3];
    float bar_h[4];
} DmgState;
static DmgState g_pic_state;

static void dmg_free(void) {
    int k;
    free(g_pic);
    g_pic = 0;
    for (k = 0; k < 3; k++) {
        if (g_pic_tex[k].tex) glview_free_tex(g_pic_tex[k].tex);
        memset(&g_pic_tex[k], 0, sizeof(g_pic_tex[k]));
        g_pic_used[k] = 0;
    }
    g_pic_cur = -1;
    g_pic_ok = g_pic_dirty = 0;
}

/* Tyre temperature colour (sub_4B84B0): blue under 30 C, to magenta at 70, red at 110, yellow at 150 and over. */
static unsigned temp_color(float c) {
    if (c < 30.0f) c = 30.0f;
    if (c > 150.0f) c = 150.0f;
    if (c < 70.0f) return 0xFF0000FFu | ((unsigned)((c - 30.0f) * 0.025f * 255.0f) << 16);
    if (c < 110.0f) return 0xFFFF0000u | (unsigned)((1.0f - (c - 70.0f) * 0.025f) * 255.0f);
    return 0xFFFF0000u | ((unsigned)((c - 110.0f) * 0.025f * 255.0f) << 8);
}

/* The tyres' polygon in DAMAGE_13 (sub_517930): per wheel (FL FR RL RR) the wear bar at (bx, by), 4 x 29, and three
   strips of 5 x 19 from sx, sx + sd, sx + 2 sd. */
static const float k_bar_x[4] = {17, 106, 17, 106}, k_bar_y[4] = {25, 25, 85, 85};
static const float k_strip_x[4] = {22, 105, 22, 105}, k_strip_d[4] = {5, -5, 5, -5};

/* The state of each part (sub_4B7170): body places 0..4 and 6..8 from the dent severities (0 grey, 1 yellow, 2 red);
   wings 2 or 3 blinking once off; the engine (the player's) 1 overheating, 2 broken and smoking, 2 / 3 blinking broken
   without smoke; 5 and 12 always 0. A blink shows 3 the second half of each second. */
static void dmg_state(const RaceHud *hd, const float zone[4][3], DmgState *s) {
    static const signed char dent_of[13] = {0, 1, 2, 3, 4, -1, 5, 6, 7, -1, -1, -1, -1};
    float t = (float)fmod(race_clock(), 1.0);
    int blink = t > 0.5f, j, c;
    float wear[4];
    memset(s, 0, sizeof(*s));
    for (j = 0; j < 13; j++) {
        if (dent_of[j] >= 0) s->state[j] = (unsigned char)(hd->dent[dent_of[j]] == 1 ? 1 : hd->dent[dent_of[j]] == 2 ? 2 : 0);
    }
    if (hd->wing_gone[0]) s->state[9] = (unsigned char)(2 + blink);
    if (hd->wing_gone[1]) s->state[10] = (unsigned char)(2 + blink);
    s->state[11] = (unsigned char)(hd->engine_state == 3 ? 2 + blink : hd->engine_state);
    /* The tyres (sub_4B8570), the player's: the bar 29 px x the tread left from its top (sub_4B7780: green above 0.8,
       yellow above 0.5, red), the strips' zones in order on the left wheels and the other way on the right; a wheel off:
       everything red, black the second half of each second, the bar empty. */
    phys_tyre_wear(wear, 0);
    for (c = 0; c < 4; c++) {
        if (phys_wheel_off(c)) {
            unsigned col = blink ? 0xFF000000u : 0xFFFF0000u;
            s->bar[c] = s->strip[c][0] = s->strip[c][1] = s->strip[c][2] = col;
            s->bar_h[c] = 0;
            continue;
        }
        s->bar_h[c] = 29.0f * wear[c];
        s->bar[c] = wear[c] > 0.8f ? 0xFF00FF00u : wear[c] > 0.5f ? 0xFFFFFF00u : 0xFFFF0000u;
        for (j = 0; j < 3; j++) s->strip[c][j] = temp_color(zone[c][(c & 1) ? 2 - j : j]);
    }
}

/* One RGBA pixel of a layer at (x, y) of the picture, the layer stretched over it (nearest texel). */
static const uint8_t *layer_px(int layer, int x, int y) {
    int lw = g_art_w[HUD_ART_DAMAGE + layer], lh = g_art_h[HUD_ART_DAMAGE + layer];
    const uint8_t *p = g_art_px[HUD_ART_DAMAGE + layer];
    if (!p || lw < 1 || lh < 1) return 0;
    if (lw != g_pic_w) x = x * lw / g_pic_w;
    if (lh != g_pic_h) y = y * lh / g_pic_h;
    return p + ((size_t)y * (size_t)lw + (size_t)x) * 4;
}

/* SRC_ALPHA / INV_SRC_ALPHA of (sr, sg, sb, sa) over the pixel, colour and alpha alike. */
static void blend_px(uint8_t *d, unsigned sr, unsigned sg, unsigned sb, unsigned sa) {
    unsigned ia = 255u - sa;
    d[0] = (uint8_t)((sr * sa + d[0] * ia + 127u) / 255u);
    d[1] = (uint8_t)((sg * sa + d[1] * ia + 127u) / 255u);
    d[2] = (uint8_t)((sb * sa + d[2] * ia + 127u) / 255u);
    d[3] = (uint8_t)((sa * sa + d[3] * ia + 127u) / 255u);
}

/* The tyre polygon's colour at a pixel of DAMAGE_13 (drawn without blending), 0 where none. */
static unsigned tyre_px(const DmgState *s, int x, int y) {
    float px = (float)x, py = (float)y;
    int c, j;
    for (c = 0; c < 4; c++) {
        if (px >= k_bar_x[c] && px < k_bar_x[c] + 4.0f && py >= k_bar_y[c] && py < k_bar_y[c] + s->bar_h[c]) return s->bar[c];
        for (j = 0; j < 3; j++) {
            float a = k_strip_x[c] + k_strip_d[c] * (float)j, b = a + k_strip_d[c];
            if (b < a) {
                float t = a;
                a = b;
                b = t;
            }
            if (px >= a && px < b && py >= k_bar_y[c] && py < k_bar_y[c] + 19.0f) return s->strip[c][j];
        }
    }
    return 0;
}

/* Composes columns x0..x1-1 of rows y0..y1-1. */
static void dmg_compose(const DmgState *s, int x0, int y0, int x1, int y1) {
    static const unsigned shade[4] = {0xFF909090u, 0xFFFFE310u, 0xFFFF0000u, 0xFF000000u};
    int x, y, j;
    for (y = y0; y < y1; y++) {
        for (x = x0; x < x1; x++) {
            uint8_t *d = g_pic + ((size_t)y * (size_t)g_pic_w + (size_t)x) * 4;
            const uint8_t *q = layer_px(13, x, y);
            unsigned t = tyre_px(s, x, y);
            d[0] = d[1] = d[2] = d[3] = 0;
            if (t) blend_px(d, (t >> 16) & 255u, (t >> 8) & 255u, t & 255u, 255u);
            else if (q) blend_px(d, q[0], q[1], q[2], q[3]);
            for (j = 0; j < 13; j++) {
                unsigned c = shade[s->state[j]];
                q = layer_px(j, x, y);
                if (!q || !q[3]) continue;
                blend_px(d, q[0] * ((c >> 16) & 255u) / 255u, q[1] * ((c >> 8) & 255u) / 255u, q[2] * (c & 255u) / 255u, q[3]);
            }
        }
    }
}

/* The picture for this frame: composed again where its state changed (the whole of it when a layer's state did), then
   written into the next texture. Returns its texture (0 without the art). */
static unsigned dmg_picture(const RaceHud *hd, const float zone[4][3]) {
    DmgState s;
    int k, whole, any = 0;
    if (!g_loaded || !g_damage[0].tex) return 0;
    if (!g_pic) {
        g_pic_w = g_damage[0].w;
        g_pic_h = g_damage[0].h;
        if (g_pic_w < 1 || g_pic_h < 1) return 0;
        for (k = 0; k < DMG_LAYERS; k++) {
            const uint8_t *px;
            int w, h;
            hud_art(HUD_ART_DAMAGE + k, &px, &w, &h);
        }
        g_pic = xmalloc((size_t)g_pic_w * (size_t)g_pic_h * 4);
        g_pic_ok = 0;
    }
    dmg_state(hd, zone, &s);
    whole = !g_pic_ok || memcmp(s.state, g_pic_state.state, sizeof(s.state)) != 0;
    if (whole) {
        dmg_compose(&s, 0, 0, g_pic_w, g_pic_h);
        any = 1;
    } else {
        int c;
        for (c = 0; c < 4; c++) {
            int x0, x1, y0 = (int)k_bar_y[c], y1 = (int)k_bar_y[c] + 29;
            if (s.bar[c] == g_pic_state.bar[c] && s.bar_h[c] == g_pic_state.bar_h[c] && !memcmp(s.strip[c], g_pic_state.strip[c], sizeof(s.strip[c])))
                continue;
            x0 = (int)fminf(k_bar_x[c], fminf(k_strip_x[c], k_strip_x[c] + 3.0f * k_strip_d[c]));
            x1 = (int)fmaxf(k_bar_x[c] + 4.0f, fmaxf(k_strip_x[c], k_strip_x[c] + 3.0f * k_strip_d[c])) + 1;
            if (x0 < 0) x0 = 0;
            if (x1 > g_pic_w) x1 = g_pic_w;
            if (y1 > g_pic_h) y1 = g_pic_h;
            if (x1 > x0 && y1 > y0) dmg_compose(&s, x0, y0, x1, y1);
            any = 1;
        }
    }
    g_pic_state = s;
    g_pic_ok = 1;
    if (any) g_pic_dirty = 1;
    if (g_pic_dirty || g_pic_cur < 0) {
        unsigned f = glview_frame_number();
        int next = (g_pic_cur + 1) % 3;
        if (!g_pic_tex[next].tex) g_pic_tex[next] = glview_upload_face(g_pic, g_pic_w, g_pic_h);
        else if (f - g_pic_used[next] >= 3u) glview_write_rect(g_pic_tex[next].tex, g_pic_w, g_pic_h, g_pic, 0, 0, g_pic_w, g_pic_h);
        else next = -1; /* none free this frame: written at the next */
        if (next >= 0 && g_pic_tex[next].tex) {
            g_pic_cur = next;
            g_pic_serial++;
            g_pic_dirty = 0;
        }
    }
    if (g_pic_cur < 0) return 0;
    g_pic_used[g_pic_cur] = glview_frame_number();
    return g_pic_tex[g_pic_cur].tex;
}

static unsigned dmg_current(const uint8_t **px, int *w, int *h) {
    unsigned tex = g_pic_cur >= 0 ? g_pic_tex[g_pic_cur].tex : 0;
    if (px) *px = tex ? g_pic : 0;
    if (w) *w = g_pic_w;
    if (h) *h = g_pic_h;
    return tex;
}

unsigned hud_damage_picture(const struct RaceHud *hd, const float zone[4][3], const uint8_t **px, int *w, int *h, unsigned *serial) {
    unsigned tex = dmg_picture(hd, zone);
    if (px) *px = tex ? g_pic : 0;
    if (w) *w = g_pic_w;
    if (h) *h = g_pic_h;
    if (serial) *serial = g_pic_serial;
    return tex;
}

/* On the HUD: over the silhouette of the atlas (the page's background 0x100), the picture with 0xC0FFFFFF over (0.766,
   0.788, 0.15, 0.196). */
static void damage_picture(const RaceHud *hd, const PhysProbe *pr) {
    float x = g_zx + 0.766f * g_zw, y = g_zy + 0.788f * g_zh, w = 0.15f * g_zw, h = 0.196f * g_zh;
    unsigned tex = dmg_picture(hd, pr->tread_zone);
    if (tex) glview_draw_sub(tex, x, y, w, h, 0, 0, 1, 1, ARGB(C_LIGHT));
}
/* The pages 2 to 5 unavailable (sub_51E260, sub_51C600): for the player's car with its ignition off; for an AI car (the
   player's under Toggle AI Control too) on any page but 0 and 6. The text (through the dictionary) left-aligned at
   trunc(0.882 Wz) - trunc(Wz / 1024 x half its width at scale 1), at trunc(0.796 Hz) (page 5: 0.882 / 0.866), in the
   value colour at the base scale. */
static int page_unavailable(const RaceHud *h) {
    if (h->control == 0) return !h->ignition;
    return g_page != 0 && g_page != 6;
}

static void unavailable_text(int page) {
    static const char *const text[4] = {"Pit Menu Unavailable", "Vehicle Status Unavailable", "Driving Aids Unavailable",
                                        "Extra Info Unavailable"};
    const char *s = lang_tr(text[page - 2]);
    int x0 = (int)(0.882f * g_zw), y0 = (int)((page == 5 ? 0.866f : 0.796f) * g_zh), half = (int)text_w(&g_font, s, 1.0f) / 2;
    int x = (int)((float)x0 - g_bsx * (float)half);
    g_fsx = g_bsx;
    g_fsy = g_bsy;
    text_draw(&g_font, g_zx + (float)x, g_zy + (float)y0, g_fsx, g_fsy, C_VALUE, s);
}

/* Page 3, Vehicle status. */
static void page_status(const RaceHud *h, const PhysProbe *pr) {
    HudPageText t;
    hud_page_text(3, h, h->watched_ai, &t);
    damage_picture(h, pr);
    line_lv(0.936f, 0.941f, 0.874f, t.line[0].label, t.line[0].value, C_LABEL, C_VALUE, 0.87f);
    line_lv(0.936f, 0.941f, 0.898f, t.line[1].label, t.line[1].value, C_LABEL, C_VALUE, 0);
    line_lv(0.805f, 0.875f, 0.80f, t.tyre[0], t.tyre[1], 0xFFBABABAu, 0xFFBABABAu, 0);
    line_lv(0.805f, 0.875f, 0.965f, t.tyre[2], t.tyre[3], 0xFFBABABAu, 0xFFBABABAu, 0);
}

/* Page 4, Driving aids: the icons with their labels at 0.8 of the base scale, each label through the dictionary
   (sub_51C600, 0051D54B "Invulnerable" ... 0051D80E "Reverse"; before 27 November 2026 the port drew them in English). */
static void page_aids(void) {
    HudPageText t;
    int k;
    hud_page_text(4, 0, -1, &t);
    g_fsx = 0.8f * g_bsx;
    g_fsy = 0.8f * g_bsy;
    for (k = 0; k < 12; k++) {
        int row = k / 2, right = k & 1;
        float u0 = right ? 487.0f : 462.0f, v0 = 362.0f + 25.1f * (float)row;
        const char *label = lang_tr(k_aid[k].label);
        zone_quad(right ? 0.884f : 0.852f, 0.781f + 0.036f * (float)row, 0.028f, 0.034f, u0, v0, u0 + 22.0f, v0 + 22.0f, t.aid_tint[k]);
        if (right) line_lv(0.916f, 0.916f, 0.791f + 0.036f * (float)row, 0, label, 0, C_LABEL, 0);
        else line_lv(0.85f, 0.85f, 0.791f + 0.036f * (float)row, label, 0, C_LABEL, 0, 0);
    }
}

/* Page 5, Extra info: the brake temperatures in the value colour. */
static void page_extra(void) {
    HudPageText t;
    static const float y[6] = {0.856f, 0.878f, 0.900f, 0.922f, 0.944f, 0.966f};
    int k;
    hud_page_text(5, 0, -1, &t);
    for (k = 0; k < 6; k++) {
        line_lv(0.885f, 0.893f, y[k], t.line[k].label, t.line[k].value, k >= 4 ? C_VALUE : C_LABEL, C_VALUE, k < 2 ? 1.0f : 0);
    }
}

/* Page 6, Race info. */
static void page_race(const RaceHud *h) {
    HudPageText t;
    static const float y[4] = {0.856f, 0.882f, 0.908f, 0.934f};
    int k;
    hud_page_text(6, h, h->watched_ai, &t);
    for (k = 0; k < 4; k++) line_lv(0.885f, 0.893f, y[k], t.line[k].label, t.line[k].value, C_LABEL, C_VALUE, k == 0 ? 1.0f : 0);
}

/* Page 2, Pit menu (spec_hud 8): label right-aligned at x0 + 10.5 c, value at x0 + 11.5 c, a frame round the selected
   line, scrolled to keep it in view. */
static void page_pit(void) {
    RacePitLine lines[28];
    int sel, n = race_pit_lines(lines, 28, &sel), k, fit, top = 0;
    float x0 = zx(0.782f), y0 = zy(0.806f), c, lh;
    g_fsx = g_bsx;
    g_fsy = g_bsy;
    c = text_w(&g_font, "WIJS", g_fsx) / 4.0f;
    lh = (float)(g_font.cell_h - 2) * g_fsy;
    if (lh < 1) lh = 12;
    fit = (int)((g_zy + g_zh - y0) / lh);
    if (fit < 1) fit = 1;
    if (sel >= fit) top = sel - fit + 1;
    for (k = top; k < n && k - top < fit; k++) {
        float y = y0 + (float)(k - top) * lh;
        text_draw(&g_font, x0 + 10.5f * c - text_w(&g_font, lines[k].label, g_fsx), y, g_fsx, g_fsy, C_LABEL, lines[k].label);
        text_draw(&g_font, x0 + 11.5f * c, y, g_fsx, g_fsy, C_VALUE, lines[k].value);
        if (k == sel) {
            float right = g_zw < 300 ? x0 + 250.0f : g_zx + g_zw - 15.0f;
            unsigned col = ARGB(0xFFFFFF80u);
            glview_rect(x0, y, right - x0, 2, col);
            glview_rect(x0, y + lh - 2, right - x0, 2, col);
            glview_rect(x0, y, 1, lh, col);
            glview_rect(right - 1, y, 1, lh, col);
        }
    }
}

/* ---------- stats bar and tachometer (spec_hud 5) ---------- */

static void stats_bar(const RaceHud *h) {
    const RaceStanding *st;
    int me, n = standings(&st, &me), extra = settings_value("Show Extra Lap", 0) > 0.5f, laps = h->laps + extra;
    char b[32];
    if (h->laps_total > 0 && laps > h->laps_total) laps = h->laps_total;
    if (h->laps_total > 0) snprintf(b, sizeof(b), " %d/%d", laps, h->laps_total);
    else snprintf(b, sizeof(b), " %d/--", laps);
    line_lv(0.51f, 0.516f, 0.924f, lang_tr(extra ? "LAP:" : "LAPS:"), b, C_LABEL, C_VALUE, 1.0f);
    /* The watched car's place (sub_4B6EA0). */
    if (h->watched_ai >= 0) me = watched_row(st, n, h->watched_ai);
    snprintf(b, sizeof(b), " %d/%d", me + 1, n > 0 ? n : 1);
    line_lv(0.51f, 0.516f, 0.898f, lang_tr("POS:"), b, C_LABEL, C_VALUE, 0);
}

static void tachometer(const RaceHud *h) {
    char b[32];
    int gear = h->gear, kph = settings_value("Speed Units", 1) > 0.5f;
    float sx, sy, w;
    if (!g_needle_tried) {
        g_needle_tried = 1;
        g_needle = hud_texture("NEEDLE.TGA");
    }
    /* Gear of the watched car (sub_4B5FB0: R, N or the digit), red while its engine turns faster than its upshift point,
       yellow otherwise (sub_51C120). The game writes '0' + gear, one character (a tenth gear would be ':'); a gear past
       the ninth (the engine's extension, manual "More than seven forward gears (an extension of the engine)") is its
       number in full, centred where one digit is. */
    if (gear >= 10) {
        float one, all;
        snprintf(b, sizeof(b), "%d", gear);
        one = text_w(&g_font, "8", g_bsx * 1.32f);
        all = text_w(&g_font, b, g_bsx * 1.32f);
        text_draw(&g_font, zx(0.675f) + 0.5f * (one - all), zy(0.828f), g_bsx * 1.32f, g_bsy * 1.12f, h->up_rpm < h->rpm ? 0xFFFF0000u : C_VALUE, b);
    } else {
        snprintf(b, sizeof(b), "%c", gear < 0 ? 'R' : gear == 0 ? 'N' : (char)('0' + gear));
        text_draw(&g_font, zx(0.675f), zy(0.828f), g_bsx * 1.32f, g_bsy * 1.12f, h->up_rpm < h->rpm ? 0xFFFF0000u : C_VALUE, b);
    }
    /* Speed, right-aligned on 0.68 (|v| x 3.6 or x 2.2369363, rounded to the nearest, ties to even), then the unit. */
    snprintf(b, sizeof(b), "%ld", lrintf(fabsf(h->speed) * (kph ? 3.6f : 2.2369363f)));
    sx = 1.25f * g_bsx;
    sy = 1.25f * g_bsy;
    w = text_w(&g_font, b, sx);
    text_draw(&g_font, zx(0.68f) - w, zy(0.951f), sx, sy, C_VALUE, b);
    text_draw(&g_font, zx(0.682f), zy(0.959f), 0.8f * g_bsx, 0.8f * g_bsy, C_VALUE, kph ? " KPH" : " MPH");
    /* Fuel "litres/laps" in green, only for the player's car (sub_4B9110). */
    if (h->watched_ai < 0) {
        fuel_text(b, sizeof(b), h);
        text_draw(&g_font, zx(0.68f), zy(0.93f), 0.75f * g_bsx, 0.75f * g_bsy, C_GREEN, b);
    }
    /* The needle: its picture centred on the dial's pivot, turned clockwise from 225 to 15 degrees over the scale, the
       full scale the watched car's rev limit at its factory setting in rpm (sub_5A1630 +0x3CC8, read at each frame; 0
       when not above 0: the needle stays at 225). */
    if (g_needle.tex) {
        float inv = h->full_rpm > 0 ? 1.0f / h->full_rpm : 0.0f;
        float f = h->rpm * inv, deg = 225.0f - f * 210.0f, th = deg * 0.01745433f;
        float nw = (float)(int)((float)g_needle.w * 0.00125f * g_zw), nh = (float)(int)((float)g_needle.h * 0.0016666667f * g_zh);
        float cx = g_zx + (float)(int)(0.682f * g_zw), cy = g_zy + (float)(int)(0.888f * g_zh);
        float r = sqrtf(nh * nh * 0.25f + nw * nw * 0.25f), al = r > 0 ? asinf(0.5f * nw / r) : 0;
        float xy[8], uv[8] = {0, 0, 0, 1, 1, 1, 1, 0};
        xy[0] = cx + r * cosf(th + al);
        xy[1] = cy - r * sinf(th + al);
        xy[2] = cx - r * cosf(th - al);
        xy[3] = cy + r * sinf(th - al);
        xy[4] = cx - r * cosf(th + al);
        xy[5] = cy + r * sinf(th + al);
        xy[6] = cx + r * cosf(th - al);
        xy[7] = cy - r * sinf(th - al);
        glview_draw_quad(g_needle.tex, xy, uv, ARGB(0xFFFFFFFFu));
    }
}

/* ---------- icons (spec_hud 9) ---------- */

static void icons(const RaceHud *h) {
    int mode = (int)settings_value("Display Icons", 2), list[16], n = 0, k, flags;
    float sx = 1.5f * g_bsx, sy = 1.5f * g_bsy, x = zx(0.01f), y = zy(0.015f);
    char text[64];
    if (mode <= 0 || !g_icons.tex) return;
    flags = race_flags(text, sizeof(text));
    /* The watched car's blue flag (sub_4B6190): the port raises it for the player's car. */
    if ((flags & RACE_FLAG_BLUE) && h->watched_ai < 0) list[n++] = 95;
    if (h->finish_status == 3) list[n++] = 93;
    if (h->penalty == 2) list[n++] = 102;
    if (h->penalty == 1) list[n++] = 103;
    /* White flag (sub_4B8D70 as a landmark): the last lap begun less than 100 m ago, or the line less than 100 m ahead
       on the lap before it; lap distance and lap of the AIW (wp_score, lap_length). */
    if (((int)settings_value("One Lap To Go Warning", 1) & 2) && h->session == 7 && h->laps_total > 0 &&
        ((h->laps == h->laps_total - 1 && h->lap_dist < 100.0f) ||
         (h->laps == h->laps_total - 2 && h->lap_dist > track_lap_length() - 100.0f)))
        list[n++] = 99;
    if (h->finish_status == 1 ||
        (h->laps_total > 0 && h->laps >= h->laps_total - 1 && h->lap_dist > track_lap_length() - 100.0f && h->session == 7))
        list[n++] = 96;
    if (h->pits_closed) list[n++] = 100;
    /* Yellow (sub_4B60D0): a local yellow where the car is; under a caution its first half of each second, or in the queue
       lit while the caution is pending or the safety car is out. */
    if (h->yellow_lit) list[n++] = 92;
    if (mode == 2) {
        /* Overheating (130, sub_4B8CC0), low fuel (98, sub_4B8D30: under 0.05 x Fuel Consumption Multiplier of the
           tank), the pit request (140 for states 1 to 3; the test of sub_4B6030 gives 0 or 1, so 141 never shows). */
        if (h->overheat) list[n++] = 130;
        if (h->fuel_low) list[n++] = 98;
        if (h->pit_state >= 1 && h->pit_state <= 3) list[n++] = 140;
    }
    for (k = 0; k < n; k++) x += icon_draw(list[k], x, y, sx, sy, 0xFFFFFFFFu);
}

/* ---------- Automap (spec_hud 11, sub_4B9E70): the lap as a line with a numbered dot per car ---------- */

/* One dot: the glyph of FTINGAME01 at scale 0.7, centred on its place along the line (its width and (cell - 2) height
   measured at that scale, sub_5E2E70), its pen placed in units of the scale and rounded (ties to even), the cell drawn
   from (pen + 0.5) x 0.7. */
static void map_dot(int glyph, float frac, float line_y, unsigned rgb) {
    const HudFont *f = &g_icons;
    int g = glyph - 32;
    float cx, w, h, u0, v0;
    long px, py;
    if (!f->tex || g < 0 || g >= f->glyphs) return;
    if (frac < 0) frac = 0;
    if (frac > 1.0f) frac = 1.0f;
    w = (float)(int)(0.7f * (float)f->width[g]);
    h = (float)(int)(0.7f * (float)(f->cell_h - 2));
    cx = g_zx + 0.018f * g_zw + frac * (0.546f * g_zw);
    px = lrintf((cx - w * 0.5f) * 1.4285715f);
    py = lrintf((line_y - h * 0.57f) * 1.4285715f);
    u0 = (float)((g % f->cols) * f->cell_w + 1) / (float)f->tex_w;
    v0 = (float)((g / f->cols) * f->cell_h + 1) / (float)f->tex_h;
    /* The game's colours have no alpha: the glyph is drawn without blending (sub_5E2D00), the port draws it opaque. */
    glview_draw_sub(f->tex, ((float)px + 0.5f) * 0.7f, ((float)py + 0.5f) * 0.7f, f->cell_w * 0.7f, f->cell_h * 0.7f, u0, v0,
                    u0 + (float)(f->cell_w - 1) / (float)f->tex_w, v0 + (float)(f->cell_h - 1) / (float)f->tex_h, ARGB(0xFF000000u | rgb));
}

/* Its conditions: Automap's bit of the session (1 race, 2 others), the stats bar shown, not at the monitor. The places
   from the last down to the leader, then the safety car (glyph 91) while it is shown; a car still racing (finish status
   0; a remote car only within 5 s of its last news, none offline). Colours by priority: the player's car red, the
   watched car 0x6040FF, the car it must follow in a caution queue or a rolling formation 0xE0E060, the leader 0x60C060,
   the safety car 0x909090, the others 0x60A0E0. Glyph 33 + place - 1 (90 from the 56th). Its place: the scoring distance
   over the lap, held to [0, 1]; a car in the pit lane on a point of a branch 0.005 of the height up when the point's pit
   side is set (its lane joins the lap on the side wp_perp points away from, sub_41ACB0), else down (race_map_lane),
   every car alike (the safety car too, sub_4B9E70 tests it the same way). */
static void automap(const RaceHud *h) {
    const RaceStanding *st;
    int me, n = standings(&st, &me), k, bits = (int)settings_value("Automap", 3);
    float L = track_lap_length(), line_y = zy(0.976f);
    AiScore sc;
    if (!(bits & (h->session == 7 ? 1 : 2)) || settings_value("HUD Race Stats", 1) < 0.5f || L < 1.0f || !g_icons.tex) return;
    glview_rect(zx(0.018f), line_y, zx(0.564f) - zx(0.018f), 1.0f, RGBA8(255, 255, 255, 255));
    for (k = n - 1; k >= 0; k--) {
        float d = 0;
        unsigned col;
        if (st[k].status != 0) continue;
        if (st[k].player) {
            d = h->watched_ai < 0 ? h->lap_dist : race_player_lap_dist();
            col = 0xFF0000u;
        } else {
            ai_timing(st[k].ai, 0, 0, &d, 0);
            col = st[k].ai == h->watched_ai ? 0x6040FFu : st[k].ai == h->follow ? 0xE0E060u : k == 0 ? 0x60C060u : 0x60A0E0u;
        }
        map_dot(k < 55 ? 33 + k : 90, d / L, line_y + (float)race_map_lane(st[k].player ? -1 : st[k].ai) * 0.005f * g_zh, col);
    }
    if (ai_sc_score(&sc)) map_dot(91, sc.dist / L, line_y + (float)race_map_lane(-2) * 0.005f * g_zh, h->follow == -2 ? 0xE0E060u : 0x909090u);
}
/* ---------- the frame ---------- */

/* The HUD's zone (spec_hud 2): the interface's zone of the screen (display.h, spec_pc_video 4.1, Config.ini's
   WidescreenUI read once at start), the base scale of its text (Wz / 1024, Hz / 768). */
static void zone(float screen_w, float screen_h) {
    UiZone z;
    display_zone_for((int)screen_w, (int)screen_h, display_keys()->widescreen_ui, &z);
    g_zy = (float)z.y;
    g_zh = (float)z.h;
    g_zw = (float)z.w;
    g_zx = (float)z.x;
    g_bsx = g_zw / 1024.0f;
    g_bsy = g_zh / 768.0f;
}

/* A text of the menus' kind on the help bar (sub_5BDC80; spec_pc_video 9.1): at a fraction of the zone, its measured
   width taken off when it ends there (justification 7) and half its measured height taken off (6 and 7 centre it
   vertically), the starting point rounded (+ 0.5, truncated). */
static void replay_help_text(float fx, float fy, int to_the_left, float s, const char *t) {
    float w = text_w(&g_font, t, s), h = (float)(int)((float)(g_font.cell_h - 2) * s);
    float x = (float)(int)(g_zw * fx - (to_the_left ? w : 0) + 0.5f) + g_zx;
    float y = (float)(int)(g_zh * fy - 0.5f * h + 0.5f) + g_zy;
    text_draw(&g_font, x, y, s, s, 0xFFFFFFFFu, t);
}

/* Instant replay (spec_replay 5.1, notes E): black bars of 10 % of the screen height each when closed; once closed (or
   without Allow Letterboxing) the help bar (sub_4371A0): from 5 % to 95 % of the screen's width, about 92 % of its
   height (its top at 0.92 H - 3.5, x87 rounding), a white frame 7 px high, inside it 4 rows of orange (240, 64, 0) 2 px
   in, as long as the replay's progress over the width less 3. The keys in RFACTORFTHUD at the scale W / 1024 (both
   ways), each piece through the dictionary: three rows at 94, 96 and 98 % of the zone's height, centred on them; the
   keys end at 29 % (left) and 70 % (right) of its width, their actions start at 30 % and 71 %. The game's keys are the
   keyboard's arrows and Ctrl (sub_44AEC0); the Vita has none (~Vita Pad Bindings): its d-pad and L / R stand for them,
   by the port's key names. The driving HUD is not drawn meanwhile. */
static void replay_overlay(float sw, float sh) {
    static const char *const keys_pc[6] = {"Left Arrow:", "Control + Left Arrow:", "Down Arrow + Left Arrow:", "Up Arrow:",
                                           "Right Arrow:", "Down Arrow:"};
    static const char *const keys_vita[6] = {"D-Pad Left:", "L/R + D-Pad Left:", "D-Pad Down + Left:", "D-Pad Up:",
                                             "D-Pad Right:", "D-Pad Down:"};
    static const char *const acts[6] = {"Rewind", "Rewind Fast", "Rewind Slow", "Stop", "Fast Forward", "Slow Motion"};
    const char *const *keys = port_on(PORT_VITA_PAD_BINDINGS) ? keys_vita : keys_pc;
    float lb = replay_letterbox(), bar = lb * 0.1f * sh;
    int k;
    if (bar > 0) {
        glview_rect(0, 0, sw, bar, RGBA8(0, 0, 0, 255));
        glview_rect(0, sh - bar, sw, bar, RGBA8(0, 0, 0, 255));
    }
    if (replay_instant_state() != 1 || (lb < 0.999f && settings_value("Allow Letterboxing", 1) > 0.5f)) return;
    {
        float x0 = rintf(0.05f * sw), x1 = rintf(0.95f * sw), y0 = rintf(0.92f * sh - 3.5f), f = replay_progress();
        float xf, s = sw / 1024.0f;
        unsigned white = RGBA8(255, 255, 255, 255);
        if (f < 0) f = 0;
        if (f > 1) f = 1;
        xf = rintf(x0 + (x1 - x0 - 3.0f) * f + 2.0f);
        /* The frame: the game's four lines, one pixel each. */
        glview_rect(x0, y0, x1 - x0, 1.0f, white);
        glview_rect(x1, y0, 1.0f, 7.0f, white);
        glview_rect(x0, y0 + 7.0f, x1 - x0 + 1.0f, 1.0f, white);
        glview_rect(x0, y0, 1.0f, 7.0f, white);
        if (xf > x0 + 2.0f) glview_rect(x0 + 2.0f, y0 + 2.0f, xf - x0 - 2.0f, 4.0f, RGBA8(240, 64, 0, 255));
        for (k = 0; k < 6 && g_font.tex; k++) {
            static const float rows[3] = {0.94f, 0.96f, 0.98f};
            replay_help_text(k < 3 ? 0.29f : 0.70f, rows[k % 3], 1, s, lang_tr(keys[k]));
            replay_help_text(k < 3 ? 0.30f : 0.71f, rows[k % 3], 0, s, lang_tr(acts[k]));
        }
    }
}

/* The game's box (sub_4BBBB0, sub_4BC010, sub_4BB770; spec_interface_restante 1): in the zone (Xz, Yz, Wz, Hz), its width
   Wz x s x 0.25 / Hz of Wz, its height (n + 1) x 0.035 x s of Hz, centred; two layers of HUDTEXTURE.TGA stretched over it
   ((154, 216)-(506, 275) tinted 0xC0202020, then the rounded frame (154, 278)-(506, 337) in white); line k centred at
   0.5 + (k + 1 - (n + 1) / 2) x 0.035 s of Hz, its rectangle 90 % of the box wide and 0.9 x 0.035 s high, outlined by
   one-pixel opaque lines (0x606000 under the pointer, 0x3E4040 else), its text in RFACTORFTHUD centred, scaled
   Hz x s / 600, yellow under the pointer, white else. s opens from 0 by s = min(1, sqrt(s^2 + 10 dt)) before each frame. */
static float g_exit_s;
static uint64_t g_exit_seen;

static float exit_zone(float screen_w, float screen_h, float *zx, float *zy, float *zw) {
    *zx = g_zw > 0 ? g_zx : 0;
    *zy = g_zw > 0 ? g_zy : 0;
    *zw = g_zw > 0 ? g_zw : screen_w;
    return g_zh > 0 ? g_zh : screen_h;
}

static int game_exit_line(int n, float s, float screen_w, float screen_h, int k, float *x, float *y, float *w, float *h) {
    float zx, zy, zw, zh = exit_zone(screen_w, screen_h, &zx, &zy, &zw);
    float wf = zw * s * 0.25f / zh, yk = 0.5f + ((float)(k + 1) - 0.5f * (float)(n + 1)) * 0.035f * s;
    *x = (0.5f - 0.45f * wf) * zw + zx;
    *w = 0.9f * wf * zw;
    *y = (yk - 0.45f * 0.035f * s) * zh + zy;
    *h = 0.9f * 0.035f * s * zh;
    return 1;
}

static void game_exit_box(const char *const *labels, int n, int sel, float screen_w, float screen_h) {
    float zx, zy, zw, zh = exit_zone(screen_w, screen_h, &zx, &zy, &zw);
    float s, wf, hf, x0, y0, bw, bh, dt;
    uint64_t now = thread_now_us();
    int k;
    /* A box drawn again after a pause of its frames is a new opening. */
    dt = g_exit_seen ? (float)(now - g_exit_seen) * 1e-6f : 1.0f;
    if (!g_exit_seen || dt > 0.25f) {
        g_exit_s = 0;
        dt = 1.0f / 60.0f;
    }
    g_exit_seen = now;
    if (g_exit_s < 1.0f) g_exit_s = fminf(1.0f, sqrtf(g_exit_s * g_exit_s + 10.0f * fabsf(dt)));
    s = g_exit_s;
    wf = zw * s * 0.25f / zh;
    hf = (float)(n + 1) * 0.035f * s;
    x0 = (0.5f - 0.5f * wf) * zw + zx;
    y0 = (0.5f - 0.5f * hf) * zh + zy;
    bw = wf * zw;
    bh = hf * zh;
    atlas_quad(x0, y0, bw, bh, 154.0f, 216.0f, 506.0f, 275.0f, 0xC0202020u);
    atlas_quad(x0, y0, bw, bh, 154.0f, 278.0f, 506.0f, 337.0f, 0xFFFFFFFFu);
    for (k = 0; k < n; k++) {
        float x, y, w, h;
        unsigned c = k == sel ? RGBA8(0x60, 0x60, 0x00, 255) : RGBA8(0x3E, 0x40, 0x40, 255);
        game_exit_line(n, s, screen_w, screen_h, k, &x, &y, &w, &h);
        glview_rect(x, y, w, 1.0f, c);
        glview_rect(x + w - 1.0f, y, 1.0f, h, c);
        glview_rect(x, y + h - 1.0f, w, 1.0f, c);
        glview_rect(x, y, 1.0f, h, c);
    }
    for (k = 0; k < n; k++) {
        float sc = zh * s / 600.0f, cy = (0.5f + ((float)(k + 1) - 0.5f * (float)(n + 1)) * 0.035f * s) * zh + zy;
        float tw = text_w(&g_font, labels[k], sc);
        text_draw(&g_font, 0.5f * zw + zx - 0.5f * tw, cy - 0.5f * (float)g_font.cell_h * sc, sc, sc, k == sel ? 0xFFFFFF00u : 0xFFFFFFFFu,
                  labels[k]);
    }
}

/* Without HUDTEXTURE.TGA the game has no box to show: its texture is the HUD's atlas (dword_AB98A4 of sub_517930, else
   HUDTEXTURE.TGA read from RFHUD.MAS, sub_4BCFA0), and without it no polygon is made; the drawing (sub_4BC010) then
   does nothing, neither the layers nor the lines nor the texts, and the box's scale, grown only there, stays at the 0
   of its opening (sub_4BBF70): the pointer's rectangles have no width (sub_4BB770), so the button let go picks nothing
   (sub_4BB8D0, the box's only input) and the box stays open, unseen. The port does the same; on the console the keys
   of ~Exit Box Keys still pick a line. */
int hud_exit_menu_line(const char *const *labels, int n, float screen_w, float screen_h, float px, float py) {
    float x, y, w, h;
    int i;
    (void)labels;
    if (n <= 0 || !g_atlas.tex) return -1;
    /* The game's rectangles (the line's, strict inequalities, sub_4BB770). */
    for (i = 0; i < n; i++) {
        game_exit_line(n, g_exit_s > 0 ? g_exit_s : 1.0f, screen_w, screen_h, i, &x, &y, &w, &h);
        if (px > x && px < x + w && py > y && py < y + h) return i;
    }
    return -1;
}

void hud_exit_menu(const char *const *labels, int n, int sel, float screen_w, float screen_h) {
    if (n <= 0 || !g_atlas.tex) return;
    game_exit_box(labels, n, sel, screen_w, screen_h);
}

/* The vehicles' labels (spec_commandes 12.1): on with Display Vehicle Labels' single-player bit (1), on the network its
   multiplayer bit (2: the key's default 2 shows them in multiplayer only), up to 3 of the view (race_labels), each in the
   HUD's font at 0.55 - 0.275 x distance / range of the screen's scale, white, centred over its point. With them off,
   Display Laggy Labels (Multiplayer.ini, 0 by default) labels the laggy remote cars alone, each with NetProblem.bmp after
   its text, a square of the text's height and 4 pixels, its white faded in and out over each second of the clock
   (sub_4BA630, sub_4B7D20, sub_4B7CC0). */
static void labels_draw(float screen_w, float screen_h) {
    RaceLabel lab[3];
    int n, i, on = ((int)settings_value("Display Vehicle Labels", 2) & (net_active() ? 2 : 1)) != 0;
    if (!on && !(net_active() && net_option("Display Laggy Labels", 0) > 0.5f)) return;
    n = race_labels(lab, 3, screen_w, screen_h, !on);
    for (i = 0; i < n; i++) {
        float sx = (g_bsx > 0 ? g_bsx : 1.0f) * lab[i].size / 0.55f, sy = (g_bsy > 0 ? g_bsy : 1.0f) * lab[i].size / 0.55f;
        float w = text_w(&g_font, lab[i].text, sx), x0 = floorf(lab[i].x - 0.5f * w), y0 = floorf(lab[i].y - 20.0f * sy);
        text_draw(&g_font, x0, y0, sx, sy, 0xFFFFFFFFu, lab[i].text);
        if (!on && lab[i].laggy && g_netproblem.tex) {
            double f = fmod(race_clock(), 1.0);
            float a = (float)(f >= 0.5 ? 1.0 - (f - 0.5) * 2.0 : f * 2.0), hgt = g_font.cell_h * sy;
            unsigned alpha = (unsigned)(a * 255.0f + 0.5f);
            glview_draw_sub(g_netproblem.tex, x0 + w + 3.0f, y0 - 2.0f, hgt + 4.0f, hgt + 4.0f, 0, 0, 1, 1, ARGB((alpha << 24) | 0xFFFFFFu));
        }
    }
}

/* Show Seating (Multiplayer.ini, 0 by default; sub_51E260 -> sub_51B0E0, sub_51B1B0): with the vehicle labels on (their
   multiplayer bit on the network, their single-player bit off line), the four seats of the car the cameras show as
   FTINGAME01's seat (code 248) at 0 and 27 across, 50 and 77 down (of 800 x 600 of the zone, the font at the zone's
   width / 800), dark grey past its drivers, yellow for a driver's seat, red for this machine's own; on the network
   "STATUS: " and this machine's role (Driver, Passenger, Spectator) at (0, 106), yellow, in the font 0 at half that
   scale. */
static void seating_draw(void) {
    int count, own, role, i;
    float sx = g_zw / 800.0f, sy = g_zh / 600.0f;
    if (net_option("Show Seating", 0) < 0.5f || !((int)settings_value("Display Vehicle Labels", 2) & (net_active() ? 2 : 1))) return;
    race_seating(&count, &own, &role);
    for (i = 0; i < 4; i++) {
        unsigned c = i >= count ? 0xFF444444u : 0xFFFFFF00u;
        if (i == own) c = 0xFFFF0000u;
        icon_draw(248, zx((float)(27 * (i % 2)) / 800.0f), zy((float)(50 + 27 * (i / 2)) / 600.0f), sx, sy, c);
    }
    if (net_active() && role >= 0) {
        const HudFont *f = g_font0.tex ? &g_font0 : &g_font;
        char text[96];
        snprintf(text, sizeof(text), "%s%s", lang_tr("STATUS: "),
                 lang_tr(role == 3 ? "Driver" : role == 2 ? "Passenger" : role == 1 ? "Steward" : "Spectator"));
        text_draw(f, zx(0), zy(106.0f / 600.0f), 0.5f * sx, 0.5f * sy, 0xFFFFFF00u, text);
    }
}

/* Logo Seconds (sub_4371A0, spec_affichage_restes 6): with the replay's bars wholly open, for the first N seconds of the
   session's clock (stopped in a pause), RFACTOR_LOGO.TGA in a square of S = 0.1625 x the screen's height in the top
   left corner of the screen, centred in it: S sin(t pi / 3) over the first 1.5 s, S sin((N - t) pi / 3) over the last
   1.5 s, S between, nothing at 0 or less. Blended by its alpha, its corners on the pixels' centres (Direct3D 9): half a
   pixel on in the port. Under the rest of the HUD. */
static void logo(float screen_h) {
    int n = (int)settings_value("Logo Seconds", 0.0f);
    double t = race_clock(), full = (double)screen_h * 0.1 * 1.625, s = full;
    float m;
    if (n == 0 || replay_letterbox() != 0.0f || !g_have_mas) return;
    if (!g_logo_tried) {
        g_logo_tried = 1;
        g_logo = hud_texture("RFACTOR_LOGO.TGA");
    }
    if (!g_logo.tex) return;
    if (t < 1.5) {
        s = sin(t * 1.0471976) * full;
    } else if ((double)n - 1.5 < t) {
        double a = ((double)n - t) * 1.0471976;
        s = sin(a < 0.0 ? 0.0 : a) * full;
    }
    if (s <= 0.0) return;
    m = (float)((full - s) * 0.5);
    glview_draw_sub(g_logo.tex, m + 0.5f, m + 0.5f, (float)s, (float)s, 0.0f, 0.0f, 1.0f, 1.0f, 0xFFFFFFFFu);
}

void hud_frame(const HudInput *in, float dt, int visible, float screen_w, float screen_h) {
    /* The zone is worked out again whenever the screen changes size (a window on a PC). */
    static float zone_w, zone_h;
    RaceHud h;
    PhysProbe pr;
    logo(screen_h);
    if (race_instant_active()) {
        if (g_loaded && (zone_w != screen_w || zone_h != screen_h)) {
            zone(screen_w, screen_h);
            zone_w = screen_w;
            zone_h = screen_h;
        }
        replay_overlay(screen_w, screen_h);
        return;
    }
    if (!g_loaded) return;
    if (zone_w != screen_w || zone_h != screen_h) {
        zone(screen_w, screen_h);
        zone_w = screen_w;
        zone_h = screen_h;
    }
    {
        /* The black bars of the way back to the monitor (No AI Control 0, sub_4BCE50), as the instant replay's. */
        float bar = race_letterbox() * 0.1f * screen_h;
        if (bar > 0) {
            glview_rect(0, 0, screen_w, bar, RGBA8(0, 0, 0, 255));
            glview_rect(0, screen_h - bar, screen_w, bar, RGBA8(0, 0, 0, 255));
        }
        /* The TV channel's module 0 (a cinematic script's walk along the grid): its background 2, 50 % black from 256 to
           768 of the overlay's 1024 x 768, the whole width (sub_517930; spec_mods_seuls 7). */
        if (race_tv_band()) glview_rect(0, screen_h * (256.0f / 768.0f), screen_w, screen_h * (512.0f / 768.0f), RGBA8(0, 0, 0, 128));
    }
    g_time += dt;
    /* The watched car's (dword_756A64): ours, or the one watched from it. */
    race_hud_car(race_follow_ai(), &h);
    phys_probe(&pr);
    hud_commands(in, visible);
    /* Display Vehicle Labels: the single-player bit turned over (the multiplayer bit kept), on the network the
       multiplayer bit (sub_4BA630). Toggle Overlays: Broadcast
       Overlay 0 / 1 (the overlays themselves are the broadcast HUD's). */
    if (in->toggle_labels) settings_put("Display Vehicle Labels", (float)((int)settings_value("Display Vehicle Labels", 2) ^ (net_active() ? 2 : 1)));
    if (in->toggle_overlays) settings_put("Broadcast Overlay", settings_value("Broadcast Overlay", 1) != 0 ? 0.0f : 1.0f);
    labels_draw(screen_w, screen_h);
    seating_draw();
    /* Icons first; then, while the camera shows the HUD, the backgrounds and the three parts. */
    icons(&h);
    if (visible) {
        int stats = settings_value("HUD Race Stats", 1) > 0.5f, tach = settings_value("HUD Tachometer", 1) > 0.5f;
        int mfd = mfd_shown();
        if (stats) zone_quad(0.002f, 0.89f, 0.618f, 0.107f, 0, 146, 494, 210, C_DARK);
        if (tach) {
            /* A round dial whatever the screen: its width follows the height. */
            float th = 0.232f, tw = 0.164f * (g_zh / g_zw) * 1.3333334f;
            zone_quad(0.682f - 0.5f * tw, 0.77f, tw, th, 0, 0, 131, 135, C_LIGHT);
        }
        if (mfd) {
            if (g_page == 2 || g_page == 3 || g_page == 4) zone_quad(0.767f, 0.775f, 0.23f, 0.222f, 4, 216, 149, 323, C_DARK);
            else zone_quad(0.767f, 0.845f, 0.23f, 0.153f, 4, 216, 149, 323, C_DARK);
            /* Page 3's background 0x100 (sub_517760): the pit page's, then the atlas's silhouette, page unavailable too. */
            if (g_page == 3) zone_quad(0.766f, 0.788f, 0.15f, 0.196f, 0, 384, 128, 512, C_LIGHT);
        }
        if (stats) stats_bar(&h);
        if (tach) tachometer(&h);
        if (mfd) {
            int na = g_page >= 2 && g_page <= 5 && page_unavailable(&h);
            switch (na ? -1 : g_page) {
            case -1: unavailable_text(g_page); break;
            case 0: page_standard(&h); break;
            case 1: page_standings(&h); break;
            case 2: page_pit(); break;
            case 3: page_status(&h, &pr); break;
            case 4: page_aids(); break;
            case 5: page_extra(); break;
            default: page_race(&h); break;
            }
        }
    }
    draw_messages(dt);
    automap(&h);
    {
        /* Port tool "rmapshow": the reflection mappers' maps, a row each at the top left (faces +x, -x, +y, -y, +z, -z). */
        unsigned faces[6];
        int k, f, n;
        for (k = 0; k < track_mappers(); k++) {
            n = track_rmap_faces(k, faces);
            for (f = 0; f < n; f++) {
                if (faces[f]) glview_draw_sub(faces[f], 8.0f + 100.0f * (float)f, 8.0f + 100.0f * (float)k, 96.0f, 96.0f, 0, 0, 1, 1, ARGB(0xFFFFFFFFu));
            }
        }
    }
}
