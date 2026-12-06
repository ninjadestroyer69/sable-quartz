/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netcar.h"

#include <math.h>
#include <string.h>

/* The game's remote cars (netcar.h; spec_multijoueur 11). Matrices are column-major: column k is car axis k in world
   space; a world vector v = R l. */

#define SUBSTEP 0.025f

static void mat_vec(const float r[9], const float l[3], float out[3]) {
    int k;
    for (k = 0; k < 3; k++) out[k] = r[k] * l[0] + r[3 + k] * l[1] + r[6 + k] * l[2];
}

/* R turned by the world rotation vector v (|v| its angle): each axis rotated about v (Rodrigues), then made orthonormal
   again. */
static void rotate_world(float r[9], const float v[3]) {
    float a2 = v[0] * v[0] + v[1] * v[1] + v[2] * v[2], a, u[3], c, s, out[9];
    int i, k;
    if (!(a2 > 1.0e-14f)) return;
    a = sqrtf(a2);
    u[0] = v[0] / a, u[1] = v[1] / a, u[2] = v[2] / a;
    c = cosf(a), s = sinf(a);
    for (i = 0; i < 3; i++) {
        const float *e = r + 3 * i;
        float ue = u[0] * e[0] + u[1] * e[1] + u[2] * e[2];
        float x[3] = {u[1] * e[2] - u[2] * e[1], u[2] * e[0] - u[0] * e[2], u[0] * e[1] - u[1] * e[0]};
        for (k = 0; k < 3; k++) out[3 * i + k] = e[k] * c + x[k] * s + u[k] * ue * (1.0f - c);
    }
    /* Gram-Schmidt on the columns: no drift over the hours of a session. */
    {
        float *x = out, *y = out + 3, *z = out + 6, n, d;
        n = sqrtf(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
        if (n > 0) x[0] /= n, x[1] /= n, x[2] /= n;
        d = x[0] * y[0] + x[1] * y[1] + x[2] * y[2];
        for (k = 0; k < 3; k++) y[k] -= d * x[k];
        n = sqrtf(y[0] * y[0] + y[1] * y[1] + y[2] * y[2]);
        if (n > 0) y[0] /= n, y[1] /= n, y[2] /= n;
        z[0] = x[1] * y[2] - x[2] * y[1];
        z[1] = x[2] * y[0] - x[0] * y[2];
        z[2] = x[0] * y[1] - x[1] * y[0];
    }
    memcpy(r, out, sizeof(out));
}

/* The rotation vector (world) that takes S to T: log of T S^T. */
static void rot_error(const float t[9], const float s[9], float e[3]) {
    float m[9], c, ang, sn;
    int i, j, k;
    /* m = T S^T: m(i,j) = sum_k T(i,k) S(j,k); element (i, j) of a column-major matrix at [j * 3 + i]. */
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) {
            float v = 0;
            for (k = 0; k < 3; k++) v += t[k * 3 + i] * s[k * 3 + j];
            m[j * 3 + i] = v;
        }
    }
    c = 0.5f * (m[0] + m[4] + m[8] - 1.0f);
    if (c > 1.0f) c = 1.0f;
    if (c < -1.0f) c = -1.0f;
    ang = acosf(c);
    e[0] = m[1 * 3 + 2] - m[2 * 3 + 1];
    e[1] = m[2 * 3 + 0] - m[0 * 3 + 2];
    e[2] = m[0 * 3 + 1] - m[1 * 3 + 0];
    sn = sinf(ang);
    if (ang < 1.0e-6f) {
        /* small: the antisymmetric part is 2 e */
        for (k = 0; k < 3; k++) e[k] *= 0.5f;
    } else if (sn > 1.0e-4f) {
        for (k = 0; k < 3; k++) e[k] *= ang / (2.0f * sn);
    } else {
        /* near a half turn: the axis from the diagonal */
        float ax[3] = {sqrtf(fmaxf(0, (m[0] + 1) * 0.5f)), sqrtf(fmaxf(0, (m[4] + 1) * 0.5f)), sqrtf(fmaxf(0, (m[8] + 1) * 0.5f))};
        if (e[0] < 0) ax[0] = -ax[0];
        if (e[1] < 0) ax[1] = -ax[1];
        if (e[2] < 0) ax[2] = -ax[2];
        for (k = 0; k < 3; k++) e[k] = ax[k] * ang;
    }
}

/* The shares of the extrapolation (sub_5C0B30): of Δt for the acceleration (full under 0.4 s: Δt (1 - 1.25 |Δt|),
   then 0.2 s), for the roll and pitch rates (under 0.1 s: Δt (1 - 5 |Δt|), then 0.05 s) and for the yaw rate (under
   0.75 s: Δt (1 - |Δt| / 1.5), then 0.375 s); each continuous at its bound. */
static float share(float dt, float bound, float k, float cap) {
    float a = fabsf(dt);
    if (a >= bound) return dt >= 0 ? cap : -cap;
    return dt * (1.0f - k * a);
}

/* A frame of the path (sub_5BF4C0): -z along its velocity, y its normal made square to it, x = y x z. 0 when the velocity
   is nil. */
static int path_frame(const float v[3], const float up[3], float r[9]) {
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]), *x = r, *y = r + 3, *z = r + 6, n;
    int k;
    if (!(l > 1.0e-3f)) return 0;
    for (k = 0; k < 3; k++) z[k] = -v[k] / l;
    x[0] = up[1] * z[2] - up[2] * z[1];
    x[1] = up[2] * z[0] - up[0] * z[2];
    x[2] = up[0] * z[1] - up[1] * z[0];
    n = sqrtf(x[0] * x[0] + x[1] * x[1] + x[2] * x[2]);
    if (!(n > 1.0e-4f)) return 0;
    for (k = 0; k < 3; k++) x[k] /= n;
    y[0] = z[1] * x[2] - z[2] * x[1];
    y[1] = z[2] * x[0] - z[0] * x[2];
    y[2] = z[0] * x[1] - z[1] * x[0];
    return 1;
}

void netcar_extrapolate(const NetCarState *s, double t, const NetCarParams *p, float pos[3], float rot[9], float vel[3], float w[3]) {
    float lim = p->extrapolation_time + 1.0f, dt = (float)(t - s->stamp), h, srp, syw, rv[3], wl[3];
    int clamped = 0, k;
    if (dt < -lim) dt = -lim, clamped = 1;
    if (dt > lim) dt = lim, clamped = 1;
    h = share(dt, 0.4f, 1.25f, 0.2f);
    srp = share(dt, 0.1f, 5.0f, 0.05f);
    syw = share(dt, 0.75f, 1.0f / 1.5f, 0.375f);
    /* The position by the velocity and the share of the acceleration; the gravity on the vertical (the record keeps no
       vertical acceleration). */
    for (k = 0; k < 3; k++) pos[k] = s->pos[k] + (s->vel[k] + s->acc[k] * h * 0.5f) * dt;
    pos[1] += -9.81f * h * 0.5f * dt;
    for (k = 0; k < 3; k++) vel[k] = s->vel[k] + s->acc[k] * h;
    /* The orientation by the angular velocity (car axes), its shares. */
    rv[0] = s->spin[0] * srp;
    rv[1] = s->spin[1] * syw;
    rv[2] = s->spin[2] * srp;
    /* The AI path's bend (Path Prediction, sub_5C0B30 with sub_5BFC60): the path's velocity where the car was (a0) and
       where it goes (a1); the path's change of velocity over the time, a_p = (a1 - a0) / dt, weighs
       w = Path Prediction - |v - a0| / sqrt(|v|^2 + 0.01) (at least 0: a car moving as the path does follows it); it acts
       over the part of dt the car's own acceleration does not, (dt - h): the position by a_p w (dt - h) dt / 2, the
       velocity by a_p w (dt - h). The turn: the path's frame turning from a0 to a1, over dt, in the car's axes, over
       (dt - yaw's share), weighed (pi/4 - the car's angle to the path's frame at a0) x 4/pi x Path Prediction (at least
       0). */
    if (p->path && p->path_prediction > 0 && dt != 0) {
        float a0[3], u0[3], a1[3], u1[3], dvv = 0, vv = 0, wgt, kk, r0[9], r1[9], e[3], turn[3], ang, wr;
        if (p->path(p->path_ctx, s->pos, a0, u0) && p->path(p->path_ctx, pos, a1, u1)) {
            for (k = 0; k < 3; k++) {
                dvv += (s->vel[k] - a0[k]) * (s->vel[k] - a0[k]);
                vv += s->vel[k] * s->vel[k];
            }
            wgt = p->path_prediction - sqrtf(dvv / (vv + 0.01f));
            if (wgt < 0) wgt = 0;
            kk = wgt * (dt - h);
            for (k = 0; k < 3; k++) {
                float ap = (a1[k] - a0[k]) / dt;
                pos[k] += ap * kk * dt * 0.5f;
                vel[k] += ap * kk;
            }
            if (path_frame(a0, u0, r0) && path_frame(a1, u1, r1)) {
                rot_error(s->rot, r0, e);
                ang = sqrtf(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
                wr = (0.78539816f - ang) * 1.2732395f * p->path_prediction;
                if (wr > 0) {
                    rot_error(r1, r0, turn);
                    for (k = 0; k < 3; k++) {
                        /* In the car's axes: column k of the car's matrix is its axis k in the world. */
                        float tl = s->rot[3 * k] * turn[0] + s->rot[3 * k + 1] * turn[1] + s->rot[3 * k + 2] * turn[2];
                        rv[k] += tl / dt * (dt - syw) * wr;
                    }
                }
            }
        }
    }
    memcpy(rot, s->rot, 9 * sizeof(float));
    {
        float rw[3];
        mat_vec(s->rot, rv, rw);
        rotate_world(rot, rw);
    }
    if (dt != 0) {
        for (k = 0; k < 3; k++) wl[k] = rv[k] / dt;
    } else {
        memcpy(wl, s->spin, sizeof(wl));
    }
    mat_vec(rot, wl, w);
    if (clamped) {
        memset(vel, 0, 3 * sizeof(float));
        memset(w, 0, 3 * sizeof(float));
    }
}

/* One sub-step of 0.025 s of the springs to the time t (sub_524DA0). */
static void spring_step(NetRemote *r, double t, float factor, const NetCarParams *p) {
    float apos[3], arot[9], avel[3], aw[3], bpos[3], brot[9], bvel[3], bw[3], d2 = 0, k, ky, c, cy, ko, co, rv[3], e[3];
    int i;
    r->used_stamp = r->s.stamp;
    netcar_extrapolate(&r->s, t - SUBSTEP, p, apos, arot, avel, aw);
    netcar_extrapolate(&r->s, t, p, bpos, brot, bvel, bw);
    for (i = 0; i < 3; i++) d2 += (bpos[i] - r->pos[i]) * (bpos[i] - r->pos[i]);
    memcpy(r->tvel, bvel, sizeof(bvel));
    memcpy(r->tw, bw, sizeof(bw));
    if (!r->shown_ok || !(d2 <= 100.0f)) {
        /* More than 10 m from its target (or not a number): the shown car jumps to it. */
        memcpy(r->pos, bpos, sizeof(bpos));
        memcpy(r->vel, bvel, sizeof(bvel));
        memcpy(r->rot, brot, sizeof(brot));
        memcpy(r->w, bw, sizeof(bw));
        r->shown_ok = 1;
        return;
    }
    /* The target's own change over the step, given to the shown car (its velocity, then its position by the old velocity
       and half the change). */
    for (i = 0; i < 3; i++) {
        float dv = bvel[i] - avel[i];
        r->pos[i] += r->vel[i] * SUBSTEP + dv * (SUBSTEP * 0.5f);
        r->vel[i] += dv;
    }
    for (i = 0; i < 3; i++) {
        float dw = bw[i] - aw[i];
        rv[i] = r->w[i] * SUBSTEP + dw * (SUBSTEP * 0.5f);
        r->w[i] += dw;
    }
    rotate_world(r->rot, rv);
    /* The springs: stiffness at the latency's factor (sub_524CD0), held to the key's bound; the vertical one at least an
       eighth of that bound (sub_524A10); damping 2 x Damping Multiplier x sqrt(stiffness) (critical at 1). */
    k = factor * p->position_spring;
    if (k > p->position_max) k = p->position_max;
    ky = k > p->position_max * 0.125f ? k : p->position_max * 0.125f;
    c = 2.0f * p->damping * sqrtf(k);
    cy = 2.0f * p->damping * sqrtf(ky);
    for (i = 0; i < 3; i++) {
        float kk = i == 1 ? ky : k, cc = i == 1 ? cy : c;
        float dv = (kk * (bpos[i] - r->pos[i]) + cc * (bvel[i] - r->vel[i])) * SUBSTEP;
        r->vel[i] += dv;
        r->pos[i] += dv * (SUBSTEP * 0.5f);
    }
    ko = factor * p->orientation_spring;
    if (ko > p->orientation_max) ko = p->orientation_max;
    co = 2.0f * p->damping * sqrtf(ko);
    rot_error(brot, r->rot, e);
    for (i = 0; i < 3; i++) {
        float dw = (ko * e[i] + co * (bw[i] - r->w[i])) * SUBSTEP;
        r->w[i] += dw;
        rv[i] = dw * (SUBSTEP * 0.5f);
    }
    rotate_world(r->rot, rv);
}

int netcar_shown(NetRemote *r, double t, int session, float latency, const NetCarParams *p, float pos[3], float rot[9],
                 float vel[3], float w[3], int *collide) {
    double age;
    float factor, lat, ag, ahead, rv[3];
    int n = 0, k;
    if (collide) *collide = 0;
    if (!r->has) return 0;
    age = t - r->s.stamp;
    if (r->s.session != session || fabs(age) > p->extrapolation_time) {
        r->shown_ok = 0;
        return 0;
    }
    if (collide) *collide = fabs(age) <= p->fade;
    /* The factor of the springs (sub_524CD0): 2 / (latency + age), the latency within 0..1 s, the age within 1 s. */
    lat = latency < 0 ? 0 : latency > 1.0f ? 1.0f : latency;
    ag = (float)fabs(age);
    if (ag > 1.0f) ag = 1.0f;
    factor = lat + ag > 0 ? 2.0f / (lat + ag) : 1.0f;
    if (!r->shown_ok || t < r->shown_t - 1.0 || t > r->shown_t + 1.0) {
        r->shown_ok = 0;
        r->shown_t = t - SUBSTEP;
    }
    /* The fixed sub-steps up to t (one a tick of the AI's 40 Hz, sub_524DA0 in the game's tick). */
    while (r->shown_t + SUBSTEP <= t + 1.0e-6 && n++ < 64) {
        r->shown_t += SUBSTEP;
        spring_step(r, r->shown_t, factor, p);
    }
    /* A time between two sub-steps: the last carried on to it by its own velocity and spin, as the game carries every
       car to its time (sub_5A6500). The game's tick and its springs' steps fall together; the port's steps keep the grid
       of their first, and a clock moved by its synchronisation (net.c client_clock) by a share of a sub-step put the
       tick that share after the last step: until 3 December 2026 that pose was taken as the tick's, and a client drew the
       remote cars up to 25 ms late (10 ms on average: 0.4 m at 150 km/h). */
    ahead = (float)(t - r->shown_t);
    if (!(ahead > 0) || ahead > SUBSTEP) ahead = 0;
    memcpy(rot, r->rot, 9 * sizeof(float));
    for (k = 0; k < 3; k++) {
        pos[k] = r->pos[k] + r->vel[k] * ahead;
        rv[k] = r->w[k] * ahead;
    }
    rotate_world(rot, rv);
    memcpy(vel, r->tvel, 3 * sizeof(float));
    memcpy(w, r->tw, 3 * sizeof(float));
    return 1;
}

void netcar_floor(NetRemote *r, float floor_y) {
    if (!r->shown_ok || !(r->pos[1] < floor_y)) return;
    r->pos[1] = floor_y;
    if (r->vel[1] < 0) r->vel[1] = 0;
}

int netcar_take(NetRemote *r, const NetCarState *s) {
    if (r->has && s->session == r->s.session && s->stamp <= r->s.stamp && s->stamp > r->s.stamp - 5.0) return 0;
    r->s = *s;
    r->has = 1;
    return 1;
}

float netcar_fade(double ta, double tb, float fade) {
    float f;
    if (!(fade > 0)) return 1.0f;
    f = 1.0f - (float)fabs(ta - tb) / fade;
    return f > 0 ? f : 0;
}

void netcar_move(NetRemote *r, const float dp[3]) {
    int k;
    if (!r->shown_ok || !dp) return;
    for (k = 0; k < 3; k++) {
        if (isfinite(dp[k])) r->pos[k] += 0.75f * dp[k];
    }
}

void netcar_kick(NetRemote *r, const float dv[3], const float dw[3]) {
    int k;
    if (!r->shown_ok) return;
    for (k = 0; k < 3; k++) {
        if (dv && isfinite(dv[k])) r->vel[k] += 0.75f * dv[k];
        if (dw && isfinite(dw[k])) r->w[k] += 0.75f * dw[k];
    }
}
