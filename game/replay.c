/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "replay.h"

#include "common.h"
#include "fsutil.h"
#include "lang.h"
#include "physics.h"
#include "plat.h"
#include "port.h"
#include "rfm.h"
#include "settings.h"
#include "studio.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <zlib.h>

/* Behaviour notes: docs/specs/spec_replay.md (sections in the comments) and notes_replay.md (local notes)
   (A the 50-byte car sample, B the car entry, C the header, D the studio block, E the letterbox). Landmarks of the exe:
   sub_4524D0 (session start), sub_4527B0 (each frame), sub_451F50 / sub_480530 (car samples), sub_44EFD0 / sub_44D870
   (thinning), sub_450110 / sub_451330 / sub_4505D0 / sub_44EDB0 (buffer and frames), sub_44C020 (header), sub_452860
   (session end), sub_44DBA0 (hotlap), sub_4501D0 (reading), sub_44AB70 / sub_44ACA0 (instant replay), sub_44B060
   (speeds), sub_450CC0 / sub_450710 (playback). */

#define RING 256          /* slices of the waiting buffer (3.6) */
#define ELEM_DATA 112     /* payload room of a buffered element (car sample 50, messages up to 100) */
#define SAMPLE_BYTES 50
#define REFS 320          /* waiting samples remembered per slot for the thinning */
#define THIN_WINDOW 12
#define ENTRY_CAP 512
#define OVERLAY_BIT 0x80000000u
#define OPEN_TIME (-1.0e32f)

enum { CLASS_STATE = 0, CLASS_VEHICLE = 1, CLASS_PORT = 7 };

/* ---------- little-endian fields ---------- */

static void put16(uint8_t *p, unsigned v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void putf(uint8_t *p, float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    put32(p, u);
}

static unsigned get16(const uint8_t *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static float getf(const uint8_t *p) {
    uint32_t u = get32(p);
    float f;
    memcpy(&f, &u, 4);
    return f;
}

static int sign_extend(uint32_t v, int bits) {
    uint32_t m = 1u << (bits - 1);
    v &= (1u << bits) - 1u;
    return (int)((v ^ m) - m);
}

/* The game's packings (spec_replay 10), below. */
static int rnd(float v);
static void pack_pos(const float p[3], uint8_t *o);
static void unpack_pos(const uint8_t *in, float p[3]);
static uint32_t pack_quat(const float q[4]);
static void unpack_quat(uint32_t w, float q[4]);

/* ---------- rotations: quaternions (w, x, y, z), car to world ---------- */

static void quat_of(const float r[9], float q[4]) {
    /* r is column-major: element (row i, column j) is r[j * 3 + i]. */
    float m00 = r[0], m11 = r[4], m22 = r[8], tr = m00 + m11 + m22, s;
    if (tr > 0) {
        s = sqrtf(tr + 1.0f) * 2.0f;
        q[0] = 0.25f * s;
        q[1] = (r[5] - r[7]) / s;
        q[2] = (r[6] - r[2]) / s;
        q[3] = (r[1] - r[3]) / s;
    } else if (m00 > m11 && m00 > m22) {
        s = sqrtf(1.0f + m00 - m11 - m22) * 2.0f;
        q[0] = (r[5] - r[7]) / s;
        q[1] = 0.25f * s;
        q[2] = (r[3] + r[1]) / s;
        q[3] = (r[6] + r[2]) / s;
    } else if (m11 > m22) {
        s = sqrtf(1.0f + m11 - m00 - m22) * 2.0f;
        q[0] = (r[6] - r[2]) / s;
        q[1] = (r[3] + r[1]) / s;
        q[2] = 0.25f * s;
        q[3] = (r[7] + r[5]) / s;
    } else {
        s = sqrtf(1.0f + m22 - m00 - m11) * 2.0f;
        q[0] = (r[1] - r[3]) / s;
        q[1] = (r[6] + r[2]) / s;
        q[2] = (r[7] + r[5]) / s;
        q[3] = 0.25f * s;
    }
}

static void rot_of_quat(const float q[4], float r[9]) {
    float w = q[0], x = q[1], y = q[2], z = q[3];
    r[0] = 1 - 2 * (y * y + z * z);
    r[1] = 2 * (x * y + w * z);
    r[2] = 2 * (x * z - w * y);
    r[3] = 2 * (x * y - w * z);
    r[4] = 1 - 2 * (x * x + z * z);
    r[5] = 2 * (y * z + w * x);
    r[6] = 2 * (x * z + w * y);
    r[7] = 2 * (y * z - w * x);
    r[8] = 1 - 2 * (x * x + y * y);
}

static void qmul(const float a[4], const float b[4], float o[4]) {
    float r[4];
    r[0] = a[0] * b[0] - a[1] * b[1] - a[2] * b[2] - a[3] * b[3];
    r[1] = a[0] * b[1] + a[1] * b[0] + a[2] * b[3] - a[3] * b[2];
    r[2] = a[0] * b[2] - a[1] * b[3] + a[2] * b[0] + a[3] * b[1];
    r[3] = a[0] * b[3] + a[1] * b[2] - a[2] * b[1] + a[3] * b[0];
    memcpy(o, r, sizeof(r));
}

static void qnorm(float q[4]) {
    float n = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    int k;
    if (n < 1e-9f) {
        q[0] = 1;
        q[1] = q[2] = q[3] = 0;
        return;
    }
    for (k = 0; k < 4; k++) q[k] /= n;
}

/* Rotation by the vector v (axis x angle). */
static void qexp(const float v[3], float q[4]) {
    float a = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]), s;
    if (a < 1e-7f) {
        q[0] = 1;
        q[1] = 0.5f * v[0];
        q[2] = 0.5f * v[1];
        q[3] = 0.5f * v[2];
        qnorm(q);
        return;
    }
    s = sinf(0.5f * a) / a;
    q[0] = cosf(0.5f * a);
    q[1] = v[0] * s;
    q[2] = v[1] * s;
    q[3] = v[2] * s;
}

/* The rotation vector of a unit quaternion (shortest way). */
static void qlog(const float q0[4], float v[3]) {
    float q[4], s, a;
    memcpy(q, q0, sizeof(q));
    if (q[0] < 0) {
        int k;
        for (k = 0; k < 4; k++) q[k] = -q[k];
    }
    s = sqrtf(q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    if (s < 1e-7f) {
        v[0] = 2 * q[1];
        v[1] = 2 * q[2];
        v[2] = 2 * q[3];
        return;
    }
    a = 2.0f * atan2f(s, q[0]);
    v[0] = q[1] / s * a;
    v[1] = q[2] / s * a;
    v[2] = q[3] / s * a;
}

/* The file's three angles (notes A): the game's car-to-world matrix is Ry(yaw) Rx(pitch) Rz(roll). */
static void angles_of(const float r[9], float e[3]) {
    float s = fmaxf(-1.0f, fminf(1.0f, r[7]));
    e[0] = -asinf(s);
    e[1] = atan2f(r[6], r[8]);
    e[2] = atan2f(r[1], r[4]);
}

static void rot_of_angles(const float e[3], float r[9]) {
    float sa = sinf(e[0]), ca = cosf(e[0]), sb = sinf(e[1]), cb = cosf(e[1]), sc = sinf(e[2]), cc = cosf(e[2]);
    /* rows of the game's matrix, stored by columns here */
    float m[9];
    m[0] = sb * sa * sc + cc * cb;
    m[1] = sb * sa * cc - sc * cb;
    m[2] = sb * ca;
    m[3] = sc * ca;
    m[4] = cc * ca;
    m[5] = -sa;
    m[6] = sc * cb * sa - cc * sb;
    m[7] = sa * cc * cb + sb * sc;
    m[8] = cb * ca;
    r[0] = m[0];
    r[1] = m[3];
    r[2] = m[6];
    r[3] = m[1];
    r[4] = m[4];
    r[5] = m[7];
    r[6] = m[2];
    r[7] = m[5];
    r[8] = m[8];
}

/* ---------- the 50-byte car sample (notes A) ---------- */

typedef struct Sample {
    float t;
    float pos[3], rot[9], q[4], vel[3], spin[3], acc[3];
    float susp[4], wheel[4];
    float engine, throttle, steer;
    int brake, headlights, in_pits, gear, driver;
    unsigned parts;
} Sample;

static int code_of(float v, float scale, float limit, int extreme) {
    if (v > limit) return extreme;
    if (v < -limit) return -extreme;
    return (int)lrintf(v * scale);
}

static unsigned susp_code(float d) {
    float a = fabsf(d);
    int m;
    if (a >= 0.12304688f) {
        m = (int)lrintf((a - 0.125f) * 64.0f);
        if (m > 31) m = 31;
        if (m < 0) m = 0;
        m += 32;
    } else {
        m = (int)lrintf(a * 256.0f);
        if (m > 31) m = 31;
    }
    return (unsigned)m | (d < 0 ? 64u : 0u);
}

static float susp_value(unsigned c) {
    unsigned m = c & 63;
    float v = m < 32 ? (float)m / 256.0f : 0.125f + (float)(m - 32) / 64.0f;
    return (c & 64) ? -v : v;
}

static unsigned wheel_code(float w) {
    float a = fabsf(w);
    int c;
    if (a < 3.96875f) {
        c = (int)lrintf(a * 16.0f);
        if (c > 63) c = 63;
    } else if (a < 19.875f) {
        c = 64 + (int)lrintf((a - 4.0f) * 4.0f);
        if (c > 127) c = 127;
    } else if (a < 83.5f) {
        c = 128 + (int)lrintf(a - 20.0f);
        if (c > 191) c = 191;
    } else {
        int k = (int)lrintf((a - 84.0f) * 0.25f);
        if (k > 63) k = 63;
        if (k < 0) k = 0;
        c = 192 + k;
    }
    return (unsigned)c | (w < 0 ? 256u : 0u);
}

static float wheel_value(unsigned c) {
    unsigned m = c & 255;
    float v;
    if (m < 64) v = (float)m / 16.0f;
    else if (m < 128) v = 4.0f + (float)(m - 64) * 0.25f;
    else if (m < 192) v = 20.0f + (float)(m - 128);
    else v = 84.0f + (float)(m - 192) * 4.0f;
    return (c & 256) ? -v : v;
}

/* A car's state message: its slot, the sample's size, 8 + its gear in the subtype, the session, the class 0. The game's
   subtypes of a car's state run from 7 (reverse) to 15 (seventh gear); a car of more forward gears (the engine's
   extension, PHYS_GEARS_MAX: manual, "More than seven forward gears (an extension of the engine)") goes on up to
   8 + PHYS_GEARS_MAX, inside the range the game keeps for the car states (7 to 48, spec_replay 3.4). */
static uint32_t state_header(int slot, int gear, int session) {
    if (gear < -1) gear = -1;
    if (gear > PHYS_GEARS_MAX) gear = PHYS_GEARS_MAX;
    return (uint32_t)(slot & 0xFF) | ((uint32_t)SAMPLE_BYTES << 8) | ((uint32_t)(8 + gear) << 18) |
           ((uint32_t)(session & 31) << 24) | ((uint32_t)CLASS_STATE << 29);
}

static void pack_sample(const ReplayCar *c, const float acc[3], uint8_t *p) {
    uint32_t w0 = 0, w1, d0, d1;
    int k, vx, vy, vz, wx, wy, wz, ax, az, code;
    float e[3];
    memset(p, 0, SAMPLE_BYTES);
    code = (int)lrintf(fmaxf(-1.0f, fminf(1.0f, c->steer)) * 63.0f) + 64;
    w0 |= (uint32_t)code & 0x7Fu;
    if (c->headlights) w0 |= 0x80u;
    if (c->brake > 0.025f) w0 |= 0x800u;
    w0 |= ((uint32_t)lrintf(fmaxf(0.0f, fminf(1.0f, c->throttle)) * 31.0f) & 0x1Fu) << 12;
    if (c->in_pits) w0 |= 0x20000u;
    code = (int)lrintf(c->engine * 7.0f);
    if (code < 0) code = 0;
    if (code > 0x3FFF) code = 0x3FFF;
    w0 |= (uint32_t)code << 18;
    ax = code_of(acc[0], 32.0f, 63.96875f, 2047);
    az = code_of(acc[2], 32.0f, 63.96875f, 2047);
    /* Bits 18..19: the index of the car's current driver among its drivers (sub_480F30 -> vehicle +23564: whose name
       the replay texts show). */
    w1 = (c->parts & 0x3FFFFu) | (((uint32_t)c->driver & 3u) << 18) | (((uint32_t)az & 0xFFu) << 24);
    put32(p, w0);
    put32(p + 4, w1);
    for (k = 0; k < 4; k++) put16(p + 8 + 2 * k, susp_code(c->susp[k]) | (wheel_code(c->wheel[k]) << 7));
    vx = code_of(c->vel[0], 32.0f, 255.97f, 8191);
    vy = code_of(c->vel[1], 20.0f, 102.35f, 2047);
    vz = code_of(c->vel[2], 32.0f, 255.97f, 8191);
    wx = code_of(c->spin[0], 64.0f, 0.984f, 63);
    wy = code_of(c->spin[1], 64.0f, 3.984f, 255);
    wz = code_of(c->spin[2], 64.0f, 1.984f, 127);
    d0 = ((uint32_t)vx & 0x3FFFu) | (((uint32_t)vy & 0xFFFu) << 14) | (((uint32_t)vz & 0x3Fu) << 26);
    d1 = ((uint32_t)(vz >> 6) & 0xFFu) | (((uint32_t)wz & 0xFFu) << 8) | (((uint32_t)wy & 0x1FFu) << 16) | (((uint32_t)wx & 0x7Fu) << 25);
    put32(p + 16, d0);
    put32(p + 20, d1);
    put16(p + 24, (((unsigned)ax & 0xFFFu) << 4) | (((unsigned)az >> 8) & 0xFu));
    for (k = 0; k < 3; k++) putf(p + 26 + 4 * k, c->pos[k]);
    angles_of(c->rot, e);
    for (k = 0; k < 3; k++) putf(p + 38 + 4 * k, e[k]);
}

static void unpack_sample(const uint8_t *p, uint32_t hdr, float t, Sample *s) {
    uint32_t w0 = get32(p), w1 = get32(p + 4), d0 = get32(p + 16), d1 = get32(p + 20);
    unsigned a = get16(p + 24);
    float e[3];
    int k;
    s->t = t;
    s->steer = (float)((int)(w0 & 0x7F) - 64) / 63.0f;
    s->headlights = (w0 & 0x80u) != 0;
    s->brake = (w0 & 0x800u) != 0;
    s->throttle = (float)((w0 >> 12) & 0x1F) / 31.0f;
    s->in_pits = (w0 & 0x20000u) != 0;
    s->engine = (float)(w0 >> 18) / 7.0f;
    s->parts = w1 & 0x3FFFFu;
    s->driver = (int)((w1 >> 18) & 3u);
    for (k = 0; k < 4; k++) {
        unsigned w = get16(p + 8 + 2 * k);
        s->susp[k] = susp_value(w & 0x7F);
        s->wheel[k] = wheel_value(w >> 7);
    }
    s->vel[0] = (float)sign_extend(d0, 14) / 32.0f;
    s->vel[1] = (float)sign_extend(d0 >> 14, 12) / 20.0f;
    s->vel[2] = (float)sign_extend((d0 >> 26) | ((d1 & 0xFF) << 6), 14) / 32.0f;
    s->spin[0] = (float)sign_extend(d1 >> 25, 7) / 64.0f;
    s->spin[1] = (float)sign_extend(d1 >> 16, 9) / 64.0f;
    s->spin[2] = (float)sign_extend(d1 >> 8, 8) / 64.0f;
    s->acc[0] = (float)sign_extend(a >> 4, 12) / 32.0f;
    s->acc[1] = 0;
    s->acc[2] = (float)sign_extend((w1 >> 24) | ((a & 0xF) << 8), 12) / 32.0f;
    for (k = 0; k < 3; k++) s->pos[k] = getf(p + 26 + 4 * k);
    for (k = 0; k < 3; k++) e[k] = getf(p + 38 + 4 * k);
    rot_of_angles(e, s->rot);
    quat_of(s->rot, s->q);
    qnorm(s->q);
    s->gear = (int)((hdr >> 18) & 0x3F) - 8;
}

/* The same 50 bytes for the multiplayer's car states (net.c; docs/MULTIPLAYER.md "Step 2": the game's network and replay
   share one record, spec_multijoueur 9.2). The gear travels apart (the message's subtype in the game). */
void replay_car_pack(const ReplayCar *c, const float acc[3], unsigned char out[REPLAY_CAR_BYTES]) {
    pack_sample(c, acc, out);
}

void replay_car_unpack(const unsigned char in[REPLAY_CAR_BYTES], ReplayCar *c, float acc[3]) {
    Sample s;
    unpack_sample(in, state_header(0, 0, 0), 0, &s);
    memset(c, 0, sizeof(*c));
    memcpy(c->pos, s.pos, sizeof(c->pos));
    memcpy(c->rot, s.rot, sizeof(c->rot));
    memcpy(c->vel, s.vel, sizeof(c->vel));
    memcpy(c->spin, s.spin, sizeof(c->spin));
    memcpy(c->susp, s.susp, sizeof(c->susp));
    memcpy(c->wheel, s.wheel, sizeof(c->wheel));
    c->engine = s.engine;
    c->throttle = s.throttle;
    c->brake = (float)s.brake;
    c->steer = s.steer;
    c->headlights = s.headlights;
    c->in_pits = s.in_pits;
    c->parts = s.parts;
    c->driver = s.driver;
    if (acc) memcpy(acc, s.acc, 3 * sizeof(float));
}

/* The quaternion and position packing of the replay (pack_quat, pack_pos) for the multiplayer's short form. */
unsigned replay_quat_pack(const float rot[9]) {
    float q[4];
    quat_of(rot, q);
    qnorm(q);
    return pack_quat(q);
}

void replay_quat_unpack(unsigned w, float rot[9]) {
    float q[4];
    unpack_quat(w, q);
    qnorm(q);
    rot_of_quat(q, rot);
}

/* Interpolation (6.5, sub_5C0520 as a landmark; the port's own scheme on the note's description): positions linear;
   the orientation is carried from the earlier sample by the mean of the two recorded angular velocities (car axes),
   then what is left to reach the later sample is spread over the interval. */
static void interp_rot(const Sample *a, const Sample *b, float f, float q[4]) {
    float dt = b->t - a->t, w[3], v[3], qp[4], qe[4], r[4], rv[3], qa[4], qr[4], qb[4];
    int k;
    memcpy(qb, b->q, sizeof(qb));
    if (qb[0] * a->q[0] + qb[1] * a->q[1] + qb[2] * a->q[2] + qb[3] * a->q[3] < 0) {
        for (k = 0; k < 4; k++) qb[k] = -qb[k];
    }
    if (!(dt > 0) || dt > 2.0f) {
        /* No usable interval: the shortest rotation between the two. */
        float inv[4] = {a->q[0], -a->q[1], -a->q[2], -a->q[3]};
        qmul(inv, qb, r);
        qlog(r, rv);
        for (k = 0; k < 3; k++) rv[k] *= f;
        qexp(rv, qr);
        qmul(a->q, qr, q);
        qnorm(q);
        return;
    }
    for (k = 0; k < 3; k++) w[k] = 0.5f * (a->spin[k] + b->spin[k]);
    for (k = 0; k < 3; k++) v[k] = w[k] * dt;
    qexp(v, qe);
    qmul(a->q, qe, qp); /* carried to the later time */
    {
        float inv[4] = {qp[0], -qp[1], -qp[2], -qp[3]};
        qmul(inv, qb, r); /* left to correct, car axes */
    }
    qlog(r, rv);
    for (k = 0; k < 3; k++) v[k] = w[k] * dt * f;
    qexp(v, qe);
    qmul(a->q, qe, qa);
    for (k = 0; k < 3; k++) rv[k] *= f;
    qexp(rv, qr);
    qmul(qa, qr, q);
    qnorm(q);
}

static void interp_sample(const Sample *a, const Sample *b, float t, Sample *o) {
    float f = b->t > a->t ? (t - a->t) / (b->t - a->t) : 0;
    int k;
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    *o = *a;
    o->t = t;
    for (k = 0; k < 3; k++) {
        o->pos[k] = a->pos[k] + (b->pos[k] - a->pos[k]) * f;
        o->vel[k] = a->vel[k] + (b->vel[k] - a->vel[k]) * f;
        o->spin[k] = a->spin[k] + (b->spin[k] - a->spin[k]) * f;
    }
    for (k = 0; k < 4; k++) {
        o->susp[k] = a->susp[k] + (b->susp[k] - a->susp[k]) * f;
        o->wheel[k] = a->wheel[k] + (b->wheel[k] - a->wheel[k]) * f;
    }
    o->engine = a->engine + (b->engine - a->engine) * f;
    o->throttle = a->throttle + (b->throttle - a->throttle) * f;
    o->steer = a->steer + (b->steer - a->steer) * f;
    interp_rot(a, b, f, o->q);
    rot_of_quat(o->q, o->rot);
}

/* ---------- streams: the working copy in memory or in _vcr<n>.tmp (4.8) ---------- */

typedef struct Stream {
    int open, mem;
    uint8_t *buf;
    size_t len, cap;
    FILE *f;
    char path[PATH_CAP];
    int reading;
    int spilled; /* a stream in memory that went on in its file (~Replay Memory Limit) */
    uint8_t *cache;
    size_t cache_off, cache_len;
} Stream;

#define CACHE_BYTES 65536
static int g_tmp_counter;

static int stream_open_file(Stream *s) {
    /* The game's ANSI path as the system's (common.h, spec_langue 3.3). */
    char sys_path[PATH_CAP];
    s->f = fopen(path_to_system(s->path, sys_path, sizeof(sys_path)), "w+b");
    if (!s->f) return 0;
    /* Large writes: a slice of ~1 kB a twentieth of a second otherwise reaches the card in small pieces. The buffer is
       a block of the Vita's large-block space, which fclose gives back through the platform (plat_vita.c). */
    setvbuf(s->f, 0, _IOFBF, 65536);
    return 1;
}

static int stream_create(Stream *s, int mem, const char *dir) {
    memset(s, 0, sizeof(*s));
    s->mem = mem;
    /* The file's name in both cases: a stream in memory goes on in it past ~Replay Memory Limit. */
    snprintf(s->path, sizeof(s->path), "%s_vcr%d.tmp", dir, g_tmp_counter++);
    if (!mem) {
        make_dirs(dir);
        if (!stream_open_file(s)) return 0;
    }
    s->open = 1;
    return 1;
}

/* A stream in memory past ~Replay Memory Limit (port.h; the PC: never): what it holds is written to its file, and it
   goes on there as a stream of Record To Memory 0 (same bytes, same offsets). 0 when the file cannot be made: the
   stream stays in memory, the game's rule. */
static int stream_spill(Stream *s) {
    char dir[PATH_CAP], *slash;
    str_copy(dir, sizeof(dir), s->path);
    slash = strrchr(dir, '/');
    if (slash) {
        slash[1] = 0;
        make_dirs(dir);
    }
    if (!stream_open_file(s)) return 0;
    if (s->len && fwrite(s->buf, 1, s->len, s->f) != s->len) {
        fclose(s->f);
        s->f = 0;
        plat_remove(s->path);
        return 0;
    }
    free(s->buf);
    s->buf = 0;
    s->cap = 0;
    s->mem = 0;
    s->reading = 0;
    s->spilled = 1;
    return 1;
}

static void stream_write(Stream *s, const void *data, size_t n) {
    if (!s->open || !n) return;
    if (s->mem && s->len + n > (size_t)port_value(PORT_REPLAY_MEMORY_LIMIT) * 1024u && port_value(PORT_REPLAY_MEMORY_LIMIT) > 0)
        stream_spill(s);
    if (s->mem) {
        if (s->len + n > s->cap) {
            size_t c = s->cap ? s->cap : 262144;
            while (c < s->len + n) c *= 2;
            s->buf = xrealloc(s->buf, c);
            s->cap = c;
        }
        memcpy(s->buf + s->len, data, n);
    } else {
        if (s->reading) {
            fseek(s->f, (long)s->len, SEEK_SET);
            s->reading = 0;
        }
        fwrite(data, 1, n, s->f);
    }
    s->len += n;
}

static size_t stream_read(Stream *s, size_t off, void *out, size_t n) {
    if (!s->open || off >= s->len) return 0;
    if (off + n > s->len) n = s->len - off;
    if (s->mem) {
        memcpy(out, s->buf + off, n);
        return n;
    }
    if (s->cache && off >= s->cache_off && off + n <= s->cache_off + s->cache_len) {
        memcpy(out, s->cache + (off - s->cache_off), n);
        return n;
    }
    if (!s->reading) {
        fflush(s->f);
        s->reading = 1;
    }
    if (n > CACHE_BYTES / 2) {
        fseek(s->f, (long)off, SEEK_SET);
        return fread(out, 1, n, s->f);
    }
    if (!s->cache) s->cache = xmalloc(CACHE_BYTES);
    fseek(s->f, (long)off, SEEK_SET);
    s->cache_off = off;
    s->cache_len = fread(s->cache, 1, CACHE_BYTES, s->f);
    if (n > s->cache_len) n = s->cache_len;
    memcpy(out, s->cache, n);
    return n;
}

static void stream_free(Stream *s) {
    if (!s->open) return;
    if (s->mem) {
        free(s->buf);
    } else {
        fclose(s->f);
        plat_remove(s->path);
    }
    free(s->cache);
    memset(s, 0, sizeof(*s));
}

/* ---------- ReplayDir ---------- */

/* ReplayDir of Config.ini under the port's own folder for the game folder root (plat_own_root: root itself on the
   Vita, run/ on the PC, where the player's game folder is never written, an Open-rFactor copy's own root): the
   recorder's files and the .Vcr are written there and the replays listed from there. */
void replay_dir(const char *root, char *out, size_t cap) {
    char rel[192], *c;
    const char *base = plat_own_root(root);
    rfm_config_value(root, "ReplayDir", "REPLAYFRIDGE\\REPLAYS\\", rel, sizeof(rel));
    for (c = rel; *c; c++) {
        if (*c == '\\') *c = '/';
    }
    while (rel[0] == '/') memmove(rel, rel + 1, strlen(rel));
    {
        char found[PATH_CAP];
        size_t n = strlen(rel);
        if (n && rel[n - 1] == '/') rel[n - 1] = 0;
        if (rel[0] && resolve_from(base, rel, found, sizeof(found))) snprintf(out, cap, "%s/", found);
        else snprintf(out, cap, "%s/%s/", base, rel);
    }
}

static int ends_with_ci(const char *s, const char *tail) {
    size_t a = strlen(s), b = strlen(tail);
    return a >= b && strcasecmp(s + a - b, tail) == 0;
}

static int name_cmp(const void *a, const void *b) {
    return strcasecmp(*(const char *const *)a, *(const char *const *)b);
}

static void job_reap(void);

int replay_list(const char *root, char **names) {
    char dir[PATH_CAP], *all = 0, *p;
    const char **pick;
    int n, i, count = 0;
    size_t used = 0;
    *names = 0;
    /* A write of ~Replay Save Thread that has ended gives its working copy (_vcr*.tmp) and its memory back here (the
       REPLAY page lists the files after a replay is left), not only at the next session. */
    job_reap();
    replay_dir(root, dir, sizeof(dir));
    n = dir_list(dir, &all);
    if (n <= 0) {
        free(all);
        return 0;
    }
    pick = xmalloc(sizeof(char *) * (size_t)n);
    for (p = all, i = 0; i < n; i++, p += strlen(p) + 1) {
        if (ends_with_ci(p, ".vcr")) pick[count++] = p;
    }
    qsort(pick, (size_t)count, sizeof(char *), name_cmp);
    for (i = 0; i < count; i++) used += strlen(pick[i]) + 1;
    if (count) {
        *names = xmalloc(used);
        used = 0;
        for (i = 0; i < count; i++) {
            size_t k = strlen(pick[i]) + 1;
            memcpy(*names + used, pick[i], k);
            used += k;
        }
    }
    free(pick);
    free(all);
    return count;
}

/* Seconds since 1970 of a file's date as the file system gives it (days from the civil date; the time zone does not
   matter to the two days of replay_clean_temp). 0 for an unknown date. */
static long long file_seconds(const PlatTime *t) {
    long long y = (long long)t->year - (t->month <= 2), era, days;
    unsigned yoe, doy, doe, m = t->month;
    if (!t->year || m < 1 || m > 12) return 0;
    era = (y >= 0 ? y : y - 399) / 400;
    yoe = (unsigned)(y - era * 400);
    doy = (153u * (m > 2 ? m - 3 : m + 9) + 2u) / 5u + t->day - 1u;
    doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    days = era * 146097 + (long long)doe - 719468;
    return days * 86400 + t->hour * 3600 + t->minute * 60 + t->second;
}

void replay_clean_temp(const char *root) {
    char dir[PATH_CAP], *all = 0, *p;
    int n, i;
    long long now = plat_unix_time();
    replay_dir(root, dir, sizeof(dir));
    n = dir_list(dir, &all);
    for (p = all, i = 0; i < n; i++, p += strlen(p) + 1) {
        if (strncasecmp(p, "_vcr", 4) == 0 && ends_with_ci(p, ".tmp")) {
            char path[PATH_CAP];
            PlatStat st;
            long long t;
            snprintf(path, sizeof(path), "%s%s", dir, p);
            if (plat_stat(path, &st) != 0) continue;
            t = file_seconds(&st.mtime);
            if (now > 0 && t > 0 && now - t > 172800) plat_remove(path);
        }
    }
    free(all);
}

/* ---------- recorder ---------- */

typedef struct Elem {
    float t;
    uint32_t hdr;
    uint8_t dead, size;
    uint8_t data[ELEM_DATA];
} Elem;

typedef struct Slice {
    Elem *e;
    int n, cap;
} Slice;

typedef struct Ref {
    int seq, idx;
} Ref;

typedef struct FrameIx {
    float t;
    uint32_t off;
    uint32_t n;
} FrameIx;

typedef struct EntryRec {
    int slot;
    ReplayEntry e;
    float start, end;
} EntryRec;

static struct {
    int on;
    ReplayStart st;
    char root[PATH_CAP], gdb[320], rfm[64], season[64], dir[PATH_CAP], scn[64], aiw[64];
    int fidelity, super_player, slots, record_replays, record_hotlaps;
    float interval, tol_pos, tol_ori;
    double last_pass, begin_clock, last_clock, last_ident;
    float slot_acc[REPLAY_SLOTS], ring_acc;
    Slice ring[RING];
    int first, next; /* sequence numbers of the slices held: [first, next) */
    int pass;
    float prev_vel[REPLAY_SLOTS][3], prev_q[REPLAY_SLOTS][4];
    double prev_t[REPLAY_SLOTS];
    unsigned char have_prev[REPLAY_SLOTS];
    float lock[REPLAY_SLOTS];
    Stream stream;
    FrameIx *fx;
    int fx_n, fx_cap;
    long items;
    double rec_start, rec_end;
    EntryRec *ent;
    int ent_n;
    float hot0, hot1;
    char last_save[160];
    uint64_t cost, cost_max; /* time in the passes since the last debug line, us */
    int cost_n;
} g;

static Ref g_refs[REPLAY_SLOTS][REFS];
static short g_ref_n[REPLAY_SLOTS];

/* The "prof replay:" line's counts since the last line (port tool): passes and their time, elements buffered, slices
   written to the working stream (their time: sorting, packing and the write) and their bytes. */
static struct {
    uint64_t pass_us, pass_max, flush_us, flush_max, t0;
    unsigned passes, elems, flushes;
    size_t bytes;
} g_prof;

int replay_recording(void) {
    return g.on;
}

double replay_record_start(void) {
    return g.on ? g.rec_start : -1.0;
}

static const float k_interval[5] = {1.0f / 6.0f, 1.0f / 8.0f, 1.0f / 10.0f, 1.0f / 12.0f, 1.0f / 24.0f};
static const float k_tol_pos[5] = {0.26f, 0.19f, 0.13f, 0.08f, 0.04f};
static const float k_tol_ori[5] = {0.078f, 0.057f, 0.039f, 0.024f, 0.012f};

static Elem *new_elem(float t, uint32_t hdr, const void *data, int size) {
    Slice *sl;
    Elem *e;
    if (g.next == g.first) return 0;
    sl = &g.ring[(g.next - 1) % RING];
    if (sl->n == sl->cap) {
        sl->cap = sl->cap ? sl->cap * 2 : 32;
        sl->e = xrealloc(sl->e, sizeof(Elem) * (size_t)sl->cap);
    }
    e = &sl->e[sl->n++];
    g_prof.elems++;
    if (size > ELEM_DATA) size = ELEM_DATA;
    e->t = t;
    e->hdr = (hdr & ~(0x3FFu << 8)) | ((uint32_t)size << 8);
    e->dead = 0;
    e->size = (uint8_t)size;
    memcpy(e->data, data, (size_t)size);
    return e;
}

static Elem *ref_elem(const Ref *r) {
    if (r->seq < g.first || r->seq >= g.next) return 0;
    return &g.ring[r->seq % RING].e[r->idx];
}

/* Writes the oldest slice to the working stream (3.6, sub_44EDB0): frames of the elements within 0.02 s of the
   earliest one left, each element its header, a time offset byte (1/4000 s, 255 past 63.75 ms) and its payload. */
static void flush_oldest(void) {
    Slice *sl = &g.ring[g.first % RING];
    int *order, n = 0, i, j, s;
    uint8_t *out;
    size_t used = 0, cap;
    uint64_t t_in = thread_now_us(), dt;
    for (s = 0; s < REPLAY_SLOTS; s++) {
        int drop = 0;
        while (drop < g_ref_n[s] && g_refs[s][drop].seq <= g.first) drop++;
        if (drop) {
            memmove(g_refs[s], g_refs[s] + drop, sizeof(Ref) * (size_t)(g_ref_n[s] - drop));
            g_ref_n[s] = (short)(g_ref_n[s] - drop);
        }
    }
    order = xmalloc(sizeof(int) * (size_t)(sl->n + 1));
    for (i = 0; i < sl->n; i++) {
        if (!sl->e[i].dead) order[n++] = i;
    }
    for (i = 1; i < n; i++) {
        int v = order[i];
        for (j = i; j > 0 && sl->e[order[j - 1]].t > sl->e[v].t; j--) order[j] = order[j - 1];
        order[j] = v;
    }
    cap = (size_t)n * (5 + ELEM_DATA) + (size_t)n * 6 + 16;
    out = xmalloc(cap);
    for (i = 0; i < n;) {
        float t0 = sl->e[order[i]].t;
        int k = i;
        size_t head = used;
        while (k < n && sl->e[order[k]].t - t0 <= 0.02f) k++;
        if (g.fx_n == g.fx_cap) {
            g.fx_cap = g.fx_cap ? g.fx_cap * 2 : 4096;
            g.fx = xrealloc(g.fx, sizeof(FrameIx) * (size_t)g.fx_cap);
        }
        g.fx[g.fx_n].t = t0;
        g.fx[g.fx_n].off = (uint32_t)(g.stream.len + head);
        g.fx[g.fx_n].n = (uint32_t)(k - i);
        g.fx_n++;
        putf(out + used, t0);
        put16(out + used + 4, (unsigned)(k - i));
        used += 6;
        for (j = i; j < k; j++) {
            const Elem *e = &sl->e[order[j]];
            float d = (e->t - t0) * 4000.0f;
            put32(out + used, e->hdr);
            out[used + 4] = (uint8_t)(d >= 255.0f ? 255 : (int)lrintf(fmaxf(0.0f, d)));
            memcpy(out + used + 5, e->data, e->size);
            used += 5 + e->size;
            g.items++;
        }
        if (g.rec_start < 0) g.rec_start = t0;
        g.rec_end = t0;
        i = k;
    }
    stream_write(&g.stream, out, used);
    free(out);
    free(order);
    sl->n = 0;
    g.first++;
    dt = thread_now_us() - t_in;
    g_prof.flushes++;
    g_prof.bytes += used;
    g_prof.flush_us += dt;
    if (dt > g_prof.flush_max) g_prof.flush_max = dt;
}

static void new_slice(void) {
    if (g.next - g.first >= RING) flush_oldest();
    g.ring[g.next % RING].n = 0;
    g.next++;
}

/* Thinning (3.2, sub_44EFD0 / sub_44D870): the 12 newest waiting samples of a slot, when there are 9 at least; a middle
   one goes when the playback interpolation between kept neighbours finds it again within the fidelity's tolerance
   (vertical error x 2.5); at fidelity 3 and 4 a change of a part between the neighbours keeps them. The port checks
   every sample already dropped between the two neighbours as well. */
static int fits(const Sample *a, const Sample *b, const Sample *s) {
    float f = b->t > a->t ? (s->t - a->t) / (b->t - a->t) : 0, d[3], q[4], dq;
    int k;
    if (f < 0) f = 0;
    if (f > 1) f = 1;
    /* The position first (cheap), the orientation only when it fits. */
    for (k = 0; k < 3; k++) d[k] = a->pos[k] + (b->pos[k] - a->pos[k]) * f - s->pos[k];
    d[1] *= 2.5f;
    if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > g.tol_pos * g.tol_pos) return 0;
    interp_rot(a, b, f, q);
    dq = fabsf(q[0] * s->q[0] + q[1] * s->q[1] + q[2] * s->q[2] + q[3] * s->q[3]);
    if (dq > 1.0f) dq = 1.0f;
    return 2.0f * acosf(dq) <= g.tol_ori;
}

/* The last samples of each slot, decoded once for the thinning (a window is looked at again every 12 passes). */
#define DEC_CACHE 16
typedef struct DecCache {
    int seq[DEC_CACHE], idx[DEC_CACHE], next;
    Sample s[DEC_CACHE];
} DecCache;
static DecCache *g_dec[REPLAY_SLOTS];

static const Sample *decoded(int slot, const Ref *r) {
    DecCache *c = g_dec[slot];
    const Elem *e = ref_elem(r);
    int i;
    if (!e) return 0;
    if (!c) {
        c = g_dec[slot] = xmalloc(sizeof(DecCache));
        for (i = 0; i < DEC_CACHE; i++) c->seq[i] = -1;
        c->next = 0;
    }
    for (i = 0; i < DEC_CACHE; i++) {
        if (c->seq[i] == r->seq && c->idx[i] == r->idx) return &c->s[i];
    }
    i = c->next;
    c->next = (c->next + 1) % DEC_CACHE;
    c->seq[i] = r->seq;
    c->idx[i] = r->idx;
    unpack_sample(e->data, e->hdr, e->t, &c->s[i]);
    return &c->s[i];
}

static void thin_slot(int s) {
    Ref *r = g_refs[s];
    int n = g_ref_n[s], first = n > THIN_WINDOW ? n - THIN_WINDOW : 0, m = n - first, i, a, k, out;
    const Sample *smp[THIN_WINDOW];
    unsigned char gone[THIN_WINDOW];
    if (m < 9) return;
    for (i = 0; i < m; i++) {
        smp[i] = decoded(s, &r[first + i]);
        if (!smp[i]) return;
    }
    memset(gone, 0, sizeof(gone));
    a = 0;
    for (k = 1; k < m - 1; k++) {
        int ok = !(g.fidelity >= 3 && smp[a]->parts != smp[k + 1]->parts) && smp[k + 1]->t - smp[a]->t > 0.02f;
        int j;
        for (j = a + 1; ok && j <= k; j++) ok = fits(smp[a], smp[k + 1], smp[j]);
        if (ok) gone[k] = 1;
        else a = k;
    }
    out = first;
    for (i = 0; i < m; i++) {
        if (gone[i]) {
            Elem *e = ref_elem(&r[first + i]);
            if (e) e->dead = 1;
        } else {
            r[out++] = r[first + i];
        }
    }
    g_ref_n[s] = (short)out;
}

/* The slots the recorder asks for: the field's, then the safety car's (104). */
static int slot_at(int k) {
    if (k < g.slots) return k;
    return k == g.slots && g.st.sc_slot >= g.slots && g.st.sc_slot < REPLAY_SLOTS ? g.st.sc_slot : -1;
}

static void identity(double clock) {
    int s, i, k;
    for (k = 0; k <= g.slots; k++) {
        ReplayEntry e;
        int have, open = -1;
        if ((s = slot_at(k)) < 0) continue;
        have = g.st.entry && g.st.entry(s, &e);
        for (i = g.ent_n - 1; i >= 0; i--) {
            if (g.ent[i].slot == s && g.ent[i].end == OPEN_TIME) {
                open = i;
                break;
            }
        }
        if (open >= 0 && (!have || strcmp(g.ent[open].e.driver, e.driver) != 0 || strcasecmp(g.ent[open].e.veh, e.veh) != 0)) {
            g.ent[open].end = (float)clock;
            open = -1;
        }
        if (have && open < 0 && g.ent_n < ENTRY_CAP) {
            g.ent[g.ent_n].slot = s;
            g.ent[g.ent_n].e = e;
            g.ent[g.ent_n].start = (float)clock;
            g.ent[g.ent_n].end = OPEN_TIME;
            g.ent_n++;
        }
    }
}

static void job_finish(void);

static void drop_recording(void) {
    int i;
    for (i = 0; i < RING; i++) {
        free(g.ring[i].e);
        g.ring[i].e = 0;
        g.ring[i].n = g.ring[i].cap = 0;
    }
    stream_free(&g.stream);
    free(g.fx);
    free(g.ent);
    g.fx = 0;
    g.ent = 0;
    g.fx_n = g.fx_cap = g.ent_n = 0;
    memset(g_ref_n, 0, sizeof(g_ref_n));
    for (i = 0; i < REPLAY_SLOTS; i++) {
        free(g_dec[i]);
        g_dec[i] = 0;
    }
    g.on = 0;
}

/* The names of the track's SCN and AIW as the header keeps them (spec_replay 8.2: the file names with their extension,
   as found by the track's loading): <stem>.scn / .aiw found without case in the GDB's folder, else the stem with the
   extension in capitals. */
static void scene_names(const char *gdb, char *scn, char *aiw, size_t cap) {
    char dir[PATH_CAP], stem[64], *all = 0, *p, *slash;
    int n, i, k;
    str_copy(dir, sizeof(dir), gdb);
    slash = strrchr(dir, '/');
    if (!slash) slash = strrchr(dir, '\\');
    str_copy(stem, sizeof(stem), slash ? slash + 1 : dir);
    if ((p = strrchr(stem, '.')) != 0) *p = 0;
    if (slash) slash[1] = 0;
    else dir[0] = 0;
    snprintf(scn, cap, "%s.SCN", stem);
    snprintf(aiw, cap, "%s.AIW", stem);
    n = dir[0] ? dir_list(dir, &all) : 0;
    for (p = all, i = 0; i < n; i++, p += strlen(p) + 1) {
        for (k = 0; k < 2; k++) {
            char want[80];
            snprintf(want, sizeof(want), "%s%s", stem, k ? ".aiw" : ".scn");
            if (strcasecmp(p, want) == 0) str_copy(k ? aiw : scn, cap, p);
        }
    }
    free(all);
}

void replay_begin(const ReplayStart *s) {
    int rr, rh, fid;
    char last[160];
    job_finish();
    str_copy(last, sizeof(last), g.last_save);
    if (g.on) drop_recording();
    memset(&g, 0, sizeof(g));
    str_copy(g.last_save, sizeof(g.last_save), last);
    rr = settings_value("Record Replays", 1) > 0.5f;
    rh = settings_value("Record Hotlaps", rr ? 1.0f : 0.0f) > 0.5f;
    if (!s || (!rr && !rh) || !s->car) return;
    g.st = *s;
    str_copy(g.root, sizeof(g.root), s->root ? s->root : "");
    str_copy(g.gdb, sizeof(g.gdb), s->gdb_path ? s->gdb_path : "");
    str_copy(g.rfm, sizeof(g.rfm), s->rfm_file ? s->rfm_file : "");
    str_copy(g.season, sizeof(g.season), s->season ? s->season : "");
    g.st.root = g.root;
    g.st.gdb_path = g.gdb;
    scene_names(g.gdb, g.scn, g.aiw, sizeof(g.scn));
    g.record_replays = rr;
    g.record_hotlaps = rh;
    fid = (int)settings_value("Replay Fidelity", 4);
    if (fid < 0) fid = 0;
    if (fid > 4) fid = 4;
    g.fidelity = fid;
    g.interval = k_interval[fid];
    g.tol_pos = k_tol_pos[fid];
    g.tol_ori = k_tol_ori[fid];
    g.super_player = settings_value("Super Player Replay", 1) > 0.5f;
    g.slots = s->slots > REPLAY_SLOTS ? REPLAY_SLOTS : s->slots;
    replay_dir(g.root, g.dir, sizeof(g.dir));
    if (!stream_create(&g.stream, settings_value("Record To Memory", 0) > 0.5f, g.dir)) {
        snprintf(g.last_save, sizeof(g.last_save), "replay: cannot open the working stream in %s", g.dir);
        return;
    }
    g.ent = xmalloc(sizeof(EntryRec) * ENTRY_CAP);
    g.last_pass = -1.0e9;
    g.last_ident = -1.0e9;
    g.rec_start = g.rec_end = -1.0;
    g.hot0 = g.hot1 = -1.0f;
    g.first = g.next = 0;
    g.on = 1;
}

static void pass(double clock);

void replay_pass(double clock) {
    uint64_t t0, dt;
    if (!g.on) return;
    t0 = thread_now_us();
    pass(clock);
    dt = thread_now_us() - t0;
    g.cost += dt;
    g.cost_n++;
    if (dt > g.cost_max) g.cost_max = dt;
    g_prof.passes++;
    g_prof.pass_us += dt;
    if (dt > g_prof.pass_max) g_prof.pass_max = dt;
}

static void pass(double clock) {
    double d;
    int s, kk;
    d = clock - g.last_pass;
    /* A pass only when the clock moved on by more than 0.01 s (3.1). */
    if (d <= 0.01) return;
    if (d > 1.0) d = 1.0;
    if (g.last_pass < -1.0e8) g.begin_clock = clock;
    g.last_pass = clock;
    g.last_clock = clock;
    /* A new slice each sampling interval (3.6). */
    g.ring_acc += (float)d;
    if (g.next == g.first || g.ring_acc > g.interval) {
        g.ring_acc = 0;
        new_slice();
    }
    /* Who drives what, every 0.15 s (3.5). */
    if (clock - g.last_ident >= 0.15) {
        g.last_ident = clock;
        identity(clock);
    }
    for (kk = 0; kk <= g.slots; kk++) {
        ReplayCar c;
        float acc[3] = {0, 0, 0};
        uint8_t p[SAMPLE_BYTES];
        Elem *e;
        int k, near;
        float q[4];
        if ((s = slot_at(kk)) < 0) continue;
        g.slot_acc[s] += (float)d;
        /* Past the interval the slot's counter goes back to 0 (not less the interval) and a sample is taken. */
        if (g.have_prev[s] && g.slot_acc[s] <= g.interval) continue;
        g.slot_acc[s] = 0;
        memset(&c, 0, sizeof(c));
        if (!g.st.car(s, &c)) {
            g.have_prev[s] = 0;
            continue;
        }
        if (c.lock > 0) g.lock[s] = c.lock;
        quat_of(c.rot, q);
        qnorm(q);
        near = g.have_prev[s] && clock - g.prev_t[s] > 1e-4 && clock - g.prev_t[s] < 1.0;
        if (near) {
            for (k = 0; k < 3; k++) acc[k] = (c.vel[k] - g.prev_vel[s][k]) / (float)(clock - g.prev_t[s]);
        }
        if (c.no_spin) {
            /* The rotation since the last sample, in the car's axes. */
            memset(c.spin, 0, sizeof(c.spin));
            if (near) {
                float inv[4] = {g.prev_q[s][0], -g.prev_q[s][1], -g.prev_q[s][2], -g.prev_q[s][3]}, r[4], v[3];
                qmul(inv, q, r);
                qlog(r, v);
                for (k = 0; k < 3; k++) c.spin[k] = v[k] / (float)(clock - g.prev_t[s]);
            }
        }
        memcpy(g.prev_q[s], q, sizeof(q));
        memcpy(g.prev_vel[s], c.vel, sizeof(c.vel));
        g.prev_t[s] = clock;
        g.have_prev[s] = 1;
        pack_sample(&c, acc, p);
        e = new_elem((float)clock, state_header(s, c.gear, g.st.session), p, SAMPLE_BYTES);
        if (e) {
            Ref *r;
            if (g_ref_n[s] >= REFS) {
                memmove(g_refs[s], g_refs[s] + 1, sizeof(Ref) * (REFS - 1));
                g_ref_n[s]--;
            }
            r = &g_refs[s][g_ref_n[s]++];
            r->seq = g.next - 1;
            r->idx = (int)(e - g.ring[(g.next - 1) % RING].e);
        }
    }
    /* One slot in twelve, in turn; the player's samples stay with Super Player Replay (3.3). */
    for (s = g.pass % 12; s < REPLAY_SLOTS; s += 12) {
        if (g.super_player && s == g.st.player_slot) continue;
        thin_slot(s);
    }
    g.pass++;
}

static uint32_t port_header(int slot, int sub) {
    return (uint32_t)(slot & 0xFF) | ((uint32_t)(sub & 63) << 18) | ((uint32_t)(g.st.session & 31) << 24) | ((uint32_t)CLASS_PORT << 29);
}

void replay_message(double clock, int slot, const char *text, int level) {
    uint8_t p[ELEM_DATA];
    size_t n;
    if (!g.on || !text || !text[0]) return;
    n = strlen(text);
    if (n > ELEM_DATA - 1) n = ELEM_DATA - 1;
    p[0] = (uint8_t)level;
    memcpy(p + 1, text, n);
    new_elem((float)clock, port_header(slot, REPLAY_EV_MESSAGE), p, (int)n + 1);
}

void replay_impact(double clock, int slot, const float point[3], float speed) {
    uint8_t p[16];
    if (!g.on) return;
    putf(p, point[0]);
    putf(p + 4, point[1]);
    putf(p + 8, point[2]);
    putf(p + 12, speed);
    new_elem((float)clock, port_header(slot, REPLAY_EV_IMPACT), p, 16);
}

void replay_weather_seed(double clock, unsigned seed, int mode) {
    uint8_t p[5];
    if (!g.on) return;
    put32(p, seed);
    p[4] = (uint8_t)mode;
    new_elem((float)clock, port_header(255, REPLAY_EV_WEATHER_SEED), p, 5);
}

/* Effects (spec_effets 15.2): the backfire is the game's vehicle event (class 1, sub-type 0, no payload); the wall
   skid (its layout in the game codes the height in a way not read) and the compact state of a car's effects (the game's
   way into the replay is not read, spec 17.9) are the port's events. */
void replay_backfire(double clock, int slot) {
    uint32_t hdr;
    if (!g.on) return;
    hdr = (uint32_t)(slot & 0xFF) | ((uint32_t)(g.st.session & 31) << 24) | ((uint32_t)CLASS_VEHICLE << 29);
    {
        static const uint8_t none = 0;
        new_elem((float)clock, hdr, &none, 0);
    }
}

static uint32_t game_header(int slot, int cls, int sub) {
    return (uint32_t)(slot & 0xFF) | ((uint32_t)(sub & 63) << 18) | ((uint32_t)(g.st.session & 7) << 24) | ((uint32_t)cls << 29);
}

static int unit127(float v) {
    return v > 1.0f ? 127 : v < -1.0f ? -127 : rnd(v * 127.0f);
}

/* A wall skid (spec_replay 10.4, sub_5A7BD0 / dispatch sub_499A90): class 1, sub-type 9, 28 bytes: the position packed as
   an object's, the wall's normal at 1/127 (sub_592630), the amount x 255; the game leaves the last 16 bytes as the
   message's memory held them (written 0 here). */
void replay_wallskid(double clock, int slot, const float data[7]) {
    uint8_t p[28];
    int k;
    if (!g.on) return;
    memset(p, 0, sizeof(p));
    pack_pos(data, p);
    for (k = 0; k < 3; k++) p[8 + k] = (uint8_t)(int8_t)unit127(data[3 + k]);
    {
        float a = data[6] * 255.0f;
        int v = rnd(a);
        p[11] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    }
    new_elem((float)clock, game_header(slot, CLASS_VEHICLE, 9), p, 28);
}

/* A car's compact effects state (spec_effets_restants 2.3, spec_replay 10.4; dispatch sub_490840): the game's vehicle
   event, class 1, sub-type 2, its 6 or 16 bytes as vfx_compact gives them (the wheels' skid integer in bits 6 and 7). */
void replay_fx_state(double clock, int slot, const uint8_t *state, int n) {
    uint8_t p[16];
    if (!g.on || !state || (n != 6 && n != 16)) return;
    memcpy(p, state, (size_t)n);
    new_elem((float)clock, game_header(slot, CLASS_VEHICLE, 2), p, n);
}

/* The standings (spec_replay 10.5, dispatch sub_491C60): class 3, sub-type 5, slot 255: three values of the leader
   (-1: none known), then the cars' slots in their order; the replay's places come from them. */
void replay_standings(double clock, const uint8_t *slots, int n) {
    uint8_t p[12 + REPLAY_SLOTS];
    if (!g.on || n < 0) return;
    if (n > REPLAY_SLOTS) n = REPLAY_SLOTS;
    putf(p, -1.0f);
    putf(p + 4, -1.0f);
    putf(p + 8, -1.0f);
    memcpy(p + 12, slots, (size_t)n);
    new_elem((float)clock, game_header(255, 3, 5), p, 12 + n);
}

/* A vehicle's sound (spec_replay 10.1; sub_5AFE80, sub_5AFFF0 for the gear changes 24..29, sub_5A7BD0 for the hits;
   packed by sub_491270): class 2, sub-type 0, the header's bits 27..28 at 1, 3 bytes: a word of the pitch ((p - 0.25) x
   136.26666, 0..511, bits 0..8), the volume (x 31, 0..31, bits 9..13) and the priority (bits 14..15), then the sound's
   number. The game's hits add a fourth byte, the other party (only its network's log reads it). */
void replay_vehicle_sound(double clock, int slot, int id, int prio, float vol, float pitch) {
    uint8_t p[3];
    int v, q;
    if (!g.on || slot < 0 || slot >= REPLAY_SLOTS || id < 0 || id > 255) return;
    v = vol < 0 ? 0 : vol > 1.0f ? 31 : rnd(vol * 31.0f);
    q = pitch < 0.25f ? 0 : pitch > 4.0f ? 511 : rnd((pitch - 0.25f) * 136.26666f);
    put16(p, (unsigned)(q + ((v + 32 * (prio & 3)) << 9)));
    p[2] = (uint8_t)id;
    new_elem((float)clock, game_header(slot, 2, 0) | (1u << 27), p, 3);
}

/* A car's hubs (~Hub Damage, the port's): class 7, its floats as given (100 bytes). */
void replay_hub(double clock, int slot, const float data[REPLAY_HUB_FLOATS]) {
    uint8_t p[REPLAY_HUB_FLOATS * 4];
    int k;
    if (!g.on || slot < 0 || slot >= REPLAY_SLOTS) return;
    for (k = 0; k < REPLAY_HUB_FLOATS; k++) putf(p + 4 * k, data[k]);
    new_elem((float)clock, port_header(slot, REPLAY_EV_HUB), p, (int)sizeof(p));
}

/* A record of a car's soft pieces (the port's, class 7, sub-type REPLAY_EV_SOFT, spin.h): in pieces of at most
   ELEM_DATA bytes, each the record's number for its slot, its piece's place and the count, then its bytes (the game
   skips them by their size, as every class 7 element). */
int replay_soft(double clock, int slot, const void *rec, int size) {
    static uint8_t seq[256];
    uint8_t p[ELEM_DATA];
    int room = REPLAY_SOFT_PIECE, count, i, ok = 1;
    if (!g.on || slot < 0 || (slot >= REPLAY_SLOTS && slot != 255) || !rec || size <= 0) return 0;
    count = (size + room - 1) / room;
    if (count > 15) return 0;
    seq[slot]++;
    for (i = 0; i < count; i++) {
        int n = size - i * room < room ? size - i * room : room;
        p[0] = seq[slot];
        p[1] = (uint8_t)(i << 4 | count);
        memcpy(p + 2, (const uint8_t *)rec + i * room, (size_t)n);
        if (!new_elem((float)clock, port_header(slot, REPLAY_EV_SOFT), p, n + 2)) ok = 0;
    }
    return ok;
}

void replay_water(double clock, const unsigned char *data, int size) {
    if (!g.on || !data || size <= 0 || size > ELEM_DATA) return;
    new_elem((float)clock, port_header(255, REPLAY_EV_WATER), data, size);
}

void replay_dry(double clock, const unsigned char *data, int size) {
    if (!g.on || !data || size <= 0 || size > ELEM_DATA) return;
    new_elem((float)clock, port_header(255, REPLAY_EV_DRY), data, size);
}

/* A body's deformation (sub_5A5250): class 1, sub-type 7, 10 bytes: the point over (2, 1.5, 3.5) and the vector, each
   at 1/127 in three signed bytes (sub_592630), then the float the body orders its operations by. */
void replay_deform(double clock, int slot, const float point[3], const float vec[3], float key) {
    uint8_t p[10];
    if (!g.on || slot < 0 || slot >= REPLAY_SLOTS) return;
    p[0] = (uint8_t)(int8_t)unit127(point[0] * 0.5f);
    p[1] = (uint8_t)(int8_t)unit127(point[1] * 0.66666669f);
    p[2] = (uint8_t)(int8_t)unit127(point[2] * 0.2857143f);
    p[3] = (uint8_t)(int8_t)unit127(vec[0]);
    p[4] = (uint8_t)(int8_t)unit127(vec[1]);
    p[5] = (uint8_t)(int8_t)unit127(vec[2]);
    putf(p + 6, key);
    new_elem((float)clock, game_header(slot, CLASS_VEHICLE, 7), p, 10);
}

/* The weather's state (sub_5C3C80 -> sub_5C1D20): class 1, sub-type 4, slot 255, 14 bytes as packed by the weather. */
void replay_weather(double clock, const unsigned char state[14]) {
    if (!g.on || !state) return;
    new_elem((float)clock, game_header(255, CLASS_VEHICLE, 4), state, 14);
}

/* The clouds' maps (sub_5C1AF0): class 1, sub-type 5, slot 255, the two names each with its NUL. */
void replay_sky(double clock, const char *clouds_s, const char *clouds_r) {
    uint8_t p[96];
    size_t a = strlen(clouds_s ? clouds_s : ""), b = strlen(clouds_r ? clouds_r : "");
    if (!g.on) return;
    if (a > 31) a = 31;
    if (b > 31) b = 31;
    memcpy(p, clouds_s ? clouds_s : "", a);
    p[a] = 0;
    memcpy(p + a + 1, clouds_r ? clouds_r : "", b);
    p[a + 1 + b] = 0;
    new_elem((float)clock, game_header(255, CLASS_VEHICLE, 5), p, (int)(a + b + 2));
}

/* A storm's event (sub_5C3C80): the lightning class 1, sub-type 6, the thunder class 2, sub-type 1, slot 255, one byte:
   the value x 255 truncated. */
void replay_storm(double clock, int thunder, float value) {
    uint8_t p[1];
    int v = (int)(value * 255.0f);
    if (!g.on) return;
    p[0] = (uint8_t)(v < 0 ? 0 : v > 255 ? 255 : v);
    new_elem((float)clock, thunder ? game_header(255, 2, 1) : game_header(255, CLASS_VEHICLE, 6), p, 1);
}

/* A car reset with the first argument 0 (sub_590210: the return to the monitor, the getting in): class 1, sub-type 8, four
   bytes, the float of the reset's clock (dbl_9D5C80, written past the header right after sub_491BB0, before the frame's
   recorder takes the message): the time the dispatcher gives the body's full repair (sub_58FEB0). Until 28 November 2026
   the port wrote the header alone. */
void replay_body_reset(double clock, int slot) {
    uint8_t p[4];
    if (!g.on || slot < 0 || slot >= REPLAY_SLOTS) return;
    putf(p, (float)clock);
    new_elem((float)clock, game_header(slot, CLASS_VEHICLE, 8), p, 4);
}

/* A repair at the stop (sub_560670 at the service's start, repair asked): class 5, sub-type 1 for the full repair, else 0,
   and no payload: the game writes the header alone, its dispatcher reads the float it passes to sub_58FDC0 (the time of
   the body's trim, sub_58CFC0) from the message's memory past it (whatever an earlier message left there). */
void replay_repair(double clock, int slot, int full) {
    static const uint8_t none[1] = {0};
    if (!g.on || slot < 0 || slot >= REPLAY_SLOTS) return;
    new_elem((float)clock, game_header(slot, 5, full ? 1 : 0), none, 0);
}

/* A timing line crossed (spec_replay 10.3; written by sub_46C6F0, read by sub_44BA90 / sub_44A520): class 3, sub-type 6,
   11 bytes: the time into the lap at that line (-1 unknown), the crossing time, the lap (bits 0..13, 0x3FFF none) with
   the line (bits 14..15: 1 sector 1's end, 2 sector 2's, 0 the lap's), the car's fuel over its tank x 255 rounded as the
   FPU does (the vehicle's +12636 x +12644: fuel x 1 / tank; the dispatcher keeps the lowest of a lap in its record, +0x12,
   the results' fuel=). The header's bits 27..28 are 3 at the lap's line, 2 at a sector's (3 - (line != 0)). The game's
   14-byte form (three more bytes copied into the vehicle) is a network client's only (dword_9C8148 == 2). */
void replay_lap(double clock, int slot, float into_lap, float crossing, int lap, int line, float fuel) {
    uint8_t p[11];
    int f;
    if (!g.on || slot < 0 || slot >= REPLAY_SLOTS) return;
    putf(p, into_lap);
    putf(p + 4, crossing);
    put16(p + 8, (unsigned)((lap < 0 || lap > 0x3FFE ? 0x3FFF : lap) | ((line & 3) << 14)));
    f = rnd(fuel * 255.0f);
    p[10] = (uint8_t)(f < 0 ? 0 : f > 255 ? 255 : f);
    new_elem((float)clock, game_header(slot, 3, 6) | ((uint32_t)(line != 0 ? 2 : 3) << 27), p, 11);
}

/* A free object's state (spec_replay 10.2, sub_441C90 / sub_445660): class 0, sub-type its type, slot 255, the session in
   bits 24..26 and the object's replay state in 27..28; 24 bytes as the game packs them (sub_490870, sub_4909E0,
   sub_490C90, sub_4412F0; every rounding the FPU's, to the nearest). */
#define OBJECT_BYTES 24

static int rnd(float v) {
    return (int)lrintf(v);
}

/* x and z at 1/64 m on 22 bits, y at 1/128 m on 20 bits split over the two words' tops. */
static void pack_pos(const float p[3], uint8_t *o) {
    int x = p[0] > 32767.98f ? 0x1FFFFF : p[0] < -32767.98f ? -2097151 : rnd(p[0] * 64.0f);
    int y = p[1] > 4095.9919f ? 0x7FFFF : p[1] < -4095.9919f ? -524287 : rnd(p[1] * 128.0f);
    int z = p[2] > 32767.98f ? 0x1FFFFF : p[2] < -32767.98f ? -2097151 : rnd(p[2] * 64.0f);
    uint32_t w0 = ((uint32_t)x & 0x3FFFFFu) | ((uint32_t)y << 22);
    uint32_t w1 = ((uint32_t)z & 0x3FFFFFu) | (((uint32_t)y << 12) & 0xFFC00000u);
    put32(o, w0);
    put32(o + 4, w1);
}

static void unpack_pos(const uint8_t *in, float p[3]) {
    uint32_t w0 = get32(in), w1 = get32(in + 4);
    p[0] = (float)sign_extend(w0, 22) / 64.0f;
    p[2] = (float)sign_extend(w1, 22) / 64.0f;
    p[1] = (float)(int32_t)((w1 & 0xFFC00000u) + ((w0 >> 10) & 0x3FF000u)) / 524288.0f;
}

/* The quaternion (w, x, y, z of the game's matrix, the port's convention) without its largest part: its index on 2 bits,
   the three others on 10 bits each, x 722.66315 + 511; the sign made positive on the part left out. */
static uint32_t pack_quat(const float q[4]) {
    int big = 0, k, n = 0;
    float s = 1.0f;
    int c[3];
    for (k = 1; k < 4; k++) {
        if (fabsf(q[k]) > fabsf(q[big])) big = k;
    }
    if (q[big] < 0) s = -1.0f;
    for (k = 0; k < 4; k++) {
        if (k != big) c[n++] = rnd(s * q[k] * 722.66315f) + 511;
    }
    return ((uint32_t)big << 30) | (((uint32_t)c[0] & 0x3FFu) << 20) | (((uint32_t)c[1] & 0x3FFu) << 10) | ((uint32_t)c[2] & 0x3FFu);
}

static void unpack_quat(uint32_t w, float q[4]) {
    float c[3], big;
    int k, n = 0, at = (int)(w >> 30);
    c[0] = (float)((int)((w >> 20) & 0x3FF) - 511) * 0.0013837706f;
    c[1] = (float)((int)((w >> 10) & 0x3FF) - 511) * 0.0013837706f;
    c[2] = (float)((int)(w & 0x3FF) - 511) * 0.0013837706f;
    big = 1.0f - c[0] * c[0] - c[1] * c[1] - c[2] * c[2];
    big = big > 0 ? sqrtf(big) : 0;
    for (k = 0; k < 4; k++) q[k] = k == at ? big : c[n++];
}

/* One part of the spin: x and z on 11 bits (10 + a range bit), y on 10 (9 + the bit): 1/8 rad/s up to 63.875 (31.875 for
   y), beyond it 1/4 rad/s from 63.75 (31.75) up to 191.5 (95.5). */
static uint32_t spin_code(float v, float lim, float far_lim, float base, uint32_t range_bit, int hi) {
    int c;
    if (v <= lim) {
        if (v >= -lim) return (uint32_t)rnd(v * 8.0f) & ~range_bit;
        if (v >= -far_lim) return (uint32_t)rnd((v + base) * 4.0f);
        return (uint32_t)(-hi);
    }
    if (v <= far_lim) {
        c = rnd((v - base) * 4.0f);
        return (uint32_t)c | range_bit;
    }
    return (uint32_t)(hi | (int)range_bit);
}

static uint32_t pack_spin(const float s[3]) {
    uint32_t x = spin_code(s[0], 63.875f, 191.5f, 63.75f, 0x400u, 511), y = spin_code(s[1], 31.875f, 95.5f, 31.75f, 0x200u, 255);
    uint32_t z = spin_code(s[2], 63.875f, 191.5f, 63.75f, 0x400u, 511);
    return (x & 0x7FFu) + (((y & 0x3FFu) + (z << 10)) << 11);
}

static void unpack_spin(uint32_t w, float s[3]) {
    float v;
    if (w & 0x400u) {
        v = (float)((int32_t)(w << 22) >> 22) * 0.25f;
        s[0] = v >= 0 ? v + 63.75f : v - 63.75f;
    } else {
        s[0] = (float)((int32_t)(w << 22) >> 22) * 0.125f;
    }
    if (w & 0x100000u) {
        v = (float)((int32_t)((w & 0xFFFFF800u) << 12) >> 23) * 0.25f;
        s[1] = v >= 0 ? v + 31.75f : v - 31.75f;
    } else {
        s[1] = (float)((int32_t)((w & 0xFFFFF800u) << 12) >> 23) * 0.125f;
    }
    if ((int32_t)w < 0) {
        v = (float)((int32_t)((w & 0xFFE00000u) << 1) >> 22) * 0.25f;
        s[2] = v >= 0 ? v + 63.75f : v - 63.75f;
    } else {
        s[2] = (float)((int32_t)((w & 0xFFE00000u) << 1) >> 22) * 0.125f;
    }
}

static int vel_code(float v) {
    return v > 255.99001f ? 0x7FFF : v < -255.99001f ? -32767 : rnd(v * 128.0f);
}

void replay_object(int type, const ReplayObject *o) {
    uint8_t p[OBJECT_BYTES];
    uint32_t hdr;
    float q[4];
    int k;
    if (!g.on || !o || type < 0 || type > 5) return;
    put16(p, (unsigned)o->number);
    pack_pos(o->pos, p + 2);
    quat_of(o->rot, q);
    qnorm(q);
    put32(p + 10, pack_quat(q));
    put32(p + 14, pack_spin(o->spin));
    for (k = 0; k < 3; k++) put16(p + 18 + 2 * k, (unsigned)vel_code(o->vel[k]) & 0xFFFFu);
    hdr = 0xFFu | ((uint32_t)type << 18) | ((uint32_t)(((g.st.session & 7) + 8 * (o->state & 3)) & 31) << 24) |
          ((uint32_t)CLASS_STATE << 29);
    new_elem((float)o->t, hdr, p, OBJECT_BYTES);
}

/* A piece's half the air tore off (~Part Torn Off By The Air, port.h): the port's, class 7, sub-type REPLAY_EV_CHUNK, the
   free object's 24 bytes (its number, place, turn, spin and velocity as replay_object packs them). */
void replay_chunk(const ReplayObject *o) {
    uint8_t p[OBJECT_BYTES];
    float q[4];
    int k;
    if (!g.on || !o) return;
    put16(p, (unsigned)o->number);
    pack_pos(o->pos, p + 2);
    quat_of(o->rot, q);
    qnorm(q);
    put32(p + 10, pack_quat(q));
    put32(p + 14, pack_spin(o->spin));
    for (k = 0; k < 3; k++) put16(p + 18 + 2 * k, (unsigned)vel_code(o->vel[k]) & 0xFFFFu);
    new_elem((float)o->t, port_header(255, REPLAY_EV_CHUNK), p, OBJECT_BYTES);
}

int replay_object_read(const void *data, int size, ReplayObject *out) {
    const uint8_t *p = (const uint8_t *)data;
    float q[4];
    int k;
    if (!data || !out || size < OBJECT_BYTES) return 0;
    memset(out, 0, sizeof(*out));
    out->number = (int)get16(p);
    out->t = replay_event_time();
    unpack_pos(p + 2, out->pos);
    unpack_quat(get32(p + 10), q);
    qnorm(q);
    rot_of_quat(q, out->rot);
    unpack_spin(get32(p + 14), out->spin);
    for (k = 0; k < 3; k++) out->vel[k] = (float)(int16_t)get16(p + 18 + 2 * k) / 128.0f;
    return 1;
}

void replay_hotlap(float lap_start, float lap_end) {
    if (!g.on) return;
    g.hot0 = lap_start;
    g.hot1 = lap_end;
}

/* ---------- writing the .Vcr (spec_replay 8) ---------- */

typedef struct Out {
    gzFile gz;
    FILE *f;
    int ok;
} Out;

static void out_write(Out *o, const void *data, size_t n) {
    if (!o->ok || !n) return;
    if (o->gz) {
        if (gzwrite(o->gz, data, (unsigned)n) != (int)n) o->ok = 0;
    } else if (fwrite(data, 1, n, o->f) != n) {
        o->ok = 0;
    }
}

static void out_u32(Out *o, uint32_t v) {
    uint8_t b[4];
    put32(b, v);
    out_write(o, b, 4);
}

static void out_f(Out *o, float v) {
    uint8_t b[4];
    putf(b, v);
    out_write(o, b, 4);
}

static void out_str(Out *o, const char *s) {
    out_u32(o, (uint32_t)strlen(s));
    out_write(o, s, strlen(s));
}

static void base_name(const char *path, char *out, size_t cap, int strip_ext) {
    const char *b = path, *c;
    char *dot;
    for (c = path; *c; c++) {
        if (*c == '/' || *c == '\\') b = c + 1;
    }
    str_copy(out, cap, b);
    if (strip_ext && (dot = strrchr(out, '.')) != 0) *dot = 0;
}

static int entry_cmp(const void *a, const void *b) {
    const EntryRec *x = a, *y = b;
    if (x->slot != y->slot) return x->slot - y->slot;
    return x->start < y->start ? -1 : x->start > y->start;
}

/* What the header of a .Vcr says (spec_replay 8.2, 8.3, 9.4). */
typedef struct VcrHead {
    char rfm[64], season[64], scn[64], aiw[64];
    int player_slot, session, flag, start_min;
    EntryRec *ent;
    int ent_n;
    uint8_t *studio; /* the studio's block */
    size_t studio_n;
} VcrHead;

static void head_free(VcrHead *h) {
    free(h->ent);
    free(h->studio);
    h->ent = 0;
    h->studio = 0;
    h->ent_n = 0;
    h->studio_n = 0;
}

/* The studio's block into memory. */
typedef struct MemOut {
    uint8_t *p;
    size_t n, cap;
} MemOut;

static void mem_put(void *ctx, const void *data, size_t n) {
    MemOut *m = ctx;
    if (m->n + n > m->cap) {
        size_t c = m->cap ? m->cap * 2 : 256;
        while (c < m->n + n) c *= 2;
        m->p = xrealloc(m->p, c);
        m->cap = c;
    }
    memcpy(m->p + m->n, data, n);
    m->n += n;
}

static void head_studio(VcrHead *h) {
    MemOut m = {0, 0, 0};
    StudioIO io = {&m, 0, mem_put};
    studio_write(&io);
    free(h->studio);
    h->studio = m.p;
    h->studio_n = m.n;
}

/* One write of a .Vcr from a stream of frames: all of them, those of ]a ; b] (the hotlap), or those of the studio's
   windows with only the class 3 / sub-type 6 elements of the others (sub_44C470). */
typedef struct VcrWrite {
    char path[PATH_CAP];
    int mode;           /* 0 plain, 4 gzip level 9 (the third word of the engine's header line) */
    int range;          /* 1: the frames of ]a ; b] */
    float a, b;         /* the header's start and end */
    float *win;         /* the studio's windows */
    int nwin;
    int rotate;         /* the session's set (4.1) afterwards: name, in dir */
    char name[160];
    char notice[32];    /* "Saving Replay", "Saving Hotlap" */
} VcrWrite;

typedef struct VcrJob {
    VcrHead h;
    Stream own;         /* the stream the job took over (a recording that ended, a replay left) */
    Stream *src;
    FrameIx *fx;
    int fx_n, own_fx;
    char dir[PATH_CAP];
    VcrWrite w[2];
    int nw;
    char note[320];
    char session_file[PATH_CAP]; /* the session's replay written (its name after the numbering), "" none */
} VcrJob;

static int is_lap_elem(uint32_t hdr) {
    return (hdr & 0xE0000000u) == 0x60000000u && (hdr & 0xFC0000u) == 0x180000u;
}

/* Bytes of frame i in the stream. */
static size_t frame_end(const VcrJob *j, int i) {
    return i + 1 < j->fx_n ? j->fx[i + 1].off : j->src->len;
}

/* 0 the frame is left out, 1 all of it, 2 its class 3 / 6 elements only. */
static int frame_kind(const VcrWrite *w, float t) {
    int k;
    if (w->range) return t > w->a && t <= w->b;
    if (!w->nwin) return 1;
    for (k = 0; k < w->nwin; k++) {
        if (t > w->win[2 * k] && t < w->win[2 * k + 1]) return 1;
    }
    return 2;
}

/* The class 3 / 6 elements of frame i, copied to buf (header, time byte, payload), their count. */
static int lap_elems(const VcrJob *j, int i, uint8_t *buf, size_t cap, size_t *used) {
    size_t off = j->fx[i].off + 6, end = frame_end(j, i);
    int n = 0;
    uint32_t k;
    *used = 0;
    for (k = 0; k < j->fx[i].n && off + 5 <= end; k++) {
        uint8_t eh[5];
        uint32_t hdr, size;
        if (stream_read(j->src, off, eh, 5) != 5) break;
        hdr = get32(eh);
        size = (hdr >> 8) & 0x3FF;
        if (is_lap_elem(hdr) && *used + 5 + size <= cap) {
            if (stream_read(j->src, off, buf + *used, 5 + size) != 5 + size) break;
            *used += 5 + size;
            n++;
        }
        off += 5 + size;
    }
    return n;
}

/* The engine's line before the data (spec_replay 8.1). */
static void out_engine_line(Out *o, int mode) {
    static const char head[] = "//[[gMb1.002f (c)2007    ]] [[";
    out_write(o, head, sizeof(head) - 1);
    out_u32(o, 0x20202020u);
    out_u32(o, 0x20202020u);
    out_u32(o, 0x20202020u + (uint32_t)mode);
    out_write(o, "]]\n", 3);
}

static int write_one(VcrJob *j, VcrWrite *w) {
    Out o;
    uint32_t frames = 0, items = 0;
    int i;
    uint8_t *buf = xmalloc(65536);
    memset(&o, 0, sizeof(o));
    for (i = 0; i < j->fx_n; i++) {
        int kind = frame_kind(w, j->fx[i].t);
        if (kind == 1) {
            frames++;
            items += j->fx[i].n;
        } else if (kind == 2) {
            size_t used;
            int n = lap_elems(j, i, buf, 65536, &used);
            if (n) {
                frames++;
                items += (uint32_t)n;
            }
        }
    }
    if (!frames) {
        free(buf);
        return 0;
    }
    {
        /* The game's ANSI path (a translated TrackName) as the system's (common.h, spec_langue 3.3). */
        char sys_path[PATH_CAP];
        const char *sp = path_to_system(w->path, sys_path, sizeof(sys_path));
        if (w->mode) o.gz = gzopen(sp, "wb9");
        else o.f = fopen(sp, "wb");
    }
    if (!o.gz && !o.f) {
        free(buf);
        return 0;
    }
    o.ok = 1;
    out_engine_line(&o, w->mode);
    out_write(&o, "IRSR", 4);
    out_f(&o, 1.05f);
    out_str(&o, j->h.rfm);
    out_str(&o, j->h.season);
    out_str(&o, j->h.scn);
    out_str(&o, j->h.aiw);
    {
        uint8_t h[4];
        h[0] = (uint8_t)j->h.player_slot;
        h[1] = (uint8_t)((j->h.session & 0x7F) | (j->h.flag ? 0x80 : 0));
        put16(h + 2, (unsigned)(j->h.start_min & 0xFFFF));
        out_write(&o, h, 4);
    }
    out_u32(&o, (uint32_t)j->h.ent_n);
    for (i = 0; i < j->h.ent_n; i++) {
        const EntryRec *e = &j->h.ent[i];
        uint8_t b0[2];
        char fixed[32];
        size_t n = strlen(e->e.driver);
        if (n > 31) n = 31;
        b0[0] = (uint8_t)e->slot;
        b0[1] = (uint8_t)n;
        out_write(&o, b0, 2);
        out_write(&o, e->e.driver, n);
        b0[0] = 0; /* second text, empty as the game writes it */
        out_write(&o, b0, 1);
        memset(fixed, 0, sizeof(fixed));
        memcpy(fixed, e->e.veh, strnlen(e->e.veh, 31));
        out_write(&o, fixed, 32);
        memset(fixed, 0, sizeof(fixed));
        memcpy(fixed, e->e.skin, strnlen(e->e.skin, 31));
        out_write(&o, fixed, 32);
        out_write(&o, e->e.upgrade, 8);
        out_f(&o, e->start);
        out_f(&o, e->end);
    }
    out_write(&o, j->h.studio, j->h.studio_n);
    out_u32(&o, frames);
    out_u32(&o, items);
    out_f(&o, -10.0f);
    out_f(&o, w->a);
    out_f(&o, w->b);
    out_f(&o, w->b - w->a);
    for (i = 0; i < j->fx_n && o.ok; i++) {
        int kind = frame_kind(w, j->fx[i].t);
        if (kind == 1) {
            size_t off = j->fx[i].off, end = frame_end(j, i);
            while (off < end && o.ok) {
                size_t n = end - off > 65536 ? 65536 : end - off, got = stream_read(j->src, off, buf, n);
                if (!got) {
                    o.ok = 0;
                    break;
                }
                out_write(&o, buf, got);
                off += got;
            }
        } else if (kind == 2) {
            size_t used;
            int n = lap_elems(j, i, buf, 65536, &used);
            if (n) {
                uint8_t fh[6];
                putf(fh, j->fx[i].t);
                put16(fh + 4, (unsigned)n);
                out_write(&o, fh, 6);
                out_write(&o, buf, used);
            }
        }
    }
    free(buf);
    if (o.gz) {
        if (gzclose(o.gz) != Z_OK) o.ok = 0;
    } else if (fclose(o.f) != 0) {
        o.ok = 0;
    }
    if (!o.ok) plat_remove(w->path);
    return o.ok;
}

/* Track name of the file (4.1): GDB TrackName, cut at the first comma, 127 characters at most. */
static void track_name(char *out, size_t cap) {
    uint8_t *text = 0;
    size_t size = 0;
    const char *p;
    base_name(g.gdb, out, cap, 1);
    if (!read_file(g.gdb, &text, &size)) return;
    text = xrealloc(text, size + 1);
    text[size] = 0;
    for (p = (const char *)text; *p;) {
        char line[256], *eq;
        size_t n = 0;
        while (*p && *p != '\n' && *p != '\r') {
            if (n + 1 < sizeof(line)) line[n++] = *p;
            p++;
        }
        while (*p == '\n' || *p == '\r') p++;
        line[n] = 0;
        eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        if (strcasecmp(str_trim(line), "TrackName") == 0) {
            char *v = str_trim(eq + 1), *c, full[256];
            if ((c = strstr(v, "//")) != 0) *c = 0;
            v = str_trim(v);
            if (*v == '"') v++;
            if ((c = strchr(v, '"')) != 0) *c = 0;
            /* The whole name through the dictionary, then cut at the first comma (sub_4524D0; spec_langue 2.7). */
            str_copy(full, sizeof(full), lang_tr(v));
            if ((c = strchr(full, ',')) != 0) *c = 0;
            v = str_trim(full);
            if (*v) {
                str_copy(out, cap < 128 ? cap : 128, v);
            }
            break;
        }
    }
    free(text);
}

/* Numbered set (4.1): files <name><separator><digits...>.Vcr; at Number Track Replays or more the lowest number goes;
   the new file becomes <name> <highest + 1>.Vcr. */
static void rotate(const char *dir, const char *name, int keep, const char *working, char *final_path, size_t cap) {
    char *all = 0, *p;
    int n, i, count = 0, lo = 0, hi = 0;
    size_t len = strlen(name);
    char lo_name[256] = "";
    if (keep < 1) keep = 1;
    n = dir_list(dir, &all);
    for (p = all, i = 0; i < n; i++, p += strlen(p) + 1) {
        int num;
        if (!ends_with_ci(p, ".vcr") || strlen(p) < len + 2 || strncasecmp(p, name, len) != 0) continue;
        if (!(p[len + 1] >= '0' && p[len + 1] <= '9')) continue;
        num = atoi(p + len + 1);
        if (count == 0 || num < lo) {
            lo = num;
            str_copy(lo_name, sizeof(lo_name), p);
        }
        if (count == 0 || num > hi) hi = num;
        count++;
    }
    free(all);
    if (count >= keep && lo_name[0]) {
        char path[PATH_CAP];
        snprintf(path, sizeof(path), "%s%s", dir, lo_name);
        plat_remove(path);
    }
    snprintf(final_path, cap, "%s%s %d.Vcr", dir, name, hi + 1);
    plat_remove(final_path);
    if (plat_rename(working, final_path) < 0) str_copy(final_path, cap, working);
}

static void job_free(VcrJob *j) {
    int i;
    head_free(&j->h);
    if (j->own.open) stream_free(&j->own);
    if (j->own_fx) free(j->fx);
    for (i = 0; i < j->nw; i++) free(j->w[i].win);
    free(j);
}

static int g_keep_replays = 5;

static void job_run(VcrJob *j) {
    int i;
    size_t n = 0;
    uint64_t t0 = thread_now_us();
    j->note[0] = 0;
    for (i = 0; i < j->nw; i++) {
        VcrWrite *w = &j->w[i];
        if (write_one(j, w)) {
            char final_path[PATH_CAP];
            PlatStat st;
            str_copy(final_path, sizeof(final_path), w->path);
            if (w->rotate) rotate(j->dir, w->name, g_keep_replays, w->path, final_path, sizeof(final_path));
            if (!w->range) str_copy(j->session_file, sizeof(j->session_file), final_path);
            n += (size_t)snprintf(j->note + n, sizeof(j->note) - n, "%s%s: %s (%ld bytes, %.0f ms)", n ? "; " : "", w->notice, final_path,
                                  plat_stat(final_path, &st) == 0 ? (long)st.size : -1L, (double)(thread_now_us() - t0) / 1000.0);
        }
        if (n >= sizeof(j->note)) n = sizeof(j->note) - 1;
    }
}

/* The writes in a thread of their own (~Replay Save Thread), or right here. */
static Thread g_job_thread;
static VcrJob *g_job;
static volatile int g_job_done;

static void job_thread(void *arg) {
    job_run((VcrJob *)arg);
    g_job_done = 1;
}

/* The session's replay this program wrote last (the server's REPLAYFILE, spec_multijoueur 14). */
static char g_last_file[PATH_CAP];

const char *replay_last_file(void) {
    return g_last_file;
}

static void job_finish(void) {
    if (!g_job) return;
    thread_join(&g_job_thread);
    str_copy(g.last_save, sizeof(g.last_save), g_job->note);
    if (g_job->session_file[0]) str_copy(g_last_file, sizeof(g_last_file), g_job->session_file);
    job_free(g_job);
    g_job = 0;
    g_job_done = 0;
}

void replay_flush(void) {
    job_finish();
}

/* A write of the save thread that has ended: its working stream, file and memory given back (it waits for nothing). */
static void job_reap(void) {
    if (g_job && g_job_done) job_finish();
}

static void job_start(VcrJob *j) {
    job_finish();
    g_keep_replays = (int)settings_value("Number Track Replays", 5);
    if (port_on(PORT_REPLAY_SAVE_THREAD)) {
        g_job = j;
        g_job_done = 0;
        if (thread_create(&g_job_thread, "rfvita_vcr", job_thread, j, THREAD_CORE_ANY, 128 * 1024) == 0) return;
        g_job = 0;
    }
    job_run(j);
    str_copy(g.last_save, sizeof(g.last_save), j->note);
    if (j->session_file[0]) str_copy(g_last_file, sizeof(g_last_file), j->session_file);
    job_free(j);
}

static void (*g_notice)(const char *text);

void replay_on_notice(void (*fn)(const char *text)) {
    g_notice = fn;
}

/* The recording's header: its strings, its cars, a studio block of a recording nobody edited (spec 8.2, 9.4). */
static void head_of_recording(VcrHead *h) {
    memset(h, 0, sizeof(*h));
    str_copy(h->rfm, sizeof(h->rfm), g.rfm);
    str_copy(h->season, sizeof(h->season), g.season);
    str_copy(h->scn, sizeof(h->scn), g.scn);
    str_copy(h->aiw, sizeof(h->aiw), g.aiw);
    h->player_slot = g.st.player_slot;
    h->session = g.st.session;
    h->start_min = g.st.start_minutes;
    qsort(g.ent, (size_t)g.ent_n, sizeof(EntryRec), entry_cmp);
    if (g.ent_n) {
        h->ent = xmalloc(sizeof(EntryRec) * (size_t)g.ent_n);
        memcpy(h->ent, g.ent, sizeof(EntryRec) * (size_t)g.ent_n);
        h->ent_n = g.ent_n;
    }
    {
        /* The timeline as a new one: time 0, FramesPerSecond 0, no track (the studio is not used while recording). */
        MemOut m = {0, 0, 0};
        uint8_t z[12];
        memset(z, 0, sizeof(z));
        mem_put(&m, z, sizeof(z));
        h->studio = m.p;
        h->studio_n = m.n;
    }
}

void replay_end(int is_race, int force) {
    static const char *const suffix[8] = {"ST", "S1", "S2", "S3", "S4", "SQ", "SW", "SR"};
    char name[160];
    int all = settings_value("Save All Replay Sessions", 0) > 0.5f, mode = settings_value("Compress Replay", 1) > 0.5f ? 4 : 0;
    VcrJob *j;
    if (!g.on) return;
    while (g.next > g.first) flush_oldest();
    make_dirs(g.dir);
    track_name(name, sizeof(name));
    if (all) {
        size_t n = strlen(name);
        snprintf(name + n, sizeof(name) - n, " %s", g.st.session >= 0 && g.st.session < 8 ? suffix[g.st.session] : "NA");
    }
    g.last_save[0] = 0;
    j = xmalloc(sizeof(VcrJob));
    memset(j, 0, sizeof(*j));
    head_of_recording(&j->h);
    str_copy(j->dir, sizeof(j->dir), g.dir);
    /* 1. The hotlap: from 3 s before the best lap to 1.5 s after it. */
    if (g.record_hotlaps && g.hot1 > g.hot0 && g.hot0 >= 0) {
        VcrWrite *w = &j->w[j->nw++];
        /* " HOT LAP" through the dictionary in the file's name, the notice too (sub_44DBA0). */
        snprintf(w->path, sizeof(w->path), "%s%s %s.Vcr", g.dir, name, lang_tr("HOT LAP"));
        w->mode = mode;
        w->range = 1;
        w->a = g.hot0 - 3.0f;
        w->b = g.hot1 + 1.5f;
        str_copy(w->notice, sizeof(w->notice), "Saving Hotlap");
        if (g_notice) g_notice(lang_tr("Saving Hotlap"));
    }
    /* 2. The session: a race, or every session with Save All Replay Sessions, of 5 s at least; the recorded range is the
       session's clock from the first pass to the last (sub_44C020: this+7220, this+7224). */
    if ((is_race || all || force) && g.last_clock - g.begin_clock >= 5.0 && g.record_replays && g.fx_n > 0) {
        VcrWrite *w = &j->w[j->nw++];
        snprintf(w->path, sizeof(w->path), "%s%s.Vcr", g.dir, name);
        w->mode = mode;
        w->a = (float)g.begin_clock;
        w->b = (float)g.last_clock;
        w->rotate = 1;
        str_copy(w->name, sizeof(w->name), name);
        str_copy(w->notice, sizeof(w->notice), "Saving Replay");
        if (g_notice) g_notice(lang_tr("Saving Replay"));
    }
    if (!j->nw) {
        job_free(j);
        drop_recording();
        return;
    }
    /* The job takes the working stream and the frames' index over; the recorder lets them go. */
    j->own = g.stream;
    memset(&g.stream, 0, sizeof(g.stream));
    j->src = &j->own;
    j->fx = g.fx;
    j->fx_n = g.fx_n;
    j->own_fx = 1;
    g.fx = 0;
    g.fx_n = g.fx_cap = 0;
    drop_recording();
    job_start(j);
}

int replay_debug_line(char *out, size_t cap) {
    if (g_job && g_job_done) job_finish();
    if (g.on) {
        int live = 0, i, s;
        size_t held = sizeof(Ref) * REPLAY_SLOTS * REFS + sizeof(FrameIx) * (size_t)g.fx_cap + sizeof(EntryRec) * ENTRY_CAP;
        for (i = 0; i < RING; i++) held += sizeof(Elem) * (size_t)g.ring[i].cap;
        for (i = 0; i < REPLAY_SLOTS; i++) held += g_dec[i] ? sizeof(DecCache) : 0;
        if (g.stream.mem) held += g.stream.cap;
        for (i = g.first; i < g.next; i++) {
            const Slice *sl = &g.ring[i % RING];
            for (s = 0; s < sl->n; s++) live += !sl->e[s].dead;
        }
        /* The memory the recorder holds (the ring's elements, the frames' index, the thinning's tables, the stream when in
           memory): the console's budget (spec_replay 7). */
        snprintf(out, cap, "replay: rec fid %d, %d slices, %d waiting, %d frames, %ld items, %lu bytes %s, pass %.0f us (max %.0f, %d), held %lu KiB",
                 g.fidelity, g.next - g.first, live, g.fx_n, g.items, (unsigned long)g.stream.len, g.stream.mem ? "in memory" : "on disk",
                 g.cost_n ? (double)g.cost / g.cost_n : 0.0, (double)g.cost_max, g.cost_n, (unsigned long)(held >> 10));
        g.cost = g.cost_max = 0;
        g.cost_n = 0;
        return 1;
    }
    if (g.last_save[0]) {
        str_copy(out, cap, g.last_save);
        g.last_save[0] = 0;
        return 1;
    }
    return 0;
}

/* Bytes the recorder holds: the thinning's tables (static), the ring's elements, the frames' index, the cars' entries,
   the decoded samples, the stream (its memory copy, or the 64 KiB of the file's buffer and the read cache). */
static size_t recorder_held(void) {
    size_t held = sizeof(g_refs);
    int i;
    if (!g.on) return held;
    held += sizeof(FrameIx) * (size_t)g.fx_cap + sizeof(EntryRec) * ENTRY_CAP;
    for (i = 0; i < RING; i++) held += sizeof(Elem) * (size_t)g.ring[i].cap;
    for (i = 0; i < REPLAY_SLOTS; i++) held += g_dec[i] ? sizeof(DecCache) : 0;
    held += g.stream.mem ? g.stream.cap : 65536u;
    if (g.stream.cache) held += CACHE_BYTES;
    return held;
}

/* ---------- reading (spec_replay 8, 9.4) ---------- */

typedef struct Reader {
    gzFile gz;      /* a file (plain or gzip) */
    Stream *s;      /* or a working stream */
    size_t off;
    int bad;
} Reader;

static void rd(Reader *r, void *out, size_t n) {
    if (r->bad) {
        memset(out, 0, n);
        return;
    }
    if (r->gz) {
        if (gzread(r->gz, out, (unsigned)n) != (int)n) r->bad = 1;
    } else if (stream_read(r->s, r->off, out, n) != n) {
        r->bad = 1;
    }
    if (r->bad) memset(out, 0, n);
    r->off += n;
}

static uint32_t rd32(Reader *r) {
    uint8_t b[4];
    rd(r, b, 4);
    return get32(b);
}

static float rdf(Reader *r) {
    uint8_t b[4];
    rd(r, b, 4);
    return getf(b);
}

static void rd_str(Reader *r, char *out, size_t cap) {
    uint32_t n = rd32(r), i;
    if (n > 4096) {
        r->bad = 1;
        return;
    }
    for (i = 0; i < n; i++) {
        char c;
        rd(r, &c, 1);
        if (i + 1 < cap) out[i] = c;
    }
    out[n < cap ? n : cap - 1] = 0;
}

static int rd_io(void *ctx, void *out, size_t n) {
    Reader *r = ctx;
    rd(r, out, n);
    return !r->bad;
}

/* The studio's block passed over without keeping it (a file's description). */
static void skip_clip(Reader *r, int depth) {
    char name[512];
    uint32_t n, i, k;
    rd32(r);
    rd_str(r, name, sizeof(name));
    rd32(r);
    rdf(r), rdf(r), rdf(r), rdf(r);
    n = rd32(r);
    for (i = 0; i < n && !r->bad && n < 100000; i++) {
        rdf(r);
        rd_str(r, name, sizeof(name));
    }
    n = rd32(r);
    for (i = 0; i < n && !r->bad && n < 10000; i++) {
        rd_str(r, name, sizeof(name));
        k = rd32(r);
        if (k > 65536) r->bad = 1;
        while (k-- > 0 && !r->bad) rd32(r);
    }
    n = rd32(r);
    if (n > 10000 || depth > 16) r->bad = 1;
    for (i = 0; i < n && !r->bad; i++) skip_clip(r, depth + 1);
    rd32(r);
    k = rd32(r);
    if (k > (1u << 24)) r->bad = 1;
    while (k > 0 && !r->bad) {
        uint8_t b[256];
        uint32_t m = k > sizeof(b) ? (uint32_t)sizeof(b) : k;
        rd(r, b, m);
        k -= m;
    }
}

static void skip_studio(Reader *r, ReplayFileInfo *o) {
    uint32_t nt, i, k;
    rdf(r);
    rdf(r);
    nt = rd32(r);
    if (nt > 1000) r->bad = 1;
    for (i = 0; i < nt && !r->bad; i++) {
        uint32_t n;
        rd32(r);
        rd32(r);
        n = rd32(r);
        if (n > 100000) r->bad = 1;
        for (k = 0; k < n && !r->bad; k++) {
            skip_clip(r, 0);
            o->clips++;
        }
    }
}

/* The engine's line before the data (spec_replay 8.1): when the data begin with it, it is passed over. */
static void skip_engine_line(Reader *r) {
    uint8_t b[6];
    if (r->gz) {
        z_off_t at = gztell(r->gz);
        if (gzread(r->gz, b, 6) == 6 && memcmp(b, "//[[gM", 6) == 0) {
            uint8_t rest[39];
            if (gzread(r->gz, rest, 39) != 39) r->bad = 1;
            r->off += 45;
        } else {
            gzseek(r->gz, at, SEEK_SET);
        }
        return;
    }
    if (stream_read(r->s, r->off, b, 6) == 6 && memcmp(b, "//[[gM", 6) == 0) r->off += 45;
}

static int read_header(Reader *r, ReplayFileInfo *o, VcrHead *keep, int studio_load) {
    char magic[4];
    float version;
    uint8_t h[4];
    uint32_t n, i;
    memset(o, 0, sizeof(*o));
    skip_engine_line(r);
    rd(r, magic, 4);
    version = rdf(r);
    /* A version other than exactly 1.05 is refused (sub_44A9A0): F1 Challenge's 1.01 files too. */
    if (r->bad || memcmp(magic, "IRSR", 4) != 0 || version != 1.05f) return 0;
    rd_str(r, o->rfm, sizeof(o->rfm));
    rd_str(r, o->season, sizeof(o->season));
    rd_str(r, o->scn, sizeof(o->scn));
    rd_str(r, o->aiw, sizeof(o->aiw));
    rd(r, h, 4);
    o->player_slot = h[0];
    o->session = h[1] & 0x7F;
    o->start_min = (int16_t)get16(h + 2);
    if (keep) {
        memset(keep, 0, sizeof(*keep));
        str_copy(keep->rfm, sizeof(keep->rfm), o->rfm);
        str_copy(keep->season, sizeof(keep->season), o->season);
        str_copy(keep->scn, sizeof(keep->scn), o->scn);
        str_copy(keep->aiw, sizeof(keep->aiw), o->aiw);
        keep->player_slot = h[0];
        keep->session = h[1] & 0x7F;
        keep->flag = h[1] >> 7;
        keep->start_min = o->start_min;
    }
    n = rd32(r);
    if (n > 4096) return 0;
    for (i = 0; i < n && !r->bad; i++) {
        uint8_t b[2], len2;
        char name[256], skip[256], fixed[32];
        ReplayEntry e;
        float t0, t1;
        rd(r, b, 2);
        rd(r, name, b[1]);
        name[b[1]] = 0;
        rd(r, &len2, 1);
        rd(r, skip, len2);
        memset(&e, 0, sizeof(e));
        str_copy(e.driver, sizeof(e.driver), name);
        /* The 32-byte names up to their first 0: the game leaves its memory after it (spec 8.3). */
        rd(r, fixed, 32);
        memcpy(e.veh, fixed, 31);
        e.veh[31] = 0;
        rd(r, fixed, 32);
        memcpy(e.skin, fixed, 31);
        e.skin[31] = 0;
        rd(r, e.upgrade, 8);
        t0 = rdf(r);
        t1 = rdf(r);
        if (keep) {
            keep->ent = xrealloc(keep->ent, sizeof(EntryRec) * (size_t)(keep->ent_n + 1));
            keep->ent[keep->ent_n].slot = b[0];
            keep->ent[keep->ent_n].e = e;
            keep->ent[keep->ent_n].start = t0;
            keep->ent[keep->ent_n].end = t1;
            keep->ent_n++;
        }
        if (b[0] < REPLAY_SLOTS && o->entries < REPLAY_SLOTS) {
            /* One entry per slot is kept (the last: a changed driver is the latest one). */
            int k, at = o->entries;
            for (k = 0; k < o->entries; k++) {
                if (o->slot[k] == b[0]) at = k;
            }
            o->slot[at] = b[0];
            o->entry[at] = e;
            if (at == o->entries) o->entries++;
        }
    }
    if (r->bad) return 0;
    if (studio_load) {
        StudioIO io = {r, rd_io, 0};
        if (!studio_read(&io)) return 0;
        o->clips = studio_clip_count();
    } else {
        skip_studio(r, o);
    }
    if (r->bad) return 0;
    o->frames = (int)rd32(r);
    o->items = (int)rd32(r);
    {
        float mark = rdf(r);
        if (mark >= -5.0f) {
            /* An older layout: the length in its place; the start is the first frame's time (sub_4501D0). */
            o->start = -1.0e30f;
            o->end = mark;
        } else {
            o->start = rdf(r);
            o->end = rdf(r);
            rdf(r);
        }
    }
    return !r->bad;
}

int replay_file_info(const char *path, ReplayFileInfo *out) {
    Reader r;
    int ok;
    PlatStat st;
    char sys_path[PATH_CAP];
    memset(&r, 0, sizeof(r));
    r.gz = gzopen(path_to_system(path, sys_path, sizeof(sys_path)), "rb");
    if (!r.gz) return 0;
    ok = read_header(&r, out, 0, 0);
    gzclose(r.gz);
    if (ok && out->start < -1.0e29f) {
        out->start = 0;
    }
    out->bytes = plat_stat(path, &st) == 0 ? (long)st.size : 0;
    return ok;
}

/* ---------- playback ---------- */

typedef struct TapeSample {
    float t;
    uint32_t off; /* payload in the stream, or in the overlay with OVERLAY_BIT */
    uint32_t hdr;
} TapeSample;

typedef struct SlotTape {
    TapeSample *s;
    int n, cap;
    int ia, ib;          /* decoded pair */
    Sample a, b;
    int hint;
} SlotTape;

/* A timing line crossed, as the replay keeps it (sub_44A520): the lap and the line, the time into the lap, the time. */
typedef struct LapRec {
    uint16_t code;
    float into, at;
} LapRec;

static struct {
    int kind;            /* 0 none, 1 instant, 2 file */
    int state;           /* instant: 1 playing, 2 ending, 3 over */
    Stream file_stream;  /* file playback's working copy */
    Stream *src;
    uint8_t *overlay;
    size_t ov_len, ov_cap;
    SlotTape slot[REPLAY_SLOTS];
    TapeSample *ev;
    int ev_n, ev_cap;
    double t, t0, t1, view_t;
    int cmd;
    long step40;
    float lb, lb_target, lb_rate;
    int letterbox;
    float length;
    ReplayView view[REPLAY_SLOTS];
    float roll[REPLAY_SLOTS][4];
    /* a file */
    VcrHead h;
    char path[PATH_CAP];
    FrameIx *fx;
    int fx_n, fx_cap;
    LapRec *lap[REPLAY_SLOTS];
    int lap_n[REPLAY_SLOTS], lap_cap[REPLAY_SLOTS];
    uint8_t order[REPLAY_SLOTS];
    int order_n;
    double ev_t;         /* time of the element being given to the event function */
    StudioCamera cam;    /* the active camera, for a new timeline */
    int vsounds;         /* the vehicles' sounds (class 2, sub-type 0) of the tape */
} pb;

double replay_event_time(void) {
    return pb.ev_t;
}

static void tape_add(TapeSample **arr, int *n, int *cap, float t, uint32_t off, uint32_t hdr) {
    if (*n == *cap) {
        *cap = *cap ? *cap * 2 : 256;
        *arr = xrealloc(*arr, sizeof(TapeSample) * (size_t)*cap);
    }
    (*arr)[*n].t = t;
    (*arr)[*n].off = off;
    (*arr)[*n].hdr = hdr;
    (*n)++;
}

static void lap_add(int slot, float into, float at, uint16_t code) {
    LapRec *l;
    if (slot < 0 || slot >= REPLAY_SLOTS) return;
    /* sub_44A520: what was kept at this time or later goes first. */
    while (pb.lap_n[slot] > 0 && at <= pb.lap[slot][pb.lap_n[slot] - 1].at) pb.lap_n[slot]--;
    if (pb.lap_n[slot] == pb.lap_cap[slot]) {
        pb.lap_cap[slot] = pb.lap_cap[slot] < 16 ? 16 : pb.lap_cap[slot] * 2;
        pb.lap[slot] = xrealloc(pb.lap[slot], sizeof(LapRec) * (size_t)pb.lap_cap[slot]);
    }
    l = &pb.lap[slot][pb.lap_n[slot]++];
    l->code = code;
    l->into = into;
    l->at = at;
}

static void tape_element(float t, uint32_t hdr, uint32_t off) {
    int cls = (int)(hdr >> 29), sub = (int)((hdr >> 18) & 63), size = (int)((hdr >> 8) & 0x3FF), slot = (int)(hdr & 0xFF);
    if (cls == CLASS_STATE && sub >= 7 && sub <= 8 + PHYS_GEARS_MAX && size == SAMPLE_BYTES && slot < REPLAY_SLOTS) {
        SlotTape *st = &pb.slot[slot];
        if (st->n && t < st->s[st->n - 1].t) return; /* out of order: dropped */
        tape_add(&st->s, &st->n, &st->cap, t, off, hdr);
    } else if (cls == 3 && sub == 6 && size >= 10) {
        /* The timing lines are read with the frames' index (sub_44BA90 -> sub_44A6F0), cars 0..103. */
        uint8_t p[10];
        if (slot <= 103) {
            if (off & OVERLAY_BIT) memcpy(p, pb.overlay + (off & ~OVERLAY_BIT), 10);
            else if (stream_read(pb.src, off, p, 10) != 10) return;
            lap_add(slot, getf(p), getf(p + 4), (uint16_t)get16(p + 8));
        }
    } else if (cls == CLASS_PORT || (cls == CLASS_STATE && sub <= 5) ||
               (cls == CLASS_VEHICLE && (sub == 0 || sub == 2 || (sub >= 4 && sub <= 7) || sub == 9)) || (cls == 2 && sub <= 1) ||
               (cls == 3 && sub == 5) || (cls == 5 && sub <= 1)) {
        /* The port's events; the game's: the free objects (class 0, 0..5), backfires, effects states, the weather's state
           and the clouds' maps, lightnings, body deformations and wall skids (class 1, 0, 2, 4 to 7, 9; spec_effets 7.1,
           spec_effets_restants 2.3), the vehicles' sounds and the thunders (class 2, 0 and 1), the standings (class 3, 5),
           the repairs (class 5, 0 and 1). */
        tape_add(&pb.ev, &pb.ev_n, &pb.ev_cap, t, off, hdr);
        if (cls == 2 && sub == 0) pb.vsounds++;
    }
    /* Not replayed: those acting on a live session or a network only (sub_491C60), and the values not identified (1, 8;
       1, 10; 2, 2; 3, 7 to 3, 9; 3, 20 and 3, 21; spec_replay 10.1). */
}

int replay_vehicle_sounds(void) {
    return pb.kind != 0 && pb.vsounds > 0;
}

/* Frames of a stream from byte off, those of time >= from only; with index, the frames' index of a file. */
static void tape_scan(Stream *s, size_t off, size_t end, double from, int index) {
    while (off + 6 <= end) {
        uint8_t h[6], eh[5];
        float ft;
        unsigned n, i;
        if (stream_read(s, off, h, 6) != 6) break;
        ft = getf(h);
        n = get16(h + 4);
        if (index) {
            if (pb.fx_n == pb.fx_cap) {
                pb.fx_cap = pb.fx_cap ? pb.fx_cap * 2 : 4096;
                pb.fx = xrealloc(pb.fx, sizeof(FrameIx) * (size_t)pb.fx_cap);
            }
            pb.fx[pb.fx_n].t = ft;
            pb.fx[pb.fx_n].off = (uint32_t)off;
            pb.fx[pb.fx_n].n = n;
            pb.fx_n++;
        }
        off += 6;
        for (i = 0; i < n; i++) {
            uint32_t hdr;
            if (stream_read(s, off, eh, 5) != 5) return;
            hdr = get32(eh);
            if (ft >= from) tape_element(ft + (float)eh[4] / 4000.0f, hdr, (uint32_t)(off + 5));
            off += 5 + ((hdr >> 8) & 0x3FF);
        }
    }
}

static void tape_clear(void) {
    int s;
    for (s = 0; s < REPLAY_SLOTS; s++) {
        free(pb.slot[s].s);
        memset(&pb.slot[s], 0, sizeof(pb.slot[s]));
        pb.slot[s].ia = pb.slot[s].ib = -1;
        free(pb.lap[s]);
        pb.lap[s] = 0;
        pb.lap_n[s] = pb.lap_cap[s] = 0;
    }
    free(pb.ev);
    pb.ev = 0;
    pb.ev_n = pb.ev_cap = 0;
    pb.vsounds = 0;
    free(pb.overlay);
    pb.overlay = 0;
    pb.ov_len = pb.ov_cap = 0;
    free(pb.fx);
    pb.fx = 0;
    pb.fx_n = pb.fx_cap = 0;
    pb.order_n = 0;
    memset(pb.view, 0, sizeof(pb.view));
    memset(pb.roll, 0, sizeof(pb.roll));
}

static void payload(const TapeSample *ts, uint8_t *out, size_t n) {
    if (ts->off & OVERLAY_BIT) {
        size_t o = ts->off & ~OVERLAY_BIT;
        if (o + n <= pb.ov_len) memcpy(out, pb.overlay + o, n);
        else memset(out, 0, n);
    } else if (stream_read(pb.src, ts->off, out, n) != n) {
        memset(out, 0, n);
    }
}

static void decode_at(SlotTape *st, int i, Sample *out) {
    uint8_t b[SAMPLE_BYTES];
    payload(&st->s[i], b, SAMPLE_BYTES);
    unpack_sample(b, st->s[i].hdr, st->s[i].t, out);
}

/* The pair of samples around t (6.4): from the last pair, back then forward at most 64 steps, else a search. */
static int bracket(SlotTape *st, double t) {
    int i = st->hint, k;
    if (st->n == 0) return -1;
    if (i < 0 || i >= st->n) i = 0;
    for (k = 0; k < 64 && i > 0 && st->s[i].t > t; k++) i--;
    for (k = 0; k < 64 && i + 1 < st->n && st->s[i + 1].t <= t; k++) i++;
    if ((st->s[i].t > t && i > 0) || (i + 1 < st->n && st->s[i + 1].t <= t)) {
        int lo = 0, hi = st->n - 1;
        while (lo < hi) {
            int mid = (lo + hi + 1) / 2;
            if (st->s[mid].t <= t) lo = mid;
            else hi = mid - 1;
        }
        i = lo;
    }
    st->hint = i;
    return i;
}

static void update_views(void) {
    int s, k;
    float dt = (float)(pb.t - pb.view_t);
    for (s = 0; s < REPLAY_SLOTS; s++) {
        SlotTape *st = &pb.slot[s];
        ReplayView *v = &pb.view[s];
        Sample m;
        int i, j;
        if (st->n == 0) {
            v->ok = 0;
            continue;
        }
        i = bracket(st, pb.t);
        j = i + 1 < st->n ? i + 1 : i;
        if (st->ia != i) {
            if (st->ib == i) st->a = st->b;
            else decode_at(st, i, &st->a);
            st->ia = i;
        }
        if (st->ib != j) {
            if (j == i) st->b = st->a;
            else decode_at(st, j, &st->b);
            st->ib = j;
        }
        if (j == i || pb.t <= st->a.t) m = st->a;
        else interp_sample(&st->a, &st->b, (float)pb.t, &m);
        v->ok = 1;
        memcpy(v->pos, m.pos, sizeof(v->pos));
        memcpy(v->rot, m.rot, sizeof(v->rot));
        memcpy(v->vel, m.vel, sizeof(v->vel));
        memcpy(v->susp, m.susp, sizeof(v->susp));
        memcpy(v->wheel, m.wheel, sizeof(v->wheel));
        for (k = 0; k < 4; k++) {
            pb.roll[s][k] = fmodf(pb.roll[s][k] + m.wheel[k] * dt, 6.2831853f);
            v->roll[k] = pb.roll[s][k];
        }
        v->engine = m.engine;
        v->gear = m.gear;
        v->throttle = m.throttle;
        v->brake = m.brake ? 1.0f : 0.0f;
        v->steer = m.steer;
        v->lock = g.lock[s];
        v->headlights = m.headlights;
        v->in_pits = m.in_pits;
        v->parts = m.parts;
        v->driver = m.driver;
    }
    pb.view_t = pb.t;
}

static void refresh(int force) {
    long k = (long)floor(pb.t * 40.0);
    /* The game poses the cars' state again only when the 40 Hz step index changes (6.4, sub_44D1D0), but what it draws
       of a replayed car is interpolated at the replay's time at every frame (sub_4420A0 -> sub_5A6500, control type 3 ->
       sub_44CFF0 -> sub_5C0520): the views follow every change of the time. Until 18 November 2026 they waited for the
       40 Hz index too, and a camera moved at each frame saw the car stop and jump (spec_cameras 8). */
    if (force || k != pb.step40 || pb.t != pb.view_t) {
        pb.step40 = k;
        update_views();
    }
}

int replay_playing(void) {
    return pb.kind != 0;
}

int replay_file_active(void) {
    return pb.kind == 2;
}

/* The manager's speeds (sub_44B060); a file's are the studio's (sub_546330: the same keys give the same speeds). */
void replay_command(int cmd) {
    static const int k_studio[7] = {STUDIO_RR4, STUDIO_BACK, STUDIO_SLOW_BACK, STUDIO_PAUSE, STUDIO_SLOW_FWD, STUDIO_PLAY, STUDIO_FF4};
    if (cmd < REPLAY_FAST_REWIND || cmd > REPLAY_FAST_FORWARD) return;
    if (pb.kind == 2) studio_set_speed(k_studio[cmd]);
    else pb.cmd = cmd;
}

int replay_current_command(void) {
    if (pb.kind == 2) {
        switch (studio_speed()) {
        case STUDIO_RR8:
        case STUDIO_RR4: return REPLAY_FAST_REWIND;
        case STUDIO_BACK: return REPLAY_REWIND;
        case STUDIO_SLOW_BACK: return REPLAY_SLOW_REWIND;
        case STUDIO_SLOW_FWD: return REPLAY_SLOW;
        case STUDIO_PLAY:
        case STUDIO_FRAME: return REPLAY_PLAY;
        case STUDIO_FF4:
        case STUDIO_FF8: return REPLAY_FAST_FORWARD;
        default: return REPLAY_PAUSE;
        }
    }
    return pb.cmd;
}

double replay_time(void) {
    return pb.t;
}

void replay_range(double *start, double *end) {
    if (start) *start = pb.t0;
    if (end) *end = pb.t1;
}

void replay_seek(double t) {
    if (!pb.kind) return;
    if (t < pb.t0) t = pb.t0;
    if (t > pb.t1) t = pb.t1;
    pb.t = t;
    pb.view_t = t;
    pb.cmd = REPLAY_PAUSE;
    refresh(1);
}

/* The studio placed its time (sub_541FE0): the replay jumps to that time as it is until the next frame maps it. */
int replay_studio_seek(double t) {
    if (pb.kind != 2 || !studio_seek(t)) return 0;
    pb.t = t;
    pb.view_t = t;
    refresh(1);
    return 1;
}

void replay_studio_camera(const StudioCamera *cam) {
    if (cam) pb.cam = *cam;
}

int replay_view(int slot, ReplayView *out) {
    if (!pb.kind || slot < 0 || slot >= REPLAY_SLOTS || !pb.view[slot].ok) return 0;
    *out = pb.view[slot];
    return 1;
}

float replay_letterbox(void) {
    return pb.kind == 1 ? pb.lb : 0;
}

float replay_progress(void) {
    if (pb.kind != 1 || pb.length <= 0) return 0;
    return 1.0f - (float)((pb.t1 - pb.t) / pb.length);
}

/* The replay's place of a car (the standings of class 3, sub-type 5, sub_491C60): 1.. , 0 none. */
int replay_place(int slot) {
    int i;
    for (i = 0; i < pb.order_n; i++) {
        if (pb.order[i] == slot) return i + 1;
    }
    return 0;
}

/* The timing texts of a car at the replay time (sub_44A730): the line being driven to (1, 2, 0; -1 none), the lap
   (1..; -1 none), the time into the sector and the sector's time, the time into the lap and the lap's time (-1 none). */
void replay_lap_info(int slot, int *sector, int *lap, float *sec_t, float *sec_ref, float *lap_t, float *lap_ref) {
    double now = pb.t;
    const LapRec *r;
    int n, lo = 0, hi, i, last, k;
    float d = -1.0f;
    *sector = *lap = -1;
    *sec_t = *sec_ref = *lap_t = *lap_ref = -1.0f;
    if (slot < 0 || slot >= REPLAY_SLOTS) return;
    n = pb.lap_n[slot];
    r = pb.lap[slot];
    hi = n;
    while (lo < hi) {
        int mid = (lo + hi) >> 1;
        if (now >= r[mid].at) lo = mid + 1;
        else hi = mid;
    }
    if (lo >= n) return;
    i = lo;
    {
        int code = r[i].code, line = code >> 14, lp = code & 0x3FFF;
        if (line == 1) {
            if (r[i].into > 0) d = r[i].into;
        } else if (r[i].into > 0 && i - 1 >= 0 && (r[i - 1].code & 0x3FFF) == lp && line == ((r[i - 1].code >> 14) + 1) % 3) {
            d = r[i].into - r[i - 1].into;
        }
        if (d > 0 && r[i].at - d - 1.0f < now) {
            *sector = line;
            *sec_ref = d;
            *sec_t = (float)(now - (r[i].at - d));
            if (*sec_t < 0) *sec_t = 0;
        }
        if (r[i].at - r[i].into - 1.0f < now) *lap = lp + 1;
    }
    last = i + 3 < n - 1 ? i + 3 : n - 1;
    for (k = i; k <= last; k++) {
        if (!(r[k].code & 0xC000)) break;
    }
    if (k < n && !(r[k].code & 0xC000) && r[k].into > 0) {
        float start = r[k].at - r[k].into;
        if (start - 1.0f < now) {
            *lap_ref = r[k].into;
            *lap_t = now - start >= 0 ? (float)(now - start) : 0.0f;
        }
    }
}

/* The kind given to the event function, and the payload in the port's form. */
static int event_kind(uint32_t hdr) {
    int sub = (int)((hdr >> 18) & 63), cls = (int)(hdr >> 29);
    if (cls == CLASS_VEHICLE) return REPLAY_EV_VEHICLE + sub;
    if (cls == 2) return REPLAY_EV_CONTACT;
    return cls == CLASS_PORT ? sub : REPLAY_EV_OBJECT + sub;
}

static void give(const TapeSample *e, ReplayEventFn fn) {
    uint8_t b[ELEM_DATA + 32];
    int size = (int)((e->hdr >> 8) & 0x3FF), cls = (int)(e->hdr >> 29), sub = (int)((e->hdr >> 18) & 63), k;
    int slot = (int)(e->hdr & 0xFF);
    if (size > ELEM_DATA) size = ELEM_DATA;
    payload(e, b, (size_t)size);
    pb.ev_t = e->t;
    if (cls == 3 && sub == 5) {
        /* The standings: three values, then the cars' slots in order (sub_491C60). */
        pb.order_n = size > 12 ? size - 12 : 0;
        if (pb.order_n > REPLAY_SLOTS) pb.order_n = REPLAY_SLOTS;
        memcpy(pb.order, b + 12, (size_t)pb.order_n);
        return;
    }
    if (cls == CLASS_VEHICLE && sub == 9 && size >= 12) {
        /* A wall skid: position, normal, amount (sub_499A90's inputs). */
        float w[7];
        unpack_pos(b, w);
        for (k = 0; k < 3; k++) w[3 + k] = (float)(int8_t)b[8 + k] * 0.0078740157f;
        w[6] = (float)b[11] * 0.0039215689f;
        fn(slot, REPLAY_EV_WALLSKID, w, (int)sizeof(w));
        return;
    }
    if (cls == CLASS_VEHICLE && sub == 7 && size >= 10) {
        /* Sparks (sub_58FB40): a point of the car (x 2, 1.5, 3.5 at 1/127), a direction (1/127), an intensity. */
        float s[7];
        s[0] = (float)(int8_t)b[0] * 0.0078740157f * 2.0f;
        s[1] = (float)(int8_t)b[1] * 0.0078740157f * 1.5f;
        s[2] = (float)(int8_t)b[2] * 0.0078740157f * 3.5f;
        for (k = 0; k < 3; k++) s[3 + k] = (float)(int8_t)b[3 + k] * 0.0078740157f;
        s[6] = getf(b + 6);
        fn(slot, REPLAY_EV_SPARKS, s, (int)sizeof(s));
        return;
    }
    if (cls == CLASS_VEHICLE && (sub == 4 || sub == 5)) {
        /* The weather's state (14 bytes, sub_5C2470) and the clouds' maps (two names, sub_5C1BB0), as written. */
        fn(slot, sub == 4 ? REPLAY_EV_WEATHER : REPLAY_EV_SKY, b, size);
        return;
    }
    if ((cls == CLASS_VEHICLE && sub == 6) || (cls == 2 && sub == 1)) {
        /* A lightning's value or a thunder's volume: one byte / 255 (sub_491C60). */
        float v = size >= 1 ? (float)b[0] * 0.0039215689f : 0.0f;
        fn(slot, cls == 2 ? REPLAY_EV_THUNDER : REPLAY_EV_LIGHTNING, &v, (int)sizeof(v));
        return;
    }
    if (cls == 5 && sub <= 1) {
        /* A repair (sub_59B3C0 with the full flag, then sub_58FDC0): no amount in the message (0 here), the flag. */
        uint8_t r[sizeof(float) + sizeof(int)];
        float amount = 0;
        int full = sub == 1;
        memcpy(r, &amount, sizeof(amount));
        memcpy(r + sizeof(float), &full, sizeof(full));
        fn(slot, REPLAY_EV_REPAIR, r, (int)sizeof(r));
        return;
    }
    if (cls == 2 && sub == 0 && size >= 3) {
        /* A vehicle's sound (sub_491320): the sound, its kind, its volume (1/31), its pitch, the other party (a car's slot,
           or 105..115 an object, the track...). */
        float c[5];
        unsigned w = get16(b);
        c[0] = (float)b[2];
        c[1] = (float)(w >> 14);
        c[2] = (float)((w >> 9) & 31) * 0.032258064f;
        c[3] = (float)(w & 511) * 0.0073385518f + 0.25f;
        c[4] = size >= 4 ? (float)b[3] : -1.0f;
        fn(slot, REPLAY_EV_CONTACT, c, (int)sizeof(c));
        return;
    }
    fn(slot, event_kind(e->hdr), b, size);
}

int replay_port_event(int kind, void *out, int cap) {
    uint8_t b[ELEM_DATA + 32];
    int i;
    for (i = 0; i < pb.ev_n; i++) {
        const TapeSample *e = &pb.ev[i];
        int size = (int)((e->hdr >> 8) & 0x3FF);
        if ((int)(e->hdr >> 29) != CLASS_PORT || (int)((e->hdr >> 18) & 63) != kind) continue;
        if (size > ELEM_DATA) size = ELEM_DATA;
        payload(e, b, (size_t)size);
        if (out && cap > 0) memcpy(out, b, (size_t)(size < cap ? size : cap));
        return size;
    }
    return -1;
}

static void dispatch(double from, double to, ReplayEventFn fn) {
    double lo = from < to ? from : to, hi = from < to ? to : from;
    int i, sent = 0;
    /* The last 1.667 s of the move only, 1023 events at most (6.4). */
    if (hi - lo > 1.667) {
        if (to > from) lo = hi - 1.667;
        else hi = lo + 1.667;
    }
    for (i = 0; i < pb.ev_n && sent < 1023; i++) {
        const TapeSample *e = &pb.ev[i];
        if (!(e->t > lo && e->t <= hi)) continue;
        give(e, fn);
        sent++;
    }
}

void replay_events(double from, double to, ReplayEventFn fn) {
    int i;
    if (!pb.kind || !fn) return;
    for (i = 0; i < pb.ev_n; i++) {
        const TapeSample *e = &pb.ev[i];
        if (!(e->t > from && e->t <= to)) continue;
        give(e, fn);
    }
}

/* Test word "softrate=X" (replay_test_rate): the instant replay's play at X times the real time (0 the game's x1). */
static float g_test_rate;

void replay_test_rate(float rate) {
    g_test_rate = rate > 0.0f ? rate : 0.0f;
}

void replay_step(float dt, ReplayEventFn fn) {
    static const float k_speed[7] = {-4.0f, -1.0f, -0.125f, 0.0f, 0.125f, 1.0f, 4.0f};
    double old = pb.t, t;
    if (!pb.kind) return;
    if (pb.kind == 1) {
        /* The bars: toward the target at 1/duration per second. */
        if (pb.lb < pb.lb_target) pb.lb = fminf(pb.lb_target, pb.lb + pb.lb_rate * dt);
        else if (pb.lb > pb.lb_target) pb.lb = fmaxf(pb.lb_target, pb.lb - pb.lb_rate * dt);
        if (pb.state == 2) {
            if (pb.lb <= 0.0f) pb.state = 3;
            return;
        }
        if (pb.state != 1) return;
        t = pb.t + (g_test_rate > 0.0f && pb.cmd == REPLAY_PLAY ? g_test_rate : k_speed[pb.cmd]) * dt;
        /* Instant replay: bounded, no wrap; reaching now ends it. */
        if (t < pb.t0) t = pb.t0;
        if (t >= pb.t1) {
            t = pb.t1;
            replay_instant_finish();
        }
    } else {
        /* A file: the studio's timeline (sub_543810), its time mapped through the clips; a jump back with Replay
           Wraparound gives no events of the frames passed over. */
        int wrap = settings_value("Replay Wraparound", 0) > 0.5f;
        double before = studio_time();
        t = studio_frame(dt, pb.t0, pb.t1, &pb.cam, wrap, 0);
        if (wrap && fabs(studio_time() - before) > 0.5 * fabs(pb.t1 - pb.t0) && pb.t1 > pb.t0) old = t;
    }
    pb.t = t;
    if (fn && t != old) dispatch(old, t, fn);
    refresh(0);
}

static void playback_reset(int kind) {
    tape_clear();
    pb.kind = kind;
    pb.state = kind == 1 ? 1 : 0;
    pb.cmd = kind == 1 ? REPLAY_PLAY : REPLAY_PAUSE;
    pb.step40 = -0x7FFFFFFF;
}

int replay_instant_start(double now, int letterbox) {
    double t0;
    int i, s;
    if (!g.on || pb.kind) return 0;
    pb.length = settings_value("Instant Replay Length", 20.0f);
    if (pb.length < 10.0f) pb.length = 10.0f;
    if (pb.length > 180.0f) pb.length = 180.0f;
    t0 = now - pb.length;
    {
        /* Not before the first sample of the recording. */
        double first = g.rec_start;
        if (first < 0) {
            for (i = g.first; i < g.next && first < 0; i++) {
                const Slice *sl = &g.ring[i % RING];
                if (sl->n) first = sl->e[0].t;
            }
        }
        if (first < 0) return 0;
        if (t0 < first) t0 = first;
    }
    if (now - t0 < 0.1) return 0;
    playback_reset(1);
    pb.src = &g.stream;
    {
        /* Written frames from a little before the start (a sample before it for each car), then the buffer. */
        int lo = 0, hi = g.fx_n;
        while (lo < hi) {
            int mid = (lo + hi) / 2;
            if (g.fx[mid].t < t0 - 2.0) lo = mid + 1;
            else hi = mid;
        }
        if (lo < g.fx_n) tape_scan(&g.stream, g.fx[lo].off, g.stream.len, t0 - 2.0, 0);
    }
    for (i = g.first; i < g.next; i++) {
        const Slice *sl = &g.ring[i % RING];
        int *order = xmalloc(sizeof(int) * (size_t)(sl->n + 1)), n = 0, j, k;
        for (j = 0; j < sl->n; j++) {
            if (!sl->e[j].dead) order[n++] = j;
        }
        for (j = 1; j < n; j++) {
            int v = order[j];
            for (k = j; k > 0 && sl->e[order[k - 1]].t > sl->e[v].t; k--) order[k] = order[k - 1];
            order[k] = v;
        }
        for (j = 0; j < n; j++) {
            const Elem *e = &sl->e[order[j]];
            if (pb.ov_len + e->size > pb.ov_cap) {
                pb.ov_cap = pb.ov_cap ? pb.ov_cap * 2 : 65536;
                while (pb.ov_cap < pb.ov_len + e->size) pb.ov_cap *= 2;
                pb.overlay = xrealloc(pb.overlay, pb.ov_cap);
            }
            memcpy(pb.overlay + pb.ov_len, e->data, e->size);
            tape_element(e->t, e->hdr, (uint32_t)pb.ov_len | OVERLAY_BIT);
            pb.ov_len += e->size;
        }
        free(order);
    }
    for (s = 0; s < REPLAY_SLOTS; s++) pb.slot[s].hint = 0;
    pb.t0 = t0;
    pb.t1 = now;
    pb.t = t0;
    pb.view_t = t0;
    pb.letterbox = letterbox;
    /* The bars close in 0.75 s (letterbox allowed). */
    pb.lb = 0;
    pb.lb_target = letterbox ? 1.0f : 0.0f;
    pb.lb_rate = 1.0f / 0.75f;
    refresh(1);
    return 1;
}

void replay_instant_finish(void) {
    if (pb.kind != 1 || pb.state != 1) return;
    pb.state = 2;
    pb.lb_target = 0;
    pb.lb_rate = 1.0f / 1.125f;
    if (!pb.letterbox) pb.lb = 0;
}

int replay_instant_state(void) {
    return pb.kind == 1 ? pb.state : 0;
}

void replay_instant_close(void) {
    if (pb.kind != 1) return;
    tape_clear();
    pb.kind = 0;
    pb.state = 0;
    pb.src = 0;
}

int replay_file_open(const char *root, const char *path) {
    gzFile gz;
    Reader r;
    ReplayFileInfo info;
    char dir[PATH_CAP];
    uint8_t buf[16384];
    char sys_path[PATH_CAP];
    int n, s;
    if (pb.kind) return 0;
    job_finish();
    gz = gzopen(path_to_system(path, sys_path, sizeof(sys_path)), "rb");
    if (!gz) return 0;
    replay_dir(root, dir, sizeof(dir));
    playback_reset(2);
    if (!stream_create(&pb.file_stream, settings_value("Record To Memory", 0) > 0.5f, dir)) {
        gzclose(gz);
        pb.kind = 0;
        return 0;
    }
    /* "Prepping Replay": the whole file, decompressed, into the working stream. */
    while ((n = gzread(gz, buf, sizeof(buf))) > 0) stream_write(&pb.file_stream, buf, (size_t)n);
    gzclose(gz);
    pb.src = &pb.file_stream;
    memset(&r, 0, sizeof(r));
    r.s = &pb.file_stream;
    head_free(&pb.h);
    if (!read_header(&r, &info, &pb.h, 1)) {
        replay_file_close();
        return 0;
    }
    str_copy(pb.path, sizeof(pb.path), path);
    tape_scan(&pb.file_stream, r.off, pb.file_stream.len, -1.0e30, 1);
    for (s = 0; s < REPLAY_SLOTS; s++) pb.slot[s].hint = 0;
    if (info.start < -1.0e29f) {
        /* An older file: the range from the first frame (sub_4501D0). */
        info.start = pb.fx_n ? pb.fx[0].t : 0;
        info.end += info.start;
    }
    pb.t0 = info.start;
    pb.t1 = info.end;
    if (!(pb.t1 > pb.t0)) {
        /* No usable range in the header: the samples' own. */
        double lo = 1e30, hi = -1e30;
        for (s = 0; s < REPLAY_SLOTS; s++) {
            if (!pb.slot[s].n) continue;
            if (pb.slot[s].s[0].t < lo) lo = pb.slot[s].s[0].t;
            if (pb.slot[s].s[pb.slot[s].n - 1].t > hi) hi = pb.slot[s].s[pb.slot[s].n - 1].t;
        }
        pb.t0 = lo < hi ? lo : 0;
        pb.t1 = lo < hi ? hi : 0;
    }
    /* The studio plays the file (sub_53FE80, state 1), paused at its start. */
    studio_set_active(1);
    studio_set_edited(0);
    pb.t = pb.t0;
    pb.view_t = pb.t0;
    refresh(1);
    return 1;
}

/* Save and Save As (sub_44C470): the file rewritten from the working stream with the studio's block, only the frames of
   the clips' windows and the timing lines of the others; gzip level 9 whatever Compress Replay. */
static VcrJob *studio_job(const char *path) {
    VcrJob *j = xmalloc(sizeof(VcrJob));
    VcrWrite *w;
    float lo = 0, hi = 0;
    memset(j, 0, sizeof(*j));
    j->h = pb.h;
    j->h.ent = 0;
    j->h.studio = 0;
    if (pb.h.ent_n) {
        j->h.ent = xmalloc(sizeof(EntryRec) * (size_t)pb.h.ent_n);
        memcpy(j->h.ent, pb.h.ent, sizeof(EntryRec) * (size_t)pb.h.ent_n);
    }
    head_studio(&j->h);
    j->src = &pb.file_stream;
    j->fx = pb.fx;
    j->fx_n = pb.fx_n;
    w = &j->w[j->nw++];
    str_copy(w->path, sizeof(w->path), path);
    w->mode = 4;
    w->win = xmalloc(sizeof(float) * 2 * 1024);
    w->nwin = studio_windows(w->win, 1024, &lo, &hi);
    if (w->nwin) {
        w->a = lo;
        w->b = hi;
    } else {
        w->a = (float)pb.t0;
        w->b = (float)pb.t1;
    }
    str_copy(w->notice, sizeof(w->notice), "Saving Replay");
    return j;
}

int replay_studio_save(const char *root, const char *name, int overwrite) {
    char path[PATH_CAP];
    VcrJob *j;
    int ok;
    if (pb.kind != 2) return 0;
    if (name) {
        char dir[PATH_CAP];
        PlatStat st;
        replay_dir(root, dir, sizeof(dir));
        snprintf(path, sizeof(path), "%s%s.Vcr", dir, name);
        if (plat_stat(path, &st) == 0) {
            if (!overwrite) return -1;
            plat_remove(path);
        }
    } else {
        str_copy(path, sizeof(path), pb.path);
        plat_remove(path);
    }
    j = studio_job(path);
    job_run(j);
    ok = j->note[0] != 0;
    str_copy(g.last_save, sizeof(g.last_save), j->note);
    job_free(j);
    if (ok) {
        str_copy(pb.path, sizeof(pb.path), path);
        studio_set_edited(0);
    }
    return ok;
}

const char *replay_loaded_path(void) {
    return pb.kind == 2 ? pb.path : "";
}

/* The upgrade code of the file's last entry of a slot (sub_47FB50 as the texts read it). */
int replay_upgrade_code(int slot, unsigned char code[8]) {
    int i;
    for (i = pb.h.ent_n - 1; pb.kind == 2 && i >= 0; i--) {
        if (pb.h.ent[i].slot == slot) {
            memcpy(code, pb.h.ent[i].e.upgrade, 8);
            return 1;
        }
    }
    return 0;
}

void replay_file_close(void) {
    if (pb.kind != 2) return;
    if (studio_active() && studio_clip_count() > 0 && pb.path[0]) {
        /* The replay left (sub_4513A0): its file is written again with its timeline ("Saving Replay"). */
        VcrJob *j;
        plat_remove(pb.path);
        if (g_notice) g_notice(lang_tr("Saving Replay"));
        j = studio_job(pb.path);
        j->own = pb.file_stream;
        memset(&pb.file_stream, 0, sizeof(pb.file_stream));
        j->src = &j->own;
        j->fx = pb.fx;
        j->own_fx = 1;
        pb.fx = 0;
        pb.fx_n = pb.fx_cap = 0;
        job_start(j);
    }
    tape_clear();
    stream_free(&pb.file_stream);
    head_free(&pb.h);
    studio_set_active(0);
    studio_clear();
    pb.kind = 0;
    pb.src = 0;
}

/* Bytes the playback holds (instant replay or a file): the cars' samples, the events, the laps, the frames' index, the
   studio's overlay, the stream (its memory copy, or the file's buffer and the read cache). */
static size_t playback_held(void) {
    size_t held = 0;
    int s;
    if (!pb.kind) return 0;
    for (s = 0; s < REPLAY_SLOTS; s++) held += sizeof(TapeSample) * (size_t)pb.slot[s].cap + sizeof(LapRec) * (size_t)pb.lap_cap[s];
    held += sizeof(TapeSample) * (size_t)pb.ev_cap + sizeof(FrameIx) * (size_t)pb.fx_cap + pb.ov_cap;
    if (pb.file_stream.open) {
        held += pb.file_stream.mem ? pb.file_stream.cap : 65536u;
        if (pb.file_stream.cache) held += CACHE_BYTES;
    }
    return held;
}

void replay_prof_line(char *out, size_t cap, int frames) {
    uint64_t now = thread_now_us();
    job_reap();
    double sec = g_prof.t0 && now > g_prof.t0 ? (double)(now - g_prof.t0) * 1e-6 : 0.0, f = frames > 0 ? 1.0 / frames : 0.0;
    size_t n;
    if (g.on) {
        snprintf(out, cap,
                 "prof replay: recording fid %d, %d cars; %u passes (%.2f a frame), %.3f ms/frame, longest pass %.2f ms; "
                 "%.0f elements/s; %u slices written (longest %.2f ms), %.1f KiB/s to the stream (%s, %lu KiB); held %lu KiB "
                 "(index %d frames)",
                 g.fidelity, g.slots, g_prof.passes, (double)g_prof.passes * f, (double)g_prof.pass_us / 1000.0 * f,
                 (double)g_prof.pass_max / 1000.0, sec > 0 ? (double)g_prof.elems / sec : 0.0, g_prof.flushes,
                 (double)g_prof.flush_max / 1000.0, sec > 0 ? (double)g_prof.bytes / 1024.0 / sec : 0.0,
                 g.stream.mem ? "in memory" : g.stream.spilled ? "on disk past ~Replay Memory Limit" : "on disk", (unsigned long)(g.stream.len >> 10),
                 (unsigned long)(recorder_held() >> 10), g.fx_n);
    } else {
        snprintf(out, cap, "prof replay: not recording; held %lu KiB", (unsigned long)(recorder_held() >> 10));
    }
    n = strlen(out);
    if (pb.kind)
        snprintf(out + n, cap > n ? cap - n : 0, "; playback %s, held %lu KiB", pb.kind == 1 ? "instant" : "file",
                 (unsigned long)(playback_held() >> 10));
    {
        /* The working streams' buffers (setvbuf, 64 KiB) are blocks of the large space the C library gives back itself
           at fclose (plat_vita.c): their count, and whether the heap's own figures still hold together (a block of the
           space freed by newlib's free put a piece of gigabytes in its lists: free > top). */
        PlatHeap mi;
        PlatLarge lg;
        int ok = plat_heap_info(&mi);
        plat_large_info(&lg);
        n = strlen(out);
        if (ok)
            snprintf(out + n, cap > n ? cap - n : 0, "; C library gave back %u large blocks, heap figures %s (in use %lu, free %lu, top %lu KiB)",
                     lg.libc_frees, mi.free_bytes <= mi.top && mi.in_use <= mi.top ? "hold" : "BROKEN",
                     (unsigned long)(mi.in_use >> 10), (unsigned long)(mi.free_bytes >> 10), (unsigned long)(mi.top >> 10));
    }
    memset(&g_prof, 0, sizeof(g_prof));
    g_prof.t0 = now;
}
