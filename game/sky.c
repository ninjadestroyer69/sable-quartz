/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "sky.h"

#include "common.h"
#include "glview.h"
#include "grade.h"
#include "plat.h"
#include "port.h"
#include "prof.h"
#include "rainfx.h"
#include "settings.h"
#include "shaders.h"
#include "lights.h"
#include "splash.h"
#include "track.h"
#include "water.h"
#include "weather.h"

#include <math.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The dynamic sky (sky.h; PORTING "Dynamic sky, clouds, weathers and storms (the port's own)"). Nothing here is the
   game's: the atmosphere is the textbook single scattering of a spherical planet (Rayleigh's air, Mie's haze with
   Henyey-Greenstein's phase, an ozone layer), the clouds the usual ray march of a noise volume (a Perlin-Worley
   shape eroded by Worley detail, a height profile per kind of cloud, Beer-Lambert's light with a powder term and
   three octaves of multiple scattering), written for this port from the published methods. */

#define NV 64                  /* the noise volume's side (voxels, tiling) */
#define TILE (NV + 2)          /* a slice with its border */
#define ATLAS (8 * TILE)       /* 8 x 8 slices */
#define LUT_Y (ATLAS + 4)      /* the air's transmittance under them: 128 x 64 texels from this row */
#define ATLAS_H (LUT_Y + 68)

/* The atmosphere (metres, per metre). */
#define RE 6360000.0f
#define RA 6460000.0f
static const float k_br[3] = {5.802e-6f, 13.558e-6f, 33.1e-6f};
static const float k_bm = 12.0e-6f, k_em = 13.3e-6f; /* a light haze (clear air is about a third of it) */
static const float k_bo[3] = {0.650e-6f, 1.881e-6f, 0.085e-6f};
#define SUN_I 20.0f            /* the sun's radiance scale for the atmosphere */
#define SUN_RADIUS 0.00465f    /* the sun's angular radius (rad) */
#define MOON_RADIUS 0.0045f

/* A regime of the sky (~Sky Variety; the port's design, PORTING "A sky per session: regimes and layers (the port's
   own)"): what one session's sky shows for one band of the weather's conditions. The low layer (the volume's march):
   its coverage, kind (0 stratus, 0.5 cumulus, 1 cumulonimbus), darkness, the size of its clouds, its base and its
   thickness (m above the ground), the spread and the scale of the weather's map over it (clear spells, cells), the
   erosion of its edges; the middle layer (an altostratus veil 0 to an altocumulus field 1) and the high layer (cirrus:
   streaks along the high wind), each a coverage, a kind, a height and an opacity; the air's haze (times the textbook's
   light haze); its anvils (the cumulonimbus' tops spread). */
typedef struct SkyRegime {
    float cov, kind, dark, size, base, thick, var, detail, map;
    float mid_cov, mid_kind, mid_h, mid_op;
    float hi_cov, hi_streak, hi_h, hi_op;
    float haze, anvil;
    int type;
} SkyRegime;

#define SKY_BANDS 5

static struct {
    int dome, light, steps, volume;
    SkySun sun;
    /* ~Sky Variety: the regimes the session drew for the bands of the conditions (best, sunny, overcast, raining,
       monsoon), the one shown now (smoothed toward the conditions' band), the middle and high layers' winds and
       offsets, the 2D layers' thresholds (the noise's quantiles: veil, cells, cirrus, at the shares 1/4 .. 1). */
    int variety;
    SkyRegime reg[SKY_BANDS], cur;
    float mwind[2], hwind[2], hdir[2];
    double moff[2], hoff[2], moff0[2], hoff0[2];
    float q2d[3][4];
    /* Flashes inside a storm's clouds between the game's bolts (~Sky Variety): the next one's wait (s), on, its age,
       place (x, z from the camera, its height's share of the layer), intensity; their own sequence. */
    float ic_t, ic_age, ic_pos[3], ic_i;
    int ic_on;
    unsigned ic_rng;
    /* The weather as the sky shows it, smoothed: coverage, kind, darkness; the session's wind (m/s, x and z) and the
       clouds' offsets; the render clock. */
    float cov, kind, dark, rain;
    int smooth_set;
    float wind[2];
    double off[3], off0[3], clock, session_t;
    /* The low layer's lean with height (shear_update: the offset of its height above the base squared, per metre), its
       clouds' growth and fading (vz, m/s along the volume's height: set at the session's first frame), the pannus'
       offsets (they drift with the wind at their height), the spread of the volume's Perlin (A; atlas_make). */
    float shear[2], vz, a_sd;
    int vz_set;
    double poff[2];
    /* The session's own sky (drawn from the weather's seed, sky_session): its coverage and kind about the weather's
       (var_cov, var_kind, -1..1), the clouds' size and the layer's height (factors), their slow drift over the session
       (two periods and phases of the weather's time), the seed they were drawn for. */
    float var_cov, var_kind, var_size, var_base, ev_p[2], ev_ph[2];
    unsigned seed;
    /* The last bolt: where (x, z from the camera of the moment), its cloud base, intensity, age; the flash. */
    float bolt_pos[3], bolt_i, bolt_age, bolt_seed, bolt_dist;
    int bolt_on;
    float flash;
    /* The sun's visibility through the clouds at the camera, smoothed (~Sky Scene Light); the share of the sun's light
       the clouds let through there that the scene's sun colour does not hold (sky_sun_at_camera). */
    float sun_vis, sun_share;
    float area_vis; /* ~True Cloud Shadows: the sun's share on the ground about the camera (area_sun), -1 none */
    /* The scene's light on level ground as drawn against the clear sky's at the same hour (sky_light_ratio), and the
       factor that brings the scene's sun colour to the light of the day the mods' shaders read in it (sky_day_scale);
       the frame's ambient and sun (the journal's line). */
    float ratio, day_scale, amb_now[3], sun_now[3];
    /* The ambient the clouds over the camera's sun gave back (0.30 of the sun's light they take; the journal's "light:"
       line, sky_light_parts). */
    float amb_back[3];
    /* The scene's sun clear of the clouds and its share at the camera through them; the air's haze of the frame (row
       18: the sky's effects read them, sky_post_frame). */
    float sun_clear[3], share_cam, haze_row, aerial;
    float exposure, ground, said_t;
    uint64_t cpu_us, cpu_frames; /* the processor's time of the sky (sky_tick, the scene's light, the blocks) and the frames */
    float thr[5]; /* the coverage's thresholds for the kind and the anvil of the moment (thr_update) */
    int said_once;
    unsigned rng;
    /* skytest */
    float test_cov, test_kind, test_every, test_t, test_az;
    /* The noise atlas (CPU copy for the sun's visibility) and its texture. */
    uint8_t *atlas;
    unsigned tex;
    int tex_tried;
    char said[160];
} g_s = {.steps = 64, .sun = {{0, 1, 0}, {0, 1, 0}, {1, 0, 0}, 0, 0.22f, 43200.0f, 0}, .cov = 0.3f, .kind = 0.5f, .wind = {6.0f, 3.0f},
         .var_size = 1.0f, .var_base = 1.0f, .ev_p = {1500.0f, 2300.0f}, .sun_vis = 1.0f, .sun_share = 1.0f, .area_vis = -1.0f, .ratio = 1.0f, .day_scale = 1.0f, .exposure = 1.0f, .rng = 0x9E3779B9u,
         .test_cov = -1.0f, .test_kind = -1.0f};

/* Test word "skylayers=M" (sky_test_layers): the layers left out of the dynamic sky's pictures; "skylayer=..."
   (sky_test_layer_values): the middle layer's coverage and kind, the high layer's coverage and streaks forced (< 0 the
   regime's). */
static int g_test_layers;
static float g_test_lay[4] = {-1.0f, -1.0f, -1.0f, -1.0f};

/* The time of the scene drawn for the port's effects that move with it (the rain's streaks, the drops on the screen,
   the splashes and the spray, splash.c): the sky's clock, or while a replay plays the replayed moment's (sky_scene_time,
   race.c): they follow the replay's speed, stand still at its pause (the picture frozen) and start again from a seek.
   The sky's clock itself runs on the frame's real time in a replay (track_animate). */
static int g_fx_replay;
static double g_fx_t;

void sky_scene_time(int replay, double t) {
    g_fx_replay = replay;
    g_fx_t = t;
}

static double fx_clock(void) {
    return g_fx_replay ? g_fx_t : g_s.clock;
}

double sky_scene_clock(void) {
    return fx_clock();
}

static float rnd(void);
static float ic_rnd(void);

static float rnd(void) {
    unsigned x = g_s.rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_s.rng = x;
    return (float)(x >> 8) * (1.0f / 16777216.0f);
}

/* The storms' flashes' own sequence (never the sky's: they are drawn at the frames' pace). */
static float ic_rnd(void) {
    unsigned x = g_s.ic_rng ? g_s.ic_rng : 0x2545F491u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_s.ic_rng = x;
    return (float)(x >> 8) * (1.0f / 16777216.0f);
}

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

static float sat(float v) {
    return clampf(v, 0.0f, 1.0f);
}

static float smooth(float a, float b, float x) {
    float t = sat((x - a) / (b - a));
    return t * t * (3.0f - 2.0f * t);
}

static float lerpf(float a, float b, float t) {
    return a + (b - a) * t;
}

int sky_dome_on(void) {
    return 0; /* Use track's real SKYBOXI cloud dome instead of plain blue gradient */
}

int sky_light_on(void) {
    return port_on(PORT_SKY_SCENE_LIGHT);
}

int sky_enabled(void) {
    return sky_dome_on() || sky_light_on();
}

float sky_sun_at_camera(void) {
    return g_s.light ? g_s.sun_share : 1.0f;
}

float sky_light_ratio(void) {
    return g_s.light ? g_s.ratio : 1.0f;
}

float sky_day_scale(void) {
    return g_s.light ? g_s.day_scale : 1.0f;
}

void sky_light_parts(float amb_back[3], float *sun_seen, float *area_sun, float *cover, float *wind) {
    int k;
    for (k = 0; k < 3; k++) amb_back[k] = g_s.light && g_s.sun.ok ? g_s.amb_back[k] : 0.0f;
    *sun_seen = g_s.sun_vis;
    *area_sun = g_s.area_vis;
    *cover = g_s.cov;
    *wind = sqrtf(g_s.wind[0] * g_s.wind[0] + g_s.wind[1] * g_s.wind[1]);
}

/* ---- the noise volume (the port's own data) ---- */

static uint32_t hash32(uint32_t x) {
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

static float cell_u(int x, int y, int z, int period, uint32_t salt) {
    x = ((x % period) + period) % period;
    y = ((y % period) + period) % period;
    z = ((z % period) + period) % period;
    return (float)(hash32((uint32_t)(x + 131 * y + 17161 * z) * 2654435761u ^ salt) >> 8) * (1.0f / 16777216.0f);
}

/* Worley's F1 over `cells` cells a period (p in 0..1 of the period), inverted: 1 at a feature point. */
static float worley(float px, float py, float pz, int cells, uint32_t salt) {
    float x = px * (float)cells, y = py * (float)cells, z = pz * (float)cells, best = 9.0f;
    int ix = (int)floorf(x), iy = (int)floorf(y), iz = (int)floorf(z), a, b, c;
    for (c = -1; c <= 1; c++)
        for (b = -1; b <= 1; b++)
            for (a = -1; a <= 1; a++) {
                int cx = ix + a, cy = iy + b, cz = iz + c;
                float fx = (float)cx + cell_u(cx, cy, cz, cells, salt), fy = (float)cy + cell_u(cx, cy, cz, cells, salt ^ 0x51ED270Bu),
                      fz = (float)cz + cell_u(cx, cy, cz, cells, salt ^ 0xA341316Cu);
                float d = (fx - x) * (fx - x) + (fy - y) * (fy - y) + (fz - z) * (fz - z);
                if (d < best) best = d;
            }
    return sat(1.0f - sqrtf(best));
}

static float fade(float t) {
    return t * t * t * (t * (t * 6.0f - 15.0f) + 10.0f);
}

static float grad(int x, int y, int z, int period, float dx, float dy, float dz) {
    float u = cell_u(x, y, z, period, 0x3C6EF372u) * 6.2831853f, v = cell_u(x, y, z, period, 0x1B873593u) * 2.0f - 1.0f;
    float r = sqrtf(1.0f - v * v);
    return r * cosf(u) * dx + r * sinf(u) * dy + v * dz;
}

/* Gradient noise tiling over `period` lattice cells (p in 0..1 of the period), about -1..1. */
static float perlin(float px, float py, float pz, int period) {
    float x = px * (float)period, y = py * (float)period, z = pz * (float)period;
    int ix = (int)floorf(x), iy = (int)floorf(y), iz = (int)floorf(z);
    float fx = x - (float)ix, fy = y - (float)iy, fz = z - (float)iz, u = fade(fx), v = fade(fy), w = fade(fz);
    float n000 = grad(ix, iy, iz, period, fx, fy, fz), n100 = grad(ix + 1, iy, iz, period, fx - 1, fy, fz);
    float n010 = grad(ix, iy + 1, iz, period, fx, fy - 1, fz), n110 = grad(ix + 1, iy + 1, iz, period, fx - 1, fy - 1, fz);
    float n001 = grad(ix, iy, iz + 1, period, fx, fy, fz - 1), n101 = grad(ix + 1, iy, iz + 1, period, fx - 1, fy, fz - 1);
    float n011 = grad(ix, iy + 1, iz + 1, period, fx, fy - 1, fz - 1), n111 = grad(ix + 1, iy + 1, iz + 1, period, fx - 1, fy - 1, fz - 1);
    float a = lerpf(lerpf(n000, n100, u), lerpf(n010, n110, u), v), b = lerpf(lerpf(n001, n101, u), lerpf(n011, n111, u), v);
    return lerpf(a, b, w);
}

static float perlin_fbm(float x, float y, float z, int period, int octaves) {
    float s = 0, a = 1.0f, n = 0;
    int k;
    for (k = 0; k < octaves; k++) {
        s += a * perlin(x, y, z, period << k);
        n += a;
        a *= 0.5f;
    }
    return sat(0.5f + 0.75f * s / n);
}

/* The atlas: R the base shape (Perlin-Worley), G and B Worley at 4/8/16 and 8/16/32 cells a period (shape erosion,
   detail), A Perlin (the weather's map, the moon's seas). Made once, about a quarter of a second. */
static uint8_t *atlas_make(void) {
    uint8_t *a = calloc((size_t)ATLAS * ATLAS_H, 4);
    float *vol;
    int x, y, z, c;
    if (!a) return 0;
    vol = malloc((size_t)NV * NV * NV * 4 * sizeof(float));
    if (!vol) {
        free(a);
        return 0;
    }
    for (z = 0; z < NV; z++)
        for (y = 0; y < NV; y++)
            for (x = 0; x < NV; x++) {
                float px = ((float)x + 0.5f) / NV, py = ((float)y + 0.5f) / NV, pz = ((float)z + 0.5f) / NV;
                float w4 = worley(px, py, pz, 4, 0x1234567u), w8 = worley(px, py, pz, 8, 0x2345678u), w16 = worley(px, py, pz, 16, 0x3456789u);
                float w32 = worley(px, py, pz, 32, 0x456789Au);
                float pf = perlin_fbm(px, py, pz, 4, 4);
                float wf = w4 * 0.625f + w8 * 0.25f + w16 * 0.125f;
                float *v = vol + 4 * ((size_t)x + NV * ((size_t)y + NV * (size_t)z));
                /* Perlin carried by the Worley shape: the billows of the cumulus on a connected body. */
                v[0] = sat(pf * 0.55f + wf * 0.6f - 0.15f);
                v[1] = wf;
                v[2] = w8 * 0.625f + w16 * 0.25f + w32 * 0.125f;
                v[3] = perlin_fbm(px, py, pz, 2, 5);
            }
    {
        /* The spread of A (the fields without a period, sk_field, keep it; the pannus' threshold is read from it). */
        double m = 0, q = 0;
        size_t i, nv = (size_t)NV * NV * NV;
        for (i = 0; i < nv; i++) {
            double x = vol[4 * i + 3];
            m += x;
            q += x * x;
        }
        m /= (double)nv;
        g_s.a_sd = (float)sqrt(fmax(q / (double)nv - m * m, 1e-6));
    }
    for (z = 0; z < NV; z++) {
        int tx = (z % 8) * TILE, ty = (z / 8) * TILE;
        for (y = 0; y < TILE; y++)
            for (x = 0; x < TILE; x++) {
                int vx = (x - 1 + NV) % NV, vy = (y - 1 + NV) % NV;
                const float *v = vol + 4 * ((size_t)vx + NV * ((size_t)vy + NV * (size_t)z));
                uint8_t *o = a + 4 * ((size_t)(tx + x) + (size_t)ATLAS * (size_t)(ty + y));
                for (c = 0; c < 4; c++) o[c] = (uint8_t)lrintf(sat(v[c]) * 255.0f);
            }
    }
    free(vol);
    return a;
}

static void thr_table(void);
static void thr_update(void);
static void lut_fill(uint8_t *a);
static void frame_consts(void);

unsigned sky_noise_tex(void) {
    if (!g_s.tex && !g_s.tex_tried) {
        uint64_t t0 = prof_now();
        g_s.tex_tried = 1;
        if (!g_s.atlas && (g_s.atlas = atlas_make()) != 0) lut_fill(g_s.atlas);
        if (g_s.atlas) {
            thr_table();
            thr_update();
        }
        if (g_s.atlas) {
            GlTex t = gfx_tex_rgba(g_s.atlas, ATLAS, ATLAS_H, 0);
            g_s.tex = t.tex;
        }
        {
            char line[160];
            snprintf(line, sizeof(line), "sky: noise volume %dx%dx%d made in %.0f ms (texture %s)", NV, NV, NV, (double)(prof_now() - t0) / 1000.0,
                     g_s.tex ? "made" : "refused");
            glview_log(line);
        }
    }
    return g_s.tex;
}

/* The atlas read on the processor as the program reads it (bilinear in a slice, linear between two slices). */
static void noise_at(float x, float y, float z, float out[4]) {
    float q[3] = {x, y, z}, fz;
    int k, z0, z1, c;
    for (k = 0; k < 3; k++) q[k] -= floorf(q[k] / NV) * NV;
    z0 = (int)floorf(q[2]);
    fz = q[2] - (float)z0;
    z1 = z0 + 1 >= NV ? 0 : z0 + 1;
    for (c = 0; c < 4; c++) out[c] = 0;
    for (k = 0; k < 2; k++) {
        int zz = k ? z1 : z0, tx = (zz % 8) * TILE, ty = (zz / 8) * TILE;
        float u = q[0] + 1.0f, v = q[1] + 1.0f, w = k ? fz : 1.0f - fz;
        int iu = (int)floorf(u), iv = (int)floorf(v);
        float fu = u - (float)iu, fv = v - (float)iv;
        if (iu > TILE - 2) iu = TILE - 2;
        if (iv > TILE - 2) iv = TILE - 2;
        for (c = 0; c < 4; c++) {
            const uint8_t *p = g_s.atlas + 4 * ((size_t)(tx + iu) + (size_t)ATLAS * (size_t)(ty + iv)) + c;
            float a = lerpf((float)p[0], (float)p[4], fu), b = lerpf((float)p[4 * ATLAS], (float)p[4 * ATLAS + 4], fu);
            out[c] += w * lerpf(a, b, fv) * (1.0f / 255.0f);
        }
    }
}

/* ---- the clouds' weather map (~Sky Cloud Map; docs/PORTING.md "The clouds' weather map (port choice)") ----
   A map of the weather under the low layer, made once a run from the port's own noise (tiling every MAP_SPAN, so the
   wind carries it without a seam): R the coverage's spread (clear spells of 10 to 40 km, clusters of about 7 km,
   equalised: a uniform share 0..1), G the cells' strength (taller, more convective clouds where high; equalised), B and
   A a warp of the volume's reads (each about 0.5, up to MAP_WARP either way, over 7 to 14 km). The program reads it
   once a point (sk_warp, at the point before the warp) and takes the volume at the warped point; so does the processor
   (map_at). */
#define MAP_N 256
#define MAP_SPAN 81920.0f       /* 320 m a texel */
#define MAP_WARP 2500.0f        /* the warp's reach either way (m) */
#define MAP_KIND 0.5f           /* the cells' strength's spread of the kind (either way: half of it) */
#define MAP_SPREAD 1.25f        /* the weather's spread of the coverage over the map against the volume's own */
#define MAP_SCALE 1.6f          /* the volume's scale against its own without the map */

static int g_map_on = -1;
static uint8_t *g_map;
static unsigned g_map_tex;
static int g_map_tried;

int sky_cloud_map_on(void) {
    if (g_map_on < 0) g_map_on = port_on(PORT_SKY_CLOUD_MAP) ? 1 : 0;
    return g_map_on;
}

static int cmp_rank(const void *a, const void *b) {
    float x = ((const float *)a)[0], y = ((const float *)b)[0];
    return x < y ? -1 : x > y;
}

/* A field brought to a uniform share 0..1 by its rank (pairs value, index). */
static void map_equalise(float *pairs, float *out, int n) {
    int i;
    qsort(pairs, (size_t)n, 2 * sizeof(float), cmp_rank);
    for (i = 0; i < n; i++) out[(int)pairs[2 * i + 1]] = (float)i / (float)(n - 1);
}

static uint8_t *map_make(void) {
    const int n = MAP_N * MAP_N;
    float *r = malloc(sizeof(float) * (size_t)n), *g = malloc(sizeof(float) * (size_t)n), *pr = malloc(sizeof(float) * 2 * (size_t)n),
          *pg = malloc(sizeof(float) * 2 * (size_t)n);
    uint8_t *m = malloc((size_t)n * 4);
    int x, y, i;
    if (!r || !g || !pr || !pg || !m) {
        free(r), free(g), free(pr), free(pg), free(m);
        return 0;
    }
    for (y = 0; y < MAP_N; y++)
        for (x = 0; x < MAP_N; x++) {
            float px = ((float)x + 0.5f) / MAP_N, py = ((float)y + 0.5f) / MAP_N, c, s, wx, wz;
            i = y * MAP_N + x;
            /* the coverage: spells (periods of 2 to 8 lattice cells over the map: 41 to 10 km), clusters (Worley's
               cells, 12 over the map), a little of the finer octaves */
            c = 0.30f * perlin(px, py, 0.13f, 2) + 0.40f * perlin(px, py, 0.29f, 4) + 0.30f * perlin(px, py, 0.41f, 8) +
                0.18f * perlin(px, py, 0.57f, 16) + 0.30f * worley(px, py, 0.5f, 12, 0x6A09E667u);
            /* the cells' strength: its own octaves */
            s = 0.45f * perlin(px, py, 0.83f, 4) + 0.35f * perlin(px, py, 0.19f, 8) + 0.25f * perlin(px, py, 0.67f, 16);
            /* the warp: two smooth fields of periods 6 and 12 over the map (14 and 7 km) */
            wx = 0.7f * perlin(px, py, 0.33f, 6) + 0.3f * perlin(px, py, 0.91f, 12);
            wz = 0.7f * perlin(px, py, 0.66f, 6) + 0.3f * perlin(px, py, 0.07f, 12);
            pr[2 * i] = c, pr[2 * i + 1] = (float)i;
            pg[2 * i] = s, pg[2 * i + 1] = (float)i;
            m[4 * i + 2] = (uint8_t)lrintf(sat(0.5f + wx * 0.9f) * 255.0f);
            m[4 * i + 3] = (uint8_t)lrintf(sat(0.5f + wz * 0.9f) * 255.0f);
        }
    map_equalise(pr, r, n);
    map_equalise(pg, g, n);
    for (i = 0; i < n; i++) {
        m[4 * i] = (uint8_t)lrintf(r[i] * 255.0f);
        m[4 * i + 1] = (uint8_t)lrintf(g[i] * 255.0f);
    }
    free(r), free(g), free(pr), free(pg);
    return m;
}

unsigned sky_cloud_map_tex(void) {
    if (!sky_cloud_map_on()) return 0;
    if (!g_map_tried) {
        uint64_t t0 = prof_now();
        char line[160];
        g_map_tried = 1;
        if (!g_map) g_map = map_make();
        if (g_map) {
            GlTex t = gfx_tex_rgba(g_map, MAP_N, MAP_N, 1);
            g_map_tex = t.tex;
        }
        snprintf(line, sizeof(line), "sky: the clouds' weather map %d x %d over %.0f km made in %.0f ms (~Sky Cloud Map, texture %s)", MAP_N, MAP_N,
                 (double)MAP_SPAN / 1000.0, (double)(prof_now() - t0) / 1000.0, g_map_tex ? "made" : "refused");
        glview_log(line);
    }
    return g_map_tex;
}

/* The map at a world point (x, z), bilinear and repeating as the program reads it: 0..1 each. */
static void map_at(float x, float z, float out[4]) {
    float u = x / MAP_SPAN * MAP_N - 0.5f, v = z / MAP_SPAN * MAP_N - 0.5f, fu, fv;
    int iu, iv, c, k;
    u -= floorf(u / MAP_N) * MAP_N;
    v -= floorf(v / MAP_N) * MAP_N;
    iu = (int)floorf(u), iv = (int)floorf(v);
    fu = u - (float)iu, fv = v - (float)iv;
    for (c = 0; c < 4; c++) {
        float t[4];
        for (k = 0; k < 4; k++) {
            int a = (iu + (k & 1)) % MAP_N, b = (iv + (k >> 1)) % MAP_N;
            t[k] = (float)g_map[4 * (b * MAP_N + a) + c] * (1.0f / 255.0f);
        }
        out[c] = lerpf(lerpf(t[0], t[1], fu), lerpf(t[2], t[3], fu), fv);
    }
}

/* The warp of a world point by the map read there (sk_warp): w moved in x and z, m the map. */
static void map_warp(float w[3], float m[4]) {
    map_at(w[0], w[2], m);
    w[0] += (m[2] - 0.5f) * MAP_WARP * 2.0f;
    w[2] += (m[3] - 0.5f) * MAP_WARP * 2.0f;
}

/* ---- the weather as clouds (the port's design) ---- */

/* The block's cloud rows from the smoothed coverage / kind / darkness: the layer's base and top, the extinction, the
   scales. Shared by the program's block and the processor's march. */
typedef struct CloudShape {
    float cov, kind, dark, sigma, base, top, var, detail;
    float s_base, s_map, s_detail, anvil;
} CloudShape;

static void cloud_shape_base(CloudShape *c) {
    float k = g_s.kind;
    c->cov = g_s.cov;
    c->kind = k;
    c->dark = g_s.dark;
    c->sigma = 0.060f * (1.0f + 1.0f * g_s.dark);
    c->anvil = 0.0f;
    if (g_s.variety) {
        /* The session's regime (~Sky Variety): its base and thickness, the spread and scale of its weather's map, its
           erosion; a rain's deck still hangs a little lower. */
        const SkyRegime *r = &g_s.cur;
        c->base = r->base * (1.0f - 0.2f * g_s.rain);
        c->top = c->base + r->thick;
        c->var = r->var * (1.0f - smooth(0.85f, 1.0f, c->cov));
        c->detail = r->detail;
        c->s_base = (float)NV / (7200.0f * r->size);
        c->s_map = (float)NV / (48000.0f * r->map);
        c->s_detail = (float)NV / (1600.0f * r->size);
        c->anvil = r->anvil;
        return;
    }
    if (k < 0.5f) {
        c->base = lerpf(700.0f, 1400.0f, k * 2.0f);
        c->top = lerpf(2300.0f, 3600.0f, k * 2.0f);
    } else {
        c->base = lerpf(1400.0f, 900.0f, (k - 0.5f) * 2.0f);
        c->top = lerpf(3600.0f, 7500.0f, (k - 0.5f) * 2.0f);
    }
    /* The coverage varies over the map (the weather's map: clear spells and darker patches), less when overcast. */
    /* The session's layer a little lower or higher, its clouds larger or smaller (sky_session); a rain's deck hangs
       lower (a third lower in a downpour). */
    c->base *= g_s.var_base * (1.0f - 0.35f * g_s.rain);
    c->top *= g_s.var_base;
    c->var = 0.45f * (1.0f - smooth(0.75f, 1.0f, c->cov));
    c->detail = 0.35f;
    c->s_base = (float)NV / (7200.0f * g_s.var_size);
    c->s_map = (float)NV / 48000.0f;
    c->s_detail = (float)NV / (1600.0f * g_s.var_size);
}

/* The shape of the moment; with ~Sky Cloud Map the volume read MAP_SCALE times smaller (the map holds the clouds' layout
   now: more clouds, each as tall and narrower, a cumulus about as wide as it is tall). */
static void cloud_shape(CloudShape *c) {
    cloud_shape_base(c);
    if (g_map_on > 0) c->s_base *= MAP_SCALE;
}

static float hgrad(float h, float kind, float anvil) {
    float st = sat(h / 0.1f) * sat((0.3f - h) / 0.1f + 0.0f);
    /* (~Sky Cloud Map: the cumulus's base flat, full 6 % above the layer's base, its top rounded over its last 30 %) */
    float cu = g_map_on > 0 ? sat(h / 0.06f) * sat((0.65f - h) / 0.3f) : sat(h / 0.25f) * sat((0.65f - h) / 0.25f);
    /* The cumulonimbus; with an anvil (~Sky Variety) its top flattened and spread: the shape raised over its last
       third, cut sharply at the top. */
    float cb = sat(h / 0.1f) * sat((1.0f - h) / lerpf(0.3f, 0.06f, anvil)) * (1.0f + 0.9f * anvil * smooth(0.68f, 0.86f, h));
    float a = sat(kind * 2.0f), b = sat(kind * 2.0f - 1.0f);
    /* Brought back to 0..1 by its highest value (the anvil's raise, 1.9 at the most): the cut (cloud_at, sk_cloud)
       takes the shape's excess over its threshold as a share of the room left above it up to 1. Above 1 the
       thresholds of the lower coverages passed 1 and that share changed sign: under a storm the sky's columns filled
       whole where the shape is empty, emptied where it is dense, a clear band and its sparkles where the threshold
       crossed 1 (the user's report, 25 November 2026: "the sky clears as the storm comes"). */
    return lerpf(lerpf(st, cu, a), cb, b) / (1.0f + 0.9f * anvil * b);
}

/* The volume's base shape at a world point w (wind applied), before the height profile; *hp the height h (0..1 in the
   layer) where the profile is read: the layer's base and top uneven (its Perlin: a deck hangs lower in places). The
   volume is read turned 28 degrees (sk_rb; its detail -47 degrees, sk_erode: their tiles share no axis) and, with
   ~Sky Cloud Map, shifted along its height by the map's warp (ys voxels: two tiles side by side read other slices). */
#define VOL_YSHIFT 32.0f /* the shift's reach (voxels) for the map's warp fields' sum about 0 (each 0..1) */
static float shape_base_u(const CloudShape *s, const float w[3], float h, float uneven, float ys, float *hp) {
    float n[4], fbm, x = w[0] * 0.88295f - w[2] * 0.46947f, z = w[0] * 0.46947f + w[2] * 0.88295f;
    noise_at(x * s->s_base, w[1] * s->s_base + ys, z * s->s_base, n);
    fbm = n[1] * 0.625f + n[2] * 0.25f + n[3] * 0.125f;
    *hp = sat(h - (n[3] - 0.5f) * uneven);
    return sat((n[0] - (fbm - 1.0f)) / (2.0f - fbm));
}

static float shape_base(const CloudShape *s, const float w[3], float h, float *hp) {
    return shape_base_u(s, w, h, 0.3f, 0.0f, hp);
}

/* ~Sky Cloud Map: the kind at a point of the map (its cells' strength about the weather's), the height it is read at
   (the layer's profile stretched: up to 1.3 times taller, down to 0.7), the base's unevenness (within 3 % for a cumulus,
   the stratus's and the storm's 15 %). The program's sk_shape. */
static float map_kind(float kind, const float m[4]) {
    return sat(kind + (m[1] - 0.5f) * MAP_KIND);
}

static float map_uneven(float k) {
    return lerpf(0.3f, 0.06f, sat(1.0f - fabsf(k * 2.0f - 1.0f) * 2.0f));
}

/* The shape before its threshold: the volume's base shape carried by the height profile of the kind at h. */
static float shape_at(const CloudShape *s, const float w[3], float h, float kind) {
    float hp, base = shape_base(s, w, h, &hp);
    return base * hgrad(hp, kind, s->anvil);
}

/* The threshold the shape must pass for a coverage (the program's sk_thr): between the five of the kind and the anvil
   of the moment (thr_update), the shares 0, 1/4, 1/2, 3/4 and 1 of the sky's columns covered. */
static float thr_of(float cov) {
    float x = sat(cov) * 4.0f;
    int i = (int)x;
    if (i >= 4) return g_s.thr[4];
    return lerpf(g_s.thr[i], g_s.thr[i + 1], x - (float)i);
}

/* The cloud's density (0..1) at a world point w (wind applied) and height h in the layer, without the detail. */
static float cloud_at(const CloudShape *s, const float w0[3], float h) {
    float m[4], base, cov, thr, hb = h * (s->top - s->base), w[3];
    if (!g_s.atlas || h <= 0.0f || h >= 1.0f) return 0;
    /* the layer's lean (the program's sk_world) */
    w[0] = w0[0] - g_s.shear[0] * hb * hb;
    w[1] = w0[1];
    w[2] = w0[2] - g_s.shear[1] * hb * hb;
    if (g_map_on > 0 && g_map) {
        /* ~Sky Cloud Map (the program's sk_world, sk_shape, sk_thrat) */
        float ww[3] = {w[0], w[1], w[2]}, k, hp;
        map_warp(ww, m);
        k = map_kind(s->kind, m);
        base = shape_base_u(s, ww, h / lerpf(0.7f, 1.3f, m[1]), map_uneven(k), (m[2] + m[3] - 1.0f) * VOL_YSHIFT, &hp) * hgrad(hp, k, s->anvil);
        cov = sat(s->cov + (m[0] - 0.5f) * s->var * 2.0f * MAP_SPREAD);
        thr = thr_of(cov);
        return sat((base - thr) / fmaxf(1.0f - thr, 1e-3f));
    }
    base = shape_at(s, w, h, s->kind);
    noise_at((w[0] * 0.45399f - w[2] * 0.89101f) * s->s_map, (w[0] * 0.89101f + w[2] * 0.45399f) * s->s_map, 31.5f, m);
    cov = sat(s->cov + (m[3] - 0.5f) * s->var * 2.0f);
    thr = thr_of(cov);
    return sat((base - thr) / fmaxf(1.0f - thr, 1e-3f));
}

static int cmp_float(const void *a, const void *b) {
    float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y;
}

/* The coverage's thresholds, measured on the volume: each column's highest shape value over its height (the kind's
   profile), sorted; the threshold of a coverage c leaves the share c of the columns over it. They depend on the kind
   and the anvil (the profile) only: measured once a run for the kinds 0, 1/16 .. 1 and the anvils 0, 1/2 and 1 (an
   anvil acts above the kind 1/2 only) on the volume read at the clouds' size 1 (the share of the columns over a
   threshold is the volume's, whatever the scale it is seen at), then read between them every frame (thr_update): the
   cut follows the kind and the anvil continuously. (They were measured again at once whenever the kind had moved by
   0.04 or the clouds' size by 5 %, and the clouds' shapes jumped from a frame to the next as the weather changed: the
   user's report, 25 November 2026.) */
#define THR_KINDS 17
#define THR_ANVILS 3
#define THR_COLS 40
#define THR_H 16
static float g_thr_tab[THR_ANVILS][THR_KINDS][5];
static int g_thr_made;

static void thr_measure(const float *col, float kind, float anvil, float *v, float out[5]) {
    int c, k;
    for (c = 0; c < THR_COLS * THR_COLS; c++) {
        const float *p = col + (size_t)c * THR_H * 2;
        float best = 0;
        for (k = 0; k < THR_H; k++) {
            float x = p[2 * k] * hgrad(p[2 * k + 1], kind, anvil);
            if (x > best) best = x;
        }
        v[c] = best;
    }
    qsort(v, THR_COLS * THR_COLS, sizeof(float), cmp_float);
    for (k = 0; k <= 4; k++) out[k] = v[(int)((1.0f - (float)k / 4.0f) * (float)(THR_COLS * THR_COLS - 1))];
    /* Nothing passes at the coverage 0 (the shape is at most 1); everything that holds a cloud at 1. */
    out[0] = fminf(out[0] + 0.01f, 1.0f);
    out[4] = 0.0f;
}

static void thr_table(void) {
    CloudShape s;
    float *col, *v;
    uint64_t t0 = prof_now();
    int i, j, k, a;
    if (g_thr_made || !g_s.atlas) return;
    (void)sky_cloud_map_on(); /* (the cumulus's profile, hgrad) */
    col = malloc(sizeof(float) * THR_COLS * THR_COLS * THR_H * 2);
    v = malloc(sizeof(float) * THR_COLS * THR_COLS);
    if (!col || !v) {
        free(col);
        free(v);
        return;
    }
    memset(&s, 0, sizeof(s));
    s.s_base = (float)NV / 7200.0f;
    for (i = 0; i < THR_COLS; i++)
        for (j = 0; j < THR_COLS; j++)
            for (k = 0; k < THR_H; k++) {
                float h = ((float)k + 0.5f) / (float)THR_H, w[3] = {(float)i * 613.0f, 1400.0f + h * 2200.0f, (float)j * 587.0f};
                float *p = col + ((size_t)(i * THR_COLS + j) * THR_H + (size_t)k) * 2;
                p[0] = shape_base(&s, w, h, &p[1]);
            }
    for (a = 0; a < THR_ANVILS; a++)
        for (k = 0; k < THR_KINDS; k++) {
            float kind = (float)k / (float)(THR_KINDS - 1);
            if (a > 0 && kind <= 0.5f) memcpy(g_thr_tab[a][k], g_thr_tab[0][k], sizeof(g_thr_tab[a][k]));
            else thr_measure(col, kind, (float)a / (float)(THR_ANVILS - 1), v, g_thr_tab[a][k]);
        }
    free(col);
    free(v);
    g_thr_made = 1;
    {
        char line[160];
        snprintf(line, sizeof(line), "sky: the coverage's thresholds measured for %d kinds and %d anvils in %.1f ms", THR_KINDS, THR_ANVILS,
                 (double)(prof_now() - t0) / 1000.0);
        glview_log(line);
    }
}

/* The thresholds of the kind and the anvil of the moment, read between the measured ones. */
static void thr_update(void) {
    CloudShape cs;
    float x, y;
    int i, j, k;
    if (!g_thr_made) return;
    cloud_shape(&cs);
    x = sat(cs.kind) * (float)(THR_KINDS - 1);
    y = sat(cs.anvil) * (float)(THR_ANVILS - 1);
    i = (int)x;
    j = (int)y;
    if (i > THR_KINDS - 2) i = THR_KINDS - 2;
    if (j > THR_ANVILS - 2) j = THR_ANVILS - 2;
    x -= (float)i;
    y -= (float)j;
    for (k = 0; k < 5; k++)
        g_s.thr[k] = lerpf(lerpf(g_thr_tab[j][i][k], g_thr_tab[j][i + 1][k], x), lerpf(g_thr_tab[j + 1][i][k], g_thr_tab[j + 1][i + 1][k], x), y);
}

/* ---- the middle and high layers (~Sky Variety; the port's design) ----
   Two thin layers drawn as surfaces at their heights: the middle one an altostratus veil (the volume's Perlin, a period
   of 9 km) or an altocumulus field (its Worley cells, about 200 to 400 m, gathered in patches), the high one cirrus
   (its Perlin stretched along the high wind up to five times, its streaks bent into hooks by a slower warp). The same
   functions in the program (sk_midf, sk_highf). */

#define MID_SPAN 9000.0f
#define HIGH_SPAN 12000.0f

static void mid_field(float x, float z, float out[2]) {
    float a[4], b[4], s = (float)NV / MID_SPAN;
    noise_at(x * s, z * s, 5.5f, a);
    noise_at(x * s * 3.1f + 17.0f, z * s * 3.1f + 17.0f, 9.5f, b);
    out[0] = a[3] * 0.7f + b[3] * 0.3f;
    out[1] = b[2] * (0.45f + 1.1f * a[3]);
}

static float high_field(float x, float z, float streak) {
    float u = x * g_s.hdir[0] + z * g_s.hdir[1], v = -x * g_s.hdir[1] + z * g_s.hdir[0], s = (float)NV / HIGH_SPAN, st = lerpf(1.0f, 0.2f, streak);
    float w[4], n1[4], n2[4];
    noise_at(u * s * 0.25f, v * s * 0.6f, 3.5f, w);
    v += (w[3] - 0.5f) * 2500.0f;
    noise_at(u * s * st, v * s, 21.5f, n1);
    noise_at(u * s * st * 2.3f + 11.0f, v * s * 3.7f, 27.5f, n2);
    return n1[3] * 0.6f + n2[3] * 0.4f;
}

/* ---- the middle and high layers remade (~Sky Cloud Layers; docs/PORTING.md "The middle and high layers remade (port
   choice)") ----
   The same fields as the program's (k_layer_funcs), read once a run with the programs. The middle layer: its veil from
   two octaves of the volume's Perlin (9 and 3.7 km, turned 35 and 116 degrees), its cells the greater of two Worley
   fields (about 360 and 520 m, the second turned 67 degrees) in patches of 7.3 km; the high layer's cirrus three
   octaves along the high wind (the third its fibres), the second and third turned 9 and -6 degrees from the first:
   octaves whose periods and angles share no multiple, so no tile repeats. */
static int g_lay = -1;
static float q2d_of(const float q[4], float cov);

int sky_cloud_layers_on(void) {
    if (g_lay < 0) g_lay = port_on(PORT_SKY_CLOUD_LAYERS) ? 1 : 0;
    return g_lay;
}

static void lrot(float x, float z, float c, float s, float out[2]) {
    out[0] = x * c - z * s;
    out[1] = x * s + z * c;
}

static float lay_veil(float x, float z) {
    float s = (float)NV / MID_SPAN, r[2], a[4], b[4];
    lrot(x, z, 0.8196f, 0.5729f, r);
    noise_at(r[0] * s, r[1] * s, 5.5f, a);
    lrot(x, z, -0.4447f, 0.8957f, r);
    noise_at(r[0] * (s * 2.43f) + 17.0f, r[1] * (s * 2.43f) + 17.0f, 9.5f, b);
    return a[3] * 0.62f + b[3] * 0.38f;
}

static float lay_patch(float x, float z) {
    float s = (float)NV / 7300.0f, r[2], a[4];
    lrot(x, z, 0.9323f, -0.3616f, r);
    noise_at(r[0] * s, r[1] * s, 47.5f, a);
    return a[3];
}

static float lay_cells(float x, float z, float p) {
    float s = (float)NV / MID_SPAN, r[2], a[4], b[4];
    lrot(x, z, 0.61566f, 0.78801f, r);
    noise_at(r[0] * (s * 3.1f), r[1] * (s * 3.1f), 9.5f, a);
    lrot(x, z, 0.3902f, 0.9208f, r);
    noise_at(r[0] * (s * 2.17f) + 29.0f, r[1] * (s * 2.17f) + 29.0f, 37.5f, b);
    return fmaxf(a[2], b[2] * 0.93f) * (0.45f + 1.1f * p);
}

static float lay_cirrus(float x, float z, float streak, float *fibres) {
    float u = x * g_s.hdir[0] + z * g_s.hdir[1], v = -x * g_s.hdir[1] + z * g_s.hdir[0], s = (float)NV / HIGH_SPAN, st = lerpf(1.0f, 0.2f, streak);
    float w[4], n1[4], n2[4], n3[4], q[2];
    noise_at(u * s * 0.25f, v * s * 0.6f, 3.5f, w);
    v += (w[3] - 0.5f) * 2500.0f;
    noise_at(u * s * st, v * s, 21.5f, n1);
    lrot(u, v, 0.9872f, 0.1593f, q);
    noise_at(q[0] * s * st * 2.3f + 11.0f, q[1] * s * 3.7f, 27.5f, n2);
    lrot(u, v, 0.9940f, -0.1094f, q);
    noise_at(q[0] * s * st * 3.7f + 5.0f, q[1] * s * 9.3f, 55.5f, n3);
    if (fibres) *fibres = n3[3];
    return n1[3] * 0.5f + n2[3] * 0.32f + n3[3] * 0.18f;
}

/* The share of the middle layer's thickness its three samples find full at a density d (sk_lprof: a veil fills it
   from d 0.5, a cell is a lens, thicker where denser). */
static float lay_occ(float d, float kind) {
    float hw = lerpf(sat(d * 2.0f), powf(fmaxf(d, 0.0f), 0.6f), kind);
    return (2.0f * smooth(0.0f, 0.22f, hw - 0.6667f) + smooth(0.0f, 0.22f, hw)) / 3.0f;
}

/* The layers' optical depth across them straight up at a world point (their winds applied): the warp and the coverage
   of the weather's map (the regime's spread by its share, less toward a full cover; its cells' strength 0.8 to 1.25
   times the depth), the fields' threshold. */
static float mid_tau(float x, float z) {
    const SkyRegime *r = &g_s.cur;
    float m[4] = {0.5f, 0.5f, 0.5f, 0.5f}, w[3] = {x, 0.0f, z}, cov, tv, tc, d;
    if (!g_s.atlas || r->mid_cov < 0.002f) return 0;
    if (g_map_on > 0 && g_map) map_warp(w, m);
    cov = sat(r->mid_cov + (m[0] - 0.5f) * 1.1f * (1.0f - smooth(0.75f, 1.0f, r->mid_cov)));
    tv = q2d_of(g_s.q2d[0], cov);
    tc = q2d_of(g_s.q2d[1], cov);
    d = lerpf(smooth(tv - 0.1f, tv + 0.1f, lay_veil(w[0], w[2])), smooth(tc - 0.06f, tc + 0.06f, lay_cells(w[0], w[2], lay_patch(w[0], w[2]))),
              r->mid_kind);
    return lerpf(2.6f, 6.0f, r->mid_kind) * r->mid_op * lerpf(0.8f, 1.25f, m[1]) * d * lay_occ(d, r->mid_kind);
}

static float high_tau(float x, float z) {
    const SkyRegime *r = &g_s.cur;
    float m[4] = {0.5f, 0.5f, 0.5f, 0.5f}, w[3] = {x, 0.0f, z}, cov, t, f;
    if (!g_s.atlas || r->hi_cov < 0.002f) return 0;
    if (g_map_on > 0 && g_map) map_warp(w, m);
    cov = fminf(sat(r->hi_cov + (m[0] - 0.5f) * 0.7f * (1.0f - smooth(0.8f, 1.0f, r->hi_cov))), fmaxf(r->hi_cov, 0.85f));
    t = q2d_of(g_s.q2d[2], cov);
    return 0.45f * r->hi_op * lerpf(0.75f, 1.3f, m[1]) * smooth(t - 0.04f, t + 0.12f, lay_cirrus(w[0], w[2], r->hi_streak, &f)) *
           (0.45f + 0.55f * smooth(0.3f, 0.7f, f));
}

/* The threshold of a 2D layer for a coverage: between the quantiles measured at the session's start (1/4 .. 1). */
static float q2d_of(const float q[4], float cov) {
    float x = sat(cov) * 4.0f;
    if (x < 1.0f) return lerpf(1.02f, q[0], x);
    if (x < 2.0f) return lerpf(q[0], q[1], x - 1.0f);
    if (x < 3.0f) return lerpf(q[1], q[2], x - 2.0f);
    return lerpf(q[2], q[3], x - 3.0f);
}

/* The density (0..1) of the middle and high layers at a world point (their winds applied). */
static float mid_density(float x, float z) {
    const SkyRegime *r = &g_s.cur;
    float f[2], tv, tc;
    if (!g_s.atlas || r->mid_cov < 0.002f) return 0;
    if (g_map_on > 0 && g_map) {
        float w[3] = {x, 0.0f, z}, m[4];
        map_warp(w, m);
        x = w[0], z = w[2];
    }
    mid_field(x, z, f);
    tv = q2d_of(g_s.q2d[0], r->mid_cov);
    tc = q2d_of(g_s.q2d[1], r->mid_cov);
    return lerpf(smooth(tv - 0.08f, tv + 0.08f, f[0]), smooth(tc - 0.05f, tc + 0.05f, f[1]), r->mid_kind);
}

static float high_density(float x, float z) {
    const SkyRegime *r = &g_s.cur;
    float t;
    if (!g_s.atlas || r->hi_cov < 0.002f) return 0;
    t = q2d_of(g_s.q2d[2], r->hi_cov);
    return smooth(t - 0.04f, t + 0.12f, high_field(x, z, r->hi_streak));
}

/* The 2D layers' quantiles, once a session (their fields are fixed: the high one turns with the session's wind). */
static void quantiles_2d(void) {
    enum { N = 48 };
    static float v[3][N * N];
    int i, j, k;
    if (!g_s.atlas) return;
    for (i = 0; i < N; i++)
        for (j = 0; j < N; j++) {
            float f[2], x = (float)i * 731.0f, z = (float)j * 677.0f;
            if (sky_cloud_layers_on()) {
                /* ~Sky Cloud Layers: the fields remade */
                v[0][i * N + j] = lay_veil(x, z);
                v[1][i * N + j] = lay_cells(x, z, lay_patch(x, z));
                v[2][i * N + j] = lay_cirrus(x * 1.9f, z * 1.7f, 1.0f, 0);
                continue;
            }
            mid_field(x, z, f);
            v[0][i * N + j] = f[0];
            v[1][i * N + j] = f[1];
            v[2][i * N + j] = high_field(x * 1.9f, z * 1.7f, 1.0f);
        }
    for (k = 0; k < 3; k++) {
        qsort(v[k], N * N, sizeof(float), cmp_float);
        for (j = 0; j < 4; j++) g_s.q2d[k][j] = v[k][(int)((1.0f - (float)(j + 1) / 4.0f) * (float)(N * N - 1))];
    }
}

/* ---- the atmosphere on the processor (the scene's light) ---- */

static int sphere(const float o[3], const float d[3], float r, float t[2]) {
    float b = o[0] * d[0] + o[1] * d[1] + o[2] * d[2], c = o[0] * o[0] + o[1] * o[1] + o[2] * o[2] - r * r, h = b * b - c;
    if (h < 0) return 0;
    h = sqrtf(h);
    t[0] = -b - h;
    t[1] = -b + h;
    return 1;
}

/* The sky's effects over the world's picture (~Sky Haze, ~Sun Shafts, ~Lens Flare, ~Auto Exposure, ~Sky Grading;
   sky_post_frame): their choices, read once a run; the lens's ghosts, worked out once; the clock of the eye's
   adaptation. */
static struct {
    int asked, haze, shafts, flare, expo, grade;
    int gcurve, gsat, gsun, bloom, glare, glight; /* the colour grading's choices (grade.c): ~Grade Curve's value,
                                                     ~Grade Saturation, ~Grade Sun, ~Bloom, ~Glare, ~Grade Light
                                                     Colour */
    int ghosts;
    float ghost[GFX_POST_GHOSTS][4];
    uint64_t t_prev;
    int said, said_grade, said_light;
} g_post;

static void post_ask(void) {
    if (g_post.asked) return;
    g_post.asked = 1;
    g_post.haze = port_on(PORT_SKY_HAZE);
    g_post.shafts = g_post.haze && port_on(PORT_SUN_SHAFTS);
    g_post.flare = port_on(PORT_LENS_FLARE);
    g_post.expo = port_on(PORT_AUTO_EXPOSURE);
    g_post.grade = port_on(PORT_SKY_GRADING);
    g_post.gcurve = (int)(port_value(PORT_GRADE_CURVE) + 0.5f);
    if (g_post.gcurve < 0) g_post.gcurve = 0;
    g_post.gsat = port_on(PORT_GRADE_SATURATION);
    g_post.gsun = port_on(PORT_GRADE_SUN);
    g_post.bloom = port_on(PORT_BLOOM);
    g_post.glare = port_on(PORT_GLARE);
    g_post.glight = port_on(PORT_GRADE_LIGHT_COLOUR);
}

static int post_on(const int *which) {
    post_ask();
    return *which;
}

static void dens3(float hgt, float out[3]) {
    out[0] = expf(-hgt / 8000.0f);
    out[1] = expf(-hgt / 1200.0f);
    out[2] = fmaxf(0.0f, 1.0f - fabsf(hgt - 25000.0f) / 15000.0f);
}

static void ext(const float od[3], float out[3]) {
    int k;
    for (k = 0; k < 3; k++) out[k] = k_br[k] * od[0] + k_em * od[1] + k_bo[k] * od[2];
}

/* The air's transmittance from a point (planet frame) toward a light; 0 behind the planet. */
static void sunlight(const float p[3], const float L[3], float out[3]) {
    float t[2], od[3] = {0, 0, 0}, e[3], ds;
    int j, k;
    if (sphere(p, L, RE, t) && t[0] > 0) {
        out[0] = out[1] = out[2] = 0;
        return;
    }
    if (!sphere(p, L, RA, t)) {
        /* Outside the air, looking past it. */
        out[0] = out[1] = out[2] = 1.0f;
        return;
    }
    ds = t[1] / 8.0f;
    for (j = 0; j < 8; j++) {
        float q[3], d[3];
        for (k = 0; k < 3; k++) q[k] = p[k] + L[k] * ds * ((float)j + 0.5f);
        dens3(sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]) - RE, d);
        for (k = 0; k < 3; k++) od[k] += d[k] * ds;
    }
    ext(od, e);
    for (k = 0; k < 3; k++) out[k] = expf(-e[k]);
}

/* ---- the sky's multiple scattering (~Sky Haze; S. Hillaire, "A Scalable and Production Ready Sky and Atmosphere
   Rendering Technique", EGSR 2020, its section 5.5) ----
   The light the air scatters twice and more, summed as Hillaire sums it: at a height h with the sun at the cosine mu
   from the local zenith, the second order L2 (the sun's light through the air to every point about, scattered there
   once with an isotropic phase toward h, the ground's light a Lambertian ALBEDO) and the share fms of an isotropic light
   the air about gives back (the orders after it: the geometric series 1 / (1 - fms)); Psi = L2 / (1 - fms) per unit
   of the sun's light, each point of the sky's march adding sigma_s Psi (the program's sk_atmo; atmo here). A table of
   MS_N heights (0 to 60 km, by the root) x MS_N cosines (-1 to 1) for MS_HAZES hazes (1, 2, 4, 8 times sky.c's light
   haze: the weather's between them by its log), made once with the atlas (MS_DIRS directions of a Fibonacci sphere,
   MS_STEPS steps each) into its free corner: columns 128 + 32 k, rows LUT_Y to LUT_Y + 31, the root of Psi / g_ms_max.
   The ground's albedo: grass and asphalt's 0.15 (they reflect about 0.1 to 0.25). */
#define MS_N 32
#define MS_HAZES 4
#define MS_DIRS 32
#define MS_STEPS 16
#define MS_ALBEDO 0.15f
static float g_ms[MS_HAZES][MS_N][MS_N][3];
static float g_ms_max;
static int g_ms_ok;
static float g_trl[64][128][3]; /* lut_fill's transmittance in floats */
static void ms_at(float hz, float h, float mu, float out[3]);

/* The sky's radiance along d from altitude alt, lit by L at intensity I (the program's sk_atmo). */
static void atmo(const float d[3], const float L[3], float I, float alt, float out[3]) {
    float o[3] = {0, RE + alt, 0}, t[2], tmax, ds, mu, pr, pm, g = 0.76f, od[3] = {0, 0, 0}, sr[3] = {0, 0, 0}, sm[3] = {0, 0, 0};
    float ms[3] = {0, 0, 0};
    int i, k, msk = g_ms_ok && post_on(&g_post.haze);
    if (!sphere(o, d, RA, t)) {
        out[0] = out[1] = out[2] = 0;
        return;
    }
    tmax = t[1];
    if (sphere(o, d, RE, t) && t[0] > 0) tmax = t[0];
    ds = tmax / 12.0f;
    mu = d[0] * L[0] + d[1] * L[1] + d[2] * L[2];
    pr = 0.0596831f * (1.0f + mu * mu);
    pm = 0.1193662f * (1.0f - g * g) * (1.0f + mu * mu) / ((2.0f + g * g) * powf(fmaxf(1.0f + g * g - 2.0f * g * mu, 1e-4f), 1.5f));
    for (i = 0; i < 12; i++) {
        float p[3], dn[3], e[3], tl[3];
        for (k = 0; k < 3; k++) p[k] = o[k] + d[k] * ds * ((float)i + 0.5f);
        dens3(sqrtf(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]) - RE, dn);
        for (k = 0; k < 3; k++) od[k] += dn[k] * ds * 0.5f;
        ext(od, e);
        sunlight(p, L, tl);
        for (k = 0; k < 3; k++) {
            float tr = expf(-e[k]) * tl[k];
            sr[k] += tr * dn[0] * ds;
            sm[k] += tr * dn[1] * ds;
        }
        if (msk) {
            /* ~Sky Haze: the orders after the first (the light haze's table: the processor's air is the textbook's) */
            float psi[3], r = sqrtf(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]);
            ms_at(0.0f, r - RE, (p[0] * L[0] + p[1] * L[1] + p[2] * L[2]) / r, psi);
            for (k = 0; k < 3; k++) ms[k] += expf(-e[k]) * psi[k] * (k_br[k] * dn[0] + k_bm * dn[1]) * ds;
        }
        for (k = 0; k < 3; k++) od[k] += dn[k] * ds * 0.5f;
    }
    for (k = 0; k < 3; k++) out[k] = I * (sr[k] * k_br[k] * pr + sm[k] * k_bm * pm + ms[k]);
}

/* The air's transmittance toward a light from a height h (0..60 km) at the cosine mu of the light's angle from the
   local zenith (-0.25..1), in the atlas under its slices: column u = sqrt((mu + 0.25) / 1.25) x 127, row LUT_Y +
   sqrt(h / 60 km) x 63 (the program's sk_sunlight reads it: one read instead of a march). */
static void ms_fill(uint8_t *a);

static void lut_fill(uint8_t *a) {
    int i, j, k;
    for (j = 0; j < 64; j++)
        for (i = 0; i < 128; i++) {
            float u = (float)i / 127.0f, v = (float)j / 63.0f, mu = u * u * 1.25f - 0.25f, h = v * v * 60000.0f;
            float p[3] = {0, RE + h, 0}, L[3] = {sqrtf(fmaxf(0.0f, 1.0f - mu * mu)), mu, 0}, T[3];
            uint8_t *o = a + 4 * ((size_t)i + (size_t)ATLAS * (size_t)(LUT_Y + j));
            sunlight(p, L, T);
            for (k = 0; k < 3; k++) o[k] = (uint8_t)lrintf(sat(T[k]) * 255.0f);
            o[3] = 255;
        }
    /* ~Sky Haze: the multiple scattering's tables (once, about 30 ms) */
    if (port_on(PORT_SKY_HAZE)) {
        uint64_t t0 = prof_now();
        char line[160];
        ms_fill(a);
        snprintf(line, sizeof(line), "sky: the multiple scattering's tables %s in %.0f ms (~Sky Haze: Hillaire 2020, %d x %d x %d hazes, Psi at most %.3g)",
                 g_ms_ok ? "made" : "not made", (double)(prof_now() - t0) / 1000.0, MS_N, MS_N, MS_HAZES, (double)g_ms_max);
        glview_log(line);
    }
}

static void trl_at(float h, float mu, float out[3]) {
    float u = sqrtf(sat((mu + 0.25f) / 1.25f)) * 127.0f, v = sqrtf(sat(h / 60000.0f)) * 63.0f, fu, fv;
    int i = (int)u, j = (int)v, k;
    if (i > 126) i = 126;
    if (j > 62) j = 62;
    fu = u - (float)i;
    fv = v - (float)j;
    for (k = 0; k < 3; k++)
        out[k] = (g_trl[j][i][k] * (1.0f - fu) + g_trl[j][i + 1][k] * fu) * (1.0f - fv) + (g_trl[j + 1][i][k] * (1.0f - fu) + g_trl[j + 1][i + 1][k] * fu) * fv;
}

/* Psi of the table hz (0..MS_HAZES-1, fractional: between two) at h, mu. */
static void ms_at(float hz, float h, float mu, float out[3]) {
    float u = sat(mu * 0.5f + 0.5f) * (MS_N - 1), v = sqrtf(sat(h / 60000.0f)) * (MS_N - 1), fu, fv, fz;
    int i = (int)u, j = (int)v, z = (int)hz, k, t;
    if (i > MS_N - 2) i = MS_N - 2;
    if (j > MS_N - 2) j = MS_N - 2;
    if (z > MS_HAZES - 2) z = MS_HAZES - 2;
    if (z < 0) z = 0;
    fu = u - (float)i;
    fv = v - (float)j;
    fz = sat(hz - (float)z);
    for (k = 0; k < 3; k++) {
        float s[2];
        for (t = 0; t < 2; t++) {
            const float(*m)[MS_N][3] = g_ms[z + t];
            s[t] = (m[j][i][k] * (1.0f - fu) + m[j][i + 1][k] * fu) * (1.0f - fv) + (m[j + 1][i][k] * (1.0f - fu) + m[j + 1][i + 1][k] * fu) * fv;
        }
        out[k] = s[0] + (s[1] - s[0]) * fz;
    }
}

static void ms_fill(uint8_t *a) {
    static const float hz[MS_HAZES] = {1.0f, 2.0f, 4.0f, 8.0f};
    float dir[MS_DIRS][3];
    int i, j, k, d, s, z;
    for (j = 0; j < 64; j++)
        for (i = 0; i < 128; i++) {
            float u = (float)i / 127.0f, v = (float)j / 63.0f, mu = u * u * 1.25f - 0.25f, h = v * v * 60000.0f;
            float p[3] = {0, RE + h, 0}, L[3] = {sqrtf(fmaxf(0.0f, 1.0f - mu * mu)), mu, 0};
            sunlight(p, L, g_trl[j][i]);
        }
    for (d = 0; d < MS_DIRS; d++) {
        float y = 1.0f - (2.0f * (float)d + 1.0f) / (float)MS_DIRS, r = sqrtf(fmaxf(0.0f, 1.0f - y * y)), ph = (float)d * 2.3999632f;
        dir[d][0] = r * cosf(ph);
        dir[d][1] = y;
        dir[d][2] = r * sinf(ph);
    }
    g_ms_max = 0.0f;
    for (z = 0; z < MS_HAZES; z++)
        for (j = 0; j < MS_N; j++)
            for (i = 0; i < MS_N; i++) {
                float v = (float)j / (MS_N - 1), h = v * v * 60000.0f, mu = (float)i / (MS_N - 1) * 2.0f - 1.0f;
                float p0[3] = {0, RE + h, 0}, L[3] = {sqrtf(fmaxf(0.0f, 1.0f - mu * mu)), mu, 0}, l2[3] = {0, 0, 0}, fm[3] = {0, 0, 0};
                for (d = 0; d < MS_DIRS; d++) {
                    float t[2], tmax, ds, od[3] = {0, 0, 0}, q[3];
                    int ground;
                    if (!sphere(p0, dir[d], RA, t)) continue;
                    tmax = t[1];
                    ground = sphere(p0, dir[d], RE, t) && t[0] > 0.0f;
                    if (ground) tmax = t[0];
                    ds = tmax / MS_STEPS;
                    for (s = 0; s < MS_STEPS; s++) {
                        float dn[3], r, ts[3];
                        for (k = 0; k < 3; k++) q[k] = p0[k] + dir[d][k] * ds * ((float)s + 0.5f);
                        r = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
                        dens3(r - RE, dn);
                        trl_at(r - RE, (q[0] * L[0] + q[1] * L[1] + q[2] * L[2]) / r, ts);
                        for (k = 0; k < 3; k++) {
                            float ss = k_br[k] * dn[0] + k_bm * hz[z] * dn[1], st = k_br[k] * dn[0] + k_em * hz[z] * dn[1] + k_bo[k] * dn[2];
                            float tv = expf(-(od[k] + st * ds * 0.5f));
                            l2[k] += tv * ss * ts[k] * ds * 0.0795775f;
                            fm[k] += tv * ss * ds;
                            od[k] += st * ds;
                        }
                    }
                    if (ground) {
                        float r, ts[3], mg;
                        for (k = 0; k < 3; k++) q[k] = p0[k] + dir[d][k] * tmax;
                        r = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
                        mg = (q[0] * L[0] + q[1] * L[1] + q[2] * L[2]) / r;
                        trl_at(0.0f, mg, ts);
                        for (k = 0; k < 3; k++) l2[k] += expf(-od[k]) * ts[k] * fmaxf(mg, 0.0f) * MS_ALBEDO * 0.3183099f;
                    }
                }
                for (k = 0; k < 3; k++) {
                    float L2 = l2[k] / MS_DIRS, f = fminf(fm[k] / MS_DIRS, 0.99f);
                    g_ms[z][j][i][k] = L2 / (1.0f - f);
                    if (g_ms[z][j][i][k] > g_ms_max) g_ms_max = g_ms[z][j][i][k];
                }
            }
    if (!(g_ms_max > 0.0f)) return;
    for (z = 0; z < MS_HAZES; z++)
        for (j = 0; j < MS_N; j++)
            for (i = 0; i < MS_N; i++) {
                uint8_t *o = a + 4 * ((size_t)(128 + 32 * z + i) + (size_t)ATLAS * (size_t)(LUT_Y + j));
                for (k = 0; k < 3; k++) o[k] = (uint8_t)lrintf(sqrtf(sat(g_ms[z][j][i][k] / g_ms_max)) * 255.0f);
                o[3] = 255;
            }
    g_ms_ok = 1;
}

static float lum(const float c[3]) {
    return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
}

/* The moon of the hour: the game has none; the port's, from the race date's place in a lunation (the cycle of 2005,
   the game's year: a new moon on 10 January 2005, 29.53 days a lunation). Its direction as the game's sun of that
   moment, its ecliptic longitude ahead of the sun's by the lunation's angle: declination 0.41015238 cos(2 pi (f - 0.47 +
   age)), hour angle w H - 2 pi age. lit: the lit share of its disc seen from the earth. */
static void moon_of(float dir[3], float *lit) {
    const SkySun *s = &g_s.sun;
    float days = s->year_f * 365.25f + (float)(s->day_s / 86400.0) - 9.5f, age = days / 29.530589f, d, wh, N[3], cd, sd;
    int k;
    age -= floorf(age);
    d = 0.41015238f * cosf(6.2831853f * (s->year_f - 0.47f + age));
    wh = s->hour_angle - 6.2831853f * age;
    N[0] = s->east[1] * s->pole[2] - s->east[2] * s->pole[1];
    N[1] = s->east[2] * s->pole[0] - s->east[0] * s->pole[2];
    N[2] = s->east[0] * s->pole[1] - s->east[1] * s->pole[0];
    cd = cosf(d);
    sd = sinf(d);
    for (k = 0; k < 3; k++) dir[k] = sd * s->pole[k] + cd * (s->east[k] * sinf(wh) + N[k] * cosf(wh));
    {
        float l = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
        for (k = 0; k < 3; k++) dir[k] /= l > 1e-6f ? l : 1.0f;
    }
    *lit = 0.5f * (1.0f - cosf(6.2831853f * age));
}

/* ---- the clouds' shadow map (~Cloud Shadows) and the drops on the screen (~Raindrops On Screen) ----
   PORTING "Dynamic sun shadows, cloud shadows and raindrops (the port's own)". Both are drawn by the sky's family of
   programs (gfx.h GfxProgFeat.sky 2 and 3) on a quad: its four corners at -1..1, read by the program as its position. */

#define CLOUD_MAP 1024          /* the clouds' map's side (texels) */
#define CLOUD_SPAN 16000.0f     /* its span about the camera (m): 15.6 m a texel */

static struct {
    GlTarget t;
    int tried, ok, frame_ok;
    unsigned quad;              /* the quad's vertex buffer */
    float world[16];            /* world -> the map's coordinates, along the sun to the ground */
    float pen;                  /* ~True Cloud Shadows: the sun's disc's radius at the clouds' height (the map's share) */
    uint64_t us;
    unsigned frames;
} g_cs;

/* ~True Cloud Shadows (the port's design; docs/PORTING.md "Cloud shadows that follow the clouds (port choice)"), read
   once a run with ~Cloud Shadows. */
static int g_tcs = -1;

int sky_true_cloud_shadows_on(void) {
    if (g_tcs < 0) g_tcs = port_on(PORT_TRUE_CLOUD_SHADOWS) && port_on(PORT_CLOUD_SHADOWS) ? 1 : 0;
    return g_tcs;
}

float sky_cloud_shadow_penumbra(void) {
    return g_cs.frame_ok && sky_true_cloud_shadows_on() ? g_cs.pen : 0.0f;
}

/* ~True Cloud Shadows: the sun's share on the ground about the camera (area_sun), its points' last values. */
#define AREA_N 8
#define AREA_STEP 1000.0f
static struct {
    float v[AREA_N * AREA_N];
    int next, full;
} g_area;

static int g_cabin; /* sky_cabin: the main view is a closed car's cockpit */

void sky_cabin(int closed) {
    g_cabin = closed;
}

static struct {
    int tried, ok;
    float wet, t;               /* the drops' wetness of the screen (smoothed), their clock */
    double clock;               /* the scene's clock at the last call (the frame's game time between two: fx_clock) */
    uint64_t us;
    unsigned frames;
} g_dr;
/* ~Rain Shelter: the share of the open sky over the main view's eye (sky_rain_draw), 1 in the open. */
static float g_s_open = 1.0f;

/* The quad (position, normal, colour, uv: the layout of the sky's programs). */
static unsigned quad_buffer(void) {
    static unsigned buf;
    if (!buf) {
        float v[4][9];
        static const float k_c[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        int i;
        memset(v, 0, sizeof(v));
        for (i = 0; i < 4; i++) {
            uint32_t white = 0xFFFFFFFFu;
            v[i][0] = k_c[i][0];
            v[i][1] = k_c[i][1];
            v[i][5] = 1.0f;
            memcpy(&v[i][6], &white, 4);
            v[i][7] = k_c[i][0] * 0.5f + 0.5f;
            v[i][8] = k_c[i][1] * 0.5f + 0.5f;
        }
        buf = gfx_buf_new();
        if (buf && !gfx_buf_data(buf, GFX_VERTICES, sizeof(v), v, 0, "sky quad")) gfx_buf_free(&buf);
    }
    return buf;
}

static void quad_draw(void) {
    static const uint16_t idx[6] = {0, 1, 2, 0, 2, 3};
    GfxLayout l;
    memset(&l, 0, sizeof(l));
    l.stride = 36;
    l.off[0] = 0;
    l.off[1] = 12;
    l.off[2] = 24;
    l.off[3] = 28;
    l.present = 15u;
    gfx_bind_vertices(g_cs.quad);
    shader_sky_arrays(&l);
    gfx_draw_indexed_client(idx, 6);
    gfx_bind_vertices(0);
}

void sky_screen_quad(void) {
    if (!g_cs.quad) g_cs.quad = quad_buffer();
    if (g_cs.quad) quad_draw();
}

/* The rows of the middle and high layers and the storm (~Sky Variety; 0 without): row 24 the middle layer (coverage,
   kind, height, opacity), 25 the high one (coverage, streaks, height, opacity), 26 their winds' offsets (middle x, z,
   high x, z), 27 the high wind's direction (x, z), the storm's share, 1 (the regimes' look); 28 to 30 the 2D layers'
   quantiles (veil, cells, cirrus). */
static void layer_rows(GfxSkyParams *out) {
    const SkyRegime *r = &g_s.cur;
    int k;
    if (!g_s.variety) return;
    out->v[24][0] = (g_test_layers & 2) ? 0.0f : r->mid_cov;
    out->v[24][1] = r->mid_kind;
    out->v[24][2] = r->mid_h;
    out->v[24][3] = r->mid_op;
    out->v[25][0] = (g_test_layers & 4) ? 0.0f : r->hi_cov;
    out->v[25][1] = r->hi_streak;
    out->v[25][2] = r->hi_h;
    out->v[25][3] = r->hi_op;
    /* (~Sky Cloud Layers: the middle layer's octaves share no period, its offset runs as the high one's) */
    out->v[26][0] = (float)fmod(g_s.moff[0], sky_cloud_layers_on() ? 1200000.0 : 90000.0);
    out->v[26][1] = (float)fmod(g_s.moff[1], sky_cloud_layers_on() ? 1200000.0 : 90000.0);
    out->v[26][2] = (float)fmod(g_s.hoff[0], 1200000.0);
    out->v[26][3] = (float)fmod(g_s.hoff[1], 1200000.0);
    out->v[27][0] = g_s.hdir[0];
    out->v[27][1] = g_s.hdir[1];
    out->v[27][2] = smooth(0.8f, 1.0f, g_s.dark);
    out->v[27][3] = 1.0f;
    for (k = 0; k < 4; k++) {
        out->v[28][k] = g_s.q2d[0][k];
        out->v[29][k] = g_s.q2d[1][k];
        out->v[30][k] = g_s.q2d[2][k];
    }
}

/* The probit (the normal law's quantile) of p, from Winitzki's approximation of the inverse error function. */
static float probit(float p) {
    float x = clampf(2.0f * p - 1.0f, -0.999999f, 0.999999f), l = logf(1.0f - x * x), a = 0.147f, t = 2.0f / (3.14159265f * a) + l * 0.5f;
    float e = sqrtf(fmaxf(sqrtf(t * t - l / a) - t, 0.0f));
    return 1.41421356f * (x < 0.0f ? -e : e);
}

/* Rows 32 to 34: the low layer's lean (shear_update); the pannus under a raining deck (its offsets, its height above the
   ground, on); the spread of the fields without a period (sk_field) for the deck's depth (0.2 / A's spread: a deck's
   depth varies by about a fifth), the pannus' threshold for its share of the sky, A's spread. The pannus: ragged shreds
   a few hundred metres under a raining deck (WMO, the Cloud Atlas's supplementary feature), at most half of the sky in a
   downpour (rain 1 under a full cover); their threshold the normal law's quantile of that share on the field with its
   erosion (spread 1.166 times A's). */
static void lean_rows(const CloudShape *cs, GfxSkyParams *out) {
    float sd = g_s.a_sd > 0.01f ? g_s.a_sd : 0.085f, c = 0.5f * sat(g_s.rain) * smooth(0.6f, 0.95f, cs->cov);
    out->v[32][0] = g_s.shear[0];
    out->v[32][1] = g_s.shear[1];
    out->v[33][0] = (float)fmod(g_s.poff[0], 480000.0);
    out->v[33][1] = (float)fmod(g_s.poff[1], 480000.0);
    out->v[33][2] = fmaxf(cs->base - 400.0f, 0.5f * cs->base);
    out->v[33][3] = g_s.variety ? smooth(0.01f, 0.05f, c) : 0.0f;
    out->v[34][0] = 0.2f / sd;
    out->v[34][1] = 0.5f + 1.166f * sd * probit(1.0f - fmaxf(c, 0.0015f));
    out->v[34][2] = sd;
}

/* Row 31 (~Sky Cloud Map): on, the world's metres to the map's texture, the warp's reach (each way: twice the
   difference of its texel from 0.5), the cells' strength's spread of the kind. */
static void map_row(GfxSkyParams *out) {
    if (g_map_on <= 0) return;
    out->v[31][0] = 1.0f;
    out->v[31][1] = 1.0f / MAP_SPAN;
    out->v[31][2] = MAP_WARP * 2.0f;
    out->v[31][3] = MAP_KIND;
}

/* The rows the clouds' programs read: the camera and the ground, the wind, the clouds, the thresholds. */
static void cloud_rows(const float eye[3], float ground_y, GfxSkyParams *out) {
    CloudShape cs;
    int k;
    cloud_shape(&cs);
    if (g_test_layers & 8) cs.cov = 0.0f;
    for (k = 0; k < 3; k++) out->v[4][k] = eye[k];
    out->v[4][3] = ground_y;
    out->v[5][0] = (float)fmod(g_s.off[0], 9600.0 * 50.0);
    out->v[5][1] = (float)fmod(g_s.off[1], 9600.0 * 50.0);
    out->v[5][2] = (float)fmod(g_s.off[2], 9600.0 * 50.0);
    out->v[5][3] = (float)fmod(g_s.clock, 3600.0);
    out->v[6][0] = cs.cov;
    out->v[6][1] = cs.kind;
    out->v[6][2] = cs.sigma;
    out->v[6][3] = cs.dark;
    out->v[7][0] = cs.base;
    out->v[7][1] = cs.top;
    out->v[7][2] = cs.var;
    out->v[7][3] = cs.detail;
    out->v[8][0] = cs.s_base;
    out->v[8][1] = cs.s_map;
    out->v[8][2] = cs.s_detail;
    out->v[8][3] = (float)g_s.steps;
    for (k = 0; k < 4; k++) out->v[20][k] = g_s.thr[k + 1];
    out->v[21][0] = g_s.thr[0];
    out->v[21][1] = cs.anvil;
    out->v[18][0] = 300.0f;
    out->v[18][1] = 1.0f;
    layer_rows(out);
    map_row(out);
    lean_rows(&cs, out);
}

int sky_cloud_shadows_on(void) {
    return port_on(PORT_CLOUD_SHADOWS) && sky_enabled() && g_cs.ok >= 0;
}

void sky_cloud_shadow_render(const float eye[3]) {
    GfxSkyParams sp;
    const float *L = g_s.sun.sun;
    float texel = CLOUD_SPAN / (float)CLOUD_MAP, x0, z0, g = g_s.ground;
    uint64_t t0;
    g_cs.frame_ok = 0;
    if (!sky_cloud_shadows_on() || !g_s.sun.ok || L[1] < 0.02f) return;
    if (!g_cs.tried) {
        char line[200];
        g_cs.tried = 1;
        g_cs.ok = shader_sky_kind_ready(2) && sky_noise_tex() && (g_cs.quad = quad_buffer()) != 0 &&
                          glview_target_create(&g_cs.t, CLOUD_MAP, CLOUD_MAP, 0)
                      ? 1
                      : -1;
        snprintf(line, sizeof(line), "sky: the clouds' shadow map %s (~Cloud Shadows, %d x %d over %.0f m)", g_cs.ok > 0 ? "made" : "not made on this machine",
                 CLOUD_MAP, CLOUD_MAP, (double)CLOUD_SPAN);
        glview_log(line);
    }
    if (g_cs.ok <= 0) return;
    t0 = prof_now();
    /* Its centre held to its texels (the shadows do not crawl as the camera moves). */
    x0 = floorf(eye[0] / texel + 0.5f) * texel;
    z0 = floorf(eye[2] / texel + 0.5f) * texel;
    memset(&sp, 0, sizeof(sp));
    cloud_rows(eye, g, &sp);
    sp.v[22][0] = x0;
    sp.v[22][1] = z0;
    sp.v[22][2] = CLOUD_SPAN;
    sp.v[23][0] = L[0];
    sp.v[23][1] = L[1];
    sp.v[23][2] = L[2];
    glview_target_bind(&g_cs.t, 0);
    gfx_viewport(0, 0, CLOUD_MAP, CLOUD_MAP);
    gfx_scissor(0, 0, 0, 0, 0);
    gfx_depth_test(0);
    gfx_depth_write(0);
    gfx_blend(0);
    gfx_cull(0);
    {
        /* the "perf" lines' zone of the sky and its clouds (gfx_gpu_zone) */
        int zone = gfx_gpu_zone(GFX_ZONE_SKY);
        if (shader_sky_kind_bind(2, &sp, sky_noise_tex())) quad_draw();
        gfx_gpu_zone(zone);
    }
    shader_unbind();
    glview_target_bind(0, 0);
    gfx_depth_test(1);
    gfx_depth_write(1);
    /* A point p goes along the sun down to the ground's height g, then to the map: u = (x' - x0) / span + 0.5, v the
       same with z (column-major). */
    memset(g_cs.world, 0, sizeof(g_cs.world));
    g_cs.world[0] = 1.0f / CLOUD_SPAN;
    g_cs.world[4] = -L[0] / (L[1] * CLOUD_SPAN);
    g_cs.world[12] = (-x0 + L[0] / L[1] * g) / CLOUD_SPAN + 0.5f;
    g_cs.world[5] = -L[2] / (L[1] * CLOUD_SPAN);
    g_cs.world[9] = 1.0f / CLOUD_SPAN;
    g_cs.world[13] = (-z0 + L[2] / L[1] * g) / CLOUD_SPAN + 0.5f;
    g_cs.world[15] = 1.0f;
    /* ~True Cloud Shadows: the sun's disc (~Dynamic Shadow Sun Size, the real sun's 0.53 degrees) seen from the ground
       through the layer at a third of its depth over its base (where a cumulus's light is taken: its dense lower part),
       along the sun: the radius of the penumbra of a cloud's edge, as a share of the map's span. */
    g_cs.pen = 0.0f;
    if (sky_true_cloud_shadows_on()) {
        CloudShape c;
        float sun = port_value(PORT_DYNAMIC_SHADOW_SUN), d;
        cloud_shape(&c);
        sun = sun < 0.0f ? 0.0f : sun > 5.0f ? 5.0f : sun;
        d = fmaxf(c.base + 0.35f * (c.top - c.base), 0.0f) / L[1];
        g_cs.pen = tanf(0.5f * sun * 0.017453293f) * d / CLOUD_SPAN;
    }
    g_cs.frame_ok = 1;
    g_cs.us += prof_now() - t0;
    g_cs.frames++;
}

int sky_cloud_shadow(float world_to_map[16], unsigned *tex) {
    if (!g_cs.frame_ok) return 0;
    memcpy(world_to_map, g_cs.world, sizeof(g_cs.world));
    *tex = g_cs.t.tex;
    return 1;
}

void sky_drops_draw(float x, float y, float w, float h, float speed, int cockpit) {
    GfxSkyParams sp;
    int sw, sh;
    float rain = weather_rain() * g_s_open, dt = (float)(fx_clock() - g_dr.clock);
    unsigned copy;
    uint64_t t0;
    if (!port_on(PORT_SCREEN_RAINDROPS) || g_dr.ok < 0) return;
    g_dr.clock = fx_clock();
    if (dt < 0) dt = 0;
    if (dt > 0.25f) dt = 0.25f;
    /* The screen's wetness: toward the rain's share in about 4 s when it rains, drying in about 25 s; none outside the
       cockpit views (the drops sit on the windscreen or the visor). Under a roof (~Rain Shelter: the eye's open sky,
       g_s_open) no rain comes: the drops there run off as they dry. */
    if (!cockpit) {
        g_dr.wet = 0;
        return;
    }
    g_dr.wet += ((rain > g_dr.wet ? rain : 0.0f) - g_dr.wet) * (1.0f - expf(-dt / (rain > g_dr.wet ? 4.0f : 25.0f)));
    g_dr.t += dt;
    if (g_dr.wet < 0.01f) return;
    /* in the closed cabin of the car whose windscreen holds its water (~Rain Windscreen), that water stands for them */
    if (cockpit && rainfx_glass_cabin()) return;
    if (!g_dr.tried) {
        g_dr.tried = 1;
        g_dr.ok = shader_sky_kind_ready(3) && (g_cs.quad = quad_buffer()) != 0 ? 1 : -1;
        glview_log(g_dr.ok > 0 ? "sky: drops on the screen ready (~Raindrops On Screen)" : "sky: no drops on the screen on this machine");
    }
    if (g_dr.ok <= 0) return;
    t0 = prof_now();
    copy = track_scene_copy_now();
    if (!copy) copy = gfx_screen_copy();
    if (!copy) return;
    gfx_screen_size(&sw, &sh);
    memset(&sp, 0, sizeof(sp));
    sp.v[22][0] = (float)fmod((double)g_dr.t, 1000.0);
    sp.v[22][1] = g_dr.wet;
    /* The speed's share: the air blows the drops away from 0 to 60 m/s. */
    sp.v[22][2] = sat(speed / 60.0f);
    sp.v[22][3] = w / (h > 1.0f ? h : 1.0f);
    /* The view in the copy (row 0 the screen's top; the view's y from the screen's bottom). */
    sp.v[23][0] = x / (float)sw;
    sp.v[23][1] = ((float)sh - (y + h)) / (float)sh;
    sp.v[23][2] = w / (float)sw;
    sp.v[23][3] = h / (float)sh;
    gfx_viewport((int)x, (int)y, (int)w, (int)h);
    gfx_scissor(0, 0, 0, 0, 0);
    /* A closed car: the drops only where the scene lies beyond 2 m (the outside seen through the glass), the quad at that
       depth tested against the view's (row 21: its depth; the cabin's inside is nearer). */
    sp.v[21][0] = g_cabin ? track_view_depth(2.0f) : 0.0f;
    gfx_depth_test(g_cabin);
    gfx_depth_func(GFX_LESS);
    gfx_depth_write(0);
    gfx_cull(0);
    gfx_blend(1);
    gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
    if (shader_sky_kind_bind(3, &sp, copy)) quad_draw();
    shader_unbind();
    /* Back to the 2D state the view's end left (glview_end_scene: no depth test): the HUD drawn next stays over the
       whole picture (the depth test left on hid the 2D behind the cockpit's 3D: the user's report, 24 November 2026). */
    glview_end_scene();
    g_dr.us += prof_now() - t0;
    g_dr.frames++;
}

void sky_fx_prof_line(char *out, size_t cap) {
    char pen[64] = "";
    /* ~True Cloud Shadows: the radius of the sun's disc at the clouds' height on the ground (m) */
    if (sky_true_cloud_shadows_on()) snprintf(pen, sizeof(pen), ", the sun's penumbra %.1f m", (double)(g_cs.pen * CLOUD_SPAN));
    snprintf(out, cap, "prof sky effects: clouds' shadow map %s (%u frames, %.3f ms a frame on the processor%s), drops on the screen %s (wetness %.2f, %u frames, %.3f ms a frame)",
             g_cs.ok > 0 ? "on" : "off", g_cs.frames, g_cs.frames ? (double)g_cs.us / 1000.0 / (double)g_cs.frames : 0.0, pen, g_dr.ok > 0 ? "on" : "off",
             (double)g_dr.wet, g_dr.frames, g_dr.frames ? (double)g_dr.us / 1000.0 / (double)g_dr.frames : 0.0);
    g_cs.us = g_dr.us = 0;
    g_cs.frames = g_dr.frames = 0;
}

/* ---- per session, per frame ---- */

void sky_set_sun(const SkySun *s) {
    if (s) g_s.sun = *s;
}

/* The sky's sequence from the session's weather seed (never the simulation's): the same seed, the same sky. */
static unsigned sky_state(unsigned seed) {
    unsigned x = seed ^ 0x5BD1E995u;
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x ? x : 0x9E3779B9u;
}

/* ---- the session's regimes (~Sky Variety; the port's design) ---- */

static const float k_band_c[SKY_BANDS] = {0.05f, 0.30f, 0.65f, 0.82f, 0.94f};
static const char *const k_regime_name[] = {"blue",
                                            "a few cumulus",
                                            "a field of cumulus",
                                            "cirrus",
                                            "altocumulus",
                                            "towering cumulus",
                                            "cumulus under cirrus",
                                            "broken stratocumulus",
                                            "a low stratus deck",
                                            "an altostratus veil",
                                            "closed stratocumulus",
                                            "nimbostratus",
                                            "showers",
                                            "a ragged deck",
                                            "under the storm",
                                            "storm cells",
                                            "the weather's"};

static float rr(float a, float b) {
    return a + (b - a) * rnd();
}

/* One band's regime, drawn from the sky's sequence: the share of each regime is the port's design; each keeps the
   band's character (a Sunny sky is never closed, a Monsoon never blue) with a wide spread inside it. */
static void regime_draw(int band, SkyRegime *r) {
    float u = rnd();
    memset(r, 0, sizeof(*r));
    r->kind = 0.5f;
    r->size = rr(0.8f, 1.3f);
    r->base = rr(1000.0f, 1600.0f);
    r->thick = rr(1200.0f, 2000.0f);
    r->var = rr(0.25f, 0.45f);
    r->detail = rr(0.28f, 0.42f);
    r->map = rr(0.6f, 1.5f);
    r->mid_kind = rnd() < 0.5f ? rr(0.0f, 0.25f) : rr(0.75f, 1.0f);
    r->mid_h = rr(3200.0f, 5500.0f);
    r->mid_op = rr(0.55f, 0.9f);
    r->hi_streak = rr(0.45f, 1.0f);
    r->hi_h = rr(8000.0f, 11000.0f);
    r->hi_op = rr(0.4f, 0.8f);
    /* The air from crisp (half the textbook's haze) to a summer's milky haze (2.4 times). */
    r->haze = expf(rr(-0.7f, 0.88f));
    switch (band) {
    case 0: /* the best weather: blue, now and then cirrus */
        r->type = u < 0.6f ? 0 : 3;
        r->hi_cov = u < 0.6f ? rr(0.0f, 0.12f) : rr(0.25f, 0.65f);
        r->haze = expf(rr(-0.7f, 0.2f));
        break;
    case 1: /* Sunny */
        if (u < 0.16f) {
            r->type = 0;
            r->hi_cov = rnd() < 0.5f ? 0.0f : rr(0.0f, 0.12f);
        } else if (u < 0.36f) {
            r->type = 1;
            r->cov = rr(0.1f, 0.22f);
            r->kind = rr(0.45f, 0.55f);
            r->size = rr(0.5f, 0.9f);
            r->base = rr(1100.0f, 1800.0f);
            r->thick = rr(900.0f, 1600.0f);
        } else if (u < 0.58f) {
            r->type = 2;
            r->cov = rr(0.32f, 0.55f);
            r->kind = rr(0.48f, 0.58f);
            r->size = rr(0.8f, 1.4f);
            r->base = rr(900.0f, 1500.0f);
            r->thick = rr(1400.0f, 2400.0f);
            r->var = rr(0.3f, 0.5f);
        } else if (u < 0.72f) {
            r->type = 3;
            r->cov = rr(0.0f, 0.05f);
            r->hi_cov = rr(0.45f, 0.85f);
            r->hi_streak = rr(0.6f, 1.0f);
            r->hi_op = rr(0.55f, 0.85f);
        } else if (u < 0.84f) {
            r->type = 4;
            r->cov = rr(0.0f, 0.08f);
            r->mid_cov = rr(0.35f, 0.7f);
            r->mid_kind = rr(0.8f, 1.0f);
            r->mid_op = rr(0.65f, 0.95f);
        } else if (u < 0.93f) {
            r->type = 5;
            r->cov = rr(0.15f, 0.3f);
            r->kind = rr(0.62f, 0.74f);
            r->size = rr(1.0f, 1.5f);
            r->base = rr(1000.0f, 1500.0f);
            r->thick = rr(4000.0f, 6500.0f);
            r->dark = 0.05f;
        } else {
            r->type = 6;
            r->cov = rr(0.16f, 0.32f);
            r->hi_cov = rr(0.3f, 0.6f);
        }
        if (r->type != 3 && r->type != 6 && r->hi_cov <= 0.0f && rnd() < 0.35f) r->hi_cov = rr(0.08f, 0.35f);
        break;
    case 2: /* Overcast */
        if (u < 0.28f) {
            r->type = 7;
            r->cov = rr(0.62f, 0.82f);
            r->kind = rr(0.22f, 0.34f);
            r->size = rr(1.0f, 1.7f);
            r->base = rr(700.0f, 1300.0f);
            r->thick = rr(1200.0f, 2000.0f);
            r->var = rr(0.35f, 0.5f);
            r->dark = rr(0.08f, 0.2f);
            r->mid_cov = rnd() < 0.5f ? rr(0.0f, 0.5f) : 0.0f;
        } else if (u < 0.52f) {
            r->type = 8;
            r->cov = rr(0.97f, 1.0f);
            r->kind = rr(0.0f, 0.08f);
            r->base = rr(250.0f, 600.0f);
            r->thick = rr(1200.0f, 2000.0f);
            r->detail = rr(0.15f, 0.25f);
            r->var = 0.1f;
            r->dark = rr(0.15f, 0.3f);
        } else if (u < 0.74f) {
            r->type = 9;
            r->cov = rr(0.12f, 0.4f);
            r->kind = rr(0.4f, 0.52f);
            r->base = rr(900.0f, 1500.0f);
            r->thick = rr(900.0f, 1600.0f);
            r->mid_cov = rr(0.85f, 1.0f);
            r->mid_kind = rr(0.0f, 0.15f);
            r->mid_op = rr(0.75f, 0.95f);
            r->mid_h = rr(3000.0f, 4500.0f);
            r->dark = 0.1f;
        } else {
            r->type = 10;
            r->cov = rr(0.86f, 0.95f);
            r->kind = rr(0.16f, 0.3f);
            r->base = rr(600.0f, 1100.0f);
            r->thick = rr(1200.0f, 1800.0f);
            r->detail = rr(0.4f, 0.55f);
            r->dark = rr(0.15f, 0.3f);
        }
        break;
    case 3: /* Raining */
        if (u < 0.45f) {
            r->type = 11;
            r->cov = rr(0.97f, 1.0f);
            r->kind = rr(0.08f, 0.2f);
            r->base = rr(300.0f, 750.0f);
            r->thick = rr(2000.0f, 3500.0f);
            r->dark = rr(0.65f, 0.85f);
            r->detail = rr(0.2f, 0.35f);
        } else if (u < 0.75f) {
            r->type = 12;
            r->cov = rr(0.72f, 0.88f);
            r->kind = rr(0.66f, 0.8f);
            r->base = rr(700.0f, 1100.0f);
            r->thick = rr(4000.0f, 6500.0f);
            r->var = rr(0.4f, 0.5f);
            r->dark = rr(0.5f, 0.7f);
            r->size = rr(1.0f, 1.6f);
        } else {
            r->type = 13;
            r->cov = rr(0.93f, 1.0f);
            r->kind = rr(0.2f, 0.3f);
            r->base = rr(250.0f, 450.0f);
            r->thick = rr(1500.0f, 2500.0f);
            r->detail = rr(0.5f, 0.65f);
            r->dark = rr(0.7f, 0.9f);
        }
        r->mid_cov = rr(0.5f, 1.0f);
        r->mid_kind = rr(0.0f, 0.2f);
        r->haze = expf(rr(0.0f, 0.9f));
        break;
    default: /* Monsoon */
        if (u < 0.5f) {
            r->type = 14;
            r->cov = rr(0.96f, 1.0f);
            r->base = rr(250.0f, 550.0f);
            r->thick = rr(8000.0f, 10500.0f);
            r->size = rr(1.1f, 1.6f);
        } else {
            r->type = 15;
            r->cov = rr(0.62f, 0.8f);
            r->base = rr(400.0f, 750.0f);
            r->thick = rr(9000.0f, 11000.0f);
            r->var = rr(0.45f, 0.5f);
            r->map = rr(0.4f, 0.8f);
            r->size = rr(1.2f, 1.8f);
        }
        r->kind = rr(0.88f, 1.0f);
        r->dark = rr(0.92f, 1.0f);
        r->anvil = 1.0f;
        r->detail = rr(0.3f, 0.45f);
        r->mid_cov = rr(0.6f, 1.0f);
        r->mid_kind = rr(0.0f, 0.2f);
        r->haze = expf(rr(0.2f, 0.9f));
        break;
    }
}

/* The regime of the conditions c: the bands' own at their conditions (the selector's weathers sit on them), mixed
   between two bands (the Variable weather crossing them). */
static void regime_at(float c, SkyRegime *out) {
    int i, k, n = (int)(offsetof(SkyRegime, type) / sizeof(float));
    float t;
    if (c <= k_band_c[0]) {
        *out = g_s.reg[0];
        return;
    }
    if (c >= k_band_c[SKY_BANDS - 1]) {
        *out = g_s.reg[SKY_BANDS - 1];
        return;
    }
    for (i = 0; i < SKY_BANDS - 2 && c > k_band_c[i + 1]; i++) {
    }
    t = smooth(0.0f, 1.0f, (c - k_band_c[i]) / (k_band_c[i + 1] - k_band_c[i]));
    for (k = 0; k < n; k++) ((float *)out)[k] = lerpf(((const float *)&g_s.reg[i])[k], ((const float *)&g_s.reg[i + 1])[k], t);
    out->type = t < 0.5f ? g_s.reg[i].type : g_s.reg[i + 1].type;
}

/* The session's regimes and winds (~Sky Variety), after the draws the sky makes without it. */
static void regimes_draw(void) {
    float c0 = weather_cond_now(), lo, hi, v, a, am, ah, vm, vh;
    int b;
    for (b = 0; b < SKY_BANDS; b++) regime_draw(b, &g_s.reg[b]);
    /* The worse the weather, the more covered and the darker its low layer: a band never shows less cover or less
       darkness than the band before it (each raised to them). A storm's cells drawn under the cover of the rain's deck
       before them opened the sky as the storm came (the user's report, 25 November 2026: "under the storm the sky must
       grow darker and more covered, never clear"). */
    for (b = 1; b < SKY_BANDS; b++) {
        g_s.reg[b].cov = fmaxf(g_s.reg[b].cov, g_s.reg[b - 1].cov);
        g_s.reg[b].dark = fmaxf(g_s.reg[b].dark, g_s.reg[b - 1].dark);
    }
    /* The wind by the weather the session starts in: light under a clear sky's high pressure, strong in a storm. */
    lo = lerpf(1.5f, 7.0f, smooth(0.3f, 0.94f, c0));
    hi = lerpf(11.0f, 22.0f, smooth(0.3f, 0.94f, c0));
    v = lo + (hi - lo) * powf(rnd(), 1.3f);
    a = rnd() * 6.2831853f;
    g_s.wind[0] = v * cosf(a);
    g_s.wind[1] = v * sinf(a);
    /* The middle layer's wind a little stronger, turned up to 30 degrees; the high one (the jet's) 1.5 to 3 times, turned
       up to 60 degrees: the cirrus' streaks lie along it. */
    am = a + (rnd() - 0.5f) * 1.05f;
    vm = v * (1.1f + 0.5f * rnd());
    ah = a + (rnd() - 0.5f) * 2.1f;
    vh = fmaxf(v, 4.0f) * (1.5f + 1.5f * rnd());
    g_s.mwind[0] = vm * cosf(am);
    g_s.mwind[1] = vm * sinf(am);
    g_s.hwind[0] = vh * cosf(ah);
    g_s.hwind[1] = vh * sinf(ah);
    g_s.hdir[0] = cosf(ah);
    g_s.hdir[1] = sinf(ah);
    for (b = 0; b < 2; b++) {
        g_s.moff0[b] = rnd() * 60000.0;
        g_s.hoff0[b] = rnd() * 60000.0;
    }
    memcpy(g_s.moff, g_s.moff0, sizeof(g_s.moff));
    memcpy(g_s.hoff, g_s.hoff0, sizeof(g_s.hoff));
}

void sky_session(void) {
    float a, v;
    int k;
    /* Each session its own sky, from the weather's seed (weather.h weather_seed: drawn anew at each session, recorded in
       the replay): the wind (2 to 16 m/s, any direction), where the clouds stand, their coverage and kind about the
       weather's (a quarter of the way into the neighbouring weathers), their size (0.7 to 1.4) and the layer's height
       (0.85 to 1.2), and their slow drift over the session (periods of 15 to 40 min of weather time). With ~Sky
       Variety, then, the regimes of the session (regimes_draw). */
    g_s.seed = weather_seed();
    g_s.rng = sky_state(g_s.seed);
    a = rnd() * 6.2831853f;
    v = 2.0f + 14.0f * powf(rnd(), 1.4f);
    g_s.dome = sky_dome_on();
    g_s.light = sky_light_on();
    g_s.steps = (int)port_value(PORT_SKY_CLOUD_STEPS);
    if (g_s.steps < 8) g_s.steps = 8;
    if (g_s.steps > 256) g_s.steps = 256;
    g_s.volume = port_on(PORT_SKY_CLOUD_VOLUME);
    g_s.wind[0] = v * cosf(a);
    g_s.wind[1] = v * sinf(a);
    g_s.smooth_set = 0;
    g_s.bolt_on = 0;
    g_s.flash = 0;
    g_s.sun_vis = 1.0f;
    g_s.off0[0] = rnd() * 40000.0;
    g_s.off0[1] = rnd() * 40000.0;
    g_s.off0[2] = rnd() * 4000.0;
    g_s.vz_set = 0;
    g_s.shear[0] = g_s.shear[1] = 0.0f;
    g_area.full = 0;
    g_area.next = 0;
    memcpy(g_s.off, g_s.off0, sizeof(g_s.off));
    g_s.var_cov = 2.0f * rnd() - 1.0f;
    g_s.var_kind = 2.0f * rnd() - 1.0f;
    g_s.var_size = 0.7f + 0.7f * rnd();
    g_s.var_base = 0.85f + 0.35f * rnd();
    for (k = 0; k < 2; k++) {
        g_s.ev_p[k] = (15.0f + 25.0f * rnd()) * 60.0f;
        g_s.ev_ph[k] = rnd() * 6.2831853f;
    }
    g_s.bolt_seed = rnd();
    g_s.said_t = 0;
    g_s.said_once = 0;
    g_s.ic_t = 0;
    g_s.ic_on = 0;
    g_s.ic_rng = sky_state(g_s.seed ^ 0x1C0FFEEu);
    g_s.variety = port_on(PORT_SKY_VARIETY);
    memset(&g_s.cur, 0, sizeof(g_s.cur));
    g_s.cur.type = 16;
    g_s.cur.size = g_s.cur.map = g_s.cur.haze = 1.0f;
    memset(g_s.mwind, 0, sizeof(g_s.mwind));
    memset(g_s.hwind, 0, sizeof(g_s.hwind));
    if (g_s.variety) {
        regimes_draw();
        regime_at(fmaxf(weather_cond_now(), weather_cond_ahead(600.0f) - 0.03f), &g_s.cur);
        g_s.ic_t = 2.0f;
    }
    (void)sky_cloud_map_on();
    if (sky_enabled() && g_map_on > 0 && !g_map) g_map = map_make();
    if (sky_enabled() && !g_s.atlas) {
        uint64_t t0 = prof_now();
        g_s.atlas = atlas_make();
        if (g_s.atlas) lut_fill(g_s.atlas);
        snprintf(g_s.said, sizeof(g_s.said), "noise volume %dx%dx%d made in %.0f ms", NV, NV, NV, (double)(prof_now() - t0) / 1000.0);
    }
    /* The coverage's thresholds of this session's clouds (measured once a run, read for their kind), the 2D layers'. */
    if (g_s.atlas) {
        if (g_s.variety) {
            g_s.cov = g_s.cur.cov;
            g_s.kind = g_s.cur.kind;
            g_s.dark = g_s.cur.dark;
            quantiles_2d();
        }
        thr_table();
        thr_update();
    }
}

/* The session's slow drift (periods of 15 to 40 min of weather time t, s): -1..1. */
static float session_drift(float t) {
    return 0.6f * sinf(6.2831853f * t / g_s.ev_p[0] + g_s.ev_ph[0]) + 0.4f * sinf(6.2831853f * t / g_s.ev_p[1] + g_s.ev_ph[1]);
}

/* The session's own sky about the weather's (sky_session): the coverage moved by up to 0.12 for the session and 0.08
   more by its drift (less toward a full cover), the kind by up to 0.12 and 0.05; t the weather's time (s). */
static void session_sky(float t, float *cov, float *kind) {
    float ev = session_drift(t);
    float room = 1.0f - smooth(0.85f, 1.0f, *cov);
    *cov = clampf(*cov + (0.12f * g_s.var_cov + 0.08f * ev) * room, 0.02f, 1.0f);
    *kind = sat(*kind + 0.12f * g_s.var_kind + 0.05f * ev);
}

/* The weather's conditions as the sky's coverage, kind of cloud and darkness (the port's design, 0..1): Sunny (0.30)
   scattered fair-weather cumulus, Overcast (0.65) a low stratocumulus deck, Raining (0.82) a dark nimbostratus,
   Monsoon (0.94) towering cumulonimbus, nearly black; the conditions between them in between. */
static void clouds_of(float c, float *cov, float *kind, float *dark) {
    if (c <= 0.6f) *cov = 0.12f + 0.40f * c / 0.6f;
    else if (c <= 0.65f) *cov = 0.52f + 0.30f * (c - 0.6f) / 0.05f;
    else if (c <= 0.7f) *cov = 0.82f + 0.14f * (c - 0.65f) / 0.05f;
    else *cov = 0.96f + 0.04f * sat((c - 0.7f) / 0.3f);
    if (c <= 0.55f) *kind = 0.5f;
    else if (c <= 0.70f) *kind = lerpf(0.5f, 0.12f, (c - 0.55f) / 0.15f);
    else if (c <= 0.85f) *kind = lerpf(0.12f, 0.3f, (c - 0.70f) / 0.15f);
    else *kind = lerpf(0.3f, 1.0f, sat((c - 0.85f) / 0.1f));
    *dark = smooth(0.55f, 0.95f, c);
}

/* The low layer's lean (docs/PORTING.md "The clouds without a repeated pattern"): a parcel rising from the base at w
   (m/s) through a wind that grows by du/dz meets, z metres up, a wind faster by du/dz z and is carried (du/dz) z^2 /
   (2 w) downwind of its base: the cloud leans. The shear is the low layer's wind to the middle layer's (~Sky Variety:
   their heights); w about 2 m/s in a fair cumulus, up to about 12 in a cumulonimbus; a stratiform deck (the kind under
   0.25) does not lean (it is not built by updraughts). Without ~Sky Variety there is no middle wind: no lean. */
static void shear_update(void) {
    CloudShape cs;
    float dz, wup, f;
    g_s.shear[0] = g_s.shear[1] = 0.0f;
    if (!g_s.variety) return;
    cloud_shape(&cs);
    dz = g_s.cur.mid_h - cs.base;
    if (dz < 500.0f) return;
    wup = cs.kind <= 0.5f ? 2.0f : lerpf(2.0f, 12.0f, (cs.kind - 0.5f) * 2.0f);
    f = smooth(0.25f, 0.45f, cs.kind) / (2.0f * wup * dz);
    g_s.shear[0] = (g_s.mwind[0] - g_s.wind[0]) * f;
    g_s.shear[1] = (g_s.mwind[1] - g_s.wind[1]) * f;
}

/* The clouds' growth and fading: the volume slides along its height through the layer's profile at vz, so a feature
   (the base shape's Worley cell, a quarter of its tile) forms and goes in its lifetime: a stratiform deck's hours
   (3 h), a fair cumulus's 20 minutes, a cumulonimbus cell's 45 (Met Office, NOAA; docs/PORTING.md). Set at the
   session's first frame from its clouds (a rate that moved later would jump the clouds). */
static float clouds_vz(void) {
    CloudShape cs;
    float life, cell;
    cloud_shape(&cs);
    cell = 0.25f * (float)NV / fmaxf(cs.s_base, 1e-6f);
    life = cs.kind <= 0.5f ? lerpf(10800.0f, 1200.0f, sat(cs.kind * 2.0f)) : lerpf(1200.0f, 2700.0f, (cs.kind - 0.5f) * 2.0f);
    return cell / life;
}

/* The pannus' height and the deck's (m above the ground, a raining deck's) and the ground's roughness length z0 (open
   country): the wind's logarithmic profile u(z) ~ ln(z / z0) gives the pannus the share ln(PANNUS_H / z0) / ln(DECK_H /
   z0) of the deck's wind (0.94). */
#define PANNUS_H 450.0
#define DECK_H 750.0
#define Z0_GROUND 0.1

void sky_tick(float dt, double session_t) {
    /* The sky thickens and darkens before the rain comes: the conditions of the next ten minutes of weather time (the
       Variable weather's steps) when they are worse. */
    float c = fmaxf(weather_cond_now(), weather_cond_ahead(600.0f) - 0.03f), cov, kind, dark, k, sc = weather_scale();
    SkyRegime r;
    if (!sky_enabled()) return;
    if (dt < 0) dt = 0;
    if (dt > 0.25f) dt = 0.25f;
    g_s.clock += dt;
    g_s.session_t = session_t;
    memset(&r, 0, sizeof(r));
    if (g_s.variety) {
        /* The regime of the conditions, its coverage drifting slowly over the session (less toward a full cover). */
        regime_at(c, &r);
        r.cov = clampf(r.cov + 0.06f * session_drift((float)weather_time()) * (1.0f - smooth(0.85f, 1.0f, r.cov)), 0.0f, 1.0f);
        if (g_test_lay[0] >= 0) r.mid_cov = g_test_lay[0];
        if (g_test_lay[1] >= 0) r.mid_kind = g_test_lay[1];
        if (g_test_lay[2] >= 0) r.hi_cov = g_test_lay[2];
        if (g_test_lay[3] >= 0) r.hi_streak = g_test_lay[3];
        cov = r.cov;
        kind = r.kind;
        dark = r.dark;
    } else {
        clouds_of(c, &cov, &kind, &dark);
        session_sky((float)weather_time(), &cov, &kind);
    }
    if (g_s.test_cov >= 0) cov = g_s.test_cov;
    if (g_s.test_kind >= 0) kind = g_s.test_kind;
    k = 1.0f - expf(-dt / 8.0f);
    if (!g_s.smooth_set) {
        g_s.cov = cov;
        g_s.kind = kind;
        g_s.dark = dark;
        if (g_s.variety) g_s.cur = r;
        g_s.smooth_set = 1;
    } else {
        /* Toward the weather over about eight seconds (the conditions move by steps). */
        g_s.cov += (cov - g_s.cov) * k;
        g_s.kind += (kind - g_s.kind) * k;
        g_s.dark += (dark - g_s.dark) * k;
        if (g_s.variety) {
            int i, n = (int)(offsetof(SkyRegime, type) / sizeof(float));
            for (i = 0; i < n; i++) ((float *)&g_s.cur)[i] += (((float *)&r)[i] - ((float *)&g_s.cur)[i]) * k;
            g_s.cur.type = r.type;
        }
    }
    if (g_s.variety) {
        g_s.cur.cov = g_s.cov;
        g_s.cur.kind = g_s.kind;
        g_s.cur.dark = g_s.dark;
    }
    g_s.rain = weather_rain();
    /* The coverage's thresholds follow the kind of cloud and the anvil (their profile changes the columns' values),
       continuously. */
    thr_update();
    /* The atmosphere of the hour, once a frame for every view and step. */
    {
        uint64_t t0 = prof_now();
        frame_consts();
        g_s.cpu_us += prof_now() - t0;
        g_s.cpu_frames++;
    }
    /* The session's sky said once, three seconds in (the log; then with the "prof track" lines). */
    g_s.said_t += dt;
    if (!g_s.said_once && g_s.said_t > 3.0f) {
        char line[800];
        g_s.said_once = 1;
        sky_status(line, sizeof(line));
        glview_log(line);
    }
    /* The wind carries the clouds on the weather's clock (the session's time times its scale), and they slowly grow
       and fade (the volume's third axis): where they stand is the weather's time's, so that a replay shows them as the
       session had them. */
    (void)sc;
    shear_update();
    if (!g_s.vz_set) {
        g_s.vz = clouds_vz();
        g_s.vz_set = 1;
    }
    {
        double wt = weather_time(), pw = log(PANNUS_H / Z0_GROUND) / log(DECK_H / Z0_GROUND);
        g_s.off[0] = g_s.off0[0] + (double)g_s.wind[0] * wt;
        g_s.off[1] = g_s.off0[1] + (double)g_s.wind[1] * wt;
        g_s.off[2] = g_s.off0[2] + (double)g_s.vz * wt;
        g_s.poff[0] = g_s.off0[0] + 17000.0 + pw * (double)g_s.wind[0] * wt;
        g_s.poff[1] = g_s.off0[1] - 23000.0 + pw * (double)g_s.wind[1] * wt;
        for (int i = 0; i < 2; i++) {
            g_s.moff[i] = g_s.moff0[i] + (double)g_s.mwind[i] * wt;
            g_s.hoff[i] = g_s.hoff0[i] + (double)g_s.hwind[i] * wt;
        }
    }
    /* The bolt: a stroke and its return strokes over half a second, the flash of the scene with it. */
    if (g_s.bolt_on) {
        g_s.bolt_age += dt;
        if (g_s.bolt_age > 0.9f) g_s.bolt_on = 0;
    }
    if (g_s.test_every > 0) {
        g_s.test_t += dt;
        if (g_s.test_t >= g_s.test_every) {
            g_s.test_t = 0;
            sky_lightning(0.9f, 1.0f + 4.0f * rnd());
            if (g_s.test_az != 0) {
                /* An azimuth asked (the trailer's pictures): the bolt toward it, within 12 degrees. */
                float a = (g_s.test_az + 24.0f * (rnd() - 0.5f)) * 0.017453293f;
                g_s.bolt_pos[0] = g_s.bolt_dist * cosf(a);
                g_s.bolt_pos[2] = g_s.bolt_dist * sinf(a);
            }
        }
    } else if (g_s.test_every < 0) {
        /* skytest with S < 0 (pictures): a bolt held on, -S seconds of thunder away, toward the azimuth asked, its
           strokes going round every 0.4 s. */
        float d = -g_s.test_every * 343.0f, a = g_s.test_az * 0.017453293f;
        g_s.bolt_on = 1;
        g_s.bolt_i = 1.0f;
        g_s.bolt_dist = d;
        g_s.bolt_pos[0] = d * cosf(a);
        g_s.bolt_pos[2] = d * sinf(a);
        g_s.bolt_age = (float)fmod(g_s.clock, 0.4);
    }
    /* In a storm (~Sky Variety: a storm's darkness and a hard rain), flashes inside the clouds between the game's bolts,
       every 2 to 9 s, 2.5 to 14 km away (sheet lightning: no stroke to the ground, no thunder of the game's). */
    if (g_s.variety && g_s.dark > 0.85f && g_s.rain > 0.45f) {
        g_s.ic_t -= dt;
        if (g_s.ic_t <= 0) {
            float a = ic_rnd() * 6.2831853f, d = 2500.0f + 11500.0f * ic_rnd();
            g_s.ic_on = 1;
            g_s.ic_age = 0;
            g_s.ic_i = 0.45f + 0.55f * ic_rnd();
            g_s.ic_pos[0] = d * cosf(a);
            g_s.ic_pos[2] = d * sinf(a);
            g_s.ic_pos[1] = 0.15f + 0.5f * ic_rnd();
            g_s.ic_t = 2.0f + 7.0f * ic_rnd();
        }
    }
    if (g_s.ic_on) {
        g_s.ic_age += dt;
        if (g_s.ic_age > 0.9f) g_s.ic_on = 0;
    }
}

/* The bolt's flicker: strokes at 0, 0.07, 0.19 and 0.33 s, each fading in about 60 ms. */
static float bolt_flicker(float age) {
    static const float k_at[4] = {0.0f, 0.07f, 0.19f, 0.33f}, k_amp[4] = {1.0f, 0.55f, 0.8f, 0.35f};
    float v = 0;
    int i;
    for (i = 0; i < 4; i++) {
        float t = age - k_at[i];
        if (t >= 0) v += k_amp[i] * expf(-t / 0.06f);
    }
    return v > 1.0f ? 1.0f : v;
}

void sky_lightning(float intensity, float thunder_delay) {
    float d, a;
    if (!sky_enabled()) return;
    /* The thunder's delay says how far (sound at 343 m/s); without a thunder the bolt is beyond hearing. */
    d = thunder_delay >= 0 ? fmaxf(400.0f, 343.0f * thunder_delay) : 6000.0f + 6000.0f * rnd();
    a = rnd() * 6.2831853f;
    g_s.bolt_dist = d;
    g_s.bolt_pos[0] = d * cosf(a);
    g_s.bolt_pos[2] = d * sinf(a);
    g_s.bolt_i = intensity;
    g_s.bolt_age = 0;
    g_s.bolt_seed = rnd();
    g_s.bolt_on = 1;
}

float sky_thunder_distance(float delay) {
    return delay >= 0 ? fmaxf(400.0f, 343.0f * delay) : 8000.0f;
}

/* The exposure of the hour: the zenith's luminance brought most of the way to a fixed level (the eye's adaptation),
   down to the night's. */
static float exposure_of(float zen_lum) {
    float e = 0.6f / fmaxf(zen_lum, 1e-7f);
    float day = 0.6f / 0.12f;
    return fminf(day * powf(e / day, 0.75f), 4000.0f);
}

/* The camera's sun through the clouds (Beer-Lambert along the sun's ray, the shape without its detail). */
static float sun_visibility(const float eye[3], float ground_y, const float L[3]) {
    CloudShape s;
    float camh = eye[1] - ground_y, t0, t1, st, od = 0;
    int i;
    cloud_shape(&s);
    if (!g_s.atlas || L[1] < 0.01f) return 1.0f;
    if (s.cov < 0.01f && !(g_s.variety && (g_s.cur.mid_cov > 0.002f || g_s.cur.hi_cov > 0.002f))) return 1.0f;
    t0 = fmaxf(0.0f, (s.base - camh) / L[1]);
    t1 = fmaxf(0.0f, (s.top - camh) / L[1]);
    if (t1 - t0 > 30000.0f) t1 = t0 + 30000.0f;
    st = (t1 - t0) / 24.0f;
    for (i = 0; i < 24; i++) {
        float t = t0 + st * ((float)i + 0.5f), w[3], y = camh + L[1] * t;
        w[0] = eye[0] + L[0] * t + (float)g_s.off[0];
        w[1] = y + (float)g_s.off[2];
        w[2] = eye[2] + L[2] * t + (float)g_s.off[1];
        {
            float d = cloud_at(&s, w, (y - s.base) / (s.top - s.base));
            /* ~True Cloud Shadows with ~Sky Cloud Map: the view's extinction (its sharp edges) */
            if (g_tcs > 0 && g_map_on > 0) d = sat(d * 3.0f);
            od += d * s.sigma * st;
        }
        if (od > 12.0f) break;
    }
    /* Forward scattering lets part of the light through a thin cloud's edge (the silver lining); the middle and high
       layers over the camera along the sun (~Sky Variety). */
    {
        float v = expf(-od * 0.7f);
        const SkyRegime *r = &g_s.cur;
        if (g_s.variety && sky_cloud_layers_on()) {
            /* ~Sky Cloud Layers: the layers' depth along the sun, as their shadows' (k_layer_shadow) */
            float ly = fmaxf(L[1], 0.1f), mo[2], ho[2];
            int k;
            for (k = 0; k < 2; k++) {
                mo[k] = (float)fmod(g_s.moff[k], 1200000.0);
                ho[k] = (float)fmod(g_s.hoff[k], 1200000.0);
            }
            if (r->mid_cov > 0.002f) v *= expf(-mid_tau(eye[0] + L[0] * (r->mid_h - camh) / L[1] + mo[0], eye[2] + L[2] * (r->mid_h - camh) / L[1] + mo[1]) / ly);
            if (r->hi_cov > 0.002f) v *= expf(-high_tau(eye[0] + L[0] * (r->hi_h - camh) / L[1] + ho[0], eye[2] + L[2] * (r->hi_h - camh) / L[1] + ho[1]) / ly);
            return v;
        }
        if (g_s.variety && r->mid_cov > 0.002f)
            v *= 1.0f - 0.85f * sat(mid_density(eye[0] + L[0] * (r->mid_h - camh) / L[1] + (float)g_s.moff[0], eye[2] + L[2] * (r->mid_h - camh) / L[1] + (float)g_s.moff[1]) * r->mid_op);
        if (g_s.variety && r->hi_cov > 0.002f)
            v *= 1.0f - 0.45f * high_density(eye[0] + L[0] * (r->hi_h - camh) / L[1] + (float)g_s.hoff[0], eye[2] + L[2] * (r->hi_h - camh) / L[1] + (float)g_s.hoff[1]) * r->hi_op;
        return v;
    }
}

/* ~True Cloud Shadows: the sun's share on the ground about the camera, the mean of sun_visibility on 8 x 8 points 1 km
   apart about the camera's kilometre (the camera moving within it moves none), two points a frame in turn (the whole
   grid in 32 frames; all of it at the first call of a session): the light the clouds take from the sun over the ground
   the camera sees, which their lit sides give back to the sky's light. */
static float area_sun(const float eye[3], const float L[3]) {
    float cx = floorf(eye[0] / AREA_STEP + 0.5f) * AREA_STEP, cz = floorf(eye[2] / AREA_STEP + 0.5f) * AREA_STEP, sum = 0;
    int i, n = g_area.full ? 2 : AREA_N * AREA_N;
    for (i = 0; i < n; i++) {
        int j = g_area.next;
        float p[3] = {cx + ((float)(j % AREA_N) - 3.5f) * AREA_STEP, g_s.ground + 2.0f, cz + ((float)(j / AREA_N) - 3.5f) * AREA_STEP};
        g_area.v[j] = sun_visibility(p, g_s.ground, L);
        g_area.next = (j + 1) % (AREA_N * AREA_N);
    }
    g_area.full = 1;
    for (i = 0; i < AREA_N * AREA_N; i++) sum += g_area.v[i];
    return sum / (float)(AREA_N * AREA_N);
}

/* What the atmosphere gives for the hour, worked out once a frame (sky_tick; the views and the steps read it): the
   sun's transmittance at the camera and at the zenith, the zenith's radiance now and at noon (the scene's light), the
   moon, the clouds' key light, the zenith's light with the moon and the airglow (the clouds' ambient), the exposure. */
static struct {
    int set;
    float sun[3];
    float Tn[3], Tz[3], noon[3], now[3];
    float moon[3], lit, moon_i;
    float key[3], keyc[3], zl[3];
} g_f;

static void frame_consts(void) {
    const SkySun *s = &g_s.sun;
    float zen[3] = {0, 1, 0}, p[3] = {0, RE + 300.0f, 0}, p2[3] = {0, RE + 2000.0f, 0}, Tk[3], nl[3], night, l;
    float sun_i = s->ok ? SUN_I : 0.0f;
    int k;
    if (!g_f.set) {
        sunlight(p, zen, g_f.Tz);
        atmo(zen, zen, SUN_I, 300.0f, g_f.noon);
    }
    g_f.set = 1;
    memcpy(g_f.sun, s->sun, sizeof(g_f.sun));
    sunlight(p, s->sun, g_f.Tn);
    atmo(zen, s->sun, SUN_I, 300.0f, g_f.now);
    moon_of(g_f.moon, &g_f.lit);
    /* The moon's light in the air only while the sun's is faint (else nothing it adds shows: one march saved). */
    g_f.moon_i = SUN_I * 2.5e-6f * 60.0f * g_f.lit * smooth(-0.05f, 0.05f, g_f.moon[1]) * (1.0f - smooth(-0.10f, 0.0f, s->sun[1]));
    /* The clouds' light: the sun while it lights them, the moon at night. */
    night = 1.0f - smooth(-0.10f, -0.02f, s->sun[1]);
    if (night < 0.5f) {
        sunlight(p2, s->sun, Tk);
        for (k = 0; k < 3; k++) {
            g_f.key[k] = s->sun[k];
            g_f.keyc[k] = sun_i * Tk[k];
        }
    } else {
        sunlight(p2, g_f.moon, Tk);
        for (k = 0; k < 3; k++) {
            g_f.key[k] = g_f.moon[k];
            g_f.keyc[k] = g_f.moon_i * Tk[k];
        }
    }
    if (g_f.key[1] < 0.02f) g_f.key[1] = 0.02f;
    l = sqrtf(g_f.key[0] * g_f.key[0] + g_f.key[1] * g_f.key[1] + g_f.key[2] * g_f.key[2]);
    for (k = 0; k < 3; k++) g_f.key[k] /= l;
    /* The zenith's light: the sun's (already above), the moon's, the airglow. */
    atmo(zen, g_f.moon, g_f.moon_i, 300.0f, nl);
    for (k = 0; k < 3; k++) g_f.zl[k] = (s->ok ? g_f.now[k] : 0.0f) + nl[k] + 0.00012f * (k == 2 ? 2.0f : 1.0f);
    g_s.exposure = exposure_of(lum(g_f.zl));
}

void sky_scene_light(const float eye[3], const SkyLight *game, const SkyLight *day, const SkyLight *night, SkyLight *out) {
    const SkySun *s = &g_s.sun;
    const float *Tn = g_f.Tn, *Tz = g_f.Tz, *sky_noon = g_f.noon, *sky_now = g_f.now;
    float vis, cover, rainy, h, ambr[3], fl, clear_sun[3], sun_clouds = 1.0f;
    uint64_t t0;
    int k;
    *out = *game;
    out->fog_scale = 1.0f;
    g_s.sun_share = 1.0f;
    g_s.ratio = g_s.day_scale = 1.0f;
    if (!g_s.light || !s->ok) return;
    /* The rain and its mist bring the fog nearer: half the distances in a downpour. */
    out->fog_scale = 1.0f - 0.5f * g_s.rain;
    if (!g_f.set) frame_consts();
    t0 = prof_now();
    h = s->sun[1];
    /* The sun's colour through the air of its height (frame_consts), from the GDB's full day at the zenith. (The march
       takes ~True Cloud Shadows' extinction: its choice read first.) */
    (void)sky_true_cloud_shadows_on();
    vis = sun_visibility(eye, g_s.ground, s->sun);
    /* Smoothed over a quarter of a second: the clouds move continuously but the march is coarse. */
    g_s.sun_vis += (vis - g_s.sun_vis) * 0.25f;
    g_s.area_vis = -1.0f;
    if (sky_true_cloud_shadows_on() && g_cs.ok > 0) g_s.area_vis = area_sun(eye, s->sun);
    cover = smooth(0.55f, 0.95f, g_s.cov);
    /* An altostratus veil (~Sky Variety) spreads the light as a low deck does, by its opacity. */
    if (g_s.variety) cover = fmaxf(cover, 0.8f * g_s.cur.mid_cov * g_s.cur.mid_op * (1.0f - 0.6f * g_s.cur.mid_kind));
    rainy = g_s.dark;
    {
        /* With the clouds' shadow map (~Cloud Shadows) each pixel's sun is dimmed by the clouds over it: the colour is the
           clear sky's. */
        float horizon = smooth(-0.015f, 0.06f, h), share = g_s.sun_vis * (1.0f - 0.85f * cover);
        int per_pixel = g_cs.ok > 0 && port_on(PORT_CLOUD_SHADOWS);
        float clouds = per_pixel ? 1.0f : share;
        g_s.sun_share = per_pixel ? share : 1.0f;
        for (k = 0; k < 3; k++) {
            clear_sun[k] = day->sun[k] * (Tz[k] > 1e-6f ? Tn[k] / Tz[k] : 0.0f) * horizon;
            out->sun[k] = clear_sun[k] * clouds;
            g_s.sun_clear[k] = clear_sun[k];
        }
        g_s.share_cam = share;
        sun_clouds = clouds;
    }
    /* The ambient: the GDB's night under it, toward its full day with the sky's light (the zenith's radiance against
       noon's), bluer at dusk; the light the clouds take from the sun given back diffuse; darker under rain. */
    for (k = 0; k < 3; k++) {
        float r = sky_noon[k] > 1e-9f ? sky_now[k] / sky_noon[k] : 0.0f;
        /* Seen as the sky is (the eye adapts: the exposure goes as the zenith's light to the power 0.25), the scene's ambient
           follows the zenith's light to about that power. */
        ambr[k] = sat(powf(fmaxf(r, 0.0f), 0.3f));
    }
    for (k = 0; k < 3; k++) {
        /* (~True Cloud Shadows: by the clouds over the ground about the camera, not over its own sun: a cloud's shadow
           takes the sun's direct light where it falls, and only there) */
        float seen = g_s.area_vis >= 0.0f ? g_s.area_vis : g_s.sun_vis;
        float lost = day->sun[k] * (1.0f - seen * (1.0f - 0.85f * cover)) * smooth(-0.02f, 0.25f, h);
        out->ambient[k] = night->ambient[k] + (day->ambient[k] - night->ambient[k]) * ambr[k] + 0.30f * lost;
        /* Under the rain darker and colder (a grey-blue light). */
        static const float k_cold[3] = {0.93f, 0.97f, 1.02f};
        out->ambient[k] *= (1.0f - 0.55f * rainy) * (1.0f + (k_cold[k] - 1.0f) * rainy);
        g_s.amb_back[k] = 0.30f * lost * (1.0f - 0.55f * rainy) * (1.0f + (k_cold[k] - 1.0f) * rainy);
        if (out->ambient[k] < night->ambient[k] * 0.6f) out->ambient[k] = night->ambient[k] * 0.6f;
    }
    {
        /* The scene's light on level ground as drawn (the ambient, the sun at its height times its share at the camera),
           against the same hour's under a clear sky (the clouds' and the rain's light left out, the ambient's own law of
           the hour kept), the lightning's flash left out: how much the weather darkens the scene, 1 under a clear sky.
           The beams' exposure reads it (lights.c beam_exposure: the eye adapts to the scene's own light). */
        float hs = h > 0.0f ? h : 0.0f, amb_clear[3], now, clear, sky;
        for (k = 0; k < 3; k++) amb_clear[k] = night->ambient[k] + (day->ambient[k] - night->ambient[k]) * ambr[k];
        now = lum(out->ambient) + lum(out->sun) * g_s.sun_share * hs;
        clear = lum(amb_clear) + lum(clear_sun) * hs;
        g_s.ratio = clear > 1e-6f ? fminf(now / clear, 1.0f) : 1.0f;
        if (!(g_s.ratio > 0.0f)) g_s.ratio = 1.0f;
        /* The mods' measure of the day (their environment map's light): the sky's light, the scene's ambient, against
           the clear sky's at the hour, never above it. An overcast sky is as bright as a clear one away from the sun or
           brighter (CIE's overcast sky: its zenith 9 / (7 pi) of its horizontal illuminance, 300 + 21,000 sin h lux
           by Krochmann and Seidl: 8,400 cd/m2 at a 75 degree sun, a clear sky's blue 2,000 to 8,000), the sun's own
           light lost to the clouds aside: here the ambient takes back 0.3 of that light, the rain darkens it. */
        sky = lum(amb_clear) > 1e-6f ? fminf(lum(out->ambient) / lum(amb_clear), 1.0f) : 1.0f;
        g_s.day_scale = (sky > 0.0f ? sky : 1.0f) / fmaxf(sun_clouds, 0.02f);
        memcpy(g_s.amb_now, out->ambient, sizeof(g_s.amb_now));
        for (k = 0; k < 3; k++) g_s.sun_now[k] = out->sun[k] * g_s.sun_share;
    }
    /* The fog: the hour's (the game's), greyer and darker under the clouds, to match their base. */
    {
        float g = lum(game->fog), dim = (1.0f - 0.35f * cover) * (1.0f - 0.45f * rainy);
        for (k = 0; k < 3; k++) out->fog[k] = lerpf(game->fog[k], g, 0.9f * cover) * dim;
    }
    /* The lightning's flash. */
    fl = g_s.bolt_on ? bolt_flicker(g_s.bolt_age) * g_s.bolt_i * (g_s.bolt_dist < 3000.0f ? 1.0f : 3000.0f / g_s.bolt_dist) : 0.0f;
    if (!g_s.bolt_on && g_s.ic_on) {
        float d = sqrtf(g_s.ic_pos[0] * g_s.ic_pos[0] + g_s.ic_pos[2] * g_s.ic_pos[2]);
        fl = bolt_flicker(g_s.ic_age) * g_s.ic_i * 0.45f * fminf(1.0f, 2500.0f / fmaxf(d, 1.0f));
    }
    g_s.flash = fl;
    for (k = 0; k < 3; k++) {
        static const float k_fc[3] = {0.32f, 0.35f, 0.45f};
        out->ambient[k] += fl * k_fc[k];
        out->fog[k] += fl * 0.35f * k_fc[k];
        out->ambient[k] = sat(out->ambient[k]);
        out->sun[k] = sat(out->sun[k]);
        out->fog[k] = sat(out->fog[k]);
    }
    g_s.cpu_us += prof_now() - t0;
}

/* ---- ~Directional Light (the port's design; docs/PORTING.md "Directional light") ----
   The sky's light on six directions from the atmosphere above (atmo, single scattering, integrated over the sky's half
   sphere: 8 x 16 directions, again when the sun has moved by a quarter of a degree), the sun's through the air
   (sunlight), the ground's bounce; the low clouds' overcast (and an altostratus veil) moves it toward the overcast sky's
   (CIE's: its radiance (1 + 2 sin) / 3 of its zenith's; a wall gets 0.396 of level ground's). Single scattering
   leaves out the light scattered again: the sky's share of the light on level ground is taken DL_SHARE times its
   own. */
#define DL_BOUNCE 0.08f     /* the ground's albedo for its bounce: asphalt 0.1, grass 0.2, less what stands about a car */
#define DL_BOUNCE_SUN 0.25f /* the share of the sun's light on the ground a face turned from the sky sees: the ground
                               about it lies mostly in its own shadow and its neighbours' (a roof's underside, a car's
                               flank, a stand's back) */
#define DL_SHARE 2.0f       /* the clear sky's light on level ground, times the single scattering's */

static struct {
    int ok;
    float L[3];
    float sun[3];  /* the sun's irradiance across its rays at the ground (SUN_I x the air's transmittance) */
    float E[6][3]; /* the clear sky's irradiance on +x, -x, +y, -y, +z, -z (single scattering) */
    float info[8]; /* the journal's: the ambient's factor, the sun's (G), the cube's walls and floor (G) */
} g_dl;

static void dl_integrate(const float L[3]) {
    enum { NT = 8, NP = 16 };
    float p[3] = {0.0f, RE + 300.0f, 0.0f}, T[3];
    int i, j, a, k;
    memset(g_dl.E, 0, sizeof(g_dl.E));
    for (i = 0; i < NT; i++) {
        float th = ((float)i + 0.5f) / (float)NT * 1.5707963f, st = sinf(th), ct = cosf(th);
        for (j = 0; j < NP; j++) {
            float ph = ((float)j + 0.5f) / (float)NP * 6.2831853f, d[3], r[3], w = st * (1.5707963f / (float)NT) * (6.2831853f / (float)NP);
            d[0] = st * cosf(ph);
            d[1] = ct;
            d[2] = st * sinf(ph);
            atmo(d, L, SUN_I, 300.0f, r);
            for (a = 0; a < 6; a++) {
                float c = d[a >> 1] * ((a & 1) ? -1.0f : 1.0f);
                if (c <= 0.0f) continue;
                for (k = 0; k < 3; k++) g_dl.E[a][k] += r[k] * c * w;
            }
        }
    }
    sunlight(p, L, T);
    for (k = 0; k < 3; k++) g_dl.sun[k] = SUN_I * T[k];
    memcpy(g_dl.L, L, sizeof(g_dl.L));
    g_dl.ok = 1;
}

static float dl_lin(float x) {
    return x > 0.0f ? powf(x, 2.2f) : 0.0f;
}

void sky_dir_light(const float L[3], const float amb[3], const float sun[3], float *on, float sunk[3], float cube[6][4]) {
    float h = L[1], w = smooth(0.0f, 0.08f, h), c = 0.0f, A, S, G, up, share, ka = 1.0f;
    int a, k;
    *on = 0.0f;
    for (k = 0; k < 3; k++) sunk[k] = 1.0f;
    for (a = 0; a < 6; a++)
        for (k = 0; k < 4; k++) cube[a][k] = 1.0f;
    memset(g_dl.info, 0, sizeof(g_dl.info));
    if (!port_on(PORT_DIRECTIONAL_LIGHT) || !(w > 0.0f)) return;
    if (!g_dl.ok || L[0] * g_dl.L[0] + L[1] * g_dl.L[1] + L[2] * g_dl.L[2] < 0.99999f) dl_integrate(L);
    /* the overcast's share: the low clouds' cover, an altostratus veil by its opacity (as ~Sky Scene Light's) */
    if (sky_enabled()) {
        c = smooth(0.45f, 0.95f, g_s.cov);
        if (g_s.variety) c = fmaxf(c, 0.8f * g_s.cur.mid_cov * g_s.cur.mid_op * (1.0f - 0.6f * g_s.cur.mid_kind));
    }
    /* The cube, each channel: the sky on a direction against level ground's, the ground's bounce from below (the light
       it gets: the sky's, and the sun's on the part of it a face in the shade sees lit), mixed toward the overcast's. */
    for (k = 0; k < 3; k++) {
        float e_up = fmaxf(DL_SHARE * g_dl.E[2][k], 1e-6f), sky_k = DL_SHARE * 1.0f, ground_c, ground_o;
        ground_c = DL_BOUNCE * (DL_BOUNCE_SUN * g_dl.sun[k] * h + e_up) / e_up;
        ground_o = DL_BOUNCE;
        for (a = 0; a < 6; a++) {
            float ny = a == 2 ? 1.0f : a == 3 ? -1.0f : 0.0f;
            float clear = (a == 3 ? 0.0f : sky_k * g_dl.E[a][k] / e_up) + ground_c * 0.5f * (1.0f - ny);
            float over = (a == 2 ? 1.0f : a == 3 ? 0.0f : 0.396f) + ground_o * 0.5f * (1.0f - ny);
            cube[a][k] = clear + (over - clear) * c;
        }
    }
    /* The ambient never more than the sky's share of the light on level ground at the sun's height (the game's sum in
       the display's values, in linear light): a track whose ambient is most of its light lights its shade less, its
       sun more. */
    A = lum(amb);
    S = lum(sun);
    G = fminf(1.0f, S * h + A);
    up = DL_SHARE * lum(g_dl.E[2]);
    share = up / fmaxf(up + lum(g_dl.sun) * h, 1e-6f);
    share = share + (1.0f - share) * c;
    if (dl_lin(A) > 1e-6f && dl_lin(A) > share * dl_lin(G)) ka = share * dl_lin(G) / dl_lin(A);
    for (a = 0; a < 6; a++)
        for (k = 0; k < 3; k++) cube[a][k] *= ka;
    /* The sun: in linear light, level ground lit as the game's (its value in the sun, held to 1), never less than the
       game's sun itself. */
    for (k = 0; k < 3; k++) {
        float g = fminf(1.0f, sun[k] * h + amb[k]), s = dl_lin(sun[k]), sl = (dl_lin(g) - dl_lin(amb[k]) * ka) / fmaxf(h, 1e-3f);
        sunk[k] = s > 1e-5f ? fminf(fmaxf(sl / s, 1.0f), 4.0f) : 1.0f;
    }
    *on = w;
    g_dl.info[0] = ka;
    g_dl.info[1] = (sunk[0] * 0.2126f + sunk[1] * 0.7152f + sunk[2] * 0.0722f);
    g_dl.info[2] = lum(cube[2]);
    g_dl.info[3] = 0.25f * (lum(cube[0]) + lum(cube[1]) + lum(cube[4]) + lum(cube[5]));
    g_dl.info[4] = lum(cube[3]);
    g_dl.info[5] = c;
    g_dl.info[6] = share;
}

void sky_dir_light_info(float out[8]) {
    memcpy(out, g_dl.info, sizeof(g_dl.info));
}

static float fog_factor(const float fog[4], float d) {
    int mode = (int)lrintf(fog[3]);
    if (mode <= 0) return 1.0f;
    if (mode == 1) return fog[1] > fog[0] ? sat((fog[1] - d) / (fog[1] - fog[0])) : (d < fog[1] ? 1.0f : 0.0f);
    if (mode == 2) return expf(-fog[2] * d);
    return expf(-(fog[2] * d) * (fog[2] * d));
}

void sky_params(const float eye[3], float ground_y, const float fog[4], const float fog_color[3], float dome_distance, GfxSkyParams *out) {
    const SkySun *s = &g_s.sun;
    CloudShape cs;
    const float *moon = g_f.moon, *key = g_f.key, *keyc = g_f.keyc, *zl = g_f.zl;
    float moon_i, sun_i = s->ok ? SUN_I : 0.0f;
    uint64_t t0 = prof_now();
    int k;
    (void)fog_color;
    memset(out, 0, sizeof(*out));
    g_s.ground = ground_y;
    if (!g_f.set) frame_consts();
    cloud_shape(&cs);
    if (g_test_layers & 8) cs.cov = 0.0f;
    moon_i = g_f.moon_i;
    /* Row 0, 1: the sun and the moon (direction, intensity for the air). */
    for (k = 0; k < 3; k++) {
        out->v[0][k] = s->sun[k];
        out->v[1][k] = moon[k];
    }
    out->v[0][3] = sun_i;
    out->v[1][3] = moon_i;
    /* Row 2, 3: the clouds' light, the sun while it lights them, the moon at night: direction and colour. */
    for (k = 0; k < 3; k++) {
        out->v[2][k] = key[k];
        out->v[3][k] = keyc[k];
    }
    /* Row 4: the camera, the ground's height. Row 5: the wind's offsets and the clock. */
    for (k = 0; k < 3; k++) out->v[4][k] = eye[k];
    out->v[4][3] = ground_y;
    out->v[5][0] = (float)fmod(g_s.off[0], 9600.0 * 50.0);
    out->v[5][1] = (float)fmod(g_s.off[1], 9600.0 * 50.0);
    out->v[5][2] = (float)fmod(g_s.off[2], 9600.0 * 50.0);
    out->v[5][3] = (float)fmod(g_s.clock, 3600.0);
    /* Row 6, 7, 8: the clouds. */
    out->v[6][0] = cs.cov;
    out->v[6][1] = cs.kind;
    out->v[6][2] = cs.sigma;
    out->v[6][3] = cs.dark;
    out->v[7][0] = cs.base;
    out->v[7][1] = cs.top;
    out->v[7][2] = cs.var;
    out->v[7][3] = cs.detail;
    out->v[8][0] = cs.s_base;
    out->v[8][1] = cs.s_map;
    out->v[8][2] = cs.s_detail;
    out->v[8][3] = (float)g_s.steps;
    /* Row 9, 10: the clouds' ambient from above (the zenith's sky) and below (the ground's light), the exposure, the
       stars' brightness. */
    for (k = 0; k < 3; k++) {
        /* Under a cover the clouds are lit by the light they scatter themselves: the zenith's light greyed. */
        float zg = lerpf(zl[k], lum(zl) * 1.05f, smooth(0.5f, 1.0f, cs.cov));
        out->v[9][k] = zg * 1.1f * (1.0f - 0.6f * cs.dark);
        out->v[10][k] = zg * 0.45f * (1.0f - 0.7f * cs.dark) + g_s.flash * 0.02f;
        if (g_s.variety) {
            /* ~Sky Variety: a storm's clouds darker and slate-coloured (the light they let through is greenish-blue). */
            static const float k_slate[3] = {0.82f, 0.95f, 1.08f};
            float st = smooth(0.8f, 1.0f, cs.dark);
            out->v[9][k] *= (1.0f - 0.3f * st) * (1.0f + (k_slate[k] - 1.0f) * st);
            out->v[10][k] *= (1.0f - 0.45f * st) * (1.0f + (k_slate[k] - 1.0f) * st);
        }
    }
    /* Under a cover the eye adapts to its lower light: the sky's exposure up to 1.5 times the clear sky's. */
    out->v[9][3] = g_s.exposure * (1.0f + 0.5f * smooth(0.5f, 1.0f, cs.cov));
    /* ~Sky Variety: under a storm the eye does not adapt as far (the sky stays dark). */
    if (g_s.variety) out->v[9][3] *= 1.0f - 0.4f * smooth(0.8f, 1.0f, cs.dark);
    out->v[10][3] = (1.0f - smooth(-0.12f, -0.02f, s->sun[1])) * 0.0035f;
    /* Row 11: the scene's fog on the dome: the game's own veil of it (its fog at the dome's distance), whole at the
       horizon and down to a share of it at the band's height (sine of the elevation) and above; the clouds' aerial
       distance. */
    {
        float f2 = fog_factor(fog, 2000.0f), fd = fog_factor(fog, dome_distance);
        out->v[11][0] = 0.40f;
        out->v[11][1] = 0.35f - 0.25f * smooth(0.6f, 1.0f, cs.cov);
        out->v[11][2] = 40000.0f * (0.25f + 0.75f * f2) * (1.0f - 0.6f * g_s.rain);
        if (g_s.variety) out->v[11][2] = 40000.0f * (0.45f + 0.55f * f2) * (1.0f - 0.35f * g_s.rain) / fmaxf(g_s.cur.haze, 0.5f);
        out->v[11][3] = 1.0f - fd;
        g_s.aerial = out->v[11][2];
    }
    /* Row 12, 13: the bolt (world foot x, the clouds' base y, z, intensity; seed, distance, age). */
    if (g_s.bolt_on) {
        float fl = bolt_flicker(g_s.bolt_age) * g_s.bolt_i;
        out->v[12][0] = eye[0] + g_s.bolt_pos[0];
        out->v[12][1] = ground_y + cs.base + 200.0f;
        out->v[12][2] = eye[2] + g_s.bolt_pos[2];
        out->v[12][3] = fl;
        out->v[13][0] = g_s.bolt_seed;
        out->v[13][1] = g_s.bolt_dist;
        out->v[13][2] = g_s.bolt_age;
        out->v[13][3] = 0.35f + 0.65f * fog_factor(fog, g_s.bolt_dist);
        /* Row 19: the clouds lit from inside by it. */
        out->v[19][0] = fl * 2.5f;
        out->v[19][1] = fl * 2.7f;
        out->v[19][2] = fl * 3.2f;
        out->v[19][3] = g_s.variety ? 2500.0f : 1500.0f;
    } else if (g_s.ic_on) {
        /* A storm's flash inside the clouds (~Sky Variety): no stroke (row 12's intensity 0), the clouds lit about it. */
        float fl = bolt_flicker(g_s.ic_age) * g_s.ic_i;
        out->v[12][0] = eye[0] + g_s.ic_pos[0];
        out->v[12][1] = ground_y + cs.base + g_s.ic_pos[1] * (cs.top - cs.base);
        out->v[12][2] = eye[2] + g_s.ic_pos[2];
        out->v[12][3] = 0.0f;
        out->v[19][0] = fl * 3.0f;
        out->v[19][1] = fl * 3.2f;
        out->v[19][2] = fl * 3.8f;
        out->v[19][3] = 3000.0f;
    }
    if (g_s.variety) {
        /* ~Sky Variety: a flash's light against the eye's adaptation (at night the exposure is a thousand times the
           day's: the flash as bright as by day, not a thousand times more). */
        float fsc = fminf(1.0f, 8.0f / fmaxf(g_s.exposure, 1e-3f));
        for (k = 0; k < 3; k++) out->v[19][k] *= fsc;
    }
    /* Row 14, 15: the celestial frame (the stars turn about the world's axis with the hour). */
    for (k = 0; k < 3; k++) {
        out->v[14][k] = s->pole[k];
        out->v[15][k] = s->east[k];
    }
    out->v[14][3] = s->hour_angle;
    out->v[15][3] = 1.0f;
    /* Row 16: the moon's disc (its light, its angular radius). */
    for (k = 0; k < 3; k++) out->v[16][k] = (k == 2 ? 0.95f : 1.0f) * SUN_I * 0.0045f * smooth(-0.02f, 0.02f, moon[1]);
    out->v[16][3] = MOON_RADIUS;
    /* Row 17: the sun's disc (radius, radiance), the airglow, the rain's darkness. Row 18: the air (altitude of the
       eye for it, the haze's density x). */
    out->v[17][0] = SUN_RADIUS;
    out->v[17][1] = 2500.0f;
    out->v[17][2] = 0.000015f;
    out->v[17][3] = g_s.rain;
    /* Row 20, 21: the coverage's thresholds (shares 1/4, 1/2, 3/4, 1; and 0). */
    for (k = 0; k < 4; k++) out->v[20][k] = g_s.thr[k + 1];
    out->v[21][0] = g_s.thr[0];
    out->v[21][1] = cs.anvil;
    /* Row 21's third: ~Sky Cloud Volume (the clouds' light resolved at their surface). */
    out->v[21][2] = g_s.volume ? 1.0f : 0.0f;
    out->v[18][0] = 300.0f;
    out->v[18][1] = (1.0f + 2.0f * (1.0f - fog_factor(fog, 4000.0f))) * (g_s.variety ? g_s.cur.haze : 1.0f);
    if (post_on(&g_post.haze)) {
        /* ~Sky Haze: the haze grown by the humidity (C. A. Brock et al. 2016, Atmos. Chem. Phys. 16, 4987: the aerosols'
           scattering f(RH) = (1 - RH)^-gamma, gamma about 0.46 to 0.58: 0.5 here), against the textbook's at 50 %. The
           humidity of the weather: 50 % under a clear sky, toward 80 % under an overcast (its climatological mean), 95 %
           in a downpour. */
        float rh = fminf(0.5f + 0.3f * sat(g_s.cov) + 0.15f * sat(g_s.rain), 0.95f);
        out->v[18][1] *= powf((1.0f - rh) / 0.5f, -0.5f);
        out->v[18][2] = g_ms_max;
        out->v[18][3] = g_ms_ok ? 1.0f : 0.0f;
    } else {
        out->v[18][2] = out->v[18][3] = 0.0f;
    }
    g_s.haze_row = out->v[18][1];
    layer_rows(out);
    map_row(out);
    lean_rows(&cs, out);
    g_s.cpu_us += prof_now() - t0;
}

/* ---- the light sky (~Light Sky: PORTING "A light dynamic sky on the console (port choice)") ----
   The clear air of the hour without the clouds' march, for a GPU that has no room for it (the console's): the sky's
   colour for each direction as the dynamic sky finds it (the same atmosphere, exposure, tone curve and display gamma;
   the key light's alone, the sun, or the moon when its light in the air is the larger, and the airglow), worked out by
   the processor into a table of 64 x 32 texels that the dome's program reads by the direction's angle phi from the key
   light's azimuth (u = sin(phi / 2): finer about the light) and its height (v = sqrt of the elevation's sine: finer at
   the horizon). For a given height of the eye's ray the air along it is the same whatever its azimuth (its samples'
   heights, densities and transmittance toward the eye): a row of the table computes them once, then each texel only
   reads the light's transmittance at each sample (a table of it made once a run, sunlight's law) and the phases. A new
   table is made, a few rows a frame, when the key light has moved by a tenth of a degree or the exposure by 2 % (the
   first one whole); the sun's disc and corona and the moon's disc, its phase lit by the sun, are drawn by the program
   at the frame's sun and moon; the game's veil of the dome by the scene's fog. No cloud, no star: the track's own
   layers of SKYBOXI are drawn over it as the game draws them. */
#define LITE_W 64
#define LITE_H 32
#define LITE_ROWS_A_FRAME 8
#define LITE_N 12 /* samples along the eye's ray (the dynamic sky's) */
#define LITE_LUT_MU 64
#define LITE_LUT_H 32

static struct {
    float lut[LITE_LUT_H][LITE_LUT_MU][3]; /* the air's transmittance toward a light: mu -0.25..1, height 0..60 km */
    int lut_ok;
    uint8_t px[LITE_H][LITE_W][4]; /* the table being made */
    int row;                       /* its next row, -1: none being made */
    float key[3], key_i, expo;     /* the table being made: its key light, the light's intensity, the exposure */
    int key_moon;
    unsigned tex;                  /* the table shown */
    float shown_key[3], shown_expo;
    int shown_moon;
    unsigned frame;                /* the frame whose rows were made */
    float at_sun[3];               /* the sun when the hour's values below were worked out */
    int at_ok;
    float disc[3], corona[3], moon_disc[3]; /* the discs as the display shows them (rows 2, 3, 5) */
    unsigned consts;               /* the hour's values worked out (port tool, the "prof sky:" line) */
    uint64_t us, lut_us, table_us, table_t0; /* the processor: this block's, the transmittance's table, the last table */
    unsigned frames, tables, tables_block;
} g_lite = {.row = -1};

static void lite_lut(void) {
    uint64_t t0 = prof_now();
    int i, j;
    for (j = 0; j < LITE_LUT_H; j++)
        for (i = 0; i < LITE_LUT_MU; i++) {
            float u = (float)i / (float)(LITE_LUT_MU - 1), v = (float)j / (float)(LITE_LUT_H - 1), mu = u * u * 1.25f - 0.25f,
                  h = v * v * 60000.0f;
            float p[3] = {0, RE + h, 0}, L[3] = {sqrtf(fmaxf(0.0f, 1.0f - mu * mu)), mu, 0};
            sunlight(p, L, g_lite.lut[j][i]);
        }
    g_lite.lut_ok = 1;
    g_lite.lut_us = prof_now() - t0;
}

/* The air's transmittance toward a light from a point at the radius r (planet frame) whose direction makes mu with it
   (the table's, read between its texels; 0 under the table's lowest angle). */
static void lite_trans(float r, float mu, float out[3]) {
    float u, v, fu, fv;
    int iu, iv, k;
    if (mu < -0.25f) {
        out[0] = out[1] = out[2] = 0.0f;
        return;
    }
    u = sqrtf(fminf((mu + 0.25f) / 1.25f, 1.0f)) * (float)(LITE_LUT_MU - 1);
    v = sqrtf(clampf((r - RE) / 60000.0f, 0.0f, 1.0f)) * (float)(LITE_LUT_H - 1);
    iu = (int)u;
    iv = (int)v;
    if (iu > LITE_LUT_MU - 2) iu = LITE_LUT_MU - 2;
    if (iv > LITE_LUT_H - 2) iv = LITE_LUT_H - 2;
    fu = u - (float)iu;
    fv = v - (float)iv;
    for (k = 0; k < 3; k++) {
        float a = lerpf(g_lite.lut[iv][iu][k], g_lite.lut[iv][iu + 1][k], fu);
        float b = lerpf(g_lite.lut[iv + 1][iu][k], g_lite.lut[iv + 1][iu + 1][k], fu);
        out[k] = lerpf(a, b, fv);
    }
}

/* The display's value of a radiance (the dynamic sky's: the exposure, Reinhard's curve, the gamma), 0..1. */
static void lite_display(const float c[3], float expo, float out[3]) {
    int k;
    for (k = 0; k < 3; k++) {
        float x = fmaxf(c[k], 0.0f) * expo * 1.3f;
        out[k] = powf(x / (1.0f + x), 0.4545f);
    }
}

/* Row j of the table being made: the eye's ray at the elevation of the row, every azimuth about the key light. */
static void lite_row(int j) {
    static const float glow[3] = {0.6f, 0.8f, 1.6f};
    float v = (float)j / (float)(LITE_H - 1), se = v * v, ce = sqrtf(fmaxf(0.0f, 1.0f - se * se));
    float ky = g_lite.key[1], kx = sqrtf(fmaxf(0.0f, 1.0f - ky * ky)), r0 = RE + 300.0f, o[3] = {0, r0, 0}, d0[3] = {0, se, ce};
    float t[2], tmax, ds, ts[LITE_N], rs[LITE_N], tv[LITE_N][3], dr[LITE_N], dm[LITE_N], od[3] = {0, 0, 0};
    float g = 0.76f;
    int i, n, k;
    /* The air along the ray (the same for every azimuth): the samples' distance, radius, densities and the
       transmittance toward the eye, as atmo. */
    tmax = sphere(o, d0, RA, t) ? t[1] : 0.0f;
    if (sphere(o, d0, RE, t) && t[0] > 0) tmax = t[0];
    ds = tmax / (float)LITE_N;
    for (n = 0; n < LITE_N; n++) {
        float dn[3], e[3];
        ts[n] = ds * ((float)n + 0.5f);
        rs[n] = sqrtf(ts[n] * ts[n] + 2.0f * r0 * se * ts[n] + r0 * r0);
        dens3(rs[n] - RE, dn);
        for (k = 0; k < 3; k++) od[k] += dn[k] * ds * 0.5f;
        ext(od, e);
        for (k = 0; k < 3; k++) tv[n][k] = expf(-e[k]);
        for (k = 0; k < 3; k++) od[k] += dn[k] * ds * 0.5f;
        dr[n] = dn[0] * ds;
        dm[n] = dn[1] * ds;
    }
    for (i = 0; i < LITE_W; i++) {
        float u = (float)i / (float)(LITE_W - 1), phi = 2.0f * asinf(u), cp = cosf(phi), mu, pr, pm, x;
        float sr[3] = {0, 0, 0}, sm[3] = {0, 0, 0}, col[3], m[3];
        uint8_t *px = g_lite.px[j][i];
        for (n = 0; n < LITE_N; n++) {
            float tl[3];
            lite_trans(rs[n], (ce * cp * ts[n] * kx + (r0 + se * ts[n]) * ky) / rs[n], tl);
            for (k = 0; k < 3; k++) {
                float tr = tv[n][k] * tl[k];
                sr[k] += tr * dr[n];
                sm[k] += tr * dm[n];
            }
        }
        mu = ce * cp * kx + se * ky;
        pr = 0.0596831f * (1.0f + mu * mu);
        x = fmaxf(1.0f + g * g - 2.0f * g * mu, 1e-4f);
        pm = 0.1193662f * (1.0f - g * g) * (1.0f + mu * mu) / ((2.0f + g * g) * x * sqrtf(x));
        for (k = 0; k < 3; k++) col[k] = g_lite.key_i * (sr[k] * k_br[k] * pr + sm[k] * k_bm * pm) + glow[k] * 0.000015f;
        lite_display(col, g_lite.expo, m);
        for (k = 0; k < 3; k++) px[k] = (uint8_t)lrintf(sat(m[k]) * 255.0f);
        px[3] = 255;
    }
}

/* The key light of the hour (the sun, or the moon when its light at the zenith is the larger) and its intensity. */
static void lite_key(float key[3], float *key_i, int *moon) {
    const SkySun *s = &g_s.sun;
    float zen[3] = {0, 1, 0}, ms[3] = {0, 0, 0};
    int k;
    if (g_f.moon_i > 0.0f) atmo(zen, g_f.moon, g_f.moon_i, 300.0f, ms);
    *moon = g_f.moon_i > 0.0f && (!s->ok || lum(ms) > lum(g_f.now));
    for (k = 0; k < 3; k++) key[k] = *moon ? g_f.moon[k] : s->sun[k];
    *key_i = *moon ? g_f.moon_i : s->ok ? SUN_I : 0.0f;
}

int sky_lite_params(const float fog[4], float dome_distance, GfxSkyParams *out, unsigned *tex) {
    const SkySun *s = &g_s.sun;
    unsigned frame = glview_frame_number();
    uint64_t t0 = prof_now();
    float T[3], c[3], r0 = RE + 300.0f;
    int k;
    memset(out, 0, sizeof(*out));
    *tex = 0;
    /* The game's sky where it has no sun (no Latitude in the GDB). */
    if (!s->ok) return 0;
    if (frame != g_lite.frame) {
        /* Once a frame (the views share it): the hour's sun, moon and exposure when the sun has moved by a twentieth
           of a degree (the discs' colours with them); a table's rows. */
        int moved;
        g_lite.frame = frame;
        g_lite.frames++;
        if (!g_lite.lut_ok) lite_lut();
        moved = !g_lite.at_ok || s->sun[0] * g_lite.at_sun[0] + s->sun[1] * g_lite.at_sun[1] + s->sun[2] * g_lite.at_sun[2] < 0.9999996f;
        if (moved) {
            frame_consts();
            memcpy(g_lite.at_sun, s->sun, sizeof(g_lite.at_sun));
            g_lite.at_ok = 1;
            g_lite.consts++;
            /* The sun's disc and corona through the air at the eye (the dynamic sky's radiances: 2,500 and 0.004 times
               the sun's), the moon's disc fully lit (its mean albedo), as the display shows them. */
            lite_trans(r0, s->sun[1], T);
            for (k = 0; k < 3; k++) c[k] = T[k] * SUN_I * 2500.0f;
            lite_display(c, g_s.exposure, g_lite.disc);
            for (k = 0; k < 3; k++) c[k] = T[k] * SUN_I * 0.004f;
            lite_display(c, g_s.exposure, g_lite.corona);
            memset(g_lite.moon_disc, 0, sizeof(g_lite.moon_disc));
            if (g_f.moon[1] > -0.02f) {
                lite_trans(r0, g_f.moon[1], T);
                for (k = 0; k < 3; k++) c[k] = T[k] * (k == 2 ? 0.95f : 1.0f) * SUN_I * 0.0045f * smooth(-0.02f, 0.02f, g_f.moon[1]) * 0.55f;
                lite_display(c, g_s.exposure, g_lite.moon_disc);
            }
        }
        if (g_lite.row < 0 && moved) {
            float key[3], key_i;
            int moon;
            lite_key(key, &key_i, &moon);
            if (!g_lite.tex || moon != g_lite.shown_moon ||
                key[0] * g_lite.shown_key[0] + key[1] * g_lite.shown_key[1] + key[2] * g_lite.shown_key[2] < 0.9999985f ||
                fabsf(g_s.exposure - g_lite.shown_expo) > 0.02f * g_lite.shown_expo) {
                memcpy(g_lite.key, key, sizeof(key));
                g_lite.key_i = key_i;
                g_lite.key_moon = moon;
                g_lite.expo = g_s.exposure;
                g_lite.row = 0;
                g_lite.table_t0 = 0;
            }
        }
        if (g_lite.row >= 0) {
            /* The first table whole, the next ones a few rows a frame. */
            int stop = g_lite.tex ? g_lite.row + LITE_ROWS_A_FRAME : LITE_H;
            uint64_t r_us = prof_now();
            for (; g_lite.row < LITE_H && g_lite.row < stop; g_lite.row++) lite_row(g_lite.row);
            g_lite.table_t0 += prof_now() - r_us;
            if (g_lite.row >= LITE_H) {
                GlTex t = glview_upload_rgba(&g_lite.px[0][0][0], LITE_W, LITE_H, 0);
                if (t.tex) {
                    if (g_lite.tex) glview_free_tex(g_lite.tex);
                    g_lite.tex = t.tex;
                    memcpy(g_lite.shown_key, g_lite.key, sizeof(g_lite.key));
                    g_lite.shown_expo = g_lite.expo;
                    g_lite.shown_moon = g_lite.key_moon;
                    g_lite.tables++;
                    g_lite.tables_block++;
                    g_lite.table_us = g_lite.table_t0;
                }
                g_lite.row = -1;
            }
        }
    }
    if (!g_lite.tex) {
        g_lite.us += prof_now() - t0;
        return 0;
    }
    *tex = g_lite.tex;
    /* Row 0: the table's key light's azimuth (its horizontal direction, x and z). */
    {
        float h = sqrtf(g_lite.shown_key[0] * g_lite.shown_key[0] + g_lite.shown_key[2] * g_lite.shown_key[2]);
        out->v[0][0] = h > 1e-5f ? g_lite.shown_key[0] / h : 1.0f;
        out->v[0][1] = h > 1e-5f ? g_lite.shown_key[2] / h : 0.0f;
    }
    /* Rows 1 to 3: the sun (direction, 1 / its angular radius), its disc and its corona as the display shows them.
       Rows 4, 5: the moon (direction, 1 / its angular radius), its disc fully lit, w 1 above the horizon. */
    for (k = 0; k < 3; k++) {
        out->v[1][k] = s->sun[k];
        out->v[2][k] = g_lite.disc[k];
        out->v[3][k] = g_lite.corona[k];
        out->v[4][k] = g_f.moon[k];
        out->v[5][k] = g_lite.moon_disc[k];
    }
    out->v[1][3] = 1.0f / SUN_RADIUS;
    out->v[4][3] = 1.0f / MOON_RADIUS;
    out->v[5][3] = g_f.moon[1] > -0.02f ? 1.0f : 0.0f;
    /* Row 6: the game's veil of the dome by the scene's fog (the dynamic sky's row 11, a clear sky). */
    out->v[6][0] = 0.40f;
    out->v[6][1] = 0.35f;
    out->v[6][3] = 1.0f - fog_factor(fog, dome_distance);
    g_lite.us += prof_now() - t0;
    return 1;
}

void sky_lite_prof_line(char *out, size_t cap) {
    float f = g_lite.frames ? 1.0f / (float)g_lite.frames : 0.0f;
    snprintf(out, cap,
             "prof sky: light sky (~Light Sky %g): %u tables made in this block (%u since the start, the last %.2f ms of the processor, "
             "%d rows a frame), the hour's values worked out %u times, %.3f ms a frame of the processor; the air's transmittance's table "
             "%.1f ms once; key light %s, exposure %.1f",
             (double)port_value(PORT_LIGHT_SKY), g_lite.tables_block, g_lite.tables, (double)g_lite.table_us / 1000.0, LITE_ROWS_A_FRAME,
             g_lite.consts, (double)g_lite.us / 1000.0 * (double)f, (double)g_lite.lut_us / 1000.0, g_lite.shown_moon ? "the moon" : "the sun",
             (double)g_lite.shown_expo);
    g_lite.consts = 0;
    g_lite.us = 0;
    g_lite.frames = 0;
    g_lite.tables_block = 0;
}

/* ---- the port's rain in the air (~Rain Streaks) ----
   Four cylinders about the eye (2, 4.5, 10 and 22 m), their axis along the drops' way as the camera sees it (the fall
   at 4 to 9 m/s with the rain's strength, pushed by the wind, less the camera's own velocity), drawn after the scene's
   blended buckets with its depth tested (a nearer wall hides the farther drops) and added to the picture: on each, the
   sky's family program (GfxProgFeat.sky 4) lays thin streaks in columns, a drop's streak as long as its way in the eye's
   exposure (1/60 s), as thin as a drop or a pixel (its alpha shared over the pixel), as many as the rain's strength
   gives, lit by the scene's ambient and sun and a lightning's flash, faded by the scene's fog at the cylinder's
   distance. The game's drops (the TDF's Reaction=rain) are then not drawn. */

#define RAIN_SEG 64

static struct {
    int tried, ok;
    unsigned buf;
    uint16_t idx[RAIN_SEG * 6];
    float last_eye[3], cam_v[3];
    float last_ax[9], cam_w[3]; /* the eye's axes (right, up, back) at the last frame; its turn (rad/s, world) */
    double last_clock;
    int have_eye;
    uint64_t us;
    unsigned frames;
} g_rn;

int sky_rain_streaks_on(void) {
    return port_on(PORT_RAIN_STREAKS) && g_rn.ok >= 0;
}

/* The unit cylinder (radius 1, z -1..1) in the sky programs' layout. */
static unsigned rain_mesh(void) {
    static float v[RAIN_SEG * 2][9];
    int i;
    uint32_t white = 0xFFFFFFFFu;
    for (i = 0; i < RAIN_SEG; i++) {
        float a = 6.2831853f * (float)i / (float)RAIN_SEG;
        int k;
        for (k = 0; k < 2; k++) {
            float *q = v[i * 2 + k];
            memset(q, 0, 9 * sizeof(float));
            q[0] = cosf(a);
            q[1] = sinf(a);
            q[2] = k ? 1.0f : -1.0f;
            q[5] = 1.0f;
            memcpy(&q[6], &white, 4);
        }
        {
            int a0 = i * 2, a1 = i * 2 + 1, b0 = ((i + 1) % RAIN_SEG) * 2, b1 = b0 + 1;
            uint16_t *t = g_rn.idx + i * 6;
            t[0] = (uint16_t)a0, t[1] = (uint16_t)b0, t[2] = (uint16_t)b1;
            t[3] = (uint16_t)a0, t[4] = (uint16_t)b1, t[5] = (uint16_t)a1;
        }
    }
    {
        unsigned b = gfx_buf_new();
        if (b && !gfx_buf_data(b, GFX_VERTICES, sizeof(v), v, 0, "rain cylinder")) gfx_buf_free(&b);
        return b;
    }
}

void sky_rain_draw(const float eye[3], const float view[16], const float ambient[3], const float sun[3], const float fog[4], const float fog_color[3],
                   int main_view) {
    static const float k_r[4] = {2.0f, 4.5f, 10.0f, 22.0f};
    float rain = weather_rain(), A[3], e1[3], e2[3], vr[3], fall, speed, len;
    LightsLamp lamps[GFX_LAMPS];
    GfxLayout l;
    uint64_t t0;
    int k, j, nl;
    if (!port_on(PORT_RAIN_STREAKS) || g_rn.ok < 0) return;
    if (main_view) {
        /* The camera's velocity and turn from its places and axes on the scene's clock (fx_clock: a replay's time),
           smoothed over 0.047 s (0.3 of the way a frame at 60 frames a second, whatever the rate or the replay's speed);
           a cut (a jump over 150 m/s or a turn over 12 rad/s), a long frame: still; a pause or a step back: kept. The
           turn: the axes now against the last's, M = the sum of each axis now times its last = I + [w]x dt (a camera
           panning after a car sees the car's drops as still as the car). */
        double clk = fx_clock(), dt = clk - g_rn.last_clock;
        float ax[9];
        for (k = 0; k < 3; k++) {
            ax[k] = view[k * 4];
            ax[3 + k] = view[k * 4 + 1];
            ax[6 + k] = view[k * 4 + 2];
        }
        if (g_rn.have_eye && dt > 1e-4 && dt < 0.5) {
            float v[3], w[3], M[9], s2, w2, kk = 1.0f - expf(-(float)dt / 0.047f);
            int a, b;
            for (k = 0; k < 3; k++) v[k] = (float)((eye[k] - g_rn.last_eye[k]) / dt);
            for (a = 0; a < 3; a++)
                for (b = 0; b < 3; b++)
                    M[a * 3 + b] = ax[a] * g_rn.last_ax[b] + ax[3 + a] * g_rn.last_ax[3 + b] + ax[6 + a] * g_rn.last_ax[6 + b];
            w[0] = (float)((double)(M[7] - M[5]) / (2.0 * dt));
            w[1] = (float)((double)(M[2] - M[6]) / (2.0 * dt));
            w[2] = (float)((double)(M[3] - M[1]) / (2.0 * dt));
            s2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
            w2 = w[0] * w[0] + w[1] * w[1] + w[2] * w[2];
            if (s2 > 150.0f * 150.0f || w2 > 12.0f * 12.0f) v[0] = v[1] = v[2] = w[0] = w[1] = w[2] = 0;
            for (k = 0; k < 3; k++) {
                g_rn.cam_v[k] += (v[k] - g_rn.cam_v[k]) * kk;
                g_rn.cam_w[k] += (w[k] - g_rn.cam_w[k]) * kk;
            }
        } else if (!(dt > 0)) {
        } else {
            g_rn.cam_v[0] = g_rn.cam_v[1] = g_rn.cam_v[2] = 0;
            g_rn.cam_w[0] = g_rn.cam_w[1] = g_rn.cam_w[2] = 0;
        }
        memcpy(g_rn.last_eye, eye, sizeof(g_rn.last_eye));
        memcpy(g_rn.last_ax, ax, sizeof(g_rn.last_ax));
        g_rn.last_clock = clk;
        g_rn.have_eye = 1;
    }
    /* ~Rain Splashes: the splashes about the eye, their veil and the cars' spray (also on a wet track without rain;
       splash.h). */
    {
        SplashIn si;
        si.eye = eye;
        si.view = view;
        si.ambient = ambient;
        si.sun = sun;
        si.sun_dir = g_s.sun.sun;
        si.fog = fog;
        si.fog_color = fog_color;
        si.wind = g_s.wind;
        si.clock = fx_clock();
        si.flash = g_s.flash;
        si.main_view = main_view;
        si.cabin = g_cabin;
        splash_draw(&si);
    }
    if (rain < 0.005f) return;
    if (!g_rn.tried) {
        g_rn.tried = 1;
        g_rn.ok = shader_sky_kind_ready(4) && sky_noise_tex() && (g_rn.buf = rain_mesh()) != 0 ? 1 : -1;
        glview_log(g_rn.ok > 0 ? "sky: the port's rain ready (~Rain Streaks)" : "sky: no port's rain on this machine");
    }
    if (g_rn.ok <= 0) return;
    t0 = prof_now();
    /* ~Rain Shelter: the eye under a roof (the screen's drops then stop coming) */
    if (main_view) g_s_open = port_on(PORT_RAIN_SHELTER) ? water_open(eye[0], eye[1], eye[2]) : 1.0f;
    /* The drops' way seen from the camera: the fall (drizzle slower), a third of the clouds' wind, less the camera's. */
    fall = 4.0f + 5.0f * sqrtf(rain);
    vr[0] = 0.3f * g_s.wind[0] - g_rn.cam_v[0];
    vr[1] = -fall - g_rn.cam_v[1];
    vr[2] = 0.3f * g_s.wind[1] - g_rn.cam_v[2];
    speed = sqrtf(vr[0] * vr[0] + vr[1] * vr[1] + vr[2] * vr[2]);
    for (k = 0; k < 3; k++) A[k] = vr[k] / speed;
    /* Two axes across it. */
    if (fabsf(A[1]) < 0.9f) {
        e1[0] = A[2], e1[1] = 0, e1[2] = -A[0];
    } else {
        e1[0] = 0, e1[1] = -A[2], e1[2] = A[1];
    }
    len = sqrtf(e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2]);
    for (k = 0; k < 3; k++) e1[k] /= len;
    e2[0] = A[1] * e1[2] - A[2] * e1[1];
    e2[1] = A[2] * e1[0] - A[0] * e1[2];
    e2[2] = A[0] * e1[1] - A[1] * e1[0];
    memset(&l, 0, sizeof(l));
    l.stride = 36;
    l.off[1] = 12;
    l.off[2] = 24;
    l.off[3] = 28;
    l.present = 15u;
    gfx_depth_test(1);
    gfx_depth_write(0);
    gfx_depth_func(GFX_LEQUAL);
    gfx_cull(0);
    gfx_blend(1);
    gfx_blend_func(GFX_SRC_ALPHA, GFX_ONE);
    /* ~Headlights In Rain: the lamps of the cars whose headlights are shown, the nearest first (lights.c), their places
       from the eye in the world (rows 1, 3 ..: place and reach, negative for a tail lamp; 2, 4 ..: direction and the
       cone's cosine; 32 + k: a pair's second lamp, w 1; 40 + k: a head lamp's light, its car's colour as on the ground,
       ~Beam Colour From The Mod); rows 17 to 19 the cylinder's axes. */
    nl = port_on(PORT_HEADLIGHTS_IN_RAIN) && main_view ? lights_lamps(eye, lamps, GFX_LAMPS) : 0;
    /* A closed car's cockpit: the nearest cylinder (2 m) would cross its cabin: left out (the rain only beyond its glass). */
    for (j = g_cabin && main_view ? 1 : 0; j < 4; j++) {
        GfxSkyParams sp;
        float R = k_r[j], H = R * 3.0f, M[16], mv[16], f;
        memset(&sp, 0, sizeof(sp));
        {
            /* With ~Beam Light each lamp lights the drops as the road (lights.c lights_drop_light, lk_drop: its
               intensity, its beam's profiles, the exposure, the drops' phase function; 30 November 2026). Before the
               choice (the projector as a lamp): the program's colour x reach^2 / d^2 far from them, 55 m a head lamp,
               14 m a tail lamp from the projector's mirrored place, each lamp of a pair its reach x the share's
               square root. */
            float reach[GFX_LAMPS];
            for (k = 0; k < nl; k++) reach[k] = (lamps[k].head ? 55.0f : -14.0f) * (lamps[k].pair ? sqrtf(lamps[k].share) : 1.0f);
            lights_lamp_rows(&sp, lamps, nl, eye, reach);
        }
        for (k = 0; k < 3; k++) {
            sp.v[17][k] = e1[k];
            sp.v[18][k] = e2[k];
            sp.v[19][k] = A[k];
        }
        sp.v[19][3] = (float)nl;
        /* With the beams in the air (~Beam In Air, lights.c) the mist's glow in the head lamps' beams is theirs: row 21
           leaves it out here (the streaks stay lit by the lamps). */
        sp.v[21][0] = lights_beam_light() && port_on(PORT_BEAM_IN_AIR) ? 1.0f : 0.0f;
        memset(M, 0, sizeof(M));
        for (k = 0; k < 3; k++) {
            M[k] = e1[k] * R;
            M[4 + k] = e2[k] * R;
            M[8 + k] = A[k] * H;
            M[12 + k] = eye[k];
        }
        M[15] = 1.0f;
        gfx_mat_mul(mv, view, M);
        f = fog_factor(fog, R);
        /* Row 0: the drops' light (the scene's ambient, a share of its sun, the lightning's flash); row 22: the
           cylinder (radius, half height), the clock, the rain's strength; row 23: the drops' speed, the layer, its
           share of the drops, the streak's length. */
        for (k = 0; k < 3; k++) {
            float c = ambient[k] * 0.9f + sun[k] * 0.25f + g_s.flash * 0.6f;
            sp.v[0][k] = c * f + fog_color[k] * (1.0f - f) * 0.6f;
        }
        sp.v[0][3] = 0.55f * (0.35f + 0.65f * f);
        /* the fog's fraction at the cylinder (the lamps' light on the drops through it, as the beams') */
        sp.v[24][3] = f;
        sp.v[22][0] = R;
        sp.v[22][1] = H;
        sp.v[22][2] = (float)fmod(fx_clock(), 600.0);
        sp.v[22][3] = rain;
        /* ~Rain Shelter: the eye's place, for the streaks' points in the world */
        for (k = 0; k < 3; k++) sp.v[24][k] = eye[k];
        sp.v[23][0] = speed;
        sp.v[23][1] = (float)j;
        sp.v[23][2] = 0.35f + 0.65f * sqrtf(rain);
        sp.v[23][3] = fminf(fmaxf(speed / 60.0f, 0.08f), 2.5f);
        if (!shader_sky_kind_bind(4, &sp, sky_noise_tex())) break;
        shader_modelview(mv);
        gfx_bind_vertices(g_rn.buf);
        shader_sky_arrays(&l);
        gfx_draw_indexed_client(g_rn.idx, RAIN_SEG * 6);
        /* At speed the velocity-aligned tube has an open end-cap hole ahead; draw a
           perpendicular cap pass to close that opening (subtle, speed-gated). */
        if (speed > 15.0f) {
            float Mc[16], mvc[16], acap;
            memset(Mc, 0, sizeof(Mc));
            for (k = 0; k < 3; k++) {
                Mc[k] = e1[k] * R;
                Mc[4 + k] = A[k] * R;
                Mc[8 + k] = e2[k] * R;
                Mc[12 + k] = eye[k];
            }
            Mc[15] = 1.0f;
            gfx_mat_mul(mvc, view, Mc);
            acap = sp.v[0][3];
            sp.v[0][3] = acap * 0.45f;
            if (shader_sky_kind_bind(4, &sp, sky_noise_tex())) {
                shader_modelview(mvc);
                gfx_bind_vertices(g_rn.buf);
                shader_sky_arrays(&l);
                gfx_draw_indexed_client(g_rn.idx, RAIN_SEG * 6);
            }
            sp.v[0][3] = acap;
        }
    }
    gfx_bind_vertices(0);
    shader_unbind();
    gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
    g_rn.us += prof_now() - t0;
    g_rn.frames++;
}

/* ~Rain Splashes: the cars of the frame, on the scene's clock (splash.c). */
void sky_spray_car(const SplashCar *car) {
    splash_car(car, fx_clock());
}

void sky_camera_velocity(float v[3]) {
    memcpy(v, g_rn.cam_v, sizeof(g_rn.cam_v));
}

void sky_camera_turn(float w[3]) {
    memcpy(w, g_rn.cam_w, sizeof(g_rn.cam_w));
}

void sky_ground_wind(float w[2]) {
    w[0] = 0.3f * g_s.wind[0];
    w[1] = 0.3f * g_s.wind[1];
}

void sky_rain_prof_line(char *out, size_t cap) {
    char sp[1000];
    splash_prof_part(sp, sizeof(sp));
    snprintf(out, cap, "prof sky rain: the port's rain %s (%u frames drawn, %.3f ms a frame on the processor), camera %.1f m/s; %s",
             g_rn.ok > 0 ? "on" : "off", g_rn.frames, g_rn.frames ? (double)g_rn.us / 1000.0 / (double)g_rn.frames : 0.0,
             (double)sqrtf(g_rn.cam_v[0] * g_rn.cam_v[0] + g_rn.cam_v[1] * g_rn.cam_v[1] + g_rn.cam_v[2] * g_rn.cam_v[2]), sp);
    g_rn.us = 0;
    g_rn.frames = 0;
}

/* The share of the sky's columns (a 24 x 24 grid over 24 km, 8 heights each) where the shape holds a cloud: what a
   coverage gives (the threshold of cloud_at is set by it). */
static float cover_measured(const CloudShape *s) {
    int i, j, k, hit = 0;
    if (!g_s.atlas) return -1.0f;
    for (i = 0; i < 24; i++)
        for (j = 0; j < 24; j++)
            for (k = 0; k < 8; k++) {
                float h = ((float)k + 0.5f) / 8.0f, w[3];
                w[0] = (float)i * 1000.0f + (float)g_s.off[0];
                w[1] = s->base + h * (s->top - s->base) + (float)g_s.off[2];
                w[2] = (float)j * 1000.0f + (float)g_s.off[1];
                if (cloud_at(s, w, h) > 0.02f) {
                    hit++;
                    break;
                }
            }
    return (float)hit / (24.0f * 24.0f);
}

void sky_status(char *out, size_t cap) {
    CloudShape s;
    cloud_shape(&s);
    snprintf(out, cap,
             "sky: dynamic %s (~Dynamic Sky %d, ~Sky Cloud Steps %d, ~Sky Cloud Volume %d, ~Sky Scene Light %d, ~Sky Variety %d), seed 0x%08X (cover %+.2f, kind %+.2f, size %.2f, height %.2f), regime %s (middle %.2f kind %.2f at %.0f m, high %.2f streaks %.2f at %.0f m, haze %.2f, size %.2f), clouds cover %.2f (measured %.2f) kind %.2f dark %.2f base %.0f top %.0f m, wind %.1f m/s toward %.0f deg, sun seen %.2f, the scene's light %.2f of the clear sky's (ambient %.3f %.3f %.3f, sun %.3f %.3f %.3f; the mods' day %.2f), exposure %.1f, processor %.3f ms a frame, sun at %.1f deg az %.0f, moon at %.1f deg az %.0f lit %.2f%s%s",
             g_s.dome ? "on" : "off", g_s.dome, g_s.steps, g_s.volume, g_s.light, g_s.variety, g_s.seed, (double)g_s.var_cov, (double)g_s.var_kind, (double)g_s.var_size,
             (double)g_s.var_base, k_regime_name[g_s.cur.type < 0 || g_s.cur.type > 16 ? 16 : g_s.cur.type], (double)g_s.cur.mid_cov,
             (double)g_s.cur.mid_kind, (double)g_s.cur.mid_h, (double)g_s.cur.hi_cov, (double)g_s.cur.hi_streak, (double)g_s.cur.hi_h,
             (double)g_s.cur.haze, (double)g_s.cur.size, (double)s.cov, (double)cover_measured(&s), (double)s.kind, (double)s.dark, (double)s.base,
             (double)s.top, (double)sqrtf(g_s.wind[0] * g_s.wind[0] + g_s.wind[1] * g_s.wind[1]),
             (double)(atan2f(g_s.wind[1], g_s.wind[0]) * 57.29578f), (double)g_s.sun_vis, (double)sky_light_ratio(), (double)g_s.amb_now[0], (double)g_s.amb_now[1], (double)g_s.amb_now[2],
             (double)g_s.sun_now[0], (double)g_s.sun_now[1], (double)g_s.sun_now[2], (double)sky_day_scale(), (double)g_s.exposure,
             g_s.cpu_frames ? (double)g_s.cpu_us / 1000.0 / (double)g_s.cpu_frames : 0.0, (double)(asinf(g_s.sun.sun[1]) * 57.29578f),
             (double)(atan2f(g_s.sun.sun[2], g_s.sun.sun[0]) * 57.29578f), (double)(asinf(g_f.moon[1]) * 57.29578f),
             (double)(atan2f(g_f.moon[2], g_f.moon[0]) * 57.29578f), (double)g_f.lit, g_s.said[0] ? ", " : "", g_s.said);
    g_s.cpu_us = g_s.cpu_frames = 0;
}

void sky_test(float coverage, float kind, float lightning_every, float azimuth) {
    g_s.test_cov = coverage;
    g_s.test_kind = kind;
    g_s.test_every = lightning_every;
    g_s.test_az = azimuth;
}

void sky_test_layers(int mask) {
    g_test_layers = mask;
}

void sky_test_layer_values(const float v[4]) {
    memcpy(g_test_lay, v, sizeof(g_test_lay));
}

/* ---- the puddles (~Puddles: ~Standing Water's map; the port's design) ----
   Where the map's water (water.h) rises above the road's texture, a puddle. A fixed value noise on integer hashes (no
   table, no texture; 0.35 m and 0.13 m, not drawn from the session) moves its edge by up to 0.25 mm of depth either
   way, half the texture's depth: the relief places the water, the noise only roughens its rim. The programs read the
   same (platforms/pc/src/vulkan/vk_prog.c pd_at). */

#define PD_EDGE_MM 0.25f
#define PD_EDGE_M 0.35f

static float pd_cell(int32_t x, int32_t z, uint32_t k) {
    uint32_t h = ((uint32_t)x * 0x8DA6B343u) ^ ((uint32_t)z * 0xD8163841u) ^ (k * 0xCB1AB31Fu);
    h ^= h >> 13;
    h *= 0x5BD1E995u;
    h ^= h >> 15;
    return (float)(h >> 8) * (1.0f / 16777216.0f);
}

static float pd_noise(float x, float z, uint32_t k) {
    float fx = floorf(x), fz = floorf(z), u = x - fx, v = z - fz;
    int32_t ix = (int32_t)fx, iz = (int32_t)fz;
    u = u * u * (3.0f - 2.0f * u);
    v = v * v * (3.0f - 2.0f * v);
    return lerpf(lerpf(pd_cell(ix, iz, k), pd_cell(ix + 1, iz, k), u), lerpf(pd_cell(ix, iz + 1, k), pd_cell(ix + 1, iz + 1, k), u), v);
}

void sky_puddle_params(float prm[4]) {
    prm[0] = port_on(PORT_PUDDLES) && water_present() ? 1.0f : 0.0f;
    prm[1] = WATER_MTD_MM;
    prm[2] = PD_EDGE_MM;
    prm[3] = PD_EDGE_M;
}

float sky_puddle_at(float x, float z, const float prm[4]) {
    float d, qx, qz, n;
    if (!(prm[0] > 0.0f) || !(prm[3] > 0.0f)) return 0.0f;
    d = water_depth(x, z);
    if (!(d > 0.0f)) return 0.0f;
    qx = x / prm[3];
    qz = z / prm[3];
    n = pd_noise(qx, qz, 1u) * 0.6f + pd_noise(qx * 2.7f, qz * 2.7f, 2u) * 0.4f;
    return smooth(0.0f, 0.4f, d - prm[1] + prm[2] * (2.0f * n - 1.0f));
}

/* ---- the program's text (written once; the backends wrap it) ---- */

static size_t put(char *out, size_t cap, size_t at, const char *fmt, ...) __attribute__((format(printf, 4, 5)));

static size_t put(char *out, size_t cap, size_t at, const char *fmt, ...) {
    va_list ap;
    int n;
    if (at >= cap) return at;
    va_start(ap, fmt);
    n = vsnprintf(out + at, cap - at, fmt, ap);
    va_end(ap);
    if (n < 0) return at;
    return at + (size_t)n < cap ? at + (size_t)n : cap - 1;
}

static const char k_funcs[] =
    "#define kSun SKY_ROW(0)\n#define kMoon SKY_ROW(1)\n#define kKey SKY_ROW(2)\n#define kKeyC SKY_ROW(3)\n#define kCam SKY_ROW(4)\n"
    "#define kWind SKY_ROW(5)\n#define kCloud SKY_ROW(6)\n#define kLayer SKY_ROW(7)\n#define kScale SKY_ROW(8)\n#define kAmbT SKY_ROW(9)\n"
    "#define kAmbB SKY_ROW(10)\n#define kHaze SKY_ROW(11)\n#define kBolt SKY_ROW(12)\n#define kBolt2 SKY_ROW(13)\n#define kPole SKY_ROW(14)\n"
    "#define kEast SKY_ROW(15)\n#define kMoonC SKY_ROW(16)\n#define kMisc SKY_ROW(17)\n#define kAtmo SKY_ROW(18)\n#define kFlash SKY_ROW(19)\n#define kThr SKY_ROW(20)\n#define kThr2 SKY_ROW(21)\n"
    "#define kMap SKY_ROW(22)\n#define kMapL SKY_ROW(23)\n#define kDrop SKY_ROW(22)\n#define kView SKY_ROW(23)\n#define kRain SKY_ROW(22)\n"
    "#define kRain2 SKY_ROW(23)\n#define kMid SKY_ROW(24)\n#define kHigh SKY_ROW(25)\n#define kOff2 SKY_ROW(26)\n#define kDir2 SKY_ROW(27)\n"
    "#define kQv SKY_ROW(28)\n#define kQc SKY_ROW(29)\n#define kQh SKY_ROW(30)\n"
    "#define kShear SKY_ROW(32)\n#define kPannus SKY_ROW(33)\n#define kField SKY_ROW(34)\n"
    "#define SK_RE 6360000.0\n#define SK_RA 6460000.0\n"
    /* A hash of a 2D point, 0..1. */
    "float sk_hash(float2 p) { return frac(sin(dot(p, float2(12.9898, 78.233))) * 43758.5453); }\n"
    /* The noise volume at p (voxels; tiling every 64): two slices of the atlas, linear between them. */
    "float4 sk_noise(float3 p) {\n"
    " float3 q = p - floor(p * 0.015625) * 64.0;\n"
    " float z0 = floor(q.z);\n"
    " float fz = q.z - z0;\n"
    " float z1 = z0 + 1.0;\n"
    " if (z1 > 63.5) z1 = 0.0;\n"
    " float2 t0 = float2(z0 - floor(z0 * 0.125) * 8.0, floor(z0 * 0.125)) * 66.0;\n"
    " float2 t1 = float2(z1 - floor(z1 * 0.125) * 8.0, floor(z1 * 0.125)) * 66.0;\n"
    " float4 a = SKY_TEX((t0 + q.xy + 1.5) * float2(1.0 / 528.0, 1.0 / 600.0));\n"
    " float4 b = SKY_TEX((t1 + q.xy + 1.5) * float2(1.0 / 528.0, 1.0 / 600.0));\n"
    " return lerp(a, b, fz);\n"
    "}\n"
    "float2 sk_sphere(float3 o, float3 d, float r) {\n"
    " float b = dot(o, d);\n"
    " float h = b * b - (dot(o, o) - r * r);\n"
    " if (h < 0.0) return float2(-1.0, -1.0);\n"
    " h = sqrt(h);\n"
    " return float2(-b - h, -b + h);\n"
    "}\n"
    "float3 sk_dens(float hgt) { return float3(exp(-hgt / 8000.0), exp(-hgt / 1200.0), max(0.0, 1.0 - abs(hgt - 25000.0) / 15000.0)); }\n"
    "float3 sk_ext(float3 od) {\n"
    " return float3(5.802e-6, 13.558e-6, 33.1e-6) * od.x + float3(13.3e-6, 13.3e-6, 13.3e-6) * (od.y * kAtmo.y) + float3(0.650e-6, 1.881e-6, 0.085e-6) * od.z;\n"
    "}\n"
    /* The air's transmittance from p toward L (0 behind the planet), read in the atlas's table (lut_fill). */
    "float3 sk_sunlight(float3 p, float3 L) {\n"
    " float r = length(p);\n"
    " float u = sqrt(saturate((dot(p, L) / r + 0.25) / 1.25));\n"
    " float v = sqrt(saturate((r - SK_RE) / 60000.0));\n"
    " return SKY_TEX(float2(0.5 + u * 127.0, 532.5 + v * 63.0) * float2(1.0 / 528.0, 1.0 / 600.0)).rgb;\n"
    "}\n"
    /* ~Sky Haze: the orders of scattering after the first (ms_fill's table of Psi: the root of Psi / kAtmo.z in the
       atlas, four hazes side by side, the weather's haze between two by its log). */
    "float3 sk_ms(float3 p, float3 L) {\n"
    " float r = length(p);\n"
    " float u = saturate(dot(p, L) / r * 0.5 + 0.5);\n"
    " float v = sqrt(saturate((r - SK_RE) / 60000.0));\n"
    " float hz = clamp(log2(max(kAtmo.y, 1.0)), 0.0, 3.0);\n"
    " float z = min(floor(hz), 2.0);\n"
    " float2 uv = float2(128.5 + z * 32.0 + u * 31.0, 532.5 + v * 31.0);\n"
    " float3 a = SKY_TEX(uv * float2(1.0 / 528.0, 1.0 / 600.0)).rgb;\n"
    " float3 b = SKY_TEX((uv + float2(32.0, 0.0)) * float2(1.0 / 528.0, 1.0 / 600.0)).rgb;\n"
    " float3 m = lerp(a, b, hz - z);\n"
    " return m * m * kAtmo.z;\n"
    "}\n"
    /* Single scattering of the air (Rayleigh, Mie, ozone) along d, lit by L at intensity I (and ~Sky Haze's orders after
       it). */
    "float3 sk_atmo(float3 d, float3 L, float I) {\n"
    " float3 o = float3(0.0, SK_RE + kAtmo.x, 0.0);\n"
    " float2 ta = sk_sphere(o, d, SK_RA);\n"
    " float tmax = ta.y;\n"
    " float2 tg = sk_sphere(o, d, SK_RE);\n"
    " if (tg.x > 0.0) tmax = tg.x;\n"
    " float ds = tmax / 12.0;\n"
    " float mu = dot(d, L);\n"
    " float pr = 0.0596831 * (1.0 + mu * mu);\n"
    " float pm = 0.1193662 * 0.4224 * (1.0 + mu * mu) / (2.5776 * pow(max(1.5776 - 1.52 * mu, 1e-4), 1.5));\n"
    " float3 od = float3(0.0, 0.0, 0.0);\n"
    " float3 sr = float3(0.0, 0.0, 0.0);\n"
    " float3 sm = float3(0.0, 0.0, 0.0);\n"
    " float3 ms = float3(0.0, 0.0, 0.0);\n"
    " for (int i = 0; i < 12; i++) {\n"
    "  float3 p = o + d * (ds * (float(i) + 0.5));\n"
    "  float3 dn = sk_dens(length(p) - SK_RE) * ds;\n"
    "  od += dn * 0.5;\n"
    "  float3 tv = exp(-sk_ext(od));\n"
    "  float3 tr = tv * sk_sunlight(p, L);\n"
    "  od += dn * 0.5;\n"
    "  sr += tr * dn.x;\n"
    "  sm += tr * (dn.y * kAtmo.y);\n"
    "  if (kAtmo.w > 0.5) ms += tv * sk_ms(p, L) * (float3(5.802e-6, 13.558e-6, 33.1e-6) * dn.x + 12.0e-6 * (dn.y * kAtmo.y));\n"
    " }\n"
    " return I * (sr * float3(5.802e-6, 13.558e-6, 33.1e-6) * pr + sm * 12.0e-6 * pm + ms);\n"
    "}\n"
    /* The threshold of a coverage, between the five the processor measured on the volume. */
    "float sk_thr(float cov) {\n"
    " float x = saturate(cov) * 4.0;\n"
    " if (x < 1.0) return lerp(kThr2.x, kThr.x, x);\n"
    " if (x < 2.0) return lerp(kThr.x, kThr.y, x - 1.0);\n"
    " if (x < 3.0) return lerp(kThr.y, kThr.z, x - 2.0);\n"
    " return lerp(kThr.z, kThr.w, x - 3.0);\n"
    "}\n"
    "float sk_hg(float mu, float g) { return 0.0795775 * (1.0 - g * g) / pow(max(1.0 + g * g - 2.0 * g * mu, 1e-4), 1.5); }\n"
    /* The height profile of a kind of cloud (0 stratus, 0.5 cumulus, 1 cumulonimbus), h 0..1 in the layer, at most 1
       (sky.c hgrad: the anvil's raise divided out). */
    "float sk_hgrad(float h, float kind) {\n"
    " float st = saturate(h / 0.1) * saturate((0.3 - h) / 0.1);\n"
    " float cu = saturate(h / 0.25) * saturate((0.65 - h) / 0.25);\n"
    " float cb = saturate(h / 0.1) * saturate((1.0 - h) / lerp(0.3, 0.06, kThr2.y)) * (1.0 + 0.9 * kThr2.y * smoothstep(0.68, 0.86, h));\n"
    " float b = saturate(kind * 2.0 - 1.0);\n"
    " return lerp(lerp(st, cu, saturate(kind * 2.0)), cb, b) / (1.0 + 0.9 * kThr2.y * b);\n"
    "}\n"
    /* The volume's base read turned 28 degrees about the height (sky.c shape_base_u). */
    "float3 sk_rb(float3 w) { return float3(w.x * 0.88295 - w.z * 0.46947, w.y, w.x * 0.46947 + w.z * 0.88295); }\n"
    /* Fields without a period (0..1 about 0.5): reads of the volume's Perlin (A) each on its own plane, turned 28, 110
       and -47 degrees, at scales 1, 1.7321 and 0.5774 (ratios of roots: no common multiple), each displaced by the one
       before (the domain's warp); weighted by the root of their share, so the sum keeps one read's spread. */
    "float2 sk_r2(float2 p, float c, float s) { return float2(p.x * c - p.y * s, p.x * s + p.y * c); }\n"
    "float sk_field2(float2 xz, float s, float z) {\n"
    " float a = sk_noise(float3(sk_r2(xz, 0.88295, 0.46947) * s, z)).a;\n"
    " float b = sk_noise(float3(sk_r2(xz, -0.34202, 0.93969) * (s * 1.7321) + (a - 0.5) * 24.0, z + 21.0)).a;\n"
    " return 0.5 + (a + b - 1.0) * 0.70711;\n"
    "}\n"
    "float sk_field(float2 xz, float s, float z) {\n"
    " float ab = sk_field2(xz, s, z);\n"
    " float c = sk_noise(float3(sk_r2(xz, 0.68200, -0.73135) * (s * 0.5774) + (ab - 0.5) * 24.0, z + 40.0)).a;\n"
    " return 0.5 + (ab - 0.5) * 0.81650 + (c - 0.5) * 0.57735;\n"
    "}\n"
    /* The cloud's density 0..1 at w (world, wind applied), h in the layer; detail 1: eroded by the small noise. */
    /* Its parts: the shape (the volume carried by the profile), the threshold of the weather map's coverage at w, the cut. */
    "float sk_shape(float3 w, float h) {\n"
    " float4 n = sk_noise(sk_rb(w) * kScale.x);\n"
    " float fbm = n.g * 0.625 + n.b * 0.25 + n.a * 0.125;\n"
    " return saturate((n.r - (fbm - 1.0)) / (2.0 - fbm)) * sk_hgrad(saturate(h - (n.a - 0.5) * 0.3), kCloud.y);\n"
    "}\n"
    "float sk_thrat(float3 w) {\n"
    " float4 m = sk_noise(float3((w.x * 0.45399 - w.z * 0.89101) * kScale.y, (w.x * 0.89101 + w.z * 0.45399) * kScale.y, 31.5));\n"
    " return sk_thr(saturate(kCloud.x + (m.a - 0.5) * kLayer.z * 2.0));\n"
    "}\n"
    "float sk_cut(float s, float thr) { return saturate((s - thr) / max(1.0 - thr, 1e-3)); }\n"
    "float sk_cloud(float3 w, float h) { return sk_cut(sk_shape(w, h), sk_thrat(w)); }\n"
    /* ~Sky Cloud Volume's density for the light (the sun's and the sky's through the cloud): the cut's share steepened, full
       at a quarter of the room (a cumulus' water rises within tens of metres of its edge, not over the noise's hundreds:
       its inside is dense), the cloud's extent unchanged. */
    "float sk_dv(float s, float thr) { return saturate(sk_cut(s, thr) * 4.0); }\n"
    /* The small noise's erosion of a density c (wisps at the base, billows above). */
    "float sk_erode(float3 w, float h, float c) {\n"
    " float4 dd = sk_noise(float3(w.x * 0.68200 + w.z * 0.73135, w.y, w.z * 0.68200 - w.x * 0.73135) * kScale.z);\n"
    " float hf = dd.g * 0.625 + dd.b * 0.25 + dd.a * 0.125;\n"
    " hf = lerp(1.0 - hf, hf, saturate(h * 3.0));\n"
    " return saturate((c - hf * kLayer.w) / max(1.0 - hf * kLayer.w, 0.05));\n"
    "}\n"
    /* A point of the clouds' march, local (camera at x = z = 0 over a planet of radius SK_RE) to the volume's world; the
       layer leaning with its height over the base (kShear, sky.c shear_update). */
    "float3 sk_world(float3 p) { float r = length(p); float hb = max(r - SK_RE - kLayer.x, 0.0); return float3(kCam.x + p.x + kWind.x - kShear.x * hb * hb, r - SK_RE + kWind.z, kCam.z + p.z + kWind.y - kShear.y * hb * hb); }\n"
    /* The middle and high layers (~Sky Variety; sky.c mid_field, high_field: the same functions): a coverage's threshold
       between the measured quantiles, the middle layer's veil or cells, the high layer's cirrus along the high wind. */
    "float sk_q(float cov, float4 q) {\n"
    " float x = saturate(cov) * 4.0;\n"
    " if (x < 1.0) return lerp(1.02, q.x, x);\n"
    " if (x < 2.0) return lerp(q.x, q.y, x - 1.0);\n"
    " if (x < 3.0) return lerp(q.y, q.z, x - 2.0);\n"
    " return lerp(q.z, q.w, x - 3.0);\n"
    "}\n"
    "float sk_mid(float2 xz) {\n"
    " float s = 64.0 / 9000.0;\n"
    " float4 a = sk_noise(float3(xz * s, 5.5));\n"
    " float4 b = sk_noise(float3(xz * (s * 3.1) + 17.0, 9.5));\n"
    " float veil = a.a * 0.7 + b.a * 0.3;\n"
    " float cells = b.b * (0.45 + 1.1 * a.a);\n"
    " float tv = sk_q(kMid.x, kQv);\n"
    " float tc = sk_q(kMid.x, kQc);\n"
    " return lerp(smoothstep(tv - 0.08, tv + 0.08, veil), smoothstep(tc - 0.05, tc + 0.05, cells), kMid.y);\n"
    "}\n"
    "float sk_high(float2 xz) {\n"
    " float u = dot(xz, kDir2.xy);\n"
    " float v = xz.y * kDir2.x - xz.x * kDir2.y;\n"
    " float s = 64.0 / 12000.0;\n"
    " float st = lerp(1.0, 0.2, kHigh.y);\n"
    " float4 w = sk_noise(float3(u * s * 0.25, v * s * 0.6, 3.5));\n"
    " v += (w.a - 0.5) * 2500.0;\n"
    " float n = sk_noise(float3(u * s * st, v * s, 21.5)).a * 0.6 + sk_noise(float3(u * s * st * 2.3 + 11.0, v * s * 3.7, 27.5)).a * 0.4;\n"
    " float t = sk_q(kHigh.x, kQh);\n"
    " return smoothstep(t - 0.04, t + 0.12, n);\n"
    "}\n";

static const char k_body[] =
    " float3 dw = normalize(float3(dot(fW0, vE), dot(fW1, vE), dot(fW2, vE)));\n"
    /* The air: the sun's light, the moon's at night, the airglow. */
    " float3 sky = sk_atmo(dw, kSun.xyz, kSun.w);\n"
    " if (kMoon.w > 0.0) sky += sk_atmo(dw, kMoon.xyz, kMoon.w);\n"
    " sky += float3(0.6, 0.8, 1.6) * kMisc.z;\n"
    " float3 o0 = float3(0.0, SK_RE + kAtmo.x, 0.0);\n"
    /* The stars, turning about the world's axis with the hour, under the airglow and the sky's light. */
    " float3 back = float3(0.0, 0.0, 0.0);\n"
    " if (kAmbB.w > 0.0 && dw.y > -0.02) {\n"
    "  float3 nth = cross(kPole.xyz, kEast.xyz);\n"
    "  float ca = cos(kPole.w);\n"
    "  float sa = sin(kPole.w);\n"
    "  float3 e2 = kEast.xyz * ca + nth * sa;\n"
    "  float3 n2 = nth * ca - kEast.xyz * sa;\n"
    "  float3 c = float3(dot(dw, e2), dot(dw, n2), dot(dw, kPole.xyz));\n"
    "  float lat = asin(clamp(c.z, -1.0, 1.0));\n"
    "  float2 g = float2(atan2(c.y, c.x), lat) * 57.29578 / 0.9;\n"
    "  float2 cell = floor(g);\n"
    "  float hs = sk_hash(cell);\n"
    "  if (hs > 0.90) {\n"
    "   float2 sp = cell + 0.15 + 0.7 * float2(sk_hash(cell + 7.13), sk_hash(cell + 3.71));\n"
    "   float2 dd = (g - sp) * float2(cos(lat), 1.0);\n"
    "   float r2 = dot(dd, dd);\n"
    "   float mag = pow(sk_hash(cell + 1.37), 6.0) * 0.9 + 0.1;\n"
    "   float tw = 0.75 + 0.25 * sin(kWind.w * (2.0 + 6.0 * hs) + hs * 40.0);\n"
    "   float t3 = sk_hash(cell + 9.1);\n"
    "   float3 tint = lerp(float3(1.0, 0.82, 0.65), float3(0.75, 0.85, 1.0), t3);\n"
    "   back += tint * (kAmbB.w * mag * tw * exp(-r2 * 900.0) * smoothstep(-0.02, 0.15, dw.y));\n"
    "  }\n"
    " }\n"
    /* The sun's disc (limb-darkened) through the air. */
    " float cs = dot(dw, kSun.xyz);\n"
    /* The sun's corona, a narrow glow about its disc (the eye's and the haze's). */
    " back += sk_sunlight(o0, kSun.xyz) * (kSun.w * 0.004 * exp((min(cs, 1.0) - 1.0) * 3000.0));\n"
    " if (cs > cos(kMisc.x * 1.5)) {\n"
    "  float a = sqrt(max(1.0 - cs * cs, 0.0)) / kMisc.x;\n"
    "  if (a < 1.0) back += sk_sunlight(o0, kSun.xyz) * (kSun.w * kMisc.y * (1.0 - 0.6 * (1.0 - sqrt(1.0 - a * a))));\n"
    " }\n"
    /* The moon: its phase lit by the sun, its seas from the noise. */
    " float cm = dot(dw, kMoon.xyz);\n"
    " if (cm > 0.0 && kMoonC.x > 0.0) {\n"
    "  float3 mx = normalize(cross(kMoon.xyz, float3(0.0001, 1.0, 0.0)));\n"
    "  float3 my = cross(mx, kMoon.xyz);\n"
    "  float2 q = float2(dot(dw, mx), dot(dw, my)) / kMoonC.w;\n"
    "  float rq = dot(q, q);\n"
    "  if (rq < 1.0) {\n"
    "   float3 nrm = mx * q.x + my * q.y - kMoon.xyz * sqrt(1.0 - rq);\n"
    "   float lit = saturate(dot(nrm, kSun.xyz) * 4.0);\n"
    "   float4 mn = sk_noise(float3(q.x * 9.0 + 20.0, q.y * 9.0 + 20.0, 12.5));\n"
    "   float alb = 0.55 + 0.9 * (mn.a - 0.35);\n"
    "   back = back * 0.0 + kMoonC.rgb * (lit * alb * smoothstep(1.0, 0.92, rq)) * sk_sunlight(o0, kMoon.xyz);\n"
    "   sky += kMoonC.rgb * 0.002 * smoothstep(1.0, 0.92, rq);\n"
    "  }\n"
    " }\n"
    /* The clouds: a march through the layer's shell between its base and its top. */
    " float camh = kCam.y - kCam.w;\n"
    " float3 org = float3(0.0, SK_RE + camh, 0.0);\n"
    " float rb = SK_RE + kLayer.x;\n"
    " float rt = SK_RE + kLayer.y;\n"
    " float t0 = 0.0;\n"
    " float t1 = -1.0;\n"
    " float2 ib = sk_sphere(org, dw, rb);\n"
    " float2 it = sk_sphere(org, dw, rt);\n"
    " float2 ig = sk_sphere(org, dw, SK_RE);\n"
    /* The high and the middle layers (~Sky Variety) over the air, the sun and the stars: lit by the clouds' key light
       (forward scattering about it) and the zenith's light, faded with their distance. */
    " float3 bg = sky + back;\n"
    " if (kDir2.w > 0.5 && !(ig.x > 0.0)) {\n"
    "  float mu2 = dot(dw, kKey.xyz);\n"
    "  if (kHigh.x > 0.002 && camh < kHigh.z) {\n"
    "   float2 ih = sk_sphere(org, dw, SK_RE + kHigh.z);\n"
    "   float3 ph = org + dw * ih.y;\n"
    "   float dh = sk_high(kCam.xz + ph.xz + kOff2.zw);\n"
    "   float ah = dh * kHigh.w * exp(-ih.y / (kHaze.z * 4.0));\n"
    "   float3 ch = kKeyC.rgb * (sk_hg(mu2, 0.7) * 1.4 + 0.18) + kAmbT.rgb * 1.3;\n"
    "   bg = lerp(bg, ch, ah);\n"
    "  }\n"
    "  if (kMid.x > 0.002 && camh < kMid.z) {\n"
    "   float2 im = sk_sphere(org, dw, SK_RE + kMid.z);\n"
    "   float3 pm = org + dw * im.y;\n"
    "   float dm = sk_mid(kCam.xz + pm.xz + kOff2.xy);\n"
    "   float thm = dm * (1.0 + 1.5 * (1.0 - kMid.y));\n"
    "   float am = saturate(dm * kMid.w) * exp(-im.y / (kHaze.z * 3.0));\n"
    "   float3 cm = kKeyC.rgb * (sk_hg(mu2, 0.6) * 0.9 + 0.12) * exp(-thm * 1.2) * (0.7 + 0.45 * dm * kMid.y) + kAmbT.rgb * (1.1 - 0.5 * kCloud.w);\n"
    "   bg = lerp(bg, cm, am);\n"
    "  }\n"
    " }\n"
    " if (camh < kLayer.x) {\n"
    "  if (!(ig.x > 0.0)) { t0 = ib.y; t1 = it.y; }\n"
    " } else if (camh < kLayer.y) {\n"
    "  t0 = 0.0;\n"
    "  t1 = (ib.x > 0.0) ? ib.x : it.y;\n"
    " } else if (it.x > 0.0) {\n"
    "  t0 = it.x;\n"
    "  t1 = (ib.x > 0.0) ? ib.x : it.y;\n"
    " }\n"
    " t1 = min(t1, t0 + 60000.0);\n"
    " float T = 1.0;\n"
    " float3 cl = float3(0.0, 0.0, 0.0);\n"
    " float tw0 = 0.0;\n"
    " float tw1 = 0.0;\n"
    " if (kCloud.x > 0.002 && t1 > t0) {\n"
    "  bool vol = kThr2.z > 0.5;\n"
    "  int n = int(kScale.w);\n"
    "  float st = (t1 - t0) / kScale.w;\n"
    "  float t = t0 + st * sk_hash(dw.xz * 4093.0 + float2(dw.y * 37.0, 0.0));\n"
    "  float te = t0;\n"
    "  float mu = dot(dw, kKey.xyz);\n"
    "  float ls = (kLayer.y - kLayer.x) * 0.07;\n"
    "  for (int i = 0; i < 256; i++) {\n"
    "   if (i >= n || T < 0.01 || t > t1) break;\n"
    "   float3 p = org + dw * t;\n"
    "   float hp = (length(p) - rb) / (rt - rb);\n"
    "   float3 w = sk_world(p);\n"
    "   float thr = sk_thrat(w);\n"
    "   float sh = sk_shape(w, hp);\n"
    "   float d = sk_cut(sh, thr);\n"
    "   if (d <= 0.0) { te = t; t += st * 2.0; continue; }\n"
    "   d = sk_erode(w, hp, d);\n"
    "   if (d > 0.003) {\n"
    "    float sig = d * kCloud.z;\n"
    "    float od = 0.0;\n"
    "    float3 q = p;\n"
    "    float3 pl = p;\n"
    "    float hl = hp;\n"
    "    float vu = 1.0;\n"
    "    if (vol) {\n"
    /* ~Sky Cloud Volume. The cloud's light is taken at its surface, where the eye sees it, not up to a step (100 m to
       1 km) inside it, where the sun's light is gone on the lit side as on the other: where the march enters a cloud, its
       surface is found between the last empty sample and this one (the step halved four times, then the crossing read
       between the two last points), and the light read half a mean free path inside it. The coverage's threshold is the
       sample's for the reads about it (the weather's map moves over tens of kilometres). */
    "     if (te >= 0.0) {\n"
    "      float ta = te;\n"
    "      float tb = t;\n"
    "      float fa = -2.0;\n"
    "      float fb = d - 0.003;\n"
    "      for (int b = 0; b < 4; b++) {\n"
    "       float tc = (ta + tb) * 0.5;\n"
    "       float3 pc = org + dw * tc;\n"
    "       float3 wc = sk_world(pc);\n"
    "       float hc = (length(pc) - rb) / (rt - rb);\n"
    "       float fc = sk_erode(wc, hc, sk_cut(sk_shape(wc, hc), thr)) - 0.003;\n"
    "       if (fc > 0.0) { tb = tc; fb = fc; }\n"
    "       else { ta = tc; fa = fc; }\n"
    "      }\n"
    "      float ts = fa > -1.5 ? ta + (tb - ta) * (-fa) / max(fb - fa, 1e-6) : ta;\n"
    "      pl = org + dw * min(ts + 0.5 / max(saturate(d * 4.0) * kCloud.z, 1e-4), t);\n"
    "      hl = (length(pl) - rb) / (rt - rb);\n"
    "     }\n"
    /* The sun's light marched from there in six doubling steps from 25 m (to 1.6 km), each read at its middle: the first
       tens of metres, where a lit side gets its light, are resolved. */
    "     float lj = 25.0;\n"
    "     float lt = 0.0;\n"
    "     for (int j = 0; j < 6; j++) {\n"
    "      q = pl + kKey.xyz * (lt + lj * 0.5);\n"
    "      float hq = (length(q) - rb) / (rt - rb);\n"
    "      if (hq > 1.0) break;\n"
    "      float3 wq = sk_world(q);\n"
    "      float cq = sk_cut(sk_shape(wq, hq), thr);\n"
    "      if (j < 3) cq = sk_erode(wq, hq, cq);\n"
    "      od += saturate(cq * 4.0) * kCloud.z * lj;\n"
    "      lt += lj;\n"
    "      lj *= 2.0;\n"
    "     }\n"
    /* The sky's light from above through the cloud over the point (its depth read 50, 275 and 725 m up), the diffuse
       light's transmission through a slab 1 / (1 + 0.11 depth) (forward scattering, g about 0.85): lit tops, grey
       bases and hollows. */
    "     float3 up = normalize(pl);\n"
    "     float h1 = 1.0 / (rt - rb);\n"
    "     float ou = sk_dv(sk_shape(sk_world(pl + up * 50.0), hl + 50.0 * h1), thr) * 100.0 + sk_dv(sk_shape(sk_world(pl + up * 275.0), hl + 275.0 * h1), thr) * 350.0\n"
    "              + sk_dv(sk_shape(sk_world(pl + up * 725.0), hl + 725.0 * h1), thr) * 550.0;\n"
    "     vu = 1.0 / (1.0 + 0.11 * ou * kCloud.z);\n"
    "    } else {\n"
    "     for (int j = 0; j < 5; j++) {\n"
    "      float lj = ls * (1.0 + float(j));\n"
    "      q += kKey.xyz * lj;\n"
    "      float hq = (length(q) - rb) / (rt - rb);\n"
    "      if (hq > 1.0) break;\n"
    "      od += sk_cloud(sk_world(q), hq) * kCloud.z * lj;\n"
    "     }\n"
    "    }\n"
    "    te = -1.0;\n"
    "    float3 lum = float3(0.0, 0.0, 0.0);\n"
    "    float ao = 1.0;\n"
    "    float bo = 1.0;\n"
    "    float co = 1.0;\n"
    /* The octaves of the multiple scattering and the powder term (the light builds up past a lit surface's first
       depths). With ~Sky Cloud Volume the octaves' extinction is halved at each as their weight (the light deep inside
       no brighter than the energy that reaches it: the shaded side and the base darker than the lit side), and the
       light diffused through the cloud is added, the slab's transmission 1 / (1 + 0.11 depth) at a quarter of an even
       phase (the share of it the seen side gives back): sunlight's grey in the shade rather than the sky's blue. */
    "    for (int k = 0; k < 3; k++) {\n"
    "     lum += kKeyC.rgb * (ao * exp(-od * bo) * lerp(sk_hg(mu, -0.3 * co), sk_hg(mu, 0.8 * co), 0.7));\n"
    "     ao *= 0.5;\n"
    "     bo *= vol ? 0.5 : 0.35;\n"
    "     co *= 0.5;\n"
    "    }\n"
    "    lum *= 2.0 * (1.0 - exp(-od * 2.0 - sig * 60.0)) + 0.25;\n"
    "    if (vol) lum += kKeyC.rgb * (0.0198944 / (1.0 + 0.11 * od));\n"
    /* The ambient: with ~Sky Cloud Volume the sky's from above as it comes through the cloud over the point, the ground's
       from below; else brighter where denser and dimmed with the sun's depth. */
    "    if (vol) lum += lerp(kAmbB.rgb, kAmbT.rgb * vu, saturate(hl + 0.2)) * (1.0 - 0.5 * kCloud.w);\n"
    "    else lum += lerp(kAmbB.rgb, kAmbT.rgb, saturate(hp + 0.2)) * (1.0 - 0.5 * kCloud.w) * (0.35 + 0.65 * d) * (0.15 + 0.85 * exp(-sqrt(od) * (0.22 + 0.55 * kDir2.z)));\n"
    "    if (kFlash.w > 0.0) lum += kFlash.rgb * (exp(-length(w - float3(kBolt.x + kWind.x, kBolt.y - kCam.w + kWind.z, kBolt.z + kWind.y)) / kFlash.w) + 0.02);\n"
    "    float e = exp(-sig * st);\n"
    "    cl += T * (lum - lum * e);\n"
    "    tw0 += T * (1.0 - e) * t;\n"
    "    tw1 += T * (1.0 - e);\n"
    "    T *= e;\n"
    "   } else te = t;\n"
    "   t += st;\n"
    "  }\n"
    "  float tm = tw1 > 0.0 ? tw0 / tw1 : t1;\n"
    "  float fa = exp(-tm / kHaze.z);\n"
    "  float3 hz = lerp(sky, (kAmbT.rgb * 0.8 + kAmbB.rgb * 0.5) * (1.0 - 0.4 * kCloud.w) * 1.2, max(smoothstep(0.55, 0.95, kCloud.x), 0.8 * kDir2.z));\n"
    "  cl = lerp(hz * (1.0 - T), cl, fa);\n"
    " }\n"
    " float3 col = bg * T + cl;\n"
    /* A deck's base seen from under it: the light through it follows its depth, which varies by about a fifth in soft
       undulations of kilometres (a field without a period, 5 to 16 km); the diffuse light through a slab of depth tau,
       1 / (1 + 0.11 tau) (forward scattering, g about 0.85), the deck's mean depth half its extinction over its
       thickness: a low contrast, as a raining sky's (WMO: nimbostratus "diffuse", no cells). Fading with the distance. */
    " if (kCloud.w > 0.0 && camh < kLayer.x && ib.y > 0.0 && !(ig.x > 0.0)) {\n"
    "  float3 pq = sk_world(org + dw * min(ib.y, 25000.0));\n"
    "  float fq = sk_field(pq.xz, kScale.y * 5.3333, 13.5);\n"
    "  float qd = clamp(1.0 + (fq - 0.5) * kField.x, 0.5, 1.5);\n"
    "  float td = kCloud.z * (kLayer.y - kLayer.x) * 0.5 * 0.11;\n"
    "  col *= lerp(1.0, (1.0 + td) / (1.0 + td * qd), smoothstep(0.6, 0.95, kCloud.x) * (1.0 - T) * exp(-ib.y / 12000.0));\n"
    /* ~Sky Variety: a storm's base, low and nearly black, its masses sharply contrasted (a field without a period of
       about 8 km and a finer read of 750 m warped by it, the same spread as before), lit from below by a flash. */
    "  if (kDir2.z > 0.0) {\n"
    "   float fs = sk_field(pq.xz, kScale.y * 6.0, 51.5);\n"
    "   float fm = sk_noise(float3(sk_r2(pq.xz, 0.25882, 0.96593) * (kScale.y * 64.0) + (fs - 0.5) * 24.0, 29.5)).a;\n"
    "   float mass = smoothstep(0.36, 0.64, 0.5 + (fs - 0.5) * 0.58 + (fm - 0.5) * 0.2);\n"
    "   float rim = smoothstep(0.55, 0.75, sk_noise(float3(sk_r2(pq.xz, -0.80902, 0.58779) * (kScale.y * 48.0) + (fs - 0.5) * 24.0, 65.5)).a);\n"
    "   float3 bc = (kAmbB.rgb * 0.7 + kAmbT.rgb * 0.5) * (0.04 + 1.3 * mass * mass + 0.25 * rim * mass);\n"
    "   if (kFlash.w > 0.0) bc += kFlash.rgb * 0.3 * exp(-length(pq.xz - (kBolt.xz + kWind.xy)) / 2500.0);\n"
    "   col = lerp(col, bc, kDir2.z * smoothstep(0.6, 0.95, kCloud.x) * (1.0 - T) * exp(-ib.y / 30000.0));\n"
    "  }\n"

    " }\n"
    /* The pannus under a raining deck (kPannus): dark ragged shreds a few hundred metres under the base, drifting with
       the wind at their height; a field without a period at about 2 km, frayed by the volume's Perlin at 500 m, over the
       threshold of its share; a shred's depth its extinction over 150 m, lit by the deck over it (the colour behind it)
       through itself, 1 / (1 + 0.11 tau); fading with the distance. */
    " if (kPannus.w > 0.0 && camh < kPannus.z && !(ig.x > 0.0)) {\n"
    "  float2 ip = sk_sphere(org, dw, SK_RE + kPannus.z);\n"
    "  if (ip.y > 0.0 && ip.y < 20000.0) {\n"
    "   float2 xp = kCam.xz + dw.xz * ip.y + kPannus.xy;\n"
    "   float fp = sk_field(xp, kScale.y * 21.333, 33.5);\n"
    "   float ep = sk_noise(float3(sk_r2(xp, 0.97030, 0.24192) * (kScale.y * 96.0) + (fp - 0.5) * 24.0, 58.5)).a;\n"
    "   float dp = smoothstep(kField.y, kField.y + kField.z, fp + (ep - 0.5) * 0.6);\n"
    "   float tp = kCloud.z * 150.0 * dp;\n"
    "   col = lerp(col, col / (1.0 + 0.11 * tp), (1.0 - exp(-tp)) * kPannus.w * exp(-ip.y / 12000.0));\n"
    "  }\n"
    " }\n"
    /* The rain under the clouds: veils along the way to the base, thicker in its shafts (the weather's map at the base). */
    " if (kMisc.w > 0.0 && kDir2.w > 0.5 && camh < kLayer.x && !(ig.x > 0.0)) {\n"
    /* ~Sky Variety: the rain hangs in curtains under the clouds: along the eye's ray to the base (or 30 km), twelve
       samples of the rain's columns, dense in the weather map's shafts (cells of about 2 km), streaked by a fine noise
       (the falling veils), thinner near the base; lit by the deck's light below and above, a flash about the bolt. */
    "  float tbr = ib.y > 0.0 ? min(ib.y, 30000.0) : 30000.0;\n"
    "  float dtr = tbr / 12.0;\n"
    "  float trr = 1.0;\n"
    "  float3 rl = float3(0.0, 0.0, 0.0);\n"
    "  float3 rcc = (kAmbB.rgb * 0.9 + kAmbT.rgb * 0.45) * (1.0 - 0.3 * kCloud.w);\n"
    "  for (int i = 0; i < 12; i++) {\n"
    "   float3 pr = org + dw * (dtr * (float(i) + 0.5));\n"
    "   float hr = length(pr) - SK_RE;\n"
    "   if (hr > kLayer.x) break;\n"
    "   float2 xr = kCam.xz + pr.xz + kWind.xy;\n"
    "   float fc = sk_field2(xr, kScale.y * 6.0, 7.5);\n"
    "   float cr = smoothstep(0.5, 0.66, fc);\n"
    "   float fr = lerp(sk_noise(float3(sk_r2(xr, 0.95106, -0.30902) * (kScale.y * 40.0) + (fc - 0.5) * 24.0, 45.5)).a, 0.5, saturate(dtr * float(i) / 15000.0));\n"
    "   float dr = kMisc.w * (0.12 + 2.6 * cr) * (0.3 + 1.4 * fr) * smoothstep(0.0, 0.2, (kLayer.x - hr) / max(kLayer.x, 1.0)) * 0.00011;\n"
    "   float er = exp(-dr * dtr);\n"
    "   float3 lr = rcc + kFlash.rgb * 0.08 * exp(-length(xr - (kBolt.xz + kWind.xy)) / 3000.0);\n"
    "   rl += trr * (1.0 - er) * lr;\n"
    "   trr *= er;\n"
    "  }\n"
    "  col = col * trr + rl;\n"
    " } else if (kMisc.w > 0.0 && camh < kLayer.x && ib.y > 0.0 && !(ig.x > 0.0)) {\n"
    "  float tb = min(ib.y, 25000.0);\n"
    "  float3 pb = sk_world(org + dw * tb);\n"
    "  float shaft = 0.35 + 1.3 * smoothstep(0.4, 0.7, sk_field2(pb.xz, kScale.y * 6.0, 7.5));\n"
    "  float rv = 1.0 - exp(-tb * kMisc.w * 0.00011 * shaft);\n"
    "  float3 rc = (kAmbB.rgb * 0.9 + kAmbT.rgb * 0.35) * (1.0 - 0.35 * kCloud.w) + kFlash.rgb * 0.05;\n"
    "  col = lerp(col, rc, rv);\n"
    " }\n"
    /* ~Sky Variety: under a storm the light beyond its edge leaves a paler band low on the sky. */
    " if (kDir2.z > 0.0 && camh < kLayer.x && !(ig.x > 0.0)) col = lerp(col, (kAmbT.rgb * 0.9 + kAmbB.rgb * 0.6) * 1.5, kDir2.z * 0.45 * exp(-max(dw.y, 0.0) * 22.0));\n"
    /* The bolt under the clouds' base, from it to the ground: jagged, with its glow (added over the scene's fog, seen
       through the rain at the share kBolt2.w). */
    " float bc = 0.0;\n"
    " if (kBolt.w > 0.0) {\n"
    "  float2 bx = kBolt.xz - kCam.xz;\n"
    "  float dh = max(dot(dw.xz, dw.xz), 1e-6);\n"
    "  float tb = dot(bx, dw.xz) / dh;\n"
    "  if (tb > 0.0) {\n"
    "   float y = kCam.y + dw.y * tb;\n"
    "   float ytop = kBolt.y;\n"
    "   float ybot = kCam.w - 30.0;\n"
    "   if (y < ytop && y > ybot) {\n"
    "    float s = kBolt2.x * 100.0;\n"
    "    float u = (ytop - y) / max(ytop - ybot, 1.0);\n"
    "    float jag = (sin(y * 0.011 + s) * 0.55 + sin(y * 0.037 + s * 1.7) * 0.3 + sin(y * 0.13 + s * 2.3) * 0.15) * 90.0 * (0.4 + u);\n"
    "    float2 side = normalize(float2(-dw.z, dw.x));\n"
    "    float2 pt = kCam.xz + dw.xz * tb;\n"
    "    float off = dot(pt - kBolt.xz, side) - jag;\n"
    "    float wpx = tb * 0.0008 + 1.5;\n"
    "    float core = exp(-(off * off) / (wpx * wpx));\n"
    "    float glow = exp(-abs(off) / (tb * 0.015 + 25.0)) * 0.12;\n"
    "    bc = kBolt.w * (core + glow * (1.0 - u * 0.5));\n"
    "   }\n"
    "  }\n"
    " }\n"
    /* The exposure, the tone curve, the display's gamma. */
    " float3 x = col * (kAmbT.w * 1.3);\n"
    " float3 m = x / (float3(1.0, 1.0, 1.0) + x);\n"
    "#ifdef RFV_HDR\n m = sk_hdr_knee(x);\n#endif\n"
    " m = pow(max(m, float3(0.0, 0.0, 0.0)), float3(0.4545, 0.4545, 0.4545));\n"
    /* The game's veil of the dome by the scene's fog, whole at the horizon (where the far scenery meets the sky). */
    " float band = smoothstep(0.0, kHaze.x, max(dw.y, 0.0));\n"
    " float veil = saturate(kHaze.w * lerp(1.0, kHaze.y, band));\n"
    " if (SKY_FOG.w > 0.5) m = lerp(m, fFog, veil);\n"
    /* (~Tone Mapping: the bolt passes white too) */
    "#ifdef RFV_HDR\n"
    " m = max(m + float3(0.85, 0.9, 1.0) * (saturate(bc * 1.6) * kBolt2.w), float3(0.0, 0.0, 0.0));\n"
    "#else\n"
    " m = saturate(m + float3(0.85, 0.9, 1.0) * (saturate(bc * 1.6) * kBolt2.w));\n"
    "#endif\n"
    " float4 o = float4(m, 1.0);\n";

/* The clouds' shadow map (GfxProgFeat.sky 2): each texel a point of the ground (kMap: the map's centre x, z and span;
   its row 0 at v = 0, the quad's y -1), the clouds' optical depth along the sun (kMapL) through the layer, as the
   camera's sun is found (sun_visibility: the forward scattering lets 0.7 of the depth through), with the detail's
   erosion. */
static const char k_cloudmap[] =
    " float2 q = vE.xy * 0.5 + 0.5;\n"
    " float X = kMap.x + (q.x - 0.5) * kMap.z;\n"
    " float Z = kMap.y + (q.y - 0.5) * kMap.z;\n"
    " float3 L = kMapL.xyz;\n"
    " float t0 = kLayer.x / L.y;\n"
    " float t1 = min(kLayer.y / L.y, t0 + 20000.0);\n"
    " float st = (t1 - t0) / 24.0;\n"
    " float od = 0.0;\n"
    " if (kCloud.x > 0.002) {\n"
    "  for (int i = 0; i < 24; i++) {\n"
    "   float t = t0 + st * (float(i) + 0.5);\n"
    "   float hgt = L.y * t;\n"
    "   float hb = max(hgt - kLayer.x, 0.0);\n"
    "   float3 w = float3(X + L.x * t + kWind.x - kShear.x * hb * hb, hgt + kWind.z, Z + L.z * t + kWind.y - kShear.y * hb * hb);\n"
    "   float hp = (hgt - kLayer.x) / (kLayer.y - kLayer.x);\n"
    "   float d = sk_cloud(w, hp);\n"
    "   if (d > 0.0) d = sk_erode(w, hp, d);\n"
    "   od += d * kCloud.z * st;\n"
    "  }\n"
    " }\n"
    " float T = exp(-od * 0.7);\n"
    " if (kDir2.w > 0.5 && kMid.x > 0.002) T *= 1.0 - 0.85 * saturate(sk_mid(float2(X, Z) + L.xz * (kMid.z / L.y) + kOff2.xy) * kMid.w);\n"
    " if (kDir2.w > 0.5 && kHigh.x > 0.002) T *= 1.0 - 0.45 * sk_high(float2(X, Z) + L.xz * (kHigh.z / L.y) + kOff2.zw) * kHigh.w;\n"
    " float4 o = float4(T, T, T, 1.0);\n";

/* The drops on the screen (GfxProgFeat.sky 3): the view's picture (its copy on T0; kView: the view's place in it, row 0
   the screen's top) seen through drops laid out in three grids of cells (18, 32 and 46 a view's height): each cell has
   a drop for a while (2 to 6 s, its place and size drawn again at each turn of its cycle by the cell's hash) with the
   chance of the screen's wetness (kDrop.y); a drop grows in 0.12 s, the air pushes it up and outward with the speed
   (kDrop.z, the share of 60 m/s; slowly down when standing), stretched along its way, gone past a cell; inside, a lens:
   the picture behind it turned over and smaller, darker at its rim, a highlight of the sky. Out of focus (the eye looks
   at the road): soft edges. The alpha is the drops' cover (blended over the picture). */
static const char k_drops[] =
    " float2 q = vE.xy * 0.5 + 0.5;\n"
    " float asp = kDrop.w;\n"
    " float2 p = float2(q.x * asp, q.y);\n"
    " float spd = kDrop.z;\n"
    " float2 vel = float2((q.x - 0.5) * 1.6 * spd, 3.0 * spd - 0.18 * (1.0 - spd));\n"
    " float2 off = float2(0.0, 0.0);\n"
    " float cover = 0.0;\n"
    " float shade = 1.0;\n"
    " float hl = 0.0;\n"
    " for (int l = 0; l < 3; l++) {\n"
    "  float sc = 18.0 + 14.0 * float(l);\n"
    "  float2 g = p * sc;\n"
    "  float2 base = floor(g);\n"
    "  for (int j = 0; j < 9; j++) {\n"
    "   float2 cell = base + float2(float(j - (j / 3) * 3) - 1.0, float(j / 3) - 1.0);\n"
    "   float h0 = sk_hash(cell + float2(float(l) * 17.31, 3.7));\n"
    "   float life = 2.0 + 4.0 * h0;\n"
    "   float cyc = (kDrop.x + h0 * 97.0) / life;\n"
    "   float turn = floor(cyc);\n"
    "   float age = (cyc - turn) * life;\n"
    "   float2 hc = cell + float2(turn * 0.618, turn * 1.414);\n"
    "   if (sk_hash(hc + float2(5.1, float(l))) > kDrop.y * (0.16 + 0.1 * float(l))) continue;\n"
    "   float2 c = cell + 0.2 + 0.6 * float2(sk_hash(hc + 1.3), sk_hash(hc + 2.9));\n"
    "   float2 dsp = vel * (age * age * (0.6 + 0.8 * sk_hash(hc + 7.7)));\n"
    "   float run = length(dsp);\n"
    "   if (run > 1.6) continue;\n"
    "   c += dsp;\n"
    "   float r = (0.08 + 0.3 * pow(sk_hash(hc + 4.4), 2.0)) * smoothstep(0.0, 0.12, age) * (1.0 - smoothstep(0.75, 1.0, age / life));\n"
    "   if (r <= 0.0) continue;\n"
    "   float2 dd = g - c;\n"
    "   float2 dir = run > 1e-4 ? dsp / run : float2(0.0, 1.0);\n"
    "   float along = dot(dd, dir);\n"
    "   float2 dl = float2(along / (1.0 + 2.5 * min(run, 1.0)), dot(dd, float2(-dir.y, dir.x))) / r;\n"
    "   float rr = dot(dl, dl);\n"
    "   if (rr >= 1.0) continue;\n"
    "   float m = (1.0 - smoothstep(0.35, 1.0, rr)) * (1.0 - smoothstep(1.0, 1.6, run));\n"
    "   if (m <= cover) continue;\n"
    "   cover = m;\n"
    "   float z = sqrt(1.0 - rr);\n"
    "   off = -dl * (r / sc) * 1.6;\n"
    "   shade = 1.0 - 0.18 * smoothstep(0.35, 1.0, rr);\n"
    "   float3 nrm = normalize(float3(dl, z));\n"
    "   hl = pow(saturate(dot(nrm, float3(-0.35, 0.55, 0.76))), 60.0) * 0.25;\n"
    "  }\n"
    " }\n"
    " float2 uv = q + float2(off.x / asp, off.y);\n"
    " uv = saturate(uv);\n"
    " float2 cu = float2(kView.x + uv.x * kView.z, kView.y + (1.0 - uv.y) * kView.w);\n"
    " float3 seen = SKY_TEX(cu).rgb * shade + float3(hl, hl, hl);\n"
    "#ifdef RFV_HDR\n"
    " float4 o = float4(max(seen, float3(0.0, 0.0, 0.0)), cover * 0.85);\n"
    "#else\n"
    " float4 o = float4(saturate(seen), cover * 0.85);\n"
    "#endif\n";

/* The port's rain (GfxProgFeat.sky 4): on a cylinder about the eye (vE: its point, radius 1, z along the drops' way;
   kRain: its radius and half height, the clock, the rain's strength; kRain2: the drops' speed, the layer, its share of
   the drops, the streak's length), columns of streaks moving down the axis at the drops' speed (the pattern
   at sv - speed t): in each column's turn of length, a
   drop with the chance of the strength, at a place of its own; a streak as wide as a drop (1.5 mm) or as a pixel, its
   alpha shared over the pixel's width; fading in and out along its length; none under a roof (~Rain Shelter,
   SKY_SHELTER at the streak's point: row 24 the eye's place in the world). Lit by row 0 (rgb, the alpha's scale). */
static const char k_rain[] =
    " float ang = atan2(vE.y, vE.x);\n"
    " float sx = ang * kRain.x;\n"
    " float sv = vE.z * kRain.y;\n"
    " float fw = max(fwidth(sx), 1e-5);\n"
    " float colw = 0.07 + 0.035 * kRain2.y;\n"
    " float a = 0.0;\n"
    " for (int i = 0; i < 2; i++) {\n"
    "  float ci = floor(sx / colw - float(i) * 0.5) + float(i) * 0.5;\n"
    "  float h = sk_hash(float2(ci, kRain2.y * 13.7 + float(i) * 3.1));\n"
    "  float per = kRain2.w + 0.5 + 2.2 * sk_hash(float2(ci * 1.37, 7.0 + kRain2.y));\n"
    "  float vv = sv - kRain.z * kRain2.x * (0.85 + 0.3 * h) + h * 37.0;\n"
    "  float cell = floor(vv / per);\n"
    "  if (sk_hash(float2(ci + 0.71, cell)) > kRain.w * kRain2.z) continue;\n"
    "  float x0 = (ci + 0.15 + 0.7 * sk_hash(float2(cell, ci + 3.3))) * colw;\n"
    "  float wid = max(0.0015, fw);\n"
    "  float cover = (1.0 - smoothstep(0.35 * wid, 0.75 * wid, abs(sx - x0))) * (0.0015 / wid);\n"
    "  float along = (vv - cell * per) / kRain2.w;\n"
    "  cover *= smoothstep(0.0, 0.2, along) * (1.0 - smoothstep(0.65, 1.0, along));\n"
    "  a = max(a, cover);\n"
    " }\n"
    " float3 pwo = SKY_ROW(17).xyz * (vE.x * kRain.x) + SKY_ROW(18).xyz * (vE.y * kRain.x) + SKY_ROW(19).xyz * (vE.z * kRain.y);\n"
    " a *= SKY_SHELTER(SKY_ROW(24).xyz + pwo);\n"
    " float3 lit = SKY_ROW(0).rgb;\n"
    " float3 glow = float3(0.0, 0.0, 0.0);\n"
    " float3 pl = float3(0.0, 0.0, 0.0);\n"
    " float3 pg = float3(0.0, 0.0, 0.0);\n"
    " if (SKY_ROW(19).w > 0.5) {\n"
    /* ~Headlights In Rain: the drop's place from the eye; each lamp's light on it in its cone (a tail lamp: its half
       space), falling off with the distance; the streak brighter, and the mist of the rain glowing in the beam over the
       cylinder's slab (its radius' share of the eye's ray) */
    "  float3 pw = SKY_ROW(17).xyz * (vE.x * kRain.x) + SKY_ROW(18).xyz * (vE.y * kRain.x) + SKY_ROW(19).xyz * (vE.z * kRain.y);\n"
    "  for (int i = 0; i < 8; i++) {\n"
    "   if (float(i) >= SKY_ROW(19).w) break;\n"
    "   float4 lp = SKY_ROW(1 + 2 * i);\n"
    "   float4 ld = SKY_ROW(2 + 2 * i);\n"
    /* one lamp, or a pair: the second at row 32 + i (w 1); a head lamp's light at row 40 + i (its car's colour) */
    "   for (int e = 0; e < 2; e++) {\n"
    "   if (e == 1 && SKY_ROW(32 + i).w < 0.5) break;\n"
    "   float3 lpos = e == 0 ? lp.xyz : SKY_ROW(32 + i).xyz;\n"
    "   float4 lq = SKY_ROW(40 + i);\n"
    /* with ~Beam Light a lamp as a light (lk_drop): a drop takes twice its phase's share (extinction efficiency 2); the
       mist's glow over the slab (its optical depth 0.0025 x the rain x the radius) once, without the beams in the air */
    "   if (lq.w != 0.0) {\n"
    "    float x = lk_drop(lpos, lp, ld, lq.w, pw);\n"
    "    float3 col = lp.w > 0.0 ? lq.rgb : float3(1.0, 0.05, 0.02);\n"
    "    pl += col * (2.0 * x);\n"
    "    pg += col * (x * kRain.w * kRain.x * 0.0025 * (1.0 - SKY_ROW(21).x));\n"
    "    continue;\n"
    "   }\n"
    "   float3 dv = pw - lpos;\n"
    "   float dl = max(length(dv), 0.05);\n"
    "   float cs = dot(dv / dl, ld.xyz);\n"
    "   float cone = lp.w > 0.0 ? smoothstep(ld.w - 0.03, ld.w + 0.1, cs) : smoothstep(-0.1, 0.6, cs);\n"
    "   float rg = abs(lp.w);\n"
    "   float att = cone / (1.0 + dl * dl / (rg * rg * 0.06));\n"
    "   float3 lc = lp.w > 0.0 ? SKY_ROW(40 + i).rgb : float3(1.0, 0.05, 0.02) * 2.0;\n"
    "   lit += lc * att;\n"
    "   glow += lc * ((lp.w > 0.0 ? smoothstep(0.9, 0.985, cs) : 0.0) * att * kRain.w * kRain.x * 0.0025 * (1.0 - SKY_ROW(21).x));\n"
    "   }\n"
    "  }\n"
    " }\n"
    /* the lamps' light on a streak (~Beam Light): the drop's radiance x the time it stays on the streak's points, its
       diameter over the streak's length (pi / 4 of it averaged over the drop's disc: Garg and Nayar, "Photorealistic
       rendering of rain streaks", 2006), through the fog and the picture's curve, on the streak's cover of the pixel */
    " float ts = 0.785398 * 0.0015 / max(kRain2.w, 0.01);\n"
    " float3 lpix = (float3(1.0, 1.0, 1.0) - exp(-pl * ts)) * SKY_ROW(24).w;\n"
    " float4 o = float4(lit * (a * SKY_ROW(0).w) + lpix * a + glow + (float3(1.0, 1.0, 1.0) - exp(-pg)) * SKY_ROW(24).w, 1.0);\n";

/* The PC's tone mapping (~Tone Mapping, docs/PORTING_PC.md "Tone mapping (port choice)"): a sky drawn into the world's
   picture of floating point (the program's text defines RFV_HDR, and RFV_HDR_KNEE, where the GT7 curve's linear section
   ends in the game's light). The sky's own display curve (Reinhard's x / (1 + x) of its exposed radiance) is kept up to
   that knee, where the tone curve keeps the game's values as they are; past it the radiance goes on at Reinhard's slope
   there instead of folding under 1, and the tone curve's shoulder brings it to white: the sun's disc and the light about
   it pass white, the rest of the sky is the same picture. The light sky's table holds the display value: its radiance
   found again from it (sk_hdr_disp). */
static const char k_hdr_funcs[] =
    "#ifdef RFV_HDR\n"
    "float3 sk_hdr_knee(float3 x) {\n"
    " float k = RFV_HDR_KNEE;\n"
    " float xk = k / (1.0 - k);\n"
    " return lerp(x / (float3(1.0, 1.0, 1.0) + x), k + (x - xk) * ((1.0 - k) * (1.0 - k)), step(float3(xk, xk, xk), x));\n"
    "}\n"
    "float3 sk_hdr_disp(float3 m) {\n"
    " float3 r = pow(clamp(m, 0.0, 1.0), float3(2.2, 2.2, 2.2));\n"
    " return pow(sk_hdr_knee(r / max(float3(1.0, 1.0, 1.0) - r, float3(1e-4, 1e-4, 1e-4))), float3(0.4545, 0.4545, 0.4545));\n"
    "}\n"
    "#endif\n";

/* The light sky (GfxProgFeat.sky 8, ~Light Sky; sky_lite_params gives its rows): the dome's direction reads the table
   (SKY_TEX) by its angle from the key light's azimuth and its height; the sun's corona and limb-darkened disc, the
   moon's disc lit by the sun; the game's veil by the scene's fog. */
static const char k_lite[] =
    " float3 dw = normalize(float3(dot(fW0, vE), dot(fW1, vE), dot(fW2, vE)));\n"
    " float ca = dot(dw.xz, SKY_ROW(0).xy) / max(length(dw.xz), 0.0001);\n"
    " float2 uv = float2(sqrt(saturate(0.5 - 0.5 * ca)), sqrt(saturate(dw.y)));\n"
    " float3 m = SKY_TEX(uv * float2(0.984375, 0.96875) + float2(0.0078125, 0.015625)).rgb;\n"
    " float cs = dot(dw, SKY_ROW(1).xyz);\n"
    " m += SKY_ROW(3).rgb * exp((min(cs, 1.0) - 1.0) * 3000.0);\n"
    " float a = sqrt(max(1.0 - cs * cs, 0.0)) * SKY_ROW(1).w;\n"
    " if (cs > 0.0 && a < 1.0) m = max(m, SKY_ROW(2).rgb * (1.0 - 0.6 * (1.0 - sqrt(1.0 - a * a))));\n"
    " float cm = dot(dw, SKY_ROW(4).xyz);\n"
    " if (cm > 0.0 && SKY_ROW(5).w > 0.0) {\n"
    "  float3 q = (dw - SKY_ROW(4).xyz * cm) * SKY_ROW(4).w;\n"
    "  float rq = dot(q, q);\n"
    "  if (rq < 1.0) {\n"
    "   float3 nrm = q - SKY_ROW(4).xyz * sqrt(1.0 - rq);\n"
    "   m = max(m, SKY_ROW(5).rgb * (saturate(dot(nrm, SKY_ROW(1).xyz) * 4.0) * smoothstep(1.0, 0.92, rq)));\n"
    "  }\n"
    " }\n"
    "#ifdef RFV_HDR\n m = sk_hdr_disp(m);\n#endif\n"
    " float band = smoothstep(0.0, SKY_ROW(6).x, max(dw.y, 0.0));\n"
    " float veil = saturate(SKY_ROW(6).w * lerp(1.0, SKY_ROW(6).y, band));\n"
    " if (SKY_FOG.w > 0.5) m = lerp(m, fFog, veil);\n"
    "#ifdef RFV_HDR\n"
    " float4 o = float4(max(m, float3(0.0, 0.0, 0.0)), 1.0);\n"
    "#else\n"
    " float4 o = float4(saturate(m), 1.0);\n"
    "#endif\n";

/* ~Sky Cloud Map in the program's text (written when the choice is on, read once a run): the first `from` of out (n
   bytes) made `to`; n's new length (unchanged when it is not there or does not fit). */
static size_t text_sub(char *out, size_t cap, size_t n, const char *from, const char *to) {
    char *at = strstr(out, from);
    size_t lf = strlen(from), lt = strlen(to);
    if (!at || n - lf + lt + 1 > cap) return n;
    memmove(at + lt, at + lf, n - (size_t)(at - out) - lf + 1);
    memcpy(at, to, lt);
    return n - lf + lt;
}

/* Its functions: the map at the point before the warp (gM, kept for the shape and the threshold read after it), the
   warp; the shape with the map's kind, height and unevenness; the threshold of the map's coverage; the world's point
   warped. */
static const char k_map_funcs[] =
    "#define kCM SKY_ROW(31)\n"
    "float4 gM = float4(0.5, 0.5, 0.5, 0.5);\n"
    "float3 sk_warp(float3 w) {\n"
    " gM = SKY_MAP(w.xz * kCM.y);\n"
    " return float3(w.x + (gM.b - 0.5) * kCM.z, w.y, w.z + (gM.a - 0.5) * kCM.z);\n"
    "}\n"
    "float sk_shape(float3 w, float h) {\n"
    " float4 n = sk_noise(sk_rb(w) * kScale.x + float3(0.0, (gM.b + gM.a - 1.0) * 32.0, 0.0));\n"
    " float fbm = n.g * 0.625 + n.b * 0.25 + n.a * 0.125;\n"
    " float k = saturate(kCloud.y + (gM.g - 0.5) * kCM.w);\n"
    " float u = lerp(0.3, 0.06, saturate(1.0 - abs(k * 2.0 - 1.0) * 2.0));\n"
    " return saturate((n.r - (fbm - 1.0)) / (2.0 - fbm)) * sk_hgrad(saturate(h / lerp(0.7, 1.3, gM.g) - (n.a - 0.5) * u), k);\n"
    "}\n"
    "float sk_thrat(float3 w) {\n"
    " return sk_thr(saturate(kCloud.x + (gM.r - 0.5) * kLayer.z * 2.0 * 1.25));\n"
    "}\n";

static size_t map_text(int part, char *out, size_t cap, size_t n) {
    if (!sky_cloud_map_on()) return n;
    if (part == 0) {
        /* the cumulus's profile (hgrad), the functions before the shape, the world's point warped, the middle layer's */
        n = text_sub(out, cap, n, " float cu = saturate(h / 0.25) * saturate((0.65 - h) / 0.25);\n",
                     " float cu = saturate(h / 0.06) * saturate((0.65 - h) / 0.3);\n");
        {
            const char *a = strstr(out, "float sk_shape(float3 w, float h) {\n"), *b = strstr(out, "float sk_cut(float s, float thr)");
            if (a && b && b > a) {
                char old[1024];
                size_t l = (size_t)(b - a);
                if (l < sizeof(old)) {
                    memcpy(old, a, l);
                    old[l] = 0;
                    n = text_sub(out, cap, n, old, k_map_funcs);
                }
            }
        }
        n = text_sub(out, cap, n,
                     "float3 sk_world(float3 p) { float r = length(p); float hb = max(r - SK_RE - kLayer.x, 0.0); return float3(kCam.x + p.x + kWind.x - kShear.x * hb * hb, r - SK_RE + kWind.z, kCam.z + p.z + kWind.y - kShear.y * hb * hb); }\n",
                     "float3 sk_world(float3 p) { float r = length(p); float hb = max(r - SK_RE - kLayer.x, 0.0); return sk_warp(float3(kCam.x + p.x + kWind.x - kShear.x * hb * hb, r - SK_RE + kWind.z, kCam.z + p.z + kWind.y - kShear.y * hb * hb)); }\n");
        n = text_sub(out, cap, n, "float sk_mid(float2 xz) {\n", "float sk_mid(float2 xz) {\n xz = sk_warp(float3(xz.x, 0.0, xz.y)).xz;\n");
    } else if (part == 1) {
        /* the clouds' extinction steepened as their light's (sk_dv): a cumulus's edge sharp; the rain's shafts through the
           warp */
        n = text_sub(out, cap, n, "    float sig = d * kCloud.z;\n", "    float sig = saturate(d * 3.0) * kCloud.z;\n");
        n = text_sub(out, cap, n, "   float2 xr = kCam.xz + pr.xz + kWind.xy;\n",
                     "   float2 xr = sk_warp(float3(kCam.x + pr.x + kWind.x, 0.0, kCam.z + pr.z + kWind.y)).xz;\n");
    } else if (part == 2) {
        /* the shadow map through the same warped volume */
        n = text_sub(out, cap, n, "   float3 w = float3(X + L.x * t + kWind.x - kShear.x * hb * hb, hgt + kWind.z, Z + L.z * t + kWind.y - kShear.y * hb * hb);\n",
                     "   float3 w = sk_warp(float3(X + L.x * t + kWind.x - kShear.x * hb * hb, hgt + kWind.z, Z + L.z * t + kWind.y - kShear.y * hb * hb));\n");
    }
    return n;
}

/* ~Sky Cloud Layers in the program's text (written when the choice is on, read once a run; sky.c lay_veil, lay_cells,
   lay_cirrus, mid_tau, high_tau: the same fields). Part 0: sk_mid and sk_high remade. A layer's point is warped by the
   weather's map (~Sky Cloud Map; gLm the map there: its coverage's share spreads the regime's, less toward a full cover,
   its cells' strength takes the depth from 0.8 to 1.25 times); the middle layer's map, coverage, patches and veil are
   read once at the point the eye's ray meets it (sk_mid_at), its cells at each sample about it. sk_lprof: the share of
   the middle layer's height a sample finds full (a veil fills it from a density of 0.5, a cell is a lens, thicker where
   denser); sk_midtau, sk_hightau: the layers' optical depth straight across; sk_llum: a sample's light as the low
   clouds' (the sun's three octaves through the depth toward it, the powder term, the light diffused through it, the
   sky's from above through the depth over it, the ground's from below). */
static const char k_layer_funcs[] =
    "float2 sk_lr(float2 p, float c, float s) { return float2(p.x * c - p.y * s, p.x * s + p.y * c); }\n"
    "float4 gLm = float4(0.5, 0.5, 0.5, 0.5);\n"
    "float gLk = 1.0;\n"
    "float gLc = 0.0;\n"
    "float gLp = 0.5;\n"
    "float gLv = 0.0;\n"
    "float2 sk_lwarp(float2 xz) {\n"
    "#ifdef SK_LMAP\n"
    " float3 w = sk_warp(float3(xz.x, 0.0, xz.y));\n"
    " gLm = gM;\n"
    " return w.xz;\n"
    "#else\n"
    " gLm = float4(0.5, 0.5, 0.5, 0.5);\n"
    " return xz;\n"
    "#endif\n"
    "}\n"
    "float sk_lveil(float2 xz) {\n"
    " float s = 64.0 / 9000.0;\n"
    " float a = sk_noise(float3(sk_lr(xz, 0.8196, 0.5729) * s, 5.5)).a;\n"
    " float b = sk_noise(float3(sk_lr(xz, -0.4447, 0.8957) * (s * 2.43) + 17.0, 9.5)).a;\n"
    " return a * 0.62 + b * 0.38;\n"
    "}\n"
    "float sk_lcells(float2 xz) {\n"
    " float s = 64.0 / 9000.0;\n"
    " float a = sk_noise(float3(sk_lr(xz, 0.61566, 0.78801) * (s * 3.1), 9.5)).b;\n"
    " float b = sk_noise(float3(sk_lr(xz, 0.3902, 0.9208) * (s * 2.17) + 29.0, 37.5)).b;\n"
    " return max(a, b * 0.93) * (0.45 + 1.1 * gLp);\n"
    "}\n"
    "float2 sk_mid_at(float2 xz) {\n"
    " xz = sk_lwarp(xz);\n"
    " gLc = saturate(kMid.x + (gLm.r - 0.5) * 1.1 * (1.0 - smoothstep(0.75, 1.0, kMid.x)));\n"
    " gLk = lerp(0.8, 1.25, gLm.g);\n"
    " gLp = sk_noise(float3(sk_lr(xz, 0.9323, -0.3616) * (64.0 / 7300.0), 47.5)).a;\n"
    " gLv = kMid.y < 0.995 ? sk_lveil(xz) : 0.0;\n"
    " return xz;\n"
    "}\n"
    "float sk_mid_cells(float2 xz) { return kMid.y > 0.005 ? sk_lcells(xz) : 0.0; }\n"
    "float sk_mid_d(float cells) {\n"
    " float tv = sk_q(gLc, kQv);\n"
    " float tc = sk_q(gLc, kQc);\n"
    " return lerp(smoothstep(tv - 0.1, tv + 0.1, gLv), smoothstep(tc - 0.06, tc + 0.06, cells), kMid.y);\n"
    "}\n"
    "float sk_mid(float2 xz) { return sk_mid_d(sk_mid_cells(sk_mid_at(xz))); }\n"
    "float sk_lprof(float d, float hf) {\n"
    " float hw = lerp(saturate(d * 2.0), pow(max(d, 0.0), 0.6), kMid.y);\n"
    " return d * smoothstep(0.0, 0.22, hw - abs(hf * 2.0 - 1.0));\n"
    "}\n"
    "float sk_midtau(float d) {\n"
    " float hw = lerp(saturate(d * 2.0), pow(max(d, 0.0), 0.6), kMid.y);\n"
    " return lerp(2.6, 6.0, kMid.y) * kMid.w * gLk * d * (2.0 * smoothstep(0.0, 0.22, hw - 0.6667) + smoothstep(0.0, 0.22, hw)) / 3.0;\n"
    "}\n"
    "float sk_high(float2 xz) {\n"
    " xz = sk_lwarp(xz);\n"
    " float cov = min(saturate(kHigh.x + (gLm.r - 0.5) * 0.7 * (1.0 - smoothstep(0.8, 1.0, kHigh.x))), max(kHigh.x, 0.85));\n"
    " gLk = lerp(0.75, 1.3, gLm.g);\n"
    " float u = dot(xz, kDir2.xy);\n"
    " float v = xz.y * kDir2.x - xz.x * kDir2.y;\n"
    " float s = 64.0 / 12000.0;\n"
    " float st = lerp(1.0, 0.2, kHigh.y);\n"
    " float4 w = sk_noise(float3(u * s * 0.25, v * s * 0.6, 3.5));\n"
    " v += (w.a - 0.5) * 2500.0;\n"
    " float2 q2 = sk_lr(float2(u, v), 0.9872, 0.1593);\n"
    " float2 q3 = sk_lr(float2(u, v), 0.9940, -0.1094);\n"
    " float f = sk_noise(float3(q3.x * s * st * 3.7 + 5.0, q3.y * s * 9.3, 55.5)).a;\n"
    " float n = sk_noise(float3(u * s * st, v * s, 21.5)).a * 0.5 + sk_noise(float3(q2.x * s * st * 2.3 + 11.0, q2.y * s * 3.7, 27.5)).a * 0.32 + f * 0.18;\n"
    " float t = sk_q(cov, kQh);\n"
    " return smoothstep(t - 0.04, t + 0.12, n) * (0.45 + 0.55 * smoothstep(0.3, 0.7, f));\n"
    "}\n"
    "float sk_hightau(float d) { return 0.45 * kHigh.w * gLk * d; }\n"
    "float3 sk_llum(float od, float mu, float vu, float hf) {\n"
    " float3 lum = float3(0.0, 0.0, 0.0);\n"
    " float ao = 1.0;\n"
    " float bo = 1.0;\n"
    " float co = 1.0;\n"
    " for (int k = 0; k < 3; k++) {\n"
    "  lum += kKeyC.rgb * (ao * exp(-od * bo) * lerp(sk_hg(mu, -0.3 * co), sk_hg(mu, 0.8 * co), 0.7));\n"
    "  ao *= 0.5;\n"
    "  bo *= 0.5;\n"
    "  co *= 0.5;\n"
    " }\n"
    " return lum + kKeyC.rgb * (0.0198944 / (1.0 + 0.5 * od)) + lerp(kAmbB.rgb, kAmbT.rgb * vu, saturate(hf + 0.2)) * (1.0 - 0.5 * kCloud.w);\n"
    "}\n";

/* Part 1: the layers drawn over the air, the sun and the stars, the high one first. The high layer (thin: one sample)
   lit through half its depth toward the sun, its opacity its depth along the eye's ray (the ray's cosine to the
   layer's vertical, at least 0.25: thicker toward the horizon, four times at most). The middle layer marched in three
   samples through its thickness (350 m for cells, 900 for a veil) along the eye's ray from where it meets the layer's
   middle (four thicknesses of it at most), each lit through the depth between it and the sun's side of the layer (its
   own density and the one read once toward the sun, a quarter of the thickness away; the sun's height taken at 0.3 at
   least, a cell's side lit by a low sun through the gaps about it), its light given as the low clouds' (Beer-Lambert's
   step). Both faded with their distance as the first version's. */
static const char k_layer_body[] =
    " if (kDir2.w > 0.5 && !(ig.x > 0.0)) {\n"
    "  float mu2 = dot(dw, kKey.xyz);\n"
    "  float ly = max(abs(kKey.y), 0.3);\n"
    "  if (kHigh.x > 0.002 && camh < kHigh.z) {\n"
    "   float2 ih = sk_sphere(org, dw, SK_RE + kHigh.z);\n"
    "   float3 ph = org + dw * ih.y;\n"
    "   float czh = max(dot(dw, normalize(ph)), 0.03);\n"
    "   float dh = sk_high(kCam.xz + ph.xz + kOff2.zw);\n"
    "   if (dh > 0.0) {\n"
    "    float tvh = sk_hightau(dh);\n"
    "    float3 lh = sk_llum(tvh * 0.5 / ly, mu2, 1.0, 0.5);\n"
    "    float ah = (1.0 - exp(-tvh / max(czh, 0.25))) * exp(-ih.y / (kHaze.z * 4.0));\n"
    "    bg = lerp(bg, lh, ah);\n"
    "   }\n"
    "  }\n"
    "  if (kMid.x > 0.002 && camh < kMid.z) {\n"
    "   float hh = lerp(900.0, 350.0, kMid.y);\n"
    "   float2 im = sk_sphere(org, dw, SK_RE + kMid.z);\n"
    "   float3 pm = org + dw * im.y;\n"
    "   float czm = max(dot(dw, normalize(pm)), 0.25);\n"
    "   float lnm = hh / czm;\n"
    "   float2 wc = sk_mid_at(kCam.xz + pm.xz + kOff2.xy);\n"
    "   float sgm = lerp(2.6, 6.0, kMid.y) * kMid.w * gLk / hh;\n"
    "   float dsm = sk_mid_d(sk_mid_cells(wc + kKey.xz * (hh * 0.25 / ly)));\n"
    "   float Tm = 1.0;\n"
    "   float3 Lm = float3(0.0, 0.0, 0.0);\n"
    "   for (int i = 0; i < 3; i++) {\n"
    "    float hf = (float(i) + 0.5) / 3.0;\n"
    "    float dl = sk_mid_d(sk_mid_cells(wc + dw.xz * (lnm * (hf - 0.5))));\n"
    "    float c = sk_lprof(dl, hf);\n"
    "    if (c <= 0.0) continue;\n"
    "    float hs = kKey.y >= 0.0 ? 1.0 - hf : hf;\n"
    "    float up = sgm * 0.5 * (c + sk_lprof(dsm, kKey.y >= 0.0 ? 0.5 + 0.5 * hf : 0.5 * hf)) * hs * hh;\n"
    "    float sgc = sgm * c;\n"
    "    float odm = up / ly;\n"
    "    float3 lum = sk_llum(odm, mu2, 1.0 / (1.0 + 0.5 * up), hf);\n"
    "    float e = exp(-sgc * lnm / 3.0);\n"
    "    Lm += Tm * (lum - lum * e);\n"
    "    Tm *= e;\n"
    "   }\n"
    "   float fdm = exp(-im.y / (kHaze.z * 3.0));\n"
    "   bg = bg * (1.0 - (1.0 - Tm) * fdm) + Lm * fdm;\n"
    "  }\n"
    " }\n";

/* The text from `from` to the end of the first `until` after it made `to`; n's new length (unchanged when either is
   not there or the text does not fit). */
static size_t text_splice(char *out, size_t cap, size_t n, const char *from, const char *until, const char *to) {
    char *a = strstr(out, from), *b;
    size_t lf, lt = strlen(to);
    if (!a || (b = strstr(a, until)) == 0) return n;
    b += strlen(until);
    lf = (size_t)(b - a);
    if (n - lf + lt + 1 > cap) return n;
    memmove(a + lt, b, n - (size_t)(b - out) + 1);
    memcpy(a, to, lt);
    return n - lf + lt;
}

static size_t layers_text(int part, char *out, size_t cap, size_t n) {
    if (!sky_cloud_layers_on()) return n;
    if (part == 0) {
        /* sk_mid and sk_high (with ~Sky Cloud Map the weather's map and its warp) */
        char *t = malloc(sizeof(k_layer_funcs) + 32);
        if (!t) return n;
        snprintf(t, sizeof(k_layer_funcs) + 32, "%s%s", sky_cloud_map_on() ? "#define SK_LMAP\n" : "", k_layer_funcs);
        n = text_splice(out, cap, n, "float sk_mid(float2 xz) {\n", " return smoothstep(t - 0.04, t + 0.12, n);\n}\n", t);
        free(t);
    } else if (part == 1) {
        n = text_splice(out, cap, n, " if (kDir2.w > 0.5 && !(ig.x > 0.0)) {\n  float mu2 = dot(dw, kKey.xyz);\n", "   bg = lerp(bg, cm, am);\n  }\n }\n",
                        k_layer_body);
    } else if (part == 2) {
        /* the clouds' shadow map: the layers' depth along the sun, as the camera's sun (sun_visibility) */
        n = text_sub(out, cap, n,
                     " if (kDir2.w > 0.5 && kMid.x > 0.002) T *= 1.0 - 0.85 * saturate(sk_mid(float2(X, Z) + L.xz * (kMid.z / L.y) + kOff2.xy) * kMid.w);\n",
                     " if (kDir2.w > 0.5 && kMid.x > 0.002) T *= exp(-sk_midtau(sk_mid(float2(X, Z) + L.xz * (kMid.z / L.y) + kOff2.xy)) / max(L.y, 0.1));\n");
        n = text_sub(out, cap, n, " if (kDir2.w > 0.5 && kHigh.x > 0.002) T *= 1.0 - 0.45 * sk_high(float2(X, Z) + L.xz * (kHigh.z / L.y) + kOff2.zw) * kHigh.w;\n",
                     " if (kDir2.w > 0.5 && kHigh.x > 0.002) T *= exp(-sk_hightau(sk_high(float2(X, Z) + L.xz * (kHigh.z / L.y) + kOff2.zw)) / max(L.y, 0.1));\n");
    }
    return n;
}

/* ~True Cloud Shadows in the shadow map's text (part 2, written when the choice is on): 40 samples along the sun, the
   march left once the sun is gone (0.1 % left), with ~Sky Cloud Map the view's extinction (sk_body's sig). */
static size_t tcs_text(int part, char *out, size_t cap, size_t n) {
    if (part != 2 || !sky_true_cloud_shadows_on()) return n;
    n = text_sub(out, cap, n, " float st = (t1 - t0) / 24.0;\n", " float st = (t1 - t0) / 40.0;\n");
    n = text_sub(out, cap, n, "  for (int i = 0; i < 24; i++) {\n", "  for (int i = 0; i < 40; i++) {\n");
    n = text_sub(out, cap, n, "   od += d * kCloud.z * st;\n  }\n",
                 sky_cloud_map_on() ? "   od += saturate(d * 3.0) * kCloud.z * st;\n   if (od > 10.0) break;\n  }\n"
                                    : "   od += d * kCloud.z * st;\n   if (od > 10.0) break;\n  }\n");
    return n;
}

/* ---- the sky's effects over the world's picture (docs/PORTING.md "The sky's effects (port choices)") ----
   What the backend's pass of the world adds to it (gfx.h GfxPost; the PC's vk_post.c and vk_tone.c), each from the sky
   and the weather of the moment.

   The lens of ~Lens Flare, declared (an onboard camera's): a protective window (N-BK7, flat, 2 mm), 8 mm of air, a
   biconvex singlet (N-BK7, radii 31 mm, 4 mm thick: f about 30.6 mm) with the stop at its front (f/4), the four faces
   of both with a broadband anti-reflection coating (the quarter-half-quarter of three layers at 550 nm: Al2O3 1.63 on
   the glass, a half wave of ZrO2 2.10, MgF2 1.38 to the air; Lockhart and King 1947, H. A. Macleod, "Thin-Film
   Optical Filters": its reflectance by the layers' characteristic matrices, 0.04 to 0.2 % across the visible), and the
   sensor's cover glass (uncoated: Fresnel's 4 %). Each ghost is light reflected twice, at a later face j and back at
   an earlier face i (M. B. Hullin et al., "Physically-Based Real-Time Lens Flare Rendering", SIGGRAPH 2011; S. Lee
   and E. Eisemann, "Practical Real-Time Lens-Flare Rendering", EGSR 2013): its path's paraxial matrix (the unfolded
   system: a refraction (n2 - n1) / R the same both ways, a mirror -2 n / R, a transfer d / n) gives its centre on the
   line from the picture's axis to the sun (the chief ray's image against the sun's, m) and its radius (the stop's edge
   imaged, rho = |A| a / f radians); its light is R_i R_j of the sun's irradiance into the lens spread over that disc
   (a radiance R_i R_j / (pi max(rho, alpha)^2) times it; the sun's disc of angular radius alpha), at three wavelengths
   (610, 550, 465 nm: N-BK7's index by Schott's Sellmeier coefficients). The ghosts take their share of the sun seen,
   never more: a coated lens's ghosts are faint, the sensor's own reflection (the mirror image of the sun through the
   flat window, m = -1) the brightest. */
#define LENS_FACES 5
static double nbk7(double um) {
    double l2 = um * um;
    return sqrt(1.0 + 1.03961212 * l2 / (l2 - 0.00600069867) + 0.231792344 * l2 / (l2 - 0.0200179144) + 1.01046945 * l2 / (l2 - 103.560653));
}

/* The reflectance at normal incidence, at um, of the lens's coating on glass of index ng (the same from either side):
   its layers from the air inward, each its index and its optical thickness in quarter waves of 550 nm; the product of
   their characteristic matrices [[cos d, i sin d / n], [i n sin d, cos d]] keeps a real diagonal and an imaginary
   off-diagonal (held as a, b, c, e: [[a, i b], [i c, e]]); then B = a + i b ng, C = i c + e ng, r = (B - C) / (B + C). */
static double coat_r(double um, double ng) {
    static const double nl[3] = {1.38, 2.10, 1.63}, ql[3] = {1.0, 2.0, 1.0};
    double a = 1.0, b = 0.0, c = 0.0, e = 1.0, re, im, rd, id;
    int k;
    for (k = 0; k < 3; k++) {
        double dl = 3.14159265358979 * 0.5 * ql[k] * 0.55 / um, cs = cos(dl), sn = sin(dl);
        double a2 = a * cs - b * nl[k] * sn, b2 = a * sn / nl[k] + b * cs, c2 = c * cs + e * nl[k] * sn, e2 = -c * sn / nl[k] + e * cs;
        a = a2;
        b = b2;
        c = c2;
        e = e2;
    }
    re = a - e * ng;
    im = b * ng - c;
    rd = a + e * ng;
    id = b * ng + c;
    return (re * re + im * im) / (rd * rd + id * id);
}

/* m = T(d) m, m = P(phi) m (a 2 x 2 ray matrix A B C D on y, n u) */
static void ray_t(double m[4], double d) {
    m[0] += d * m[2];
    m[1] += d * m[3];
}

static void ray_p(double m[4], double phi) {
    m[2] -= phi * m[0];
    m[3] -= phi * m[1];
}

static void lens_ghosts(void) {
    static const double um[3] = {0.610, 0.550, 0.465};
    const double a = 3.75, flat = 0.0;
    int c, i, j, k, n = 0;
    for (c = 0; c < 3; c++) {
        double ng = nbk7(um[c]), R[4] = {flat, flat, 31.0, -31.0}, n1[4] = {1.0, ng, 1.0, ng}, n2[4] = {ng, 1.0, ng, 1.0}, d[4] = {2.0, 8.0, 4.0, 0.0};
        double rf[LENS_FACES], m[4] = {1, 0, 0, 1}, f, lst = 2.0 / ng + 8.0;
        for (k = 0; k < 4; k++) rf[k] = coat_r(um[c], ng);
        rf[4] = (ng - 1.0) * (ng - 1.0) / ((ng + 1.0) * (ng + 1.0));
        /* the main image: the back focal distance that focuses the parallel light, the focal length */
        for (k = 0; k < 4; k++) {
            ray_p(m, R[k] != 0.0 ? (n2[k] - n1[k]) / R[k] : 0.0);
            if (k < 3) ray_t(m, d[k] / n2[k]);
        }
        d[3] = -m[0] / m[2];
        ray_t(m, d[3]);
        f = m[1];
        for (i = 0; i < LENS_FACES; i++)
            for (j = i + 1; j < LENS_FACES; j++) {
                double g[4] = {1, 0, 0, 1}, rho, share;
                for (k = 0; k < j; k++) {
                    ray_p(g, R[k] != 0.0 ? (n2[k] - n1[k]) / R[k] : 0.0);
                    ray_t(g, d[k] / n2[k]);
                }
                if (j < 4 && R[j] != 0.0) ray_p(g, -2.0 * n1[j] / R[j]);
                for (k = j - 1; k > i; k--) {
                    ray_t(g, d[k] / n2[k]);
                    ray_p(g, R[k] != 0.0 ? (n2[k] - n1[k]) / R[k] : 0.0);
                }
                ray_t(g, d[i] / n2[i]);
                if (R[i] != 0.0) ray_p(g, 2.0 * n2[i] / R[i]);
                ray_t(g, d[i] / n2[i]);
                for (k = i + 1; k < 4; k++) {
                    ray_p(g, R[k] != 0.0 ? (n2[k] - n1[k]) / R[k] : 0.0);
                    ray_t(g, d[k] / n2[k]);
                }
                rho = fabs(g[0]) * a / f;
                share = rf[i] * rf[j] / (3.14159265358979 * fmax(rho, SUN_RADIUS) * fmax(rho, SUN_RADIUS));
                /* A ghost the brightest sun (E = pi) leaves under 2^-12 (a quarter of the 8-bit screen's first step at the
                   exposure's highest, four times) is not drawn: it cannot show. */
                if (n >= GFX_POST_GHOSTS || share * 3.14159265358979 < 1.0 / 4096.0) continue;
                g_post.ghost[n][0] = (float)((g[1] - g[0] * lst) / f);
                g_post.ghost[n][1] = (float)rho;
                g_post.ghost[n][2] = (float)share;
                g_post.ghost[n][3] = (float)c;
                n++;
            }
    }
    g_post.ghosts = n;
}

/* The lens's glare (its veiling glare): light scattered by the glass's faces and the barrel, spread about the sun by
   a glare spread function (E.-V. Talvala et al., "Veiling Glare in High Dynamic Range Imaging", SIGGRAPH 2007: the
   glare a small bright spot makes, by its distance): A / (theta^2 + theta0^2), the classic law of the scattered light's
   fall (1 / theta^2: Stiles and Holladay, the CIE's disability glare, 1 to 30 degrees), its core the sun's own disc
   (theta0 its angular radius), bounded at 30 degrees (the law's range; (1 - (theta / bound)^2)^2 to 0 there), carrying
   1.5 % of the sun's irradiance into the lens (a coated lens's veiling glare index, ISO 9358: 1 to 2 %): A from that
   share, integrated over the disc (u = theta^2: pi A J, J = [c^2 ln(c / u0) - 2 c (c - u0) + (c^2 - u0^2) / 2] / U^2,
   U the bound squared, u0 = theta0^2, c = U + u0). Only the sun seen brings it: nothing comes from the rest of the
   picture, never a veil over all of it. A later bloom that spreads every bright pixel would draw a halo about the sun's
   disc too: it then takes this glare's place (A 0), the ghosts staying the lens's (docs/PORTING.md "The lens flare
   redone"). */
#define LENS_GLARE_SHARE 0.015
#define LENS_GLARE_BOUND 0.5235988 /* 30 degrees */
#define LENS_HOOD 0.1745329f       /* 10 degrees: how far out of the picture the hood lets the sun's light in */
#define LENS_VIS_TAU 0.12f         /* the sun's seen share smoothed over 0.12 s: no flicker behind a fence or leaves */
static void lens_glare(float out[3]) {
    double u0 = (double)SUN_RADIUS * SUN_RADIUS, U = LENS_GLARE_BOUND * LENS_GLARE_BOUND, c = U + u0;
    double J = (c * c * log(c / u0) - 2.0 * c * (c - u0) + 0.5 * (c * c - u0 * u0)) / (U * U);
    out[0] = (float)(LENS_GLARE_SHARE / (3.14159265358979 * J));
    out[1] = (float)u0;
    out[2] = (float)LENS_GLARE_BOUND;
}

/* A value of the game's picture to light: sRGB's curve, as the effects' pass reads the picture (vk_post.c pp_dec). The
   game shades in those values, clamped (shaders.c: the texture times saturate(ambient + diffuse x cos)): a white card
   under a light reads min(light, 1) there. */
static float pic_lin(float s) {
    s = s < 0.0f ? 0.0f : s > 1.0f ? 1.0f : s;
    return s <= 0.04045f ? s / 12.92f : powf((s + 0.055f) / 1.055f, 2.4f);
}

/* CIECAM02's luminance-level adaptation factor F_L of an adapting luminance (cd/m2). */
static float cam_fl(float la) {
    float k = 1.0f / (5.0f * la + 1.0f), k4 = k * k * k * k;
    return 0.2f * k4 * (5.0f * la) + 0.1f * (1.0f - k4) * (1.0f - k4) * cbrtf(5.0f * la);
}

/* linear Rec. 709 to CAT02's cones (CIE 159:2004's M_CAT02 after the sRGB primaries' matrix to XYZ, D65) */
static void cat02(const float rgb[3], float lms[3]) {
    lms[0] = 0.3904725f * rgb[0] + 0.5499044f * rgb[1] + 0.0089016f * rgb[2];
    lms[1] = 0.0709259f * rgb[0] + 0.9631074f * rgb[1] + 0.0013581f * rgb[2];
    lms[2] = 0.0231427f * rgb[0] + 0.1280122f * rgb[1] + 0.9360519f * rgb[2];
}

void sky_post_frame(int views, const float *rect, int inside) {
    GfxPost p;
    float eye[3], view[16], proj[16], vc[16], amb[3], sun[3], h, share, wl[3], grey[3], adapt = 0.0f, lux;
    int k, i, j;
    uint64_t now;
    post_ask();
    if (!(g_post.haze || g_post.flare || g_post.expo || g_post.grade || g_post.gcurve || g_post.gsat || g_post.gsun || g_post.bloom || g_post.glare)) return;
    if (!g_s.dome || !g_s.light || !g_s.sun.ok || views <= 0 || views > GFX_POST_VIEWS || !rect) return;
    memset(&p, 0, sizeof(p));
    /* the pictures, the centre (the last drawn) first */
    for (k = 0; k < views; k++) {
        int src = k == 0 ? views - 1 : k - 1;
        if (!lights_view_camera(views, src, eye, view, proj)) return;
        if (k == 0) memcpy(vc, view, sizeof(vc));
        memcpy(p.rect[k], rect + src * 4, sizeof(p.rect[k]));
        p.proj[k][0] = proj[0];
        p.proj[k][1] = proj[5];
        p.proj[k][2] = proj[8];
        p.proj[k][3] = proj[9];
        p.proj[k][4] = proj[10];
        p.proj[k][5] = proj[14];
        for (i = 0; i < 3; i++)
            for (j = 0; j < 3; j++) {
                p.e2w[k][i * 3 + j] = view[4 * i + j];
                p.e2c[k][i * 3 + j] = vc[i] * view[j] + vc[4 + i] * view[4 + j] + vc[8 + i] * view[8 + j];
            }
    }
    p.views = views;
    p.haze = g_post.haze;
    p.shafts = g_post.shafts;
    p.flare = g_post.flare;
    p.expo = g_post.expo;
    p.grade = g_post.grade;
    h = g_s.sun.sun[1];
    share = g_s.share_cam;
    /* the lights in the picture's scale: a white card under the ambient alone, facing the sun, on level ground (the
       scene's white), and an 18 % grey card there (its sRGB value 0.4614 times the light: the game's shading) */
    for (k = 0; k < 3; k++) {
        float w = g_s.amb_now[k] + g_s.sun_clear[k] * fmaxf(h, 0.0f) * share;
        amb[k] = pic_lin(g_s.amb_now[k]);
        sun[k] = pic_lin(g_s.sun_clear[k]);
        wl[k] = pic_lin(w);
        grey[k] = pic_lin(0.4614f * fminf(w, 1.0f));
    }
    /* the air: sky.c's (the haze of the frame's row 18), its light in the scene's scale: the sun's irradiance pi x its
       colour (a white card facing it reads its colour), the sky's radiance its ambient (a white card under a uniform sky
       reads the sky's radiance), the ground's under it (half of the sphere about, Lambertian 0.15) */
    p.eye_h = eye[1] - g_s.ground;
    memcpy(p.sun, g_s.sun.sun, sizeof(p.sun));
    for (k = 0; k < 3; k++) {
        p.sun_air[k] = 3.14159265f * sun[k];
        p.sky_air[k] = 0.5f * amb[k] + 0.5f * MS_ALBEDO * wl[k];
        p.beta_r[k] = k_br[k];
    }
    p.sun_seen = share;
    {
        float hz = g_s.haze_row > 0.0f ? g_s.haze_row : 1.0f;
        CloudShape cs;
        cloud_shape(&cs);
        p.beta_m = k_bm * hz;
        p.ext_m = k_em * hz;
        p.h_r = 8000.0f;
        p.h_m = 1200.0f;
        p.g = 0.76f;
        p.cloud_base = cs.cov > 0.01f ? cs.base : 1e9f;
        p.reach = 0.5f * CLOUD_SPAN;
        p.aerial = g_s.aerial > 1.0f ? g_s.aerial : 40000.0f;
    }
    /* the lens: the sun in the centre picture, its light into the lens through the clouds (the camera's march) and the
       hood, the lens's glare about it and its ghosts (lens_ghosts, lens_glare); the sun's place for ~Grade Sun too (the
       share of its disc seen: vk_post.c's measure) and ~Bloom (its disc's light) */
    if (g_post.flare || g_post.gsun || g_post.bloom || g_post.glare) {
        float e[3], el, out = 1.0f, hood;
        if (g_post.flare && !g_post.ghosts) {
            lens_ghosts();
            if (!g_post.said) {
                char line[512];
                float gl[3];
                size_t n;
                lens_glare(gl);
                n = (size_t)snprintf(line, sizeof(line), "sky: the lens (~Lens Flare): %d ghosts of 30 drawn, the glare A %.3g about the sun to %.0f deg; "
                                     "the green ghosts (m/rho/radiance per irradiance):", g_post.ghosts, (double)gl[0], (double)gl[2] * 57.29578);
                for (k = 0; k < g_post.ghosts && n < sizeof(line); k++)
                    if (g_post.ghost[k][3] == 1.0f)
                        n += (size_t)snprintf(line + n, sizeof(line) - n, " %.3f/%.4f/%.3g", (double)g_post.ghost[k][0], (double)g_post.ghost[k][1],
                                              (double)g_post.ghost[k][2]);
                glview_log(line);
            }
        }
        for (k = 0; k < 3; k++) e[k] = vc[k] * p.sun[0] + vc[4 + k] * p.sun[1] + vc[8 + k] * p.sun[2];
        el = sqrtf(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
        if (el > 1e-6f)
            for (k = 0; k < 3; k++) p.sun_eye[k] = e[k] / el;
        if (e[2] < -1e-3f) {
            /* the sun's angle out of the centre picture (0 within it): along each axis, its tangent's angle past the
               frustum's edge (the projection's P0 P8, P5 P9: ndc = P0 x / -z - P8) */
            float tx = e[0] / -e[2], ty = e[1] / -e[2], dx, dy;
            float x0 = atanf((p.proj[0][2] - 1.0f) / p.proj[0][0]), x1 = atanf((p.proj[0][2] + 1.0f) / p.proj[0][0]);
            float y0 = atanf((p.proj[0][3] - 1.0f) / p.proj[0][1]), y1 = atanf((p.proj[0][3] + 1.0f) / p.proj[0][1]);
            dx = fmaxf(fmaxf(atanf(tx) - x1, x0 - atanf(tx)), 0.0f);
            dy = fmaxf(fmaxf(atanf(ty) - y1, y0 - atanf(ty)), 0.0f);
            out = sqrtf(dx * dx + dy * dy);
            p.sun_ndc[0] = (p.proj[0][0] * e[0] + p.proj[0][2] * e[2]) / -e[2];
            p.sun_ndc[1] = (p.proj[0][1] * e[1] + p.proj[0][3] * e[2]) / -e[2];
        }
        /* The hood: the camera's housing, cut to the field, lets the sun's light reach the front glass up to LENS_HOOD
           out of the picture, less and less (a light just out of the field still flares a lens: Unity's "Allow Off
           Screen" for the same reason); behind the camera none. */
        hood = 1.0f - smooth(0.0f, LENS_HOOD, out);
        p.sun_on = hood > 0.0f && e[2] < -1e-3f ? 1.0f : 0.0f;
        p.sun_rad = SUN_RADIUS;
        /* the irradiance into the lens (a card facing the sun reads the scene's sun: pi x it), through the clouds as the
           scene's light takes it (the camera's march and the deck's cover: share_cam), the hood's share; the night's
           sun under the horizon gives none (its colour fades there) */
        for (k = 0; k < 3; k++) p.sun_lens[k] = 3.14159265f * sun[k] * g_s.share_cam * hood;
        p.vis_tau = LENS_VIS_TAU;
        if (g_post.flare) {
            lens_glare(p.glare);
            /* ~Bloom draws the eye's scattered light about the sun: the lens's glare left out, never counted twice */
            if (g_post.bloom) p.glare[0] = 0.0f;
            p.ghosts = g_post.ghosts;
            memcpy(p.ghost, g_post.ghost, sizeof(p.ghost));
        }
    }
    /* the exposure: the scene's 18 % grey card under its light (the ambient and the sun on level ground), the game's law of
       adaptation (lights.c: the picture as the light's power 1 - a), the pupil's range (2 to 8 mm: four stops) and its
       times (it closes in about 1 s, opens in about 5 s: time constants of a third of those) */
    lux = lights_scene_lux(&adapt);
    p.expo_target = log2f(fmaxf(lum(grey), 1e-7f));
    p.expo_k = adapt;
    p.expo_range = 2.0f;
    p.expo_bright = 1.0f / 3.0f;
    p.expo_dark = 5.0f / 3.0f;
    now = prof_now();
    p.dt = g_post.t_prev && now > g_post.t_prev ? (float)((double)(now - g_post.t_prev) * 1e-6) : 0.0f;
    if (p.dt > 1.0f) p.dt = 0.0f;
    g_post.t_prev = now;
    /* the grade: CAT02 from the scene's white to the clear noon's (the GDB's full day: its ambient and its sun at the
       zenith), by CIECAM02's degree of adaptation D at the adapting luminance L_A = 20 % of the white's (E / pi), times
       the cones' share of the eye's response (CIE 191:2010's mesopic coefficient m for an S/P ratio of 1: 0.767 +
       0.3334 log10 L_A, 0 at 0.005 cd/m2, 1 at 5: the night's blue is the rods', not a light the cones adapt to); on
       the surfaces only (vk_post.c: the sky is a light); the colourfulness as F_L^(1/4) against the clear noon's (the
       Hunt effect), L_A at least 0.4 cd/m2 (the cones'). With ~Grade Light Colour its degree is the weather mod's
       (grade.c grade_light: at most about 0.12, none at night or in the rain), the sun's colour in the scene's white
       around its luminance only as the sun is low (5 to 20 degrees, in the game's values as the game adds its lights),
       the white aimed at warmed under an overcast sky. */
    {
        /* the colour grading's inputs (grade.c: the sun's ramps, the scene's light index and its weights, the clouds'
           cover, the rain, the sun's share hidden at the camera, the camera in the car) */
        CloudShape cs;
        cloud_shape(&cs);
        grade_inputs(&p.gin, h, lux, cs.cov, g_s.rain, share, inside);
    }
    p.cat[0] = p.cat[1] = p.cat[2] = 1.0f;
    p.chroma = 1.0f;
    if (g_post.grade) {
        float da[3], ds[3], wr[3], lw[3], lr[3], la = 0.2f * lux / 3.14159265f, ld = 0.2f * lights_day_lux() / 3.14159265f, D, yw, yr;
        track_tod_colours(2, da, ds);
        for (k = 0; k < 3; k++) wr[k] = pic_lin(da[k] + ds[k]);
        if (g_post.glight) {
            float sc, warm, ys = lum(g_s.sun_clear), wd[3];
            D = grade_light(&p.gin, &sc, &warm);
            for (k = 0; k < 3; k++) wd[k] = pic_lin(g_s.amb_now[k] + (ys + sc * (g_s.sun_clear[k] - ys)) * fmaxf(h, 0.0f) * share);
            cat02(wd, lw);
            yw = lum(wd);
            wr[0] *= 1.0f + warm;
            wr[2] *= 1.0f - warm;
        } else {
            D = 1.0f - (1.0f / 3.6f) * expf((-la - 42.0f) / 92.0f);
            D *= fminf(fmaxf(0.767f + 0.3334f * log10f(fmaxf(la, 1e-6f)), 0.0f), 1.0f);
            cat02(wl, lw);
            yw = lum(wl);
        }
        cat02(wr, lr);
        yr = lum(wr);
        if (yw > 1e-9f && yr > 1e-9f)
            for (k = 0; k < 3; k++) p.cat[k] = lw[k] > 1e-12f ? D * lr[k] * (yw / yr) / lw[k] + 1.0f - D : 1.0f;
        p.chroma = fminf(powf(cam_fl(fmaxf(la, 0.4f)) / cam_fl(ld), 0.25f), 1.0f);
        if (g_post.glight && !g_post.said_light) {
            char line[256];
            g_post.said_light = 1;
            snprintf(line, sizeof(line), "sky: ~Grade Light Colour: the degree of adaptation %.4f (the sun at %.1f deg, rain %.2f), CAT02's gains %.4f %.4f %.4f",
                     (double)D, (double)p.gin.h, (double)p.gin.rain, (double)p.cat[0], (double)p.cat[1], (double)p.cat[2]);
            glview_log(line);
        }
    }
    {
        grade_frame(&p.gr, &p.gin, g_post.gcurve, g_post.gsat, g_post.gsun, g_post.bloom, g_post.glare, p.grade ? p.chroma : 1.0f, p.dt);
        if (!g_post.said_grade) {
            char line[512];
            g_post.said_grade = 1;
            snprintf(line, sizeof(line), "sky: the colour grading's index X = 0.03 (L_day / L_A)^%.4f (the sun 10 deg under the horizon: 0.25); now the sun at "
                       "%.1f deg, X %.4f, A %.2f N %.2f J %.2f V %.2f S %.2f L %.2f T %.2f, cover %.2f, rain %.2f, sun hidden %.2f, inside %d",
                       (double)grade_index_power(), (double)p.gin.h, (double)p.gin.x, (double)p.gin.w[GRADE_A], (double)p.gin.w[GRADE_N],
                       (double)p.gin.w[GRADE_J], (double)p.gin.w[GRADE_V], (double)p.gin.w[GRADE_S], (double)p.gin.w[GRADE_L],
                       (double)p.gin.w[GRADE_T], (double)p.gin.cover, (double)p.gin.rain, (double)p.gin.shade, inside);
            glview_log(line);
        }
    }
    gfx_post(&p);
}

size_t sky_program_text(int part, char *out, size_t cap) {
    size_t n = 0;
    if (!out || !cap) return 0;
    out[0] = 0;
    /* Part 6: the beams in the air (~Beam In Air), written with the beams (lights.c); parts 5 and 7, the splashes and
       their veil, with the splashes (splash.c), whose functions follow part 0's. */
    if (part == 6) return lights_air_text(out, cap);
    if (part == 5 || part == 7) return splash_program_text(part, out, cap);
    /* Parts 9 and 10: the drops on the camera's lens and on the rear view's mirror (~Rain Lens Drops, ~Rain Mirror
       Drops, rainfx_lens.c); 11 the drops leaving the cars (~Rain Car Drips, rainfx_drips.c). */
    if (part == 9 || part == 10) return rainfx_lens_program_text(part, out, cap);
    if (part == 11) return rainfx_drips_program_text(out, cap);
    if (part == 8) return put(out, cap, 0, "%s", k_lite);
    /* (part 0: the HDR helpers of ~Tone Mapping first, kept out of every text that does not define RFV_HDR) */
    if (part == 0) n = put(out, cap, n, "%s", k_hdr_funcs);
    n = put(out, cap, n, "%s", part == 0 ? k_funcs : part == 2 ? k_cloudmap : part == 3 ? k_drops : part == 4 ? k_rain : k_body);
    if (part <= 2) n = map_text(part, out, cap, n);
    if (part <= 2) n = layers_text(part, out, cap, n);
    n = tcs_text(part, out, cap, n);
    if (part == 0 && n < cap) n += splash_program_text(0, out + n, cap - n);
    /* the lamps' light on water (lights.c lk_drop: the rain's streaks, the splashes' veil) */
    if (part == 0 && n < cap) n += lights_drop_text(out + n, cap - n);
    return n;
}
