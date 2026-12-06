/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ffbmodel.h"
#include "steerfile.h"

#include "ffb.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The simulation's functions (simmath.h) for the transcendental steps, so that a log of the force has the same bits on
   every machine and in the harness. Last: the C library's names are poisoned after it. */
#include "simmath.h"

#define PI_F 3.14159265f

/* ---- the game's steering force (spec_pc_entrees 5.4, 5.5, 5.8; ffb.h): the keys, the force, its neutral zone ----
   Pure functions, here so that the physics harness runs them as the game does (the curves of the comparison). */

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

static int clampi(float v, int lo, int hi) {
    int i = (int)v;
    return i < lo ? lo : i > hi ? hi : i;
}

void ffb_params_read(FfbParams *p, float (*get)(const char *key, float def)) {
    const float big = 1.0e8f;
    int j, k;
    memset(p, 0, sizeof(*p));
    p->device_type = clampi(get("FFB Device Type", 0), 0, 3);
    p->level = clampi(get("FFB Effects Level", 0), 0, 5);
    p->gain = clampf(get("FFB Gain", 1.0f), 0, 1);
    p->ignore = clampi(get("FFB Ignore Controllers", 0), 0, 7);
    p->throttle_on_steer = clampi(get("FFB Throttle FX on steer axis", 0), 0, 1);
    p->brake_on_steer = clampi(get("FFB Brake FX on steer axis", 0), 0, 1);
    p->steer_vibe_freq = clampf(get("FFB steer vibe freq mult", 0.0f), 0, big);
    p->steer_vibe_zero = clampf(get("FFB steer vibe zero magnitude", 0.12f), -big, big);
    p->steer_vibe_slope = clampf(get("FFB steer vibe slope", 0.0f), -big, big);
    p->steer_vibe_wave = clampi(get("FFB steer vibe wave type", 0), 0, 4);
    p->prediction = clampf(get("FFB steer force prediction", 0.001f), 0, 0.1f);
    p->max_change = clampf(get("FFB steer force max change", 100.0f), 0, 100);
    p->neutral_range = clampf(get("FFB steer force neutral range", 0.045f), 0, 1);
    p->neutral_function = clampf(get("FFB steer force neutral function", 0.0f), 0, 1);
    p->exponent = clampf(get("FFB steer force exponent", 1.0f), 0, big);
    p->input_max = clampf(get("FFB steer force input max", 11500.0f), -big, big);
    p->output_max = clampf(get("FFB steer force output max", 1.0f), -big, big);
    p->grip_function = clampf(get("FFB steer force grip function", 0.55f), 0, 1);
    p->grip_weight = clampf(get("FFB steer force grip weight", 0.8f), 0, 1);
    p->grip_factor = clampf(get("FFB steer force grip factor", 0.4f), 0, 1);
    p->front_grip_fract = clampf(get("FFB steer front grip fract", 0.0f), 0, 1);
    p->steer_thresh = clampf(get("FFB steer update threshold", 0.0f), 0, 1);
    p->friction_coef = clampf(get("FFB steer friction coefficient", 0.1f), -1, 1);
    p->friction_sat = clampf(get("FFB steer friction saturation", 1.0f), 0, 1);
    p->damper_coef = clampf(get("FFB steer damper coefficient", 0.1f), -1, 1);
    p->damper_sat = clampf(get("FFB steer damper saturation", 1.0f), 0, 1);
    p->throttle_freq = clampf(get("FFB throttle vibe freq mult", 0.1f), 0, big);
    p->throttle_zero = clampf(get("FFB throttle vibe zero magnitude", 0.175f), -big, big);
    p->throttle_slope = clampf(get("FFB throttle vibe slope", 0.0f), -big, big);
    p->throttle_wave = clampi(get("FFB throttle vibe wave type", 0), 0, 4);
    p->throttle_thresh = clampf(get("FFB throttle vibe update thresh", 0.08f), 0, 1);
    p->brake_freq = clampf(get("FFB brake vibe freq mult", 0.0f), 0, big);
    p->brake_zero = clampf(get("FFB brake vibe zero magnitude", 0.175f), 0, 1);
    p->brake_slope = clampf(get("FFB brake vibe slope", 0.0f), -big, big);
    p->brake_wave = clampi(get("FFB brake vibe wave type", 0), 0, 4);
    p->brake_thresh = clampf(get("FFB brake vibe update thresh", 0.05f), 0, 1);
    p->rumble_mag = clampf(get("FFB rumble strip magnitude", 0.35f), 0, 1);
    p->rumble_freq = clampf(get("FFB rumble strip freq mult", 0.65f), 0, big);
    p->rumble_wave = clampi(get("FFB rumble strip wave type", 0), 0, 5);
    p->rumble_pull = clampf(get("FFB rumble strip pull factor", 1.5f), -big, big);
    p->rumble_thresh = clampf(get("FFB rumble strip update thresh", 0.05f), 0, 1);
    p->jolt = clampf(get("FFB jolt magnitude", 1.5f), -big, big);
    for (j = 0; j < 3; j++) {
        for (k = 0; k < 8; k++) {
            static const char *const what[4] = {"Saturation Pos", "Coefficient Pos", "Saturation Neg", "Coefficient Neg"};
            int w;
            for (w = 0; w < 4; w++) {
                char key[64];
                snprintf(key, sizeof(key), "FFB Joy[%02d] Axis[%02d] Spring %s", j, k, what[w]);
                p->spring[j][k][w] = clampf(get(key, w & 1 ? 0.5f : 1.0f), 0, 1);
            }
        }
    }
    p->mimic = clampi(get("Mimic Steering", 0), 0, 1);
    p->reset_time = clampf(get("Reset FFB Time", 0.0f), 0, 100);
}

/* A key of a controller file's text: the number of its first line "<key>=" (quoted or not), def without one. */
float ffb_file_value(const char *text, const char *key, float def) {
    size_t n = strlen(key);
    const char *p = text;
    while (p && *p) {
        if (strncmp(p, key, n) == 0 && p[n] == '=') {
            const char *v = p + n + 1;
            if (*v == '"') v++;
            return (float)atof(v);
        }
        p = strchr(p, '\n');
        if (p) p++;
    }
    return def;
}

/* ---- the steering force (5.4 points 1 to 8, 5.5) ---- */

float ffb_neutral_factor(float n, float range, float function) {
    float al, be;
    if (!(range > 0)) return 1.0f;
    al = n < range ? 0.5f * (1.0f - sim_cosf(PI_F * n / range)) : 1.0f;
    be = n < 2.0f * range ? sim_sinf(PI_F * n / (4.0f * range)) : 1.0f;
    return al + function * (be - al);
}

float ffb_steer_force(const FfbParams *p, const FfbSteerIn *in, FfbSteerState *st, FfbSteerOut *out) {
    FfbSteerOut o;
    float w0, w, ax, dt, lim;
    memset(&o, 0, sizeof(o));
    /* 1. The front tyres' grip: the mean of g over the front wheels touching, to the grip function's power. */
    o.gbar = 0.5f * ((in->contact[0] ? in->g[0] : 0) + (in->contact[1] ? in->g[1] : 0));
    if (p->grip_function != 1.0f) o.gbar = sim_powf(o.gbar, p->grip_function);
    /* 2. Its weight: W0 = (0.2 + front wheels on the road x grip factor) x grip weight, W, then m. */
    w0 = (0.2f + (float)in->road_front * p->grip_factor) * p->grip_weight;
    w = w0 * (1.0f + p->front_grip_fract * (0.2f - o.gbar));
    o.m = 1.0f - w * (1.0f - o.gbar);
    /* 3. to 5. x = m Mult F / input max, y = -sign(x) |x|^E (the square root and the square exactly), f = output max m y. */
    o.x = o.m * in->mult * in->lat_mean / p->input_max;
    ax = fabsf(o.x);
    o.y = p->exponent == 0.5f ? sqrtf(ax) : p->exponent == 2.0f ? ax * ax : sim_powf(ax, p->exponent);
    if (o.x > 0) o.y = -o.y;
    else if (!(o.x < 0)) o.y = 0;
    o.f = p->output_max * o.m * o.y;
    /* 6. The prediction over the frame's real time (at least 1 ms), held to [-1, 1]. */
    dt = in->dt > 0.001f ? in->dt : 0.001f;
    o.fp = clampf(o.f + p->prediction * (o.f - st->f_prev) / dt, -1.0f, 1.0f);
    st->f_prev = o.f;
    /* 7. The rate limit: within (2 + max change |f_p - a_prev|) dt of the last frame's value. */
    lim = (2.0f + p->max_change * fabsf(o.fp - st->a_prev)) * dt;
    o.a = clampf(o.fp, st->a_prev - lim, st->a_prev + lim);
    st->a_prev = o.a;
    /* 8. The neutral zone. */
    o.factor = ffb_neutral_factor(in->neutral, p->neutral_range, p->neutral_function);
    o.out = clampf(o.factor * o.a, -1.0f, 1.0f);
    if (out) *out = o;
    return o.out;
}

/* The game's neutral distance (sub_57EB80; ffb.c): the steering position whose wheel angle (the axis's curve x the
   binding's direction x L(v) phi(v), spec_reglages B.5) equals the mean of the front hubs' slip angles atan2(-u_T, -u_L)
   weighted by their Fmax (u_T scaled by |u_L u_T| / MinSpeed under MinSpeed), found by halving down to 0.02 and a last
   secant step, from the axis's position now: curve(ctx, p) the axis's command at the position p of its travel, vr
   Steer Ratio Speed, sens Speed Sensitive Steering. */
float ffb_neutral_distance(const PhysFfb *ph, float vr, float sens, float sign, float (*curve)(void *ctx, float p), void *ctx, float pcur) {
    int i, it;
    float wsum = 0, asum = 0, alpha, v, lock, lo = 0, hi = 1, mid = 0.5f, y, pprev = 0, yprev = 0, pstar;
    for (i = 0; i < 2; i++) {
        float ut = ph->hub_t[i], ul = ph->hub_l[i], q;
        if (!(ph->fmax[i] > 0)) continue;
        q = fabsf(ul * ut);
        if (q < ph->min_speed[i] && ph->min_speed[i] > 0) ut *= q / ph->min_speed[i];
        asum += sim_atan2f(-ut, -ul) * ph->fmax[i];
        wsum += ph->fmax[i];
    }
    if (!(wsum > 0)) return 0;
    alpha = asum / wsum;
    v = ph->speed;
    lock = vr <= v ? ph->lock_set : (sim_cosf(v / vr * PI_F) + 1.0f) * 0.5f * (ph->lock_max - ph->lock_set) + ph->lock_set;
    sens *= 0.95f;
    if (sens > 0) lock *= v >= 64.0f ? 1.0f - sens : 1.0f - 0.5f * (1.0f - sim_cosf(v * (PI_F / 64.0f))) * sens;
    y = curve(ctx, mid) * sign * lock;
    for (it = 0; it < 32 && hi - lo >= 0.02f; it++) {
        if (alpha <= y) hi = mid;
        else lo = mid;
        pprev = mid;
        yprev = y;
        mid = 0.5f * (lo + hi);
        y = curve(ctx, mid) * sign * lock;
    }
    pstar = y - yprev == 0 ? mid : pprev + (mid - pprev) * ((alpha - yprev) / (y - yprev));
    return fabsf(pstar - pcur);
}

/* ---- the port's model (ffbmodel.h) ---- */

/* tanh x = 1 - 2 / (e^2x + 1), odd, through sim_expf (simmath.h has no tanh). */
static float tanh_f(float x) {
    float ax = fabsf(x), t;
    if (ax > 9.0f) t = 1.0f;
    else t = 1.0f - 2.0f / (sim_expf(2.0f * ax) + 1.0f);
    return x < 0 ? -t : t;
}

void ffbm_reset(FfbModelState *st, float hop) {
    memset(st, 0, sizeof(*st));
    st->hop = hop;
}

/* One sample of a second order Butterworth low-pass at hop (Hz) for a step dt (the bilinear transform, prewarped;
   transposed direct form II), its state z. Without hop or dt the sample as it is. */
static float lowpass(float hop, float z[2], float x, float dt) {
    float k, k2, norm, b0, a1, a2, y;
    if (!(hop > 0) || !(dt > 0) || hop * dt >= 0.45f) return x;
    k = sim_tanf(PI_F * hop * dt);
    k2 = k * k;
    norm = 1.0f / (1.0f + 1.41421356f * k + k2);
    b0 = k2 * norm;
    a1 = 2.0f * (k2 - 1.0f) * norm;
    a2 = (1.0f - 1.41421356f * k + k2) * norm;
    y = b0 * x + z[0];
    z[0] = 2.0f * b0 * x - a1 * y + z[1];
    z[1] = b0 * x - a2 * y;
    return y;
}

/* The mean distance from its centre of a uniform rectangle 2a x 2b:
   (1/3) [d + a^2 / (2b) ln((b + d) / a) + b^2 / (2a) ln((a + d) / b)], d = sqrt(a^2 + b^2). */
static float patch_mean_radius(float a, float b) {
    float d;
    if (!(a > 1e-5f) || !(b > 1e-5f)) return 0.0f;
    d = sqrtf(a * a + b * b);
    return (d + a * a / (2.0f * b) * sim_logf((b + d) / a) + b * b / (2.0f * a) * sim_logf((a + d) / b)) / 3.0f;
}

/* The patch's twist of one front wheel over dt (ffbmodel.h): returns its moment about the ground's normal on the wheel
   (N m), the twist kept in *psi. */
/* A front patch's twist law (ffbmodel.h, FfbTwist): 0 without a patch. */
static int patch_law(const PhysFfbWheel *w, FfbTwist *tw) {
    float a2, a, b, k, s, sg;
    memset(tw, 0, sizeof(*tw));
    if (!w->contact || !(w->fmax > 0) || !(w->radius > 0)) return 0;
    a2 = 2.0f * w->radius * w->depth - w->depth * w->depth;
    a = a2 > 0 ? sqrtf(a2) : 0.0f;
    b = 0.5f * w->width;
    if (!(a > 1e-4f) || !(b > 1e-4f)) return 0;
    /* the game's anchor at rest, 75 Fmax N/m (spec_pneu_joueur 3.12), over the patch's polar moment */
    k = 75.0f * w->fmax * (a * a + b * b) / 3.0f;
    /* s = a b^2 / (a^2 + b^2) makes the rolling patch's steady twist moment k s w_n / v_roll the brush model's spin moment
       K a b^2 w_n / (3 v) (the bristles' longitudinal deflection across the width; the lateral one gives a force) */
    s = a * b * b / (a * a + b * b);
    /* held by the part of the patch that grips: the game's own measure of it for the pneumatic trail, sqrt(g) (spec
       3.11), g falling past the slip's peak as the patch slides */
    sg = sqrtf(w->g > 0 ? w->g : 0.0f);
    tw->k = k * sg;
    tw->cap = w->fmax * patch_mean_radius(a, b) / k;
    tw->relax = fabsf(w->spin) * (w->radius - 0.5f * w->depth) / s;
    /* the rubber's damping: the game's anchor damps its spring with 0.4 x 2 sqrt(k Fz) (spec 3.12), a time 0.8
       sqrt(Fz / (75 Fmax)) on its stiffness; the twist takes the same time */
    tw->damp = 0.8f * sqrtf(w->fz / (75.0f * w->fmax));
    tw->n_axis = w->n_axis;
    tw->body = w->body_rate;
    return 1;
}

/* One step of a twist: dpsi/dt = w_n - relax psi (implicit), then the slide past the sliding moment; the moment on the
   wheel about the ground's normal, -k (psi + damp dpsi/dt), the rubber's damping only while the patch holds. */
static float twist_step(const FfbTwist *tw, float w_n, float dt, float *psi) {
    float p, rate;
    if (!(tw->k > 0)) {
        *psi = 0;
        return 0;
    }
    p = (*psi + w_n * dt) / (1.0f + tw->relax * dt);
    rate = dt > 0 ? (p - *psi) / dt : 0.0f;
    if (p > tw->cap) {
        p = tw->cap;
        rate = 0;
    }
    if (p < -tw->cap) {
        p = -tw->cap;
        rate = 0;
    }
    *psi = p;
    return -tw->k * (p + tw->damp * rate);
}

static float patch_twist(const PhysFfbWheel *w, float dt, float *psi) {
    FfbTwist tw;
    if (!patch_law(w, &tw)) {
        *psi = 0;
        return 0;
    }
    return twist_step(&tw, w->twist_rate, dt, psi);
}

void ffbm_step(const PhysFfbStep *in, float wheel_half, FfbModelState *st, FfbTorque *o) {
    float dt = 0, per, applied = 0;
    int i;
    memset(o, 0, sizeof(*o));
    if (st->have) {
        double d = in->t - st->t;
        dt = d > 0 && d < 0.1 ? (float)d : 0.0f;
    }
    st->t = in->t;
    st->have = 1;
    /* the steering wheel's radian per radian of each wheel: (d delta / d f) (df / du) (du / d theta) */
    per = wheel_half > 0 ? in->rack_per_u / wheel_half : 0.0f;
    for (i = 0; i < 2; i++) {
        const PhysFfbWheel *w = &in->w[i];
        float r = w->ratio * per, mt = patch_twist(w, dt, &st->psi[i]);
        /* T (+ left) = -M r for the tyre's moments; the bar holds the wheel against them: + M_bar r */
        o->trail -= w->m_trail * r;
        o->caster -= w->m_caster * r;
        o->scrub -= w->m_scrub * r;
        o->load -= w->m_load * r;
        o->other -= (w->m_applied - (w->m_trail + w->m_caster + w->m_scrub + w->m_load_centre + w->m_leg)) * r;
        o->legs -= w->m_leg * r;
        o->twist -= mt * w->n_axis * r;
        o->bar += w->m_bar * r;
        applied -= w->m_applied * r;
        /* dT/du of the tyre's moments: -sum dM/d delta (d delta / du) r, d delta / du = r x half; the same for the rate */
        o->stiff_u -= w->stiffness * r * r * wheel_half;
        o->stiff_rate -= w->rate_stiffness * r * r * wheel_half;
        patch_law(w, &o->tw[i]);
        o->tw[i].du = r * wheel_half;
        o->tw[i].r = r;
    }
    o->total = o->trail + o->caster + o->scrub + o->load + o->other + o->twist;
    o->dynamic = o->bar - applied;
    if (!(dt > 0)) dt = 1.0f / 360.0f;
    o->felt = lowpass(st->hop, st->zt, o->total, dt);
    o->base = lowpass(st->hop, st->zb, o->total - o->twist, dt);
    o->u_f = lowpass(st->hop, st->zu, in->steer_u, dt);
    o->rate_f = lowpass(st->hop, st->zr, (in->steer_u - st->u_prev) / dt, dt);
    st->u_prev = in->steer_u;
    o->speed = in->speed;
    o->steer_u = in->steer_u;
    o->assist_lost = in->assist_lost;
}

float ffbm_reference(const PhysFfbRef *ref, float wheel_half) {
    float t = 0, per;
    int i;
    if (!ref->ok || !(wheel_half > 0) || !(ref->lock_max > 0)) return 0.0f;
    per = ref->lock_set / ref->lock_max / wheel_half;
    for (i = 0; i < 2; i++) t += fabsf(ref->moment[i] * ref->ratio[i] * per);
    return t;
}

float ffbm_level(float torque, float full, float gain, int *clip) {
    float x, ax, y;
    const float knee = 0.6f;
    x = full > 0 ? gain * torque / full : 0.0f;
    ax = fabsf(x);
    if (clip) *clip = ax > 1.0f;
    y = ax <= knee ? ax : knee + (1.0f - knee) * tanh_f((ax - knee) / (1.0f - knee));
    return x < 0 ? -y : y;
}

float ffbm_full_m(float ref, float held, float mult, float wheel_nm, float strength, float margin) {
    float m = mult > 0 ? mult : 1.0f, st = strength > 0 ? strength : 1.0f, g = margin > 0 && margin < 1.0f ? margin : 1.0f;
    if (!(held > 0)) held = ref;
    if (!(ref > 0)) return wheel_nm > 0 ? st * wheel_nm / m : 1.0f;
    if (wheel_nm > 0) {
        /* the car's newton metres, its reference at most the heaviest real car's and the margin's share of the wheel's
           force */
        float r = held * m, cap = FFB_REAL_MAX_NM, w = g * FFB_CAR_SHARE_HI * st * wheel_nm;
        if (w < cap) cap = w;
        if (r > cap) return st * wheel_nm * held / cap;
        return st * wheel_nm / m;
    }
    return 2.0f * ref / g;
}

float ffbm_min_force(float y, float m) {
    if (!(m > 0)) return y;
    return m * tanh_f(y / m) + (1.0f - m) * y;
}

/* ---- Real Feel (ffbmodel.h) ---- */

void ffbm_rf_defaults(FfbRfSet *s) {
    memset(s, 0, sizeof(*s));
    s->on = 1;
    s->input_max = 11500.0f;
    s->key_delay = 0.1f;
    s->min_speed = 10.0f;
    s->delimiter = 32;
    s->d_max_force = 1500.0f;
    s->d_damper = 11500.0f;
    s->d_smoothing = 1;
    s->d_grip_effect = 0.0f;
    s->d_kf = 4000.0f, s->d_ks = 7.0f, s->d_a = 1.5f, s->d_kr = 3.0f;
    s->max_force = s->d_max_force, s->damper = s->d_damper, s->smoothing = s->d_smoothing, s->grip_effect = s->d_grip_effect;
    s->mix = 100.0f;
    s->kf = s->d_kf, s->ks = s->d_ks, s->a = s->d_a, s->kr = s->d_kr;
}

static int ci_eq(const char *a, size_t na, const char *b) {
    size_t i;
    for (i = 0; i < na; i++) {
        int x = (unsigned char)a[i], y = (unsigned char)b[i];
        if (!y) return 0;
        if (x >= 'A' && x <= 'Z') x += 32;
        if (y >= 'A' && y <= 'Z') y += 32;
        if (x != y) return 0;
    }
    return b[na] == 0;
}

/* A key of an .ini file's section as Windows' profile functions read it (the section's and the key's names without case,
   the blanks around them and around the value taken off, a value in quotes without them): its value in out, 1 found. */
static int ini_get(const char *text, const char *section, const char *key, char *out, size_t cap) {
    const char *p = text;
    int in = 0;
    if (!text || !section || !key) return 0;
    while (*p) {
        const char *e = p, *a, *b;
        while (*e && *e != '\n' && *e != '\r') e++;
        a = p;
        while (a < e && (*a == ' ' || *a == '\t')) a++;
        b = e;
        while (b > a && (b[-1] == ' ' || b[-1] == '\t')) b--;
        if (a < b && *a == '[') {
            const char *c = a + 1, *d = c;
            while (d < b && *d != ']') d++;
            {
                const char *x = c, *y = d;
                while (x < y && (*x == ' ' || *x == '\t')) x++;
                while (y > x && (y[-1] == ' ' || y[-1] == '\t')) y--;
                in = ci_eq(x, (size_t)(y - x), section);
            }
        } else if (in && a < b && *a != ';') {
            const char *q = a;
            while (q < b && *q != '=') q++;
            if (q < b) {
                const char *k1 = q;
                while (k1 > a && (k1[-1] == ' ' || k1[-1] == '\t')) k1--;
                if (ci_eq(a, (size_t)(k1 - a), key)) {
                    const char *v = q + 1, *w = b;
                    size_t n;
                    while (v < w && (*v == ' ' || *v == '\t')) v++;
                    if (w - v >= 2 && ((*v == '"' && w[-1] == '"') || (*v == '\'' && w[-1] == '\''))) v++, w--;
                    n = (size_t)(w - v);
                    if (n >= cap) n = cap - 1;
                    memcpy(out, v, n);
                    out[n] = 0;
                    return 1;
                }
            }
        }
        p = e;
        while (*p == '\n' || *p == '\r') p++;
    }
    return 0;
}

static int ini_has_section(const char *text, const char *section) {
    const char *p = text;
    if (!text) return 0;
    while (*p) {
        const char *e = p, *a;
        while (*e && *e != '\n' && *e != '\r') e++;
        a = p;
        while (a < e && (*a == ' ' || *a == '\t')) a++;
        if (a < e && *a == '[') {
            const char *c = a + 1, *d = c;
            while (d < e && *d != ']') d++;
            while (c < d && (*c == ' ' || *c == '\t')) c++;
            while (d > c && (d[-1] == ' ' || d[-1] == '\t')) d--;
            if (ci_eq(c, (size_t)(d - c), section)) return 1;
        }
        p = e;
        while (*p == '\n' || *p == '\r') p++;
    }
    return 0;
}

/* A number as the plugin reads it: the text converted (a real number), or the number before the first character that is
   not a digit (an integer key); def without the key. */
static float ini_float(const char *text, const char *section, const char *key, float def) {
    char v[64];
    return ini_get(text, section, key, v, sizeof(v)) ? (float)atof(v) : def;
}

static int ini_int(const char *text, const char *section, const char *key, int def) {
    char v[64];
    return ini_get(text, section, key, v, sizeof(v)) ? atoi(v) : def;
}

static int ini_bool(const char *text, const char *section, const char *key, int def) {
    char v[64];
    if (!ini_get(text, section, key, v, sizeof(v))) return def;
    /* "True" or "true" (exactly); anything else is false */
    return strcmp(v, "True") == 0 || strcmp(v, "true") == 0;
}

void ffbm_rf_general(FfbRfSet *s, const char *text) {
    static const char g[] = "General";
    ffbm_rf_defaults(s);
    if (!text) return;
    s->on = ini_bool(text, g, "RealFeelIsOn", 1);
    s->input_max = ini_float(text, g, "SteerForceInputMax", 11500.0f);
    s->key_delay = ini_float(text, g, "KeyRepeatDelay", 0.1f);
    s->min_speed = ini_float(text, g, "MinSpeed", 10.0f);
    s->delimiter = ini_int(text, g, "VehicleDelimiterSize", 32);
    s->d_max_force = ini_float(text, g, "DefaultMaxForceAtSteeringRack", 1500.0f);
    s->d_damper = ini_float(text, g, "DefaultSteeringDamper", 11500.0f);
    s->d_smoothing = ini_int(text, g, "DefaultSmoothingLevel", 1);
    s->d_grip_effect = ini_float(text, g, "DefaultFrontGripEffect", 0.0f);
    s->d_kf = ini_float(text, g, "DefaultKf", 4000.0f);
    s->d_ks = ini_float(text, g, "DefaultKs", 7.0f);
    s->d_a = ini_float(text, g, "DefaultA", 1.5f);
    s->d_kr = ini_float(text, g, "DefaultKr", 3.0f);
}

int ffbm_rf_car(FfbRfSet *s, const char *text, const char *const *names, int n, char *found, size_t cap) {
    char sec[96] = "";
    int i, have = 0;
    if (found && cap) found[0] = 0;
    for (i = 0; i < n && !have; i++) {
        /* the game's field holds 31 characters; the plugin keeps VehicleDelimiterSize of them */
        size_t len, lim = s->delimiter > 0 ? (size_t)s->delimiter : 0;
        if (!names[i] || !names[i][0]) continue;
        len = strlen(names[i]);
        if (len > 31) len = 31;
        if (len > lim) len = lim;
        if (len >= sizeof(sec)) len = sizeof(sec) - 1;
        memcpy(sec, names[i], len);
        sec[len] = 0;
        have = sec[0] && ini_has_section(text, sec);
    }
    if (!have) sec[0] = 0;
    s->max_force = have ? ini_float(text, sec, "MaxForceAtSteeringRack", s->d_max_force) : s->d_max_force;
    s->damper = have ? ini_float(text, sec, "SteeringDamper", s->d_damper) : s->d_damper;
    /* the car's mix: its own key, 100 without it ([General]'s key of the same name is not read) */
    s->mix = have ? ini_float(text, sec, "FFBMixerRealFeelPercent", 100.0f) : 100.0f;
    s->smoothing = have ? ini_int(text, sec, "SmoothingLevel", s->d_smoothing) : s->d_smoothing;
    s->grip_effect = have ? ini_float(text, sec, "FrontGripEffect", s->d_grip_effect) : s->d_grip_effect;
    s->kf = have ? ini_float(text, sec, "Kf", s->d_kf) : s->d_kf;
    s->ks = have ? ini_float(text, sec, "Ks", s->d_ks) : s->d_ks;
    s->a = have ? ini_float(text, sec, "A", s->d_a) : s->d_a;
    s->kr = have ? ini_float(text, sec, "Kr", s->d_kr) : s->d_kr;
    if (s->smoothing < 0) s->smoothing = 0;
    if (s->smoothing > 9) s->smoothing = 9;
    if (s->a < 1.0f) s->a = 1.0f;
    if (found && cap && have) {
        size_t l = strlen(sec);
        if (l >= cap) l = cap - 1;
        memcpy(found, sec, l);
        found[l] = 0;
    }
    return have;
}

void ffbm_rf_reset(FfbRf *rf) {
    memset(rf, 0, sizeof(*rf));
    rf->grip[0] = rf->grip[1] = 1.0f;
    rf->armed = 1;
}

/* The rubber's curve of the standstill model: 0 at e = 0 with the slope h = (2A - 1) / A, 1 at e = 1 and past it, flat
   there (A the rubber's shape: 1 a parabola, larger a sharper knee). */
static double rf_curve(double e, double A) {
    return e < 1.0 ? 1.0 - A * (e - 1.0) * (e - 1.0) / (A - e) : 1.0;
}

void ffbm_rf_telemetry(FfbRf *rf, const FfbRfSet *s, float rack, float steer, float speed, float dt, const float grip[2], const int ground[2]) {
    double roll, h = (2.0 * s->a - 1.0) / s->a;
    int i;
    /* the rack forces: the newest first, the older ones kept only when the plugin smooths */
    if (s->smoothing > 0)
        for (i = 9; i > 0; i--) rf->rack[i] = rf->rack[i - 1];
    rf->rack[0] = rack;
    rf->have = 1;
    if (grip) rf->grip[0] = grip[0], rf->grip[1] = grip[1];
    /* the standstill model: the rubber the rolling takes away, Kr x the distance rolled in this telemetry */
    roll = (double)speed * s->kr * dt;
    if (roll < 0.5) {
        double p = s->ks * steer;
        if (rf->armed) {
            rf->armed = 0;
            rf->anchor = rf->virt = rf->prev = p;
        }
        rf->pos = p;
        /* stretched away from its anchor, the rubber follows its curve and the virtual anchor is where a linear spring
           would give that force; back towards it, the anchor jumps to the virtual one and the force comes back linear;
           past the anchor the curve starts again from there (an elasto-plastic rubber, with its hysteresis) */
        if (p >= rf->anchor) {
            if (p >= rf->prev) {
                rf->force = rf_curve(p - rf->anchor, s->a);
                rf->virt = p - rf->force / h;
            }
            if (rf->prev > p) {
                rf->anchor = rf->virt;
                rf->force = (p - rf->virt) * h;
            }
            rf->prev = p;
        }
        if (rf->anchor > p) {
            if (rf->prev >= p) {
                rf->force = -rf_curve(rf->anchor - p, s->a);
                rf->virt = p - rf->force / h;
            }
            if (rf->prev < p) {
                rf->anchor = rf->virt;
                rf->force = (p - rf->virt) * h;
            }
            rf->prev = p;
        }
    } else {
        rf->armed = 1;
        rf->force = 0;
    }
    /* the rolling relaxes the rubber towards where the wheel is */
    rf->anchor += (rf->pos - rf->anchor) * roll;
    rf->virt += roll * (rf->pos - rf->virt);
    /* the ground under each front wheel: grass, dirt, gravel, a rumble strip soften it */
    for (i = 0; i < 2; i++) {
        int gr = ground ? ground[i] : -1;
        if (gr == 2) rf->force *= 0.7;
        else if (gr == 3) rf->force *= 0.8;
        else if (gr == 4) rf->force *= 0.9;
        else if (gr == 5) rf->force *= 0.95;
    }
}

float ffbm_rf_force(FfbRf *rf, const FfbRfSet *s, float game) {
    float f, v, d = s->damper, p = rf->last, out;
    rf->f_game = game;
    if (!s->on || s->max_force == 0.0f || !(s->input_max != 0.0f)) {
        rf->f_out = game;
        return game;
    }
    /* the rack force: the last telemetry's, or the triangular mean of the last n + 1 (the newest weighs n + 1) */
    if (s->smoothing > 0) {
        float sum = 0, w = 0;
        int k;
        for (k = 0; k <= s->smoothing && k < 10; k++) {
            float wk = (float)(s->smoothing + 1 - k);
            sum += wk * rf->rack[k];
            w += wk;
        }
        f = w > 0 ? sum / w : 0.0f;
    } else {
        f = rf->rack[0];
    }
    v = f * s->input_max / s->max_force;
    /* the front grip's effect: lighter by grip_effect x what the front wheels' grip lost (1 - their mean g) */
    v -= (1.0f - 0.5f * (rf->grip[0] + rf->grip[1])) * v * s->grip_effect;
    /* the "steering damper": how far the value may grow away from zero in one call; back towards zero at once; across
       zero through zero (a value as far as the damper from the last one on the other side, else zero) */
    if (v >= 0) {
        if (p >= 0) {
            if (v > p + d) v = p + d;
        } else {
            float lim = p + d;
            v = lim < 0 ? 0.0f : (v < lim ? v : lim);
        }
    } else {
        if (p < 0) {
            if (v < p - d) v = p - d;
        } else {
            float lim = p - d;
            v = lim > 0 ? 0.0f : (v > lim ? v : lim);
        }
    }
    /* mixed with the game's value; the standstill model's force added after */
    out = (100.0f - s->mix) * game / 100.0f + s->mix * v / 100.0f;
    rf->last = out;
    rf->f_rack = f, rf->f_rf = v, rf->f_still = (float)rf->force;
    out += s->kf * (float)rf->force;
    rf->f_out = out;
    return out;
}

int ffbm_rf_key(FfbRfSet *s, int key, char *msg, size_t cap) {
    float m = s->max_force;
    msg[0] = 0;
    switch (key) {
    case FFBM_RF_KEY_SMOOTH_UP:
    case FFBM_RF_KEY_SMOOTH_DOWN:
        s->smoothing += key == FFBM_RF_KEY_SMOOTH_UP ? (s->smoothing <= 8) : -(s->smoothing > 0);
        snprintf(msg, cap, "Smoothing Level = %d", s->smoothing);
        return 1;
    case FFBM_RF_KEY_FORCE_UP:
    case FFBM_RF_KEY_FORCE_UP_BIG: {
        float st = key == FFBM_RF_KEY_FORCE_UP ? 100.0f : 1000.0f;
        s->max_force = m < 0 ? m - st : m + st;
        snprintf(msg, cap, "Max Force = %d", (int)s->max_force);
        return 1;
    }
    case FFBM_RF_KEY_FORCE_DOWN:
    case FFBM_RF_KEY_FORCE_DOWN_BIG: {
        float st = key == FFBM_RF_KEY_FORCE_DOWN ? 100.0f : 1000.0f;
        /* towards zero, never past it */
        if (m < 0) s->max_force = m + st <= 0 ? m + st : 0.0f;
        else s->max_force = m - st >= 0 ? m - st : 0.0f;
        snprintf(msg, cap, "Max Force = %d", (int)s->max_force);
        return 1;
    }
    case FFBM_RF_KEY_REVERSE:
        s->max_force = -m;
        snprintf(msg, cap, "Force Reversed");
        return 1;
    case FFBM_RF_KEY_RESET_MINMAX:
        /* the smallest and largest rack forces it shows (its console): nothing of the force */
        snprintf(msg, cap, "Reset Min Max");
        return 1;
    case FFBM_RF_KEY_DAMPER_DOWN:
    case FFBM_RF_KEY_DAMPER_DOWN_BIG:
        if (!(s->damper >= 100.0f)) return 0;
        s->damper -= key == FFBM_RF_KEY_DAMPER_DOWN ? 115.0f : 1150.0f;
        if (s->damper < 0) s->damper = 0;
        snprintf(msg, cap, "Damper=%d", (int)s->damper);
        return 1;
    case FFBM_RF_KEY_DAMPER_UP:
    case FFBM_RF_KEY_DAMPER_UP_BIG:
        if (!(s->input_max >= s->damper)) return 0;
        s->damper += key == FFBM_RF_KEY_DAMPER_UP ? 115.0f : 1150.0f;
        if (s->damper > s->input_max) s->damper = s->input_max;
        snprintf(msg, cap, "Damper=%d", (int)s->damper);
        return 1;
    case FFBM_RF_KEY_DAMPER_MAX:
    case FFBM_RF_KEY_DAMPER_ZERO:
        s->damper = key == FFBM_RF_KEY_DAMPER_MAX ? s->input_max : 0.0f;
        snprintf(msg, cap, "Damper=%d", (int)s->damper);
        return 1;
    case FFBM_RF_KEY_MIX_DOWN:
        if (!(s->mix >= 10.0f)) return 0;
        s->mix = s->mix - 10.0f < 0 ? 0.0f : s->mix - 10.0f;
        snprintf(msg, cap, "RealFeel mix = %d percent", (int)s->mix);
        return 1;
    case FFBM_RF_KEY_MIX_UP:
        if (!(s->mix <= 90.0f)) return 0;
        s->mix = s->mix + 10.0f > 100.0f ? 100.0f : s->mix + 10.0f;
        snprintf(msg, cap, "RealFeel mix = %d percent", (int)s->mix);
        return 1;
    case FFBM_RF_KEY_ONOFF:
        s->on = !s->on;
        /* said only when it comes on */
        if (s->on) snprintf(msg, cap, "RealFeel Enabled");
        return 1;
    default:
        return 0;
    }
}

/* ---- the target response (ffbmodel.h) ---- */

const float ffb_curve_out[FFB_CURVE_NODES] = {0.1f, 0.2f, 0.3f, 0.45f, 0.6f};

float ffbm_linearise(float y, const FfbWheelCal *c, float ramp) {
    float a = fabsf(y), x = a, d = c ? c->dead : 0.0f, py = 0, px = 0;
    int i;
    if (!(a > 0)) return 0.0f;
    if (a > 1.0f) a = 1.0f;
    /* the curve inverted: the share past the dead zone that gives a, between the nodes measured (0: linear) */
    if (c) {
        x = -1.0f;
        for (i = 0; i < FFB_CURVE_NODES; i++) {
            float ny = ffb_curve_out[i], nx = c->curve[i] > 0 ? c->curve[i] : ny;
            if (a <= ny) {
                x = px + (nx - px) * (a - py) / (ny - py);
                break;
            }
            py = ny, px = nx;
        }
        if (x < 0) x = px + (1.0f - px) * (a - py) / (1.0f - py);
    }
    /* the dead zone filled over the noise's width: no step at zero, nothing the noise alone gets through */
    if (d > 0) x = d * (ramp > 0 ? tanh_f(a / ramp) : 1.0f) + (1.0f - d) * x;
    if (x > 1.0f) x = 1.0f;
    return y < 0 ? -x : x;
}

/* The filtered rate's noise (rms) for an axis's noise s read every dt through a first order filter of time T: the
   difference of two readings over dt, then an exponential average of weight a = dt / (T + dt): s a sqrt(2 / (2 - a)) /
   dt (sqrt 2 s / dt unfiltered). */
static float rate_noise(float s, float T, float dt) {
    float a = dt / (T + dt);
    return s * a * sqrtf(2.0f / (2.0f - a)) / dt;
}

float ffbm_rate_filter(float noise, float q16, float tau_d, float dt) {
    float ref, lo = 0, hi = 0.25f;
    int k;
    if (!(dt > 0) || !(tau_d > 0) || !(noise > q16)) return 0.0f;
    /* the loop's damping goes as 1 / its delay: the noise it makes, rate_noise / (tau_d + T), at most the clean axis's
       unfiltered over tau_d */
    ref = rate_noise(q16, 0, dt) / tau_d;
    if (rate_noise(noise, hi, dt) / (tau_d + hi) > ref) return hi;
    for (k = 0; k < 30; k++) {
        float m = 0.5f * (lo + hi);
        if (rate_noise(noise, m, dt) / (tau_d + m) > ref) lo = m;
        else hi = m;
    }
    return hi;
}

/* The lead that flattens a wheel's own filter (1 + s filter) / (1 + s te): te a quarter of it, and at least the
   target band's twice (its response then flat within 1 dB to the band); the notch that cuts its resonance:
   (s^2 + 2 z_r w s + w^2) / (s^2 + 2 z_t w s + w^2), z_r = 1 / (2 peak) the resonance's own damping, z_t 0.6 (a second
   order response's peak under 0.4 dB). */
#define FFBP_NOTCH_ZETA 0.6f
static void target_filters(FfbWheelCalState *w, float dt) {
    const float two_pi = 6.2831853f;
    float te = 1.0f / (two_pi * 2.0f * FFB_TARGET_BAND);
    w->n_dt = dt;
    if (w->c.filter * 0.25f > te) te = w->c.filter * 0.25f;
    w->eq_on = w->c.filter > te * 1.05f;
    w->eq_te = te;
    w->notch_on = 0;
    if (w->c.res_hz >= FFB_NOTCH_MIN && w->c.res_peak > 1.122f && dt > 0 && w->c.res_hz * dt < 0.45f) {
        /* bilinear, prewarped at the resonance */
        float wr = two_pi * w->c.res_hz, k = wr / sim_tanf(0.5f * wr * dt), zr = 0.5f / w->c.res_peak, zt = FFBP_NOTCH_ZETA, k2 = k * k, w2 = wr * wr;
        float a0 = k2 + 2.0f * zt * wr * k + w2;
        w->nb[0] = (k2 + 2.0f * zr * wr * k + w2) / a0;
        w->nb[1] = 2.0f * (w2 - k2) / a0;
        w->nb[2] = (k2 - 2.0f * zr * wr * k + w2) / a0;
        w->na[0] = 2.0f * (w2 - k2) / a0;
        w->na[1] = (k2 - 2.0f * zt * wr * k + w2) / a0;
        w->notch_on = 1;
    }
}

/* What the corrections add to the loop's delay: the rate's filter, the notch's (2 (z_t - z_r) / w at low frequencies),
   the hold of an update interval longer than the tick (half of what it adds), less the lead's advance (filter - te). */
static void target_delay(FfbPlayer *p, float dt) {
    FfbWheelCalState *w = &p->wcs;
    float q16 = w->scale / (32767.0f * 3.4641016f), tau_d = w->tau_dev;
    float add = 0;
    if (w->eq_on) add -= w->c.filter - w->eq_te;
    if (w->notch_on) add += 2.0f * (FFBP_NOTCH_ZETA - 0.5f / w->c.res_peak) / (6.2831853f * w->c.res_hz);
    if (w->c.update > dt) add += 0.5f * (w->c.update - dt);
    tau_d += add;
    if (tau_d < 0.002f) tau_d = 0.002f;
    w->t_rate = p->rule0 ? 0.0f : ffbm_rate_filter(w->noise, q16, tau_d, dt);
    if (p->rule0) add = 0;
    w->noise_for = w->noise;
    w->tau_add = add + w->t_rate;
    p->tau = w->tau_dev + w->tau_add;
    if (p->tau < 0.002f) p->tau = 0.002f;
    /* the soft stop is made for the loop's whole delay too */
    if (p->stop_on) ffbp_stop(p, 1);
}

void ffbp_target(FfbPlayer *p, const FfbWheelCal *c, float scale) {
    FfbWheelCalState *w = &p->wcs, was = p->wcs;
    float s = scale > 0 ? scale : 1.0f, r = was.scale > 0 ? s / was.scale : 1.0f, q16 = s / (32767.0f * 3.4641016f);
    int k;
    memset(w, 0, sizeof(*w));
    if (c) w->c = *c;
    w->scale = s;
    w->tau_dev = was.tau_dev > 0 ? was.tau_dev : p->tau;
    w->noise_cal = w->c.noise * s;
    /* what the thread read of the axis is kept (the same wheel), in the new commands */
    w->win_n = was.win_n, w->win_i = was.win_i, w->noise_live = was.noise_live * r, w->q_seen = was.q_seen * r;
    for (k = 0; k < 16; k++) w->win[k] = was.win[k] * r;
    w->noise = w->noise_cal > w->noise_live ? w->noise_cal : w->noise_live;
    if (w->noise < q16) w->noise = q16;
    if (w->c.quantum > 0 && w->noise < w->c.quantum * s / 3.4641016f) w->noise = w->c.quantum * s / 3.4641016f;
    target_filters(w, 0.0025f);
    target_delay(p, 0.0025f);
}

/* The axis's noise read by the thread: the second differences of its readings (a wheel at rest or turning at an even
   rate leaves only the noise in them: sqrt 6 times its rms), over windows of a quarter second, the smallest of the last
   16 (4 s): the hands' moves are not noise. Never under the calibration's, nor a 16-bit axis's. */
static void noise_read(FfbPlayer *p, float u, float dt) {
    FfbWheelCalState *w = &p->wcs;
    float q16 = w->scale / (32767.0f * 3.4641016f);
    if (w->have_u >= 2) {
        float d2 = u - 2.0f * w->u1 + w->u2, du = fabsf(u - w->u1);
        w->d2_acc += d2 * d2;
        if (du > 0 && (!(w->q_seen > 0) || du < w->q_seen)) w->q_seen = du;
        if (++w->d2_n >= (int)(0.25f / (dt > 0 ? dt : 0.0025f))) {
            int k, n;
            float m = 1e9f;
            w->win[w->win_i++ & 15] = sqrtf(w->d2_acc / (6.0f * (float)w->d2_n));
            if (w->win_n < 16) w->win_n++;
            n = w->win_n;
            for (k = 0; k < n; k++)
                if (w->win[k] < m) m = w->win[k];
            w->noise_live = w->win_n >= 4 ? m : 0.0f;
            w->d2_acc = 0, w->d2_n = 0;
            {
                float s = w->noise_cal > w->noise_live ? w->noise_cal : w->noise_live, q = w->q_seen / 3.4641016f;
                if (s < q16) s = q16;
                if (w->win_n >= 4 && s < q) s = q;
                w->noise = s;
            }
        }
    }
    w->u2 = w->u1, w->u1 = u;
    if (w->have_u < 2) w->have_u++;
}

/* The target's dynamic corrections on the level: the lead, then the notch (made for the tick dt). */
static float target_dynamic(FfbWheelCalState *w, float y, float dt) {
    if (w->eq_on && dt > 0) {
        /* (1 + s a) / (1 + s b), bilinear */
        float a = w->c.filter, b = w->eq_te, k = 2.0f / dt, o;
        o = ((1.0f + a * k) * y + (1.0f - a * k) * w->eq_x - (1.0f - b * k) * w->eq_y) / (1.0f + b * k);
        w->eq_x = y, w->eq_y = o;
        y = o;
    }
    if (w->notch_on) {
        float o = w->nb[0] * y + w->nz[0];
        w->nz[0] = w->nb[1] * y - w->na[0] * o + w->nz[1];
        w->nz[1] = w->nb[2] * y - w->na[1] * o;
        y = o;
    }
    return y;
}

/* ---- the player (ffbmodel.h) ---- */

#define FFBP_STOP_K 0.1f
#define FFBP_STOP_D 0.8f
void ffbp_stop(FfbPlayer *p, int on) {
    /* made for the wheel at the game's full force (the device's gain scales it after, as every effect: the game's
       slider) */
    float half = p->half_dev > 0 ? p->half_dev : 2.35619449f, G = p->accel / half,
          tau = p->tau > 0 ? p->tau : 0.008f;
    p->stop_on = on && G > 0;
    p->stop_k = p->stop_on ? FFBP_STOP_K / (G * tau * tau) : 0;
    p->stop_d = p->stop_on ? FFBP_STOP_D / (G * tau) : 0;
}

void ffbp_power(FfbPlayer *p, int on, float assist, float speed_half) {
    p->ps_on = on && assist > 0;
    p->ps_assist = assist;
    p->ps_speed = speed_half > 0 ? speed_half : 0;
}

/* The power steering's scale of the car's torque F at speed v (m/s): T / F, 1 around nothing. lost, the share of the
   assist the engine does not drive (FfbSample.assist_lost): the assist times 1 - lost, none with the engine stopped. */
static float power_scale(const FfbPlayer *p, float F, float v, float lost) {
    float T, a = p->ps_assist * (lost > 0 ? (lost < 1 ? 1.0f - lost : 0.0f) : 1.0f);
    if (!p->ps_on || !(p->ref > 0) || !(a > 0)) return 1.0f;
    if (fabsf(F) < 1e-6f * p->ref) return 1.0f;
    T = steer_assist(F, p->ref, a, p->ps_speed, 3.6f * v);
    return T / F;
}

void ffbp_init(FfbPlayer *p, int live) {
    memset(p, 0, sizeof(*p));
    p->live = live;
    p->depth = 1.0 / 60.0;
    p->iv_mean = 1.0f / 60.0f;
    p->out_gain = 1.0f;
    p->sign = 1.0f;
    p->tau = 0.008f;
    p->accel = 400.0f;
    p->dev_gain = 1.0f;
    p->loop_k = 1.0f;
    p->wcs.tau_dev = p->tau;
    ffbp_target(p, 0, 1.0f);
}

void ffbp_wheel(FfbPlayer *p, float accel, float tau, float half, float dev_gain) {
    p->accel = accel > 0 ? accel : 400.0f;
    p->tau = tau > 0 ? tau : 0.008f;
    p->half_dev = half > 0 ? half : 0.0f;
    p->dev_gain = dev_gain > 0 ? dev_gain : 1.0f;
    /* the device's delay; the corrections' added to it */
    p->wcs.tau_dev = p->tau;
    target_delay(p, 0.0025f);
}

/* The coupling's spring and damper (ffbp_wheel): G the wheel's acceleration for a newton metre of the car's torque, in
   units of command a second squared (the level's slope at the centre, the wheel's acceleration, its half rotation: the
   game's range when not given). Made for the wheel at the game's full force: the game's force slider (FFB Gain, the
   device's gain: spec_pc_entrees 18.2) then scales the coupling with everything else, as it scales every effect in the
   game (30 November 2026; before, the coupling was made for G times that gain, the same at the rim at any slider: at 10 %
   the car's force was a tenth but the coupling's stiffness and damping whole, at 100 % the car's stiffness past the
   coupling's: the PXN tester's corner at 60 km/h held 0.42 N m at 10 % and 1.45 at 100 %, the parking 0.47 and 0.60).
   The loop is thus at its margin at 100 %, more stable below. */
#define FFBP_CPL_D 0.5f
#define FFBP_CPL_K 0.1f
static float loop_k(const FfbPlayer *p) {
    return p->loop_k > 0 ? p->loop_k : 1.0f;
}

static void coupling(FfbPlayer *p) {
    float per = p->full > 0 ? (p->strength > 0 ? p->strength : 1.0f) / p->full : 0.0f;
    float half = p->half_dev > 0 ? p->half_dev : 2.35619449f;
    float G = per * fabsf(p->out_gain) * p->accel / half;
    if (!(G > 0) || !(p->tau > 0)) {
        p->k_c = p->d_c = 0;
        return;
    }
    p->d_c = FFBP_CPL_D * sqrtf(loop_k(p)) / (G * p->tau);
    p->k_c = FFBP_CPL_K * loop_k(p) / (G * p->tau * p->tau);
}

void ffbp_loop(FfbPlayer *p, float stiffness, float standstill) {
    p->loop_k = stiffness > 0 ? clampf(stiffness, 0.25f, 4.0f) : 1.0f;
    p->still_share = standstill > 0 ? clampf(standstill, 0.1f, 1.0f) : 0.0f;
}

/* The car's steering behind the coupling, one tick: the rack's side x where the coupling's spring and damper,
   K (u - x) + D (du/dt - dx/dt), balance what the car gives there: the step's base, its stiffness and the tyres'
   damping over the rack's move since the step (k (x - u_s) + c (dx/dt - du_s/dt)), each patch's twist g (psi + damp
   dpsi/dt), psi turned by the rack's own move (implicit: dpsi = (a dx + body dt - relax psi dt) / (1 + relax dt)), a
   patch past its sliding moment held there. Linear in x: solved at once, again with the patches that slid and with the
   car's side held at its bounds (below). Returns the coupling's torque on the wheel.
   The car's side bounded (30 November 2026, the PXN tester's recordings; PORTING "Force feedback: the car's torque
   behind the coupling, bounded"). The step's torque and its stiffness are the car's at the step's command u_s: a
   tangent, true while the tyres' moment stays in proportion to their angle. The rack's side x is not where the tyres
   are: the simulation steers them at the wheel's command, rigidly; x is the coupling's, away from the wheel by its twist,
   the car's torque over the coupling's stiffness, which on a slow wheel is a fraction of a turn (the tester's: 74 N m of
   the car a command, the car 40 to 90 N m). Extrapolated over that twist, the tangent gave what no tyre gives: with a
   stiffness past the aligning moment's peak (k < 0) the car's torque doubled, and when the front gripped again (k from 0
   to 1,000 N m a command and more within 0.1 s) the twist times the new stiffness turned the torque over (the car at
   -42 N m, the coupling at +171). So the car's torque over the rack's move, base + k (x - u_s), is held where the car's
   torque can be (its tyres' damping on the rack's rate, a damper, stays as it is): between its
   value at the steps (base) and its value at the wheel's angle (the lead: the tangent over the wheel's real move since
   the step, the loop's delay compensated), or nothing (the coupling's own relaxation: a stiff car behind a soft coupling
   is felt as K / (K + k) of it); and the lead within the tyres' moment at their peak (the car's reference,
   ffbm_reference: both front tyres at their peak lateral force with the whole trail, spec_pneu_joueur 3.8 and 3.11), or
   the step's own torque when it is past it (the loads, the downforce, the patches): a tangent continued past the tyres'
   saturation gives what their friction cannot. In the steady states the bounds hold the series coupling's own result
   (between nothing and the car's): the loop is the same; in a transition they keep the car's sign and size. */
static float coupled(FfbPlayer *p, const FfbTwist *tw_in, float base, float u_s, float k_u, float ur_s, float c_u, float u, float rate,
                     float dt, float ps) {
    float x = p->u_r, psi_new[2] = {0, 0}, kmin = -0.5f * p->k_c, lo, hi;
    int held[2] = {0, 0}, held_b = 0, pass, i;
    FfbTwist tws[2];
    const FfbTwist *tw = tw_in;
    if (ps != 1.0f) {
        /* the power steering: the car behind the coupling as the driver's effort holds it */
        base *= ps;
        k_u *= ps;
        c_u *= ps;
        if (tw_in) {
            for (i = 0; i < 2; i++) {
                tws[i] = tw_in[i];
                tws[i].k *= ps;
            }
            tw = tws;
        }
    }
    if (!p->have_r) {
        p->u_r = u;
        p->have_r = 1;
    }
    if (!(dt > 0)) return 0.0f;
    /* a car whose steering pulls away from the centre faster than the coupling holds: held at half of it */
    if (k_u < kmin) k_u = kmin;
    {
        /* the car's torque over the rack's move (its tyres' damping on the rack's rate stays free: a damper, no
           extrapolation) between its torque at the steps and at the wheel's angle, or nothing; the lead within the tyres'
           peak moment (the reference, as the power steering holds it) or the step's own */
        float lead = base + k_u * (u - u_s), peak = p->ref * ps;
        if (peak > 0) {
            float m = fabsf(base) > peak ? fabsf(base) : peak;
            lead = clampf(lead, -m, m);
        }
        lo = base < lead ? base : lead;
        hi = base > lead ? base : lead;
        if (lo > 0) lo = 0;
        if (hi < 0) hi = 0;
    }
    for (pass = 0; pass < 4; pass++) {
        float num = p->k_c * u + p->d_c * rate + p->d_c * p->u_r / dt, den = p->k_c + p->d_c / dt;
        int again = 0;
        num += c_u * p->u_r / dt + c_u * ur_s;
        den += c_u / dt;
        if (held_b) {
            num -= held_b > 0 ? hi : lo;
        } else {
            num -= base - k_u * u_s;
            den += k_u;
        }
        for (i = 0; i < 2; i++) {
            float g, a, q, c1;
            if (!tw || !(tw[i].k > 0)) continue;
            g = tw[i].k * tw[i].n_axis * tw[i].r;
            if (held[i]) {
                num -= g * (held[i] > 0 ? tw[i].cap : -tw[i].cap);
                continue;
            }
            a = tw[i].du * tw[i].n_axis;
            q = 1.0f + tw[i].relax * dt;
            c1 = g * (1.0f + tw[i].damp / dt);
            num -= c1 * (p->psi[i] + tw[i].body * dt - a * p->u_r) / q - g * tw[i].damp * p->psi[i] / dt;
            den += c1 * a / q;
        }
        x = den > 0 ? num / den : u;
        for (i = 0; i < 2; i++) {
            if (!tw || !(tw[i].k > 0) || held[i]) continue;
            psi_new[i] = (p->psi[i] + tw[i].du * tw[i].n_axis * (x - p->u_r) + tw[i].body * dt) / (1.0f + tw[i].relax * dt);
            if (psi_new[i] > tw[i].cap || psi_new[i] < -tw[i].cap) {
                held[i] = psi_new[i] > 0 ? 1 : -1;
                again = 1;
            }
        }
        if (!held_b) {
            float b = base + k_u * (x - u_s);
            if (b > hi) held_b = 1, again = 1;
            else if (b < lo) held_b = -1, again = 1;
        }
        if (!again) break;
    }
    p->tr.held = (float)held_b;
    for (i = 0; i < 2; i++) {
        if (!tw || !(tw[i].k > 0)) p->psi[i] = 0;
        else if (held[i]) p->psi[i] = held[i] > 0 ? tw[i].cap : -tw[i].cap;
        else p->psi[i] = psi_new[i];
    }
    {
        float T = p->k_c * (u - x) + p->d_c * (rate - (x - p->u_r) / dt);
        p->u_r = x;
        return T;
    }
}

void ffbp_scale(FfbPlayer *p, float full, float strength) {
    p->strength = strength > 0 && strength <= 1.0f ? strength : 1.0f;
    p->full = full > 0 ? full : 1.0f;
    p->range = p->full / p->strength;
    if (p->ref > 0 && 2.0f * p->ref < p->range) p->range = 2.0f * p->ref;
}

/* The thread's friction's slope at rest: a quarter of the coupling's damping. A dry friction played a delay late pushes
   as a negative damping would; the coupling's own damping is made for the whole wheel, and a wheel with play in its
   gears or its quick release moves its motor alone within it, about four times lighter (the entry wheels of the
   harness: 0.012 of 0.047 kg m^2): a quarter keeps the motor alone within the loop's margin. */
#define FFBP_FRIC_SLOPE 0.25f
void ffbp_friction(FfbPlayer *p, float coef) {
    /* smooth over the speed where its slope, coef / v, is FFBP_FRIC_SLOPE of the coupling's damping in levels */
    float G, D;
    p->fric_on = coef > 0;
    p->fric_level = coef;
    {
        float per = p->full > 0 ? p->strength / p->full : 0.0f, half = p->half_dev > 0 ? p->half_dev : 2.35619449f;
        G = per * fabsf(p->out_gain) * p->accel / half;
        D = G > 0 && p->tau > 0 ? FFBP_CPL_D * sqrtf(loop_k(p)) / (G * p->tau) * per : 0.0f;
    }
    p->fric_v = D > 0 ? coef / (FFBP_FRIC_SLOPE * D) : 0.5f;
    if (p->fric_v < 0.01f) p->fric_v = 0.01f;
}

void ffbp_damping(FfbPlayer *p, float coef, float share) {
    float full = p->range, g = fabsf(p->out_gain);
    p->damping = coef * share * (g > 0 ? full / g : full);
}

void ffbp_band(FfbPlayer *p, float hop) {
    if (hop != p->band) {
        memset(p->zk, 0, sizeof(p->zk));
        memset(p->zc, 0, sizeof(p->zc));
        p->have_band = 0;
    }
    p->band = hop > 0 ? hop : 0;
}

void ffbp_push(FfbPlayer *p, const FfbTorque *tq, double t) {
    FfbSample *e = &p->s[p->head++ % FFBP_RING];
    /* the steps' stiffness and damping through the low-pass their torque, command and rate went through (ffbm_step, at
       the car's front wheels' vertical mode): the tangent and its point in the same band (30 November 2026: before, a raw
       stiffness on a filtered point; in a grip coming back it rose by 1,000 N m a command within 60 ms, step to step) */
    double d = p->have_band ? t - p->t_band : 0.0;
    float dt = d > 0 && d < 0.1 ? (float)d : 1.0f / 360.0f;
    p->t_band = t;
    p->have_band = 1;
    e->t = t;
    e->total = tq->felt;
    e->base = tq->base;
    e->u = tq->u_f;
    e->k_u = lowpass(p->band, p->zk, tq->stiff_u, dt);
    e->rate = tq->rate_f;
    e->c_u = lowpass(p->band, p->zc, tq->stiff_rate, dt);
    e->speed = tq->speed;
    e->assist_lost = tq->assist_lost;
    e->tw[0] = tq->tw[0];
    e->tw[1] = tq->tw[1];
}

void ffbp_ingested(FfbPlayer *p, float iv) {
    float d;
    if (iv > 0.25f) iv = 0.25f;
    if (!(iv > 0)) return;
    p->iv_mean += 0.1f * (iv - p->iv_mean);
    d = fabsf(iv - p->iv_mean);
    p->iv_dev += 0.1f * (d - p->iv_dev);
    p->depth = clampf(p->iv_mean + 2.0f * p->iv_dev, 1.0f / 360.0f, 0.1f);
}

float ffbp_tick(FfbPlayer *p, double dt, int have_u, float u_live) {
    unsigned n = p->head < FFBP_RING ? p->head : FFBP_RING, first = p->head - n, c;
    float total = 0, base = 0, u = 0, k_u = 0, ur = 0, c_u = 0, speed = 0, lost = 0, T, y, out;
    const FfbSample *at = 0;
    if (dt > 0.1) dt = 0.1;
    if (p->head) {
        double newest = p->s[(p->head - 1) % FFBP_RING].t, depth = newest - p->tp;
        if (!p->synced || depth < -0.5 || depth > 1.0) {
            p->tp = newest - p->depth;
            p->synced = 1;
        } else {
            double r = (depth - p->depth) / (4.0 * p->depth);
            p->tp += dt * (1.0 + (r > 0.25 ? 0.25 : r < -0.25 ? -0.25 : r));
        }
        if (p->tp > newest) p->tp = newest;
        p->lag = (float)(newest - p->tp);
        /* the two steps around the playback's clock */
        c = p->cur;
        if (c < first || c >= p->head) c = first;
        while (c + 1 < p->head && p->s[(c + 1) % FFBP_RING].t <= p->tp) c++;
        while (c > first && p->s[c % FFBP_RING].t > p->tp) c--;
        p->cur = c;
        at = &p->s[c % FFBP_RING];
        total = at->total;
        base = at->base;
        u = at->u;
        k_u = at->k_u;
        ur = at->rate;
        c_u = at->c_u;
        speed = at->speed;
        lost = at->assist_lost;
        if (c + 1 < p->head) {
            const FfbSample *nx = &p->s[(c + 1) % FFBP_RING];
            double a = nx->t > at->t ? (p->tp - at->t) / (nx->t - at->t) : 1.0;
            float f = (float)(a < 0 ? 0 : a > 1 ? 1 : a);
            total += f * (nx->total - total);
            base += f * (nx->base - base);
            u += f * (nx->u - u);
            k_u += f * (nx->k_u - k_u);
            ur += f * (nx->rate - ur);
            c_u += f * (nx->c_u - c_u);
            lost += f * (nx->assist_lost - lost);
        }
    }
    p->tr.lag = p->lag;
    p->tr.car = total, p->tr.base = base, p->tr.u_step = u, p->tr.k_u = k_u, p->tr.c_u = c_u, p->tr.speed = speed;
    p->tr.u_live = have_u ? u_live : 0.0f;
    p->tr.coupling = p->tr.damping = p->tr.friction = p->tr.held = 0;
    if (p->live && have_u) {
        /* the loop closed at the tick: the steps' base, their stiffness over the wheel's move since they read it, the
           patches twisted by the wheel's own rate, the column's damping; the wheel read through the rate's filter its
           axis's noise asks (ffbm_rate_filter: nothing triggers on the noise), the loop made for that delay too */
        FfbWheelCalState *w = &p->wcs;
        float rate, a, uf_prev;
        FfbTwist tw_cap[2];
        const FfbTwist *tw_use = at ? at->tw : 0;
        if (!p->rule0 && p->have_prev && dt > 0) {
            /* a reading no motion makes is the wheel read anew, not a move (30 November 2026, the PXN tester's: after the
               effects were made again, the axis read at its centre for 0.1 s, then at 0.78 of a command within a tick:
               the coupling's damper and the patches' made 1,400 N m of it): past the speed the wheel's own motor would
               give it over its whole rotation from rest, sqrt(2 A 2 half) (A its acceleration at full force, the whole
               level; a hand on the rim is slower), the loop starts again there, as a wheel read again after a loss */
            float half = p->half_dev > 0 ? p->half_dev : 2.35619449f, vmax = sqrtf(4.0f * p->accel * half);
            if (fabsf(u_live - p->u_prev) * half > vmax * (float)dt) p->have_prev = 0, p->have_r = 0, w->have_f = 0;
        }
        if (!p->rule0) {
            noise_read(p, u_live, (float)dt);
            if (w->noise_for > 0 && fabsf(w->noise - w->noise_for) > 0.1f * w->noise_for) target_delay(p, 0.0025f);
        }
        a = p->rule0 ? 1.0f : dt > 0 ? (float)dt / (w->t_rate + (float)dt) : 1.0f;
        if (!w->have_f || !p->have_prev) {
            w->u_f = u_live;
            w->ue_f = p->u_ext;
            w->ue_prev = p->u_ext;
            w->have_f = 1;
        }
        uf_prev = w->u_f;
        w->u_f += a * (u_live - w->u_f);
        w->ue_f += a * (p->u_ext - w->ue_f);
        rate = p->have_prev && dt > 0 ? (float)((w->u_f - uf_prev) / dt) : 0.0f;
        p->u_rate = rate;
        coupling(p);
        p->ps_scale = power_scale(p, total, speed, lost);
        if (at && p->still_share > 0 && p->full > 0) {
            /* the parking effort's cap: the patches' sliding moments through the rack (car N m) at most the share of the
               range the calibration chose; their twists' caps scaled down alike (a spring, then the slide, lower) */
            float slide = 0, allow = p->still_share * p->full / ((p->strength > 0 ? p->strength : 1.0f) * (fabsf(p->out_gain) > 0 ? fabsf(p->out_gain) : 1.0f));
            int i;
            for (i = 0; i < 2; i++) slide += fabsf(at->tw[i].k * at->tw[i].cap * at->tw[i].n_axis * at->tw[i].r);
            if (slide > allow) {
                float f = allow / slide;
                for (i = 0; i < 2; i++) {
                    tw_cap[i] = at->tw[i];
                    tw_cap[i].cap *= f;
                }
                tw_use = tw_cap;
            }
        }
        if (p->k_c > 0 && p->d_c > 0) {
            p->tr.coupling = coupled(p, tw_use, base, u, k_u, ur, c_u, w->u_f, rate, (float)dt, p->ps_scale);
            p->tr.damping = p->damping * rate;
            T = p->tr.damping + p->tr.coupling;
        } else {
            /* no level to make the coupling from: the car on the wheel itself, the stiffness's lag given back */
            int i;
            float car = base + k_u * (w->u_f - u) + c_u * (rate - ur) + (k_u > 0 ? k_u * p->tau : 0.0f) * rate;
            for (i = 0; i < 2; i++) {
                if (!at || !(at->tw[i].k > 0)) {
                    p->psi[i] = 0;
                    continue;
                }
                car -= twist_step(&at->tw[i], rate * at->tw[i].du * at->tw[i].n_axis + at->tw[i].body, (float)dt, &p->psi[i]) * at->tw[i].n_axis *
                       at->tw[i].r;
            }
            T = p->ps_scale * car + p->damping * rate;
            p->tr.coupling = p->ps_scale * car;
            p->tr.damping = p->damping * rate;
            p->u_r = w->u_f;
        }
        {
            /* the level's noise from the axis's: the coupling's and the column's damping on the rate's, the coupling's
               spring on the position's; the dead zone is filled over three times it */
            float per = p->full > 0 ? fabsf(p->out_gain) * (p->strength > 0 ? p->strength : 1.0f) / p->full : 0.0f;
            float sr = rate_noise(w->noise, w->t_rate, (float)dt), su = w->noise * sqrtf(a / (2.0f - a)), D = p->d_c + p->damping;
            w->ramp = 3.0f * per * sqrtf(D * D * sr * sr + p->k_c * p->k_c * su * su);
        }
        p->u_prev = u_live;
        p->have_prev = 1;
        p->tr.u_f = w->u_f, p->tr.u_ext = p->u_ext, p->tr.rate = rate;
    } else {
        p->ps_scale = power_scale(p, total, speed, lost);
        T = p->ps_scale * total;
        p->tr.coupling = T;
        p->tr.u_f = p->tr.u_ext = p->tr.rate = 0;
        p->have_prev = 0;
        p->have_r = 0;
        p->wcs.have_f = 0;
    }
    p->torque = T;
    if (p->fric_on && p->live && have_u) {
        /* the column's dry friction, smooth over fric_v (the loop's stability: its slope there no more than the
           coupling's own damping), against the filtered rate */
        float lv = p->fric_level * tanh_f(p->u_rate / p->fric_v);
        p->tr.friction = lv * (p->full > 0 ? p->full / ((p->strength > 0 ? p->strength : 1.0f) * (fabsf(p->out_gain) > 0 ? fabsf(p->out_gain) : 1.0f)) : 0.0f);
        T += p->tr.friction;
    }
    p->tr.k_c = p->k_c, p->tr.d_c = p->d_c, p->tr.u_r = p->u_r, p->tr.ps = p->ps_scale, p->tr.torque = T;
    y = p->sign * (p->strength > 0 ? p->strength : 1.0f) * ffbm_level(T, p->full, p->out_gain, &p->clip);
    p->tr.level = y, p->tr.clip = p->clip;
    if (p->gain < p->target) p->gain = p->gain + (float)dt / 0.1f > p->target ? p->target : p->gain + (float)dt / 0.1f;
    else if (p->gain > p->target) p->gain = p->gain - (float)dt / 0.1f < p->target ? p->target : p->gain - (float)dt / 0.1f;
    out = p->gain * y + p->mimic;
    /* the soft stop at the car's rotation: past the full command, a spring towards the inside and a damper on the
       wheel's own rate there, both ways (the way back damped too: no rebound); the position through the rate's filter */
    p->stop_level = 0;
    if (p->stop_on && p->ext) {
        float ue = p->live && have_u ? p->wcs.ue_f : p->u_ext;
        float e = ue > 1.0f ? ue - 1.0f : ue < -1.0f ? ue + 1.0f : 0.0f, er = p->have_ext && dt > 0 ? (float)((ue - p->ext_prev) / dt) : 0.0f, s;
        p->ext_prev = ue;
        p->have_ext = 1;
        if (e != 0) {
            s = p->stop_k * e + p->stop_d * er;
            s = s > 1.0f ? 1.0f : s < -1.0f ? -1.0f : s;
            p->stop_level = p->sign * p->gain * s;
            out += p->stop_level;
        }
    } else {
        p->have_ext = 0;
    }
    /* the game's gain (FFB Gain, its force slider) on every force of the game, carried by the level: the device's own
       gain is at full (ffb.c), so that the slider acts alike on any firmware (30 November 2026: before, the device's
       gain carried it and the wheel's own corrections below were divided by it; on a firmware that takes DirectInput's
       gain and does nothing with it, the PXN tester's, the dead zone's fill reached half the wheel's force at 2 % and
       the wheel swung and knocked, harder at 2 % than at 100 %) */
    p->tr.fade = p->gain, p->tr.mimic = p->mimic, p->tr.stop = p->stop_level;
    {
        float g = p->dev_gain > 0 && p->dev_gain < 1.0f ? p->dev_gain : 1.0f;
        out *= g;
        p->tr.scaled = out;
    }
    /* its software's effects taken off (FfbWheelCal: the calibration's, its software left as it is): its centring spring
       cancelled and the part of its damping past the column's taken off, on the axis's filtered position and rate, whole
       whatever FFB Gain (they are its own, not the game's) but within half the slider's share of the wheel's force (as
       before, when the device's gain scaled it), faded with the force */
    p->comp_level = 0;
    if (!p->rule0 && p->live && have_u && (p->wcs.c.sw_spring > 0 || p->wcs.c.damp_comp > 0)) {
        FfbWheelCalState *w = &p->wcs;
        float sc = w->scale > 0 ? w->scale : 1.0f, ua = w->ue_f / sc, ra = dt > 0 ? (float)((w->ue_f - w->ue_prev) / dt) / sc : 0.0f, c;
        float g = p->dev_gain > 0 && p->dev_gain < 1.0f ? p->dev_gain : 1.0f;
        c = -(w->c.sw_spring * ua + w->c.damp_comp * ra);
        /* at most half the slider's share of the wheel's force */
        c = clampf(c, -0.5f * g, 0.5f * g);
        p->comp_level = p->sign * p->gain * c;
        out += p->comp_level;
    }
    p->tr.comp = p->comp_level;
    p->tr.ramp = p->wcs.ramp, p->tr.noise = p->wcs.noise;
    p->wcs.ue_prev = p->wcs.ue_f;
    /* the wheel brought to the target response: its own filter's lead and its resonance's cut, then its static curve
       inverted and its dead zone filled (ffbp_target) */
    if (p->rule0) {
        /* the rule of 29 November 2026 (the comparisons): the minimum force on the car's level alone, nothing else */
        float g = p->dev_gain > 0 && p->dev_gain < 1.0f ? p->dev_gain : 1.0f;
        out = ffbm_min_force(p->gain * y, p->min_force) + p->mimic + p->stop_level;
        out = g * (out > 1.0f ? 1.0f : out < -1.0f ? -1.0f : out);
        p->tr.shaped = p->tr.capped = p->tr.out = out;
        return out;
    }
    out = target_dynamic(&p->wcs, out, (float)dt);
    p->tr.shaped = out;
    {
        /* its dead zone and its curve on the level sent, which is the force asked of its drive (the game's gain in it):
           what the PID's rule gave its drive before, when the device's gain carried the slider and the level was made
           for it (its curve inverted on the force asked, the fill of its dead zone the slider's share of its whole, half
           the slider's force at most; the fill's width the level's noise at the game's full force), now whatever its
           firmware does with a gain. A dead zone past half the slider's force (30 November 2026: the PXN tester's
           minimum force at 29 % on a direct drive, his slider at 10 %) is held there, as before, and is then no longer
           its drive's own (a drive with that dead zone would get nothing of the game's force at that slider either way):
           its fill grows with the force it fills (its width its own size: the force near the centre at most doubled)
           instead of a step of the slider's whole force at each crossing of the centre, which knocked */
        FfbWheelCal c = p->wcs.c;
        float g = p->dev_gain > 0 && p->dev_gain < 1.0f ? p->dev_gain : 1.0f, cap = (p->strength > 0 && p->strength < 1.0f ? p->strength : 1.0f) * g,
              ramp = p->wcs.ramp > 0.001f ? p->wcs.ramp : 0.001f;
        if (!(c.dead > 0)) c.dead = p->min_force;
        if (c.dead > 0.5f * g) {
            c.dead = 0.5f * g;
            if (ramp < 0.5f) ramp = 0.5f;
        }
        out = out > cap ? cap : out < -cap ? -cap : out;
        p->tr.capped = out;
        if (g < 1.0f && (c.curve[0] > 0 || c.curve[4] > 0)) {
            FfbWheelCal cc = c;
            cc.dead = 0;
            out = ffbm_linearise(out, &cc, 0.001f);
            if (c.dead > 0) out = g * ffbm_linearise(out / g, &(FfbWheelCal){.dead = c.dead / g}, ramp);
        } else {
            if (g < 1.0f && c.dead > 0) c.dead /= g;
            out = g * ffbm_linearise(out / g, &c, ramp);
        }
    }
    out = out > 1.0f ? 1.0f : out < -1.0f ? -1.0f : out;
    p->tr.out = out;
    return out;
}

