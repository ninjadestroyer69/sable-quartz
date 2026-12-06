/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The steering wheel's calibration: the wheel on the desk, the rotation, the measures and their fits, the settings
   (orf_ffbcal.h; docs/PORTING_PC.md, "The wheel's calibration"). */
#include "orf_ffbcal.h"
#include "orf_wheels.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#define PI 3.14159265358979323846

static double clampd(double v, double lo, double hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

static double sgn(double v) {
    return v > 0 ? 1.0 : v < 0 ? -1.0 : 0.0;
}

/* ---- the wheel on the desk ---- */

const char *orf_wheel_profile(OrfWheel *w, int p) {
    const char *name = "?";
    memset(w, 0, sizeof(*w));
    w->bits = 16;
    w->seed = 12345u + (unsigned)p;
    switch (p) {
    case ORF_WHEEL_G29:
        /* a gear wheel: a small motor through gears, their friction and the drive's dead zone */
        w->inertia = 0.035f, w->peak = 2.2f, w->coulomb = 0.12f, w->stiction = 0.16f, w->viscous = 0.04f, w->dead = 0.04f;
        w->rotation = 900, w->lag_in = 0.002f, w->lag_out = 0.002f;
        name = "Gear wheel (a G29's kind), 2.2 N m, 900 degrees";
        break;
    case ORF_WHEEL_BELT:
        w->inertia = 0.05f, w->peak = 4.0f, w->coulomb = 0.08f, w->stiction = 0.1f, w->viscous = 0.05f, w->dead = 0.01f;
        w->rotation = 1080, w->lag_in = 0.002f, w->lag_out = 0.002f, w->filter = 0.002f;
        name = "Belt wheel, 4 N m, 1080 degrees";
        break;
    case ORF_WHEEL_DD8:
        w->inertia = 0.03f, w->peak = 8.0f, w->coulomb = 0.02f, w->stiction = 0.03f, w->viscous = 0.01f;
        w->rotation = 900, w->lag_in = 0.001f, w->lag_out = 0.001f;
        name = "Direct drive, 8 N m, 900 degrees";
        break;
    case ORF_WHEEL_DD15:
    case ORF_WHEEL_DD15_SPRING:
        w->inertia = 0.045f, w->peak = 15.0f, w->coulomb = 0.03f, w->stiction = 0.04f, w->viscous = 0.02f;
        w->rotation = 900, w->lag_in = 0.002f, w->lag_out = 0.002f, w->filter = 0.001f;
        name = "Direct drive, 15 N m, 900 degrees";
        if (p == ORF_WHEEL_DD15_SPRING) {
            /* a centring spring left on in the wheel's own software: 2.4 N m at a quarter turn */
            w->spring = 1.5f;
            name = "Direct drive, 15 N m, 900 degrees, its software's centring spring on";
        }
        break;
    case ORF_WHEEL_DD25:
    case ORF_WHEEL_DD25_FILTER:
        w->inertia = 0.06f, w->peak = 25.0f, w->coulomb = 0.04f, w->stiction = 0.05f, w->viscous = 0.02f;
        w->rotation = 1080, w->lag_in = 0.001f, w->lag_out = 0.001f;
        name = "Direct drive, 25 N m, 1080 degrees";
        if (p == ORF_WHEEL_DD25_FILTER) {
            /* a force filter (smoothing) of its own software: 6 ms */
            w->filter = 0.006f;
            name = "Direct drive, 25 N m, 1080 degrees, its software's force filter at 6 ms";
        }
        break;
    case ORF_WHEEL_PXN_GEAR:
        /* an entry gear wheel (a PXN V9's kind; the values are the model's): a small motor through plastic gears with
           1.2 degrees of play at the rim and their compliance (a resonance near 19 Hz, its quality 10), a force that
           rises faster than the level at first (a drive without a current loop), the axis a 12-bit sensor on the rim's
           shaft with its noise, a firmware's friction effect from the sign of its own speed */
        w->motor_inertia = 0.012f, w->inertia = 0.03f, w->shaft = 120.0f, w->shaft_damp = 0.1f, w->backlash = 0.0209f;
        w->peak = 2.0f, w->coulomb = 0.14f, w->stiction = 0.2f, w->viscous = 0.04f, w->dead = 0.05f, w->curve = 0.8f;
        w->rotation = 900, w->lag_in = 0.004f, w->lag_out = 0.004f, w->bits = 12, w->noise = 0.7f / 2047.0f, w->enc_rim = 1;
        w->fw_friction = 1;
        name = "Entry gear wheel (a PXN's kind), 2 N m, 900 degrees: 1.2 degrees of play, a 12-bit noisy axis";
        break;
    case ORF_WHEEL_PXN_BELT:
        /* an entry belt wheel: the belt's compliance (a resonance near 40 Hz, its quality 10), a little play, a
           firmware that starts the force again at each update (1 ms without force), its friction effect from the sign
           of its speed */
        w->motor_inertia = 0.01f, w->inertia = 0.04f, w->shaft = 500.0f, w->shaft_damp = 0.2f, w->backlash = 0.0052f;
        w->peak = 4.0f, w->coulomb = 0.06f, w->stiction = 0.08f, w->viscous = 0.04f, w->dead = 0.015f;
        w->rotation = 900, w->lag_in = 0.003f, w->lag_out = 0.003f, w->bits = 14, w->noise = 0.5f / 8191.0f;
        w->upd_glitch = 0.001f, w->fw_friction = 1;
        name = "Entry belt wheel (a PXN's kind), 4 N m, 900 degrees: a belt's resonance, the force cut at each update";
        break;
    case ORF_WHEEL_PXN_DD:
        /* an entry direct drive: a driver that takes an update every 8 ms at most (the last one waits), a 14-bit encoder
           with its noise, the rim on its quick release (a resonance near 36 Hz, its quality 10, a little play), its
           firmware's friction from the sign of its speed */
        w->motor_inertia = 0.012f, w->inertia = 0.035f, w->shaft = 450.0f, w->shaft_damp = 0.2f, w->backlash = 0.0017f;
        w->peak = 6.0f, w->coulomb = 0.03f, w->stiction = 0.04f, w->viscous = 0.02f;
        w->rotation = 900, w->lag_in = 0.002f, w->lag_out = 0.003f, w->bits = 14, w->noise = 1.0f / 8191.0f;
        w->upd_period = 0.008f, w->fw_friction = 1;
        name = "Entry direct drive (a PXN's kind), 6 N m, 900 degrees: a slow driver, a 14-bit noisy encoder, the rim's resonance";
        break;
    case ORF_WHEEL_DD15_BARE:
        /* the user's base as he calibrated it (29 November 2026): a 15 N m direct drive without its rim (the rotor alone),
           its software left as he likes it: the power at 50 %, a strong simulated inertia (more than the rotor's own), a
           little damping and friction of its own, no spring; the motor's cogging. The values are the model's, made so
           that the calibration of 29 November 2026 reads on it what it read on his (an acceleration of 134 units a
           second squared at level 1, a damping of 0.45 level per unit a second, a delay of 5 ms) */
        w->inertia = 0.0035f, w->peak = 15.0f, w->power = 0.5f, w->coulomb = 0.01f, w->stiction = 0.015f, w->viscous = 0.02f;
        w->sw_inertia = 0.0037f, w->sw_inertia_hz = 100.0f, w->sw_damp = 0.40f, w->sw_fric = 0.10f, w->sw_fric_v = 1.0f;
        w->cogging = 0.08f, w->cog_period = 15.0f;
        w->rotation = 900, w->lag_in = 0.002f, w->lag_out = 0.003f;
        name = "Direct drive, 15 N m, 900 degrees, without its rim: its software's power 50 %, simulated inertia, damping and friction, the motor's cogging";
        break;
    case ORF_WHEEL_PXN_TESTER:
        /* the PXN tester's direct drive, made so that the calibration of 30 November 2026 reads on it what it read on his
           (its report: a delay of 22.0 ms, 1,791 rad/s^2 at full force, a "resonance" at 8 Hz cut by the port, a dip of
           the response from 8 to 30 Hz, its friction, its cogging; read on this model: 21.8 ms, 1,702 rad/s^2, 7.9 Hz,
           the same dip; his "17.9 % from a line" is read here as a dead zone of 4.7 %, the same lack of force at small
           levels); its peak torque is not known (10 N m is the model's). A light rim, its force 16 ms late through its
           firmware and a 2 ms smoothing, x^1.25 of the level, a dry friction, a little damping, the motor's cogging, a
           clean 16-bit axis, every update taken; his controller file has no damper nor friction (CDAMP 0, CFRIC 0 in the
           harness) */
        w->inertia = 0.00505f, w->peak = 10.0f, w->coulomb = 0.207f, w->stiction = 0.247f, w->viscous = 0.091f, w->curve = 1.25f;
        w->cogging = 0.125f, w->cog_period = 30.0f;
        w->rotation = 900, w->lag_in = 0.002f, w->lag_out = 0.0162f, w->filter = 0.002f;
        name = "The PXN tester's direct drive (the model's 10 N m), 900 degrees: a light rim, its force 18 ms late, x^1.25, its friction and cogging";
        break;
    }
    orf_wheel_reset(w, 1e-4);
    return name;
}

void orf_wheel_reset(OrfWheel *w, double dt) {
    w->angle = w->rate = w->force = w->t = 0;
    w->m_angle = w->m_rate = 0;
    w->dt = dt > 0 ? dt : 1e-4;
    w->n = 0;
    memset(w->lv, 0, sizeof(w->lv));
    memset(w->an, 0, sizeof(w->an));
    w->sent = w->taken = w->t_take = 0;
    w->cut_until = -1;
    w->fw_prev = w->fw_v = 0;
    w->sw_e = w->sw_v = w->sw_vp = w->sw_tq = w->slew_prev = 0;
    w->sw_a[0] = w->sw_a[1] = 0;
    w->sw_n = 0;
    w->has_sent = w->pending = w->engaged = 0;
    w->fw_n = 0;
    w->knocks = w->updates = 0;
    w->knock_e = 0;
}

static double wheel_noise(OrfWheel *w) {
    /* a sum of four uniforms: about normal, rms 1 */
    double s = 0;
    int k;
    for (k = 0; k < 4; k++) {
        w->seed = w->seed * 1664525u + 1013904223u;
        s += (double)((w->seed >> 8) & 0xFFFFFF) / 16777216.0 - 0.5;
    }
    return s * 1.7320508;
}

/* One body's step under the torque T past its dry friction (fc while it turns, fs to start it) and its damping: the
   friction stops it, never turns it back. */
static void body_step(double *rate, double T, double fc, double fs, double viscous, double inertia, double dt) {
    if (*rate == 0 && fabs(T) <= fs) return; /* held by the dry friction */
    {
        double r;
        T -= (*rate != 0 ? sgn(*rate) : sgn(T)) * fc + viscous * *rate;
        r = *rate + T / inertia * dt;
        if ((*rate > 0 && r < 0) || (*rate < 0 && r > 0)) r = 0;
        *rate = r;
    }
}

double orf_wheel_step(OrfWheel *w, double level, double hand) {
    double half = 0.5 * w->rotation * PI / 180.0, dt = w->dt, L, cmd, T, fc, fs, u, q, fwf = 0;
    unsigned k_out = (unsigned)(w->lag_out / dt + 0.5), k_in = (unsigned)(w->lag_in / dt + 0.5);
    int two = w->motor_inertia > 0 && w->shaft > 0;
    double *ang = two ? &w->m_angle : &w->angle;
    q = (double)((1 << (w->bits > 1 && w->bits < 31 ? w->bits - 1 : 15)) - 1);
    /* the driver: a level sent (a change) taken at once, or at most every upd_period (the last one waits), the force cut
       for upd_glitch after each update taken */
    level = clampd(level, -1, 1);
    if (!w->has_sent || level != w->sent) {
        w->sent = level;
        w->has_sent = 1;
        w->pending = 1;
    }
    if (w->pending && (w->upd_period <= 0 || w->updates == 0 || w->t - w->t_take >= w->upd_period - 0.5 * dt)) {
        w->taken = w->sent;
        w->pending = 0;
        w->t_take = w->t;
        w->updates++;
        if (w->upd_glitch > 0) w->cut_until = w->t + w->upd_glitch;
    }
    w->lv[w->n % ORF_WHEEL_RING] = (float)(w->t < w->cut_until ? 0.0 : w->taken);
    L = w->n >= k_out ? w->lv[(w->n - k_out) % ORF_WHEEL_RING] : 0.0;
    /* the game's gain on the level, as the PID's firmware takes it (fw_gain_at) */
    if (w->fw_gain_at == ORF_FW_GAIN_LEVEL && w->fw_gain > 0) L *= w->fw_gain;
    /* the drive: its dead zone and its curve, then the software's filter */
    if (fabs(L) > w->dead) {
        double x = (fabs(L) - w->dead) / (1.0 - w->dead);
        if (w->curve > 0 && w->curve != 1.0f) x = pow(x, w->curve);
        /* a firmware that gives less near its maximum: past sat, sat_slope of the slope */
        if (w->sat > 0 && x > w->sat) x = w->sat + (x - w->sat) * (w->sat_slope > 0 ? w->sat_slope : 0.0);
        cmd = sgn(L) * x * w->peak * (w->power > 0 ? w->power : 1.0);
        /* or on the force past the drive's curve */
        if (w->fw_gain_at == ORF_FW_GAIN_FORCE && w->fw_gain > 0) cmd *= w->fw_gain;
    } else {
        cmd = 0.0;
    }
    if (w->slew > 0) {
        /* its force ramped at most slew x the peak a second (the step before its filter) */
        double mx = w->slew * w->peak * dt;
        cmd = w->slew_prev + clampd(cmd - w->slew_prev, -mx, mx);
        w->slew_prev = cmd;
    }
    if (w->filter > 0) w->force += (cmd - w->force) * (1.0 - exp(-dt / w->filter));
    else w->force = cmd;
    /* an entry firmware's friction effect: its own speed from its axis read every millisecond (its resolution, its
       noise), the force against the sign of it (with a negative coefficient, along it) */
    if (w->fw_friction) {
        unsigned per = (unsigned)(0.001 / dt + 0.5);
        if (per < 1) per = 1;
        if (w->fw_n++ % per == 0) {
            double e = (w->enc_rim && two ? w->angle : *ang) / half;
            if (w->noise > 0) e += w->noise * wheel_noise(w);
            e = floor(e * q + 0.5) / q;
            w->fw_v = (e - w->fw_prev) / (per * dt);
            w->fw_prev = e;
        }
        fwf = -w->effect_friction * sgn(w->fw_v);
    }
    /* a negative friction effect (a compensation past the game's coefficient) takes off the wheel's own, no more */
    fc = w->coulomb + (w->fw_friction ? 0.0f : w->effect_friction);
    fs = (w->stiction > w->coulomb ? w->stiction : w->coulomb) + (w->fw_friction ? 0.0f : w->effect_friction);
    if (fc < 0) fc = 0;
    if (fs < 0) fs = 0;
    /* its software's effects, its firmware's loop every millisecond: the motor's speed from its encoder, the acceleration
       from that speed through a second order low-pass (a simulated inertia against it), a damping and a smooth friction
       on that speed; the motor's cogging on its angle */
    if (w->sw_damp > 0 || w->sw_fric > 0 || w->sw_inertia > 0) {
        unsigned per = (unsigned)(0.001 / dt + 0.5);
        if (per < 1) per = 1;
        if (w->sw_n++ % per == 0) {
            double e = *ang / half, ms = per * dt, v, a, k, k2, nrm, y;
            if (w->noise > 0) e += w->noise * wheel_noise(w);
            e = floor(e * q + 0.5) / q * half;
            v = w->sw_n > 1 ? (e - w->sw_e) / ms : 0.0;
            a = w->sw_n > 2 ? (v - w->sw_vp) / ms : 0.0;
            w->sw_e = e, w->sw_vp = v;
            w->sw_v += (v - w->sw_v) * (1.0 - exp(-ms / 0.002));
            /* the acceleration's low-pass (Butterworth, bilinear), its states in sw_a */
            k = tan(PI * (w->sw_inertia_hz > 0 ? w->sw_inertia_hz : 30.0) * ms), k2 = k * k, nrm = 1.0 / (1.0 + 1.41421356 * k + k2);
            y = k2 * nrm * a + w->sw_a[0];
            w->sw_a[0] = 2.0 * k2 * nrm * a - 2.0 * (k2 - 1.0) * nrm * y + w->sw_a[1];
            w->sw_a[1] = k2 * nrm * a - (1.0 - 1.41421356 * k + k2) * nrm * y;
            w->sw_tq = -w->sw_inertia * y - w->sw_damp * w->sw_v - (w->sw_fric > 0 ? w->sw_fric * tanh(w->sw_v / (w->sw_fric_v > 0 ? w->sw_fric_v : 0.5)) : 0.0);
        }
    }
    T = w->force + fwf - w->spring * *ang + w->sw_tq;
    if (w->cogging > 0 && w->cog_period > 0) T -= w->cogging * sin(2.0 * PI * *ang / (w->cog_period * PI / 180.0));
    /* the end stops (the firmware's, on the motor's angle) */
    if (*ang > half) T -= 200.0 * (*ang - half) + 5.0 * (two ? w->m_rate : w->rate);
    if (*ang < -half) T -= 200.0 * (*ang + half) + 5.0 * (two ? w->m_rate : w->rate);
    if (!two) {
        body_step(&w->rate, T + hand, fc, fs, w->viscous, w->inertia, dt);
        w->angle += w->rate * dt;
    } else {
        /* the motor and the rim through the shaft, the belt or the gears, with their play */
        double d = w->m_angle - w->angle, gap = 0.5 * w->backlash, Tc = 0, mu = w->motor_inertia * w->inertia / (w->motor_inertia + w->inertia);
        int eng = fabs(d) > gap;
        if (eng) {
            double e = d - sgn(d) * gap;
            Tc = w->shaft * e + w->shaft_damp * (w->m_rate - w->rate);
            if (Tc * e < 0) Tc = 0; /* the teeth push, never pull */
            if (!w->engaged) {
                double dv = fabs(w->m_rate - w->rate);
                if (dv > 0.02) {
                    w->knocks++;
                    w->knock_e += 0.5 * mu * dv * dv;
                }
            }
        }
        w->engaged = eng;
        body_step(&w->m_rate, T - Tc, fc, fs, w->viscous, w->motor_inertia, dt);
        w->m_angle += w->m_rate * dt;
        w->rate += (Tc + hand) / w->inertia * dt;
        w->angle += w->rate * dt;
    }
    w->an[w->n % ORF_WHEEL_RING] = two && !w->enc_rim ? w->m_angle : w->angle;
    w->n++;
    w->t += dt;
    /* the read: lag_in old, its noise, its resolution */
    u = (w->n > k_in ? w->an[(w->n - 1 - k_in) % ORF_WHEEL_RING] : 0.0) / half;
    if (w->noise > 0) u += w->noise * wheel_noise(w);
    u = floor(u * q + 0.5) / q;
    return clampd(u, -1, 1);
}

void orf_wheel_truth(const OrfWheel *w, double *accel_u, double *friction, double *stiction, double *damping, double *spring) {
    /* the force a level 1 gives (its software's power), the inertia it moves at low frequencies (the simulated one
       with the rotor's), the dampings (its software's smooth friction's slope at rest with them) */
    double half = 0.5 * w->rotation * PI / 180.0, P = w->peak * (w->power > 0 ? w->power : 1.0);
    *accel_u = P / ((w->inertia + w->motor_inertia + w->sw_inertia) * half);
    *friction = w->coulomb / P;
    *stiction = (w->stiction > w->coulomb ? w->stiction : w->coulomb) / P;
    *damping = (w->viscous + w->sw_damp + (w->sw_fric > 0 ? w->sw_fric / (w->sw_fric_v > 0 ? w->sw_fric_v : 0.5) : 0.0)) * half / P;
    *spring = w->spring * half / P;
}

/* ---- the rotation ---- */

void orf_rot_start_turn(OrfRot *r, double t, double u, double turn_deg) {
    memset(r, 0, sizeof(*r));
    r->t0 = r->t_last = t;
    r->u0 = r->u_far = r->u_last = u;
    r->t_still = -1;
    r->turn_deg = turn_deg > 0 ? turn_deg : 180.0;
    r->h_t0 = -1;
}

void orf_rot_start(OrfRot *r, double t, double u) {
    orf_rot_start_turn(r, t, u, 180.0);
}

/* A straight line through the readings of the last 100 ms: the speed, and the mean position at its middle. */
static double rot_line(const OrfRot *r, double *mean) {
    double st = 0, su = 0, stt = 0, stu = 0, n = 0, tn = r->ht[(r->hn - 1) % ORF_ROT_HIST], d;
    int k;
    for (k = 0; k < ORF_ROT_HIST && k < r->hn; k++) {
        int i = (r->hn - 1 - k) % ORF_ROT_HIST;
        double tt = r->ht[i] - tn;
        if (tt < -0.1 && n >= 3) break;
        st += tt, su += r->hu[i], stt += tt * tt, stu += tt * r->hu[i], n += 1;
    }
    if (mean) *mean = n > 0 ? su / n : r->u_last;
    if (n < 2) return 0;
    d = n * stt - st * st;
    return d > 1e-12 ? (n * stu - st * su) / d : 0.0;
}

int orf_rot_step(OrfRot *r, double t, double u) {
    double travel, band;
    if (r->state >= 2) return r->state;
    if (r->hn == 0 || t > r->ht[(r->hn - 1) % ORF_ROT_HIST]) {
        r->ht[r->hn % ORF_ROT_HIST] = t;
        r->hu[r->hn % ORF_ROT_HIST] = u;
        r->hn++;
    }
    r->v = rot_line(r, 0);
    r->u_last = u;
    r->t_last = t;
    if (fabs(u) >= 0.999) {
        /* past the axis's end: the turn was larger than half the rotation */
        r->state = 3;
        return 3;
    }
    travel = fabs(u - r->u0);
    if (travel > fabs(r->u_far - r->u0)) r->u_far = u;
    if (r->state == 0 && travel > 0.02) r->state = 1;
    if (r->state == 1) {
        /* held (30 November 2026, evening, the user's: the half turn that did not validate): the readings within ORF_ROT_BAND_DEG
           degrees of the turn, peak to peak, for ORF_ROT_HOLD_S seconds, where the hand stopped, its readings averaged
           over the hold. The band is in the turn's degrees: the travel so far stands for turn_deg. Before (30 November
           2026): a speed under 0.01 of the half travel a second for 1.2 s at 97 % of the farthest it went; a hand's
           tremor restarted it, a hand that went past and came back a little never got there. A button's press takes it
           at once (orf_rot_press): this is the fallback. */
        band = ORF_ROT_BAND_DEG / r->turn_deg * travel;
        if (travel <= 0.05) {
            r->h_t0 = -1;
        } else if (r->h_t0 < 0 || (u > r->h_max ? u : r->h_max) - (u < r->h_min ? u : r->h_min) > band) {
            /* a new hold from here */
            r->h_t0 = t, r->h_min = r->h_max = u, r->h_sum = u, r->h_n = 1;
        } else {
            if (u > r->h_max) r->h_max = u;
            if (u < r->h_min) r->h_min = u;
            r->h_sum += u, r->h_n += 1;
            if (t - r->h_t0 >= ORF_ROT_HOLD_S) {
                r->u_held = r->h_sum / r->h_n;
                r->state = 2;
            }
        }
    }
    return r->state;
}

int orf_rot_press(OrfRot *r, double t) {
    double sum = 0, n = 0;
    int k;
    if (r->state >= 2 || r->hn == 0) return 0;
    /* the readings of the last 100 ms (the press itself may move the rim a little: their mean) */
    for (k = 0; k < ORF_ROT_HIST && k < r->hn; k++) {
        int i = (r->hn - 1 - k) % ORF_ROT_HIST;
        if (r->ht[i] < t - 0.1 && n >= 1) break;
        if (fabs(r->hu[i]) >= 0.99) return 0; /* at its axis's end: the turn past half the rotation */
        sum += r->hu[i], n += 1;
    }
    if (n < 1 || fabs(sum / n - r->u0) <= 0.05) return 0; /* not turned enough */
    r->u_held = sum / n;
    r->state = 2;
    r->by_button = 1;
    return 1;
}

double orf_rot_degrees(const OrfRot *r, double turn_deg) {
    double du = fabs(r->u_held - r->u0);
    return du > 0.01 ? 2.0 * turn_deg / du : 0.0;
}

double orf_rot_snap(double deg) {
    static const double common[] = {180, 200, 240, 270, 360, 450, 540, 720, 900, 1080, 1440, 2520};
    size_t i;
    double best = 0, err = 0.06;
    for (i = 0; i < sizeof(common) / sizeof(common[0]); i++) {
        double e = fabs(deg / common[i] - 1.0);
        if (e <= err) {
            err = e;
            best = common[i];
        }
    }
    return best > 0 ? best : floor(deg / 10.0 + 0.5) * 10.0;
}

int orf_rot_agrees(double given, double read) {
    /* a hand's half turn judged within 15 degrees (the top of the rim at the bottom, by eye): 15 / 180 */
    return given > 0 && read > 0 && fabs(read / given - 1.0) <= 15.0 / 180.0 + 1e-9;
}

/* ---- the measures ---- */

enum { S_RAMP, S_STEP, S_COAST, S_BRAKE, S_WAIT, S_RETURN, S_SETTLE, S_MEASURE };
#define RAMP_RATE 0.05      /* level a second */
#define RAMP_MAX 0.4
#define STEP_TIME 0.2       /* s */
#define STEP_MIN 0.03       /* s: the shortest a step may last at its highest level before half the speed limit */
#define COAST_TIME 0.12     /* s */
#define STEP_SPEED 0.3      /* a step ends at this share of the speed limit (what a resonance and a device's hold add
                               after the force is cut stays under the limit) */
#define TIME_MAX 70.0       /* s: the measures (about 15 s) and the travel (about 20 s) with the returns between, and a
                               margin for a slow wheel's (a gear wheel's travel takes the longest) */
#define LEVEL_MAX 0.6       /* the highest level of any measure */
#define SWEEP_MAX 0.3       /* the sweep's highest level */
#define UPDATE_EVERY 0.005  /* s: the updates' test */
#define Q16 (1.0 / 32767.0) /* a 16-bit axis's step */
#define HOT_RISE 3.0        /* a frequency stopped on its speed is a resonance past that rise over a rigid wheel's */

void orf_cal_start(OrfCal *c, double t, double half_deg, double fric_coef) {
    memset(c, 0, sizeof(*c));
    c->t_start = c->t_phase = c->t_now = t;
    c->half_deg = half_deg > 10 ? half_deg : 450;
    /* 40 degrees from where it rests, a fifth of the half rotation at most; 200 degrees a second */
    c->lim_u = clampd(40.0 / c->half_deg, 0.04, 0.2);
    c->lim_v = clampd(200.0 / c->half_deg, 0.3, 2.0);
    c->phase = ORF_PH_REST;
    c->sub = S_WAIT;
    c->still_since = -1;
    c->raw_same_since = -1;
    c->raw_last = 2;
    c->a_quick = 0;
    c->lat_quick = 0.02;
    c->win_slow = 0.06;
    c->fric_coef = fric_coef > 0 ? fric_coef : 0;
}

void orf_cal_start_prior(OrfCal *c, double t, double half_deg, double fric_coef, const OrfCalResult *prev) {
    orf_cal_start(c, t, half_deg, fric_coef);
    if (!prev || !prev->rigid || !(prev->accel > 0)) return;
    /* the previous pass's reading plans this one: the steps' levels and the brake, the sweep's probes and the travel's
       servo made for its acceleration (a level over the start), the brake for its delay (20 ms at least) */
    c->prior_a = prev->accel;
    c->a_quick = prev->accel;
    c->lat_quick = clampd(prev->latency + prev->filter, 0.02, 0.06);
    c->prior_tau = clampd(prev->latency + prev->filter, 0.0, 0.06);
    {
        /* the span of levels its steps tried (over the start), its top four fifths of the last one (a top step near the
           speed limit once may pass it the next time: its friction and cogging change with where it starts) */
        double lo = 1, hi = 0, st = 0.5 * (prev->stiction + prev->dead);
        int i;
        for (i = 0; i < prev->n_curve; i++) {
            if (prev->curve_l[i] < lo) lo = prev->curve_l[i];
            if (prev->curve_l[i] > hi) hi = prev->curve_l[i];
        }
        if (prev->n_curve > 0 && hi > lo) c->prior_lo = clampd(lo - st, 0.004, 0.3), c->prior_hi = clampd(0.8 * (hi - st), c->prior_lo, LEVEL_MAX);
    }
    c->probed = 1;
    /* the travel (large turns, 15 to 25 s) is read once: the first pass's is kept (orf_cal_merge_travel) */
    c->no_travel = 1;
}

int orf_cal_converged(const OrfCalResult *a, const OrfCalSettings *sa, const OrfCalResult *b, const OrfCalSettings *sb) {
    /* two passes agree: the acceleration within 10 %, the delay with its filter within 2 ms, the friction within a
       hundredth of the force, the same resonance cut (or none), the same loop stiffness */
    if (!a->rigid || !b->rigid) return a->rigid == b->rigid && fabs(sa->res_hz - sb->res_hz) < 1.0;
    if (!(a->accel > 0) || fabs(b->accel / a->accel - 1.0) > 0.10) return 0;
    if (fabs((a->latency + a->filter) - (b->latency + b->filter)) > 0.002) return 0;
    if (fabs(a->friction - b->friction) > 0.01) return 0;
    if ((sa->res_hz > 0) != (sb->res_hz > 0) || (sa->res_hz > 0 && fabs(sa->res_hz / sb->res_hz - 1.0) > 0.15)) return 0;
    if (fabs(sa->loop_k - sb->loop_k) > 1e-6) return 0;
    return 1;
}

void orf_cal_merge_travel(OrfCalResult *dst, const OrfCalResult *src) {
    int j;
    if (dst->travel || !src->travel) return;
    dst->travel = 1;
    dst->tr_span = src->tr_span;
    for (j = 0; j < ORF_CAL_SPEEDS; j++) dst->tr_speed[j] = src->tr_speed[j], dst->tr_fric[j] = src->tr_fric[j];
    dst->tr_spring = src->tr_spring, dst->tr_spring_sd = src->tr_spring_sd;
    dst->tr_fric0 = src->tr_fric0, dst->tr_damp = src->tr_damp, dst->tr_damp_sd = src->tr_damp_sd;
    dst->tr_cog = src->tr_cog, dst->tr_offset = src->tr_offset;
    /* what the travel gives over the steps (orf_cal_result) */
    dst->damping = src->damping, dst->friction = src->friction, dst->spring = src->spring;
    dst->sw_spring = src->sw_spring, dst->sw_spring_sd = src->sw_spring_sd;
    if (dst->stiction < dst->friction) dst->stiction = dst->friction;
}

int orf_cal_better(const OrfCalResult *a, const OrfCalResult *b) {
    /* a rigid wheel's reading over one that is not; then the steps' fit's residual (the reading that explains its motion
       best: on a wheel whose friction or cogging is as large as the forces the limits allow, one pass's steps can be
       read far off) */
    int ra = a->rigid && a->accel > 0, rb = b->rigid && b->accel > 0;
    if (ra != rb) return rb;
    /* two readings of a wheel that is not rigid (play, a resonance): the first is kept (a later one's steps, planned
       from nothing readable, tell no more) */
    if (!ra) return 0;
    return b->fit_rms < a->fit_rms;
}

void orf_cal_set_cap(OrfCal *c, double strength) {
    c->level_cap = strength > 0 && strength < LEVEL_MAX ? strength : LEVEL_MAX;
}

void orf_cal_stop(OrfCal *c, int why) {
    if (c->state != ORF_CAL_RUNNING) return;
    c->state = ORF_CAL_STOPPED;
    c->why = why;
    c->level = 0;
    c->fx_friction = 0;
}

double orf_cal_progress(const OrfCal *c) {
    double p;
    if (c->state == ORF_CAL_DONE) return 1.0;
    switch (c->phase) {
    case ORF_PH_REST: p = 0.02; break;
    case ORF_PH_FRICTION: p = 0.05; break;
    case ORF_PH_START: p = 0.08 + 0.05 * c->step_i; break;
    case ORF_PH_STEPS: p = 0.18 + 0.035 * c->step_i; break;
    case ORF_PH_SWEEP: p = 0.68 + 0.015 * c->sw_k; break;
    case ORF_PH_SPRING: p = 0.88 + 0.04 * c->step_i; break;
    case ORF_PH_TRAVEL: p = 0.80 + 0.022 * c->tr_seg; break;
    default: p = 0.97; break;
    }
    return p;
}

/* the axis's speed: a straight line through the samples of the last win seconds */
static double speed_over(const OrfCal *c, double win) {
    double st = 0, su = 0, stt = 0, stu = 0, n = 0, tn = c->hist_t[(c->hist_n - 1) % ORF_CAL_HIST];
    int k;
    for (k = 0; k < ORF_CAL_HIST && k < c->hist_n; k++) {
        int i = (c->hist_n - 1 - k) % ORF_CAL_HIST;
        double tt = c->hist_t[i] - tn, uu = c->hist_u[i];
        if (tt < -win && n >= 3) break;
        st += tt, su += uu, stt += tt * tt, stu += tt * uu, n += 1;
    }
    if (n < 2) return 0;
    {
        double d = n * stt - st * st;
        return d > 1e-12 ? (n * stu - st * su) / d : 0.0;
    }
}

static double brake_level(OrfCal *c) {
    /* a damper on the axis's speed, its gain for the wheel's acceleration across the delay (half the margin's limit) */
    double kd = c->a_quick > 0 ? 0.25 / (c->a_quick * c->lat_quick) : 0.02, lv;
    kd = clampd(kd, 0.005, 0.5);
    lv = -kd * c->v_ctl * c->sign;
    return clampd(lv, -0.15, 0.15);
}

static void next_sub(OrfCal *c, int sub) {
    c->sub = sub;
    c->t_phase = c->t_now;
    c->still_since = -1;
}

/* The axis's noise as the measures read it: its rms at rest, a 16-bit axis's step at least */
static double noise_of(const OrfCal *c) {
    double q = c->quantum > 0 ? c->quantum / 3.4641016 : Q16 / 3.4641016;
    return c->noise > q ? c->noise : q;
}

/* the start's threshold: six times the noise, four steps of the axis at least */
static double thr_of(const OrfCal *c) {
    double q = c->quantum > 0 ? c->quantum : Q16, t = 6.0 * c->noise;
    if (t < 4 * q) t = 4 * q;
    return t < 0.0004 ? 0.0004 : t;
}

/* The wheel at rest: its speed over the window its noise asks under a hundredth of the half rotation a second, held
   for hold seconds. */
static double still_speed(const OrfCal *c) {
    /* a hundredth of the half rotation a second, four times the slow speed's noise at least (a line through w * 1000
       samples over w seconds: sqrt 12 s / (w sqrt n)) */
    double w = c->win_slow, n = w * 1000.0, sv = n > 2 ? 3.4641016 * noise_of(c) / (w * sqrt(n)) : 0.0;
    return 4.0 * sv > 0.01 ? 4.0 * sv : 0.01;
}

/* The wheel moving: its slow speed past 0.002 of the half rotation a second, four times its noise at least */
static double move_speed(const OrfCal *c) {
    double w = c->win_slow, n = w * 1000.0, sv = n > 2 ? 3.4641016 * noise_of(c) / (w * sqrt(n)) : 0.0;
    return 4.0 * sv > 0.002 ? 4.0 * sv : 0.002;
}

static int still_for(OrfCal *c, double t, double hold) {
    if (fabs(c->v_slow) < still_speed(c)) {
        if (c->still_since < 0) c->still_since = t;
        return t - c->still_since > hold;
    }
    c->still_since = -1;
    return 0;
}

/* The level that takes the wheel towards a target e away: a speed asked in proportion to the distance (6 a second, at
   most a quarter of the speed limit), followed by a damper on the speed (its gain for the wheel's acceleration: 20 rad/s
   of crossover, on the filtered speed: a resonance is not driven), over its start's friction while it is far */
static double return_level(const OrfCal *c, double e) {
    double vr = clampd(6.0 * e, -0.25 * c->lim_v, 0.25 * c->lim_v), kv = c->a_quick > 0 ? 20.0 / c->a_quick : 0.0;
    double lv = kv * (vr - c->v_ctl) + (fabs(e) > 0.05 * c->lim_u ? sgn(e) * 0.9 * c->stiction[e > 0 ? 0 : 1] : 0.0);
    return c->sign * clampd(lv, -0.5, 0.5);
}

/* the level for step i: its way (up, down, up, down: the wheel comes back), over the wheel's start (stiction) by the
   net level of its rank (the force curve's six) */
static double step_level(const OrfCal *c, int i) {
    int dir = i % 2 ? -1 : 1, j = i / 2;
    double net = j == 0 || c->net[j] <= 0 ? c->step_net : c->net[j], base = c->stiction[dir > 0 ? 0 : 1];
    double lv = base + net;
    if (lv > LEVEL_MAX) lv = LEVEL_MAX;
    return c->sign * dir * lv;
}

/* The force curve's net levels once the probe set the first: up to the highest the limits allow a step of STEP_MIN
   before half the speed limit (a strong direct drive's acceleration), and LEVEL_MAX; geometric between. */
static void curve_levels(OrfCal *c) {
    double base = c->stiction[0] > c->stiction[1] ? c->stiction[0] : c->stiction[1], hi = LEVEL_MAX - base, lo = c->step_net;
    int j;
    if (c->prior_hi > 0) {
        /* a pass planned from the previous one: the levels its steps reached within the limits */
        if (c->prior_hi < hi) hi = c->prior_hi;
    } else if (c->a_quick > 0) {
        double sp = STEP_SPEED * c->lim_v / (c->a_quick * STEP_MIN);
        if (sp < hi) hi = sp;
    }
    if (hi < lo) hi = lo;
    for (j = 0; j < ORF_CAL_LEVELS; j++) c->net[j] = lo * pow(hi / lo, (double)j / (ORF_CAL_LEVELS - 1));
}

/* The sweep's frequencies: 8 Hz to 90 Hz, a half octave apart */
static double sweep_freq(int k) {
    return 8.0 * pow(1.41421356, k);
}

/* A step recorded, its motion from where it started: the levels sent (the caller's s->level), until it ends; its
   coast after. Returns 1 when the step ended. */
static int step_record(OrfCal *c, OrfCalStep *s, OrfCalStep *k, double t, double u) {
    double d = u - s->u0;
    if (s->n < ORF_CAL_SAMPLES) s->t[s->n] = t - s->t0, s->u[s->n] = d, s->n++;
    if (t - s->t0 >= STEP_TIME || fabs(d) > 0.5 * c->lim_u || (u - c->u_rest) * s->dir > 0.55 * c->lim_u || fabs(c->v) > STEP_SPEED * c->lim_v ||
        s->n >= ORF_CAL_SAMPLES) {
        s->n_drive = s->n;
        k->level = 0;
        k->dir = s->dir;
        k->t0 = t;
        k->u0 = u;
        k->n = 0;
        return 1;
    }
    return 0;
}

/* ---- the travel: large turns at a watched speed (docs/PORTING_PC.md, "The calibration that adapts to the wheel's
   software") ----
   What small motions do not show: the force that holds the wheel back over a large part of its travel, both ways, at
   several speeds. A servo made for the acceleration the steps found takes the wheel along a path: to TRAVEL_DEG on one
   side (at most 0.4 of the half rotation: far from its stops), then across to the other side and back at each of the
   speeds TRAVEL_SPEEDS (at most 0.6 of the speed limit), then back where it rested; each turn's even part is kept. The
   level it needed at an angle and a speed is what held the wheel back there: (going up + coming down) / 2 a spring and
   what changes with the angle (cogging), (up - down) / 2 its friction and damping at that speed. */
#define TRAVEL_DEG 90.0      /* a quarter turn each way, at most */
#define TRAVEL_SHARE 0.4     /* of the half rotation, at most */
#define TRAVEL_MARGIN 15.0   /* degrees past the turn: the angle's limit during the travel */
static const double k_travel_speeds[ORF_CAL_SPEEDS] = {40.0, 80.0, 120.0}; /* degrees a second */
#define TRAVEL_SEGS 8        /* to one side, three speeds across and back, back to rest */
#define TRAVEL_TIME 25.0     /* s: the travel's own time; past it, the wheel is taken back to rest (what was read is kept) */

static void travel_seg(OrfCal *c, double from) {
    int j = c->tr_seg;
    c->tr_from = from;
    c->tr_t0 = c->t_now;
    if (j == 0) c->tr_to = -c->tr_span, c->tr_vseg = c->tr_v[1];
    else if (j <= 2 * ORF_CAL_SPEEDS) c->tr_to = j % 2 ? c->tr_span : -c->tr_span, c->tr_vseg = c->tr_v[(j - 1) / 2];
    else c->tr_to = c->u_rest, c->tr_vseg = c->tr_v[1];
    /* the turn's acceleration: what a level of 0.15 gives, the even speed reached within 0.15 s at most */
    c->tr_amax = c->a_quick > 0 ? 0.15 * c->a_quick : 1.0;
    if (c->tr_amax > c->tr_vseg / 0.15) c->tr_amax = c->tr_vseg / 0.15;
}

static void travel_start(OrfCal *c, double u) {
    double deg = TRAVEL_DEG, k;
    int j;
    if (deg > TRAVEL_SHARE * c->half_deg) deg = TRAVEL_SHARE * c->half_deg;
    c->tr_span = deg / c->half_deg;
    c->tr_lim_u = (deg + TRAVEL_MARGIN) / c->half_deg;
    {
        /* the fastest turn: 0.6 of the speed limit at most, and six times the noise of the speed the limit is watched on
           (an 8 ms line through a noisy axis) under it */
        double sv = 3.4641016 * noise_of(c) / (0.008 * sqrt(8.0)), top = c->lim_v - 6.0 * sv;
        if (top > 0.6 * c->lim_v) top = 0.6 * c->lim_v;
        if (top < 0.15 * c->lim_v) top = 0.15 * c->lim_v;
        for (j = 0; j < ORF_CAL_SPEEDS; j++) {
            k = k_travel_speeds[j] / c->half_deg;
            c->tr_v[j] = k < top ? k : top * (j + 1) / ORF_CAL_SPEEDS;
        }
    }
    c->tr_seg = 0;
    c->tr_tlen = c->t_now;
    c->tr_n = 0;
    c->tr_int = 0;
    c->tr_lv = 0;
    c->tr_skip = 0;
    c->tr_vprev = c->v_mid;
    c->phase = ORF_PH_TRAVEL;
    /* a wheel whose start the ramp did not read (no acceleration known) is not taken along: nothing to make the servo
       for; a pass after the first neither (its travel is the first's) */
    if (!(c->a_quick > 0) || c->no_travel) {
        c->phase = ORF_PH_BACK;
        next_sub(c, S_WAIT);
        return;
    }
    travel_seg(c, u);
    next_sub(c, S_STEP);
}

/* The path's reference at tt from the segment's start: position, speed, acceleration (a trapezoid of speed); *even 1
   on its even part (the first 50 ms of it left to the servo), *done past its end and 0.15 s more. */
static void travel_ref(const OrfCal *c, double tt, double *x, double *v, double *a, int *even, int *done) {
    double d = c->tr_to - c->tr_from, sg = d > 0 ? 1.0 : -1.0, L = fabs(d), vm = c->tr_vseg, am = c->tr_amax, ta = vm / am, la = 0.5 * am * ta * ta, tc, T, p, vv, aa;
    if (2.0 * la > L) {
        ta = sqrt(L / am);
        vm = am * ta;
        la = 0.5 * L;
    }
    tc = vm > 0 ? (L - 2.0 * la) / vm : 0.0;
    T = 2.0 * ta + tc;
    if (tt < ta) p = 0.5 * am * tt * tt, vv = am * tt, aa = am;
    else if (tt < ta + tc) p = la + vm * (tt - ta), vv = vm, aa = 0;
    else if (tt < T) {
        double r = T - tt;
        p = L - 0.5 * am * r * r, vv = am * r, aa = -am;
    } else p = L, vv = 0, aa = 0;
    *x = c->tr_from + sg * p;
    *v = sg * vv;
    *a = sg * aa;
    *even = tt > ta + 0.05 && tt < ta + tc;
    *done = tt >= T + 0.15;
}

static void travel_step(OrfCal *c, double t, double u) {
    double x, v, a, A = c->a_quick, w = 6.0, kp = w * w / A, kv = 1.6 * w / A, ki = kp * w / 6.0, e, lv, dt = c->hist_n > 1 ? t - c->hist_t[(c->hist_n - 2) % ORF_CAL_HIST] : 0.001;
    int even, done;
    travel_ref(c, t - c->tr_t0, &x, &v, &a, &even, &done);
    e = x - u;
    c->tr_int = clampd(c->tr_int + e * dt, -0.3 / ki, 0.3 / ki);
    /* the acceleration asked, the servo on the position and the speed (the speed through the brake's two 16 ms filters:
       a rim's or a belt's resonance, 30 Hz and more, is not driven; 6 rad/s, well inside their lag), its level through a
       first order of 10 ms (nothing quick reaches the wheel) */
    lv = a / A + kp * e + kv * (v - c->v_ctl) + ki * c->tr_int;
    c->tr_lv += (lv - c->tr_lv) * (dt > 0 ? 1.0 - exp(-dt / 0.010) : 1.0);
    lv = clampd(c->tr_lv, -LEVEL_MAX, LEVEL_MAX);
    if ((fabs(c->v_mid) > 0.7 * c->lim_v && lv * c->v_mid > 0) || (fabs(c->v) > 0.85 * c->lim_v && lv * c->v > 0)) {
        /* the watched speed: past 0.7 of the limit nothing pushes it on, a damper holds it back (a wheel with play or a
           resonance, which a servo made for a rigid one would drive) */
        lv = clampd(-0.25 / (A * 0.02) * c->v_mid, -0.15, 0.15);
        c->tr_int *= 0.9;
    }
    c->level = c->sign * lv;
    {
        double acc = dt > 0 ? (c->v_mid - c->tr_vprev) / dt : 0.0;
        c->tr_acc += (acc - c->tr_acc) * 0.1;
        c->tr_vprev = c->v_mid;
    }
    if (even && c->tr_seg >= 1 && c->tr_seg <= 2 * ORF_CAL_SPEEDS && (c->tr_skip++ & 1) == 0 && c->tr_n < ORF_CAL_TRAVEL && fabs(u) <= 0.95 * c->tr_span) {
        int n = c->tr_n++;
        c->tr_x[n] = (float)u;
        c->tr_sv[n] = (float)c->v_mid;
        c->tr_sa[n] = (float)c->tr_acc;
        c->tr_l[n] = (float)lv;
        c->tr_k[n] = (signed char)(c->tr_seg - 1);
    }
    if (!done && c->tr_seg < TRAVEL_SEGS - 1 && t - c->tr_tlen > TRAVEL_TIME) {
        /* its time is up: back to rest from where it is */
        c->tr_seg = TRAVEL_SEGS - 1;
        travel_seg(c, u);
        return;
    }
    if (done) {
        c->tr_seg++;
        if (c->tr_seg >= TRAVEL_SEGS) {
            c->level = 0;
            c->phase = ORF_PH_BACK;
            next_sub(c, S_WAIT);
            return;
        }
        c->tr_int *= 0.5;
        travel_seg(c, c->tr_to);
    }
}

double orf_cal_step(OrfCal *c, double t, double u, int read_ok) {
    double moved, thr;
    if (c->state != ORF_CAL_RUNNING) return 0;
    c->t_now = t;
    if (!read_ok) {
        if (c->raw_same_since < 0) c->raw_same_since = t;
        if (t - c->raw_same_since > 0.05) orf_cal_stop(c, ORF_WHY_LOST);
        return c->state == ORF_CAL_RUNNING ? c->level : 0;
    }
    if (c->hist_n > 0 && u != c->hist_u[(c->hist_n - 1) % ORF_CAL_HIST]) {
        double dq = fabs(u - c->hist_u[(c->hist_n - 1) % ORF_CAL_HIST]);
        if (c->phase == ORF_PH_REST && (!(c->quantum > 0) || dq < c->quantum)) c->quantum = dq;
    }
    c->hist_t[c->hist_n % ORF_CAL_HIST] = t;
    c->hist_u[c->hist_n % ORF_CAL_HIST] = u;
    c->hist_n++;
    c->v = speed_over(c, 0.008);
    c->v_mid = speed_over(c, 0.016);
    c->v_slow = speed_over(c, c->win_slow);
    if (c->hist_n > 1) {
        double dt = t - c->hist_t[(c->hist_n - 2) % ORF_CAL_HIST], a = dt > 0 ? 1.0 - exp(-dt / 0.016) : 0.0;
        c->v_c1 += a * (c->v - c->v_c1);
        c->v_ctl += a * (c->v_c1 - c->v_ctl);
    }
    /* the position that does not answer under a force that should move it */
    if (u != c->raw_last) {
        c->raw_last = u;
        c->raw_same_since = t;
    } else if (c->sign && (c->sub == S_RAMP || c->sub == S_STEP) && fabs(c->level) > c->stiction[0] + 0.08 && t - c->raw_same_since > 0.5) {
        orf_cal_stop(c, ORF_WHY_STILL);
        return 0;
    }
    if (t - c->t_start > TIME_MAX) {
        orf_cal_stop(c, ORF_WHY_LONG);
        return 0;
    }
    if (c->phase != ORF_PH_REST) {
        /* the angle's limit: the measures' 40 degrees, the travel's own (its turn and 15 degrees) */
        /* (after the travel, the force off, where the travel left it: its own limit) */
        if (fabs(u - c->u_rest) > (c->phase == ORF_PH_TRAVEL || (c->phase == ORF_PH_BACK && c->tr_span > 0) ? c->tr_lim_u : c->lim_u)) {
            orf_cal_stop(c, ORF_WHY_FAR);
            return 0;
        }
        if (fabs(c->v) > c->lim_v) {
            orf_cal_stop(c, ORF_WHY_FAST);
            return 0;
        }
    }
    thr = thr_of(c);
    switch (c->phase) {
    case ORF_PH_REST:
        /* half a second still: where it rests, the axis's noise (rms) and its step; up to 3 s for a wheel still moving */
        if (c->step_i == 0) {
            c->ramp_u0 = u;
            c->u_rest = u;
            c->noise = 0;
            c->step_i = 1;
            c->rest_n = c->rest_s = c->rest_q = 0;
            c->t_phase = t;
            c->stiction[0] = u, c->stiction[1] = u; /* min, max */
        } else {
            double m;
            c->rest_n += 1;
            c->rest_s += u, c->rest_q += u * u;
            c->u_rest = c->rest_s / c->rest_n;
            if (u < c->stiction[0]) c->stiction[0] = u;
            if (u > c->stiction[1]) c->stiction[1] = u;
            m = c->stiction[1] - c->stiction[0];
            if (t - c->t_phase >= 0.5) {
                if (m > 0.004 + 6.0 / 32767.0) {
                    /* still moving: start again, at most 3 s */
                    if (t - c->t_start > 3.0) {
                        orf_cal_stop(c, ORF_WHY_MOVES);
                        return 0;
                    }
                    c->step_i = 0;
                    c->quantum = 0;
                } else {
                    double var = c->rest_q / c->rest_n - c->u_rest * c->u_rest, s;
                    c->noise = var > 0 ? sqrt(var) : 0.0;
                    /* the speed's window for the still wheel: its noise within 0.003 of the half rotation a second, a
                       line through n samples a millisecond apart over w seconds: sqrt 12 s / (w sqrt n) */
                    s = noise_of(c);
                    c->win_slow = clampd(pow(36.5 * s, 2.0 / 3.0), 0.008, 0.06);
                    c->step_i = 0;
                    c->stiction[0] = c->stiction[1] = 0;
                    c->ramp_u0 = u;
                    c->rest_n = c->rest_s = c->rest_q = 0;
                    c->phase = c->fric_coef > 0 ? ORF_PH_FRICTION : ORF_PH_START;
                    next_sub(c, c->fric_coef > 0 ? S_SETTLE : S_RAMP);
                }
            }
        }
        c->level = 0;
        break;
    case ORF_PH_FRICTION:
        /* the device's own friction effect at the game's coefficient, the wheel at rest: a firmware that takes the sign
           of its own noisy speed shakes it (its rms rises over the noise) */
        c->fx_friction = c->fric_coef;
        c->level = 0;
        if (c->sub == S_SETTLE) {
            if (t - c->t_phase > 0.1) next_sub(c, S_MEASURE);
        } else {
            c->rest_n += 1;
            c->rest_s += u, c->rest_q += u * u;
            if (t - c->t_phase >= 0.5) {
                double mean = c->rest_s / c->rest_n, var = c->rest_q / c->rest_n - mean * mean;
                c->noise_fx = var > 0 ? sqrt(var) : 0.0;
                c->fx_friction = 0;
                c->phase = ORF_PH_START;
                c->ramp_u0 = u;
                next_sub(c, S_RAMP);
            }
        }
        break;
    case ORF_PH_START:
        if (c->sub == S_RAMP) {
            /* a level rising slowly until the wheel starts: first +, then the other way */
            double way = c->step_i == 0 ? 1.0 : -(double)c->sign;
            double lv = RAMP_RATE * (t - c->t_phase);
            moved = u - c->ramp_u0;
            if (fabs(moved) > thr && fabs(c->v_slow) > move_speed(c)) {
                /* the level that started it, kept for the axis's way it went (0 up, 1 down) */
                if (c->step_i == 0) c->sign = moved > 0 ? 1 : -1;
                c->stiction[moved > 0 ? 0 : 1] = fabs(c->level);
                c->level = 0;
                next_sub(c, S_BRAKE);
                break;
            }
            if (lv > RAMP_MAX) {
                orf_cal_stop(c, ORF_WHY_STILL);
                return 0;
            }
            c->level = way * lv;
        } else {
            c->level = brake_level(c);
            if (still_for(c, t, 0.15)) {
                c->level = 0;
                if (c->step_i == 0) {
                    c->step_i = 1;
                    c->ramp_u0 = u;
                    next_sub(c, S_RAMP);
                } else {
                    c->phase = ORF_PH_STEPS;
                    c->step_i = 0;
                    /* the first step's level: a probe (0.02 over the start), or the one the previous pass's acceleration
                       gives for the steps' aim (orf_cal_start_prior: no probe again) */
                    c->step_net = c->prior_a > 0 && c->prior_lo > 0 ? c->prior_lo : 0.02;
                    next_sub(c, S_WAIT);
                }
            }
        }
        break;
    case ORF_PH_STEPS: {
        /* the steps (ORF_CAL_STEPS), then the updates' test (step_i ORF_CAL_STEPS) */
        int upd = c->step_i >= ORF_CAL_STEPS, upd2 = c->step_i > ORF_CAL_STEPS;
        OrfCalStep *s = upd2 ? &c->upd2 : upd ? &c->upd : &c->step[c->step_i], *k = upd2 ? &c->upd2_coast : upd ? &c->upd_coast : &c->coast[c->step_i];
        int dir_i = upd ? c->step_i - ORF_CAL_STEPS : c->step_i;
        if (c->sub == S_WAIT && c->a_quick > 0 && !c->returned && fabs(u - c->u_rest) > 0.2 * c->lim_u && (u - c->u_rest) * (dir_i % 2 ? -1 : 1) > 0) {
            /* the step would take it further from where it rested: back there first */
            c->returned = 1;
            c->target = c->u_rest;
            next_sub(c, S_RETURN);
        }
        if (c->sub == S_RETURN) {
            /* a soft spring and damper towards the target, made for the wheel's acceleration (a tenth of a second),
               over its start's friction; 2 s at most */
            double e = c->target - u;
            c->level = return_level(c, e);
            if (fabs(e) < 0.1 * c->lim_u && fabs(c->v_slow) < still_speed(c)) {
                if (c->still_since < 0) c->still_since = t;
                if (t - c->still_since > 0.15) {
                    c->level = 0;
                    next_sub(c, S_WAIT);
                }
            } else {
                c->still_since = -1;
            }
            if (t - c->t_phase > 2.0) {
                c->level = 0;
                next_sub(c, S_WAIT);
            }
            break;
        }
        if (c->sub == S_WAIT) {
            /* a step from rest */
            c->returned = 0;
            memset(s, 0, sizeof(*s));
            memset(k, 0, sizeof(*k));
            /* the updates' test: the third level up, its level sent again every 5 ms (a unit of 1/10,000 either way) */
            s->level = upd ? step_level(c, 4 + dir_i) : step_level(c, c->step_i);
            s->dir = dir_i % 2 ? -1 : 1;
            s->t0 = t;
            s->u0 = u;
            c->level = s->level;
            c->upd_last = t;
            c->upd_flip = 0;
            next_sub(c, S_STEP);
            if (s->n < ORF_CAL_SAMPLES) s->t[s->n] = 0, s->u[s->n] = 0, s->n++;
            break;
        }
        if (c->sub == S_STEP) {
            double T = t - s->t0;
            if (step_record(c, s, k, t, u)) {
                double net = fabs(s->level) - c->stiction[s->dir > 0 ? 0 : 1], d = fabs(s->u[s->n_drive - 1]);
                if (upd) {
                    /* its motion against the step of the same level at the same time: a device that cuts the force at
                       each update moved less (the sweep's sines then not sent) */
                    const OrfCalStep *r = &c->step[4 + dir_i];
                    int n = s->n_drive < r->n_drive ? s->n_drive : r->n_drive;
                    if (n > 8 && fabs(r->u[n - 1]) > 0 && fabs(s->u[n - 1]) / fabs(r->u[n - 1]) < 0.85) c->sw_skip = 1;
                }
                /* a quick reading: the axis's acceleration per level over the start (the delay taken as 10 ms); a pass
                   planned from the previous one keeps its reading */
                if (!upd && T > 0.03 && net > 0 && !(c->prior_a > 0)) {
                    double a = 2.0 * d / ((T - 0.01) * (T - 0.01));
                    c->a_quick = a / net;
                }
                c->level = 0;
                next_sub(c, S_COAST);
            } else if (upd) {
                if (t - c->upd_last >= UPDATE_EVERY) {
                    c->upd_last = t;
                    c->upd_flip = !c->upd_flip;
                }
                c->level = s->level + (c->upd_flip ? 1e-4 : -1e-4) * sgn(s->level);
            } else {
                c->level = s->level;
            }
            break;
        }
        if (c->sub == S_COAST) {
            /* the force off: the wheel coasts on its frictions, its damping and a spring of its own */
            if (k->n < ORF_CAL_SAMPLES) k->t[k->n] = t - k->t0, k->u[k->n] = u, k->n++;
            c->level = 0;
            if (t - k->t0 >= COAST_TIME || (c->v_mid * k->dir <= 0 && t - k->t0 > 0.03)) {
                k->n_drive = k->n;
                next_sub(c, S_BRAKE);
            }
            break;
        }
        /* S_BRAKE: to rest, then the next step (the first one's size made for the target motion) */
        c->level = brake_level(c);
        if (still_for(c, t, 0.15)) {
            c->level = 0;
            if (c->step_i == 0) {
                double d = fabs(s->u[s->n_drive - 1]), T = s->t[s->n_drive - 1];
                /* a step that lasted its whole time and moved too little to read (one stopped by the speed moved what
                   that speed allows, whatever its level) */
                if (d < 20 * thr && T >= STEP_TIME - 0.002 && c->step_net < 0.3) {
                    /* too small to read: three times the level, again */
                    c->step_net *= 3;
                    next_sub(c, S_WAIT);
                    break;
                }
                if (c->a_quick > 0) {
                    /* the steps aim at 40 % of the angle limit in their time: the first, a probe, again when its
                       level was a quarter off */
                    double target = 0.4 * c->lim_u / 2.0, net = 2.0 * target / (c->a_quick * STEP_TIME * STEP_TIME), was = c->step_net;
                    c->step_net = clampd(net, 0.01, 0.3);
                    if (!c->probed) {
                        c->probed = 1;
                        if (fabs(c->step_net / was - 1.0) > 0.25) {
                            next_sub(c, S_WAIT);
                            break;
                        }
                    }
                }
                curve_levels(c);
            }
            c->step_i++;
            if (c->step_i > ORF_CAL_STEPS + 1) {
                c->phase = ORF_PH_SWEEP;
                c->sw_k = 0;
                c->sw_u0 = u;
                c->target = c->u_rest;
                next_sub(c, S_RETURN);
            } else {
                next_sub(c, S_WAIT);
            }
        }
        break;
    }
    case ORF_PH_SWEEP: {
        /* small sines from 8 to 90 Hz, the wheel held about where it rests by a soft spring (a second's period): the
           response at each against what it sent (its resonance). Each frequency probed first at a small level (two
           cycles), then measured at the level that gives the motion aimed at (a resonance's rise is known before it is
           driven); none on a device that loses force at frequent updates (the sines need one a millisecond) */
        double kp = c->a_quick > 0 ? 39.5 / c->a_quick : 0, kd = c->a_quick > 0 ? 8.8 / c->a_quick : 0, hold;
        if (c->sub == S_RETURN) {
            double e = c->target - u;
            c->level = return_level(c, e);
            if ((fabs(e) < 0.1 * c->lim_u && fabs(c->v_slow) < still_speed(c)) || t - c->t_phase > 2.0) {
                if (c->still_since < 0) c->still_since = t;
                if (t - c->still_since > 0.1 || t - c->t_phase > 2.0) {
                    c->sw_u0 = u;
                    next_sub(c, S_SETTLE);
                    c->sw_t0 = t;
                    c->sw_f = sweep_freq(0);
                    c->sw_amp = 0;
                    if (c->sw_skip) c->sw_k = ORF_CAL_FREQS;
                }
            } else {
                c->still_since = -1;
            }
            if (c->sub == S_RETURN || c->sw_k < ORF_CAL_FREQS) break;
        }
        hold = c->sign * clampd(-kp * (u - c->sw_u0) - kd * c->v_ctl, -0.1, 0.1);
        if (c->sub == S_BRAKE) {
            /* a frequency the wheel answered too strongly: braked to rest, then the next one */
            c->level = brake_level(c);
            if (still_for(c, t, 0.1)) {
                c->level = 0;
                c->sw_k++;
                c->sw_f = sweep_freq(c->sw_k);
                c->sw_t0 = t;
                c->sw_u0 = u;
                c->sw_amp = 0;
                next_sub(c, S_SETTLE);
            }
            if (c->sw_k < ORF_CAL_FREQS) break;
        } else if (c->sw_k < ORF_CAL_FREQS && fabs(c->v) > 0.3 * c->lim_v) {
            /* the wheel goes faster than a third of the limit at a small level: a resonance there; that frequency's
               response the speed reached against a rigid wheel's at that level, the sines stopped */
            double f = c->sw_f, w = 2.0 * PI * f, a = c->sw_amp > 0 ? c->sw_amp : 0.0, rigid;
            double gl = c->sw_lr * c->sw_lr + c->sw_li * c->sw_li;
            if (!(a > 0) && gl > 0 && c->sw_n > 0) a = 2.0 * sqrt(gl) / c->sw_n;
            rigid = c->a_quick > 0 && a > 0 ? c->a_quick * a / w : 0.0;
            if (rigid > 0 && c->sw_done < ORF_CAL_FREQS) {
                /* the frequency the wheel rings at: the crossings of its mean position over the last 128 samples */
                int i, cross = 0, n = c->hist_n < ORF_CAL_HIST ? c->hist_n : ORF_CAL_HIST, prev = 0;
                double mean = 0, span;
                for (i = 0; i < n; i++) mean += c->hist_u[(c->hist_n - 1 - i) % ORF_CAL_HIST];
                mean /= n > 0 ? n : 1;
                for (i = 0; i < n; i++) {
                    /* past twice the axis's noise either way (its noise is not a crossing) */
                    double d = c->hist_u[(c->hist_n - 1 - i) % ORF_CAL_HIST] - mean, hy = 2.0 * noise_of(c);
                    int sg = d > hy ? 1 : d < -hy ? -1 : 0;
                    if (sg && prev && sg != prev) cross++;
                    if (sg) prev = sg;
                }
                span = n > 1 ? c->hist_t[(c->hist_n - 1) % ORF_CAL_HIST] - c->hist_t[(c->hist_n - n) % ORF_CAL_HIST] : 0;
                c->sw_H[c->sw_done][0] = fabs(c->v) / rigid;
                c->sw_H[c->sw_done][1] = span > 0 && cross >= 2 ? 0.5 * cross / span : 0.0;
                c->sw_fk[c->sw_done] = f;
                c->sw_A[c->sw_done] = a;
                c->sw_hot[c->sw_done] = 1;
                c->sw_done++;
            }
            c->sw_ur = c->sw_ui = c->sw_lr = c->sw_li = 0;
            c->sw_n = 0;
            c->level = 0;
            next_sub(c, S_BRAKE);
            break;
        }
        if (c->sw_k < ORF_CAL_FREQS) {
            double f = c->sw_f, w = 2.0 * PI * f, tt = t - c->sw_t0, cyc = tt * f, s = noise_of(c), qn = c->quantum > 0 ? c->quantum : Q16;
            int m = (int)ceil(0.15 * f), measuring = 0;
            double xt, ap, a, env;
            if (m < 3) m = 3;
            /* the motion aimed at: ten times the noise, three steps of the axis, within a quarter of the speed limit */
            xt = 10.0 * s;
            if (xt < 3.0 * qn) xt = 3.0 * qn;
            if (xt > 0.25 * c->lim_v / w) xt = 0.25 * c->lim_v / w;
            /* the probe: a fortieth of the level a rigid wheel would need (a resonance's rise, ten times, seen on a
               motor four times lighter than the whole), over its start's friction */
            ap = c->a_quick > 0 ? xt * w * w / c->a_quick / 40.0 : 0.0;
            ap += 0.5 * (c->stiction[0] + c->stiction[1]);
            if (ap > SWEEP_MAX) ap = SWEEP_MAX;
            /* cycles 0 to 1 in, 1 to 3 the probe read, 3 to 4 to the level found, 4 to 4 + m measured, one cycle out */
            if (cyc < 1.0) a = ap * 0.5 * (1.0 - cos(PI * cyc));
            else if (cyc < 3.0) a = ap, measuring = 1;
            else {
                if (c->sw_amp <= 0) {
                    /* the probe's response: the level for the motion aimed at */
                    double gl = c->sw_lr * c->sw_lr + c->sw_li * c->sw_li, gu = c->sw_ur * c->sw_ur + c->sw_ui * c->sw_ui, r = gl > 0 ? sqrt(gu / gl) : 0;
                    c->sw_amp = r > 0 ? xt / r : SWEEP_MAX;
                    if (c->sw_amp > SWEEP_MAX) c->sw_amp = SWEEP_MAX;
                    if (c->sw_amp < 0.2 * ap) c->sw_amp = 0.2 * ap;
                    c->sw_ur = c->sw_ui = c->sw_lr = c->sw_li = 0;
                    c->sw_n = 0;
                }
                if (cyc < 4.0) a = ap + (c->sw_amp - ap) * 0.5 * (1.0 - cos(PI * (cyc - 3.0)));
                else if (cyc < 4.0 + m) a = c->sw_amp, measuring = 2;
                else a = c->sw_amp * 0.5 * (1.0 + cos(PI * (cyc - 4.0 - m)));
            }
            env = a;
            c->level = c->sign * env * sin(w * tt) + hold;
            if (measuring) {
                double cs = cos(w * tt), sn = sin(w * tt), l = c->level * c->sign;
                c->sw_ur += u * cs, c->sw_ui -= u * sn;
                c->sw_lr += l * cs, c->sw_li -= l * sn;
                c->sw_n++;
            }
            if (cyc >= 5.0 + m) {
                /* this frequency's response: the axis's over the level's, kept when the motion was read (one and a half
                   times the noise and a step of the axis) and the sine's level was three times the start's friction at
                   least (30 November 2026: under it the wheel sticks and slips, its friction's response, not its own;
                   the PXN tester's dip from 8 to 30 Hz) */
                double den = c->sw_lr * c->sw_lr + c->sw_li * c->sw_li, amp = c->sw_n > 0 ? 2.0 * sqrt(c->sw_ur * c->sw_ur + c->sw_ui * c->sw_ui) / c->sw_n : 0;
                if (den > 0 && c->sw_n > 8 && amp > 1.5 * s && amp > qn && c->sw_amp >= 1.5 * (c->stiction[0] + c->stiction[1])) {
                    c->sw_H[c->sw_done][0] = (c->sw_ur * c->sw_lr + c->sw_ui * c->sw_li) / den;
                    c->sw_H[c->sw_done][1] = (c->sw_ui * c->sw_lr - c->sw_ur * c->sw_li) / den;
                    c->sw_fk[c->sw_done] = f;
                    c->sw_A[c->sw_done] = c->sw_amp;
                    c->sw_done++;
                }
                c->sw_ur = c->sw_ui = c->sw_lr = c->sw_li = 0;
                c->sw_n = 0;
                c->sw_amp = 0;
                c->sw_k++;
                c->sw_f = sweep_freq(c->sw_k);
                c->sw_t0 = t;
            }
        }
        if (c->sw_k >= ORF_CAL_FREQS) {
            c->level = 0;
            travel_start(c, u);
        }
        break;
    }
    case ORF_PH_SPRING: {
        /* held still on each side, then let go: a spring of the wheel's own software moves it from rest */
        OrfCalStep *k = &c->spr[c->step_i];
        if (c->sub == S_RETURN) {
            double e = c->target - u;
            c->level = return_level(c, e);
            if ((fabs(e) < 0.1 * c->lim_u && fabs(c->v_slow) < still_speed(c)) || t - c->t_phase > 2.0) {
                if (c->still_since < 0) c->still_since = t;
                if (t - c->still_since > 0.2 || t - c->t_phase > 2.0) {
                    memset(k, 0, sizeof(*k));
                    k->t0 = t;
                    k->u0 = u;
                    c->level = 0;
                    next_sub(c, S_COAST);
                }
            } else {
                c->still_since = -1;
            }
            break;
        }
        if (c->sub == S_COAST) {
            if (k->n < ORF_CAL_SAMPLES) k->t[k->n] = t - k->t0, k->u[k->n] = u, k->n++;
            c->level = 0;
            if (t - k->t0 >= 0.15) {
                k->n_drive = k->n;
                next_sub(c, S_BRAKE);
            }
            break;
        }
        c->level = brake_level(c);
        if (still_for(c, t, 0.15)) {
            c->level = 0;
            if (++c->step_i >= 2) {
                c->phase = ORF_PH_BACK;
                next_sub(c, S_WAIT);
            } else {
                c->target = c->u_rest - 0.5 * c->lim_u;
                next_sub(c, S_RETURN);
            }
        }
        break;
    }
    case ORF_PH_TRAVEL:
        travel_step(c, t, u);
        break;
    case ORF_PH_BACK:
        /* a moment at rest, the force off */
        c->level = 0;
        if (t - c->t_phase > 0.3) {
            c->phase = ORF_PH_DONE;
            c->state = ORF_CAL_DONE;
        }
        break;
    }
    if (c->state != ORF_CAL_RUNNING) return 0;
    {
        /* never more than the game itself will send (the card's Wheel force: orf_cal_set_cap), 0.6 at most */
        double cap = c->level_cap > 0 && c->level_cap < LEVEL_MAX ? c->level_cap : LEVEL_MAX, out = clampd(c->level, -cap, cap);
        /* the ramps', the brakes' and the returns' levels sent every 10 ms at most (a firmware that cuts its force at
           each update still gets them); a step's, a coast's and the sweep's at once */
        int held = c->sub == S_RAMP || c->sub == S_BRAKE || c->sub == S_RETURN || c->phase == ORF_PH_TRAVEL;
        if (held && out != 0 && c->t_sent > 0 && t - c->t_sent < 0.01) return c->sent;
        c->sent = out;
        c->t_sent = t;
        return out;
    }
}

/* ---- the fits ---- */

/* The motion under a unit acceleration that arrives through a first order filter tf, against a damping beta and a
   spring kappa (from where the step starts), from rest, at the times s >= 0 (s < 0: nothing): b[] at 0.1 ms steps up
   to BASIS_N. */
#define BASIS_DT 1e-4
#define BASIS_N 4000
static void basis(double tf, double beta, double kappa, double *b) {
    double v = 0, x = 0, g = 0;
    int i;
    b[0] = 0;
    for (i = 1; i < BASIS_N; i++) {
        double dt = BASIS_DT;
        if (tf > 0) g += (1.0 - g) * (1.0 - exp(-dt / tf));
        else g = 1.0;
        v += (g - beta * v - kappa * x) * dt;
        x += v * dt;
        b[i] = x;
    }
}

static double basis_at(const double *b, double s) {
    double f;
    int i;
    if (s <= 0) return 0;
    f = s / BASIS_DT;
    i = (int)f;
    if (i >= BASIS_N - 1) return b[BASIS_N - 1];
    return b[i] + (f - i) * (b[i + 1] - b[i]);
}

/* One step's acceleration for a basis and a delay (least squares), its residual over its motion's size. */
static double step_fit(const OrfCalStep *s, const double *b, double tau, double *a) {
    double sbb = 0, sby = 0, syy = 0, r = 0, ak;
    int i;
    for (i = 0; i < s->n_drive; i++) {
        double bb = basis_at(b, s->t[i] - tau), y = s->u[i];
        sbb += bb * bb, sby += bb * y, syy += y * y;
    }
    ak = sbb > 0 ? sby / sbb : 0;
    for (i = 0; i < s->n_drive; i++) {
        double e = s->u[i] - ak * basis_at(b, s->t[i] - tau);
        r += e * e;
    }
    if (a) *a = ak;
    return syy > 0 ? r / syy : 1.0;
}

/* The steps' residual for a delay, a filter and a damping (each step's acceleration fitted), each step's weight its
   own motion; their accelerations in a[]. A step too short to tell (under 8 samples) is left out. */
static double steps_residual(const OrfCal *c, const double *b, double tau, double *a) {
    double total = 0;
    int k;
    for (k = 0; k < ORF_CAL_STEPS; k++) {
        const OrfCalStep *s = &c->step[k];
        double ak = 0;
        if (s->n_drive < 8) {
            if (a) a[k] = 0;
            continue;
        }
        total += step_fit(s, b, tau, &ak);
        if (a) a[k] = ak;
    }
    return total;
}

/* A step's acceleration with its own delay, searched from 4 ms before the common one to 10 ms after it (a device that
   takes an update every few milliseconds starts each step at its own time); its delay in *tk. */
static double step_fit_own(const OrfCalStep *s, const double *b, double tau, double *a, double *tk) {
    double best = 1e30, bt = tau, ba = 0;
    int i;
    for (i = -16; i <= 40; i++) {
        double tt = tau + 0.00025 * i, ak, r;
        if (tt < 0) continue;
        r = step_fit(s, b, tt, &ak);
        if (r < best) best = r, bt = tt, ba = ak;
    }
    *a = ba;
    if (tk) *tk = bt;
    return best;
}

/* The coast's deceleration (signed) with the damping known: u = u_c + v_c phi1 - D phi2 from the force's end; its
   samples while the wheel keeps its way. Returns 0 without enough of them. */
static int coast_fit(const OrfCalStep *k, double start, double beta, double *D, double *u_mean, double *v_mean) {
    double M[3][3] = {{0}}, R[3] = {0}, x[3];
    int i, n = 0, r, cc;
    for (i = 0; i < k->n_drive; i++) {
        double s = k->t[i] - start, p1, p2, f[3];
        if (s < 0) continue;
        if (beta > 1e-6) {
            p1 = (1.0 - exp(-beta * s)) / beta;
            p2 = (s - p1) / beta;
        } else {
            p1 = s;
            p2 = 0.5 * s * s;
        }
        f[0] = 1, f[1] = p1, f[2] = -p2;
        for (r = 0; r < 3; r++) {
            for (cc = 0; cc < 3; cc++) M[r][cc] += f[r] * f[cc];
            R[r] += f[r] * k->u[i];
        }
        n++;
    }
    if (n < 12) return 0;
    /* 3 x 3 by elimination */
    for (r = 0; r < 3; r++) {
        int p = r, q;
        for (q = r + 1; q < 3; q++)
            if (fabs(M[q][r]) > fabs(M[p][r])) p = q;
        if (fabs(M[p][r]) < 1e-18) return 0;
        if (p != r) {
            double tmp[3], tr;
            memcpy(tmp, M[p], sizeof(tmp));
            memcpy(M[p], M[r], sizeof(tmp));
            memcpy(M[r], tmp, sizeof(tmp));
            tr = R[p], R[p] = R[r], R[r] = tr;
        }
        for (q = r + 1; q < 3; q++) {
            double f = M[q][r] / M[r][r];
            for (cc = r; cc < 3; cc++) M[q][cc] -= f * M[r][cc];
            R[q] -= f * R[r];
        }
    }
    for (r = 2; r >= 0; r--) {
        double s = R[r];
        for (cc = r + 1; cc < 3; cc++) s -= M[r][cc] * x[cc];
        x[r] = s / M[r][r];
    }
    *D = x[2];
    *u_mean = x[0];
    *v_mean = x[1];
    return 1;
}

/* The delay, the filter and the damping with a spring kappa known: a grid, then finer around the best; the steps'
   accelerations in a[]. */
static double fit_dynamics(const OrfCal *c, double kappa, double *b, double *bt, double *bf, double *bb, double *a) {
    static const double tfs[] = {0, 0.0005, 0.001, 0.0015, 0.002, 0.003, 0.004, 0.006, 0.008, 0.012, 0.016, 0.024};
    static const double betas[] = {0, 0.25, 0.5, 1, 2, 3, 5, 8, 12, 20, 30};
    double best = 1e30;
    int i, j;
    for (i = 0; i < (int)(sizeof(tfs) / sizeof(tfs[0])); i++) {
        for (j = 0; j < (int)(sizeof(betas) / sizeof(betas[0])); j++) {
            int ti;
            basis(tfs[i], betas[j], kappa, b);
            for (ti = 0; ti <= 160; ti++) {
                double tau = 0.00025 * ti, r = steps_residual(c, b, tau, 0);
                if (r < best) best = r, *bt = tau, *bf = tfs[i], *bb = betas[j];
            }
        }
    }
    {
        double t0 = *bt, f0 = *bf, b0 = *bb;
        int fi, bi, ti;
        for (fi = -4; fi <= 4; fi++) {
            double tf = f0 * (1.0 + 0.125 * fi);
            if (f0 == 0 && fi != 0) tf = 0.00025 * (fi > 0 ? fi : -fi);
            for (bi = -6; bi <= 6; bi++) {
                double be = b0 > 0 ? b0 * pow(1.15, bi) : 0.05 * (bi > 0 ? bi : -bi);
                basis(tf, be, kappa, b);
                for (ti = -10; ti <= 10; ti++) {
                    double tau = t0 + 0.00005 * ti, r;
                    if (tau < 0) continue;
                    r = steps_residual(c, b, tau, 0);
                    if (r < best) best = r, *bt = tau, *bf = tf, *bb = be;
                }
            }
        }
    }
    basis(*bf, *bb, kappa, b);
    steps_residual(c, b, *bt, a);
    return best;
}

/* The coasts and the wheel let go from rest each side: their decelerations against the wheel's way and where it was,
   D = q sgn(v) + p u (p: a spring of the wheel's software, towards the axis's centre; the sides' release moves towards
   the centre, the coasts away from it, which tells the spring from the friction). A record whose wheel did not move
   tells nothing. */
static void fit_coasts(const OrfCal *c, double start, double beta, double *q, double *p) {
    double Mq[2][2] = {{0}}, Rq[2] = {0}, um[ORF_CAL_STEPS + 2], Dk[ORF_CAL_STEPS + 2], vk[ORF_CAL_STEPS + 2], umin = 1, umax = -1;
    double qn = c->quantum > 0 ? c->quantum : Q16;
    int n = 0, k;
    *q = *p = 0;
    for (k = 0; k < ORF_CAL_STEPS + 2; k++) {
        const OrfCalStep *r = k < ORF_CAL_STEPS ? &c->coast[k] : &c->spr[k - ORF_CAL_STEPS];
        double D, u0, v0;
        if (r->n_drive < 12 || fabs(r->u[r->n_drive - 1] - r->u[0]) < 5.0 * qn || fabs(r->u[r->n_drive - 1] - r->u[0]) < 10.0 * c->noise) continue;
        if (!coast_fit(r, start, beta, &D, &u0, &v0)) continue;
        um[n] = u0, Dk[n] = D, vk[n] = v0;
        if (um[n] < umin) umin = um[n];
        if (um[n] > umax) umax = um[n];
        n++;
    }
    for (k = 0; k < n; k++) {
        double f0 = sgn(vk[k]), f1 = um[k];
        Mq[0][0] += f0 * f0, Mq[0][1] += f0 * f1, Mq[1][1] += f1 * f1;
        Rq[0] += f0 * Dk[k], Rq[1] += f1 * Dk[k];
    }
    Mq[1][0] = Mq[0][1];
    if (n >= 3 && umax - umin > 0.02) {
        double det = Mq[0][0] * Mq[1][1] - Mq[0][1] * Mq[1][0];
        if (fabs(det) > 1e-12) {
            *q = (Rq[0] * Mq[1][1] - Rq[1] * Mq[0][1]) / det;
            *p = (Mq[0][0] * Rq[1] - Mq[1][0] * Rq[0]) / det;
        }
    } else if (n >= 1 && Mq[0][0] > 0) {
        *q = Rq[0] / Mq[0][0];
    }
}

/* The drive's curve: the steps' forces F (their acceleration plus the friction's, which the coasts measured with the
   force off) against F = A ((|L| - d) / (1 - d))^p, a grid of the dead zone d under the smallest level and, for each,
   ln F against ln of the share past it by least squares. Returns the rms of ln F's residual; A, d, p in *pa, *pd, *pp
   (p 1: the line's own d and A). */
static double fit_power(const double *lv, const double *F, int n, int free_p, double *pa, double *pd, double *pp) {
    double lmin = 1e9, best = 1e30, d;
    int i;
    for (i = 0; i < n; i++)
        if (lv[i] < lmin) lmin = lv[i];
    *pa = 0, *pd = 0, *pp = 1;
    for (d = 0; d < lmin - 0.002 && d <= 0.2; d += 0.0005) {
        double sx = 0, sy = 0, sxx = 0, sxy = 0, m = 0, la, p = 1, e = 0;
        for (i = 0; i < n; i++) {
            double x = (lv[i] - d) / (1.0 - d);
            if (!(x > 0) || !(F[i] > 0)) continue;
            sx += log(x), sy += log(F[i]), sxx += log(x) * log(x), sxy += log(x) * log(F[i]), m += 1;
        }
        if (m < 3) continue;
        if (free_p && m * sxx - sx * sx > 1e-12) p = (m * sxy - sx * sy) / (m * sxx - sx * sx);
        if (p < 0.4) p = 0.4;
        if (p > 2.5) p = 2.5;
        la = (sy - p * sx) / m;
        for (i = 0; i < n; i++) {
            double x = (lv[i] - d) / (1.0 - d), r;
            if (!(x > 0) || !(F[i] > 0)) continue;
            r = log(F[i]) - la - p * log(x);
            e += r * r;
        }
        e = sqrt(e / m);
        if (e < best) best = e, *pa = exp(la), *pd = d, *pp = p;
    }
    return best;
}

/* The force curve from the steps: each level's force (its acceleration plus the friction's, over A) against its share
   past the dead zone; linear within 3 % (rms of the shares past a tenth of the range): none; else the shares that give
   10, 20, 30, 45 and 60 % of the force, read between the points (the last two's line past them). */
static void fit_curve(OrfCalResult *res, const double *lv, const double *fc, int n) {
    static const double outs[5] = {0.1, 0.2, 0.3, 0.45, 0.6};
    double x[ORF_CAL_STEPS], f[ORF_CAL_STEPS], e = 0;
    int i, j, m = 0, ne = 0;
    for (i = 0; i < n; i++) {
        double xi = res->dead < 1 ? (lv[i] - res->dead) / (1.0 - res->dead) : 0.0;
        if (!(xi > 0) || !(fc[i] > 0)) continue;
        x[m] = xi, f[m] = fc[i], m++;
        if (xi > 0.1) e += (fc[i] - xi) / xi * (fc[i] - xi) / xi, ne++;
    }
    /* sorted by the force */
    for (i = 1; i < m; i++)
        for (j = i; j > 0 && f[j] < f[j - 1]; j--) {
            double t = f[j];
            f[j] = f[j - 1], f[j - 1] = t;
            t = x[j], x[j] = x[j - 1], x[j - 1] = t;
        }
    res->lin_rms = ne ? sqrt(e / ne) : 0.0;
    memset(res->curve, 0, sizeof(res->curve));
    if (res->curve_exp != 1.0 && res->curve_exp > 0) {
        /* the power law: its share past the dead zone x = y^(1/p) for each force y; how far it is from the line, over
           the levels the game uses (10 to 60 %). Only where it was read (30 November 2026): past half again the highest
           force a step reached, the inverse goes on in proportion to (1, 1), never the power law guessed from a few
           percent (the PXN tester's: its steps reached 9 % of its force, the law was taken up to 60 %) */
        double p = res->curve_exp, ee = 0, ytop = 0;
        int nk = 0;
        for (i = 0; i < m; i++)
            if (f[i] > ytop) ytop = f[i];
        for (i = 0; i < 5; i++) {
            double d = (pow(outs[i], p) - outs[i]) / outs[i];
            if (outs[i] <= 1.5 * ytop || i == 0) {
                res->curve[i] = clampd(pow(outs[i], 1.0 / p), 0.005, 1.0);
                ee += d * d, nk++;
            } else {
                double y0 = outs[i - 1], x0 = res->curve[i - 1];
                res->curve[i] = clampd(x0 + (outs[i] - y0) * (1.0 - x0) / (1.0 - y0), 0.005, 1.0);
            }
        }
        res->lin_rms = nk ? sqrt(ee / nk) : 0.0;
        return;
    }
    if (m < 4 || res->lin_rms < 0.03) return;
    for (i = 0; i < 5; i++) {
        double y = outs[i], xv;
        for (j = 0; j < m && f[j] < y; j++) {
        }
        if (j == 0) xv = f[0] > 0 ? x[0] * y / f[0] : y;
        else if (j < m) xv = x[j - 1] + (x[j] - x[j - 1]) * (y - f[j - 1]) / (f[j] - f[j - 1] > 1e-9 ? f[j] - f[j - 1] : 1e-9);
        else xv = x[m - 1] + (m >= 2 && f[m - 1] - f[m - 2] > 1e-9 ? (x[m - 1] - x[m - 2]) / (f[m - 1] - f[m - 2]) : 1.0) * (y - f[m - 1]);
        res->curve[i] = clampd(xv, 0.005, 1.0);
    }
    /* never decreasing */
    for (i = 1; i < 5; i++)
        if (res->curve[i] < res->curve[i - 1]) res->curve[i] = res->curve[i - 1];
}

/* A line y = a + b x through n points (least squares): b, its standard deviation from the residual, the residual's rms. */
static double line_fit(const double *x, const double *y, int n, double *a, double *sd, double *rms) {
    double sx = 0, sy = 0, sxx = 0, sxy = 0, d, b, r = 0;
    int i;
    *a = 0, *sd = 1e9, *rms = 0;
    if (n < 2) return 0;
    for (i = 0; i < n; i++) sx += x[i], sy += y[i], sxx += x[i] * x[i], sxy += x[i] * y[i];
    d = n * sxx - sx * sx;
    if (!(d > 1e-15)) return 0;
    b = (n * sxy - sx * sy) / d;
    *a = (sy - b * sx) / n;
    for (i = 0; i < n; i++) {
        double e = y[i] - *a - b * x[i];
        r += e * e;
    }
    *rms = sqrt(r / n);
    *sd = n > 2 ? sqrt(r / (n - 2) * n / d) : 1e9;
    return b;
}

/* The travel's fit: for each speed, the level at each of TB angles going up and coming down (their means), then
   (up + down) / 2 against the angle (a spring's slope, what is left around it the cogging) on each side apart and
   together, and (up - down) / 2 (its friction and damping at that speed); the friction and the damping from the three
   speeds' line. Each value's uncertainty: the spread of its estimates (speeds, sides) and the lines' own. */
#define TB 24
static void fit_travel(const OrfCal *c, OrfCalResult *r) {
    double sk[2 * ORF_CAL_SPEEDS + ORF_CAL_SPEEDS], fsp[ORF_CAL_SPEEDS], fv[ORF_CAL_SPEEDS], cogq = 0, off = 0, ksum = 0, ksd2 = 0;
    int j, nk = 0, ns = 0, ncog = 0;
    if (c->tr_n < 100 || !(c->tr_span > 0)) return;
    for (j = 0; j < ORF_CAL_SPEEDS; j++) {
        double su[TB] = {0}, sd[TB] = {0}, vu[TB] = {0}, vd[TB] = {0}, xs[TB], S[TB], D[TB], V[TB], a, b, sdv, rms, w = 2.0 * 0.95 * c->tr_span / TB;
        int nu[TB] = {0}, nd[TB] = {0}, i, m = 0;
        for (i = 0; i < c->tr_n; i++) {
            int k = c->tr_k[i], bin;
            if (k / 2 != j) continue;
            bin = (int)floor((c->tr_x[i] + 0.95 * c->tr_span) / w);
            if (bin < 0 || bin >= TB) continue;
            /* the acceleration the servo left taken off with the inertia the steps found (1 / A per unit) */
            if (c->tr_sv[i] > 0) su[bin] += c->tr_l[i] - (c->a_quick > 0 ? c->tr_sa[i] / c->a_quick : 0), vu[bin] += c->tr_sv[i], nu[bin]++;
            else if (c->tr_sv[i] < 0) sd[bin] += c->tr_l[i] - (c->a_quick > 0 ? c->tr_sa[i] / c->a_quick : 0), vd[bin] += c->tr_sv[i], nd[bin]++;
        }
        for (i = 0; i < TB; i++) {
            if (nu[i] < 3 || nd[i] < 3) continue;
            xs[m] = -0.95 * c->tr_span + (i + 0.5) * w;
            S[m] = 0.5 * (su[i] / nu[i] + sd[i] / nd[i]);
            D[m] = 0.5 * (su[i] / nu[i] - sd[i] / nd[i]);
            V[m] = 0.5 * (vu[i] / nu[i] - vd[i] / nd[i]);
            m++;
        }
        if (m < 8) continue;
        b = line_fit(xs, S, m, &a, &sdv, &rms);
        sk[nk++] = b;
        ksum += b / (sdv * sdv);
        ksd2 += 1.0 / (sdv * sdv);
        cogq += rms * rms, ncog++;
        off += a;
        {
            /* each side apart (a spring pulls both ways alike; a weight or a cogging does not) */
            int h, i0;
            for (h = 0; h < 2; h++) {
                double xh[TB], sh[TB], ah, sdh, rh;
                int mh = 0;
                for (i0 = 0; i0 < m; i0++)
                    if ((h == 0 && xs[i0] < 0) || (h == 1 && xs[i0] > 0)) xh[mh] = xs[i0], sh[mh] = S[i0], mh++;
                if (mh >= 4) sk[nk++] = line_fit(xh, sh, mh, &ah, &sdh, &rh);
            }
        }
        {
            double fm = 0, vm = 0;
            for (i = 0; i < m; i++) fm += D[i], vm += V[i];
            fsp[ns] = fm / m, fv[ns] = vm / m;
            r->tr_fric[ns] = fsp[ns], r->tr_speed[ns] = fv[ns];
            ns++;
        }
    }
    if (nk < 3 || ns < 2) return;
    r->travel = 1;
    r->tr_span = c->tr_span;
    {
        /* the spring: the speeds' lines weighted by their own uncertainty; its uncertainty the larger of theirs and the
           spread of every estimate (sides included) */
        double k = ksum / ksd2, sp = 0;
        int i;
        for (i = 0; i < nk; i++) sp += (sk[i] - k) * (sk[i] - k);
        sp = sqrt(sp / (nk - 1) / nk);
        r->tr_spring = k;
        r->tr_spring_sd = sp > sqrt(1.0 / ksd2) ? sp : sqrt(1.0 / ksd2);
    }
    r->tr_cog = ncog ? sqrt(cogq / ncog) : 0.0;
    r->tr_offset = ncog ? off / ncog : 0.0;
    {
        double a, sdv, rms;
        double b = line_fit(fv, fsp, ns, &a, &sdv, &rms);
        if (b < 0) b = 0, a = fsp[0];
        r->tr_damp = b;
        r->tr_fric0 = a > 0 ? a : 0;
        r->tr_damp_sd = ns > 2 ? sdv : 0.25 * b;
    }
}

int orf_cal_result(OrfCal *c, OrfCalResult *res) {
    double *b = malloc(sizeof(double) * BASIS_N);
    double best, bt = 0, bf = 0, bb = 0, a[ORF_CAL_STEPS], A, dz, q = 0, p = 0, kappa = 0, sd[2], cd[2];
    double lv[ORF_CAL_STEPS], fc[ORF_CAL_STEPS];
    int k, ok = 1, nc = 0;
    memset(res, 0, sizeof(*res));
    res->curve_exp = 1.0;
    res->sign = c->sign;
    res->noise = c->noise;
    res->quantum = c->quantum;
    res->noise_fx = c->noise_fx;
    res->duration = c->t_now - c->t_start;
    res->pass = c->pass;
    if (!b) return 0;
    fit_travel(c, res);
    for (k = 0; k < 4; k++)
        if (c->step[k].n_drive < 20) ok = 0;
    if (c->state != ORF_CAL_DONE) {
        free(b);
        c->why = ORF_WHY_FIT;
        return 0;
    }
    A = 0;
    if (!ok) {
        /* the steps too short to read (play in its gears, a resonance): what the rest, the updates and the sweep showed
           is still read */
        res->rigid = 0;
        goto sweep;
    }
    /* first without a spring; with the coasts' spring when they find one (a spring of the wheel's software pulls the
       steps back as they go: their fit needs it) */
    best = fit_dynamics(c, 0, b, &bt, &bf, &bb, a);
    fit_coasts(c, bt + 3.0 * bf + 0.004, bb, &q, &p);
    if (p > 1.0) {
        kappa = p;
        best = fit_dynamics(c, kappa, b, &bt, &bf, &bb, a);
        fit_coasts(c, bt + 3.0 * bf + 0.004, bb, &q, &p);
    }
    {
        /* each step again with its own delay: the accelerations, the delays' spread (a device's hold) */
        double tmin = 1e9, tmax = -1e9, tsum = 0, nk = 0, rsum = 0;
        for (k = 0; k < ORF_CAL_STEPS; k++) {
            double tk = bt;
            if (c->step[k].n_drive < 8) continue;
            rsum += step_fit_own(&c->step[k], b, bt, &a[k], &tk);
            if (kappa > 0) a[k] += kappa * c->step[k].u0;
            if (tk < tmin) tmin = tk;
            if (tk > tmax) tmax = tk;
            tsum += tk, nk += 1;
        }
        if (nk > 0) {
            res->hold = tmax - tmin;
            /* the loop's delay the mean of the steps' (a hold's half on average) */
            bt = tsum / nk;
            best = rsum;
        }
    }
    res->latency = bt;
    res->filter = bf;
    res->fit_rms = sqrt(best / ORF_CAL_STEPS);
    /* each way (the even steps up, the odd down): a = s |L| + c over its levels, least squares */
    for (k = 0; k < 2; k++) {
        double sl = 0, sa = 0, sll = 0, sla = 0, n = 0;
        int i;
        for (i = k; i < ORF_CAL_STEPS; i += 2) {
            const OrfCalStep *s = &c->step[i];
            double l = fabs(s->level), ai = a[i] * s->dir;
            if (s->n_drive < 8 || a[i] == 0) continue;
            sl += l, sa += ai, sll += l * l, sla += l * ai, n += 1;
        }
        {
            double d = n * sll - sl * sl;
            sd[k] = n >= 2 && d > 1e-12 ? (n * sla - sl * sa) / d : 0.0;
            cd[k] = n > 0 ? (sa - sd[k] * sl) / n : 0.0;
        }
    }
    /* the dead zone, the acceleration, the frictions */
    A = 0, dz = 0;
    for (k = 0; k < 2; k++) {
        double d = sd[k] > 0 ? -(cd[k] + q) / sd[k] : 0;
        if (d < 0) d = 0;
        dz += 0.5 * d;
        A += 0.5 * sd[k] * (1.0 - d);
    }
    if (!(A > 0)) {
        A = 0;
        res->rigid = 0;
        goto sweep;
    }
    /* a drive whose force is not in proportion to its level (a cheap wheel's curve): F = A x^p fits its steps clearly
       better than the line, over levels a factor 1.6 apart at least, on steps the model fits (a rigid wheel's): its A
       (at level 1 on that curve) and its dead zone; the curve's inverse below (fit_curve). Not with a spring of its
       software (more than 0.05 of a level per unit: it bends the steps' forces; said, its curve read once it is off) */
    res->curve_exp = 1.0;
    if (!(p > 0.05 * A) && res->fit_rms <= 0.03) {
        double F[ORF_CAL_STEPS], L[ORF_CAL_STEPS], a1, d1, p1, ap, dp, pp, e1, ep, lo = 1e9, hi = 0;
        int n = 0;
        for (k = 0; k < ORF_CAL_STEPS; k++) {
            const OrfCalStep *s = &c->step[k];
            if (s->n_drive < 8 || a[k] == 0) continue;
            L[n] = fabs(s->level), F[n] = a[k] * s->dir + q;
            if (L[n] < lo) lo = L[n];
            if (L[n] > hi) hi = L[n];
            n++;
        }
        if (n >= 4) {
            e1 = fit_power(L, F, n, 0, &a1, &d1, &p1);
            ep = fit_power(L, F, n, 1, &ap, &dp, &pp);
            if (ap > 0 && fabs(pp - 1.0) >= 0.1 && ep < 0.6 * e1 && (hi - dp) > 1.6 * (lo - dp)) {
                A = ap, dz = dp;
                res->curve_exp = pp;
            }
        }
    }
    if (dz < 0.004) dz = 0;
    {
        /* a dead zone is a level under which the drive gives nothing: the ramp could not start the wheel below it. A
           "dead zone" past the level that started it (and the axis's noise's) is the steps' own bias (a software's
           smooth friction, a simulated inertia's lag): none, the acceleration the line's slope alone */
        double ls = 0.5 * (c->stiction[0] + c->stiction[1]);
        res->dead_checked = 1;
        if (dz > 0 && dz > 1.3 * ls + 0.002) {
            A = A / (1.0 - dz);
            dz = 0;
            res->dead_checked = 0;
        }
    }
    res->accel = A;
    res->dead = dz;
    res->friction = q > 0 ? q / A : 0;
    res->spring = p > 0 ? p / A : 0;
    res->damping = bb / A;
    if (res->travel && dz > 0) {
        /* the travel's levels are the drive's: its dead zone in them (the friction's), its force (1 - d) of the rest */
        int j;
        res->tr_fric0 = res->tr_fric0 > dz ? (res->tr_fric0 - dz) / (1.0 - dz) : 0.0;
        res->tr_damp /= 1.0 - dz, res->tr_damp_sd /= 1.0 - dz;
        res->tr_spring /= 1.0 - dz, res->tr_spring_sd /= 1.0 - dz, res->tr_cog /= 1.0 - dz;
        for (j = 0; j < ORF_CAL_SPEEDS; j++) res->tr_fric[j] = res->tr_fric[j] > dz ? (res->tr_fric[j] - dz) / (1.0 - dz) : 0.0;
    }
    if (res->travel) {
        /* the travel's friction and damping (read at the speeds a car turns the wheel, both ways, over a large part of
           its travel) rather than the steps' (a few hundredths of a second from rest) */
        res->damping = res->tr_damp;
        res->friction = res->tr_fric0;
        /* the spring: only a slope clearly past its uncertainty (three times it) and past half a percent of the force
           at a quarter turn (under it, nobody feels it): a cogging, a reaction or the noise is not taken for one */
        {
            double quarter = 90.0 / c->half_deg;
            res->spring = res->tr_spring > 3.0 * res->tr_spring_sd && res->tr_spring * quarter > 0.005 ? res->tr_spring : 0.0;
        }
    }
    {
        double ls = 0.5 * (c->stiction[0] + c->stiction[1]), fs = dz < 1 ? (ls - dz) / (1.0 - dz) : 0;
        res->stiction = fs > res->friction ? fs : res->friction;
    }
    /* the force curve: each step's force against its level */
    for (k = 0; k < ORF_CAL_STEPS; k++) {
        const OrfCalStep *s = &c->step[k];
        if (s->n_drive < 8 || a[k] == 0) continue;
        lv[nc] = fabs(s->level);
        fc[nc] = (a[k] * s->dir + q) / A * (1.0 - dz) / (1.0 - dz);
        if (lv[nc] > res->l_max) res->l_max = lv[nc];
        res->curve_l[nc] = lv[nc], res->curve_f[nc] = fc[nc];
        nc++;
    }
    res->n_curve = nc;
    fit_curve(res, lv, fc, nc);
    if (res->fit_rms > 0.03) memset(res->curve, 0, sizeof(res->curve));
    res->rigid = res->fit_rms <= 0.05;
    /* the updates: the step sent again every 5 ms against the line of its way at its level */
    if (c->upd.n_drive >= 8) {
        double au = 0, pred = sd[0] * fabs(c->upd.level) + cd[0], loss;
        step_fit_own(&c->upd, b, bt, &au, 0);
        if (kappa > 0) au += kappa * c->upd.u0;
        loss = pred > 0 ? 1.0 - au * c->upd.dir / pred : 0.0;
        if (c->upd2.n_drive >= 8) {
            /* the same test the other way: a firmware that loses force does it both ways; a reading's scatter (a
               cogging, a simulated inertia's reaction) not: the smaller of the two, none when they disagree in sign */
            double a2 = 0, p2 = sd[1] * fabs(c->upd2.level) + cd[1], l2;
            step_fit_own(&c->upd2, b, bt, &a2, 0);
            if (kappa > 0) a2 += kappa * c->upd2.u0;
            l2 = p2 > 0 ? 1.0 - a2 * c->upd2.dir / p2 : 0.0;
            loss = loss > 0 && l2 > 0 ? (loss < l2 ? loss : l2) : 0.0;
        }
        res->update_loss = loss;
        if (loss > 0.04) {
            /* a force cut at each update: loss x 5 ms each; the interval that keeps 95 % of it, in ticks of 2.5 ms */
            double cut = loss * UPDATE_EVERY, iv = cut / 0.05;
            iv = ceil(iv / 0.0025 - 1e-6) * 0.0025;
            res->update = clampd(iv, 0.0025, 0.02);
        }
    }
sweep:
    free(b);
    /* the sweep: each response over a rigid wheel's of the delay, the filter and the damping found (a frequency stopped
       on its speed: its ringing alone, without a rigid wheel's fit) */
    for (k = 0; k < c->sw_done; k++) {
        double f = c->sw_fk[k], w = 2.0 * PI * f, Hr = c->sw_H[k][0], Hi = c->sw_H[k][1];
        if (c->sw_hot[k] || !(A > 0)) {
            /* stopped on its speed: the motion's gain over a rigid wheel's (the speed reached at that level) */
            res->freq[k] = f;
            res->resp[k] = c->sw_hot[k] ? Hr : 0.0;
            (void)w;
            continue;
        }
        /* M = A e^(-i w tau) / ((1 + i w tf) (-w^2 + i w beta)) */
        double dr = -w * w - w * w * bb * bf, di = w * bb - w * w * w * bf; /* (1 + i w tf)(-w^2 + i w b) */
        double ph = -w * bt, mr = A * (cos(ph) * dr + sin(ph) * di) / (dr * dr + di * di), mi = A * (sin(ph) * dr - cos(ph) * di) / (dr * dr + di * di);
        double m2 = mr * mr + mi * mi;
        res->freq[k] = f;
        res->resp[k] = m2 > 0 ? sqrt((Hr * Hr + Hi * Hi) / m2) : 0.0;
        if (res->curve_exp != 1.0 && res->curve_exp > 0 && c->sw_A[k] > 0) {
            /* a drive's curve: a sine of level a gives the fundamental of A sgn |a sin|^p, kappa(p) a^p, not A a */
            double pe = res->curve_exp, kap = 2.0 / sqrt(PI) * exp(lgamma(0.5 * pe + 1.0) - lgamma(0.5 * pe + 1.5));
            res->resp[k] /= kap * pow(c->sw_A[k], pe - 1.0);
        }
    }
    res->n_freq = c->sw_done;
    {
        /* a frequency stopped on its speed: the wheel rang at its resonance when that speed was HOT_RISE times a rigid
           wheel's at the level sent (30 November 2026: before, any stop was taken for a resonance, at the frequency its
           motion crossed its mean: the PXN tester's wheel, stuck by its friction under the probe's level and then broken
           free past a third of the speed limit, gave a "resonance" at 8 Hz, the sweep's own first frequency); the highest
           ringing read is taken (the noise's hysteresis can only miss crossings), a cut of 18 dB there (its height is not
           read: a ringing that tripped a third of the speed limit at a fortieth of a rigid wheel's level rose by ten and
           more) */
        double ring = 0;
        for (k = 0; k < c->sw_done; k++)
            if (c->sw_hot[k] && c->sw_H[k][0] >= HOT_RISE && c->sw_H[k][1] > 5.0 && c->sw_H[k][1] > ring) ring = c->sw_H[k][1];
        if (ring > 0) {
            res->res_hz = ring;
            res->res_peak = 8.0;
        }
    }
    if (!(res->res_hz > 0)) {
        int km = -1, pass;
        double best_r = 1.5;
        /* an interior peak first (higher than both its neighbours), else the last frequency's past twice the rigid's */
        /* the frequencies stopped on their speed are left out (the speed read then is the resonance's ringing, at its
           own frequency): their responses tell there is one, not where */
        int idx[ORF_CAL_FREQS], n = 0, j;
        for (k = 0; k < res->n_freq; k++)
            if (!c->sw_hot[k]) idx[n++] = k;
        for (pass = 0; pass < 2 && km < 0; pass++)
            for (j = 0; j < n; j++) {
                int k0 = idx[j];
                int interior = j > 0 && j + 1 < n && res->resp[idx[j - 1]] < res->resp[k0] && res->resp[idx[j + 1]] < res->resp[k0];
                int edge = j + 1 == n && j > 0 && res->resp[idx[j - 1]] < res->resp[k0] && res->resp[k0] > 2.0;
                k = k0;
                if (res->resp[k] > best_r && (pass == 0 ? interior : edge)) best_r = res->resp[k], km = k;
            }
        if (km >= 0) {
            /* the peak between its neighbours (a parabola in the logarithm of the frequency) */
            double lf = log(res->freq[km]), f0 = lf;
            if (km > 0 && km + 1 < res->n_freq && !c->sw_hot[km - 1] && !c->sw_hot[km + 1]) {
                double y0 = res->resp[km - 1], y1 = res->resp[km], y2 = res->resp[km + 1], d = y0 - 2 * y1 + y2, h = log(res->freq[km + 1]) - lf;
                if (d < 0) f0 = lf + 0.5 * h * (y0 - y2) / d;
            }
            res->res_hz = exp(f0);
            res->res_peak = best_r;
        }
    }
    if (res->travel && !res->rigid) {
        /* a wheel whose steps the rigid model does not fit (play, a resonance): its travel still tells its friction,
           its damping and a spring (the servo holds it whatever its motion's details) */
        double quarter = 90.0 / c->half_deg;
        res->damping = res->tr_damp;
        res->friction = res->tr_fric0;
        res->spring = res->tr_spring > 3.0 * res->tr_spring_sd && res->tr_spring * quarter > 0.005 ? res->tr_spring : 0.0;
    }
    res->sw_spring = res->spring;
    res->sw_spring_sd = res->tr_spring_sd;
    if (A > 0 && !(res->res_hz > 0) && res->n_freq >= 6) {
        /* a simulated inertia of its software (read through its own filtered acceleration) fades with the frequency:
           the response rises steadily across the whole sweep (its logarithm on the frequency's a line: a slope past
           0.25, 80 % of it explained), from the low frequencies' heavy wheel to the top's light one; a single high point
           or a step is not that. The loop is made at its own frequencies (5 to 20 Hz), where the steps read the wheel
           as its software makes it: the share is told, the loop unchanged */
        double lx[ORF_CAL_FREQS], ly[ORF_CAL_FREQS], a0, sdv, rms, b, my = 0, vy = 0;
        int n = 0, i;
        for (i = 0; i < res->n_freq; i++)
            if (!c->sw_hot[i] && res->resp[i] > 0) lx[n] = log(res->freq[i]), ly[n] = log(res->resp[i]), my += ly[n], n++;
        if (n >= 6) {
            b = line_fit(lx, ly, n, &a0, &sdv, &rms);
            my /= n;
            for (i = 0; i < n; i++) vy += (ly[i] - my) * (ly[i] - my);
            vy /= n;
            if (b > 0.25 && vy > 0 && 1.0 - rms * rms / vy > 0.8) {
                double lo = exp(a0 + b * lx[0]), hi = exp(a0 + b * lx[n - 1]);
                res->accel_hf = A * hi / lo;
                res->sw_inertia = 1.0 - lo / hi;
            }
        }
    }
    return 1;
}

/* ---- the settings ---- */

/* What the port does about its software's effects, its software left as it is (docs/PORTING_PC.md, "The calibration
   that adapts to the wheel's software"): its damping past the game's column taken off, at most half of its own (what is
   left of its own, half at least, keeps the loop's damping whatever its delay: a damping taken off through the loop's
   delay tau is -b cos(w tau) at w, never more than b); the column then the share its own leaves. Its centring spring
   cancelled, less twice its uncertainty (never more than there is), and only so far as the delay allows: a spring k
   played tau late is a damping -k tau, at most a quarter of the damping left (its own and the column's). tau the loop's
   delay (s). */
static void software_effects(const OrfCalResult *r, double damper, double tau, int dd, OrfCalSettings *s) {
    double own = r->damping > 0 ? r->damping : 0, net, k, b_tot, kmax;
    s->damp_found = own;
    s->damp_comp = 0;
    if (damper > 0 && own > damper && dd) {
        /* a direct drive's (no dead zone): a damping past the column's is its software's; a gear or a belt wheel's is
           its mechanism's, which the port leaves (its column then nothing more) */
        double ex = own - damper, lim = 0.5 * own;
        s->damp_comp = ex < lim ? ex : lim;
        if (ex > lim) s->warn |= ORF_WARN_DAMP_PART;
        s->warn |= ORF_WARN_DAMPING;
    }
    net = own - s->damp_comp;
    s->damping = damper > 0 ? clampd(1.0 - net / damper, 0, 1) : 1.0;
    s->sw_spring_found = r->sw_spring;
    s->sw_spring = 0;
    if (r->sw_spring > 0) {
        k = r->sw_spring - 2.0 * r->sw_spring_sd;
        if (k < 0) k = 0;
        b_tot = net + damper * s->damping;
        kmax = tau > 0 ? 0.25 * b_tot / tau : k;
        if (k > kmax) k = kmax, s->warn |= ORF_WARN_SPRING_PART;
        s->sw_spring = k;
        s->warn |= ORF_WARN_SPRING;
    }
    if (r->sw_inertia > 0.15) s->warn |= ORF_WARN_INERTIA;
}

/* A resonance found: cut by the notch only past ORF_NOTCH_MIN (30 November 2026). A notch's phase reaches far below its
   frequency (a lag of about 2 (0.6 - 1 / (2 peak)) / (2 pi f) seconds at low frequencies: 21 ms at 8 Hz, 9 ms at 20 Hz,
   4 ms at 40 Hz): at 8 Hz it sat in the steering's own band (a drift's transition, a grip coming back: 1 to 5 Hz), where
   the loop crosses over, and the PXN tester's wheel swung at 4 Hz in a drift's transition (the harness's 180SX: the
   motor's 3 to 20 Hz 0.174 N m rms with it, 0.091 without). Under it, nothing is cut: the loop is made for the wheel as
   it is (the report says it). */
static void notch_rule(OrfCalSettings *s, double hz, double peak) {
    s->res_found = hz;
    if (hz >= ORF_NOTCH_MIN) {
        s->res_hz = hz, s->res_peak = peak;
        s->warn |= ORF_WARN_RESONANCE;
    } else {
        s->res_hz = s->res_peak = 0;
        s->warn |= ORF_WARN_RES_BAND;
    }
}

void orf_cal_settings(const OrfCalResult *r, double rotation, double damper, double friction, double peak_nm, int drive, OrfCalSettings *s) {
    double half = 0.5 * rotation * PI / 180.0, lat;
    int i;
    /* a direct drive: its maker's word when the wheels pack names it (30 November 2026, evening), else no dead zone read.
       The maker's word is where the measures cannot tell: a wheel whose steps could not be read (play in its gears: no
       dead zone read, which made a gear wheel a direct drive for its software's damping), its own friction past the
       game's column (a direct drive's software, a gear wheel's mechanism). The dead zone itself stays the measured one
       (the starting level bounds it: manual, "The calibration that adapts to the wheel's software"). */
    int dd = drive == ORF_DRIVE_DIRECT ? 1 : drive != ORF_DRIVE_UNKNOWN ? 0 : r->dead < 0.005;
    memset(s, 0, sizeof(*s));
    s->loop_k = 1, s->clip_margin = 1, s->clip_gain = 9.9;
    s->rotation = rotation;
    s->torque = peak_nm > 0 ? peak_nm : 0;
    s->noise = r->noise;
    s->quantum = r->quantum;
    s->update_ms = 1000.0 * r->update;
    s->damping = 1.0;
    if (!r->rigid) {
        /* its motion is not a rigid wheel's (play in its gears, a resonance): the loop keeps a wheel's defaults (0),
           the dead zone, the frictions and the curve are not set; what the axis and the updates showed is */
        s->device_friction = !(r->noise > 2.0 * Q16 / 3.4641016 || r->quantum > 1.5 * Q16);
        s->warn |= ORF_WARN_PLAY;
        /* its resonance is still cut (where the sweep found it; its height from a rigid wheel's fit is not read: a
           cut of 18 dB at most) */
        if (r->res_hz > 0) notch_rule(s, r->res_hz, r->res_peak < 8.0 ? r->res_peak : 8.0);
        if (!s->device_friction) s->warn |= ORF_WARN_CHATTER;
        if (r->noise > 2.0 * Q16 / 3.4641016 || r->quantum > 1.5 * Q16) s->warn |= ORF_WARN_NOISE;
        if (s->update_ms > 2.5) s->warn |= ORF_WARN_UPDATE;
        /* its travel still read: its software's effects (the loop a wheel's not measured: 8 ms and the tick) */
        if (r->travel) software_effects(r, damper, 0.0105, dd, s);
        return;
    }
    s->accel = r->accel * half;
    /* the device's delay and its filter, and the port's own tick: half a tick held, half a tick in the rate's
       difference (ffb.c, 2.5 ms) */
    lat = (r->latency + r->filter) * 1000.0 + 2.5;
    lat = ceil(lat * 2.0) / 2.0;
    s->latency_ms = lat < 3.0 ? 3.0 : lat;
    /* the minimum force fills a drive's dead zone; a direct drive has none: its motor, a servo driven in torque, gives a
       torque in proportion to its current from nothing (no gears, no belt, no slack to take up). What the steps read as
       a dead zone on one is its friction (or its software's, or a stick and slip) taken for it, and its fill would be a
       step of that size at each crossing of the centre, played whole by the drive: a knock (30 November 2026; on the
       desk the PXN tester's direct drive with a dry friction of a fifth of its force read a dead zone of 0.30 and no
       friction, the minimum force at its bound). Its friction stays its own (~FFB Friction Compensation, its curve) */
    s->min_force = dd ? 0.0 : clampd(r->dead, 0, 0.3);
    s->friction_comp = clampd(r->friction, 0, friction > 0 ? (friction < 0.3 ? friction : 0.3) : 0);
    software_effects(r, damper, 0.001 * s->latency_ms, dd, s);
    s->torque = peak_nm > 0 ? peak_nm : 0;
    /* the target response's corrections (ffbmodel.h) */
    s->noise = r->noise;
    s->quantum = r->quantum;
    s->filter_ms = 1000.0 * r->filter;
    {
        /* its own filter from the sweep's gains when it read three frequencies up to 50 Hz (the steps' fit tells the
           delay from the filter less well than their sum): the first order whose shape fits theirs best, their level
           left free (a gear wheel's friction lowers every frequency alike: that is no filter) */
        double best = 1e30, bt = -1;
        int n = 0, j;
        for (i = 0; i < r->n_freq; i++)
            if (r->freq[i] <= 50.0 && r->resp[i] > 0) n++;
        if (n >= 3 && r->res_hz <= 0) {
            for (j = 0; j <= 300; j++) {
                double tf = 0.0001 * j, sum = 0, sq = 0, m;
                for (i = 0; i < r->n_freq; i++) {
                    double w = 2.0 * PI * r->freq[i], d;
                    if (r->freq[i] > 50.0 || !(r->resp[i] > 0)) continue;
                    d = log(r->resp[i] / sqrt(1.0 + w * w * r->filter * r->filter) * sqrt(1.0 + w * w * tf * tf));
                    sum += d, sq += d * d;
                }
                m = sum / n;
                if (sq / n - m * m < best) best = sq / n - m * m, bt = tf;
            }
            if (bt >= 0) s->filter_ms = 1000.0 * bt;
        }
    }
    if (r->res_hz > 0) notch_rule(s, r->res_hz, r->res_peak);
    for (i = 0; i < 5; i++) s->curve[i] = r->curve[i];
    s->update_ms = 1000.0 * r->update;
    /* its own friction effect shakes it at rest: more than half again the axis's noise, a step of it at least */
    {
        double base = r->noise > r->quantum / 3.4641016 ? r->noise : r->quantum / 3.4641016, step = r->quantum > 0 ? r->quantum : Q16;
        if (base < Q16 / 3.4641016) base = Q16 / 3.4641016;
        s->device_friction = !(r->noise_fx > 1.5 * base && r->noise_fx > 0.5 * step);
        /* a noisy axis (past twice a clean 16-bit one's): the device's own speed, from the same encoder, is as noisy,
           and a friction on its sign shakes the wheel (ffbmodel.h): the port's thread plays it */
        if (r->noise > 2.0 * Q16 / 3.4641016 || r->quantum > 1.5 * Q16) s->device_friction = 0;
    }
    /* past 7 ms the device answers late: a filter of its software (2 to 4 ms of USB and reading are a wheel's own) */
    if (r->latency + r->filter > 0.007) s->warn |= ORF_WARN_FILTER;
    /* its own damping and friction past the game's column: a setting of its software on a direct drive; a wheel with
       gears or a belt (its dead zone) has them from its mechanism, with nothing in its software to lower */
    if (dd && friction >= 0 && r->friction > friction) s->warn |= ORF_WARN_FRICTION;
    /* noisier than a clean 16-bit axis: twice its rms */
    if (r->noise > 2.0 * Q16 / 3.4641016 || r->quantum > 1.5 * Q16) s->warn |= ORF_WARN_NOISE;
    if (s->update_ms > 2.5) s->warn |= ORF_WARN_UPDATE;
    if (!s->device_friction) s->warn |= ORF_WARN_CHATTER;
    if (r->curve[0] > 0) s->warn |= ORF_WARN_CURVE;
}

/* ---- the report's graphs ---- */

/* the measured force at a level L (0..1): the points read through (the dead zone, 0; the two ways' points of one level
   averaged), the line of a linear drive (1 / (1 - dead zone)) past the last */
static double force_at(const OrfCalResult *r, double L) {
    double l[ORF_CAL_STEPS + 1], f[ORF_CAL_STEPS + 1];
    int n = 0, i, j, m;
    l[n] = r->dead, f[n] = 0, n++;
    for (i = 0; i < r->n_curve; i++) l[n] = r->curve_l[i], f[n] = r->curve_f[i], n++;
    for (i = 1; i < n; i++)
        for (j = i; j > 0 && l[j] < l[j - 1]; j--) {
            double t = l[j];
            l[j] = l[j - 1], l[j - 1] = t;
            t = f[j], f[j] = f[j - 1], f[j - 1] = t;
        }
    /* levels within a hundredth of the range: one point */
    for (i = 1, m = 1; i < n; i++) {
        if (l[i] - l[m - 1] < 0.01 && m > 1) {
            l[m - 1] = 0.5 * (l[m - 1] + l[i]);
            f[m - 1] = 0.5 * (f[m - 1] + f[i]);
        } else {
            l[m] = l[i], f[m] = f[i], m++;
        }
    }
    n = m;
    if (L <= l[0]) return 0;
    for (i = 1; i < n; i++)
        if (L <= l[i]) return f[i - 1] + (f[i] - f[i - 1]) * (L - l[i - 1]) / (l[i] - l[i - 1] > 1e-9 ? l[i] - l[i - 1] : 1e-9);
    if (r->curve_exp != 1.0 && r->curve_exp > 0 && l[n - 1] > r->dead) {
        double xl = (l[n - 1] - r->dead) / (1.0 - r->dead), x = (L - r->dead) / (1.0 - r->dead);
        return f[n - 1] * pow(x / xl, r->curve_exp);
    }
    return f[n - 1] + (L - l[n - 1]) / (1.0 - r->dead);
}

double orf_cal_inverse(const OrfCalSettings *s, double x) {
    static const double outs[5] = {0.1, 0.2, 0.3, 0.45, 0.6};
    double a = fabs(x), px = 0, py = 0, xv = -1;
    int i;
    if (!(a > 0)) return 0;
    for (i = 0; i < 5; i++) {
        double ny = outs[i], nx = s->curve[i] > 0 ? s->curve[i] : ny;
        if (a <= ny) {
            xv = px + (nx - px) * (a - py) / (ny - py);
            break;
        }
        py = ny, px = nx;
    }
    if (xv < 0) xv = px + (1.0 - px) * (a - py) / (1.0 - py);
    xv = s->min_force + (1.0 - s->min_force) * xv;
    return xv > 1 ? 1 : xv;
}

void orf_cal_force_curve(const OrfCalResult *r, const OrfCalSettings *s, double x, double *meas, double *target, double *corr) {
    double a = fabs(x);
    *meas = force_at(r, a);
    *target = a;
    /* the port's inverse (ffbmodel.c, ffbm_linearise), the dead zone filled at once (the noise's width is small) */
    *corr = force_at(r, orf_cal_inverse(s, a));
}

/* the measured response's gain at f: the sweep's points over a rigid wheel's (log-log between them, 1 under the first),
   times the wheel's own filter */
static double resp_at(const OrfCalResult *r, double f) {
    double g = 1.0;
    int i;
    if (r->n_freq > 0) {
        if (f <= r->freq[0]) g = 1.0 + (r->resp[0] - 1.0) * (f / r->freq[0]) * (f / r->freq[0]);
        else if (f >= r->freq[r->n_freq - 1]) g = r->resp[r->n_freq - 1];
        else
            for (i = 1; i < r->n_freq; i++)
                if (f <= r->freq[i]) {
                    double u = log(f / r->freq[i - 1]) / log(r->freq[i] / r->freq[i - 1]);
                    g = exp(log(r->resp[i - 1] > 1e-6 ? r->resp[i - 1] : 1e-6) * (1 - u) + log(r->resp[i] > 1e-6 ? r->resp[i] : 1e-6) * u);
                    break;
                }
    }
    return g / sqrt(1.0 + (2.0 * PI * f * r->filter) * (2.0 * PI * f * r->filter));
}

void orf_cal_freq_resp(const OrfCalResult *r, const OrfCalSettings *s, double f, double *meas, double *target, double *corr) {
    double w = 2.0 * PI * f, g = resp_at(r, f), te = 1.0 / (2.0 * PI * 80.0), tf = 0.001 * s->filter_ms, eq = 1.0, nt = 1.0;
    *meas = g;
    /* the target: flat to 40 Hz, nothing above it higher than that */
    *target = 1.0;
    /* the corrected: the lead (ffbmodel.c, target_filters) and the cut times the measured */
    if (tf * 0.25 > te) te = tf * 0.25;
    if (tf > te * 1.05) eq = sqrt((1 + w * w * tf * tf) / (1 + w * w * te * te));
    if (s->res_hz > 0 && s->res_peak > 1.122) {
        double wr = 2.0 * PI * s->res_hz, zr = 0.5 / s->res_peak, zt = 0.6, re = wr * wr - w * w;
        nt = sqrt((re * re + 4 * zr * zr * wr * wr * w * w) / (re * re + 4 * zt * zt * wr * wr * w * w));
    }
    *corr = g * eq * nt;
}
