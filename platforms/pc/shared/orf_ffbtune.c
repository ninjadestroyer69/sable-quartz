/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The calibration's scenarios: the port's player (game/ffbmodel.c) on the wheel's model (orf_ffbtune.h). */
#include "orf_ffbtune.h"
#include "ffbmodel.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979323846

static double clampd(double v, double lo, double hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

void orf_tune_model(const OrfCalResult *r, double rotation, OrfWheel *w) {
    double half = 0.5 * rotation * PI / 180.0, A = r->accel > 0 ? r->accel : 40.0, J;
    memset(w, 0, sizeof(*w));
    w->peak = 1.0f;
    w->rotation = (float)rotation;
    w->bits = 16;
    w->seed = 777u;
    J = 1.0 / (A * half);
    w->inertia = (float)J;
    if (r->sw_inertia > 0.05 && r->sw_inertia < 0.9) {
        /* its software's simulated inertia: the rotor's own the rest, the simulated part read through a low-pass at 60 Hz
           (the top of the sweep's rise) */
        w->inertia = (float)(J * (1.0 - r->sw_inertia));
        w->sw_inertia = (float)(J * r->sw_inertia);
        w->sw_inertia_hz = 60.0f;
    }
    w->viscous = (float)(clampd(r->damping, 0, 5) / half);
    w->coulomb = (float)clampd(r->friction, 0, 0.5);
    w->stiction = (float)clampd(r->stiction > r->friction ? r->stiction : r->friction, 0, 0.5);
    w->dead = (float)clampd(r->dead, 0, 0.3);
    w->spring = (float)(clampd(r->sw_spring, 0, 5) / half);
    w->filter = (float)clampd(r->filter, 0, 0.03);
    w->lag_in = (float)(0.5 * clampd(r->latency, 0.0005, 0.03));
    w->lag_out = w->lag_in;
    w->noise = (float)clampd(r->noise, 0, 0.01);
    if (r->quantum > 1.5 / 32767.0) w->bits = (int)floor(log(2.0 / r->quantum) / log(2.0) + 0.5) + 1;
    if (w->bits < 8) w->bits = 8;
    if (w->bits > 16) w->bits = 16;
    w->curve = (float)(r->curve_exp > 0 ? r->curve_exp : 1.0);
    w->upd_period = (float)clampd(r->update, 0, 0.02);
    w->cogging = (float)clampd(r->tr_cog * 1.41421356, 0, 0.2);
    w->cog_period = 15.0f;
    if (r->res_hz > 0 && r->res_peak > 1.0) {
        /* a resonance: the rim on a shaft (a quarter of the inertia the motor's), its height its quality */
        double Jm = 0.25 * J, Jr = 0.75 * J, mu = Jm * Jr / J, wr = 2.0 * PI * r->res_hz, z = 0.5 / r->res_peak;
        w->motor_inertia = (float)Jm, w->inertia = (float)Jr;
        w->shaft = (float)(wr * wr * mu);
        w->shaft_damp = (float)(2.0 * z * sqrt(w->shaft * mu));
    }
    orf_wheel_reset(w, 1e-4);
}

/* ---- one scenario ----
   The car in the player's units (FfbPlayer: the level 1 for full car units): its reference R the force per car's share
   of the range, its torque T0 and stiffness k (references per unit of the command), its twist at rest; the steps at
   360 a second through the frames (160 a second) to the player's thread (every 2.5 ms), the input thread every 8.7 ms,
   the wheel's model every 0.1 ms, a hand. */
typedef struct Car {
    double T0, k, u0, v;
    int twist;
} Car;

static void car_at(int sc, double t, double R, Car *c) {
    memset(c, 0, sizeof(*c));
    switch (sc) {
    case ORF_SC_REST: c->v = 0, c->twist = 1; break;
    case ORF_SC_SLOW: c->v = 8.0, c->k = 3.0 * R; break;
    case ORF_SC_CORNER: c->v = 30.0, c->k = 5.0 * R, c->T0 = 0.8 * R; break;
    case ORF_SC_BRAKE: {
        double s = t < 0.8 ? 0 : t < 1.3 ? (t - 0.8) / 0.5 : t < 2.0 ? 1 : t < 2.5 ? 1 - (t - 2.0) / 0.5 : 0;
        c->v = 25.0, c->k = 5.0 * R, c->T0 = 0.8 * R * (1.0 + 0.75 * s);
        break;
    }
    case ORF_SC_DRIFT: {
        double s = t < 1.0 ? 0 : t < 1.25 ? (t - 1.0) / 0.25 : 1;
        c->v = 20.0, c->k = 4.0 * R, c->T0 = 0.8 * R - 1.4 * R * s;
        break;
    }
    case ORF_SC_KERB: c->v = 30.0, c->k = 5.0 * R, c->T0 = 0.5 * R + (t > 0.8 ? 0.25 * R * sin(2.0 * PI * 15.0 * t) : 0.0); break;
    case ORF_SC_HIT: c->v = 30.0, c->k = 5.0 * R, c->T0 = 0.3 * R + (t > 1.0 && t < 1.05 ? R : 0.0); break;
    case ORF_SC_LETGO: c->v = 28.0, c->k = 5.0 * R; break;
    }
}

void orf_tune_run(const OrfWheel *w0, const OrfCalSettings *s, const OrfTuneIn *in, int sc, const OrfTuneOut *set, OrfTuneScore *out) {
    OrfWheel *w = malloc(sizeof(OrfWheel));
    FfbPlayer *p = calloc(1, sizeof(FfbPlayer));
    FfbWheelCal wc;
    const double dt = 1e-4, T_END = sc == ORF_SC_REST ? 3.0 : 2.5, half = 0.5 * in->rotation * PI / 180.0;
    const double R = in->car_share > 0 ? in->car_share : 0.6;
    double t = 0, next_tick = 0, next_frame = 0, next_in = 0, t_sim = 0, level = 0, u_read = 0, gain = in->gain > 0 ? in->gain : 1.0;
    double t_send = -1, amax = -1e9, amin = 1e9, arest = 10.0, in_u = 0, hold_at = 0, t_rel = sc == ORF_SC_LETGO ? 1.0 : -1, swing = 0, lp10 = 0, buzz_q = 0, buzz_n = 0;
    double ask_peak = 0, clip_n = 0, tick_n = 0, still = 0, lag = 0, f_start = 0, f_end = 0, kc = 0, ks = 0, kt = 0;
    double rec[900];
    int crosses = 0, side = 0, npend = 0, i, have_lp = 0;
    FfbTorque pend[64];
    double pend_t[64];
    double margin = set ? set->clip_margin : s->clip_margin, lk = set ? set->loop_k : s->loop_k, st = set ? set->standstill : s->standstill;
    memset(out, 0, sizeof(*out));
    memset(rec, 0, sizeof(rec));
    if (!w || !p) {
        free(w), free(p);
        return;
    }
    *w = *w0;
    orf_wheel_reset(w, dt);
    if (!(margin > 0)) margin = 1;
    if (!(lk > 0)) lk = 1;
    ffbp_init(p, 1);
    p->ref = (float)R;
    p->out_gain = 1.0f;
    p->min_force = (float)(set ? set->min_force : s->min_force);
    p->sign = 1.0f;
    ffbp_wheel(p, s->accel > 0 ? (float)s->accel : 0.0f, s->latency_ms > 0 ? (float)(0.001 * s->latency_ms) : 0.0f, (float)half, (float)gain);
    ffbp_scale(p, (float)(1.0 / margin), (float)(in->strength > 0 ? in->strength : 1.0));
    ffbp_loop(p, (float)lk, (float)st);
    memset(&wc, 0, sizeof(wc));
    wc.noise = (float)s->noise, wc.quantum = (float)s->quantum, wc.filter = (float)(0.001 * s->filter_ms);
    wc.res_hz = (float)s->res_hz, wc.res_peak = (float)s->res_peak, wc.update = (float)(0.001 * s->update_ms);
    for (i = 0; i < FFB_CURVE_NODES; i++) wc.curve[i] = (float)s->curve[i];
    wc.dead = (float)(set ? set->min_force : s->min_force);
    wc.sw_spring = (float)(set ? set->sw_spring : s->sw_spring);
    wc.damp_comp = (float)(set ? set->damp_comp : s->damp_comp);
    ffbp_target(p, &wc, 1.0f);
    ffbp_damping(p, (float)in->damper, (float)(set ? set->damping : s->damping));
    {
        /* the column's friction: the device's effect (the game's gain carried by its coefficient, ffb.c), or the
           thread's */
        double comp = set ? set->friction_comp : s->friction_comp, lv = clampd(in->friction - comp / gain, -1, 1);
        if (s->device_friction) w->effect_friction = (float)(lv * w->peak * gain);
        else ffbp_friction(p, (float)lv);
    }
    p->target = 1, p->gain = 1;
    while (t < T_END) {
        double hand = 0, th = w->angle;
        Car car;
        /* the hand */
        switch (sc) {
        case ORF_SC_REST: {
            /* turned to 30 degrees over a second, held, back */
            double a = 30.0 * PI / 180.0, s1 = clampd((t - 0.5) / 1.0, 0, 1), s2 = clampd((t - 2.0) / 0.8, 0, 1), aim = a * (s1 - s2);
            hand = 60.0 * w->peak * (aim - th) - 1.5 * w->peak * w->rate;
            break;
        }
        case ORF_SC_SLOW: {
            double aim = 20.0 * PI / 180.0 * sin(2.0 * PI * 0.5 * t);
            hand = 60.0 * w->peak * (aim - th) - 1.5 * w->peak * w->rate;
            break;
        }
        case ORF_SC_LETGO:
            if (t < t_rel) hand = 60.0 * w->peak * (10.0 * PI / 180.0 - th) - 1.5 * w->peak * w->rate;
            break;
        default:
            /* a relaxed hand where it was a quarter second in */
            if (t < 0.25) hold_at = th;
            hand = -2.5 * w->peak * (th - hold_at) - 0.05 * w->peak * w->rate;
            break;
        }
        u_read = orf_wheel_step(w, level, hand);
        /* the input thread */
        if (t >= next_in) {
            in_u = u_read;
            next_in += 0.0087;
        }
        /* the frames: the last frame's steps reach the player, then the steps up to now */
        if (t >= next_frame) {
            for (i = 0; i < npend; i++) ffbp_push(p, &pend[i], pend_t[i]);
            if (npend) ffbp_ingested(p, (float)(1.0 / 160.0));
            npend = 0;
            while (t_sim + 1.0 / 360.0 <= t + 1e-9 && npend < 64) {
                FfbTorque *q = &pend[npend];
                double ts = t_sim + 1.0 / 360.0;
                car_at(sc, ts, R, &car);
                memset(q, 0, sizeof(*q));
                q->base = (float)(car.T0 + car.k * (in_u - car.u0));
                q->felt = q->base;
                q->u_f = (float)in_u;
                q->stiff_u = (float)car.k;
                q->stiff_rate = (float)(0.01 * car.k);
                q->speed = (float)car.v;
                if (car.twist) {
                    /* the two patches at rest: 25 references per unit of the command each, sliding at 10 */
                    int k;
                    for (k = 0; k < 2; k++) {
                        q->tw[k].k = (float)(25.0 * R), q->tw[k].cap = 0.4f, q->tw[k].damp = 0.002f;
                        q->tw[k].n_axis = 1.0f, q->tw[k].du = 1.0f, q->tw[k].r = 1.0f;
                    }
                }
                pend_t[npend++] = ts;
                t_sim = ts;
            }
            next_frame += 1.0 / 160.0;
        }
        /* the player's thread */
        if (t >= next_tick) {
            float lv;
            int c;
            p->u_ext = (float)u_read;
            p->ext = 1;
            lv = ffbp_tick(p, 0.0025, 1, (float)u_read);
            /* sent as ffb.c sends it: when it changed, at most every ~FFB Wheel Update; the level carries the game's
               gain, the device's at full */
            if (s->update_ms <= 0 || t - t_send >= 0.001 * s->update_ms - 1e-9) {
                level = -(double)(int)(10000.0f * lv) / 10000.0;
                t_send = t;
            }
            {
                /* the force asked, before the clip (the torque of the tick over the level 1's) */
                double ask = fabs(p->torque) * (in->strength > 0 ? in->strength : 1.0) / (p->full > 0 ? p->full : 1.0);
                c = ask > 1.0;
                if (t > 0.5 && sc != ORF_SC_REST && sc != ORF_SC_HIT) {
                    if (ask > ask_peak) ask_peak = ask;
                    clip_n += c, tick_n += 1;
                }
                if (sc == ORF_SC_REST && fabs(lv) > still) still = fabs(lv);
            }
            next_tick += 0.0025;
        }
        /* the motor's force above 10 Hz while a relaxed hand holds it (past a second) */
        if (sc >= ORF_SC_CORNER && sc <= ORF_SC_HIT && t > 1.5) {
            if (!have_lp) lp10 = w->force, have_lp = 1;
            lp10 += (w->force - lp10) * (1.0 - exp(-dt * 2.0 * PI * 10.0));
            if (sc != ORF_SC_KERB) buzz_q += (w->force - lp10) * (w->force - lp10), buzz_n += 1;
        }
        /* the drift's motor force every millisecond from 0.9 s to 1.8 s (its lag), the kerb's at 15 Hz (its detail) */
        if (sc == ORF_SC_DRIFT && t >= 0.9 && t < 1.8 && (int)((t - 0.9) * 1000.0 + 0.5) < 900) rec[(int)((t - 0.9) * 1000.0 + 0.5)] = w->force;
        if (sc == ORF_SC_KERB && t > 1.5) {
            kc += w->force * cos(2.0 * PI * 15.0 * t) * dt, ks += w->force * sin(2.0 * PI * 15.0 * t) * dt, kt += dt;
        }
        /* let go: its swing over the last second and its crossings */
        if (sc == ORF_SC_LETGO && t >= t_rel) {
            double a = w->angle * 180.0 / PI;
            /* the swing: half the wheel's span over the last second (a wheel resting off the centre does not swing); a
               crossing of where it rests counted past 0.05 degree */
            if (t > T_END - 1.0) {
                if (a > amax) amax = a;
                if (a < amin) amin = a;
                swing = 0.5 * (amax - amin);
            }
            if (fabs(a - arest) > 0.05) {
                int sg = a > arest ? 1 : -1;
                if (side && sg != side && t > T_END - 1.0) crosses++;
                side = sg;
            }
            arest += (a - arest) * (dt / 0.3);
        }
        t += dt;
    }
    if (sc == ORF_SC_DRIFT) {
        /* the lag: the motor's force 63 % of its way from its mean before (0.9 to 1 s) to after (1.6 to 1.8 s), against
           the car's own torque there (1 + 0.63 x 0.25 s) */
        int k;
        for (k = 0; k < 100; k++) f_start += rec[k] / 100.0;
        for (k = 700; k < 900; k++) f_end += rec[k] / 200.0;
        for (k = 100; k < 700; k++) {
            if (fabs(f_end - f_start) > 1e-6 && (rec[k] - f_start) / (f_end - f_start) >= 0.63) {
                lag = 0.9 + 0.001 * k - (1.0 + 0.63 * 0.25);
                break;
            }
        }
        if (k >= 700) lag = 0.5;
    }
    if (sc == ORF_SC_KERB && kt > 0) {
        /* what reaches the motor of the kerb's 15 Hz over what the car asks (its 0.25 references at the wheel's level) */
        double amp = 2.0 * sqrt(kc * kc + ks * ks) / kt, ask = 0.25 * R * margin * (in->strength > 0 ? in->strength : 1.0) * gain * w->peak;
        out->detail = ask > 0 ? amp / ask : 0.0;
    }
    out->swing = swing;
    out->cross = crosses;
    out->buzz = buzz_n > 0 ? sqrt(buzz_q / buzz_n) / w->peak : 0.0;
    out->clip = tick_n > 0 ? clip_n / tick_n : 0.0;
    out->peak = ask_peak;
    out->still = still;
    out->lag = lag;
    free(w);
    free(p);
}

/* ---- the search ----
   The target's order (PORTING "Force feedback: the same response on every wheel"): no swing of the wheel's own (let go
   at speed: degrees of swing and crossings), no buzz (the motor's force above 10 Hz under a relaxed hand, in shares of
   its force), the clip rare (the time past the range, the peak past it), a parking effort within the soft clip's knee
   (0.6 of the range); then, among the settings as good on those, the most faithful: the stiffest loop (the car's
   stiffness as the car gives it), the software's effects taken off, the dead zone filled, the friction compensated. */
double orf_tune_cost(int sc, const OrfTuneScore *r) {
    double c = 0;
    if (sc == ORF_SC_LETGO) c += 3.0 * r->swing + 1.0 * r->cross;
    if (sc == ORF_SC_REST) c += 2.0 * (r->still > 0.6 ? r->still - 0.6 : 0.0);
    else c += 30.0 * r->buzz + 5.0 * r->clip + 2.0 * (r->peak > 1.0 ? r->peak - 1.0 : 0.0);
    return c;
}

static double evaluate(const OrfWheel *w, const OrfCalSettings *s, const OrfTuneIn *in, const OrfTuneOut *set, OrfTuneScore *sc, int *n) {
    double total = 0;
    int k;
    for (k = 0; k < ORF_SC_COUNT; k++) {
        orf_tune_run(w, s, in, k, set, &sc[k]);
        sc[k].cost = orf_tune_cost(k, &sc[k]);
        total += sc[k].cost;
    }
    if (n) (*n)++;
    return total;
}

/* The candidates of one setting, the most faithful first: the first whose cost is within 2 % (and 0.02) of the best of
   them is kept. */
static double choose(const OrfWheel *w, const OrfCalSettings *s, const OrfTuneIn *in, OrfTuneOut *cur, double *field, const double *cand, int nc,
                     int *n) {
    double cost[8], best = 1e30;
    OrfTuneScore sc[ORF_SC_COUNT];
    int i, k = 0;
    for (i = 0; i < nc && i < 8; i++) {
        *field = cand[i];
        cost[i] = evaluate(w, s, in, cur, sc, n);
        if (cost[i] < best) best = cost[i];
    }
    for (i = 0; i < nc && i < 8; i++)
        if (cost[i] <= best * 1.02 + 0.02) {
            k = i;
            break;
        }
    *field = cand[k];
    return cost[k];
}

void orf_tune(const OrfWheel *w, OrfCalSettings *s, const OrfTuneIn *in, OrfTuneOut *out) {
    OrfTuneOut cur;
    double peak = 0, c3[3];
    int k, n = 0;
    memset(out, 0, sizeof(*out));
    memset(&cur, 0, sizeof(cur));
    cur.loop_k = 1, cur.clip_margin = 1, cur.standstill = 0;
    cur.damping = s->damping, cur.min_force = s->min_force, cur.friction_comp = s->friction_comp;
    cur.sw_spring = s->sw_spring, cur.damp_comp = s->damp_comp;
    out->cost_before = evaluate(w, s, in, &cur, out->before, &n);
    /* the clip's margin: normal driving's highest force asked (the corner, the braking, the drift, the kerbs: not a
       knock nor the parking) brought to 0.95 of the range at most; the game's force slider scales the wheel's force after
       the clip (its rule, the device's gain): the margin holds at any */
    for (k = ORF_SC_CORNER; k <= ORF_SC_KERB; k++)
        if (out->before[k].peak > peak) peak = out->before[k].peak;
    out->clip_gain = peak > 0 ? 1.0 / peak : 9.9;
    cur.clip_margin = peak > 0.95 ? clampd(0.95 / peak, 0.5, 1.0) : 1.0;
    /* the parking effort: within the knee when the car's own passes it */
    cur.standstill = out->before[ORF_SC_REST].still > 0.6 ? 0.6 : 0.0;
    {
        /* the loop's stiffness: the stiffest the wheel holds without a swing or a buzz (on a wheel whose motion the
           steps could not read, its model is a guess: never stiffer than the rule's) */
        static const double kk[5] = {2.0, 1.4, 1.0, 0.7, 0.5};
        int rigid = s->accel > 0;
        choose(w, s, in, &cur, &cur.loop_k, rigid ? kk : kk + 2, rigid ? 5 : 3, &n);
    }
    c3[0] = s->sw_spring, c3[1] = 0.5 * s->sw_spring, c3[2] = 0;
    if (s->sw_spring > 0) choose(w, s, in, &cur, &cur.sw_spring, c3, 3, &n);
    c3[0] = s->damp_comp, c3[1] = 0.5 * s->damp_comp, c3[2] = 0;
    if (s->damp_comp > 0) choose(w, s, in, &cur, &cur.damp_comp, c3, 3, &n);
    c3[0] = s->min_force, c3[1] = 0.5 * s->min_force, c3[2] = 0;
    if (s->min_force > 0) choose(w, s, in, &cur, &cur.min_force, c3, 3, &n);
    c3[0] = s->friction_comp, c3[1] = 0.5 * s->friction_comp, c3[2] = 0;
    if (s->friction_comp > 0) choose(w, s, in, &cur, &cur.friction_comp, c3, 3, &n);
    out->cost_after = evaluate(w, s, in, &cur, out->after, &n);
    out->loop_k = cur.loop_k, out->clip_margin = cur.clip_margin, out->standstill = cur.standstill;
    out->damping = cur.damping, out->min_force = cur.min_force, out->friction_comp = cur.friction_comp;
    out->sw_spring = cur.sw_spring, out->damp_comp = cur.damp_comp;
    out->evaluations = n;
    s->loop_k = cur.loop_k, s->clip_margin = cur.clip_margin, s->standstill = cur.standstill;
    s->min_force = cur.min_force, s->friction_comp = cur.friction_comp;
    s->sw_spring = cur.sw_spring, s->damp_comp = cur.damp_comp;
    s->clip_gain = out->clip_gain;
    {
        double pk = 0;
        for (k = ORF_SC_CORNER; k <= ORF_SC_KERB; k++)
            if (out->after[k].peak > pk) pk = out->after[k].peak;
        s->drive_peak = pk;
    }
}
