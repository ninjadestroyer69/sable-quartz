/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The drops on the camera's lens (~Rain Lens Drops) and on the rear view's mirror (~Rain Mirror Drops): the port's own,
   after a clean-room behaviour spec of a known rain effect (docs/PORTING.md "Rain on the cars (the port's own, after a
   clean-room spec)"). Not the game's: rFactor 1.255 puts no water on a camera nor on a mirror. Drawing only: they read
   the weather, the shelter's map, the spray and the cameras, write nothing the simulation reads, draw from their own
   sequence (never the game's), send nothing over the network. */
#include "rainfx.h"

#include "common.h"
#include "gfx.h"
#include "glview.h"
#include "port.h"
#include "prof.h"
#include "shaders.h"
#include "sky.h"
#include "splash.h"
#include "track.h"
#include "water.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define LENS_CAP 650                /* the most drops on the lens */
#define LENS_BUDGET 560             /* past this rank they age 20 times faster (the spec's 12.0 budget) */
#define LENS_STEP (1.0f / 120.0f)   /* the emission's step: the spec's quantities are per 1/120 s */
#define LENS_SPRAY 64               /* the spray's parcels read about the lens */
#define LENS_VF 9                   /* floats a vertex: position, normal, colour, uv */

typedef struct LensDrop {
    float x, y;      /* its place on the view (heights: x -a/2..a/2, y -0.5..0.5 from the view's centre, a its aspect) */
    float age, life; /* its age and its life (s) */
    float rnd;       /* its own value 0..1: its order on the screen (random but stable) */
    float cling;     /* its reserve (heights of way): it stands while some is left */
    float h;         /* its water's height: 0.8 while it lives, then falling 2 a second (the spec's 11.1) */
} LensDrop;

static struct {
    LensDrop d[LENS_CAP];
    int n;
    int tried, ok, mode;
    unsigned buf;
    float v[LENS_CAP * 4 * LENS_VF];
    uint16_t idx[LENS_CAP * 6];
    uint32_t rng;
    float owe;                 /* the emission's time owed (s) */
    float eye[3], vel[3], acc[3];
    int kin;                   /* the camera's velocity measured since the last cut */
    float spray[LENS_SPRAY * 8];
    uint64_t us;
    unsigned frames, born, drawn;
} L = {.rng = 0x51ED2701u};

static float sat(float x) {
    return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
}

/* The lens's own sequence (xorshift32), never the game's. */
static float lens_rnd(void) {
    L.rng ^= L.rng << 13;
    L.rng ^= L.rng >> 17;
    L.rng ^= L.rng << 5;
    return (float)(L.rng >> 8) * (1.0f / 16777216.0f);
}

static float dot3(const float *a, const float *b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* A new drop at the screen's point (sx, sy: -1..1 across the view). */
static void lens_born(const RainLensIn *in, float sx, float sy) {
    LensDrop *q;
    float a = in->w / (in->h > 1.0f ? in->h : 1.0f);
    if (L.n >= LENS_CAP) return;
    q = &L.d[L.n++];
    q->x = 0.5f * a * sx;
    q->y = 0.5f * sy;
    q->age = 0.0f;
    q->rnd = lens_rnd();
    /* its life 1 to 2 s, shorter in the head wind (the spec's "about 1 to 2 s by the wind"); its reserve up to 0.1 of
       the view's height of way, more for the few large ones (the port's reading: the spec gives the reserve, not its
       size) */
    q->life = 1.0f + lens_rnd();
    q->cling = 0.02f + 0.08f * lens_rnd() * lens_rnd();
    q->h = 0.8f;
    L.born++;
}

/* The followed car's cover: a point (world) over its box's floor and under its top (car space). */
static int lens_under_car(const RainLensIn *in, const float p[3]) {
    float d[3], c[3];
    int k;
    if (!in->have_car) return 0;
    for (k = 0; k < 3; k++) d[k] = p[k] - in->car_pos[k];
    for (k = 0; k < 3; k++) c[k] = in->car_rot[k * 3] * d[0] + in->car_rot[k * 3 + 1] * d[1] + in->car_rot[k * 3 + 2] * d[2];
    return c[0] > in->car_lo[0] && c[0] < in->car_hi[0] && c[2] > in->car_lo[2] && c[2] < in->car_hi[2] && c[1] < in->car_hi[1];
}

/* The frame's drops moved on and the new ones born (the spec's 11.1 and 12.4), on the sky's clock. */
static void lens_step(const RainLensIn *in) {
    const RainFxNow *w = rainfx_now();
    float dt = w->dt, a = in->w / (in->h > 1.0f ? in->h : 1.0f), tv, th, wind[2], air[3], vr[3], A[3], spd, fl, cth, slip;
    float g_r, g_u, air_r, air_u, head, acc_r, acc_u;
    int i, k, n;
    /* the camera's velocity and acceleration from its places (world), smoothed (0.05 s and 0.15 s); a jump (a cut, a
       replay's seek) measured anew */
    if (dt > 0.0f) {
        if (L.kin) {
            float kv = 1.0f - expf(-dt / 0.05f), ka = 1.0f - expf(-dt / 0.15f), vn[3], s2 = 0.0f;
            for (k = 0; k < 3; k++) {
                vn[k] = (in->eye[k] - L.eye[k]) / dt;
                s2 += vn[k] * vn[k];
            }
            if (s2 > 150.0f * 150.0f) {
                L.kin = 0;
            } else {
                for (k = 0; k < 3; k++) {
                    float was = L.vel[k];
                    L.vel[k] += (vn[k] - L.vel[k]) * kv;
                    L.acc[k] += ((L.vel[k] - was) / dt - L.acc[k]) * ka;
                }
            }
        }
        if (!L.kin) {
            memset(L.vel, 0, sizeof(L.vel));
            memset(L.acc, 0, sizeof(L.acc));
            L.kin = 1;
        }
        memcpy(L.eye, in->eye, sizeof(L.eye));
    }
    if (dt <= 0.0f) return;
    /* the air against the camera (the ground's wind, sky.h sky_ground_wind, less the camera's velocity), the rain's way
       against it (the air's and the fall: the spec's direction of arrival normalize(wind - v / 30) has no fall and no
       way at all for a camera standing in still air; the port takes the rain's real way) */
    sky_ground_wind(wind);
    air[0] = wind[0] - L.vel[0];
    air[1] = -L.vel[1];
    air[2] = wind[1] - L.vel[2];
    for (k = 0; k < 3; k++) vr[k] = air[k];
    vr[1] -= w->fall;
    spd = sqrtf(dot3(vr, vr));
    for (k = 0; k < 3; k++) A[k] = spd > 1e-4f ? vr[k] / spd : (k == 1 ? -1.0f : 0.0f);
    /* the flux of impacts (the spec's 11.1): (I / fall) sqrt(v^2 + fall^2), v the camera's speed */
    fl = w->fall > 0.0f ? w->I / w->fall * sqrtf(dot3(L.vel, L.vel) + w->fall * w->fall) : 0.0f;
    cth = dot3(in->fwd, A);
    slip = dot3(L.vel, in->right);
    /* the slide (the spec's 11.1): gravity x 0.05 + the air x 0.04 - 2 x the camera's acceleration (in g), in the
       camera's axes; the head wind pushes the drops away from the centre and up (0.04 of it, half each: the port's
       share of the spec's two words) */
    g_r = -9.81f * in->right[1];
    g_u = -9.81f * in->up[1];
    air_r = dot3(air, in->right);
    air_u = dot3(air, in->up);
    head = -dot3(air, in->fwd);
    if (head < 0.0f) head = 0.0f;
    acc_r = dot3(L.acc, in->right) / 9.81f;
    acc_u = dot3(L.acc, in->up) / 9.81f;
    for (i = 0; i < L.n; i++) {
        LensDrop *q = &L.d[i];
        float vx = 0.05f * g_r + 0.04f * air_r - 2.0f * acc_r, vy = 0.05f * g_u + 0.04f * air_u - 2.0f * acc_u, r, m;
        r = sqrtf(q->x * q->x + q->y * q->y);
        m = r > 1e-4f ? fminf(r / 0.3f, 1.0f) / r : 0.0f;
        vx += 0.02f * head * q->x * m;
        vy += 0.02f * head * (q->y * m + 1.0f);
        /* the life: 1 a second, 20 past the budget's rank, faster in the head wind; then the water falls 2 a second */
        q->age += dt;
        if (q->age < q->life) {
            q->life -= dt * ((i >= LENS_BUDGET ? 19.0f : 0.0f) + head / 50.0f);
        } else {
            q->h -= 2.0f * dt;
        }
        if (q->cling > 0.0f) {
            q->cling -= sqrtf(vx * vx + vy * vy) * dt;
            continue;
        }
        q->x += vx * dt;
        q->y += vy * dt;
    }
    for (i = 0; i < L.n;) {
        LensDrop *q = &L.d[i];
        if (q->h <= 0.0f || fabsf(q->x) > 0.5f * a + 0.15f || fabsf(q->y) > 0.65f) L.d[i] = L.d[--L.n];
        else i++;
    }
    /* the births, a candidate each 1/120 s (the spec's 12.0 quantities written per step of time, its 17.3) */
    tv = tanf(0.5f * in->fov_y * 0.017453293f);
    th = tv * a;
    L.owe += dt;
    if (L.owe > 0.25f) L.owe = 0.25f;
    n = 0;
    while (L.owe >= LENS_STEP) {
        float sx = 2.0f * lens_rnd() - 1.0f, sy = 2.0f * lens_rnd() - 1.0f, d[3], p[3], e = 0.0f, len, c, x;
        int m;
        L.owe -= LENS_STEP;
        n++;
        if (fl <= 0.0f) continue;
        for (k = 0; k < 3; k++) d[k] = in->fwd[k] + sx * th * in->right[k] + sy * tv * in->up[k];
        len = sqrtf(dot3(d, d));
        for (k = 0; k < 3; k++) p[k] = in->eye[k] + d[k] / len;
        /* the exposure: 4 samples of the shelter's map, the point and 0.5, 1.5 and 3 m back along the rain's way */
        if (port_on(PORT_RAIN_SHELTER)) {
            static const float back[4] = {0.0f, 0.5f, 1.5f, 3.0f};
            for (m = 0; m < 4; m++) e += water_open(p[0] - A[0] * back[m], p[1] - A[1] * back[m], p[2] - A[2] * back[m]);
            e *= 0.25f;
        } else {
            e = 1.0f;
        }
        if (in->outside && lens_under_car(in, p)) e = 0.0f;
        x = sx + 0.1f * slip;
        c = e * sat(0.2f - 2.0f * cth) * fl * (0.1f + 0.9f * x * x) * (0.33f + 0.67f * sx * sx);
#if defined(__ANDROID__)
        {
            float spd = sqrtf(dot3(L.vel, L.vel));
            c *= (1.6f + spd * 0.045f);
        }
#endif
        while (c >= 1.0f) {
            lens_born(in, sx + 0.02f * (lens_rnd() - 0.5f), sy + 0.02f * (lens_rnd() - 0.5f));
            c -= 1.0f;
        }
        if (lens_rnd() < c) lens_born(in, sx, sy);
    }
    /* the spray (~Spray Drops' parcels) coming at the lens: always taken (the spec's 12.4), each parcel within 1.5 m
       ahead its amount x sat(its closing speed / 10) drops a step, about its place on the screen (the port's reading
       of the spec's camera of the splashes) */
    if (n > 0) {
        float rot[9], lo[3] = {-1.5f, -0.5f, 0.0f}, hi[3] = {1.5f, 0.5f, 1.5f};
        int ns, j;
        for (k = 0; k < 3; k++) {
            rot[k] = in->right[k];
            rot[3 + k] = in->up[k];
            rot[6 + k] = in->fwd[k];
        }
        ns = splash_spray_near(in->eye, rot, L.vel, lo, hi, L.spray, LENS_SPRAY);
        for (j = 0; j < ns; j++) {
            const float *s = L.spray + j * 8;
            float cx = s[0], cz = s[1], cy = s[2], r = s[3], close = -s[6], c;
            if (cz < 0.05f || fabsf(cy) > 1.0f || close <= 0.0f) continue;
            c = s[7] * sat(close / 10.0f) * (float)n;
            while (c > 0.0f && L.n < LENS_CAP) {
                if (c < 1.0f && lens_rnd() >= c) break;
                {
                    float px = cx + r * (2.0f * lens_rnd() - 1.0f), py = cy + r * (2.0f * lens_rnd() - 1.0f);
                    float sx = px / (cz * th), sy = py / (cz * tv);
                    if (fabsf(sx) <= 1.0f && fabsf(sy) <= 1.0f) lens_born(in, sx, sy);
                }
                c -= 1.0f;
            }
        }
    }
}

static int by_rnd(const void *a, const void *b) {
    float x = ((const LensDrop *)a)->rnd, y = ((const LensDrop *)b)->rnd;
    return x < y ? -1 : x > y;
}

int rainfx_lens_draw(const RainLensIn *in) {
    GfxSkyParams sp;
    GfxLayout l;
    unsigned copy;
    uint64_t t0;
    float a, R;
    int i, sw, sh, zone;
#if defined(__ANDROID__)
    /* GLES2: lens refraction now uses gles_screen_copy(); keep a safety guard if copy is unavailable. */
    if (gfx_screen_copy() == 0) {
        (void)sp; (void)l; (void)copy; (void)t0; (void)a; (void)R; (void)i; (void)sw; (void)sh; (void)zone;
        return 0;
    }
#endif
    if (!port_on(PORT_RAIN_LENS_DROPS) || L.ok < 0) return 0;
    if (in->mode != L.mode) {
        /* another kind of camera: its lens starts dry */
        L.n = 0;
        L.mode = in->mode;
        L.kin = 0;
    }
    if (in->mode <= 0) return 0;
    if (!L.tried) {
        L.tried = 1;
        L.ok = shader_sky_kind_ready(9) && (L.buf = gfx_buf_new()) != 0 ? 1 : -1;
        glview_log(L.ok > 0 ? "rainfx: drops on the lens ready (~Rain Lens Drops)" : "rainfx: no drops on the lens on this machine");
        if (L.ok < 0) return 0;
        for (i = 0; i < LENS_CAP; i++) {
            static const uint16_t q[6] = {0, 1, 2, 0, 2, 3};
            int k;
            for (k = 0; k < 6; k++) L.idx[i * 6 + k] = (uint16_t)(i * 4 + q[k]);
        }
    }
    t0 = prof_now();
    lens_step(in);
    L.frames++;
    if (L.n <= 0) {
        L.us += prof_now() - t0;
        return 1;
    }
#if defined(__ANDROID__)
    copy = gfx_screen_copy();
#else
    copy = track_scene_copy_now();
    if (!copy) copy = gfx_screen_copy();
#endif
    if (!copy) {
        L.us += prof_now() - t0;
        return 1;
    }
    /* drawn in their own order (the spec's sort key: random but stable) */
    qsort(L.d, (size_t)L.n, sizeof(L.d[0]), by_rnd);
    a = in->w / (in->h > 1.0f ? in->h : 1.0f);
    for (i = 0; i < L.n; i++) {
        static const float k_c[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
        const LensDrop *q = &L.d[i];
        float *v = L.v + (size_t)i * 4 * LENS_VF;
        int k;
        /* near: a soft bump of radius 0.07 of the view's height, twice as large at its birth; far: 0.03 */
        R = in->mode == 1 ? 0.032f * (1.0f + expf(-q->age / 0.1f)) : 0.014f;
#ifdef __ANDROID__
        R *= 0.6f; /* smaller drops on a tablet screen */
#endif
        for (k = 0; k < 4; k++) {
            uint32_t white = 0xFFFFFFFFu;
            float *o = v + k * LENS_VF;
            o[0] = 2.0f * (q->x + k_c[k][0] * R) / a;
            o[1] = 2.0f * (q->y + k_c[k][1] * R);
            o[2] = q->h < 0.8f ? q->h : 0.8f;
            o[3] = q->x;
            o[4] = q->y;
            o[5] = R;
            memcpy(&o[6], &white, 4);
            o[7] = k_c[k][0];
            o[8] = k_c[k][1];
        }
    }
    gfx_screen_size(&sw, &sh);
    memset(&sp, 0, sizeof(sp));
    /* row 0: the view in the copy (row 0 of the copy the screen's top; the view's y from the screen's bottom); row 1: the
       view's aspect, a pixel in heights, the mode, the slope's step (a texel of the spec's quarter-resolution map: 4
       pixels) */
    sp.v[0][0] = in->x / (float)sw;
    sp.v[0][1] = ((float)sh - (in->y + in->h)) / (float)sh;
    sp.v[0][2] = in->w / (float)sw;
    sp.v[0][3] = in->h / (float)sh;
    sp.v[1][0] = a;
    sp.v[1][1] = 1.0f / (in->h > 1.0f ? in->h : 1.0f);
    sp.v[1][2] = (float)in->mode;
    sp.v[1][3] = 4.0f / (in->h > 1.0f ? in->h : 1.0f);
    if (gfx_buf_data(L.buf, GFX_VERTICES, (size_t)L.n * 4 * LENS_VF * sizeof(float), L.v, 1, "lens drops")) {
        zone = gfx_gpu_zone(GFX_ZONE_RAIN);
        gfx_viewport((int)in->x, (int)in->y, (int)in->w, (int)in->h);
        gfx_scissor(0, 0, 0, 0, 0);
        gfx_depth_test(0);
        gfx_depth_write(0);
        gfx_cull(0);
        gfx_blend(1);
        gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
        if (shader_sky_kind_bind(9, &sp, copy)) {
            memset(&l, 0, sizeof(l));
            l.stride = LENS_VF * 4;
            l.off[1] = 12;
            l.off[2] = 24;
            l.off[3] = 28;
            l.present = 15u;
            gfx_bind_vertices(L.buf);
            shader_sky_arrays(&l);
            gfx_draw_indexed_client(L.idx, L.n * 6);
            gfx_bind_vertices(0);
            L.drawn += (unsigned)L.n;
        }
        shader_unbind();
        gfx_gpu_zone(zone);
        /* back to the 2D state the view's end left (glview_end_scene: no depth test), as the drops on the screen */
        glview_end_scene();
    }
    L.us += prof_now() - t0;
    return 1;
}

/* ---- the drops on the rear view's mirror (~Rain Mirror Drops, the spec's 11.2) ---- */

static struct {
    int tried, ok;
    unsigned buf;
    float v[4 * LENS_VF];
    double clock;      /* the sky's clock of the last frame drawn */
    float phase;       /* the fall run by (m), wrapped */
    float eye[3], vel[3];
    int kin;
    uint64_t us;
    unsigned frames;
} M;

void rainfx_mirror_draw(const RainMirrorIn *in) {
    static const uint16_t q6[6] = {0, 1, 2, 0, 2, 3};
    static const float k_c[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
    const RainFxNow *w = rainfx_now();
    GfxSkyParams sp;
    GfxLayout l;
    unsigned copy;
    uint64_t t0;
    float wind[2], vr[3], dx, dy, len, amb[3], sun[3], dir[3], dt;
    int k;
#if defined(__ANDROID__)
    /* GLES2: mirror/lens refraction needs a reliable scene-copy texture; skip to avoid broken artifacts. */
    (void)q6; (void)k_c; (void)w; (void)sp; (void)l; (void)copy; (void)t0;
    (void)wind; (void)vr; (void)dx; (void)dy; (void)len; (void)amb; (void)sun; (void)dir; (void)dt; (void)k;
    return;
#endif
    if (!port_on(PORT_RAIN_MIRROR_DROPS) || M.ok < 0 || !in || in->w < 1 || in->h < 1) return;
    if (!(w->I > 0.001f)) {
        M.kin = 0;
        return;
    }
    if (!M.tried) {
        M.tried = 1;
        M.ok = shader_sky_kind_ready(10) && (M.buf = gfx_buf_new()) != 0 ? 1 : -1;
        glview_log(M.ok > 0 ? "rainfx: drops on the mirror ready (~Rain Mirror Drops)" : "rainfx: no drops on the mirror on this machine");
        if (M.ok < 0) return;
    }
    t0 = prof_now();
    /* the mirror's camera's velocity from its places, smoothed (0.05 s); a jump measured anew. Once a frame on the sky's
       clock: the fall run by, 10 + 15 I metres a second (the drops' fall of the effect) */
    dt = (float)(w->clock - M.clock);
    if (dt < 0.0f || dt > 0.25f) {
        M.kin = 0;
        dt = 0.0f;
    }
    if (dt > 0.0f) {
        M.clock = w->clock;
        if (M.kin) {
            float kv = 1.0f - expf(-dt / 0.05f), vn[3], s2 = 0.0f;
            for (k = 0; k < 3; k++) {
                vn[k] = (in->eye[k] - M.eye[k]) / dt;
                s2 += vn[k] * vn[k];
            }
            if (s2 > 150.0f * 150.0f) M.kin = 0;
            else
                for (k = 0; k < 3; k++) M.vel[k] += (vn[k] - M.vel[k]) * kv;
        }
        M.phase = fmodf(M.phase + w->fall * dt, 1000.0f);
    } else if (w->clock != M.clock) {
        M.clock = w->clock;
    }
    if (!M.kin) {
        memset(M.vel, 0, sizeof(M.vel));
        M.kin = 1;
    }
    memcpy(M.eye, in->eye, sizeof(M.eye));
    /* the rain's way against the mirror's camera (its fall, the ground's wind, the camera's velocity taken off), as its
       picture shows it: across (turned over with the picture) and up; straight down when it shows none */
    sky_ground_wind(wind);
    vr[0] = wind[0] - M.vel[0];
    vr[1] = -w->fall - M.vel[1];
    vr[2] = wind[1] - M.vel[2];
    dx = dot3(vr, in->right) * (in->flip ? -1.0f : 1.0f);
    dy = dot3(vr, in->up);
    len = sqrtf(dx * dx + dy * dy);
    if (len > 1e-3f) {
        dx /= len;
        dy /= len;
    } else {
        dx = 0.0f;
        dy = -1.0f;
    }
    track_light(amb, sun, dir);
    for (k = 0; k < 4; k++) {
        uint32_t white = 0xFFFFFFFFu;
        float *o = M.v + k * LENS_VF;
        memset(o, 0, LENS_VF * sizeof(float));
        o[0] = k_c[k][0];
        o[1] = k_c[k][1];
        memcpy(&o[6], &white, 4);
        o[7] = 0.5f + 0.5f * k_c[k][0];
        o[8] = 0.5f + 0.5f * k_c[k][1];
    }
    copy = gfx_target_copy();
    if (!copy) {
        M.us += prof_now() - t0;
        return;
    }
    memset(&sp, 0, sizeof(sp));
    /* row 0: the fall's way on the picture, the fall run by (m), I; row 1: the picture's aspect as the eye sees it (its
       width in heights), a pixel's share of its height, the threshold I^0.4 x 0.3 + 0.7; row 2: the scene's ambient, the
       alpha's scale 0.5 + 0.5 I */
    sp.v[0][0] = dx;
    sp.v[0][1] = dy;
    sp.v[0][2] = M.phase;
    sp.v[0][3] = w->I;
    sp.v[1][0] = tanf(0.5f * in->hfov * 0.017453293f) / fmaxf(tanf(0.5f * in->vfov * 0.017453293f), 1e-3f);
    sp.v[1][1] = 1.0f / (float)in->h;
    sp.v[1][2] = powf(w->I > 1.0f ? 1.0f : w->I, 0.4f) * 0.3f + 0.7f;
    sp.v[2][0] = amb[0];
    sp.v[2][1] = amb[1];
    sp.v[2][2] = amb[2];
    sp.v[2][3] = 0.5f + 0.5f * (w->I > 1.0f ? 1.0f : w->I);
    if (gfx_buf_data(M.buf, GFX_VERTICES, sizeof(M.v), M.v, 1, "mirror drops")) {
        gfx_viewport(0, 0, in->w, in->h);
        gfx_scissor(0, 0, 0, 0, 0);
        gfx_depth_test(0);
        gfx_depth_write(0);
        gfx_cull(0);
        gfx_blend(1);
        gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
        if (shader_sky_kind_bind(10, &sp, copy)) {
            memset(&l, 0, sizeof(l));
            l.stride = LENS_VF * 4;
            l.off[1] = 12;
            l.off[2] = 24;
            l.off[3] = 28;
            l.present = 15u;
            gfx_bind_vertices(M.buf);
            shader_sky_arrays(&l);
            gfx_draw_indexed_client(q6, 6);
            gfx_bind_vertices(0);
        }
        shader_unbind();
        glview_end_scene();
    }
    M.frames++;
    M.us += prof_now() - t0;
}

void rainfx_lens_prof_line(char *out, size_t cap) {
    snprintf(out, cap,
             "prof rainfx lens: %s, %u frames, %.3f ms a frame on the processor, %.1f drops drawn a frame, %u born; the mirror's drops %s, %u frames, "
             "%.3f ms a frame",
             L.ok > 0 ? "on" : L.ok < 0 ? "off" : "not yet", L.frames, L.frames ? (double)L.us / 1000.0 / (double)L.frames : 0.0,
             L.frames ? (double)L.drawn / (double)L.frames : 0.0, L.born, M.ok > 0 ? "on" : M.ok < 0 ? "off" : "not yet", M.frames,
             M.frames ? (double)M.us / 1000.0 / (double)M.frames : 0.0);
    L.us = M.us = 0;
    L.frames = L.drawn = L.born = M.frames = 0;
}

/* The program's text of the sky's kind 9 (sky.c sky_program_text), CG syntax: a drop's quad (vE: its corner -1..1;
   vK: its centre on the view in heights, its radius, its water's height), the scene's copy on T0, the rows 0 and 1 of
   rainfx_lens_draw. Near (the spec's 11.1): the water's height h = p (1 - r^2)^2 (p its height, 0.8 while it lives:
   the spec's lens map, written every frame while a drop lives, stands at its cap of 0.8), the copy read moved by
   -3 h x the slope x 3.5 (the slope the height's change over a texel of the spec's quarter-resolution map, the move in
   those texels: the port's reading of the spec's units), blurred as the copy's level 6 h would be (16 samples over a
   disc of 2^(6 h) pixels, turned at each pixel), its alpha sat(6 h). Far (12.4): the copy read turned over about the
   drop's centre, blurred as the spec's tenth-resolution scene (5 pixels), its edge soft. */
static const char k_lens[] =
    " float4 kV = SKY_ROW(0);\n"
    " float4 kL = SKY_ROW(1);\n"
    " float2 s = vE.xy;\n"
    " float rr = dot(s, s);\n"
    " float R = vK.z;\n"
    " float pk = vK.w;\n"
    " float2 q;\n"
    " float rad;\n"
    " float al;\n"
    " if (kL.z < 1.5) {\n"
    "  float b = saturate(1.0 - rr);\n"
    "  float h = pk * b * b;\n"
    "  float2 gh = -4.0 * pk * b * s / R;\n"
    "  q = vK.xy + s * R - 3.0 * h * (gh * kL.w) * 3.5 * kL.w;\n"
    "  rad = exp2(6.0 * h) * kL.y;\n"
    "  al = saturate(6.0 * h);\n"
    " } else {\n"
    "  q = vK.xy - s * R;\n"
    "  rad = 5.0 * kL.y;\n"
    "  al = (1.0 - smoothstep(0.6, 1.0, rr)) * saturate(pk / 0.8);\n"
    " }\n"
    " float turn = 6.2831853 * sk_hash(floor((vK.xy + s * R) / kL.y));\n"
    " float3 acc = float3(0.0, 0.0, 0.0);\n"
    " for (int i = 0; i < 16; i++) {\n"
    "  float an = float(i) * 2.39996 + turn;\n"
    "  float2 t = q + float2(cos(an), sin(an)) * (sqrt((float(i) + 0.5) / 16.0) * rad);\n"
    "  float2 uv = saturate(float2(t.x / kL.x + 0.5, t.y + 0.5));\n"
    "  acc += SKY_TEX(float2(kV.x + uv.x * kV.z, kV.y + (1.0 - uv.y) * kV.w)).rgb;\n"
    " }\n"
    " acc *= 1.0 / 16.0;\n"
    "#ifdef RFV_HDR\n"
    " float4 o = float4(max(acc, float3(0.0, 0.0, 0.0)), al);\n"
    "#else\n"
    " float4 o = float4(saturate(acc), al);\n"
    "#endif\n";

/* The program's text of the sky's kind 10 (the spec's 11.2), CG syntax: a quad over the rear view's map (vE: its corner
   -1..1), its copy on T0, the rows 0 to 2 of rainfx_mirror_draw. The layers in the mirror's heights (its width the
   aspect), each one run back along the fall's way by the fall run by times its speed (its cells a metre); a cell's
   state the eighth of its run (8 states as it goes by 8 cells), its drop there with the chance of the threshold, at
   0.5 + 0.3 (sin 3 x 2 pi h, cos 7 x 2 pi h) in the cell (h the cell's value in that state), its radius 0.12 to 0.32 of
   the cell, its edge from 0.6 of it (the spec's smoothstep shaping); a layer whose cells are under 2 pixels fades out
   (the port's: finer, its drops would be the pixels' noise). */
static const char k_mirror[] =
    " float4 kD = SKY_ROW(0);\n"
    " float4 kS = SKY_ROW(1);\n"
    " float4 kA = SKY_ROW(2);\n"
    " float2 uv = vE.xy * 0.5 + 0.5;\n"
    " float2 P = float2(uv.x * kS.x, uv.y);\n"
    " float drops = 0.0;\n"
    " for (int i = 0; i < 4; i++) {\n"
    "  float sp = i == 0 ? 0.127 : (i == 1 ? 0.371 : (i == 2 ? 1.139 : 3.371));\n"
    "  float k = sp * 20.0;\n"
    "  float fi = float(i);\n"
    "  float run = kD.z * sp;\n"
    "  float2 q = P * k - kD.xy * run;\n"
    "  float2 c = floor(q);\n"
    "  float2 f = q - c;\n"
    "  float h0 = sk_hash(c + float2(17.0 * fi + 0.5, 3.25));\n"
    "  float st = floor(frac(h0 + run * 0.125) * 8.0);\n"
    "  float h = sk_hash(c + float2(st * 7.13 + 1.31, fi * 5.71 + 0.37));\n"
    "  float2 oc = float2(0.5, 0.5) + 0.3 * float2(sin(18.849556 * h), cos(43.982297 * h));\n"
    "  float r = 0.12 + 0.2 * sk_hash(c + float2(st * 3.31 + 0.71, 9.13 + fi));\n"
    "  float d = length(f - oc) / r;\n"
    "  float b = (1.0 - smoothstep(0.6, 1.0, d)) * step(h, kS.z);\n"
    "  b *= saturate(1.0 / (k * kS.y) * 0.5 - 0.5);\n"
    "  drops += 0.35 * b;\n"
    " }\n"
    " if (drops < 0.002) discard;\n"
    " float3 acc = float3(0.0, 0.0, 0.0);\n"
    " float ws = 0.0;\n"
    " for (int j = 0; j < 32; j++) {\n"
    "  float an = float(j) * 2.39996;\n"
    "  float rr = sqrt((float(j) + 0.5) / 32.0);\n"
    "  float2 t = saturate(uv + float2(cos(an) * 0.02, sin(an) * 0.2) * rr);\n"
    "  float3 c3 = SKY_TEX(float2(t.x, 1.0 - t.y)).rgb;\n"
    "  float wt = 1.0 + dot(max(c3, float3(0.0, 0.0, 0.0)), float3(0.2126, 0.7152, 0.0722));\n"
    "  acc += c3 * wt;\n"
    "  ws += wt;\n"
    " }\n"
    " float3 col = acc / ws;\n"
    "#ifdef RFV_HDR\n"
    " col = max(col, float3(0.0, 0.0, 0.0));\n"
    " col = col / (1.0 + col);\n"
    "#else\n"
    " col = saturate(col);\n"
    "#endif\n"
    " col = lerp(col, kA.rgb, 0.3);\n"
    " float4 o = float4(col, saturate(drops) * kA.w);\n";

size_t rainfx_lens_program_text(int kind, char *out, size_t cap) {
    const char *t = kind == 9 ? k_lens : kind == 10 ? k_mirror : 0;
    size_t n;
    if (!out || !cap) return 0;
    if (!t) {
        out[0] = 0;
        return 0;
    }
    n = strlen(t);
    if (n >= cap) n = cap - 1;
    memcpy(out, t, n);
    out[n] = 0;
    return n;
}
