/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "shadows.h"

#include "common.h"
#include "display.h"
#include "glview.h"
#include "port.h"
#include "prof.h"
#include "settings.h"
#include "shaders.h"
#include "spin.h"
#include "track.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- the scene's rules (read at its load, spec_ombres 2.1, 2.3) ---- */

static int g_level;        /* the PLR's Shadows, 0..4, read again at every frame (the scene's bits, spec_ombres 2.1, 7) */
static int g_load_level;   /* its value when the scene was loaded: the shadows and receivers made then (1.2, 1.3) */
static int g_blur;         /* Shadow Blur */
static int g_cache;        /* Shadow Cache: the moving maps come from the cache */
static int g_blur_max;     /* a map this wide at most takes the blurred program */
static float g_max_range = 350.0f;

/* The Shadow Cache's levels by Texture Detail: map side, maps, farthest distance (m). */
typedef struct Level {
    int side, count;
    float far_d;
} Level;
static Level g_lv[4];
static const Level k_levels[4][4] = {
    {{256, 2, 10.0f}, {128, 4, 30.0f}, {64, 32, 50.0f}, {32, 128, 5000.0f}},
    {{256, 4, 10.0f}, {128, 8, 30.0f}, {64, 32, 50.0f}, {32, 128, 5000.0f}},
    {{512, 1, 10.0f}, {256, 2, 30.0f}, {128, 32, 50.0f}, {64, 128, 5000.0f}},
    {{512, 2, 10.0f}, {256, 4, 30.0f}, {128, 32, 50.0f}, {64, 128, 5000.0f}},
};
static const int k_blur_max[4] = {128, 128, 256, 512};

/* ---- the maps: cells of render targets ----
   The game gives each shadow a texture of its own (and the cache's maps); the port lays the maps of one size side by
   side in pages (one render target for many maps: a pass instead of one per map), each read clamped to its own cell,
   half a texel inside: the picture a texture of its own would give.
   ~Shadow Maps Each Frame (port.h, the console): no map is kept from one frame to the next; the maps of the shadows a
   frame projects are laid out again at every frame in one row of one page, each centred on the page's height (another
   page only past 2 048 texels of width), bound once (g_pool). */
#define PAGE_SIDE 1024
#define POOL_WIDTH_MAX 2048
#define PAGES_MAX 96
#define POOL_PAGES 16
typedef struct Page {
    GlTarget t;
    int cell;      /* side of its cells, pixels */
    int cols, rows;
    int used;      /* cells handed */
    int pool;      /* a page of the frame's pool (~Shadow Maps Each Frame): its cells laid out at every frame */
} Page;
typedef struct Cell {
    short page;    /* -1: none */
    short x, y;    /* its corner in the page, texels */
    short side;
} Cell;
static Page g_page[PAGES_MAX];
static int g_page_n;
static unsigned g_page_bytes;
static int g_pool_page[POOL_PAGES]; /* the pool's pages (g_page's), 0: not made */

/* ---- the shadows ---- */

/* The sun's camera of a map (spec_ombres 3.2): right, up, forward, the apex 5 000 m before the centre, the tangent of
   the half opening, the planes' distances from the apex. */
typedef struct Cam {
    float r[3], u[3], f[3], a[3], c[3];
    float tanh, near_d, far_d, radius;
} Cam;

enum { K_FIXED, K_MOVING };
typedef struct Caster {
    int kind;
    int tc;            /* its number in track.c */
    ShadowSpec spec;
    float c[3], r;     /* the mesh's sphere, world */
    Cell cell;         /* its own map (the fixed ones; the moving ones without the cache) */
    int pending;       /* a fixed map to make (never made, or the sun moved) */
    int drawn;         /* its map holds its picture, taken with cam */
    int shown;         /* moving: seen at the frame's update */
    int off;           /* fixed: its instance is not in the scene now (VisGroups of the session, day or night) */
    Cell use;          /* moving: the cell of this frame */
    int use_side;      /* moving: the game's size of that map (a cache level's, else its own) */
    int use_map;       /* moving: a map this frame (not the blot alone at night) */
    Cam cam;
} Caster;
#define CASTERS_MAX 2048
static Caster *g_cast;
static int g_cast_n, g_cast_cap;

/* The cars of the frame. */
typedef struct CarShadow {
    int index, id;
    ShadowSpec spec;
    float c[3], r;
    float rot[9];
    int shown;
    Cell use;
    int use_side;
    int use_map;
    Cam cam;
} CarShadow;
static CarShadow g_car[GAME_SLOTS + 1];
static int g_car_n;
#define CAR_CELLS (GAME_SLOTS + 4)
static Cell g_car_cell[CAR_CELLS]; /* without the cache: a car's own map, by its id + 2 */

/* The cache's cells, made at their first use, and those taken this frame. */
static Cell *g_lv_cell[4];
static int g_lv_used[4];

/* A shadow the view's pass projects: its camera and line, its map's cell, the game's size of its map (the blur's
   choice), the receivers it takes, the car's axes for its blot (0: the world's), its distance to the eye squared; the
   caster or the car it comes from. */
typedef struct Pick {
    const Cam *cam;
    const ShadowSpec *spec;
    Cell cell;
    int side, map;
    int owner, mobile;
    const float *rot;
    float d2;
    const Caster *k;
    const CarShadow *car;
} Pick;

/* ~Shadow Maps Each Frame: the frame's shadows, chosen and their maps drawn by shadows_update, projected by the pass
   of the same frame. */
static int g_pool;
static Pick *g_fpick;
static int g_fpick_n, g_fpick_cap;
static unsigned g_fpick_frame = ~0u;

/* ---- the sun of the frame (spec_ombres 6.4, 7) ---- */
static struct {
    int on;          /* shadows this frame */
    int night;       /* the blots alone for the shadows that have one */
    int dyn;         /* the port's sun cascades cast the scene's shadows (~Dynamic Shadows): the blots alone, no map */
    float dir[3];    /* the shadows' direction (towards the scene) */
    float strength;  /* 1 - w */
} g_sun;

static float g_light_view[16];
static unsigned g_update_frame = ~0u;

/* "prof shadows:" */
static struct {
    unsigned fixed_maps, moving_maps, drawn_maps, projected, track_draws, track_tris, car_draws, car_tris;
    uint64_t update_us, pass_us;
} g_st;

/* ---- small maths ---- */

static float dot3(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void cross3(const float a[3], const float b[3], float out[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

static int norm3(float v[3]) {
    float l = sqrtf(dot3(v, v));
    if (!(l > 1e-8f)) return 0;
    v[0] /= l;
    v[1] /= l;
    v[2] /= l;
    return 1;
}

/* GL column-major out = a x b. */
static void mat_mul(float out[16], const float a[16], const float b[16]) {
    float t[16];
    int r, c;
    for (c = 0; c < 4; c++) {
        for (r = 0; r < 4; r++) {
            t[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
        }
    }
    memcpy(out, t, sizeof(t));
}

/* The view's inverse (its 3x3 is orthonormal: the transpose). */
static void view_inverse(const float v[16], float out[16]) {
    int i, j;
    memset(out, 0, 16 * sizeof(float));
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) out[j * 4 + i] = v[i * 4 + j];
    }
    for (i = 0; i < 3; i++) out[12 + i] = -(out[i] * v[12] + out[4 + i] * v[13] + out[8 + i] * v[14]);
    out[15] = 1.0f;
}

/* ---- the scene ---- */

static int cell_cap(int side) {
    /* The console's cap on a map's side (the port's choice PORT_SHADOW_MAP_MAX_SIZE); 2 048 at most for a target. */
    int cap = (int)port_value(PORT_SHADOW_MAP_MAX_SIZE);
    if (side < 1) side = 64;
    if (cap > 0 && side > cap) side = cap;
    while (side > 2048) side >>= 1;
    return side;
}

static int spec_side(const ShadowSpec *s) {
    int side = s->w > s->h ? s->w : s->h;
    return side > 0 ? side : 64;
}

static void pages_free(void) {
    int i;
    for (i = 0; i < g_page_n; i++) glview_target_free(&g_page[i].t);
    g_page_n = 0;
    g_page_bytes = 0;
    memset(g_pool_page, 0, sizeof(g_pool_page));
}

void shadows_scene_end(void) {
    int i;
    pages_free();
    free(g_cast);
    g_cast = 0;
    g_cast_n = g_cast_cap = 0;
    for (i = 0; i < 4; i++) {
        free(g_lv_cell[i]);
        g_lv_cell[i] = 0;
    }
    g_car_n = 0;
    g_update_frame = ~0u;
    free(g_fpick);
    g_fpick = 0;
    g_fpick_n = g_fpick_cap = 0;
    g_fpick_frame = ~0u;
    g_level = g_load_level = 0;
    memset(&g_sun, 0, sizeof(g_sun));
}

static int plr_level(void) {
#ifdef __ANDROID__
    return 0; /* the Android renderer has no shadow maps; the casters' draws showed on screen as black shapes */
#else
    int v = (int)settings_value("Shadows", 1.0f);
    return v < 0 ? 0 : v > 4 ? 4 : v;
#endif
}

void shadows_scene_begin(void) {
    int td = (int)settings_value("Texture Detail", 3.0f), i;
    shadows_scene_end();
    g_level = g_load_level = plr_level();
    g_blur = settings_value("Shadow Blur", 0.0f) > 0.0f;
    g_cache = settings_value("Shadow Cache", 1.0f) > 0.0f;
    if (td < 0) td = 0;
    if (td > 3) td = 3;
    memcpy(g_lv, k_levels[td], sizeof(g_lv));
    /* The blur's threshold: 1 024 for a scene without the cache, else by Texture Detail. */
    g_blur_max = g_cache ? k_blur_max[td] : 1024;
    g_max_range = 350.0f;
    g_pool = port_on(PORT_SHADOW_MAPS_EACH_FRAME);
    for (i = 0; i < CAR_CELLS; i++) g_car_cell[i].page = -1;
    if (g_level > 0) {
        /* The programs, at the load: a blot comes with the moving shadows (the cars). */
        shader_shadow_ready(0, g_blur);
        if (g_level >= 2) shader_shadow_ready(1, g_blur);
    }
}

/* The game writes the scene's bits from the PLR's Shadows at every frame (spec_ombres 2.1, 7): a change made during
   the session turns the categories made at the load on or off; a category the load did not make stays without
   shadows (its projectors were never made), and the moveable receivers are listed at the load only. */
int shadows_level(void) {
    if (g_load_level > 0) g_level = plr_level();
    return g_level;
}

static int fixed_level(int level) {
    return level == 1 || level >= 3;
}

int shadows_debug(void) {
    return (int)settings_value("~Shadow Debug", 0.0f);
}

int shadows_fixed_allowed(void) {
    return fixed_level(g_level) && fixed_level(g_load_level);
}

int shadows_moving_allowed(void) {
    return g_level >= 2 && g_load_level >= 2;
}

int shadows_mobile_receivers(void) {
    return g_level >= 4 && g_load_level >= 4;
}

int shadows_category(int moveable) {
    return moveable ? g_load_level >= 2 : fixed_level(g_load_level);
}

void shadows_set_range(float max_range) {
    g_max_range = max_range;
}

int shadows_add_track(int tc, int moving, const ShadowSpec *spec, const float centre[3], float radius) {
    Caster *k;
    if (g_cast_n >= CASTERS_MAX) return -1;
    if (g_cast_n >= g_cast_cap) {
        int cap = g_cast_cap ? g_cast_cap * 2 : 128;
        Caster *grown = realloc(g_cast, sizeof(Caster) * (size_t)cap);
        if (!grown) return -1;
        g_cast = grown;
        g_cast_cap = cap;
    }
    k = &g_cast[g_cast_n];
    memset(k, 0, sizeof(*k));
    k->kind = moving ? K_MOVING : K_FIXED;
    k->tc = tc;
    k->spec = *spec;
    memcpy(k->c, centre, sizeof(k->c));
    k->r = radius;
    k->cell.page = -1;
    k->use.page = -1;
    k->pending = 1;
    return g_cast_n++;
}

/* ---- cells ---- */

/* Cells of this side still to be given to the scene's fixed shadows: the rows a new page takes. */
static int fixed_waiting(int side) {
    int i, n = 0;
    for (i = 0; i < g_cast_n; i++) {
        const Caster *k = &g_cast[i];
        if (k->kind == K_FIXED && k->cell.page < 0 && cell_cap(spec_side(&k->spec)) == side) n++;
    }
    return n;
}

/* A free cell of that side; want: how many of them the caller will ask in all (the page made is cut to hold them, a
   page's side at most). */
static Cell cell_take(int side, int want) {
    Cell c = {-1, 0, 0};
    Page *p;
    int i, cols, rows;
    for (i = 0; i < g_page_n; i++) {
        p = &g_page[i];
        if (!p->pool && p->cell == side && p->used < p->cols * p->rows) {
            c.page = (short)i;
            c.x = (short)((p->used % p->cols) * side);
            c.y = (short)((p->used / p->cols) * side);
            c.side = (short)side;
            p->used++;
            return c;
        }
    }
    if (g_page_n >= PAGES_MAX) return c;
    cols = side >= PAGE_SIDE ? 1 : PAGE_SIDE / side;
    if (want < 1) want = 1;
    rows = (want + cols - 1) / cols;
    if (rows > cols) rows = cols;
    if (want < cols) cols = want;
    p = &g_page[g_page_n];
    memset(p, 0, sizeof(*p));
    if (!glview_target_create(&p->t, cols * side, rows * side, 0)) {
        /* No room: one row, then one cell. */
        rows = 1;
        if (!glview_target_create(&p->t, cols * side, side, 0)) {
            cols = 1;
            if (!glview_target_create(&p->t, side, side, 0)) return c;
        }
    }
    gfx_tex_repeat(p->t.tex, 0);
    p->cell = side;
    p->cols = cols;
    p->rows = rows;
    p->used = 1;
    c.side = (short)side;
    g_page_bytes += (unsigned)(cols * side) * (unsigned)(rows * side) * 4u;
    {
        char line[200];
        snprintf(line, sizeof(line), "shadows: a page of %d x %d maps of %d (%d x %d), %u KiB of maps in %d pages", cols, rows, side, cols * side,
                 rows * side, g_page_bytes / 1024u, g_page_n + 1);
        glview_log(line);
    }
    c.page = (short)g_page_n++;
    return c;
}

/* ~Shadow Maps Each Frame: the pool's page k at least w texels wide and h high (made, or made again larger: the
   frames that need more than any before). Its index in g_page, -1 when it cannot be made. */
static int pool_page(int k, int w, int h) {
    Page *p;
    int idx = g_pool_page[k] - 1;
    if (idx >= 0 && g_page[idx].t.w >= w && g_page[idx].t.h >= h) return idx;
    if (idx >= 0) {
        if (g_page[idx].t.w > w) w = g_page[idx].t.w;
        if (g_page[idx].t.h > h) h = g_page[idx].t.h;
    }
    {
        /* Made at once for what any frame can ask when the maps' side is capped: ~Max Shadows maps of the cap's side
           (2 048 x 128 on the Vita). Before, it was made 1 024 wide at the first frame of each race and made again
           2 048 wide at the second: a target, its GXM render target and vitaGL's depth made and destroyed for nothing,
           and in Vita3K the second making came one frame before the emulator's own OpenGL errors begin (PORTING
           "Second loading of a track in Vita3K: render targets"). The maps and their places in the row are
           the same. */
        int cap = (int)port_value(PORT_SHADOW_MAP_MAX_SIZE), most = (int)port_value(PORT_MAX_SHADOWS);
        if (cap > 0) {
            int span = most > 0 && most * cap < POOL_WIDTH_MAX ? most * cap : POOL_WIDTH_MAX;
            if (h < cap) h = cap < POOL_WIDTH_MAX ? cap : POOL_WIDTH_MAX;
            if (w < span) w = span;
        }
    }
    /* a power of two wide, as the game's maps (the size checked in Vita3K) */
    {
        int pw = 256;
        while (pw < w && pw < POOL_WIDTH_MAX) pw <<= 1;
        w = pw;
    }
    if (idx < 0) {
        if (g_page_n >= PAGES_MAX) return -1;
        idx = g_page_n++;
        g_pool_page[k] = idx + 1;
    } else {
        g_page_bytes -= (unsigned)g_page[idx].t.w * (unsigned)g_page[idx].t.h * 4u;
        glview_target_free(&g_page[idx].t);
    }
    p = &g_page[idx];
    memset(p, 0, sizeof(*p));
    p->pool = 1;
    if (!glview_target_create(&p->t, w, h, 0)) {
        memset(&p->t, 0, sizeof(p->t));
        return -1;
    }
    gfx_tex_repeat(p->t.tex, 0);
    g_page_bytes += (unsigned)w * (unsigned)h * 4u;
    {
        char line[200];
        snprintf(line, sizeof(line), "shadows: page %d of the frame's pool, %d x %d, %u KiB of maps in %d pages", k, w, h, g_page_bytes / 1024u, g_page_n);
        glview_log(line);
    }
    return idx;
}

/* The cache's level of a moving shadow (spec_ombres 2.3): the first level whose map is no larger than asked, whose
   reach holds it, with a map free (taken: g_lv_used). bias: 1 over the view's multiplier squared. Returns the level, -1
   when none (no shadow this frame). */
static int cache_level(int asked, float d2, float bias) {
    int i;
    for (i = 0; i < 4; i++) {
        const Level *lv = &g_lv[i];
        if (asked && lv->side > asked) continue;
        if (!(d2 * bias < lv->far_d * lv->far_d)) continue;
        if (g_lv_used[i] >= lv->count) continue;
        return i;
    }
    return -1;
}

/* The cache's map of that level (its cell made at its first use, a row of maps at a time); the level's map taken. */
static Cell cache_take(int i) {
    Cell none = {-1, 0, 0};
    const Level *lv = &g_lv[i];
    if (!g_lv_cell[i]) {
        int k;
        g_lv_cell[i] = malloc(sizeof(Cell) * (size_t)lv->count);
        if (!g_lv_cell[i]) return none;
        for (k = 0; k < lv->count; k++) g_lv_cell[i][k].page = -1;
    }
    if (g_lv_cell[i][g_lv_used[i]].page < 0) {
        int cs = cell_cap(lv->side), per = cs >= PAGE_SIDE ? 1 : PAGE_SIDE / cs, left = lv->count - g_lv_used[i];
        g_lv_cell[i][g_lv_used[i]] = cell_take(cs, left < per ? left : per);
        if (g_lv_cell[i][g_lv_used[i]].page < 0) return none;
    }
    return g_lv_cell[i][g_lv_used[i]++];
}

/* ---- the sun's camera ---- */

/* Looking along d with no roll (the game sets it by a pitch asin(d.y) and a yaw atan2(-d.x, d.z)). */
static int cam_make(Cam *k, const float centre[3], float radius, const float dir[3]) {
    float d[3] = {dir[0], dir[1], dir[2]}, h;
    int i;
    if (!norm3(d) || !(radius > 0.0f)) return 0;
    memcpy(k->f, d, sizeof(d));
    h = sqrtf(d[0] * d[0] + d[2] * d[2]);
    if (h > 1e-6f) {
        /* up = d(forward) / d(pitch) */
        k->u[0] = -d[0] * d[1] / h;
        k->u[1] = h;
        k->u[2] = -d[2] * d[1] / h;
    } else {
        /* straight down (or up): yaw 0 */
        k->u[0] = 0.0f;
        k->u[1] = 0.0f;
        k->u[2] = d[1] < 0.0f ? 1.0f : -1.0f;
    }
    cross3(k->f, k->u, k->r);
    norm3(k->r);
    memcpy(k->c, centre, sizeof(k->c));
    for (i = 0; i < 3; i++) k->a[i] = centre[i] - 5000.0f * d[i];
    k->radius = radius;
    k->tanh = 1.3f * radius / 5000.0f;
    k->near_d = 5000.0f - 2.5f * radius;
    k->far_d = 5000.0f + 150.0f * radius;
    return 1;
}

static void cam_view(const Cam *k, float m[16]) {
    memset(m, 0, 16 * sizeof(float));
    m[0] = k->r[0];
    m[4] = k->r[1];
    m[8] = k->r[2];
    m[1] = k->u[0];
    m[5] = k->u[1];
    m[9] = k->u[2];
    m[2] = -k->f[0];
    m[6] = -k->f[1];
    m[10] = -k->f[2];
    m[12] = -dot3(k->r, k->a);
    m[13] = -dot3(k->u, k->a);
    m[14] = dot3(k->f, k->a);
    m[15] = 1.0f;
}

/* The volume's planes, inside where n.p + d >= 0. */
static void cam_planes(const Cam *k, float pl[6][4]) {
    float n[3];
    int i, j;
    for (j = 0; j < 4; j++) {
        const float *ax = j < 2 ? k->r : k->u;
        float s = (j & 1) ? 1.0f : -1.0f;
        for (i = 0; i < 3; i++) n[i] = k->f[i] * k->tanh + s * ax[i];
        norm3(n);
        memcpy(pl[j], n, sizeof(n));
        pl[j][3] = -dot3(n, k->a);
    }
    memcpy(pl[4], k->f, sizeof(float) * 3);
    pl[4][3] = -(dot3(k->f, k->a) + k->near_d);
    for (i = 0; i < 3; i++) pl[5][i] = -k->f[i];
    pl[5][3] = dot3(k->f, k->a) + k->far_d;
}

static void cam_corners(const Cam *k, float out[8][3]) {
    int c, i;
    for (c = 0; c < 8; c++) {
        float z = (c & 4) ? k->far_d : k->near_d, h = z * k->tanh;
        float sx = (c & 1) ? h : -h, sy = (c & 2) ? h : -h;
        for (i = 0; i < 3; i++) out[c][i] = k->a[i] + k->f[i] * z + k->r[i] * sx + k->u[i] * sy;
    }
}

/* A point's texture coordinates from a camera: q.x = (sx / 2t) x + (ox + sx / 2) z, q.y = (sy / 2t) y + (oy + sy / 2) z,
   q.w = z (x, y, z on the camera's axes from its apex); then from eye space. */
static void cam_texture(const float r[3], const float u[3], const float f[3], const float a[3], float tanh, float ox, float oy, float sx,
                        float sy, const float inv_view[16], float out[16]) {
    float w[16], row[3][3], hx = 0.5f * sx / tanh, hy = 0.5f * sy / tanh;
    int i;
    for (i = 0; i < 3; i++) {
        row[0][i] = hx * r[i] + (ox + 0.5f * sx) * f[i];
        row[1][i] = hy * u[i] + (oy + 0.5f * sy) * f[i];
        row[2][i] = f[i];
    }
    memset(w, 0, sizeof(w));
    for (i = 0; i < 3; i++) {
        w[i * 4 + 0] = row[0][i];
        w[i * 4 + 1] = row[1][i];
        w[i * 4 + 3] = row[2][i];
    }
    w[12] = -dot3(row[0], a);
    w[13] = -dot3(row[1], a);
    w[15] = -dot3(row[2], a);
    mat_mul(out, w, inv_view);
}

/* ---- the frame's sun ---- */

static void sun_frame(void) {
    TrackShadowEnv e;
    float d[3], I = 1.0f, w;
    int ai[3], di[3], k;
    memset(&g_sun, 0, sizeof(g_sun));
    if (g_level <= 0 || !track_shadow_env(&e)) return;
    memcpy(d, e.light_dir, sizeof(d));
    if (!norm3(d)) {
        d[0] = 0.0f;
        d[1] = -1.0f;
        d[2] = 0.0f;
    }
    if (e.tod_ok) {
        /* The sun's height |s| under the track's least angle: the shadows fade and their direction stays at that
           height; under the horizon they fall straight down. */
        float s = -d[1], mn = e.min_sine;
        if (s < mn) {
            float h = sqrtf(d[0] * d[0] + d[2] * d[2]);
            if (mn > 0.0f) I = s / mn;
            if (h > 0.0f) {
                float g = sqrtf(1.0f - mn * mn) / h;
                d[0] *= g;
                d[1] = -mn;
                d[2] *= g;
            }
        }
        if (!e.day) {
            d[0] = 0.0f;
            d[1] = -1.0f;
            d[2] = 0.0f;
            g_sun.night = 1;
        }
    }
    /* The port's sun cascades (~Dynamic Shadows, track_sun_shadows) cast the scene's shadows: the game's maps are not
       drawn, their blots stay, as at night. */
    g_sun.dyn = track_sun_shadows_on();
    memcpy(g_sun.dir, d, sizeof(d));
    /* The colours as the game holds them: whole numbers of 0..255. Equal: no shadow this frame. */
    for (k = 0; k < 3; k++) {
        ai[k] = (int)lroundf(e.ambient[k] * 255.0f);
        di[k] = (int)lroundf(e.light_color[k] * 255.0f);
    }
    if (ai[0] == di[0] && ai[1] == di[1] && ai[2] == di[2]) return;
    w = (1.0f - (float)(di[0] - ai[0]) * 0.0039215689f * I) * 0.30000001f + (1.0f - (float)(di[1] - ai[1]) * 0.0039215689f * I) * 0.58999997f +
        (1.0f - (float)(di[2] - ai[2]) * 0.0039215689f * I) * 0.11f;
    g_sun.strength = 1.0f - w;
    g_sun.on = 1;
}

/* ---- visibility (spec_ombres 6.1) ---- */

static int in_reach(const float c[3], float lod_out, const float eye[3], float bias, float *d2_out) {
    float dx = c[0] - eye[0], dy = c[1] - eye[1], dz = c[2] - eye[2], d2 = dx * dx + dy * dy + dz * dz;
    if (d2_out) *d2_out = d2;
    if (lod_out > 0.0f && d2 * bias > lod_out * lod_out) return 0;
    if (d2 * bias > g_max_range * g_max_range) return 0;
    return 1;
}

static int cam_seen(const Cam *k) {
    float corners[8][3];
    cam_corners(k, corners);
    return !track_points_out_of_view(corners, 8);
}

/* ---- the maps ---- */

/* The cell opened for a map: its view, cleared, no depth, both faces. */
static void cell_open(const Cell *c, const Cam *k, int *bound_page) {
    static const float clear[4] = {0, 0, 0, 0};
    const Page *p = &g_page[c->page];
    GfxView3D v;
    float h = k->near_d * k->tanh;
    if (*bound_page != c->page) {
        /* The 2D quads waiting to be drawn belong to the picture: they go before the target changes. The maps are drawn
           with the basic program: none of the game's stays in use. */
        glview_flush();
        shader_unbind();
        gfx_target_bind(&p->t);
        *bound_page = c->page;
    }
    memset(&v, 0, sizeof(v));
    v.x = c->x;
    v.y = c->y;
    v.w = v.h = c->side;
    v.frustum[0] = -h;
    v.frustum[1] = h;
    v.frustum[2] = -h;
    v.frustum[3] = h;
    v.frustum[4] = k->near_d;
    v.frustum[5] = k->far_d;
    v.front_ccw = 1;
    v.ambient[0] = v.ambient[1] = v.ambient[2] = 1.0f;
    gfx_view_3d(&v);
    gfx_clear(GFX_CLEAR_COLOR, clear);
    gfx_depth_test(0);
    gfx_depth_write(0);
    gfx_cull(0);
    gfx_blend(0);
    gfx_basic_lighting(0);
    gfx_basic_fog(0, 0, 0, 0, clear);
    gfx_basic_alpha_test(0, 0.0f);
    gfx_basic_color(0, 0, 0, 1);
    gfx_basic_texture(0);
    cam_view(k, g_light_view);
}

const float *shadows_light_view(void) {
    return g_light_view;
}

void shadows_cars_begin(void) {
    g_car_n = 0;
}

void shadows_car(int index, int id, const ShadowSpec *spec, const float centre[3], float radius, const float rot[9]) {
    CarShadow *c;
    if (!shadows_moving_allowed() || g_car_n >= (int)(sizeof(g_car) / sizeof(g_car[0])) || !(radius > 0.0f)) return;
    c = &g_car[g_car_n++];
    memset(c, 0, sizeof(*c));
    c->index = index;
    c->id = id;
    c->spec = *spec;
    memcpy(c->c, centre, sizeof(c->c));
    c->r = radius;
    memcpy(c->rot, rot, sizeof(c->rot));
    c->use.page = -1;
}

int shadows_cars_receive(void) {
    /* The fixed shadows written DYNAMIC, with Shadows 4 (none on the console: ~No Shadows On Cars). */
    int i;
    if (!shadows_mobile_receivers() || !g_sun.on || port_on(PORT_NO_SHADOWS_ON_CARS)) return 0;
    for (i = 0; i < g_cast_n; i++) {
        if (g_cast[i].kind == K_FIXED && g_cast[i].spec.dynamic_mode && g_cast[i].drawn) return 1;
    }
    return 0;
}

/* The shadows a view's pass projects (spec_ombres 6.1, 6.6): the fixed ones in the order of the load, then the
   moving ones, then the cars; each in reach and with its volume in the view. pick has room for all. Then the
   console's own cap (~Max Shadows, port.h): the nearest to the camera, in the same order. Returns their count. */
static int collect_picks(const float eye[3], float lod_bias, Pick *pick) {
    int n = 0, i, j, most;
    for (j = 0; j < 2; j++) {
        for (i = 0; i < g_cast_n; i++) {
            const Caster *k = &g_cast[i];
            Pick *pk = &pick[n];
            int blot_only = (g_sun.night || g_sun.dyn) && k->spec.blot;
            if (k->kind != (j ? K_MOVING : K_FIXED) || k->off || (g_sun.dyn && !k->spec.blot)) continue;
            if (j ? !(shadows_moving_allowed() && k->shown) : !(shadows_fixed_allowed() && (blot_only ? !k->pending : k->drawn))) continue;
            if (!in_reach(k->c, k->spec.lod_out, eye, lod_bias, &pk->d2) || !cam_seen(&k->cam)) continue;
            pk->cam = &k->cam;
            pk->spec = &k->spec;
            pk->cell = j ? k->use : k->cell;
            pk->side = j ? k->use_side : spec_side(&k->spec);
            pk->map = j ? k->use_map : !blot_only;
            if (!pk->map) pk->cell.page = -1;
            pk->owner = -1000;
            pk->mobile = !j && k->spec.dynamic_mode && shadows_mobile_receivers();
            pk->rot = 0;
            pk->k = k;
            pk->car = 0;
            n++;
        }
    }
    for (i = 0; i < g_car_n && shadows_moving_allowed(); i++) {
        const CarShadow *c = &g_car[i];
        Pick *pk = &pick[n];
        if (!c->shown || !in_reach(c->c, c->spec.lod_out, eye, lod_bias, &pk->d2) || !cam_seen(&c->cam)) continue;
        pk->cam = &c->cam;
        pk->spec = &c->spec;
        pk->cell = c->use;
        pk->side = c->use_side;
        pk->map = c->use_map;
        if (!pk->map) pk->cell.page = -1;
        pk->owner = c->id;
        pk->mobile = 0;
        pk->rot = c->rot;
        pk->k = 0;
        pk->car = c;
        n++;
    }
    most = (int)port_value(PORT_MAX_SHADOWS);
    if (most > 0 && n > most) {
        float *d = malloc(sizeof(float) * (size_t)n), thr;
        int kept = 0;
        if (d) {
            for (i = 0; i < n; i++) d[i] = pick[i].d2;
            for (i = 1; i < n; i++) {
                float t = d[i];
                for (j = i; j > 0 && d[j - 1] > t; j--) d[j] = d[j - 1];
                d[j] = t;
            }
            thr = d[most - 1];
            for (i = 0; i < n && kept < most; i++) {
                if (pick[i].d2 <= thr) pick[kept++] = pick[i];
            }
            n = kept;
            free(d);
        }
    }
    return n;
}

/* ~Shadow Maps Each Frame: the maps of the frame's shadows laid out in the pool (one row, the larger first, left to
   right, each centred on the page's height; a new page past POOL_WIDTH_MAX), then drawn page after page (each bound
   once), the fixed ones with the camera of their last update (the picture the game keeps). A shadow whose page
   cannot be made is left out. */
static int pool_draw(Pick *pick, int n, ShadowsCarDraw draw_car, void *ctx, int *page) {
    int *order, m = 0, i, j, made = 0, kept = 0, pg = 0, x = 0;
    int width[POOL_PAGES], height[POOL_PAGES], idx[POOL_PAGES];
    order = malloc(sizeof(int) * (size_t)(n > 0 ? n : 1));
    if (!order) return 0;
    for (i = 0; i < n; i++) {
        if (pick[i].map) order[m++] = i;
    }
    /* larger maps first, in the frame's order for one size */
    for (i = 1; i < m; i++) {
        int t = order[i], ts = cell_cap(pick[t].side);
        for (j = i; j > 0 && cell_cap(pick[order[j - 1]].side) < ts; j--) order[j] = order[j - 1];
        order[j] = t;
    }
    memset(width, 0, sizeof(width));
    memset(height, 0, sizeof(height));
    for (i = 0; i < m; i++) {
        Pick *pk = &pick[order[i]];
        int sd = cell_cap(pk->side);
        if (x + sd > POOL_WIDTH_MAX) {
            pg++;
            x = 0;
        }
        pk->cell.page = (short)(pg < POOL_PAGES ? pg : -1);
        pk->cell.x = (short)x;
        pk->cell.side = (short)sd;
        if (pg < POOL_PAGES) {
            width[pg] = x + sd;
            if (height[pg] < sd) height[pg] = sd;
        }
        x += sd;
    }
    for (i = 0; i < POOL_PAGES; i++) idx[i] = width[i] ? pool_page(i, width[i], height[i]) : -1;
    for (i = 0; i < m; i++) {
        Pick *pk = &pick[order[i]];
        int k = pk->cell.page;
        pk->cell.page = (short)(k >= 0 ? idx[k] : -1);
        if (pk->cell.page < 0) continue;
        /* centred: the same rows counted from either edge of the page */
        pk->cell.y = (short)((g_page[pk->cell.page].t.h - pk->cell.side) / 2);
        cell_open(&pk->cell, pk->cam, page);
        if (pk->k) track_shadow_caster_draw(pk->k->tc, g_light_view);
        else if (pk->car && draw_car) draw_car(pk->car->index, ctx);
        made++;
    }
    free(order);
    for (i = 0; i < n; i++) {
        if (pick[i].map && pick[i].cell.page < 0) continue;
        pick[kept++] = pick[i];
    }
    g_fpick_n = kept;
    g_st.drawn_maps += (unsigned)made;
    return made;
}

static unsigned g_targets_epoch; /* gfx_targets_epoch when the fixed maps were last asked again */

int shadows_update(const float eye[3], float lod_bias, ShadowsCarDraw draw_car, void *ctx) {
    uint64_t t0 = prof_now();
    int i, made = 0, page = -1, budget, signal;
    unsigned frame = gfx_frame_number();
    if (shadows_level() <= 0) return 0;
    /* The signal and the budget are a frame's (display.h): read once a frame. */
    signal = frame != g_update_frame && display_sun_signal();
    budget = display_static_shadow_budget();
    g_update_frame = frame;
    g_fpick_n = 0;
    g_fpick_frame = ~0u;
    sun_frame();
    /* The sun's signal, or the targets' pictures lost (the PC's device made again: the pages cleared): every fixed map
       made again. */
    if (signal || g_targets_epoch != gfx_targets_epoch()) {
        g_targets_epoch = gfx_targets_epoch();
        for (i = 0; i < g_cast_n; i++) {
            if (g_cast[i].kind == K_FIXED) g_cast[i].pending = 1;
        }
    }
    if (!g_sun.on) {
        g_st.update_us += prof_now() - t0;
        return 0;
    }
    /* The fixed maps to make, in the order of the load, within Shadow Updates (all of them at the scene's first
       frame); one that is not seen waits. With ~Shadow Maps Each Frame only its camera is taken here: its map is
       drawn by every frame that projects it. */
    if (shadows_fixed_allowed()) {
        int count = 0;
        for (i = 0; i < g_cast_n && (budget < 0 || count < budget); i++) {
            Caster *k = &g_cast[i];
            Cam cam;
            float at[3];
            if (k->kind != K_FIXED) continue;
            k->off = !track_shadow_caster_pose(k->tc, at);
            if (k->off || !k->pending) continue;
            if (!in_reach(k->c, k->spec.lod_out, eye, lod_bias, 0) || !cam_make(&cam, k->c, k->r, g_sun.dir) || !cam_seen(&cam)) continue;
            if (g_sun.dyn && !k->spec.blot) continue;
            if ((g_sun.night || g_sun.dyn) && k->spec.blot) {
                /* The blot alone: only its camera follows. */
                k->cam = cam;
                k->pending = 0;
                continue;
            }
            if (!g_pool) {
                if (k->cell.page < 0) {
                    int side = cell_cap(spec_side(&k->spec));
                    k->cell = cell_take(side, fixed_waiting(side));
                    if (k->cell.page < 0) continue;
                }
                cell_open(&k->cell, &cam, &page);
                track_shadow_caster_draw(k->tc, g_light_view);
                made++;
                g_st.drawn_maps++;
            }
            k->cam = cam;
            k->drawn = 1;
            k->pending = 0;
            count++;
            g_st.fixed_maps++;
        }
    }
    /* The moving maps, at every frame they are seen: the track's moveable casters, then the cars. */
    if (shadows_moving_allowed()) {
        memset(g_lv_used, 0, sizeof(g_lv_used));
        for (i = 0; i < g_cast_n + g_car_n; i++) {
            Caster *k = i < g_cast_n ? &g_cast[i] : 0;
            CarShadow *c = k ? 0 : &g_car[i - g_cast_n];
            const ShadowSpec *spec = k ? &k->spec : &c->spec;
            Cam cam;
            Cell cell = {-1, 0, 0};
            float centre[3], radius, d2;
            int side = spec_side(spec), map = !((g_sun.night || g_sun.dyn) && spec->blot);
            if (k) {
                if (k->kind != K_MOVING) continue;
                k->shown = 0;
                if (!track_shadow_caster_pose(k->tc, centre)) continue;
                memcpy(k->c, centre, sizeof(k->c));
                radius = k->r;
            } else {
                c->shown = 0;
                memcpy(centre, c->c, sizeof(centre));
                radius = c->r;
            }
            if (g_sun.dyn && !spec->blot) continue;
            if (!in_reach(centre, spec->lod_out, eye, lod_bias, &d2) || !cam_make(&cam, centre, radius, g_sun.dir) || !cam_seen(&cam)) continue;
            if (map && g_cache) {
                /* The cache's level (its map's size; none free: no shadow this frame). */
                int lv = cache_level(spec_side(spec), d2, lod_bias);
                if (lv < 0) continue;
                side = g_lv[lv].side;
                if (g_pool) {
                    g_lv_used[lv]++;
                } else {
                    cell = cache_take(lv);
                    if (cell.page < 0) continue;
                }
            } else if (map && !g_pool) {
                int slot = c ? c->id + 2 : 0;
                Cell *own = k ? &k->cell : &g_car_cell[slot < 0 || slot >= CAR_CELLS ? 0 : slot];
                if (own->page < 0) *own = cell_take(cell_cap(spec_side(spec)), 1);
                cell = *own;
                if (cell.page < 0) continue;
            }
            if (map) {
                if (!g_pool) {
                    cell_open(&cell, &cam, &page);
                    if (k) track_shadow_caster_draw(k->tc, g_light_view);
                    else if (draw_car) draw_car(c->index, ctx);
                    made++;
                    g_st.drawn_maps++;
                }
                g_st.moving_maps++;
            }
            if (k) {
                k->cam = cam;
                k->use = cell;
                k->use_side = side;
                k->use_map = map;
                k->shown = 1;
            } else {
                c->cam = cam;
                c->use = cell;
                c->use_side = side;
                c->use_map = map;
                c->shown = 1;
            }
        }
    }
    if (g_pool && g_cast_n + g_car_n > 0) {
        /* ~Shadow Maps Each Frame: the frame's shadows chosen now, their maps drawn for the pass of this frame. */
        if (g_fpick_cap < g_cast_n + g_car_n) {
            Pick *grown = realloc(g_fpick, sizeof(Pick) * (size_t)(g_cast_n + g_car_n));
            if (grown) {
                g_fpick = grown;
                g_fpick_cap = g_cast_n + g_car_n;
            }
        }
        if (g_fpick_cap >= g_cast_n + g_car_n) {
            g_fpick_n = collect_picks(eye, lod_bias, g_fpick);
            made += pool_draw(g_fpick, g_fpick_n, draw_car, ctx, &page);
            g_fpick_frame = frame;
        }
    }
    if (page >= 0) {
        gfx_basic_color(1, 1, 1, 1);
        gfx_basic_texture(1);
        gfx_basic_lighting(1);
        gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
        gfx_bind_vertices(0);
        gfx_bind_indices(0);
        glview_target_bind(0, 0);
    }
    g_st.update_us += prof_now() - t0;
    return made;
}

/* ---- the pass ---- */

int shadows_box_out(const ShadowProj *p, const float c[3], const float e[3]) {
    int i;
    for (i = 0; i < 6; i++) {
        const float *n = p->plane[i];
        if (n[0] * c[0] + n[1] * c[1] + n[2] * c[2] + n[3] + fabsf(n[0]) * e[0] + fabsf(n[1]) * e[1] + fabsf(n[2]) * e[2] < 0.0f) return 1;
    }
    return 0;
}

int shadows_sphere_out(const ShadowProj *p, const float c[3], float r) {
    int i;
    for (i = 0; i < 6; i++) {
        const float *n = p->plane[i];
        if (n[0] * c[0] + n[1] * c[1] + n[2] * c[2] + n[3] < -r) return 1;
    }
    return 0;
}

void shadows_count(int track, unsigned draws, unsigned tris) {
    if (track) {
        g_st.track_draws += draws;
        g_st.track_tris += tris;
    } else {
        g_st.car_draws += draws;
        g_st.car_tris += tris;
    }
}

static void project(const Pick *pk, const float view[16], const float inv[16]) {
    ShadowProj p;
    const Cam *k = pk->cam;
    float lw[3];
    int j, has_map = pk->cell.page >= 0, side = 0;
    memset(&p, 0, sizeof(p));
    p.owner_car = pk->owner;
    p.mobile = pk->mobile;
    cam_planes(k, p.plane);
    p.blot = pk->spec->blot != 0;
    p.blot_tex = pk->spec->blot;
    if (has_map) {
        const Page *pg = &g_page[pk->cell.page];
        float pw = (float)pg->t.w, ph = (float)pg->t.h;
        float ox = (float)pk->cell.x / pw, oy = (float)pk->cell.y / ph, sx = (float)pk->cell.side / pw, sy = (float)pk->cell.side / ph;
        side = pk->cell.side;
        p.map = pg->t.tex;
        /* A map drawn upside down by the backend (gfx_target_basic_flipped) is read so; "~Shadow Debug" 64 turns it
           over again (a port tool for the console's check). */
        if (gfx_target_basic_flipped() ^ ((shadows_debug() & 64) != 0)) cam_texture(k->r, k->u, k->f, k->a, k->tanh, ox, oy + sy, sx, -sy, inv, p.sp.tex);
        else cam_texture(k->r, k->u, k->f, k->a, k->tanh, ox, oy, sx, sy, inv, p.sp.tex);
        p.sp.rect[0] = ox + 0.5f / pw;
        p.sp.rect[1] = oy + 0.5f / ph;
        p.sp.rect[2] = ox + sx - 0.5f / pw;
        p.sp.rect[3] = oy + sy - 0.5f / ph;
        /* Shadow Blur: maps up to the scene's threshold (the size the map has: a cache level's for a moving one, chosen
           again when it changes), a texel apart (the game's step is 1 / width in both). */
        p.blur = g_blur && pk->side <= g_blur_max;
        p.sp.k[2] = 1.0f / pw;
        p.sp.k[3] = 1.0f / ph;
        p.sp.k[0] = g_sun.strength;
    } else {
        /* Night: the blot alone. */
        gfx_mat_identity(p.sp.tex);
        p.sp.rect[2] = p.sp.rect[3] = 1.0f;
        p.blur = g_blur != 0;
        p.sp.k[0] = 0.0f;
    }
    if (p.blot) {
        /* The blot (spec_ombres 6.5): the same opening, from 5 000 m along the instance's own vertical; u across, v
           along it, half a texel of the shadow's map further, as the game's matrix puts it. */
        static const float world[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
        const float *ax = pk->rot ? pk->rot : world, *ay = ax + 3, *az = ax + 6;
        float f[3], u[3], a[3], w = (float)(side > 0 ? side : cell_cap(spec_side(pk->spec)));
        for (j = 0; j < 3; j++) {
            f[j] = -ay[j];
            u[j] = -az[j];
            a[j] = k->c[j] + 5000.0f * ay[j];
        }
        cam_texture(ax, u, f, a, k->tanh, 0.5f / w, 0.5f / w, 1.0f, 1.0f, inv, p.sp.amb);
        p.sp.k[1] = 1.0f;
    } else {
        gfx_mat_identity(p.sp.amb);
    }
    /* Towards the light and the centre, eye space: the fixed receivers' tests. */
    for (j = 0; j < 3; j++) lw[j] = -k->f[j];
    for (j = 0; j < 3; j++) p.sp.dir[j] = view[j] * lw[0] + view[4 + j] * lw[1] + view[8 + j] * lw[2];
    p.sp.dir[3] = 1.0f;
    for (j = 0; j < 3; j++) p.sp.centre[j] = view[j] * k->c[0] + view[4 + j] * k->c[1] + view[8 + j] * k->c[2] + view[12 + j];
    p.sp.centre[3] = k->radius;
    {
        /* Port tool "~Shadow Debug" (rfvita_options.ini, 0): 1 the fixed receivers' tests off, 2 the whole volume
           covered (no map), 4 full strength. */
        int dbg = shadows_debug();
        if (dbg & 2) {
            p.map = 0;
            p.sp.rect[0] = p.sp.rect[1] = 0.0f;
            p.sp.rect[2] = p.sp.rect[3] = 1.0f;
            if (!p.sp.k[0]) p.sp.k[0] = g_sun.strength;
        }
        if (dbg & 4) p.sp.k[0] = 1.0f;
        if (dbg & 32) {
            /* the readings not held to the cell (the whole page) */
            p.sp.rect[0] = p.sp.rect[1] = 0.0f;
            p.sp.rect[2] = p.sp.rect[3] = 1.0f;
        }
        if (dbg & 16) {
            static unsigned said;
            if (said++ % 600u < 4u) {
                const float *T = p.sp.tex, *c = p.sp.centre;
                float q[4];
                char line[300];
                for (j = 0; j < 4; j++) q[j] = T[j] * c[0] + T[4 + j] * c[1] + T[8 + j] * c[2] + T[12 + j];
                snprintf(line, sizeof(line), "shadow dbg: owner %d centre eye %.2f %.2f %.2f R %.2f, q %.4f %.4f %.4f %.4f -> uv %.4f %.4f, rect %.4f %.4f %.4f %.4f, "
                         "k %.3f %.3f %.5f %.5f, map %u blot %d blur %d", p.owner_car, c[0], c[1], c[2], c[3], q[0], q[1], q[2], q[3],
                         q[3] != 0 ? q[0] / q[3] : 0, q[3] != 0 ? q[1] / q[3] : 0, p.sp.rect[0], p.sp.rect[1], p.sp.rect[2], p.sp.rect[3],
                         p.sp.k[0], p.sp.k[1], p.sp.k[2], p.sp.k[3], p.map, p.blot, p.blur);
                glview_log(line);
            }
        }
    }
    track_shadow_receive(&p);
    if (p.mobile && !port_on(PORT_NO_SHADOWS_ON_CARS)) spin_shadow_receive(&p);
}

int shadows_view_pass(const float eye[3], const float view[16], float lod_bias) {
    uint64_t t0;
    Pick *pick = 0;
    int n = 0, i;
    float inv[16], proj[16], fog[4], fog_color[3];
    if (g_level <= 0 || !g_sun.on || g_cast_n + g_car_n <= 0) return 0;
    t0 = prof_now();
    if (g_pool) {
        /* ~Shadow Maps Each Frame: the shadows whose maps this frame drew (none drawn for this view: none). */
        if (g_fpick_frame != gfx_frame_number()) return 0;
        pick = g_fpick;
        n = g_fpick_n;
    } else {
        pick = malloc(sizeof(Pick) * (size_t)(g_cast_n + g_car_n));
        if (!pick) return 0;
        n = collect_picks(eye, lod_bias, pick);
    }
    if (n > 0) {
        view_inverse(view, inv);
        /* The view's planes moved by +0.0004 and +0.01, as the game's pass sets them; depth tested, not written; the
           view's own culling; the scene's fog. */
        glview_projection_planes(glview_scene_near_plane() + 0.0004f, glview_scene_far_plane() + 0.01f, proj);
        track_shadow_fog(fog, fog_color);
        shader_shadow_frame(proj, fog, fog_color);
        gfx_depth_test(1);
        gfx_depth_write(0);
        gfx_depth_func(GFX_LEQUAL);
        gfx_blend(1);
        gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
        gfx_cull(1);
        for (i = 0; i < n; i++) project(&pick[i], view, inv);
        shader_unbind();
        gfx_cull(0);
        gfx_bind_vertices(0);
        gfx_bind_indices(0);
        g_st.projected += (unsigned)n;
    }
    if (!g_pool) free(pick);
    g_st.pass_us += prof_now() - t0;
    return n;
}

/* ---- the showroom's shadow (spec_ombres 2.4): one moving shadow outside any track scene ----
   Its scene has every shadow and the blur, whatever the PLR; no cache, no time of day. spin.c draws the car's casters
   into the map and the receivers with the program; the map, the light's camera and the parameters are made here. */
static GlTarget g_room_t;
static Cam g_room_cam;
static int g_room_ok;

void shadows_room_free(void) {
    if (g_room_t.tex) glview_target_free(&g_room_t);
    memset(&g_room_t, 0, sizeof(g_room_t));
    g_room_ok = 0;
}

int shadows_room_begin(const ShadowSpec *spec, const float centre[3], float radius, const float dir[3]) {
    static const float clear[4] = {0, 0, 0, 0};
    int side = cell_cap(spec_side(spec));
    GfxView3D v;
    float h;
    g_room_ok = 0;
    if (!cam_make(&g_room_cam, centre, radius, dir)) return 0;
    if (g_room_t.tex && g_room_t.w != side) shadows_room_free();
    if (!g_room_t.tex) {
        if (!glview_target_create(&g_room_t, side, side, 0)) return 0;
        gfx_tex_repeat(g_room_t.tex, 0);
    }
    glview_flush();
    shader_unbind();
    gfx_target_bind(&g_room_t);
    h = g_room_cam.near_d * g_room_cam.tanh;
    memset(&v, 0, sizeof(v));
    v.w = v.h = side;
    v.frustum[0] = -h;
    v.frustum[1] = h;
    v.frustum[2] = -h;
    v.frustum[3] = h;
    v.frustum[4] = g_room_cam.near_d;
    v.frustum[5] = g_room_cam.far_d;
    v.front_ccw = 1;
    v.ambient[0] = v.ambient[1] = v.ambient[2] = 1.0f;
    gfx_view_3d(&v);
    gfx_clear(GFX_CLEAR_COLOR, clear);
    gfx_depth_test(0);
    gfx_depth_write(0);
    gfx_cull(0);
    gfx_blend(0);
    gfx_basic_lighting(0);
    gfx_basic_fog(0, 0, 0, 0, clear);
    gfx_basic_alpha_test(0, 0.0f);
    gfx_basic_color(0, 0, 0, 1);
    gfx_basic_texture(0);
    cam_view(&g_room_cam, g_light_view);
    return 1;
}

void shadows_room_end(void) {
    gfx_basic_color(1, 1, 1, 1);
    gfx_basic_texture(1);
    gfx_basic_lighting(1);
    gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
    gfx_bind_vertices(0);
    gfx_bind_indices(0);
    glview_target_bind(0, 0);
    g_room_ok = 1;
}

int shadows_room_project(const ShadowSpec *spec, const float view[16], const float ambient[3], const float light[3], const float rot[9],
                         ShadowProj *p) {
    static const float no_fog[4] = {0, 0, 0, 0}, black[3] = {0, 0, 0};
    const Cam *k = &g_room_cam;
    float inv[16], proj[16], w, side = (float)g_room_t.w;
    int ai[3], di[3], j;
    if (!g_room_ok || !g_room_t.tex) return 0;
    for (j = 0; j < 3; j++) {
        ai[j] = (int)lroundf(ambient[j] * 255.0f);
        di[j] = (int)lroundf(light[j] * 255.0f);
    }
    if (ai[0] == di[0] && ai[1] == di[1] && ai[2] == di[2]) return 0;
    w = (1.0f - (float)(di[0] - ai[0]) * 0.0039215689f) * 0.30000001f + (1.0f - (float)(di[1] - ai[1]) * 0.0039215689f) * 0.58999997f +
        (1.0f - (float)(di[2] - ai[2]) * 0.0039215689f) * 0.11f;
    memset(p, 0, sizeof(*p));
    p->owner_car = -1000;
    p->mobile = 1;
    cam_planes(k, p->plane);
    view_inverse(view, inv);
    p->map = g_room_t.tex;
    if (gfx_target_basic_flipped() ^ ((shadows_debug() & 64) != 0)) cam_texture(k->r, k->u, k->f, k->a, k->tanh, 0.0f, 1.0f, 1.0f, -1.0f, inv, p->sp.tex);
    else cam_texture(k->r, k->u, k->f, k->a, k->tanh, 0.0f, 0.0f, 1.0f, 1.0f, inv, p->sp.tex);
    p->sp.rect[0] = p->sp.rect[1] = 0.5f / side;
    p->sp.rect[2] = p->sp.rect[3] = 1.0f - 0.5f / side;
    p->blur = spec_side(spec) <= 1024;
    p->sp.k[0] = 1.0f - w;
    p->sp.k[2] = p->sp.k[3] = 1.0f / side;
    p->blot = spec->blot != 0;
    p->blot_tex = spec->blot;
    if (p->blot) {
        float f[3], u[3], a[3];
        for (j = 0; j < 3; j++) {
            f[j] = -rot[3 + j];
            u[j] = -rot[6 + j];
            a[j] = k->c[j] + 5000.0f * rot[3 + j];
        }
        cam_texture(rot, u, f, a, k->tanh, 0.5f / side, 0.5f / side, 1.0f, 1.0f, inv, p->sp.amb);
        p->sp.k[1] = 1.0f;
    } else {
        gfx_mat_identity(p->sp.amb);
    }
    for (j = 0; j < 3; j++) p->sp.dir[j] = -(view[j] * k->f[0] + view[4 + j] * k->f[1] + view[8 + j] * k->f[2]);
    p->sp.dir[3] = 0.0f;
    for (j = 0; j < 3; j++) p->sp.centre[j] = view[j] * k->c[0] + view[4 + j] * k->c[1] + view[8 + j] * k->c[2] + view[12 + j];
    p->sp.centre[3] = k->radius;
    /* The pass's planes (+0.0004, +0.01), no fog in the showroom. */
    glview_projection_planes(glview_scene_near_plane() + 0.0004f, glview_scene_far_plane() + 0.01f, proj);
    shader_shadow_frame(proj, no_fog, black);
    return 1;
}

/* Port tool ("~Shadow Debug" 8): the first pages of maps drawn over the picture, black where a map is covered. */
void shadows_debug_overlay(void) {
    int i;
    if (!(shadows_debug() & 8)) return;
    if (!g_page_n && g_room_t.tex) {
        glview_draw_sub(gfx_prog_default_map(GFX_MAP_WHITE), 8.0f, 8.0f, 240.0f, 240.0f, 0, 0, 1, 1, 0xFFFFFFFFu);
        glview_draw_tex(g_room_t.tex, 8.0f, 8.0f, 240.0f, 240.0f);
    }
    for (i = 0; i < g_page_n && i < 5; i++) {
        float w = 240.0f, h = w * (float)g_page[i].t.h / (float)g_page[i].t.w;
        glview_draw_sub(gfx_prog_default_map(GFX_MAP_WHITE), 8.0f + (float)i * 250.0f, 8.0f, w, h, 0, 0, 1, 1, 0xFFFFFFFFu);
        glview_draw_tex(g_page[i].t.tex, 8.0f + (float)i * 250.0f, 8.0f, w, h);
    }
}

void shadows_prof_line(char *out, size_t cap, int frames) {
    float f = frames > 0 ? 1.0f / (float)frames : 0.0f;
    snprintf(out, cap,
             "prof shadows: maps %.2f fixed %.2f moving/frame (drawn %.2f), update %.3f ms/frame; projected %.2f/frame, receivers: track %.1f draws "
             "%.0f tris, cars %.1f draws %.0f tris, pass %.3f ms/frame; %d track casters, %u KiB of maps in %d pages (Shadows %d, Shadow Blur %d, "
             "Shadow Cache %d; ~Shadow Map Max Size %d, ~Max Shadows %d, ~No Shadows On Cars %d, ~Shadow Maps Each Frame %d)",
             (float)g_st.fixed_maps * f, (float)g_st.moving_maps * f, (float)g_st.drawn_maps * f, (float)g_st.update_us / 1000.0f * f, (float)g_st.projected * f,
             (float)g_st.track_draws * f, (float)g_st.track_tris * f, (float)g_st.car_draws * f, (float)g_st.car_tris * f,
             (float)g_st.pass_us / 1000.0f * f, g_cast_n, g_page_bytes / 1024u, g_page_n, g_level, g_blur, g_cache,
             (int)port_value(PORT_SHADOW_MAP_MAX_SIZE), (int)port_value(PORT_MAX_SHADOWS), port_on(PORT_NO_SHADOWS_ON_CARS), g_pool);
    memset(&g_st, 0, sizeof(g_st));
}
