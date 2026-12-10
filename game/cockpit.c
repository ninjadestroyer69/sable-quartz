/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "cockpit.h"
#include "rearview.h"
#include "display.h"
#include "plat.h"
#include "port.h"
#include "prof.h"

#include "image.h"
#include "lang.h"
#include "settings.h"


#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

enum { G_SPEED, G_TACH, G_WATER, G_OIL, G_OILPRESS, G_FUELPRESS, G_FUEL, G_COUNT };

/* The texture a gauge or a readout shows on its cockpit material. The game marks it a render target: each frame it
   copies the file's picture into it and the GPU draws the needles or the glyphs over it (spec_aiguilles). The port
   does the same only on request (gpufaces in vita3k.txt, glview_target_mode). By default, on the console as in the
   emulator, the CPU composes the picture, only where it changed, and writes that rectangle in place into one of three
   one-level textures shown in turn (one level as the game's targets, spec_aiguilles 1.1): the GPU may still read the
   two others (triple buffering), so neither a new texture, nor glGenerateMipmap, nor a wait for the GPU is needed.
   "facemips" in vita3k.txt keeps the former path (a new texture with its mips at each change, glview_single_level_mode
   2) for comparisons.
   Any cockpit display (gauge, readout, the LCD's pages) uses it the same way:
   - face_init(face, picture, w, h) once; face.tex is what its material samples (cockpit_texture);
   - GPU (face.gpu): face_open copies the picture back, then glview_draw_quad / glview_draw_sub draw over it with
     SRC_ALPHA / INV_SRC_ALPHA and the alpha test, face_close ends it; glview_target_bind(0, 0) once all are done;
   - CPU: face_restore puts the picture back over a rectangle of face.px, the caller paints there, face_changed
     notes that rectangle (several may follow), face_flush sends them; face_flush each frame also finishes a write
     that had to wait. */
#define FACE_RING 3
/* Rectangles (x0, y0, x1, y1) of a face: a change far from another (the two tyres of the LCD's page 3, two lines of
   the standings) stays its own rectangle; rectangles that touch are merged, all of them into one when the list is
   full. */
#define FACE_RECTS 8
typedef struct RectList {
    int n;
    int r[FACE_RECTS][4];
} RectList;
typedef struct Face {
    int w, h;
    int gpu;                 /* drawn into target by the GPU */
    GlTarget target;
    GlTex bg;                /* GPU: the file's picture */
    uint8_t *px;             /* CPU: the composed picture */
    GlTex ring[FACE_RING];   /* CPU: the textures written in turn */
    unsigned shown[FACE_RING]; /* frame each ring texture was last shown */
    int cur;
    RectList pend[FACE_RING]; /* rectangles each ring texture still lacks */
    int dirty;               /* a change waits for a free ring texture */
    int mipped;              /* "facemips" (or no room for three whole textures): a new texture with mips at each change */
    unsigned tex;            /* what the cockpit samples */
} Face;

/* CPU path of the needles (port): where a needle picture can colour a pixel, as boxes in its texture coordinates (u0,
   v0, u1, v1), each over a band of texel rows: together they hold every point whose bilinear footprint reaches a
   texel of non-zero alpha. n = 0: the picture is transparent everywhere and draws nothing. */
#define SHAPE_BANDS 24
typedef struct NeedleShape {
    int n;
    float box[SHAPE_BANDS][4];
} NeedleShape;

/* Pixels of a face, row by row: columns lo[y]..hi[y]-1 of rows y0..y1-1 (none where lo >= hi). safe: a needle's
   pixels that all sample its picture away from the edges (raster_needle's short path). */
typedef struct Spans {
    int y0, y1;
    int16_t *lo, *hi;
    int safe;
} Spans;

typedef struct Gauge {
    float range[4];      /* min, max, begin angle, end angle (degrees, 0 = 3 o'clock, 90 = up) */
    float needle[2];     /* needle quad scale of the needle texture's size */
    float center[2];     /* pivot, fraction of the background */
    int clockwise;
    float fit;           /* stored background pixels / source pixels */
    char background[64];
    char needle_map[64];
    char peak_map[64];
    uint8_t *bg_px, *nd_px, *pk_px;
    int bg_w, bg_h, nd_w, nd_h, pk_w, pk_h;
    GlTex nd, pk;        /* GPU: the needle and peak needle pictures */
    Face face;
    int bound;
    int rank;            /* the name that found the face: 0 Background, 1 and 2 the fallbacks (sub_565120) */
    char tex_name[64];   /* the face's texture */
    int posted;          /* the face holds the needles at quad_n / quad_p */
    float quad_n[8], quad_p[8];
    /* value: this frame's; prev: the last update's, from min (v - min); peak: the highest prev, from min, -FLT_MAX until
       the first update (sub_5664F0: the peak takes the previous frame's value, so it starts at min and never goes
       under it, spec_aiguilles 3). */
    float value, prev, peak;
    /* CPU: the needles' shapes, the pixels each one covers on the face now (sn, sp), and room for the next ones and
       for the pixels redone (tn, tp, redo), bg_h rows each in span_mem; row_mem: two float rows of bg_h. */
    NeedleShape nd_shape, pk_shape;
    int16_t *span_mem;
    float *row_mem;
    Spans sn, sp, tn, tp, redo;
} Gauge;

/* The face of a gauge (sub_565120, spec_aiguilles 2.2): the loaded texture named Background (the default below when the
   cockpitinfo gives none), else the first fallback's, else the second's; the fallbacks are tried after the given
   Background too. A name with a dot is compared whole, extension included; one without is compared with the loaded
   names without their extension (sub_5D8930). */
static const char *const k_prefix[G_COUNT] = {"Speedometer", "Tachometer", "WaterTemp", "OilTemp", "OilPressure", "FuelPressure", "FuelLevel"};
static const char *const k_default_bg[G_COUNT] = {"SPEEDO_COCKPIT.TGA",   "TAC_01.TGA",         "WATERTEMP_COCKPIT.TGA", "OILTEMP_COCKPIT.TGA",
                                                  "OILPRESS_COCKPIT.TGA", "FUEL_PRESS_COCKPIT.TGA", "FUEL_LEVEL_COCKPIT.TGA"};
static const char *const k_fallback_bg[G_COUNT][2] = {
    {0, 0}, {"TACH_01.TGA", "TACH_COCKPIT.TGA"}, {0, 0}, {0, 0}, {0, 0}, {"FUEL_COCKPIT.TGA", 0}, {0, 0},
};
#define G_RANKS 3
static const float k_default_range[G_COUNT][4] = {
    {0, 400, 302, 85}, {0, 10000, 302, 85}, {120, 280, 210, 330}, {120, 280, 210, 330}, {-3, 100, 210, 330}, {0, 12, 210, 330}, {0, 1, 210, 330},
};

enum { LED_RPM = 32, LED_LF = LED_RPM, LED_PSY, LED_PSR, LED_SL, LED_FR, LED_FY, LED_FB, LED_COUNT };
static const char *const k_status_led[LED_COUNT - LED_RPM] = {"LEDLF", "LEDPSY", "LEDPSR", "LEDSL", "LEDFR", "LEDFY", "LEDFB"};
static const char *const k_legacy_led[4] = {"LED182", "LED175", "LED170", "LED165"}; /* RPM slots 31..28 */

/* Bitmap font: a grid of cells from character 32, row-major, each glyph as wide as its first marker pixel. */
typedef struct Font {
    uint8_t *px;
    int w, h;
    int cell_w, cell_h, cols, count;
    unsigned char advance[224];
} Font;

/* Digital readouts drawn over their background material at the pen origin, scaled; the LCD shows the MFD's pages. The
   background is a material name, compared whole (sub_5D98B0: no extension taken off); the defaults name materials no
   installed car has (spec_lcd_tableau 1.1). */
enum { D_GEARS, D_SPEED, D_PLACE, D_LAPS, D_LCD, D_COUNT };
static const char *const k_digital[D_COUNT] = {"Gears", "Speed", "Place", "Laps", "LCD"};
static const char *const k_digital_font[D_COUNT] = {"FONTREAD", "FONTREAD", "FONTREAD", "FONTREAD", "FTIM24HUD"};
static const char *const k_digital_bg[D_COUNT] = {"READOUT.BMP", "READOUT.BMP", "READOUT.BMP", "READOUT.BMP", "LCD00.BMP"};

/* What a display draws over its background, in order, in the face's pixels as Direct3D 9 places them (a pixel is
   sampled at its integer coordinates, spec_aiguilles 7.2): glyph quads of its font, icons of the HUD's atlas, layers of
   the damage picture, flat rectangles blended, and the pit menu's frame drawn without blending. Two frames with the same
   list give the same picture: the list is the exact change test (a port choice; the game redraws every frame). */
enum { FI_GLYPH, FI_ATLAS, FI_DAMAGE, FI_RECT, FI_FRAME };
typedef struct FaceItem {
    unsigned char kind, layer;
    unsigned color; /* ARGB */
    float x0, y0, x1, y1;
    float u0, v0, u1, v1;
    unsigned serial; /* the damage picture's (it changes inside the same item) */
} FaceItem;
#define DMG_PICTURE_LAYER (HUD_ART_PICTURE - HUD_ART_DAMAGE)
#define LCD_ITEMS 768
#define READOUT_ITEMS 32

typedef struct Digital {
    char font_name[64];
    char background[64];
    float scale[2];
    float color[4];
    Font font;
    uint8_t *bg_px;
    int bg_w, bg_h;
    GlTex font_tex;      /* GPU: the font picture */
    Face face;
    int bound;
    int posted;
    FaceItem *items, *drawn; /* this frame's list, and the one the face shows */
    int (*ink)[4], (*ink_drawn)[4]; /* CPU: the pixels each item can change (item_ink), of both lists */
    int n_items, n_drawn, cap;
    unsigned serial;     /* hud_art_serial when the face was drawn (the atlas and damage art it used) */
} Digital;

/* Handles: the gauges by their face's name (1 + 3 gauge + rank: a material whose texture is the one a better name later
   found keeps the file's picture), then LEDs, then the mirror, then the digital readouts. */
#define H_GAUGE(i, r) (1 + (i) * G_RANKS + (r))
#define H_LED (1 + G_COUNT * G_RANKS)
#define H_MIRROR (H_LED + LED_COUNT)
#define H_DIGITAL (H_MIRROR + 1)

/* Frame (glview_frame_number + 1) each handle's material was last drawn; the cockpit camera's flag of this frame. */
#define H_ALL (H_DIGITAL + D_COUNT)
/* Textures met while the car loads, with the target bit of the first material that loaded each (spec_aiguilles 1.1). */
#define TEX_SEEN 256

/* One set of instruments: a cockpit model's (the game: every vehicle loads its own cockpit info and instruments, in its
   vehgfx object; spec_lcd_tableau 11, spec_aiguilles 10). Set 0 is the player's car; an opponent model of another
   cockpit takes its own (cockpit_set_new) unless ~Shared Opponent Cockpits keeps the player's for it. The handles of a
   set other than 0 carry its number (H_SET apart). What the rear view and the eye point need stays the player's. */
typedef struct CockpitSet {
    Digital digital[D_COUNT];
    int relative_tach;   /* RelativeTachometer: tach max is the rev limit, not Range max */
    float rev_limit;
    unsigned seen[H_ALL];
    struct {
        char name[64];
        unsigned char target;
    } tex_seen[TEX_SEEN];
    int tex_seen_n;
    int lcd_top;         /* the LCD's own scroll of the pit menu (+12 of the MFD object, spec_lcd_tableau 4.3) */
    char refused[200];   /* readout backgrounds found whose texture is not a render target (the log's report) */
    Gauge gauge[G_COUNT];
    char rpm_led[32];
    unsigned char led_on[LED_COUNT];
    CockpitValues val;
    int used;
} CockpitSet;
#define H_SET 128
#define COCKPIT_SETS GAME_SLOTS
static CockpitSet g_set0;
static CockpitSet *g_sets[COCKPIT_SETS] = {&g_set0};
static CockpitSet *g_ck = &g_set0;
#define g_digital (g_ck->digital)
#define g_relative_tach (g_ck->relative_tach)
#define g_rev_limit (g_ck->rev_limit)
#define g_seen (g_ck->seen)
#define g_tex_seen (g_ck->tex_seen)
#define g_tex_seen_n (g_ck->tex_seen_n)
#define g_lcd_top (g_ck->lcd_top)
#define g_refused (g_ck->refused)
#define g_gauge (g_ck->gauge)
#define g_rpm_led (g_ck->rpm_led)
#define g_led_on (g_ck->led_on)
#define g_val (g_ck->val)

static int g_inside;
static int g_lcd_trace_on; /* tests: keep the LCD's texts with their pixels */
static char g_lcd_trace[1600];

static float g_eye[3] = {0, 0.8f, 0};
static float g_mirror_pos[3];
static int g_mirror_given;
/* The scene's texture MIRROR (spec_retros_cockpit 1.8): the game's one registry of textures by base name makes it at the
   first drawn stage, in the load's order, that names a texture MIRROR.*. made: a stage made it (its file loaded); bmp:
   registered as MIRROR.BMP, the name the rear view looks for; target: made a render target; view: the SCN has its
   REARVIEW view. The rear view exists with all four; with bmp alone its map shows the game's grey. */
static struct {
    int made, bmp, target, view;
} g_mtex;
static int g_mirror_w = 1024, g_mirror_h = 64; /* the texture MIRROR's size: the rear view's target */
static GlTarget g_mirror;
static int g_mirror_fill; /* g7: the game's fill is due (cockpit_mirror_fill) */
static int g_mirror_drawing; /* the rear view is being drawn into its map (cockpit_mirror_drawing) */
static GlTex g_mirror_grey;  /* PORT_MIRROR_IN_MIRROR: the game's grey, what a mirror shows inside the rear view */

/* ---- faces ---- */

static void rect_add(int r[4], const int a[4]) {
    if (a[2] <= a[0] || a[3] <= a[1]) return;
    if (r[2] <= r[0] || r[3] <= r[1]) {
        memcpy(r, a, 4 * sizeof(int));
        return;
    }
    if (a[0] < r[0]) r[0] = a[0];
    if (a[1] < r[1]) r[1] = a[1];
    if (a[2] > r[2]) r[2] = a[2];
    if (a[3] > r[3]) r[3] = a[3];
}

static void rect_clip(int r[4], int w, int h) {
    if (r[0] < 0) r[0] = 0;
    if (r[1] < 0) r[1] = 0;
    if (r[2] > w) r[2] = w;
    if (r[3] > h) r[3] = h;
}

static int rect_touch(const int a[4], const int b[4]) {
    return a[0] <= b[2] && b[0] <= a[2] && a[1] <= b[3] && b[1] <= a[3];
}

/* a into the list: merged with every rectangle it touches (the merged one is tested again), the whole list folded into
   one when it is full. */
static void rects_add(RectList *l, const int a[4]) {
    int c[4], i;
    if (a[2] <= a[0] || a[3] <= a[1]) return;
    memcpy(c, a, sizeof(c));
    for (i = 0; i < l->n;) {
        if (rect_touch(c, l->r[i])) {
            rect_add(c, l->r[i]);
            memcpy(l->r[i], l->r[--l->n], sizeof(c));
            i = 0;
        } else {
            i++;
        }
    }
    if (l->n == FACE_RECTS) {
        for (i = 1; i < l->n; i++) rect_add(l->r[0], l->r[i]);
        rect_add(l->r[0], c);
        l->n = 1;
        return;
    }
    memcpy(l->r[l->n++], c, sizeof(c));
}

static void face_free(Face *f) {
    int k;
    if (f->target.fbo) glview_target_free(&f->target);
    if (f->bg.tex) glview_free_tex(f->bg.tex);
    for (k = 0; k < FACE_RING; k++) {
        if (f->ring[k].tex) glview_free_tex(f->ring[k].tex);
    }
    free(f->px);
    memset(f, 0, sizeof(*f));
}

/* The face starts as the file's picture (bg, w x h); 0 when no texture could be made. */
static int face_init(Face *f, const uint8_t *bg, int w, int h) {
    int k;
    memset(f, 0, sizeof(*f));
    f->w = w;
    f->h = h;
    if (glview_target_mode() > 0) {
        f->bg = glview_upload_rgba(bg, w, h, 0);
        if (f->bg.tex && glview_target_create(&f->target, w, h, glview_target_mode() == 2)) {
            f->gpu = 1;
            f->tex = f->target.tex;
            /* The cockpit's material then samples the target as any of its maps (spec_aiguilles 1.2): wrapped, as every
               material shader of the game (spec_shaders 1.3, the shader's SamplerState; spec_modeles_voiture 4.6), like
               the CPU path's faces (glview_upload_face) and the rear view's target. A target is made clamped
               (gfx_target_create); the Hammer's dials and readouts run outside 0..1 (v from -1 to 0), so clamped
               they showed the edge of their picture: a black face, no needle. */
            gfx_tex_repeat(f->target.tex, 1);
            return 1;
        }
        face_free(f);
        f->w = w;
        f->h = h;
    }
    f->px = xmalloc((size_t)w * (size_t)h * 4);
    memcpy(f->px, bg, (size_t)w * (size_t)h * 4);
    f->mipped = glview_single_level_mode() == 2;
    if (!f->mipped) {
        /* One level, written in place: each ring texture must hold the whole face (a texture the full GPU heaps
           took one level smaller could not take the rectangles); otherwise the face takes the path with mips. */
        for (k = 0; k < FACE_RING; k++) {
            f->ring[k] = glview_upload_face(f->px, w, h);
            if (!f->ring[k].tex || f->ring[k].w != w || f->ring[k].h != h) break;
        }
        if (k == FACE_RING) {
            f->tex = f->ring[0].tex;
            return 1;
        }
        for (k = 0; k < FACE_RING; k++) {
            if (f->ring[k].tex) glview_free_tex(f->ring[k].tex);
            memset(&f->ring[k], 0, sizeof(f->ring[k]));
        }
        f->mipped = 1;
    }
    f->ring[0] = glview_upload_rgba(f->px, w, h, 1);
    f->tex = f->ring[0].tex;
    if (!f->tex) face_free(f);
    return f->tex != 0;
}

/* CPU path: the next free ring texture receives every rectangle it lacks (face_changed) and is shown. */
static void face_flush(Face *f) {
    unsigned now;
    int s, k;
    if (!f->dirty) return;
    if (f->mipped) {
        /* A fresh texture with its mip chain: the former path, kept for comparisons (about 15 ms a face on the
           console, 13 November 2026). */
        uint64_t t0 = glview_now();
        GlTex neu = glview_upload_rgba(f->px, f->w, f->h, 1);
        glview_count(GLC_FACE_BYTES, f->w * f->h * 4);
        glview_time(GLT_FACE_WRITE, glview_now() - t0);
        if (neu.tex) {
            if (f->ring[0].tex) glview_free_tex(f->ring[0].tex);
            f->ring[0] = neu;
            f->tex = neu.tex;
        }
        f->dirty = 0;
        return;
    }
    /* shown[s] is the frame that replaced it, so its last use was the frame before. With three display buffers,
       while frame M is built the GPU has finished frame M - 3: a texture last drawn in frame M - 3 or earlier is
       free, that is now - shown >= 2 (vitaGL's own per-frame vertex pool counts on the same three frames). A face
       that changes at every frame (the LCD's chrono) thus takes the next texture at every frame. */
    now = glview_frame_number();
    s = (f->cur + 1) % FACE_RING;
    if (now - f->shown[s] < 2u) return; /* the GPU may still read it: next frame */
    for (k = 0; k < f->pend[s].n; k++) {
        const int *r = f->pend[s].r[k];
        glview_write_rect(f->ring[s].tex, f->w, f->h, f->px, r[0], r[1], r[2], r[3]);
    }
    f->pend[s].n = 0;
    f->shown[f->cur] = now;
    f->cur = s;
    f->tex = f->ring[s].tex;
    /* The other two keep their rectangles until their turn. */
    f->dirty = 0;
}

/* CPU path: f->px changed inside r; face_flush then sends it. */
static void face_changed(Face *f, const int r[4]) {
    int k;
    for (k = 0; k < FACE_RING; k++) rects_add(&f->pend[k], r);
    f->dirty = 1;
}

/* The background back over r (CPU path). */
static void face_restore(Face *f, const uint8_t *bg, const int r[4]) {
    int y;
    for (y = r[1]; y < r[3]; y++) {
        size_t at = ((size_t)y * (size_t)f->w + (size_t)r[0]) * 4;
        memcpy(f->px + at, bg + at, (size_t)(r[2] - r[0]) * 4);
    }
}

static void strip_ext(const char *in, char *out, size_t cap) {
    char *dot;
    snprintf(out, cap, "%s", in);
    dot = strrchr(out, '.');
    if (dot) *dot = 0;
}

/* The given name against a loaded texture's (sub_5D8930, in capitals): whole when the given name has a dot, else
   against the loaded name without its extension. */
static int same_name(const char *given, const char *loaded) {
    char y[64];
    if (!given[0]) return 0;
    if (strchr(given, '.')) return strcasecmp(given, loaded) == 0;
    strip_ext(loaded, y, sizeof(y));
    return strcasecmp(given, y) == 0;
}

/* A gauge's face and pictures let go, its cockpitinfo keys kept. */
static void gauge_release(Gauge *g) {
    free(g->bg_px);
    free(g->nd_px);
    free(g->pk_px);
    free(g->span_mem);
    free(g->row_mem);
    face_free(&g->face);
    if (g->nd.tex) glview_free_tex(g->nd.tex);
    if (g->pk.tex) glview_free_tex(g->pk.tex);
    g->bg_px = g->nd_px = g->pk_px = 0;
    g->span_mem = 0;
    g->row_mem = 0;
    memset(&g->nd, 0, sizeof(g->nd));
    memset(&g->pk, 0, sizeof(g->pk));
    memset(&g->face, 0, sizeof(g->face));
    memset(&g->nd_shape, 0, sizeof(g->nd_shape));
    memset(&g->pk_shape, 0, sizeof(g->pk_shape));
    g->bound = g->posted = 0;
    g->tex_name[0] = 0;
}

void cockpit_reset(void) {
    int i;
    for (i = 0; i < G_COUNT; i++) {
        Gauge *g = &g_gauge[i];
        gauge_release(g);
        memset(g, 0, sizeof(*g));
        memcpy(g->range, k_default_range[i], sizeof(g->range));
        g->needle[0] = g->needle[1] = i < 2 ? 1.0f : 0.5f;
        g->center[0] = g->center[1] = 0.5f;
        g->clockwise = 1;
        g->fit = 1.0f;
        snprintf(g->needle_map, sizeof(g->needle_map), "NEEDLE_01.TGA");
    }
    g_relative_tach = 0;
    g_rev_limit = 0;
    for (i = 0; i < D_COUNT; i++) {
        Digital *d = &g_digital[i];
        free(d->bg_px);
        free(d->font.px);
        free(d->items);
        free(d->drawn);
        free(d->ink);
        free(d->ink_drawn);
        face_free(&d->face);
        if (d->font_tex.tex) glview_free_tex(d->font_tex.tex);
        memset(d, 0, sizeof(*d));
        snprintf(d->font_name, sizeof(d->font_name), "%s", k_digital_font[i]);
        snprintf(d->background, sizeof(d->background), "%s", k_digital_bg[i]);
        d->scale[0] = d->scale[1] = 1.0f;
        d->color[0] = d->color[1] = d->color[2] = d->color[3] = 1.0f;
    }
    g_rpm_led[0] = 0;
    memset(g_led_on, 0, sizeof(g_led_on));
    memset(g_seen, 0, sizeof(g_seen));
    g_tex_seen_n = 0;
    g_lcd_top = 0;
    g_refused[0] = 0;
    memset(&g_val, 0, sizeof(g_val));
    g_ck->used = 1;
    if (g_ck != &g_set0) return;
    /* The eye point and the mirror's position: the player's car's (the rear view's texture is the scene's:
       cockpit_mirror_scene). */
    g_eye[0] = 0;
    g_eye[1] = 0.8f;
    g_eye[2] = 0;
    g_mirror_given = 0;
}

/* ---- sets of instruments (one per cockpit model; set 0 the player's) ---- */

int cockpit_set_new(void) {
    int i;
    for (i = 1; i < COCKPIT_SETS; i++) {
        if (g_sets[i] && g_sets[i]->used) continue;
        if (!g_sets[i]) {
            g_sets[i] = calloc(1, sizeof(CockpitSet));
            if (!g_sets[i]) return 0;
        }
        g_ck = g_sets[i];
        cockpit_reset();
        return i;
    }
    return 0;
}

void cockpit_set_use(int set) {
    g_ck = set > 0 && set < COCKPIT_SETS && g_sets[set] && g_sets[set]->used ? g_sets[set] : &g_set0;
}

int cockpit_set_current(void) {
    int i;
    for (i = 1; i < COCKPIT_SETS; i++) {
        if (g_sets[i] == g_ck) return i;
    }
    return 0;
}

void cockpit_set_free(int set) {
    CockpitSet *was = g_ck;
    if (set <= 0 || set >= COCKPIT_SETS || !g_sets[set] || !g_sets[set]->used) return;
    g_ck = g_sets[set];
    cockpit_reset();
    g_ck->used = 0;
    g_ck = was == g_sets[set] ? &g_set0 : was;
}

/* A handle's set made current for the call (handles of set n > 0 are n x H_SET apart); the local handle, -1 none. */
static int handle_set(int handle) {
    int set = handle / H_SET;
    if (handle <= 0) return -1;
    if (set > 0) {
        if (set >= COCKPIT_SETS || !g_sets[set] || !g_sets[set]->used) return -1;
        g_ck = g_sets[set];
        return handle - set * H_SET;
    }
    g_ck = &g_set0;
    return handle;
}

static int handle_of_set(int local) {
    int set = cockpit_set_current();
    return local > 0 && set > 0 ? local + set * H_SET : local;
}

/* key=value with the key matched case-insensitively; the value is trimmed and loses a trailing comment. */
static int key_value(const char *line, const char *key, char *out, size_t cap) {
    size_t n = strlen(key);
    const char *p = line;
    char *end;
    while (*p == ' ' || *p == '\t') p++;
    if (strncasecmp(p, key, n) != 0) return 0;
    p += n;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '=') return 0;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    snprintf(out, cap, "%s", p);
    end = strstr(out, "//");
    if (end) *end = 0;
    end = out + strlen(out);
    while (end > out && isspace((unsigned char)end[-1])) *--end = 0;
    return 1;
}

static int floats_of(const char *value, float *out, int n) {
    const char *p = value;
    int k = 0;
    while (*p && k < n) {
        char *end;
        float v;
        while (*p && !(isdigit((unsigned char)*p) || *p == '-' || *p == '+' || *p == '.')) p++;
        if (!*p) break;
        v = strtof(p, &end);
        if (end == p) break;
        out[k++] = v;
        p = end;
    }
    return k;
}

void cockpit_parse(const char *text) {
    const char *cursor = text;
    while (cursor && *cursor) {
        char line[256], value[128];
        const char *nl = strchr(cursor, '\n');
        size_t len = nl ? (size_t)(nl - cursor) : strlen(cursor);
        int i;
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, cursor, len);
        line[len] = 0;
        cursor = nl ? nl + 1 : 0;
        {
            const char *p = line;
            while (*p == ' ' || *p == '\t') p++;
            if (p[0] == '/' && p[1] == '/') continue;
        }
        if (key_value(line, "Eyepoint", value, sizeof(value))) {
            if (g_ck == &g_set0) floats_of(value, g_eye, 3);
        } else if (key_value(line, "MirrorPos", value, sizeof(value))) {
            if (g_ck == &g_set0) g_mirror_given = floats_of(value, g_mirror_pos, 3) == 3;
        } else if (key_value(line, "RPMLED", value, sizeof(value))) {
            snprintf(g_rpm_led, sizeof(g_rpm_led), "%s", value);
        } else if (key_value(line, "RelativeTachometer", value, sizeof(value))) {
            g_relative_tach = atoi(value) != 0;
        }
        for (i = 0; i < D_COUNT; i++) {
            Digital *d = &g_digital[i];
            char key[48];
            float v[4];
            snprintf(key, sizeof(key), "%sFont", k_digital[i]);
            if (key_value(line, key, value, sizeof(value)) && value[0]) snprintf(d->font_name, sizeof(d->font_name), "%s", value);
            snprintf(key, sizeof(key), "%sBackground", k_digital[i]);
            if (key_value(line, key, value, sizeof(value)) && value[0]) snprintf(d->background, sizeof(d->background), "%s", value);
            snprintf(key, sizeof(key), "%sScale", k_digital[i]);
            if (key_value(line, key, value, sizeof(value)) && floats_of(value, v, 2) == 2) memcpy(d->scale, v, 2 * sizeof(float));
            /* AlphaColor packs its four values as ARGB. */
            snprintf(key, sizeof(key), "%sAlphaColor", k_digital[i]);
            if (key_value(line, key, value, sizeof(value)) && floats_of(value, v, 4) == 4) {
                d->color[3] = v[0] / 255.0f;
                d->color[0] = v[1] / 255.0f;
                d->color[1] = v[2] / 255.0f;
                d->color[2] = v[3] / 255.0f;
            }
        }
        for (i = 0; i < G_COUNT; i++) {
            Gauge *g = &g_gauge[i];
            char key[48];
            float v[4];
            snprintf(key, sizeof(key), "%sRange", k_prefix[i]);
            if (key_value(line, key, value, sizeof(value)) && floats_of(value, v, 4) == 4) memcpy(g->range, v, sizeof(v));
            snprintf(key, sizeof(key), "%sNeedle", k_prefix[i]);
            if (key_value(line, key, value, sizeof(value)) && floats_of(value, v, 2) == 2) memcpy(g->needle, v, 2 * sizeof(float));
            snprintf(key, sizeof(key), "%sCenter", k_prefix[i]);
            if (key_value(line, key, value, sizeof(value)) && floats_of(value, v, 2) == 2) memcpy(g->center, v, 2 * sizeof(float));
            snprintf(key, sizeof(key), "%sClockwise", k_prefix[i]);
            if (key_value(line, key, value, sizeof(value))) g->clockwise = atoi(value) != 0;
            snprintf(key, sizeof(key), "%sBackground", k_prefix[i]);
            if (key_value(line, key, value, sizeof(value))) snprintf(g->background, sizeof(g->background), "%s", value);
            snprintf(key, sizeof(key), "%sNeedleMap", k_prefix[i]);
            if (key_value(line, key, value, sizeof(value))) snprintf(g->needle_map, sizeof(g->needle_map), "%s", value);
            snprintf(key, sizeof(key), "%sNeedlePeakMap", k_prefix[i]);
            if (key_value(line, key, value, sizeof(value))) snprintf(g->peak_map, sizeof(g->peak_map), "%s", value);
        }
    }
}

/* The rank of the name a texture answers for this gauge: 0 its Background (or the default), 1 and 2 the fallbacks; -1
   none. */
static int gauge_rank(const Gauge *g, int index, const char *texture) {
    int k;
    if (same_name(g->background[0] ? g->background : k_default_bg[index], texture)) return 0;
    for (k = 0; k < 2; k++) {
        if (k_fallback_bg[index][k] && same_name(k_fallback_bg[index][k], texture)) return 1 + k;
    }
    return -1;
}

/* The top of a gauge's scale: Range's max, the tachometer's replaced by the rev limit with RelativeTachometer
   (sub_566290); a gauge whose top is not above 0 is neither reset nor drawn (sub_566520). */
static float gauge_max(const Gauge *g) {
    if (g == &g_gauge[G_TACH] && g_relative_tach && g_rev_limit > 0) return g_rev_limit;
    return g->range[1];
}

/* Same name search as the material textures: the given name, then the other extensions. keyed: a needle's picture,
   which the game loads as a keyed texture of one level with a zero key word (sub_564B30, sub_564B70, sub_564BB0:
   sub_5D2550 with the texture flags 0x204, the stage flags 0x1, so never DXT; spec_aiguilles 2.2): the keys of a keyed
   stage (spec_materiaux_textures 9.3: its exact magenta and its opaque black become transparent black), kept by the
   texture's format (a 24-bit file is made A8R8G8B8, image_format_alpha); otherwise image_decode's own colour key. */
static int decode_named(const CockpitIo *io, const char *name, Image *img, int keyed) {
    char exts[4][8] = {"", ".dds", ".tga", ".bmp"};
    char base[64];
    char *dot;
    int t;
    if (!io || !io->read || !name || !name[0]) return 0;
    str_copy(base, sizeof(base), name);
    dot = strrchr(base, '.');
    if (dot) {
        str_copy(exts[0], sizeof(exts[0]), dot);
        *dot = 0;
    }
    for (t = 0; t < 4; t++) {
        char file[112];
        uint8_t *data = 0;
        size_t size = 0;
        Image tmp;
        snprintf(file, sizeof(file), "%s%s", base, exts[t]);
        if (!io->read(file, &data, &size, io->ctx)) continue;
        memset(&tmp, 0, sizeof(tmp));
        if (keyed ? image_decode_plain(file, data, size, &tmp) : image_decode(file, data, size, &tmp)) {
            if (keyed) {
                int falpha = image_file_alpha(file, data, size);
                image_stage_keys(&tmp, IMAGE_KEY_STAGE | (image_format_alpha(file, data, size, falpha) ? 0 : IMAGE_KEY_OPAQUE), falpha);
            }
            free(data);
            *img = tmp;
            return 1;
        }
        free(data);
    }
    return 0;
}

static uint8_t *scale_rgba(const uint8_t *src, int sw, int sh, int dw, int dh) {
    uint8_t *dst = xmalloc((size_t)dw * (size_t)dh * 4);
    int y, x;
    for (y = 0; y < dh; y++) {
        int sy = y * sh / dh;
        for (x = 0; x < dw; x++) {
            int sx = x * sw / dw;
            memcpy(dst + ((size_t)y * (size_t)dw + x) * 4, src + ((size_t)sy * (size_t)sw + sx) * 4, 4);
        }
    }
    return dst;
}

/* limit caps the stored image at the port's choice PORT_COCKPIT_FACE_MAX_SIZE (port.h: 512 on the Vita, 0 the file's
   size). fit is stored/source on the width, when requested. */
static int store_image(const CockpitIo *io, const char *name, uint8_t **px, int *w, int *h, float *fit, int limit, int keyed) {
    Image img;
    int dw, dh, most = limit ? (int)port_value(PORT_COCKPIT_FACE_MAX_SIZE) : 0;
    if (!decode_named(io, name, &img, keyed)) return 0;
    dw = img.width;
    dh = img.height;
    if (most > 0 && (dw > most || dh > most)) {
        if (dw >= dh) {
            dh = dh * most / dw;
            dw = most;
        } else {
            dw = dw * most / dh;
            dh = most;
        }
        if (dw < 1) dw = 1;
        if (dh < 1) dh = 1;
    }
    if (fit) *fit = img.width > 0 ? (float)dw / (float)img.width : 1.0f;
    if (dw == img.width && dh == img.height) *px = img.rgba;
    else {
        *px = scale_rgba(img.rgba, img.width, img.height, dw, dh);
        image_free(&img);
    }
    *w = dw;
    *h = dh;
    return *px != 0;
}

/* The face is the file's picture in an A8R8G8B8 target (sub_5F0830, spec_aiguilles 1.1): its alpha stays, and the
   cockpit material reads it like any map, through its own alpha test or blending (spec_materiaux_textures 9: a dial's
   stage is keyed, 0x80, and that makes the material's alpha test). The picture is copied in with the keys of a keyed
   stage (spec_materiaux_textures 9.3): an opaque magenta or an opaque black texel becomes transparent black; every
   other texel keeps its colour and alpha. (A stage that is not keyed only loses its magenta; its black stays opaque,
   which the material, then without test, draws black all the same.) SSTR's shared TACHO_COCKPIT.TGA and its kin are
   wholly transparent: the 360 Modena's dials are its interior map's, under the needles. */
static void settle_background(uint8_t *px, int w, int h) {
    int i, n;
    if (!px || w < 1 || h < 1) return;
    n = w * h;
    for (i = 0; i < n; i++) {
        uint8_t *p = px + (size_t)i * 4;
        if (p[3] != 255) continue;
        if ((p[0] == 255 && p[1] == 0 && p[2] == 255) || (p[0] == 0 && p[1] == 0 && p[2] == 0)) p[0] = p[1] = p[2] = p[3] = 0;
    }
}

/* The shape of a needle picture (NeedleShape), port. A sample at texel coordinates (X, Y) (texel centres at integers,
   X = u w - 0.5) blends the texels floor(X) and floor(X) + 1, clamped (sample_bilinear): a texel i weighs more than 0
   only for i - 1 < X < i + 1, so a texel of non-zero alpha reaches the open square of side 2 around its centre (at the
   picture's edges the clamped samples fall in the same squares). Rows of such texels are grouped in bands while their
   box wastes at most two texels a row on average (the thin shaft of a needle is one band, its round hub a few); a
   band of rows j0..j1 whose texels lie in columns L..H reaches (L - 1, H + 1) x (j0 - 1, j1 + 1). Past SHAPE_BANDS,
   the two neighbours whose joined box adds the least area are joined. */
static void needle_shape(NeedleShape *s, const uint8_t *px, int w, int h) {
    int(*band)[4], *lo, *hi, n = 0, j, i;
    memset(s, 0, sizeof(*s));
    if (!px || w < 1 || h < 1) return;
    lo = xmalloc(sizeof(int) * 2 * (size_t)h);
    hi = lo + h;
    band = xmalloc(sizeof(*band) * (size_t)h);
    for (j = 0; j < h; j++) {
        const uint8_t *row = px + (size_t)j * (size_t)w * 4;
        lo[j] = -1;
        hi[j] = -1;
        for (i = 0; i < w; i++) {
            if (!row[i * 4 + 3]) continue;
            if (lo[j] < 0) lo[j] = i;
            hi[j] = i;
        }
    }
    for (j = 0; j < h;) {
        int j1 = j, L = lo[j], H = hi[j], sum;
        if (lo[j] < 0) {
            j++;
            continue;
        }
        sum = H - L + 1;
        while (j1 + 1 < h && lo[j1 + 1] >= 0) {
            int nl = lo[j1 + 1] < L ? lo[j1 + 1] : L, nh = hi[j1 + 1] > H ? hi[j1 + 1] : H, rows = j1 + 2 - j;
            int nsum = sum + hi[j1 + 1] - lo[j1 + 1] + 1;
            if ((nh - nl + 1) * rows - nsum > 2 * rows) break;
            L = nl;
            H = nh;
            sum = nsum;
            j1++;
        }
        band[n][0] = L;
        band[n][1] = j;
        band[n][2] = H;
        band[n][3] = j1;
        n++;
        j = j1 + 1;
    }
    while (n > SHAPE_BANDS) {
        int best = 0, k;
        long best_add = -1;
        for (k = 0; k + 1 < n; k++) {
            const int *a = band[k], *b = band[k + 1];
            long ab = (long)((a[2] > b[2] ? a[2] : b[2]) - (a[0] < b[0] ? a[0] : b[0]) + 1) * (b[3] - a[1] + 1);
            long add = ab - (long)(a[2] - a[0] + 1) * (a[3] - a[1] + 1) - (long)(b[2] - b[0] + 1) * (b[3] - b[1] + 1);
            if (best_add < 0 || add < best_add) {
                best = k;
                best_add = add;
            }
        }
        if (band[best + 1][0] < band[best][0]) band[best][0] = band[best + 1][0];
        if (band[best + 1][2] > band[best][2]) band[best][2] = band[best + 1][2];
        band[best][3] = band[best + 1][3];
        memmove(band[best + 1], band[best + 2], sizeof(*band) * (size_t)(n - best - 2));
        n--;
    }
    for (i = 0; i < n; i++) {
        s->box[i][0] = ((float)band[i][0] - 0.5f) / (float)w;
        s->box[i][1] = ((float)band[i][1] - 0.5f) / (float)h;
        s->box[i][2] = ((float)band[i][2] + 1.5f) / (float)w;
        s->box[i][3] = ((float)band[i][3] + 1.5f) / (float)h;
    }
    s->n = n;
    free(lo);
    free(band);
}

/* Bound whatever its Range (sub_566E00 calls sub_565120 even with max 0: the frame's update tests it). */
static int bind_gauge(int index, const char *texture, const CockpitIo *io) {
    Gauge *g = &g_gauge[index];
    if (g->bound) return 1;
    g->fit = 1.0f;
    if (!store_image(io, texture, &g->bg_px, &g->bg_w, &g->bg_h, &g->fit, 1, 0)) return 0;
    settle_background(g->bg_px, g->bg_w, g->bg_h);
    if (g->needle_map[0]) store_image(io, g->needle_map, &g->nd_px, &g->nd_w, &g->nd_h, 0, 0, 1);
    if (g->peak_map[0]) store_image(io, g->peak_map, &g->pk_px, &g->pk_w, &g->pk_h, 0, 0, 1);
    if (!face_init(&g->face, g->bg_px, g->bg_w, g->bg_h)) {
        free(g->bg_px);
        free(g->nd_px);
        free(g->pk_px);
        g->bg_px = g->nd_px = g->pk_px = 0;
        return 0;
    }
    if (g->face.gpu) {
        /* The needle pictures as textures, clamped (spec_aiguilles: quads drawn over the face). */
        if (g->nd_px) g->nd = glview_upload_rgba(g->nd_px, g->nd_w, g->nd_h, 0);
        if (g->pk_px) g->pk = glview_upload_rgba(g->pk_px, g->pk_w, g->pk_h, 0);
    } else {
        Spans *s[5];
        int k;
        needle_shape(&g->nd_shape, g->nd_px, g->nd_w, g->nd_h);
        needle_shape(&g->pk_shape, g->pk_px, g->pk_w, g->pk_h);
        g->span_mem = xmalloc(sizeof(int16_t) * 10 * (size_t)g->bg_h);
        g->row_mem = xmalloc(sizeof(float) * 2 * (size_t)g->bg_h);
        s[0] = &g->sn;
        s[1] = &g->sp;
        s[2] = &g->tn;
        s[3] = &g->tp;
        s[4] = &g->redo;
        for (k = 0; k < 5; k++) {
            s[k]->y0 = s[k]->y1 = 0;
            s[k]->lo = g->span_mem + (size_t)(2 * k) * (size_t)g->bg_h;
            s[k]->hi = g->span_mem + (size_t)(2 * k + 1) * (size_t)g->bg_h;
        }
    }
    g->bound = 1;
    g->posted = 0;
    g->prev = 0;
    g->peak = -3.4e38f;
    str_copy(g->tex_name, sizeof(g->tex_name), texture);
    return 1;
}

static uint32_t pixel(const Image *img, int x, int y) {
    const uint8_t *p = img->rgba + ((size_t)y * img->width + x) * 4;
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16;
}

/* Key colours sit on the second row from the bottom: grid line (last pixel), background, end-of-glyph marker; all
   three turn transparent. Cell sizes include the one-pixel grid line. */
static int load_font(Font *f, const char *name, const CockpitIo *io) {
    char file[72];
    uint8_t *data = 0;
    size_t size = 0;
    Image img;
    uint32_t grid, back, mark;
    int x, y, g;
    memset(f, 0, sizeof(*f));
    snprintf(file, sizeof(file), "%s%s", name, strchr(name, '.') ? "" : ".BMP");
    if (!io->read || !io->read(file, &data, &size, io->ctx)) return 0;
    memset(&img, 0, sizeof(img));
    if (!image_decode(file, data, size, &img) || img.width < 8 || img.height < 8) {
        free(data);
        return 0;
    }
    free(data);
    grid = pixel(&img, img.width - 1, img.height - 2);
    back = pixel(&img, img.width - 2, img.height - 2);
    mark = pixel(&img, img.width - 3, img.height - 2);
    for (x = 1; x < img.width && pixel(&img, x, 1) != grid; x++) {}
    for (y = 1; y < img.height && pixel(&img, 1, y) != grid; y++) {}
    f->cell_w = x;
    f->cell_h = y;
    if (f->cell_w < 2 || f->cell_h < 2 || f->cell_w >= img.width || f->cell_h >= img.height) {
        image_free(&img);
        return 0;
    }
    f->cols = img.width / f->cell_w;
    f->count = f->cols * (img.height / f->cell_h);
    if (f->count > 224) f->count = 224;
    for (g = 0; g < f->count; g++) {
        int ox = (g % f->cols) * f->cell_w + 1, oy = (g / f->cols) * f->cell_h + 1;
        f->advance[g] = (unsigned char)(f->cell_w - 1);
        for (x = 0; x < f->cell_w - 1; x++) {
            if (pixel(&img, ox + x, oy) == mark) {
                f->advance[g] = (unsigned char)x;
                break;
            }
        }
    }
    for (y = 0; y < img.height; y++) {
        for (x = 0; x < img.width; x++) {
            uint32_t c = pixel(&img, x, y);
            uint8_t *p = img.rgba + ((size_t)y * img.width + x) * 4;
            if (c == grid || c == back || c == mark) {
                p[0] = p[1] = p[2] = p[3] = 0;
            } else {
                p[3] = 255;
            }
        }
    }
    /* Low Detail UI: the digital displays' fonts as the game's 16-bit font textures (sub_566E00; display.h). */
    display_ui_font(img.rgba, img.width, img.height);
    f->px = img.rgba;
    f->w = img.width;
    f->h = img.height;
    img.rgba = 0;
    image_free(&img);
    return f->px != 0;
}

/* Whether a texture is a render target: the first material that loads it decides (the textures are shared by name). */
static int texture_target(const char *texture, int target) {
    int i;
    if (!texture[0]) return 0;
    for (i = 0; i < g_tex_seen_n; i++) {
        if (strcasecmp(g_tex_seen[i].name, texture) == 0) return g_tex_seen[i].target;
    }
    if (g_tex_seen_n < TEX_SEEN) {
        str_copy(g_tex_seen[g_tex_seen_n].name, sizeof(g_tex_seen[0].name), texture);
        g_tex_seen[g_tex_seen_n].target = (unsigned char)(target != 0);
        g_tex_seen_n++;
    }
    return target != 0;
}

static int bind_digital(int index, const char *texture, const CockpitIo *io) {
    Digital *d = &g_digital[index];
    if (d->bound) return 1;
    if (!store_image(io, texture, &d->bg_px, &d->bg_w, &d->bg_h, 0, 1, 0)) return 0;
    /* A font that cannot be found: the display is bound all the same and draws its pictures without text (the game's
       text call finds no font; page 3 keeps its damage picture, page 4 its icons). */
    if (!load_font(&d->font, d->font_name, io)) memset(&d->font, 0, sizeof(d->font));
    if (!face_init(&d->face, d->bg_px, d->bg_w, d->bg_h)) {
        free(d->bg_px);
        free(d->font.px);
        d->bg_px = d->font.px = 0;
        return 0;
    }
    if (d->face.gpu && d->font.px) d->font_tex = glview_upload_rgba(d->font.px, d->font.w, d->font.h, 0);
    d->cap = index == D_LCD ? LCD_ITEMS : READOUT_ITEMS;
    d->items = xmalloc(sizeof(FaceItem) * (size_t)d->cap);
    d->drawn = xmalloc(sizeof(FaceItem) * (size_t)d->cap);
    d->ink = xmalloc(sizeof(*d->ink) * (size_t)d->cap);
    d->ink_drawn = xmalloc(sizeof(*d->ink_drawn) * (size_t)d->cap);
    d->n_items = d->n_drawn = 0;
    d->bound = 1;
    d->posted = 0;
    return 1;
}

static int bind_local(const char *material, const char *texture, int target, const CockpitIo *io);

int cockpit_bind(const char *material, const char *texture, int target, const CockpitIo *io) {
    /* The handle in the current set (cockpit_set_new / cockpit_set_use). */
    return handle_of_set(bind_local(material, texture, target, io));
}

static int bind_local(const char *material, const char *texture, int target, const CockpitIo *io) {
    int i;
    if (!material) material = "";
    if (!texture) texture = "";
    target = texture_target(texture, target);
    /* A readout's background: the material named by its key, whole and in capitals (sub_5D98B0), whose first stage's
       texture was made a render target (spec_lcd_tableau 1.2, 5). */
    for (i = 0; i < D_COUNT; i++) {
        if (!material[0] || strcasecmp(g_digital[i].background, material) != 0) continue;
        if (target && io && io->read && texture[0] && bind_digital(i, texture, io)) return H_DIGITAL + i;
        if (!target && !g_digital[i].bound && !strstr(g_refused, material)) {
            size_t n = strlen(g_refused);
            snprintf(g_refused + n, sizeof(g_refused) - n, " %s(%s)", material, texture);
        }
    }
    for (i = 0; i < LED_COUNT - LED_RPM; i++) {
        if (strcasecmp(material, k_status_led[i]) == 0) return H_LED + LED_RPM + i;
    }
    if (g_rpm_led[0]) {
        size_t n = strlen(g_rpm_led);
        if (strncasecmp(material, g_rpm_led, n) == 0 && isdigit((unsigned char)material[n]) && isdigit((unsigned char)material[n + 1]) &&
            !material[n + 2]) {
            int slot = (material[n] - '0') * 10 + (material[n + 1] - '0');
            if (slot < 32) return H_LED + slot;
        }
    }
    for (i = 0; i < 4; i++) {
        if (strcasecmp(material, k_legacy_led[i]) == 0) return H_LED + 31 - i;
    }
    /* A gauge's face: only a texture made a render target (bit 0x2 of its first material's stage, spec_aiguilles 1.1,
       2.2: the game draws into no other); the best name wins whatever the loading order. */
    for (i = 0; i < G_COUNT && texture[0] && target && io && io->read; i++) {
        Gauge *g = &g_gauge[i];
        int r = gauge_rank(g, i, texture);
        if (r < 0) continue;
        if (g->bound && strcasecmp(g->tex_name, texture) == 0) return H_GAUGE(i, g->rank);
        if (g->bound && r >= g->rank) continue;
        if (g->bound) gauge_release(g);
        if (bind_gauge(i, texture, io)) {
            g->rank = r;
            return H_GAUGE(i, r);
        }
    }
    return 0;
}

/* A gauge's handle: its index, or -1; the rank its material found is *rank. */
static int gauge_of(int handle, int *rank) {
    if (handle < 1 || handle >= H_LED) return -1;
    *rank = (handle - 1) % G_RANKS;
    return (handle - 1) / G_RANKS;
}

static unsigned texture_local(int handle, unsigned tex) {
    int r, gi = gauge_of(handle, &r);
    if (gi >= 0) {
        const Gauge *g = &g_gauge[gi];
        g_seen[H_GAUGE(gi, 0)] = glview_frame_number() + 1u;
        return g->bound && g->rank == r && g->face.tex ? g->face.tex : tex;
    }
    if (handle > 0 && handle < H_ALL) g_seen[handle] = glview_frame_number() + 1u;
    if (handle == H_MIRROR) return cockpit_mirror_shown(tex);
    if (handle >= H_DIGITAL && handle < H_DIGITAL + D_COUNT && g_digital[handle - H_DIGITAL].face.tex) {
        return g_digital[handle - H_DIGITAL].face.tex;
    }
    return tex;
}

unsigned cockpit_texture(int handle, unsigned tex) {
    CockpitSet *was = g_ck;
    int h = handle_set(handle);
    unsigned out = h > 0 ? texture_local(h, tex) : tex;
    g_ck = was;
    return out;
}

int cockpit_is_mirror(int handle) {
    return handle > 0 && handle % H_SET == H_MIRROR;
}

int cockpit_frame(int handle) {
    CockpitSet *was = g_ck;
    int h = handle_set(handle), on;
    if (h < H_LED || h >= H_LED + LED_COUNT) {
        g_ck = was;
        return -1;
    }
    on = g_led_on[h - H_LED];
    g_ck = was;
    return on;
}

/* ---------- what the displays draw (spec_lcd_tableau 1.3 and 4) ---------- */

#define TX_RIGHT 1 /* right-aligned on x */
#define TX_RAW 2   /* x, y in pixels of the face (the standings' mode), else pen units */

/* A layout constant in pixels of the face, as a pen position: rounded to the nearest, ties to even (sub_433340), each
   constant on its own. */
static float pen_of(float px, float scale) {
    return (float)lrintf(px / scale);
}

/* The width of a text in the font's own pixels (the sum of its glyph widths). */
static float text_sum(const Font *f, const char *s) {
    int w = 0;
    for (; *s; s++) {
        int g = hud_glyph((unsigned char)*s, f->count);
        if (g >= 0) w += f->advance[g];
    }
    return (float)w;
}

static unsigned digital_argb(const Digital *d) {
    unsigned c[4];
    int k;
    for (k = 0; k < 4; k++) c[k] = (unsigned)(fminf(fmaxf(d->color[k], 0.0f), 1.0f) * 255.0f + 0.5f);
    return c[3] << 24 | c[0] << 16 | c[1] << 8 | c[2];
}

static void add_item(Digital *d, int kind, int layer, unsigned color, float x0, float y0, float x1, float y1, float u0, float v0,
                     float u1, float v1) {
    FaceItem *it;
    if (!d->items || d->n_items >= d->cap) return;
    it = &d->items[d->n_items++];
    memset(it, 0, sizeof(*it)); /* the list is compared byte for byte */
    it->kind = (unsigned char)kind;
    it->layer = (unsigned char)layer;
    it->color = color;
    it->x0 = x0;
    it->y0 = y0;
    it->x1 = x1;
    it->y1 = y1;
    it->u0 = u0;
    it->v0 = v0;
    it->u1 = u1;
    it->v1 = v1;
}

/* A text in the display's font, scale and colour (sub_4B81E0 / sub_4B8250, sub_5E2980). Pen mode: each glyph is its whole
   cell times Scale with its corner at (pen + 0.5) x Scale, and the pen moves by the glyph's own width; right-aligned, the
   pen starts at x - trunc(Scale x width), a scaled width taken from an unscaled position (exact at Scale 1, the game's
   text moves left otherwise). Raw mode: pixels, the corner at x + 0.5, the pen moves by trunc(0.5 + width x Scale). The
   quad shows the cell from its pixel 1 (the grid line left out); a space only moves the pen. */
static void put_text(Digital *d, float x, float y, int flags, const char *s) {
    const Font *f = &d->font;
    float sx = d->scale[0], sy = d->scale[1], cw = (float)f->cell_w * sx, ch = (float)f->cell_h * sy;
    float start, gy;
    unsigned color = digital_argb(d);
    const char *text = s;
    if (!s || !s[0] || !f->px || f->w < 1 || f->h < 1) return;
    if (flags & TX_RIGHT) x -= truncf(sx * text_sum(f, s));
    start = flags & TX_RAW ? x + 0.5f : (x + 0.5f) * sx;
    gy = flags & TX_RAW ? y + 0.5f : (y + 0.5f) * sy;
    for (; *s; s++) {
        int g = hud_glyph((unsigned char)*s, f->count);
        float x0;
        if (g < 0) continue;
        x0 = flags & TX_RAW ? x + 0.5f : (x + 0.5f) * sx;
        if (*s != ' ') {
            int cx = (g % f->cols) * f->cell_w, cy = (g / f->cols) * f->cell_h;
            add_item(d, FI_GLYPH, 0, color, x0, gy, x0 + cw, gy + ch, (float)(cx + 1) / (float)f->w, (float)(cy + 1) / (float)f->h,
                     (float)(cx + f->cell_w) / (float)f->w, (float)(cy + f->cell_h) / (float)f->h);
        }
        x += flags & TX_RAW ? (float)(int)(0.5f + (float)f->advance[g] * sx) : (float)f->advance[g];
    }
    if (g_lcd_trace_on && d == &g_digital[D_LCD]) {
        size_t n = strlen(g_lcd_trace);
        if (n + 80 < sizeof(g_lcd_trace)) {
            snprintf(g_lcd_trace + n, sizeof(g_lcd_trace) - n, " [%.30s] x %.2f-%.2f y %.2f;", text, start,
                     flags & TX_RAW ? x + 0.5f : (x + 0.5f) * sx, gy);
        }
    }
}

/* The readouts at the pen origin, only while powered (spec_aiguilles 4.2): gear, speed, then place and laps except in a
   replay. Unpowered, they stay on their background. */
static void readout_items(const CockpitValues *v, int kph) {
    char s[32];
    int i;
    for (i = 0; i < D_LCD; i++) g_digital[i].n_items = 0;
    if (!v->powered) return;
    /* "R" and "N" through the dictionary, three characters at most (sub_565340). */
    if (v->gear < 0) snprintf(s, sizeof(s), "%.3s", lang_tr("R"));
    else if (v->gear == 0) snprintf(s, sizeof(s), "%.3s", lang_tr("N"));
    else if (v->gear <= 9) snprintf(s, sizeof(s), "%c", '0' + v->gear);
    if (v->gear >= 10) {
        /* The game writes '0' + gear, one glyph (a tenth gear would be ':'). A gear past the ninth (the engine's
           extension, manual "More than seven forward gears (an extension of the engine)") is its number in full, in the
           font's digits, narrowed across when it would pass the display's right edge (the last glyph's cell ends at
           Scale x (the pen before it + 0.5 + the cell's width)). */
        Digital *d = &g_digital[D_GEARS];
        const Font *f = &d->font;
        float keep = d->scale[0], span;
        int g;
        snprintf(s, sizeof(s), "%d", v->gear);
        g = hud_glyph((unsigned char)s[strlen(s) - 1], f->count);
        span = text_sum(f, s) - (g >= 0 ? (float)f->advance[g] : 0.0f) + 0.5f + (float)f->cell_w;
        if (d->bg_w > 0 && span > 0 && keep * span > (float)d->bg_w) d->scale[0] = (float)d->bg_w / span;
        put_text(d, 0, 0, 0, s);
        d->scale[0] = keep;
    } else {
        put_text(&g_digital[D_GEARS], 0, 0, 0, s);
    }
    snprintf(s, sizeof(s), "%.3d", (int)floorf(fabsf(v->speed) * (kph ? 3.6f : 2.2369363f) + 0.5f));
    put_text(&g_digital[D_SPEED], 0, 0, 0, s);
    if (!v->place_laps) return;
    snprintf(s, sizeof(s), " %d/%d", v->place, v->vehicles);
    put_text(&g_digital[D_PLACE], 0, 0, 0, s);
    if (v->laps > 0) snprintf(s, sizeof(s), " %d/%d", v->lap + 1 < v->laps ? v->lap + 1 : v->laps, v->laps);
    else snprintf(s, sizeof(s), " %d/--", v->lap);
    put_text(&g_digital[D_LAPS], 0, 0, 0, s);
}

/* Page 1 on the LCD (sub_5654E0): raw mode, fractions of the face plus the HUD zone's origin (the game adds it in the
   texture too); five rows from 0.03 of the height, 0.172 apart; the place right-aligned on 0.136, "name:" right-aligned
   on 0.572 with the name cut while its scaled width passes 0.42 of the face (the first cut takes two characters off,
   the next ones one), the value on 0.592. One colour: the watched car is not green. */
static void lcd_standings(Digital *d, const HudPageText *t) {
    float zx = 0, zy = 0, W = (float)d->bg_w, H = (float)d->bg_h, sx = d->scale[0];
    float cut = (float)(int)(0.42f * W);
    int k;
    hud_zone_origin(&zx, &zy);
    for (k = 0; k < t->rows && k < 5; k++) {
        const HudStandRow *r = &t->row[k];
        char name[52];
        size_t len;
        int first = 1;
        float y = zy + (float)(int)((0.03f + 0.172f * (float)k) * H);
        put_text(d, zx + (float)(int)(0.136f * W), y, TX_RIGHT | TX_RAW, r->place);
        str_copy(name, sizeof(name), r->name);
        len = strlen(name);
        while (len > 0 && truncf(sx * text_sum(&d->font, name)) > cut) {
            size_t take = first ? 2 : 1;
            len = len > take ? len - take : 0;
            name[len] = 0;
            first = 0;
        }
        strncat(name, ":", sizeof(name) - strlen(name) - 1);
        put_text(d, zx + (float)(int)(0.572f * W), y, TX_RIGHT | TX_RAW, name);
        put_text(d, zx + (float)(int)(0.592f * W), y, TX_RAW, r->value);
    }
}

/* One segment of the pit menu's frame, its end pixels included, in colour 0: lines drawn under the state word 0x100
   (sub_5D75D0, sub_5FEC20: neither blending nor alpha test), so its pixels become (0, 0, 0, 0). The game's face is
   A8R8G8B8 (the 32-bit render target format when the card accepts it, sub_5F0830): that alpha 0 stays, and the
   cockpit material reads it like any texel of the face (black where it ignores the alpha). */
static void frame_line(Digital *d, int xa, int ya, int xb, int yb) {
    add_item(d, FI_FRAME, 0, 0x00000000u, (float)xa - 0.5f, (float)ya - 0.5f, (float)xb + 0.5f, (float)yb + 0.5f, 0, 0, 0, 0);
}

/* Page 2 on the LCD (sub_565F90 -> sub_4B95D0, pen origin (2, 2)): c = round(trunc(Scale x width("WIJS")) / Scale) / 4,
   line step lh = round(trunc(sy (cell - 2)) / sy); the label right-aligned on 2 + 11c - c/2, the value on
   2 + 11c + c/2; int(H / sy - 2) / lh lines shown, scrolled by the LCD's own start, which follows the selected line;
   the selected line framed by six segments in black. */
static void lcd_pit(Digital *d, const CockpitLcd *l) {
    const Font *f = &d->font;
    float sx = d->scale[0], sy = d->scale[1];
    int c = (int)lrintf(truncf(sx * text_sum(f, "WIJS")) / sx) / 4;
    int lh = (int)lrintf(truncf(sy * (float)(f->cell_h - 2)) / sy), fit, j;
    if (lh < 1) return;
    fit = (int)((float)d->bg_h / sy - 2.0f) / lh;
    if (fit < 1) return;
    if (l->pit_sel >= 0 && l->pit_sel < g_lcd_top) g_lcd_top = l->pit_sel;
    if (l->pit_sel >= g_lcd_top + fit) g_lcd_top = l->pit_sel - fit + 1;
    if (g_lcd_top > l->pit_n - 1) g_lcd_top = l->pit_n - 1;
    if (g_lcd_top < 0) g_lcd_top = 0;
    for (j = 0; j < fit && g_lcd_top + j < l->pit_n; j++) {
        const RacePitLine *p = &l->pit[g_lcd_top + j];
        float y = 2.0f + (float)(j * lh);
        put_text(d, (float)(2 + 11 * c - c / 2), y, TX_RIGHT, p->label);
        put_text(d, (float)(2 + 11 * c + c / 2), y, 0, p->value);
    }
    j = l->pit_sel - g_lcd_top;
    if (l->pit_sel >= 0 && l->pit_sel < l->pit_n && j >= 0 && j < fit) {
        int x0 = (int)(2.0f * sx), x1 = d->bg_w >= 300 ? d->bg_w - 15 : x0 + 250, h = (int)((float)lh * sy);
        int top = (int)(2.0f * sy) + j * h, bot = top + h;
        frame_line(d, x0, top - 1, x1, top - 1);
        frame_line(d, x0, top, x1, top);
        frame_line(d, x0, bot, x1, bot);
        frame_line(d, x0, bot + 1, x1, bot + 1);
        frame_line(d, x0, top - 1, x0, bot + 1);
        frame_line(d, x1, top - 1, x1, bot + 1);
    }
}

/* Page 3 on the LCD (sub_565A70): the damage picture HUDDAMAGEBKGD, composed as on the HUD (hud_damage_picture), drawn
   once in white over (0.065, 0.035, 0.52, 0.90) of the face, those four values taken once per process from the first
   LCD met (a static of the game's function); then FUEL / PIT right-aligned on 178 with their values on 186 at y 91 and
   137, the tyres right of 55 / from 110 at y 15 and 210, all in the LCD's colour. */
static float g_dmg_rect[4];
static int g_dmg_rect_set;

static void lcd_status(Digital *d, const CockpitLcd *l) {
    const HudPageText *t = &l->text;
    float sx = d->scale[0], sy = d->scale[1];
    if (!g_dmg_rect_set) {
        g_dmg_rect[0] = 0.065f * (float)d->bg_w;
        g_dmg_rect[1] = 0.035f * (float)d->bg_h;
        g_dmg_rect[2] = 0.52f * (float)d->bg_w;
        g_dmg_rect[3] = 0.90f * (float)d->bg_h;
        g_dmg_rect_set = 1;
    }
    if (l->dmg_serial) {
        add_item(d, FI_DAMAGE, DMG_PICTURE_LAYER, 0xFFFFFFFFu, g_dmg_rect[0], g_dmg_rect[1], g_dmg_rect[0] + g_dmg_rect[2],
                 g_dmg_rect[1] + g_dmg_rect[3], 0, 0, 1, 1);
        if (d->n_items > 0) d->items[d->n_items - 1].serial = l->dmg_serial;
    }
    put_text(d, pen_of(178, sx), pen_of(91, sy), TX_RIGHT, t->line[0].label);
    put_text(d, pen_of(186, sx), pen_of(91, sy), 0, t->line[0].value);
    put_text(d, pen_of(178, sx), pen_of(137, sy), TX_RIGHT, t->line[1].label);
    put_text(d, pen_of(186, sx), pen_of(137, sy), 0, t->line[1].value);
    put_text(d, pen_of(55, sx), pen_of(15, sy), TX_RIGHT, t->tyre[0]);
    put_text(d, pen_of(110, sx), pen_of(15, sy), 0, t->tyre[1]);
    put_text(d, pen_of(55, sx), pen_of(210, sy), TX_RIGHT, t->tyre[2]);
    put_text(d, pen_of(110, sx), pen_of(210, sy), 0, t->tyre[3]);
}

/* Page 4 on the LCD (sub_5684C0, the polygon of sub_566E00): the twelve icons of the HUD's atlas without labels, two
   columns at 0.346 and 0.346 + 0.154 of the width, six rows from 0.055 of the height, 0.15 apart, 0.11 x 0.145 each;
   u 0.902-0.945 and 0.951-0.994, v 0.707 + 0.049 k to 0.750 + 0.049 k; tinted as on the HUD. */
static void lcd_aids(Digital *d, const HudPageText *t) {
    float W = (float)d->bg_w, H = (float)d->bg_h;
    int k;
    for (k = 0; k < 12; k++) {
        int row = k / 2, right = k & 1;
        float x = 0.346f * W + (right ? 0.154f * W : 0.0f), y = 0.055f * H + (float)row * 0.15f * H;
        add_item(d, FI_ATLAS, 0, t->aid_tint[k], x, y, x + 0.11f * W, y + 0.145f * H, right ? 0.951f : 0.902f,
                 0.707f + 0.049f * (float)row, right ? 0.994f : 0.945f, 0.750f + 0.049f * (float)row);
    }
}

int cockpit_lcd_wanted(int inside) {
    const Digital *d = &g_digital[D_LCD];
    unsigned now = glview_frame_number() + 1u, seen = g_seen[H_DIGITAL + D_LCD];
    return d->bound && d->face.tex && (!d->posted || inside || (seen && now - seen <= 1u));
}

/* The page on the LCD (sub_5685D0): labels right-aligned on round(140 / sx), values from round(150 / sx), rows from
   round(5 / sy), round(45 / sy) apart (page 5: round(45 x 0.84 / sy)); the pages 1 to 4 their own way; "... N/A" for a
   watched AI car at round(20 / sx), round(5 / sy). */
void cockpit_lcd(const CockpitLcd *l) {
    static const char *const na[4] = {"Pit Menu N/A", "Vehicle Status N/A", "Driving Aids N/A", "Extra Info N/A"};
    Digital *d = &g_digital[D_LCD];
    const HudPageText *t = &l->text;
    float sx, sy, xl, xv, y0, step;
    int k;
    if (!d->bound) return;
    d->n_items = 0;
    if (g_lcd_trace_on) snprintf(g_lcd_trace, sizeof(g_lcd_trace), "lcd page %d mode %d:", l->page, l->mode);
    sx = d->scale[0];
    sy = d->scale[1];
    if (l->mode == LCD_NA) {
        if (l->page >= 2 && l->page <= 5) put_text(d, pen_of(20, sx), pen_of(5, sy), 0, lang_tr(na[l->page - 2]));
        return;
    }
    if (l->mode != LCD_PAGE) return;
    xl = pen_of(140, sx);
    xv = pen_of(150, sx);
    y0 = pen_of(5, sy);
    step = pen_of(45, sy);
    switch (l->page) {
    case 0:
        /* Lines 1 to 4, then the name of line 5 right-aligned on 240. */
        for (k = 0; k < 4; k++) {
            put_text(d, xl, y0 + (float)k * step, TX_RIGHT, t->line[k].label);
            put_text(d, xv, y0 + (float)k * step, 0, t->line[k].value);
        }
        put_text(d, pen_of(240, sx), y0 + 4.0f * step, TX_RIGHT, t->name);
        break;
    case 1: lcd_standings(d, t); break;
    case 2: lcd_pit(d, l); break;
    case 3: lcd_status(d, l); break;
    case 4: lcd_aids(d, t); break;
    case 5:
        step = pen_of(45.0f * 0.84f, sy);
        for (k = 0; k < t->lines && k < 6; k++) {
            put_text(d, xl, y0 + (float)k * step, TX_RIGHT, t->line[k].label);
            put_text(d, xv, y0 + (float)k * step, 0, t->line[k].value);
        }
        break;
    case 6:
        for (k = 0; k < t->lines && k < 4; k++) {
            put_text(d, xl, y0 + (float)k * step, TX_RIGHT, t->line[k].label);
            put_text(d, xv, y0 + (float)k * step, 0, t->line[k].value);
        }
        break;
    default: break;
    }
}

void cockpit_update(const CockpitValues *v) {
    int i, n = 0;
    float span;
    int kph = settings_value("Speed Units", 1) >= 0.5f;
    g_val = *v;
    g_rev_limit = v->rev_limit;
    /* The analog speedometer is always in km/h; Speed Units only changes the digital readout (spec_aiguilles). */
    g_gauge[G_SPEED].value = fabsf(v->speed) * 3.6f;
    g_gauge[G_TACH].value = v->rpm;
    g_gauge[G_WATER].value = v->water_c * 1.8f + 32.0f;
    g_gauge[G_OIL].value = v->oil_c * 1.8f + 32.0f;
    g_gauge[G_OILPRESS].value = v->oil_kpa * 0.14503774f;
    g_gauge[G_FUELPRESS].value = v->fuel_kpa * 0.14503774f;
    g_gauge[G_FUEL].value = v->fuel_frac;
    /* The peak (sub_5664F0): first the previous frame's value (from min) into the peak, then this frame's kept; only for a
       gauge whose top is above 0 (sub_566520). */
    for (i = 0; i < G_COUNT; i++) {
        Gauge *g = &g_gauge[i];
        if (!g->bound || !(gauge_max(g) > 0)) continue;
        if (g->peak < g->prev) g->peak = g->prev;
        g->prev = g->value - g->range[0];
    }
    readout_items(v, kph);
    memset(g_led_on, 0, sizeof(g_led_on));
    if (!v->powered) return;
    if (v->chaser) {
        /* One LED in four, a step every third of a second (round(3 t) mod 4, rounded to the nearest, ties to even). */
        int step = ((int)lrintf(v->clock * 3.0f) % 4 + 4) % 4;
        for (i = 0; i < 32; i++) g_led_on[i] = (unsigned char)((i & 3) == step);
    } else {
        /* RPM LEDs (sub_4B80B0): the mask is 0xFFFFFFFF shifted by 32 - n and the x86 keeps the shift's 5 low bits, so
           n = 0 (engine stopped, ignition on) or n outside 1..32 lights all 32 (spec_aiguilles 5.2). */
        span = v->rev_limit - fmaxf(0.01f, 0.5f * v->rev_logic);
        if (span > 0) n = (int)lrintf(v->rpm / span * 32.0f);
        for (i = 0; i < 32; i++) g_led_on[i] = (unsigned char)(n <= 0 || n > 32 || i < n);
    }
    /* Status LEDs (sub_5668A0): the player's car, or an AI car on page 0, 1 or 6; otherwise at frame 0. A blinking LED
       shows its frame 0 the first half of each second, its frame 1 the second (sub_566240). */
    if (!v->status_leds) return;
    {
        int second_half = fmodf(v->clock, 1.0f) >= 0.5f;
        g_led_on[LED_SL] = (unsigned char)(v->overheat && second_half);
        g_led_on[LED_LF] = (unsigned char)(v->fuel_low && second_half);
        g_led_on[LED_PSY] = (unsigned char)(v->pit_lights != 0);
        g_led_on[LED_PSR] = 0;
        g_led_on[LED_FR] = (unsigned char)(v->led_fr == 2 ? second_half : v->led_fr != 0);
        g_led_on[LED_FY] = (unsigned char)(v->led_fy != 0);
        g_led_on[LED_FB] = (unsigned char)(v->flag_blue != 0);
    }
}

/* Needle angle: the fraction of the range (unclamped) swept from the begin angle towards the end angle. */
static float needle_angle(const Gauge *g, float value) {
    /* RelativeTachometer: the tach's top is the rev limit (gauge_max). */
    float maxv = gauge_max(g);
    float f;
    f = maxv != g->range[0] ? (value - g->range[0]) / (maxv - g->range[0]) : 0.0f;
    float b = g->range[2], e = g->range[3], span;
    if (g->clockwise) {
        span = e >= b ? 360.0f - (e - b) : b - e;
        return b - f * span;
    }
    span = e >= b ? e - b : 360.0f - (b - e);
    return b + f * span;
}

/* Same placement as the game's textured quad: size is the needle bitmap times Needle,
   pivot is Center on the face. 0 deg puts the bitmap's v=0 edge to the right, y grows down. */
static void needle_uvs(const Gauge *g, int nw, int nh, float value, float uv[4][2]) {
    float a = needle_angle(g, value) * 3.14159265f / 180.0f;
    float d0 = cosf(a), d1 = -sinf(a), r0 = -d1, r1 = d0;
    float px = (float)g->bg_w * g->center[0];
    float py = (float)g->bg_h * g->center[1];
    float hw = (float)nw * g->needle[0] * 0.5f * g->fit;
    float hh = (float)nh * g->needle[1] * 0.5f * g->fit;
    static const float corner[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    int i;
    for (i = 0; i < 4; i++) {
        float fu = corner[i][0], fv = corner[i][1];
        float fx = px + r0 * ((fu * 2.0f - 1.0f) * hw) + d0 * ((1.0f - 2.0f * fv) * hh);
        float fy = py + r1 * ((fu * 2.0f - 1.0f) * hw) + d1 * ((1.0f - 2.0f * fv) * hh);
        uv[i][0] = g->bg_w > 0 ? fx / (float)g->bg_w : 0;
        uv[i][1] = g->bg_h > 0 ? fy / (float)g->bg_h : 0;
    }
}

static int is_gauge_local(int handle) {
    int r, gi = gauge_of(handle, &r);
    return gi >= 0 && g_gauge[gi].bound && g_gauge[gi].rank == r;
}

int cockpit_is_gauge(int handle) {
    CockpitSet *was = g_ck;
    int h = handle_set(handle), is = h > 0 && is_gauge_local(h);
    g_ck = was;
    return is;
}

int cockpit_is_face(int handle) {
    int h = handle > 0 ? handle % H_SET : 0;
    return (h >= H_GAUGE(0, 0) && h < H_LED) || (h >= H_DIGITAL && h < H_DIGITAL + D_COUNT);
}

int cockpit_names(const char *material, const char *texture) {
    int i;
    for (i = 0; i < D_COUNT && material && material[0]; i++) {
        if (strcasecmp(g_digital[i].background, material) == 0) return 1;
    }
    for (i = 0; i < G_COUNT && texture && texture[0]; i++) {
        if (gauge_rank(&g_gauge[i], i, texture) >= 0) return 1;
    }
    return 0;
}

int cockpit_needles(int handle, CockpitNeedle *out, int cap) {
    CockpitSet *was = g_ck;
    const Gauge *g;
    int n = 0, r;
    handle = handle_set(handle);
    if (!out || cap < 1 || handle <= 0 || !is_gauge_local(handle)) {
        g_ck = was;
        return 0;
    }
    g = &g_gauge[gauge_of(handle, &r)];
    g_ck = was;
    /* No needle picture: no quad at all, the peak's neither (sub_565120); the peak's quad has the needle's size. */
    if (!g->nd.tex) return 0;
    if (g->pk.tex && n < cap && g->peak >= 0) {
        out[n].tex = g->pk.tex;
        needle_uvs(g, g->nd_w, g->nd_h, g->range[0] + g->peak, out[n].uv);
        n++;
    }
    if (g->nd.tex && n < cap) {
        out[n].tex = g->nd.tex;
        needle_uvs(g, g->nd_w, g->nd_h, g->value, out[n].uv);
        n++;
    }
    return n;
}

/* The needle quad in face pixels (x right, y down from the top row), corners rounded to the pixel as the game does;
   the corners follow the needle bitmap's (0,0), (1,0), (1,1), (0,1) (spec_aiguilles). */
static void needle_quad(const Gauge *g, int nw, int nh, float value, float xy[8]) {
    float uv[4][2];
    int i;
    needle_uvs(g, nw, nh, value, uv);
    for (i = 0; i < 4; i++) {
        xy[i * 2] = floorf(uv[i][0] * (float)g->bg_w + 0.5f);
        xy[i * 2 + 1] = floorf(uv[i][1] * (float)g->bg_h + 0.5f);
    }
}

/* Pixels a quad touches (its bounding box, one pixel wider for the bilinear footprint). */
static void quad_box(const float xy[8], int r[4]) {
    float x0 = xy[0], x1 = xy[0], y0 = xy[1], y1 = xy[1];
    int i;
    for (i = 1; i < 4; i++) {
        x0 = fminf(x0, xy[i * 2]);
        x1 = fmaxf(x1, xy[i * 2]);
        y0 = fminf(y0, xy[i * 2 + 1]);
        y1 = fmaxf(y1, xy[i * 2 + 1]);
    }
    r[0] = (int)floorf(x0) - 1;
    r[1] = (int)floorf(y0) - 1;
    r[2] = (int)ceilf(x1) + 1;
    r[3] = (int)ceilf(y1) + 1;
}

/* The bitmap's texel at (u, v), bilinear and clamped as the GPU samples a clamped texture: texel centres at
   (i + 0.5) / size. */
static void sample_bilinear(const uint8_t *src, int sw, int sh, float u, float v, float out[4]) {
    float x = u * (float)sw - 0.5f, y = v * (float)sh - 0.5f;
    int x0 = (int)floorf(x), y0 = (int)floorf(y), k;
    float fx = x - (float)x0, fy = y - (float)y0;
    int xa = x0 < 0 ? 0 : x0 >= sw ? sw - 1 : x0, xb = x0 + 1 < 0 ? 0 : x0 + 1 >= sw ? sw - 1 : x0 + 1;
    int ya = y0 < 0 ? 0 : y0 >= sh ? sh - 1 : y0, yb = y0 + 1 < 0 ? 0 : y0 + 1 >= sh ? sh - 1 : y0 + 1;
    const uint8_t *p00 = src + ((size_t)ya * (size_t)sw + (size_t)xa) * 4, *p10 = src + ((size_t)ya * (size_t)sw + (size_t)xb) * 4;
    const uint8_t *p01 = src + ((size_t)yb * (size_t)sw + (size_t)xa) * 4, *p11 = src + ((size_t)yb * (size_t)sw + (size_t)xb) * 4;
    for (k = 0; k < 4; k++) {
        float top = (float)p00[k] + ((float)p10[k] - (float)p00[k]) * fx;
        float bot = (float)p01[k] + ((float)p11[k] - (float)p01[k]) * fx;
        out[k] = top + (bot - top) * fy;
    }
}

/* The needle drawn the way the GPU draws the game's quad (two triangles 0-1-2 and 0-2-3, texture coordinates
   interpolated across each, bilinear, alpha test > 0, SRC_ALPHA / INV_SRC_ALPHA), over the pixels of clip only. The
   face stays opaque. The reference of raster_needle (it visits every pixel of the quad's box): "faceold" composes with
   it, "facecheck" composes each face again with it and compares (face_test). */
static void raster_quad_ref(uint8_t *dst, int dw, int dh, const int clip[4], const float xy[8], const uint8_t *src, int sw, int sh) {
    static const float k_uv[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    static const int k_tri[2][3] = {{0, 1, 2}, {0, 2, 3}};
    float e[2][2][3]; /* per triangle, the barycentric weights of its first two corners as a x + b y + c */
    int ok[2], box[4], x, y, t;
    if (!src || sw < 1 || sh < 1) return;
    for (t = 0; t < 2; t++) {
        const int *v = k_tri[t];
        float ax = xy[v[0] * 2], ay = xy[v[0] * 2 + 1], bx = xy[v[1] * 2], by = xy[v[1] * 2 + 1];
        float cx = xy[v[2] * 2], cy = xy[v[2] * 2 + 1];
        float area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax), inv;
        ok[t] = area < -1e-6f || area > 1e-6f;
        inv = ok[t] ? 1.0f / area : 0.0f;
        e[t][0][0] = (by - cy) * inv;
        e[t][0][1] = (cx - bx) * inv;
        e[t][0][2] = (bx * cy - by * cx) * inv;
        e[t][1][0] = (cy - ay) * inv;
        e[t][1][1] = (ax - cx) * inv;
        e[t][1][2] = (cx * ay - cy * ax) * inv;
    }
    quad_box(xy, box);
    if (box[0] < clip[0]) box[0] = clip[0];
    if (box[1] < clip[1]) box[1] = clip[1];
    if (box[2] > clip[2]) box[2] = clip[2];
    if (box[3] > clip[3]) box[3] = clip[3];
    rect_clip(box, dw, dh);
    for (y = box[1]; y < box[3]; y++) {
        float py = (float)y + 0.5f;
        for (x = box[0]; x < box[2]; x++) {
            float px = (float)x + 0.5f;
            for (t = 0; t < 2; t++) {
                const int *v = k_tri[t];
                float w0, w1, w2, u, vv, s[4];
                uint8_t *d;
                int a, k;
                if (!ok[t]) continue;
                w0 = e[t][0][0] * px + e[t][0][1] * py + e[t][0][2];
                w1 = e[t][1][0] * px + e[t][1][1] * py + e[t][1][2];
                w2 = 1.0f - w0 - w1;
                /* A pixel on the shared edge 0-2 is the first triangle's (tested first). */
                if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                u = w0 * k_uv[v[0]][0] + w1 * k_uv[v[1]][0] + w2 * k_uv[v[2]][0];
                vv = w0 * k_uv[v[0]][1] + w1 * k_uv[v[1]][1] + w2 * k_uv[v[2]][1];
                sample_bilinear(src, sw, sh, u, vv, s);
                a = (int)(s[3] + 0.5f);
                if (a <= 0) break;
                d = dst + ((size_t)y * (size_t)dw + (size_t)x) * 4;
                for (k = 0; k < 3; k++) {
                    int c = (int)((s[k] * (float)a + (float)d[k] * (float)(255 - a)) / 255.0f + 0.5f);
                    d[k] = (uint8_t)(c > 255 ? 255 : c);
                }
                d[3] = 255;
                break;
            }
        }
    }
}

/* ---- needles on the CPU, only where they can colour (port) ----
   raster_quad_ref visits every pixel of the quad's box: about 40 000 for the rTrainer's tachometer (a 64 x 256 needle
   picture drawn 64 x 205 on a 256 x 256 face), 12 to 14 ms a frame on the console (13 November 2026), though the needle
   itself, 5 % of its picture, covers about 700 of them. Here a needle is drawn only over the pixels its shape
   (NeedleShape) can reach, found row by row from the quad and the shape (quad_spans), with raster_quad_ref's own
   operations (raster_needle): the face comes out the same, bit for bit ("facecheck" compares them on every frame). */

/* Emulator tests of the faces (face_test, below): words of autotest.txt. */
#define FACE_TEST_OLD 1
#define FACE_TEST_CHECK 2
#define FACE_TEST_COST 4
#define FACE_TEST_SCALAR 8
#define FACE_TEST_INKS 16
static int face_test(void);
static uint64_t g_cost_split[3]; /* "facecost": the needles' runs, picture put back, drawing (us, all gauges) */

/* NEON or not (port): the needles' short path and the readouts' items have both forms, which give the same pixels; the
   faster one on this machine is kept, from timing. The first compositions alternate between them (PICK_RUNS each, a whole face left out);
   then the one with the lower time per pixel drawn is used, and the log says so ("cockpit faces: ..."). (Vita3K
   emulates NEON much slower than the console runs it, so the answer differs there.) "facescalar" keeps NEON out. */
enum { PICK_NEEDLES, PICK_ITEMS, PICK_KINDS };
#define PICK_RUNS 64
static struct {
    int use;               /* -1 still timing, 0 plain, 1 NEON */
    unsigned n[2];
    uint64_t us[2];
    unsigned long px[2];
} g_pick[PICK_KINDS] = {{-1, {0, 0}, {0, 0}, {0, 0}}, {-1, {0, 0}, {0, 0}, {0, 0}}};
static int g_pick_now[PICK_KINDS]; /* the form of the composition under way */

/* The form for the next composition of this kind. */
static int pick_neon(int kind) {
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    if (face_test() & FACE_TEST_SCALAR) return g_pick_now[kind] = 0;
    if (g_pick[kind].use >= 0) return g_pick_now[kind] = g_pick[kind].use;
    return g_pick_now[kind] = g_pick[kind].n[1] < g_pick[kind].n[0];
#else
    (void)kind;
    return 0;
#endif
}

/* The time and pixels of the composition just done with that form; the choice once both have PICK_RUNS. */
static void pick_done(int kind, uint64_t us, int px) {
    static const char *const what[PICK_KINDS] = {"needles", "readouts"};
    int f = g_pick_now[kind];
    char line[200];
    if (g_pick[kind].use >= 0 || px <= 0 || (face_test() & FACE_TEST_SCALAR)) return;
#if !defined(__ARM_NEON) && !defined(__ARM_NEON__)
    return;
#endif
    g_pick[kind].n[f]++;
    g_pick[kind].us[f] += us;
    g_pick[kind].px[f] += (unsigned long)px;
    if (g_pick[kind].n[0] < PICK_RUNS || g_pick[kind].n[1] < PICK_RUNS) return;
    {
        double plain = (double)g_pick[kind].us[0] / (double)g_pick[kind].px[0], neon = (double)g_pick[kind].us[1] / (double)g_pick[kind].px[1];
        g_pick[kind].use = neon < plain;
        snprintf(line, sizeof(line), "cockpit faces: %s %.1f ns a pixel plain, %.1f with NEON (%u + %u compositions) -> %s", what[kind],
                 plain * 1000.0, neon * 1000.0, g_pick[kind].n[0], g_pick[kind].n[1], g_pick[kind].use ? "NEON" : "plain");
        glview_log(line);
    }
}

/* The quad's two triangles: per triangle the weights of its first two corners as a x + b y + c, with the operations of
   raster_quad_ref (the same numbers). */
typedef struct QuadSetup {
    float e[2][2][3];
    int ok[2];
} QuadSetup;

static const int k_quad_tri[2][3] = {{0, 1, 2}, {0, 2, 3}};

static void quad_setup(const float xy[8], QuadSetup *q) {
    int t;
    for (t = 0; t < 2; t++) {
        const int *v = k_quad_tri[t];
        float ax = xy[v[0] * 2], ay = xy[v[0] * 2 + 1], bx = xy[v[1] * 2], by = xy[v[1] * 2 + 1];
        float cx = xy[v[2] * 2], cy = xy[v[2] * 2 + 1];
        float area = (bx - ax) * (cy - ay) - (by - ay) * (cx - ax), inv;
        q->ok[t] = area < -1e-6f || area > 1e-6f;
        inv = q->ok[t] ? 1.0f / area : 0.0f;
        q->e[t][0][0] = (by - cy) * inv;
        q->e[t][0][1] = (cx - bx) * inv;
        q->e[t][0][2] = (bx * cy - by * cx) * inv;
        q->e[t][1][0] = (cy - ay) * inv;
        q->e[t][1][1] = (ax - cx) * inv;
        q->e[t][1][2] = (cx * ay - cy * ax) * inv;
    }
}

/* Pixels: how far the runs reach beyond the exact region (the float rounding of the bounds and of the samples, both
   far smaller). */
#define SPAN_MARGIN 0.5f

/* (u, v) as raster_quad_ref interpolates them in triangle t, as functions a x + b y + c of the pixel's sample point:
   first triangle (corners 0, 1, 2) u = w1 + w2 = 1 - w0, v = w2 = 1 - w0 - w1; second (0, 2, 3) u = w1, v = w1 + w2 =
   1 - w0. */
static void quad_uv_map(const QuadSetup *q, int t, float m[2][3]) {
    const float *e0 = q->e[t][0], *e1 = q->e[t][1];
    if (t == 0) {
        m[0][0] = -e0[0];
        m[0][1] = -e0[1];
        m[0][2] = 1.0f - e0[2];
        m[1][0] = -(e0[0] + e1[0]);
        m[1][1] = -(e0[1] + e1[1]);
        m[1][2] = 1.0f - e0[2] - e1[2];
    } else {
        memcpy(m[0], e1, sizeof(m[0]));
        m[1][0] = -e0[0];
        m[1][1] = -e0[1];
        m[1][2] = 1.0f - e0[2];
    }
}

/* The point of triangle t's plane at (u, v), from the corners (the map quad_uv_map undoes). */
static void quad_point(const float xy[8], int t, float u, float v, float p[2]) {
    int k;
    for (k = 0; k < 2; k++) {
        if (t == 0) p[k] = xy[k] + u * (xy[2 + k] - xy[k]) + v * (xy[4 + k] - xy[2 + k]);
        else p[k] = xy[k] + u * (xy[4 + k] - xy[6 + k]) + v * (xy[6 + k] - xy[k]);
    }
}

/* Plain comparisons and integer floor and ceiling for the runs (fminf, fmaxf, floorf and ceilf are library calls on the
   console, and the runs take hundreds of them a face); the values are finite and well within the int range. */
static inline float fmin2(float a, float b) {
    return a < b ? a : b;
}

static inline float fmax2(float a, float b) {
    return a > b ? a : b;
}

static inline int ifloor(float x) {
    int i = (int)x;
    return (float)i > x ? i - 1 : i;
}

static inline int iceil(float x) {
    int i = (int)x;
    return (float)i < x ? i + 1 : i;
}

/* The pixels of the face (dw x dh) where the quad can colour: those whose sample point (x + 0.5, y + 0.5), placed in
   the picture by either triangle's (u, v), falls in one of the shape's boxes. Each triangle maps a box to a
   parallelogram: per row, its run is where u and v both lie in the box (widened by SPAN_MARGIN pixels); a row keeps
   one run, from the leftmost to the rightmost of its boxes' (flo, fhi: float rows of dh). Returns 1 when every pixel of
   the runs that lies in a triangle samples the picture (sw x sh) at texel coordinates X, Y with 0 <= X < sw - 1 and
   0 <= Y < sh - 1 (no clamping, floor = truncation: raster_needle's short path); this takes the boxes' hull carried
   from one triangle's plane to the other's. */
static int quad_spans(const QuadSetup *q, const float xy[8], const NeedleShape *s, int dw, int dh, int sw, int sh, float *flo, float *fhi,
                      Spans *out) {
    float m[2][2][3], mu[2] = {0, 0}, mv[2] = {0, 0}, iu[2] = {0, 0}, iv[2] = {0, 0}, hull[4] = {3e38f, 3e38f, -3e38f, -3e38f};
    float lim[4] = {3e38f, 3e38f, -3e38f, -3e38f};
    int box[4], t, t2, k, y, ya, yb;
    out->y0 = out->y1 = 0;
    out->safe = 1;
    if (!s || s->n < 1) return 1;
    quad_box(xy, box);
    rect_clip(box, dw, dh);
    if (box[2] <= box[0] || box[3] <= box[1]) return 1;
    for (y = box[1]; y < box[3]; y++) {
        flo[y] = 3e38f;
        fhi[y] = -3e38f;
    }
    ya = box[3];
    yb = box[1];
    for (t = 0; t < 2; t++) {
        if (!q->ok[t]) continue;
        quad_uv_map(q, t, m[t]);
        mu[t] = SPAN_MARGIN * sqrtf(m[t][0][0] * m[t][0][0] + m[t][0][1] * m[t][0][1]);
        mv[t] = SPAN_MARGIN * sqrtf(m[t][1][0] * m[t][1][0] + m[t][1][1] * m[t][1][1]);
        iu[t] = m[t][0][0] != 0.0f ? 1.0f / m[t][0][0] : 0.0f;
        iv[t] = m[t][1][0] != 0.0f ? 1.0f / m[t][1][0] : 0.0f;
    }
    for (k = 0; k < s->n; k++) {
        const float *b = s->box[k];
        hull[0] = fmin2(hull[0], b[0]);
        hull[1] = fmin2(hull[1], b[1]);
        hull[2] = fmax2(hull[2], b[2]);
        hull[3] = fmax2(hull[3], b[3]);
        for (t = 0; t < 2; t++) {
            float u0, u1, v0, v1, p[2], ymin = 3e38f, ymax = -3e38f;
            int c, r0, r1;
            if (!q->ok[t]) continue;
            u0 = b[0] - mu[t];
            v0 = b[1] - mv[t];
            u1 = b[2] + mu[t];
            v1 = b[3] + mv[t];
            for (c = 0; c < 4; c++) {
                quad_point(xy, t, c & 1 ? u1 : u0, c & 2 ? v1 : v0, p);
                ymin = fmin2(ymin, p[1]);
                ymax = fmax2(ymax, p[1]);
            }
            r0 = ifloor(fmax2(ymin, (float)box[1])) - 1;
            r1 = iceil(fmin2(ymax, (float)box[3])) + 1;
            if (r0 < box[1]) r0 = box[1];
            if (r1 > box[3]) r1 = box[3];
            for (y = r0; y < r1; y++) {
                float py = (float)y + 0.5f, ku = m[t][0][1] * py + m[t][0][2], kv = m[t][1][1] * py + m[t][1][2];
                float lo = (float)box[0], hi = (float)box[2], a, z;
                if (iu[t] != 0.0f) {
                    a = (u0 - ku) * iu[t];
                    z = (u1 - ku) * iu[t];
                    lo = fmax2(lo, fmin2(a, z));
                    hi = fmin2(hi, fmax2(a, z));
                } else if (ku < u0 || ku > u1) {
                    continue;
                }
                if (iv[t] != 0.0f) {
                    a = (v0 - kv) * iv[t];
                    z = (v1 - kv) * iv[t];
                    lo = fmax2(lo, fmin2(a, z));
                    hi = fmin2(hi, fmax2(a, z));
                } else if (kv < v0 || kv > v1) {
                    continue;
                }
                if (!(lo <= hi)) continue;
                if (lo < flo[y]) flo[y] = lo;
                if (hi > fhi[y]) fhi[y] = hi;
                if (y < ya) ya = y;
                if (y + 1 > yb) yb = y + 1;
            }
        }
    }
    if (ya >= yb) return 1;
    for (y = ya; y < yb; y++) {
        int xa = 0, xb = 0;
        if (flo[y] <= fhi[y]) {
            /* Pixel x when its centre x + 0.5 lies in [lo, hi]. */
            xa = iceil(flo[y] - 0.5f);
            xb = ifloor(fhi[y] - 0.5f) + 1;
            if (xa < box[0]) xa = box[0];
            if (xb > box[2]) xb = box[2];
        }
        out->lo[y] = (int16_t)xa;
        out->hi[y] = (int16_t)xb;
    }
    out->y0 = ya;
    out->y1 = yb;
    /* Where the runs' pixels sample: the boxes' hull (widened as the runs are), carried by one triangle's plane and read
       back by either triangle. */
    for (t = 0; t < 2; t++) {
        if (!q->ok[t]) continue;
        for (k = 0; k < 4; k++) {
            float p[2];
            quad_point(xy, t, k & 1 ? hull[2] + mu[t] : hull[0] - mu[t], k & 2 ? hull[3] + mv[t] : hull[1] - mv[t], p);
            for (t2 = 0; t2 < 2; t2++) {
                float u, v;
                if (!q->ok[t2]) continue;
                u = m[t2][0][0] * p[0] + m[t2][0][1] * p[1] + m[t2][0][2];
                v = m[t2][1][0] * p[0] + m[t2][1][1] * p[1] + m[t2][1][2];
                lim[0] = fmin2(lim[0], u);
                lim[1] = fmin2(lim[1], v);
                lim[2] = fmax2(lim[2], u);
                lim[3] = fmax2(lim[3], v);
            }
        }
    }
    out->safe = lim[0] * (float)sw - 0.5f >= 0.01f && lim[2] * (float)sw - 0.5f <= (float)sw - 1.01f && lim[1] * (float)sh - 0.5f >= 0.01f &&
                lim[3] * (float)sh - 0.5f <= (float)sh - 1.01f;
    return out->safe;
}

/* r gets every pixel of a (one run per row: two runs of a row become one, with what lies between). */
static void spans_join(Spans *r, const Spans *a) {
    int y;
    for (y = a->y0; y < a->y1; y++) {
        if (a->lo[y] >= a->hi[y]) continue;
        if (r->lo[y] >= r->hi[y]) {
            r->lo[y] = a->lo[y];
            r->hi[y] = a->hi[y];
        } else {
            if (a->lo[y] < r->lo[y]) r->lo[y] = a->lo[y];
            if (a->hi[y] > r->hi[y]) r->hi[y] = a->hi[y];
        }
        if (y < r->y0) r->y0 = y;
        if (y + 1 > r->y1) r->y1 = y + 1;
    }
}

/* Bytes as floats (the same values as a conversion, read from memory). */
static float g_byte_float[256];

static void byte_floats(void) {
    int k;
    if (g_byte_float[255] != 0.0f) return;
    for (k = 0; k < 256; k++) g_byte_float[k] = (float)k;
}

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
/* raster_needle's short path (s->safe) on the NEON unit, four pixels side by side: each lane does what the VFP does for
   one value, so every number is the same as raster_quad_ref's. VMLA rounds the product, then the sum, as the VFPv3's
   chained VMLA; round to nearest; VCVT to integers truncates as the C casts; the comparisons with 0 are the C ones (no
   value is NaN); NEON's flushing of denormals is never met (the barycentric weights are 0 or above 1e-13: products of
   whole corner coordinates by 1 / area, at least 1 / 512^2, and their sums; the texel weights are 0 or above 2^-30;
   the colours are bytes). Then, per pixel: the four texels and the face's pixel read straight into NEON registers, the
   bilinear sample and the blend on the four channels at once, the divisions by 255 as in raster_needle (a pixel
   whose quotient lies within 1 / 4096 of a whole number is divided on the VFP). n pixels from d, the first sampled at
   px0. */
static void needle_row_neon(uint8_t *d, int n, float px0, const QuadSetup *q, const float ry[2][2], const uint32_t *tex, int sw, float fsw,
                            float fsh) {
    static const float k_step[4] = {0, 1, 2, 3};
    static const uint32_t k_tail[5][4] = {{0, 0, 0, 0}, {~0u, 0, 0, 0}, {~0u, ~0u, 0, 0}, {~0u, ~0u, ~0u, 0}, {~0u, ~0u, ~0u, ~0u}};
    const float32x4_t step = vld1q_f32(k_step), one = vdupq_n_f32(1.0f), half = vdupq_n_f32(0.5f);
    const float32x4_t inv255 = vdupq_n_f32(1.0f / 255.0f);
    const uint32x4_t ok0 = vdupq_n_u32(q->ok[0] ? ~0u : 0u), ok1 = vdupq_n_u32(q->ok[1] ? ~0u : 0u);
    const uint32x4_t m4094 = vdupq_n_u32(4094u), rgb = vld1q_u32(k_tail[3]);
    const int32x4_t ione = vdupq_n_s32(1);
    int32_t sidx[4];
    uint32_t sin[4];
    float sfxy[8];
    int i, k;
    for (i = 0; i < n; i += 4, d += 16) {
        const float32x4_t px = vaddq_f32(vdupq_n_f32(px0 + (float)i), step);
        float32x4_t w0 = vaddq_f32(vaddq_f32(vmulq_n_f32(px, q->e[0][0][0]), vdupq_n_f32(ry[0][0])), vdupq_n_f32(q->e[0][0][2]));
        float32x4_t w1 = vaddq_f32(vaddq_f32(vmulq_n_f32(px, q->e[0][1][0]), vdupq_n_f32(ry[0][1])), vdupq_n_f32(q->e[0][1][2]));
        float32x4_t w2 = vsubq_f32(vsubq_f32(one, w0), w1);
        float32x4_t x0 = vaddq_f32(vaddq_f32(vmulq_n_f32(px, q->e[1][0][0]), vdupq_n_f32(ry[1][0])), vdupq_n_f32(q->e[1][0][2]));
        float32x4_t x1 = vaddq_f32(vaddq_f32(vmulq_n_f32(px, q->e[1][1][0]), vdupq_n_f32(ry[1][1])), vdupq_n_f32(q->e[1][1][2]));
        float32x4_t x2 = vsubq_f32(vsubq_f32(one, x0), x1);
        /* w < 0 read from the sign bit (GCC turns NEON's float comparisons into VFP ones without -ffast-math): the
           same test, as no weight of a set-up triangle is ever -0 (a sum is -0 only from two -0, and a triangle's three
           coefficients are never all zero; 1 - w0 = 0 is +0). */
        uint32x4_t in0 = vbicq_u32(ok0, vreinterpretq_u32_s32(vshrq_n_s32(
                                            vorrq_s32(vorrq_s32(vreinterpretq_s32_f32(w0), vreinterpretq_s32_f32(w1)), vreinterpretq_s32_f32(w2)), 31)));
        uint32x4_t in1 = vbicq_u32(ok1, vreinterpretq_u32_s32(vshrq_n_s32(
                                            vorrq_s32(vorrq_s32(vreinterpretq_s32_f32(x0), vreinterpretq_s32_f32(x1)), vreinterpretq_s32_f32(x2)), 31)));
        /* The first triangle wins on the shared edge, as in raster_quad_ref. */
        float32x4_t u = vbslq_f32(in0, vaddq_f32(w1, w2), x1), v = vbslq_f32(in0, w2, vaddq_f32(x1, x2));
        float32x4_t sx = vsubq_f32(vmulq_n_f32(u, fsw), half), sy = vsubq_f32(vmulq_n_f32(v, fsh), half);
        int32x4_t ix = vcvtq_s32_f32(sx), iy = vcvtq_s32_f32(sy);
        float32x4x2_t f;
        f.val[0] = vsubq_f32(sx, vcvtq_f32_s32(ix));
        f.val[1] = vsubq_f32(sy, vcvtq_f32_s32(iy));
        vst1q_s32(sidx, vmlaq_n_s32(ix, iy, sw));
        vst1q_u32(sin, vandq_u32(vorrq_u32(in0, in1), vld1q_u32(k_tail[n - i < 4 ? n - i : 4])));
        vst2q_f32(sfxy, f);
        for (k = 0; k < 4; k++) {
            const uint32_t *p;
            uint8_t *dp = d + 4 * k;
            float32x2_t fxy;
            float32x4_t v00, v10, v01, v11, vt, vb, vs, vd, num;
            uint16x8_t ab, cd;
            int32x4_t ti;
            uint32x4_t nearv;
            uint32x2_t near2;
            int a;
            if (!sin[k]) continue;
            p = tex + sidx[k];
            if (!((p[0] | p[1] | p[sw] | p[sw + 1]) >> 24)) continue; /* alpha 0: a = 0 */
            fxy = vld1_f32(sfxy + 2 * k);
            ab = vmovl_u8(vreinterpret_u8_u32(vld1_u32(p)));
            cd = vmovl_u8(vreinterpret_u8_u32(vld1_u32(p + sw)));
            v00 = vcvtq_f32_u32(vmovl_u16(vget_low_u16(ab)));
            v10 = vcvtq_f32_u32(vmovl_u16(vget_high_u16(ab)));
            v01 = vcvtq_f32_u32(vmovl_u16(vget_low_u16(cd)));
            v11 = vcvtq_f32_u32(vmovl_u16(vget_high_u16(cd)));
            vt = vmlaq_lane_f32(v00, vsubq_f32(v10, v00), fxy, 0);
            vb = vmlaq_lane_f32(v01, vsubq_f32(v11, v01), fxy, 0);
            vs = vmlaq_lane_f32(vt, vsubq_f32(vb, vt), fxy, 1);
            a = vgetq_lane_s32(vcvtq_s32_f32(vaddq_f32(vs, half)), 3);
            if (a <= 0) continue;
            vd = vcvtq_f32_u32(vmovl_u16(vget_low_u16(vmovl_u8(vreinterpret_u8_u32(vld1_dup_u32((const uint32_t *)(const void *)dp))))));
            num = vmlaq_f32(vmulq_f32(vs, vcvtq_f32_s32(vdupq_n_s32(a))), vd, vcvtq_f32_s32(vdupq_n_s32(255 - a)));
            ti = vcvtq_n_s32_f32(vmlaq_f32(half, num, inv255), 12);
            nearv = vceqq_u32(vandq_u32(vreinterpretq_u32_s32(vaddq_s32(ti, ione)), m4094), vdupq_n_u32(0));
            nearv = vandq_u32(nearv, rgb);
            near2 = vorr_u32(vget_low_u32(nearv), vget_high_u32(nearv));
            if (vget_lane_u32(vpmax_u32(near2, near2), 0)) {
                float nk[4];
                uint32_t out = 0xFF000000u;
                int j;
                vst1q_f32(nk, num);
                for (j = 0; j < 3; j++) {
                    int c = (int)(nk[j] / 255.0f + 0.5f);
                    out |= (uint32_t)(c > 255 ? 255 : c) << (8 * j);
                }
                memcpy(dp, &out, 4);
            } else {
                uint8x8_t c8 = vqmovn_u16(vcombine_u16(vqmovun_s32(vshrq_n_s32(ti, 12)), vdup_n_u16(0)));
                vst1_lane_u32((uint32_t *)(void *)dp, vorr_u32(vreinterpret_u32_u8(c8), vdup_n_u32(0xFF000000u)), 0);
            }
        }
    }
}
#endif

/* The needle quad (set up in q) drawn over the pixels of s that are also in clip, with the operations of
   raster_quad_ref in the same order: the face comes out the same, bit for bit. Shortcuts that keep every result:
   - the row's y terms are taken once (the same products);
   - a sample whose four texels have no alpha is left at once (raster_quad_ref finds alpha 0 there: the pixel stays);
   - the colour is only computed past the alpha test;
   - s->safe (quad_spans): every texel coordinate is >= 0 and leaves room for the next texel, so floorf is the
     truncation and the clamps change nothing; the four texels are read as words;
   - the blend's division by 255 then + 0.5 and truncation: the product by the float nearest 1 / 255 lands within
     5e-5 of the quotient (both roundings, and the reciprocal's own error, on values up to 255), so its truncation is
     the same whenever its fraction is more than 1 / 4096 away from a whole number; the few others are divided.
   Returns the pixels visited. */
static int raster_needle(uint8_t *dst, int dw, const QuadSetup *q, const Spans *s, const Spans *clip, const uint8_t *src, int sw, int sh) {
    const float *f8 = g_byte_float, fsw = (float)sw, fsh = (float)sh;
    const uint32_t *tex = (const uint32_t *)src;
    int y, ya = s->y0 > clip->y0 ? s->y0 : clip->y0, yb = s->y1 < clip->y1 ? s->y1 : clip->y1, n = 0;
    if (!src || sw < 1 || sh < 1) return 0;
    byte_floats();
    for (y = ya; y < yb; y++) {
        int xa = s->lo[y] > clip->lo[y] ? s->lo[y] : clip->lo[y], xb = s->hi[y] < clip->hi[y] ? s->hi[y] : clip->hi[y], x;
        float py = (float)y + 0.5f, px, ry[2][2];
        uint8_t *d;
        if (xa >= xb) continue;
        n += xb - xa;
        ry[0][0] = q->e[0][0][1] * py;
        ry[0][1] = q->e[0][1][1] * py;
        ry[1][0] = q->e[1][0][1] * py;
        ry[1][1] = q->e[1][1][1] * py;
        px = (float)xa + 0.5f;
        d = dst + ((size_t)y * (size_t)dw + (size_t)xa) * 4;
        if (s->safe) {
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
            if (g_pick_now[PICK_NEEDLES]) {
                needle_row_neon(d, xb - xa, px, q, (const float(*)[2])ry, tex, sw, fsw, fsh);
                continue;
            }
#endif
            for (x = xa; x < xb; x++, px += 1.0f, d += 4) {
                int t;
                for (t = 0; t < 2; t++) {
                    const uint32_t *p;
                    uint32_t c00, c10, c01, c11, dc, out;
                    float w0, w1, w2, u, v, sx, sy, fx, fy, top, bot, fa, fb;
                    int ix, iy, a, k;
                    if (!q->ok[t]) continue;
                    w0 = q->e[t][0][0] * px + ry[t][0] + q->e[t][0][2];
                    w1 = q->e[t][1][0] * px + ry[t][1] + q->e[t][1][2];
                    w2 = 1.0f - w0 - w1;
                    if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                    /* raster_quad_ref's sums of corner weights times 0 or 1, the zero terms left out (adding them
                       changes at most the sign of a zero, which the next step drops). */
                    if (t == 0) {
                        u = w1 + w2;
                        v = w2;
                    } else {
                        u = w1;
                        v = w1 + w2;
                    }
                    sx = u * fsw - 0.5f;
                    sy = v * fsh - 0.5f;
                    ix = (int)sx;
                    iy = (int)sy;
                    fx = sx - (float)ix;
                    fy = sy - (float)iy;
                    p = tex + (size_t)iy * (size_t)sw + (size_t)ix;
                    c00 = p[0];
                    c10 = p[1];
                    c01 = p[sw];
                    c11 = p[sw + 1];
                    if (!((c00 | c10 | c01 | c11) >> 24)) break; /* alpha 0: a = 0 */
                    top = f8[c00 >> 24] + (f8[c10 >> 24] - f8[c00 >> 24]) * fx;
                    bot = f8[c01 >> 24] + (f8[c11 >> 24] - f8[c01 >> 24]) * fx;
                    a = (int)(top + (bot - top) * fy + 0.5f);
                    if (a <= 0) break;
                    fa = (float)a;
                    fb = (float)(255 - a);
                    memcpy(&dc, d, 4);
                    out = 0xFF000000u;
                    for (k = 0; k < 24; k += 8) {
                        float tk = f8[(c00 >> k) & 255u] + (f8[(c10 >> k) & 255u] - f8[(c00 >> k) & 255u]) * fx;
                        float bk = f8[(c01 >> k) & 255u] + (f8[(c11 >> k) & 255u] - f8[(c01 >> k) & 255u]) * fx;
                        float num = (tk + (bk - tk) * fy) * fa + f8[(dc >> k) & 255u] * fb;
                        float r = num * (1.0f / 255.0f) + 0.5f;
                        int c = (int)(r * 4096.0f);
                        if (((c + 1) & 4095) < 2) c = (int)(num / 255.0f + 0.5f) << 12;
                        c >>= 12;
                        out |= (uint32_t)(c > 255 ? 255 : c) << k;
                    }
                    memcpy(d, &out, 4);
                    break;
                }
            }
            continue;
        }
        for (x = xa; x < xb; x++, px += 1.0f, d += 4) {
            int t;
            for (t = 0; t < 2; t++) {
                const uint8_t *p00, *p10, *p01, *p11;
                float w0, w1, w2, u, v, sx, sy, fx, fy, top, bot, fa, fb;
                int ix, iy, xa_, xb_, ya_, yb_, a, k;
                if (!q->ok[t]) continue;
                w0 = q->e[t][0][0] * px + ry[t][0] + q->e[t][0][2];
                w1 = q->e[t][1][0] * px + ry[t][1] + q->e[t][1][2];
                w2 = 1.0f - w0 - w1;
                if (w0 < 0 || w1 < 0 || w2 < 0) continue;
                if (t == 0) {
                    u = w1 + w2;
                    v = w2;
                } else {
                    u = w1;
                    v = w1 + w2;
                }
                /* sample_bilinear, floorf done on the integer (exact for these values). */
                sx = u * fsw - 0.5f;
                sy = v * fsh - 0.5f;
                ix = (int)sx;
                iy = (int)sy;
                if ((float)ix > sx) ix--;
                if ((float)iy > sy) iy--;
                fx = sx - (float)ix;
                fy = sy - (float)iy;
                xa_ = ix < 0 ? 0 : ix >= sw ? sw - 1 : ix;
                xb_ = ix + 1 < 0 ? 0 : ix + 1 >= sw ? sw - 1 : ix + 1;
                ya_ = iy < 0 ? 0 : iy >= sh ? sh - 1 : iy;
                yb_ = iy + 1 < 0 ? 0 : iy + 1 >= sh ? sh - 1 : iy + 1;
                p00 = src + ((size_t)ya_ * (size_t)sw + (size_t)xa_) * 4;
                p10 = src + ((size_t)ya_ * (size_t)sw + (size_t)xb_) * 4;
                p01 = src + ((size_t)yb_ * (size_t)sw + (size_t)xa_) * 4;
                p11 = src + ((size_t)yb_ * (size_t)sw + (size_t)xb_) * 4;
                if (!(p00[3] | p10[3] | p01[3] | p11[3])) break; /* alpha 0: a = 0 */
                top = f8[p00[3]] + (f8[p10[3]] - f8[p00[3]]) * fx;
                bot = f8[p01[3]] + (f8[p11[3]] - f8[p01[3]]) * fx;
                a = (int)(top + (bot - top) * fy + 0.5f);
                if (a <= 0) break;
                fa = (float)a;
                fb = (float)(255 - a);
                for (k = 0; k < 3; k++) {
                    float tk = f8[p00[k]] + (f8[p10[k]] - f8[p00[k]]) * fx;
                    float bk = f8[p01[k]] + (f8[p11[k]] - f8[p01[k]]) * fx;
                    int c = (int)(((tk + (bk - tk) * fy) * fa + f8[d[k]] * fb) / 255.0f + 0.5f);
                    d[k] = (uint8_t)(c > 255 ? 255 : c);
                }
                d[3] = 255;
                break;
            }
        }
    }
    return n;
}

/* The picture back over the pixels of s: their box in r, their count returned. */
static int face_restore_spans(Face *f, const uint8_t *bg, const Spans *s, int r[4]) {
    int y, n = 0;
    r[0] = f->w;
    r[1] = f->h;
    r[2] = r[3] = 0;
    for (y = s->y0; y < s->y1; y++) {
        int a = s->lo[y], b = s->hi[y];
        size_t at;
        if (a >= b) continue;
        at = ((size_t)y * (size_t)f->w + (size_t)a) * 4;
        memcpy(f->px + at, bg + at, (size_t)(b - a) * 4);
        n += b - a;
        if (a < r[0]) r[0] = a;
        if (b > r[2]) r[2] = b;
        if (y < r[1]) r[1] = y;
        r[3] = y + 1;
    }
    return n;
}

/* A gauge's face on the CPU: of the needles that moved, the pixels the old and the new one cover get the picture back,
   then the peak needle and the needle are drawn over those pixels (each over the part its shape reaches); the face is
   then what the game draws on its whole target, picture, peak needle, needle. The first time, the whole face. Returns
   the pixels the needles visited. */
static int gauge_compose(Gauge *g, const float qn[8], const float qp[8]) {
    QuadSetup sn, sp;
    Spans *redo = &g->redo, swap;
    int moved_n = !g->posted || memcmp(qn, g->quad_n, sizeof(g->quad_n)) != 0;
    int moved_p = !g->posted || memcmp(qp, g->quad_p, sizeof(g->quad_p)) != 0;
    int r[4], drawn = 0, copied, y;
    uint64_t t0 = face_test() ? glview_now() : 0, t1, t2;
    if (g->nd_px) quad_setup(qn, &sn);
    if (g->pk_px) quad_setup(qp, &sp);
    if (moved_n) {
        g->tn.y0 = g->tn.y1 = 0;
        if (g->nd_px) quad_spans(&sn, qn, &g->nd_shape, g->bg_w, g->bg_h, g->nd_w, g->nd_h, g->row_mem, g->row_mem + g->bg_h, &g->tn);
    }
    if (moved_p) {
        g->tp.y0 = g->tp.y1 = 0;
        if (g->pk_px) quad_spans(&sp, qp, &g->pk_shape, g->bg_w, g->bg_h, g->pk_w, g->pk_h, g->row_mem, g->row_mem + g->bg_h, &g->tp);
    }
    if (!g->posted) {
        for (y = 0; y < g->bg_h; y++) {
            redo->lo[y] = 0;
            redo->hi[y] = (int16_t)g->bg_w;
        }
        redo->y0 = 0;
        redo->y1 = g->bg_h;
    } else {
        memset(redo->lo, 0, sizeof(int16_t) * (size_t)g->bg_h);
        memset(redo->hi, 0, sizeof(int16_t) * (size_t)g->bg_h);
        redo->y0 = g->bg_h;
        redo->y1 = 0;
        if (moved_p) {
            spans_join(redo, &g->sp);
            spans_join(redo, &g->tp);
        }
        if (moved_n) {
            spans_join(redo, &g->sn);
            spans_join(redo, &g->tn);
        }
        if (redo->y1 < redo->y0) redo->y0 = redo->y1 = 0;
    }
    if (moved_n) {
        swap = g->sn;
        g->sn = g->tn;
        g->tn = swap;
    }
    if (moved_p) {
        swap = g->sp;
        g->sp = g->tp;
        g->tp = swap;
    }
    t1 = t0 ? glview_now() : 0;
    copied = face_restore_spans(&g->face, g->bg_px, redo, r);
    t2 = t0 ? glview_now() : 0;
    if (g->pk_px) drawn += raster_needle(g->face.px, g->bg_w, &sp, &g->sp, redo, g->pk_px, g->pk_w, g->pk_h);
    if (g->nd_px) drawn += raster_needle(g->face.px, g->bg_w, &sn, &g->sn, redo, g->nd_px, g->nd_w, g->nd_h);
    if (t0) {
        /* "facecost": the runs, the picture put back, the drawing. */
        g_cost_split[0] += t1 - t0;
        g_cost_split[1] += t2 - t1;
        g_cost_split[2] += glview_now() - t2;
    }
    glview_count(GLC_FACE_DRAWN, drawn);
    glview_count(GLC_FACE_COPIED, copied);
    if (r[2] > r[0] && r[3] > r[1]) face_changed(&g->face, r);
    return drawn;
}

/* The pixels raster_quad_ref visits for a quad: its box inside clip and the face. */
static int box_area(const float xy[8], const int clip[4], int w, int h) {
    int b[4];
    quad_box(xy, b);
    if (b[0] < clip[0]) b[0] = clip[0];
    if (b[1] < clip[1]) b[1] = clip[1];
    if (b[2] > clip[2]) b[2] = clip[2];
    if (b[3] > clip[3]) b[3] = clip[3];
    rect_clip(b, w, h);
    return b[2] > b[0] && b[3] > b[1] ? (b[2] - b[0]) * (b[3] - b[1]) : 0;
}

/* ---- emulator tests of the faces (port) ---- */

static int g_face_test = -1;

/* Words of ux0:data/rfvita/autotest.txt, a file only the emulator's copy of the data has, read once: "faceold" composes
   the gauges the former way (raster_quad_ref over the quads' boxes: the cost before); "facecheck" composes each CPU
   face again from its picture after each change, with the former code (raster_quad_ref, raster_item over the whole
   face), and compares it with the face, pixel by pixel (log "facecheck ...", pictures face_*.tga); "facecost" (also
   with the two others) logs the time and pixels of each face's composing ("facecost ..."), also where no "prof" line
   is written (the monitor); "facescalar" keeps the NEON unit out (raster_needle's short path and raster_item channel by
   channel, the same numbers: Vita3K emulates NEON much slower than the console runs it). Without them nothing
   changes. */
static int face_test(void) {
    if (g_face_test < 0) {
        char text[PATH_CAP];
        size_t n = 0;
        FILE *f;
        snprintf(text, sizeof(text), "%s/autotest.txt", plat_port_dir());
        f = fopen(text, "rb");
        g_face_test = 0;
        if (f) {
            n = fread(text, 1, sizeof(text) - 1, f);
            fclose(f);
        }
        text[n] = 0;
        if (strstr(text, "faceold")) g_face_test |= FACE_TEST_OLD;
        if (strstr(text, "facecheck")) g_face_test |= FACE_TEST_CHECK;
        if (strstr(text, "facecost")) g_face_test |= FACE_TEST_COST;
        if (strstr(text, "facescalar")) g_face_test |= FACE_TEST_SCALAR;
        if (strstr(text, "faceinks")) g_face_test |= FACE_TEST_INKS;
    }
    return g_face_test;
}

/* "facecost": per face, the composings, their time and the pixels the rasterisers visited; a line every 300. */
typedef struct FaceCost {
    unsigned n;
    uint64_t us;
    unsigned long px;
} FaceCost;
static FaceCost g_cost[G_COUNT + D_COUNT];

static void face_cost(int slot, const char *name, uint64_t us, int px) {
    FaceCost *c = &g_cost[slot];
    char line[160];
    if (!face_test()) return;
    c->n++;
    c->us += us;
    c->px += (unsigned long)px;
    if (c->n % 300) return;
    snprintf(line, sizeof(line), "facecost %s (%s path): %u composed, %.1f us and %.0f px drawn per face", name,
             (face_test() & FACE_TEST_OLD) ? "former" : (face_test() & FACE_TEST_SCALAR) ? "new, no NEON" : "new, picked", c->n,
             (double)c->us / (double)c->n, (double)c->px / (double)c->n);
    glview_log(line);
    if (slot < G_COUNT && !(face_test() & FACE_TEST_OLD)) {
        snprintf(line, sizeof(line), "facecost needles: runs %.1f us, picture put back %.1f us, drawing %.1f us per face (all gauges)",
                 (double)g_cost_split[0] / (double)c->n, (double)g_cost_split[1] / (double)c->n, (double)g_cost_split[2] / (double)c->n);
        glview_log(line);
    }
}

/* A w x h RGBA picture as a 32-bit TGA, top row first. */
static int tga_write(const char *path, const uint8_t *px, int w, int h) {
    uint8_t hdr[18], *row;
    FILE *f;
    int x, y;
    if (!px || w < 1 || h < 1) return 0;
    f = fopen(path, "wb");
    if (!f) return 0;
    memset(hdr, 0, sizeof(hdr));
    hdr[2] = 2;
    hdr[12] = (uint8_t)(w & 255);
    hdr[13] = (uint8_t)(w >> 8);
    hdr[14] = (uint8_t)(h & 255);
    hdr[15] = (uint8_t)(h >> 8);
    hdr[16] = 32;
    hdr[17] = 0x28; /* top row first, 8 alpha bits */
    fwrite(hdr, 1, sizeof(hdr), f);
    row = xmalloc((size_t)w * 4);
    for (y = 0; y < h; y++) {
        const uint8_t *p = px + (size_t)y * (size_t)w * 4;
        for (x = 0; x < w; x++) {
            row[x * 4] = p[x * 4 + 2];
            row[x * 4 + 1] = p[x * 4 + 1];
            row[x * 4 + 2] = p[x * 4];
            row[x * 4 + 3] = p[x * 4 + 3];
        }
        fwrite(row, 1, (size_t)w * 4, f);
    }
    free(row);
    fclose(f);
    return 1;
}

typedef struct FaceCheck {
    unsigned checks, bad, pixels, worst;
} FaceCheck;
static FaceCheck g_check[G_COUNT + D_COUNT];
static uint8_t *g_check_px;
static size_t g_check_cap;

/* Room for a reference picture of w x h. */
static uint8_t *check_buffer(int w, int h) {
    size_t need = (size_t)w * (size_t)h * 4;
    if (need > g_check_cap) {
        free(g_check_px);
        g_check_px = xmalloc(need);
        g_check_cap = need;
    }
    return g_check_px;
}

/* The face against its reference: counts, the first difference, a line every 300 checks, both pictures at the 30th
   and the 600th check (ux0:data/rfvita/face_NAME_N_new.tga / _ref.tga). */
static void check_face(int slot, const char *name, const uint8_t *px, const uint8_t *ref, int w, int h) {
    FaceCheck *c = &g_check[slot];
    size_t i, count = (size_t)w * (size_t)h, first = 0;
    unsigned n = 0, worst = 0;
    char line[200];
    for (i = 0; i < count; i++) {
        const uint8_t *a = px + i * 4, *b = ref + i * 4;
        int k;
        if (!memcmp(a, b, 4)) continue;
        if (!n) first = i;
        n++;
        for (k = 0; k < 4; k++) {
            unsigned d = a[k] > b[k] ? (unsigned)(a[k] - b[k]) : (unsigned)(b[k] - a[k]);
            if (d > worst) worst = d;
        }
    }
    c->checks++;
    if (n) {
        const uint8_t *a = px + first * 4, *b = ref + first * 4;
        c->bad++;
        c->pixels += n;
        if (worst > c->worst) c->worst = worst;
        if (c->bad <= 3) {
            snprintf(line, sizeof(line), "facecheck %s: check %u differs, %u pixels (max %u), first at %d,%d: %02X%02X%02X%02X, reference %02X%02X%02X%02X",
                     name, c->checks, n, worst, (int)(first % (size_t)w), (int)(first / (size_t)w), a[0], a[1], a[2], a[3], b[0], b[1], b[2], b[3]);
            glview_log(line);
        }
    }
    if (c->checks == 30 || c->checks == 600) {
        char path[PATH_CAP];
        snprintf(path, sizeof(path), "%s/face_%s_%04u_new.tga", plat_port_dir(), name, c->checks);
        tga_write(path, px, w, h);
        snprintf(path, sizeof(path), "%s/face_%s_%04u_ref.tga", plat_port_dir(), name, c->checks);
        tga_write(path, ref, w, h);
    }
    if (c->checks % 300 == 0) {
        snprintf(line, sizeof(line), "facecheck %s: %u compared, %u differ (%u pixels, max %u)", name, c->checks, c->bad, c->pixels, c->worst);
        glview_log(line);
    }
}

/* A gauge's face composed again from its picture with raster_quad_ref over the whole face, and compared. */
static void gauge_check(const Gauge *g, int index, const float qn[8], const float qp[8]) {
    const int all[4] = {0, 0, g->bg_w, g->bg_h};
    uint8_t *ref;
    if (!g->face.px) return;
    ref = check_buffer(g->bg_w, g->bg_h);
    memcpy(ref, g->bg_px, (size_t)g->bg_w * (size_t)g->bg_h * 4);
    if (g->pk_px) raster_quad_ref(ref, g->bg_w, g->bg_h, all, qp, g->pk_px, g->pk_w, g->pk_h);
    if (g->nd_px) raster_quad_ref(ref, g->bg_w, g->bg_h, all, qn, g->nd_px, g->nd_w, g->nd_h);
    check_face(index, k_prefix[index], g->face.px, ref, g->bg_w, g->bg_h);
}

/* GPU path: the file's picture copied over the whole face as is (no blending), then quads blended with
   SRC_ALPHA / INV_SRC_ALPHA and the alpha test (spec_aiguilles). */
static void face_open(Face *f) {
    static const float uv[8] = {0, 0, 1, 0, 1, 1, 0, 1};
    float xy[8] = {0, 0, (float)f->w, 0, (float)f->w, (float)f->h, 0, (float)f->h};
    glview_target_begin2d(&f->target);
    gfx_blend(0);
    glview_draw_quad(f->bg.tex, xy, uv, RGBA8(255, 255, 255, 255));
    glview_flush();
    gfx_blend(1);
    gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
    gfx_basic_alpha_test(GFX_GREATER, 0.0f);
}

static void face_close(void) {
    glview_flush();
    gfx_basic_alpha_test(0, 0.0f);
}

/* ---------- drawing the displays' lists ---------- */

/* A face is redrawn while it is seen: in the cockpit camera, or when its material was drawn last frame (any camera). */
static int face_wanted(int handle) {
    unsigned now = glview_frame_number() + 1u;
    return g_inside || (handle > 0 && handle < H_ALL && g_seen[handle] && now - g_seen[handle] <= 1u);
}

/* The pixels an item covers: those whose sample point (x, y) lies in [x0, x1) x [y0, y1). */
static void item_box(const FaceItem *it, int r[4]) {
    r[0] = (int)ceilf(it->x0);
    r[1] = (int)ceilf(it->y0);
    r[2] = (int)ceilf(it->x1);
    r[3] = (int)ceilf(it->y1);
}

/* The picture an item samples: the display's font, the HUD's atlas or a damage layer (hud_art). */
static const uint8_t *item_pixels(const Digital *d, const FaceItem *it, int *w, int *h) {
    const uint8_t *px = 0;
    switch (it->kind) {
    case FI_GLYPH:
        *w = d->font.w;
        *h = d->font.h;
        return d->font.px;
    case FI_ATLAS: return hud_art(HUD_ART_ATLAS, &px, w, h) ? px : 0;
    case FI_DAMAGE: return hud_art(HUD_ART_DAMAGE + it->layer, &px, w, h) ? px : 0;
    default: return 0;
    }
}

/* Port: the box of the texels with alpha among columns reg[0]..reg[2] and rows reg[1]..reg[3] (inclusive) of a picture of
   width sw (box[0] > box[2] when there is none), cached by picture and region; the cache is emptied with the
   pictures (cockpit_reset, a new HUD art). */
#define INK_CACHE 512 /* a power of two: a font's glyphs and the HUD art's regions of three readouts, two places each */
static struct {
    const uint8_t *src;
    int reg[4], box[4];
} g_ink[INK_CACHE];

static void ink_texels(const uint8_t *src, int sw, const int reg[4], int box[4]) {
    /* Glyph cells differ by a few bits of two numbers: every word is mixed before the slot is cut from the top. */
    unsigned h = (unsigned)(uintptr_t)src * 2654435761u, slot;
    int x, y, k;
    for (k = 0; k < 4; k++) h = (h ^ (unsigned)reg[k]) * 2654435761u;
    slot = h >> 23;
    if (face_test() & FACE_TEST_INKS) {
        /* "faceinks": the cache as it was before (64 places, one each), to compare the costs. */
        slot = (((unsigned)(uintptr_t)src >> 4) ^ (unsigned)reg[0] * 31u ^ (unsigned)reg[1] * 131u ^ (unsigned)reg[2] * 521u ^
                (unsigned)reg[3] * 2053u) % 64u;
        if (g_ink[slot].src == src && !memcmp(g_ink[slot].reg, reg, sizeof(g_ink[slot].reg))) {
            memcpy(box, g_ink[slot].box, sizeof(g_ink[slot].box));
            return;
        }
        g_ink[slot].src = 0;
    }
    for (k = 0; k < 2 && !(face_test() & FACE_TEST_INKS); k++) {
        unsigned s = (slot + (unsigned)k) % INK_CACHE;
        if (g_ink[s].src == src && !memcmp(g_ink[s].reg, reg, sizeof(g_ink[s].reg))) {
            memcpy(box, g_ink[s].box, sizeof(g_ink[s].box));
            return;
        }
    }
    /* The second place when the first is taken by another region. */
    if (g_ink[slot].src) slot = (slot + 1u) % INK_CACHE;
    glview_count(GLC_FACE_SCANS, 1);
    box[0] = box[1] = 1 << 30;
    box[2] = box[3] = -1;
    for (y = reg[1]; y <= reg[3]; y++) {
        const uint8_t *row = src + (size_t)y * (size_t)sw * 4;
        for (x = reg[0]; x <= reg[2]; x++) {
            if (!row[x * 4 + 3]) continue;
            if (x < box[0]) box[0] = x;
            if (x > box[2]) box[2] = x;
            if (y < box[1]) box[1] = y;
            box[3] = y;
        }
    }
    g_ink[slot].src = src;
    memcpy(g_ink[slot].reg, reg, sizeof(g_ink[slot].reg));
    memcpy(g_ink[slot].box, box, sizeof(g_ink[slot].box));
}

/* The ink of an item (port): the pixels it can change, within its box (an item's glyph cell holds its glyph and much
   transparent room). raster_item reads at pixel x the texel columns floor(X) and floor(X) + 1, clamped, with X =
   (u0 + (x - x0) du) w - 0.5, and leaves the pixel when its four texels have no alpha. If the texels with alpha among
   those the box reads lie in columns L..R, only X in [L - 1, R + 1) can reach them (no bound on a side where they
   reach the picture's edge: the clamped samples beyond it read them); the same for the rows; one pixel more on each
   side for the rounding. An item that reads no alpha changes nothing (an empty ink). */
static void item_ink(const Digital *d, const FaceItem *it, int r[4]) {
    const uint8_t *src;
    float org[2], t0[2], dt[2], size[2];
    int sw = 0, sh = 0, reg[4], box[4], k;
    item_box(it, r);
    if (it->kind == FI_FRAME || it->kind == FI_RECT || r[2] <= r[0] || r[3] <= r[1]) return;
    /* The damage picture changes under the same item: its whole box. */
    if (it->kind == FI_DAMAGE && it->layer == DMG_PICTURE_LAYER) return;
    src = item_pixels(d, it, &sw, &sh);
    if (!src || sw < 1 || sh < 1 || it->x1 <= it->x0 || it->y1 <= it->y0) return;
    for (k = 0; k < 2; k++) {
        int n = k ? sh : sw;
        float xa, xb, lo, hi;
        org[k] = k ? it->y0 : it->x0;
        t0[k] = k ? it->v0 : it->u0;
        dt[k] = ((k ? it->v1 : it->u1) - t0[k]) / ((k ? it->y1 : it->x1) - org[k]);
        size[k] = (float)n;
        xa = (t0[k] + ((float)r[k] - org[k]) * dt[k]) * size[k] - 0.5f;
        xb = (t0[k] + ((float)(r[k + 2] - 1) - org[k]) * dt[k]) * size[k] - 0.5f;
        lo = fminf(xa, xb);
        hi = fmaxf(xa, xb);
        if (!(lo > -1e6f && hi < 1e6f)) return;
        reg[k] = (int)floorf(lo) - 1;
        reg[k + 2] = (int)floorf(hi) + 2;
        if (reg[k] < 0) reg[k] = 0;
        if (reg[k] > n - 1) reg[k] = n - 1;
        if (reg[k + 2] < 0) reg[k + 2] = 0;
        if (reg[k + 2] > n - 1) reg[k + 2] = n - 1;
    }
    ink_texels(src, sw, reg, box);
    if (box[0] > box[2]) {
        r[2] = r[0];
        r[3] = r[1];
        return;
    }
    for (k = 0; k < 2; k++) {
        int n = k ? sh : sw, open_lo = box[k] == 0, open_hi = box[k + 2] == n - 1;
        float lo = (float)box[k] - 1.0f, hi = (float)box[k + 2] + 1.0f, pa, pb;
        if (dt[k] == 0.0f) continue; /* the whole box reads the same texels */
        /* The pixels where X = lo and X = hi. */
        pa = org[k] + ((lo + 0.5f) / size[k] - t0[k]) / dt[k];
        pb = org[k] + ((hi + 0.5f) / size[k] - t0[k]) / dt[k];
        if (dt[k] < 0.0f) {
            float s = pa;
            int o = open_lo;
            pa = pb;
            pb = s;
            open_lo = open_hi;
            open_hi = o;
        }
        if (!open_lo && pa > (float)r[k]) r[k] = (int)floorf(pa) - 1 > r[k] ? (int)floorf(pa) - 1 : r[k];
        if (!open_hi && pb < (float)r[k + 2]) r[k + 2] = (int)ceilf(pb) + 2 < r[k + 2] ? (int)ceilf(pb) + 2 : r[k + 2];
        if (r[k + 2] < r[k]) r[k + 2] = r[k];
    }
}

static unsigned item_texture(const Digital *d, const FaceItem *it) {
    switch (it->kind) {
    case FI_GLYPH: return d->font_tex.tex;
    case FI_ATLAS: return hud_art(HUD_ART_ATLAS, 0, 0, 0);
    case FI_DAMAGE: return hud_art(HUD_ART_DAMAGE + it->layer, 0, 0, 0);
    default: return 0;
    }
}

/* CPU path: an item drawn into the face's picture over the pixels of clip only, the way the GPU draws it: texture
   coordinates interpolated at each pixel's sample point, bilinear and clamped, times the colour, the alpha test (> 0),
   then SRC_ALPHA / INV_SRC_ALPHA on the colour and on the alpha. The frame is written as is, its alpha too. Returns
   the pixels visited. fast: the four channels of a pixel at once on the NEON unit, the same integer operations (each
   division by 255 of a value up to 255 x 255 + 127 as a product by 0x8081 shifted by 23, the same quotient for every
   value up to 65535; an alpha of 0 leaves the pixel as it is there too, (255 p + 127) / 255 = p); 0: the reference,
   channel by channel ("facecheck", "faceold"). */
static int raster_item(uint8_t *dst, int dw, int dh, const int clip[4], const FaceItem *it, const uint8_t *src, int sw, int sh, int fast) {
    static int col_a[512], col_b[512], col_f[512];
    unsigned ca = it->color >> 24, cr = (it->color >> 16) & 255u, cg = (it->color >> 8) & 255u, cb = it->color & 255u;
    int r[4], x, y, visited;
    float du, dv;
    item_box(it, r);
    if (r[0] < clip[0]) r[0] = clip[0];
    if (r[1] < clip[1]) r[1] = clip[1];
    if (r[2] > clip[2]) r[2] = clip[2];
    if (r[3] > clip[3]) r[3] = clip[3];
    rect_clip(r, dw, dh);
    if (r[2] <= r[0] || r[3] <= r[1]) return 0;
    visited = (r[2] - r[0]) * (r[3] - r[1]);
    if (it->kind == FI_FRAME || it->kind == FI_RECT) {
        if (it->kind == FI_RECT && ca == 0) return 0;
        for (y = r[1]; y < r[3]; y++) {
            uint8_t *p = dst + ((size_t)y * (size_t)dw + (size_t)r[0]) * 4;
            for (x = r[0]; x < r[2]; x++, p += 4) {
                if (it->kind == FI_FRAME) {
                    p[0] = (uint8_t)cr;
                    p[1] = (uint8_t)cg;
                    p[2] = (uint8_t)cb;
                    p[3] = (uint8_t)ca;
                } else {
                    p[0] = (uint8_t)((cr * ca + p[0] * (255u - ca) + 127u) / 255u);
                    p[1] = (uint8_t)((cg * ca + p[1] * (255u - ca) + 127u) / 255u);
                    p[2] = (uint8_t)((cb * ca + p[2] * (255u - ca) + 127u) / 255u);
                    p[3] = (uint8_t)((ca * ca + p[3] * (255u - ca) + 127u) / 255u);
                }
            }
        }
        return visited;
    }
    if (!src || sw < 1 || sh < 1 || r[2] - r[0] > 512 || it->x1 <= it->x0 || it->y1 <= it->y0) return 0;
    du = (it->u1 - it->u0) / (it->x1 - it->x0);
    dv = (it->v1 - it->v0) / (it->y1 - it->y0);
    /* Texel columns and weights (1/256) of each pixel column. */
    for (x = r[0]; x < r[2]; x++) {
        float s = (it->u0 + ((float)x - it->x0) * du) * (float)sw - 0.5f, fl = floorf(s);
        int i = x - r[0], a = (int)fl;
        col_f[i] = (int)((s - fl) * 256.0f + 0.5f);
        col_a[i] = a < 0 ? 0 : a >= sw ? sw - 1 : a;
        col_b[i] = a + 1 < 0 ? 0 : a + 1 >= sw ? sw - 1 : a + 1;
    }
    for (y = r[1]; y < r[3]; y++) {
        float t = (it->v0 + ((float)y - it->y0) * dv) * (float)sh - 0.5f, fl = floorf(t);
        int b = (int)fl, fy = (int)((t - fl) * 256.0f + 0.5f);
        int ya = b < 0 ? 0 : b >= sh ? sh - 1 : b, yb = b + 1 < 0 ? 0 : b + 1 >= sh ? sh - 1 : b + 1;
        const uint8_t *ra = src + (size_t)ya * (size_t)sw * 4, *rb = src + (size_t)yb * (size_t)sw * 4;
        uint8_t *p = dst + ((size_t)y * (size_t)dw + (size_t)r[0]) * 4;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
        if (fast) {
            static const int32_t k_rgba_shift[4] = {-16, -8, 0, -24};
            const uint32x4_t col = vandq_u32(vshlq_u32(vdupq_n_u32(it->color), vld1q_s32(k_rgba_shift)), vdupq_n_u32(255u));
            const uint32x4_t r127 = vdupq_n_u32(127u), r255 = vdupq_n_u32(255u), r32768 = vdupq_n_u32(32768u);
            for (x = r[0]; x < r[2]; x++, p += 4) {
                int i = x - r[0], fx = col_f[i];
                const uint8_t *p00 = ra + col_a[i] * 4, *p10 = ra + col_b[i] * 4, *p01 = rb + col_a[i] * 4, *p11 = rb + col_b[i] * 4;
                uint16x8_t t16, b16;
                uint16x4_t wa, wb, o16;
                uint32x4_t top, bot, c, q, av;
                if (!(p00[3] | p10[3] | p01[3] | p11[3])) continue;
                t16 = vmovl_u8(vreinterpret_u8_u32(vld1_lane_u32((const uint32_t *)(const void *)p10, vld1_dup_u32((const uint32_t *)(const void *)p00), 1)));
                b16 = vmovl_u8(vreinterpret_u8_u32(vld1_lane_u32((const uint32_t *)(const void *)p11, vld1_dup_u32((const uint32_t *)(const void *)p01), 1)));
                wa = vdup_n_u16((uint16_t)(256 - fx));
                wb = vdup_n_u16((uint16_t)fx);
                top = vmlal_u16(vmull_u16(vget_low_u16(t16), wa), vget_high_u16(t16), wb);
                bot = vmlal_u16(vmull_u16(vget_low_u16(b16), wa), vget_high_u16(b16), wb);
                c = vshrq_n_u32(vaddq_u32(vmlaq_n_u32(vmulq_n_u32(top, (uint32_t)(256 - fy)), bot, (uint32_t)fy), r32768), 16);
                /* (c x colour + 127) / 255: the colour's three channels, then in lane 3 the alpha a. */
                q = vshrq_n_u32(vmulq_n_u32(vmlaq_u32(r127, c, col), 0x8081u), 23);
                av = vdupq_lane_u32(vget_high_u32(q), 1);
                /* (q a + d (255 - a) + 127) / 255 on the four channels (lane 3: a a + d (255 - a)). */
                q = vmlaq_u32(vmlaq_u32(r127, q, av), vmovl_u16(vget_low_u16(vmovl_u8(vreinterpret_u8_u32(vld1_dup_u32((const uint32_t *)(const void *)p))))),
                              vsubq_u32(r255, av));
                o16 = vmovn_u32(vshrq_n_u32(vmulq_n_u32(q, 0x8081u), 23));
                vst1_lane_u32((uint32_t *)(void *)p, vreinterpret_u32_u8(vmovn_u16(vcombine_u16(o16, o16))), 0);
            }
            continue;
        }
#else
        (void)fast;
#endif
        for (x = r[0]; x < r[2]; x++, p += 4) {
            int i = x - r[0], fx = col_f[i], k;
            const uint8_t *p00 = ra + col_a[i] * 4, *p10 = ra + col_b[i] * 4, *p01 = rb + col_a[i] * 4, *p11 = rb + col_b[i] * 4;
            unsigned c[4], a, s3;
            if (!(p00[3] | p10[3] | p01[3] | p11[3])) continue;
            for (k = 0; k < 4; k++) {
                unsigned top = p00[k] * (unsigned)(256 - fx) + p10[k] * (unsigned)fx;
                unsigned bot = p01[k] * (unsigned)(256 - fx) + p11[k] * (unsigned)fx;
                c[k] = (top * (unsigned)(256 - fy) + bot * (unsigned)fy + 32768u) >> 16;
            }
            a = (c[3] * ca + 127u) / 255u;
            if (!a) continue;
            s3 = 255u - a;
            p[0] = (uint8_t)((((c[0] * cr + 127u) / 255u) * a + p[0] * s3 + 127u) / 255u);
            p[1] = (uint8_t)((((c[1] * cg + 127u) / 255u) * a + p[1] * s3 + 127u) / 255u);
            p[2] = (uint8_t)((((c[2] * cb + 127u) / 255u) * a + p[2] * s3 + 127u) / 255u);
            p[3] = (uint8_t)((a * a + p[3] * s3 + 127u) / 255u);
        }
    }
    return visited;
}

/* "facecheck": a display's face composed again from its picture, every item over the whole face, and compared. */
static void digital_check(const Digital *d) {
    const int all[4] = {0, 0, d->bg_w, d->bg_h};
    uint8_t *ref;
    int k;
    if (!d->face.px) return;
    ref = check_buffer(d->bg_w, d->bg_h);
    memcpy(ref, d->bg_px, (size_t)d->bg_w * (size_t)d->bg_h * 4);
    for (k = 0; k < d->n_items; k++) {
        const FaceItem *it = &d->items[k];
        int sw = 0, sh = 0;
        const uint8_t *src = item_pixels(d, it, &sw, &sh);
        raster_item(ref, d->bg_w, d->bg_h, all, it, src, sw, sh, 0);
    }
    check_face(G_COUNT + (int)(d - g_digital), k_digital[d - g_digital], d->face.px, ref, d->bg_w, d->bg_h);
}

/* GPU path: the face reset to its picture, then the list. Direct3D 9 samples a pixel at its integer coordinates and GL
   at its centre: the quads move by half a pixel to land on the same texels (spec_aiguilles 7.2). */
static void digital_gpu(Digital *d) {
    int k;
    float mv[16];
    face_open(&d->face);
    gfx_mat_identity(mv);
    gfx_mat_translate(mv, 0.5f, 0.5f, 0.0f);
    gfx_basic_modelview(mv);
    for (k = 0; k < d->n_items; k++) {
        const FaceItem *it = &d->items[k];
        unsigned a = it->color >> 24, r = (it->color >> 16) & 255u, g = (it->color >> 8) & 255u, b = it->color & 255u;
        if (it->kind == FI_RECT) {
            glview_rect(it->x0, it->y0, it->x1 - it->x0, it->y1 - it->y0, RGBA8(r, g, b, a));
        } else if (it->kind == FI_FRAME) {
            glview_flush();
            gfx_blend(0);
            gfx_basic_alpha_test(0, 0.0f);
            glview_rect(it->x0, it->y0, it->x1 - it->x0, it->y1 - it->y0, RGBA8(r, g, b, a));
            glview_flush();
            gfx_blend(1);
            gfx_basic_alpha_test(GFX_GREATER, 0.0f);
        } else {
            unsigned tex = item_texture(d, it);
            if (tex) glview_draw_sub(tex, it->x0, it->y0, it->x1 - it->x0, it->y1 - it->y0, it->u0, it->v0, it->u1, it->v1, RGBA8(r, g, b, a));
        }
    }
    face_close();
    gfx_mat_identity(mv);
    gfx_basic_modelview(mv);
}

/* The pixels where this frame's list and the face's differ (the inks of the items that changed, old and new, inside
   the face): apart where they lie apart. */
static int list_changes(const Digital *d, RectList *l) {
    int i, n = d->n_items > d->n_drawn ? d->n_items : d->n_drawn, any = 0, b[4];
    l->n = 0;
    for (i = 0; i < n; i++) {
        if (i < d->n_items && i < d->n_drawn && !memcmp(&d->items[i], &d->drawn[i], sizeof(FaceItem))) continue;
        any = 1;
        if (i < d->n_drawn) {
            memcpy(b, d->ink_drawn[i], sizeof(b));
            rect_clip(b, d->bg_w, d->bg_h);
            rects_add(l, b);
        }
        if (i < d->n_items) {
            memcpy(b, d->ink[i], sizeof(b));
            rect_clip(b, d->bg_w, d->bg_h);
            rects_add(l, b);
        }
    }
    return any;
}

/* A display whose list changed: the GPU draws it all again; the CPU only the pixels that changed, rectangle by
   rectangle (the background put back there, then every item over them, each only over its ink). "faceold": the inks
   are the items' boxes (as before). 1 when the face was redrawn. */
static int digital_render(Digital *d) {
    RectList ch;
    int i, k, old = (face_test() & FACE_TEST_OLD) != 0, whole = !d->posted || d->serial != hud_art_serial();
    uint64_t ti = glview_now();
    if (whole) memset(g_ink, 0, sizeof(g_ink)); /* new pictures */
    for (k = 0; k < d->n_items; k++) {
        if (old) item_box(&d->items[k], d->ink[k]);
        /* Port: an item the face already shows, with the same pictures, reads the same texels: its ink is the one
           found then (measured on the console, 13 November 2026: the inks of every item of the three readouts found
           again at every frame cost up to 8 ms a frame, the composition itself 0.7). */
        else if (!whole && !(face_test() & FACE_TEST_INKS) && k < d->n_drawn && !memcmp(&d->items[k], &d->drawn[k], sizeof(FaceItem)))
            memcpy(d->ink[k], d->ink_drawn[k], sizeof(d->ink[k]));
        else item_ink(d, &d->items[k], d->ink[k]);
    }
    if (whole) {
        const int all[4] = {0, 0, d->bg_w, d->bg_h};
        ch.n = 0;
        rects_add(&ch, all);
    } else if (!list_changes(d, &ch)) {
        glview_time(GLT_FACE_INK, glview_now() - ti);
        return 0;
    }
    glview_time(GLT_FACE_INK, glview_now() - ti);
    if (d->face.gpu) {
        digital_gpu(d);
    } else {
        uint64_t tc = glview_now();
        int drawn = 0, copied = 0, neon = old ? 0 : pick_neon(PICK_ITEMS);
        for (i = 0; i < ch.n; i++) {
            const int *r = ch.r[i];
            face_restore(&d->face, d->bg_px, r);
            copied += (r[2] - r[0]) * (r[3] - r[1]);
            for (k = 0; k < d->n_items; k++) {
                const FaceItem *it = &d->items[k];
                const int *ink = d->ink[k];
                int sw = 0, sh = 0, c[4];
                const uint8_t *src;
                c[0] = r[0] > ink[0] ? r[0] : ink[0];
                c[1] = r[1] > ink[1] ? r[1] : ink[1];
                c[2] = r[2] < ink[2] ? r[2] : ink[2];
                c[3] = r[3] < ink[3] ? r[3] : ink[3];
                if (c[2] <= c[0] || c[3] <= c[1]) continue;
                src = item_pixels(d, it, &sw, &sh);
                drawn += raster_item(d->face.px, d->bg_w, d->bg_h, c, it, src, sw, sh, !old && neon);
            }
            face_changed(&d->face, r);
        }
        glview_count(GLC_FACE_DRAWN, drawn);
        glview_count(GLC_FACE_COPIED, copied);
        tc = glview_now() - tc;
        glview_time(GLT_FACE_COMPOSE, tc);
        if (!old && !whole) pick_done(PICK_ITEMS, tc, drawn);
        face_cost(G_COUNT + (int)(d - g_digital), k_digital[d - g_digital], tc, drawn);
        if (face_test() & FACE_TEST_CHECK) digital_check(d);
        face_flush(&d->face);
    }
    memcpy(d->drawn, d->items, sizeof(FaceItem) * (size_t)d->n_items);
    memcpy(d->ink_drawn, d->ink, sizeof(*d->ink) * (size_t)d->n_items);
    d->n_drawn = d->n_items;
    d->serial = hud_art_serial();
    d->posted = 1;
    return 1;
}

int cockpit_lcd_dump(const char *path) {
    const Digital *d = &g_digital[D_LCD];
    if (!d->bound || !d->face.px || d->bg_w < 1 || d->bg_h < 1) return 0;
    return tga_write(path, d->face.px, d->bg_w, d->bg_h);
}

int cockpit_lcd_trace(char *out, size_t cap) {
    if (!g_lcd_trace_on) {
        g_lcd_trace_on = 1;
        g_lcd_trace[0] = 0;
    }
    if (!g_lcd_trace[0]) return 0;
    str_copy(out, cap, g_lcd_trace);
    return 1;
}

int cockpit_report(char *out, size_t cap) {
    size_t n;
    int i, any = 0;
    snprintf(out, cap, "cockpit displays:");
    for (i = 0; i < D_COUNT; i++) {
        const Digital *d = &g_digital[i];
        if (!d->bound) continue;
        any = 1;
        n = strlen(out);
        snprintf(out + n, cap - n, " %s %s %dx%d font %s cell %dx%d scale %.2f,%.2f colour %08X %s;", k_digital[i], d->background,
                 d->bg_w, d->bg_h, d->font_name, d->font.cell_w, d->font.cell_h, d->scale[0], d->scale[1], digital_argb(d),
                 d->face.gpu ? "GPU" : d->face.mipped ? "CPU with mips" : "CPU one level");
    }
    if (!any) {
        n = strlen(out);
        snprintf(out + n, cap - n, " none");
    }
    /* The gauges bound, with the path of their faces. */
    for (i = 0; i < G_COUNT; i++) {
        const Gauge *g = &g_gauge[i];
        if (!g->bound) continue;
        n = strlen(out);
        snprintf(out + n, cap - n, " gauge %s %s (name %d) %dx%d %s range %g..%g at %g..%g deg%s;", k_prefix[i], g->tex_name, g->rank,
                 g->bg_w, g->bg_h, g->face.gpu ? "GPU" : g->face.mipped ? "CPU with mips" : "CPU one level", g->range[0], g->range[1],
                 g->range[2], g->range[3], g->clockwise ? "" : " anticlockwise");
    }
    if (g_refused[0]) {
        n = strlen(out);
        snprintf(out + n, cap - n, " not render targets:%s", g_refused);
    }
    return 1;
}

/* Every frame the game resets each face to its file picture and draws the peak needle, then the needle (gauges), or
   the glyphs (readouts). A face whose needle quads land on the same pixels as last time, or whose text has not
   changed, would come out the same: it is left as it is (no change in the picture). On the CPU only the rectangle the
   old and new needles or texts cover is composed again. Outside any scene, before the 3D views. */
void cockpit_render(int inside) {
    static const float needle_uv[8] = {0, 0, 1, 0, 1, 1, 0, 1};
    static unsigned targets_epoch;
    uint64_t t0 = glview_now();
    int i, opened = 0;
    g_inside = inside;
    if (gfx_targets_epoch() != targets_epoch) {
        /* The targets' pictures lost (the PC's device made again: cleared): every face the GPU draws is drawn whole
           again, as the game draws them every frame; else a readout whose value stays (the place, the gear) stays
           black (25 November 2026). */
        targets_epoch = gfx_targets_epoch();
        for (i = 0; i < G_COUNT; i++) {
            if (g_gauge[i].face.gpu) g_gauge[i].posted = 0;
        }
        for (i = 0; i < D_COUNT; i++) {
            if (g_digital[i].face.gpu) g_digital[i].posted = 0;
        }
    }
    for (i = 0; i < G_COUNT; i++) {
        Gauge *g = &g_gauge[i];
        float qn[8] = {0}, qp[8] = {0};
        if (!g->bound || !g->face.tex) continue;
        face_flush(&g->face);
        /* A scale whose top is not above 0: the game neither resets nor draws the face (sub_566520). */
        if (!(gauge_max(g) > 0)) continue;
        if (g->posted && !face_wanted(H_GAUGE(i, 0))) continue;
        /* The peak's quad has the needle's size, and neither is drawn without the needle's picture (sub_565120). */
        if (g->pk_px && g->nd_px && g->peak >= 0) needle_quad(g, g->nd_w, g->nd_h, g->range[0] + g->peak, qp);
        if (g->nd_px) needle_quad(g, g->nd_w, g->nd_h, g->value, qn);
        if (g->posted && !memcmp(qn, g->quad_n, sizeof(qn)) && !memcmp(qp, g->quad_p, sizeof(qp))) continue;
        if (g->face.gpu) {
            face_open(&g->face);
            opened = 1;
            if (g->pk.tex) glview_draw_quad(g->pk.tex, qp, needle_uv, RGBA8(255, 255, 255, 255));
            if (g->nd.tex) glview_draw_quad(g->nd.tex, qn, needle_uv, RGBA8(255, 255, 255, 255));
            face_close();
        } else if (face_test() & FACE_TEST_OLD) {
            /* The former composition: the box of the old and new quads, every pixel of each quad's box visited. */
            uint64_t tc = glview_now();
            int r[4] = {0, 0, 0, 0}, b[4], drawn = 0;
            if (!g->posted) {
                r[2] = g->bg_w;
                r[3] = g->bg_h;
            } else {
                quad_box(g->quad_n, b);
                rect_add(r, b);
                quad_box(g->quad_p, b);
                rect_add(r, b);
            }
            quad_box(qn, b);
            rect_add(r, b);
            quad_box(qp, b);
            rect_add(r, b);
            rect_clip(r, g->bg_w, g->bg_h);
            if (r[2] > r[0] && r[3] > r[1]) {
                face_restore(&g->face, g->bg_px, r);
                glview_count(GLC_FACE_COPIED, (r[2] - r[0]) * (r[3] - r[1]));
                if (g->pk_px) {
                    raster_quad_ref(g->face.px, g->bg_w, g->bg_h, r, qp, g->pk_px, g->pk_w, g->pk_h);
                    drawn += box_area(qp, r, g->bg_w, g->bg_h);
                }
                if (g->nd_px) {
                    raster_quad_ref(g->face.px, g->bg_w, g->bg_h, r, qn, g->nd_px, g->nd_w, g->nd_h);
                    drawn += box_area(qn, r, g->bg_w, g->bg_h);
                }
                glview_count(GLC_FACE_DRAWN, drawn);
                face_changed(&g->face, r);
            }
            tc = glview_now() - tc;
            glview_time(GLT_FACE_COMPOSE, tc);
            face_cost(i, k_prefix[i], tc, drawn);
            face_flush(&g->face);
        } else {
            uint64_t tc;
            int drawn, was_posted = g->posted;
            pick_neon(PICK_NEEDLES);
            tc = glview_now();
            drawn = gauge_compose(g, qn, qp);
            tc = glview_now() - tc;
            glview_time(GLT_FACE_COMPOSE, tc);
            pick_done(PICK_NEEDLES, tc, was_posted ? drawn : 0);
            face_cost(i, k_prefix[i], tc, drawn);
            face_flush(&g->face);
        }
        if (!g->face.gpu && (face_test() & FACE_TEST_CHECK)) gauge_check(g, i, qn, qp);
        memcpy(g->quad_n, qn, sizeof(qn));
        memcpy(g->quad_p, qp, sizeof(qp));
        g->posted = 1;
        glview_count(GLC_FACES, 1);
        prof_count(PROFC_UPLOADS, 1);
    }
    for (i = 0; i < D_COUNT; i++) {
        Digital *d = &g_digital[i];
        if (!d->bound || !d->face.tex) continue;
        face_flush(&d->face);
        if (d->posted && !face_wanted(H_DIGITAL + i)) continue;
        if (!digital_render(d)) continue;
        if (d->face.gpu) opened = 1;
        glview_count(GLC_FACES, 1);
        prof_count(PROFC_UPLOADS, 1);
    }
    if (opened) glview_target_bind(0, 0);
    glview_time(GLT_FACES, glview_now() - t0);
}

/* The rear view's target, made (or remade at a new size) and logged. It belongs to the essentials of the GPU memory
   budget. A cockpit whose MIRROR map has another size gets a new target; when that one finds no room the one in place
   stays (before: it was freed first, and the refused one asked for again at every frame, each try costing the probes
   of the GPU heaps: 16 to 37 ms a frame on the console). A refusal is asked again only for another size, or after 600
   frames. */
static int mirror_target(void) {
    static int refused_w, refused_h;
    static unsigned refused_frame;
    char line[200];
    GlTarget neu;
    int was, want_w = g_mirror_w < 2048 ? 2048 : g_mirror_w, want_h = g_mirror_h < 128 ? 128 : g_mirror_h;
    {
        /* Port choice (the game renders at the texture's size whatever it is): a target wider than the limit is halved
           both ways until it fits, its shape kept (the view's horizontal field comes from that shape). The limit is
           the screen's width rounded up to a power of two, 1024: the mirrors of a cockpit together span less than the
           960 pixels of the screen, so a wider band only adds texels the screen cannot show, and pixels the GPU must
           fill (a 2048 x 128 band is half a screen more to fill in every frame; MIRROR.BMP of the game is 1024 x 64).
           ~Rearview Target Limit="0" (rfvita_options.ini) keeps the game's size. */
        int limit = (int)port_value(PORT_REARVIEW_TARGET_LIMIT);
        while (limit >= 64 && want_w > limit && want_h > 16) {
            want_w /= 2;
            want_h /= 2;
        }
    }
    if (g_mirror.fbo && g_mirror.w == want_w && g_mirror.h == want_h) return 1;
    if (refused_w == want_w && refused_h == want_h && glview_frame_number() - refused_frame < 600u) return g_mirror.fbo != 0;
    was = glview_mem_category(GLM_ESSENTIAL);
    /* a view of the world, shown in the world (GFX_TARGET_WORLD: the PC's ~Tone Mapping draws it in floating point) */
    if (!glview_target_create(&neu, want_w, want_h, GFX_TARGET_DEPTH | GFX_TARGET_WORLD)) {
        glview_mem_category(was);
        refused_w = want_w;
        refused_h = want_h;
        refused_frame = glview_frame_number();
        if (g_mirror.fbo) {
            snprintf(line, sizeof(line), "rear view target %dx%d: no room, the %dx%d one stays", want_w, want_h, g_mirror.w, g_mirror.h);
            glview_log(line);
        }
        return g_mirror.fbo != 0;
    }
    glview_mem_category(was);
    refused_w = refused_h = 0;
    if (g_mirror.fbo) glview_target_free(&g_mirror);
    g_mirror = neu;
    /* g7: a new map shows the game's fill until the rear view is drawn in it (spec_retros_cockpit 1.1). */
    g_mirror_fill = 1;
    /* Sampled wrapped like every material's map (Direct3D's default): the mirrors' UVs run outside 0..1 (rTrainer: u
       from -0.47 to 0.50, v from -1 to 0). Clamped, the console showed one stretched row and one texel. */
    gfx_tex_repeat(g_mirror.tex, 1);
    if (g_mirror.w != g_mirror_w)
        snprintf(line, sizeof(line), "rear view target %dx%d, wrapped (the texture MIRROR is %dx%d: ~Rearview Target Limit)",
                 g_mirror.w, g_mirror.h, g_mirror_w, g_mirror_h);
    else snprintf(line, sizeof(line), "rear view target %dx%d, wrapped", g_mirror.w, g_mirror.h);
    glview_log(line);
    return 1;
}

void cockpit_reserve_mirror(void) {
    /* Before a track and its cars are loaded: the rear view's target at its usual size (1024 x 64, MIRROR.BMP), so a
       heavy track or car never leaves it without room; and again once the player's car is in (race.c), for a texture
       MIRROR of another size, before the opponents load. The game's MIRROR.BMP is a target whatever Rearview says: it
       shows the game's fill while the rear view is off (spec_retros_cockpit 1.1). */
    mirror_target();
}

/* g7: the game's fill of the rear view's map (the address 0x00686B75 taken as a colour, alpha 0), once, when the map
   is made and when the rear view is switched off (spec_retros_cockpit 1.1). */
void cockpit_mirror_off(void) {
    g_mirror_fill = 1;
}

void cockpit_mirror_fill(void) {
    static const float grey[4] = {RV_CLEAR_R, RV_CLEAR_G, RV_CLEAR_B, 0.0f};
    if (!g_mirror_fill || !g_mirror.fbo) return;
    g_mirror_fill = 0;
    glview_target_bind(&g_mirror, 0);
    glview_ortho();
    gfx_clear(GFX_CLEAR_COLOR, grey);
    glview_target_bind(0, 0);
}

/* The rear view exists (sub_43A380, spec_retros_cockpit 1.8): the scene's texture MIRROR registered as MIRROR.BMP, made a
   render target, and the SCN's REARVIEW view; whatever the cockpit of the car watched. */
static int mirror_exists(void) {
    return g_mtex.made && g_mtex.bmp && g_mtex.target && g_mtex.view;
}

void cockpit_mirror_scene(void) {
    memset(&g_mtex, 0, sizeof(g_mtex));
    g_mirror_w = 1024;
    g_mirror_h = 64;
}

void cockpit_mirror_view(void) {
    g_mtex.view = 1;
}

/* The registry's key of a stage's texture is its name cut at its last dot, without case (sub_5D1B20): 1 for MIRROR. */
static int mirror_base(const char *name) {
    const char *dot = strrchr(name, '.');
    size_t n = dot ? (size_t)(dot - name) : strlen(name);
    return n == 6 && strncasecmp(name, "MIRROR", 6) == 0;
}

int cockpit_mirror_stage(const GmtStage *g) {
    /* Stages without a file (9 the power table, 14 the cube normaliser, 15 none) make no texture; an animated one is
       registered with 00 added, a stage flagged 0x100 under a name of its own (spec_materiaux_textures 1.2, 2.1). */
    if (!g || g->type == 9 || g->type == 14 || g->type == 15 || g->type == 99) return 0;
    if (g->frames > 1 || (g->flags & 0x100u)) return 0;
    return mirror_base(g->texture);
}

/* A DDS file in a DXTn format: a render target refuses it (spec_aiguilles 1.1, "CANNOT be a DXTn format"). */
static int dds_dxt(const uint8_t *data, size_t size) {
    return size >= 88 && memcmp(data, "DDS ", 4) == 0 && memcmp(data + 84, "DXT", 3) == 0;
}

void cockpit_mirror_note(const GmtMaterial *m, const CockpitIo *io) {
    int s, end;
    if (g_mtex.made || !m || m->level < 0 || m->level > 2) return;
    end = m->levels[m->level].first + m->levels[m->level].count;
    if (end > m->stage_count) end = m->stage_count;
    for (s = m->levels[m->level].first; s >= 0 && s < end; s++) {
        const GmtStage *g = &m->stages[s];
        const char *dot;
        char base[64], ext[16], file[80];
        uint8_t *data = 0;
        size_t size = 0;
        int target, dds = 0, k;
        Image img;
        if (!cockpit_mirror_stage(g)) continue;
        /* The texture is made here: <base>.DDS first, then the stage's own name with its extension in capitals (.BMP
           without one); registered under the name of the file loaded, in capitals (sub_5D1B20, sub_5D0D80). */
        target = (g->flags & GMT_STAGE_TARGET) && g->type != 4 && g->type != 10 && g->type != 11;
        dot = strrchr(g->texture, '.');
        str_copy(base, sizeof(base), g->texture);
        if (dot) base[dot - g->texture] = 0;
        str_copy(ext, sizeof(ext), dot ? dot : ".BMP");
        for (k = 0; ext[k]; k++) ext[k] = (char)toupper((unsigned char)ext[k]);
        if (!io || !io->read) return;
        snprintf(file, sizeof(file), "%s.DDS", base);
        if (io->read(file, &data, &size, io->ctx)) {
            dds = 1;
        } else {
            snprintf(file, sizeof(file), "%s%s", base, ext);
            if (!io->read(file, &data, &size, io->ctx)) {
                /* No file: the game's load fails and nothing is registered; a later stage tries again. */
                continue;
            }
        }
        if (target && dds && dds_dxt(data, size)) {
            free(data);
            continue;
        }
        g_mtex.made = 1;
        g_mtex.bmp = !dds && strcmp(ext, ".BMP") == 0;
        g_mtex.target = target;
        memset(&img, 0, sizeof(img));
        if (image_decode(file, data, size, &img)) {
            /* The rear view renders at the texture's own size (spec_perf 1.2, 1.5; a target is never reduced). */
            if (img.width >= 8 && img.height >= 8 && img.width <= 2048 && img.height <= 2048) {
                g_mirror_w = img.width;
                g_mirror_h = img.height;
            }
            image_free(&img);
        }
        free(data);
        {
            char line[200];
            snprintf(line, sizeof(line), "rear view: texture MIRROR made from %s of material %s (%s, %s render target, %dx%d)%s", file, m->name,
                     g_mtex.bmp ? "MIRROR.BMP" : "not MIRROR.BMP: no rear view", g_mtex.target ? "a" : "not a", g_mirror_w, g_mirror_h,
                     g_mtex.bmp && !g_mtex.target ? ": no rear view, the game's grey" : "");
            glview_log(line);
        }
        return;
    }
}

int cockpit_bind_mirror(void) {
    /* The scene's one texture, whatever car or set: set 0's handle. */
    return H_MIRROR;
}

void cockpit_mirror_drawing(int on) {
    g_mirror_drawing = on != 0;
}

unsigned cockpit_mirror_shown(unsigned tex) {
    if (!g_mtex.made || !g_mtex.bmp || !g_mirror.fbo) return tex;
    if (g_mirror_drawing && port_on(PORT_MIRROR_IN_MIRROR)) {
        /* PORT_MIRROR_IN_MIRROR: the map cannot be read while it is drawn into (the game's Direct3D reads it all the
           same, an undefined picture); the game's grey instead. */
        if (!g_mirror_grey.tex) {
            const uint8_t px[4] = {0x68, 0x6B, 0x75, 0xFF};
            g_mirror_grey = glview_upload_rgba(px, 1, 1, 1);
        }
        return g_mirror_grey.tex ? g_mirror_grey.tex : tex;
    }
    return g_mirror.tex;
}

/* g7: the rear view's map for the virtual mirrors (0 without the rear view, spec_retros_cockpit 1.8, 2.1). */
unsigned cockpit_mirror_tex(void) {
    return mirror_exists() && g_mirror.fbo ? g_mirror.tex : 0;
}

int cockpit_mirror(GlTarget **target, float pos[3]) {
    if (!mirror_exists()) return 0;
    if (!mirror_target()) return 0;
    if (g_mirror_given) {
        memcpy(pos, g_mirror_pos, sizeof(g_mirror_pos));
    } else {
        pos[0] = g_eye[0];
        pos[1] = g_eye[1] - 0.09f;
        pos[2] = g_eye[2] - 0.95f;
    }
    *target = &g_mirror;
    return 1;
}

int cockpit_has_mirror(void) {
    return mirror_exists();
}

void cockpit_mirror_clear(void) {
    /* The game's clear of the map is its grey fill (spec_retros_cockpit 1.1: the colour word 0x00686B75), done by
       cockpit_mirror_fill. */
    cockpit_mirror_off();
}

void cockpit_eyepoint(float out[3]) {
    memcpy(out, g_eye, sizeof(g_eye));
}
