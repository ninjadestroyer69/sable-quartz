/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "padsteer.h"

#include "steerfile.h"

#include <math.h>
#include <string.h>

/* The pad's steering column (padsteer.h; PORTING "The pad's steering by the force feedback"). Nothing transcendental
   but the power steering's boost (steerfile.c, a cube root brought to its root by Newton's steps): the same bits on the
   PC and the Vita without a power steering. */

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

void padsteer_reset(PadSteer *p) {
    float ref = p->ref, full = p->full, rotation = p->rotation, hop = p->hop, psa = p->ps_assist, psv = p->ps_speed;
    memset(p, 0, sizeof(*p));
    p->ref = ref;
    p->full = full;
    p->rotation = rotation;
    p->hop = hop;
    p->ps_assist = psa;
    p->ps_speed = psv;
    p->ps = 1.0f;
    ffbm_reset(&p->ms, hop);
}

void padsteer_power(PadSteer *p, float assist, float speed_half) {
    p->ps_assist = assist > 0 ? assist : 0.0f;
    p->ps_speed = speed_half > 0 ? speed_half : 0.0f;
}

float padsteer_power_scale(float F, float ref, float assist, float speed_half, float v, float lost) {
    /* the wheel's rule (ffbmodel.c, the power steering's scale): the assist times what the engine drives of it, the
       effort the hands hold T (steer_assist) */
    float al = assist * (lost > 0 ? (lost < 1 ? 1.0f - lost : 0.0f) : 1.0f), vk = 3.6f * v, T;
    double a = al;
    if (!(al > 0) || !(ref > 0) || fabsf(F) < 1e-6f * ref) return 1.0f;
    /* the share steer_assist takes at this speed: what the hands hold at the reference, (1 - a) R, is the column's level 1 */
    if (a > STEER_PS_ASSIST_MAX) a = STEER_PS_ASSIST_MAX;
    if (speed_half > 0) a = a / (1.0 + ((double)vk / speed_half) * ((double)vk / speed_half));
    if (a < 1e-4) return 1.0f;
    T = steer_assist(F, ref, al, speed_half, vk);
    return (float)((double)T / F / (1.0 - a));
}

float padsteer_full(float ref) {
    return ffbm_full_m(ref, ref, 1.0f, 0.0f, 1.0f, 1.0f);
}

int padsteer_car(PadSteer *p, const PhysFfbRef *ref, float rotation) {
    p->ref = ref && ref->ok ? ffbm_reference(ref, 1.0f) : 0.0f;
    p->full = p->ref > 0 ? padsteer_full(p->ref) : 0.0f;
    p->rotation = rotation;
    p->hop = ref && ref->ok ? 0.5f * (ref->hop[0] + ref->hop[1]) : 0.0f;
    padsteer_reset(p);
    return p->ref > 0;
}

float padsteer_shock(PadShock *s, float t, float k, float damp, float dt) {
    float w = (k > 1.0f ? k : 1.0f) / (damp > 0 ? damp : PAD_DAMPING), a = w * dt;
    if (!s->have) {
        s->lp = t;
        s->have = 1;
    }
    s->lp += (t - s->lp) * (a < 1.0f ? a : 1.0f);
    return t - s->lp;
}

float padsteer_pass(PadSteer *p, const PadSteerSet *set, float x, float h, const PhysPadStep *st, int have) {
    float force = set && set->force > 0 ? set->force : 1.0f, fb = set && set->feedback >= 0 ? set->feedback : 1.0f;
    float damp = PAD_DAMPING + (set ? clampf(set->damper, 0.0f, 1.0f) : 0.0f), grip = set ? clampf(set->grip, 0.0f, 1.0f) : 0.0f;
    float q = 0, k = 0, ct = 0, xs, ax, sc, load, cut, hands, gyro, fe, den, v1, u1, ps, lim = 0;
    x = clampf(x, -1.0f, 1.0f);
    if (!(p->ref > 0) || !(p->full > 0) || !(h > 0)) {
        p->u = x;
        p->v = 0;
        return x;
    }
    if (have && st->n != p->seen) {
        /* a new step: its torque on the column (the model's with a half rotation of 1: per unit of the command, + towards
           Steer Left), what it was given and how fast that moved; the command the front tyres have left to their peak,
           each weighted by its grip (Fmax), and their force across the car */
        float u_prev = p->u_step, wsum = 0, rsum = 0;
        double dt = p->have ? st->st.t - p->tq_t : 0;
        int i;
        ffbm_step(&st->st, 1.0f, &p->ms, &p->tq);
        p->u_step = st->st.steer_u;
        p->v_step = p->have && dt > 0 && dt < 0.1 ? (float)((p->u_step - u_prev) / dt) : 0.0f;
        p->tq_t = st->st.t;
        p->yaw = st->yaw;
        p->use = 0.5f * (st->use[0] + st->use[1]);
        p->lock = st->lock;
        for (i = 0; i < 2; i++) {
            float w = st->st.w[i].contact && st->st.w[i].fmax > 0 ? st->st.w[i].fmax : 0.0f;
            wsum += w;
            rsum += w * st->room[i];
        }
        p->room = wsum > 0 ? rsum / wsum : 2.0f;
        p->pull = st->pull[0] + st->pull[1];
        p->speed = st->st.speed;
        p->lost = st->st.assist_lost;
        p->seen = st->n;
        p->have = 1;
    }
    p->ps = 1.0f;
    if (p->have) {
        /* the car's torque on the column (+ to the right) in its levels, the level 1 for R (ffbm_level's soft clip:
           linear to 0.6, then a knee to 1, the parking effort and the hits held to it), its stiffness and the tyres'
           damping of the steering through the clip's slope; only their restoring parts are taken implicitly (a stiffness
           falling past the tyres' peak stays in the step's torque). With a power steering, the whole car as the hands hold
           it, in levels of what they hold at the grip limit (padsteer_power_scale), before the clip */
        float t = -p->tq.total, slope, ps = 1.0f;
        if (p->ps_assist > 0) {
            ps = padsteer_power_scale(t, p->ref, p->ps_assist, p->ps_speed, p->speed, p->lost);
            t *= ps;
        }
        q = ffbm_level(t, p->ref, 1.0f, 0);
        slope = (ffbm_level(t + 0.01f * p->ref, p->ref, 1.0f, 0) - ffbm_level(t - 0.01f * p->ref, p->ref, 1.0f, 0)) / 0.02f;
        q *= fb;
        if (ps != 1.0f) slope *= ps;
        k = fb * slope * p->tq.stiff_u / p->ref;
        ct = fb * slope * p->tq.stiff_rate / p->ref;
        if (k < 0) k = 0;
        if (ct < 0) ct = 0;
        p->ps = ps;
    }
    /* the hands: the stick's push through the game's axis curve with the centre's slope the rule's (s = 1 / force), firmer
       against the car's torque and lighter with it, eased off as the front tyres slide, the more as the column is already
       turned the stick's way */
    xs = x > 0 ? 1.0f : x < 0 ? -1.0f : 0.0f;
    ax = x * xs;
    sc = 1.0f / force;
    load = 1.0f - 0.5f * xs * clampf(q, -1.0f, 1.0f);
    cut = PAD_UNDERSTEER_CUT * clampf(p->use * (1.0f + xs * p->u) / PAD_SLIP_GIVEN_UP, 0.0f, 1.0f);
    hands = PAD_HAND_PUSH * force * x * (sc + (1.0f - sc) * ax) * load * (1.0f - cut);
    /* the column turned back against the car's rotation, more as the car's torque grows (the hands' damping times the
       rate, so that the hands alone would turn it at PAD_YAW_GAIN shares of the lock a second per rad/s) */
    gyro = -PAD_DAMPING * PAD_YAW_GAIN * p->yaw * (1.0f + fabsf(clampf(q, -1.0f, 1.0f)));
    /* the front's grip limit (~Pad Grip Limit): past the front tyres' peak along their pull, the hands give up grip of
       their push that way */
    ps = p->pull > 0 ? 1.0f : p->pull < 0 ? -1.0f : 0.0f;
    if (grip > 0 && p->have && hands * ps > 0 && p->room <= 0) hands *= 1.0f - grip;
    /* c v = hands + q - k (u - u_step) - ct (v - v_step) + gyro, implicit in u and v (u = u0 + h v) */
    fe = hands + q + k * p->u_step + ct * p->v_step + gyro;
    den = damp + ct + h * k;
    v1 = (fe - k * p->u) / den;
    u1 = p->u + h * v1;
    if (grip > 0 && p->have && hands * ps > 0 && p->room > 0) {
        /* before the peak: the hands take the column no further than it (the command at the step plus the room), grip of
           what they would take it past given up (never more than they moved it this pass) */
        float past = (u1 - (p->u_step + ps * p->room)) * ps, moved = h * hands * ps / den;
        if (past > 0) {
            lim = grip * (past < moved ? past : moved);
            u1 -= ps * lim;
            v1 = (u1 - p->u) / h;
        }
    }
    if (u1 > 1.0f) {
        u1 = 1.0f;
        v1 = 0;
    } else if (u1 < -1.0f) {
        u1 = -1.0f;
        v1 = 0;
    }
    p->u = u1;
    p->v = v1;
    p->q = q;
    p->k = k;
    p->hands = hands;
    p->gyro = gyro;
    p->cut = cut;
    p->limit = lim;
    return u1;
}
