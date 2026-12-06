/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "mbody.h"

#include <math.h>
#include <string.h>

#include "simmath.h"

static void find_motif(MbSys *s);

#ifdef MB_DOUBLE
#define MB_SQRT sqrt
#define MB_SIN sim_sin
#define MB_COS sim_cos
#define MB_ATAN2 sim_atan2
#else
#define MB_SQRT sqrtf
#define MB_SIN sim_sinf
#define MB_COS sim_cosf
#define MB_ATAN2 sim_atan2f
#endif

#ifdef MB_PROF
double harness_us(void);
double g_mbsolve_prof[7];
#define SP_T0 double sp_t0_ = harness_us()
#define SP_ADD(k) do { double t_ = harness_us(); g_mbsolve_prof[k] += t_ - sp_t0_; sp_t0_ = t_; } while (0)
#else
#define SP_T0
#define SP_ADD(k)
#endif

/* ---------- 4-lane helpers for the vector form ----------
   On the console the NEON unit: each lane does what the VFP does for one value (VMLA and VMLS round the product, then
   the sum, as the VFPv3's chained VMLA / VMLS and as the harness built with -ffp-contract=off), round to nearest; NEON
   flushes denormals to zero, which these magnitudes never meet (the harness can check it: mb_ftz). Elsewhere a plain C
   version, lane by lane, gives the same results. */
#if !defined(MB_DOUBLE) && (defined(__ARM_NEON) || defined(__ARM_NEON__))
#include <arm_neon.h>
typedef float32x4_t mbv;
typedef float32x2_t mbv2;
typedef float32x2_t mbs; /* a scalar operand, held in a NEON register (lane 0) */
#define S_LD(p) vld1_dup_f32(p)
#define S_DUP(x) vdup_n_f32(x)
#define V_LD(p) vld1q_f32(p)
#define V_ST(p, v) vst1q_f32((p), (v))
#define V_MULS(a, s) vmulq_lane_f32((a), (s), 0)
#define V_MLAS(c, a, s) vmlaq_lane_f32((c), (a), (s), 0)
#define V_MLSS(c, a, s) vmlsq_lane_f32((c), (a), (s), 0)
#define V_MUL(a, b) vmulq_f32((a), (b))
#define V_ADD(a, b) vaddq_f32((a), (b))
#define V_SUB(a, b) vsubq_f32((a), (b))
#define V_MLA(c, a, b) vmlaq_f32((c), (a), (b))
#define V_MLS(c, a, b) vmlsq_f32((c), (a), (b))
#define V_NEG(a) vnegq_f32(a)
#define V_DUPS(s) vcombine_f32((s), (s))
#define V_STL(p, v, l) vst1q_lane_f32((p), (v), l)
#define V_ZERO() vdupq_n_f32(0)
#define V2_LD(p) vld1_f32(p)
#define V2_ST(p, v) vst1_f32((p), (v))
#define V2_ST1(p, v) vst1_lane_f32((p), (v), 0)
#define V2_MLSS(c, a, s) vmls_lane_f32((c), (a), (s), 0)
int mb_ftz;
#else
#ifdef MB_OPCOUNT
unsigned long mb_opc[4]; /* harness: Q arithmetic, Q loads and stores, D arithmetic, D and lane loads and stores */
#define OPC(i) (mb_opc[i]++)
unsigned long mb_opcp[4][4], mb_opcn; /* per part of vec_solve (rows, assembly, factorisation, reactions), solves */
static void OPLAP(int part) {
    static unsigned long last[4];
    int i;
    for (i = 0; i < 4; i++) {
        mb_opcp[part][i] += mb_opc[i] - last[i];
        last[i] = mb_opc[i];
    }
    if (part == 3) mb_opcn++;
}
#else
#define OPC(i) ((void)0)
#endif
typedef struct { mbreal v[4]; } mbv;
typedef struct { mbreal v[2]; } mbv2;
typedef mbreal mbs;
#define S_LD(p) (*(p))
#define S_DUP(x) (x)
/* Harness: 1 makes the lanes flush denormal inputs and results to zero as NEON does (the sign kept). */
int mb_ftz;
static mbreal ftz(mbreal x) {
    if (mb_ftz && x != 0 && x < (mbreal)1.17549435e-38f && x > -(mbreal)1.17549435e-38f) return x < 0 ? -(mbreal)0 : (mbreal)0;
    return x;
}
static mbv V_LD(const mbreal *p) {
    OPC(1);
    mbv r;
    memcpy(r.v, p, sizeof(r.v));
    return r;
}
static void V_ST(mbreal *p, mbv a) {
    OPC(1);
    memcpy(p, a.v, sizeof(a.v));
}
static mbv V_MULS(mbv a, mbreal s) {
    OPC(0);
    int k;
    for (k = 0; k < 4; k++) a.v[k] = ftz(ftz(a.v[k]) * ftz(s));
    return a;
}
static mbv V_MLAS(mbv c, mbv a, mbreal s) {
    OPC(0);
    int k;
    for (k = 0; k < 4; k++) {
        mbreal p = ftz(ftz(a.v[k]) * ftz(s));
        c.v[k] = ftz(ftz(c.v[k]) + p);
    }
    return c;
}
static mbv V_MLSS(mbv c, mbv a, mbreal s) {
    OPC(0);
    int k;
    for (k = 0; k < 4; k++) {
        mbreal p = ftz(ftz(a.v[k]) * ftz(s));
        c.v[k] = ftz(ftz(c.v[k]) - p);
    }
    return c;
}
static mbv V_MUL(mbv a, mbv b) {
    OPC(0);
    int k;
    for (k = 0; k < 4; k++) a.v[k] = ftz(ftz(a.v[k]) * ftz(b.v[k]));
    return a;
}
static mbv V_ADD(mbv a, mbv b) {
    OPC(0);
    int k;
    for (k = 0; k < 4; k++) a.v[k] = ftz(ftz(a.v[k]) + ftz(b.v[k]));
    return a;
}
static mbv V_SUB(mbv a, mbv b) {
    OPC(0);
    int k;
    for (k = 0; k < 4; k++) a.v[k] = ftz(ftz(a.v[k]) - ftz(b.v[k]));
    return a;
}
static mbv V_MLA(mbv c, mbv a, mbv b) {
    OPC(0);
    int k;
    for (k = 0; k < 4; k++) {
        mbreal p = ftz(ftz(a.v[k]) * ftz(b.v[k]));
        c.v[k] = ftz(ftz(c.v[k]) + p);
    }
    return c;
}
static mbv V_MLS(mbv c, mbv a, mbv b) {
    OPC(0);
    int k;
    for (k = 0; k < 4; k++) {
        mbreal p = ftz(ftz(a.v[k]) * ftz(b.v[k]));
        c.v[k] = ftz(ftz(c.v[k]) - p);
    }
    return c;
}
static mbv V_NEG(mbv a) {
    OPC(0);
    int k;
    for (k = 0; k < 4; k++) a.v[k] = -a.v[k];
    return a;
}
static mbv V_DUPS(mbs s) {
    mbv r;
    r.v[0] = r.v[1] = r.v[2] = r.v[3] = s;
    return r;
}
#define V_STL(p, a, l) (OPC(3), *(p) = (a).v[l])
static mbv V_ZERO(void) {
    mbv r;
    memset(&r, 0, sizeof(r));
    return r;
}
static mbv2 V2_LD(const mbreal *p) {
    OPC(3);
    mbv2 r;
    memcpy(r.v, p, sizeof(r.v));
    return r;
}
static void V2_ST(mbreal *p, mbv2 a) {
    OPC(3);
    memcpy(p, a.v, sizeof(a.v));
}
static void V2_ST1(mbreal *p, mbv2 a) {
    OPC(3);
    p[0] = a.v[0];
}
static mbv2 V2_MLSS(mbv2 c, mbv2 a, mbreal s) {
    OPC(2);
    int k;
    for (k = 0; k < 2; k++) {
        mbreal p = ftz(ftz(a.v[k]) * ftz(s));
        c.v[k] = ftz(ftz(c.v[k]) - p);
    }
    return c;
}
#endif

#ifndef MB_OPCOUNT
#define OPLAP(part) ((void)0)
#endif

/* ---------- small vector helpers ---------- */

static mbreal dot(const mbreal a[3], const mbreal b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void cross(const mbreal a[3], const mbreal b[3], mbreal o[3]) {
    mbreal x = a[1] * b[2] - a[2] * b[1];
    mbreal y = a[2] * b[0] - a[0] * b[2];
    mbreal z = a[0] * b[1] - a[1] * b[0];
    o[0] = x;
    o[1] = y;
    o[2] = z;
}

void mb_to_world(const mbreal r[9], const mbreal p[3], mbreal out[3]) {
    mbreal x = r[0] * p[0] + r[3] * p[1] + r[6] * p[2];
    mbreal y = r[1] * p[0] + r[4] * p[1] + r[7] * p[2];
    mbreal z = r[2] * p[0] + r[5] * p[1] + r[8] * p[2];
    out[0] = x;
    out[1] = y;
    out[2] = z;
}

void mb_to_local(const mbreal r[9], const mbreal p[3], mbreal out[3]) {
    mbreal x = r[0] * p[0] + r[1] * p[1] + r[2] * p[2];
    mbreal y = r[3] * p[0] + r[4] * p[1] + r[5] * p[2];
    mbreal z = r[6] * p[0] + r[7] * p[1] + r[8] * p[2];
    out[0] = x;
    out[1] = y;
    out[2] = z;
}

/* The axes r0 turned in world by the rotation vector th (axis th / |th|, angle |th|), exactly (Rodrigues); nothing
   for th = 0 (spec 6.2). */
void mb_rotate(const mbreal r0[9], const mbreal th[3], mbreal r[9]) {
    mbreal a = MB_SQRT(dot(th, th)), n[3], cs, sn, oc;
    int i;
    if (!(a > 0)) {
        if (r != r0) memcpy(r, r0, 9 * sizeof(mbreal));
        return;
    }
    n[0] = th[0] / a;
    n[1] = th[1] / a;
    n[2] = th[2] / a;
    cs = MB_COS(a);
    sn = MB_SIN(a);
    oc = 1 - cs;
    for (i = 0; i < 3; i++) {
        const mbreal *p = r0 + 3 * i;
        mbreal x[3], d = dot(n, p), q[3];
        cross(n, p, x);
        q[0] = p[0] * cs + x[0] * sn + n[0] * d * oc;
        q[1] = p[1] * cs + x[1] * sn + n[1] * d * oc;
        q[2] = p[2] * cs + x[2] * sn + n[2] * d * oc;
        r[3 * i] = q[0];
        r[3 * i + 1] = q[1];
        r[3 * i + 2] = q[2];
    }
}

/* The axes turned by the rotation vector v given in the body's own axes (applied on the right, spec 7 point 10). */
void mb_rotate_local(mbreal r[9], const mbreal v[3]) {
    mbreal w[3];
    mb_to_world(r, v, w);
    mb_rotate(r, w, r);
}

void mb_point_vel(const MbBody *b, const mbreal p[3], mbreal out[3]) {
    mbreal d[3], c[3];
    d[0] = p[0] - b->x[0];
    d[1] = p[1] - b->x[1];
    d[2] = p[2] - b->x[2];
    cross(b->w, d, c);
    out[0] = b->v[0] + c[0];
    out[1] = b->v[1] + c[1];
    out[2] = b->v[2] + c[2];
}

/* A force f (world) at the world point p: added to the body's force, its moment about the CG to its torque. */
void mb_push(MbBody *b, const mbreal p[3], const mbreal f[3]) {
    mbreal d[3], t[3];
    d[0] = p[0] - b->x[0];
    d[1] = p[1] - b->x[1];
    d[2] = p[2] - b->x[2];
    cross(d, f, t);
    b->f[0] += f[0];
    b->f[1] += f[1];
    b->f[2] += f[2];
    b->t[0] += t[0];
    b->t[1] += t[1];
    b->t[2] += t[2];
}

/* ---------- bodies ---------- */

void mb_derive(MbBody *b) {
    const mbreal *x = b->r, *y = b->r + 3, *z = b->r + 6;
    mbreal a0 = b->ii[0], a1 = b->ii[1], a2 = b->ii[2];
    mbreal *iw = b->iw;
    iw[0] = a0 * x[0] * x[0] + a1 * y[0] * y[0] + a2 * z[0] * z[0];
    iw[1] = a0 * x[0] * x[1] + a1 * y[0] * y[1] + a2 * z[0] * z[1];
    iw[2] = a0 * x[0] * x[2] + a1 * y[0] * y[2] + a2 * z[0] * z[2];
    iw[3] = a0 * x[1] * x[1] + a1 * y[1] * y[1] + a2 * z[1] * z[1];
    iw[4] = a0 * x[1] * x[2] + a1 * y[1] * y[2] + a2 * z[1] * z[2];
    iw[5] = a0 * x[2] * x[2] + a1 * y[2] * y[2] + a2 * z[2] * z[2];
    b->w[0] = iw[0] * b->l[0] + iw[1] * b->l[1] + iw[2] * b->l[2];
    b->w[1] = iw[1] * b->l[0] + iw[3] * b->l[1] + iw[4] * b->l[2];
    b->w[2] = iw[2] * b->l[0] + iw[4] * b->l[1] + iw[5] * b->l[2];
}

void mb_set_w(MbBody *b, const mbreal w[3]) {
    mbreal lb[3];
    mb_to_local(b->r, w, lb);
    lb[0] *= b->in[0];
    lb[1] *= b->in[1];
    lb[2] *= b->in[2];
    mb_to_world(b->r, lb, b->l);
    mb_derive(b);
}

static void iw_mul(const mbreal iw[6], const mbreal v[3], mbreal o[3]) {
    mbreal x = iw[0] * v[0] + iw[1] * v[1] + iw[2] * v[2];
    mbreal y = iw[1] * v[0] + iw[3] * v[1] + iw[4] * v[2];
    mbreal z = iw[2] * v[0] + iw[4] * v[1] + iw[5] * v[2];
    o[0] = x;
    o[1] = y;
    o[2] = z;
}

void mb_body_mass(MbBody *b, mbreal mass, const mbreal inertia[3]) {
    int k;
    b->m = mass > 0 ? mass : (mbreal)1.0e-3;
    b->im = 1 / b->m;
    for (k = 0; k < 3; k++) {
        b->in[k] = inertia[k] > 0 ? inertia[k] : (mbreal)1.0e-3;
        b->ii[k] = 1 / b->in[k];
    }
}

void mb_reset(MbSys *s, mbreal omega0) {
    memset(s, 0, sizeof(*s));
    s->kp = omega0 * omega0;
    s->kd = 2 * omega0;
}

int mb_add_body(MbSys *s, mbreal mass, const mbreal inertia[3]) {
    MbBody *b;
    if (s->nb >= MB_BODIES) return -1;
    b = &s->b[s->nb];
    memset(b, 0, sizeof(*b));
    mb_body_mass(b, mass, inertia);
    b->r[0] = b->r[4] = b->r[8] = 1;
    b->on = 1;
    mb_derive(b);
    return s->nb++;
}

static int add_con(MbSys *s, int type, int p, int n) {
    MbCon *c;
    if (s->nc >= MB_CONS || p < 0 || n < 0 || p >= s->nb || n >= s->nb || p == n) return -1;
    c = &s->c[s->nc];
    memset(c, 0, sizeof(*c));
    c->type = type;
    c->p = p;
    c->n = n;
    return s->nc++;
}

static void to_body(const MbBody *b, const mbreal w[3], mbreal out[3]) {
    mbreal d[3];
    d[0] = w[0] - b->x[0];
    d[1] = w[1] - b->x[1];
    d[2] = w[2] - b->x[2];
    mb_to_local(b->r, d, out);
}

void mb_ball_set(MbSys *s, int ci, const mbreal pt[3]) {
    MbCon *c = &s->c[ci];
    to_body(&s->b[c->p], pt, c->lp);
    to_body(&s->b[c->n], pt, c->ln);
}

/* A hinge's axis, normed, in each body's axes; on P also a perpendicular u = h x e, e the x axis when |h_x| < 0.7, else
   the y axis (spec 3.2). */
void mb_hinge_set(MbSys *s, int ci, const mbreal ax[3]) {
    MbCon *c = &s->c[ci];
    mbreal h[3], e[3] = {0, 0, 0}, u[3], len = MB_SQRT(dot(ax, ax));
    if (!(len > 0)) len = 1;
    h[0] = ax[0] / len;
    h[1] = ax[1] / len;
    h[2] = ax[2] / len;
    mb_to_local(s->b[c->p].r, h, c->hp);
    mb_to_local(s->b[c->n].r, h, c->hn);
    if (c->hp[0] < (mbreal)0.7 && c->hp[0] > (mbreal)-0.7) e[0] = 1;
    else e[1] = 1;
    cross(c->hp, e, u);
    len = MB_SQRT(dot(u, u));
    if (len > 0) {
        u[0] /= len;
        u[1] /= len;
        u[2] /= len;
    }
    memcpy(c->up, u, sizeof(u));
}

void mb_bar_set(MbSys *s, int ci, const mbreal pp[3], const mbreal pn[3]) {
    MbCon *c = &s->c[ci];
    mbreal d[3];
    to_body(&s->b[c->p], pp, c->lp);
    to_body(&s->b[c->n], pn, c->ln);
    d[0] = pp[0] - pn[0];
    d[1] = pp[1] - pn[1];
    d[2] = pp[2] - pn[2];
    c->len = MB_SQRT(dot(d, d));
}

int mb_add_ball(MbSys *s, int p, int n, const mbreal pt[3]) {
    int c = add_con(s, MB_BALL, p, n);
    if (c >= 0) mb_ball_set(s, c, pt);
    return c;
}

int mb_add_hinge(MbSys *s, int p, int n, const mbreal ax[3]) {
    int c = add_con(s, MB_HINGE, p, n);
    if (c >= 0) mb_hinge_set(s, c, ax);
    return c;
}

int mb_add_bar(MbSys *s, int p, int n, const mbreal pp[3], const mbreal pn[3]) {
    int c = add_con(s, MB_BAR, p, n);
    if (c >= 0) mb_bar_set(s, c, pp, pn);
    return c;
}

/* ---------- ordering and programs (spec 5.3, 5.4) ---------- */

static int con_size(const MbCon *c) {
    return c->type == MB_BALL ? 3 : c->type == MB_HINGE ? 2 : 1;
}

/* Sum over the neighbour pairs of (row of one - row of the other)^2, the rows from the order. */
static long order_cost(int n, const int *order, const int *size, int np, const unsigned char (*pairs)[2], int *off) {
    long cost = 0;
    int p, acc = 0;
    for (p = 0; p < n; p++) {
        off[order[p]] = acc;
        acc += size[order[p]];
    }
    for (p = 0; p < np; p++) {
        long d = off[pairs[p][0]] - off[pairs[p][1]];
        cost += d * d;
    }
    return cost;
}

/* The game's local search (spec 5.3): links in the list's order (balls, hinges, bars, each in file order); each one moves
   up one place at a time while the cost strictly falls, else down; a move that does not lower it is undone; passes
   repeat while one improves. */
static void order_rows(MbSys *s) {
    static unsigned char pairs[MB_CONS * MB_CONS / 2][2];
    int n = s->nc, size[MB_CONS], pos[MB_CONS], order[MB_CONS], saved[MB_CONS], off[MB_CONS];
    int np = 0, a, b, c, k;
    long best;
    for (a = 0; a < n; a++) size[a] = con_size(&s->c[a]);
    for (a = 0; a < n; a++) {
        for (b = a + 1; b < n; b++) {
            const MbCon *x = &s->c[a], *y = &s->c[b];
            if (x->p == y->p || x->p == y->n || x->n == y->p || x->n == y->n) {
                pairs[np][0] = (unsigned char)a;
                pairs[np][1] = (unsigned char)b;
                np++;
            }
        }
    }
    for (a = 0; a < n; a++) pos[a] = order[a] = saved[a] = a;
    best = order_cost(n, order, size, np, (const unsigned char (*)[2])pairs, off);
    for (;;) {
        int imp = 0;
        for (c = 0; c < n; c++) {
            int phase = 0;
            while (phase < 2) {
                int p = pos[c], o;
                long cost;
                if (phase == 0) {
                    if (p <= 0) {
                        phase = 1;
                        continue;
                    }
                    o = order[p - 1];
                    order[p] = o;
                    order[p - 1] = c;
                    pos[o]++;
                    pos[c]--;
                } else {
                    if (p >= n - 1) {
                        phase = 2;
                        continue;
                    }
                    o = order[p + 1];
                    order[p + 1] = c;
                    order[p] = o;
                    pos[o]--;
                    pos[c]++;
                }
                cost = order_cost(n, order, size, np, (const unsigned char (*)[2])pairs, off);
                if (cost >= best) {
                    for (k = 0; k < n; k++) {
                        pos[k] = saved[k];
                        order[saved[k]] = k;
                    }
                    phase++;
                } else {
                    imp++;
                    best = cost;
                    memcpy(saved, pos, sizeof(int) * (size_t)n);
                }
            }
        }
        if (!imp) break;
    }
    order_cost(n, order, size, np, (const unsigned char (*)[2])pairs, off);
    s->n = 0;
    for (a = 0; a < n; a++) {
        s->c[a].row = off[a];
        s->n += size[a];
    }
}

/* The vector form's layout (port; MbSys, mb_solve). It needs, in the pattern of L with its fill (fp):
   - a trailing block of rows D..n-1 fully coupled together (the bars on the body);
   - before it, groups of rows (connected through L) each fully coupled within itself and with one run of consecutive
     rows of the trailing block, and with nothing else (a wheel and its carrier with their bars, an axle and its bars).
   The columns are taken group by group, each in its rows' order, then the trailing block: every value of L, D, y and x
   then meets the same terms in the same order as in the programs, since a value's terms all come from one group and the
   block. The rows are stored with at least 3 empty rows after each group, so that a 4-lane operation running past a
   segment of a column only meets cells that always hold +-0 (subtracting or adding +-0 changes nothing, the values
   never being -0: they start from +0 and a difference of two equal values is +0), or the padding at the bottom.
   The SoA cells of each body's slots: one run per run of consecutive stored rows, at least 3 zero cells after each. */
static void vec_build(MbSys *s, unsigned char (*fp)[MB_ROWS]) {
    static unsigned char mark[MB_VCELLS];
    int n = s->n, D, i, j, k, g, b, e, st, cur, nseg = 0, ld;
    int root[MB_ROWS], first[MB_ROWS], ord[MB_ROWS], gid[MB_ROWS];
    s->vec = 0;
    s->vform = 0;
    if (n <= 0 || n > MB_VMAX) return;
    /* the trailing block */
    for (D = n; D > 0; D--) {
        for (j = D; j < n && fp[j][D - 1]; j++) continue;
        if (j < n) break;
    }
    s->vD = D;
    /* groups: rows of [0, D) tied through L (a row and its columns, or two columns of one row) */
    for (i = 0; i < D; i++) root[i] = i;
    for (i = 0; i < n; i++) {
        int f = i < D ? i : -1;
        for (k = 0; k < i && k < D; k++) {
            int x = f, y = k;
            if (!fp[i][k]) continue;
            if (f < 0) {
                f = k;
                continue;
            }
            while (root[x] != x) x = root[x];
            while (root[y] != y) y = root[y];
            if (x != y) root[x > y ? x : y] = x < y ? x : y;
        }
    }
    (void)first;
    for (i = 0; i < D; i++) {
        int x = i;
        while (root[x] != x) x = root[x];
        root[i] = x;
    }
    /* groups in the order of their first row; columns and stored rows */
    s->ngrp = 0;
    e = 0;
    st = 0;
    for (i = 0; i < D; i++) {
        unsigned char *G;
        int p = 0, b0 = -1, q = 0;
        if (root[i] != i) continue;
        if (s->ngrp >= MB_ROWS) return;
        G = s->vgrp[s->ngrp];
        G[0] = (unsigned char)e;
        G[2] = (unsigned char)st;
        for (k = i; k < D; k++) {
            if (root[k] != i) continue;
            ord[e] = k;
            gid[e] = s->ngrp;
            s->vcol[k] = (unsigned char)e;
            s->vst[e] = (unsigned char)st;
            e++;
            st++;
            p++;
        }
        /* fully coupled within, and the bars: one run, each bar coupled to every row of the group */
        for (k = G[0]; k < e; k++) {
            for (j = G[0]; j < k; j++) {
                if (!fp[ord[k]][ord[j]]) return;
            }
        }
        for (j = D; j < n; j++) {
            int any = 0, all = 1;
            for (k = G[0]; k < e; k++) {
                if (fp[j][ord[k]]) any = 1;
                else all = 0;
            }
            if (!any) continue;
            if (!all) return;
            if (b0 < 0) b0 = j;
            else if (j != b0 + q) return;
            q++;
        }
        G[1] = (unsigned char)p;
        G[3] = (unsigned char)(b0 < 0 ? D : b0);
        G[4] = (unsigned char)q;
        s->ngrp++;
        st = (st + 6) & ~3; /* at least 3 empty rows */
    }
    if (e != D) return;
    /* the trailing block, 8 rows at least after the top (its columns' lanes run up to 7 rows above their diagonal) */
    if (st < 8) st = 8;
    s->vds = st;
    for (i = D; i < n; i++) {
        ord[i] = i;
        gid[i] = -1;
        s->vcol[i] = (unsigned char)i;
        s->vst[i] = (unsigned char)st++;
    }
    s->vnst = st + 8;
    ld = s->vld = (s->vnst + 3) & ~3;
    if (ld > 2 * MB_VMAX + 8 || n * ld + 4 > MB_VCELLS) return;
    for (g = 0; g < s->ngrp; g++) s->vgrp[g][5] = s->vst[s->vgrp[g][3] < n ? s->vgrp[g][3] : 0];
    /* batches of groups of one shape (rows, bars), 4, 2 or 1 at a time */
    {
        unsigned char used[MB_ROWS];
        memset(used, 0, sizeof(used));
        s->nbat = 0;
        for (g = 0; g < s->ngrp; g++) {
            unsigned char *B = s->vbat[s->nbat];
            int m = 0, h;
            if (used[g]) continue;
            for (h = g; h < s->ngrp && m < 4; h++) {
                if (used[h] || s->vgrp[h][1] != s->vgrp[g][1] || s->vgrp[h][4] != s->vgrp[g][4]) continue;
                B[1 + m++] = (unsigned char)h;
            }
            if (m == 3) m = 2;
            for (h = 0; h < 4; h++) {
                if (h < m) used[B[1 + h]] = 1;
                else B[1 + h] = B[1];
            }
            B[0] = (unsigned char)m;
            s->nbat++;
        }
    }
    /* each body's slots, in slot order (their columns then rise too), runs of consecutive stored rows in the SoA */
    cur = 0;
    s->vbs0[0] = 0;
    for (b = 0; b < s->nb; b++) {
        int m = s->vbs0[b], last = -2;
        cur = (cur + 3) & ~3;
        s->vbsoa[b][0] = (unsigned short)cur;
        for (i = 0; i < 2 * n; i++) {
            int r;
            if (s->slot_body[i] != b) continue;
            r = s->vst[s->vcol[i >> 1]];
            if (m > s->vbs0[b] && s->vcol[i >> 1] <= s->vcol[s->vbs[m - 1] >> 1]) return;
            if (r != last + 1) cur = (cur + 6) & ~3; /* a new run: 3 zero cells at least after the last one */
            if (m == s->vbs0[b]) cur = s->vbsoa[b][0];
            if (cur >= MB_VSOA - 8) return;
            s->vsoa[i] = (unsigned short)cur++;
            s->vbs[m++] = (unsigned char)i;
            last = r;
        }
        s->vbs0[b + 1] = (unsigned short)m;
        cur = (cur + 6) & ~3;
        s->vbsoa[b][1] = (unsigned short)cur;
        if (cur > MB_VSOA - 8) return;
    }
    /* assembly segments: for each body, each slot b (column), each run from b's row on (rows a >= b) */
    memset(mark, 0, sizeof(mark));
    for (b = 0; b < s->nb; b++) {
        int m0 = s->vbs0[b], m1 = s->vbs0[b + 1], x, y;
        for (x = m0; x < m1; x++) {
            int sb = s->vbs[x], cb = s->vcol[sb >> 1];
            y = x;
            while (y < m1) {
                int a0 = y, len, dst, z;
                /* the run holding y, from y */
                while (y + 1 < m1 && s->vst[s->vcol[s->vbs[y + 1] >> 1]] == s->vst[s->vcol[s->vbs[y] >> 1]] + 1) y++;
                len = y - a0 + 1;
                y++;
                if (nseg >= MB_VSEG) return;
                dst = cb * ld + s->vst[s->vcol[s->vbs[a0] >> 1]];
                s->vseg[nseg][0] = s->vsoa[sb];
                s->vseg[nseg][1] = s->vsoa[s->vbs[a0]];
                s->vseg[nseg][2] = (unsigned short)dst;
                s->vseg[nseg][3] = (unsigned short)((len + 3) / 4);
                s->vseg[nseg][4] = (unsigned short)b;
                for (z = 0; z < 4 * ((len + 3) / 4); z++) mark[dst + z] = 1;
                if ((dst % ld) + 4 * ((len + 3) / 4) > ld) return;
                nseg++;
            }
        }
    }
    s->nseg = nseg;
    /* a segment goes with the next when both are one body's and their cells (lanes past the end included) are apart */
    for (i = 0; i + 1 < nseg; i++) {
        const unsigned short *a = s->vseg[i], *c = s->vseg[i + 1];
        if (a[4] == c[4] && (a[2] + 4 * a[3] <= c[2] || c[2] + 4 * c[3] <= a[2])) s->vseg[i][4] |= 0x100;
    }
    /* the cells the factorisation writes (rows_off writes only cells of the pattern) */
    for (g = 0; g < s->ngrp; g++) {
        const unsigned char *G = s->vgrp[g];
        int t, u, r;
        for (t = 0; t < G[1]; t++) {
            int c = G[0] + t;
            for (u = t + 1; u < G[1]; u++) {
                for (r = G[2] + u; r < G[2] + G[1]; r += 4) memset(mark + (c + u - t) * ld + r, 1, 4);
                for (r = G[5]; r < G[5] + G[4]; r += 4) memset(mark + (c + u - t) * ld + r, 1, 4);
            }
            for (u = 0; u < G[4]; u++) {
                for (r = G[5] + u; r < G[5] + G[4]; r += 4) memset(mark + (G[3] + u) * ld + r, 1, 4);
            }
        }
    }
    /* the trailing block's columns: from 8 rows above the diagonal (lanes of dense_cols and of L) to the padding */
    for (e = D; e < n; e++) {
        int r0 = s->vst[e] - 8, r1 = s->vds + n - D + 8;
        if (r0 < 0) r0 = 0;
        if (r1 > ld) r1 = ld;
        memset(mark + e * ld + r0, 1, (size_t)(r1 - r0));
    }
    /* every column's cells to clear before the assembly: at most two runs */
    for (e = 0; e < n; e++) {
        const unsigned char *col = mark + e * ld;
        int r = 0, runs = 0;
        s->vz[e][0] = s->vz[e][1] = 0;
        s->vbz[e][0] = s->vbz[e][1] = 0;
        while (r < ld) {
            int r0;
            if (!col[r]) {
                r++;
                continue;
            }
            for (r0 = r; r < ld && col[r]; r++) continue;
            if (runs == 0) {
                s->vz[e][0] = (unsigned short)(e * ld + r0);
                s->vz[e][1] = (unsigned short)(r - r0);
            } else if (runs == 1) {
                s->vbz[e][0] = (unsigned char)r0;
                s->vbz[e][1] = (unsigned char)(r - r0);
            } else {
                return;
            }
            runs++;
        }
        if (!col[s->vst[e]]) return; /* the diagonal */
    }
    /* the rows' points: bars in row order (P side, then N side from vpn), then balls (P side, then N side) */
    {
        int nbar = 0, nball = 0, np, x, y, r, ci;
        for (r = 0; r < n; r++) {
            ci = s->row_con[r];
            if (s->c[ci].type == MB_BAR) s->vbar[nbar++] = (unsigned char)ci;
        }
        for (ci = 0; ci < s->nc; ci++) {
            if (s->c[ci].type == MB_BALL) s->vball[nball++] = (unsigned char)ci;
        }
        s->nbar = nbar;
        s->nball = nball;
        s->vpn = (nbar + 3) & ~3;
        s->vpb = (s->vpn + nbar + 3) & ~3;
        np = s->vpb + 2 * nball;
        if (np + 8 > MB_VPT) return;
        memset(s->vpcon, 255, sizeof(s->vpcon));
        for (x = 0; x < nbar; x++) {
            s->vpcon[x][0] = s->vpcon[s->vpn + x][0] = s->vbar[x];
            s->vpcon[x][1] = 0;
            s->vpcon[s->vpn + x][1] = 1;
        }
        for (x = 0; x < nball; x++) {
            s->vpcon[s->vpb + x][0] = s->vpcon[s->vpb + nball + x][0] = s->vball[x];
            s->vpcon[s->vpb + x][1] = 0;
            s->vpcon[s->vpb + nball + x][1] = 1;
        }
        s->npt = np;
        /* runs of one body, in the points' order */
        s->nprun = 0;
        for (x = 0; x < np;) {
            int body;
            if (s->vpcon[x][0] == 255) {
                x++;
                continue;
            }
            body = s->vpcon[x][1] ? s->c[s->vpcon[x][0]].n : s->c[s->vpcon[x][0]].p;
            for (y = x; y + 1 < np && s->vpcon[y + 1][0] != 255; y++) {
                const MbCon *c = &s->c[s->vpcon[y + 1][0]];
                if ((s->vpcon[y + 1][1] ? c->n : c->p) != body) break;
            }
            s->vprun[s->nprun][0] = (unsigned char)body;
            s->vprun[s->nprun][1] = (unsigned char)x;
            s->vprun[s->nprun][2] = (unsigned char)(y - x + 1);
            s->nprun++;
            x = y + 1;
        }
        /* each quad of bars: J's P cells, N cells and the rows consecutive (stored four at once) */
        for (x = 0; x < nbar; x += 4) {
            int fl = 7, l;
            if (x + 4 > nbar) fl = 0;
            for (l = 1; l < 4 && fl; l++) {
                const int r0 = s->c[s->vbar[x]].row, rl = s->c[s->vbar[x + l]].row;
                if (s->vsoa[2 * rl] != s->vsoa[2 * r0] + l) fl &= ~1;
                if (s->vsoa[2 * rl + 1] != s->vsoa[2 * r0 + 1] + l) fl &= ~2;
                if (rl != r0 + l) fl &= ~4;
            }
            s->vbq[x / 4] = (unsigned char)fl;
        }
        memset(s->vpc, 0, sizeof(s->vpc));
        memset(s->vbl, 0, sizeof(s->vbl));
    }
    (void)gid;
    memset(s->vm, 0, sizeof(s->vm));
    memset(s->vl, 0, sizeof(s->vl));
    memset(s->vy, 0, sizeof(s->vy));
    memset(s->vj, 0, sizeof(s->vj));
    memset(s->vk, 0, sizeof(s->vk));
    s->vec = 1;
}

/* Rows ordered, slots and the pattern of A (two rows are coupled when their links share a body), the symbolic
   factorisation (fill-in included, none for the installed PMs) and the programs. Returns 0 when something does not fit. */
int mb_build(MbSys *s) {
    static unsigned char fp[MB_ROWS][MB_ROWS];
    static short idx[MB_ROWS][MB_ROWS];
    int n, r, q, i, j, k, ci, bi, e = 0, np = 0, pf = 0, pw = 0, pb = 0, nnz0 = 0;
    if (s->nc <= 0) {
        s->n = 0;
        return 1;
    }
    order_rows(s);
    n = s->n;
    if (n > MB_ROWS || n > 255) return 0;
    for (ci = 0; ci < s->nc; ci++) {
        const MbCon *c = &s->c[ci];
        for (q = 0; q < con_size(c); q++) {
            r = c->row + q;
            s->row_con[r] = (unsigned char)ci;
            s->slot_body[2 * r] = (unsigned char)c->p;
            s->slot_body[2 * r + 1] = (unsigned char)c->n;
        }
    }
    /* Pattern of A, lower triangle with the diagonal. */
    memset(fp, 0, sizeof(fp));
    for (i = 0; i < 2 * n; i++) {
        for (j = 0; j < 2 * n; j++) {
            if (s->slot_body[i] == s->slot_body[j]) {
                int ri = i >> 1, rj = j >> 1;
                if (rj <= ri) fp[ri][rj] = 1;
            }
        }
    }
    for (i = 0; i < n; i++) {
        for (j = 0; j < i; j++) nnz0 += fp[i][j];
    }
    /* Symbolic elimination without pivoting: L_ij nonzero when A_ij is, or when L_ik and L_jk are for some k < j. */
    for (k = 0; k < n; k++) {
        for (i = k + 1; i < n; i++) {
            if (!fp[i][k]) continue;
            for (j = k + 1; j <= i; j++) {
                if (fp[j][k]) fp[i][j] = 1;
            }
        }
    }
    s->band = 0;
    for (i = 0; i < n; i++) {
        for (j = 0; j < i; j++) {
            if (fp[i][j]) {
                if (e >= MB_NNZ) return 0;
                idx[i][j] = (short)e++;
                if (i - j > s->band) s->band = i - j;
            } else {
                idx[i][j] = -1;
            }
        }
    }
    s->nnz = e;
    s->fill = e - nnz0;
    /* Assembly pairs: for each body, every pair of its slots, the target the lower entry of their rows (diagonal when
       they are the same row). Those with a hinge row (no linear part) go last, their linear term being 0. */
    {
        int pass;
        for (pass = 0; pass < 2; pass++) {
            for (bi = 0; bi < s->nb; bi++) {
                for (i = 0; i < 2 * n; i++) {
                    if (s->slot_body[i] != bi) continue;
                    for (j = 0; j < 2 * n; j++) {
                        int ri = i >> 1, rj = j >> 1, ang;
                        if (s->slot_body[j] != bi || rj > ri) continue;
                        if (rj == ri && j != i) continue;
                        ang = s->c[s->row_con[ri]].type == MB_HINGE || s->c[s->row_con[rj]].type == MB_HINGE;
                        if (ang != pass) continue;
                        if (np >= MB_PAIRS) return 0;
                        s->pair[np][0] = (unsigned short)i;
                        s->pair[np][1] = (unsigned short)j;
                        s->pair[np][2] = (unsigned short)(ri == rj ? ri : n + idx[ri][rj]);
                        np++;
                    }
                }
            }
            if (pass == 0) s->npair = np;
        }
        s->napair = np - s->npair;
    }
    /* Factorisation, column by column (spec 5.4): D_i = A_ii - sum_k L_ik (L_ik D_k); for each j > i coupled to i,
       (L D)_ji = A_ji - sum_k L_jk (L_ik D_k), then L_ji = (L D)_ji / D_i. Encoded: [count, entries] for D_i, then
       [count of j, for each: target, count, pairs]. */
#define EMIT(prog, at, cap, v) do { if ((at) >= (cap)) return 0; (prog)[(at)++] = (unsigned short)(v); } while (0)
    for (i = 0; i < n; i++) {
        int cnt = 0, cj = 0, at;
        for (k = 0; k < i; k++) cnt += fp[i][k];
        EMIT(s->fac, pf, MB_PROG, cnt);
        for (k = 0; k < i; k++) {
            if (fp[i][k]) EMIT(s->fac, pf, MB_PROG, idx[i][k]);
        }
        for (j = i + 1; j < n; j++) cj += fp[j][i];
        EMIT(s->fac, pf, MB_PROG, cj);
        for (j = i + 1; j < n; j++) {
            if (!fp[j][i]) continue;
            EMIT(s->fac, pf, MB_PROG, idx[j][i]);
            at = pf;
            EMIT(s->fac, pf, MB_PROG, 0);
            cnt = 0;
            for (k = 0; k < i; k++) {
                if (fp[i][k] && fp[j][k]) {
                    EMIT(s->fac, pf, MB_PROG, idx[j][k]);
                    EMIT(s->fac, pf, MB_PROG, idx[i][k]);
                    cnt++;
                }
            }
            s->fac[at] = (unsigned short)cnt;
        }
    }
    s->nfac = pf;
    /* Forward: y_i = b_i - sum_k L_ik y_k; backward: x_i = y_i / D_i - sum_j L_ji x_j. */
    for (i = 0; i < n; i++) {
        int cnt = 0;
        for (k = 0; k < i; k++) cnt += fp[i][k];
        EMIT(s->fwd, pw, MB_PROG / 2, cnt);
        for (k = 0; k < i; k++) {
            if (fp[i][k]) {
                EMIT(s->fwd, pw, MB_PROG / 2, idx[i][k]);
                EMIT(s->fwd, pw, MB_PROG / 2, k);
            }
        }
    }
    s->nfwd = pw;
    for (i = n - 1; i >= 0; i--) {
        int cnt = 0;
        for (j = i + 1; j < n; j++) cnt += fp[j][i];
        EMIT(s->bwd, pb, MB_PROG / 2, cnt);
        for (j = i + 1; j < n; j++) {
            if (fp[j][i]) {
                EMIT(s->bwd, pb, MB_PROG / 2, idx[j][i]);
                EMIT(s->bwd, pb, MB_PROG / 2, j);
            }
        }
    }
    s->nbwd = pb;
#undef EMIT
    find_motif(s);
    vec_build(s, fp);
    return 1;
}

/* ---------- the links at one stage (spec 4, 5) ---------- */

/* acc + alpha x r + w x (w x r): the free acceleration of a point of arm r. */
static void point_acc(const mbreal a[3], const mbreal al[3], const mbreal w[3], const mbreal r[3], mbreal o[3]) {
    mbreal t[3], u[3];
    cross(al, r, t);
    cross(w, r, u);
    cross(w, u, o);
    o[0] += a[0] + t[0];
    o[1] += a[1] + t[1];
    o[2] += a[2] + t[2];
}

static void point_vel(const mbreal v[3], const mbreal w[3], const mbreal r[3], mbreal o[3]) {
    mbreal t[3];
    cross(w, r, t);
    o[0] = v[0] + t[0];
    o[1] = v[1] + t[1];
    o[2] = v[2] + t[2];
}

static void jset(mbreal *j, const mbreal l[3], const mbreal a[3]) {
    j[0] = l[0];
    j[1] = l[1];
    j[2] = l[2];
    j[3] = a[0];
    j[4] = a[1];
    j[5] = a[2];
}

/* Right-hand sides and J of every row. The position, velocity and acceleration errors are taken as differences between
   the two bodies before they are scaled (relative, not S_N - S_P of two world positions: a float at 1 km has 6e-5 m
   steps, which K_p would turn into 5 m/s^2 of noise, spec 12.3). */
static void rows_setup(MbSys *s) {
    int ci;
    for (ci = 0; ci < s->nc; ci++) {
        MbCon *c = &s->c[ci];
        const MbBody *bp = &s->b[c->p], *bn = &s->b[c->n];
        const mbreal *ap = s->acc[c->p], *an = s->acc[c->n], *lp = s->alp[c->p], *ln = s->alp[c->n];
        int r = c->row;
        if (c->type == MB_BALL || c->type == MB_BAR) {
            mbreal rp[3], rn[3], d[3], vp[3], vn[3], qp[3], qn[3], dv[3], da[3];
            int k;
            mb_to_world(bp->r, c->lp, rp);
            mb_to_world(bn->r, c->ln, rn);
            for (k = 0; k < 3; k++) d[k] = (bp->x[k] - bn->x[k]) + (rp[k] - rn[k]); /* x_P - x_N of the points */
            point_vel(bp->v, bp->w, rp, vp);
            point_vel(bn->v, bn->w, rn, vn);
            point_acc(ap, lp, bp->w, rp, qp);
            point_acc(an, ln, bn->w, rn, qn);
            for (k = 0; k < 3; k++) {
                dv[k] = vn[k] - vp[k];
                da[k] = qn[k] - qp[k];
            }
            if (c->type == MB_BALL) {
                /* x_P - x_N = 0: S_N - S_P per world axis; J_P = (e_k, r_P x e_k), J_N its opposite with r_N. */
                for (k = 0; k < 3; k++) {
                    mbreal e[3] = {0, 0, 0}, g[3], *jp = s->j[2 * (r + k)], *jn = s->j[2 * (r + k) + 1];
                    e[k] = 1;
                    s->rhs[r + k] = da[k] + s->kd * dv[k] - s->kp * d[k];
                    cross(rp, e, g);
                    jset(jp, e, g);
                    cross(rn, e, g);
                    jn[0] = -e[0];
                    jn[1] = -e[1];
                    jn[2] = -e[2];
                    jn[3] = -g[0];
                    jn[4] = -g[1];
                    jn[5] = -g[2];
                }
            } else {
                /* n (x_P - x_N) - L = 0 with n along x_P - x_N, its rate without the term of n's turning (spec 4.3). */
                mbreal len = MB_SQRT(dot(d, d)), nv[3], g[3], *jp = s->j[2 * r], *jn = s->j[2 * r + 1];
                if (!(len > 0)) len = 1;
                for (k = 0; k < 3; k++) nv[k] = d[k] / len;
                s->rhs[r] = dot(nv, da) + s->kd * dot(nv, dv) + s->kp * (c->len - len);
                cross(rp, nv, g);
                jset(jp, nv, g);
                cross(rn, nv, g);
                jn[0] = -nv[0];
                jn[1] = -nv[1];
                jn[2] = -nv[2];
                jn[3] = -g[0];
                jn[4] = -g[1];
                jn[5] = -g[2];
            }
        } else {
            /* Hinge (spec 4.2): h = N's axis, ref = P's u, q = h x ref, p = q x h (carried by N, not renormalised); the
               rotation rates about p and q are held; E turns N's axis onto P's (the error of P's axis), angle
               acos(h_P . h_N); the turning of p and q with the bodies adds -(q.w)(h.w) on row p and +(p.w)(h.w) on
               row q per body, with the side's sign. */
            mbreal h[3], hp[3], ref[3], p[3], q[3], ax[3], ee[3] = {0, 0, 0}, dw[3], dal[3], cs, sa, zero[3] = {0, 0, 0};
            mbreal gp = 0, gq = 0;
            int k;
            mb_to_world(bn->r, c->hn, h);
            mb_to_world(bp->r, c->hp, hp);
            mb_to_world(bp->r, c->up, ref);
            cross(h, ref, q);
            cross(q, h, p);
            /* The angle as atan2(|h_N x h_P|, h_N . h_P), not acos(h_P . h_N): in float acos steps by 3.5e-4 rad near 1
               (spec 12.3), K_p times that is 29 to 70 rad/s^2 of noise on a wheel whose axis is its carrier's to the last
               bit but one. The game's wheel axes are their carriers' to the last bit after its repose: its acos sees 1. */
            cs = dot(hp, h);
            cross(h, hp, ax);
            sa = MB_SQRT(dot(ax, ax));
            if (sa > 0) {
                mbreal ang = MB_ATAN2(sa, cs) / sa;
                for (k = 0; k < 3; k++) ee[k] = ax[k] * ang;
            }
            for (k = 0; k < 3; k++) {
                dw[k] = bp->w[k] - bn->w[k];
                dal[k] = lp[k] - ln[k];
            }
            gp = -dot(q, bp->w) * dot(h, bp->w) + dot(q, bn->w) * dot(h, bn->w);
            gq = dot(p, bp->w) * dot(h, bp->w) - dot(p, bn->w) * dot(h, bn->w);
            s->rhs[r] = -(dot(p, dal) + gp + s->kd * dot(p, dw) + s->kp * dot(p, ee));
            s->rhs[r + 1] = -(dot(q, dal) + gq + s->kd * dot(q, dw) + s->kp * dot(q, ee));
            jset(s->j[2 * r], zero, p);
            jset(s->j[2 * r + 1], zero, p);
            s->j[2 * r + 1][3] = -p[0];
            s->j[2 * r + 1][4] = -p[1];
            s->j[2 * r + 1][5] = -p[2];
            jset(s->j[2 * r + 2], zero, q);
            jset(s->j[2 * r + 3], zero, q);
            s->j[2 * r + 3][3] = -q[0];
            s->j[2 * r + 3][4] = -q[1];
            s->j[2 * r + 3][5] = -q[2];
        }
    }
}

/* Disabled links: identity rows with a zero right-hand side (spec 4.4), so lambda = 0. */
static void rows_off(MbSys *s) {
    int ci, n = s->n;
    for (ci = 0; ci < s->nc; ci++) {
        const MbCon *c = &s->c[ci];
        int q, sz = con_size(c), p;
        if (!c->off) continue;
        for (q = 0; q < sz; q++) {
            int r = c->row + q;
            s->rhs[r] = 0;
            s->a[r] = 1;
            for (p = 0; p < s->npair + s->napair; p++) {
                int a = s->pair[p][0] >> 1, b = s->pair[p][1] >> 1;
                if (a != b && (a == r || b == r)) s->a[s->pair[p][2]] = 0;
            }
            (void)n;
        }
    }
}

/* The generic assembly (the pairs' program). Two pairs at a time: their four sums are independent chains, which the
   Cortex-A9's in-order VFP can overlap; each pair's sums and the order of the additions into A are those of one pair
   at a time (the same result to the bit). */
static void gen_assembly(MbSys *s) {
    int i, n = s->n;
    mbreal *a = s->a;
    memset(a, 0, sizeof(mbreal) * (size_t)(n + s->nnz));
    /* sigma_r sigma_s [(1/m) l_r . l_s + g_r^T I_w^-1 g_s] (spec 5.1 point 4): the two terms summed apart. */
    {
        const unsigned short *q = s->pair[0];
        int np = s->npair, na = s->napair;
        for (i = 0; i + 1 < np; i += 2, q += 6) {
            const mbreal *x = s->j[q[0]], *z = s->k[q[1]], *x1 = s->j[q[3]], *z1 = s->k[q[4]];
            mbreal lin = x[0] * z[0] + x[1] * z[1] + x[2] * z[2];
            mbreal lin1 = x1[0] * z1[0] + x1[1] * z1[1] + x1[2] * z1[2];
            mbreal ang = x[3] * z[3] + x[4] * z[4] + x[5] * z[5];
            mbreal ang1 = x1[3] * z1[3] + x1[4] * z1[4] + x1[5] * z1[5];
            a[q[2]] += lin + ang;
            a[q[5]] += lin1 + ang1;
        }
        for (; i < np; i++, q += 3) {
            const mbreal *x = s->j[q[0]], *z = s->k[q[1]];
            mbreal lin = x[0] * z[0] + x[1] * z[1] + x[2] * z[2];
            mbreal ang = x[3] * z[3] + x[4] * z[4] + x[5] * z[5];
            a[q[2]] += lin + ang;
        }
        for (i = 0; i + 1 < na; i += 2, q += 6) {
            const mbreal *x = s->j[q[0]], *z = s->k[q[1]], *x1 = s->j[q[3]], *z1 = s->k[q[4]];
            mbreal ang = x[3] * z[3] + x[4] * z[4] + x[5] * z[5];
            mbreal ang1 = x1[3] * z1[3] + x1[4] * z1[4] + x1[5] * z1[5];
            a[q[2]] += ang;
            a[q[5]] += ang1;
        }
        for (; i < na; i++, q += 3) {
            const mbreal *x = s->j[q[0]], *z = s->k[q[1]];
            a[q[2]] += x[3] * z[3] + x[4] * z[4] + x[5] * z[5];
        }
    }
}

/* The generic factorisation and substitution (the programs). Every value is the same chain of operations in the same
   order as one entry at a time (the unrolled solvers are that too); only independent chains are interleaved so the
   in-order VFP overlaps them:
   - a column's entries (L D)_ji of two targets j at a time, with the column's D_i, which none of them reads (each
     reads only entries of columns k < i); L_ji = (L D)_ji / D_i once D_i is known;
   - the forward substitution two rows at a time: the second row's terms in y_k, k below the first row, run with the
     first row's; its term in the first row's y (its last, the rows of L being in ascending columns) after it. */
static void gen_factor(MbSys *s) {
    int i, n = s->n;
    const unsigned short *p;
    mbreal *a = s->a, *ld = s->a + n, *l = s->lv, *id = s->id, *y = s->lam;
    unsigned short tg[MB_ROWS];
    /* L D L^T, column by column. */
    p = s->fac;
    for (i = 0; i < n; i++) {
        mbreal d = a[i], inv;
        int cnt = *p++, cj, nt = 0, k;
        const unsigned short *pd = p;
        p += cnt;
        cj = *p++;
        while (cj >= 2) {
            int t0 = p[0], c0 = p[1], t1, c1, m;
            const unsigned short *q0 = p + 2, *q1;
            mbreal v0 = ld[t0], v1;
            q1 = q0 + 2 * c0;
            t1 = q1[0];
            c1 = q1[1];
            q1 += 2;
            p = q1 + 2 * c1;
            v1 = ld[t1];
            m = c0 < c1 ? c0 : c1;
            for (k = 0; k < m; k++, q0 += 2, q1 += 2) {
                v0 -= l[q0[0]] * ld[q0[1]];
                v1 -= l[q1[0]] * ld[q1[1]];
                if (cnt > 0) {
                    d -= l[*pd] * ld[*pd];
                    pd++;
                    cnt--;
                }
            }
            for (; k < c0; k++, q0 += 2) v0 -= l[q0[0]] * ld[q0[1]];
            for (; k < c1; k++, q1 += 2) v1 -= l[q1[0]] * ld[q1[1]];
            ld[t0] = v0;
            ld[t1] = v1;
            tg[nt++] = (unsigned short)t0;
            tg[nt++] = (unsigned short)t1;
            cj -= 2;
        }
        if (cj > 0) {
            int t0 = p[0], c0 = p[1];
            const unsigned short *q0 = p + 2;
            mbreal v0 = ld[t0];
            p = q0 + 2 * c0;
            for (k = 0; k < c0; k++, q0 += 2) {
                v0 -= l[q0[0]] * ld[q0[1]];
                if (cnt > 0) {
                    d -= l[*pd] * ld[*pd];
                    pd++;
                    cnt--;
                }
            }
            ld[t0] = v0;
            tg[nt++] = (unsigned short)t0;
        }
        while (cnt-- > 0) {
            d -= l[*pd] * ld[*pd];
            pd++;
        }
        inv = 1 / d;
        id[i] = inv;
        for (k = 0; k < nt; k++) l[tg[k]] = ld[tg[k]] * inv;
    }
    /* Forward, diagonal, backward. */
    p = s->fwd;
    for (i = 0; i + 1 < n; i += 2) {
        mbreal v0 = s->rhs[i], v1 = s->rhs[i + 1];
        int c0 = p[0], c1, m, k, dep;
        const unsigned short *q0 = p + 1, *q1 = q0 + 2 * c0 + 1;
        c1 = q0[2 * c0];
        p = q1 + 2 * c1;
        /* the second row's last term, when it is in the first row's y */
        dep = c1 > 0 && q1[2 * c1 - 1] == i;
        m = c1 - dep;
        if (m > c0) m = c0;
        for (k = 0; k < m; k++, q0 += 2, q1 += 2) {
            v0 -= l[q0[0]] * y[q0[1]];
            v1 -= l[q1[0]] * y[q1[1]];
        }
        for (; k < c0; k++, q0 += 2) v0 -= l[q0[0]] * y[q0[1]];
        y[i] = v0;
        for (k = m; k < c1; k++, q1 += 2) v1 -= l[q1[0]] * y[q1[1]];
        y[i + 1] = v1;
    }
    for (; i < n; i++) {
        mbreal v = s->rhs[i];
        int cnt = *p++;
        while (cnt-- > 0) {
            v -= l[p[0]] * y[p[1]];
            p += 2;
        }
        y[i] = v;
    }
    for (i = 0; i < n; i++) y[i] *= id[i];
    p = s->bwd;
    for (i = n - 1; i >= 0; i--) {
        mbreal v = y[i];
        int cnt = *p++;
        while (cnt-- > 0) {
            v -= l[p[0]] * y[p[1]];
            p += 2;
        }
        y[i] = v;
    }
}

void (*mb_lap)(int part);

/* Free accelerations: F/m and I_w^-1 (T - w x L). */
static void free_acc(MbSys *s) {
    int i;
    for (i = 0; i < s->nb; i++) {
        const MbBody *b = &s->b[i];
        mbreal g[3], t[3];
        s->acc[i][0] = b->f[0] * b->im;
        s->acc[i][1] = b->f[1] * b->im;
        s->acc[i][2] = b->f[2] * b->im;
        cross(b->w, b->l, g);
        t[0] = b->t[0] - g[0];
        t[1] = b->t[1] - g[1];
        t[2] = b->t[2] - g[2];
        iw_mul(b->iw, t, s->alp[i]);
    }
}

/* The unrolled solvers and the programs (the A/B's two older forms). */
static void old_solve(MbSys *s) {
    int i, n = s->n;
    mbreal *y = s->lam;
    SP_T0;
    free_acc(s);
    rows_setup(s);
    SP_ADD(0);
    if (mb_lap) mb_lap(MB_LAP_ROWS);
    /* M^-1 J of every slot, then A = sum over the bodies of J M^-1 J^T on the lower entries. */
    for (i = 0; i < 2 * n; i++) {
        const MbBody *b = &s->b[s->slot_body[i]];
        const mbreal *j = s->j[i];
        mbreal *k = s->k[i];
        k[0] = j[0] * b->im;
        k[1] = j[1] * b->im;
        k[2] = j[2] * b->im;
        iw_mul(b->iw, j + 3, k + 3);
    }
    SP_ADD(1);
    /* The unrolled solver of the pattern or the programs: the same operations in the same order (see "unrolled
       solvers" below), the same result to the bit; compact keeps the code small (the console's instruction cache). */
    if (s->gen_a && !s->compact) s->gen_a(s);
    else gen_assembly(s);
    if (s->any_off) rows_off(s);
    SP_ADD(2);
    if (mb_lap) mb_lap(MB_LAP_ASM);
    if (s->gen_f && !s->compact) s->gen_f(s);
    else gen_factor(s);
    SP_ADD(4);
    if (mb_lap) mb_lap(MB_LAP_FAC);
    /* Reactions J^T lambda on each body (spec 5.5), and each link's multipliers. */
    for (i = 0; i < 2 * n; i++) {
        MbBody *b = &s->b[s->slot_body[i]];
        const mbreal *j = s->j[i], m = y[i >> 1];
        b->f[0] += j[0] * m;
        b->f[1] += j[1] * m;
        b->f[2] += j[2] * m;
        b->t[0] += j[3] * m;
        b->t[1] += j[4] * m;
        b->t[2] += j[5] * m;
    }
    for (i = 0; i < s->nc; i++) {
        MbCon *c = &s->c[i];
        int q, sz = con_size(c);
        for (q = 0; q < sz; q++) c->lam[q] = y[c->row + q];
    }
    SP_ADD(5);
    if (mb_lap) mb_lap(MB_LAP_REACT);
}

/* ---------- the vector form ----------
   The same values as the programs, each by the same chain of operations in the same order (MbSys, vec_build):
   - J and M^-1 J by component, a body's slots side by side (SoA): M^-1 J four slots at a time;
   - A by columns, each body's pairs (row a >= row b) four rows a at a time: lin + ang in the lanes, added to A in body
     order as the pairs' list does (a value's two contributions, P and N side, come in body order and in one pass; a
     hinge pair's lin is +-0 there, and adding +-0 changes no value of A, never -0);
   - L D L^T right-looking: once column c is known (D_c, L = (L D) / D_c), its terms go at once to every later column,
     four rows at a time: each value still takes its terms in rising c, the order of the programs;
   - forward substitution likewise, column by column, on the exact rows (a lane past them could meet a -0); backward
     one row at a time as the programs (terms in rising j: x_j L_ji four at a time, then subtracted one by one);
   - reactions per body in slot order, six independent sums.
   Independent operations are written side by side (groups of one shape, four columns, two assembly segments), loads
   before stores: the Cortex-A9 issues NEON and VFP instructions in order, a result being ready some 5 to 10 cycles
   after its instruction. */

#define MB_INLINE static inline __attribute__((always_inline))

/* The groups' part of L D L^T, K groups of one shape side by side (their operations are independent: the in-order NEON
   overlaps them). Column t of a group: L of the column (its rows below in the group, its bars), then its terms on the
   group's later columns and on its bars' block; the inverse of the next column's D is taken as soon as its last term is
   in. Lanes past a segment meet the gap after the group or another group's bars, cells always +-0 (vec_build). */
MB_INLINE void grp_factor(MbSys *s, const unsigned char *const *G, const int K) {
    const int ld = s->vld, p = G[0][1], q = G[0][4];
    mbreal *const M = s->vm, *const L = s->vl;
    mbreal *gp[4], *gb[4], *lp[4], *lb[4], *bc[4]; /* per group: column t's group rows and bars in M and L, bar columns */
    mbreal *idp[4];
    int t, u, r, k;
    /* the descriptors read once (a char may alias the cells written below) */
    for (k = 0; k < K; k++) {
        gp[k] = M + G[k][0] * ld + G[k][2];
        gb[k] = M + G[k][0] * ld + G[k][5];
        lp[k] = L + G[k][0] * ld + G[k][2];
        lb[k] = L + G[k][0] * ld + G[k][5];
        bc[k] = M + G[k][3] * ld + G[k][5];
        idp[k] = s->vid + G[k][0];
        idp[k][0] = 1 / gp[k][0];
    }
    for (t = 0; t < p; t++) {
        mbs inv[4], sc[4];
        for (k = 0; k < K; k++) inv[k] = S_LD(idp[k] + t);
        /* L of column t: the group's rows below, its bars */
        for (r = t + 1; r < p; r += 4) {
            mbv x[4];
            for (k = 0; k < K; k++) x[k] = V_LD(gp[k] + r);
            for (k = 0; k < K; k++) V_ST(lp[k] + r, V_MULS(x[k], inv[k]));
        }
        for (r = 0; r < q; r += 4) {
            mbv x[4];
            for (k = 0; k < K; k++) x[k] = V_LD(gb[k] + r);
            for (k = 0; k < K; k++) V_ST(lb[k] + r, V_MULS(x[k], inv[k]));
        }
        /* its terms on the group's later columns u (their rows from u, their bars) */
        for (u = t + 1; u < p; u++) {
            const int du = (u - t) * ld;
            for (k = 0; k < K; k++) sc[k] = S_LD(gp[k] + u);
            for (r = u; r < p; r += 4) {
                mbv x[4], l[4];
                for (k = 0; k < K; k++) {
                    x[k] = V_LD(gp[k] + du + r);
                    l[k] = V_LD(lp[k] + r);
                }
                for (k = 0; k < K; k++) V_ST(gp[k] + du + r, V_MLSS(x[k], l[k], sc[k]));
            }
            for (r = 0; r < q; r += 4) {
                mbv x[4], l[4];
                for (k = 0; k < K; k++) {
                    x[k] = V_LD(gb[k] + du + r);
                    l[k] = V_LD(lb[k] + r);
                }
                for (k = 0; k < K; k++) V_ST(gb[k] + du + r, V_MLSS(x[k], l[k], sc[k]));
            }
            if (u == t + 1) {
                for (k = 0; k < K; k++) idp[k][u] = 1 / gp[k][du + u]; /* the next column's D is final */
            }
        }
        /* its terms on the bars' block (the group's bars, columns of the trailing block) */
        for (u = 0; u < q; u++) {
            for (k = 0; k < K; k++) sc[k] = S_LD(gb[k] + u);
            for (r = u; r < q; r += 4) {
                mbv x[4], l[4];
                for (k = 0; k < K; k++) {
                    x[k] = V_LD(bc[k] + u * ld + r);
                    l[k] = V_LD(lb[k] + r);
                }
                for (k = 0; k < K; k++) V_ST(bc[k] + u * ld + r, V_MLSS(x[k], l[k], sc[k]));
            }
        }
        for (k = 0; k < K; k++) {
            gp[k] += ld;
            gb[k] += ld;
            lp[k] += ld;
            lb[k] += ld;
        }
    }
}

/* Column c's terms on K later columns u.. of the trailing block at once: their rows down to the block's end, in groups
   of 4 aligned on that end, so that column c's L is loaded once for the K. Lanes above a column's diagonal write its
   upper cells, never read (cleared at each solve). */
MB_INLINE void dense_cols(MbSys *s, const mbreal *lc, const mbreal *mc, int u, const int K) {
    const int ld = s->vld, E = s->vds + s->n - s->vD, ng = (E - s->vst[u] + 3) / 4;
    mbreal *M = s->vm, *mi[4];
    mbs sc[4];
    int g, k;
    for (k = 0; k < K; k++) {
        sc[k] = S_LD(mc + s->vst[u + k]);
        mi[k] = M + (u + k) * ld;
    }
    for (g = 1; g <= ng; g++) {
        const int r = E - 4 * g;
        const mbv l = V_LD(lc + r);
        mbv x[4];
        for (k = 0; k < K; k++) x[k] = V_LD(mi[k] + r);
        for (k = 0; k < K; k++) V_ST(mi[k] + r, V_MLSS(x[k], l, sc[k]));
    }
}

/* L D L^T (see vec_solve): the groups in batches of one shape, then the trailing block column by column. */
static void vec_factor(MbSys *s) {
    const int ld = s->vld, n = s->n, D = s->vD, E = s->vds + n - D;
    mbreal *M = s->vm, *L = s->vl, *id = s->vid;
    int i, c;
    for (i = 0; i < s->nbat; i++) {
        const unsigned char *b = s->vbat[i];
        const unsigned char *G[4] = {s->vgrp[b[1]], s->vgrp[b[2]], s->vgrp[b[3]], s->vgrp[b[4]]};
        if (b[0] == 4) grp_factor(s, G, 4);
        else if (b[0] == 2) grp_factor(s, G, 2);
        else grp_factor(s, G, 1);
    }
    if (D >= n) return;
    id[D] = 1 / M[D * ld + s->vst[D]];
    for (c = D; c < n; c++) {
        const mbreal *mc = M + c * ld;
        mbreal *lc = L + c * ld;
        const mbs inv = S_LD(id + c);
        int g, u, ng = (E - s->vst[c] + 2) / 4;
        for (g = 1; g + 1 <= ng; g += 2) {
            const int r = E - 4 * g;
            const mbv a = V_LD(mc + r), b = V_LD(mc + r - 4);
            V_ST(lc + r, V_MULS(a, inv));
            V_ST(lc + r - 4, V_MULS(b, inv));
        }
        if (g == ng) V_ST(lc + E - 4 * g, V_MULS(V_LD(mc + E - 4 * g), inv));
        for (u = c + 1; u + 4 <= n; u += 4) {
            dense_cols(s, lc, mc, u, 4);
            if (u == c + 1) id[u] = 1 / M[u * ld + s->vst[u]]; /* the next column's D is final */
        }
        if (u + 2 <= n) {
            dense_cols(s, lc, mc, u, 2);
            if (u == c + 1) id[u] = 1 / M[u * ld + s->vst[u]];
            u += 2;
        }
        if (u < n) {
            dense_cols(s, lc, mc, u, 1);
            if (u == c + 1) id[u] = 1 / M[u * ld + s->vst[u]];
        }
    }
}

/* y[0..len) -= a[0..len) * s for K row segments of one length side by side, the exact rows only. */
MB_INLINE void vsub_k(mbreal *const *y, const mbreal *const *a, int len, const mbs *sc, const int K) {
    int r = 0, k;
    for (; r + 4 <= len; r += 4) {
        mbv x[4], l[4];
        for (k = 0; k < K; k++) {
            x[k] = V_LD(y[k] + r);
            l[k] = V_LD(a[k] + r);
        }
        for (k = 0; k < K; k++) V_ST(y[k] + r, V_MLSS(x[k], l[k], sc[k]));
    }
    if (r + 2 <= len) {
        mbv2 x[4], l[4];
        for (k = 0; k < K; k++) {
            x[k] = V2_LD(y[k] + r);
            l[k] = V2_LD(a[k] + r);
        }
        for (k = 0; k < K; k++) V2_ST(y[k] + r, V2_MLSS(x[k], l[k], sc[k]));
        r += 2;
    }
    if (r < len) {
        mbv2 x[4], l[4];
        for (k = 0; k < K; k++) {
            x[k] = V2_LD(y[k] + r);
            l[k] = V2_LD(a[k] + r);
        }
        for (k = 0; k < K; k++) V2_ST1(y[k] + r, V2_MLSS(x[k], l[k], sc[k]));
    }
}

/* Forward substitution in K groups of one shape: column t's terms on the group's later rows and on its bars. */
MB_INLINE void grp_forward(MbSys *s, const unsigned char *const *G, const int K) {
    const int ld = s->vld, p = G[0][1], q = G[0][4];
    mbreal *y[4];
    const mbreal *a[4];
    mbs sc[4];
    int t, k;
    for (t = 0; t < p; t++) {
        for (k = 0; k < K; k++) {
            sc[k] = S_LD(s->vy + G[k][2] + t);
            y[k] = s->vy + G[k][2] + t + 1;
            a[k] = s->vl + (G[k][0] + t) * ld + G[k][2] + t + 1;
        }
        vsub_k(y, a, p - t - 1, sc, K);
        for (k = 0; k < K; k++) {
            y[k] = s->vy + G[k][5];
            a[k] = s->vl + (G[k][0] + t) * ld + G[k][5];
        }
        vsub_k(y, a, q, sc, K);
    }
}

/* Backward substitution in K groups of one shape, from the last row: x_t = y_t - sum over the later rows j, rising (the
   group's, then its bars), of L_jt x_j; the products four at a time, then subtracted one by one, the K side by side. */
MB_INLINE void grp_backward(MbSys *s, const unsigned char *const *G, const int K) {
    const int ld = s->vld, p = G[0][1], q = G[0][4];
    mbreal pr[4][2 * MB_VMAX + 8] __attribute__((aligned(16)));
    int t, k, j;
    for (t = p - 1; t >= 0; t--) {
        const int len = p - t - 1;
        mbreal v[4];
        for (k = 0; k < K; k++) {
            const mbreal *lc = s->vl + (G[k][0] + t) * ld, *y = s->vy;
            for (j = 0; j < len; j += 4) V_ST(pr[k] + j, V_MUL(V_LD(lc + G[k][2] + t + 1 + j), V_LD(y + G[k][2] + t + 1 + j)));
            for (j = 0; j < q; j += 4) V_ST(pr[k] + len + j, V_MUL(V_LD(lc + G[k][5] + j), V_LD(y + G[k][5] + j)));
            v[k] = y[G[k][2] + t];
        }
        for (j = 0; j < len + q; j++) {
            for (k = 0; k < K; k++) v[k] -= pr[k][j];
        }
        for (k = 0; k < K; k++) s->vy[G[k][2] + t] = v[k];
    }
}

/* The substitutions (see vec_solve) on y by stored rows. */
static void vec_subst(MbSys *s) {
    const int ld = s->vld, n = s->n, D = s->vD, E = s->vds + n - D;
    mbreal *L = s->vl, *y = s->vy;
    int i, c, e;
    for (i = 0; i < n; i++) y[s->vst[s->vcol[i]]] = s->rhs[i];
    for (i = 0; i < s->nbat; i++) {
        const unsigned char *b = s->vbat[i];
        const unsigned char *G[4] = {s->vgrp[b[1]], s->vgrp[b[2]], s->vgrp[b[3]], s->vgrp[b[4]]};
        if (b[0] == 4) grp_forward(s, G, 4);
        else if (b[0] == 2) grp_forward(s, G, 2);
        else grp_forward(s, G, 1);
    }
    /* the trailing block: column c's terms on the later rows, the last lanes running into the padding */
    for (c = D; c < n; c++) {
        const int sc0 = s->vst[c];
        const mbreal *lc = L + c * ld;
        const mbs yc = S_LD(y + sc0);
        int r;
        for (r = sc0 + 1; r + 4 < E; r += 8) {
            const mbv a = V_MLSS(V_LD(y + r), V_LD(lc + r), yc), b = V_MLSS(V_LD(y + r + 4), V_LD(lc + r + 4), yc);
            V_ST(y + r, a);
            V_ST(y + r + 4, b);
        }
        if (r < E) V_ST(y + r, V_MLSS(V_LD(y + r), V_LD(lc + r), yc));
    }
    /* diagonal (by stored rows: the gaps hold 0) */
    for (e = 0; e < n; e++) s->vids[s->vst[e]] = s->vid[e];
    for (i = 0; i < s->vnst; i += 4) V_ST(y + i, V_MUL(V_LD(y + i), V_LD(s->vids + i)));
    /* backward, the trailing block from its last row: x_c = y_c - sum over the later rows j, rising, of L_jc x_j */
    for (c = n - 1; c >= D; c--) {
        const int sc0 = s->vst[c];
        const mbreal *lc = L + c * ld;
        mbreal v = y[sc0], pr[MB_VMAX + 4] __attribute__((aligned(16)));
        int k, len = E - sc0 - 1;
        for (k = 0; k < len; k += 4) V_ST(pr + k, V_MUL(V_LD(lc + sc0 + 1 + k), V_LD(y + sc0 + 1 + k)));
        for (k = 0; k < len; k++) v -= pr[k];
        y[sc0] = v;
    }
    for (i = 0; i < s->nbat; i++) {
        const unsigned char *b = s->vbat[i];
        const unsigned char *G[4] = {s->vgrp[b[1]], s->vgrp[b[2]], s->vgrp[b[3]], s->vgrp[b[4]]};
        if (b[0] == 4) grp_backward(s, G, 4);
        else if (b[0] == 2) grp_backward(s, G, 2);
        else grp_backward(s, G, 1);
    }
}

/* A slot's J (linear, angular) into the SoA. */
static void vjset(MbSys *s, int slot, const mbreal l[3], const mbreal a[3]) {
    const int c = s->vsoa[slot];
    s->vj[0][c] = l[0];
    s->vj[1][c] = l[1];
    s->vj[2][c] = l[2];
    s->vj[3][c] = a[0];
    s->vj[4][c] = a[1];
    s->vj[5][c] = a[2];
}

/* The rows of the vector form (rows_setup's values, the same operations): the links' points four at a time per run of
   one body (arm R p, velocity v + w x r, free acceleration a + alpha x r + w x (w x r), w x r once for both as both
   compute it alike), the bars four at a time (the square root and the divisions in the VFP, lane by lane), then the
   balls and the hinges one at a time as rows_setup does. J goes to the SoA. */
static void vec_rows(MbSys *s) {
    mbreal tmp[8][4] __attribute__((aligned(16)));
    int i, x;
    /* the points' local coordinates (a steering bar's moves with the rack) */
    for (x = 0; x < s->npt; x++) {
        const unsigned char *pc = s->vpcon[x];
        const mbreal *p;
        if (pc[0] == 255) continue;
        p = pc[1] ? s->c[pc[0]].ln : s->c[pc[0]].lp;
        s->vpc[0][x] = p[0];
        s->vpc[1][x] = p[1];
        s->vpc[2][x] = p[2];
    }
    for (i = 0; i < s->nprun; i++) {
        const unsigned char *ru = s->vprun[i];
        const MbBody *b = &s->b[ru[0]];
        const mbreal *ac = s->acc[ru[0]], *al = s->alp[ru[0]];
        const mbs r0 = S_LD(b->r), r1 = S_LD(b->r + 1), r2 = S_LD(b->r + 2), r3 = S_LD(b->r + 3), r4 = S_LD(b->r + 4), r5 = S_LD(b->r + 5),
                  r6 = S_LD(b->r + 6), r7 = S_LD(b->r + 7), r8 = S_LD(b->r + 8), w0 = S_LD(b->w), w1 = S_LD(b->w + 1), w2 = S_LD(b->w + 2),
                  l0 = S_LD(al), l1 = S_LD(al + 1), l2 = S_LD(al + 2);
        const mbv v0 = V_DUPS(S_LD(b->v)), v1 = V_DUPS(S_LD(b->v + 1)), v2 = V_DUPS(S_LD(b->v + 2)), a0 = V_DUPS(S_LD(ac)),
                  a1 = V_DUPS(S_LD(ac + 1)), a2 = V_DUPS(S_LD(ac + 2)), x0 = V_DUPS(S_LD(b->x)), x1 = V_DUPS(S_LD(b->x + 1)),
                  x2 = V_DUPS(S_LD(b->x + 2));
        for (x = ru[1]; x < ru[1] + ru[2]; x += 4) {
            const mbv p0 = V_LD(s->vpc[0] + x), p1 = V_LD(s->vpc[1] + x), p2 = V_LD(s->vpc[2] + x);
            const mbv R0 = V_MLAS(V_MLAS(V_MULS(p0, r0), p1, r3), p2, r6);
            const mbv R1 = V_MLAS(V_MLAS(V_MULS(p0, r1), p1, r4), p2, r7);
            const mbv R2 = V_MLAS(V_MLAS(V_MULS(p0, r2), p1, r5), p2, r8);
            const mbv U0 = V_MLSS(V_MULS(R2, w1), R1, w2), U1 = V_MLSS(V_MULS(R0, w2), R2, w0), U2 = V_MLSS(V_MULS(R1, w0), R0, w1);
            const mbv T0 = V_MLSS(V_MULS(R2, l1), R1, l2), T1 = V_MLSS(V_MULS(R0, l2), R2, l0), T2 = V_MLSS(V_MULS(R1, l0), R0, l1);
            const mbv O0 = V_MLSS(V_MULS(U2, w1), U1, w2), O1 = V_MLSS(V_MULS(U0, w2), U2, w0), O2 = V_MLSS(V_MULS(U1, w0), U0, w1);
            V_ST(s->vpr[0] + x, R0);
            V_ST(s->vpr[1] + x, R1);
            V_ST(s->vpr[2] + x, R2);
            V_ST(s->vpv[0] + x, V_ADD(v0, U0));
            V_ST(s->vpv[1] + x, V_ADD(v1, U1));
            V_ST(s->vpv[2] + x, V_ADD(v2, U2));
            V_ST(s->vpq[0] + x, V_ADD(O0, V_ADD(a0, T0)));
            V_ST(s->vpq[1] + x, V_ADD(O1, V_ADD(a1, T1)));
            V_ST(s->vpq[2] + x, V_ADD(O2, V_ADD(a2, T2)));
            V_ST(s->vpx[0] + x, x0);
            V_ST(s->vpx[1] + x, x1);
            V_ST(s->vpx[2] + x, x2);
        }
    }
    /* the bars, four at a time (as rows_setup: n (x_P - x_N) - L = 0, its rate without n's turning) */
    for (x = 0; x < s->nbar; x++) s->vbl[x] = s->c[s->vbar[x]].len;
    {
        const mbs kd = S_LD(&s->kd), kp = S_LD(&s->kp);
        for (x = 0; x < s->nbar; x += 4) {
            const int P = x, N = s->vpn + x, nl = s->nbar - x < 4 ? s->nbar - x : 4, fl = s->vbq[x / 4];
            const mbv RP0 = V_LD(s->vpr[0] + P), RP1 = V_LD(s->vpr[1] + P), RP2 = V_LD(s->vpr[2] + P);
            const mbv RN0 = V_LD(s->vpr[0] + N), RN1 = V_LD(s->vpr[1] + N), RN2 = V_LD(s->vpr[2] + N);
            const mbv d0 = V_ADD(V_SUB(V_LD(s->vpx[0] + P), V_LD(s->vpx[0] + N)), V_SUB(RP0, RN0));
            const mbv d1 = V_ADD(V_SUB(V_LD(s->vpx[1] + P), V_LD(s->vpx[1] + N)), V_SUB(RP1, RN1));
            const mbv d2 = V_ADD(V_SUB(V_LD(s->vpx[2] + P), V_LD(s->vpx[2] + N)), V_SUB(RP2, RN2));
            const mbv dv0 = V_SUB(V_LD(s->vpv[0] + N), V_LD(s->vpv[0] + P)), dv1 = V_SUB(V_LD(s->vpv[1] + N), V_LD(s->vpv[1] + P)),
                      dv2 = V_SUB(V_LD(s->vpv[2] + N), V_LD(s->vpv[2] + P));
            const mbv da0 = V_SUB(V_LD(s->vpq[0] + N), V_LD(s->vpq[0] + P)), da1 = V_SUB(V_LD(s->vpq[1] + N), V_LD(s->vpq[1] + P)),
                      da2 = V_SUB(V_LD(s->vpq[2] + N), V_LD(s->vpq[2] + P));
            mbv n0, n1, n2, len, rhs, g0, g1, g2, h0, h1, h2;
            int l;
            V_ST(tmp[0], d0);
            V_ST(tmp[1], d1);
            V_ST(tmp[2], d2);
            V_ST(tmp[3], V_MLA(V_MLA(V_MUL(d0, d0), d1, d1), d2, d2));
            for (l = 0; l < 4; l++) {
                if (l < nl) {
                    mbreal ln = MB_SQRT(tmp[3][l]);
                    if (!(ln > 0)) ln = 1;
                    tmp[4][l] = tmp[0][l] / ln;
                    tmp[5][l] = tmp[1][l] / ln;
                    tmp[6][l] = tmp[2][l] / ln;
                    tmp[7][l] = ln;
                } else {
                    tmp[4][l] = tmp[5][l] = tmp[6][l] = 0;
                    tmp[7][l] = 1;
                }
            }
            n0 = V_LD(tmp[4]);
            n1 = V_LD(tmp[5]);
            n2 = V_LD(tmp[6]);
            len = V_LD(tmp[7]);
            rhs = V_ADD(V_ADD(V_MLA(V_MLA(V_MUL(n0, da0), n1, da1), n2, da2), V_MULS(V_MLA(V_MLA(V_MUL(n0, dv0), n1, dv1), n2, dv2), kd)),
                        V_MULS(V_SUB(V_LD(s->vbl + x), len), kp));
            g0 = V_MLS(V_MUL(RP1, n2), RP2, n1);
            g1 = V_MLS(V_MUL(RP2, n0), RP0, n2);
            g2 = V_MLS(V_MUL(RP0, n1), RP1, n0);
            h0 = V_NEG(V_MLS(V_MUL(RN1, n2), RN2, n1));
            h1 = V_NEG(V_MLS(V_MUL(RN2, n0), RN0, n2));
            h2 = V_NEG(V_MLS(V_MUL(RN0, n1), RN1, n0));
            if (fl & 4) {
                V_ST(s->rhs + s->c[s->vbar[x]].row, rhs);
            } else {
                V_STL(s->rhs + s->c[s->vbar[x]].row, rhs, 0);
                if (nl > 1) V_STL(s->rhs + s->c[s->vbar[x + 1]].row, rhs, 1);
                if (nl > 2) V_STL(s->rhs + s->c[s->vbar[x + 2]].row, rhs, 2);
                if (nl > 3) V_STL(s->rhs + s->c[s->vbar[x + 3]].row, rhs, 3);
            }
            {
                const mbv jp[6] = {n0, n1, n2, g0, g1, g2}, jn[6] = {V_NEG(n0), V_NEG(n1), V_NEG(n2), h0, h1, h2};
                int m;
                if (fl & 1) {
                    const int c = s->vsoa[2 * s->c[s->vbar[x]].row];
                    for (m = 0; m < 6; m++) V_ST(s->vj[m] + c, jp[m]);
                } else {
                    for (m = 0; m < 6; m++) {
                        V_STL(s->vj[m] + s->vsoa[2 * s->c[s->vbar[x]].row], jp[m], 0);
                        if (nl > 1) V_STL(s->vj[m] + s->vsoa[2 * s->c[s->vbar[x + 1]].row], jp[m], 1);
                        if (nl > 2) V_STL(s->vj[m] + s->vsoa[2 * s->c[s->vbar[x + 2]].row], jp[m], 2);
                        if (nl > 3) V_STL(s->vj[m] + s->vsoa[2 * s->c[s->vbar[x + 3]].row], jp[m], 3);
                    }
                }
                if (fl & 2) {
                    const int c = s->vsoa[2 * s->c[s->vbar[x]].row + 1];
                    for (m = 0; m < 6; m++) V_ST(s->vj[m] + c, jn[m]);
                } else {
                    for (m = 0; m < 6; m++) {
                        V_STL(s->vj[m] + s->vsoa[2 * s->c[s->vbar[x]].row + 1], jn[m], 0);
                        if (nl > 1) V_STL(s->vj[m] + s->vsoa[2 * s->c[s->vbar[x + 1]].row + 1], jn[m], 1);
                        if (nl > 2) V_STL(s->vj[m] + s->vsoa[2 * s->c[s->vbar[x + 2]].row + 1], jn[m], 2);
                        if (nl > 3) V_STL(s->vj[m] + s->vsoa[2 * s->c[s->vbar[x + 3]].row + 1], jn[m], 3);
                    }
                }
            }
        }
    }
    /* the balls (as rows_setup) */
    for (x = 0; x < s->nball; x++) {
        const MbCon *c = &s->c[s->vball[x]];
        const int P = s->vpb + x, N = s->vpb + s->nball + x, r = c->row;
        mbreal rp[3], rn[3], d[3], dv[3], da[3];
        int k;
        for (k = 0; k < 3; k++) {
            rp[k] = s->vpr[k][P];
            rn[k] = s->vpr[k][N];
            d[k] = (s->vpx[k][P] - s->vpx[k][N]) + (rp[k] - rn[k]);
            dv[k] = s->vpv[k][N] - s->vpv[k][P];
            da[k] = s->vpq[k][N] - s->vpq[k][P];
        }
        for (k = 0; k < 3; k++) {
            mbreal e[3] = {0, 0, 0}, g[3], ne[3], ng[3];
            e[k] = 1;
            s->rhs[r + k] = da[k] + s->kd * dv[k] - s->kp * d[k];
            cross(rp, e, g);
            vjset(s, 2 * (r + k), e, g);
            cross(rn, e, g);
            ne[0] = -e[0];
            ne[1] = -e[1];
            ne[2] = -e[2];
            ng[0] = -g[0];
            ng[1] = -g[1];
            ng[2] = -g[2];
            vjset(s, 2 * (r + k) + 1, ne, ng);
        }
    }
    /* the hinges (as rows_setup) */
    for (i = 0; i < s->nc; i++) {
        const MbCon *c = &s->c[i];
        const MbBody *bp = &s->b[c->p], *bn = &s->b[c->n];
        const mbreal *lp = s->alp[c->p], *ln = s->alp[c->n];
        mbreal h[3], hp[3], ref[3], p[3], q[3], ax[3], ee[3] = {0, 0, 0}, dw[3], dal[3], cs, sa, zero[3] = {0, 0, 0}, np[3], nq[3];
        mbreal gp, gq;
        int k, r = c->row;
        if (c->type != MB_HINGE) continue;
        mb_to_world(bn->r, c->hn, h);
        mb_to_world(bp->r, c->hp, hp);
        mb_to_world(bp->r, c->up, ref);
        cross(h, ref, q);
        cross(q, h, p);
        cs = dot(hp, h);
        cross(h, hp, ax);
        sa = MB_SQRT(dot(ax, ax));
        if (sa > 0) {
            mbreal ang = MB_ATAN2(sa, cs) / sa;
            for (k = 0; k < 3; k++) ee[k] = ax[k] * ang;
        }
        for (k = 0; k < 3; k++) {
            dw[k] = bp->w[k] - bn->w[k];
            dal[k] = lp[k] - ln[k];
        }
        gp = -dot(q, bp->w) * dot(h, bp->w) + dot(q, bn->w) * dot(h, bn->w);
        gq = dot(p, bp->w) * dot(h, bp->w) - dot(p, bn->w) * dot(h, bn->w);
        s->rhs[r] = -(dot(p, dal) + gp + s->kd * dot(p, dw) + s->kp * dot(p, ee));
        s->rhs[r + 1] = -(dot(q, dal) + gq + s->kd * dot(q, dw) + s->kp * dot(q, ee));
        for (k = 0; k < 3; k++) {
            np[k] = -p[k];
            nq[k] = -q[k];
        }
        vjset(s, 2 * r, zero, p);
        vjset(s, 2 * r + 1, zero, np);
        vjset(s, 2 * r + 2, zero, q);
        vjset(s, 2 * r + 3, zero, nq);
    }
}

static void vec_solve(MbSys *s) {
    const int n = s->n, ld = s->vld;
    mbreal *M = s->vm;
    int i, b, e;
    SP_T0;
    free_acc(s);
    vec_rows(s);
    SP_ADD(0);
    if (mb_lap) mb_lap(MB_LAP_ROWS);
    OPLAP(0);
    /* M^-1 J: k[0..2] = j[0..2] / m, k[3..5] = I_w^-1 j[3..5], four slots of a body at a time */
    for (b = 0; b < s->nb; b++) {
        const MbBody *bd = &s->b[b];
        const mbs im = S_LD(&bd->im), w0 = S_LD(bd->iw), w1 = S_LD(bd->iw + 1), w2 = S_LD(bd->iw + 2), w3 = S_LD(bd->iw + 3),
                  w4 = S_LD(bd->iw + 4), w5 = S_LD(bd->iw + 5);
        int a;
        for (a = s->vbsoa[b][0]; a < s->vbsoa[b][1]; a += 4) {
            mbv j3 = V_LD(s->vj[3] + a), j4 = V_LD(s->vj[4] + a), j5 = V_LD(s->vj[5] + a);
            V_ST(s->vk[0] + a, V_MULS(V_LD(s->vj[0] + a), im));
            V_ST(s->vk[1] + a, V_MULS(V_LD(s->vj[1] + a), im));
            V_ST(s->vk[2] + a, V_MULS(V_LD(s->vj[2] + a), im));
            V_ST(s->vk[3] + a, V_MLAS(V_MLAS(V_MULS(j3, w0), j4, w1), j5, w2));
            V_ST(s->vk[4] + a, V_MLAS(V_MLAS(V_MULS(j3, w1), j4, w3), j5, w4));
            V_ST(s->vk[5] + a, V_MLAS(V_MLAS(V_MULS(j3, w2), j4, w4), j5, w5));
        }
    }
    SP_ADD(1);
    /* A: the cells of the pattern cleared, then each body's pairs */
    for (e = 0; e < n; e++) {
        mbreal *z = M + s->vz[e][0];
        int k;
        for (k = 0; k < s->vz[e][1]; k += 4) V_ST(z + k, V_ZERO());
        z = M + e * ld + s->vbz[e][0];
        for (k = 0; k < s->vbz[e][1]; k += 4) V_ST(z + k, V_ZERO());
    }
    /* two segments side by side when vec_build found them one body's and apart in A (lanes past the end included): their
       lanes are independent; segments of different bodies keep the bodies' order */
    for (i = 0; i < s->nseg;) {
        if (s->vseg[i][4] & 0x100) {
            const unsigned short *q = s->vseg[i], *qb = s->vseg[i + 1];
            const mbs k0 = S_LD(s->vk[0] + q[0]), k1 = S_LD(s->vk[1] + q[0]), k2 = S_LD(s->vk[2] + q[0]), k3 = S_LD(s->vk[3] + q[0]),
                      k4 = S_LD(s->vk[4] + q[0]), k5 = S_LD(s->vk[5] + q[0]);
            const mbs c0 = S_LD(s->vk[0] + qb[0]), c1 = S_LD(s->vk[1] + qb[0]), c2 = S_LD(s->vk[2] + qb[0]), c3 = S_LD(s->vk[3] + qb[0]),
                      c4 = S_LD(s->vk[4] + qb[0]), c5 = S_LD(s->vk[5] + qb[0]);
            const int na = 4 * q[3], nb = 4 * qb[3], nm = na < nb ? na : nb;
            const mbreal *ja = s->vj[0] + q[1], *jb = s->vj[0] + qb[1];
            mbreal *ma = M + q[2], *mb = M + qb[2];
            int k;
            for (k = 0; k < nm; k += 4) {
                const mbv la = V_MLAS(V_MLAS(V_MULS(V_LD(ja + k), k0), V_LD(ja + MB_VSOA + k), k1), V_LD(ja + 2 * MB_VSOA + k), k2);
                const mbv lb = V_MLAS(V_MLAS(V_MULS(V_LD(jb + k), c0), V_LD(jb + MB_VSOA + k), c1), V_LD(jb + 2 * MB_VSOA + k), c2);
                const mbv aa = V_MLAS(V_MLAS(V_MULS(V_LD(ja + 3 * MB_VSOA + k), k3), V_LD(ja + 4 * MB_VSOA + k), k4), V_LD(ja + 5 * MB_VSOA + k), k5);
                const mbv ab = V_MLAS(V_MLAS(V_MULS(V_LD(jb + 3 * MB_VSOA + k), c3), V_LD(jb + 4 * MB_VSOA + k), c4), V_LD(jb + 5 * MB_VSOA + k), c5);
                const mbv xa = V_LD(ma + k), xb = V_LD(mb + k);
                V_ST(ma + k, V_ADD(xa, V_ADD(la, aa)));
                V_ST(mb + k, V_ADD(xb, V_ADD(lb, ab)));
            }
            for (; k < na; k += 4) {
                const mbv la = V_MLAS(V_MLAS(V_MULS(V_LD(ja + k), k0), V_LD(ja + MB_VSOA + k), k1), V_LD(ja + 2 * MB_VSOA + k), k2);
                const mbv aa = V_MLAS(V_MLAS(V_MULS(V_LD(ja + 3 * MB_VSOA + k), k3), V_LD(ja + 4 * MB_VSOA + k), k4), V_LD(ja + 5 * MB_VSOA + k), k5);
                V_ST(ma + k, V_ADD(V_LD(ma + k), V_ADD(la, aa)));
            }
            for (; k < nb; k += 4) {
                const mbv lb = V_MLAS(V_MLAS(V_MULS(V_LD(jb + k), c0), V_LD(jb + MB_VSOA + k), c1), V_LD(jb + 2 * MB_VSOA + k), c2);
                const mbv ab = V_MLAS(V_MLAS(V_MULS(V_LD(jb + 3 * MB_VSOA + k), c3), V_LD(jb + 4 * MB_VSOA + k), c4), V_LD(jb + 5 * MB_VSOA + k), c5);
                V_ST(mb + k, V_ADD(V_LD(mb + k), V_ADD(lb, ab)));
            }
            i += 2;
        } else {
            const unsigned short *q = s->vseg[i];
            const mbs k0 = S_LD(s->vk[0] + q[0]), k1 = S_LD(s->vk[1] + q[0]), k2 = S_LD(s->vk[2] + q[0]), k3 = S_LD(s->vk[3] + q[0]),
                      k4 = S_LD(s->vk[4] + q[0]), k5 = S_LD(s->vk[5] + q[0]);
            const mbreal *ja = s->vj[0] + q[1];
            mbreal *ma = M + q[2];
            int k;
            for (k = 0; k < 4 * q[3]; k += 4) {
                const mbv la = V_MLAS(V_MLAS(V_MULS(V_LD(ja + k), k0), V_LD(ja + MB_VSOA + k), k1), V_LD(ja + 2 * MB_VSOA + k), k2);
                const mbv aa = V_MLAS(V_MLAS(V_MULS(V_LD(ja + 3 * MB_VSOA + k), k3), V_LD(ja + 4 * MB_VSOA + k), k4), V_LD(ja + 5 * MB_VSOA + k), k5);
                V_ST(ma + k, V_ADD(V_LD(ma + k), V_ADD(la, aa)));
            }
            i++;
        }
    }
    if (s->any_off) {
        /* Disabled links: identity rows, zero right-hand side (as rows_off). */
        for (i = 0; i < s->nc; i++) {
            const MbCon *c = &s->c[i];
            int q, sz = con_size(c);
            if (!c->off) continue;
            for (q = 0; q < sz; q++) {
                int r = c->row + q, ec = s->vcol[r], sr = s->vst[ec], k;
                mbreal *col = M + ec * ld;
                s->rhs[r] = 0;
                for (k = s->vz[ec][0] - ec * ld; k < s->vz[ec][0] - ec * ld + s->vz[ec][1]; k++) col[k] = 0;
                for (k = s->vbz[ec][0]; k < s->vbz[ec][0] + s->vbz[ec][1]; k++) col[k] = 0;
                col[sr] = 1;
                for (e = 0; e < ec; e++) {
                    const int z0 = s->vz[e][0] - e * ld, z1 = s->vbz[e][0];
                    if ((sr >= z0 && sr < z0 + s->vz[e][1]) || (sr >= z1 && sr < z1 + s->vbz[e][1])) M[e * ld + sr] = 0;
                }
            }
        }
    }
    SP_ADD(2);
    if (mb_lap) mb_lap(MB_LAP_ASM);
    OPLAP(1);
    /* L D L^T, then the substitutions */
    vec_factor(s);
    vec_subst(s);
    for (i = 0; i < n; i++) s->lam[i] = s->vy[s->vst[s->vcol[i]]];
    SP_ADD(4);
    if (mb_lap) mb_lap(MB_LAP_FAC);
    OPLAP(2);
    /* Reactions J^T lambda on each body (spec 5.5): its slots in order, six sums; each link's multipliers. */
    for (b = 0; b < s->nb; b++) {
        MbBody *bd = &s->b[b];
        mbreal f0 = bd->f[0], f1 = bd->f[1], f2 = bd->f[2], t0 = bd->t[0], t1 = bd->t[1], t2 = bd->t[2];
        int x;
        for (x = s->vbs0[b]; x < s->vbs0[b + 1]; x++) {
            const int sl = s->vbs[x], c = s->vsoa[sl];
            const mbreal m = s->lam[sl >> 1];
            f0 += s->vj[0][c] * m;
            f1 += s->vj[1][c] * m;
            f2 += s->vj[2][c] * m;
            t0 += s->vj[3][c] * m;
            t1 += s->vj[4][c] * m;
            t2 += s->vj[5][c] * m;
        }
        bd->f[0] = f0;
        bd->f[1] = f1;
        bd->f[2] = f2;
        bd->t[0] = t0;
        bd->t[1] = t1;
        bd->t[2] = t2;
    }
    for (i = 0; i < s->nc; i++) {
        MbCon *c = &s->c[i];
        int q, sz = con_size(c);
        for (q = 0; q < sz; q++) c->lam[q] = s->lam[c->row + q];
    }
    SP_ADD(5);
    if (mb_lap) mb_lap(MB_LAP_REACT);
    OPLAP(3);
}

void mb_solve(MbSys *s) {
    if (s->n <= 0) return;
    if (s->vform && s->vec) vec_solve(s);
    else old_solve(s);
}

/* Port check of the vector form against the older one on the same trial: both solve from the same efforts; the bodies'
   efforts with the reactions, every multiplier and each link's are compared to the bit. Returns the values that differ
   (the older form's results are kept). */
int mb_solve_check(MbSys *s) {
    static mbreal f0[MB_BODIES][6], f1[MB_BODIES][6], lam[MB_ROWS], cl[MB_CONS][3];
    int i, bad = 0, n = s->n;
    void (*lap)(int) = mb_lap;
    if (n <= 0 || !s->vec) {
        mb_solve(s);
        return 0;
    }
    for (i = 0; i < s->nb; i++) {
        memcpy(f0[i], s->b[i].f, sizeof(mbreal) * 3);
        memcpy(f0[i] + 3, s->b[i].t, sizeof(mbreal) * 3);
    }
    mb_lap = 0;
    vec_solve(s);
    for (i = 0; i < s->nb; i++) {
        memcpy(f1[i], s->b[i].f, sizeof(mbreal) * 3);
        memcpy(f1[i] + 3, s->b[i].t, sizeof(mbreal) * 3);
        memcpy(s->b[i].f, f0[i], sizeof(mbreal) * 3);
        memcpy(s->b[i].t, f0[i] + 3, sizeof(mbreal) * 3);
    }
    memcpy(lam, s->lam, sizeof(mbreal) * (size_t)n);
    for (i = 0; i < s->nc; i++) memcpy(cl[i], s->c[i].lam, sizeof(cl[i]));
    mb_lap = lap;
    old_solve(s);
    for (i = 0; i < s->nb; i++) {
        bad += memcmp(f1[i], s->b[i].f, sizeof(mbreal) * 3) != 0;
        bad += memcmp(f1[i] + 3, s->b[i].t, sizeof(mbreal) * 3) != 0;
    }
    for (i = 0; i < n; i++) bad += memcmp(&lam[i], &s->lam[i], sizeof(mbreal)) != 0;
    for (i = 0; i < s->nc; i++) bad += memcmp(cl[i], s->c[i].lam, sizeof(cl[i])) != 0;
    return bad;
}

/* Check (harness): the right-hand side again with the efforts as they are now (the reactions included), which must
   vanish row by row once the links are solved. Returns the largest and its row. */
mbreal mb_residual(MbSys *s, int *row) {
    int i;
    mbreal worst = 0;
    for (i = 0; i < s->nb; i++) {
        const MbBody *b = &s->b[i];
        mbreal g[3], t[3];
        s->acc[i][0] = b->f[0] * b->im;
        s->acc[i][1] = b->f[1] * b->im;
        s->acc[i][2] = b->f[2] * b->im;
        cross(b->w, b->l, g);
        t[0] = b->t[0] - g[0];
        t[1] = b->t[1] - g[1];
        t[2] = b->t[2] - g[2];
        iw_mul(b->iw, t, s->alp[i]);
    }
    rows_setup(s);
    if (row) *row = -1;
    for (i = 0; i < s->n; i++) {
        mbreal v = s->rhs[i] < 0 ? -s->rhs[i] : s->rhs[i];
        if (v > worst) {
            worst = v;
            if (row) *row = i;
        }
    }
    return worst;
}

/* ---------- stages (spec 6.2, 6.3) ---------- */

void mb_stage1(MbBody *b, mbreal h2) {
    mbreal th[3];
    int k;
    memcpy(b->x0, b->x, sizeof(b->x0));
    memcpy(b->r0, b->r, sizeof(b->r0));
    memcpy(b->v0, b->v, sizeof(b->v0));
    memcpy(b->l0, b->l, sizeof(b->l0));
    memcpy(b->w0, b->w, sizeof(b->w0));
    memcpy(b->f1, b->f, sizeof(b->f1));
    memcpy(b->t1, b->t, sizeof(b->t1));
    for (k = 0; k < 3; k++) {
        b->x[k] = b->x0[k] + b->v0[k] * h2;
        b->v[k] = b->v0[k] + b->f[k] * b->im * h2;
        b->l[k] = b->l0[k] + b->t[k] * h2;
        th[k] = b->w0[k] * h2;
    }
    if (b->noturn) return;
    mb_rotate(b->r0, th, b->r);
    mb_derive(b);
}

void mb_stage2(MbBody *b, mbreal h) {
    mbreal th[3], vm[3];
    int k;
    memcpy(vm, b->v, sizeof(vm));
    for (k = 0; k < 3; k++) {
        b->x[k] = b->x0[k] + vm[k] * h;
        b->v[k] = b->v0[k] + b->f[k] * b->im * h;
        b->l[k] = b->l0[k] + b->t[k] * h;
        th[k] = b->w[k] * h;
    }
    if (b->noturn) return;
    mb_rotate(b->r0, th, b->r);
    mb_derive(b);
}

void mb_restore(MbBody *b) {
    memcpy(b->x, b->x0, sizeof(b->x0));
    memcpy(b->r, b->r0, sizeof(b->r0));
    memcpy(b->v, b->v0, sizeof(b->v0));
    memcpy(b->l, b->l0, sizeof(b->l0));
    mb_derive(b);
}

mbreal mb_ratio(const MbBody *b) {
    mbreal d[3], e, r = 1, imin = b->in[0];
    int k;
    if (b->in[1] < imin) imin = b->in[1];
    if (b->in[2] < imin) imin = b->in[2];
    for (k = 0; k < 3; k++) d[k] = b->f[k] - b->f1[k];
    e = MB_SQRT(dot(d, d)) / (MB_SQRT(dot(b->f1, b->f1)) + 128 * b->m);
    if (e > (mbreal)0.5) r = (mbreal)0.5 / e;
    for (k = 0; k < 3; k++) d[k] = b->t[k] - b->t1[k];
    e = MB_SQRT(dot(d, d)) / (MB_SQRT(dot(b->t1, b->t1)) + 128 * imin);
    if (e > (mbreal)0.5 && (mbreal)0.5 / e < r) r = (mbreal)0.5 / e;
    return r;
}

/* ---------- unrolled solvers ----------
   The game recognises three patterns of rows among its PMs and solves them with unrolled code (spec 5.4); the port
   does the same for the patterns of the installed PMs: the same operations in the same order as the programs above,
   written out so the compiler can schedule the independent chains (the Cortex-A9's VFP issues in order). mb_emit
   (harness, MB_GEN) writes them; mb_build takes one when the pairs match it exactly. */

#ifdef MB_GEN
void mb_emit(const MbSys *s, int id, FILE *f) {
    const unsigned short *p;
    int i, n = s->n, k;
    fprintf(f, "/* Motif %d: %d rows, %d entries below the diagonal, %d + %d assembly pairs. */\n", id, n, s->nnz, s->npair, s->napair);
    fprintf(f, "static const unsigned short mb_m%d_pair[%d][3] = {", id, s->npair + s->napair);
    for (i = 0; i < s->npair + s->napair; i++) {
        fprintf(f, "%s{%d, %d, %d}", i == 0 ? "\n    " : i % 8 ? ", " : ",\n    ", s->pair[i][0], s->pair[i][1], s->pair[i][2]);
    }
    fprintf(f, "};\n\n");
    fprintf(f, "static void mb_m%d_a(MbSys *s) {\n    const mbreal *J = s->j[0], *K = s->k[0];\n    mbreal *a = s->a;\n", id);
    fprintf(f, "    memset(a, 0, sizeof(mbreal) * %d);\n", n + s->nnz);
    for (i = 0; i < s->npair + s->napair; i++) {
        int x = 6 * s->pair[i][0], z = 6 * s->pair[i][1], t = s->pair[i][2];
        if (i < s->npair) {
            fprintf(f, "    a[%d] += (J[%d] * K[%d] + J[%d] * K[%d] + J[%d] * K[%d]) + (J[%d] * K[%d] + J[%d] * K[%d] + J[%d] * K[%d]);\n", t, x, z, x + 1,
                    z + 1, x + 2, z + 2, x + 3, z + 3, x + 4, z + 4, x + 5, z + 5);
        } else {
            fprintf(f, "    a[%d] += J[%d] * K[%d] + J[%d] * K[%d] + J[%d] * K[%d];\n", t, x + 3, z + 3, x + 4, z + 4, x + 5, z + 5);
        }
    }
    fprintf(f, "}\n\n");
    fprintf(f, "static void mb_m%d_f(MbSys *s) {\n    mbreal *a = s->a, *ld = s->a + %d, *l = s->lv, *id = s->id, *y = s->lam;\n", id, n);
    fprintf(f, "    const mbreal *b = s->rhs;\n    mbreal d;\n");
    p = s->fac;
    for (i = 0; i < n; i++) {
        int cnt = *p++, cj;
        fprintf(f, "    d = a[%d]", i);
        while (cnt-- > 0) {
            int e = *p++;
            fprintf(f, " - l[%d] * ld[%d]", e, e);
        }
        fprintf(f, ";\n    id[%d] = 1 / d;\n", i);
        cj = *p++;
        while (cj-- > 0) {
            int t = *p++;
            cnt = *p++;
            if (cnt > 0) {
                fprintf(f, "    ld[%d] = ld[%d]", t, t);
                while (cnt-- > 0) {
                    fprintf(f, " - l[%d] * ld[%d]", p[0], p[1]);
                    p += 2;
                }
                fprintf(f, ";\n");
            }
            fprintf(f, "    l[%d] = ld[%d] * id[%d];\n", t, t, i);
        }
    }
    p = s->fwd;
    for (i = 0; i < n; i++) {
        int cnt = *p++;
        fprintf(f, "    y[%d] = b[%d]", i, i);
        while (cnt-- > 0) {
            fprintf(f, " - l[%d] * y[%d]", p[0], p[1]);
            p += 2;
        }
        fprintf(f, ";\n");
    }
    for (i = 0; i < n; i++) fprintf(f, "    y[%d] *= id[%d];\n", i, i);
    p = s->bwd;
    for (i = n - 1; i >= 0; i--) {
        int cnt = *p++;
        if (cnt <= 0) continue;
        fprintf(f, "    y[%d] = y[%d]", i, i);
        while (cnt-- > 0) {
            fprintf(f, " - l[%d] * y[%d]", p[0], p[1]);
            p += 2;
        }
        fprintf(f, ";\n");
    }
    (void)k;
    fprintf(f, "}\n\n");
}
#endif

typedef struct MbMotif {
    int n, nnz, npair, napair;
    const unsigned short (*pair)[3];
    void (*fa)(MbSys *s);
    void (*ff)(MbSys *s);
} MbMotif;

/* ---- written by the harness (sim.exe mbgen <veh> ..., mb_emit): begin ---- */
/* First met with FBMW07/SAUBER/NH07.veh. */
/* Motif 0: 40 rows, 330 entries below the diagonal, 378 + 112 assembly pairs. */
static const unsigned short mb_m0_pair[490][3] = {
    {40, 40, 20}, {42, 40, 90}, {42, 42, 21}, {44, 40, 96}, {44, 42, 97}, {44, 44, 22}, {46, 40, 103}, {46, 42, 104},
    {46, 44, 105}, {46, 46, 23}, {48, 40, 111}, {48, 42, 112}, {48, 44, 113}, {48, 46, 114}, {48, 48, 24}, {50, 40, 120},
    {50, 42, 121}, {50, 44, 122}, {50, 46, 123}, {50, 48, 124}, {50, 50, 25}, {52, 40, 130}, {52, 42, 131}, {52, 44, 132},
    {52, 46, 133}, {52, 48, 134}, {52, 50, 135}, {52, 52, 26}, {54, 40, 141}, {54, 42, 142}, {54, 44, 143}, {54, 46, 144},
    {54, 48, 145}, {54, 50, 146}, {54, 52, 147}, {54, 54, 27}, {56, 40, 153}, {56, 42, 154}, {56, 44, 155}, {56, 46, 156},
    {56, 48, 157}, {56, 50, 158}, {56, 52, 159}, {56, 54, 160}, {56, 56, 28}, {58, 40, 166}, {58, 42, 167}, {58, 44, 168},
    {58, 46, 169}, {58, 48, 170}, {58, 50, 171}, {58, 52, 172}, {58, 54, 173}, {58, 56, 174}, {58, 58, 29}, {60, 40, 180},
    {60, 42, 181}, {60, 44, 182}, {60, 46, 183}, {60, 48, 184}, {60, 50, 185}, {60, 52, 186}, {60, 54, 187}, {60, 56, 188},
    {60, 58, 189}, {60, 60, 30}, {62, 40, 195}, {62, 42, 196}, {62, 44, 197}, {62, 46, 198}, {62, 48, 199}, {62, 50, 200},
    {62, 52, 201}, {62, 54, 202}, {62, 56, 203}, {62, 58, 204}, {62, 60, 205}, {62, 62, 31}, {64, 40, 211}, {64, 42, 212},
    {64, 44, 213}, {64, 46, 214}, {64, 48, 215}, {64, 50, 216}, {64, 52, 217}, {64, 54, 218}, {64, 56, 219}, {64, 58, 220},
    {64, 60, 221}, {64, 62, 222}, {64, 64, 32}, {66, 40, 228}, {66, 42, 229}, {66, 44, 230}, {66, 46, 231}, {66, 48, 232},
    {66, 50, 233}, {66, 52, 234}, {66, 54, 235}, {66, 56, 236}, {66, 58, 237}, {66, 60, 238}, {66, 62, 239}, {66, 64, 240},
    {66, 66, 33}, {68, 40, 246}, {68, 42, 247}, {68, 44, 248}, {68, 46, 249}, {68, 48, 250}, {68, 50, 251}, {68, 52, 252},
    {68, 54, 253}, {68, 56, 254}, {68, 58, 255}, {68, 60, 256}, {68, 62, 257}, {68, 64, 258}, {68, 66, 259}, {68, 68, 34},
    {70, 40, 265}, {70, 42, 266}, {70, 44, 267}, {70, 46, 268}, {70, 48, 269}, {70, 50, 270}, {70, 52, 271}, {70, 54, 272},
    {70, 56, 273}, {70, 58, 274}, {70, 60, 275}, {70, 62, 276}, {70, 64, 277}, {70, 66, 278}, {70, 68, 279}, {70, 70, 35},
    {72, 40, 285}, {72, 42, 286}, {72, 44, 287}, {72, 46, 288}, {72, 48, 289}, {72, 50, 290}, {72, 52, 291}, {72, 54, 292},
    {72, 56, 293}, {72, 58, 294}, {72, 60, 295}, {72, 62, 296}, {72, 64, 297}, {72, 66, 298}, {72, 68, 299}, {72, 70, 300},
    {72, 72, 36}, {74, 40, 306}, {74, 42, 307}, {74, 44, 308}, {74, 46, 309}, {74, 48, 310}, {74, 50, 311}, {74, 52, 312},
    {74, 54, 313}, {74, 56, 314}, {74, 58, 315}, {74, 60, 316}, {74, 62, 317}, {74, 64, 318}, {74, 66, 319}, {74, 68, 320},
    {74, 70, 321}, {74, 72, 322}, {74, 74, 37}, {76, 40, 328}, {76, 42, 329}, {76, 44, 330}, {76, 46, 331}, {76, 48, 332},
    {76, 50, 333}, {76, 52, 334}, {76, 54, 335}, {76, 56, 336}, {76, 58, 337}, {76, 60, 338}, {76, 62, 339}, {76, 64, 340},
    {76, 66, 341}, {76, 68, 342}, {76, 70, 343}, {76, 72, 344}, {76, 74, 345}, {76, 76, 38}, {78, 40, 351}, {78, 42, 352},
    {78, 44, 353}, {78, 46, 354}, {78, 48, 355}, {78, 50, 356}, {78, 52, 357}, {78, 54, 358}, {78, 56, 359}, {78, 58, 360},
    {78, 60, 361}, {78, 62, 362}, {78, 64, 363}, {78, 66, 364}, {78, 68, 365}, {78, 70, 366}, {78, 72, 367}, {78, 74, 368},
    {78, 76, 369}, {78, 78, 39}, {1, 1, 0}, {3, 1, 40}, {3, 3, 1}, {5, 1, 41}, {5, 3, 42}, {5, 5, 2},
    {41, 1, 80}, {41, 3, 81}, {41, 5, 82}, {41, 41, 20}, {43, 1, 85}, {43, 3, 86}, {43, 5, 87}, {43, 41, 90},
    {43, 43, 21}, {45, 1, 91}, {45, 3, 92}, {45, 5, 93}, {45, 41, 96}, {45, 43, 97}, {45, 45, 22}, {47, 1, 98},
    {47, 3, 99}, {47, 5, 100}, {47, 41, 103}, {47, 43, 104}, {47, 45, 105}, {47, 47, 23}, {49, 1, 106}, {49, 3, 107},
    {49, 5, 108}, {49, 41, 111}, {49, 43, 112}, {49, 45, 113}, {49, 47, 114}, {49, 49, 24}, {7, 7, 3}, {9, 7, 43},
    {9, 9, 4}, {11, 7, 44}, {11, 9, 45}, {11, 11, 5}, {51, 7, 115}, {51, 9, 116}, {51, 11, 117}, {51, 51, 25},
    {53, 7, 125}, {53, 9, 126}, {53, 11, 127}, {53, 51, 135}, {53, 53, 26}, {55, 7, 136}, {55, 9, 137}, {55, 11, 138},
    {55, 51, 146}, {55, 53, 147}, {55, 55, 27}, {57, 7, 148}, {57, 9, 149}, {57, 11, 150}, {57, 51, 158}, {57, 53, 159},
    {57, 55, 160}, {57, 57, 28}, {59, 7, 161}, {59, 9, 162}, {59, 11, 163}, {59, 51, 171}, {59, 53, 172}, {59, 55, 173},
    {59, 57, 174}, {59, 59, 29}, {0, 0, 0}, {2, 0, 40}, {2, 2, 1}, {4, 0, 41}, {4, 2, 42}, {4, 4, 2},
    {6, 6, 3}, {8, 6, 43}, {8, 8, 4}, {10, 6, 44}, {10, 8, 45}, {10, 10, 5}, {21, 21, 10}, {23, 21, 60},
    {23, 23, 11}, {25, 21, 61}, {25, 23, 62}, {25, 25, 12}, {61, 21, 175}, {61, 23, 176}, {61, 25, 177}, {61, 61, 30},
    {63, 21, 190}, {63, 23, 191}, {63, 25, 192}, {63, 61, 205}, {63, 63, 31}, {65, 21, 206}, {65, 23, 207}, {65, 25, 208},
    {65, 61, 221}, {65, 63, 222}, {65, 65, 32}, {67, 21, 223}, {67, 23, 224}, {67, 25, 225}, {67, 61, 238}, {67, 63, 239},
    {67, 65, 240}, {67, 67, 33}, {69, 21, 241}, {69, 23, 242}, {69, 25, 243}, {69, 61, 256}, {69, 63, 257}, {69, 65, 258},
    {69, 67, 259}, {69, 69, 34}, {27, 27, 13}, {29, 27, 63}, {29, 29, 14}, {31, 27, 64}, {31, 29, 65}, {31, 31, 15},
    {71, 27, 260}, {71, 29, 261}, {71, 31, 262}, {71, 71, 35}, {73, 27, 280}, {73, 29, 281}, {73, 31, 282}, {73, 71, 300},
    {73, 73, 36}, {75, 27, 301}, {75, 29, 302}, {75, 31, 303}, {75, 71, 321}, {75, 73, 322}, {75, 75, 37}, {77, 27, 323},
    {77, 29, 324}, {77, 31, 325}, {77, 71, 343}, {77, 73, 344}, {77, 75, 345}, {77, 77, 38}, {79, 27, 346}, {79, 29, 347},
    {79, 31, 348}, {79, 71, 366}, {79, 73, 367}, {79, 75, 368}, {79, 77, 369}, {79, 79, 39}, {20, 20, 10}, {22, 20, 60},
    {22, 22, 11}, {24, 20, 61}, {24, 22, 62}, {24, 24, 12}, {26, 26, 13}, {28, 26, 63}, {28, 28, 14}, {30, 26, 64},
    {30, 28, 65}, {30, 30, 15}, {13, 1, 46}, {13, 3, 47}, {13, 5, 48}, {13, 13, 6}, {15, 1, 49}, {15, 3, 50},
    {15, 5, 51}, {15, 13, 52}, {15, 15, 7}, {41, 13, 83}, {41, 15, 84}, {43, 13, 88}, {43, 15, 89}, {45, 13, 94},
    {45, 15, 95}, {47, 13, 101}, {47, 15, 102}, {49, 13, 109}, {49, 15, 110}, {17, 7, 53}, {17, 9, 54}, {17, 11, 55},
    {17, 17, 8}, {19, 7, 56}, {19, 9, 57}, {19, 11, 58}, {19, 17, 59}, {19, 19, 9}, {51, 17, 118}, {51, 19, 119},
    {53, 17, 128}, {53, 19, 129}, {55, 17, 139}, {55, 19, 140}, {57, 17, 151}, {57, 19, 152}, {59, 17, 164}, {59, 19, 165},
    {12, 0, 46}, {12, 2, 47}, {12, 4, 48}, {12, 12, 6}, {14, 0, 49}, {14, 2, 50}, {14, 4, 51}, {14, 12, 52},
    {14, 14, 7}, {16, 6, 53}, {16, 8, 54}, {16, 10, 55}, {16, 16, 8}, {18, 6, 56}, {18, 8, 57}, {18, 10, 58},
    {18, 16, 59}, {18, 18, 9}, {33, 21, 66}, {33, 23, 67}, {33, 25, 68}, {33, 33, 16}, {35, 21, 69}, {35, 23, 70},
    {35, 25, 71}, {35, 33, 72}, {35, 35, 17}, {61, 33, 178}, {61, 35, 179}, {63, 33, 193}, {63, 35, 194}, {65, 33, 209},
    {65, 35, 210}, {67, 33, 226}, {67, 35, 227}, {69, 33, 244}, {69, 35, 245}, {37, 27, 73}, {37, 29, 74}, {37, 31, 75},
    {37, 37, 18}, {39, 27, 76}, {39, 29, 77}, {39, 31, 78}, {39, 37, 79}, {39, 39, 19}, {71, 37, 263}, {71, 39, 264},
    {73, 37, 283}, {73, 39, 284}, {75, 37, 304}, {75, 39, 305}, {77, 37, 326}, {77, 39, 327}, {79, 37, 349}, {79, 39, 350},
    {32, 20, 66}, {32, 22, 67}, {32, 24, 68}, {32, 32, 16}, {34, 20, 69}, {34, 22, 70}, {34, 24, 71}, {34, 32, 72},
    {34, 34, 17}, {36, 26, 73}, {36, 28, 74}, {36, 30, 75}, {36, 36, 18}, {38, 26, 76}, {38, 28, 77}, {38, 30, 78},
    {38, 36, 79}, {38, 38, 19}};

static void mb_m0_a(MbSys *s) {
    const mbreal *J = s->j[0], *K = s->k[0];
    mbreal *a = s->a;
    memset(a, 0, sizeof(mbreal) * 370);
    a[20] += (J[240] * K[240] + J[241] * K[241] + J[242] * K[242]) + (J[243] * K[243] + J[244] * K[244] + J[245] * K[245]);
    a[90] += (J[252] * K[240] + J[253] * K[241] + J[254] * K[242]) + (J[255] * K[243] + J[256] * K[244] + J[257] * K[245]);
    a[21] += (J[252] * K[252] + J[253] * K[253] + J[254] * K[254]) + (J[255] * K[255] + J[256] * K[256] + J[257] * K[257]);
    a[96] += (J[264] * K[240] + J[265] * K[241] + J[266] * K[242]) + (J[267] * K[243] + J[268] * K[244] + J[269] * K[245]);
    a[97] += (J[264] * K[252] + J[265] * K[253] + J[266] * K[254]) + (J[267] * K[255] + J[268] * K[256] + J[269] * K[257]);
    a[22] += (J[264] * K[264] + J[265] * K[265] + J[266] * K[266]) + (J[267] * K[267] + J[268] * K[268] + J[269] * K[269]);
    a[103] += (J[276] * K[240] + J[277] * K[241] + J[278] * K[242]) + (J[279] * K[243] + J[280] * K[244] + J[281] * K[245]);
    a[104] += (J[276] * K[252] + J[277] * K[253] + J[278] * K[254]) + (J[279] * K[255] + J[280] * K[256] + J[281] * K[257]);
    a[105] += (J[276] * K[264] + J[277] * K[265] + J[278] * K[266]) + (J[279] * K[267] + J[280] * K[268] + J[281] * K[269]);
    a[23] += (J[276] * K[276] + J[277] * K[277] + J[278] * K[278]) + (J[279] * K[279] + J[280] * K[280] + J[281] * K[281]);
    a[111] += (J[288] * K[240] + J[289] * K[241] + J[290] * K[242]) + (J[291] * K[243] + J[292] * K[244] + J[293] * K[245]);
    a[112] += (J[288] * K[252] + J[289] * K[253] + J[290] * K[254]) + (J[291] * K[255] + J[292] * K[256] + J[293] * K[257]);
    a[113] += (J[288] * K[264] + J[289] * K[265] + J[290] * K[266]) + (J[291] * K[267] + J[292] * K[268] + J[293] * K[269]);
    a[114] += (J[288] * K[276] + J[289] * K[277] + J[290] * K[278]) + (J[291] * K[279] + J[292] * K[280] + J[293] * K[281]);
    a[24] += (J[288] * K[288] + J[289] * K[289] + J[290] * K[290]) + (J[291] * K[291] + J[292] * K[292] + J[293] * K[293]);
    a[120] += (J[300] * K[240] + J[301] * K[241] + J[302] * K[242]) + (J[303] * K[243] + J[304] * K[244] + J[305] * K[245]);
    a[121] += (J[300] * K[252] + J[301] * K[253] + J[302] * K[254]) + (J[303] * K[255] + J[304] * K[256] + J[305] * K[257]);
    a[122] += (J[300] * K[264] + J[301] * K[265] + J[302] * K[266]) + (J[303] * K[267] + J[304] * K[268] + J[305] * K[269]);
    a[123] += (J[300] * K[276] + J[301] * K[277] + J[302] * K[278]) + (J[303] * K[279] + J[304] * K[280] + J[305] * K[281]);
    a[124] += (J[300] * K[288] + J[301] * K[289] + J[302] * K[290]) + (J[303] * K[291] + J[304] * K[292] + J[305] * K[293]);
    a[25] += (J[300] * K[300] + J[301] * K[301] + J[302] * K[302]) + (J[303] * K[303] + J[304] * K[304] + J[305] * K[305]);
    a[130] += (J[312] * K[240] + J[313] * K[241] + J[314] * K[242]) + (J[315] * K[243] + J[316] * K[244] + J[317] * K[245]);
    a[131] += (J[312] * K[252] + J[313] * K[253] + J[314] * K[254]) + (J[315] * K[255] + J[316] * K[256] + J[317] * K[257]);
    a[132] += (J[312] * K[264] + J[313] * K[265] + J[314] * K[266]) + (J[315] * K[267] + J[316] * K[268] + J[317] * K[269]);
    a[133] += (J[312] * K[276] + J[313] * K[277] + J[314] * K[278]) + (J[315] * K[279] + J[316] * K[280] + J[317] * K[281]);
    a[134] += (J[312] * K[288] + J[313] * K[289] + J[314] * K[290]) + (J[315] * K[291] + J[316] * K[292] + J[317] * K[293]);
    a[135] += (J[312] * K[300] + J[313] * K[301] + J[314] * K[302]) + (J[315] * K[303] + J[316] * K[304] + J[317] * K[305]);
    a[26] += (J[312] * K[312] + J[313] * K[313] + J[314] * K[314]) + (J[315] * K[315] + J[316] * K[316] + J[317] * K[317]);
    a[141] += (J[324] * K[240] + J[325] * K[241] + J[326] * K[242]) + (J[327] * K[243] + J[328] * K[244] + J[329] * K[245]);
    a[142] += (J[324] * K[252] + J[325] * K[253] + J[326] * K[254]) + (J[327] * K[255] + J[328] * K[256] + J[329] * K[257]);
    a[143] += (J[324] * K[264] + J[325] * K[265] + J[326] * K[266]) + (J[327] * K[267] + J[328] * K[268] + J[329] * K[269]);
    a[144] += (J[324] * K[276] + J[325] * K[277] + J[326] * K[278]) + (J[327] * K[279] + J[328] * K[280] + J[329] * K[281]);
    a[145] += (J[324] * K[288] + J[325] * K[289] + J[326] * K[290]) + (J[327] * K[291] + J[328] * K[292] + J[329] * K[293]);
    a[146] += (J[324] * K[300] + J[325] * K[301] + J[326] * K[302]) + (J[327] * K[303] + J[328] * K[304] + J[329] * K[305]);
    a[147] += (J[324] * K[312] + J[325] * K[313] + J[326] * K[314]) + (J[327] * K[315] + J[328] * K[316] + J[329] * K[317]);
    a[27] += (J[324] * K[324] + J[325] * K[325] + J[326] * K[326]) + (J[327] * K[327] + J[328] * K[328] + J[329] * K[329]);
    a[153] += (J[336] * K[240] + J[337] * K[241] + J[338] * K[242]) + (J[339] * K[243] + J[340] * K[244] + J[341] * K[245]);
    a[154] += (J[336] * K[252] + J[337] * K[253] + J[338] * K[254]) + (J[339] * K[255] + J[340] * K[256] + J[341] * K[257]);
    a[155] += (J[336] * K[264] + J[337] * K[265] + J[338] * K[266]) + (J[339] * K[267] + J[340] * K[268] + J[341] * K[269]);
    a[156] += (J[336] * K[276] + J[337] * K[277] + J[338] * K[278]) + (J[339] * K[279] + J[340] * K[280] + J[341] * K[281]);
    a[157] += (J[336] * K[288] + J[337] * K[289] + J[338] * K[290]) + (J[339] * K[291] + J[340] * K[292] + J[341] * K[293]);
    a[158] += (J[336] * K[300] + J[337] * K[301] + J[338] * K[302]) + (J[339] * K[303] + J[340] * K[304] + J[341] * K[305]);
    a[159] += (J[336] * K[312] + J[337] * K[313] + J[338] * K[314]) + (J[339] * K[315] + J[340] * K[316] + J[341] * K[317]);
    a[160] += (J[336] * K[324] + J[337] * K[325] + J[338] * K[326]) + (J[339] * K[327] + J[340] * K[328] + J[341] * K[329]);
    a[28] += (J[336] * K[336] + J[337] * K[337] + J[338] * K[338]) + (J[339] * K[339] + J[340] * K[340] + J[341] * K[341]);
    a[166] += (J[348] * K[240] + J[349] * K[241] + J[350] * K[242]) + (J[351] * K[243] + J[352] * K[244] + J[353] * K[245]);
    a[167] += (J[348] * K[252] + J[349] * K[253] + J[350] * K[254]) + (J[351] * K[255] + J[352] * K[256] + J[353] * K[257]);
    a[168] += (J[348] * K[264] + J[349] * K[265] + J[350] * K[266]) + (J[351] * K[267] + J[352] * K[268] + J[353] * K[269]);
    a[169] += (J[348] * K[276] + J[349] * K[277] + J[350] * K[278]) + (J[351] * K[279] + J[352] * K[280] + J[353] * K[281]);
    a[170] += (J[348] * K[288] + J[349] * K[289] + J[350] * K[290]) + (J[351] * K[291] + J[352] * K[292] + J[353] * K[293]);
    a[171] += (J[348] * K[300] + J[349] * K[301] + J[350] * K[302]) + (J[351] * K[303] + J[352] * K[304] + J[353] * K[305]);
    a[172] += (J[348] * K[312] + J[349] * K[313] + J[350] * K[314]) + (J[351] * K[315] + J[352] * K[316] + J[353] * K[317]);
    a[173] += (J[348] * K[324] + J[349] * K[325] + J[350] * K[326]) + (J[351] * K[327] + J[352] * K[328] + J[353] * K[329]);
    a[174] += (J[348] * K[336] + J[349] * K[337] + J[350] * K[338]) + (J[351] * K[339] + J[352] * K[340] + J[353] * K[341]);
    a[29] += (J[348] * K[348] + J[349] * K[349] + J[350] * K[350]) + (J[351] * K[351] + J[352] * K[352] + J[353] * K[353]);
    a[180] += (J[360] * K[240] + J[361] * K[241] + J[362] * K[242]) + (J[363] * K[243] + J[364] * K[244] + J[365] * K[245]);
    a[181] += (J[360] * K[252] + J[361] * K[253] + J[362] * K[254]) + (J[363] * K[255] + J[364] * K[256] + J[365] * K[257]);
    a[182] += (J[360] * K[264] + J[361] * K[265] + J[362] * K[266]) + (J[363] * K[267] + J[364] * K[268] + J[365] * K[269]);
    a[183] += (J[360] * K[276] + J[361] * K[277] + J[362] * K[278]) + (J[363] * K[279] + J[364] * K[280] + J[365] * K[281]);
    a[184] += (J[360] * K[288] + J[361] * K[289] + J[362] * K[290]) + (J[363] * K[291] + J[364] * K[292] + J[365] * K[293]);
    a[185] += (J[360] * K[300] + J[361] * K[301] + J[362] * K[302]) + (J[363] * K[303] + J[364] * K[304] + J[365] * K[305]);
    a[186] += (J[360] * K[312] + J[361] * K[313] + J[362] * K[314]) + (J[363] * K[315] + J[364] * K[316] + J[365] * K[317]);
    a[187] += (J[360] * K[324] + J[361] * K[325] + J[362] * K[326]) + (J[363] * K[327] + J[364] * K[328] + J[365] * K[329]);
    a[188] += (J[360] * K[336] + J[361] * K[337] + J[362] * K[338]) + (J[363] * K[339] + J[364] * K[340] + J[365] * K[341]);
    a[189] += (J[360] * K[348] + J[361] * K[349] + J[362] * K[350]) + (J[363] * K[351] + J[364] * K[352] + J[365] * K[353]);
    a[30] += (J[360] * K[360] + J[361] * K[361] + J[362] * K[362]) + (J[363] * K[363] + J[364] * K[364] + J[365] * K[365]);
    a[195] += (J[372] * K[240] + J[373] * K[241] + J[374] * K[242]) + (J[375] * K[243] + J[376] * K[244] + J[377] * K[245]);
    a[196] += (J[372] * K[252] + J[373] * K[253] + J[374] * K[254]) + (J[375] * K[255] + J[376] * K[256] + J[377] * K[257]);
    a[197] += (J[372] * K[264] + J[373] * K[265] + J[374] * K[266]) + (J[375] * K[267] + J[376] * K[268] + J[377] * K[269]);
    a[198] += (J[372] * K[276] + J[373] * K[277] + J[374] * K[278]) + (J[375] * K[279] + J[376] * K[280] + J[377] * K[281]);
    a[199] += (J[372] * K[288] + J[373] * K[289] + J[374] * K[290]) + (J[375] * K[291] + J[376] * K[292] + J[377] * K[293]);
    a[200] += (J[372] * K[300] + J[373] * K[301] + J[374] * K[302]) + (J[375] * K[303] + J[376] * K[304] + J[377] * K[305]);
    a[201] += (J[372] * K[312] + J[373] * K[313] + J[374] * K[314]) + (J[375] * K[315] + J[376] * K[316] + J[377] * K[317]);
    a[202] += (J[372] * K[324] + J[373] * K[325] + J[374] * K[326]) + (J[375] * K[327] + J[376] * K[328] + J[377] * K[329]);
    a[203] += (J[372] * K[336] + J[373] * K[337] + J[374] * K[338]) + (J[375] * K[339] + J[376] * K[340] + J[377] * K[341]);
    a[204] += (J[372] * K[348] + J[373] * K[349] + J[374] * K[350]) + (J[375] * K[351] + J[376] * K[352] + J[377] * K[353]);
    a[205] += (J[372] * K[360] + J[373] * K[361] + J[374] * K[362]) + (J[375] * K[363] + J[376] * K[364] + J[377] * K[365]);
    a[31] += (J[372] * K[372] + J[373] * K[373] + J[374] * K[374]) + (J[375] * K[375] + J[376] * K[376] + J[377] * K[377]);
    a[211] += (J[384] * K[240] + J[385] * K[241] + J[386] * K[242]) + (J[387] * K[243] + J[388] * K[244] + J[389] * K[245]);
    a[212] += (J[384] * K[252] + J[385] * K[253] + J[386] * K[254]) + (J[387] * K[255] + J[388] * K[256] + J[389] * K[257]);
    a[213] += (J[384] * K[264] + J[385] * K[265] + J[386] * K[266]) + (J[387] * K[267] + J[388] * K[268] + J[389] * K[269]);
    a[214] += (J[384] * K[276] + J[385] * K[277] + J[386] * K[278]) + (J[387] * K[279] + J[388] * K[280] + J[389] * K[281]);
    a[215] += (J[384] * K[288] + J[385] * K[289] + J[386] * K[290]) + (J[387] * K[291] + J[388] * K[292] + J[389] * K[293]);
    a[216] += (J[384] * K[300] + J[385] * K[301] + J[386] * K[302]) + (J[387] * K[303] + J[388] * K[304] + J[389] * K[305]);
    a[217] += (J[384] * K[312] + J[385] * K[313] + J[386] * K[314]) + (J[387] * K[315] + J[388] * K[316] + J[389] * K[317]);
    a[218] += (J[384] * K[324] + J[385] * K[325] + J[386] * K[326]) + (J[387] * K[327] + J[388] * K[328] + J[389] * K[329]);
    a[219] += (J[384] * K[336] + J[385] * K[337] + J[386] * K[338]) + (J[387] * K[339] + J[388] * K[340] + J[389] * K[341]);
    a[220] += (J[384] * K[348] + J[385] * K[349] + J[386] * K[350]) + (J[387] * K[351] + J[388] * K[352] + J[389] * K[353]);
    a[221] += (J[384] * K[360] + J[385] * K[361] + J[386] * K[362]) + (J[387] * K[363] + J[388] * K[364] + J[389] * K[365]);
    a[222] += (J[384] * K[372] + J[385] * K[373] + J[386] * K[374]) + (J[387] * K[375] + J[388] * K[376] + J[389] * K[377]);
    a[32] += (J[384] * K[384] + J[385] * K[385] + J[386] * K[386]) + (J[387] * K[387] + J[388] * K[388] + J[389] * K[389]);
    a[228] += (J[396] * K[240] + J[397] * K[241] + J[398] * K[242]) + (J[399] * K[243] + J[400] * K[244] + J[401] * K[245]);
    a[229] += (J[396] * K[252] + J[397] * K[253] + J[398] * K[254]) + (J[399] * K[255] + J[400] * K[256] + J[401] * K[257]);
    a[230] += (J[396] * K[264] + J[397] * K[265] + J[398] * K[266]) + (J[399] * K[267] + J[400] * K[268] + J[401] * K[269]);
    a[231] += (J[396] * K[276] + J[397] * K[277] + J[398] * K[278]) + (J[399] * K[279] + J[400] * K[280] + J[401] * K[281]);
    a[232] += (J[396] * K[288] + J[397] * K[289] + J[398] * K[290]) + (J[399] * K[291] + J[400] * K[292] + J[401] * K[293]);
    a[233] += (J[396] * K[300] + J[397] * K[301] + J[398] * K[302]) + (J[399] * K[303] + J[400] * K[304] + J[401] * K[305]);
    a[234] += (J[396] * K[312] + J[397] * K[313] + J[398] * K[314]) + (J[399] * K[315] + J[400] * K[316] + J[401] * K[317]);
    a[235] += (J[396] * K[324] + J[397] * K[325] + J[398] * K[326]) + (J[399] * K[327] + J[400] * K[328] + J[401] * K[329]);
    a[236] += (J[396] * K[336] + J[397] * K[337] + J[398] * K[338]) + (J[399] * K[339] + J[400] * K[340] + J[401] * K[341]);
    a[237] += (J[396] * K[348] + J[397] * K[349] + J[398] * K[350]) + (J[399] * K[351] + J[400] * K[352] + J[401] * K[353]);
    a[238] += (J[396] * K[360] + J[397] * K[361] + J[398] * K[362]) + (J[399] * K[363] + J[400] * K[364] + J[401] * K[365]);
    a[239] += (J[396] * K[372] + J[397] * K[373] + J[398] * K[374]) + (J[399] * K[375] + J[400] * K[376] + J[401] * K[377]);
    a[240] += (J[396] * K[384] + J[397] * K[385] + J[398] * K[386]) + (J[399] * K[387] + J[400] * K[388] + J[401] * K[389]);
    a[33] += (J[396] * K[396] + J[397] * K[397] + J[398] * K[398]) + (J[399] * K[399] + J[400] * K[400] + J[401] * K[401]);
    a[246] += (J[408] * K[240] + J[409] * K[241] + J[410] * K[242]) + (J[411] * K[243] + J[412] * K[244] + J[413] * K[245]);
    a[247] += (J[408] * K[252] + J[409] * K[253] + J[410] * K[254]) + (J[411] * K[255] + J[412] * K[256] + J[413] * K[257]);
    a[248] += (J[408] * K[264] + J[409] * K[265] + J[410] * K[266]) + (J[411] * K[267] + J[412] * K[268] + J[413] * K[269]);
    a[249] += (J[408] * K[276] + J[409] * K[277] + J[410] * K[278]) + (J[411] * K[279] + J[412] * K[280] + J[413] * K[281]);
    a[250] += (J[408] * K[288] + J[409] * K[289] + J[410] * K[290]) + (J[411] * K[291] + J[412] * K[292] + J[413] * K[293]);
    a[251] += (J[408] * K[300] + J[409] * K[301] + J[410] * K[302]) + (J[411] * K[303] + J[412] * K[304] + J[413] * K[305]);
    a[252] += (J[408] * K[312] + J[409] * K[313] + J[410] * K[314]) + (J[411] * K[315] + J[412] * K[316] + J[413] * K[317]);
    a[253] += (J[408] * K[324] + J[409] * K[325] + J[410] * K[326]) + (J[411] * K[327] + J[412] * K[328] + J[413] * K[329]);
    a[254] += (J[408] * K[336] + J[409] * K[337] + J[410] * K[338]) + (J[411] * K[339] + J[412] * K[340] + J[413] * K[341]);
    a[255] += (J[408] * K[348] + J[409] * K[349] + J[410] * K[350]) + (J[411] * K[351] + J[412] * K[352] + J[413] * K[353]);
    a[256] += (J[408] * K[360] + J[409] * K[361] + J[410] * K[362]) + (J[411] * K[363] + J[412] * K[364] + J[413] * K[365]);
    a[257] += (J[408] * K[372] + J[409] * K[373] + J[410] * K[374]) + (J[411] * K[375] + J[412] * K[376] + J[413] * K[377]);
    a[258] += (J[408] * K[384] + J[409] * K[385] + J[410] * K[386]) + (J[411] * K[387] + J[412] * K[388] + J[413] * K[389]);
    a[259] += (J[408] * K[396] + J[409] * K[397] + J[410] * K[398]) + (J[411] * K[399] + J[412] * K[400] + J[413] * K[401]);
    a[34] += (J[408] * K[408] + J[409] * K[409] + J[410] * K[410]) + (J[411] * K[411] + J[412] * K[412] + J[413] * K[413]);
    a[265] += (J[420] * K[240] + J[421] * K[241] + J[422] * K[242]) + (J[423] * K[243] + J[424] * K[244] + J[425] * K[245]);
    a[266] += (J[420] * K[252] + J[421] * K[253] + J[422] * K[254]) + (J[423] * K[255] + J[424] * K[256] + J[425] * K[257]);
    a[267] += (J[420] * K[264] + J[421] * K[265] + J[422] * K[266]) + (J[423] * K[267] + J[424] * K[268] + J[425] * K[269]);
    a[268] += (J[420] * K[276] + J[421] * K[277] + J[422] * K[278]) + (J[423] * K[279] + J[424] * K[280] + J[425] * K[281]);
    a[269] += (J[420] * K[288] + J[421] * K[289] + J[422] * K[290]) + (J[423] * K[291] + J[424] * K[292] + J[425] * K[293]);
    a[270] += (J[420] * K[300] + J[421] * K[301] + J[422] * K[302]) + (J[423] * K[303] + J[424] * K[304] + J[425] * K[305]);
    a[271] += (J[420] * K[312] + J[421] * K[313] + J[422] * K[314]) + (J[423] * K[315] + J[424] * K[316] + J[425] * K[317]);
    a[272] += (J[420] * K[324] + J[421] * K[325] + J[422] * K[326]) + (J[423] * K[327] + J[424] * K[328] + J[425] * K[329]);
    a[273] += (J[420] * K[336] + J[421] * K[337] + J[422] * K[338]) + (J[423] * K[339] + J[424] * K[340] + J[425] * K[341]);
    a[274] += (J[420] * K[348] + J[421] * K[349] + J[422] * K[350]) + (J[423] * K[351] + J[424] * K[352] + J[425] * K[353]);
    a[275] += (J[420] * K[360] + J[421] * K[361] + J[422] * K[362]) + (J[423] * K[363] + J[424] * K[364] + J[425] * K[365]);
    a[276] += (J[420] * K[372] + J[421] * K[373] + J[422] * K[374]) + (J[423] * K[375] + J[424] * K[376] + J[425] * K[377]);
    a[277] += (J[420] * K[384] + J[421] * K[385] + J[422] * K[386]) + (J[423] * K[387] + J[424] * K[388] + J[425] * K[389]);
    a[278] += (J[420] * K[396] + J[421] * K[397] + J[422] * K[398]) + (J[423] * K[399] + J[424] * K[400] + J[425] * K[401]);
    a[279] += (J[420] * K[408] + J[421] * K[409] + J[422] * K[410]) + (J[423] * K[411] + J[424] * K[412] + J[425] * K[413]);
    a[35] += (J[420] * K[420] + J[421] * K[421] + J[422] * K[422]) + (J[423] * K[423] + J[424] * K[424] + J[425] * K[425]);
    a[285] += (J[432] * K[240] + J[433] * K[241] + J[434] * K[242]) + (J[435] * K[243] + J[436] * K[244] + J[437] * K[245]);
    a[286] += (J[432] * K[252] + J[433] * K[253] + J[434] * K[254]) + (J[435] * K[255] + J[436] * K[256] + J[437] * K[257]);
    a[287] += (J[432] * K[264] + J[433] * K[265] + J[434] * K[266]) + (J[435] * K[267] + J[436] * K[268] + J[437] * K[269]);
    a[288] += (J[432] * K[276] + J[433] * K[277] + J[434] * K[278]) + (J[435] * K[279] + J[436] * K[280] + J[437] * K[281]);
    a[289] += (J[432] * K[288] + J[433] * K[289] + J[434] * K[290]) + (J[435] * K[291] + J[436] * K[292] + J[437] * K[293]);
    a[290] += (J[432] * K[300] + J[433] * K[301] + J[434] * K[302]) + (J[435] * K[303] + J[436] * K[304] + J[437] * K[305]);
    a[291] += (J[432] * K[312] + J[433] * K[313] + J[434] * K[314]) + (J[435] * K[315] + J[436] * K[316] + J[437] * K[317]);
    a[292] += (J[432] * K[324] + J[433] * K[325] + J[434] * K[326]) + (J[435] * K[327] + J[436] * K[328] + J[437] * K[329]);
    a[293] += (J[432] * K[336] + J[433] * K[337] + J[434] * K[338]) + (J[435] * K[339] + J[436] * K[340] + J[437] * K[341]);
    a[294] += (J[432] * K[348] + J[433] * K[349] + J[434] * K[350]) + (J[435] * K[351] + J[436] * K[352] + J[437] * K[353]);
    a[295] += (J[432] * K[360] + J[433] * K[361] + J[434] * K[362]) + (J[435] * K[363] + J[436] * K[364] + J[437] * K[365]);
    a[296] += (J[432] * K[372] + J[433] * K[373] + J[434] * K[374]) + (J[435] * K[375] + J[436] * K[376] + J[437] * K[377]);
    a[297] += (J[432] * K[384] + J[433] * K[385] + J[434] * K[386]) + (J[435] * K[387] + J[436] * K[388] + J[437] * K[389]);
    a[298] += (J[432] * K[396] + J[433] * K[397] + J[434] * K[398]) + (J[435] * K[399] + J[436] * K[400] + J[437] * K[401]);
    a[299] += (J[432] * K[408] + J[433] * K[409] + J[434] * K[410]) + (J[435] * K[411] + J[436] * K[412] + J[437] * K[413]);
    a[300] += (J[432] * K[420] + J[433] * K[421] + J[434] * K[422]) + (J[435] * K[423] + J[436] * K[424] + J[437] * K[425]);
    a[36] += (J[432] * K[432] + J[433] * K[433] + J[434] * K[434]) + (J[435] * K[435] + J[436] * K[436] + J[437] * K[437]);
    a[306] += (J[444] * K[240] + J[445] * K[241] + J[446] * K[242]) + (J[447] * K[243] + J[448] * K[244] + J[449] * K[245]);
    a[307] += (J[444] * K[252] + J[445] * K[253] + J[446] * K[254]) + (J[447] * K[255] + J[448] * K[256] + J[449] * K[257]);
    a[308] += (J[444] * K[264] + J[445] * K[265] + J[446] * K[266]) + (J[447] * K[267] + J[448] * K[268] + J[449] * K[269]);
    a[309] += (J[444] * K[276] + J[445] * K[277] + J[446] * K[278]) + (J[447] * K[279] + J[448] * K[280] + J[449] * K[281]);
    a[310] += (J[444] * K[288] + J[445] * K[289] + J[446] * K[290]) + (J[447] * K[291] + J[448] * K[292] + J[449] * K[293]);
    a[311] += (J[444] * K[300] + J[445] * K[301] + J[446] * K[302]) + (J[447] * K[303] + J[448] * K[304] + J[449] * K[305]);
    a[312] += (J[444] * K[312] + J[445] * K[313] + J[446] * K[314]) + (J[447] * K[315] + J[448] * K[316] + J[449] * K[317]);
    a[313] += (J[444] * K[324] + J[445] * K[325] + J[446] * K[326]) + (J[447] * K[327] + J[448] * K[328] + J[449] * K[329]);
    a[314] += (J[444] * K[336] + J[445] * K[337] + J[446] * K[338]) + (J[447] * K[339] + J[448] * K[340] + J[449] * K[341]);
    a[315] += (J[444] * K[348] + J[445] * K[349] + J[446] * K[350]) + (J[447] * K[351] + J[448] * K[352] + J[449] * K[353]);
    a[316] += (J[444] * K[360] + J[445] * K[361] + J[446] * K[362]) + (J[447] * K[363] + J[448] * K[364] + J[449] * K[365]);
    a[317] += (J[444] * K[372] + J[445] * K[373] + J[446] * K[374]) + (J[447] * K[375] + J[448] * K[376] + J[449] * K[377]);
    a[318] += (J[444] * K[384] + J[445] * K[385] + J[446] * K[386]) + (J[447] * K[387] + J[448] * K[388] + J[449] * K[389]);
    a[319] += (J[444] * K[396] + J[445] * K[397] + J[446] * K[398]) + (J[447] * K[399] + J[448] * K[400] + J[449] * K[401]);
    a[320] += (J[444] * K[408] + J[445] * K[409] + J[446] * K[410]) + (J[447] * K[411] + J[448] * K[412] + J[449] * K[413]);
    a[321] += (J[444] * K[420] + J[445] * K[421] + J[446] * K[422]) + (J[447] * K[423] + J[448] * K[424] + J[449] * K[425]);
    a[322] += (J[444] * K[432] + J[445] * K[433] + J[446] * K[434]) + (J[447] * K[435] + J[448] * K[436] + J[449] * K[437]);
    a[37] += (J[444] * K[444] + J[445] * K[445] + J[446] * K[446]) + (J[447] * K[447] + J[448] * K[448] + J[449] * K[449]);
    a[328] += (J[456] * K[240] + J[457] * K[241] + J[458] * K[242]) + (J[459] * K[243] + J[460] * K[244] + J[461] * K[245]);
    a[329] += (J[456] * K[252] + J[457] * K[253] + J[458] * K[254]) + (J[459] * K[255] + J[460] * K[256] + J[461] * K[257]);
    a[330] += (J[456] * K[264] + J[457] * K[265] + J[458] * K[266]) + (J[459] * K[267] + J[460] * K[268] + J[461] * K[269]);
    a[331] += (J[456] * K[276] + J[457] * K[277] + J[458] * K[278]) + (J[459] * K[279] + J[460] * K[280] + J[461] * K[281]);
    a[332] += (J[456] * K[288] + J[457] * K[289] + J[458] * K[290]) + (J[459] * K[291] + J[460] * K[292] + J[461] * K[293]);
    a[333] += (J[456] * K[300] + J[457] * K[301] + J[458] * K[302]) + (J[459] * K[303] + J[460] * K[304] + J[461] * K[305]);
    a[334] += (J[456] * K[312] + J[457] * K[313] + J[458] * K[314]) + (J[459] * K[315] + J[460] * K[316] + J[461] * K[317]);
    a[335] += (J[456] * K[324] + J[457] * K[325] + J[458] * K[326]) + (J[459] * K[327] + J[460] * K[328] + J[461] * K[329]);
    a[336] += (J[456] * K[336] + J[457] * K[337] + J[458] * K[338]) + (J[459] * K[339] + J[460] * K[340] + J[461] * K[341]);
    a[337] += (J[456] * K[348] + J[457] * K[349] + J[458] * K[350]) + (J[459] * K[351] + J[460] * K[352] + J[461] * K[353]);
    a[338] += (J[456] * K[360] + J[457] * K[361] + J[458] * K[362]) + (J[459] * K[363] + J[460] * K[364] + J[461] * K[365]);
    a[339] += (J[456] * K[372] + J[457] * K[373] + J[458] * K[374]) + (J[459] * K[375] + J[460] * K[376] + J[461] * K[377]);
    a[340] += (J[456] * K[384] + J[457] * K[385] + J[458] * K[386]) + (J[459] * K[387] + J[460] * K[388] + J[461] * K[389]);
    a[341] += (J[456] * K[396] + J[457] * K[397] + J[458] * K[398]) + (J[459] * K[399] + J[460] * K[400] + J[461] * K[401]);
    a[342] += (J[456] * K[408] + J[457] * K[409] + J[458] * K[410]) + (J[459] * K[411] + J[460] * K[412] + J[461] * K[413]);
    a[343] += (J[456] * K[420] + J[457] * K[421] + J[458] * K[422]) + (J[459] * K[423] + J[460] * K[424] + J[461] * K[425]);
    a[344] += (J[456] * K[432] + J[457] * K[433] + J[458] * K[434]) + (J[459] * K[435] + J[460] * K[436] + J[461] * K[437]);
    a[345] += (J[456] * K[444] + J[457] * K[445] + J[458] * K[446]) + (J[459] * K[447] + J[460] * K[448] + J[461] * K[449]);
    a[38] += (J[456] * K[456] + J[457] * K[457] + J[458] * K[458]) + (J[459] * K[459] + J[460] * K[460] + J[461] * K[461]);
    a[351] += (J[468] * K[240] + J[469] * K[241] + J[470] * K[242]) + (J[471] * K[243] + J[472] * K[244] + J[473] * K[245]);
    a[352] += (J[468] * K[252] + J[469] * K[253] + J[470] * K[254]) + (J[471] * K[255] + J[472] * K[256] + J[473] * K[257]);
    a[353] += (J[468] * K[264] + J[469] * K[265] + J[470] * K[266]) + (J[471] * K[267] + J[472] * K[268] + J[473] * K[269]);
    a[354] += (J[468] * K[276] + J[469] * K[277] + J[470] * K[278]) + (J[471] * K[279] + J[472] * K[280] + J[473] * K[281]);
    a[355] += (J[468] * K[288] + J[469] * K[289] + J[470] * K[290]) + (J[471] * K[291] + J[472] * K[292] + J[473] * K[293]);
    a[356] += (J[468] * K[300] + J[469] * K[301] + J[470] * K[302]) + (J[471] * K[303] + J[472] * K[304] + J[473] * K[305]);
    a[357] += (J[468] * K[312] + J[469] * K[313] + J[470] * K[314]) + (J[471] * K[315] + J[472] * K[316] + J[473] * K[317]);
    a[358] += (J[468] * K[324] + J[469] * K[325] + J[470] * K[326]) + (J[471] * K[327] + J[472] * K[328] + J[473] * K[329]);
    a[359] += (J[468] * K[336] + J[469] * K[337] + J[470] * K[338]) + (J[471] * K[339] + J[472] * K[340] + J[473] * K[341]);
    a[360] += (J[468] * K[348] + J[469] * K[349] + J[470] * K[350]) + (J[471] * K[351] + J[472] * K[352] + J[473] * K[353]);
    a[361] += (J[468] * K[360] + J[469] * K[361] + J[470] * K[362]) + (J[471] * K[363] + J[472] * K[364] + J[473] * K[365]);
    a[362] += (J[468] * K[372] + J[469] * K[373] + J[470] * K[374]) + (J[471] * K[375] + J[472] * K[376] + J[473] * K[377]);
    a[363] += (J[468] * K[384] + J[469] * K[385] + J[470] * K[386]) + (J[471] * K[387] + J[472] * K[388] + J[473] * K[389]);
    a[364] += (J[468] * K[396] + J[469] * K[397] + J[470] * K[398]) + (J[471] * K[399] + J[472] * K[400] + J[473] * K[401]);
    a[365] += (J[468] * K[408] + J[469] * K[409] + J[470] * K[410]) + (J[471] * K[411] + J[472] * K[412] + J[473] * K[413]);
    a[366] += (J[468] * K[420] + J[469] * K[421] + J[470] * K[422]) + (J[471] * K[423] + J[472] * K[424] + J[473] * K[425]);
    a[367] += (J[468] * K[432] + J[469] * K[433] + J[470] * K[434]) + (J[471] * K[435] + J[472] * K[436] + J[473] * K[437]);
    a[368] += (J[468] * K[444] + J[469] * K[445] + J[470] * K[446]) + (J[471] * K[447] + J[472] * K[448] + J[473] * K[449]);
    a[369] += (J[468] * K[456] + J[469] * K[457] + J[470] * K[458]) + (J[471] * K[459] + J[472] * K[460] + J[473] * K[461]);
    a[39] += (J[468] * K[468] + J[469] * K[469] + J[470] * K[470]) + (J[471] * K[471] + J[472] * K[472] + J[473] * K[473]);
    a[0] += (J[6] * K[6] + J[7] * K[7] + J[8] * K[8]) + (J[9] * K[9] + J[10] * K[10] + J[11] * K[11]);
    a[40] += (J[18] * K[6] + J[19] * K[7] + J[20] * K[8]) + (J[21] * K[9] + J[22] * K[10] + J[23] * K[11]);
    a[1] += (J[18] * K[18] + J[19] * K[19] + J[20] * K[20]) + (J[21] * K[21] + J[22] * K[22] + J[23] * K[23]);
    a[41] += (J[30] * K[6] + J[31] * K[7] + J[32] * K[8]) + (J[33] * K[9] + J[34] * K[10] + J[35] * K[11]);
    a[42] += (J[30] * K[18] + J[31] * K[19] + J[32] * K[20]) + (J[33] * K[21] + J[34] * K[22] + J[35] * K[23]);
    a[2] += (J[30] * K[30] + J[31] * K[31] + J[32] * K[32]) + (J[33] * K[33] + J[34] * K[34] + J[35] * K[35]);
    a[80] += (J[246] * K[6] + J[247] * K[7] + J[248] * K[8]) + (J[249] * K[9] + J[250] * K[10] + J[251] * K[11]);
    a[81] += (J[246] * K[18] + J[247] * K[19] + J[248] * K[20]) + (J[249] * K[21] + J[250] * K[22] + J[251] * K[23]);
    a[82] += (J[246] * K[30] + J[247] * K[31] + J[248] * K[32]) + (J[249] * K[33] + J[250] * K[34] + J[251] * K[35]);
    a[20] += (J[246] * K[246] + J[247] * K[247] + J[248] * K[248]) + (J[249] * K[249] + J[250] * K[250] + J[251] * K[251]);
    a[85] += (J[258] * K[6] + J[259] * K[7] + J[260] * K[8]) + (J[261] * K[9] + J[262] * K[10] + J[263] * K[11]);
    a[86] += (J[258] * K[18] + J[259] * K[19] + J[260] * K[20]) + (J[261] * K[21] + J[262] * K[22] + J[263] * K[23]);
    a[87] += (J[258] * K[30] + J[259] * K[31] + J[260] * K[32]) + (J[261] * K[33] + J[262] * K[34] + J[263] * K[35]);
    a[90] += (J[258] * K[246] + J[259] * K[247] + J[260] * K[248]) + (J[261] * K[249] + J[262] * K[250] + J[263] * K[251]);
    a[21] += (J[258] * K[258] + J[259] * K[259] + J[260] * K[260]) + (J[261] * K[261] + J[262] * K[262] + J[263] * K[263]);
    a[91] += (J[270] * K[6] + J[271] * K[7] + J[272] * K[8]) + (J[273] * K[9] + J[274] * K[10] + J[275] * K[11]);
    a[92] += (J[270] * K[18] + J[271] * K[19] + J[272] * K[20]) + (J[273] * K[21] + J[274] * K[22] + J[275] * K[23]);
    a[93] += (J[270] * K[30] + J[271] * K[31] + J[272] * K[32]) + (J[273] * K[33] + J[274] * K[34] + J[275] * K[35]);
    a[96] += (J[270] * K[246] + J[271] * K[247] + J[272] * K[248]) + (J[273] * K[249] + J[274] * K[250] + J[275] * K[251]);
    a[97] += (J[270] * K[258] + J[271] * K[259] + J[272] * K[260]) + (J[273] * K[261] + J[274] * K[262] + J[275] * K[263]);
    a[22] += (J[270] * K[270] + J[271] * K[271] + J[272] * K[272]) + (J[273] * K[273] + J[274] * K[274] + J[275] * K[275]);
    a[98] += (J[282] * K[6] + J[283] * K[7] + J[284] * K[8]) + (J[285] * K[9] + J[286] * K[10] + J[287] * K[11]);
    a[99] += (J[282] * K[18] + J[283] * K[19] + J[284] * K[20]) + (J[285] * K[21] + J[286] * K[22] + J[287] * K[23]);
    a[100] += (J[282] * K[30] + J[283] * K[31] + J[284] * K[32]) + (J[285] * K[33] + J[286] * K[34] + J[287] * K[35]);
    a[103] += (J[282] * K[246] + J[283] * K[247] + J[284] * K[248]) + (J[285] * K[249] + J[286] * K[250] + J[287] * K[251]);
    a[104] += (J[282] * K[258] + J[283] * K[259] + J[284] * K[260]) + (J[285] * K[261] + J[286] * K[262] + J[287] * K[263]);
    a[105] += (J[282] * K[270] + J[283] * K[271] + J[284] * K[272]) + (J[285] * K[273] + J[286] * K[274] + J[287] * K[275]);
    a[23] += (J[282] * K[282] + J[283] * K[283] + J[284] * K[284]) + (J[285] * K[285] + J[286] * K[286] + J[287] * K[287]);
    a[106] += (J[294] * K[6] + J[295] * K[7] + J[296] * K[8]) + (J[297] * K[9] + J[298] * K[10] + J[299] * K[11]);
    a[107] += (J[294] * K[18] + J[295] * K[19] + J[296] * K[20]) + (J[297] * K[21] + J[298] * K[22] + J[299] * K[23]);
    a[108] += (J[294] * K[30] + J[295] * K[31] + J[296] * K[32]) + (J[297] * K[33] + J[298] * K[34] + J[299] * K[35]);
    a[111] += (J[294] * K[246] + J[295] * K[247] + J[296] * K[248]) + (J[297] * K[249] + J[298] * K[250] + J[299] * K[251]);
    a[112] += (J[294] * K[258] + J[295] * K[259] + J[296] * K[260]) + (J[297] * K[261] + J[298] * K[262] + J[299] * K[263]);
    a[113] += (J[294] * K[270] + J[295] * K[271] + J[296] * K[272]) + (J[297] * K[273] + J[298] * K[274] + J[299] * K[275]);
    a[114] += (J[294] * K[282] + J[295] * K[283] + J[296] * K[284]) + (J[297] * K[285] + J[298] * K[286] + J[299] * K[287]);
    a[24] += (J[294] * K[294] + J[295] * K[295] + J[296] * K[296]) + (J[297] * K[297] + J[298] * K[298] + J[299] * K[299]);
    a[3] += (J[42] * K[42] + J[43] * K[43] + J[44] * K[44]) + (J[45] * K[45] + J[46] * K[46] + J[47] * K[47]);
    a[43] += (J[54] * K[42] + J[55] * K[43] + J[56] * K[44]) + (J[57] * K[45] + J[58] * K[46] + J[59] * K[47]);
    a[4] += (J[54] * K[54] + J[55] * K[55] + J[56] * K[56]) + (J[57] * K[57] + J[58] * K[58] + J[59] * K[59]);
    a[44] += (J[66] * K[42] + J[67] * K[43] + J[68] * K[44]) + (J[69] * K[45] + J[70] * K[46] + J[71] * K[47]);
    a[45] += (J[66] * K[54] + J[67] * K[55] + J[68] * K[56]) + (J[69] * K[57] + J[70] * K[58] + J[71] * K[59]);
    a[5] += (J[66] * K[66] + J[67] * K[67] + J[68] * K[68]) + (J[69] * K[69] + J[70] * K[70] + J[71] * K[71]);
    a[115] += (J[306] * K[42] + J[307] * K[43] + J[308] * K[44]) + (J[309] * K[45] + J[310] * K[46] + J[311] * K[47]);
    a[116] += (J[306] * K[54] + J[307] * K[55] + J[308] * K[56]) + (J[309] * K[57] + J[310] * K[58] + J[311] * K[59]);
    a[117] += (J[306] * K[66] + J[307] * K[67] + J[308] * K[68]) + (J[309] * K[69] + J[310] * K[70] + J[311] * K[71]);
    a[25] += (J[306] * K[306] + J[307] * K[307] + J[308] * K[308]) + (J[309] * K[309] + J[310] * K[310] + J[311] * K[311]);
    a[125] += (J[318] * K[42] + J[319] * K[43] + J[320] * K[44]) + (J[321] * K[45] + J[322] * K[46] + J[323] * K[47]);
    a[126] += (J[318] * K[54] + J[319] * K[55] + J[320] * K[56]) + (J[321] * K[57] + J[322] * K[58] + J[323] * K[59]);
    a[127] += (J[318] * K[66] + J[319] * K[67] + J[320] * K[68]) + (J[321] * K[69] + J[322] * K[70] + J[323] * K[71]);
    a[135] += (J[318] * K[306] + J[319] * K[307] + J[320] * K[308]) + (J[321] * K[309] + J[322] * K[310] + J[323] * K[311]);
    a[26] += (J[318] * K[318] + J[319] * K[319] + J[320] * K[320]) + (J[321] * K[321] + J[322] * K[322] + J[323] * K[323]);
    a[136] += (J[330] * K[42] + J[331] * K[43] + J[332] * K[44]) + (J[333] * K[45] + J[334] * K[46] + J[335] * K[47]);
    a[137] += (J[330] * K[54] + J[331] * K[55] + J[332] * K[56]) + (J[333] * K[57] + J[334] * K[58] + J[335] * K[59]);
    a[138] += (J[330] * K[66] + J[331] * K[67] + J[332] * K[68]) + (J[333] * K[69] + J[334] * K[70] + J[335] * K[71]);
    a[146] += (J[330] * K[306] + J[331] * K[307] + J[332] * K[308]) + (J[333] * K[309] + J[334] * K[310] + J[335] * K[311]);
    a[147] += (J[330] * K[318] + J[331] * K[319] + J[332] * K[320]) + (J[333] * K[321] + J[334] * K[322] + J[335] * K[323]);
    a[27] += (J[330] * K[330] + J[331] * K[331] + J[332] * K[332]) + (J[333] * K[333] + J[334] * K[334] + J[335] * K[335]);
    a[148] += (J[342] * K[42] + J[343] * K[43] + J[344] * K[44]) + (J[345] * K[45] + J[346] * K[46] + J[347] * K[47]);
    a[149] += (J[342] * K[54] + J[343] * K[55] + J[344] * K[56]) + (J[345] * K[57] + J[346] * K[58] + J[347] * K[59]);
    a[150] += (J[342] * K[66] + J[343] * K[67] + J[344] * K[68]) + (J[345] * K[69] + J[346] * K[70] + J[347] * K[71]);
    a[158] += (J[342] * K[306] + J[343] * K[307] + J[344] * K[308]) + (J[345] * K[309] + J[346] * K[310] + J[347] * K[311]);
    a[159] += (J[342] * K[318] + J[343] * K[319] + J[344] * K[320]) + (J[345] * K[321] + J[346] * K[322] + J[347] * K[323]);
    a[160] += (J[342] * K[330] + J[343] * K[331] + J[344] * K[332]) + (J[345] * K[333] + J[346] * K[334] + J[347] * K[335]);
    a[28] += (J[342] * K[342] + J[343] * K[343] + J[344] * K[344]) + (J[345] * K[345] + J[346] * K[346] + J[347] * K[347]);
    a[161] += (J[354] * K[42] + J[355] * K[43] + J[356] * K[44]) + (J[357] * K[45] + J[358] * K[46] + J[359] * K[47]);
    a[162] += (J[354] * K[54] + J[355] * K[55] + J[356] * K[56]) + (J[357] * K[57] + J[358] * K[58] + J[359] * K[59]);
    a[163] += (J[354] * K[66] + J[355] * K[67] + J[356] * K[68]) + (J[357] * K[69] + J[358] * K[70] + J[359] * K[71]);
    a[171] += (J[354] * K[306] + J[355] * K[307] + J[356] * K[308]) + (J[357] * K[309] + J[358] * K[310] + J[359] * K[311]);
    a[172] += (J[354] * K[318] + J[355] * K[319] + J[356] * K[320]) + (J[357] * K[321] + J[358] * K[322] + J[359] * K[323]);
    a[173] += (J[354] * K[330] + J[355] * K[331] + J[356] * K[332]) + (J[357] * K[333] + J[358] * K[334] + J[359] * K[335]);
    a[174] += (J[354] * K[342] + J[355] * K[343] + J[356] * K[344]) + (J[357] * K[345] + J[358] * K[346] + J[359] * K[347]);
    a[29] += (J[354] * K[354] + J[355] * K[355] + J[356] * K[356]) + (J[357] * K[357] + J[358] * K[358] + J[359] * K[359]);
    a[0] += (J[0] * K[0] + J[1] * K[1] + J[2] * K[2]) + (J[3] * K[3] + J[4] * K[4] + J[5] * K[5]);
    a[40] += (J[12] * K[0] + J[13] * K[1] + J[14] * K[2]) + (J[15] * K[3] + J[16] * K[4] + J[17] * K[5]);
    a[1] += (J[12] * K[12] + J[13] * K[13] + J[14] * K[14]) + (J[15] * K[15] + J[16] * K[16] + J[17] * K[17]);
    a[41] += (J[24] * K[0] + J[25] * K[1] + J[26] * K[2]) + (J[27] * K[3] + J[28] * K[4] + J[29] * K[5]);
    a[42] += (J[24] * K[12] + J[25] * K[13] + J[26] * K[14]) + (J[27] * K[15] + J[28] * K[16] + J[29] * K[17]);
    a[2] += (J[24] * K[24] + J[25] * K[25] + J[26] * K[26]) + (J[27] * K[27] + J[28] * K[28] + J[29] * K[29]);
    a[3] += (J[36] * K[36] + J[37] * K[37] + J[38] * K[38]) + (J[39] * K[39] + J[40] * K[40] + J[41] * K[41]);
    a[43] += (J[48] * K[36] + J[49] * K[37] + J[50] * K[38]) + (J[51] * K[39] + J[52] * K[40] + J[53] * K[41]);
    a[4] += (J[48] * K[48] + J[49] * K[49] + J[50] * K[50]) + (J[51] * K[51] + J[52] * K[52] + J[53] * K[53]);
    a[44] += (J[60] * K[36] + J[61] * K[37] + J[62] * K[38]) + (J[63] * K[39] + J[64] * K[40] + J[65] * K[41]);
    a[45] += (J[60] * K[48] + J[61] * K[49] + J[62] * K[50]) + (J[63] * K[51] + J[64] * K[52] + J[65] * K[53]);
    a[5] += (J[60] * K[60] + J[61] * K[61] + J[62] * K[62]) + (J[63] * K[63] + J[64] * K[64] + J[65] * K[65]);
    a[10] += (J[126] * K[126] + J[127] * K[127] + J[128] * K[128]) + (J[129] * K[129] + J[130] * K[130] + J[131] * K[131]);
    a[60] += (J[138] * K[126] + J[139] * K[127] + J[140] * K[128]) + (J[141] * K[129] + J[142] * K[130] + J[143] * K[131]);
    a[11] += (J[138] * K[138] + J[139] * K[139] + J[140] * K[140]) + (J[141] * K[141] + J[142] * K[142] + J[143] * K[143]);
    a[61] += (J[150] * K[126] + J[151] * K[127] + J[152] * K[128]) + (J[153] * K[129] + J[154] * K[130] + J[155] * K[131]);
    a[62] += (J[150] * K[138] + J[151] * K[139] + J[152] * K[140]) + (J[153] * K[141] + J[154] * K[142] + J[155] * K[143]);
    a[12] += (J[150] * K[150] + J[151] * K[151] + J[152] * K[152]) + (J[153] * K[153] + J[154] * K[154] + J[155] * K[155]);
    a[175] += (J[366] * K[126] + J[367] * K[127] + J[368] * K[128]) + (J[369] * K[129] + J[370] * K[130] + J[371] * K[131]);
    a[176] += (J[366] * K[138] + J[367] * K[139] + J[368] * K[140]) + (J[369] * K[141] + J[370] * K[142] + J[371] * K[143]);
    a[177] += (J[366] * K[150] + J[367] * K[151] + J[368] * K[152]) + (J[369] * K[153] + J[370] * K[154] + J[371] * K[155]);
    a[30] += (J[366] * K[366] + J[367] * K[367] + J[368] * K[368]) + (J[369] * K[369] + J[370] * K[370] + J[371] * K[371]);
    a[190] += (J[378] * K[126] + J[379] * K[127] + J[380] * K[128]) + (J[381] * K[129] + J[382] * K[130] + J[383] * K[131]);
    a[191] += (J[378] * K[138] + J[379] * K[139] + J[380] * K[140]) + (J[381] * K[141] + J[382] * K[142] + J[383] * K[143]);
    a[192] += (J[378] * K[150] + J[379] * K[151] + J[380] * K[152]) + (J[381] * K[153] + J[382] * K[154] + J[383] * K[155]);
    a[205] += (J[378] * K[366] + J[379] * K[367] + J[380] * K[368]) + (J[381] * K[369] + J[382] * K[370] + J[383] * K[371]);
    a[31] += (J[378] * K[378] + J[379] * K[379] + J[380] * K[380]) + (J[381] * K[381] + J[382] * K[382] + J[383] * K[383]);
    a[206] += (J[390] * K[126] + J[391] * K[127] + J[392] * K[128]) + (J[393] * K[129] + J[394] * K[130] + J[395] * K[131]);
    a[207] += (J[390] * K[138] + J[391] * K[139] + J[392] * K[140]) + (J[393] * K[141] + J[394] * K[142] + J[395] * K[143]);
    a[208] += (J[390] * K[150] + J[391] * K[151] + J[392] * K[152]) + (J[393] * K[153] + J[394] * K[154] + J[395] * K[155]);
    a[221] += (J[390] * K[366] + J[391] * K[367] + J[392] * K[368]) + (J[393] * K[369] + J[394] * K[370] + J[395] * K[371]);
    a[222] += (J[390] * K[378] + J[391] * K[379] + J[392] * K[380]) + (J[393] * K[381] + J[394] * K[382] + J[395] * K[383]);
    a[32] += (J[390] * K[390] + J[391] * K[391] + J[392] * K[392]) + (J[393] * K[393] + J[394] * K[394] + J[395] * K[395]);
    a[223] += (J[402] * K[126] + J[403] * K[127] + J[404] * K[128]) + (J[405] * K[129] + J[406] * K[130] + J[407] * K[131]);
    a[224] += (J[402] * K[138] + J[403] * K[139] + J[404] * K[140]) + (J[405] * K[141] + J[406] * K[142] + J[407] * K[143]);
    a[225] += (J[402] * K[150] + J[403] * K[151] + J[404] * K[152]) + (J[405] * K[153] + J[406] * K[154] + J[407] * K[155]);
    a[238] += (J[402] * K[366] + J[403] * K[367] + J[404] * K[368]) + (J[405] * K[369] + J[406] * K[370] + J[407] * K[371]);
    a[239] += (J[402] * K[378] + J[403] * K[379] + J[404] * K[380]) + (J[405] * K[381] + J[406] * K[382] + J[407] * K[383]);
    a[240] += (J[402] * K[390] + J[403] * K[391] + J[404] * K[392]) + (J[405] * K[393] + J[406] * K[394] + J[407] * K[395]);
    a[33] += (J[402] * K[402] + J[403] * K[403] + J[404] * K[404]) + (J[405] * K[405] + J[406] * K[406] + J[407] * K[407]);
    a[241] += (J[414] * K[126] + J[415] * K[127] + J[416] * K[128]) + (J[417] * K[129] + J[418] * K[130] + J[419] * K[131]);
    a[242] += (J[414] * K[138] + J[415] * K[139] + J[416] * K[140]) + (J[417] * K[141] + J[418] * K[142] + J[419] * K[143]);
    a[243] += (J[414] * K[150] + J[415] * K[151] + J[416] * K[152]) + (J[417] * K[153] + J[418] * K[154] + J[419] * K[155]);
    a[256] += (J[414] * K[366] + J[415] * K[367] + J[416] * K[368]) + (J[417] * K[369] + J[418] * K[370] + J[419] * K[371]);
    a[257] += (J[414] * K[378] + J[415] * K[379] + J[416] * K[380]) + (J[417] * K[381] + J[418] * K[382] + J[419] * K[383]);
    a[258] += (J[414] * K[390] + J[415] * K[391] + J[416] * K[392]) + (J[417] * K[393] + J[418] * K[394] + J[419] * K[395]);
    a[259] += (J[414] * K[402] + J[415] * K[403] + J[416] * K[404]) + (J[417] * K[405] + J[418] * K[406] + J[419] * K[407]);
    a[34] += (J[414] * K[414] + J[415] * K[415] + J[416] * K[416]) + (J[417] * K[417] + J[418] * K[418] + J[419] * K[419]);
    a[13] += (J[162] * K[162] + J[163] * K[163] + J[164] * K[164]) + (J[165] * K[165] + J[166] * K[166] + J[167] * K[167]);
    a[63] += (J[174] * K[162] + J[175] * K[163] + J[176] * K[164]) + (J[177] * K[165] + J[178] * K[166] + J[179] * K[167]);
    a[14] += (J[174] * K[174] + J[175] * K[175] + J[176] * K[176]) + (J[177] * K[177] + J[178] * K[178] + J[179] * K[179]);
    a[64] += (J[186] * K[162] + J[187] * K[163] + J[188] * K[164]) + (J[189] * K[165] + J[190] * K[166] + J[191] * K[167]);
    a[65] += (J[186] * K[174] + J[187] * K[175] + J[188] * K[176]) + (J[189] * K[177] + J[190] * K[178] + J[191] * K[179]);
    a[15] += (J[186] * K[186] + J[187] * K[187] + J[188] * K[188]) + (J[189] * K[189] + J[190] * K[190] + J[191] * K[191]);
    a[260] += (J[426] * K[162] + J[427] * K[163] + J[428] * K[164]) + (J[429] * K[165] + J[430] * K[166] + J[431] * K[167]);
    a[261] += (J[426] * K[174] + J[427] * K[175] + J[428] * K[176]) + (J[429] * K[177] + J[430] * K[178] + J[431] * K[179]);
    a[262] += (J[426] * K[186] + J[427] * K[187] + J[428] * K[188]) + (J[429] * K[189] + J[430] * K[190] + J[431] * K[191]);
    a[35] += (J[426] * K[426] + J[427] * K[427] + J[428] * K[428]) + (J[429] * K[429] + J[430] * K[430] + J[431] * K[431]);
    a[280] += (J[438] * K[162] + J[439] * K[163] + J[440] * K[164]) + (J[441] * K[165] + J[442] * K[166] + J[443] * K[167]);
    a[281] += (J[438] * K[174] + J[439] * K[175] + J[440] * K[176]) + (J[441] * K[177] + J[442] * K[178] + J[443] * K[179]);
    a[282] += (J[438] * K[186] + J[439] * K[187] + J[440] * K[188]) + (J[441] * K[189] + J[442] * K[190] + J[443] * K[191]);
    a[300] += (J[438] * K[426] + J[439] * K[427] + J[440] * K[428]) + (J[441] * K[429] + J[442] * K[430] + J[443] * K[431]);
    a[36] += (J[438] * K[438] + J[439] * K[439] + J[440] * K[440]) + (J[441] * K[441] + J[442] * K[442] + J[443] * K[443]);
    a[301] += (J[450] * K[162] + J[451] * K[163] + J[452] * K[164]) + (J[453] * K[165] + J[454] * K[166] + J[455] * K[167]);
    a[302] += (J[450] * K[174] + J[451] * K[175] + J[452] * K[176]) + (J[453] * K[177] + J[454] * K[178] + J[455] * K[179]);
    a[303] += (J[450] * K[186] + J[451] * K[187] + J[452] * K[188]) + (J[453] * K[189] + J[454] * K[190] + J[455] * K[191]);
    a[321] += (J[450] * K[426] + J[451] * K[427] + J[452] * K[428]) + (J[453] * K[429] + J[454] * K[430] + J[455] * K[431]);
    a[322] += (J[450] * K[438] + J[451] * K[439] + J[452] * K[440]) + (J[453] * K[441] + J[454] * K[442] + J[455] * K[443]);
    a[37] += (J[450] * K[450] + J[451] * K[451] + J[452] * K[452]) + (J[453] * K[453] + J[454] * K[454] + J[455] * K[455]);
    a[323] += (J[462] * K[162] + J[463] * K[163] + J[464] * K[164]) + (J[465] * K[165] + J[466] * K[166] + J[467] * K[167]);
    a[324] += (J[462] * K[174] + J[463] * K[175] + J[464] * K[176]) + (J[465] * K[177] + J[466] * K[178] + J[467] * K[179]);
    a[325] += (J[462] * K[186] + J[463] * K[187] + J[464] * K[188]) + (J[465] * K[189] + J[466] * K[190] + J[467] * K[191]);
    a[343] += (J[462] * K[426] + J[463] * K[427] + J[464] * K[428]) + (J[465] * K[429] + J[466] * K[430] + J[467] * K[431]);
    a[344] += (J[462] * K[438] + J[463] * K[439] + J[464] * K[440]) + (J[465] * K[441] + J[466] * K[442] + J[467] * K[443]);
    a[345] += (J[462] * K[450] + J[463] * K[451] + J[464] * K[452]) + (J[465] * K[453] + J[466] * K[454] + J[467] * K[455]);
    a[38] += (J[462] * K[462] + J[463] * K[463] + J[464] * K[464]) + (J[465] * K[465] + J[466] * K[466] + J[467] * K[467]);
    a[346] += (J[474] * K[162] + J[475] * K[163] + J[476] * K[164]) + (J[477] * K[165] + J[478] * K[166] + J[479] * K[167]);
    a[347] += (J[474] * K[174] + J[475] * K[175] + J[476] * K[176]) + (J[477] * K[177] + J[478] * K[178] + J[479] * K[179]);
    a[348] += (J[474] * K[186] + J[475] * K[187] + J[476] * K[188]) + (J[477] * K[189] + J[478] * K[190] + J[479] * K[191]);
    a[366] += (J[474] * K[426] + J[475] * K[427] + J[476] * K[428]) + (J[477] * K[429] + J[478] * K[430] + J[479] * K[431]);
    a[367] += (J[474] * K[438] + J[475] * K[439] + J[476] * K[440]) + (J[477] * K[441] + J[478] * K[442] + J[479] * K[443]);
    a[368] += (J[474] * K[450] + J[475] * K[451] + J[476] * K[452]) + (J[477] * K[453] + J[478] * K[454] + J[479] * K[455]);
    a[369] += (J[474] * K[462] + J[475] * K[463] + J[476] * K[464]) + (J[477] * K[465] + J[478] * K[466] + J[479] * K[467]);
    a[39] += (J[474] * K[474] + J[475] * K[475] + J[476] * K[476]) + (J[477] * K[477] + J[478] * K[478] + J[479] * K[479]);
    a[10] += (J[120] * K[120] + J[121] * K[121] + J[122] * K[122]) + (J[123] * K[123] + J[124] * K[124] + J[125] * K[125]);
    a[60] += (J[132] * K[120] + J[133] * K[121] + J[134] * K[122]) + (J[135] * K[123] + J[136] * K[124] + J[137] * K[125]);
    a[11] += (J[132] * K[132] + J[133] * K[133] + J[134] * K[134]) + (J[135] * K[135] + J[136] * K[136] + J[137] * K[137]);
    a[61] += (J[144] * K[120] + J[145] * K[121] + J[146] * K[122]) + (J[147] * K[123] + J[148] * K[124] + J[149] * K[125]);
    a[62] += (J[144] * K[132] + J[145] * K[133] + J[146] * K[134]) + (J[147] * K[135] + J[148] * K[136] + J[149] * K[137]);
    a[12] += (J[144] * K[144] + J[145] * K[145] + J[146] * K[146]) + (J[147] * K[147] + J[148] * K[148] + J[149] * K[149]);
    a[13] += (J[156] * K[156] + J[157] * K[157] + J[158] * K[158]) + (J[159] * K[159] + J[160] * K[160] + J[161] * K[161]);
    a[63] += (J[168] * K[156] + J[169] * K[157] + J[170] * K[158]) + (J[171] * K[159] + J[172] * K[160] + J[173] * K[161]);
    a[14] += (J[168] * K[168] + J[169] * K[169] + J[170] * K[170]) + (J[171] * K[171] + J[172] * K[172] + J[173] * K[173]);
    a[64] += (J[180] * K[156] + J[181] * K[157] + J[182] * K[158]) + (J[183] * K[159] + J[184] * K[160] + J[185] * K[161]);
    a[65] += (J[180] * K[168] + J[181] * K[169] + J[182] * K[170]) + (J[183] * K[171] + J[184] * K[172] + J[185] * K[173]);
    a[15] += (J[180] * K[180] + J[181] * K[181] + J[182] * K[182]) + (J[183] * K[183] + J[184] * K[184] + J[185] * K[185]);
    a[46] += J[81] * K[9] + J[82] * K[10] + J[83] * K[11];
    a[47] += J[81] * K[21] + J[82] * K[22] + J[83] * K[23];
    a[48] += J[81] * K[33] + J[82] * K[34] + J[83] * K[35];
    a[6] += J[81] * K[81] + J[82] * K[82] + J[83] * K[83];
    a[49] += J[93] * K[9] + J[94] * K[10] + J[95] * K[11];
    a[50] += J[93] * K[21] + J[94] * K[22] + J[95] * K[23];
    a[51] += J[93] * K[33] + J[94] * K[34] + J[95] * K[35];
    a[52] += J[93] * K[81] + J[94] * K[82] + J[95] * K[83];
    a[7] += J[93] * K[93] + J[94] * K[94] + J[95] * K[95];
    a[83] += J[249] * K[81] + J[250] * K[82] + J[251] * K[83];
    a[84] += J[249] * K[93] + J[250] * K[94] + J[251] * K[95];
    a[88] += J[261] * K[81] + J[262] * K[82] + J[263] * K[83];
    a[89] += J[261] * K[93] + J[262] * K[94] + J[263] * K[95];
    a[94] += J[273] * K[81] + J[274] * K[82] + J[275] * K[83];
    a[95] += J[273] * K[93] + J[274] * K[94] + J[275] * K[95];
    a[101] += J[285] * K[81] + J[286] * K[82] + J[287] * K[83];
    a[102] += J[285] * K[93] + J[286] * K[94] + J[287] * K[95];
    a[109] += J[297] * K[81] + J[298] * K[82] + J[299] * K[83];
    a[110] += J[297] * K[93] + J[298] * K[94] + J[299] * K[95];
    a[53] += J[105] * K[45] + J[106] * K[46] + J[107] * K[47];
    a[54] += J[105] * K[57] + J[106] * K[58] + J[107] * K[59];
    a[55] += J[105] * K[69] + J[106] * K[70] + J[107] * K[71];
    a[8] += J[105] * K[105] + J[106] * K[106] + J[107] * K[107];
    a[56] += J[117] * K[45] + J[118] * K[46] + J[119] * K[47];
    a[57] += J[117] * K[57] + J[118] * K[58] + J[119] * K[59];
    a[58] += J[117] * K[69] + J[118] * K[70] + J[119] * K[71];
    a[59] += J[117] * K[105] + J[118] * K[106] + J[119] * K[107];
    a[9] += J[117] * K[117] + J[118] * K[118] + J[119] * K[119];
    a[118] += J[309] * K[105] + J[310] * K[106] + J[311] * K[107];
    a[119] += J[309] * K[117] + J[310] * K[118] + J[311] * K[119];
    a[128] += J[321] * K[105] + J[322] * K[106] + J[323] * K[107];
    a[129] += J[321] * K[117] + J[322] * K[118] + J[323] * K[119];
    a[139] += J[333] * K[105] + J[334] * K[106] + J[335] * K[107];
    a[140] += J[333] * K[117] + J[334] * K[118] + J[335] * K[119];
    a[151] += J[345] * K[105] + J[346] * K[106] + J[347] * K[107];
    a[152] += J[345] * K[117] + J[346] * K[118] + J[347] * K[119];
    a[164] += J[357] * K[105] + J[358] * K[106] + J[359] * K[107];
    a[165] += J[357] * K[117] + J[358] * K[118] + J[359] * K[119];
    a[46] += J[75] * K[3] + J[76] * K[4] + J[77] * K[5];
    a[47] += J[75] * K[15] + J[76] * K[16] + J[77] * K[17];
    a[48] += J[75] * K[27] + J[76] * K[28] + J[77] * K[29];
    a[6] += J[75] * K[75] + J[76] * K[76] + J[77] * K[77];
    a[49] += J[87] * K[3] + J[88] * K[4] + J[89] * K[5];
    a[50] += J[87] * K[15] + J[88] * K[16] + J[89] * K[17];
    a[51] += J[87] * K[27] + J[88] * K[28] + J[89] * K[29];
    a[52] += J[87] * K[75] + J[88] * K[76] + J[89] * K[77];
    a[7] += J[87] * K[87] + J[88] * K[88] + J[89] * K[89];
    a[53] += J[99] * K[39] + J[100] * K[40] + J[101] * K[41];
    a[54] += J[99] * K[51] + J[100] * K[52] + J[101] * K[53];
    a[55] += J[99] * K[63] + J[100] * K[64] + J[101] * K[65];
    a[8] += J[99] * K[99] + J[100] * K[100] + J[101] * K[101];
    a[56] += J[111] * K[39] + J[112] * K[40] + J[113] * K[41];
    a[57] += J[111] * K[51] + J[112] * K[52] + J[113] * K[53];
    a[58] += J[111] * K[63] + J[112] * K[64] + J[113] * K[65];
    a[59] += J[111] * K[99] + J[112] * K[100] + J[113] * K[101];
    a[9] += J[111] * K[111] + J[112] * K[112] + J[113] * K[113];
    a[66] += J[201] * K[129] + J[202] * K[130] + J[203] * K[131];
    a[67] += J[201] * K[141] + J[202] * K[142] + J[203] * K[143];
    a[68] += J[201] * K[153] + J[202] * K[154] + J[203] * K[155];
    a[16] += J[201] * K[201] + J[202] * K[202] + J[203] * K[203];
    a[69] += J[213] * K[129] + J[214] * K[130] + J[215] * K[131];
    a[70] += J[213] * K[141] + J[214] * K[142] + J[215] * K[143];
    a[71] += J[213] * K[153] + J[214] * K[154] + J[215] * K[155];
    a[72] += J[213] * K[201] + J[214] * K[202] + J[215] * K[203];
    a[17] += J[213] * K[213] + J[214] * K[214] + J[215] * K[215];
    a[178] += J[369] * K[201] + J[370] * K[202] + J[371] * K[203];
    a[179] += J[369] * K[213] + J[370] * K[214] + J[371] * K[215];
    a[193] += J[381] * K[201] + J[382] * K[202] + J[383] * K[203];
    a[194] += J[381] * K[213] + J[382] * K[214] + J[383] * K[215];
    a[209] += J[393] * K[201] + J[394] * K[202] + J[395] * K[203];
    a[210] += J[393] * K[213] + J[394] * K[214] + J[395] * K[215];
    a[226] += J[405] * K[201] + J[406] * K[202] + J[407] * K[203];
    a[227] += J[405] * K[213] + J[406] * K[214] + J[407] * K[215];
    a[244] += J[417] * K[201] + J[418] * K[202] + J[419] * K[203];
    a[245] += J[417] * K[213] + J[418] * K[214] + J[419] * K[215];
    a[73] += J[225] * K[165] + J[226] * K[166] + J[227] * K[167];
    a[74] += J[225] * K[177] + J[226] * K[178] + J[227] * K[179];
    a[75] += J[225] * K[189] + J[226] * K[190] + J[227] * K[191];
    a[18] += J[225] * K[225] + J[226] * K[226] + J[227] * K[227];
    a[76] += J[237] * K[165] + J[238] * K[166] + J[239] * K[167];
    a[77] += J[237] * K[177] + J[238] * K[178] + J[239] * K[179];
    a[78] += J[237] * K[189] + J[238] * K[190] + J[239] * K[191];
    a[79] += J[237] * K[225] + J[238] * K[226] + J[239] * K[227];
    a[19] += J[237] * K[237] + J[238] * K[238] + J[239] * K[239];
    a[263] += J[429] * K[225] + J[430] * K[226] + J[431] * K[227];
    a[264] += J[429] * K[237] + J[430] * K[238] + J[431] * K[239];
    a[283] += J[441] * K[225] + J[442] * K[226] + J[443] * K[227];
    a[284] += J[441] * K[237] + J[442] * K[238] + J[443] * K[239];
    a[304] += J[453] * K[225] + J[454] * K[226] + J[455] * K[227];
    a[305] += J[453] * K[237] + J[454] * K[238] + J[455] * K[239];
    a[326] += J[465] * K[225] + J[466] * K[226] + J[467] * K[227];
    a[327] += J[465] * K[237] + J[466] * K[238] + J[467] * K[239];
    a[349] += J[477] * K[225] + J[478] * K[226] + J[479] * K[227];
    a[350] += J[477] * K[237] + J[478] * K[238] + J[479] * K[239];
    a[66] += J[195] * K[123] + J[196] * K[124] + J[197] * K[125];
    a[67] += J[195] * K[135] + J[196] * K[136] + J[197] * K[137];
    a[68] += J[195] * K[147] + J[196] * K[148] + J[197] * K[149];
    a[16] += J[195] * K[195] + J[196] * K[196] + J[197] * K[197];
    a[69] += J[207] * K[123] + J[208] * K[124] + J[209] * K[125];
    a[70] += J[207] * K[135] + J[208] * K[136] + J[209] * K[137];
    a[71] += J[207] * K[147] + J[208] * K[148] + J[209] * K[149];
    a[72] += J[207] * K[195] + J[208] * K[196] + J[209] * K[197];
    a[17] += J[207] * K[207] + J[208] * K[208] + J[209] * K[209];
    a[73] += J[219] * K[159] + J[220] * K[160] + J[221] * K[161];
    a[74] += J[219] * K[171] + J[220] * K[172] + J[221] * K[173];
    a[75] += J[219] * K[183] + J[220] * K[184] + J[221] * K[185];
    a[18] += J[219] * K[219] + J[220] * K[220] + J[221] * K[221];
    a[76] += J[231] * K[159] + J[232] * K[160] + J[233] * K[161];
    a[77] += J[231] * K[171] + J[232] * K[172] + J[233] * K[173];
    a[78] += J[231] * K[183] + J[232] * K[184] + J[233] * K[185];
    a[79] += J[231] * K[219] + J[232] * K[220] + J[233] * K[221];
    a[19] += J[231] * K[231] + J[232] * K[232] + J[233] * K[233];
}

static void mb_m0_f(MbSys *s) {
    mbreal *a = s->a, *ld = s->a + 40, *l = s->lv, *id = s->id, *y = s->lam;
    const mbreal *b = s->rhs;
    mbreal d;
    d = a[0];
    id[0] = 1 / d;
    l[0] = ld[0] * id[0];
    l[1] = ld[1] * id[0];
    l[6] = ld[6] * id[0];
    l[9] = ld[9] * id[0];
    l[40] = ld[40] * id[0];
    l[45] = ld[45] * id[0];
    l[51] = ld[51] * id[0];
    l[58] = ld[58] * id[0];
    l[66] = ld[66] * id[0];
    d = a[1] - l[0] * ld[0];
    id[1] = 1 / d;
    ld[2] = ld[2] - l[1] * ld[0];
    l[2] = ld[2] * id[1];
    ld[7] = ld[7] - l[6] * ld[0];
    l[7] = ld[7] * id[1];
    ld[10] = ld[10] - l[9] * ld[0];
    l[10] = ld[10] * id[1];
    ld[41] = ld[41] - l[40] * ld[0];
    l[41] = ld[41] * id[1];
    ld[46] = ld[46] - l[45] * ld[0];
    l[46] = ld[46] * id[1];
    ld[52] = ld[52] - l[51] * ld[0];
    l[52] = ld[52] * id[1];
    ld[59] = ld[59] - l[58] * ld[0];
    l[59] = ld[59] * id[1];
    ld[67] = ld[67] - l[66] * ld[0];
    l[67] = ld[67] * id[1];
    d = a[2] - l[1] * ld[1] - l[2] * ld[2];
    id[2] = 1 / d;
    ld[8] = ld[8] - l[6] * ld[1] - l[7] * ld[2];
    l[8] = ld[8] * id[2];
    ld[11] = ld[11] - l[9] * ld[1] - l[10] * ld[2];
    l[11] = ld[11] * id[2];
    ld[42] = ld[42] - l[40] * ld[1] - l[41] * ld[2];
    l[42] = ld[42] * id[2];
    ld[47] = ld[47] - l[45] * ld[1] - l[46] * ld[2];
    l[47] = ld[47] * id[2];
    ld[53] = ld[53] - l[51] * ld[1] - l[52] * ld[2];
    l[53] = ld[53] * id[2];
    ld[60] = ld[60] - l[58] * ld[1] - l[59] * ld[2];
    l[60] = ld[60] * id[2];
    ld[68] = ld[68] - l[66] * ld[1] - l[67] * ld[2];
    l[68] = ld[68] * id[2];
    d = a[3];
    id[3] = 1 / d;
    l[3] = ld[3] * id[3];
    l[4] = ld[4] * id[3];
    l[13] = ld[13] * id[3];
    l[16] = ld[16] * id[3];
    l[75] = ld[75] * id[3];
    l[85] = ld[85] * id[3];
    l[96] = ld[96] * id[3];
    l[108] = ld[108] * id[3];
    l[121] = ld[121] * id[3];
    d = a[4] - l[3] * ld[3];
    id[4] = 1 / d;
    ld[5] = ld[5] - l[4] * ld[3];
    l[5] = ld[5] * id[4];
    ld[14] = ld[14] - l[13] * ld[3];
    l[14] = ld[14] * id[4];
    ld[17] = ld[17] - l[16] * ld[3];
    l[17] = ld[17] * id[4];
    ld[76] = ld[76] - l[75] * ld[3];
    l[76] = ld[76] * id[4];
    ld[86] = ld[86] - l[85] * ld[3];
    l[86] = ld[86] * id[4];
    ld[97] = ld[97] - l[96] * ld[3];
    l[97] = ld[97] * id[4];
    ld[109] = ld[109] - l[108] * ld[3];
    l[109] = ld[109] * id[4];
    ld[122] = ld[122] - l[121] * ld[3];
    l[122] = ld[122] * id[4];
    d = a[5] - l[4] * ld[4] - l[5] * ld[5];
    id[5] = 1 / d;
    ld[15] = ld[15] - l[13] * ld[4] - l[14] * ld[5];
    l[15] = ld[15] * id[5];
    ld[18] = ld[18] - l[16] * ld[4] - l[17] * ld[5];
    l[18] = ld[18] * id[5];
    ld[77] = ld[77] - l[75] * ld[4] - l[76] * ld[5];
    l[77] = ld[77] * id[5];
    ld[87] = ld[87] - l[85] * ld[4] - l[86] * ld[5];
    l[87] = ld[87] * id[5];
    ld[98] = ld[98] - l[96] * ld[4] - l[97] * ld[5];
    l[98] = ld[98] * id[5];
    ld[110] = ld[110] - l[108] * ld[4] - l[109] * ld[5];
    l[110] = ld[110] * id[5];
    ld[123] = ld[123] - l[121] * ld[4] - l[122] * ld[5];
    l[123] = ld[123] * id[5];
    d = a[6] - l[6] * ld[6] - l[7] * ld[7] - l[8] * ld[8];
    id[6] = 1 / d;
    ld[12] = ld[12] - l[9] * ld[6] - l[10] * ld[7] - l[11] * ld[8];
    l[12] = ld[12] * id[6];
    ld[43] = ld[43] - l[40] * ld[6] - l[41] * ld[7] - l[42] * ld[8];
    l[43] = ld[43] * id[6];
    ld[48] = ld[48] - l[45] * ld[6] - l[46] * ld[7] - l[47] * ld[8];
    l[48] = ld[48] * id[6];
    ld[54] = ld[54] - l[51] * ld[6] - l[52] * ld[7] - l[53] * ld[8];
    l[54] = ld[54] * id[6];
    ld[61] = ld[61] - l[58] * ld[6] - l[59] * ld[7] - l[60] * ld[8];
    l[61] = ld[61] * id[6];
    ld[69] = ld[69] - l[66] * ld[6] - l[67] * ld[7] - l[68] * ld[8];
    l[69] = ld[69] * id[6];
    d = a[7] - l[9] * ld[9] - l[10] * ld[10] - l[11] * ld[11] - l[12] * ld[12];
    id[7] = 1 / d;
    ld[44] = ld[44] - l[40] * ld[9] - l[41] * ld[10] - l[42] * ld[11] - l[43] * ld[12];
    l[44] = ld[44] * id[7];
    ld[49] = ld[49] - l[45] * ld[9] - l[46] * ld[10] - l[47] * ld[11] - l[48] * ld[12];
    l[49] = ld[49] * id[7];
    ld[55] = ld[55] - l[51] * ld[9] - l[52] * ld[10] - l[53] * ld[11] - l[54] * ld[12];
    l[55] = ld[55] * id[7];
    ld[62] = ld[62] - l[58] * ld[9] - l[59] * ld[10] - l[60] * ld[11] - l[61] * ld[12];
    l[62] = ld[62] * id[7];
    ld[70] = ld[70] - l[66] * ld[9] - l[67] * ld[10] - l[68] * ld[11] - l[69] * ld[12];
    l[70] = ld[70] * id[7];
    d = a[8] - l[13] * ld[13] - l[14] * ld[14] - l[15] * ld[15];
    id[8] = 1 / d;
    ld[19] = ld[19] - l[16] * ld[13] - l[17] * ld[14] - l[18] * ld[15];
    l[19] = ld[19] * id[8];
    ld[78] = ld[78] - l[75] * ld[13] - l[76] * ld[14] - l[77] * ld[15];
    l[78] = ld[78] * id[8];
    ld[88] = ld[88] - l[85] * ld[13] - l[86] * ld[14] - l[87] * ld[15];
    l[88] = ld[88] * id[8];
    ld[99] = ld[99] - l[96] * ld[13] - l[97] * ld[14] - l[98] * ld[15];
    l[99] = ld[99] * id[8];
    ld[111] = ld[111] - l[108] * ld[13] - l[109] * ld[14] - l[110] * ld[15];
    l[111] = ld[111] * id[8];
    ld[124] = ld[124] - l[121] * ld[13] - l[122] * ld[14] - l[123] * ld[15];
    l[124] = ld[124] * id[8];
    d = a[9] - l[16] * ld[16] - l[17] * ld[17] - l[18] * ld[18] - l[19] * ld[19];
    id[9] = 1 / d;
    ld[79] = ld[79] - l[75] * ld[16] - l[76] * ld[17] - l[77] * ld[18] - l[78] * ld[19];
    l[79] = ld[79] * id[9];
    ld[89] = ld[89] - l[85] * ld[16] - l[86] * ld[17] - l[87] * ld[18] - l[88] * ld[19];
    l[89] = ld[89] * id[9];
    ld[100] = ld[100] - l[96] * ld[16] - l[97] * ld[17] - l[98] * ld[18] - l[99] * ld[19];
    l[100] = ld[100] * id[9];
    ld[112] = ld[112] - l[108] * ld[16] - l[109] * ld[17] - l[110] * ld[18] - l[111] * ld[19];
    l[112] = ld[112] * id[9];
    ld[125] = ld[125] - l[121] * ld[16] - l[122] * ld[17] - l[123] * ld[18] - l[124] * ld[19];
    l[125] = ld[125] * id[9];
    d = a[10];
    id[10] = 1 / d;
    l[20] = ld[20] * id[10];
    l[21] = ld[21] * id[10];
    l[26] = ld[26] * id[10];
    l[29] = ld[29] * id[10];
    l[135] = ld[135] * id[10];
    l[150] = ld[150] * id[10];
    l[166] = ld[166] * id[10];
    l[183] = ld[183] * id[10];
    l[201] = ld[201] * id[10];
    d = a[11] - l[20] * ld[20];
    id[11] = 1 / d;
    ld[22] = ld[22] - l[21] * ld[20];
    l[22] = ld[22] * id[11];
    ld[27] = ld[27] - l[26] * ld[20];
    l[27] = ld[27] * id[11];
    ld[30] = ld[30] - l[29] * ld[20];
    l[30] = ld[30] * id[11];
    ld[136] = ld[136] - l[135] * ld[20];
    l[136] = ld[136] * id[11];
    ld[151] = ld[151] - l[150] * ld[20];
    l[151] = ld[151] * id[11];
    ld[167] = ld[167] - l[166] * ld[20];
    l[167] = ld[167] * id[11];
    ld[184] = ld[184] - l[183] * ld[20];
    l[184] = ld[184] * id[11];
    ld[202] = ld[202] - l[201] * ld[20];
    l[202] = ld[202] * id[11];
    d = a[12] - l[21] * ld[21] - l[22] * ld[22];
    id[12] = 1 / d;
    ld[28] = ld[28] - l[26] * ld[21] - l[27] * ld[22];
    l[28] = ld[28] * id[12];
    ld[31] = ld[31] - l[29] * ld[21] - l[30] * ld[22];
    l[31] = ld[31] * id[12];
    ld[137] = ld[137] - l[135] * ld[21] - l[136] * ld[22];
    l[137] = ld[137] * id[12];
    ld[152] = ld[152] - l[150] * ld[21] - l[151] * ld[22];
    l[152] = ld[152] * id[12];
    ld[168] = ld[168] - l[166] * ld[21] - l[167] * ld[22];
    l[168] = ld[168] * id[12];
    ld[185] = ld[185] - l[183] * ld[21] - l[184] * ld[22];
    l[185] = ld[185] * id[12];
    ld[203] = ld[203] - l[201] * ld[21] - l[202] * ld[22];
    l[203] = ld[203] * id[12];
    d = a[13];
    id[13] = 1 / d;
    l[23] = ld[23] * id[13];
    l[24] = ld[24] * id[13];
    l[33] = ld[33] * id[13];
    l[36] = ld[36] * id[13];
    l[220] = ld[220] * id[13];
    l[240] = ld[240] * id[13];
    l[261] = ld[261] * id[13];
    l[283] = ld[283] * id[13];
    l[306] = ld[306] * id[13];
    d = a[14] - l[23] * ld[23];
    id[14] = 1 / d;
    ld[25] = ld[25] - l[24] * ld[23];
    l[25] = ld[25] * id[14];
    ld[34] = ld[34] - l[33] * ld[23];
    l[34] = ld[34] * id[14];
    ld[37] = ld[37] - l[36] * ld[23];
    l[37] = ld[37] * id[14];
    ld[221] = ld[221] - l[220] * ld[23];
    l[221] = ld[221] * id[14];
    ld[241] = ld[241] - l[240] * ld[23];
    l[241] = ld[241] * id[14];
    ld[262] = ld[262] - l[261] * ld[23];
    l[262] = ld[262] * id[14];
    ld[284] = ld[284] - l[283] * ld[23];
    l[284] = ld[284] * id[14];
    ld[307] = ld[307] - l[306] * ld[23];
    l[307] = ld[307] * id[14];
    d = a[15] - l[24] * ld[24] - l[25] * ld[25];
    id[15] = 1 / d;
    ld[35] = ld[35] - l[33] * ld[24] - l[34] * ld[25];
    l[35] = ld[35] * id[15];
    ld[38] = ld[38] - l[36] * ld[24] - l[37] * ld[25];
    l[38] = ld[38] * id[15];
    ld[222] = ld[222] - l[220] * ld[24] - l[221] * ld[25];
    l[222] = ld[222] * id[15];
    ld[242] = ld[242] - l[240] * ld[24] - l[241] * ld[25];
    l[242] = ld[242] * id[15];
    ld[263] = ld[263] - l[261] * ld[24] - l[262] * ld[25];
    l[263] = ld[263] * id[15];
    ld[285] = ld[285] - l[283] * ld[24] - l[284] * ld[25];
    l[285] = ld[285] * id[15];
    ld[308] = ld[308] - l[306] * ld[24] - l[307] * ld[25];
    l[308] = ld[308] * id[15];
    d = a[16] - l[26] * ld[26] - l[27] * ld[27] - l[28] * ld[28];
    id[16] = 1 / d;
    ld[32] = ld[32] - l[29] * ld[26] - l[30] * ld[27] - l[31] * ld[28];
    l[32] = ld[32] * id[16];
    ld[138] = ld[138] - l[135] * ld[26] - l[136] * ld[27] - l[137] * ld[28];
    l[138] = ld[138] * id[16];
    ld[153] = ld[153] - l[150] * ld[26] - l[151] * ld[27] - l[152] * ld[28];
    l[153] = ld[153] * id[16];
    ld[169] = ld[169] - l[166] * ld[26] - l[167] * ld[27] - l[168] * ld[28];
    l[169] = ld[169] * id[16];
    ld[186] = ld[186] - l[183] * ld[26] - l[184] * ld[27] - l[185] * ld[28];
    l[186] = ld[186] * id[16];
    ld[204] = ld[204] - l[201] * ld[26] - l[202] * ld[27] - l[203] * ld[28];
    l[204] = ld[204] * id[16];
    d = a[17] - l[29] * ld[29] - l[30] * ld[30] - l[31] * ld[31] - l[32] * ld[32];
    id[17] = 1 / d;
    ld[139] = ld[139] - l[135] * ld[29] - l[136] * ld[30] - l[137] * ld[31] - l[138] * ld[32];
    l[139] = ld[139] * id[17];
    ld[154] = ld[154] - l[150] * ld[29] - l[151] * ld[30] - l[152] * ld[31] - l[153] * ld[32];
    l[154] = ld[154] * id[17];
    ld[170] = ld[170] - l[166] * ld[29] - l[167] * ld[30] - l[168] * ld[31] - l[169] * ld[32];
    l[170] = ld[170] * id[17];
    ld[187] = ld[187] - l[183] * ld[29] - l[184] * ld[30] - l[185] * ld[31] - l[186] * ld[32];
    l[187] = ld[187] * id[17];
    ld[205] = ld[205] - l[201] * ld[29] - l[202] * ld[30] - l[203] * ld[31] - l[204] * ld[32];
    l[205] = ld[205] * id[17];
    d = a[18] - l[33] * ld[33] - l[34] * ld[34] - l[35] * ld[35];
    id[18] = 1 / d;
    ld[39] = ld[39] - l[36] * ld[33] - l[37] * ld[34] - l[38] * ld[35];
    l[39] = ld[39] * id[18];
    ld[223] = ld[223] - l[220] * ld[33] - l[221] * ld[34] - l[222] * ld[35];
    l[223] = ld[223] * id[18];
    ld[243] = ld[243] - l[240] * ld[33] - l[241] * ld[34] - l[242] * ld[35];
    l[243] = ld[243] * id[18];
    ld[264] = ld[264] - l[261] * ld[33] - l[262] * ld[34] - l[263] * ld[35];
    l[264] = ld[264] * id[18];
    ld[286] = ld[286] - l[283] * ld[33] - l[284] * ld[34] - l[285] * ld[35];
    l[286] = ld[286] * id[18];
    ld[309] = ld[309] - l[306] * ld[33] - l[307] * ld[34] - l[308] * ld[35];
    l[309] = ld[309] * id[18];
    d = a[19] - l[36] * ld[36] - l[37] * ld[37] - l[38] * ld[38] - l[39] * ld[39];
    id[19] = 1 / d;
    ld[224] = ld[224] - l[220] * ld[36] - l[221] * ld[37] - l[222] * ld[38] - l[223] * ld[39];
    l[224] = ld[224] * id[19];
    ld[244] = ld[244] - l[240] * ld[36] - l[241] * ld[37] - l[242] * ld[38] - l[243] * ld[39];
    l[244] = ld[244] * id[19];
    ld[265] = ld[265] - l[261] * ld[36] - l[262] * ld[37] - l[263] * ld[38] - l[264] * ld[39];
    l[265] = ld[265] * id[19];
    ld[287] = ld[287] - l[283] * ld[36] - l[284] * ld[37] - l[285] * ld[38] - l[286] * ld[39];
    l[287] = ld[287] * id[19];
    ld[310] = ld[310] - l[306] * ld[36] - l[307] * ld[37] - l[308] * ld[38] - l[309] * ld[39];
    l[310] = ld[310] * id[19];
    d = a[20] - l[40] * ld[40] - l[41] * ld[41] - l[42] * ld[42] - l[43] * ld[43] - l[44] * ld[44];
    id[20] = 1 / d;
    ld[50] = ld[50] - l[45] * ld[40] - l[46] * ld[41] - l[47] * ld[42] - l[48] * ld[43] - l[49] * ld[44];
    l[50] = ld[50] * id[20];
    ld[56] = ld[56] - l[51] * ld[40] - l[52] * ld[41] - l[53] * ld[42] - l[54] * ld[43] - l[55] * ld[44];
    l[56] = ld[56] * id[20];
    ld[63] = ld[63] - l[58] * ld[40] - l[59] * ld[41] - l[60] * ld[42] - l[61] * ld[43] - l[62] * ld[44];
    l[63] = ld[63] * id[20];
    ld[71] = ld[71] - l[66] * ld[40] - l[67] * ld[41] - l[68] * ld[42] - l[69] * ld[43] - l[70] * ld[44];
    l[71] = ld[71] * id[20];
    l[80] = ld[80] * id[20];
    l[90] = ld[90] * id[20];
    l[101] = ld[101] * id[20];
    l[113] = ld[113] * id[20];
    l[126] = ld[126] * id[20];
    l[140] = ld[140] * id[20];
    l[155] = ld[155] * id[20];
    l[171] = ld[171] * id[20];
    l[188] = ld[188] * id[20];
    l[206] = ld[206] * id[20];
    l[225] = ld[225] * id[20];
    l[245] = ld[245] * id[20];
    l[266] = ld[266] * id[20];
    l[288] = ld[288] * id[20];
    l[311] = ld[311] * id[20];
    d = a[21] - l[45] * ld[45] - l[46] * ld[46] - l[47] * ld[47] - l[48] * ld[48] - l[49] * ld[49] - l[50] * ld[50];
    id[21] = 1 / d;
    ld[57] = ld[57] - l[51] * ld[45] - l[52] * ld[46] - l[53] * ld[47] - l[54] * ld[48] - l[55] * ld[49] - l[56] * ld[50];
    l[57] = ld[57] * id[21];
    ld[64] = ld[64] - l[58] * ld[45] - l[59] * ld[46] - l[60] * ld[47] - l[61] * ld[48] - l[62] * ld[49] - l[63] * ld[50];
    l[64] = ld[64] * id[21];
    ld[72] = ld[72] - l[66] * ld[45] - l[67] * ld[46] - l[68] * ld[47] - l[69] * ld[48] - l[70] * ld[49] - l[71] * ld[50];
    l[72] = ld[72] * id[21];
    ld[81] = ld[81] - l[80] * ld[50];
    l[81] = ld[81] * id[21];
    ld[91] = ld[91] - l[90] * ld[50];
    l[91] = ld[91] * id[21];
    ld[102] = ld[102] - l[101] * ld[50];
    l[102] = ld[102] * id[21];
    ld[114] = ld[114] - l[113] * ld[50];
    l[114] = ld[114] * id[21];
    ld[127] = ld[127] - l[126] * ld[50];
    l[127] = ld[127] * id[21];
    ld[141] = ld[141] - l[140] * ld[50];
    l[141] = ld[141] * id[21];
    ld[156] = ld[156] - l[155] * ld[50];
    l[156] = ld[156] * id[21];
    ld[172] = ld[172] - l[171] * ld[50];
    l[172] = ld[172] * id[21];
    ld[189] = ld[189] - l[188] * ld[50];
    l[189] = ld[189] * id[21];
    ld[207] = ld[207] - l[206] * ld[50];
    l[207] = ld[207] * id[21];
    ld[226] = ld[226] - l[225] * ld[50];
    l[226] = ld[226] * id[21];
    ld[246] = ld[246] - l[245] * ld[50];
    l[246] = ld[246] * id[21];
    ld[267] = ld[267] - l[266] * ld[50];
    l[267] = ld[267] * id[21];
    ld[289] = ld[289] - l[288] * ld[50];
    l[289] = ld[289] * id[21];
    ld[312] = ld[312] - l[311] * ld[50];
    l[312] = ld[312] * id[21];
    d = a[22] - l[51] * ld[51] - l[52] * ld[52] - l[53] * ld[53] - l[54] * ld[54] - l[55] * ld[55] - l[56] * ld[56] - l[57] * ld[57];
    id[22] = 1 / d;
    ld[65] = ld[65] - l[58] * ld[51] - l[59] * ld[52] - l[60] * ld[53] - l[61] * ld[54] - l[62] * ld[55] - l[63] * ld[56] - l[64] * ld[57];
    l[65] = ld[65] * id[22];
    ld[73] = ld[73] - l[66] * ld[51] - l[67] * ld[52] - l[68] * ld[53] - l[69] * ld[54] - l[70] * ld[55] - l[71] * ld[56] - l[72] * ld[57];
    l[73] = ld[73] * id[22];
    ld[82] = ld[82] - l[80] * ld[56] - l[81] * ld[57];
    l[82] = ld[82] * id[22];
    ld[92] = ld[92] - l[90] * ld[56] - l[91] * ld[57];
    l[92] = ld[92] * id[22];
    ld[103] = ld[103] - l[101] * ld[56] - l[102] * ld[57];
    l[103] = ld[103] * id[22];
    ld[115] = ld[115] - l[113] * ld[56] - l[114] * ld[57];
    l[115] = ld[115] * id[22];
    ld[128] = ld[128] - l[126] * ld[56] - l[127] * ld[57];
    l[128] = ld[128] * id[22];
    ld[142] = ld[142] - l[140] * ld[56] - l[141] * ld[57];
    l[142] = ld[142] * id[22];
    ld[157] = ld[157] - l[155] * ld[56] - l[156] * ld[57];
    l[157] = ld[157] * id[22];
    ld[173] = ld[173] - l[171] * ld[56] - l[172] * ld[57];
    l[173] = ld[173] * id[22];
    ld[190] = ld[190] - l[188] * ld[56] - l[189] * ld[57];
    l[190] = ld[190] * id[22];
    ld[208] = ld[208] - l[206] * ld[56] - l[207] * ld[57];
    l[208] = ld[208] * id[22];
    ld[227] = ld[227] - l[225] * ld[56] - l[226] * ld[57];
    l[227] = ld[227] * id[22];
    ld[247] = ld[247] - l[245] * ld[56] - l[246] * ld[57];
    l[247] = ld[247] * id[22];
    ld[268] = ld[268] - l[266] * ld[56] - l[267] * ld[57];
    l[268] = ld[268] * id[22];
    ld[290] = ld[290] - l[288] * ld[56] - l[289] * ld[57];
    l[290] = ld[290] * id[22];
    ld[313] = ld[313] - l[311] * ld[56] - l[312] * ld[57];
    l[313] = ld[313] * id[22];
    d = a[23] - l[58] * ld[58] - l[59] * ld[59] - l[60] * ld[60] - l[61] * ld[61] - l[62] * ld[62] - l[63] * ld[63] - l[64] * ld[64] - l[65] * ld[65];
    id[23] = 1 / d;
    ld[74] = ld[74] - l[66] * ld[58] - l[67] * ld[59] - l[68] * ld[60] - l[69] * ld[61] - l[70] * ld[62] - l[71] * ld[63] - l[72] * ld[64] - l[73] * ld[65];
    l[74] = ld[74] * id[23];
    ld[83] = ld[83] - l[80] * ld[63] - l[81] * ld[64] - l[82] * ld[65];
    l[83] = ld[83] * id[23];
    ld[93] = ld[93] - l[90] * ld[63] - l[91] * ld[64] - l[92] * ld[65];
    l[93] = ld[93] * id[23];
    ld[104] = ld[104] - l[101] * ld[63] - l[102] * ld[64] - l[103] * ld[65];
    l[104] = ld[104] * id[23];
    ld[116] = ld[116] - l[113] * ld[63] - l[114] * ld[64] - l[115] * ld[65];
    l[116] = ld[116] * id[23];
    ld[129] = ld[129] - l[126] * ld[63] - l[127] * ld[64] - l[128] * ld[65];
    l[129] = ld[129] * id[23];
    ld[143] = ld[143] - l[140] * ld[63] - l[141] * ld[64] - l[142] * ld[65];
    l[143] = ld[143] * id[23];
    ld[158] = ld[158] - l[155] * ld[63] - l[156] * ld[64] - l[157] * ld[65];
    l[158] = ld[158] * id[23];
    ld[174] = ld[174] - l[171] * ld[63] - l[172] * ld[64] - l[173] * ld[65];
    l[174] = ld[174] * id[23];
    ld[191] = ld[191] - l[188] * ld[63] - l[189] * ld[64] - l[190] * ld[65];
    l[191] = ld[191] * id[23];
    ld[209] = ld[209] - l[206] * ld[63] - l[207] * ld[64] - l[208] * ld[65];
    l[209] = ld[209] * id[23];
    ld[228] = ld[228] - l[225] * ld[63] - l[226] * ld[64] - l[227] * ld[65];
    l[228] = ld[228] * id[23];
    ld[248] = ld[248] - l[245] * ld[63] - l[246] * ld[64] - l[247] * ld[65];
    l[248] = ld[248] * id[23];
    ld[269] = ld[269] - l[266] * ld[63] - l[267] * ld[64] - l[268] * ld[65];
    l[269] = ld[269] * id[23];
    ld[291] = ld[291] - l[288] * ld[63] - l[289] * ld[64] - l[290] * ld[65];
    l[291] = ld[291] * id[23];
    ld[314] = ld[314] - l[311] * ld[63] - l[312] * ld[64] - l[313] * ld[65];
    l[314] = ld[314] * id[23];
    d = a[24] - l[66] * ld[66] - l[67] * ld[67] - l[68] * ld[68] - l[69] * ld[69] - l[70] * ld[70] - l[71] * ld[71] - l[72] * ld[72] - l[73] * ld[73] - l[74] * ld[74];
    id[24] = 1 / d;
    ld[84] = ld[84] - l[80] * ld[71] - l[81] * ld[72] - l[82] * ld[73] - l[83] * ld[74];
    l[84] = ld[84] * id[24];
    ld[94] = ld[94] - l[90] * ld[71] - l[91] * ld[72] - l[92] * ld[73] - l[93] * ld[74];
    l[94] = ld[94] * id[24];
    ld[105] = ld[105] - l[101] * ld[71] - l[102] * ld[72] - l[103] * ld[73] - l[104] * ld[74];
    l[105] = ld[105] * id[24];
    ld[117] = ld[117] - l[113] * ld[71] - l[114] * ld[72] - l[115] * ld[73] - l[116] * ld[74];
    l[117] = ld[117] * id[24];
    ld[130] = ld[130] - l[126] * ld[71] - l[127] * ld[72] - l[128] * ld[73] - l[129] * ld[74];
    l[130] = ld[130] * id[24];
    ld[144] = ld[144] - l[140] * ld[71] - l[141] * ld[72] - l[142] * ld[73] - l[143] * ld[74];
    l[144] = ld[144] * id[24];
    ld[159] = ld[159] - l[155] * ld[71] - l[156] * ld[72] - l[157] * ld[73] - l[158] * ld[74];
    l[159] = ld[159] * id[24];
    ld[175] = ld[175] - l[171] * ld[71] - l[172] * ld[72] - l[173] * ld[73] - l[174] * ld[74];
    l[175] = ld[175] * id[24];
    ld[192] = ld[192] - l[188] * ld[71] - l[189] * ld[72] - l[190] * ld[73] - l[191] * ld[74];
    l[192] = ld[192] * id[24];
    ld[210] = ld[210] - l[206] * ld[71] - l[207] * ld[72] - l[208] * ld[73] - l[209] * ld[74];
    l[210] = ld[210] * id[24];
    ld[229] = ld[229] - l[225] * ld[71] - l[226] * ld[72] - l[227] * ld[73] - l[228] * ld[74];
    l[229] = ld[229] * id[24];
    ld[249] = ld[249] - l[245] * ld[71] - l[246] * ld[72] - l[247] * ld[73] - l[248] * ld[74];
    l[249] = ld[249] * id[24];
    ld[270] = ld[270] - l[266] * ld[71] - l[267] * ld[72] - l[268] * ld[73] - l[269] * ld[74];
    l[270] = ld[270] * id[24];
    ld[292] = ld[292] - l[288] * ld[71] - l[289] * ld[72] - l[290] * ld[73] - l[291] * ld[74];
    l[292] = ld[292] * id[24];
    ld[315] = ld[315] - l[311] * ld[71] - l[312] * ld[72] - l[313] * ld[73] - l[314] * ld[74];
    l[315] = ld[315] * id[24];
    d = a[25] - l[75] * ld[75] - l[76] * ld[76] - l[77] * ld[77] - l[78] * ld[78] - l[79] * ld[79] - l[80] * ld[80] - l[81] * ld[81] - l[82] * ld[82] - l[83] * ld[83] - l[84] * ld[84];
    id[25] = 1 / d;
    ld[95] = ld[95] - l[85] * ld[75] - l[86] * ld[76] - l[87] * ld[77] - l[88] * ld[78] - l[89] * ld[79] - l[90] * ld[80] - l[91] * ld[81] - l[92] * ld[82] - l[93] * ld[83] - l[94] * ld[84];
    l[95] = ld[95] * id[25];
    ld[106] = ld[106] - l[96] * ld[75] - l[97] * ld[76] - l[98] * ld[77] - l[99] * ld[78] - l[100] * ld[79] - l[101] * ld[80] - l[102] * ld[81] - l[103] * ld[82] - l[104] * ld[83] - l[105] * ld[84];
    l[106] = ld[106] * id[25];
    ld[118] = ld[118] - l[108] * ld[75] - l[109] * ld[76] - l[110] * ld[77] - l[111] * ld[78] - l[112] * ld[79] - l[113] * ld[80] - l[114] * ld[81] - l[115] * ld[82] - l[116] * ld[83] - l[117] * ld[84];
    l[118] = ld[118] * id[25];
    ld[131] = ld[131] - l[121] * ld[75] - l[122] * ld[76] - l[123] * ld[77] - l[124] * ld[78] - l[125] * ld[79] - l[126] * ld[80] - l[127] * ld[81] - l[128] * ld[82] - l[129] * ld[83] - l[130] * ld[84];
    l[131] = ld[131] * id[25];
    ld[145] = ld[145] - l[140] * ld[80] - l[141] * ld[81] - l[142] * ld[82] - l[143] * ld[83] - l[144] * ld[84];
    l[145] = ld[145] * id[25];
    ld[160] = ld[160] - l[155] * ld[80] - l[156] * ld[81] - l[157] * ld[82] - l[158] * ld[83] - l[159] * ld[84];
    l[160] = ld[160] * id[25];
    ld[176] = ld[176] - l[171] * ld[80] - l[172] * ld[81] - l[173] * ld[82] - l[174] * ld[83] - l[175] * ld[84];
    l[176] = ld[176] * id[25];
    ld[193] = ld[193] - l[188] * ld[80] - l[189] * ld[81] - l[190] * ld[82] - l[191] * ld[83] - l[192] * ld[84];
    l[193] = ld[193] * id[25];
    ld[211] = ld[211] - l[206] * ld[80] - l[207] * ld[81] - l[208] * ld[82] - l[209] * ld[83] - l[210] * ld[84];
    l[211] = ld[211] * id[25];
    ld[230] = ld[230] - l[225] * ld[80] - l[226] * ld[81] - l[227] * ld[82] - l[228] * ld[83] - l[229] * ld[84];
    l[230] = ld[230] * id[25];
    ld[250] = ld[250] - l[245] * ld[80] - l[246] * ld[81] - l[247] * ld[82] - l[248] * ld[83] - l[249] * ld[84];
    l[250] = ld[250] * id[25];
    ld[271] = ld[271] - l[266] * ld[80] - l[267] * ld[81] - l[268] * ld[82] - l[269] * ld[83] - l[270] * ld[84];
    l[271] = ld[271] * id[25];
    ld[293] = ld[293] - l[288] * ld[80] - l[289] * ld[81] - l[290] * ld[82] - l[291] * ld[83] - l[292] * ld[84];
    l[293] = ld[293] * id[25];
    ld[316] = ld[316] - l[311] * ld[80] - l[312] * ld[81] - l[313] * ld[82] - l[314] * ld[83] - l[315] * ld[84];
    l[316] = ld[316] * id[25];
    d = a[26] - l[85] * ld[85] - l[86] * ld[86] - l[87] * ld[87] - l[88] * ld[88] - l[89] * ld[89] - l[90] * ld[90] - l[91] * ld[91] - l[92] * ld[92] - l[93] * ld[93] - l[94] * ld[94] - l[95] * ld[95];
    id[26] = 1 / d;
    ld[107] = ld[107] - l[96] * ld[85] - l[97] * ld[86] - l[98] * ld[87] - l[99] * ld[88] - l[100] * ld[89] - l[101] * ld[90] - l[102] * ld[91] - l[103] * ld[92] - l[104] * ld[93] - l[105] * ld[94] - l[106] * ld[95];
    l[107] = ld[107] * id[26];
    ld[119] = ld[119] - l[108] * ld[85] - l[109] * ld[86] - l[110] * ld[87] - l[111] * ld[88] - l[112] * ld[89] - l[113] * ld[90] - l[114] * ld[91] - l[115] * ld[92] - l[116] * ld[93] - l[117] * ld[94] - l[118] * ld[95];
    l[119] = ld[119] * id[26];
    ld[132] = ld[132] - l[121] * ld[85] - l[122] * ld[86] - l[123] * ld[87] - l[124] * ld[88] - l[125] * ld[89] - l[126] * ld[90] - l[127] * ld[91] - l[128] * ld[92] - l[129] * ld[93] - l[130] * ld[94] - l[131] * ld[95];
    l[132] = ld[132] * id[26];
    ld[146] = ld[146] - l[140] * ld[90] - l[141] * ld[91] - l[142] * ld[92] - l[143] * ld[93] - l[144] * ld[94] - l[145] * ld[95];
    l[146] = ld[146] * id[26];
    ld[161] = ld[161] - l[155] * ld[90] - l[156] * ld[91] - l[157] * ld[92] - l[158] * ld[93] - l[159] * ld[94] - l[160] * ld[95];
    l[161] = ld[161] * id[26];
    ld[177] = ld[177] - l[171] * ld[90] - l[172] * ld[91] - l[173] * ld[92] - l[174] * ld[93] - l[175] * ld[94] - l[176] * ld[95];
    l[177] = ld[177] * id[26];
    ld[194] = ld[194] - l[188] * ld[90] - l[189] * ld[91] - l[190] * ld[92] - l[191] * ld[93] - l[192] * ld[94] - l[193] * ld[95];
    l[194] = ld[194] * id[26];
    ld[212] = ld[212] - l[206] * ld[90] - l[207] * ld[91] - l[208] * ld[92] - l[209] * ld[93] - l[210] * ld[94] - l[211] * ld[95];
    l[212] = ld[212] * id[26];
    ld[231] = ld[231] - l[225] * ld[90] - l[226] * ld[91] - l[227] * ld[92] - l[228] * ld[93] - l[229] * ld[94] - l[230] * ld[95];
    l[231] = ld[231] * id[26];
    ld[251] = ld[251] - l[245] * ld[90] - l[246] * ld[91] - l[247] * ld[92] - l[248] * ld[93] - l[249] * ld[94] - l[250] * ld[95];
    l[251] = ld[251] * id[26];
    ld[272] = ld[272] - l[266] * ld[90] - l[267] * ld[91] - l[268] * ld[92] - l[269] * ld[93] - l[270] * ld[94] - l[271] * ld[95];
    l[272] = ld[272] * id[26];
    ld[294] = ld[294] - l[288] * ld[90] - l[289] * ld[91] - l[290] * ld[92] - l[291] * ld[93] - l[292] * ld[94] - l[293] * ld[95];
    l[294] = ld[294] * id[26];
    ld[317] = ld[317] - l[311] * ld[90] - l[312] * ld[91] - l[313] * ld[92] - l[314] * ld[93] - l[315] * ld[94] - l[316] * ld[95];
    l[317] = ld[317] * id[26];
    d = a[27] - l[96] * ld[96] - l[97] * ld[97] - l[98] * ld[98] - l[99] * ld[99] - l[100] * ld[100] - l[101] * ld[101] - l[102] * ld[102] - l[103] * ld[103] - l[104] * ld[104] - l[105] * ld[105] - l[106] * ld[106] - l[107] * ld[107];
    id[27] = 1 / d;
    ld[120] = ld[120] - l[108] * ld[96] - l[109] * ld[97] - l[110] * ld[98] - l[111] * ld[99] - l[112] * ld[100] - l[113] * ld[101] - l[114] * ld[102] - l[115] * ld[103] - l[116] * ld[104] - l[117] * ld[105] - l[118] * ld[106] - l[119] * ld[107];
    l[120] = ld[120] * id[27];
    ld[133] = ld[133] - l[121] * ld[96] - l[122] * ld[97] - l[123] * ld[98] - l[124] * ld[99] - l[125] * ld[100] - l[126] * ld[101] - l[127] * ld[102] - l[128] * ld[103] - l[129] * ld[104] - l[130] * ld[105] - l[131] * ld[106] - l[132] * ld[107];
    l[133] = ld[133] * id[27];
    ld[147] = ld[147] - l[140] * ld[101] - l[141] * ld[102] - l[142] * ld[103] - l[143] * ld[104] - l[144] * ld[105] - l[145] * ld[106] - l[146] * ld[107];
    l[147] = ld[147] * id[27];
    ld[162] = ld[162] - l[155] * ld[101] - l[156] * ld[102] - l[157] * ld[103] - l[158] * ld[104] - l[159] * ld[105] - l[160] * ld[106] - l[161] * ld[107];
    l[162] = ld[162] * id[27];
    ld[178] = ld[178] - l[171] * ld[101] - l[172] * ld[102] - l[173] * ld[103] - l[174] * ld[104] - l[175] * ld[105] - l[176] * ld[106] - l[177] * ld[107];
    l[178] = ld[178] * id[27];
    ld[195] = ld[195] - l[188] * ld[101] - l[189] * ld[102] - l[190] * ld[103] - l[191] * ld[104] - l[192] * ld[105] - l[193] * ld[106] - l[194] * ld[107];
    l[195] = ld[195] * id[27];
    ld[213] = ld[213] - l[206] * ld[101] - l[207] * ld[102] - l[208] * ld[103] - l[209] * ld[104] - l[210] * ld[105] - l[211] * ld[106] - l[212] * ld[107];
    l[213] = ld[213] * id[27];
    ld[232] = ld[232] - l[225] * ld[101] - l[226] * ld[102] - l[227] * ld[103] - l[228] * ld[104] - l[229] * ld[105] - l[230] * ld[106] - l[231] * ld[107];
    l[232] = ld[232] * id[27];
    ld[252] = ld[252] - l[245] * ld[101] - l[246] * ld[102] - l[247] * ld[103] - l[248] * ld[104] - l[249] * ld[105] - l[250] * ld[106] - l[251] * ld[107];
    l[252] = ld[252] * id[27];
    ld[273] = ld[273] - l[266] * ld[101] - l[267] * ld[102] - l[268] * ld[103] - l[269] * ld[104] - l[270] * ld[105] - l[271] * ld[106] - l[272] * ld[107];
    l[273] = ld[273] * id[27];
    ld[295] = ld[295] - l[288] * ld[101] - l[289] * ld[102] - l[290] * ld[103] - l[291] * ld[104] - l[292] * ld[105] - l[293] * ld[106] - l[294] * ld[107];
    l[295] = ld[295] * id[27];
    ld[318] = ld[318] - l[311] * ld[101] - l[312] * ld[102] - l[313] * ld[103] - l[314] * ld[104] - l[315] * ld[105] - l[316] * ld[106] - l[317] * ld[107];
    l[318] = ld[318] * id[27];
    d = a[28] - l[108] * ld[108] - l[109] * ld[109] - l[110] * ld[110] - l[111] * ld[111] - l[112] * ld[112] - l[113] * ld[113] - l[114] * ld[114] - l[115] * ld[115] - l[116] * ld[116] - l[117] * ld[117] - l[118] * ld[118] - l[119] * ld[119] - l[120] * ld[120];
    id[28] = 1 / d;
    ld[134] = ld[134] - l[121] * ld[108] - l[122] * ld[109] - l[123] * ld[110] - l[124] * ld[111] - l[125] * ld[112] - l[126] * ld[113] - l[127] * ld[114] - l[128] * ld[115] - l[129] * ld[116] - l[130] * ld[117] - l[131] * ld[118] - l[132] * ld[119] - l[133] * ld[120];
    l[134] = ld[134] * id[28];
    ld[148] = ld[148] - l[140] * ld[113] - l[141] * ld[114] - l[142] * ld[115] - l[143] * ld[116] - l[144] * ld[117] - l[145] * ld[118] - l[146] * ld[119] - l[147] * ld[120];
    l[148] = ld[148] * id[28];
    ld[163] = ld[163] - l[155] * ld[113] - l[156] * ld[114] - l[157] * ld[115] - l[158] * ld[116] - l[159] * ld[117] - l[160] * ld[118] - l[161] * ld[119] - l[162] * ld[120];
    l[163] = ld[163] * id[28];
    ld[179] = ld[179] - l[171] * ld[113] - l[172] * ld[114] - l[173] * ld[115] - l[174] * ld[116] - l[175] * ld[117] - l[176] * ld[118] - l[177] * ld[119] - l[178] * ld[120];
    l[179] = ld[179] * id[28];
    ld[196] = ld[196] - l[188] * ld[113] - l[189] * ld[114] - l[190] * ld[115] - l[191] * ld[116] - l[192] * ld[117] - l[193] * ld[118] - l[194] * ld[119] - l[195] * ld[120];
    l[196] = ld[196] * id[28];
    ld[214] = ld[214] - l[206] * ld[113] - l[207] * ld[114] - l[208] * ld[115] - l[209] * ld[116] - l[210] * ld[117] - l[211] * ld[118] - l[212] * ld[119] - l[213] * ld[120];
    l[214] = ld[214] * id[28];
    ld[233] = ld[233] - l[225] * ld[113] - l[226] * ld[114] - l[227] * ld[115] - l[228] * ld[116] - l[229] * ld[117] - l[230] * ld[118] - l[231] * ld[119] - l[232] * ld[120];
    l[233] = ld[233] * id[28];
    ld[253] = ld[253] - l[245] * ld[113] - l[246] * ld[114] - l[247] * ld[115] - l[248] * ld[116] - l[249] * ld[117] - l[250] * ld[118] - l[251] * ld[119] - l[252] * ld[120];
    l[253] = ld[253] * id[28];
    ld[274] = ld[274] - l[266] * ld[113] - l[267] * ld[114] - l[268] * ld[115] - l[269] * ld[116] - l[270] * ld[117] - l[271] * ld[118] - l[272] * ld[119] - l[273] * ld[120];
    l[274] = ld[274] * id[28];
    ld[296] = ld[296] - l[288] * ld[113] - l[289] * ld[114] - l[290] * ld[115] - l[291] * ld[116] - l[292] * ld[117] - l[293] * ld[118] - l[294] * ld[119] - l[295] * ld[120];
    l[296] = ld[296] * id[28];
    ld[319] = ld[319] - l[311] * ld[113] - l[312] * ld[114] - l[313] * ld[115] - l[314] * ld[116] - l[315] * ld[117] - l[316] * ld[118] - l[317] * ld[119] - l[318] * ld[120];
    l[319] = ld[319] * id[28];
    d = a[29] - l[121] * ld[121] - l[122] * ld[122] - l[123] * ld[123] - l[124] * ld[124] - l[125] * ld[125] - l[126] * ld[126] - l[127] * ld[127] - l[128] * ld[128] - l[129] * ld[129] - l[130] * ld[130] - l[131] * ld[131] - l[132] * ld[132] - l[133] * ld[133] - l[134] * ld[134];
    id[29] = 1 / d;
    ld[149] = ld[149] - l[140] * ld[126] - l[141] * ld[127] - l[142] * ld[128] - l[143] * ld[129] - l[144] * ld[130] - l[145] * ld[131] - l[146] * ld[132] - l[147] * ld[133] - l[148] * ld[134];
    l[149] = ld[149] * id[29];
    ld[164] = ld[164] - l[155] * ld[126] - l[156] * ld[127] - l[157] * ld[128] - l[158] * ld[129] - l[159] * ld[130] - l[160] * ld[131] - l[161] * ld[132] - l[162] * ld[133] - l[163] * ld[134];
    l[164] = ld[164] * id[29];
    ld[180] = ld[180] - l[171] * ld[126] - l[172] * ld[127] - l[173] * ld[128] - l[174] * ld[129] - l[175] * ld[130] - l[176] * ld[131] - l[177] * ld[132] - l[178] * ld[133] - l[179] * ld[134];
    l[180] = ld[180] * id[29];
    ld[197] = ld[197] - l[188] * ld[126] - l[189] * ld[127] - l[190] * ld[128] - l[191] * ld[129] - l[192] * ld[130] - l[193] * ld[131] - l[194] * ld[132] - l[195] * ld[133] - l[196] * ld[134];
    l[197] = ld[197] * id[29];
    ld[215] = ld[215] - l[206] * ld[126] - l[207] * ld[127] - l[208] * ld[128] - l[209] * ld[129] - l[210] * ld[130] - l[211] * ld[131] - l[212] * ld[132] - l[213] * ld[133] - l[214] * ld[134];
    l[215] = ld[215] * id[29];
    ld[234] = ld[234] - l[225] * ld[126] - l[226] * ld[127] - l[227] * ld[128] - l[228] * ld[129] - l[229] * ld[130] - l[230] * ld[131] - l[231] * ld[132] - l[232] * ld[133] - l[233] * ld[134];
    l[234] = ld[234] * id[29];
    ld[254] = ld[254] - l[245] * ld[126] - l[246] * ld[127] - l[247] * ld[128] - l[248] * ld[129] - l[249] * ld[130] - l[250] * ld[131] - l[251] * ld[132] - l[252] * ld[133] - l[253] * ld[134];
    l[254] = ld[254] * id[29];
    ld[275] = ld[275] - l[266] * ld[126] - l[267] * ld[127] - l[268] * ld[128] - l[269] * ld[129] - l[270] * ld[130] - l[271] * ld[131] - l[272] * ld[132] - l[273] * ld[133] - l[274] * ld[134];
    l[275] = ld[275] * id[29];
    ld[297] = ld[297] - l[288] * ld[126] - l[289] * ld[127] - l[290] * ld[128] - l[291] * ld[129] - l[292] * ld[130] - l[293] * ld[131] - l[294] * ld[132] - l[295] * ld[133] - l[296] * ld[134];
    l[297] = ld[297] * id[29];
    ld[320] = ld[320] - l[311] * ld[126] - l[312] * ld[127] - l[313] * ld[128] - l[314] * ld[129] - l[315] * ld[130] - l[316] * ld[131] - l[317] * ld[132] - l[318] * ld[133] - l[319] * ld[134];
    l[320] = ld[320] * id[29];
    d = a[30] - l[135] * ld[135] - l[136] * ld[136] - l[137] * ld[137] - l[138] * ld[138] - l[139] * ld[139] - l[140] * ld[140] - l[141] * ld[141] - l[142] * ld[142] - l[143] * ld[143] - l[144] * ld[144] - l[145] * ld[145] - l[146] * ld[146] - l[147] * ld[147] - l[148] * ld[148] - l[149] * ld[149];
    id[30] = 1 / d;
    ld[165] = ld[165] - l[150] * ld[135] - l[151] * ld[136] - l[152] * ld[137] - l[153] * ld[138] - l[154] * ld[139] - l[155] * ld[140] - l[156] * ld[141] - l[157] * ld[142] - l[158] * ld[143] - l[159] * ld[144] - l[160] * ld[145] - l[161] * ld[146] - l[162] * ld[147] - l[163] * ld[148] - l[164] * ld[149];
    l[165] = ld[165] * id[30];
    ld[181] = ld[181] - l[166] * ld[135] - l[167] * ld[136] - l[168] * ld[137] - l[169] * ld[138] - l[170] * ld[139] - l[171] * ld[140] - l[172] * ld[141] - l[173] * ld[142] - l[174] * ld[143] - l[175] * ld[144] - l[176] * ld[145] - l[177] * ld[146] - l[178] * ld[147] - l[179] * ld[148] - l[180] * ld[149];
    l[181] = ld[181] * id[30];
    ld[198] = ld[198] - l[183] * ld[135] - l[184] * ld[136] - l[185] * ld[137] - l[186] * ld[138] - l[187] * ld[139] - l[188] * ld[140] - l[189] * ld[141] - l[190] * ld[142] - l[191] * ld[143] - l[192] * ld[144] - l[193] * ld[145] - l[194] * ld[146] - l[195] * ld[147] - l[196] * ld[148] - l[197] * ld[149];
    l[198] = ld[198] * id[30];
    ld[216] = ld[216] - l[201] * ld[135] - l[202] * ld[136] - l[203] * ld[137] - l[204] * ld[138] - l[205] * ld[139] - l[206] * ld[140] - l[207] * ld[141] - l[208] * ld[142] - l[209] * ld[143] - l[210] * ld[144] - l[211] * ld[145] - l[212] * ld[146] - l[213] * ld[147] - l[214] * ld[148] - l[215] * ld[149];
    l[216] = ld[216] * id[30];
    ld[235] = ld[235] - l[225] * ld[140] - l[226] * ld[141] - l[227] * ld[142] - l[228] * ld[143] - l[229] * ld[144] - l[230] * ld[145] - l[231] * ld[146] - l[232] * ld[147] - l[233] * ld[148] - l[234] * ld[149];
    l[235] = ld[235] * id[30];
    ld[255] = ld[255] - l[245] * ld[140] - l[246] * ld[141] - l[247] * ld[142] - l[248] * ld[143] - l[249] * ld[144] - l[250] * ld[145] - l[251] * ld[146] - l[252] * ld[147] - l[253] * ld[148] - l[254] * ld[149];
    l[255] = ld[255] * id[30];
    ld[276] = ld[276] - l[266] * ld[140] - l[267] * ld[141] - l[268] * ld[142] - l[269] * ld[143] - l[270] * ld[144] - l[271] * ld[145] - l[272] * ld[146] - l[273] * ld[147] - l[274] * ld[148] - l[275] * ld[149];
    l[276] = ld[276] * id[30];
    ld[298] = ld[298] - l[288] * ld[140] - l[289] * ld[141] - l[290] * ld[142] - l[291] * ld[143] - l[292] * ld[144] - l[293] * ld[145] - l[294] * ld[146] - l[295] * ld[147] - l[296] * ld[148] - l[297] * ld[149];
    l[298] = ld[298] * id[30];
    ld[321] = ld[321] - l[311] * ld[140] - l[312] * ld[141] - l[313] * ld[142] - l[314] * ld[143] - l[315] * ld[144] - l[316] * ld[145] - l[317] * ld[146] - l[318] * ld[147] - l[319] * ld[148] - l[320] * ld[149];
    l[321] = ld[321] * id[30];
    d = a[31] - l[150] * ld[150] - l[151] * ld[151] - l[152] * ld[152] - l[153] * ld[153] - l[154] * ld[154] - l[155] * ld[155] - l[156] * ld[156] - l[157] * ld[157] - l[158] * ld[158] - l[159] * ld[159] - l[160] * ld[160] - l[161] * ld[161] - l[162] * ld[162] - l[163] * ld[163] - l[164] * ld[164] - l[165] * ld[165];
    id[31] = 1 / d;
    ld[182] = ld[182] - l[166] * ld[150] - l[167] * ld[151] - l[168] * ld[152] - l[169] * ld[153] - l[170] * ld[154] - l[171] * ld[155] - l[172] * ld[156] - l[173] * ld[157] - l[174] * ld[158] - l[175] * ld[159] - l[176] * ld[160] - l[177] * ld[161] - l[178] * ld[162] - l[179] * ld[163] - l[180] * ld[164] - l[181] * ld[165];
    l[182] = ld[182] * id[31];
    ld[199] = ld[199] - l[183] * ld[150] - l[184] * ld[151] - l[185] * ld[152] - l[186] * ld[153] - l[187] * ld[154] - l[188] * ld[155] - l[189] * ld[156] - l[190] * ld[157] - l[191] * ld[158] - l[192] * ld[159] - l[193] * ld[160] - l[194] * ld[161] - l[195] * ld[162] - l[196] * ld[163] - l[197] * ld[164] - l[198] * ld[165];
    l[199] = ld[199] * id[31];
    ld[217] = ld[217] - l[201] * ld[150] - l[202] * ld[151] - l[203] * ld[152] - l[204] * ld[153] - l[205] * ld[154] - l[206] * ld[155] - l[207] * ld[156] - l[208] * ld[157] - l[209] * ld[158] - l[210] * ld[159] - l[211] * ld[160] - l[212] * ld[161] - l[213] * ld[162] - l[214] * ld[163] - l[215] * ld[164] - l[216] * ld[165];
    l[217] = ld[217] * id[31];
    ld[236] = ld[236] - l[225] * ld[155] - l[226] * ld[156] - l[227] * ld[157] - l[228] * ld[158] - l[229] * ld[159] - l[230] * ld[160] - l[231] * ld[161] - l[232] * ld[162] - l[233] * ld[163] - l[234] * ld[164] - l[235] * ld[165];
    l[236] = ld[236] * id[31];
    ld[256] = ld[256] - l[245] * ld[155] - l[246] * ld[156] - l[247] * ld[157] - l[248] * ld[158] - l[249] * ld[159] - l[250] * ld[160] - l[251] * ld[161] - l[252] * ld[162] - l[253] * ld[163] - l[254] * ld[164] - l[255] * ld[165];
    l[256] = ld[256] * id[31];
    ld[277] = ld[277] - l[266] * ld[155] - l[267] * ld[156] - l[268] * ld[157] - l[269] * ld[158] - l[270] * ld[159] - l[271] * ld[160] - l[272] * ld[161] - l[273] * ld[162] - l[274] * ld[163] - l[275] * ld[164] - l[276] * ld[165];
    l[277] = ld[277] * id[31];
    ld[299] = ld[299] - l[288] * ld[155] - l[289] * ld[156] - l[290] * ld[157] - l[291] * ld[158] - l[292] * ld[159] - l[293] * ld[160] - l[294] * ld[161] - l[295] * ld[162] - l[296] * ld[163] - l[297] * ld[164] - l[298] * ld[165];
    l[299] = ld[299] * id[31];
    ld[322] = ld[322] - l[311] * ld[155] - l[312] * ld[156] - l[313] * ld[157] - l[314] * ld[158] - l[315] * ld[159] - l[316] * ld[160] - l[317] * ld[161] - l[318] * ld[162] - l[319] * ld[163] - l[320] * ld[164] - l[321] * ld[165];
    l[322] = ld[322] * id[31];
    d = a[32] - l[166] * ld[166] - l[167] * ld[167] - l[168] * ld[168] - l[169] * ld[169] - l[170] * ld[170] - l[171] * ld[171] - l[172] * ld[172] - l[173] * ld[173] - l[174] * ld[174] - l[175] * ld[175] - l[176] * ld[176] - l[177] * ld[177] - l[178] * ld[178] - l[179] * ld[179] - l[180] * ld[180] - l[181] * ld[181] - l[182] * ld[182];
    id[32] = 1 / d;
    ld[200] = ld[200] - l[183] * ld[166] - l[184] * ld[167] - l[185] * ld[168] - l[186] * ld[169] - l[187] * ld[170] - l[188] * ld[171] - l[189] * ld[172] - l[190] * ld[173] - l[191] * ld[174] - l[192] * ld[175] - l[193] * ld[176] - l[194] * ld[177] - l[195] * ld[178] - l[196] * ld[179] - l[197] * ld[180] - l[198] * ld[181] - l[199] * ld[182];
    l[200] = ld[200] * id[32];
    ld[218] = ld[218] - l[201] * ld[166] - l[202] * ld[167] - l[203] * ld[168] - l[204] * ld[169] - l[205] * ld[170] - l[206] * ld[171] - l[207] * ld[172] - l[208] * ld[173] - l[209] * ld[174] - l[210] * ld[175] - l[211] * ld[176] - l[212] * ld[177] - l[213] * ld[178] - l[214] * ld[179] - l[215] * ld[180] - l[216] * ld[181] - l[217] * ld[182];
    l[218] = ld[218] * id[32];
    ld[237] = ld[237] - l[225] * ld[171] - l[226] * ld[172] - l[227] * ld[173] - l[228] * ld[174] - l[229] * ld[175] - l[230] * ld[176] - l[231] * ld[177] - l[232] * ld[178] - l[233] * ld[179] - l[234] * ld[180] - l[235] * ld[181] - l[236] * ld[182];
    l[237] = ld[237] * id[32];
    ld[257] = ld[257] - l[245] * ld[171] - l[246] * ld[172] - l[247] * ld[173] - l[248] * ld[174] - l[249] * ld[175] - l[250] * ld[176] - l[251] * ld[177] - l[252] * ld[178] - l[253] * ld[179] - l[254] * ld[180] - l[255] * ld[181] - l[256] * ld[182];
    l[257] = ld[257] * id[32];
    ld[278] = ld[278] - l[266] * ld[171] - l[267] * ld[172] - l[268] * ld[173] - l[269] * ld[174] - l[270] * ld[175] - l[271] * ld[176] - l[272] * ld[177] - l[273] * ld[178] - l[274] * ld[179] - l[275] * ld[180] - l[276] * ld[181] - l[277] * ld[182];
    l[278] = ld[278] * id[32];
    ld[300] = ld[300] - l[288] * ld[171] - l[289] * ld[172] - l[290] * ld[173] - l[291] * ld[174] - l[292] * ld[175] - l[293] * ld[176] - l[294] * ld[177] - l[295] * ld[178] - l[296] * ld[179] - l[297] * ld[180] - l[298] * ld[181] - l[299] * ld[182];
    l[300] = ld[300] * id[32];
    ld[323] = ld[323] - l[311] * ld[171] - l[312] * ld[172] - l[313] * ld[173] - l[314] * ld[174] - l[315] * ld[175] - l[316] * ld[176] - l[317] * ld[177] - l[318] * ld[178] - l[319] * ld[179] - l[320] * ld[180] - l[321] * ld[181] - l[322] * ld[182];
    l[323] = ld[323] * id[32];
    d = a[33] - l[183] * ld[183] - l[184] * ld[184] - l[185] * ld[185] - l[186] * ld[186] - l[187] * ld[187] - l[188] * ld[188] - l[189] * ld[189] - l[190] * ld[190] - l[191] * ld[191] - l[192] * ld[192] - l[193] * ld[193] - l[194] * ld[194] - l[195] * ld[195] - l[196] * ld[196] - l[197] * ld[197] - l[198] * ld[198] - l[199] * ld[199] - l[200] * ld[200];
    id[33] = 1 / d;
    ld[219] = ld[219] - l[201] * ld[183] - l[202] * ld[184] - l[203] * ld[185] - l[204] * ld[186] - l[205] * ld[187] - l[206] * ld[188] - l[207] * ld[189] - l[208] * ld[190] - l[209] * ld[191] - l[210] * ld[192] - l[211] * ld[193] - l[212] * ld[194] - l[213] * ld[195] - l[214] * ld[196] - l[215] * ld[197] - l[216] * ld[198] - l[217] * ld[199] - l[218] * ld[200];
    l[219] = ld[219] * id[33];
    ld[238] = ld[238] - l[225] * ld[188] - l[226] * ld[189] - l[227] * ld[190] - l[228] * ld[191] - l[229] * ld[192] - l[230] * ld[193] - l[231] * ld[194] - l[232] * ld[195] - l[233] * ld[196] - l[234] * ld[197] - l[235] * ld[198] - l[236] * ld[199] - l[237] * ld[200];
    l[238] = ld[238] * id[33];
    ld[258] = ld[258] - l[245] * ld[188] - l[246] * ld[189] - l[247] * ld[190] - l[248] * ld[191] - l[249] * ld[192] - l[250] * ld[193] - l[251] * ld[194] - l[252] * ld[195] - l[253] * ld[196] - l[254] * ld[197] - l[255] * ld[198] - l[256] * ld[199] - l[257] * ld[200];
    l[258] = ld[258] * id[33];
    ld[279] = ld[279] - l[266] * ld[188] - l[267] * ld[189] - l[268] * ld[190] - l[269] * ld[191] - l[270] * ld[192] - l[271] * ld[193] - l[272] * ld[194] - l[273] * ld[195] - l[274] * ld[196] - l[275] * ld[197] - l[276] * ld[198] - l[277] * ld[199] - l[278] * ld[200];
    l[279] = ld[279] * id[33];
    ld[301] = ld[301] - l[288] * ld[188] - l[289] * ld[189] - l[290] * ld[190] - l[291] * ld[191] - l[292] * ld[192] - l[293] * ld[193] - l[294] * ld[194] - l[295] * ld[195] - l[296] * ld[196] - l[297] * ld[197] - l[298] * ld[198] - l[299] * ld[199] - l[300] * ld[200];
    l[301] = ld[301] * id[33];
    ld[324] = ld[324] - l[311] * ld[188] - l[312] * ld[189] - l[313] * ld[190] - l[314] * ld[191] - l[315] * ld[192] - l[316] * ld[193] - l[317] * ld[194] - l[318] * ld[195] - l[319] * ld[196] - l[320] * ld[197] - l[321] * ld[198] - l[322] * ld[199] - l[323] * ld[200];
    l[324] = ld[324] * id[33];
    d = a[34] - l[201] * ld[201] - l[202] * ld[202] - l[203] * ld[203] - l[204] * ld[204] - l[205] * ld[205] - l[206] * ld[206] - l[207] * ld[207] - l[208] * ld[208] - l[209] * ld[209] - l[210] * ld[210] - l[211] * ld[211] - l[212] * ld[212] - l[213] * ld[213] - l[214] * ld[214] - l[215] * ld[215] - l[216] * ld[216] - l[217] * ld[217] - l[218] * ld[218] - l[219] * ld[219];
    id[34] = 1 / d;
    ld[239] = ld[239] - l[225] * ld[206] - l[226] * ld[207] - l[227] * ld[208] - l[228] * ld[209] - l[229] * ld[210] - l[230] * ld[211] - l[231] * ld[212] - l[232] * ld[213] - l[233] * ld[214] - l[234] * ld[215] - l[235] * ld[216] - l[236] * ld[217] - l[237] * ld[218] - l[238] * ld[219];
    l[239] = ld[239] * id[34];
    ld[259] = ld[259] - l[245] * ld[206] - l[246] * ld[207] - l[247] * ld[208] - l[248] * ld[209] - l[249] * ld[210] - l[250] * ld[211] - l[251] * ld[212] - l[252] * ld[213] - l[253] * ld[214] - l[254] * ld[215] - l[255] * ld[216] - l[256] * ld[217] - l[257] * ld[218] - l[258] * ld[219];
    l[259] = ld[259] * id[34];
    ld[280] = ld[280] - l[266] * ld[206] - l[267] * ld[207] - l[268] * ld[208] - l[269] * ld[209] - l[270] * ld[210] - l[271] * ld[211] - l[272] * ld[212] - l[273] * ld[213] - l[274] * ld[214] - l[275] * ld[215] - l[276] * ld[216] - l[277] * ld[217] - l[278] * ld[218] - l[279] * ld[219];
    l[280] = ld[280] * id[34];
    ld[302] = ld[302] - l[288] * ld[206] - l[289] * ld[207] - l[290] * ld[208] - l[291] * ld[209] - l[292] * ld[210] - l[293] * ld[211] - l[294] * ld[212] - l[295] * ld[213] - l[296] * ld[214] - l[297] * ld[215] - l[298] * ld[216] - l[299] * ld[217] - l[300] * ld[218] - l[301] * ld[219];
    l[302] = ld[302] * id[34];
    ld[325] = ld[325] - l[311] * ld[206] - l[312] * ld[207] - l[313] * ld[208] - l[314] * ld[209] - l[315] * ld[210] - l[316] * ld[211] - l[317] * ld[212] - l[318] * ld[213] - l[319] * ld[214] - l[320] * ld[215] - l[321] * ld[216] - l[322] * ld[217] - l[323] * ld[218] - l[324] * ld[219];
    l[325] = ld[325] * id[34];
    d = a[35] - l[220] * ld[220] - l[221] * ld[221] - l[222] * ld[222] - l[223] * ld[223] - l[224] * ld[224] - l[225] * ld[225] - l[226] * ld[226] - l[227] * ld[227] - l[228] * ld[228] - l[229] * ld[229] - l[230] * ld[230] - l[231] * ld[231] - l[232] * ld[232] - l[233] * ld[233] - l[234] * ld[234] - l[235] * ld[235] - l[236] * ld[236] - l[237] * ld[237] - l[238] * ld[238] - l[239] * ld[239];
    id[35] = 1 / d;
    ld[260] = ld[260] - l[240] * ld[220] - l[241] * ld[221] - l[242] * ld[222] - l[243] * ld[223] - l[244] * ld[224] - l[245] * ld[225] - l[246] * ld[226] - l[247] * ld[227] - l[248] * ld[228] - l[249] * ld[229] - l[250] * ld[230] - l[251] * ld[231] - l[252] * ld[232] - l[253] * ld[233] - l[254] * ld[234] - l[255] * ld[235] - l[256] * ld[236] - l[257] * ld[237] - l[258] * ld[238] - l[259] * ld[239];
    l[260] = ld[260] * id[35];
    ld[281] = ld[281] - l[261] * ld[220] - l[262] * ld[221] - l[263] * ld[222] - l[264] * ld[223] - l[265] * ld[224] - l[266] * ld[225] - l[267] * ld[226] - l[268] * ld[227] - l[269] * ld[228] - l[270] * ld[229] - l[271] * ld[230] - l[272] * ld[231] - l[273] * ld[232] - l[274] * ld[233] - l[275] * ld[234] - l[276] * ld[235] - l[277] * ld[236] - l[278] * ld[237] - l[279] * ld[238] - l[280] * ld[239];
    l[281] = ld[281] * id[35];
    ld[303] = ld[303] - l[283] * ld[220] - l[284] * ld[221] - l[285] * ld[222] - l[286] * ld[223] - l[287] * ld[224] - l[288] * ld[225] - l[289] * ld[226] - l[290] * ld[227] - l[291] * ld[228] - l[292] * ld[229] - l[293] * ld[230] - l[294] * ld[231] - l[295] * ld[232] - l[296] * ld[233] - l[297] * ld[234] - l[298] * ld[235] - l[299] * ld[236] - l[300] * ld[237] - l[301] * ld[238] - l[302] * ld[239];
    l[303] = ld[303] * id[35];
    ld[326] = ld[326] - l[306] * ld[220] - l[307] * ld[221] - l[308] * ld[222] - l[309] * ld[223] - l[310] * ld[224] - l[311] * ld[225] - l[312] * ld[226] - l[313] * ld[227] - l[314] * ld[228] - l[315] * ld[229] - l[316] * ld[230] - l[317] * ld[231] - l[318] * ld[232] - l[319] * ld[233] - l[320] * ld[234] - l[321] * ld[235] - l[322] * ld[236] - l[323] * ld[237] - l[324] * ld[238] - l[325] * ld[239];
    l[326] = ld[326] * id[35];
    d = a[36] - l[240] * ld[240] - l[241] * ld[241] - l[242] * ld[242] - l[243] * ld[243] - l[244] * ld[244] - l[245] * ld[245] - l[246] * ld[246] - l[247] * ld[247] - l[248] * ld[248] - l[249] * ld[249] - l[250] * ld[250] - l[251] * ld[251] - l[252] * ld[252] - l[253] * ld[253] - l[254] * ld[254] - l[255] * ld[255] - l[256] * ld[256] - l[257] * ld[257] - l[258] * ld[258] - l[259] * ld[259] - l[260] * ld[260];
    id[36] = 1 / d;
    ld[282] = ld[282] - l[261] * ld[240] - l[262] * ld[241] - l[263] * ld[242] - l[264] * ld[243] - l[265] * ld[244] - l[266] * ld[245] - l[267] * ld[246] - l[268] * ld[247] - l[269] * ld[248] - l[270] * ld[249] - l[271] * ld[250] - l[272] * ld[251] - l[273] * ld[252] - l[274] * ld[253] - l[275] * ld[254] - l[276] * ld[255] - l[277] * ld[256] - l[278] * ld[257] - l[279] * ld[258] - l[280] * ld[259] - l[281] * ld[260];
    l[282] = ld[282] * id[36];
    ld[304] = ld[304] - l[283] * ld[240] - l[284] * ld[241] - l[285] * ld[242] - l[286] * ld[243] - l[287] * ld[244] - l[288] * ld[245] - l[289] * ld[246] - l[290] * ld[247] - l[291] * ld[248] - l[292] * ld[249] - l[293] * ld[250] - l[294] * ld[251] - l[295] * ld[252] - l[296] * ld[253] - l[297] * ld[254] - l[298] * ld[255] - l[299] * ld[256] - l[300] * ld[257] - l[301] * ld[258] - l[302] * ld[259] - l[303] * ld[260];
    l[304] = ld[304] * id[36];
    ld[327] = ld[327] - l[306] * ld[240] - l[307] * ld[241] - l[308] * ld[242] - l[309] * ld[243] - l[310] * ld[244] - l[311] * ld[245] - l[312] * ld[246] - l[313] * ld[247] - l[314] * ld[248] - l[315] * ld[249] - l[316] * ld[250] - l[317] * ld[251] - l[318] * ld[252] - l[319] * ld[253] - l[320] * ld[254] - l[321] * ld[255] - l[322] * ld[256] - l[323] * ld[257] - l[324] * ld[258] - l[325] * ld[259] - l[326] * ld[260];
    l[327] = ld[327] * id[36];
    d = a[37] - l[261] * ld[261] - l[262] * ld[262] - l[263] * ld[263] - l[264] * ld[264] - l[265] * ld[265] - l[266] * ld[266] - l[267] * ld[267] - l[268] * ld[268] - l[269] * ld[269] - l[270] * ld[270] - l[271] * ld[271] - l[272] * ld[272] - l[273] * ld[273] - l[274] * ld[274] - l[275] * ld[275] - l[276] * ld[276] - l[277] * ld[277] - l[278] * ld[278] - l[279] * ld[279] - l[280] * ld[280] - l[281] * ld[281] - l[282] * ld[282];
    id[37] = 1 / d;
    ld[305] = ld[305] - l[283] * ld[261] - l[284] * ld[262] - l[285] * ld[263] - l[286] * ld[264] - l[287] * ld[265] - l[288] * ld[266] - l[289] * ld[267] - l[290] * ld[268] - l[291] * ld[269] - l[292] * ld[270] - l[293] * ld[271] - l[294] * ld[272] - l[295] * ld[273] - l[296] * ld[274] - l[297] * ld[275] - l[298] * ld[276] - l[299] * ld[277] - l[300] * ld[278] - l[301] * ld[279] - l[302] * ld[280] - l[303] * ld[281] - l[304] * ld[282];
    l[305] = ld[305] * id[37];
    ld[328] = ld[328] - l[306] * ld[261] - l[307] * ld[262] - l[308] * ld[263] - l[309] * ld[264] - l[310] * ld[265] - l[311] * ld[266] - l[312] * ld[267] - l[313] * ld[268] - l[314] * ld[269] - l[315] * ld[270] - l[316] * ld[271] - l[317] * ld[272] - l[318] * ld[273] - l[319] * ld[274] - l[320] * ld[275] - l[321] * ld[276] - l[322] * ld[277] - l[323] * ld[278] - l[324] * ld[279] - l[325] * ld[280] - l[326] * ld[281] - l[327] * ld[282];
    l[328] = ld[328] * id[37];
    d = a[38] - l[283] * ld[283] - l[284] * ld[284] - l[285] * ld[285] - l[286] * ld[286] - l[287] * ld[287] - l[288] * ld[288] - l[289] * ld[289] - l[290] * ld[290] - l[291] * ld[291] - l[292] * ld[292] - l[293] * ld[293] - l[294] * ld[294] - l[295] * ld[295] - l[296] * ld[296] - l[297] * ld[297] - l[298] * ld[298] - l[299] * ld[299] - l[300] * ld[300] - l[301] * ld[301] - l[302] * ld[302] - l[303] * ld[303] - l[304] * ld[304] - l[305] * ld[305];
    id[38] = 1 / d;
    ld[329] = ld[329] - l[306] * ld[283] - l[307] * ld[284] - l[308] * ld[285] - l[309] * ld[286] - l[310] * ld[287] - l[311] * ld[288] - l[312] * ld[289] - l[313] * ld[290] - l[314] * ld[291] - l[315] * ld[292] - l[316] * ld[293] - l[317] * ld[294] - l[318] * ld[295] - l[319] * ld[296] - l[320] * ld[297] - l[321] * ld[298] - l[322] * ld[299] - l[323] * ld[300] - l[324] * ld[301] - l[325] * ld[302] - l[326] * ld[303] - l[327] * ld[304] - l[328] * ld[305];
    l[329] = ld[329] * id[38];
    d = a[39] - l[306] * ld[306] - l[307] * ld[307] - l[308] * ld[308] - l[309] * ld[309] - l[310] * ld[310] - l[311] * ld[311] - l[312] * ld[312] - l[313] * ld[313] - l[314] * ld[314] - l[315] * ld[315] - l[316] * ld[316] - l[317] * ld[317] - l[318] * ld[318] - l[319] * ld[319] - l[320] * ld[320] - l[321] * ld[321] - l[322] * ld[322] - l[323] * ld[323] - l[324] * ld[324] - l[325] * ld[325] - l[326] * ld[326] - l[327] * ld[327] - l[328] * ld[328] - l[329] * ld[329];
    id[39] = 1 / d;
    y[0] = b[0];
    y[1] = b[1] - l[0] * y[0];
    y[2] = b[2] - l[1] * y[0] - l[2] * y[1];
    y[3] = b[3];
    y[4] = b[4] - l[3] * y[3];
    y[5] = b[5] - l[4] * y[3] - l[5] * y[4];
    y[6] = b[6] - l[6] * y[0] - l[7] * y[1] - l[8] * y[2];
    y[7] = b[7] - l[9] * y[0] - l[10] * y[1] - l[11] * y[2] - l[12] * y[6];
    y[8] = b[8] - l[13] * y[3] - l[14] * y[4] - l[15] * y[5];
    y[9] = b[9] - l[16] * y[3] - l[17] * y[4] - l[18] * y[5] - l[19] * y[8];
    y[10] = b[10];
    y[11] = b[11] - l[20] * y[10];
    y[12] = b[12] - l[21] * y[10] - l[22] * y[11];
    y[13] = b[13];
    y[14] = b[14] - l[23] * y[13];
    y[15] = b[15] - l[24] * y[13] - l[25] * y[14];
    y[16] = b[16] - l[26] * y[10] - l[27] * y[11] - l[28] * y[12];
    y[17] = b[17] - l[29] * y[10] - l[30] * y[11] - l[31] * y[12] - l[32] * y[16];
    y[18] = b[18] - l[33] * y[13] - l[34] * y[14] - l[35] * y[15];
    y[19] = b[19] - l[36] * y[13] - l[37] * y[14] - l[38] * y[15] - l[39] * y[18];
    y[20] = b[20] - l[40] * y[0] - l[41] * y[1] - l[42] * y[2] - l[43] * y[6] - l[44] * y[7];
    y[21] = b[21] - l[45] * y[0] - l[46] * y[1] - l[47] * y[2] - l[48] * y[6] - l[49] * y[7] - l[50] * y[20];
    y[22] = b[22] - l[51] * y[0] - l[52] * y[1] - l[53] * y[2] - l[54] * y[6] - l[55] * y[7] - l[56] * y[20] - l[57] * y[21];
    y[23] = b[23] - l[58] * y[0] - l[59] * y[1] - l[60] * y[2] - l[61] * y[6] - l[62] * y[7] - l[63] * y[20] - l[64] * y[21] - l[65] * y[22];
    y[24] = b[24] - l[66] * y[0] - l[67] * y[1] - l[68] * y[2] - l[69] * y[6] - l[70] * y[7] - l[71] * y[20] - l[72] * y[21] - l[73] * y[22] - l[74] * y[23];
    y[25] = b[25] - l[75] * y[3] - l[76] * y[4] - l[77] * y[5] - l[78] * y[8] - l[79] * y[9] - l[80] * y[20] - l[81] * y[21] - l[82] * y[22] - l[83] * y[23] - l[84] * y[24];
    y[26] = b[26] - l[85] * y[3] - l[86] * y[4] - l[87] * y[5] - l[88] * y[8] - l[89] * y[9] - l[90] * y[20] - l[91] * y[21] - l[92] * y[22] - l[93] * y[23] - l[94] * y[24] - l[95] * y[25];
    y[27] = b[27] - l[96] * y[3] - l[97] * y[4] - l[98] * y[5] - l[99] * y[8] - l[100] * y[9] - l[101] * y[20] - l[102] * y[21] - l[103] * y[22] - l[104] * y[23] - l[105] * y[24] - l[106] * y[25] - l[107] * y[26];
    y[28] = b[28] - l[108] * y[3] - l[109] * y[4] - l[110] * y[5] - l[111] * y[8] - l[112] * y[9] - l[113] * y[20] - l[114] * y[21] - l[115] * y[22] - l[116] * y[23] - l[117] * y[24] - l[118] * y[25] - l[119] * y[26] - l[120] * y[27];
    y[29] = b[29] - l[121] * y[3] - l[122] * y[4] - l[123] * y[5] - l[124] * y[8] - l[125] * y[9] - l[126] * y[20] - l[127] * y[21] - l[128] * y[22] - l[129] * y[23] - l[130] * y[24] - l[131] * y[25] - l[132] * y[26] - l[133] * y[27] - l[134] * y[28];
    y[30] = b[30] - l[135] * y[10] - l[136] * y[11] - l[137] * y[12] - l[138] * y[16] - l[139] * y[17] - l[140] * y[20] - l[141] * y[21] - l[142] * y[22] - l[143] * y[23] - l[144] * y[24] - l[145] * y[25] - l[146] * y[26] - l[147] * y[27] - l[148] * y[28] - l[149] * y[29];
    y[31] = b[31] - l[150] * y[10] - l[151] * y[11] - l[152] * y[12] - l[153] * y[16] - l[154] * y[17] - l[155] * y[20] - l[156] * y[21] - l[157] * y[22] - l[158] * y[23] - l[159] * y[24] - l[160] * y[25] - l[161] * y[26] - l[162] * y[27] - l[163] * y[28] - l[164] * y[29] - l[165] * y[30];
    y[32] = b[32] - l[166] * y[10] - l[167] * y[11] - l[168] * y[12] - l[169] * y[16] - l[170] * y[17] - l[171] * y[20] - l[172] * y[21] - l[173] * y[22] - l[174] * y[23] - l[175] * y[24] - l[176] * y[25] - l[177] * y[26] - l[178] * y[27] - l[179] * y[28] - l[180] * y[29] - l[181] * y[30] - l[182] * y[31];
    y[33] = b[33] - l[183] * y[10] - l[184] * y[11] - l[185] * y[12] - l[186] * y[16] - l[187] * y[17] - l[188] * y[20] - l[189] * y[21] - l[190] * y[22] - l[191] * y[23] - l[192] * y[24] - l[193] * y[25] - l[194] * y[26] - l[195] * y[27] - l[196] * y[28] - l[197] * y[29] - l[198] * y[30] - l[199] * y[31] - l[200] * y[32];
    y[34] = b[34] - l[201] * y[10] - l[202] * y[11] - l[203] * y[12] - l[204] * y[16] - l[205] * y[17] - l[206] * y[20] - l[207] * y[21] - l[208] * y[22] - l[209] * y[23] - l[210] * y[24] - l[211] * y[25] - l[212] * y[26] - l[213] * y[27] - l[214] * y[28] - l[215] * y[29] - l[216] * y[30] - l[217] * y[31] - l[218] * y[32] - l[219] * y[33];
    y[35] = b[35] - l[220] * y[13] - l[221] * y[14] - l[222] * y[15] - l[223] * y[18] - l[224] * y[19] - l[225] * y[20] - l[226] * y[21] - l[227] * y[22] - l[228] * y[23] - l[229] * y[24] - l[230] * y[25] - l[231] * y[26] - l[232] * y[27] - l[233] * y[28] - l[234] * y[29] - l[235] * y[30] - l[236] * y[31] - l[237] * y[32] - l[238] * y[33] - l[239] * y[34];
    y[36] = b[36] - l[240] * y[13] - l[241] * y[14] - l[242] * y[15] - l[243] * y[18] - l[244] * y[19] - l[245] * y[20] - l[246] * y[21] - l[247] * y[22] - l[248] * y[23] - l[249] * y[24] - l[250] * y[25] - l[251] * y[26] - l[252] * y[27] - l[253] * y[28] - l[254] * y[29] - l[255] * y[30] - l[256] * y[31] - l[257] * y[32] - l[258] * y[33] - l[259] * y[34] - l[260] * y[35];
    y[37] = b[37] - l[261] * y[13] - l[262] * y[14] - l[263] * y[15] - l[264] * y[18] - l[265] * y[19] - l[266] * y[20] - l[267] * y[21] - l[268] * y[22] - l[269] * y[23] - l[270] * y[24] - l[271] * y[25] - l[272] * y[26] - l[273] * y[27] - l[274] * y[28] - l[275] * y[29] - l[276] * y[30] - l[277] * y[31] - l[278] * y[32] - l[279] * y[33] - l[280] * y[34] - l[281] * y[35] - l[282] * y[36];
    y[38] = b[38] - l[283] * y[13] - l[284] * y[14] - l[285] * y[15] - l[286] * y[18] - l[287] * y[19] - l[288] * y[20] - l[289] * y[21] - l[290] * y[22] - l[291] * y[23] - l[292] * y[24] - l[293] * y[25] - l[294] * y[26] - l[295] * y[27] - l[296] * y[28] - l[297] * y[29] - l[298] * y[30] - l[299] * y[31] - l[300] * y[32] - l[301] * y[33] - l[302] * y[34] - l[303] * y[35] - l[304] * y[36] - l[305] * y[37];
    y[39] = b[39] - l[306] * y[13] - l[307] * y[14] - l[308] * y[15] - l[309] * y[18] - l[310] * y[19] - l[311] * y[20] - l[312] * y[21] - l[313] * y[22] - l[314] * y[23] - l[315] * y[24] - l[316] * y[25] - l[317] * y[26] - l[318] * y[27] - l[319] * y[28] - l[320] * y[29] - l[321] * y[30] - l[322] * y[31] - l[323] * y[32] - l[324] * y[33] - l[325] * y[34] - l[326] * y[35] - l[327] * y[36] - l[328] * y[37] - l[329] * y[38];
    y[0] *= id[0];
    y[1] *= id[1];
    y[2] *= id[2];
    y[3] *= id[3];
    y[4] *= id[4];
    y[5] *= id[5];
    y[6] *= id[6];
    y[7] *= id[7];
    y[8] *= id[8];
    y[9] *= id[9];
    y[10] *= id[10];
    y[11] *= id[11];
    y[12] *= id[12];
    y[13] *= id[13];
    y[14] *= id[14];
    y[15] *= id[15];
    y[16] *= id[16];
    y[17] *= id[17];
    y[18] *= id[18];
    y[19] *= id[19];
    y[20] *= id[20];
    y[21] *= id[21];
    y[22] *= id[22];
    y[23] *= id[23];
    y[24] *= id[24];
    y[25] *= id[25];
    y[26] *= id[26];
    y[27] *= id[27];
    y[28] *= id[28];
    y[29] *= id[29];
    y[30] *= id[30];
    y[31] *= id[31];
    y[32] *= id[32];
    y[33] *= id[33];
    y[34] *= id[34];
    y[35] *= id[35];
    y[36] *= id[36];
    y[37] *= id[37];
    y[38] *= id[38];
    y[39] *= id[39];
    y[38] = y[38] - l[329] * y[39];
    y[37] = y[37] - l[305] * y[38] - l[328] * y[39];
    y[36] = y[36] - l[282] * y[37] - l[304] * y[38] - l[327] * y[39];
    y[35] = y[35] - l[260] * y[36] - l[281] * y[37] - l[303] * y[38] - l[326] * y[39];
    y[34] = y[34] - l[239] * y[35] - l[259] * y[36] - l[280] * y[37] - l[302] * y[38] - l[325] * y[39];
    y[33] = y[33] - l[219] * y[34] - l[238] * y[35] - l[258] * y[36] - l[279] * y[37] - l[301] * y[38] - l[324] * y[39];
    y[32] = y[32] - l[200] * y[33] - l[218] * y[34] - l[237] * y[35] - l[257] * y[36] - l[278] * y[37] - l[300] * y[38] - l[323] * y[39];
    y[31] = y[31] - l[182] * y[32] - l[199] * y[33] - l[217] * y[34] - l[236] * y[35] - l[256] * y[36] - l[277] * y[37] - l[299] * y[38] - l[322] * y[39];
    y[30] = y[30] - l[165] * y[31] - l[181] * y[32] - l[198] * y[33] - l[216] * y[34] - l[235] * y[35] - l[255] * y[36] - l[276] * y[37] - l[298] * y[38] - l[321] * y[39];
    y[29] = y[29] - l[149] * y[30] - l[164] * y[31] - l[180] * y[32] - l[197] * y[33] - l[215] * y[34] - l[234] * y[35] - l[254] * y[36] - l[275] * y[37] - l[297] * y[38] - l[320] * y[39];
    y[28] = y[28] - l[134] * y[29] - l[148] * y[30] - l[163] * y[31] - l[179] * y[32] - l[196] * y[33] - l[214] * y[34] - l[233] * y[35] - l[253] * y[36] - l[274] * y[37] - l[296] * y[38] - l[319] * y[39];
    y[27] = y[27] - l[120] * y[28] - l[133] * y[29] - l[147] * y[30] - l[162] * y[31] - l[178] * y[32] - l[195] * y[33] - l[213] * y[34] - l[232] * y[35] - l[252] * y[36] - l[273] * y[37] - l[295] * y[38] - l[318] * y[39];
    y[26] = y[26] - l[107] * y[27] - l[119] * y[28] - l[132] * y[29] - l[146] * y[30] - l[161] * y[31] - l[177] * y[32] - l[194] * y[33] - l[212] * y[34] - l[231] * y[35] - l[251] * y[36] - l[272] * y[37] - l[294] * y[38] - l[317] * y[39];
    y[25] = y[25] - l[95] * y[26] - l[106] * y[27] - l[118] * y[28] - l[131] * y[29] - l[145] * y[30] - l[160] * y[31] - l[176] * y[32] - l[193] * y[33] - l[211] * y[34] - l[230] * y[35] - l[250] * y[36] - l[271] * y[37] - l[293] * y[38] - l[316] * y[39];
    y[24] = y[24] - l[84] * y[25] - l[94] * y[26] - l[105] * y[27] - l[117] * y[28] - l[130] * y[29] - l[144] * y[30] - l[159] * y[31] - l[175] * y[32] - l[192] * y[33] - l[210] * y[34] - l[229] * y[35] - l[249] * y[36] - l[270] * y[37] - l[292] * y[38] - l[315] * y[39];
    y[23] = y[23] - l[74] * y[24] - l[83] * y[25] - l[93] * y[26] - l[104] * y[27] - l[116] * y[28] - l[129] * y[29] - l[143] * y[30] - l[158] * y[31] - l[174] * y[32] - l[191] * y[33] - l[209] * y[34] - l[228] * y[35] - l[248] * y[36] - l[269] * y[37] - l[291] * y[38] - l[314] * y[39];
    y[22] = y[22] - l[65] * y[23] - l[73] * y[24] - l[82] * y[25] - l[92] * y[26] - l[103] * y[27] - l[115] * y[28] - l[128] * y[29] - l[142] * y[30] - l[157] * y[31] - l[173] * y[32] - l[190] * y[33] - l[208] * y[34] - l[227] * y[35] - l[247] * y[36] - l[268] * y[37] - l[290] * y[38] - l[313] * y[39];
    y[21] = y[21] - l[57] * y[22] - l[64] * y[23] - l[72] * y[24] - l[81] * y[25] - l[91] * y[26] - l[102] * y[27] - l[114] * y[28] - l[127] * y[29] - l[141] * y[30] - l[156] * y[31] - l[172] * y[32] - l[189] * y[33] - l[207] * y[34] - l[226] * y[35] - l[246] * y[36] - l[267] * y[37] - l[289] * y[38] - l[312] * y[39];
    y[20] = y[20] - l[50] * y[21] - l[56] * y[22] - l[63] * y[23] - l[71] * y[24] - l[80] * y[25] - l[90] * y[26] - l[101] * y[27] - l[113] * y[28] - l[126] * y[29] - l[140] * y[30] - l[155] * y[31] - l[171] * y[32] - l[188] * y[33] - l[206] * y[34] - l[225] * y[35] - l[245] * y[36] - l[266] * y[37] - l[288] * y[38] - l[311] * y[39];
    y[19] = y[19] - l[224] * y[35] - l[244] * y[36] - l[265] * y[37] - l[287] * y[38] - l[310] * y[39];
    y[18] = y[18] - l[39] * y[19] - l[223] * y[35] - l[243] * y[36] - l[264] * y[37] - l[286] * y[38] - l[309] * y[39];
    y[17] = y[17] - l[139] * y[30] - l[154] * y[31] - l[170] * y[32] - l[187] * y[33] - l[205] * y[34];
    y[16] = y[16] - l[32] * y[17] - l[138] * y[30] - l[153] * y[31] - l[169] * y[32] - l[186] * y[33] - l[204] * y[34];
    y[15] = y[15] - l[35] * y[18] - l[38] * y[19] - l[222] * y[35] - l[242] * y[36] - l[263] * y[37] - l[285] * y[38] - l[308] * y[39];
    y[14] = y[14] - l[25] * y[15] - l[34] * y[18] - l[37] * y[19] - l[221] * y[35] - l[241] * y[36] - l[262] * y[37] - l[284] * y[38] - l[307] * y[39];
    y[13] = y[13] - l[23] * y[14] - l[24] * y[15] - l[33] * y[18] - l[36] * y[19] - l[220] * y[35] - l[240] * y[36] - l[261] * y[37] - l[283] * y[38] - l[306] * y[39];
    y[12] = y[12] - l[28] * y[16] - l[31] * y[17] - l[137] * y[30] - l[152] * y[31] - l[168] * y[32] - l[185] * y[33] - l[203] * y[34];
    y[11] = y[11] - l[22] * y[12] - l[27] * y[16] - l[30] * y[17] - l[136] * y[30] - l[151] * y[31] - l[167] * y[32] - l[184] * y[33] - l[202] * y[34];
    y[10] = y[10] - l[20] * y[11] - l[21] * y[12] - l[26] * y[16] - l[29] * y[17] - l[135] * y[30] - l[150] * y[31] - l[166] * y[32] - l[183] * y[33] - l[201] * y[34];
    y[9] = y[9] - l[79] * y[25] - l[89] * y[26] - l[100] * y[27] - l[112] * y[28] - l[125] * y[29];
    y[8] = y[8] - l[19] * y[9] - l[78] * y[25] - l[88] * y[26] - l[99] * y[27] - l[111] * y[28] - l[124] * y[29];
    y[7] = y[7] - l[44] * y[20] - l[49] * y[21] - l[55] * y[22] - l[62] * y[23] - l[70] * y[24];
    y[6] = y[6] - l[12] * y[7] - l[43] * y[20] - l[48] * y[21] - l[54] * y[22] - l[61] * y[23] - l[69] * y[24];
    y[5] = y[5] - l[15] * y[8] - l[18] * y[9] - l[77] * y[25] - l[87] * y[26] - l[98] * y[27] - l[110] * y[28] - l[123] * y[29];
    y[4] = y[4] - l[5] * y[5] - l[14] * y[8] - l[17] * y[9] - l[76] * y[25] - l[86] * y[26] - l[97] * y[27] - l[109] * y[28] - l[122] * y[29];
    y[3] = y[3] - l[3] * y[4] - l[4] * y[5] - l[13] * y[8] - l[16] * y[9] - l[75] * y[25] - l[85] * y[26] - l[96] * y[27] - l[108] * y[28] - l[121] * y[29];
    y[2] = y[2] - l[8] * y[6] - l[11] * y[7] - l[42] * y[20] - l[47] * y[21] - l[53] * y[22] - l[60] * y[23] - l[68] * y[24];
    y[1] = y[1] - l[2] * y[2] - l[7] * y[6] - l[10] * y[7] - l[41] * y[20] - l[46] * y[21] - l[52] * y[22] - l[59] * y[23] - l[67] * y[24];
    y[0] = y[0] - l[0] * y[1] - l[1] * y[2] - l[6] * y[6] - l[9] * y[7] - l[40] * y[20] - l[45] * y[21] - l[51] * y[22] - l[58] * y[23] - l[66] * y[24];
}

/* First met with Panoz/EspGTS/MendezRacing/GTS_10.veh. */
/* Motif 1: 34 rows, 246 entries below the diagonal, 256 + 124 assembly pairs. */
static const unsigned short mb_m1_pair[380][3] = {
    {40, 40, 20}, {42, 40, 119}, {42, 42, 21}, {44, 40, 130}, {44, 42, 131}, {44, 44, 22}, {46, 40, 142}, {46, 42, 143},
    {46, 44, 144}, {46, 46, 23}, {48, 40, 150}, {48, 42, 151}, {48, 44, 152}, {48, 46, 153}, {48, 48, 24}, {50, 40, 159},
    {50, 42, 160}, {50, 44, 161}, {50, 46, 162}, {50, 48, 163}, {50, 50, 25}, {52, 40, 169}, {52, 42, 170}, {52, 44, 171},
    {52, 46, 172}, {52, 48, 173}, {52, 50, 174}, {52, 52, 26}, {54, 40, 180}, {54, 42, 181}, {54, 44, 182}, {54, 46, 183},
    {54, 48, 184}, {54, 50, 185}, {54, 52, 186}, {54, 54, 27}, {56, 40, 192}, {56, 42, 193}, {56, 44, 194}, {56, 46, 195},
    {56, 48, 196}, {56, 50, 197}, {56, 52, 198}, {56, 54, 199}, {56, 56, 28}, {58, 40, 205}, {58, 42, 206}, {58, 44, 207},
    {58, 46, 208}, {58, 48, 209}, {58, 50, 210}, {58, 52, 211}, {58, 54, 212}, {58, 56, 213}, {58, 58, 29}, {60, 40, 219},
    {60, 42, 220}, {60, 44, 221}, {60, 46, 222}, {60, 48, 223}, {60, 50, 224}, {60, 52, 225}, {60, 54, 226}, {60, 56, 227},
    {60, 58, 228}, {60, 60, 30}, {62, 40, 234}, {62, 42, 235}, {62, 44, 236}, {62, 46, 237}, {62, 48, 238}, {62, 50, 239},
    {62, 52, 240}, {62, 54, 241}, {62, 56, 242}, {62, 58, 243}, {62, 60, 244}, {62, 62, 31}, {64, 40, 250}, {64, 42, 251},
    {64, 44, 252}, {64, 46, 253}, {64, 48, 254}, {64, 50, 255}, {64, 52, 256}, {64, 54, 257}, {64, 56, 258}, {64, 58, 259},
    {64, 60, 260}, {64, 62, 261}, {64, 64, 32}, {66, 40, 267}, {66, 42, 268}, {66, 44, 269}, {66, 46, 270}, {66, 48, 271},
    {66, 50, 272}, {66, 52, 273}, {66, 54, 274}, {66, 56, 275}, {66, 58, 276}, {66, 60, 277}, {66, 62, 278}, {66, 64, 279},
    {66, 66, 33}, {21, 21, 10}, {23, 21, 79}, {23, 23, 11}, {25, 21, 80}, {25, 23, 81}, {25, 25, 12}, {49, 21, 145},
    {49, 23, 146}, {49, 25, 147}, {49, 49, 24}, {51, 21, 154}, {51, 23, 155}, {51, 25, 156}, {51, 49, 163}, {51, 51, 25},
    {53, 21, 164}, {53, 23, 165}, {53, 25, 166}, {53, 49, 173}, {53, 51, 174}, {53, 53, 26}, {55, 21, 175}, {55, 23, 176},
    {55, 25, 177}, {55, 49, 184}, {55, 51, 185}, {55, 53, 186}, {55, 55, 27}, {57, 21, 187}, {57, 23, 188}, {57, 25, 189},
    {57, 49, 196}, {57, 51, 197}, {57, 53, 198}, {57, 55, 199}, {57, 57, 28}, {31, 31, 15}, {33, 31, 89}, {33, 33, 16},
    {35, 31, 90}, {35, 33, 91}, {35, 35, 17}, {59, 31, 200}, {59, 33, 201}, {59, 35, 202}, {59, 59, 29}, {61, 31, 214},
    {61, 33, 215}, {61, 35, 216}, {61, 59, 228}, {61, 61, 30}, {63, 31, 229}, {63, 33, 230}, {63, 35, 231}, {63, 59, 243},
    {63, 61, 244}, {63, 63, 31}, {65, 31, 245}, {65, 33, 246}, {65, 35, 247}, {65, 59, 259}, {65, 61, 260}, {65, 63, 261},
    {65, 65, 32}, {67, 31, 262}, {67, 33, 263}, {67, 35, 264}, {67, 59, 276}, {67, 61, 277}, {67, 63, 278}, {67, 65, 279},
    {67, 67, 33}, {20, 20, 10}, {22, 20, 79}, {22, 22, 11}, {24, 20, 80}, {24, 22, 81}, {24, 24, 12}, {30, 30, 15},
    {32, 30, 89}, {32, 32, 16}, {34, 30, 90}, {34, 32, 91}, {34, 34, 17}, {1, 1, 0}, {3, 1, 34}, {3, 3, 1},
    {5, 1, 35}, {5, 3, 36}, {5, 5, 2}, {7, 1, 37}, {7, 3, 38}, {7, 5, 39}, {7, 7, 3}, {9, 1, 40},
    {9, 3, 41}, {9, 5, 42}, {9, 7, 43}, {9, 9, 4}, {11, 1, 44}, {11, 3, 45}, {11, 5, 46}, {11, 7, 47},
    {11, 9, 48}, {11, 11, 5}, {41, 1, 99}, {41, 3, 100}, {41, 5, 101}, {41, 7, 102}, {41, 9, 103}, {41, 11, 104},
    {41, 41, 20}, {43, 1, 109}, {43, 3, 110}, {43, 5, 111}, {43, 7, 112}, {43, 9, 113}, {43, 11, 114}, {43, 41, 119},
    {43, 43, 21}, {45, 1, 120}, {45, 3, 121}, {45, 5, 122}, {45, 7, 123}, {45, 9, 124}, {45, 11, 125}, {45, 41, 130},
    {45, 43, 131}, {45, 45, 22}, {47, 1, 132}, {47, 3, 133}, {47, 5, 134}, {47, 7, 135}, {47, 9, 136}, {47, 11, 137},
    {47, 41, 142}, {47, 43, 143}, {47, 45, 144}, {47, 47, 23}, {0, 0, 0}, {2, 0, 34}, {2, 2, 1}, {4, 0, 35},
    {4, 2, 36}, {4, 4, 2}, {6, 6, 3}, {8, 6, 43}, {8, 8, 4}, {10, 6, 47}, {10, 8, 48}, {10, 10, 5},
    {27, 21, 82}, {27, 23, 83}, {27, 25, 84}, {27, 27, 13}, {29, 21, 85}, {29, 23, 86}, {29, 25, 87}, {29, 27, 88},
    {29, 29, 14}, {49, 27, 148}, {49, 29, 149}, {51, 27, 157}, {51, 29, 158}, {53, 27, 167}, {53, 29, 168}, {55, 27, 178},
    {55, 29, 179}, {57, 27, 190}, {57, 29, 191}, {37, 31, 92}, {37, 33, 93}, {37, 35, 94}, {37, 37, 18}, {39, 31, 95},
    {39, 33, 96}, {39, 35, 97}, {39, 37, 98}, {39, 39, 19}, {59, 37, 203}, {59, 39, 204}, {61, 37, 217}, {61, 39, 218},
    {63, 37, 232}, {63, 39, 233}, {65, 37, 248}, {65, 39, 249}, {67, 37, 265}, {67, 39, 266}, {26, 20, 82}, {26, 22, 83},
    {26, 24, 84}, {26, 26, 13}, {28, 20, 85}, {28, 22, 86}, {28, 24, 87}, {28, 26, 88}, {28, 28, 14}, {36, 30, 92},
    {36, 32, 93}, {36, 34, 94}, {36, 36, 18}, {38, 30, 95}, {38, 32, 96}, {38, 34, 97}, {38, 36, 98}, {38, 38, 19},
    {13, 1, 49}, {13, 3, 50}, {13, 5, 51}, {13, 7, 52}, {13, 9, 53}, {13, 11, 54}, {13, 13, 6}, {15, 1, 55},
    {15, 3, 56}, {15, 5, 57}, {15, 7, 58}, {15, 9, 59}, {15, 11, 60}, {15, 13, 61}, {15, 15, 7}, {17, 1, 62},
    {17, 3, 63}, {17, 5, 64}, {17, 7, 65}, {17, 9, 66}, {17, 11, 67}, {17, 13, 68}, {17, 15, 69}, {17, 17, 8},
    {19, 1, 70}, {19, 3, 71}, {19, 5, 72}, {19, 7, 73}, {19, 9, 74}, {19, 11, 75}, {19, 13, 76}, {19, 15, 77},
    {19, 17, 78}, {19, 19, 9}, {41, 13, 105}, {41, 15, 106}, {41, 17, 107}, {41, 19, 108}, {43, 13, 115}, {43, 15, 116},
    {43, 17, 117}, {43, 19, 118}, {45, 13, 126}, {45, 15, 127}, {45, 17, 128}, {45, 19, 129}, {47, 13, 138}, {47, 15, 139},
    {47, 17, 140}, {47, 19, 141}, {12, 0, 49}, {12, 2, 50}, {12, 4, 51}, {12, 12, 6}, {14, 0, 55}, {14, 2, 56},
    {14, 4, 57}, {14, 12, 61}, {14, 14, 7}, {16, 6, 65}, {16, 8, 66}, {16, 10, 67}, {16, 16, 8}, {18, 6, 73},
    {18, 8, 74}, {18, 10, 75}, {18, 16, 78}, {18, 18, 9}};

static void mb_m1_a(MbSys *s) {
    const mbreal *J = s->j[0], *K = s->k[0];
    mbreal *a = s->a;
    memset(a, 0, sizeof(mbreal) * 280);
    a[20] += (J[240] * K[240] + J[241] * K[241] + J[242] * K[242]) + (J[243] * K[243] + J[244] * K[244] + J[245] * K[245]);
    a[119] += (J[252] * K[240] + J[253] * K[241] + J[254] * K[242]) + (J[255] * K[243] + J[256] * K[244] + J[257] * K[245]);
    a[21] += (J[252] * K[252] + J[253] * K[253] + J[254] * K[254]) + (J[255] * K[255] + J[256] * K[256] + J[257] * K[257]);
    a[130] += (J[264] * K[240] + J[265] * K[241] + J[266] * K[242]) + (J[267] * K[243] + J[268] * K[244] + J[269] * K[245]);
    a[131] += (J[264] * K[252] + J[265] * K[253] + J[266] * K[254]) + (J[267] * K[255] + J[268] * K[256] + J[269] * K[257]);
    a[22] += (J[264] * K[264] + J[265] * K[265] + J[266] * K[266]) + (J[267] * K[267] + J[268] * K[268] + J[269] * K[269]);
    a[142] += (J[276] * K[240] + J[277] * K[241] + J[278] * K[242]) + (J[279] * K[243] + J[280] * K[244] + J[281] * K[245]);
    a[143] += (J[276] * K[252] + J[277] * K[253] + J[278] * K[254]) + (J[279] * K[255] + J[280] * K[256] + J[281] * K[257]);
    a[144] += (J[276] * K[264] + J[277] * K[265] + J[278] * K[266]) + (J[279] * K[267] + J[280] * K[268] + J[281] * K[269]);
    a[23] += (J[276] * K[276] + J[277] * K[277] + J[278] * K[278]) + (J[279] * K[279] + J[280] * K[280] + J[281] * K[281]);
    a[150] += (J[288] * K[240] + J[289] * K[241] + J[290] * K[242]) + (J[291] * K[243] + J[292] * K[244] + J[293] * K[245]);
    a[151] += (J[288] * K[252] + J[289] * K[253] + J[290] * K[254]) + (J[291] * K[255] + J[292] * K[256] + J[293] * K[257]);
    a[152] += (J[288] * K[264] + J[289] * K[265] + J[290] * K[266]) + (J[291] * K[267] + J[292] * K[268] + J[293] * K[269]);
    a[153] += (J[288] * K[276] + J[289] * K[277] + J[290] * K[278]) + (J[291] * K[279] + J[292] * K[280] + J[293] * K[281]);
    a[24] += (J[288] * K[288] + J[289] * K[289] + J[290] * K[290]) + (J[291] * K[291] + J[292] * K[292] + J[293] * K[293]);
    a[159] += (J[300] * K[240] + J[301] * K[241] + J[302] * K[242]) + (J[303] * K[243] + J[304] * K[244] + J[305] * K[245]);
    a[160] += (J[300] * K[252] + J[301] * K[253] + J[302] * K[254]) + (J[303] * K[255] + J[304] * K[256] + J[305] * K[257]);
    a[161] += (J[300] * K[264] + J[301] * K[265] + J[302] * K[266]) + (J[303] * K[267] + J[304] * K[268] + J[305] * K[269]);
    a[162] += (J[300] * K[276] + J[301] * K[277] + J[302] * K[278]) + (J[303] * K[279] + J[304] * K[280] + J[305] * K[281]);
    a[163] += (J[300] * K[288] + J[301] * K[289] + J[302] * K[290]) + (J[303] * K[291] + J[304] * K[292] + J[305] * K[293]);
    a[25] += (J[300] * K[300] + J[301] * K[301] + J[302] * K[302]) + (J[303] * K[303] + J[304] * K[304] + J[305] * K[305]);
    a[169] += (J[312] * K[240] + J[313] * K[241] + J[314] * K[242]) + (J[315] * K[243] + J[316] * K[244] + J[317] * K[245]);
    a[170] += (J[312] * K[252] + J[313] * K[253] + J[314] * K[254]) + (J[315] * K[255] + J[316] * K[256] + J[317] * K[257]);
    a[171] += (J[312] * K[264] + J[313] * K[265] + J[314] * K[266]) + (J[315] * K[267] + J[316] * K[268] + J[317] * K[269]);
    a[172] += (J[312] * K[276] + J[313] * K[277] + J[314] * K[278]) + (J[315] * K[279] + J[316] * K[280] + J[317] * K[281]);
    a[173] += (J[312] * K[288] + J[313] * K[289] + J[314] * K[290]) + (J[315] * K[291] + J[316] * K[292] + J[317] * K[293]);
    a[174] += (J[312] * K[300] + J[313] * K[301] + J[314] * K[302]) + (J[315] * K[303] + J[316] * K[304] + J[317] * K[305]);
    a[26] += (J[312] * K[312] + J[313] * K[313] + J[314] * K[314]) + (J[315] * K[315] + J[316] * K[316] + J[317] * K[317]);
    a[180] += (J[324] * K[240] + J[325] * K[241] + J[326] * K[242]) + (J[327] * K[243] + J[328] * K[244] + J[329] * K[245]);
    a[181] += (J[324] * K[252] + J[325] * K[253] + J[326] * K[254]) + (J[327] * K[255] + J[328] * K[256] + J[329] * K[257]);
    a[182] += (J[324] * K[264] + J[325] * K[265] + J[326] * K[266]) + (J[327] * K[267] + J[328] * K[268] + J[329] * K[269]);
    a[183] += (J[324] * K[276] + J[325] * K[277] + J[326] * K[278]) + (J[327] * K[279] + J[328] * K[280] + J[329] * K[281]);
    a[184] += (J[324] * K[288] + J[325] * K[289] + J[326] * K[290]) + (J[327] * K[291] + J[328] * K[292] + J[329] * K[293]);
    a[185] += (J[324] * K[300] + J[325] * K[301] + J[326] * K[302]) + (J[327] * K[303] + J[328] * K[304] + J[329] * K[305]);
    a[186] += (J[324] * K[312] + J[325] * K[313] + J[326] * K[314]) + (J[327] * K[315] + J[328] * K[316] + J[329] * K[317]);
    a[27] += (J[324] * K[324] + J[325] * K[325] + J[326] * K[326]) + (J[327] * K[327] + J[328] * K[328] + J[329] * K[329]);
    a[192] += (J[336] * K[240] + J[337] * K[241] + J[338] * K[242]) + (J[339] * K[243] + J[340] * K[244] + J[341] * K[245]);
    a[193] += (J[336] * K[252] + J[337] * K[253] + J[338] * K[254]) + (J[339] * K[255] + J[340] * K[256] + J[341] * K[257]);
    a[194] += (J[336] * K[264] + J[337] * K[265] + J[338] * K[266]) + (J[339] * K[267] + J[340] * K[268] + J[341] * K[269]);
    a[195] += (J[336] * K[276] + J[337] * K[277] + J[338] * K[278]) + (J[339] * K[279] + J[340] * K[280] + J[341] * K[281]);
    a[196] += (J[336] * K[288] + J[337] * K[289] + J[338] * K[290]) + (J[339] * K[291] + J[340] * K[292] + J[341] * K[293]);
    a[197] += (J[336] * K[300] + J[337] * K[301] + J[338] * K[302]) + (J[339] * K[303] + J[340] * K[304] + J[341] * K[305]);
    a[198] += (J[336] * K[312] + J[337] * K[313] + J[338] * K[314]) + (J[339] * K[315] + J[340] * K[316] + J[341] * K[317]);
    a[199] += (J[336] * K[324] + J[337] * K[325] + J[338] * K[326]) + (J[339] * K[327] + J[340] * K[328] + J[341] * K[329]);
    a[28] += (J[336] * K[336] + J[337] * K[337] + J[338] * K[338]) + (J[339] * K[339] + J[340] * K[340] + J[341] * K[341]);
    a[205] += (J[348] * K[240] + J[349] * K[241] + J[350] * K[242]) + (J[351] * K[243] + J[352] * K[244] + J[353] * K[245]);
    a[206] += (J[348] * K[252] + J[349] * K[253] + J[350] * K[254]) + (J[351] * K[255] + J[352] * K[256] + J[353] * K[257]);
    a[207] += (J[348] * K[264] + J[349] * K[265] + J[350] * K[266]) + (J[351] * K[267] + J[352] * K[268] + J[353] * K[269]);
    a[208] += (J[348] * K[276] + J[349] * K[277] + J[350] * K[278]) + (J[351] * K[279] + J[352] * K[280] + J[353] * K[281]);
    a[209] += (J[348] * K[288] + J[349] * K[289] + J[350] * K[290]) + (J[351] * K[291] + J[352] * K[292] + J[353] * K[293]);
    a[210] += (J[348] * K[300] + J[349] * K[301] + J[350] * K[302]) + (J[351] * K[303] + J[352] * K[304] + J[353] * K[305]);
    a[211] += (J[348] * K[312] + J[349] * K[313] + J[350] * K[314]) + (J[351] * K[315] + J[352] * K[316] + J[353] * K[317]);
    a[212] += (J[348] * K[324] + J[349] * K[325] + J[350] * K[326]) + (J[351] * K[327] + J[352] * K[328] + J[353] * K[329]);
    a[213] += (J[348] * K[336] + J[349] * K[337] + J[350] * K[338]) + (J[351] * K[339] + J[352] * K[340] + J[353] * K[341]);
    a[29] += (J[348] * K[348] + J[349] * K[349] + J[350] * K[350]) + (J[351] * K[351] + J[352] * K[352] + J[353] * K[353]);
    a[219] += (J[360] * K[240] + J[361] * K[241] + J[362] * K[242]) + (J[363] * K[243] + J[364] * K[244] + J[365] * K[245]);
    a[220] += (J[360] * K[252] + J[361] * K[253] + J[362] * K[254]) + (J[363] * K[255] + J[364] * K[256] + J[365] * K[257]);
    a[221] += (J[360] * K[264] + J[361] * K[265] + J[362] * K[266]) + (J[363] * K[267] + J[364] * K[268] + J[365] * K[269]);
    a[222] += (J[360] * K[276] + J[361] * K[277] + J[362] * K[278]) + (J[363] * K[279] + J[364] * K[280] + J[365] * K[281]);
    a[223] += (J[360] * K[288] + J[361] * K[289] + J[362] * K[290]) + (J[363] * K[291] + J[364] * K[292] + J[365] * K[293]);
    a[224] += (J[360] * K[300] + J[361] * K[301] + J[362] * K[302]) + (J[363] * K[303] + J[364] * K[304] + J[365] * K[305]);
    a[225] += (J[360] * K[312] + J[361] * K[313] + J[362] * K[314]) + (J[363] * K[315] + J[364] * K[316] + J[365] * K[317]);
    a[226] += (J[360] * K[324] + J[361] * K[325] + J[362] * K[326]) + (J[363] * K[327] + J[364] * K[328] + J[365] * K[329]);
    a[227] += (J[360] * K[336] + J[361] * K[337] + J[362] * K[338]) + (J[363] * K[339] + J[364] * K[340] + J[365] * K[341]);
    a[228] += (J[360] * K[348] + J[361] * K[349] + J[362] * K[350]) + (J[363] * K[351] + J[364] * K[352] + J[365] * K[353]);
    a[30] += (J[360] * K[360] + J[361] * K[361] + J[362] * K[362]) + (J[363] * K[363] + J[364] * K[364] + J[365] * K[365]);
    a[234] += (J[372] * K[240] + J[373] * K[241] + J[374] * K[242]) + (J[375] * K[243] + J[376] * K[244] + J[377] * K[245]);
    a[235] += (J[372] * K[252] + J[373] * K[253] + J[374] * K[254]) + (J[375] * K[255] + J[376] * K[256] + J[377] * K[257]);
    a[236] += (J[372] * K[264] + J[373] * K[265] + J[374] * K[266]) + (J[375] * K[267] + J[376] * K[268] + J[377] * K[269]);
    a[237] += (J[372] * K[276] + J[373] * K[277] + J[374] * K[278]) + (J[375] * K[279] + J[376] * K[280] + J[377] * K[281]);
    a[238] += (J[372] * K[288] + J[373] * K[289] + J[374] * K[290]) + (J[375] * K[291] + J[376] * K[292] + J[377] * K[293]);
    a[239] += (J[372] * K[300] + J[373] * K[301] + J[374] * K[302]) + (J[375] * K[303] + J[376] * K[304] + J[377] * K[305]);
    a[240] += (J[372] * K[312] + J[373] * K[313] + J[374] * K[314]) + (J[375] * K[315] + J[376] * K[316] + J[377] * K[317]);
    a[241] += (J[372] * K[324] + J[373] * K[325] + J[374] * K[326]) + (J[375] * K[327] + J[376] * K[328] + J[377] * K[329]);
    a[242] += (J[372] * K[336] + J[373] * K[337] + J[374] * K[338]) + (J[375] * K[339] + J[376] * K[340] + J[377] * K[341]);
    a[243] += (J[372] * K[348] + J[373] * K[349] + J[374] * K[350]) + (J[375] * K[351] + J[376] * K[352] + J[377] * K[353]);
    a[244] += (J[372] * K[360] + J[373] * K[361] + J[374] * K[362]) + (J[375] * K[363] + J[376] * K[364] + J[377] * K[365]);
    a[31] += (J[372] * K[372] + J[373] * K[373] + J[374] * K[374]) + (J[375] * K[375] + J[376] * K[376] + J[377] * K[377]);
    a[250] += (J[384] * K[240] + J[385] * K[241] + J[386] * K[242]) + (J[387] * K[243] + J[388] * K[244] + J[389] * K[245]);
    a[251] += (J[384] * K[252] + J[385] * K[253] + J[386] * K[254]) + (J[387] * K[255] + J[388] * K[256] + J[389] * K[257]);
    a[252] += (J[384] * K[264] + J[385] * K[265] + J[386] * K[266]) + (J[387] * K[267] + J[388] * K[268] + J[389] * K[269]);
    a[253] += (J[384] * K[276] + J[385] * K[277] + J[386] * K[278]) + (J[387] * K[279] + J[388] * K[280] + J[389] * K[281]);
    a[254] += (J[384] * K[288] + J[385] * K[289] + J[386] * K[290]) + (J[387] * K[291] + J[388] * K[292] + J[389] * K[293]);
    a[255] += (J[384] * K[300] + J[385] * K[301] + J[386] * K[302]) + (J[387] * K[303] + J[388] * K[304] + J[389] * K[305]);
    a[256] += (J[384] * K[312] + J[385] * K[313] + J[386] * K[314]) + (J[387] * K[315] + J[388] * K[316] + J[389] * K[317]);
    a[257] += (J[384] * K[324] + J[385] * K[325] + J[386] * K[326]) + (J[387] * K[327] + J[388] * K[328] + J[389] * K[329]);
    a[258] += (J[384] * K[336] + J[385] * K[337] + J[386] * K[338]) + (J[387] * K[339] + J[388] * K[340] + J[389] * K[341]);
    a[259] += (J[384] * K[348] + J[385] * K[349] + J[386] * K[350]) + (J[387] * K[351] + J[388] * K[352] + J[389] * K[353]);
    a[260] += (J[384] * K[360] + J[385] * K[361] + J[386] * K[362]) + (J[387] * K[363] + J[388] * K[364] + J[389] * K[365]);
    a[261] += (J[384] * K[372] + J[385] * K[373] + J[386] * K[374]) + (J[387] * K[375] + J[388] * K[376] + J[389] * K[377]);
    a[32] += (J[384] * K[384] + J[385] * K[385] + J[386] * K[386]) + (J[387] * K[387] + J[388] * K[388] + J[389] * K[389]);
    a[267] += (J[396] * K[240] + J[397] * K[241] + J[398] * K[242]) + (J[399] * K[243] + J[400] * K[244] + J[401] * K[245]);
    a[268] += (J[396] * K[252] + J[397] * K[253] + J[398] * K[254]) + (J[399] * K[255] + J[400] * K[256] + J[401] * K[257]);
    a[269] += (J[396] * K[264] + J[397] * K[265] + J[398] * K[266]) + (J[399] * K[267] + J[400] * K[268] + J[401] * K[269]);
    a[270] += (J[396] * K[276] + J[397] * K[277] + J[398] * K[278]) + (J[399] * K[279] + J[400] * K[280] + J[401] * K[281]);
    a[271] += (J[396] * K[288] + J[397] * K[289] + J[398] * K[290]) + (J[399] * K[291] + J[400] * K[292] + J[401] * K[293]);
    a[272] += (J[396] * K[300] + J[397] * K[301] + J[398] * K[302]) + (J[399] * K[303] + J[400] * K[304] + J[401] * K[305]);
    a[273] += (J[396] * K[312] + J[397] * K[313] + J[398] * K[314]) + (J[399] * K[315] + J[400] * K[316] + J[401] * K[317]);
    a[274] += (J[396] * K[324] + J[397] * K[325] + J[398] * K[326]) + (J[399] * K[327] + J[400] * K[328] + J[401] * K[329]);
    a[275] += (J[396] * K[336] + J[397] * K[337] + J[398] * K[338]) + (J[399] * K[339] + J[400] * K[340] + J[401] * K[341]);
    a[276] += (J[396] * K[348] + J[397] * K[349] + J[398] * K[350]) + (J[399] * K[351] + J[400] * K[352] + J[401] * K[353]);
    a[277] += (J[396] * K[360] + J[397] * K[361] + J[398] * K[362]) + (J[399] * K[363] + J[400] * K[364] + J[401] * K[365]);
    a[278] += (J[396] * K[372] + J[397] * K[373] + J[398] * K[374]) + (J[399] * K[375] + J[400] * K[376] + J[401] * K[377]);
    a[279] += (J[396] * K[384] + J[397] * K[385] + J[398] * K[386]) + (J[399] * K[387] + J[400] * K[388] + J[401] * K[389]);
    a[33] += (J[396] * K[396] + J[397] * K[397] + J[398] * K[398]) + (J[399] * K[399] + J[400] * K[400] + J[401] * K[401]);
    a[10] += (J[126] * K[126] + J[127] * K[127] + J[128] * K[128]) + (J[129] * K[129] + J[130] * K[130] + J[131] * K[131]);
    a[79] += (J[138] * K[126] + J[139] * K[127] + J[140] * K[128]) + (J[141] * K[129] + J[142] * K[130] + J[143] * K[131]);
    a[11] += (J[138] * K[138] + J[139] * K[139] + J[140] * K[140]) + (J[141] * K[141] + J[142] * K[142] + J[143] * K[143]);
    a[80] += (J[150] * K[126] + J[151] * K[127] + J[152] * K[128]) + (J[153] * K[129] + J[154] * K[130] + J[155] * K[131]);
    a[81] += (J[150] * K[138] + J[151] * K[139] + J[152] * K[140]) + (J[153] * K[141] + J[154] * K[142] + J[155] * K[143]);
    a[12] += (J[150] * K[150] + J[151] * K[151] + J[152] * K[152]) + (J[153] * K[153] + J[154] * K[154] + J[155] * K[155]);
    a[145] += (J[294] * K[126] + J[295] * K[127] + J[296] * K[128]) + (J[297] * K[129] + J[298] * K[130] + J[299] * K[131]);
    a[146] += (J[294] * K[138] + J[295] * K[139] + J[296] * K[140]) + (J[297] * K[141] + J[298] * K[142] + J[299] * K[143]);
    a[147] += (J[294] * K[150] + J[295] * K[151] + J[296] * K[152]) + (J[297] * K[153] + J[298] * K[154] + J[299] * K[155]);
    a[24] += (J[294] * K[294] + J[295] * K[295] + J[296] * K[296]) + (J[297] * K[297] + J[298] * K[298] + J[299] * K[299]);
    a[154] += (J[306] * K[126] + J[307] * K[127] + J[308] * K[128]) + (J[309] * K[129] + J[310] * K[130] + J[311] * K[131]);
    a[155] += (J[306] * K[138] + J[307] * K[139] + J[308] * K[140]) + (J[309] * K[141] + J[310] * K[142] + J[311] * K[143]);
    a[156] += (J[306] * K[150] + J[307] * K[151] + J[308] * K[152]) + (J[309] * K[153] + J[310] * K[154] + J[311] * K[155]);
    a[163] += (J[306] * K[294] + J[307] * K[295] + J[308] * K[296]) + (J[309] * K[297] + J[310] * K[298] + J[311] * K[299]);
    a[25] += (J[306] * K[306] + J[307] * K[307] + J[308] * K[308]) + (J[309] * K[309] + J[310] * K[310] + J[311] * K[311]);
    a[164] += (J[318] * K[126] + J[319] * K[127] + J[320] * K[128]) + (J[321] * K[129] + J[322] * K[130] + J[323] * K[131]);
    a[165] += (J[318] * K[138] + J[319] * K[139] + J[320] * K[140]) + (J[321] * K[141] + J[322] * K[142] + J[323] * K[143]);
    a[166] += (J[318] * K[150] + J[319] * K[151] + J[320] * K[152]) + (J[321] * K[153] + J[322] * K[154] + J[323] * K[155]);
    a[173] += (J[318] * K[294] + J[319] * K[295] + J[320] * K[296]) + (J[321] * K[297] + J[322] * K[298] + J[323] * K[299]);
    a[174] += (J[318] * K[306] + J[319] * K[307] + J[320] * K[308]) + (J[321] * K[309] + J[322] * K[310] + J[323] * K[311]);
    a[26] += (J[318] * K[318] + J[319] * K[319] + J[320] * K[320]) + (J[321] * K[321] + J[322] * K[322] + J[323] * K[323]);
    a[175] += (J[330] * K[126] + J[331] * K[127] + J[332] * K[128]) + (J[333] * K[129] + J[334] * K[130] + J[335] * K[131]);
    a[176] += (J[330] * K[138] + J[331] * K[139] + J[332] * K[140]) + (J[333] * K[141] + J[334] * K[142] + J[335] * K[143]);
    a[177] += (J[330] * K[150] + J[331] * K[151] + J[332] * K[152]) + (J[333] * K[153] + J[334] * K[154] + J[335] * K[155]);
    a[184] += (J[330] * K[294] + J[331] * K[295] + J[332] * K[296]) + (J[333] * K[297] + J[334] * K[298] + J[335] * K[299]);
    a[185] += (J[330] * K[306] + J[331] * K[307] + J[332] * K[308]) + (J[333] * K[309] + J[334] * K[310] + J[335] * K[311]);
    a[186] += (J[330] * K[318] + J[331] * K[319] + J[332] * K[320]) + (J[333] * K[321] + J[334] * K[322] + J[335] * K[323]);
    a[27] += (J[330] * K[330] + J[331] * K[331] + J[332] * K[332]) + (J[333] * K[333] + J[334] * K[334] + J[335] * K[335]);
    a[187] += (J[342] * K[126] + J[343] * K[127] + J[344] * K[128]) + (J[345] * K[129] + J[346] * K[130] + J[347] * K[131]);
    a[188] += (J[342] * K[138] + J[343] * K[139] + J[344] * K[140]) + (J[345] * K[141] + J[346] * K[142] + J[347] * K[143]);
    a[189] += (J[342] * K[150] + J[343] * K[151] + J[344] * K[152]) + (J[345] * K[153] + J[346] * K[154] + J[347] * K[155]);
    a[196] += (J[342] * K[294] + J[343] * K[295] + J[344] * K[296]) + (J[345] * K[297] + J[346] * K[298] + J[347] * K[299]);
    a[197] += (J[342] * K[306] + J[343] * K[307] + J[344] * K[308]) + (J[345] * K[309] + J[346] * K[310] + J[347] * K[311]);
    a[198] += (J[342] * K[318] + J[343] * K[319] + J[344] * K[320]) + (J[345] * K[321] + J[346] * K[322] + J[347] * K[323]);
    a[199] += (J[342] * K[330] + J[343] * K[331] + J[344] * K[332]) + (J[345] * K[333] + J[346] * K[334] + J[347] * K[335]);
    a[28] += (J[342] * K[342] + J[343] * K[343] + J[344] * K[344]) + (J[345] * K[345] + J[346] * K[346] + J[347] * K[347]);
    a[15] += (J[186] * K[186] + J[187] * K[187] + J[188] * K[188]) + (J[189] * K[189] + J[190] * K[190] + J[191] * K[191]);
    a[89] += (J[198] * K[186] + J[199] * K[187] + J[200] * K[188]) + (J[201] * K[189] + J[202] * K[190] + J[203] * K[191]);
    a[16] += (J[198] * K[198] + J[199] * K[199] + J[200] * K[200]) + (J[201] * K[201] + J[202] * K[202] + J[203] * K[203]);
    a[90] += (J[210] * K[186] + J[211] * K[187] + J[212] * K[188]) + (J[213] * K[189] + J[214] * K[190] + J[215] * K[191]);
    a[91] += (J[210] * K[198] + J[211] * K[199] + J[212] * K[200]) + (J[213] * K[201] + J[214] * K[202] + J[215] * K[203]);
    a[17] += (J[210] * K[210] + J[211] * K[211] + J[212] * K[212]) + (J[213] * K[213] + J[214] * K[214] + J[215] * K[215]);
    a[200] += (J[354] * K[186] + J[355] * K[187] + J[356] * K[188]) + (J[357] * K[189] + J[358] * K[190] + J[359] * K[191]);
    a[201] += (J[354] * K[198] + J[355] * K[199] + J[356] * K[200]) + (J[357] * K[201] + J[358] * K[202] + J[359] * K[203]);
    a[202] += (J[354] * K[210] + J[355] * K[211] + J[356] * K[212]) + (J[357] * K[213] + J[358] * K[214] + J[359] * K[215]);
    a[29] += (J[354] * K[354] + J[355] * K[355] + J[356] * K[356]) + (J[357] * K[357] + J[358] * K[358] + J[359] * K[359]);
    a[214] += (J[366] * K[186] + J[367] * K[187] + J[368] * K[188]) + (J[369] * K[189] + J[370] * K[190] + J[371] * K[191]);
    a[215] += (J[366] * K[198] + J[367] * K[199] + J[368] * K[200]) + (J[369] * K[201] + J[370] * K[202] + J[371] * K[203]);
    a[216] += (J[366] * K[210] + J[367] * K[211] + J[368] * K[212]) + (J[369] * K[213] + J[370] * K[214] + J[371] * K[215]);
    a[228] += (J[366] * K[354] + J[367] * K[355] + J[368] * K[356]) + (J[369] * K[357] + J[370] * K[358] + J[371] * K[359]);
    a[30] += (J[366] * K[366] + J[367] * K[367] + J[368] * K[368]) + (J[369] * K[369] + J[370] * K[370] + J[371] * K[371]);
    a[229] += (J[378] * K[186] + J[379] * K[187] + J[380] * K[188]) + (J[381] * K[189] + J[382] * K[190] + J[383] * K[191]);
    a[230] += (J[378] * K[198] + J[379] * K[199] + J[380] * K[200]) + (J[381] * K[201] + J[382] * K[202] + J[383] * K[203]);
    a[231] += (J[378] * K[210] + J[379] * K[211] + J[380] * K[212]) + (J[381] * K[213] + J[382] * K[214] + J[383] * K[215]);
    a[243] += (J[378] * K[354] + J[379] * K[355] + J[380] * K[356]) + (J[381] * K[357] + J[382] * K[358] + J[383] * K[359]);
    a[244] += (J[378] * K[366] + J[379] * K[367] + J[380] * K[368]) + (J[381] * K[369] + J[382] * K[370] + J[383] * K[371]);
    a[31] += (J[378] * K[378] + J[379] * K[379] + J[380] * K[380]) + (J[381] * K[381] + J[382] * K[382] + J[383] * K[383]);
    a[245] += (J[390] * K[186] + J[391] * K[187] + J[392] * K[188]) + (J[393] * K[189] + J[394] * K[190] + J[395] * K[191]);
    a[246] += (J[390] * K[198] + J[391] * K[199] + J[392] * K[200]) + (J[393] * K[201] + J[394] * K[202] + J[395] * K[203]);
    a[247] += (J[390] * K[210] + J[391] * K[211] + J[392] * K[212]) + (J[393] * K[213] + J[394] * K[214] + J[395] * K[215]);
    a[259] += (J[390] * K[354] + J[391] * K[355] + J[392] * K[356]) + (J[393] * K[357] + J[394] * K[358] + J[395] * K[359]);
    a[260] += (J[390] * K[366] + J[391] * K[367] + J[392] * K[368]) + (J[393] * K[369] + J[394] * K[370] + J[395] * K[371]);
    a[261] += (J[390] * K[378] + J[391] * K[379] + J[392] * K[380]) + (J[393] * K[381] + J[394] * K[382] + J[395] * K[383]);
    a[32] += (J[390] * K[390] + J[391] * K[391] + J[392] * K[392]) + (J[393] * K[393] + J[394] * K[394] + J[395] * K[395]);
    a[262] += (J[402] * K[186] + J[403] * K[187] + J[404] * K[188]) + (J[405] * K[189] + J[406] * K[190] + J[407] * K[191]);
    a[263] += (J[402] * K[198] + J[403] * K[199] + J[404] * K[200]) + (J[405] * K[201] + J[406] * K[202] + J[407] * K[203]);
    a[264] += (J[402] * K[210] + J[403] * K[211] + J[404] * K[212]) + (J[405] * K[213] + J[406] * K[214] + J[407] * K[215]);
    a[276] += (J[402] * K[354] + J[403] * K[355] + J[404] * K[356]) + (J[405] * K[357] + J[406] * K[358] + J[407] * K[359]);
    a[277] += (J[402] * K[366] + J[403] * K[367] + J[404] * K[368]) + (J[405] * K[369] + J[406] * K[370] + J[407] * K[371]);
    a[278] += (J[402] * K[378] + J[403] * K[379] + J[404] * K[380]) + (J[405] * K[381] + J[406] * K[382] + J[407] * K[383]);
    a[279] += (J[402] * K[390] + J[403] * K[391] + J[404] * K[392]) + (J[405] * K[393] + J[406] * K[394] + J[407] * K[395]);
    a[33] += (J[402] * K[402] + J[403] * K[403] + J[404] * K[404]) + (J[405] * K[405] + J[406] * K[406] + J[407] * K[407]);
    a[10] += (J[120] * K[120] + J[121] * K[121] + J[122] * K[122]) + (J[123] * K[123] + J[124] * K[124] + J[125] * K[125]);
    a[79] += (J[132] * K[120] + J[133] * K[121] + J[134] * K[122]) + (J[135] * K[123] + J[136] * K[124] + J[137] * K[125]);
    a[11] += (J[132] * K[132] + J[133] * K[133] + J[134] * K[134]) + (J[135] * K[135] + J[136] * K[136] + J[137] * K[137]);
    a[80] += (J[144] * K[120] + J[145] * K[121] + J[146] * K[122]) + (J[147] * K[123] + J[148] * K[124] + J[149] * K[125]);
    a[81] += (J[144] * K[132] + J[145] * K[133] + J[146] * K[134]) + (J[147] * K[135] + J[148] * K[136] + J[149] * K[137]);
    a[12] += (J[144] * K[144] + J[145] * K[145] + J[146] * K[146]) + (J[147] * K[147] + J[148] * K[148] + J[149] * K[149]);
    a[15] += (J[180] * K[180] + J[181] * K[181] + J[182] * K[182]) + (J[183] * K[183] + J[184] * K[184] + J[185] * K[185]);
    a[89] += (J[192] * K[180] + J[193] * K[181] + J[194] * K[182]) + (J[195] * K[183] + J[196] * K[184] + J[197] * K[185]);
    a[16] += (J[192] * K[192] + J[193] * K[193] + J[194] * K[194]) + (J[195] * K[195] + J[196] * K[196] + J[197] * K[197]);
    a[90] += (J[204] * K[180] + J[205] * K[181] + J[206] * K[182]) + (J[207] * K[183] + J[208] * K[184] + J[209] * K[185]);
    a[91] += (J[204] * K[192] + J[205] * K[193] + J[206] * K[194]) + (J[207] * K[195] + J[208] * K[196] + J[209] * K[197]);
    a[17] += (J[204] * K[204] + J[205] * K[205] + J[206] * K[206]) + (J[207] * K[207] + J[208] * K[208] + J[209] * K[209]);
    a[0] += (J[6] * K[6] + J[7] * K[7] + J[8] * K[8]) + (J[9] * K[9] + J[10] * K[10] + J[11] * K[11]);
    a[34] += (J[18] * K[6] + J[19] * K[7] + J[20] * K[8]) + (J[21] * K[9] + J[22] * K[10] + J[23] * K[11]);
    a[1] += (J[18] * K[18] + J[19] * K[19] + J[20] * K[20]) + (J[21] * K[21] + J[22] * K[22] + J[23] * K[23]);
    a[35] += (J[30] * K[6] + J[31] * K[7] + J[32] * K[8]) + (J[33] * K[9] + J[34] * K[10] + J[35] * K[11]);
    a[36] += (J[30] * K[18] + J[31] * K[19] + J[32] * K[20]) + (J[33] * K[21] + J[34] * K[22] + J[35] * K[23]);
    a[2] += (J[30] * K[30] + J[31] * K[31] + J[32] * K[32]) + (J[33] * K[33] + J[34] * K[34] + J[35] * K[35]);
    a[37] += (J[42] * K[6] + J[43] * K[7] + J[44] * K[8]) + (J[45] * K[9] + J[46] * K[10] + J[47] * K[11]);
    a[38] += (J[42] * K[18] + J[43] * K[19] + J[44] * K[20]) + (J[45] * K[21] + J[46] * K[22] + J[47] * K[23]);
    a[39] += (J[42] * K[30] + J[43] * K[31] + J[44] * K[32]) + (J[45] * K[33] + J[46] * K[34] + J[47] * K[35]);
    a[3] += (J[42] * K[42] + J[43] * K[43] + J[44] * K[44]) + (J[45] * K[45] + J[46] * K[46] + J[47] * K[47]);
    a[40] += (J[54] * K[6] + J[55] * K[7] + J[56] * K[8]) + (J[57] * K[9] + J[58] * K[10] + J[59] * K[11]);
    a[41] += (J[54] * K[18] + J[55] * K[19] + J[56] * K[20]) + (J[57] * K[21] + J[58] * K[22] + J[59] * K[23]);
    a[42] += (J[54] * K[30] + J[55] * K[31] + J[56] * K[32]) + (J[57] * K[33] + J[58] * K[34] + J[59] * K[35]);
    a[43] += (J[54] * K[42] + J[55] * K[43] + J[56] * K[44]) + (J[57] * K[45] + J[58] * K[46] + J[59] * K[47]);
    a[4] += (J[54] * K[54] + J[55] * K[55] + J[56] * K[56]) + (J[57] * K[57] + J[58] * K[58] + J[59] * K[59]);
    a[44] += (J[66] * K[6] + J[67] * K[7] + J[68] * K[8]) + (J[69] * K[9] + J[70] * K[10] + J[71] * K[11]);
    a[45] += (J[66] * K[18] + J[67] * K[19] + J[68] * K[20]) + (J[69] * K[21] + J[70] * K[22] + J[71] * K[23]);
    a[46] += (J[66] * K[30] + J[67] * K[31] + J[68] * K[32]) + (J[69] * K[33] + J[70] * K[34] + J[71] * K[35]);
    a[47] += (J[66] * K[42] + J[67] * K[43] + J[68] * K[44]) + (J[69] * K[45] + J[70] * K[46] + J[71] * K[47]);
    a[48] += (J[66] * K[54] + J[67] * K[55] + J[68] * K[56]) + (J[69] * K[57] + J[70] * K[58] + J[71] * K[59]);
    a[5] += (J[66] * K[66] + J[67] * K[67] + J[68] * K[68]) + (J[69] * K[69] + J[70] * K[70] + J[71] * K[71]);
    a[99] += (J[246] * K[6] + J[247] * K[7] + J[248] * K[8]) + (J[249] * K[9] + J[250] * K[10] + J[251] * K[11]);
    a[100] += (J[246] * K[18] + J[247] * K[19] + J[248] * K[20]) + (J[249] * K[21] + J[250] * K[22] + J[251] * K[23]);
    a[101] += (J[246] * K[30] + J[247] * K[31] + J[248] * K[32]) + (J[249] * K[33] + J[250] * K[34] + J[251] * K[35]);
    a[102] += (J[246] * K[42] + J[247] * K[43] + J[248] * K[44]) + (J[249] * K[45] + J[250] * K[46] + J[251] * K[47]);
    a[103] += (J[246] * K[54] + J[247] * K[55] + J[248] * K[56]) + (J[249] * K[57] + J[250] * K[58] + J[251] * K[59]);
    a[104] += (J[246] * K[66] + J[247] * K[67] + J[248] * K[68]) + (J[249] * K[69] + J[250] * K[70] + J[251] * K[71]);
    a[20] += (J[246] * K[246] + J[247] * K[247] + J[248] * K[248]) + (J[249] * K[249] + J[250] * K[250] + J[251] * K[251]);
    a[109] += (J[258] * K[6] + J[259] * K[7] + J[260] * K[8]) + (J[261] * K[9] + J[262] * K[10] + J[263] * K[11]);
    a[110] += (J[258] * K[18] + J[259] * K[19] + J[260] * K[20]) + (J[261] * K[21] + J[262] * K[22] + J[263] * K[23]);
    a[111] += (J[258] * K[30] + J[259] * K[31] + J[260] * K[32]) + (J[261] * K[33] + J[262] * K[34] + J[263] * K[35]);
    a[112] += (J[258] * K[42] + J[259] * K[43] + J[260] * K[44]) + (J[261] * K[45] + J[262] * K[46] + J[263] * K[47]);
    a[113] += (J[258] * K[54] + J[259] * K[55] + J[260] * K[56]) + (J[261] * K[57] + J[262] * K[58] + J[263] * K[59]);
    a[114] += (J[258] * K[66] + J[259] * K[67] + J[260] * K[68]) + (J[261] * K[69] + J[262] * K[70] + J[263] * K[71]);
    a[119] += (J[258] * K[246] + J[259] * K[247] + J[260] * K[248]) + (J[261] * K[249] + J[262] * K[250] + J[263] * K[251]);
    a[21] += (J[258] * K[258] + J[259] * K[259] + J[260] * K[260]) + (J[261] * K[261] + J[262] * K[262] + J[263] * K[263]);
    a[120] += (J[270] * K[6] + J[271] * K[7] + J[272] * K[8]) + (J[273] * K[9] + J[274] * K[10] + J[275] * K[11]);
    a[121] += (J[270] * K[18] + J[271] * K[19] + J[272] * K[20]) + (J[273] * K[21] + J[274] * K[22] + J[275] * K[23]);
    a[122] += (J[270] * K[30] + J[271] * K[31] + J[272] * K[32]) + (J[273] * K[33] + J[274] * K[34] + J[275] * K[35]);
    a[123] += (J[270] * K[42] + J[271] * K[43] + J[272] * K[44]) + (J[273] * K[45] + J[274] * K[46] + J[275] * K[47]);
    a[124] += (J[270] * K[54] + J[271] * K[55] + J[272] * K[56]) + (J[273] * K[57] + J[274] * K[58] + J[275] * K[59]);
    a[125] += (J[270] * K[66] + J[271] * K[67] + J[272] * K[68]) + (J[273] * K[69] + J[274] * K[70] + J[275] * K[71]);
    a[130] += (J[270] * K[246] + J[271] * K[247] + J[272] * K[248]) + (J[273] * K[249] + J[274] * K[250] + J[275] * K[251]);
    a[131] += (J[270] * K[258] + J[271] * K[259] + J[272] * K[260]) + (J[273] * K[261] + J[274] * K[262] + J[275] * K[263]);
    a[22] += (J[270] * K[270] + J[271] * K[271] + J[272] * K[272]) + (J[273] * K[273] + J[274] * K[274] + J[275] * K[275]);
    a[132] += (J[282] * K[6] + J[283] * K[7] + J[284] * K[8]) + (J[285] * K[9] + J[286] * K[10] + J[287] * K[11]);
    a[133] += (J[282] * K[18] + J[283] * K[19] + J[284] * K[20]) + (J[285] * K[21] + J[286] * K[22] + J[287] * K[23]);
    a[134] += (J[282] * K[30] + J[283] * K[31] + J[284] * K[32]) + (J[285] * K[33] + J[286] * K[34] + J[287] * K[35]);
    a[135] += (J[282] * K[42] + J[283] * K[43] + J[284] * K[44]) + (J[285] * K[45] + J[286] * K[46] + J[287] * K[47]);
    a[136] += (J[282] * K[54] + J[283] * K[55] + J[284] * K[56]) + (J[285] * K[57] + J[286] * K[58] + J[287] * K[59]);
    a[137] += (J[282] * K[66] + J[283] * K[67] + J[284] * K[68]) + (J[285] * K[69] + J[286] * K[70] + J[287] * K[71]);
    a[142] += (J[282] * K[246] + J[283] * K[247] + J[284] * K[248]) + (J[285] * K[249] + J[286] * K[250] + J[287] * K[251]);
    a[143] += (J[282] * K[258] + J[283] * K[259] + J[284] * K[260]) + (J[285] * K[261] + J[286] * K[262] + J[287] * K[263]);
    a[144] += (J[282] * K[270] + J[283] * K[271] + J[284] * K[272]) + (J[285] * K[273] + J[286] * K[274] + J[287] * K[275]);
    a[23] += (J[282] * K[282] + J[283] * K[283] + J[284] * K[284]) + (J[285] * K[285] + J[286] * K[286] + J[287] * K[287]);
    a[0] += (J[0] * K[0] + J[1] * K[1] + J[2] * K[2]) + (J[3] * K[3] + J[4] * K[4] + J[5] * K[5]);
    a[34] += (J[12] * K[0] + J[13] * K[1] + J[14] * K[2]) + (J[15] * K[3] + J[16] * K[4] + J[17] * K[5]);
    a[1] += (J[12] * K[12] + J[13] * K[13] + J[14] * K[14]) + (J[15] * K[15] + J[16] * K[16] + J[17] * K[17]);
    a[35] += (J[24] * K[0] + J[25] * K[1] + J[26] * K[2]) + (J[27] * K[3] + J[28] * K[4] + J[29] * K[5]);
    a[36] += (J[24] * K[12] + J[25] * K[13] + J[26] * K[14]) + (J[27] * K[15] + J[28] * K[16] + J[29] * K[17]);
    a[2] += (J[24] * K[24] + J[25] * K[25] + J[26] * K[26]) + (J[27] * K[27] + J[28] * K[28] + J[29] * K[29]);
    a[3] += (J[36] * K[36] + J[37] * K[37] + J[38] * K[38]) + (J[39] * K[39] + J[40] * K[40] + J[41] * K[41]);
    a[43] += (J[48] * K[36] + J[49] * K[37] + J[50] * K[38]) + (J[51] * K[39] + J[52] * K[40] + J[53] * K[41]);
    a[4] += (J[48] * K[48] + J[49] * K[49] + J[50] * K[50]) + (J[51] * K[51] + J[52] * K[52] + J[53] * K[53]);
    a[47] += (J[60] * K[36] + J[61] * K[37] + J[62] * K[38]) + (J[63] * K[39] + J[64] * K[40] + J[65] * K[41]);
    a[48] += (J[60] * K[48] + J[61] * K[49] + J[62] * K[50]) + (J[63] * K[51] + J[64] * K[52] + J[65] * K[53]);
    a[5] += (J[60] * K[60] + J[61] * K[61] + J[62] * K[62]) + (J[63] * K[63] + J[64] * K[64] + J[65] * K[65]);
    a[82] += J[165] * K[129] + J[166] * K[130] + J[167] * K[131];
    a[83] += J[165] * K[141] + J[166] * K[142] + J[167] * K[143];
    a[84] += J[165] * K[153] + J[166] * K[154] + J[167] * K[155];
    a[13] += J[165] * K[165] + J[166] * K[166] + J[167] * K[167];
    a[85] += J[177] * K[129] + J[178] * K[130] + J[179] * K[131];
    a[86] += J[177] * K[141] + J[178] * K[142] + J[179] * K[143];
    a[87] += J[177] * K[153] + J[178] * K[154] + J[179] * K[155];
    a[88] += J[177] * K[165] + J[178] * K[166] + J[179] * K[167];
    a[14] += J[177] * K[177] + J[178] * K[178] + J[179] * K[179];
    a[148] += J[297] * K[165] + J[298] * K[166] + J[299] * K[167];
    a[149] += J[297] * K[177] + J[298] * K[178] + J[299] * K[179];
    a[157] += J[309] * K[165] + J[310] * K[166] + J[311] * K[167];
    a[158] += J[309] * K[177] + J[310] * K[178] + J[311] * K[179];
    a[167] += J[321] * K[165] + J[322] * K[166] + J[323] * K[167];
    a[168] += J[321] * K[177] + J[322] * K[178] + J[323] * K[179];
    a[178] += J[333] * K[165] + J[334] * K[166] + J[335] * K[167];
    a[179] += J[333] * K[177] + J[334] * K[178] + J[335] * K[179];
    a[190] += J[345] * K[165] + J[346] * K[166] + J[347] * K[167];
    a[191] += J[345] * K[177] + J[346] * K[178] + J[347] * K[179];
    a[92] += J[225] * K[189] + J[226] * K[190] + J[227] * K[191];
    a[93] += J[225] * K[201] + J[226] * K[202] + J[227] * K[203];
    a[94] += J[225] * K[213] + J[226] * K[214] + J[227] * K[215];
    a[18] += J[225] * K[225] + J[226] * K[226] + J[227] * K[227];
    a[95] += J[237] * K[189] + J[238] * K[190] + J[239] * K[191];
    a[96] += J[237] * K[201] + J[238] * K[202] + J[239] * K[203];
    a[97] += J[237] * K[213] + J[238] * K[214] + J[239] * K[215];
    a[98] += J[237] * K[225] + J[238] * K[226] + J[239] * K[227];
    a[19] += J[237] * K[237] + J[238] * K[238] + J[239] * K[239];
    a[203] += J[357] * K[225] + J[358] * K[226] + J[359] * K[227];
    a[204] += J[357] * K[237] + J[358] * K[238] + J[359] * K[239];
    a[217] += J[369] * K[225] + J[370] * K[226] + J[371] * K[227];
    a[218] += J[369] * K[237] + J[370] * K[238] + J[371] * K[239];
    a[232] += J[381] * K[225] + J[382] * K[226] + J[383] * K[227];
    a[233] += J[381] * K[237] + J[382] * K[238] + J[383] * K[239];
    a[248] += J[393] * K[225] + J[394] * K[226] + J[395] * K[227];
    a[249] += J[393] * K[237] + J[394] * K[238] + J[395] * K[239];
    a[265] += J[405] * K[225] + J[406] * K[226] + J[407] * K[227];
    a[266] += J[405] * K[237] + J[406] * K[238] + J[407] * K[239];
    a[82] += J[159] * K[123] + J[160] * K[124] + J[161] * K[125];
    a[83] += J[159] * K[135] + J[160] * K[136] + J[161] * K[137];
    a[84] += J[159] * K[147] + J[160] * K[148] + J[161] * K[149];
    a[13] += J[159] * K[159] + J[160] * K[160] + J[161] * K[161];
    a[85] += J[171] * K[123] + J[172] * K[124] + J[173] * K[125];
    a[86] += J[171] * K[135] + J[172] * K[136] + J[173] * K[137];
    a[87] += J[171] * K[147] + J[172] * K[148] + J[173] * K[149];
    a[88] += J[171] * K[159] + J[172] * K[160] + J[173] * K[161];
    a[14] += J[171] * K[171] + J[172] * K[172] + J[173] * K[173];
    a[92] += J[219] * K[183] + J[220] * K[184] + J[221] * K[185];
    a[93] += J[219] * K[195] + J[220] * K[196] + J[221] * K[197];
    a[94] += J[219] * K[207] + J[220] * K[208] + J[221] * K[209];
    a[18] += J[219] * K[219] + J[220] * K[220] + J[221] * K[221];
    a[95] += J[231] * K[183] + J[232] * K[184] + J[233] * K[185];
    a[96] += J[231] * K[195] + J[232] * K[196] + J[233] * K[197];
    a[97] += J[231] * K[207] + J[232] * K[208] + J[233] * K[209];
    a[98] += J[231] * K[219] + J[232] * K[220] + J[233] * K[221];
    a[19] += J[231] * K[231] + J[232] * K[232] + J[233] * K[233];
    a[49] += J[81] * K[9] + J[82] * K[10] + J[83] * K[11];
    a[50] += J[81] * K[21] + J[82] * K[22] + J[83] * K[23];
    a[51] += J[81] * K[33] + J[82] * K[34] + J[83] * K[35];
    a[52] += J[81] * K[45] + J[82] * K[46] + J[83] * K[47];
    a[53] += J[81] * K[57] + J[82] * K[58] + J[83] * K[59];
    a[54] += J[81] * K[69] + J[82] * K[70] + J[83] * K[71];
    a[6] += J[81] * K[81] + J[82] * K[82] + J[83] * K[83];
    a[55] += J[93] * K[9] + J[94] * K[10] + J[95] * K[11];
    a[56] += J[93] * K[21] + J[94] * K[22] + J[95] * K[23];
    a[57] += J[93] * K[33] + J[94] * K[34] + J[95] * K[35];
    a[58] += J[93] * K[45] + J[94] * K[46] + J[95] * K[47];
    a[59] += J[93] * K[57] + J[94] * K[58] + J[95] * K[59];
    a[60] += J[93] * K[69] + J[94] * K[70] + J[95] * K[71];
    a[61] += J[93] * K[81] + J[94] * K[82] + J[95] * K[83];
    a[7] += J[93] * K[93] + J[94] * K[94] + J[95] * K[95];
    a[62] += J[105] * K[9] + J[106] * K[10] + J[107] * K[11];
    a[63] += J[105] * K[21] + J[106] * K[22] + J[107] * K[23];
    a[64] += J[105] * K[33] + J[106] * K[34] + J[107] * K[35];
    a[65] += J[105] * K[45] + J[106] * K[46] + J[107] * K[47];
    a[66] += J[105] * K[57] + J[106] * K[58] + J[107] * K[59];
    a[67] += J[105] * K[69] + J[106] * K[70] + J[107] * K[71];
    a[68] += J[105] * K[81] + J[106] * K[82] + J[107] * K[83];
    a[69] += J[105] * K[93] + J[106] * K[94] + J[107] * K[95];
    a[8] += J[105] * K[105] + J[106] * K[106] + J[107] * K[107];
    a[70] += J[117] * K[9] + J[118] * K[10] + J[119] * K[11];
    a[71] += J[117] * K[21] + J[118] * K[22] + J[119] * K[23];
    a[72] += J[117] * K[33] + J[118] * K[34] + J[119] * K[35];
    a[73] += J[117] * K[45] + J[118] * K[46] + J[119] * K[47];
    a[74] += J[117] * K[57] + J[118] * K[58] + J[119] * K[59];
    a[75] += J[117] * K[69] + J[118] * K[70] + J[119] * K[71];
    a[76] += J[117] * K[81] + J[118] * K[82] + J[119] * K[83];
    a[77] += J[117] * K[93] + J[118] * K[94] + J[119] * K[95];
    a[78] += J[117] * K[105] + J[118] * K[106] + J[119] * K[107];
    a[9] += J[117] * K[117] + J[118] * K[118] + J[119] * K[119];
    a[105] += J[249] * K[81] + J[250] * K[82] + J[251] * K[83];
    a[106] += J[249] * K[93] + J[250] * K[94] + J[251] * K[95];
    a[107] += J[249] * K[105] + J[250] * K[106] + J[251] * K[107];
    a[108] += J[249] * K[117] + J[250] * K[118] + J[251] * K[119];
    a[115] += J[261] * K[81] + J[262] * K[82] + J[263] * K[83];
    a[116] += J[261] * K[93] + J[262] * K[94] + J[263] * K[95];
    a[117] += J[261] * K[105] + J[262] * K[106] + J[263] * K[107];
    a[118] += J[261] * K[117] + J[262] * K[118] + J[263] * K[119];
    a[126] += J[273] * K[81] + J[274] * K[82] + J[275] * K[83];
    a[127] += J[273] * K[93] + J[274] * K[94] + J[275] * K[95];
    a[128] += J[273] * K[105] + J[274] * K[106] + J[275] * K[107];
    a[129] += J[273] * K[117] + J[274] * K[118] + J[275] * K[119];
    a[138] += J[285] * K[81] + J[286] * K[82] + J[287] * K[83];
    a[139] += J[285] * K[93] + J[286] * K[94] + J[287] * K[95];
    a[140] += J[285] * K[105] + J[286] * K[106] + J[287] * K[107];
    a[141] += J[285] * K[117] + J[286] * K[118] + J[287] * K[119];
    a[49] += J[75] * K[3] + J[76] * K[4] + J[77] * K[5];
    a[50] += J[75] * K[15] + J[76] * K[16] + J[77] * K[17];
    a[51] += J[75] * K[27] + J[76] * K[28] + J[77] * K[29];
    a[6] += J[75] * K[75] + J[76] * K[76] + J[77] * K[77];
    a[55] += J[87] * K[3] + J[88] * K[4] + J[89] * K[5];
    a[56] += J[87] * K[15] + J[88] * K[16] + J[89] * K[17];
    a[57] += J[87] * K[27] + J[88] * K[28] + J[89] * K[29];
    a[61] += J[87] * K[75] + J[88] * K[76] + J[89] * K[77];
    a[7] += J[87] * K[87] + J[88] * K[88] + J[89] * K[89];
    a[65] += J[99] * K[39] + J[100] * K[40] + J[101] * K[41];
    a[66] += J[99] * K[51] + J[100] * K[52] + J[101] * K[53];
    a[67] += J[99] * K[63] + J[100] * K[64] + J[101] * K[65];
    a[8] += J[99] * K[99] + J[100] * K[100] + J[101] * K[101];
    a[73] += J[111] * K[39] + J[112] * K[40] + J[113] * K[41];
    a[74] += J[111] * K[51] + J[112] * K[52] + J[113] * K[53];
    a[75] += J[111] * K[63] + J[112] * K[64] + J[113] * K[65];
    a[78] += J[111] * K[99] + J[112] * K[100] + J[113] * K[101];
    a[9] += J[111] * K[111] + J[112] * K[112] + J[113] * K[113];
}

static void mb_m1_f(MbSys *s) {
    mbreal *a = s->a, *ld = s->a + 34, *l = s->lv, *id = s->id, *y = s->lam;
    const mbreal *b = s->rhs;
    mbreal d;
    d = a[0];
    id[0] = 1 / d;
    l[0] = ld[0] * id[0];
    l[1] = ld[1] * id[0];
    l[3] = ld[3] * id[0];
    l[6] = ld[6] * id[0];
    l[10] = ld[10] * id[0];
    l[15] = ld[15] * id[0];
    l[21] = ld[21] * id[0];
    l[28] = ld[28] * id[0];
    l[36] = ld[36] * id[0];
    l[65] = ld[65] * id[0];
    l[75] = ld[75] * id[0];
    l[86] = ld[86] * id[0];
    l[98] = ld[98] * id[0];
    d = a[1] - l[0] * ld[0];
    id[1] = 1 / d;
    ld[2] = ld[2] - l[1] * ld[0];
    l[2] = ld[2] * id[1];
    ld[4] = ld[4] - l[3] * ld[0];
    l[4] = ld[4] * id[1];
    ld[7] = ld[7] - l[6] * ld[0];
    l[7] = ld[7] * id[1];
    ld[11] = ld[11] - l[10] * ld[0];
    l[11] = ld[11] * id[1];
    ld[16] = ld[16] - l[15] * ld[0];
    l[16] = ld[16] * id[1];
    ld[22] = ld[22] - l[21] * ld[0];
    l[22] = ld[22] * id[1];
    ld[29] = ld[29] - l[28] * ld[0];
    l[29] = ld[29] * id[1];
    ld[37] = ld[37] - l[36] * ld[0];
    l[37] = ld[37] * id[1];
    ld[66] = ld[66] - l[65] * ld[0];
    l[66] = ld[66] * id[1];
    ld[76] = ld[76] - l[75] * ld[0];
    l[76] = ld[76] * id[1];
    ld[87] = ld[87] - l[86] * ld[0];
    l[87] = ld[87] * id[1];
    ld[99] = ld[99] - l[98] * ld[0];
    l[99] = ld[99] * id[1];
    d = a[2] - l[1] * ld[1] - l[2] * ld[2];
    id[2] = 1 / d;
    ld[5] = ld[5] - l[3] * ld[1] - l[4] * ld[2];
    l[5] = ld[5] * id[2];
    ld[8] = ld[8] - l[6] * ld[1] - l[7] * ld[2];
    l[8] = ld[8] * id[2];
    ld[12] = ld[12] - l[10] * ld[1] - l[11] * ld[2];
    l[12] = ld[12] * id[2];
    ld[17] = ld[17] - l[15] * ld[1] - l[16] * ld[2];
    l[17] = ld[17] * id[2];
    ld[23] = ld[23] - l[21] * ld[1] - l[22] * ld[2];
    l[23] = ld[23] * id[2];
    ld[30] = ld[30] - l[28] * ld[1] - l[29] * ld[2];
    l[30] = ld[30] * id[2];
    ld[38] = ld[38] - l[36] * ld[1] - l[37] * ld[2];
    l[38] = ld[38] * id[2];
    ld[67] = ld[67] - l[65] * ld[1] - l[66] * ld[2];
    l[67] = ld[67] * id[2];
    ld[77] = ld[77] - l[75] * ld[1] - l[76] * ld[2];
    l[77] = ld[77] * id[2];
    ld[88] = ld[88] - l[86] * ld[1] - l[87] * ld[2];
    l[88] = ld[88] * id[2];
    ld[100] = ld[100] - l[98] * ld[1] - l[99] * ld[2];
    l[100] = ld[100] * id[2];
    d = a[3] - l[3] * ld[3] - l[4] * ld[4] - l[5] * ld[5];
    id[3] = 1 / d;
    ld[9] = ld[9] - l[6] * ld[3] - l[7] * ld[4] - l[8] * ld[5];
    l[9] = ld[9] * id[3];
    ld[13] = ld[13] - l[10] * ld[3] - l[11] * ld[4] - l[12] * ld[5];
    l[13] = ld[13] * id[3];
    ld[18] = ld[18] - l[15] * ld[3] - l[16] * ld[4] - l[17] * ld[5];
    l[18] = ld[18] * id[3];
    ld[24] = ld[24] - l[21] * ld[3] - l[22] * ld[4] - l[23] * ld[5];
    l[24] = ld[24] * id[3];
    ld[31] = ld[31] - l[28] * ld[3] - l[29] * ld[4] - l[30] * ld[5];
    l[31] = ld[31] * id[3];
    ld[39] = ld[39] - l[36] * ld[3] - l[37] * ld[4] - l[38] * ld[5];
    l[39] = ld[39] * id[3];
    ld[68] = ld[68] - l[65] * ld[3] - l[66] * ld[4] - l[67] * ld[5];
    l[68] = ld[68] * id[3];
    ld[78] = ld[78] - l[75] * ld[3] - l[76] * ld[4] - l[77] * ld[5];
    l[78] = ld[78] * id[3];
    ld[89] = ld[89] - l[86] * ld[3] - l[87] * ld[4] - l[88] * ld[5];
    l[89] = ld[89] * id[3];
    ld[101] = ld[101] - l[98] * ld[3] - l[99] * ld[4] - l[100] * ld[5];
    l[101] = ld[101] * id[3];
    d = a[4] - l[6] * ld[6] - l[7] * ld[7] - l[8] * ld[8] - l[9] * ld[9];
    id[4] = 1 / d;
    ld[14] = ld[14] - l[10] * ld[6] - l[11] * ld[7] - l[12] * ld[8] - l[13] * ld[9];
    l[14] = ld[14] * id[4];
    ld[19] = ld[19] - l[15] * ld[6] - l[16] * ld[7] - l[17] * ld[8] - l[18] * ld[9];
    l[19] = ld[19] * id[4];
    ld[25] = ld[25] - l[21] * ld[6] - l[22] * ld[7] - l[23] * ld[8] - l[24] * ld[9];
    l[25] = ld[25] * id[4];
    ld[32] = ld[32] - l[28] * ld[6] - l[29] * ld[7] - l[30] * ld[8] - l[31] * ld[9];
    l[32] = ld[32] * id[4];
    ld[40] = ld[40] - l[36] * ld[6] - l[37] * ld[7] - l[38] * ld[8] - l[39] * ld[9];
    l[40] = ld[40] * id[4];
    ld[69] = ld[69] - l[65] * ld[6] - l[66] * ld[7] - l[67] * ld[8] - l[68] * ld[9];
    l[69] = ld[69] * id[4];
    ld[79] = ld[79] - l[75] * ld[6] - l[76] * ld[7] - l[77] * ld[8] - l[78] * ld[9];
    l[79] = ld[79] * id[4];
    ld[90] = ld[90] - l[86] * ld[6] - l[87] * ld[7] - l[88] * ld[8] - l[89] * ld[9];
    l[90] = ld[90] * id[4];
    ld[102] = ld[102] - l[98] * ld[6] - l[99] * ld[7] - l[100] * ld[8] - l[101] * ld[9];
    l[102] = ld[102] * id[4];
    d = a[5] - l[10] * ld[10] - l[11] * ld[11] - l[12] * ld[12] - l[13] * ld[13] - l[14] * ld[14];
    id[5] = 1 / d;
    ld[20] = ld[20] - l[15] * ld[10] - l[16] * ld[11] - l[17] * ld[12] - l[18] * ld[13] - l[19] * ld[14];
    l[20] = ld[20] * id[5];
    ld[26] = ld[26] - l[21] * ld[10] - l[22] * ld[11] - l[23] * ld[12] - l[24] * ld[13] - l[25] * ld[14];
    l[26] = ld[26] * id[5];
    ld[33] = ld[33] - l[28] * ld[10] - l[29] * ld[11] - l[30] * ld[12] - l[31] * ld[13] - l[32] * ld[14];
    l[33] = ld[33] * id[5];
    ld[41] = ld[41] - l[36] * ld[10] - l[37] * ld[11] - l[38] * ld[12] - l[39] * ld[13] - l[40] * ld[14];
    l[41] = ld[41] * id[5];
    ld[70] = ld[70] - l[65] * ld[10] - l[66] * ld[11] - l[67] * ld[12] - l[68] * ld[13] - l[69] * ld[14];
    l[70] = ld[70] * id[5];
    ld[80] = ld[80] - l[75] * ld[10] - l[76] * ld[11] - l[77] * ld[12] - l[78] * ld[13] - l[79] * ld[14];
    l[80] = ld[80] * id[5];
    ld[91] = ld[91] - l[86] * ld[10] - l[87] * ld[11] - l[88] * ld[12] - l[89] * ld[13] - l[90] * ld[14];
    l[91] = ld[91] * id[5];
    ld[103] = ld[103] - l[98] * ld[10] - l[99] * ld[11] - l[100] * ld[12] - l[101] * ld[13] - l[102] * ld[14];
    l[103] = ld[103] * id[5];
    d = a[6] - l[15] * ld[15] - l[16] * ld[16] - l[17] * ld[17] - l[18] * ld[18] - l[19] * ld[19] - l[20] * ld[20];
    id[6] = 1 / d;
    ld[27] = ld[27] - l[21] * ld[15] - l[22] * ld[16] - l[23] * ld[17] - l[24] * ld[18] - l[25] * ld[19] - l[26] * ld[20];
    l[27] = ld[27] * id[6];
    ld[34] = ld[34] - l[28] * ld[15] - l[29] * ld[16] - l[30] * ld[17] - l[31] * ld[18] - l[32] * ld[19] - l[33] * ld[20];
    l[34] = ld[34] * id[6];
    ld[42] = ld[42] - l[36] * ld[15] - l[37] * ld[16] - l[38] * ld[17] - l[39] * ld[18] - l[40] * ld[19] - l[41] * ld[20];
    l[42] = ld[42] * id[6];
    ld[71] = ld[71] - l[65] * ld[15] - l[66] * ld[16] - l[67] * ld[17] - l[68] * ld[18] - l[69] * ld[19] - l[70] * ld[20];
    l[71] = ld[71] * id[6];
    ld[81] = ld[81] - l[75] * ld[15] - l[76] * ld[16] - l[77] * ld[17] - l[78] * ld[18] - l[79] * ld[19] - l[80] * ld[20];
    l[81] = ld[81] * id[6];
    ld[92] = ld[92] - l[86] * ld[15] - l[87] * ld[16] - l[88] * ld[17] - l[89] * ld[18] - l[90] * ld[19] - l[91] * ld[20];
    l[92] = ld[92] * id[6];
    ld[104] = ld[104] - l[98] * ld[15] - l[99] * ld[16] - l[100] * ld[17] - l[101] * ld[18] - l[102] * ld[19] - l[103] * ld[20];
    l[104] = ld[104] * id[6];
    d = a[7] - l[21] * ld[21] - l[22] * ld[22] - l[23] * ld[23] - l[24] * ld[24] - l[25] * ld[25] - l[26] * ld[26] - l[27] * ld[27];
    id[7] = 1 / d;
    ld[35] = ld[35] - l[28] * ld[21] - l[29] * ld[22] - l[30] * ld[23] - l[31] * ld[24] - l[32] * ld[25] - l[33] * ld[26] - l[34] * ld[27];
    l[35] = ld[35] * id[7];
    ld[43] = ld[43] - l[36] * ld[21] - l[37] * ld[22] - l[38] * ld[23] - l[39] * ld[24] - l[40] * ld[25] - l[41] * ld[26] - l[42] * ld[27];
    l[43] = ld[43] * id[7];
    ld[72] = ld[72] - l[65] * ld[21] - l[66] * ld[22] - l[67] * ld[23] - l[68] * ld[24] - l[69] * ld[25] - l[70] * ld[26] - l[71] * ld[27];
    l[72] = ld[72] * id[7];
    ld[82] = ld[82] - l[75] * ld[21] - l[76] * ld[22] - l[77] * ld[23] - l[78] * ld[24] - l[79] * ld[25] - l[80] * ld[26] - l[81] * ld[27];
    l[82] = ld[82] * id[7];
    ld[93] = ld[93] - l[86] * ld[21] - l[87] * ld[22] - l[88] * ld[23] - l[89] * ld[24] - l[90] * ld[25] - l[91] * ld[26] - l[92] * ld[27];
    l[93] = ld[93] * id[7];
    ld[105] = ld[105] - l[98] * ld[21] - l[99] * ld[22] - l[100] * ld[23] - l[101] * ld[24] - l[102] * ld[25] - l[103] * ld[26] - l[104] * ld[27];
    l[105] = ld[105] * id[7];
    d = a[8] - l[28] * ld[28] - l[29] * ld[29] - l[30] * ld[30] - l[31] * ld[31] - l[32] * ld[32] - l[33] * ld[33] - l[34] * ld[34] - l[35] * ld[35];
    id[8] = 1 / d;
    ld[44] = ld[44] - l[36] * ld[28] - l[37] * ld[29] - l[38] * ld[30] - l[39] * ld[31] - l[40] * ld[32] - l[41] * ld[33] - l[42] * ld[34] - l[43] * ld[35];
    l[44] = ld[44] * id[8];
    ld[73] = ld[73] - l[65] * ld[28] - l[66] * ld[29] - l[67] * ld[30] - l[68] * ld[31] - l[69] * ld[32] - l[70] * ld[33] - l[71] * ld[34] - l[72] * ld[35];
    l[73] = ld[73] * id[8];
    ld[83] = ld[83] - l[75] * ld[28] - l[76] * ld[29] - l[77] * ld[30] - l[78] * ld[31] - l[79] * ld[32] - l[80] * ld[33] - l[81] * ld[34] - l[82] * ld[35];
    l[83] = ld[83] * id[8];
    ld[94] = ld[94] - l[86] * ld[28] - l[87] * ld[29] - l[88] * ld[30] - l[89] * ld[31] - l[90] * ld[32] - l[91] * ld[33] - l[92] * ld[34] - l[93] * ld[35];
    l[94] = ld[94] * id[8];
    ld[106] = ld[106] - l[98] * ld[28] - l[99] * ld[29] - l[100] * ld[30] - l[101] * ld[31] - l[102] * ld[32] - l[103] * ld[33] - l[104] * ld[34] - l[105] * ld[35];
    l[106] = ld[106] * id[8];
    d = a[9] - l[36] * ld[36] - l[37] * ld[37] - l[38] * ld[38] - l[39] * ld[39] - l[40] * ld[40] - l[41] * ld[41] - l[42] * ld[42] - l[43] * ld[43] - l[44] * ld[44];
    id[9] = 1 / d;
    ld[74] = ld[74] - l[65] * ld[36] - l[66] * ld[37] - l[67] * ld[38] - l[68] * ld[39] - l[69] * ld[40] - l[70] * ld[41] - l[71] * ld[42] - l[72] * ld[43] - l[73] * ld[44];
    l[74] = ld[74] * id[9];
    ld[84] = ld[84] - l[75] * ld[36] - l[76] * ld[37] - l[77] * ld[38] - l[78] * ld[39] - l[79] * ld[40] - l[80] * ld[41] - l[81] * ld[42] - l[82] * ld[43] - l[83] * ld[44];
    l[84] = ld[84] * id[9];
    ld[95] = ld[95] - l[86] * ld[36] - l[87] * ld[37] - l[88] * ld[38] - l[89] * ld[39] - l[90] * ld[40] - l[91] * ld[41] - l[92] * ld[42] - l[93] * ld[43] - l[94] * ld[44];
    l[95] = ld[95] * id[9];
    ld[107] = ld[107] - l[98] * ld[36] - l[99] * ld[37] - l[100] * ld[38] - l[101] * ld[39] - l[102] * ld[40] - l[103] * ld[41] - l[104] * ld[42] - l[105] * ld[43] - l[106] * ld[44];
    l[107] = ld[107] * id[9];
    d = a[10];
    id[10] = 1 / d;
    l[45] = ld[45] * id[10];
    l[46] = ld[46] * id[10];
    l[48] = ld[48] * id[10];
    l[51] = ld[51] * id[10];
    l[111] = ld[111] * id[10];
    l[120] = ld[120] * id[10];
    l[130] = ld[130] * id[10];
    l[141] = ld[141] * id[10];
    l[153] = ld[153] * id[10];
    d = a[11] - l[45] * ld[45];
    id[11] = 1 / d;
    ld[47] = ld[47] - l[46] * ld[45];
    l[47] = ld[47] * id[11];
    ld[49] = ld[49] - l[48] * ld[45];
    l[49] = ld[49] * id[11];
    ld[52] = ld[52] - l[51] * ld[45];
    l[52] = ld[52] * id[11];
    ld[112] = ld[112] - l[111] * ld[45];
    l[112] = ld[112] * id[11];
    ld[121] = ld[121] - l[120] * ld[45];
    l[121] = ld[121] * id[11];
    ld[131] = ld[131] - l[130] * ld[45];
    l[131] = ld[131] * id[11];
    ld[142] = ld[142] - l[141] * ld[45];
    l[142] = ld[142] * id[11];
    ld[154] = ld[154] - l[153] * ld[45];
    l[154] = ld[154] * id[11];
    d = a[12] - l[46] * ld[46] - l[47] * ld[47];
    id[12] = 1 / d;
    ld[50] = ld[50] - l[48] * ld[46] - l[49] * ld[47];
    l[50] = ld[50] * id[12];
    ld[53] = ld[53] - l[51] * ld[46] - l[52] * ld[47];
    l[53] = ld[53] * id[12];
    ld[113] = ld[113] - l[111] * ld[46] - l[112] * ld[47];
    l[113] = ld[113] * id[12];
    ld[122] = ld[122] - l[120] * ld[46] - l[121] * ld[47];
    l[122] = ld[122] * id[12];
    ld[132] = ld[132] - l[130] * ld[46] - l[131] * ld[47];
    l[132] = ld[132] * id[12];
    ld[143] = ld[143] - l[141] * ld[46] - l[142] * ld[47];
    l[143] = ld[143] * id[12];
    ld[155] = ld[155] - l[153] * ld[46] - l[154] * ld[47];
    l[155] = ld[155] * id[12];
    d = a[13] - l[48] * ld[48] - l[49] * ld[49] - l[50] * ld[50];
    id[13] = 1 / d;
    ld[54] = ld[54] - l[51] * ld[48] - l[52] * ld[49] - l[53] * ld[50];
    l[54] = ld[54] * id[13];
    ld[114] = ld[114] - l[111] * ld[48] - l[112] * ld[49] - l[113] * ld[50];
    l[114] = ld[114] * id[13];
    ld[123] = ld[123] - l[120] * ld[48] - l[121] * ld[49] - l[122] * ld[50];
    l[123] = ld[123] * id[13];
    ld[133] = ld[133] - l[130] * ld[48] - l[131] * ld[49] - l[132] * ld[50];
    l[133] = ld[133] * id[13];
    ld[144] = ld[144] - l[141] * ld[48] - l[142] * ld[49] - l[143] * ld[50];
    l[144] = ld[144] * id[13];
    ld[156] = ld[156] - l[153] * ld[48] - l[154] * ld[49] - l[155] * ld[50];
    l[156] = ld[156] * id[13];
    d = a[14] - l[51] * ld[51] - l[52] * ld[52] - l[53] * ld[53] - l[54] * ld[54];
    id[14] = 1 / d;
    ld[115] = ld[115] - l[111] * ld[51] - l[112] * ld[52] - l[113] * ld[53] - l[114] * ld[54];
    l[115] = ld[115] * id[14];
    ld[124] = ld[124] - l[120] * ld[51] - l[121] * ld[52] - l[122] * ld[53] - l[123] * ld[54];
    l[124] = ld[124] * id[14];
    ld[134] = ld[134] - l[130] * ld[51] - l[131] * ld[52] - l[132] * ld[53] - l[133] * ld[54];
    l[134] = ld[134] * id[14];
    ld[145] = ld[145] - l[141] * ld[51] - l[142] * ld[52] - l[143] * ld[53] - l[144] * ld[54];
    l[145] = ld[145] * id[14];
    ld[157] = ld[157] - l[153] * ld[51] - l[154] * ld[52] - l[155] * ld[53] - l[156] * ld[54];
    l[157] = ld[157] * id[14];
    d = a[15];
    id[15] = 1 / d;
    l[55] = ld[55] * id[15];
    l[56] = ld[56] * id[15];
    l[58] = ld[58] * id[15];
    l[61] = ld[61] * id[15];
    l[166] = ld[166] * id[15];
    l[180] = ld[180] * id[15];
    l[195] = ld[195] * id[15];
    l[211] = ld[211] * id[15];
    l[228] = ld[228] * id[15];
    d = a[16] - l[55] * ld[55];
    id[16] = 1 / d;
    ld[57] = ld[57] - l[56] * ld[55];
    l[57] = ld[57] * id[16];
    ld[59] = ld[59] - l[58] * ld[55];
    l[59] = ld[59] * id[16];
    ld[62] = ld[62] - l[61] * ld[55];
    l[62] = ld[62] * id[16];
    ld[167] = ld[167] - l[166] * ld[55];
    l[167] = ld[167] * id[16];
    ld[181] = ld[181] - l[180] * ld[55];
    l[181] = ld[181] * id[16];
    ld[196] = ld[196] - l[195] * ld[55];
    l[196] = ld[196] * id[16];
    ld[212] = ld[212] - l[211] * ld[55];
    l[212] = ld[212] * id[16];
    ld[229] = ld[229] - l[228] * ld[55];
    l[229] = ld[229] * id[16];
    d = a[17] - l[56] * ld[56] - l[57] * ld[57];
    id[17] = 1 / d;
    ld[60] = ld[60] - l[58] * ld[56] - l[59] * ld[57];
    l[60] = ld[60] * id[17];
    ld[63] = ld[63] - l[61] * ld[56] - l[62] * ld[57];
    l[63] = ld[63] * id[17];
    ld[168] = ld[168] - l[166] * ld[56] - l[167] * ld[57];
    l[168] = ld[168] * id[17];
    ld[182] = ld[182] - l[180] * ld[56] - l[181] * ld[57];
    l[182] = ld[182] * id[17];
    ld[197] = ld[197] - l[195] * ld[56] - l[196] * ld[57];
    l[197] = ld[197] * id[17];
    ld[213] = ld[213] - l[211] * ld[56] - l[212] * ld[57];
    l[213] = ld[213] * id[17];
    ld[230] = ld[230] - l[228] * ld[56] - l[229] * ld[57];
    l[230] = ld[230] * id[17];
    d = a[18] - l[58] * ld[58] - l[59] * ld[59] - l[60] * ld[60];
    id[18] = 1 / d;
    ld[64] = ld[64] - l[61] * ld[58] - l[62] * ld[59] - l[63] * ld[60];
    l[64] = ld[64] * id[18];
    ld[169] = ld[169] - l[166] * ld[58] - l[167] * ld[59] - l[168] * ld[60];
    l[169] = ld[169] * id[18];
    ld[183] = ld[183] - l[180] * ld[58] - l[181] * ld[59] - l[182] * ld[60];
    l[183] = ld[183] * id[18];
    ld[198] = ld[198] - l[195] * ld[58] - l[196] * ld[59] - l[197] * ld[60];
    l[198] = ld[198] * id[18];
    ld[214] = ld[214] - l[211] * ld[58] - l[212] * ld[59] - l[213] * ld[60];
    l[214] = ld[214] * id[18];
    ld[231] = ld[231] - l[228] * ld[58] - l[229] * ld[59] - l[230] * ld[60];
    l[231] = ld[231] * id[18];
    d = a[19] - l[61] * ld[61] - l[62] * ld[62] - l[63] * ld[63] - l[64] * ld[64];
    id[19] = 1 / d;
    ld[170] = ld[170] - l[166] * ld[61] - l[167] * ld[62] - l[168] * ld[63] - l[169] * ld[64];
    l[170] = ld[170] * id[19];
    ld[184] = ld[184] - l[180] * ld[61] - l[181] * ld[62] - l[182] * ld[63] - l[183] * ld[64];
    l[184] = ld[184] * id[19];
    ld[199] = ld[199] - l[195] * ld[61] - l[196] * ld[62] - l[197] * ld[63] - l[198] * ld[64];
    l[199] = ld[199] * id[19];
    ld[215] = ld[215] - l[211] * ld[61] - l[212] * ld[62] - l[213] * ld[63] - l[214] * ld[64];
    l[215] = ld[215] * id[19];
    ld[232] = ld[232] - l[228] * ld[61] - l[229] * ld[62] - l[230] * ld[63] - l[231] * ld[64];
    l[232] = ld[232] * id[19];
    d = a[20] - l[65] * ld[65] - l[66] * ld[66] - l[67] * ld[67] - l[68] * ld[68] - l[69] * ld[69] - l[70] * ld[70] - l[71] * ld[71] - l[72] * ld[72] - l[73] * ld[73] - l[74] * ld[74];
    id[20] = 1 / d;
    ld[85] = ld[85] - l[75] * ld[65] - l[76] * ld[66] - l[77] * ld[67] - l[78] * ld[68] - l[79] * ld[69] - l[80] * ld[70] - l[81] * ld[71] - l[82] * ld[72] - l[83] * ld[73] - l[84] * ld[74];
    l[85] = ld[85] * id[20];
    ld[96] = ld[96] - l[86] * ld[65] - l[87] * ld[66] - l[88] * ld[67] - l[89] * ld[68] - l[90] * ld[69] - l[91] * ld[70] - l[92] * ld[71] - l[93] * ld[72] - l[94] * ld[73] - l[95] * ld[74];
    l[96] = ld[96] * id[20];
    ld[108] = ld[108] - l[98] * ld[65] - l[99] * ld[66] - l[100] * ld[67] - l[101] * ld[68] - l[102] * ld[69] - l[103] * ld[70] - l[104] * ld[71] - l[105] * ld[72] - l[106] * ld[73] - l[107] * ld[74];
    l[108] = ld[108] * id[20];
    l[116] = ld[116] * id[20];
    l[125] = ld[125] * id[20];
    l[135] = ld[135] * id[20];
    l[146] = ld[146] * id[20];
    l[158] = ld[158] * id[20];
    l[171] = ld[171] * id[20];
    l[185] = ld[185] * id[20];
    l[200] = ld[200] * id[20];
    l[216] = ld[216] * id[20];
    l[233] = ld[233] * id[20];
    d = a[21] - l[75] * ld[75] - l[76] * ld[76] - l[77] * ld[77] - l[78] * ld[78] - l[79] * ld[79] - l[80] * ld[80] - l[81] * ld[81] - l[82] * ld[82] - l[83] * ld[83] - l[84] * ld[84] - l[85] * ld[85];
    id[21] = 1 / d;
    ld[97] = ld[97] - l[86] * ld[75] - l[87] * ld[76] - l[88] * ld[77] - l[89] * ld[78] - l[90] * ld[79] - l[91] * ld[80] - l[92] * ld[81] - l[93] * ld[82] - l[94] * ld[83] - l[95] * ld[84] - l[96] * ld[85];
    l[97] = ld[97] * id[21];
    ld[109] = ld[109] - l[98] * ld[75] - l[99] * ld[76] - l[100] * ld[77] - l[101] * ld[78] - l[102] * ld[79] - l[103] * ld[80] - l[104] * ld[81] - l[105] * ld[82] - l[106] * ld[83] - l[107] * ld[84] - l[108] * ld[85];
    l[109] = ld[109] * id[21];
    ld[117] = ld[117] - l[116] * ld[85];
    l[117] = ld[117] * id[21];
    ld[126] = ld[126] - l[125] * ld[85];
    l[126] = ld[126] * id[21];
    ld[136] = ld[136] - l[135] * ld[85];
    l[136] = ld[136] * id[21];
    ld[147] = ld[147] - l[146] * ld[85];
    l[147] = ld[147] * id[21];
    ld[159] = ld[159] - l[158] * ld[85];
    l[159] = ld[159] * id[21];
    ld[172] = ld[172] - l[171] * ld[85];
    l[172] = ld[172] * id[21];
    ld[186] = ld[186] - l[185] * ld[85];
    l[186] = ld[186] * id[21];
    ld[201] = ld[201] - l[200] * ld[85];
    l[201] = ld[201] * id[21];
    ld[217] = ld[217] - l[216] * ld[85];
    l[217] = ld[217] * id[21];
    ld[234] = ld[234] - l[233] * ld[85];
    l[234] = ld[234] * id[21];
    d = a[22] - l[86] * ld[86] - l[87] * ld[87] - l[88] * ld[88] - l[89] * ld[89] - l[90] * ld[90] - l[91] * ld[91] - l[92] * ld[92] - l[93] * ld[93] - l[94] * ld[94] - l[95] * ld[95] - l[96] * ld[96] - l[97] * ld[97];
    id[22] = 1 / d;
    ld[110] = ld[110] - l[98] * ld[86] - l[99] * ld[87] - l[100] * ld[88] - l[101] * ld[89] - l[102] * ld[90] - l[103] * ld[91] - l[104] * ld[92] - l[105] * ld[93] - l[106] * ld[94] - l[107] * ld[95] - l[108] * ld[96] - l[109] * ld[97];
    l[110] = ld[110] * id[22];
    ld[118] = ld[118] - l[116] * ld[96] - l[117] * ld[97];
    l[118] = ld[118] * id[22];
    ld[127] = ld[127] - l[125] * ld[96] - l[126] * ld[97];
    l[127] = ld[127] * id[22];
    ld[137] = ld[137] - l[135] * ld[96] - l[136] * ld[97];
    l[137] = ld[137] * id[22];
    ld[148] = ld[148] - l[146] * ld[96] - l[147] * ld[97];
    l[148] = ld[148] * id[22];
    ld[160] = ld[160] - l[158] * ld[96] - l[159] * ld[97];
    l[160] = ld[160] * id[22];
    ld[173] = ld[173] - l[171] * ld[96] - l[172] * ld[97];
    l[173] = ld[173] * id[22];
    ld[187] = ld[187] - l[185] * ld[96] - l[186] * ld[97];
    l[187] = ld[187] * id[22];
    ld[202] = ld[202] - l[200] * ld[96] - l[201] * ld[97];
    l[202] = ld[202] * id[22];
    ld[218] = ld[218] - l[216] * ld[96] - l[217] * ld[97];
    l[218] = ld[218] * id[22];
    ld[235] = ld[235] - l[233] * ld[96] - l[234] * ld[97];
    l[235] = ld[235] * id[22];
    d = a[23] - l[98] * ld[98] - l[99] * ld[99] - l[100] * ld[100] - l[101] * ld[101] - l[102] * ld[102] - l[103] * ld[103] - l[104] * ld[104] - l[105] * ld[105] - l[106] * ld[106] - l[107] * ld[107] - l[108] * ld[108] - l[109] * ld[109] - l[110] * ld[110];
    id[23] = 1 / d;
    ld[119] = ld[119] - l[116] * ld[108] - l[117] * ld[109] - l[118] * ld[110];
    l[119] = ld[119] * id[23];
    ld[128] = ld[128] - l[125] * ld[108] - l[126] * ld[109] - l[127] * ld[110];
    l[128] = ld[128] * id[23];
    ld[138] = ld[138] - l[135] * ld[108] - l[136] * ld[109] - l[137] * ld[110];
    l[138] = ld[138] * id[23];
    ld[149] = ld[149] - l[146] * ld[108] - l[147] * ld[109] - l[148] * ld[110];
    l[149] = ld[149] * id[23];
    ld[161] = ld[161] - l[158] * ld[108] - l[159] * ld[109] - l[160] * ld[110];
    l[161] = ld[161] * id[23];
    ld[174] = ld[174] - l[171] * ld[108] - l[172] * ld[109] - l[173] * ld[110];
    l[174] = ld[174] * id[23];
    ld[188] = ld[188] - l[185] * ld[108] - l[186] * ld[109] - l[187] * ld[110];
    l[188] = ld[188] * id[23];
    ld[203] = ld[203] - l[200] * ld[108] - l[201] * ld[109] - l[202] * ld[110];
    l[203] = ld[203] * id[23];
    ld[219] = ld[219] - l[216] * ld[108] - l[217] * ld[109] - l[218] * ld[110];
    l[219] = ld[219] * id[23];
    ld[236] = ld[236] - l[233] * ld[108] - l[234] * ld[109] - l[235] * ld[110];
    l[236] = ld[236] * id[23];
    d = a[24] - l[111] * ld[111] - l[112] * ld[112] - l[113] * ld[113] - l[114] * ld[114] - l[115] * ld[115] - l[116] * ld[116] - l[117] * ld[117] - l[118] * ld[118] - l[119] * ld[119];
    id[24] = 1 / d;
    ld[129] = ld[129] - l[120] * ld[111] - l[121] * ld[112] - l[122] * ld[113] - l[123] * ld[114] - l[124] * ld[115] - l[125] * ld[116] - l[126] * ld[117] - l[127] * ld[118] - l[128] * ld[119];
    l[129] = ld[129] * id[24];
    ld[139] = ld[139] - l[130] * ld[111] - l[131] * ld[112] - l[132] * ld[113] - l[133] * ld[114] - l[134] * ld[115] - l[135] * ld[116] - l[136] * ld[117] - l[137] * ld[118] - l[138] * ld[119];
    l[139] = ld[139] * id[24];
    ld[150] = ld[150] - l[141] * ld[111] - l[142] * ld[112] - l[143] * ld[113] - l[144] * ld[114] - l[145] * ld[115] - l[146] * ld[116] - l[147] * ld[117] - l[148] * ld[118] - l[149] * ld[119];
    l[150] = ld[150] * id[24];
    ld[162] = ld[162] - l[153] * ld[111] - l[154] * ld[112] - l[155] * ld[113] - l[156] * ld[114] - l[157] * ld[115] - l[158] * ld[116] - l[159] * ld[117] - l[160] * ld[118] - l[161] * ld[119];
    l[162] = ld[162] * id[24];
    ld[175] = ld[175] - l[171] * ld[116] - l[172] * ld[117] - l[173] * ld[118] - l[174] * ld[119];
    l[175] = ld[175] * id[24];
    ld[189] = ld[189] - l[185] * ld[116] - l[186] * ld[117] - l[187] * ld[118] - l[188] * ld[119];
    l[189] = ld[189] * id[24];
    ld[204] = ld[204] - l[200] * ld[116] - l[201] * ld[117] - l[202] * ld[118] - l[203] * ld[119];
    l[204] = ld[204] * id[24];
    ld[220] = ld[220] - l[216] * ld[116] - l[217] * ld[117] - l[218] * ld[118] - l[219] * ld[119];
    l[220] = ld[220] * id[24];
    ld[237] = ld[237] - l[233] * ld[116] - l[234] * ld[117] - l[235] * ld[118] - l[236] * ld[119];
    l[237] = ld[237] * id[24];
    d = a[25] - l[120] * ld[120] - l[121] * ld[121] - l[122] * ld[122] - l[123] * ld[123] - l[124] * ld[124] - l[125] * ld[125] - l[126] * ld[126] - l[127] * ld[127] - l[128] * ld[128] - l[129] * ld[129];
    id[25] = 1 / d;
    ld[140] = ld[140] - l[130] * ld[120] - l[131] * ld[121] - l[132] * ld[122] - l[133] * ld[123] - l[134] * ld[124] - l[135] * ld[125] - l[136] * ld[126] - l[137] * ld[127] - l[138] * ld[128] - l[139] * ld[129];
    l[140] = ld[140] * id[25];
    ld[151] = ld[151] - l[141] * ld[120] - l[142] * ld[121] - l[143] * ld[122] - l[144] * ld[123] - l[145] * ld[124] - l[146] * ld[125] - l[147] * ld[126] - l[148] * ld[127] - l[149] * ld[128] - l[150] * ld[129];
    l[151] = ld[151] * id[25];
    ld[163] = ld[163] - l[153] * ld[120] - l[154] * ld[121] - l[155] * ld[122] - l[156] * ld[123] - l[157] * ld[124] - l[158] * ld[125] - l[159] * ld[126] - l[160] * ld[127] - l[161] * ld[128] - l[162] * ld[129];
    l[163] = ld[163] * id[25];
    ld[176] = ld[176] - l[171] * ld[125] - l[172] * ld[126] - l[173] * ld[127] - l[174] * ld[128] - l[175] * ld[129];
    l[176] = ld[176] * id[25];
    ld[190] = ld[190] - l[185] * ld[125] - l[186] * ld[126] - l[187] * ld[127] - l[188] * ld[128] - l[189] * ld[129];
    l[190] = ld[190] * id[25];
    ld[205] = ld[205] - l[200] * ld[125] - l[201] * ld[126] - l[202] * ld[127] - l[203] * ld[128] - l[204] * ld[129];
    l[205] = ld[205] * id[25];
    ld[221] = ld[221] - l[216] * ld[125] - l[217] * ld[126] - l[218] * ld[127] - l[219] * ld[128] - l[220] * ld[129];
    l[221] = ld[221] * id[25];
    ld[238] = ld[238] - l[233] * ld[125] - l[234] * ld[126] - l[235] * ld[127] - l[236] * ld[128] - l[237] * ld[129];
    l[238] = ld[238] * id[25];
    d = a[26] - l[130] * ld[130] - l[131] * ld[131] - l[132] * ld[132] - l[133] * ld[133] - l[134] * ld[134] - l[135] * ld[135] - l[136] * ld[136] - l[137] * ld[137] - l[138] * ld[138] - l[139] * ld[139] - l[140] * ld[140];
    id[26] = 1 / d;
    ld[152] = ld[152] - l[141] * ld[130] - l[142] * ld[131] - l[143] * ld[132] - l[144] * ld[133] - l[145] * ld[134] - l[146] * ld[135] - l[147] * ld[136] - l[148] * ld[137] - l[149] * ld[138] - l[150] * ld[139] - l[151] * ld[140];
    l[152] = ld[152] * id[26];
    ld[164] = ld[164] - l[153] * ld[130] - l[154] * ld[131] - l[155] * ld[132] - l[156] * ld[133] - l[157] * ld[134] - l[158] * ld[135] - l[159] * ld[136] - l[160] * ld[137] - l[161] * ld[138] - l[162] * ld[139] - l[163] * ld[140];
    l[164] = ld[164] * id[26];
    ld[177] = ld[177] - l[171] * ld[135] - l[172] * ld[136] - l[173] * ld[137] - l[174] * ld[138] - l[175] * ld[139] - l[176] * ld[140];
    l[177] = ld[177] * id[26];
    ld[191] = ld[191] - l[185] * ld[135] - l[186] * ld[136] - l[187] * ld[137] - l[188] * ld[138] - l[189] * ld[139] - l[190] * ld[140];
    l[191] = ld[191] * id[26];
    ld[206] = ld[206] - l[200] * ld[135] - l[201] * ld[136] - l[202] * ld[137] - l[203] * ld[138] - l[204] * ld[139] - l[205] * ld[140];
    l[206] = ld[206] * id[26];
    ld[222] = ld[222] - l[216] * ld[135] - l[217] * ld[136] - l[218] * ld[137] - l[219] * ld[138] - l[220] * ld[139] - l[221] * ld[140];
    l[222] = ld[222] * id[26];
    ld[239] = ld[239] - l[233] * ld[135] - l[234] * ld[136] - l[235] * ld[137] - l[236] * ld[138] - l[237] * ld[139] - l[238] * ld[140];
    l[239] = ld[239] * id[26];
    d = a[27] - l[141] * ld[141] - l[142] * ld[142] - l[143] * ld[143] - l[144] * ld[144] - l[145] * ld[145] - l[146] * ld[146] - l[147] * ld[147] - l[148] * ld[148] - l[149] * ld[149] - l[150] * ld[150] - l[151] * ld[151] - l[152] * ld[152];
    id[27] = 1 / d;
    ld[165] = ld[165] - l[153] * ld[141] - l[154] * ld[142] - l[155] * ld[143] - l[156] * ld[144] - l[157] * ld[145] - l[158] * ld[146] - l[159] * ld[147] - l[160] * ld[148] - l[161] * ld[149] - l[162] * ld[150] - l[163] * ld[151] - l[164] * ld[152];
    l[165] = ld[165] * id[27];
    ld[178] = ld[178] - l[171] * ld[146] - l[172] * ld[147] - l[173] * ld[148] - l[174] * ld[149] - l[175] * ld[150] - l[176] * ld[151] - l[177] * ld[152];
    l[178] = ld[178] * id[27];
    ld[192] = ld[192] - l[185] * ld[146] - l[186] * ld[147] - l[187] * ld[148] - l[188] * ld[149] - l[189] * ld[150] - l[190] * ld[151] - l[191] * ld[152];
    l[192] = ld[192] * id[27];
    ld[207] = ld[207] - l[200] * ld[146] - l[201] * ld[147] - l[202] * ld[148] - l[203] * ld[149] - l[204] * ld[150] - l[205] * ld[151] - l[206] * ld[152];
    l[207] = ld[207] * id[27];
    ld[223] = ld[223] - l[216] * ld[146] - l[217] * ld[147] - l[218] * ld[148] - l[219] * ld[149] - l[220] * ld[150] - l[221] * ld[151] - l[222] * ld[152];
    l[223] = ld[223] * id[27];
    ld[240] = ld[240] - l[233] * ld[146] - l[234] * ld[147] - l[235] * ld[148] - l[236] * ld[149] - l[237] * ld[150] - l[238] * ld[151] - l[239] * ld[152];
    l[240] = ld[240] * id[27];
    d = a[28] - l[153] * ld[153] - l[154] * ld[154] - l[155] * ld[155] - l[156] * ld[156] - l[157] * ld[157] - l[158] * ld[158] - l[159] * ld[159] - l[160] * ld[160] - l[161] * ld[161] - l[162] * ld[162] - l[163] * ld[163] - l[164] * ld[164] - l[165] * ld[165];
    id[28] = 1 / d;
    ld[179] = ld[179] - l[171] * ld[158] - l[172] * ld[159] - l[173] * ld[160] - l[174] * ld[161] - l[175] * ld[162] - l[176] * ld[163] - l[177] * ld[164] - l[178] * ld[165];
    l[179] = ld[179] * id[28];
    ld[193] = ld[193] - l[185] * ld[158] - l[186] * ld[159] - l[187] * ld[160] - l[188] * ld[161] - l[189] * ld[162] - l[190] * ld[163] - l[191] * ld[164] - l[192] * ld[165];
    l[193] = ld[193] * id[28];
    ld[208] = ld[208] - l[200] * ld[158] - l[201] * ld[159] - l[202] * ld[160] - l[203] * ld[161] - l[204] * ld[162] - l[205] * ld[163] - l[206] * ld[164] - l[207] * ld[165];
    l[208] = ld[208] * id[28];
    ld[224] = ld[224] - l[216] * ld[158] - l[217] * ld[159] - l[218] * ld[160] - l[219] * ld[161] - l[220] * ld[162] - l[221] * ld[163] - l[222] * ld[164] - l[223] * ld[165];
    l[224] = ld[224] * id[28];
    ld[241] = ld[241] - l[233] * ld[158] - l[234] * ld[159] - l[235] * ld[160] - l[236] * ld[161] - l[237] * ld[162] - l[238] * ld[163] - l[239] * ld[164] - l[240] * ld[165];
    l[241] = ld[241] * id[28];
    d = a[29] - l[166] * ld[166] - l[167] * ld[167] - l[168] * ld[168] - l[169] * ld[169] - l[170] * ld[170] - l[171] * ld[171] - l[172] * ld[172] - l[173] * ld[173] - l[174] * ld[174] - l[175] * ld[175] - l[176] * ld[176] - l[177] * ld[177] - l[178] * ld[178] - l[179] * ld[179];
    id[29] = 1 / d;
    ld[194] = ld[194] - l[180] * ld[166] - l[181] * ld[167] - l[182] * ld[168] - l[183] * ld[169] - l[184] * ld[170] - l[185] * ld[171] - l[186] * ld[172] - l[187] * ld[173] - l[188] * ld[174] - l[189] * ld[175] - l[190] * ld[176] - l[191] * ld[177] - l[192] * ld[178] - l[193] * ld[179];
    l[194] = ld[194] * id[29];
    ld[209] = ld[209] - l[195] * ld[166] - l[196] * ld[167] - l[197] * ld[168] - l[198] * ld[169] - l[199] * ld[170] - l[200] * ld[171] - l[201] * ld[172] - l[202] * ld[173] - l[203] * ld[174] - l[204] * ld[175] - l[205] * ld[176] - l[206] * ld[177] - l[207] * ld[178] - l[208] * ld[179];
    l[209] = ld[209] * id[29];
    ld[225] = ld[225] - l[211] * ld[166] - l[212] * ld[167] - l[213] * ld[168] - l[214] * ld[169] - l[215] * ld[170] - l[216] * ld[171] - l[217] * ld[172] - l[218] * ld[173] - l[219] * ld[174] - l[220] * ld[175] - l[221] * ld[176] - l[222] * ld[177] - l[223] * ld[178] - l[224] * ld[179];
    l[225] = ld[225] * id[29];
    ld[242] = ld[242] - l[228] * ld[166] - l[229] * ld[167] - l[230] * ld[168] - l[231] * ld[169] - l[232] * ld[170] - l[233] * ld[171] - l[234] * ld[172] - l[235] * ld[173] - l[236] * ld[174] - l[237] * ld[175] - l[238] * ld[176] - l[239] * ld[177] - l[240] * ld[178] - l[241] * ld[179];
    l[242] = ld[242] * id[29];
    d = a[30] - l[180] * ld[180] - l[181] * ld[181] - l[182] * ld[182] - l[183] * ld[183] - l[184] * ld[184] - l[185] * ld[185] - l[186] * ld[186] - l[187] * ld[187] - l[188] * ld[188] - l[189] * ld[189] - l[190] * ld[190] - l[191] * ld[191] - l[192] * ld[192] - l[193] * ld[193] - l[194] * ld[194];
    id[30] = 1 / d;
    ld[210] = ld[210] - l[195] * ld[180] - l[196] * ld[181] - l[197] * ld[182] - l[198] * ld[183] - l[199] * ld[184] - l[200] * ld[185] - l[201] * ld[186] - l[202] * ld[187] - l[203] * ld[188] - l[204] * ld[189] - l[205] * ld[190] - l[206] * ld[191] - l[207] * ld[192] - l[208] * ld[193] - l[209] * ld[194];
    l[210] = ld[210] * id[30];
    ld[226] = ld[226] - l[211] * ld[180] - l[212] * ld[181] - l[213] * ld[182] - l[214] * ld[183] - l[215] * ld[184] - l[216] * ld[185] - l[217] * ld[186] - l[218] * ld[187] - l[219] * ld[188] - l[220] * ld[189] - l[221] * ld[190] - l[222] * ld[191] - l[223] * ld[192] - l[224] * ld[193] - l[225] * ld[194];
    l[226] = ld[226] * id[30];
    ld[243] = ld[243] - l[228] * ld[180] - l[229] * ld[181] - l[230] * ld[182] - l[231] * ld[183] - l[232] * ld[184] - l[233] * ld[185] - l[234] * ld[186] - l[235] * ld[187] - l[236] * ld[188] - l[237] * ld[189] - l[238] * ld[190] - l[239] * ld[191] - l[240] * ld[192] - l[241] * ld[193] - l[242] * ld[194];
    l[243] = ld[243] * id[30];
    d = a[31] - l[195] * ld[195] - l[196] * ld[196] - l[197] * ld[197] - l[198] * ld[198] - l[199] * ld[199] - l[200] * ld[200] - l[201] * ld[201] - l[202] * ld[202] - l[203] * ld[203] - l[204] * ld[204] - l[205] * ld[205] - l[206] * ld[206] - l[207] * ld[207] - l[208] * ld[208] - l[209] * ld[209] - l[210] * ld[210];
    id[31] = 1 / d;
    ld[227] = ld[227] - l[211] * ld[195] - l[212] * ld[196] - l[213] * ld[197] - l[214] * ld[198] - l[215] * ld[199] - l[216] * ld[200] - l[217] * ld[201] - l[218] * ld[202] - l[219] * ld[203] - l[220] * ld[204] - l[221] * ld[205] - l[222] * ld[206] - l[223] * ld[207] - l[224] * ld[208] - l[225] * ld[209] - l[226] * ld[210];
    l[227] = ld[227] * id[31];
    ld[244] = ld[244] - l[228] * ld[195] - l[229] * ld[196] - l[230] * ld[197] - l[231] * ld[198] - l[232] * ld[199] - l[233] * ld[200] - l[234] * ld[201] - l[235] * ld[202] - l[236] * ld[203] - l[237] * ld[204] - l[238] * ld[205] - l[239] * ld[206] - l[240] * ld[207] - l[241] * ld[208] - l[242] * ld[209] - l[243] * ld[210];
    l[244] = ld[244] * id[31];
    d = a[32] - l[211] * ld[211] - l[212] * ld[212] - l[213] * ld[213] - l[214] * ld[214] - l[215] * ld[215] - l[216] * ld[216] - l[217] * ld[217] - l[218] * ld[218] - l[219] * ld[219] - l[220] * ld[220] - l[221] * ld[221] - l[222] * ld[222] - l[223] * ld[223] - l[224] * ld[224] - l[225] * ld[225] - l[226] * ld[226] - l[227] * ld[227];
    id[32] = 1 / d;
    ld[245] = ld[245] - l[228] * ld[211] - l[229] * ld[212] - l[230] * ld[213] - l[231] * ld[214] - l[232] * ld[215] - l[233] * ld[216] - l[234] * ld[217] - l[235] * ld[218] - l[236] * ld[219] - l[237] * ld[220] - l[238] * ld[221] - l[239] * ld[222] - l[240] * ld[223] - l[241] * ld[224] - l[242] * ld[225] - l[243] * ld[226] - l[244] * ld[227];
    l[245] = ld[245] * id[32];
    d = a[33] - l[228] * ld[228] - l[229] * ld[229] - l[230] * ld[230] - l[231] * ld[231] - l[232] * ld[232] - l[233] * ld[233] - l[234] * ld[234] - l[235] * ld[235] - l[236] * ld[236] - l[237] * ld[237] - l[238] * ld[238] - l[239] * ld[239] - l[240] * ld[240] - l[241] * ld[241] - l[242] * ld[242] - l[243] * ld[243] - l[244] * ld[244] - l[245] * ld[245];
    id[33] = 1 / d;
    y[0] = b[0];
    y[1] = b[1] - l[0] * y[0];
    y[2] = b[2] - l[1] * y[0] - l[2] * y[1];
    y[3] = b[3] - l[3] * y[0] - l[4] * y[1] - l[5] * y[2];
    y[4] = b[4] - l[6] * y[0] - l[7] * y[1] - l[8] * y[2] - l[9] * y[3];
    y[5] = b[5] - l[10] * y[0] - l[11] * y[1] - l[12] * y[2] - l[13] * y[3] - l[14] * y[4];
    y[6] = b[6] - l[15] * y[0] - l[16] * y[1] - l[17] * y[2] - l[18] * y[3] - l[19] * y[4] - l[20] * y[5];
    y[7] = b[7] - l[21] * y[0] - l[22] * y[1] - l[23] * y[2] - l[24] * y[3] - l[25] * y[4] - l[26] * y[5] - l[27] * y[6];
    y[8] = b[8] - l[28] * y[0] - l[29] * y[1] - l[30] * y[2] - l[31] * y[3] - l[32] * y[4] - l[33] * y[5] - l[34] * y[6] - l[35] * y[7];
    y[9] = b[9] - l[36] * y[0] - l[37] * y[1] - l[38] * y[2] - l[39] * y[3] - l[40] * y[4] - l[41] * y[5] - l[42] * y[6] - l[43] * y[7] - l[44] * y[8];
    y[10] = b[10];
    y[11] = b[11] - l[45] * y[10];
    y[12] = b[12] - l[46] * y[10] - l[47] * y[11];
    y[13] = b[13] - l[48] * y[10] - l[49] * y[11] - l[50] * y[12];
    y[14] = b[14] - l[51] * y[10] - l[52] * y[11] - l[53] * y[12] - l[54] * y[13];
    y[15] = b[15];
    y[16] = b[16] - l[55] * y[15];
    y[17] = b[17] - l[56] * y[15] - l[57] * y[16];
    y[18] = b[18] - l[58] * y[15] - l[59] * y[16] - l[60] * y[17];
    y[19] = b[19] - l[61] * y[15] - l[62] * y[16] - l[63] * y[17] - l[64] * y[18];
    y[20] = b[20] - l[65] * y[0] - l[66] * y[1] - l[67] * y[2] - l[68] * y[3] - l[69] * y[4] - l[70] * y[5] - l[71] * y[6] - l[72] * y[7] - l[73] * y[8] - l[74] * y[9];
    y[21] = b[21] - l[75] * y[0] - l[76] * y[1] - l[77] * y[2] - l[78] * y[3] - l[79] * y[4] - l[80] * y[5] - l[81] * y[6] - l[82] * y[7] - l[83] * y[8] - l[84] * y[9] - l[85] * y[20];
    y[22] = b[22] - l[86] * y[0] - l[87] * y[1] - l[88] * y[2] - l[89] * y[3] - l[90] * y[4] - l[91] * y[5] - l[92] * y[6] - l[93] * y[7] - l[94] * y[8] - l[95] * y[9] - l[96] * y[20] - l[97] * y[21];
    y[23] = b[23] - l[98] * y[0] - l[99] * y[1] - l[100] * y[2] - l[101] * y[3] - l[102] * y[4] - l[103] * y[5] - l[104] * y[6] - l[105] * y[7] - l[106] * y[8] - l[107] * y[9] - l[108] * y[20] - l[109] * y[21] - l[110] * y[22];
    y[24] = b[24] - l[111] * y[10] - l[112] * y[11] - l[113] * y[12] - l[114] * y[13] - l[115] * y[14] - l[116] * y[20] - l[117] * y[21] - l[118] * y[22] - l[119] * y[23];
    y[25] = b[25] - l[120] * y[10] - l[121] * y[11] - l[122] * y[12] - l[123] * y[13] - l[124] * y[14] - l[125] * y[20] - l[126] * y[21] - l[127] * y[22] - l[128] * y[23] - l[129] * y[24];
    y[26] = b[26] - l[130] * y[10] - l[131] * y[11] - l[132] * y[12] - l[133] * y[13] - l[134] * y[14] - l[135] * y[20] - l[136] * y[21] - l[137] * y[22] - l[138] * y[23] - l[139] * y[24] - l[140] * y[25];
    y[27] = b[27] - l[141] * y[10] - l[142] * y[11] - l[143] * y[12] - l[144] * y[13] - l[145] * y[14] - l[146] * y[20] - l[147] * y[21] - l[148] * y[22] - l[149] * y[23] - l[150] * y[24] - l[151] * y[25] - l[152] * y[26];
    y[28] = b[28] - l[153] * y[10] - l[154] * y[11] - l[155] * y[12] - l[156] * y[13] - l[157] * y[14] - l[158] * y[20] - l[159] * y[21] - l[160] * y[22] - l[161] * y[23] - l[162] * y[24] - l[163] * y[25] - l[164] * y[26] - l[165] * y[27];
    y[29] = b[29] - l[166] * y[15] - l[167] * y[16] - l[168] * y[17] - l[169] * y[18] - l[170] * y[19] - l[171] * y[20] - l[172] * y[21] - l[173] * y[22] - l[174] * y[23] - l[175] * y[24] - l[176] * y[25] - l[177] * y[26] - l[178] * y[27] - l[179] * y[28];
    y[30] = b[30] - l[180] * y[15] - l[181] * y[16] - l[182] * y[17] - l[183] * y[18] - l[184] * y[19] - l[185] * y[20] - l[186] * y[21] - l[187] * y[22] - l[188] * y[23] - l[189] * y[24] - l[190] * y[25] - l[191] * y[26] - l[192] * y[27] - l[193] * y[28] - l[194] * y[29];
    y[31] = b[31] - l[195] * y[15] - l[196] * y[16] - l[197] * y[17] - l[198] * y[18] - l[199] * y[19] - l[200] * y[20] - l[201] * y[21] - l[202] * y[22] - l[203] * y[23] - l[204] * y[24] - l[205] * y[25] - l[206] * y[26] - l[207] * y[27] - l[208] * y[28] - l[209] * y[29] - l[210] * y[30];
    y[32] = b[32] - l[211] * y[15] - l[212] * y[16] - l[213] * y[17] - l[214] * y[18] - l[215] * y[19] - l[216] * y[20] - l[217] * y[21] - l[218] * y[22] - l[219] * y[23] - l[220] * y[24] - l[221] * y[25] - l[222] * y[26] - l[223] * y[27] - l[224] * y[28] - l[225] * y[29] - l[226] * y[30] - l[227] * y[31];
    y[33] = b[33] - l[228] * y[15] - l[229] * y[16] - l[230] * y[17] - l[231] * y[18] - l[232] * y[19] - l[233] * y[20] - l[234] * y[21] - l[235] * y[22] - l[236] * y[23] - l[237] * y[24] - l[238] * y[25] - l[239] * y[26] - l[240] * y[27] - l[241] * y[28] - l[242] * y[29] - l[243] * y[30] - l[244] * y[31] - l[245] * y[32];
    y[0] *= id[0];
    y[1] *= id[1];
    y[2] *= id[2];
    y[3] *= id[3];
    y[4] *= id[4];
    y[5] *= id[5];
    y[6] *= id[6];
    y[7] *= id[7];
    y[8] *= id[8];
    y[9] *= id[9];
    y[10] *= id[10];
    y[11] *= id[11];
    y[12] *= id[12];
    y[13] *= id[13];
    y[14] *= id[14];
    y[15] *= id[15];
    y[16] *= id[16];
    y[17] *= id[17];
    y[18] *= id[18];
    y[19] *= id[19];
    y[20] *= id[20];
    y[21] *= id[21];
    y[22] *= id[22];
    y[23] *= id[23];
    y[24] *= id[24];
    y[25] *= id[25];
    y[26] *= id[26];
    y[27] *= id[27];
    y[28] *= id[28];
    y[29] *= id[29];
    y[30] *= id[30];
    y[31] *= id[31];
    y[32] *= id[32];
    y[33] *= id[33];
    y[32] = y[32] - l[245] * y[33];
    y[31] = y[31] - l[227] * y[32] - l[244] * y[33];
    y[30] = y[30] - l[210] * y[31] - l[226] * y[32] - l[243] * y[33];
    y[29] = y[29] - l[194] * y[30] - l[209] * y[31] - l[225] * y[32] - l[242] * y[33];
    y[28] = y[28] - l[179] * y[29] - l[193] * y[30] - l[208] * y[31] - l[224] * y[32] - l[241] * y[33];
    y[27] = y[27] - l[165] * y[28] - l[178] * y[29] - l[192] * y[30] - l[207] * y[31] - l[223] * y[32] - l[240] * y[33];
    y[26] = y[26] - l[152] * y[27] - l[164] * y[28] - l[177] * y[29] - l[191] * y[30] - l[206] * y[31] - l[222] * y[32] - l[239] * y[33];
    y[25] = y[25] - l[140] * y[26] - l[151] * y[27] - l[163] * y[28] - l[176] * y[29] - l[190] * y[30] - l[205] * y[31] - l[221] * y[32] - l[238] * y[33];
    y[24] = y[24] - l[129] * y[25] - l[139] * y[26] - l[150] * y[27] - l[162] * y[28] - l[175] * y[29] - l[189] * y[30] - l[204] * y[31] - l[220] * y[32] - l[237] * y[33];
    y[23] = y[23] - l[119] * y[24] - l[128] * y[25] - l[138] * y[26] - l[149] * y[27] - l[161] * y[28] - l[174] * y[29] - l[188] * y[30] - l[203] * y[31] - l[219] * y[32] - l[236] * y[33];
    y[22] = y[22] - l[110] * y[23] - l[118] * y[24] - l[127] * y[25] - l[137] * y[26] - l[148] * y[27] - l[160] * y[28] - l[173] * y[29] - l[187] * y[30] - l[202] * y[31] - l[218] * y[32] - l[235] * y[33];
    y[21] = y[21] - l[97] * y[22] - l[109] * y[23] - l[117] * y[24] - l[126] * y[25] - l[136] * y[26] - l[147] * y[27] - l[159] * y[28] - l[172] * y[29] - l[186] * y[30] - l[201] * y[31] - l[217] * y[32] - l[234] * y[33];
    y[20] = y[20] - l[85] * y[21] - l[96] * y[22] - l[108] * y[23] - l[116] * y[24] - l[125] * y[25] - l[135] * y[26] - l[146] * y[27] - l[158] * y[28] - l[171] * y[29] - l[185] * y[30] - l[200] * y[31] - l[216] * y[32] - l[233] * y[33];
    y[19] = y[19] - l[170] * y[29] - l[184] * y[30] - l[199] * y[31] - l[215] * y[32] - l[232] * y[33];
    y[18] = y[18] - l[64] * y[19] - l[169] * y[29] - l[183] * y[30] - l[198] * y[31] - l[214] * y[32] - l[231] * y[33];
    y[17] = y[17] - l[60] * y[18] - l[63] * y[19] - l[168] * y[29] - l[182] * y[30] - l[197] * y[31] - l[213] * y[32] - l[230] * y[33];
    y[16] = y[16] - l[57] * y[17] - l[59] * y[18] - l[62] * y[19] - l[167] * y[29] - l[181] * y[30] - l[196] * y[31] - l[212] * y[32] - l[229] * y[33];
    y[15] = y[15] - l[55] * y[16] - l[56] * y[17] - l[58] * y[18] - l[61] * y[19] - l[166] * y[29] - l[180] * y[30] - l[195] * y[31] - l[211] * y[32] - l[228] * y[33];
    y[14] = y[14] - l[115] * y[24] - l[124] * y[25] - l[134] * y[26] - l[145] * y[27] - l[157] * y[28];
    y[13] = y[13] - l[54] * y[14] - l[114] * y[24] - l[123] * y[25] - l[133] * y[26] - l[144] * y[27] - l[156] * y[28];
    y[12] = y[12] - l[50] * y[13] - l[53] * y[14] - l[113] * y[24] - l[122] * y[25] - l[132] * y[26] - l[143] * y[27] - l[155] * y[28];
    y[11] = y[11] - l[47] * y[12] - l[49] * y[13] - l[52] * y[14] - l[112] * y[24] - l[121] * y[25] - l[131] * y[26] - l[142] * y[27] - l[154] * y[28];
    y[10] = y[10] - l[45] * y[11] - l[46] * y[12] - l[48] * y[13] - l[51] * y[14] - l[111] * y[24] - l[120] * y[25] - l[130] * y[26] - l[141] * y[27] - l[153] * y[28];
    y[9] = y[9] - l[74] * y[20] - l[84] * y[21] - l[95] * y[22] - l[107] * y[23];
    y[8] = y[8] - l[44] * y[9] - l[73] * y[20] - l[83] * y[21] - l[94] * y[22] - l[106] * y[23];
    y[7] = y[7] - l[35] * y[8] - l[43] * y[9] - l[72] * y[20] - l[82] * y[21] - l[93] * y[22] - l[105] * y[23];
    y[6] = y[6] - l[27] * y[7] - l[34] * y[8] - l[42] * y[9] - l[71] * y[20] - l[81] * y[21] - l[92] * y[22] - l[104] * y[23];
    y[5] = y[5] - l[20] * y[6] - l[26] * y[7] - l[33] * y[8] - l[41] * y[9] - l[70] * y[20] - l[80] * y[21] - l[91] * y[22] - l[103] * y[23];
    y[4] = y[4] - l[14] * y[5] - l[19] * y[6] - l[25] * y[7] - l[32] * y[8] - l[40] * y[9] - l[69] * y[20] - l[79] * y[21] - l[90] * y[22] - l[102] * y[23];
    y[3] = y[3] - l[9] * y[4] - l[13] * y[5] - l[18] * y[6] - l[24] * y[7] - l[31] * y[8] - l[39] * y[9] - l[68] * y[20] - l[78] * y[21] - l[89] * y[22] - l[101] * y[23];
    y[2] = y[2] - l[5] * y[3] - l[8] * y[4] - l[12] * y[5] - l[17] * y[6] - l[23] * y[7] - l[30] * y[8] - l[38] * y[9] - l[67] * y[20] - l[77] * y[21] - l[88] * y[22] - l[100] * y[23];
    y[1] = y[1] - l[2] * y[2] - l[4] * y[3] - l[7] * y[4] - l[11] * y[5] - l[16] * y[6] - l[22] * y[7] - l[29] * y[8] - l[37] * y[9] - l[66] * y[20] - l[76] * y[21] - l[87] * y[22] - l[99] * y[23];
    y[0] = y[0] - l[0] * y[1] - l[1] * y[2] - l[3] * y[3] - l[6] * y[4] - l[10] * y[5] - l[15] * y[6] - l[21] * y[7] - l[28] * y[8] - l[36] * y[9] - l[65] * y[20] - l[75] * y[21] - l[86] * y[22] - l[98] * y[23];
}

/* First met with Rhez/2005Rhez/GT1/Greene/Greene_17.veh. */
/* Motif 2: 34 rows, 246 entries below the diagonal, 256 + 124 assembly pairs. */
static const unsigned short mb_m2_pair[380][3] = {
    {30, 30, 15}, {32, 30, 109}, {32, 32, 16}, {34, 30, 120}, {34, 32, 121}, {34, 34, 17}, {42, 30, 135}, {42, 32, 136},
    {42, 34, 137}, {42, 42, 21}, {48, 30, 150}, {48, 32, 151}, {48, 34, 152}, {48, 42, 153}, {48, 48, 24}, {50, 30, 159},
    {50, 32, 160}, {50, 34, 161}, {50, 42, 162}, {50, 48, 163}, {50, 50, 25}, {52, 30, 169}, {52, 32, 170}, {52, 34, 171},
    {52, 42, 172}, {52, 48, 173}, {52, 50, 174}, {52, 52, 26}, {54, 30, 180}, {54, 32, 181}, {54, 34, 182}, {54, 42, 183},
    {54, 48, 184}, {54, 50, 185}, {54, 52, 186}, {54, 54, 27}, {56, 30, 192}, {56, 32, 193}, {56, 34, 194}, {56, 42, 195},
    {56, 48, 196}, {56, 50, 197}, {56, 52, 198}, {56, 54, 199}, {56, 56, 28}, {58, 30, 200}, {58, 32, 201}, {58, 34, 202},
    {58, 42, 206}, {58, 48, 209}, {58, 50, 210}, {58, 52, 211}, {58, 54, 212}, {58, 56, 213}, {58, 58, 29}, {60, 30, 214},
    {60, 32, 215}, {60, 34, 216}, {60, 42, 220}, {60, 48, 223}, {60, 50, 224}, {60, 52, 225}, {60, 54, 226}, {60, 56, 227},
    {60, 58, 228}, {60, 60, 30}, {62, 30, 229}, {62, 32, 230}, {62, 34, 231}, {62, 42, 235}, {62, 48, 238}, {62, 50, 239},
    {62, 52, 240}, {62, 54, 241}, {62, 56, 242}, {62, 58, 243}, {62, 60, 244}, {62, 62, 31}, {64, 30, 245}, {64, 32, 246},
    {64, 34, 247}, {64, 42, 251}, {64, 48, 254}, {64, 50, 255}, {64, 52, 256}, {64, 54, 257}, {64, 56, 258}, {64, 58, 259},
    {64, 60, 260}, {64, 62, 261}, {64, 64, 32}, {66, 30, 262}, {66, 32, 263}, {66, 34, 264}, {66, 42, 268}, {66, 48, 271},
    {66, 50, 272}, {66, 52, 273}, {66, 54, 274}, {66, 56, 275}, {66, 58, 276}, {66, 60, 277}, {66, 62, 278}, {66, 64, 279},
    {66, 66, 33}, {21, 21, 10}, {23, 21, 79}, {23, 23, 11}, {25, 21, 80}, {25, 23, 81}, {25, 25, 12}, {49, 21, 145},
    {49, 23, 146}, {49, 25, 147}, {49, 49, 24}, {51, 21, 154}, {51, 23, 155}, {51, 25, 156}, {51, 49, 163}, {51, 51, 25},
    {53, 21, 164}, {53, 23, 165}, {53, 25, 166}, {53, 49, 173}, {53, 51, 174}, {53, 53, 26}, {55, 21, 175}, {55, 23, 176},
    {55, 25, 177}, {55, 49, 184}, {55, 51, 185}, {55, 53, 186}, {55, 55, 27}, {57, 21, 187}, {57, 23, 188}, {57, 25, 189},
    {57, 49, 196}, {57, 51, 197}, {57, 53, 198}, {57, 55, 199}, {57, 57, 28}, {37, 37, 18}, {39, 37, 122}, {39, 39, 19},
    {41, 37, 123}, {41, 39, 124}, {41, 41, 20}, {59, 37, 203}, {59, 39, 204}, {59, 41, 205}, {59, 59, 29}, {61, 37, 217},
    {61, 39, 218}, {61, 41, 219}, {61, 59, 228}, {61, 61, 30}, {63, 37, 232}, {63, 39, 233}, {63, 41, 234}, {63, 59, 243},
    {63, 61, 244}, {63, 63, 31}, {65, 37, 248}, {65, 39, 249}, {65, 41, 250}, {65, 59, 259}, {65, 61, 260}, {65, 63, 261},
    {65, 65, 32}, {67, 37, 265}, {67, 39, 266}, {67, 41, 267}, {67, 59, 276}, {67, 61, 277}, {67, 63, 278}, {67, 65, 279},
    {67, 67, 33}, {20, 20, 10}, {22, 20, 79}, {22, 22, 11}, {24, 20, 80}, {24, 22, 81}, {24, 24, 12}, {36, 36, 18},
    {38, 36, 122}, {38, 38, 19}, {40, 36, 123}, {40, 38, 124}, {40, 40, 20}, {1, 1, 0}, {3, 1, 34}, {3, 3, 1},
    {5, 1, 35}, {5, 3, 36}, {5, 5, 2}, {7, 1, 37}, {7, 3, 38}, {7, 5, 39}, {7, 7, 3}, {9, 1, 40},
    {9, 3, 41}, {9, 5, 42}, {9, 7, 43}, {9, 9, 4}, {11, 1, 44}, {11, 3, 45}, {11, 5, 46}, {11, 7, 47},
    {11, 9, 48}, {11, 11, 5}, {31, 1, 89}, {31, 3, 90}, {31, 5, 91}, {31, 7, 92}, {31, 9, 93}, {31, 11, 94},
    {31, 31, 15}, {33, 1, 99}, {33, 3, 100}, {33, 5, 101}, {33, 7, 102}, {33, 9, 103}, {33, 11, 104}, {33, 31, 109},
    {33, 33, 16}, {35, 1, 110}, {35, 3, 111}, {35, 5, 112}, {35, 7, 113}, {35, 9, 114}, {35, 11, 115}, {35, 31, 120},
    {35, 33, 121}, {35, 35, 17}, {43, 1, 125}, {43, 3, 126}, {43, 5, 127}, {43, 7, 128}, {43, 9, 129}, {43, 11, 130},
    {43, 31, 135}, {43, 33, 136}, {43, 35, 137}, {43, 43, 21}, {0, 0, 0}, {2, 0, 34}, {2, 2, 1}, {4, 0, 35},
    {4, 2, 36}, {4, 4, 2}, {6, 6, 3}, {8, 6, 43}, {8, 8, 4}, {10, 6, 47}, {10, 8, 48}, {10, 10, 5},
    {27, 21, 82}, {27, 23, 83}, {27, 25, 84}, {27, 27, 13}, {29, 21, 85}, {29, 23, 86}, {29, 25, 87}, {29, 27, 88},
    {29, 29, 14}, {49, 27, 148}, {49, 29, 149}, {51, 27, 157}, {51, 29, 158}, {53, 27, 167}, {53, 29, 168}, {55, 27, 178},
    {55, 29, 179}, {57, 27, 190}, {57, 29, 191}, {45, 37, 138}, {45, 39, 139}, {45, 41, 140}, {45, 45, 22}, {47, 37, 141},
    {47, 39, 142}, {47, 41, 143}, {47, 45, 144}, {47, 47, 23}, {59, 45, 207}, {59, 47, 208}, {61, 45, 221}, {61, 47, 222},
    {63, 45, 236}, {63, 47, 237}, {65, 45, 252}, {65, 47, 253}, {67, 45, 269}, {67, 47, 270}, {26, 20, 82}, {26, 22, 83},
    {26, 24, 84}, {26, 26, 13}, {28, 20, 85}, {28, 22, 86}, {28, 24, 87}, {28, 26, 88}, {28, 28, 14}, {44, 36, 138},
    {44, 38, 139}, {44, 40, 140}, {44, 44, 22}, {46, 36, 141}, {46, 38, 142}, {46, 40, 143}, {46, 44, 144}, {46, 46, 23},
    {13, 1, 49}, {13, 3, 50}, {13, 5, 51}, {13, 7, 52}, {13, 9, 53}, {13, 11, 54}, {13, 13, 6}, {15, 1, 55},
    {15, 3, 56}, {15, 5, 57}, {15, 7, 58}, {15, 9, 59}, {15, 11, 60}, {15, 13, 61}, {15, 15, 7}, {17, 1, 62},
    {17, 3, 63}, {17, 5, 64}, {17, 7, 65}, {17, 9, 66}, {17, 11, 67}, {17, 13, 68}, {17, 15, 69}, {17, 17, 8},
    {19, 1, 70}, {19, 3, 71}, {19, 5, 72}, {19, 7, 73}, {19, 9, 74}, {19, 11, 75}, {19, 13, 76}, {19, 15, 77},
    {19, 17, 78}, {19, 19, 9}, {31, 13, 95}, {31, 15, 96}, {31, 17, 97}, {31, 19, 98}, {33, 13, 105}, {33, 15, 106},
    {33, 17, 107}, {33, 19, 108}, {35, 13, 116}, {35, 15, 117}, {35, 17, 118}, {35, 19, 119}, {43, 13, 131}, {43, 15, 132},
    {43, 17, 133}, {43, 19, 134}, {12, 0, 49}, {12, 2, 50}, {12, 4, 51}, {12, 12, 6}, {14, 0, 55}, {14, 2, 56},
    {14, 4, 57}, {14, 12, 61}, {14, 14, 7}, {16, 6, 65}, {16, 8, 66}, {16, 10, 67}, {16, 16, 8}, {18, 6, 73},
    {18, 8, 74}, {18, 10, 75}, {18, 16, 78}, {18, 18, 9}};

static void mb_m2_a(MbSys *s) {
    const mbreal *J = s->j[0], *K = s->k[0];
    mbreal *a = s->a;
    memset(a, 0, sizeof(mbreal) * 280);
    a[15] += (J[180] * K[180] + J[181] * K[181] + J[182] * K[182]) + (J[183] * K[183] + J[184] * K[184] + J[185] * K[185]);
    a[109] += (J[192] * K[180] + J[193] * K[181] + J[194] * K[182]) + (J[195] * K[183] + J[196] * K[184] + J[197] * K[185]);
    a[16] += (J[192] * K[192] + J[193] * K[193] + J[194] * K[194]) + (J[195] * K[195] + J[196] * K[196] + J[197] * K[197]);
    a[120] += (J[204] * K[180] + J[205] * K[181] + J[206] * K[182]) + (J[207] * K[183] + J[208] * K[184] + J[209] * K[185]);
    a[121] += (J[204] * K[192] + J[205] * K[193] + J[206] * K[194]) + (J[207] * K[195] + J[208] * K[196] + J[209] * K[197]);
    a[17] += (J[204] * K[204] + J[205] * K[205] + J[206] * K[206]) + (J[207] * K[207] + J[208] * K[208] + J[209] * K[209]);
    a[135] += (J[252] * K[180] + J[253] * K[181] + J[254] * K[182]) + (J[255] * K[183] + J[256] * K[184] + J[257] * K[185]);
    a[136] += (J[252] * K[192] + J[253] * K[193] + J[254] * K[194]) + (J[255] * K[195] + J[256] * K[196] + J[257] * K[197]);
    a[137] += (J[252] * K[204] + J[253] * K[205] + J[254] * K[206]) + (J[255] * K[207] + J[256] * K[208] + J[257] * K[209]);
    a[21] += (J[252] * K[252] + J[253] * K[253] + J[254] * K[254]) + (J[255] * K[255] + J[256] * K[256] + J[257] * K[257]);
    a[150] += (J[288] * K[180] + J[289] * K[181] + J[290] * K[182]) + (J[291] * K[183] + J[292] * K[184] + J[293] * K[185]);
    a[151] += (J[288] * K[192] + J[289] * K[193] + J[290] * K[194]) + (J[291] * K[195] + J[292] * K[196] + J[293] * K[197]);
    a[152] += (J[288] * K[204] + J[289] * K[205] + J[290] * K[206]) + (J[291] * K[207] + J[292] * K[208] + J[293] * K[209]);
    a[153] += (J[288] * K[252] + J[289] * K[253] + J[290] * K[254]) + (J[291] * K[255] + J[292] * K[256] + J[293] * K[257]);
    a[24] += (J[288] * K[288] + J[289] * K[289] + J[290] * K[290]) + (J[291] * K[291] + J[292] * K[292] + J[293] * K[293]);
    a[159] += (J[300] * K[180] + J[301] * K[181] + J[302] * K[182]) + (J[303] * K[183] + J[304] * K[184] + J[305] * K[185]);
    a[160] += (J[300] * K[192] + J[301] * K[193] + J[302] * K[194]) + (J[303] * K[195] + J[304] * K[196] + J[305] * K[197]);
    a[161] += (J[300] * K[204] + J[301] * K[205] + J[302] * K[206]) + (J[303] * K[207] + J[304] * K[208] + J[305] * K[209]);
    a[162] += (J[300] * K[252] + J[301] * K[253] + J[302] * K[254]) + (J[303] * K[255] + J[304] * K[256] + J[305] * K[257]);
    a[163] += (J[300] * K[288] + J[301] * K[289] + J[302] * K[290]) + (J[303] * K[291] + J[304] * K[292] + J[305] * K[293]);
    a[25] += (J[300] * K[300] + J[301] * K[301] + J[302] * K[302]) + (J[303] * K[303] + J[304] * K[304] + J[305] * K[305]);
    a[169] += (J[312] * K[180] + J[313] * K[181] + J[314] * K[182]) + (J[315] * K[183] + J[316] * K[184] + J[317] * K[185]);
    a[170] += (J[312] * K[192] + J[313] * K[193] + J[314] * K[194]) + (J[315] * K[195] + J[316] * K[196] + J[317] * K[197]);
    a[171] += (J[312] * K[204] + J[313] * K[205] + J[314] * K[206]) + (J[315] * K[207] + J[316] * K[208] + J[317] * K[209]);
    a[172] += (J[312] * K[252] + J[313] * K[253] + J[314] * K[254]) + (J[315] * K[255] + J[316] * K[256] + J[317] * K[257]);
    a[173] += (J[312] * K[288] + J[313] * K[289] + J[314] * K[290]) + (J[315] * K[291] + J[316] * K[292] + J[317] * K[293]);
    a[174] += (J[312] * K[300] + J[313] * K[301] + J[314] * K[302]) + (J[315] * K[303] + J[316] * K[304] + J[317] * K[305]);
    a[26] += (J[312] * K[312] + J[313] * K[313] + J[314] * K[314]) + (J[315] * K[315] + J[316] * K[316] + J[317] * K[317]);
    a[180] += (J[324] * K[180] + J[325] * K[181] + J[326] * K[182]) + (J[327] * K[183] + J[328] * K[184] + J[329] * K[185]);
    a[181] += (J[324] * K[192] + J[325] * K[193] + J[326] * K[194]) + (J[327] * K[195] + J[328] * K[196] + J[329] * K[197]);
    a[182] += (J[324] * K[204] + J[325] * K[205] + J[326] * K[206]) + (J[327] * K[207] + J[328] * K[208] + J[329] * K[209]);
    a[183] += (J[324] * K[252] + J[325] * K[253] + J[326] * K[254]) + (J[327] * K[255] + J[328] * K[256] + J[329] * K[257]);
    a[184] += (J[324] * K[288] + J[325] * K[289] + J[326] * K[290]) + (J[327] * K[291] + J[328] * K[292] + J[329] * K[293]);
    a[185] += (J[324] * K[300] + J[325] * K[301] + J[326] * K[302]) + (J[327] * K[303] + J[328] * K[304] + J[329] * K[305]);
    a[186] += (J[324] * K[312] + J[325] * K[313] + J[326] * K[314]) + (J[327] * K[315] + J[328] * K[316] + J[329] * K[317]);
    a[27] += (J[324] * K[324] + J[325] * K[325] + J[326] * K[326]) + (J[327] * K[327] + J[328] * K[328] + J[329] * K[329]);
    a[192] += (J[336] * K[180] + J[337] * K[181] + J[338] * K[182]) + (J[339] * K[183] + J[340] * K[184] + J[341] * K[185]);
    a[193] += (J[336] * K[192] + J[337] * K[193] + J[338] * K[194]) + (J[339] * K[195] + J[340] * K[196] + J[341] * K[197]);
    a[194] += (J[336] * K[204] + J[337] * K[205] + J[338] * K[206]) + (J[339] * K[207] + J[340] * K[208] + J[341] * K[209]);
    a[195] += (J[336] * K[252] + J[337] * K[253] + J[338] * K[254]) + (J[339] * K[255] + J[340] * K[256] + J[341] * K[257]);
    a[196] += (J[336] * K[288] + J[337] * K[289] + J[338] * K[290]) + (J[339] * K[291] + J[340] * K[292] + J[341] * K[293]);
    a[197] += (J[336] * K[300] + J[337] * K[301] + J[338] * K[302]) + (J[339] * K[303] + J[340] * K[304] + J[341] * K[305]);
    a[198] += (J[336] * K[312] + J[337] * K[313] + J[338] * K[314]) + (J[339] * K[315] + J[340] * K[316] + J[341] * K[317]);
    a[199] += (J[336] * K[324] + J[337] * K[325] + J[338] * K[326]) + (J[339] * K[327] + J[340] * K[328] + J[341] * K[329]);
    a[28] += (J[336] * K[336] + J[337] * K[337] + J[338] * K[338]) + (J[339] * K[339] + J[340] * K[340] + J[341] * K[341]);
    a[200] += (J[348] * K[180] + J[349] * K[181] + J[350] * K[182]) + (J[351] * K[183] + J[352] * K[184] + J[353] * K[185]);
    a[201] += (J[348] * K[192] + J[349] * K[193] + J[350] * K[194]) + (J[351] * K[195] + J[352] * K[196] + J[353] * K[197]);
    a[202] += (J[348] * K[204] + J[349] * K[205] + J[350] * K[206]) + (J[351] * K[207] + J[352] * K[208] + J[353] * K[209]);
    a[206] += (J[348] * K[252] + J[349] * K[253] + J[350] * K[254]) + (J[351] * K[255] + J[352] * K[256] + J[353] * K[257]);
    a[209] += (J[348] * K[288] + J[349] * K[289] + J[350] * K[290]) + (J[351] * K[291] + J[352] * K[292] + J[353] * K[293]);
    a[210] += (J[348] * K[300] + J[349] * K[301] + J[350] * K[302]) + (J[351] * K[303] + J[352] * K[304] + J[353] * K[305]);
    a[211] += (J[348] * K[312] + J[349] * K[313] + J[350] * K[314]) + (J[351] * K[315] + J[352] * K[316] + J[353] * K[317]);
    a[212] += (J[348] * K[324] + J[349] * K[325] + J[350] * K[326]) + (J[351] * K[327] + J[352] * K[328] + J[353] * K[329]);
    a[213] += (J[348] * K[336] + J[349] * K[337] + J[350] * K[338]) + (J[351] * K[339] + J[352] * K[340] + J[353] * K[341]);
    a[29] += (J[348] * K[348] + J[349] * K[349] + J[350] * K[350]) + (J[351] * K[351] + J[352] * K[352] + J[353] * K[353]);
    a[214] += (J[360] * K[180] + J[361] * K[181] + J[362] * K[182]) + (J[363] * K[183] + J[364] * K[184] + J[365] * K[185]);
    a[215] += (J[360] * K[192] + J[361] * K[193] + J[362] * K[194]) + (J[363] * K[195] + J[364] * K[196] + J[365] * K[197]);
    a[216] += (J[360] * K[204] + J[361] * K[205] + J[362] * K[206]) + (J[363] * K[207] + J[364] * K[208] + J[365] * K[209]);
    a[220] += (J[360] * K[252] + J[361] * K[253] + J[362] * K[254]) + (J[363] * K[255] + J[364] * K[256] + J[365] * K[257]);
    a[223] += (J[360] * K[288] + J[361] * K[289] + J[362] * K[290]) + (J[363] * K[291] + J[364] * K[292] + J[365] * K[293]);
    a[224] += (J[360] * K[300] + J[361] * K[301] + J[362] * K[302]) + (J[363] * K[303] + J[364] * K[304] + J[365] * K[305]);
    a[225] += (J[360] * K[312] + J[361] * K[313] + J[362] * K[314]) + (J[363] * K[315] + J[364] * K[316] + J[365] * K[317]);
    a[226] += (J[360] * K[324] + J[361] * K[325] + J[362] * K[326]) + (J[363] * K[327] + J[364] * K[328] + J[365] * K[329]);
    a[227] += (J[360] * K[336] + J[361] * K[337] + J[362] * K[338]) + (J[363] * K[339] + J[364] * K[340] + J[365] * K[341]);
    a[228] += (J[360] * K[348] + J[361] * K[349] + J[362] * K[350]) + (J[363] * K[351] + J[364] * K[352] + J[365] * K[353]);
    a[30] += (J[360] * K[360] + J[361] * K[361] + J[362] * K[362]) + (J[363] * K[363] + J[364] * K[364] + J[365] * K[365]);
    a[229] += (J[372] * K[180] + J[373] * K[181] + J[374] * K[182]) + (J[375] * K[183] + J[376] * K[184] + J[377] * K[185]);
    a[230] += (J[372] * K[192] + J[373] * K[193] + J[374] * K[194]) + (J[375] * K[195] + J[376] * K[196] + J[377] * K[197]);
    a[231] += (J[372] * K[204] + J[373] * K[205] + J[374] * K[206]) + (J[375] * K[207] + J[376] * K[208] + J[377] * K[209]);
    a[235] += (J[372] * K[252] + J[373] * K[253] + J[374] * K[254]) + (J[375] * K[255] + J[376] * K[256] + J[377] * K[257]);
    a[238] += (J[372] * K[288] + J[373] * K[289] + J[374] * K[290]) + (J[375] * K[291] + J[376] * K[292] + J[377] * K[293]);
    a[239] += (J[372] * K[300] + J[373] * K[301] + J[374] * K[302]) + (J[375] * K[303] + J[376] * K[304] + J[377] * K[305]);
    a[240] += (J[372] * K[312] + J[373] * K[313] + J[374] * K[314]) + (J[375] * K[315] + J[376] * K[316] + J[377] * K[317]);
    a[241] += (J[372] * K[324] + J[373] * K[325] + J[374] * K[326]) + (J[375] * K[327] + J[376] * K[328] + J[377] * K[329]);
    a[242] += (J[372] * K[336] + J[373] * K[337] + J[374] * K[338]) + (J[375] * K[339] + J[376] * K[340] + J[377] * K[341]);
    a[243] += (J[372] * K[348] + J[373] * K[349] + J[374] * K[350]) + (J[375] * K[351] + J[376] * K[352] + J[377] * K[353]);
    a[244] += (J[372] * K[360] + J[373] * K[361] + J[374] * K[362]) + (J[375] * K[363] + J[376] * K[364] + J[377] * K[365]);
    a[31] += (J[372] * K[372] + J[373] * K[373] + J[374] * K[374]) + (J[375] * K[375] + J[376] * K[376] + J[377] * K[377]);
    a[245] += (J[384] * K[180] + J[385] * K[181] + J[386] * K[182]) + (J[387] * K[183] + J[388] * K[184] + J[389] * K[185]);
    a[246] += (J[384] * K[192] + J[385] * K[193] + J[386] * K[194]) + (J[387] * K[195] + J[388] * K[196] + J[389] * K[197]);
    a[247] += (J[384] * K[204] + J[385] * K[205] + J[386] * K[206]) + (J[387] * K[207] + J[388] * K[208] + J[389] * K[209]);
    a[251] += (J[384] * K[252] + J[385] * K[253] + J[386] * K[254]) + (J[387] * K[255] + J[388] * K[256] + J[389] * K[257]);
    a[254] += (J[384] * K[288] + J[385] * K[289] + J[386] * K[290]) + (J[387] * K[291] + J[388] * K[292] + J[389] * K[293]);
    a[255] += (J[384] * K[300] + J[385] * K[301] + J[386] * K[302]) + (J[387] * K[303] + J[388] * K[304] + J[389] * K[305]);
    a[256] += (J[384] * K[312] + J[385] * K[313] + J[386] * K[314]) + (J[387] * K[315] + J[388] * K[316] + J[389] * K[317]);
    a[257] += (J[384] * K[324] + J[385] * K[325] + J[386] * K[326]) + (J[387] * K[327] + J[388] * K[328] + J[389] * K[329]);
    a[258] += (J[384] * K[336] + J[385] * K[337] + J[386] * K[338]) + (J[387] * K[339] + J[388] * K[340] + J[389] * K[341]);
    a[259] += (J[384] * K[348] + J[385] * K[349] + J[386] * K[350]) + (J[387] * K[351] + J[388] * K[352] + J[389] * K[353]);
    a[260] += (J[384] * K[360] + J[385] * K[361] + J[386] * K[362]) + (J[387] * K[363] + J[388] * K[364] + J[389] * K[365]);
    a[261] += (J[384] * K[372] + J[385] * K[373] + J[386] * K[374]) + (J[387] * K[375] + J[388] * K[376] + J[389] * K[377]);
    a[32] += (J[384] * K[384] + J[385] * K[385] + J[386] * K[386]) + (J[387] * K[387] + J[388] * K[388] + J[389] * K[389]);
    a[262] += (J[396] * K[180] + J[397] * K[181] + J[398] * K[182]) + (J[399] * K[183] + J[400] * K[184] + J[401] * K[185]);
    a[263] += (J[396] * K[192] + J[397] * K[193] + J[398] * K[194]) + (J[399] * K[195] + J[400] * K[196] + J[401] * K[197]);
    a[264] += (J[396] * K[204] + J[397] * K[205] + J[398] * K[206]) + (J[399] * K[207] + J[400] * K[208] + J[401] * K[209]);
    a[268] += (J[396] * K[252] + J[397] * K[253] + J[398] * K[254]) + (J[399] * K[255] + J[400] * K[256] + J[401] * K[257]);
    a[271] += (J[396] * K[288] + J[397] * K[289] + J[398] * K[290]) + (J[399] * K[291] + J[400] * K[292] + J[401] * K[293]);
    a[272] += (J[396] * K[300] + J[397] * K[301] + J[398] * K[302]) + (J[399] * K[303] + J[400] * K[304] + J[401] * K[305]);
    a[273] += (J[396] * K[312] + J[397] * K[313] + J[398] * K[314]) + (J[399] * K[315] + J[400] * K[316] + J[401] * K[317]);
    a[274] += (J[396] * K[324] + J[397] * K[325] + J[398] * K[326]) + (J[399] * K[327] + J[400] * K[328] + J[401] * K[329]);
    a[275] += (J[396] * K[336] + J[397] * K[337] + J[398] * K[338]) + (J[399] * K[339] + J[400] * K[340] + J[401] * K[341]);
    a[276] += (J[396] * K[348] + J[397] * K[349] + J[398] * K[350]) + (J[399] * K[351] + J[400] * K[352] + J[401] * K[353]);
    a[277] += (J[396] * K[360] + J[397] * K[361] + J[398] * K[362]) + (J[399] * K[363] + J[400] * K[364] + J[401] * K[365]);
    a[278] += (J[396] * K[372] + J[397] * K[373] + J[398] * K[374]) + (J[399] * K[375] + J[400] * K[376] + J[401] * K[377]);
    a[279] += (J[396] * K[384] + J[397] * K[385] + J[398] * K[386]) + (J[399] * K[387] + J[400] * K[388] + J[401] * K[389]);
    a[33] += (J[396] * K[396] + J[397] * K[397] + J[398] * K[398]) + (J[399] * K[399] + J[400] * K[400] + J[401] * K[401]);
    a[10] += (J[126] * K[126] + J[127] * K[127] + J[128] * K[128]) + (J[129] * K[129] + J[130] * K[130] + J[131] * K[131]);
    a[79] += (J[138] * K[126] + J[139] * K[127] + J[140] * K[128]) + (J[141] * K[129] + J[142] * K[130] + J[143] * K[131]);
    a[11] += (J[138] * K[138] + J[139] * K[139] + J[140] * K[140]) + (J[141] * K[141] + J[142] * K[142] + J[143] * K[143]);
    a[80] += (J[150] * K[126] + J[151] * K[127] + J[152] * K[128]) + (J[153] * K[129] + J[154] * K[130] + J[155] * K[131]);
    a[81] += (J[150] * K[138] + J[151] * K[139] + J[152] * K[140]) + (J[153] * K[141] + J[154] * K[142] + J[155] * K[143]);
    a[12] += (J[150] * K[150] + J[151] * K[151] + J[152] * K[152]) + (J[153] * K[153] + J[154] * K[154] + J[155] * K[155]);
    a[145] += (J[294] * K[126] + J[295] * K[127] + J[296] * K[128]) + (J[297] * K[129] + J[298] * K[130] + J[299] * K[131]);
    a[146] += (J[294] * K[138] + J[295] * K[139] + J[296] * K[140]) + (J[297] * K[141] + J[298] * K[142] + J[299] * K[143]);
    a[147] += (J[294] * K[150] + J[295] * K[151] + J[296] * K[152]) + (J[297] * K[153] + J[298] * K[154] + J[299] * K[155]);
    a[24] += (J[294] * K[294] + J[295] * K[295] + J[296] * K[296]) + (J[297] * K[297] + J[298] * K[298] + J[299] * K[299]);
    a[154] += (J[306] * K[126] + J[307] * K[127] + J[308] * K[128]) + (J[309] * K[129] + J[310] * K[130] + J[311] * K[131]);
    a[155] += (J[306] * K[138] + J[307] * K[139] + J[308] * K[140]) + (J[309] * K[141] + J[310] * K[142] + J[311] * K[143]);
    a[156] += (J[306] * K[150] + J[307] * K[151] + J[308] * K[152]) + (J[309] * K[153] + J[310] * K[154] + J[311] * K[155]);
    a[163] += (J[306] * K[294] + J[307] * K[295] + J[308] * K[296]) + (J[309] * K[297] + J[310] * K[298] + J[311] * K[299]);
    a[25] += (J[306] * K[306] + J[307] * K[307] + J[308] * K[308]) + (J[309] * K[309] + J[310] * K[310] + J[311] * K[311]);
    a[164] += (J[318] * K[126] + J[319] * K[127] + J[320] * K[128]) + (J[321] * K[129] + J[322] * K[130] + J[323] * K[131]);
    a[165] += (J[318] * K[138] + J[319] * K[139] + J[320] * K[140]) + (J[321] * K[141] + J[322] * K[142] + J[323] * K[143]);
    a[166] += (J[318] * K[150] + J[319] * K[151] + J[320] * K[152]) + (J[321] * K[153] + J[322] * K[154] + J[323] * K[155]);
    a[173] += (J[318] * K[294] + J[319] * K[295] + J[320] * K[296]) + (J[321] * K[297] + J[322] * K[298] + J[323] * K[299]);
    a[174] += (J[318] * K[306] + J[319] * K[307] + J[320] * K[308]) + (J[321] * K[309] + J[322] * K[310] + J[323] * K[311]);
    a[26] += (J[318] * K[318] + J[319] * K[319] + J[320] * K[320]) + (J[321] * K[321] + J[322] * K[322] + J[323] * K[323]);
    a[175] += (J[330] * K[126] + J[331] * K[127] + J[332] * K[128]) + (J[333] * K[129] + J[334] * K[130] + J[335] * K[131]);
    a[176] += (J[330] * K[138] + J[331] * K[139] + J[332] * K[140]) + (J[333] * K[141] + J[334] * K[142] + J[335] * K[143]);
    a[177] += (J[330] * K[150] + J[331] * K[151] + J[332] * K[152]) + (J[333] * K[153] + J[334] * K[154] + J[335] * K[155]);
    a[184] += (J[330] * K[294] + J[331] * K[295] + J[332] * K[296]) + (J[333] * K[297] + J[334] * K[298] + J[335] * K[299]);
    a[185] += (J[330] * K[306] + J[331] * K[307] + J[332] * K[308]) + (J[333] * K[309] + J[334] * K[310] + J[335] * K[311]);
    a[186] += (J[330] * K[318] + J[331] * K[319] + J[332] * K[320]) + (J[333] * K[321] + J[334] * K[322] + J[335] * K[323]);
    a[27] += (J[330] * K[330] + J[331] * K[331] + J[332] * K[332]) + (J[333] * K[333] + J[334] * K[334] + J[335] * K[335]);
    a[187] += (J[342] * K[126] + J[343] * K[127] + J[344] * K[128]) + (J[345] * K[129] + J[346] * K[130] + J[347] * K[131]);
    a[188] += (J[342] * K[138] + J[343] * K[139] + J[344] * K[140]) + (J[345] * K[141] + J[346] * K[142] + J[347] * K[143]);
    a[189] += (J[342] * K[150] + J[343] * K[151] + J[344] * K[152]) + (J[345] * K[153] + J[346] * K[154] + J[347] * K[155]);
    a[196] += (J[342] * K[294] + J[343] * K[295] + J[344] * K[296]) + (J[345] * K[297] + J[346] * K[298] + J[347] * K[299]);
    a[197] += (J[342] * K[306] + J[343] * K[307] + J[344] * K[308]) + (J[345] * K[309] + J[346] * K[310] + J[347] * K[311]);
    a[198] += (J[342] * K[318] + J[343] * K[319] + J[344] * K[320]) + (J[345] * K[321] + J[346] * K[322] + J[347] * K[323]);
    a[199] += (J[342] * K[330] + J[343] * K[331] + J[344] * K[332]) + (J[345] * K[333] + J[346] * K[334] + J[347] * K[335]);
    a[28] += (J[342] * K[342] + J[343] * K[343] + J[344] * K[344]) + (J[345] * K[345] + J[346] * K[346] + J[347] * K[347]);
    a[18] += (J[222] * K[222] + J[223] * K[223] + J[224] * K[224]) + (J[225] * K[225] + J[226] * K[226] + J[227] * K[227]);
    a[122] += (J[234] * K[222] + J[235] * K[223] + J[236] * K[224]) + (J[237] * K[225] + J[238] * K[226] + J[239] * K[227]);
    a[19] += (J[234] * K[234] + J[235] * K[235] + J[236] * K[236]) + (J[237] * K[237] + J[238] * K[238] + J[239] * K[239]);
    a[123] += (J[246] * K[222] + J[247] * K[223] + J[248] * K[224]) + (J[249] * K[225] + J[250] * K[226] + J[251] * K[227]);
    a[124] += (J[246] * K[234] + J[247] * K[235] + J[248] * K[236]) + (J[249] * K[237] + J[250] * K[238] + J[251] * K[239]);
    a[20] += (J[246] * K[246] + J[247] * K[247] + J[248] * K[248]) + (J[249] * K[249] + J[250] * K[250] + J[251] * K[251]);
    a[203] += (J[354] * K[222] + J[355] * K[223] + J[356] * K[224]) + (J[357] * K[225] + J[358] * K[226] + J[359] * K[227]);
    a[204] += (J[354] * K[234] + J[355] * K[235] + J[356] * K[236]) + (J[357] * K[237] + J[358] * K[238] + J[359] * K[239]);
    a[205] += (J[354] * K[246] + J[355] * K[247] + J[356] * K[248]) + (J[357] * K[249] + J[358] * K[250] + J[359] * K[251]);
    a[29] += (J[354] * K[354] + J[355] * K[355] + J[356] * K[356]) + (J[357] * K[357] + J[358] * K[358] + J[359] * K[359]);
    a[217] += (J[366] * K[222] + J[367] * K[223] + J[368] * K[224]) + (J[369] * K[225] + J[370] * K[226] + J[371] * K[227]);
    a[218] += (J[366] * K[234] + J[367] * K[235] + J[368] * K[236]) + (J[369] * K[237] + J[370] * K[238] + J[371] * K[239]);
    a[219] += (J[366] * K[246] + J[367] * K[247] + J[368] * K[248]) + (J[369] * K[249] + J[370] * K[250] + J[371] * K[251]);
    a[228] += (J[366] * K[354] + J[367] * K[355] + J[368] * K[356]) + (J[369] * K[357] + J[370] * K[358] + J[371] * K[359]);
    a[30] += (J[366] * K[366] + J[367] * K[367] + J[368] * K[368]) + (J[369] * K[369] + J[370] * K[370] + J[371] * K[371]);
    a[232] += (J[378] * K[222] + J[379] * K[223] + J[380] * K[224]) + (J[381] * K[225] + J[382] * K[226] + J[383] * K[227]);
    a[233] += (J[378] * K[234] + J[379] * K[235] + J[380] * K[236]) + (J[381] * K[237] + J[382] * K[238] + J[383] * K[239]);
    a[234] += (J[378] * K[246] + J[379] * K[247] + J[380] * K[248]) + (J[381] * K[249] + J[382] * K[250] + J[383] * K[251]);
    a[243] += (J[378] * K[354] + J[379] * K[355] + J[380] * K[356]) + (J[381] * K[357] + J[382] * K[358] + J[383] * K[359]);
    a[244] += (J[378] * K[366] + J[379] * K[367] + J[380] * K[368]) + (J[381] * K[369] + J[382] * K[370] + J[383] * K[371]);
    a[31] += (J[378] * K[378] + J[379] * K[379] + J[380] * K[380]) + (J[381] * K[381] + J[382] * K[382] + J[383] * K[383]);
    a[248] += (J[390] * K[222] + J[391] * K[223] + J[392] * K[224]) + (J[393] * K[225] + J[394] * K[226] + J[395] * K[227]);
    a[249] += (J[390] * K[234] + J[391] * K[235] + J[392] * K[236]) + (J[393] * K[237] + J[394] * K[238] + J[395] * K[239]);
    a[250] += (J[390] * K[246] + J[391] * K[247] + J[392] * K[248]) + (J[393] * K[249] + J[394] * K[250] + J[395] * K[251]);
    a[259] += (J[390] * K[354] + J[391] * K[355] + J[392] * K[356]) + (J[393] * K[357] + J[394] * K[358] + J[395] * K[359]);
    a[260] += (J[390] * K[366] + J[391] * K[367] + J[392] * K[368]) + (J[393] * K[369] + J[394] * K[370] + J[395] * K[371]);
    a[261] += (J[390] * K[378] + J[391] * K[379] + J[392] * K[380]) + (J[393] * K[381] + J[394] * K[382] + J[395] * K[383]);
    a[32] += (J[390] * K[390] + J[391] * K[391] + J[392] * K[392]) + (J[393] * K[393] + J[394] * K[394] + J[395] * K[395]);
    a[265] += (J[402] * K[222] + J[403] * K[223] + J[404] * K[224]) + (J[405] * K[225] + J[406] * K[226] + J[407] * K[227]);
    a[266] += (J[402] * K[234] + J[403] * K[235] + J[404] * K[236]) + (J[405] * K[237] + J[406] * K[238] + J[407] * K[239]);
    a[267] += (J[402] * K[246] + J[403] * K[247] + J[404] * K[248]) + (J[405] * K[249] + J[406] * K[250] + J[407] * K[251]);
    a[276] += (J[402] * K[354] + J[403] * K[355] + J[404] * K[356]) + (J[405] * K[357] + J[406] * K[358] + J[407] * K[359]);
    a[277] += (J[402] * K[366] + J[403] * K[367] + J[404] * K[368]) + (J[405] * K[369] + J[406] * K[370] + J[407] * K[371]);
    a[278] += (J[402] * K[378] + J[403] * K[379] + J[404] * K[380]) + (J[405] * K[381] + J[406] * K[382] + J[407] * K[383]);
    a[279] += (J[402] * K[390] + J[403] * K[391] + J[404] * K[392]) + (J[405] * K[393] + J[406] * K[394] + J[407] * K[395]);
    a[33] += (J[402] * K[402] + J[403] * K[403] + J[404] * K[404]) + (J[405] * K[405] + J[406] * K[406] + J[407] * K[407]);
    a[10] += (J[120] * K[120] + J[121] * K[121] + J[122] * K[122]) + (J[123] * K[123] + J[124] * K[124] + J[125] * K[125]);
    a[79] += (J[132] * K[120] + J[133] * K[121] + J[134] * K[122]) + (J[135] * K[123] + J[136] * K[124] + J[137] * K[125]);
    a[11] += (J[132] * K[132] + J[133] * K[133] + J[134] * K[134]) + (J[135] * K[135] + J[136] * K[136] + J[137] * K[137]);
    a[80] += (J[144] * K[120] + J[145] * K[121] + J[146] * K[122]) + (J[147] * K[123] + J[148] * K[124] + J[149] * K[125]);
    a[81] += (J[144] * K[132] + J[145] * K[133] + J[146] * K[134]) + (J[147] * K[135] + J[148] * K[136] + J[149] * K[137]);
    a[12] += (J[144] * K[144] + J[145] * K[145] + J[146] * K[146]) + (J[147] * K[147] + J[148] * K[148] + J[149] * K[149]);
    a[18] += (J[216] * K[216] + J[217] * K[217] + J[218] * K[218]) + (J[219] * K[219] + J[220] * K[220] + J[221] * K[221]);
    a[122] += (J[228] * K[216] + J[229] * K[217] + J[230] * K[218]) + (J[231] * K[219] + J[232] * K[220] + J[233] * K[221]);
    a[19] += (J[228] * K[228] + J[229] * K[229] + J[230] * K[230]) + (J[231] * K[231] + J[232] * K[232] + J[233] * K[233]);
    a[123] += (J[240] * K[216] + J[241] * K[217] + J[242] * K[218]) + (J[243] * K[219] + J[244] * K[220] + J[245] * K[221]);
    a[124] += (J[240] * K[228] + J[241] * K[229] + J[242] * K[230]) + (J[243] * K[231] + J[244] * K[232] + J[245] * K[233]);
    a[20] += (J[240] * K[240] + J[241] * K[241] + J[242] * K[242]) + (J[243] * K[243] + J[244] * K[244] + J[245] * K[245]);
    a[0] += (J[6] * K[6] + J[7] * K[7] + J[8] * K[8]) + (J[9] * K[9] + J[10] * K[10] + J[11] * K[11]);
    a[34] += (J[18] * K[6] + J[19] * K[7] + J[20] * K[8]) + (J[21] * K[9] + J[22] * K[10] + J[23] * K[11]);
    a[1] += (J[18] * K[18] + J[19] * K[19] + J[20] * K[20]) + (J[21] * K[21] + J[22] * K[22] + J[23] * K[23]);
    a[35] += (J[30] * K[6] + J[31] * K[7] + J[32] * K[8]) + (J[33] * K[9] + J[34] * K[10] + J[35] * K[11]);
    a[36] += (J[30] * K[18] + J[31] * K[19] + J[32] * K[20]) + (J[33] * K[21] + J[34] * K[22] + J[35] * K[23]);
    a[2] += (J[30] * K[30] + J[31] * K[31] + J[32] * K[32]) + (J[33] * K[33] + J[34] * K[34] + J[35] * K[35]);
    a[37] += (J[42] * K[6] + J[43] * K[7] + J[44] * K[8]) + (J[45] * K[9] + J[46] * K[10] + J[47] * K[11]);
    a[38] += (J[42] * K[18] + J[43] * K[19] + J[44] * K[20]) + (J[45] * K[21] + J[46] * K[22] + J[47] * K[23]);
    a[39] += (J[42] * K[30] + J[43] * K[31] + J[44] * K[32]) + (J[45] * K[33] + J[46] * K[34] + J[47] * K[35]);
    a[3] += (J[42] * K[42] + J[43] * K[43] + J[44] * K[44]) + (J[45] * K[45] + J[46] * K[46] + J[47] * K[47]);
    a[40] += (J[54] * K[6] + J[55] * K[7] + J[56] * K[8]) + (J[57] * K[9] + J[58] * K[10] + J[59] * K[11]);
    a[41] += (J[54] * K[18] + J[55] * K[19] + J[56] * K[20]) + (J[57] * K[21] + J[58] * K[22] + J[59] * K[23]);
    a[42] += (J[54] * K[30] + J[55] * K[31] + J[56] * K[32]) + (J[57] * K[33] + J[58] * K[34] + J[59] * K[35]);
    a[43] += (J[54] * K[42] + J[55] * K[43] + J[56] * K[44]) + (J[57] * K[45] + J[58] * K[46] + J[59] * K[47]);
    a[4] += (J[54] * K[54] + J[55] * K[55] + J[56] * K[56]) + (J[57] * K[57] + J[58] * K[58] + J[59] * K[59]);
    a[44] += (J[66] * K[6] + J[67] * K[7] + J[68] * K[8]) + (J[69] * K[9] + J[70] * K[10] + J[71] * K[11]);
    a[45] += (J[66] * K[18] + J[67] * K[19] + J[68] * K[20]) + (J[69] * K[21] + J[70] * K[22] + J[71] * K[23]);
    a[46] += (J[66] * K[30] + J[67] * K[31] + J[68] * K[32]) + (J[69] * K[33] + J[70] * K[34] + J[71] * K[35]);
    a[47] += (J[66] * K[42] + J[67] * K[43] + J[68] * K[44]) + (J[69] * K[45] + J[70] * K[46] + J[71] * K[47]);
    a[48] += (J[66] * K[54] + J[67] * K[55] + J[68] * K[56]) + (J[69] * K[57] + J[70] * K[58] + J[71] * K[59]);
    a[5] += (J[66] * K[66] + J[67] * K[67] + J[68] * K[68]) + (J[69] * K[69] + J[70] * K[70] + J[71] * K[71]);
    a[89] += (J[186] * K[6] + J[187] * K[7] + J[188] * K[8]) + (J[189] * K[9] + J[190] * K[10] + J[191] * K[11]);
    a[90] += (J[186] * K[18] + J[187] * K[19] + J[188] * K[20]) + (J[189] * K[21] + J[190] * K[22] + J[191] * K[23]);
    a[91] += (J[186] * K[30] + J[187] * K[31] + J[188] * K[32]) + (J[189] * K[33] + J[190] * K[34] + J[191] * K[35]);
    a[92] += (J[186] * K[42] + J[187] * K[43] + J[188] * K[44]) + (J[189] * K[45] + J[190] * K[46] + J[191] * K[47]);
    a[93] += (J[186] * K[54] + J[187] * K[55] + J[188] * K[56]) + (J[189] * K[57] + J[190] * K[58] + J[191] * K[59]);
    a[94] += (J[186] * K[66] + J[187] * K[67] + J[188] * K[68]) + (J[189] * K[69] + J[190] * K[70] + J[191] * K[71]);
    a[15] += (J[186] * K[186] + J[187] * K[187] + J[188] * K[188]) + (J[189] * K[189] + J[190] * K[190] + J[191] * K[191]);
    a[99] += (J[198] * K[6] + J[199] * K[7] + J[200] * K[8]) + (J[201] * K[9] + J[202] * K[10] + J[203] * K[11]);
    a[100] += (J[198] * K[18] + J[199] * K[19] + J[200] * K[20]) + (J[201] * K[21] + J[202] * K[22] + J[203] * K[23]);
    a[101] += (J[198] * K[30] + J[199] * K[31] + J[200] * K[32]) + (J[201] * K[33] + J[202] * K[34] + J[203] * K[35]);
    a[102] += (J[198] * K[42] + J[199] * K[43] + J[200] * K[44]) + (J[201] * K[45] + J[202] * K[46] + J[203] * K[47]);
    a[103] += (J[198] * K[54] + J[199] * K[55] + J[200] * K[56]) + (J[201] * K[57] + J[202] * K[58] + J[203] * K[59]);
    a[104] += (J[198] * K[66] + J[199] * K[67] + J[200] * K[68]) + (J[201] * K[69] + J[202] * K[70] + J[203] * K[71]);
    a[109] += (J[198] * K[186] + J[199] * K[187] + J[200] * K[188]) + (J[201] * K[189] + J[202] * K[190] + J[203] * K[191]);
    a[16] += (J[198] * K[198] + J[199] * K[199] + J[200] * K[200]) + (J[201] * K[201] + J[202] * K[202] + J[203] * K[203]);
    a[110] += (J[210] * K[6] + J[211] * K[7] + J[212] * K[8]) + (J[213] * K[9] + J[214] * K[10] + J[215] * K[11]);
    a[111] += (J[210] * K[18] + J[211] * K[19] + J[212] * K[20]) + (J[213] * K[21] + J[214] * K[22] + J[215] * K[23]);
    a[112] += (J[210] * K[30] + J[211] * K[31] + J[212] * K[32]) + (J[213] * K[33] + J[214] * K[34] + J[215] * K[35]);
    a[113] += (J[210] * K[42] + J[211] * K[43] + J[212] * K[44]) + (J[213] * K[45] + J[214] * K[46] + J[215] * K[47]);
    a[114] += (J[210] * K[54] + J[211] * K[55] + J[212] * K[56]) + (J[213] * K[57] + J[214] * K[58] + J[215] * K[59]);
    a[115] += (J[210] * K[66] + J[211] * K[67] + J[212] * K[68]) + (J[213] * K[69] + J[214] * K[70] + J[215] * K[71]);
    a[120] += (J[210] * K[186] + J[211] * K[187] + J[212] * K[188]) + (J[213] * K[189] + J[214] * K[190] + J[215] * K[191]);
    a[121] += (J[210] * K[198] + J[211] * K[199] + J[212] * K[200]) + (J[213] * K[201] + J[214] * K[202] + J[215] * K[203]);
    a[17] += (J[210] * K[210] + J[211] * K[211] + J[212] * K[212]) + (J[213] * K[213] + J[214] * K[214] + J[215] * K[215]);
    a[125] += (J[258] * K[6] + J[259] * K[7] + J[260] * K[8]) + (J[261] * K[9] + J[262] * K[10] + J[263] * K[11]);
    a[126] += (J[258] * K[18] + J[259] * K[19] + J[260] * K[20]) + (J[261] * K[21] + J[262] * K[22] + J[263] * K[23]);
    a[127] += (J[258] * K[30] + J[259] * K[31] + J[260] * K[32]) + (J[261] * K[33] + J[262] * K[34] + J[263] * K[35]);
    a[128] += (J[258] * K[42] + J[259] * K[43] + J[260] * K[44]) + (J[261] * K[45] + J[262] * K[46] + J[263] * K[47]);
    a[129] += (J[258] * K[54] + J[259] * K[55] + J[260] * K[56]) + (J[261] * K[57] + J[262] * K[58] + J[263] * K[59]);
    a[130] += (J[258] * K[66] + J[259] * K[67] + J[260] * K[68]) + (J[261] * K[69] + J[262] * K[70] + J[263] * K[71]);
    a[135] += (J[258] * K[186] + J[259] * K[187] + J[260] * K[188]) + (J[261] * K[189] + J[262] * K[190] + J[263] * K[191]);
    a[136] += (J[258] * K[198] + J[259] * K[199] + J[260] * K[200]) + (J[261] * K[201] + J[262] * K[202] + J[263] * K[203]);
    a[137] += (J[258] * K[210] + J[259] * K[211] + J[260] * K[212]) + (J[261] * K[213] + J[262] * K[214] + J[263] * K[215]);
    a[21] += (J[258] * K[258] + J[259] * K[259] + J[260] * K[260]) + (J[261] * K[261] + J[262] * K[262] + J[263] * K[263]);
    a[0] += (J[0] * K[0] + J[1] * K[1] + J[2] * K[2]) + (J[3] * K[3] + J[4] * K[4] + J[5] * K[5]);
    a[34] += (J[12] * K[0] + J[13] * K[1] + J[14] * K[2]) + (J[15] * K[3] + J[16] * K[4] + J[17] * K[5]);
    a[1] += (J[12] * K[12] + J[13] * K[13] + J[14] * K[14]) + (J[15] * K[15] + J[16] * K[16] + J[17] * K[17]);
    a[35] += (J[24] * K[0] + J[25] * K[1] + J[26] * K[2]) + (J[27] * K[3] + J[28] * K[4] + J[29] * K[5]);
    a[36] += (J[24] * K[12] + J[25] * K[13] + J[26] * K[14]) + (J[27] * K[15] + J[28] * K[16] + J[29] * K[17]);
    a[2] += (J[24] * K[24] + J[25] * K[25] + J[26] * K[26]) + (J[27] * K[27] + J[28] * K[28] + J[29] * K[29]);
    a[3] += (J[36] * K[36] + J[37] * K[37] + J[38] * K[38]) + (J[39] * K[39] + J[40] * K[40] + J[41] * K[41]);
    a[43] += (J[48] * K[36] + J[49] * K[37] + J[50] * K[38]) + (J[51] * K[39] + J[52] * K[40] + J[53] * K[41]);
    a[4] += (J[48] * K[48] + J[49] * K[49] + J[50] * K[50]) + (J[51] * K[51] + J[52] * K[52] + J[53] * K[53]);
    a[47] += (J[60] * K[36] + J[61] * K[37] + J[62] * K[38]) + (J[63] * K[39] + J[64] * K[40] + J[65] * K[41]);
    a[48] += (J[60] * K[48] + J[61] * K[49] + J[62] * K[50]) + (J[63] * K[51] + J[64] * K[52] + J[65] * K[53]);
    a[5] += (J[60] * K[60] + J[61] * K[61] + J[62] * K[62]) + (J[63] * K[63] + J[64] * K[64] + J[65] * K[65]);
    a[82] += J[165] * K[129] + J[166] * K[130] + J[167] * K[131];
    a[83] += J[165] * K[141] + J[166] * K[142] + J[167] * K[143];
    a[84] += J[165] * K[153] + J[166] * K[154] + J[167] * K[155];
    a[13] += J[165] * K[165] + J[166] * K[166] + J[167] * K[167];
    a[85] += J[177] * K[129] + J[178] * K[130] + J[179] * K[131];
    a[86] += J[177] * K[141] + J[178] * K[142] + J[179] * K[143];
    a[87] += J[177] * K[153] + J[178] * K[154] + J[179] * K[155];
    a[88] += J[177] * K[165] + J[178] * K[166] + J[179] * K[167];
    a[14] += J[177] * K[177] + J[178] * K[178] + J[179] * K[179];
    a[148] += J[297] * K[165] + J[298] * K[166] + J[299] * K[167];
    a[149] += J[297] * K[177] + J[298] * K[178] + J[299] * K[179];
    a[157] += J[309] * K[165] + J[310] * K[166] + J[311] * K[167];
    a[158] += J[309] * K[177] + J[310] * K[178] + J[311] * K[179];
    a[167] += J[321] * K[165] + J[322] * K[166] + J[323] * K[167];
    a[168] += J[321] * K[177] + J[322] * K[178] + J[323] * K[179];
    a[178] += J[333] * K[165] + J[334] * K[166] + J[335] * K[167];
    a[179] += J[333] * K[177] + J[334] * K[178] + J[335] * K[179];
    a[190] += J[345] * K[165] + J[346] * K[166] + J[347] * K[167];
    a[191] += J[345] * K[177] + J[346] * K[178] + J[347] * K[179];
    a[138] += J[273] * K[225] + J[274] * K[226] + J[275] * K[227];
    a[139] += J[273] * K[237] + J[274] * K[238] + J[275] * K[239];
    a[140] += J[273] * K[249] + J[274] * K[250] + J[275] * K[251];
    a[22] += J[273] * K[273] + J[274] * K[274] + J[275] * K[275];
    a[141] += J[285] * K[225] + J[286] * K[226] + J[287] * K[227];
    a[142] += J[285] * K[237] + J[286] * K[238] + J[287] * K[239];
    a[143] += J[285] * K[249] + J[286] * K[250] + J[287] * K[251];
    a[144] += J[285] * K[273] + J[286] * K[274] + J[287] * K[275];
    a[23] += J[285] * K[285] + J[286] * K[286] + J[287] * K[287];
    a[207] += J[357] * K[273] + J[358] * K[274] + J[359] * K[275];
    a[208] += J[357] * K[285] + J[358] * K[286] + J[359] * K[287];
    a[221] += J[369] * K[273] + J[370] * K[274] + J[371] * K[275];
    a[222] += J[369] * K[285] + J[370] * K[286] + J[371] * K[287];
    a[236] += J[381] * K[273] + J[382] * K[274] + J[383] * K[275];
    a[237] += J[381] * K[285] + J[382] * K[286] + J[383] * K[287];
    a[252] += J[393] * K[273] + J[394] * K[274] + J[395] * K[275];
    a[253] += J[393] * K[285] + J[394] * K[286] + J[395] * K[287];
    a[269] += J[405] * K[273] + J[406] * K[274] + J[407] * K[275];
    a[270] += J[405] * K[285] + J[406] * K[286] + J[407] * K[287];
    a[82] += J[159] * K[123] + J[160] * K[124] + J[161] * K[125];
    a[83] += J[159] * K[135] + J[160] * K[136] + J[161] * K[137];
    a[84] += J[159] * K[147] + J[160] * K[148] + J[161] * K[149];
    a[13] += J[159] * K[159] + J[160] * K[160] + J[161] * K[161];
    a[85] += J[171] * K[123] + J[172] * K[124] + J[173] * K[125];
    a[86] += J[171] * K[135] + J[172] * K[136] + J[173] * K[137];
    a[87] += J[171] * K[147] + J[172] * K[148] + J[173] * K[149];
    a[88] += J[171] * K[159] + J[172] * K[160] + J[173] * K[161];
    a[14] += J[171] * K[171] + J[172] * K[172] + J[173] * K[173];
    a[138] += J[267] * K[219] + J[268] * K[220] + J[269] * K[221];
    a[139] += J[267] * K[231] + J[268] * K[232] + J[269] * K[233];
    a[140] += J[267] * K[243] + J[268] * K[244] + J[269] * K[245];
    a[22] += J[267] * K[267] + J[268] * K[268] + J[269] * K[269];
    a[141] += J[279] * K[219] + J[280] * K[220] + J[281] * K[221];
    a[142] += J[279] * K[231] + J[280] * K[232] + J[281] * K[233];
    a[143] += J[279] * K[243] + J[280] * K[244] + J[281] * K[245];
    a[144] += J[279] * K[267] + J[280] * K[268] + J[281] * K[269];
    a[23] += J[279] * K[279] + J[280] * K[280] + J[281] * K[281];
    a[49] += J[81] * K[9] + J[82] * K[10] + J[83] * K[11];
    a[50] += J[81] * K[21] + J[82] * K[22] + J[83] * K[23];
    a[51] += J[81] * K[33] + J[82] * K[34] + J[83] * K[35];
    a[52] += J[81] * K[45] + J[82] * K[46] + J[83] * K[47];
    a[53] += J[81] * K[57] + J[82] * K[58] + J[83] * K[59];
    a[54] += J[81] * K[69] + J[82] * K[70] + J[83] * K[71];
    a[6] += J[81] * K[81] + J[82] * K[82] + J[83] * K[83];
    a[55] += J[93] * K[9] + J[94] * K[10] + J[95] * K[11];
    a[56] += J[93] * K[21] + J[94] * K[22] + J[95] * K[23];
    a[57] += J[93] * K[33] + J[94] * K[34] + J[95] * K[35];
    a[58] += J[93] * K[45] + J[94] * K[46] + J[95] * K[47];
    a[59] += J[93] * K[57] + J[94] * K[58] + J[95] * K[59];
    a[60] += J[93] * K[69] + J[94] * K[70] + J[95] * K[71];
    a[61] += J[93] * K[81] + J[94] * K[82] + J[95] * K[83];
    a[7] += J[93] * K[93] + J[94] * K[94] + J[95] * K[95];
    a[62] += J[105] * K[9] + J[106] * K[10] + J[107] * K[11];
    a[63] += J[105] * K[21] + J[106] * K[22] + J[107] * K[23];
    a[64] += J[105] * K[33] + J[106] * K[34] + J[107] * K[35];
    a[65] += J[105] * K[45] + J[106] * K[46] + J[107] * K[47];
    a[66] += J[105] * K[57] + J[106] * K[58] + J[107] * K[59];
    a[67] += J[105] * K[69] + J[106] * K[70] + J[107] * K[71];
    a[68] += J[105] * K[81] + J[106] * K[82] + J[107] * K[83];
    a[69] += J[105] * K[93] + J[106] * K[94] + J[107] * K[95];
    a[8] += J[105] * K[105] + J[106] * K[106] + J[107] * K[107];
    a[70] += J[117] * K[9] + J[118] * K[10] + J[119] * K[11];
    a[71] += J[117] * K[21] + J[118] * K[22] + J[119] * K[23];
    a[72] += J[117] * K[33] + J[118] * K[34] + J[119] * K[35];
    a[73] += J[117] * K[45] + J[118] * K[46] + J[119] * K[47];
    a[74] += J[117] * K[57] + J[118] * K[58] + J[119] * K[59];
    a[75] += J[117] * K[69] + J[118] * K[70] + J[119] * K[71];
    a[76] += J[117] * K[81] + J[118] * K[82] + J[119] * K[83];
    a[77] += J[117] * K[93] + J[118] * K[94] + J[119] * K[95];
    a[78] += J[117] * K[105] + J[118] * K[106] + J[119] * K[107];
    a[9] += J[117] * K[117] + J[118] * K[118] + J[119] * K[119];
    a[95] += J[189] * K[81] + J[190] * K[82] + J[191] * K[83];
    a[96] += J[189] * K[93] + J[190] * K[94] + J[191] * K[95];
    a[97] += J[189] * K[105] + J[190] * K[106] + J[191] * K[107];
    a[98] += J[189] * K[117] + J[190] * K[118] + J[191] * K[119];
    a[105] += J[201] * K[81] + J[202] * K[82] + J[203] * K[83];
    a[106] += J[201] * K[93] + J[202] * K[94] + J[203] * K[95];
    a[107] += J[201] * K[105] + J[202] * K[106] + J[203] * K[107];
    a[108] += J[201] * K[117] + J[202] * K[118] + J[203] * K[119];
    a[116] += J[213] * K[81] + J[214] * K[82] + J[215] * K[83];
    a[117] += J[213] * K[93] + J[214] * K[94] + J[215] * K[95];
    a[118] += J[213] * K[105] + J[214] * K[106] + J[215] * K[107];
    a[119] += J[213] * K[117] + J[214] * K[118] + J[215] * K[119];
    a[131] += J[261] * K[81] + J[262] * K[82] + J[263] * K[83];
    a[132] += J[261] * K[93] + J[262] * K[94] + J[263] * K[95];
    a[133] += J[261] * K[105] + J[262] * K[106] + J[263] * K[107];
    a[134] += J[261] * K[117] + J[262] * K[118] + J[263] * K[119];
    a[49] += J[75] * K[3] + J[76] * K[4] + J[77] * K[5];
    a[50] += J[75] * K[15] + J[76] * K[16] + J[77] * K[17];
    a[51] += J[75] * K[27] + J[76] * K[28] + J[77] * K[29];
    a[6] += J[75] * K[75] + J[76] * K[76] + J[77] * K[77];
    a[55] += J[87] * K[3] + J[88] * K[4] + J[89] * K[5];
    a[56] += J[87] * K[15] + J[88] * K[16] + J[89] * K[17];
    a[57] += J[87] * K[27] + J[88] * K[28] + J[89] * K[29];
    a[61] += J[87] * K[75] + J[88] * K[76] + J[89] * K[77];
    a[7] += J[87] * K[87] + J[88] * K[88] + J[89] * K[89];
    a[65] += J[99] * K[39] + J[100] * K[40] + J[101] * K[41];
    a[66] += J[99] * K[51] + J[100] * K[52] + J[101] * K[53];
    a[67] += J[99] * K[63] + J[100] * K[64] + J[101] * K[65];
    a[8] += J[99] * K[99] + J[100] * K[100] + J[101] * K[101];
    a[73] += J[111] * K[39] + J[112] * K[40] + J[113] * K[41];
    a[74] += J[111] * K[51] + J[112] * K[52] + J[113] * K[53];
    a[75] += J[111] * K[63] + J[112] * K[64] + J[113] * K[65];
    a[78] += J[111] * K[99] + J[112] * K[100] + J[113] * K[101];
    a[9] += J[111] * K[111] + J[112] * K[112] + J[113] * K[113];
}

static void mb_m2_f(MbSys *s) {
    mbreal *a = s->a, *ld = s->a + 34, *l = s->lv, *id = s->id, *y = s->lam;
    const mbreal *b = s->rhs;
    mbreal d;
    d = a[0];
    id[0] = 1 / d;
    l[0] = ld[0] * id[0];
    l[1] = ld[1] * id[0];
    l[3] = ld[3] * id[0];
    l[6] = ld[6] * id[0];
    l[10] = ld[10] * id[0];
    l[15] = ld[15] * id[0];
    l[21] = ld[21] * id[0];
    l[28] = ld[28] * id[0];
    l[36] = ld[36] * id[0];
    l[55] = ld[55] * id[0];
    l[65] = ld[65] * id[0];
    l[76] = ld[76] * id[0];
    l[91] = ld[91] * id[0];
    d = a[1] - l[0] * ld[0];
    id[1] = 1 / d;
    ld[2] = ld[2] - l[1] * ld[0];
    l[2] = ld[2] * id[1];
    ld[4] = ld[4] - l[3] * ld[0];
    l[4] = ld[4] * id[1];
    ld[7] = ld[7] - l[6] * ld[0];
    l[7] = ld[7] * id[1];
    ld[11] = ld[11] - l[10] * ld[0];
    l[11] = ld[11] * id[1];
    ld[16] = ld[16] - l[15] * ld[0];
    l[16] = ld[16] * id[1];
    ld[22] = ld[22] - l[21] * ld[0];
    l[22] = ld[22] * id[1];
    ld[29] = ld[29] - l[28] * ld[0];
    l[29] = ld[29] * id[1];
    ld[37] = ld[37] - l[36] * ld[0];
    l[37] = ld[37] * id[1];
    ld[56] = ld[56] - l[55] * ld[0];
    l[56] = ld[56] * id[1];
    ld[66] = ld[66] - l[65] * ld[0];
    l[66] = ld[66] * id[1];
    ld[77] = ld[77] - l[76] * ld[0];
    l[77] = ld[77] * id[1];
    ld[92] = ld[92] - l[91] * ld[0];
    l[92] = ld[92] * id[1];
    d = a[2] - l[1] * ld[1] - l[2] * ld[2];
    id[2] = 1 / d;
    ld[5] = ld[5] - l[3] * ld[1] - l[4] * ld[2];
    l[5] = ld[5] * id[2];
    ld[8] = ld[8] - l[6] * ld[1] - l[7] * ld[2];
    l[8] = ld[8] * id[2];
    ld[12] = ld[12] - l[10] * ld[1] - l[11] * ld[2];
    l[12] = ld[12] * id[2];
    ld[17] = ld[17] - l[15] * ld[1] - l[16] * ld[2];
    l[17] = ld[17] * id[2];
    ld[23] = ld[23] - l[21] * ld[1] - l[22] * ld[2];
    l[23] = ld[23] * id[2];
    ld[30] = ld[30] - l[28] * ld[1] - l[29] * ld[2];
    l[30] = ld[30] * id[2];
    ld[38] = ld[38] - l[36] * ld[1] - l[37] * ld[2];
    l[38] = ld[38] * id[2];
    ld[57] = ld[57] - l[55] * ld[1] - l[56] * ld[2];
    l[57] = ld[57] * id[2];
    ld[67] = ld[67] - l[65] * ld[1] - l[66] * ld[2];
    l[67] = ld[67] * id[2];
    ld[78] = ld[78] - l[76] * ld[1] - l[77] * ld[2];
    l[78] = ld[78] * id[2];
    ld[93] = ld[93] - l[91] * ld[1] - l[92] * ld[2];
    l[93] = ld[93] * id[2];
    d = a[3] - l[3] * ld[3] - l[4] * ld[4] - l[5] * ld[5];
    id[3] = 1 / d;
    ld[9] = ld[9] - l[6] * ld[3] - l[7] * ld[4] - l[8] * ld[5];
    l[9] = ld[9] * id[3];
    ld[13] = ld[13] - l[10] * ld[3] - l[11] * ld[4] - l[12] * ld[5];
    l[13] = ld[13] * id[3];
    ld[18] = ld[18] - l[15] * ld[3] - l[16] * ld[4] - l[17] * ld[5];
    l[18] = ld[18] * id[3];
    ld[24] = ld[24] - l[21] * ld[3] - l[22] * ld[4] - l[23] * ld[5];
    l[24] = ld[24] * id[3];
    ld[31] = ld[31] - l[28] * ld[3] - l[29] * ld[4] - l[30] * ld[5];
    l[31] = ld[31] * id[3];
    ld[39] = ld[39] - l[36] * ld[3] - l[37] * ld[4] - l[38] * ld[5];
    l[39] = ld[39] * id[3];
    ld[58] = ld[58] - l[55] * ld[3] - l[56] * ld[4] - l[57] * ld[5];
    l[58] = ld[58] * id[3];
    ld[68] = ld[68] - l[65] * ld[3] - l[66] * ld[4] - l[67] * ld[5];
    l[68] = ld[68] * id[3];
    ld[79] = ld[79] - l[76] * ld[3] - l[77] * ld[4] - l[78] * ld[5];
    l[79] = ld[79] * id[3];
    ld[94] = ld[94] - l[91] * ld[3] - l[92] * ld[4] - l[93] * ld[5];
    l[94] = ld[94] * id[3];
    d = a[4] - l[6] * ld[6] - l[7] * ld[7] - l[8] * ld[8] - l[9] * ld[9];
    id[4] = 1 / d;
    ld[14] = ld[14] - l[10] * ld[6] - l[11] * ld[7] - l[12] * ld[8] - l[13] * ld[9];
    l[14] = ld[14] * id[4];
    ld[19] = ld[19] - l[15] * ld[6] - l[16] * ld[7] - l[17] * ld[8] - l[18] * ld[9];
    l[19] = ld[19] * id[4];
    ld[25] = ld[25] - l[21] * ld[6] - l[22] * ld[7] - l[23] * ld[8] - l[24] * ld[9];
    l[25] = ld[25] * id[4];
    ld[32] = ld[32] - l[28] * ld[6] - l[29] * ld[7] - l[30] * ld[8] - l[31] * ld[9];
    l[32] = ld[32] * id[4];
    ld[40] = ld[40] - l[36] * ld[6] - l[37] * ld[7] - l[38] * ld[8] - l[39] * ld[9];
    l[40] = ld[40] * id[4];
    ld[59] = ld[59] - l[55] * ld[6] - l[56] * ld[7] - l[57] * ld[8] - l[58] * ld[9];
    l[59] = ld[59] * id[4];
    ld[69] = ld[69] - l[65] * ld[6] - l[66] * ld[7] - l[67] * ld[8] - l[68] * ld[9];
    l[69] = ld[69] * id[4];
    ld[80] = ld[80] - l[76] * ld[6] - l[77] * ld[7] - l[78] * ld[8] - l[79] * ld[9];
    l[80] = ld[80] * id[4];
    ld[95] = ld[95] - l[91] * ld[6] - l[92] * ld[7] - l[93] * ld[8] - l[94] * ld[9];
    l[95] = ld[95] * id[4];
    d = a[5] - l[10] * ld[10] - l[11] * ld[11] - l[12] * ld[12] - l[13] * ld[13] - l[14] * ld[14];
    id[5] = 1 / d;
    ld[20] = ld[20] - l[15] * ld[10] - l[16] * ld[11] - l[17] * ld[12] - l[18] * ld[13] - l[19] * ld[14];
    l[20] = ld[20] * id[5];
    ld[26] = ld[26] - l[21] * ld[10] - l[22] * ld[11] - l[23] * ld[12] - l[24] * ld[13] - l[25] * ld[14];
    l[26] = ld[26] * id[5];
    ld[33] = ld[33] - l[28] * ld[10] - l[29] * ld[11] - l[30] * ld[12] - l[31] * ld[13] - l[32] * ld[14];
    l[33] = ld[33] * id[5];
    ld[41] = ld[41] - l[36] * ld[10] - l[37] * ld[11] - l[38] * ld[12] - l[39] * ld[13] - l[40] * ld[14];
    l[41] = ld[41] * id[5];
    ld[60] = ld[60] - l[55] * ld[10] - l[56] * ld[11] - l[57] * ld[12] - l[58] * ld[13] - l[59] * ld[14];
    l[60] = ld[60] * id[5];
    ld[70] = ld[70] - l[65] * ld[10] - l[66] * ld[11] - l[67] * ld[12] - l[68] * ld[13] - l[69] * ld[14];
    l[70] = ld[70] * id[5];
    ld[81] = ld[81] - l[76] * ld[10] - l[77] * ld[11] - l[78] * ld[12] - l[79] * ld[13] - l[80] * ld[14];
    l[81] = ld[81] * id[5];
    ld[96] = ld[96] - l[91] * ld[10] - l[92] * ld[11] - l[93] * ld[12] - l[94] * ld[13] - l[95] * ld[14];
    l[96] = ld[96] * id[5];
    d = a[6] - l[15] * ld[15] - l[16] * ld[16] - l[17] * ld[17] - l[18] * ld[18] - l[19] * ld[19] - l[20] * ld[20];
    id[6] = 1 / d;
    ld[27] = ld[27] - l[21] * ld[15] - l[22] * ld[16] - l[23] * ld[17] - l[24] * ld[18] - l[25] * ld[19] - l[26] * ld[20];
    l[27] = ld[27] * id[6];
    ld[34] = ld[34] - l[28] * ld[15] - l[29] * ld[16] - l[30] * ld[17] - l[31] * ld[18] - l[32] * ld[19] - l[33] * ld[20];
    l[34] = ld[34] * id[6];
    ld[42] = ld[42] - l[36] * ld[15] - l[37] * ld[16] - l[38] * ld[17] - l[39] * ld[18] - l[40] * ld[19] - l[41] * ld[20];
    l[42] = ld[42] * id[6];
    ld[61] = ld[61] - l[55] * ld[15] - l[56] * ld[16] - l[57] * ld[17] - l[58] * ld[18] - l[59] * ld[19] - l[60] * ld[20];
    l[61] = ld[61] * id[6];
    ld[71] = ld[71] - l[65] * ld[15] - l[66] * ld[16] - l[67] * ld[17] - l[68] * ld[18] - l[69] * ld[19] - l[70] * ld[20];
    l[71] = ld[71] * id[6];
    ld[82] = ld[82] - l[76] * ld[15] - l[77] * ld[16] - l[78] * ld[17] - l[79] * ld[18] - l[80] * ld[19] - l[81] * ld[20];
    l[82] = ld[82] * id[6];
    ld[97] = ld[97] - l[91] * ld[15] - l[92] * ld[16] - l[93] * ld[17] - l[94] * ld[18] - l[95] * ld[19] - l[96] * ld[20];
    l[97] = ld[97] * id[6];
    d = a[7] - l[21] * ld[21] - l[22] * ld[22] - l[23] * ld[23] - l[24] * ld[24] - l[25] * ld[25] - l[26] * ld[26] - l[27] * ld[27];
    id[7] = 1 / d;
    ld[35] = ld[35] - l[28] * ld[21] - l[29] * ld[22] - l[30] * ld[23] - l[31] * ld[24] - l[32] * ld[25] - l[33] * ld[26] - l[34] * ld[27];
    l[35] = ld[35] * id[7];
    ld[43] = ld[43] - l[36] * ld[21] - l[37] * ld[22] - l[38] * ld[23] - l[39] * ld[24] - l[40] * ld[25] - l[41] * ld[26] - l[42] * ld[27];
    l[43] = ld[43] * id[7];
    ld[62] = ld[62] - l[55] * ld[21] - l[56] * ld[22] - l[57] * ld[23] - l[58] * ld[24] - l[59] * ld[25] - l[60] * ld[26] - l[61] * ld[27];
    l[62] = ld[62] * id[7];
    ld[72] = ld[72] - l[65] * ld[21] - l[66] * ld[22] - l[67] * ld[23] - l[68] * ld[24] - l[69] * ld[25] - l[70] * ld[26] - l[71] * ld[27];
    l[72] = ld[72] * id[7];
    ld[83] = ld[83] - l[76] * ld[21] - l[77] * ld[22] - l[78] * ld[23] - l[79] * ld[24] - l[80] * ld[25] - l[81] * ld[26] - l[82] * ld[27];
    l[83] = ld[83] * id[7];
    ld[98] = ld[98] - l[91] * ld[21] - l[92] * ld[22] - l[93] * ld[23] - l[94] * ld[24] - l[95] * ld[25] - l[96] * ld[26] - l[97] * ld[27];
    l[98] = ld[98] * id[7];
    d = a[8] - l[28] * ld[28] - l[29] * ld[29] - l[30] * ld[30] - l[31] * ld[31] - l[32] * ld[32] - l[33] * ld[33] - l[34] * ld[34] - l[35] * ld[35];
    id[8] = 1 / d;
    ld[44] = ld[44] - l[36] * ld[28] - l[37] * ld[29] - l[38] * ld[30] - l[39] * ld[31] - l[40] * ld[32] - l[41] * ld[33] - l[42] * ld[34] - l[43] * ld[35];
    l[44] = ld[44] * id[8];
    ld[63] = ld[63] - l[55] * ld[28] - l[56] * ld[29] - l[57] * ld[30] - l[58] * ld[31] - l[59] * ld[32] - l[60] * ld[33] - l[61] * ld[34] - l[62] * ld[35];
    l[63] = ld[63] * id[8];
    ld[73] = ld[73] - l[65] * ld[28] - l[66] * ld[29] - l[67] * ld[30] - l[68] * ld[31] - l[69] * ld[32] - l[70] * ld[33] - l[71] * ld[34] - l[72] * ld[35];
    l[73] = ld[73] * id[8];
    ld[84] = ld[84] - l[76] * ld[28] - l[77] * ld[29] - l[78] * ld[30] - l[79] * ld[31] - l[80] * ld[32] - l[81] * ld[33] - l[82] * ld[34] - l[83] * ld[35];
    l[84] = ld[84] * id[8];
    ld[99] = ld[99] - l[91] * ld[28] - l[92] * ld[29] - l[93] * ld[30] - l[94] * ld[31] - l[95] * ld[32] - l[96] * ld[33] - l[97] * ld[34] - l[98] * ld[35];
    l[99] = ld[99] * id[8];
    d = a[9] - l[36] * ld[36] - l[37] * ld[37] - l[38] * ld[38] - l[39] * ld[39] - l[40] * ld[40] - l[41] * ld[41] - l[42] * ld[42] - l[43] * ld[43] - l[44] * ld[44];
    id[9] = 1 / d;
    ld[64] = ld[64] - l[55] * ld[36] - l[56] * ld[37] - l[57] * ld[38] - l[58] * ld[39] - l[59] * ld[40] - l[60] * ld[41] - l[61] * ld[42] - l[62] * ld[43] - l[63] * ld[44];
    l[64] = ld[64] * id[9];
    ld[74] = ld[74] - l[65] * ld[36] - l[66] * ld[37] - l[67] * ld[38] - l[68] * ld[39] - l[69] * ld[40] - l[70] * ld[41] - l[71] * ld[42] - l[72] * ld[43] - l[73] * ld[44];
    l[74] = ld[74] * id[9];
    ld[85] = ld[85] - l[76] * ld[36] - l[77] * ld[37] - l[78] * ld[38] - l[79] * ld[39] - l[80] * ld[40] - l[81] * ld[41] - l[82] * ld[42] - l[83] * ld[43] - l[84] * ld[44];
    l[85] = ld[85] * id[9];
    ld[100] = ld[100] - l[91] * ld[36] - l[92] * ld[37] - l[93] * ld[38] - l[94] * ld[39] - l[95] * ld[40] - l[96] * ld[41] - l[97] * ld[42] - l[98] * ld[43] - l[99] * ld[44];
    l[100] = ld[100] * id[9];
    d = a[10];
    id[10] = 1 / d;
    l[45] = ld[45] * id[10];
    l[46] = ld[46] * id[10];
    l[48] = ld[48] * id[10];
    l[51] = ld[51] * id[10];
    l[111] = ld[111] * id[10];
    l[120] = ld[120] * id[10];
    l[130] = ld[130] * id[10];
    l[141] = ld[141] * id[10];
    l[153] = ld[153] * id[10];
    d = a[11] - l[45] * ld[45];
    id[11] = 1 / d;
    ld[47] = ld[47] - l[46] * ld[45];
    l[47] = ld[47] * id[11];
    ld[49] = ld[49] - l[48] * ld[45];
    l[49] = ld[49] * id[11];
    ld[52] = ld[52] - l[51] * ld[45];
    l[52] = ld[52] * id[11];
    ld[112] = ld[112] - l[111] * ld[45];
    l[112] = ld[112] * id[11];
    ld[121] = ld[121] - l[120] * ld[45];
    l[121] = ld[121] * id[11];
    ld[131] = ld[131] - l[130] * ld[45];
    l[131] = ld[131] * id[11];
    ld[142] = ld[142] - l[141] * ld[45];
    l[142] = ld[142] * id[11];
    ld[154] = ld[154] - l[153] * ld[45];
    l[154] = ld[154] * id[11];
    d = a[12] - l[46] * ld[46] - l[47] * ld[47];
    id[12] = 1 / d;
    ld[50] = ld[50] - l[48] * ld[46] - l[49] * ld[47];
    l[50] = ld[50] * id[12];
    ld[53] = ld[53] - l[51] * ld[46] - l[52] * ld[47];
    l[53] = ld[53] * id[12];
    ld[113] = ld[113] - l[111] * ld[46] - l[112] * ld[47];
    l[113] = ld[113] * id[12];
    ld[122] = ld[122] - l[120] * ld[46] - l[121] * ld[47];
    l[122] = ld[122] * id[12];
    ld[132] = ld[132] - l[130] * ld[46] - l[131] * ld[47];
    l[132] = ld[132] * id[12];
    ld[143] = ld[143] - l[141] * ld[46] - l[142] * ld[47];
    l[143] = ld[143] * id[12];
    ld[155] = ld[155] - l[153] * ld[46] - l[154] * ld[47];
    l[155] = ld[155] * id[12];
    d = a[13] - l[48] * ld[48] - l[49] * ld[49] - l[50] * ld[50];
    id[13] = 1 / d;
    ld[54] = ld[54] - l[51] * ld[48] - l[52] * ld[49] - l[53] * ld[50];
    l[54] = ld[54] * id[13];
    ld[114] = ld[114] - l[111] * ld[48] - l[112] * ld[49] - l[113] * ld[50];
    l[114] = ld[114] * id[13];
    ld[123] = ld[123] - l[120] * ld[48] - l[121] * ld[49] - l[122] * ld[50];
    l[123] = ld[123] * id[13];
    ld[133] = ld[133] - l[130] * ld[48] - l[131] * ld[49] - l[132] * ld[50];
    l[133] = ld[133] * id[13];
    ld[144] = ld[144] - l[141] * ld[48] - l[142] * ld[49] - l[143] * ld[50];
    l[144] = ld[144] * id[13];
    ld[156] = ld[156] - l[153] * ld[48] - l[154] * ld[49] - l[155] * ld[50];
    l[156] = ld[156] * id[13];
    d = a[14] - l[51] * ld[51] - l[52] * ld[52] - l[53] * ld[53] - l[54] * ld[54];
    id[14] = 1 / d;
    ld[115] = ld[115] - l[111] * ld[51] - l[112] * ld[52] - l[113] * ld[53] - l[114] * ld[54];
    l[115] = ld[115] * id[14];
    ld[124] = ld[124] - l[120] * ld[51] - l[121] * ld[52] - l[122] * ld[53] - l[123] * ld[54];
    l[124] = ld[124] * id[14];
    ld[134] = ld[134] - l[130] * ld[51] - l[131] * ld[52] - l[132] * ld[53] - l[133] * ld[54];
    l[134] = ld[134] * id[14];
    ld[145] = ld[145] - l[141] * ld[51] - l[142] * ld[52] - l[143] * ld[53] - l[144] * ld[54];
    l[145] = ld[145] * id[14];
    ld[157] = ld[157] - l[153] * ld[51] - l[154] * ld[52] - l[155] * ld[53] - l[156] * ld[54];
    l[157] = ld[157] * id[14];
    d = a[15] - l[55] * ld[55] - l[56] * ld[56] - l[57] * ld[57] - l[58] * ld[58] - l[59] * ld[59] - l[60] * ld[60] - l[61] * ld[61] - l[62] * ld[62] - l[63] * ld[63] - l[64] * ld[64];
    id[15] = 1 / d;
    ld[75] = ld[75] - l[65] * ld[55] - l[66] * ld[56] - l[67] * ld[57] - l[68] * ld[58] - l[69] * ld[59] - l[70] * ld[60] - l[71] * ld[61] - l[72] * ld[62] - l[73] * ld[63] - l[74] * ld[64];
    l[75] = ld[75] * id[15];
    ld[86] = ld[86] - l[76] * ld[55] - l[77] * ld[56] - l[78] * ld[57] - l[79] * ld[58] - l[80] * ld[59] - l[81] * ld[60] - l[82] * ld[61] - l[83] * ld[62] - l[84] * ld[63] - l[85] * ld[64];
    l[86] = ld[86] * id[15];
    ld[101] = ld[101] - l[91] * ld[55] - l[92] * ld[56] - l[93] * ld[57] - l[94] * ld[58] - l[95] * ld[59] - l[96] * ld[60] - l[97] * ld[61] - l[98] * ld[62] - l[99] * ld[63] - l[100] * ld[64];
    l[101] = ld[101] * id[15];
    l[116] = ld[116] * id[15];
    l[125] = ld[125] * id[15];
    l[135] = ld[135] * id[15];
    l[146] = ld[146] * id[15];
    l[158] = ld[158] * id[15];
    l[166] = ld[166] * id[15];
    l[180] = ld[180] * id[15];
    l[195] = ld[195] * id[15];
    l[211] = ld[211] * id[15];
    l[228] = ld[228] * id[15];
    d = a[16] - l[65] * ld[65] - l[66] * ld[66] - l[67] * ld[67] - l[68] * ld[68] - l[69] * ld[69] - l[70] * ld[70] - l[71] * ld[71] - l[72] * ld[72] - l[73] * ld[73] - l[74] * ld[74] - l[75] * ld[75];
    id[16] = 1 / d;
    ld[87] = ld[87] - l[76] * ld[65] - l[77] * ld[66] - l[78] * ld[67] - l[79] * ld[68] - l[80] * ld[69] - l[81] * ld[70] - l[82] * ld[71] - l[83] * ld[72] - l[84] * ld[73] - l[85] * ld[74] - l[86] * ld[75];
    l[87] = ld[87] * id[16];
    ld[102] = ld[102] - l[91] * ld[65] - l[92] * ld[66] - l[93] * ld[67] - l[94] * ld[68] - l[95] * ld[69] - l[96] * ld[70] - l[97] * ld[71] - l[98] * ld[72] - l[99] * ld[73] - l[100] * ld[74] - l[101] * ld[75];
    l[102] = ld[102] * id[16];
    ld[117] = ld[117] - l[116] * ld[75];
    l[117] = ld[117] * id[16];
    ld[126] = ld[126] - l[125] * ld[75];
    l[126] = ld[126] * id[16];
    ld[136] = ld[136] - l[135] * ld[75];
    l[136] = ld[136] * id[16];
    ld[147] = ld[147] - l[146] * ld[75];
    l[147] = ld[147] * id[16];
    ld[159] = ld[159] - l[158] * ld[75];
    l[159] = ld[159] * id[16];
    ld[167] = ld[167] - l[166] * ld[75];
    l[167] = ld[167] * id[16];
    ld[181] = ld[181] - l[180] * ld[75];
    l[181] = ld[181] * id[16];
    ld[196] = ld[196] - l[195] * ld[75];
    l[196] = ld[196] * id[16];
    ld[212] = ld[212] - l[211] * ld[75];
    l[212] = ld[212] * id[16];
    ld[229] = ld[229] - l[228] * ld[75];
    l[229] = ld[229] * id[16];
    d = a[17] - l[76] * ld[76] - l[77] * ld[77] - l[78] * ld[78] - l[79] * ld[79] - l[80] * ld[80] - l[81] * ld[81] - l[82] * ld[82] - l[83] * ld[83] - l[84] * ld[84] - l[85] * ld[85] - l[86] * ld[86] - l[87] * ld[87];
    id[17] = 1 / d;
    ld[103] = ld[103] - l[91] * ld[76] - l[92] * ld[77] - l[93] * ld[78] - l[94] * ld[79] - l[95] * ld[80] - l[96] * ld[81] - l[97] * ld[82] - l[98] * ld[83] - l[99] * ld[84] - l[100] * ld[85] - l[101] * ld[86] - l[102] * ld[87];
    l[103] = ld[103] * id[17];
    ld[118] = ld[118] - l[116] * ld[86] - l[117] * ld[87];
    l[118] = ld[118] * id[17];
    ld[127] = ld[127] - l[125] * ld[86] - l[126] * ld[87];
    l[127] = ld[127] * id[17];
    ld[137] = ld[137] - l[135] * ld[86] - l[136] * ld[87];
    l[137] = ld[137] * id[17];
    ld[148] = ld[148] - l[146] * ld[86] - l[147] * ld[87];
    l[148] = ld[148] * id[17];
    ld[160] = ld[160] - l[158] * ld[86] - l[159] * ld[87];
    l[160] = ld[160] * id[17];
    ld[168] = ld[168] - l[166] * ld[86] - l[167] * ld[87];
    l[168] = ld[168] * id[17];
    ld[182] = ld[182] - l[180] * ld[86] - l[181] * ld[87];
    l[182] = ld[182] * id[17];
    ld[197] = ld[197] - l[195] * ld[86] - l[196] * ld[87];
    l[197] = ld[197] * id[17];
    ld[213] = ld[213] - l[211] * ld[86] - l[212] * ld[87];
    l[213] = ld[213] * id[17];
    ld[230] = ld[230] - l[228] * ld[86] - l[229] * ld[87];
    l[230] = ld[230] * id[17];
    d = a[18];
    id[18] = 1 / d;
    l[88] = ld[88] * id[18];
    l[89] = ld[89] * id[18];
    l[104] = ld[104] * id[18];
    l[107] = ld[107] * id[18];
    l[169] = ld[169] * id[18];
    l[183] = ld[183] * id[18];
    l[198] = ld[198] * id[18];
    l[214] = ld[214] * id[18];
    l[231] = ld[231] * id[18];
    d = a[19] - l[88] * ld[88];
    id[19] = 1 / d;
    ld[90] = ld[90] - l[89] * ld[88];
    l[90] = ld[90] * id[19];
    ld[105] = ld[105] - l[104] * ld[88];
    l[105] = ld[105] * id[19];
    ld[108] = ld[108] - l[107] * ld[88];
    l[108] = ld[108] * id[19];
    ld[170] = ld[170] - l[169] * ld[88];
    l[170] = ld[170] * id[19];
    ld[184] = ld[184] - l[183] * ld[88];
    l[184] = ld[184] * id[19];
    ld[199] = ld[199] - l[198] * ld[88];
    l[199] = ld[199] * id[19];
    ld[215] = ld[215] - l[214] * ld[88];
    l[215] = ld[215] * id[19];
    ld[232] = ld[232] - l[231] * ld[88];
    l[232] = ld[232] * id[19];
    d = a[20] - l[89] * ld[89] - l[90] * ld[90];
    id[20] = 1 / d;
    ld[106] = ld[106] - l[104] * ld[89] - l[105] * ld[90];
    l[106] = ld[106] * id[20];
    ld[109] = ld[109] - l[107] * ld[89] - l[108] * ld[90];
    l[109] = ld[109] * id[20];
    ld[171] = ld[171] - l[169] * ld[89] - l[170] * ld[90];
    l[171] = ld[171] * id[20];
    ld[185] = ld[185] - l[183] * ld[89] - l[184] * ld[90];
    l[185] = ld[185] * id[20];
    ld[200] = ld[200] - l[198] * ld[89] - l[199] * ld[90];
    l[200] = ld[200] * id[20];
    ld[216] = ld[216] - l[214] * ld[89] - l[215] * ld[90];
    l[216] = ld[216] * id[20];
    ld[233] = ld[233] - l[231] * ld[89] - l[232] * ld[90];
    l[233] = ld[233] * id[20];
    d = a[21] - l[91] * ld[91] - l[92] * ld[92] - l[93] * ld[93] - l[94] * ld[94] - l[95] * ld[95] - l[96] * ld[96] - l[97] * ld[97] - l[98] * ld[98] - l[99] * ld[99] - l[100] * ld[100] - l[101] * ld[101] - l[102] * ld[102] - l[103] * ld[103];
    id[21] = 1 / d;
    ld[119] = ld[119] - l[116] * ld[101] - l[117] * ld[102] - l[118] * ld[103];
    l[119] = ld[119] * id[21];
    ld[128] = ld[128] - l[125] * ld[101] - l[126] * ld[102] - l[127] * ld[103];
    l[128] = ld[128] * id[21];
    ld[138] = ld[138] - l[135] * ld[101] - l[136] * ld[102] - l[137] * ld[103];
    l[138] = ld[138] * id[21];
    ld[149] = ld[149] - l[146] * ld[101] - l[147] * ld[102] - l[148] * ld[103];
    l[149] = ld[149] * id[21];
    ld[161] = ld[161] - l[158] * ld[101] - l[159] * ld[102] - l[160] * ld[103];
    l[161] = ld[161] * id[21];
    ld[172] = ld[172] - l[166] * ld[101] - l[167] * ld[102] - l[168] * ld[103];
    l[172] = ld[172] * id[21];
    ld[186] = ld[186] - l[180] * ld[101] - l[181] * ld[102] - l[182] * ld[103];
    l[186] = ld[186] * id[21];
    ld[201] = ld[201] - l[195] * ld[101] - l[196] * ld[102] - l[197] * ld[103];
    l[201] = ld[201] * id[21];
    ld[217] = ld[217] - l[211] * ld[101] - l[212] * ld[102] - l[213] * ld[103];
    l[217] = ld[217] * id[21];
    ld[234] = ld[234] - l[228] * ld[101] - l[229] * ld[102] - l[230] * ld[103];
    l[234] = ld[234] * id[21];
    d = a[22] - l[104] * ld[104] - l[105] * ld[105] - l[106] * ld[106];
    id[22] = 1 / d;
    ld[110] = ld[110] - l[107] * ld[104] - l[108] * ld[105] - l[109] * ld[106];
    l[110] = ld[110] * id[22];
    ld[173] = ld[173] - l[169] * ld[104] - l[170] * ld[105] - l[171] * ld[106];
    l[173] = ld[173] * id[22];
    ld[187] = ld[187] - l[183] * ld[104] - l[184] * ld[105] - l[185] * ld[106];
    l[187] = ld[187] * id[22];
    ld[202] = ld[202] - l[198] * ld[104] - l[199] * ld[105] - l[200] * ld[106];
    l[202] = ld[202] * id[22];
    ld[218] = ld[218] - l[214] * ld[104] - l[215] * ld[105] - l[216] * ld[106];
    l[218] = ld[218] * id[22];
    ld[235] = ld[235] - l[231] * ld[104] - l[232] * ld[105] - l[233] * ld[106];
    l[235] = ld[235] * id[22];
    d = a[23] - l[107] * ld[107] - l[108] * ld[108] - l[109] * ld[109] - l[110] * ld[110];
    id[23] = 1 / d;
    ld[174] = ld[174] - l[169] * ld[107] - l[170] * ld[108] - l[171] * ld[109] - l[173] * ld[110];
    l[174] = ld[174] * id[23];
    ld[188] = ld[188] - l[183] * ld[107] - l[184] * ld[108] - l[185] * ld[109] - l[187] * ld[110];
    l[188] = ld[188] * id[23];
    ld[203] = ld[203] - l[198] * ld[107] - l[199] * ld[108] - l[200] * ld[109] - l[202] * ld[110];
    l[203] = ld[203] * id[23];
    ld[219] = ld[219] - l[214] * ld[107] - l[215] * ld[108] - l[216] * ld[109] - l[218] * ld[110];
    l[219] = ld[219] * id[23];
    ld[236] = ld[236] - l[231] * ld[107] - l[232] * ld[108] - l[233] * ld[109] - l[235] * ld[110];
    l[236] = ld[236] * id[23];
    d = a[24] - l[111] * ld[111] - l[112] * ld[112] - l[113] * ld[113] - l[114] * ld[114] - l[115] * ld[115] - l[116] * ld[116] - l[117] * ld[117] - l[118] * ld[118] - l[119] * ld[119];
    id[24] = 1 / d;
    ld[129] = ld[129] - l[120] * ld[111] - l[121] * ld[112] - l[122] * ld[113] - l[123] * ld[114] - l[124] * ld[115] - l[125] * ld[116] - l[126] * ld[117] - l[127] * ld[118] - l[128] * ld[119];
    l[129] = ld[129] * id[24];
    ld[139] = ld[139] - l[130] * ld[111] - l[131] * ld[112] - l[132] * ld[113] - l[133] * ld[114] - l[134] * ld[115] - l[135] * ld[116] - l[136] * ld[117] - l[137] * ld[118] - l[138] * ld[119];
    l[139] = ld[139] * id[24];
    ld[150] = ld[150] - l[141] * ld[111] - l[142] * ld[112] - l[143] * ld[113] - l[144] * ld[114] - l[145] * ld[115] - l[146] * ld[116] - l[147] * ld[117] - l[148] * ld[118] - l[149] * ld[119];
    l[150] = ld[150] * id[24];
    ld[162] = ld[162] - l[153] * ld[111] - l[154] * ld[112] - l[155] * ld[113] - l[156] * ld[114] - l[157] * ld[115] - l[158] * ld[116] - l[159] * ld[117] - l[160] * ld[118] - l[161] * ld[119];
    l[162] = ld[162] * id[24];
    ld[175] = ld[175] - l[166] * ld[116] - l[167] * ld[117] - l[168] * ld[118] - l[172] * ld[119];
    l[175] = ld[175] * id[24];
    ld[189] = ld[189] - l[180] * ld[116] - l[181] * ld[117] - l[182] * ld[118] - l[186] * ld[119];
    l[189] = ld[189] * id[24];
    ld[204] = ld[204] - l[195] * ld[116] - l[196] * ld[117] - l[197] * ld[118] - l[201] * ld[119];
    l[204] = ld[204] * id[24];
    ld[220] = ld[220] - l[211] * ld[116] - l[212] * ld[117] - l[213] * ld[118] - l[217] * ld[119];
    l[220] = ld[220] * id[24];
    ld[237] = ld[237] - l[228] * ld[116] - l[229] * ld[117] - l[230] * ld[118] - l[234] * ld[119];
    l[237] = ld[237] * id[24];
    d = a[25] - l[120] * ld[120] - l[121] * ld[121] - l[122] * ld[122] - l[123] * ld[123] - l[124] * ld[124] - l[125] * ld[125] - l[126] * ld[126] - l[127] * ld[127] - l[128] * ld[128] - l[129] * ld[129];
    id[25] = 1 / d;
    ld[140] = ld[140] - l[130] * ld[120] - l[131] * ld[121] - l[132] * ld[122] - l[133] * ld[123] - l[134] * ld[124] - l[135] * ld[125] - l[136] * ld[126] - l[137] * ld[127] - l[138] * ld[128] - l[139] * ld[129];
    l[140] = ld[140] * id[25];
    ld[151] = ld[151] - l[141] * ld[120] - l[142] * ld[121] - l[143] * ld[122] - l[144] * ld[123] - l[145] * ld[124] - l[146] * ld[125] - l[147] * ld[126] - l[148] * ld[127] - l[149] * ld[128] - l[150] * ld[129];
    l[151] = ld[151] * id[25];
    ld[163] = ld[163] - l[153] * ld[120] - l[154] * ld[121] - l[155] * ld[122] - l[156] * ld[123] - l[157] * ld[124] - l[158] * ld[125] - l[159] * ld[126] - l[160] * ld[127] - l[161] * ld[128] - l[162] * ld[129];
    l[163] = ld[163] * id[25];
    ld[176] = ld[176] - l[166] * ld[125] - l[167] * ld[126] - l[168] * ld[127] - l[172] * ld[128] - l[175] * ld[129];
    l[176] = ld[176] * id[25];
    ld[190] = ld[190] - l[180] * ld[125] - l[181] * ld[126] - l[182] * ld[127] - l[186] * ld[128] - l[189] * ld[129];
    l[190] = ld[190] * id[25];
    ld[205] = ld[205] - l[195] * ld[125] - l[196] * ld[126] - l[197] * ld[127] - l[201] * ld[128] - l[204] * ld[129];
    l[205] = ld[205] * id[25];
    ld[221] = ld[221] - l[211] * ld[125] - l[212] * ld[126] - l[213] * ld[127] - l[217] * ld[128] - l[220] * ld[129];
    l[221] = ld[221] * id[25];
    ld[238] = ld[238] - l[228] * ld[125] - l[229] * ld[126] - l[230] * ld[127] - l[234] * ld[128] - l[237] * ld[129];
    l[238] = ld[238] * id[25];
    d = a[26] - l[130] * ld[130] - l[131] * ld[131] - l[132] * ld[132] - l[133] * ld[133] - l[134] * ld[134] - l[135] * ld[135] - l[136] * ld[136] - l[137] * ld[137] - l[138] * ld[138] - l[139] * ld[139] - l[140] * ld[140];
    id[26] = 1 / d;
    ld[152] = ld[152] - l[141] * ld[130] - l[142] * ld[131] - l[143] * ld[132] - l[144] * ld[133] - l[145] * ld[134] - l[146] * ld[135] - l[147] * ld[136] - l[148] * ld[137] - l[149] * ld[138] - l[150] * ld[139] - l[151] * ld[140];
    l[152] = ld[152] * id[26];
    ld[164] = ld[164] - l[153] * ld[130] - l[154] * ld[131] - l[155] * ld[132] - l[156] * ld[133] - l[157] * ld[134] - l[158] * ld[135] - l[159] * ld[136] - l[160] * ld[137] - l[161] * ld[138] - l[162] * ld[139] - l[163] * ld[140];
    l[164] = ld[164] * id[26];
    ld[177] = ld[177] - l[166] * ld[135] - l[167] * ld[136] - l[168] * ld[137] - l[172] * ld[138] - l[175] * ld[139] - l[176] * ld[140];
    l[177] = ld[177] * id[26];
    ld[191] = ld[191] - l[180] * ld[135] - l[181] * ld[136] - l[182] * ld[137] - l[186] * ld[138] - l[189] * ld[139] - l[190] * ld[140];
    l[191] = ld[191] * id[26];
    ld[206] = ld[206] - l[195] * ld[135] - l[196] * ld[136] - l[197] * ld[137] - l[201] * ld[138] - l[204] * ld[139] - l[205] * ld[140];
    l[206] = ld[206] * id[26];
    ld[222] = ld[222] - l[211] * ld[135] - l[212] * ld[136] - l[213] * ld[137] - l[217] * ld[138] - l[220] * ld[139] - l[221] * ld[140];
    l[222] = ld[222] * id[26];
    ld[239] = ld[239] - l[228] * ld[135] - l[229] * ld[136] - l[230] * ld[137] - l[234] * ld[138] - l[237] * ld[139] - l[238] * ld[140];
    l[239] = ld[239] * id[26];
    d = a[27] - l[141] * ld[141] - l[142] * ld[142] - l[143] * ld[143] - l[144] * ld[144] - l[145] * ld[145] - l[146] * ld[146] - l[147] * ld[147] - l[148] * ld[148] - l[149] * ld[149] - l[150] * ld[150] - l[151] * ld[151] - l[152] * ld[152];
    id[27] = 1 / d;
    ld[165] = ld[165] - l[153] * ld[141] - l[154] * ld[142] - l[155] * ld[143] - l[156] * ld[144] - l[157] * ld[145] - l[158] * ld[146] - l[159] * ld[147] - l[160] * ld[148] - l[161] * ld[149] - l[162] * ld[150] - l[163] * ld[151] - l[164] * ld[152];
    l[165] = ld[165] * id[27];
    ld[178] = ld[178] - l[166] * ld[146] - l[167] * ld[147] - l[168] * ld[148] - l[172] * ld[149] - l[175] * ld[150] - l[176] * ld[151] - l[177] * ld[152];
    l[178] = ld[178] * id[27];
    ld[192] = ld[192] - l[180] * ld[146] - l[181] * ld[147] - l[182] * ld[148] - l[186] * ld[149] - l[189] * ld[150] - l[190] * ld[151] - l[191] * ld[152];
    l[192] = ld[192] * id[27];
    ld[207] = ld[207] - l[195] * ld[146] - l[196] * ld[147] - l[197] * ld[148] - l[201] * ld[149] - l[204] * ld[150] - l[205] * ld[151] - l[206] * ld[152];
    l[207] = ld[207] * id[27];
    ld[223] = ld[223] - l[211] * ld[146] - l[212] * ld[147] - l[213] * ld[148] - l[217] * ld[149] - l[220] * ld[150] - l[221] * ld[151] - l[222] * ld[152];
    l[223] = ld[223] * id[27];
    ld[240] = ld[240] - l[228] * ld[146] - l[229] * ld[147] - l[230] * ld[148] - l[234] * ld[149] - l[237] * ld[150] - l[238] * ld[151] - l[239] * ld[152];
    l[240] = ld[240] * id[27];
    d = a[28] - l[153] * ld[153] - l[154] * ld[154] - l[155] * ld[155] - l[156] * ld[156] - l[157] * ld[157] - l[158] * ld[158] - l[159] * ld[159] - l[160] * ld[160] - l[161] * ld[161] - l[162] * ld[162] - l[163] * ld[163] - l[164] * ld[164] - l[165] * ld[165];
    id[28] = 1 / d;
    ld[179] = ld[179] - l[166] * ld[158] - l[167] * ld[159] - l[168] * ld[160] - l[172] * ld[161] - l[175] * ld[162] - l[176] * ld[163] - l[177] * ld[164] - l[178] * ld[165];
    l[179] = ld[179] * id[28];
    ld[193] = ld[193] - l[180] * ld[158] - l[181] * ld[159] - l[182] * ld[160] - l[186] * ld[161] - l[189] * ld[162] - l[190] * ld[163] - l[191] * ld[164] - l[192] * ld[165];
    l[193] = ld[193] * id[28];
    ld[208] = ld[208] - l[195] * ld[158] - l[196] * ld[159] - l[197] * ld[160] - l[201] * ld[161] - l[204] * ld[162] - l[205] * ld[163] - l[206] * ld[164] - l[207] * ld[165];
    l[208] = ld[208] * id[28];
    ld[224] = ld[224] - l[211] * ld[158] - l[212] * ld[159] - l[213] * ld[160] - l[217] * ld[161] - l[220] * ld[162] - l[221] * ld[163] - l[222] * ld[164] - l[223] * ld[165];
    l[224] = ld[224] * id[28];
    ld[241] = ld[241] - l[228] * ld[158] - l[229] * ld[159] - l[230] * ld[160] - l[234] * ld[161] - l[237] * ld[162] - l[238] * ld[163] - l[239] * ld[164] - l[240] * ld[165];
    l[241] = ld[241] * id[28];
    d = a[29] - l[166] * ld[166] - l[167] * ld[167] - l[168] * ld[168] - l[169] * ld[169] - l[170] * ld[170] - l[171] * ld[171] - l[172] * ld[172] - l[173] * ld[173] - l[174] * ld[174] - l[175] * ld[175] - l[176] * ld[176] - l[177] * ld[177] - l[178] * ld[178] - l[179] * ld[179];
    id[29] = 1 / d;
    ld[194] = ld[194] - l[180] * ld[166] - l[181] * ld[167] - l[182] * ld[168] - l[183] * ld[169] - l[184] * ld[170] - l[185] * ld[171] - l[186] * ld[172] - l[187] * ld[173] - l[188] * ld[174] - l[189] * ld[175] - l[190] * ld[176] - l[191] * ld[177] - l[192] * ld[178] - l[193] * ld[179];
    l[194] = ld[194] * id[29];
    ld[209] = ld[209] - l[195] * ld[166] - l[196] * ld[167] - l[197] * ld[168] - l[198] * ld[169] - l[199] * ld[170] - l[200] * ld[171] - l[201] * ld[172] - l[202] * ld[173] - l[203] * ld[174] - l[204] * ld[175] - l[205] * ld[176] - l[206] * ld[177] - l[207] * ld[178] - l[208] * ld[179];
    l[209] = ld[209] * id[29];
    ld[225] = ld[225] - l[211] * ld[166] - l[212] * ld[167] - l[213] * ld[168] - l[214] * ld[169] - l[215] * ld[170] - l[216] * ld[171] - l[217] * ld[172] - l[218] * ld[173] - l[219] * ld[174] - l[220] * ld[175] - l[221] * ld[176] - l[222] * ld[177] - l[223] * ld[178] - l[224] * ld[179];
    l[225] = ld[225] * id[29];
    ld[242] = ld[242] - l[228] * ld[166] - l[229] * ld[167] - l[230] * ld[168] - l[231] * ld[169] - l[232] * ld[170] - l[233] * ld[171] - l[234] * ld[172] - l[235] * ld[173] - l[236] * ld[174] - l[237] * ld[175] - l[238] * ld[176] - l[239] * ld[177] - l[240] * ld[178] - l[241] * ld[179];
    l[242] = ld[242] * id[29];
    d = a[30] - l[180] * ld[180] - l[181] * ld[181] - l[182] * ld[182] - l[183] * ld[183] - l[184] * ld[184] - l[185] * ld[185] - l[186] * ld[186] - l[187] * ld[187] - l[188] * ld[188] - l[189] * ld[189] - l[190] * ld[190] - l[191] * ld[191] - l[192] * ld[192] - l[193] * ld[193] - l[194] * ld[194];
    id[30] = 1 / d;
    ld[210] = ld[210] - l[195] * ld[180] - l[196] * ld[181] - l[197] * ld[182] - l[198] * ld[183] - l[199] * ld[184] - l[200] * ld[185] - l[201] * ld[186] - l[202] * ld[187] - l[203] * ld[188] - l[204] * ld[189] - l[205] * ld[190] - l[206] * ld[191] - l[207] * ld[192] - l[208] * ld[193] - l[209] * ld[194];
    l[210] = ld[210] * id[30];
    ld[226] = ld[226] - l[211] * ld[180] - l[212] * ld[181] - l[213] * ld[182] - l[214] * ld[183] - l[215] * ld[184] - l[216] * ld[185] - l[217] * ld[186] - l[218] * ld[187] - l[219] * ld[188] - l[220] * ld[189] - l[221] * ld[190] - l[222] * ld[191] - l[223] * ld[192] - l[224] * ld[193] - l[225] * ld[194];
    l[226] = ld[226] * id[30];
    ld[243] = ld[243] - l[228] * ld[180] - l[229] * ld[181] - l[230] * ld[182] - l[231] * ld[183] - l[232] * ld[184] - l[233] * ld[185] - l[234] * ld[186] - l[235] * ld[187] - l[236] * ld[188] - l[237] * ld[189] - l[238] * ld[190] - l[239] * ld[191] - l[240] * ld[192] - l[241] * ld[193] - l[242] * ld[194];
    l[243] = ld[243] * id[30];
    d = a[31] - l[195] * ld[195] - l[196] * ld[196] - l[197] * ld[197] - l[198] * ld[198] - l[199] * ld[199] - l[200] * ld[200] - l[201] * ld[201] - l[202] * ld[202] - l[203] * ld[203] - l[204] * ld[204] - l[205] * ld[205] - l[206] * ld[206] - l[207] * ld[207] - l[208] * ld[208] - l[209] * ld[209] - l[210] * ld[210];
    id[31] = 1 / d;
    ld[227] = ld[227] - l[211] * ld[195] - l[212] * ld[196] - l[213] * ld[197] - l[214] * ld[198] - l[215] * ld[199] - l[216] * ld[200] - l[217] * ld[201] - l[218] * ld[202] - l[219] * ld[203] - l[220] * ld[204] - l[221] * ld[205] - l[222] * ld[206] - l[223] * ld[207] - l[224] * ld[208] - l[225] * ld[209] - l[226] * ld[210];
    l[227] = ld[227] * id[31];
    ld[244] = ld[244] - l[228] * ld[195] - l[229] * ld[196] - l[230] * ld[197] - l[231] * ld[198] - l[232] * ld[199] - l[233] * ld[200] - l[234] * ld[201] - l[235] * ld[202] - l[236] * ld[203] - l[237] * ld[204] - l[238] * ld[205] - l[239] * ld[206] - l[240] * ld[207] - l[241] * ld[208] - l[242] * ld[209] - l[243] * ld[210];
    l[244] = ld[244] * id[31];
    d = a[32] - l[211] * ld[211] - l[212] * ld[212] - l[213] * ld[213] - l[214] * ld[214] - l[215] * ld[215] - l[216] * ld[216] - l[217] * ld[217] - l[218] * ld[218] - l[219] * ld[219] - l[220] * ld[220] - l[221] * ld[221] - l[222] * ld[222] - l[223] * ld[223] - l[224] * ld[224] - l[225] * ld[225] - l[226] * ld[226] - l[227] * ld[227];
    id[32] = 1 / d;
    ld[245] = ld[245] - l[228] * ld[211] - l[229] * ld[212] - l[230] * ld[213] - l[231] * ld[214] - l[232] * ld[215] - l[233] * ld[216] - l[234] * ld[217] - l[235] * ld[218] - l[236] * ld[219] - l[237] * ld[220] - l[238] * ld[221] - l[239] * ld[222] - l[240] * ld[223] - l[241] * ld[224] - l[242] * ld[225] - l[243] * ld[226] - l[244] * ld[227];
    l[245] = ld[245] * id[32];
    d = a[33] - l[228] * ld[228] - l[229] * ld[229] - l[230] * ld[230] - l[231] * ld[231] - l[232] * ld[232] - l[233] * ld[233] - l[234] * ld[234] - l[235] * ld[235] - l[236] * ld[236] - l[237] * ld[237] - l[238] * ld[238] - l[239] * ld[239] - l[240] * ld[240] - l[241] * ld[241] - l[242] * ld[242] - l[243] * ld[243] - l[244] * ld[244] - l[245] * ld[245];
    id[33] = 1 / d;
    y[0] = b[0];
    y[1] = b[1] - l[0] * y[0];
    y[2] = b[2] - l[1] * y[0] - l[2] * y[1];
    y[3] = b[3] - l[3] * y[0] - l[4] * y[1] - l[5] * y[2];
    y[4] = b[4] - l[6] * y[0] - l[7] * y[1] - l[8] * y[2] - l[9] * y[3];
    y[5] = b[5] - l[10] * y[0] - l[11] * y[1] - l[12] * y[2] - l[13] * y[3] - l[14] * y[4];
    y[6] = b[6] - l[15] * y[0] - l[16] * y[1] - l[17] * y[2] - l[18] * y[3] - l[19] * y[4] - l[20] * y[5];
    y[7] = b[7] - l[21] * y[0] - l[22] * y[1] - l[23] * y[2] - l[24] * y[3] - l[25] * y[4] - l[26] * y[5] - l[27] * y[6];
    y[8] = b[8] - l[28] * y[0] - l[29] * y[1] - l[30] * y[2] - l[31] * y[3] - l[32] * y[4] - l[33] * y[5] - l[34] * y[6] - l[35] * y[7];
    y[9] = b[9] - l[36] * y[0] - l[37] * y[1] - l[38] * y[2] - l[39] * y[3] - l[40] * y[4] - l[41] * y[5] - l[42] * y[6] - l[43] * y[7] - l[44] * y[8];
    y[10] = b[10];
    y[11] = b[11] - l[45] * y[10];
    y[12] = b[12] - l[46] * y[10] - l[47] * y[11];
    y[13] = b[13] - l[48] * y[10] - l[49] * y[11] - l[50] * y[12];
    y[14] = b[14] - l[51] * y[10] - l[52] * y[11] - l[53] * y[12] - l[54] * y[13];
    y[15] = b[15] - l[55] * y[0] - l[56] * y[1] - l[57] * y[2] - l[58] * y[3] - l[59] * y[4] - l[60] * y[5] - l[61] * y[6] - l[62] * y[7] - l[63] * y[8] - l[64] * y[9];
    y[16] = b[16] - l[65] * y[0] - l[66] * y[1] - l[67] * y[2] - l[68] * y[3] - l[69] * y[4] - l[70] * y[5] - l[71] * y[6] - l[72] * y[7] - l[73] * y[8] - l[74] * y[9] - l[75] * y[15];
    y[17] = b[17] - l[76] * y[0] - l[77] * y[1] - l[78] * y[2] - l[79] * y[3] - l[80] * y[4] - l[81] * y[5] - l[82] * y[6] - l[83] * y[7] - l[84] * y[8] - l[85] * y[9] - l[86] * y[15] - l[87] * y[16];
    y[18] = b[18];
    y[19] = b[19] - l[88] * y[18];
    y[20] = b[20] - l[89] * y[18] - l[90] * y[19];
    y[21] = b[21] - l[91] * y[0] - l[92] * y[1] - l[93] * y[2] - l[94] * y[3] - l[95] * y[4] - l[96] * y[5] - l[97] * y[6] - l[98] * y[7] - l[99] * y[8] - l[100] * y[9] - l[101] * y[15] - l[102] * y[16] - l[103] * y[17];
    y[22] = b[22] - l[104] * y[18] - l[105] * y[19] - l[106] * y[20];
    y[23] = b[23] - l[107] * y[18] - l[108] * y[19] - l[109] * y[20] - l[110] * y[22];
    y[24] = b[24] - l[111] * y[10] - l[112] * y[11] - l[113] * y[12] - l[114] * y[13] - l[115] * y[14] - l[116] * y[15] - l[117] * y[16] - l[118] * y[17] - l[119] * y[21];
    y[25] = b[25] - l[120] * y[10] - l[121] * y[11] - l[122] * y[12] - l[123] * y[13] - l[124] * y[14] - l[125] * y[15] - l[126] * y[16] - l[127] * y[17] - l[128] * y[21] - l[129] * y[24];
    y[26] = b[26] - l[130] * y[10] - l[131] * y[11] - l[132] * y[12] - l[133] * y[13] - l[134] * y[14] - l[135] * y[15] - l[136] * y[16] - l[137] * y[17] - l[138] * y[21] - l[139] * y[24] - l[140] * y[25];
    y[27] = b[27] - l[141] * y[10] - l[142] * y[11] - l[143] * y[12] - l[144] * y[13] - l[145] * y[14] - l[146] * y[15] - l[147] * y[16] - l[148] * y[17] - l[149] * y[21] - l[150] * y[24] - l[151] * y[25] - l[152] * y[26];
    y[28] = b[28] - l[153] * y[10] - l[154] * y[11] - l[155] * y[12] - l[156] * y[13] - l[157] * y[14] - l[158] * y[15] - l[159] * y[16] - l[160] * y[17] - l[161] * y[21] - l[162] * y[24] - l[163] * y[25] - l[164] * y[26] - l[165] * y[27];
    y[29] = b[29] - l[166] * y[15] - l[167] * y[16] - l[168] * y[17] - l[169] * y[18] - l[170] * y[19] - l[171] * y[20] - l[172] * y[21] - l[173] * y[22] - l[174] * y[23] - l[175] * y[24] - l[176] * y[25] - l[177] * y[26] - l[178] * y[27] - l[179] * y[28];
    y[30] = b[30] - l[180] * y[15] - l[181] * y[16] - l[182] * y[17] - l[183] * y[18] - l[184] * y[19] - l[185] * y[20] - l[186] * y[21] - l[187] * y[22] - l[188] * y[23] - l[189] * y[24] - l[190] * y[25] - l[191] * y[26] - l[192] * y[27] - l[193] * y[28] - l[194] * y[29];
    y[31] = b[31] - l[195] * y[15] - l[196] * y[16] - l[197] * y[17] - l[198] * y[18] - l[199] * y[19] - l[200] * y[20] - l[201] * y[21] - l[202] * y[22] - l[203] * y[23] - l[204] * y[24] - l[205] * y[25] - l[206] * y[26] - l[207] * y[27] - l[208] * y[28] - l[209] * y[29] - l[210] * y[30];
    y[32] = b[32] - l[211] * y[15] - l[212] * y[16] - l[213] * y[17] - l[214] * y[18] - l[215] * y[19] - l[216] * y[20] - l[217] * y[21] - l[218] * y[22] - l[219] * y[23] - l[220] * y[24] - l[221] * y[25] - l[222] * y[26] - l[223] * y[27] - l[224] * y[28] - l[225] * y[29] - l[226] * y[30] - l[227] * y[31];
    y[33] = b[33] - l[228] * y[15] - l[229] * y[16] - l[230] * y[17] - l[231] * y[18] - l[232] * y[19] - l[233] * y[20] - l[234] * y[21] - l[235] * y[22] - l[236] * y[23] - l[237] * y[24] - l[238] * y[25] - l[239] * y[26] - l[240] * y[27] - l[241] * y[28] - l[242] * y[29] - l[243] * y[30] - l[244] * y[31] - l[245] * y[32];
    y[0] *= id[0];
    y[1] *= id[1];
    y[2] *= id[2];
    y[3] *= id[3];
    y[4] *= id[4];
    y[5] *= id[5];
    y[6] *= id[6];
    y[7] *= id[7];
    y[8] *= id[8];
    y[9] *= id[9];
    y[10] *= id[10];
    y[11] *= id[11];
    y[12] *= id[12];
    y[13] *= id[13];
    y[14] *= id[14];
    y[15] *= id[15];
    y[16] *= id[16];
    y[17] *= id[17];
    y[18] *= id[18];
    y[19] *= id[19];
    y[20] *= id[20];
    y[21] *= id[21];
    y[22] *= id[22];
    y[23] *= id[23];
    y[24] *= id[24];
    y[25] *= id[25];
    y[26] *= id[26];
    y[27] *= id[27];
    y[28] *= id[28];
    y[29] *= id[29];
    y[30] *= id[30];
    y[31] *= id[31];
    y[32] *= id[32];
    y[33] *= id[33];
    y[32] = y[32] - l[245] * y[33];
    y[31] = y[31] - l[227] * y[32] - l[244] * y[33];
    y[30] = y[30] - l[210] * y[31] - l[226] * y[32] - l[243] * y[33];
    y[29] = y[29] - l[194] * y[30] - l[209] * y[31] - l[225] * y[32] - l[242] * y[33];
    y[28] = y[28] - l[179] * y[29] - l[193] * y[30] - l[208] * y[31] - l[224] * y[32] - l[241] * y[33];
    y[27] = y[27] - l[165] * y[28] - l[178] * y[29] - l[192] * y[30] - l[207] * y[31] - l[223] * y[32] - l[240] * y[33];
    y[26] = y[26] - l[152] * y[27] - l[164] * y[28] - l[177] * y[29] - l[191] * y[30] - l[206] * y[31] - l[222] * y[32] - l[239] * y[33];
    y[25] = y[25] - l[140] * y[26] - l[151] * y[27] - l[163] * y[28] - l[176] * y[29] - l[190] * y[30] - l[205] * y[31] - l[221] * y[32] - l[238] * y[33];
    y[24] = y[24] - l[129] * y[25] - l[139] * y[26] - l[150] * y[27] - l[162] * y[28] - l[175] * y[29] - l[189] * y[30] - l[204] * y[31] - l[220] * y[32] - l[237] * y[33];
    y[23] = y[23] - l[174] * y[29] - l[188] * y[30] - l[203] * y[31] - l[219] * y[32] - l[236] * y[33];
    y[22] = y[22] - l[110] * y[23] - l[173] * y[29] - l[187] * y[30] - l[202] * y[31] - l[218] * y[32] - l[235] * y[33];
    y[21] = y[21] - l[119] * y[24] - l[128] * y[25] - l[138] * y[26] - l[149] * y[27] - l[161] * y[28] - l[172] * y[29] - l[186] * y[30] - l[201] * y[31] - l[217] * y[32] - l[234] * y[33];
    y[20] = y[20] - l[106] * y[22] - l[109] * y[23] - l[171] * y[29] - l[185] * y[30] - l[200] * y[31] - l[216] * y[32] - l[233] * y[33];
    y[19] = y[19] - l[90] * y[20] - l[105] * y[22] - l[108] * y[23] - l[170] * y[29] - l[184] * y[30] - l[199] * y[31] - l[215] * y[32] - l[232] * y[33];
    y[18] = y[18] - l[88] * y[19] - l[89] * y[20] - l[104] * y[22] - l[107] * y[23] - l[169] * y[29] - l[183] * y[30] - l[198] * y[31] - l[214] * y[32] - l[231] * y[33];
    y[17] = y[17] - l[103] * y[21] - l[118] * y[24] - l[127] * y[25] - l[137] * y[26] - l[148] * y[27] - l[160] * y[28] - l[168] * y[29] - l[182] * y[30] - l[197] * y[31] - l[213] * y[32] - l[230] * y[33];
    y[16] = y[16] - l[87] * y[17] - l[102] * y[21] - l[117] * y[24] - l[126] * y[25] - l[136] * y[26] - l[147] * y[27] - l[159] * y[28] - l[167] * y[29] - l[181] * y[30] - l[196] * y[31] - l[212] * y[32] - l[229] * y[33];
    y[15] = y[15] - l[75] * y[16] - l[86] * y[17] - l[101] * y[21] - l[116] * y[24] - l[125] * y[25] - l[135] * y[26] - l[146] * y[27] - l[158] * y[28] - l[166] * y[29] - l[180] * y[30] - l[195] * y[31] - l[211] * y[32] - l[228] * y[33];
    y[14] = y[14] - l[115] * y[24] - l[124] * y[25] - l[134] * y[26] - l[145] * y[27] - l[157] * y[28];
    y[13] = y[13] - l[54] * y[14] - l[114] * y[24] - l[123] * y[25] - l[133] * y[26] - l[144] * y[27] - l[156] * y[28];
    y[12] = y[12] - l[50] * y[13] - l[53] * y[14] - l[113] * y[24] - l[122] * y[25] - l[132] * y[26] - l[143] * y[27] - l[155] * y[28];
    y[11] = y[11] - l[47] * y[12] - l[49] * y[13] - l[52] * y[14] - l[112] * y[24] - l[121] * y[25] - l[131] * y[26] - l[142] * y[27] - l[154] * y[28];
    y[10] = y[10] - l[45] * y[11] - l[46] * y[12] - l[48] * y[13] - l[51] * y[14] - l[111] * y[24] - l[120] * y[25] - l[130] * y[26] - l[141] * y[27] - l[153] * y[28];
    y[9] = y[9] - l[64] * y[15] - l[74] * y[16] - l[85] * y[17] - l[100] * y[21];
    y[8] = y[8] - l[44] * y[9] - l[63] * y[15] - l[73] * y[16] - l[84] * y[17] - l[99] * y[21];
    y[7] = y[7] - l[35] * y[8] - l[43] * y[9] - l[62] * y[15] - l[72] * y[16] - l[83] * y[17] - l[98] * y[21];
    y[6] = y[6] - l[27] * y[7] - l[34] * y[8] - l[42] * y[9] - l[61] * y[15] - l[71] * y[16] - l[82] * y[17] - l[97] * y[21];
    y[5] = y[5] - l[20] * y[6] - l[26] * y[7] - l[33] * y[8] - l[41] * y[9] - l[60] * y[15] - l[70] * y[16] - l[81] * y[17] - l[96] * y[21];
    y[4] = y[4] - l[14] * y[5] - l[19] * y[6] - l[25] * y[7] - l[32] * y[8] - l[40] * y[9] - l[59] * y[15] - l[69] * y[16] - l[80] * y[17] - l[95] * y[21];
    y[3] = y[3] - l[9] * y[4] - l[13] * y[5] - l[18] * y[6] - l[24] * y[7] - l[31] * y[8] - l[39] * y[9] - l[58] * y[15] - l[68] * y[16] - l[79] * y[17] - l[94] * y[21];
    y[2] = y[2] - l[5] * y[3] - l[8] * y[4] - l[12] * y[5] - l[17] * y[6] - l[23] * y[7] - l[30] * y[8] - l[38] * y[9] - l[57] * y[15] - l[67] * y[16] - l[78] * y[17] - l[93] * y[21];
    y[1] = y[1] - l[2] * y[2] - l[4] * y[3] - l[7] * y[4] - l[11] * y[5] - l[16] * y[6] - l[22] * y[7] - l[29] * y[8] - l[37] * y[9] - l[56] * y[15] - l[66] * y[16] - l[77] * y[17] - l[92] * y[21];
    y[0] = y[0] - l[0] * y[1] - l[1] * y[2] - l[3] * y[3] - l[6] * y[4] - l[10] * y[5] - l[15] * y[6] - l[21] * y[7] - l[28] * y[8] - l[36] * y[9] - l[55] * y[15] - l[65] * y[16] - l[76] * y[17] - l[91] * y[21];
}

static const MbMotif mb_motifs[] = {
    {40, 330, 378, 112, mb_m0_pair, mb_m0_a, mb_m0_f},
    {34, 246, 256, 124, mb_m1_pair, mb_m1_a, mb_m1_f},
    {34, 246, 256, 124, mb_m2_pair, mb_m2_a, mb_m2_f},
};
/* ---- written by the harness: end ---- */

/* The unrolled solver of this pattern, if one was written for it. */
static void find_motif(MbSys *s) {
    int m;
    s->gen_a = s->gen_f = 0;
    s->motif = -1;
    for (m = 0; m < (int)(sizeof(mb_motifs) / sizeof(mb_motifs[0])); m++) {
        const MbMotif *q = &mb_motifs[m];
        if (q->n != s->n || q->nnz != s->nnz || q->npair != s->npair || q->napair != s->napair) continue;
        if (memcmp(q->pair, s->pair, sizeof(unsigned short) * 3 * (size_t)(s->npair + s->napair))) continue;
        s->gen_a = q->fa;
        s->gen_f = q->ff;
        s->motif = m;
        return;
    }
}
