/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netrpwin.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* ---- bytes ---- */

typedef struct Wb {
    uint8_t *p;
    size_t n, cap;
    int bad;
} Wb;

static void wb_bytes(Wb *w, const void *in, size_t k) {
    if (w->bad || w->n + k > w->cap) {
        w->bad = 1;
        return;
    }
    memcpy(w->p + w->n, in, k);
    w->n += k;
}

static void wb_u8(Wb *w, unsigned v) {
    uint8_t b = (uint8_t)v;
    wb_bytes(w, &b, 1);
}

static void wb_u16(Wb *w, unsigned v) {
    uint8_t b[2] = {(uint8_t)v, (uint8_t)(v >> 8)};
    wb_bytes(w, b, 2);
}

static void wb_u32(Wb *w, uint32_t v) {
    uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
    wb_bytes(w, b, 4);
}

static void wb_u64(Wb *w, uint64_t v) {
    wb_u32(w, (uint32_t)v);
    wb_u32(w, (uint32_t)(v >> 32));
}

static void wb_i32(Wb *w, int v) {
    wb_u32(w, (uint32_t)v);
}

static void wb_f32(Wb *w, float v) {
    uint32_t u;
    memcpy(&u, &v, 4);
    wb_u32(w, u);
}

static void wb_f64(Wb *w, double v) {
    uint64_t u;
    memcpy(&u, &v, 8);
    wb_u64(w, u);
}

typedef struct Rb {
    const uint8_t *p;
    size_t n, at;
    int bad;
} Rb;

static const uint8_t *rb_take(Rb *r, size_t k) {
    const uint8_t *q;
    if (r->bad || k > r->n - r->at) {
        r->bad = 1;
        return 0;
    }
    q = r->p + r->at;
    r->at += k;
    return q;
}

static unsigned rb_u8(Rb *r) {
    const uint8_t *q = rb_take(r, 1);
    return q ? q[0] : 0;
}

static unsigned rb_u16(Rb *r) {
    const uint8_t *q = rb_take(r, 2);
    return q ? (unsigned)q[0] | (unsigned)q[1] << 8 : 0;
}

static uint32_t rb_u32(Rb *r) {
    const uint8_t *q = rb_take(r, 4);
    return q ? (uint32_t)q[0] | (uint32_t)q[1] << 8 | (uint32_t)q[2] << 16 | (uint32_t)q[3] << 24 : 0;
}

static uint64_t rb_u64(Rb *r) {
    uint64_t lo = rb_u32(r);
    return lo | (uint64_t)rb_u32(r) << 32;
}

static int rb_i32(Rb *r) {
    return (int)(int32_t)rb_u32(r);
}

static float rb_f32(Rb *r) {
    uint32_t u = rb_u32(r);
    float v;
    memcpy(&v, &u, 4);
    return v;
}

static double rb_f64(Rb *r) {
    uint64_t u = rb_u64(r);
    double v;
    memcpy(&v, &u, 8);
    return v;
}

/* ---- bounds ---- */

/* A number a session gives: finite and within lim. */
static int fin(double v, double lim) {
    return v >= -lim && v <= lim;
}

static int fins(const float *v, int n, double lim) {
    int k;
    for (k = 0; k < n; k++) {
        if (!fin(v[k], lim)) return 0;
    }
    return 1;
}

static int flag(int v) {
    return v == 0 || v == 1;
}

int rpw_env_ok(const PhysRpEnv *e) {
    const PhysWeather *x = &e->wx;
    const PhysAidCtx *c = &e->ctx;
    if (!fin(x->air, 200) || !fin(x->track, 200) || !fin(x->rain, 10) || !fin(x->wet_on, 10) || !fin(x->wet_off, 10) ||
        !fins(x->lat, PHYS_WET_LAT, 10))
        return 0;
    if (c->pit_state < 0 || c->pit_state > 4 || !flag(c->stall_ok) || !flag(c->garage_ok) || !flag(c->finished) ||
        !flag(c->start_hold) || !flag(c->arcade_hold) || !flag(c->crew_hold) || !flag(c->exit_red) || c->exit_n < 0 ||
        c->exit_n > 2)
        return 0;
    if (!fins(c->stall, 3, 1e7) || !fins(c->stall_dir, 3, 10) || !fins(c->ref_q, 2, 1e4) || !fins(c->garage, 3, 1e7) ||
        !fin(c->garage_depth, 1e4) || !fins(&c->exit_obj[0][0], 6, 1e7) || !fins(c->line_dir, 3, 10))
        return 0;
    if (!fin(e->pit_speed, 1e4) || !fins(&e->wake[0][0], 6, 1e4) || !fin(e->fail_scale, 1e6) || !fin(e->dent_clock, 1e7) ||
        !fin(e->pass_fz, 1e3))
        return 0;
    if (!flag(e->limiter_on) || !flag(e->pit_lane) || !flag(e->wake_on) || !flag(e->starter_bound) || !flag(e->water_surface) || e->pass_grid < -1 ||
        e->pass_grid > (1 << 20) || e->grid_key < -1 || e->grid_key > (1 << 20))
        return 0;
    return 1;
}

static int pass_ok(const RpwPass *s) {
    return fin(s->steer, 10) && fin(s->throttle, 10) && fin(s->brake, 10) && fin(s->handbrake, 10) && fin(s->clutch, 10) &&
           flag(s->shift_up) && flag(s->shift_down) && flag(s->neutral) && flag(s->tc_override) && flag(s->launch) &&
           flag(s->direct_on) && flag(s->neutral_bound) && flag(s->alt_neutral) && flag(s->pad_column) && s->direct >= -1 &&
           s->direct <= PHYS_GEARS_MAX;
}

/* ---- the environment and the steps ---- */

static void wb_env(Wb *w, const PhysRpEnv *e) {
    const PhysAidCtx *c = &e->ctx;
    int k;
    wb_f32(w, e->wx.air);
    wb_f32(w, e->wx.track);
    wb_f32(w, e->wx.rain);
    wb_f32(w, e->wx.wet_on);
    wb_f32(w, e->wx.wet_off);
    for (k = 0; k < PHYS_WET_LAT; k++) wb_f32(w, e->wx.lat[k]);
    wb_i32(w, c->pit_state);
    wb_i32(w, c->stall_ok);
    for (k = 0; k < 3; k++) wb_f32(w, c->stall[k]);
    for (k = 0; k < 3; k++) wb_f32(w, c->stall_dir[k]);
    for (k = 0; k < 2; k++) wb_f32(w, c->ref_q[k]);
    wb_i32(w, c->garage_ok);
    for (k = 0; k < 3; k++) wb_f32(w, c->garage[k]);
    wb_f32(w, c->garage_depth);
    wb_i32(w, c->finished);
    wb_i32(w, c->start_hold);
    wb_i32(w, c->arcade_hold);
    wb_i32(w, c->crew_hold);
    wb_i32(w, c->exit_red);
    wb_i32(w, c->exit_n);
    for (k = 0; k < 6; k++) wb_f32(w, (&c->exit_obj[0][0])[k]);
    for (k = 0; k < 3; k++) wb_f32(w, c->line_dir[k]);
    wb_f32(w, e->pit_speed);
    for (k = 0; k < 6; k++) wb_f32(w, (&e->wake[0][0])[k]);
    wb_f32(w, e->fail_scale);
    wb_f32(w, e->dent_clock);
    wb_f32(w, e->pass_fz);
    wb_i32(w, e->limiter_on);
    wb_i32(w, e->pit_lane);
    wb_i32(w, e->wake_on);
    wb_i32(w, e->pass_grid);
    wb_i32(w, e->grid_key);
    wb_i32(w, e->starter_bound);
    wb_i32(w, e->water_surface);
}

static void rb_env(Rb *r, PhysRpEnv *e) {
    PhysAidCtx *c = &e->ctx;
    int k;
    memset(e, 0, sizeof(*e));
    e->wx.air = rb_f32(r);
    e->wx.track = rb_f32(r);
    e->wx.rain = rb_f32(r);
    e->wx.wet_on = rb_f32(r);
    e->wx.wet_off = rb_f32(r);
    for (k = 0; k < PHYS_WET_LAT; k++) e->wx.lat[k] = rb_f32(r);
    c->pit_state = rb_i32(r);
    c->stall_ok = rb_i32(r);
    for (k = 0; k < 3; k++) c->stall[k] = rb_f32(r);
    for (k = 0; k < 3; k++) c->stall_dir[k] = rb_f32(r);
    for (k = 0; k < 2; k++) c->ref_q[k] = rb_f32(r);
    c->garage_ok = rb_i32(r);
    for (k = 0; k < 3; k++) c->garage[k] = rb_f32(r);
    c->garage_depth = rb_f32(r);
    c->finished = rb_i32(r);
    c->start_hold = rb_i32(r);
    c->arcade_hold = rb_i32(r);
    c->crew_hold = rb_i32(r);
    c->exit_red = rb_i32(r);
    c->exit_n = rb_i32(r);
    for (k = 0; k < 6; k++) (&c->exit_obj[0][0])[k] = rb_f32(r);
    for (k = 0; k < 3; k++) c->line_dir[k] = rb_f32(r);
    e->pit_speed = rb_f32(r);
    for (k = 0; k < 6; k++) (&e->wake[0][0])[k] = rb_f32(r);
    e->fail_scale = rb_f32(r);
    e->dent_clock = rb_f32(r);
    e->pass_fz = rb_f32(r);
    e->limiter_on = rb_i32(r);
    e->pit_lane = rb_i32(r);
    e->wake_on = rb_i32(r);
    e->pass_grid = rb_i32(r);
    e->grid_key = rb_i32(r);
    e->starter_bound = rb_i32(r);
    e->water_surface = rb_i32(r);
}

static void wb_pass(Wb *w, const RpwPass *s) {
    wb_f32(w, s->steer);
    wb_f32(w, s->throttle);
    wb_f32(w, s->brake);
    wb_f32(w, s->handbrake);
    wb_f32(w, s->clutch);
    wb_u8(w, s->shift_up);
    wb_u8(w, s->shift_down);
    wb_u8(w, s->neutral);
    wb_u8(w, s->tc_override);
    wb_u8(w, s->launch);
    wb_u8(w, s->direct_on);
    wb_u8(w, s->neutral_bound);
    wb_u8(w, s->alt_neutral);
    wb_u8(w, s->pad_column);
    wb_u8(w, (uint8_t)s->direct);
}

static void rb_pass(Rb *r, RpwPass *s) {
    s->steer = rb_f32(r);
    s->throttle = rb_f32(r);
    s->brake = rb_f32(r);
    s->handbrake = rb_f32(r);
    s->clutch = rb_f32(r);
    s->shift_up = (uint8_t)rb_u8(r);
    s->shift_down = (uint8_t)rb_u8(r);
    s->neutral = (uint8_t)rb_u8(r);
    s->tc_override = (uint8_t)rb_u8(r);
    s->launch = (uint8_t)rb_u8(r);
    s->direct_on = (uint8_t)rb_u8(r);
    s->neutral_bound = (uint8_t)rb_u8(r);
    s->alt_neutral = (uint8_t)rb_u8(r);
    s->pad_column = (uint8_t)rb_u8(r);
    s->direct = (int8_t)rb_u8(r);
}

void rpw_pass_from(RpwPass *o, const PhysInput *in) {
    o->steer = in->steer;
    o->throttle = in->throttle;
    o->brake = in->brake;
    o->handbrake = in->handbrake;
    o->clutch = in->clutch;
    o->shift_up = in->shift_up;
    o->shift_down = in->shift_down;
    o->neutral = in->neutral;
    o->tc_override = in->tc_override;
    o->launch = in->launch;
    o->direct_on = in->direct_on;
    o->neutral_bound = in->neutral_bound;
    o->alt_neutral = in->alt_neutral;
    o->pad_column = in->pad_column;
    o->direct = in->direct;
}

void rpw_pass_to(const RpwPass *r, PhysInput *out) {
    out->steer = r->steer;
    out->throttle = r->throttle;
    out->brake = r->brake;
    out->handbrake = r->handbrake;
    out->clutch = r->clutch;
    out->shift_up = r->shift_up;
    out->shift_down = r->shift_down;
    out->neutral = r->neutral;
    out->tc_override = r->tc_override;
    out->launch = r->launch;
    out->direct_on = r->direct_on;
    out->neutral_bound = r->neutral_bound;
    out->alt_neutral = r->alt_neutral;
    out->pad_column = r->pad_column;
    out->direct = r->direct;
}

/* A call's steps by its time step, as phys_step counts them. */
static int passes_of(float dt) {
    int n = (int)(dt * 360.0f + 0.5f);
    return n < 1 ? 1 : n;
}

/* ---- the window ---- */

size_t rpw_write(const RpWindow *w, uint8_t *out, size_t cap) {
    Wb b;
    int i, k;
    memset(&b, 0, sizeof(b));
    b.p = out;
    b.cap = cap;
    wb_u32(&b, RPW_MAGIC);
    wb_u64(&b, w->sig);
    wb_u16(&b, (unsigned)w->nkeys);
    for (k = 0; k < w->nkeys; k++) wb_f32(&b, w->keys[k]);
    wb_u16(&b, (unsigned)w->nports);
    for (k = 0; k < w->nports; k++) wb_f32(&b, w->ports[k]);
    wb_u16(&b, (unsigned)w->nsettings);
    for (k = 0; k < w->nsettings; k++) wb_u16(&b, w->settings[k]);
    wb_u32(&b, (uint32_t)w->state_bytes);
    wb_bytes(&b, w->state, (size_t)w->state_bytes);
    wb_u16(&b, (unsigned)w->calls);
    for (i = 0; i < w->calls; i++) {
        const RpwCall *c = &w->call[i];
        int same = i > 0 && memcmp(&c->env, &w->call[i - 1].env, sizeof(c->env)) == 0;
        wb_f64(&b, c->clock1);
        wb_f32(&b, c->dt);
        wb_u8(&b, (uint8_t)c->shift);
        wb_u8(&b, (uint8_t)c->select_gear);
        wb_u8(&b, c->passes);
        /* bit 0: the environment of the call before; bit 1: a wake given inside the call follows */
        wb_u8(&b, (unsigned)same | (c->wake_mid ? 2u : 0u));
        if (!same) wb_env(&b, &c->env);
        if (c->wake_mid) {
            for (k = 0; k < 6; k++) wb_f32(&b, (&c->wake_end[0][0])[k]);
        }
        for (k = 0; k < c->passes && k < RPW_PASSES_MAX; k++) wb_pass(&b, &c->pass[k]);
    }
    wb_u64(&b, w->end_hash);
    for (k = 0; k < 3; k++) wb_f32(&b, w->end_pos[k]);
    return b.bad ? 0 : b.n;
}

void rpw_free(RpWindow *w) {
    free(w->state);
    free(w->call);
    w->state = 0;
    w->call = 0;
}

int rpw_read(const uint8_t *p, size_t n, RpWindow *w) {
    Rb r;
    int i, k;
    memset(w, 0, sizeof(*w));
    memset(&r, 0, sizeof(r));
    r.p = p;
    r.n = n;
    if (!p || n > RPW_RAW_MAX || rb_u32(&r) != RPW_MAGIC) return 0;
    w->sig = rb_u64(&r);
    w->nkeys = (int)rb_u16(&r);
    if (w->nkeys > RPW_KEYS_MAX) return 0;
    for (k = 0; k < w->nkeys; k++) {
        /* NaN: the player file lacks the key (its default taken) */
        w->keys[k] = rb_f32(&r);
        if (!fin(w->keys[k], 1e6) && !isnan(w->keys[k])) return 0;
    }
    w->nports = (int)rb_u16(&r);
    if (w->nports > RPW_PORTS_MAX) return 0;
    for (k = 0; k < w->nports; k++) {
        w->ports[k] = rb_f32(&r);
        if (!fin(w->ports[k], 1e6)) return 0;
    }
    w->nsettings = (int)rb_u16(&r);
    if (w->nsettings > RPW_SETTINGS_MAX) return 0;
    for (k = 0; k < w->nsettings; k++) w->settings[k] = (uint16_t)rb_u16(&r);
    w->state_bytes = (int)rb_u32(&r);
    if (r.bad || w->state_bytes < 1 || w->state_bytes > RPW_STATE_MAX) return 0;
    {
        const uint8_t *q = rb_take(&r, (size_t)w->state_bytes);
        if (!q) return 0;
        w->state = malloc((size_t)w->state_bytes);
        if (!w->state) return 0;
        memcpy(w->state, q, (size_t)w->state_bytes);
    }
    w->calls = (int)rb_u16(&r);
    if (r.bad || w->calls < RPW_CALLS_MIN || w->calls > RPW_CALLS_MAX) {
        rpw_free(w);
        return 0;
    }
    w->call = calloc((size_t)w->calls, sizeof(RpwCall));
    if (!w->call) {
        rpw_free(w);
        return 0;
    }
    for (i = 0; i < w->calls && !r.bad; i++) {
        RpwCall *c = &w->call[i];
        unsigned same, bits;
        c->clock1 = rb_f64(&r);
        c->dt = rb_f32(&r);
        c->shift = (int8_t)rb_u8(&r);
        c->select_gear = (int8_t)rb_u8(&r);
        c->passes = (uint8_t)rb_u8(&r);
        bits = rb_u8(&r);
        same = bits & 1u;
        if (r.bad || !(c->clock1 >= 0 && c->clock1 <= 4.0e6) || !(c->dt > 0 && c->dt <= 0.05f) || c->passes != passes_of(c->dt) ||
            c->passes > RPW_PASSES_MAX || c->shift < -1 || c->shift > 1 ||
            (c->select_gear != PHYS_NO_GEAR && (c->select_gear < -1 || c->select_gear > PHYS_GEARS_MAX)) || bits > 3 ||
            (same && i == 0))
            break;
        if (same) c->env = w->call[i - 1].env;
        else {
            rb_env(&r, &c->env);
            if (r.bad || !rpw_env_ok(&c->env)) break;
        }
        c->wake_mid = (uint8_t)(bits >> 1 & 1u);
        if (c->wake_mid) {
            for (k = 0; k < 6; k++) (&c->wake_end[0][0])[k] = rb_f32(&r);
            if (r.bad || !fins(&c->wake_end[0][0], 6, 1e4)) break;
        }
        for (k = 0; k < c->passes; k++) {
            rb_pass(&r, &c->pass[k]);
            if (r.bad || !pass_ok(&c->pass[k])) break;
        }
        if (k < c->passes) break;
    }
    if (i < w->calls) {
        rpw_free(w);
        return 0;
    }
    w->end_hash = rb_u64(&r);
    for (k = 0; k < 3; k++) w->end_pos[k] = rb_f32(&r);
    if (r.bad || r.at != n || !fins(w->end_pos, 3, 1e7)) {
        rpw_free(w);
        return 0;
    }
    return 1;
}
