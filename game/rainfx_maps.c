/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The port's rain on the cars: the drops landing and the runs (rainfx.h rainfx_maps_frame; the maps themselves are the
   backend's, gfx.h gfx_rain_maps). Drawing only; the random draws are the port's own, never the game's. */
#include "rainfx.h"

#include "port.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define RM_RUNS 4000       /* the runs at most (the spec's budget) */
#define RM_RUNS_SOFT 3800  /* past it they age ten times faster */
#define RM_LANDINGS 1024   /* the drops of a frame at most */
#define RM_FIXED 1024      /* the fixed drops' texture */

typedef struct Run {
    float x, y;        /* -1..1 over the map */
    float life;        /* s left */
    float dx, dy;      /* its way (a unit vector; +y down the sides) */
    float speed;       /* the map's widths a second */
    float size, value;
    int moving;
} Run;

static struct {
    double acc, sacc;
    uint32_t rng;
    float seed;
    Run run[RM_RUNS];
    int nrun;
    float drops[RM_LANDINGS * 8];
    int nd;
    float runs[RM_RUNS * 8];
    int nr;
    unsigned fixed;
    int fixed_tried, started;
    int idle;  /* steps since the last landing or run */
} M;

static float sat(float x) {
    return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
}

/* xorshift32, seeded once with a constant: the same drops in every run of the same frames */
static float rnd(void) {
    uint32_t x = M.rng ? M.rng : 0x9E3779B9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    M.rng = x;
    return (float)(x >> 8) * (1.0f / 16777216.0f);
}

/* An object's own random number: the fraction of K times its seed (K 1357, 2577.229, 3357.6125). */
static float hk(float seed, float k) {
    float v = seed * k;
    return v - floorf(v);
}

/* A smooth noise of the place on the map (-1..1), cells of a quarter of it. */
static float hash2(int x, int y) {
    uint32_t h = (uint32_t)(x & 3) * 374761393u + (uint32_t)(y & 3) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return (float)((h ^ (h >> 16)) & 0xFFFFu) * (2.0f / 65535.0f) - 1.0f;
}
static float noise(float x, float y) {
    float gx = (x + 1.0f) * 2.0f, gy = (y + 1.0f) * 2.0f, fx, fy, a, b;
    int ix = (int)floorf(gx), iy = (int)floorf(gy);
    fx = gx - (float)ix;
    fy = gy - (float)iy;
    fx = fx * fx * (3.0f - 2.0f * fx);
    fy = fy * fy * (3.0f - 2.0f * fy);
    a = hash2(ix, iy) + (hash2(ix + 1, iy) - hash2(ix, iy)) * fx;
    b = hash2(ix, iy + 1) + (hash2(ix + 1, iy + 1) - hash2(ix, iy + 1)) * fx;
    return a + (b - a) * fy;
}

static float wrap(float v) {
    while (v >= 1.0f) v -= 2.0f;
    while (v < -1.0f) v += 2.0f;
    return v;
}

/* A drop landing: an ellipse of size 0.02 + 0.03 s, its aspect (1.2 - 0.4 s, 0.8 + 0.4 s), turned at random. */
static void landing(float x, float y, float s, float value) {
    float *o, seed;
    if (M.nd >= RM_LANDINGS) return;
    M.seed += 0.6180339887f;
    if (M.seed >= 1.0f) M.seed -= 1.0f;
    seed = M.seed + 0.001f;
    o = &M.drops[M.nd++ * 8];
    o[0] = wrap(x);
    o[1] = wrap(y);
    o[2] = 0.02f + 0.03f * s;
    o[3] = hk(seed, 1357.0f) * 6.2831853f;
    o[4] = hk(seed, 2577.229f);
    o[5] = value;
    o[6] = 1.2f - 0.4f * s;
    o[7] = 0.8f + 0.4f * s;
}

/* A run starting at (x, y): its way mostly down, biased aside by the noise of its place; 0.01 to 0.4 of the map's
   width a second (the map spans 2 here); 1 s. */
static void run_start(Run *r) {
    float n = noise(r->x, r->y), sx = 2.0f * (n < 0.0f ? -1.0f : 1.0f) * n * n, l = sqrtf(sx * sx + 1.0f);
    r->dx = sx / l;
    r->dy = 1.0f / l;
    r->speed = 0.01f + 0.39f * rnd();
    r->life = 1.0f;
    r->moving = 1;
}

static Run *run_new(float x, float y) {
    Run *r;
    if (M.nrun >= RM_RUNS) return 0;
    r = &M.run[M.nrun++];
    memset(r, 0, sizeof(*r));
    r->x = x;
    r->y = y;
    r->size = 0.01f * (0.5f + 1.5f * rnd());
    r->value = 0.6f + 0.4f * rnd();
    return r;
}

/* One 60 Hz step: the landings (q a step, each with its satellites), the runs they start, the runs moved and drawn. */
static void step(const RainFxNow *now, float thr) {
    float dt = 1.0f / 60.0f;
    int i;
    if (now->q > 0.0f && rnd() < now->q) {
        float s = rnd(), x = rnd() * 2.0f - 1.0f, y = rnd() * 2.0f - 1.0f, value = 0.5f + 0.5f * s * s;
        int sats = (int)(20.0f * s * s), k;
        landing(x, y, s, value);
        /* a drop already resting under it runs (two drops met) */
        for (i = 0; i < M.nrun; i++) {
            Run *r = &M.run[i];
            float ddx = r->x - x, ddy = r->y - y, reach = 0.02f + 0.03f * s;
            if (!r->moving && ddx * ddx + ddy * ddy < reach * reach) run_start(r);
        }
        if (0.6f + 0.4f * value > thr) {
            Run *r = run_new(wrap(x), wrap(y));
            if (r) run_start(r);
        } else if (value > 0.75f) {
            Run *r = run_new(wrap(x), wrap(y));
            if (r) r->life = 10.0f;
        }
        for (k = 0; k < sats; k++) {
            float a = rnd() * 6.2831853f, d = 0.1f * sqrtf(rnd());
            landing(x + d * cosf(a), y + d * sinf(a), 0.0f, 0.5f);
        }
    }
    for (i = 0; i < M.nrun;) {
        Run *r = &M.run[i];
        r->life -= dt * (i >= RM_RUNS_SOFT ? 10.0f : 1.0f);
        if (r->life <= 0.0f) {
            M.run[i] = M.run[--M.nrun];
            continue;
        }
        if (r->moving) {
            r->x = wrap(r->x + r->dx * r->speed * 2.0f * dt);
            r->y = wrap(r->y + r->dy * r->speed * 2.0f * dt);
            if (M.nr < RM_RUNS) {
                float *o = &M.runs[M.nr++ * 8];
                o[0] = r->x;
                o[1] = r->y;
                o[2] = r->size;
                o[3] = atan2f(-r->dx, r->dy);
                o[4] = 0.0f;
                o[5] = r->value;
                o[6] = 0.6f;
                o[7] = 1.6f;
            }
        }
        i++;
    }
}

/* The fixed drops: round drops of 3 to 15 texels at random places, a cap's height each, the higher kept; RG the normal,
   B the cover, A the height; its levels. */
static void fixed_make(void) {
    float *h = calloc((size_t)RM_FIXED * RM_FIXED, sizeof(float));
    uint8_t *rgba = malloc((size_t)RM_FIXED * RM_FIXED * 4);
    uint32_t keep = M.rng;
    int k, x, y;
    M.fixed_tried = 1;
    if (!h || !rgba) {
        free(h);
        free(rgba);
        return;
    }
    M.rng = 0x2545F491u;
    for (k = 0; k < 2600; k++) {
        float cx = rnd() * RM_FIXED, cy = rnd() * RM_FIXED, u = rnd(), r = 3.0f + 12.0f * u * u;
        int x0 = (int)floorf(cx - r), x1 = (int)ceilf(cx + r), y0 = (int)floorf(cy - r), y1 = (int)ceilf(cy + r);
        for (y = y0; y <= y1; y++)
            for (x = x0; x <= x1; x++) {
                float ddx = ((float)x + 0.5f - cx) / r, ddy = ((float)y + 0.5f - cy) / r, d2 = ddx * ddx + ddy * ddy, v;
                float *t = &h[(size_t)(y & (RM_FIXED - 1)) * RM_FIXED + (size_t)(x & (RM_FIXED - 1))];
                if (d2 >= 1.0f) continue;
                v = sqrtf(1.0f - d2) * (0.4f + 0.6f * u);
                if (v > *t) *t = v;
            }
    }
    M.rng = keep;
    for (y = 0; y < RM_FIXED; y++)
        for (x = 0; x < RM_FIXED; x++) {
            float c = h[(size_t)y * RM_FIXED + (size_t)x];
            float nx = h[(size_t)y * RM_FIXED + (size_t)((x - 1) & (RM_FIXED - 1))] - h[(size_t)y * RM_FIXED + (size_t)((x + 1) & (RM_FIXED - 1))];
            float ny = h[(size_t)((y - 1) & (RM_FIXED - 1)) * RM_FIXED + (size_t)x] - h[(size_t)((y + 1) & (RM_FIXED - 1)) * RM_FIXED + (size_t)x];
            uint8_t *o = &rgba[((size_t)y * RM_FIXED + (size_t)x) * 4];
            o[0] = (uint8_t)(sat(0.5f + 2.0f * nx) * 255.0f + 0.5f);
            o[1] = (uint8_t)(sat(0.5f + 2.0f * ny) * 255.0f + 0.5f);
            o[2] = c > 0.0f ? 255 : 0;
            o[3] = (uint8_t)(sat(c) * 255.0f + 0.5f);
        }
    M.fixed = gfx_tex_rgba_mips(rgba, RM_FIXED, RM_FIXED, 1, 1).tex;
    free(h);
    free(rgba);
}

void rainfx_maps_frame(void) {
    const RainFxNow *now = rainfx_now();
    GfxRainMaps m;
    float strength = port_value(PORT_RAIN_CAR_DROPS), v, mm, thr;
    int n, k, steps;
    if (!port_on(PORT_RAIN_CAR_WET) || !port_on(PORT_RAIN_CAR_DROPS) || !(strength > 0.0f)) return;
    /* nothing made before the first rain of the run */
    if (!M.started && !(now->q > 0.0f)) return;
    M.started = 1;
    if (!M.fixed_tried) fixed_make();
    M.acc += now->dt;
    n = (int)(M.acc * 60.0);
    if (n > 4) {
        n = 4;
        M.acc = 0.0;
    } else {
        M.acc -= n / 60.0;
    }
    M.sacc += 0.3 * now->dt;
    k = (int)(M.sacc / 0.02);
    M.sacc -= k * 0.02;
    /* the threshold of a run: lower at speed (full at 200 km/h) and in a heavy rain */
    v = rainfx_car_speed(0);
    mm = sat(0.018f * fabsf(v));
    mm = mm + (1.0f - mm) * 0.3f * now->W;
    thr = 0.99f + (0.93f - 0.99f) * mm;
    M.nd = M.nr = 0;
    for (steps = n; n > 0; n--) step(now, thr);
    /* the maps faded out 10 s after the last drop or run: no step any more until the next */
    M.idle = M.nd || M.nr || M.nrun ? 0 : M.idle + steps;
    memset(&m, 0, sizeof(m));
    m.updates = M.idle > 600 ? 0 : steps;
    m.streak_steps = (float)k;
    m.drops = M.drops;
    m.ndrops = M.nd;
    m.runs = M.runs;
    m.nruns = M.nr;
    m.fixed = M.fixed;
    gfx_rain_maps(&m);
}
