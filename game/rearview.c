/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "rearview.h"

#include <math.h>
#include <string.h>

/* Rear view and cockpit, after spec_retros_cockpit.md (written from the game's behaviour, not its code). */

static float dot3(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void cross3(const float a[3], const float b[3], float out[3]) {
    float r[3];
    r[0] = a[1] * b[2] - a[2] * b[1];
    r[1] = a[2] * b[0] - a[0] * b[2];
    r[2] = a[0] * b[1] - a[1] * b[0];
    memcpy(out, r, sizeof(r));
}

static int unit3(float v[3]) {
    float l = sqrtf(dot3(v, v));
    if (!(l > 0.0f)) return 0;
    v[0] /= l;
    v[1] /= l;
    v[2] /= l;
    return 1;
}

/* The angle between p - e and q - e, both made unit (left as they are when nil). */
static float angle_from(const float e[3], const float p[3], const float q[3]) {
    float a[3] = {p[0] - e[0], p[1] - e[1], p[2] - e[2]}, b[3] = {q[0] - e[0], q[1] - e[1], q[2] - e[2]}, d;
    unit3(a);
    unit3(b);
    d = dot3(a, b);
    if (d > 1.0f) d = 1.0f;
    if (d < -1.0f) d = -1.0f;
    return acosf(d);
}

/* One half-extent of the mirror along axis: steps of h until the edges seen from the eye make the wanted angle, then
   the last step shared by the angle; when the angle stops growing the edges fall back to the centre +- 0.1 along the
   car's own axis (fallback). */
static void half_extent(const float eye[3], const float c[3], const float axis[3], float want, float h, int fallback, float plus[3], float minus[3]) {
    float t_prev = 0.0f, a_prev = 0.0f, t = 0.0f, a, p[3], q[3], s;
    int k, guard;
    for (guard = 0; guard < 100000; guard++) {
        t = t_prev + h;
        for (k = 0; k < 3; k++) {
            p[k] = c[k] + axis[k] * t;
            q[k] = c[k] - axis[k] * t;
        }
        a = angle_from(eye, p, q);
        if (a_prev >= a) {
            memcpy(plus, c, 3 * sizeof(float));
            memcpy(minus, c, 3 * sizeof(float));
            plus[fallback] += 0.1f;
            minus[fallback] -= 0.1f;
            return;
        }
        if (want <= a) break;
        t_prev = t;
        a_prev = a;
    }
    s = t_prev + (t - t_prev) * ((want - a_prev) / (a - a_prev));
    for (k = 0; k < 3; k++) {
        plus[k] = c[k] + axis[k] * s;
        minus[k] = c[k] - axis[k] * s;
    }
}

void rv_mirror_shape(const float eye[3], const float mirror_pos[3], float width_deg, float height_deg, RvMirror *m) {
    const float deg = 0.01745433f; /* the game's factor */
    float d[3], len, r[3], u[3], w = width_deg * deg, h = height_deg * deg, step;
    static const float up[3] = {0.0f, 1.0f, 0.0f};
    int k;
    memset(m, 0, sizeof(*m));
    for (k = 0; k < 3; k++) d[k] = eye[k] - mirror_pos[k];
    len = sqrtf(dot3(d, d));
    if (!(len > 0.0f)) return;
    for (k = 0; k < 3; k++) m->n[k] = d[k] / len;
    if (m->n[2] == 0.0f) return;
    /* The plane halfway between the eye and MirrorPos; its centre at MirrorPos's x and y. */
    m->c[0] = mirror_pos[0];
    m->c[1] = mirror_pos[1];
    m->c[2] = ((eye[0] + mirror_pos[0]) * m->n[0] + (eye[1] + mirror_pos[1]) * m->n[1] + (eye[2] + mirror_pos[2]) * m->n[2]) * 0.5f;
    m->c[2] = (m->c[2] - m->n[0] * mirror_pos[0] - m->n[1] * mirror_pos[1]) / m->n[2];
    cross3(up, m->n, r);
    unit3(r);
    cross3(m->n, r, u);
    step = (w <= h ? w : h) * len * 0.031830989f;
    if (!(step > 0.0f)) return;
    half_extent(eye, m->c, r, w, step, 0, m->left, m->right);
    half_extent(eye, m->c, u, h, step, 1, m->top, m->bottom);
    m->valid = 1;
}

int rv_moving(const RvMirror *m, const float eye[3], int bits, float pos[3], float fwd[3], float up[3], float *vfov) {
    float w[3], v[3], refl[3], k2;
    static const float car_up[3] = {0.0f, 1.0f, 0.0f};
    int k;
    if (!m->valid || !(bits & 3)) return 0;
    for (k = 0; k < 3; k++) w[k] = m->c[k] - eye[k];
    k2 = 2.0f * dot3(w, m->n);
    for (k = 0; k < 3; k++) {
        v[k] = w[k] - k2 * m->n[k];
        refl[k] = m->c[k] - v[k];
    }
    if (bits & 1) memcpy(pos, refl, sizeof(refl));
    if (bits & 2) {
        float f[3] = {v[0], v[1], v[2]}, r[3];
        if (!unit3(f)) return bits & 1;
        cross3(car_up, f, r);
        if (!unit3(r)) return bits & 1;
        cross3(f, r, up);
        memcpy(fwd, f, sizeof(f));
        *vfov = angle_from(refl, m->top, m->bottom);
        return 2;
    }
    return bits & 1;
}

/* One mirror: centre (cx, cy), size, tilt a (radians, x right and y down), u from u0 to u1, v 0 at the top. */
static void quad(float cx, float cy, float w, float h, float a, float u0, float u1, RvQuad *q) {
    static const float sx[4] = {-0.5f, -0.5f, 0.5f, 0.5f}, sy[4] = {-0.5f, 0.5f, 0.5f, -0.5f};
    float c = cosf(a), s = sinf(a);
    int i;
    for (i = 0; i < 4; i++) {
        float x = sx[i] * w, y = sy[i] * h;
        q->xy[i * 2] = cx + x * c - y * s;
        q->xy[i * 2 + 1] = cy + x * s + y * c;
        q->uv[i * 2] = sx[i] < 0.0f ? u0 : u1;
        q->uv[i * 2 + 1] = sy[i] < 0.0f ? 0.0f : 1.0f;
    }
}

int rv_virtual_quads(float zx, float zy, float zw, float zh, int rearview, int frame, RvQuad out[3]) {
    /* Fractions of the zone (flt_734274 ... flt_734294); the frame is 2 px wider on every side, drawn first, black. */
    float grow = frame ? 4.0f : 0.0f;
    float cw = 0.30f * zw + grow, ch = 0.10f * zh + grow, sw = 0.20f * zw + grow;
    float cx = zx + 0.35f * zw + 0.15f * zw, cy = zy + 0.01f * zh + 0.05f * zh;
    int n = 0;
    if (rearview == 1 || rearview == 2) quad(cx, cy, cw, ch, 0.0f, 0.35f, 0.65f, &out[n++]);
    if (rearview == 1 || rearview == 3) {
        quad(zx + 0.12f * zw, zy + 0.08f * zh, sw, ch, -0.08f, 0.0f, 0.25f, &out[n++]);
        quad(zx + 0.88f * zw, zy + 0.08f * zh, sw, ch, 0.08f, 0.75f, 1.0f, &out[n++]);
    }
    return n;
}

void rv_vibration_step(RvVibration *v, float dt, float freq1, float freq2) {
    static const float k1[3] = {1.0f, 1.215f, 1.41f}, k2[3] = {1.215f, 1.0f, 1.41f};
    float a = freq1 * dt, b = freq2 * dt;
    int i;
    for (i = 0; i < 6; i++) {
        float p = v->phase[i] + (i < 3 ? k1[i] * a : k2[i - 3] * b);
        if (p > 64.0f) p = fmodf(p, 6.2831855f);
        v->phase[i] = p;
    }
}

void rv_vibration(const RvVibration *v, float g, float mult1, float mult2, float pos[3], float rot[3]) {
    int i;
    for (i = 0; i < 3; i++) {
        pos[i] = mult1 * g * sinf(v->phase[i]);
        rot[i] = mult2 * g * sinf(v->phase[3 + i]);
    }
}

void rv_wiper_step(RvWiper *w, float dt) {
    float rate = w->rate[1];
    if (w->angle[1] <= w->cur) {
        w->cur = w->angle[1];
        w->back = 1;
    } else if (!(w->angle[0] < w->cur)) {
        w->cur = w->angle[0];
        w->back = 0;
    }
    w->cur += w->back ? -rate * dt : rate * dt;
}
