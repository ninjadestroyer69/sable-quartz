/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netcheat.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* The bounds (port choices of the checks, docs/MULTIPLAYER.md "Cheating"; each one wide enough that an honest car is
   never past it, the margins measured in the trials of 3 December 2026 and logged at each session's end). */
#define SPEED_MULT 1.5f    /* the speed cap: 1.5 times the gearing's top speed, plus 10 m/s (slipstream, downhill, setup) */
#define SPEED_ADD 10.0f
#define SPEED_ANY 160.0f   /* the cap of a car whose top speed is unknown */
#define SPEED_RUN 5        /* states in a row past the cap, over SPEED_RUN_T at least (5 states at the game's fastest client
                              rate, 35 a second: the modern network's states closer together, ~MP Net Rate) */
#define SPEED_RUN_T 0.114
#define JUMP_DV 30.0f      /* a move's bound: (its largest speed + 30 m/s) x its time x 1.25 + 15 m */
#define JUMP_MULT 1.25f
#define JUMP_ADD 15.0f
#define W_SPAN 2.0         /* the motion's window, s of states each at most 0.35 s apart */
#define W_GAP 0.35
#define W_TOL 3.0f         /* its tolerance: 3 m + 6 % of its path (the stamps' jitter at both ends, the quantized speeds) */
#define W_TOL_PATH 0.06f
#define W_HIT_A 25.0f      /* a contact or a landing in the window (a speed change past 25 m/s2 + 4 m/s): not judged */
#define W_HIT_DV 4.0f
#define W_RUN 2            /* windows in a row past it */
#define AIR_H 25.0f        /* hovering: 25 m over the ground (or over none) without falling faster than 3 m/s, 3 s */
#define AIR_VY (-3.0f)
#define AIR_T 3.0
#define CLOCK_AHEAD 3.0f   /* stamped 3 s + its round trip ahead of the server's clock, for 5 s of the server's wall clock */
#define CLOCK_T 5.0
#define LINE_D 60.0f       /* the lap's line crossed 60 m + a quarter second of its speed from the line */
#define CUT_SHARE 0.7f     /* a lap whose states' path is under 70 % of the lap (no gap above 2 s in it) */
#define CUT_GAP 2.0f
#define LAPTIME_SHARE 0.6f /* a lap faster than 60 % of the lap at the speed cap */
#define REPORT_GAP 10.0    /* one report of a kind each 10 s of the session clock */

void netcheat_reset(NetCheatCar *c) {
    memset(c, 0, sizeof(*c));
}

static float len3(const float a[3]) {
    return sqrtf(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
}

static float dist3(const float a[3], const float b[3]) {
    float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return len3(d);
}

static float speed_cap(const NetCheatWorld *w) {
    return w->top > 1.0f ? SPEED_MULT * w->top + SPEED_ADD : SPEED_ANY;
}

static void worst(NetCheatCar *c, int kind, float value, float limit) {
    float r = limit > 0 ? value / limit : 0;
    if (r > c->worst[kind]) c->worst[kind] = r;
}

static int report(NetCheatCar *c, int kind, double t, float value, float limit, float span, NetCheatReport *out, int cap, int *n) {
    if (c->last[kind] > 0 && t - c->last[kind] < REPORT_GAP && t >= c->last[kind]) return 0;
    c->last[kind] = t > 0 ? t : 1e-9;
    if (*n >= cap) return 0;
    out[*n].kind = kind;
    out[*n].t = t;
    out[*n].value = value;
    out[*n].limit = limit;
    out[*n].span = span;
    (*n)++;
    return 1;
}

static void window_start(NetCheatCar *c, double t, const float p[3]) {
    c->w_on = 1;
    c->w_hit = 0;
    c->w_t0 = t;
    memcpy(c->w_p0, p, sizeof(c->w_p0));
    memset(c->w_s, 0, sizeof(c->w_s));
    c->w_path = 0;
}

static void ring_push(NetCheatCar *c, double t, const float p[3]) {
    c->r_t[c->r_head] = t;
    memcpy(c->r_p[c->r_head], p, sizeof(c->r_p[0]));
    c->r_head = (c->r_head + 1) % NETCHEAT_RING;
    if (c->r_n < NETCHEAT_RING) c->r_n++;
}

/* The position at t from the two states around it (at most 0.5 s apart), and the speed between them; 0 none. */
static int ring_at(const NetCheatCar *c, double t, float p[3], float *speed) {
    int k;
    for (k = 1; k < c->r_n; k++) {
        int b = (c->r_head - k + NETCHEAT_RING) % NETCHEAT_RING, a = (b - 1 + NETCHEAT_RING) % NETCHEAT_RING, i;
        double ta = c->r_t[a], tb = c->r_t[b];
        if (ta <= t && t <= tb) {
            float f;
            if (tb - ta > 0.5 || tb <= ta) return 0;
            f = (float)((t - ta) / (tb - ta));
            for (i = 0; i < 3; i++) p[i] = c->r_p[a][i] + (c->r_p[b][i] - c->r_p[a][i]) * f;
            *speed = dist3(c->r_p[b], c->r_p[a]) / (float)(tb - ta);
            return 1;
        }
        if (tb < t) return 0;
    }
    return 0;
}

/* The path of the states after t (the lap begun at t). */
static float ring_path_after(const NetCheatCar *c, double t) {
    float s = 0;
    int k;
    for (k = 1; k < c->r_n; k++) {
        int b = (c->r_head - k + NETCHEAT_RING) % NETCHEAT_RING, a = (b - 1 + NETCHEAT_RING) % NETCHEAT_RING;
        if (c->r_t[a] < t) break;
        s += dist3(c->r_p[b], c->r_p[a]);
    }
    return s;
}

void netcheat_cross(NetCheatCar *c, int line, double t) {
    if (!c->on || line < 0 || line > 2) return;
    if (c->x_n == NETCHEAT_XQ) {
        /* (more waiting than a lap has lines: the oldest judged without its positions) */
        memmove(c->x_t, c->x_t + 1, sizeof(c->x_t[0]) * (NETCHEAT_XQ - 1));
        memmove(c->x_line, c->x_line + 1, NETCHEAT_XQ - 1);
        c->x_n--;
    }
    c->x_t[c->x_n] = t;
    c->x_line[c->x_n] = (unsigned char)line;
    c->x_n++;
}

/* A crossing judged: the lap's line where the line is; the lap it ends, if it was watched whole from a line with
   sector 1 seen (the game's own rule of a lap, spec_commissaire 3), against the lap's length and the car's top speed. */
static void judge_cross(NetCheatCar *c, const NetCheatWorld *w, int line, double t, NetCheatReport *out, int cap, int *n) {
    float p[3], sp, al;
    if (line == 1) {
        c->s1 = 1;
        return;
    }
    if (line != 0) return;
    if (w->lap > 0 && w->along && ring_at(c, t, p, &sp) && w->along(w->ctx, p, &c->hint, &al)) {
        float d = al < w->lap - al ? al : w->lap - al, lim = LINE_D + 0.25f * sp;
        if (d < 0) d = 0;
        worst(c, NETCHEAT_LINE, d, lim);
        if (d > lim) report(c, NETCHEAT_LINE, t, d, lim, 0, out, cap, n);
    }
    if (c->lap_on && c->s1 && w->lap > 0 && t > c->lap_t0) {
        float lt = (float)(t - c->lap_t0), cutlim = CUT_SHARE * w->lap, tmin = LAPTIME_SHARE * w->lap / speed_cap(w);
        if (c->lap_gap <= CUT_GAP) {
            worst(c, NETCHEAT_CUT, cutlim, c->lap_path > 1.0f ? c->lap_path : 1.0f);
            if (c->lap_path < cutlim) report(c, NETCHEAT_CUT, t, c->lap_path, w->lap, lt, out, cap, n);
        }
        worst(c, NETCHEAT_LAPTIME, tmin, lt);
        if (lt < tmin) report(c, NETCHEAT_LAPTIME, t, lt, tmin, lt, out, cap, n);
    }
    c->lap_on = 1;
    c->s1 = 0;
    c->lap_t0 = t;
    c->lap_path = ring_path_after(c, t);
    c->lap_gap = 0;
}

int netcheat_state(NetCheatCar *c, const NetCheatWorld *w, double wall, double now, double stamp, const float p[3], const float v[3],
                   unsigned flags, NetCheatReport *out, int cap, int *moved) {
    int n = 0, k;
    double dt, dwall, span;
    float d, vref, allowed, vcap = speed_cap(w);
    if (moved) *moved = 0;
    /* (numbers no car has: reported, never kept, so that nothing after them is judged from them) */
    for (k = 0; k < 3; k++) {
        if (!(fabsf(p[k]) < 1.0e6f) || !(fabsf(v[k]) < 1.0e4f)) {
            report(c, NETCHEAT_BAD, isfinite(stamp) ? stamp : c->ts, 0, 0, 0, out, cap, &n);
            return n;
        }
    }
    if (!isfinite(stamp) || !isfinite(now) || !isfinite(wall)) return 0;
    if (!c->on) {
        netcheat_reset(c);
        c->on = 1;
        c->ts = stamp;
        c->wall = wall;
        memcpy(c->p, p, sizeof(c->p));
        memcpy(c->v, v, sizeof(c->v));
        window_start(c, stamp, p);
        ring_push(c, stamp, p);
        return 0;
    }
    /* (an older or the same state: the network's order, not judged) */
    if (!(stamp > c->ts)) return 0;
    /* Its clock: a state is sampled before it arrives, so its stamp is behind the server's clock by the line's delay,
       within the clocks' agreement (its round trip). */
    {
        float ahead = (float)(stamp - now), lim = CLOCK_AHEAD + w->rtt;
        worst(c, NETCHEAT_CLOCK, ahead, lim);
        if (ahead > lim) {
            if (!c->ahead) {
                c->ahead = 1;
                c->ahead_w0 = wall;
            } else if (wall - c->ahead_w0 >= CLOCK_T) {
                if (report(c, NETCHEAT_CLOCK, stamp, ahead, lim, (float)(wall - c->ahead_w0), out, cap, &n)) c->ahead_w0 = wall;
            }
        } else {
            c->ahead = 0;
        }
    }
    dt = stamp - c->ts;
    dwall = wall - c->wall;
    span = dt > dwall ? dt : dwall;
    if (span < 0.02) span = 0.02;
    d = dist3(p, c->p);
    /* A move: at most what its larger speed (bounded by the cap) and 30 m/s more allow over its time. */
    vref = len3(v) > len3(c->v) ? len3(v) : len3(c->v);
    if (vref > vcap) vref = vcap;
    allowed = (vref + JUMP_DV) * (float)span * JUMP_MULT + JUMP_ADD;
    if (d > allowed) {
        if (w->place && w->place(w->ctx, p)) {
            /* to a place of the game (Escape's garage, the pits, the grid, a teleport place): its watch again */
            c->moves++;
            if (moved) *moved = 1;
            c->lap_on = 0;
            c->fast = c->air = 0;
            window_start(c, stamp, p);
        } else {
            worst(c, NETCHEAT_JUMP, d, allowed);
            report(c, NETCHEAT_JUMP, stamp, d, allowed, (float)span, out, cap, &n);
            c->lap_on = 0;
            window_start(c, stamp, p);
        }
        c->ts = stamp;
        c->wall = wall;
        memcpy(c->p, p, sizeof(c->p));
        memcpy(c->v, v, sizeof(c->v));
        ring_push(c, stamp, p);
        return n;
    }
    worst(c, NETCHEAT_JUMP, d, allowed);
    /* Its speed against its gearing's. */
    if (w->top > 1.0f) {
        float vh = sqrtf(v[0] * v[0] + v[2] * v[2]);
        worst(c, NETCHEAT_SPEED, vh, vcap);
        if (vh > vcap) {
            if (c->fast++ == 0) c->fast_t0 = stamp;
            if (c->fast >= SPEED_RUN && stamp - c->fast_t0 >= SPEED_RUN_T && report(c, NETCHEAT_SPEED, stamp, vh, vcap, 0, out, cap, &n)) c->fast = 0;
        } else {
            c->fast = 0;
        }
    }
    /* Its positions against its speeds: over a window of states close together, the displacement the speeds give
       (trapezoids) and the one the positions show agree within the stamps' jitter; a contact or a landing in the window
       (a change of speed no tyre gives) leaves it unjudged, and so does a state in the pits at a place of the game (the
       game places a car in its stall, at rest: the AI's stop of a player's car moved it 6.7 m at 0 m/s in the trials). */
    if (dt > W_GAP || dwall > 1.0) {
        window_start(c, stamp, p);
    } else {
        float dv[3] = {v[0] - c->v[0], v[1] - c->v[1], v[2] - c->v[2]}, m[3];
        for (k = 0; k < 3; k++) m[k] = 0.5f * (v[k] + c->v[k]);
        if (len3(dv) > W_HIT_A * (float)dt + W_HIT_DV) c->w_hit = 1;
        if ((flags & NETCHEAT_F_PITS) && !c->w_hit && w->place && w->place(w->ctx, p)) c->w_hit = 1;
        for (k = 0; k < 3; k++) c->w_s[k] += m[k] * (float)dt;
        c->w_path += len3(m) * (float)dt;
        if (stamp - c->w_t0 >= W_SPAN) {
            float r[3], res, tol = W_TOL + W_TOL_PATH * c->w_path;
            for (k = 0; k < 3; k++) r[k] = p[k] - c->w_p0[k] - c->w_s[k];
            res = len3(r);
            if (!c->w_hit) {
                worst(c, NETCHEAT_MOTION, res, tol);
                if (res > tol) {
                    c->w_past++;
                    c->w_past_t = stamp;
                    c->w_past_res = res;
                    c->w_past_tol = tol;
                    if (++c->w_bad >= W_RUN && report(c, NETCHEAT_MOTION, stamp, res, tol, (float)(stamp - c->w_t0), out, cap, &n)) c->w_bad = 0;
                } else {
                    c->w_bad = 0;
                }
            }
            window_start(c, stamp, p);
        }
    }
    /* Over the ground: a car high over it (or over none) without falling. */
    if (w->ground) {
        float h = -1.0f;
        int on = w->ground(w->ctx, p, &h), high = !on || h > AIR_H;
        if (high && v[1] > AIR_VY) {
            if (!c->air) {
                c->air = 1;
                c->air_t0 = stamp;
            } else if (stamp - c->air_t0 >= AIR_T) {
                if (report(c, NETCHEAT_HOVER, stamp, on ? h : -1.0f, AIR_H, (float)(stamp - c->air_t0), out, cap, &n)) c->air_t0 = stamp;
            }
        } else {
            c->air = 0;
        }
        if (on) worst(c, NETCHEAT_HOVER, h, AIR_H);
    }
    if (c->lap_on) {
        c->lap_path += d;
        if ((float)span > c->lap_gap) c->lap_gap = (float)span;
    }
    ring_push(c, stamp, p);
    c->ts = stamp;
    c->wall = wall;
    memcpy(c->p, p, sizeof(c->p));
    memcpy(c->v, v, sizeof(c->v));
    /* The crossings whose positions have come (a quarter second of states after them), in their order. */
    while (c->x_n > 0 && c->x_t[0] <= stamp - 0.25) {
        int line = c->x_line[0];
        double t = c->x_t[0];
        c->x_n--;
        memmove(c->x_t, c->x_t + 1, sizeof(c->x_t[0]) * (size_t)c->x_n);
        memmove(c->x_line, c->x_line + 1, (size_t)c->x_n);
        judge_cross(c, w, line, t, out, cap, &n);
    }
    return n;
}

const char *netcheat_kind_name(int kind) {
    static const char *const k[NETCHEAT_KINDS] = {"?", "jump", "speed", "motion", "hover", "clock", "line", "cut", "laptime", "bad",
                                                  "resim", "unchecked"};
    return kind > 0 && kind < NETCHEAT_KINDS ? k[kind] : "?";
}

int netcheat_text(const NetCheatReport *r, const char *(*tr)(const char *), char *out, size_t cap) {
    const char *f;
#define T(s) (tr ? tr(s) : (s))
    switch (r->kind) {
    case NETCHEAT_JUMP:
        f = T("moved %.0f m in %.2f s, at most %.0f m");
        return snprintf(out, cap, f, (double)r->value, (double)r->span, (double)r->limit);
    case NETCHEAT_SPEED:
        f = T("speed %.0f km/h, at most %.0f km/h");
        return snprintf(out, cap, f, (double)r->value * 3.6, (double)r->limit * 3.6);
    case NETCHEAT_MOTION:
        f = T("positions %.1f m off its speeds in %.1f s, at most %.1f m");
        return snprintf(out, cap, f, (double)r->value, (double)r->span, (double)r->limit);
    case NETCHEAT_HOVER:
        if (r->value < 0) {
            f = T("over no ground for %.1f s");
            return snprintf(out, cap, f, (double)r->span);
        }
        f = T("%.0f m over the ground for %.1f s without falling");
        return snprintf(out, cap, f, (double)r->value, (double)r->span);
    case NETCHEAT_CLOCK:
        f = T("clock %.1f s ahead of the server's, at most %.1f s");
        return snprintf(out, cap, f, (double)r->value, (double)r->limit);
    case NETCHEAT_LINE:
        f = T("lap line crossed %.0f m from the line, at most %.0f m");
        return snprintf(out, cap, f, (double)r->value, (double)r->limit);
    case NETCHEAT_CUT:
        f = T("lap of %.0f m driven on a track of %.0f m");
        return snprintf(out, cap, f, (double)r->value, (double)r->limit);
    case NETCHEAT_LAPTIME:
        f = T("lap in %.1f s, at least %.1f s");
        return snprintf(out, cap, f, (double)r->value, (double)r->limit);
    case NETCHEAT_BAD: return snprintf(out, cap, "%s", T("a state with numbers no car has"));
    case NETCHEAT_RESIM:
        /* value: the largest gap to its states (m); below 0, its states followed but not its state at the end */
        if (r->value < 0) {
            f = T("its own commands do not give its car's state after %.1f s");
            return snprintf(out, cap, f, (double)r->span);
        }
        f = T("its own commands put its car %.2f m from its states in %.1f s");
        return snprintf(out, cap, f, (double)r->value, (double)r->span);
    case NETCHEAT_UNCHECKED:
        f = T("%.0f checks of its driving refused in a row");
        return snprintf(out, cap, f, (double)r->value);
    default: break;
    }
#undef T
    return snprintf(out, cap, "?");
}
