/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The port's rain on the cars: each car's map of its wetness seen from above and its block for the lit programs
   (rainfx.h rainfx_car_block). Drawing only: nothing here is read by the simulation. */
#include "rainfx.h"

#include "glview.h"
#include "port.h"
#include "water.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#define RC_SLOTS 136   /* the draw ids -2 .. 133 */
#define RC_SIDE 32     /* the map's cells a side */
#define RC_WIDEN 0.6f  /* the body's box widened on each side (m) */

typedef struct RainCarMap {
    float w[RC_SIDE * RC_SIDE];  /* each cell's wetness (0..1), row by row along z */
    float box[4];                /* x0, z0, 1 / width, 1 / length in the car's frame */
    float mean;                  /* the mean the far draws read (8.3) */
    float pos[3];                /* its place at its last update (its speed) */
    float speed;                 /* forward (m/s, the car's -z), signed */
    double clock;                /* the sky's clock of its last update */
    unsigned frame;              /* the frame of its last update */
    int waited;                  /* frames since its last update */
    int updates;                 /* updates since the mean was taken */
    int started;
} RainCarMap;

static RainCarMap g_map[RC_SLOTS];
static unsigned g_frame;
static double g_frame_clock = -1.0;
static double g_said = -1.0e30;

static float sat(float x) {
    return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
}

/* The updates' pace by the car's level of detail (its distance / 8 m): every frame, then every 2, 3, 4, 10 frames. */
static int rc_pace(float dist) {
    int level = (int)(dist / 8.0f);
    return level <= 0 ? 1 : level <= 2 ? 2 : level <= 6 ? 3 : level <= 14 ? 4 : 10;
}

/* A cell's wetness w moved on by dt seconds under an exposure e: drying slowly below half (0.0025/s), faster above
   by running off (0.02/s); wetting toward 0.8 e at 0.1/s (sat((0.8 e - w) 200) of it); in steps of at most a quarter
   second (a car not drawn for minutes catches up in at most 64 of them). */
static float rc_step(float w, float e, float dt) {
    int n = (int)ceilf(dt / 0.25f), i;
    float h, target = 0.8f * e;
    if (n < 1) return w;
    if (n > 64) n = 64;
    h = dt / (float)n;
    for (i = 0; i < n; i++) {
        w -= (w < 0.5f ? 0.0025f : 0.02f) * h;
        if (w < 0.0f) w = 0.0f;
        if (target > w) {
            w += sat((target - w) * 200.0f) * 0.1f * h;
            if (w > target) w = target;
        }
    }
    return w;
}

/* The mean of 8.3: the map halved to 16 x 16, the central 12 x 12 of min(v / 0.498, 1). */
static float rc_mean(const RainCarMap *m) {
    float s = 0.0f;
    int x, z;
    for (z = 2; z < 14; z++)
        for (x = 2; x < 14; x++) {
            const float *c = m->w + (size_t)(z * 2) * RC_SIDE + (size_t)x * 2;
            float v = 0.25f * (c[0] + c[1] + c[RC_SIDE] + c[RC_SIDE + 1]);
            s += fminf(v / 0.498f, 1.0f);
        }
    return s / 144.0f;
}

/* One update of car slot m: dt seconds of the sky's clock. */
static void rc_update(RainCarMap *m, int id, const RainCarIn *in, float dt) {
    const RainFxNow *now = rainfx_now();
    float wet_i = sat(10.0f * now->I), cap = 1.0f - now->D, splash = 0.0f, wxz[4][2], wd[4];
    float y = in->hi[1];
    int x, z, k, nw = id >= 0 ? water_car_wheels(id, wxz, wd) : 0;
    /* its own wheels' water thrown on its sides and its floor: the deepest under them, at speed (the spray's) */
    if (nw > 0) {
        float deep = 0.0f;
        for (k = 0; k < nw; k++) deep += wd[k];
        splash = sat(0.8f * sat(250.0f * deep * 0.001f)) * sat(fabsf(m->speed) / 15.0f);
    }
    for (z = 0; z < RC_SIDE; z++) {
        float cz = m->box[1] + ((float)z + 0.5f) / ((float)RC_SIDE * m->box[3]);
        for (x = 0; x < RC_SIDE; x++) {
            float cx = m->box[0] + ((float)x + 0.5f) / ((float)RC_SIDE * m->box[2]);
            float wp[3], e = 0.0f, *w = &m->w[z * RC_SIDE + x];
            if (wet_i > 0.0f) {
                /* the cell's top seen from above in the world: the open sky over it (~Rain Shelter's map) */
                for (k = 0; k < 3; k++) wp[k] = in->pos[k] + in->rot[k] * cx + in->rot[3 + k] * y + in->rot[6 + k] * cz;
                e = water_open(wp[0], wp[1], wp[2]) * wet_i;
            }
            if (splash > 0.0f) {
                /* near a wheel (within 0.8 m of its centre, across and along) */
                for (k = 0; k < 4; k++) {
                    float dx = cx - in->wheel[k][0], dz = cz - in->wheel[k][2];
                    if (in->wheel[k][0] == 0.0f && in->wheel[k][2] == 0.0f) continue;
                    if (dx * dx + dz * dz < 0.64f) e = fmaxf(e, splash * (1.0f - sqrtf(dx * dx + dz * dz) / 0.8f));
                }
            }
            *w = rc_step(*w, e, dt);
            if (*w > cap) *w = cap;
        }
    }
    if (++m->updates >= 13 || !m->started) {
        m->updates = 0;
        m->mean = rc_mean(m);
    }
    if (m->mean > cap) m->mean = cap;
}

int rainfx_car_block(int id, const RainCarIn *in, GfxRainCar *out) {
    const RainFxNow *now = rainfx_now();
    float strength = port_value(PORT_RAIN_CAR_WET), dist, w, l;
    int slot = id + 2, i, k, map;
    RainCarMap *m;
    if (!port_on(PORT_RAIN_CAR_WET) || !(strength > 0.0f) || slot < 0 || slot >= RC_SLOTS) return 0;
    if (strength > 1.0f) strength = 1.0f;
    if (now->clock != g_frame_clock) {
        g_frame_clock = now->clock;
        g_frame++;
    }
    m = &g_map[slot];
    w = in->hi[0] - in->lo[0] + 2.0f * RC_WIDEN;
    l = in->hi[2] - in->lo[2] + 2.0f * RC_WIDEN;
    if (!(w > 0.1f) || !(l > 0.1f)) return 0;
    m->box[0] = in->lo[0] - RC_WIDEN;
    m->box[1] = in->lo[2] - RC_WIDEN;
    m->box[2] = 1.0f / w;
    m->box[3] = 1.0f / l;
    dist = in->dist;
    if (!m->started) {
        /* a car first seen: as wet as its place is (the session started in the rain, or on a wet track), its speed
           unknown */
        float e = sat(10.0f * fmaxf(now->I, now->W)) * 0.8f;
        for (i = 0; i < RC_SIDE * RC_SIDE; i++) m->w[i] = fminf(e, 1.0f - now->D);
        memcpy(m->pos, in->pos, sizeof(m->pos));
        m->clock = now->clock;
        m->frame = g_frame;
        m->speed = 0.0f;
        m->mean = rc_mean(m);
        m->started = 1;
    } else if (m->frame != g_frame) {
        m->frame = g_frame;
        if (++m->waited >= rc_pace(dist) || now->clock < m->clock) {
            float dt = (float)(now->clock - m->clock);
            if (dt > 0.0f) {
                float d[3];
                for (k = 0; k < 3; k++) d[k] = in->pos[k] - m->pos[k];
                /* forward: the car's -z */
                m->speed = -(d[0] * in->rot[6] + d[1] * in->rot[7] + d[2] * in->rot[8]) / dt;
                if (dt > 600.0f) dt = 600.0f;
                rc_update(m, id, in, dt);
            } else if (dt < 0.0f) {
                /* a replay gone back: the map kept, its clock taken again */
                m->speed = 0.0f;
            }
            memcpy(m->pos, in->pos, sizeof(m->pos));
            m->clock = now->clock;
            m->waited = 0;
        }
    }
    if (id == 0 && (now->clock >= g_said + 10.0 || now->clock < g_said)) {
        /* the journal: the player's car every 10 s of the sky's clock */
        char line[160];
        g_said = now->clock;
        snprintf(line, sizeof(line), "rain on the cars: the player's car wet %.2f (its mean), speed %.1f m/s, I %.3f W %.3f E %.2f D %.2f", (double)m->mean,
                 (double)m->speed, (double)now->I, (double)now->W, (double)now->E, (double)now->D);
        glview_log(line);
    }
    memset(out, 0, sizeof(*out));
    /* the world into the car's frame: its axes as rows, less its place */
    for (i = 0; i < 3; i++) {
        out->w2c[i * 4] = in->rot[i * 3];
        out->w2c[i * 4 + 1] = in->rot[i * 3 + 1];
        out->w2c[i * 4 + 2] = in->rot[i * 3 + 2];
        out->w2c[i * 4 + 3] = -(in->rot[i * 3] * in->pos[0] + in->rot[i * 3 + 1] * in->pos[1] + in->rot[i * 3 + 2] * in->pos[2]);
    }
    memcpy(out->box, m->box, sizeof(out->box));
    /* the map near, the mean far (7.2); the heat's share whole while it moves, cut by its wetness when it stands */
    map = dist < 40.0f;
    out->k[0] = m->mean * strength;
    out->k[1] = fabsf(m->speed) > 0.5f ? 1.0f : 1.0f - m->mean;
    out->k[2] = map ? 2.0f : 1.0f;
    out->k[3] = now->E;
    out->d[0] = now->I;
    /* the glass's drops left out (the tiled maps' on the glass: vk_prog.c car_rain, class 1) seen from inside the car,
       and wherever its glass holds the windscreen's water (its own drops, vk_glass.c) */
    out->d[2] = in->inside || in->glass_water ? 1.0f : 0.0f;
    if (port_on(PORT_RAIN_CAR_DROPS)) {
        /* the drops (~Rain Car Drops, 7.5): their strength; the car's frame turned with its speed, in steps of a sixth
           of 200 km/h either way, each step's angle sign(x) (sqrt|x| + |x|) / 2 rad, the two about the speed blended
           by sat(3 frac(s) - 1) */
        float ds = port_value(PORT_RAIN_CAR_DROPS), s = m->speed * 3.6f / 200.0f, s0, a0, a1;
        if (s > 1.0f) s = 1.0f;
        if (s < -1.0f) s = -1.0f;
        s *= 6.0f;
        s0 = floorf(s);
        a0 = s0 / 6.0f;
        a1 = ceilf(s) / 6.0f;
        a0 = (a0 < 0.0f ? -1.0f : 1.0f) * (sqrtf(fabsf(a0)) + fabsf(a0)) * 0.5f;
        a1 = (a1 < 0.0f ? -1.0f : 1.0f) * (sqrtf(fabsf(a1)) + fabsf(a1)) * 0.5f;
        out->d[1] = sat(ds);
        out->d[3] = sat(3.0f * (s - s0) - 1.0f);
        out->rot[0] = cosf(a0);
        out->rot[1] = sinf(a0);
        out->rot[2] = cosf(a1);
        out->rot[3] = sinf(a1);
    }
    /* ~Rain Wipers: its wipers for the wiped arcs on its glass seen from outside (10.4: the drops come back on an arc as
       the time since the blade passed it grows, vk_prog.c car_wipe) */
    if (in->glass) {
        RainWiper wp[RAIN_WIPERS];
        RainWiperNow wn[RAIN_WIPERS];
        int nw = rainfx_glass_wipers(in->glass, wp), nn = nw > 0 ? rainfx_wipers_now(id, in->glass, in->own, wn) : 0;
        for (i = 0; i < nw && i < nn; i++) {
            float *b = out->wp[i * 4];
            memcpy(b, wp[i].pivot, 3 * sizeof(float));
            b[3] = wp[i].r0;
            memcpy(b + 4, wp[i].axis, 3 * sizeof(float));
            b[7] = wp[i].r1;
            memcpy(b + 8, wp[i].ref, 3 * sizeof(float));
            b[11] = wp[i].sweep;
            b[12] = wn[i].phase;
            b[13] = wp[i].law ? -wn[i].period : wn[i].period;
            b[14] = wn[i].parked;
            b[15] = wp[i].tol;
            out->wp[32 + i][0] = wp[i].off;
        }
    }
    if (map) {
        for (i = 0; i < RC_SIDE * RC_SIDE; i++) {
            uint32_t b = (uint32_t)(sat(m->w[i] * strength) * 255.0f + 0.5f);
            out->map[i >> 2] |= b << ((i & 3) * 8);
        }
    }
    return 1;
}

float rainfx_car_speed(int id) {
    int slot = id + 2;
    return slot >= 0 && slot < RC_SLOTS && g_map[slot].started ? g_map[slot].speed : 0.0f;
}

float rainfx_car_wet_mean(int id) {
    int slot = id + 2;
    return slot >= 0 && slot < RC_SLOTS && g_map[slot].started ? g_map[slot].mean : 0.0f;
}

float rainfx_car_wet_at(int id, float x, float z) {
    int slot = id + 2, cx, cz;
    const RainCarMap *m;
    if (slot < 0 || slot >= RC_SLOTS || !g_map[slot].started) return 0.0f;
    m = &g_map[slot];
    cx = (int)floorf((x - m->box[0]) * m->box[2] * (float)RC_SIDE);
    cz = (int)floorf((z - m->box[1]) * m->box[3] * (float)RC_SIDE);
    if (cx < 0 || cz < 0 || cx >= RC_SIDE || cz >= RC_SIDE) return 0.0f;
    return m->w[cz * RC_SIDE + cx];
}

void rainfx_cars_reset(void) {
    memset(g_map, 0, sizeof(g_map));
    rainfx_drips_reset();
}
