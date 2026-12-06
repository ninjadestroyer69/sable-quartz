/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "soft.h"

#include <math.h>
#include <string.h>

/* The air: its density over twice the panels' mass per area (1.2 kg/m^3 over 2 x 10 kg/m^2: a composite panel with its
   ribs), a flat plate's force across the flow (its normal coefficient) and a loose panel's drag along it (its flutter
   and its skin); the friction of a corner on the ground; the mounts' frequency over the hinges'. */
#define SOFT_RHO_SIGMA 0.06f
#define SOFT_CN 1.2f
#define SOFT_CF 0.1f
#define SOFT_MU 0.5f
#define SOFT_HOLD_F 2.0f
#define SOFT_STEP (1.0f / 480.0f)

static float dot3(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void cross3(const float a[3], const float b[3], float o[3]) {
    o[0] = a[1] * b[2] - a[2] * b[1];
    o[1] = a[2] * b[0] - a[0] * b[2];
    o[2] = a[0] * b[1] - a[1] * b[0];
}

/* A unit quaternion (w, x, y, z) as its matrix, m[3 i + j] row i, column j. */
static void qmat(const float q[4], float m[9]) {
    float w = q[0], x = q[1], y = q[2], z = q[3];
    m[0] = 1 - 2 * (y * y + z * z);
    m[1] = 2 * (x * y - w * z);
    m[2] = 2 * (x * z + w * y);
    m[3] = 2 * (x * y + w * z);
    m[4] = 1 - 2 * (x * x + z * z);
    m[5] = 2 * (y * z - w * x);
    m[6] = 2 * (x * z - w * y);
    m[7] = 2 * (y * z + w * x);
    m[8] = 1 - 2 * (x * x + y * y);
}

static void mvec(const float m[9], const float v[3], float o[3]) {
    o[0] = m[0] * v[0] + m[1] * v[1] + m[2] * v[2];
    o[1] = m[3] * v[0] + m[4] * v[1] + m[5] * v[2];
    o[2] = m[6] * v[0] + m[7] * v[1] + m[8] * v[2];
}

static void mtvec(const float m[9], const float v[3], float o[3]) {
    o[0] = m[0] * v[0] + m[3] * v[1] + m[6] * v[2];
    o[1] = m[1] * v[0] + m[4] * v[1] + m[7] * v[2];
    o[2] = m[2] * v[0] + m[5] * v[1] + m[8] * v[2];
}

static void qnorm(float q[4]) {
    float l = sqrtf(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    int k;
    if (!(l > 1.0e-12f)) {
        q[0] = 1;
        q[1] = q[2] = q[3] = 0;
        return;
    }
    for (k = 0; k < 4; k++) q[k] /= l;
}

/* q turned by the small rotation vector r (world): q += 0.5 (0, r) q. */
static void qturn(float q[4], const float r[3]) {
    float w = q[0], x = q[1], y = q[2], z = q[3];
    q[0] += 0.5f * (-r[0] * x - r[1] * y - r[2] * z);
    q[1] += 0.5f * (r[0] * w + r[1] * z - r[2] * y);
    q[2] += 0.5f * (r[1] * w + r[2] * x - r[0] * z);
    q[3] += 0.5f * (r[2] * w + r[0] * y - r[1] * x);
    qnorm(q);
}

/* ---- layout ---- */

static float cell(const SoftLayout *L, int axis, int n) {
    return (L->hi[axis] - L->lo[axis]) / (float)n;
}

void soft_layout(SoftLayout *L, const float lo[3], const float hi[3], const float area[3]) {
    float e[3];
    int k, o1, o2;
    for (k = 0; k < 3; k++) {
        e[k] = hi[k] - lo[k];
        if (!(e[k] > 0.01f)) e[k] = 0.01f;
        L->lo[k] = lo[k];
        L->hi[k] = lo[k] + e[k];
    }
    L->a = e[0] >= e[2] ? 0 : 2;
    o1 = L->a == 0 ? 1 : 0;
    o2 = L->a == 0 ? 2 : 1;
    L->c = area[o1] >= area[o2] ? o1 : o2;
    L->b = 3 - L->a - L->c;
    L->nu = SOFT_COLS;
    L->nv = e[L->b] >= 3.0f * e[L->c] ? SOFT_ROWS : 1;
    /* The hinges in the plate's middle, every one joined, no panel empty, each panel's box its cell's (until the meshes
       say otherwise). */
    for (k = 0; k < SOFT_HINGES; k++) L->hc[k] = 0.5f * (L->lo[L->c] + L->hi[L->c]);
    L->apart = L->empty = 0;
    for (k = 0; k < SOFT_PANELS; k++) {
        int u = k % L->nu, v = k / L->nu;
        memcpy(L->blo[k], L->lo, sizeof(L->blo[k]));
        memcpy(L->bhi[k], L->hi, sizeof(L->bhi[k]));
        L->blo[k][L->a] = L->lo[L->a] + (float)u * cell(L, L->a, L->nu);
        L->bhi[k][L->a] = L->blo[k][L->a] + cell(L, L->a, L->nu);
        L->blo[k][L->b] = L->lo[L->b] + (float)v * cell(L, L->b, L->nv);
        L->bhi[k][L->b] = L->blo[k][L->b] + cell(L, L->b, L->nv);
    }
}

int soft_panel_of(const SoftLayout *L, const float p[3]) {
    int iu = (int)floorf((p[L->a] - L->lo[L->a]) / cell(L, L->a, L->nu));
    int iv = (int)floorf((p[L->b] - L->lo[L->b]) / cell(L, L->b, L->nv));
    if (iu < 0) iu = 0;
    if (iu >= L->nu) iu = L->nu - 1;
    if (iv < 0) iv = 0;
    if (iv >= L->nv) iv = L->nv - 1;
    return iu + L->nu * iv;
}

/* The hinge between the columns iu and iu + 1 of row iv; between the rows iv and iv + 1 of column iu. */
static int col_hinge(const SoftLayout *L, int iu, int iv) {
    return iv * (L->nu - 1) + iu;
}

static int row_hinge(const SoftLayout *L, int iu, int iv) {
    return L->nv * (L->nu - 1) + iv * L->nu + iu;
}

unsigned soft_hinges_between(const SoftLayout *L, int p, int q) {
    int u0 = p % L->nu, v0 = p / L->nu, u1 = q % L->nu, v1 = q / L->nu, u, v;
    unsigned m = 0;
    for (u = u0; u < u1; u++) m |= 1u << col_hinge(L, u, v0);
    for (u = u1; u < u0; u++) m |= 1u << col_hinge(L, u, v0);
    for (v = v0; v < v1; v++) m |= 1u << row_hinge(L, u1, v);
    for (v = v1; v < v0; v++) m |= 1u << row_hinge(L, u1, v);
    return m;
}

unsigned soft_half_panels(const SoftLayout *L, int half) {
    unsigned m = 0;
    int u, v;
    for (v = 0; v < L->nv; v++) {
        for (u = 0; u < L->nu; u++) {
            if ((half == 1 && u < L->nu / 2) || (half == 2 && u >= L->nu / 2)) m |= 1u << (u + L->nu * v);
        }
    }
    return m;
}

unsigned soft_half_hinges(const SoftLayout *L) {
    unsigned m = 0;
    int v;
    for (v = 0; v < L->nv; v++) m |= 1u << col_hinge(L, L->nu / 2 - 1, v);
    return m;
}

/* ---- the body ---- */

void soft_build(SoftBody *s, const SoftLayout *L) {
    float sa = cell(L, L->a, L->nu), sb = cell(L, L->b, L->nv), t = L->hi[L->c] - L->lo[L->c], mid = 0.5f * (L->lo[L->c] + L->hi[L->c]);
    int u, v, h;
    memset(s, 0, sizeof(*s));
    s->L = *L;
    s->np = s->ng = L->nu * L->nv;
    s->nh = L->nv * (L->nu - 1) + (L->nv - 1) * L->nu;
    if (t > (sa > sb ? sa : sb)) t = sa > sb ? sa : sb;
    for (v = 0; v < L->nv; v++) {
        for (u = 0; u < L->nu; u++) {
            int p = u + L->nu * v;
            s->c0[p][L->a] = L->lo[L->a] + ((float)u + 0.5f) * sa;
            s->c0[p][L->b] = L->lo[L->b] + ((float)v + 0.5f) * sb;
            s->c0[p][L->c] = mid;
            /* A thin plate's inertia per unit mass about its own axes. */
            s->in[p][L->a] = (sb * sb + t * t) / 12.0f;
            s->in[p][L->b] = (sa * sa + t * t) / 12.0f;
            s->in[p][L->c] = (sa * sa + sb * sb) / 12.0f;
            memcpy(s->x[p], s->c0[p], sizeof(s->x[p]));
            memcpy(s->blo[p], L->blo[p], sizeof(s->blo[p]));
            memcpy(s->bhi[p], L->bhi[p], sizeof(s->bhi[p]));
            s->q[p][0] = 1.0f;
            s->hold[p] = 1.0f;
        }
    }
    for (v = 0; v < L->nv; v++) {
        for (u = 0; u + 1 < L->nu; u++) {
            h = col_hinge(L, u, v);
            s->ha[h] = (unsigned char)(u + L->nu * v);
            s->hb[h] = (unsigned char)(u + 1 + L->nu * v);
            s->he[h][0][L->a] = s->he[h][1][L->a] = L->lo[L->a] + (float)(u + 1) * sa;
            s->he[h][0][L->b] = L->lo[L->b] + (float)v * sb;
            s->he[h][1][L->b] = L->lo[L->b] + (float)(v + 1) * sb;
            s->he[h][0][L->c] = s->he[h][1][L->c] = L->hc[h];
        }
    }
    for (v = 0; v + 1 < L->nv; v++) {
        for (u = 0; u < L->nu; u++) {
            h = row_hinge(L, u, v);
            s->ha[h] = (unsigned char)(u + L->nu * v);
            s->hb[h] = (unsigned char)(u + L->nu * (v + 1));
            s->he[h][0][L->b] = s->he[h][1][L->b] = L->lo[L->b] + (float)(v + 1) * sb;
            s->he[h][0][L->a] = L->lo[L->a] + (float)u * sa;
            s->he[h][1][L->a] = L->lo[L->a] + (float)(u + 1) * sa;
            s->he[h][0][L->c] = s->he[h][1][L->c] = L->hc[h];
        }
    }
    for (h = 0; h < s->nh; h++) s->hk[h] = 1.0f;
    /* A hinge no material crosses joins nothing; an empty panel is never drawn nor stepped. */
    s->broken = L->apart;
    s->gone = L->empty;
}

int soft_spare(SoftBody *s, int p, const float lo[3], const float hi[3]) {
    int n = s->np;
    if (n >= SOFT_BODIES || p < 0 || p >= s->ng) return -1;
    memcpy(s->c0[n], s->c0[p], sizeof(s->c0[n]));
    memcpy(s->in[n], s->in[p], sizeof(s->in[n]));
    memcpy(s->x[n], s->x[p], sizeof(s->x[n]));
    memcpy(s->q[n], s->q[p], sizeof(s->q[n]));
    memcpy(s->v[n], s->v[p], sizeof(s->v[n]));
    memcpy(s->w[n], s->w[p], sizeof(s->w[n]));
    memcpy(s->blo[n], lo, sizeof(s->blo[n]));
    memcpy(s->bhi[n], hi, sizeof(s->bhi[n]));
    s->hold[n] = 0;
    s->np = n + 1;
    return n;
}

void soft_kick(SoftBody *s, const float p[3], const float dv[3], float reach) {
    int n, k;
    if (!(reach > 0.0f)) return;
    for (n = 0; n < s->np; n++) {
        float d[3], l, f;
        if ((s->gone >> n & 1u) || (s->loose >> n & 1u)) continue;
        for (k = 0; k < 3; k++) d[k] = s->x[n][k] - p[k];
        l = sqrtf(dot3(d, d));
        if (l >= reach) continue;
        f = 1.0f - l / reach;
        for (k = 0; k < 3; k++) s->v[n][k] += f * dv[k];
    }
    s->quiet = 0;
}

void soft_pose(const SoftBody *s, int p, float m[9], float t[3]) {
    qmat(s->q[p], m);
    memcpy(t, s->x[p], 3 * sizeof(float));
}

/* The inverse inertia of panel p applied to the world vector u (per unit mass). */
static void inv_in(const SoftBody *s, int p, const float m[9], const float u[3], float o[3]) {
    float l[3];
    int k;
    mtvec(m, u, l);
    for (k = 0; k < 3; k++) l[k] /= s->in[p][k];
    mvec(m, l, o);
}

/* Two points held together, compliance alpha (1 / stiffness, per unit mass) over the sub-step h: ri on panel i (from its
   centre, world), and rj on panel j, or the fixed point at when j < 0. */
static void pos_fix(SoftBody *s, int i, const float ri[3], int j, const float rj[3], const float at[3], float alpha, float h) {
    float mi[9], mj[9], pi[3], pj[3], d[3], n[3], c, t[3], it[3], wi, wj = 0, dl, P[3], r[3];
    int k;
    qmat(s->q[i], mi);
    for (k = 0; k < 3; k++) {
        pi[k] = s->x[i][k] + ri[k];
        pj[k] = j >= 0 ? s->x[j][k] + rj[k] : at[k];
        d[k] = pi[k] - pj[k];
    }
    c = sqrtf(dot3(d, d));
    if (!(c > 1.0e-7f)) return;
    for (k = 0; k < 3; k++) n[k] = d[k] / c;
    cross3(ri, n, t);
    inv_in(s, i, mi, t, it);
    wi = 1.0f + dot3(t, it);
    if (j >= 0) {
        float jt[3], ijt[3];
        qmat(s->q[j], mj);
        cross3(rj, n, jt);
        inv_in(s, j, mj, jt, ijt);
        wj = 1.0f + dot3(jt, ijt);
    }
    dl = -c / (wi + wj + alpha / (h * h));
    for (k = 0; k < 3; k++) P[k] = dl * n[k];
    for (k = 0; k < 3; k++) s->x[i][k] += P[k];
    cross3(ri, P, t);
    inv_in(s, i, mi, t, r);
    qturn(s->q[i], r);
    if (j >= 0) {
        for (k = 0; k < 3; k++) s->x[j][k] -= P[k];
        cross3(rj, P, t);
        inv_in(s, j, mj, t, r);
        for (k = 0; k < 3; k++) r[k] = -r[k];
        qturn(s->q[j], r);
    }
}

/* A rest point x of panel p as it is now, from the panel's centre (world). */
static void arm(const SoftBody *s, int p, const float x[3], float o[3]) {
    float m[9], l[3];
    int k;
    qmat(s->q[p], m);
    for (k = 0; k < 3; k++) l[k] = x[k] - s->c0[p][k];
    mvec(m, l, o);
}

/* Hinge h's fold (rad): panel b's plate turned against panel a's about their side (a's axis of it). */
static float fold_of(const SoftBody *s, int h, float e[3]) {
    const SoftLayout *L = &s->L;
    float ma[9], mb[9], na[3], nb[3], el[3], x[3];
    int k;
    qmat(s->q[s->ha[h]], ma);
    qmat(s->q[s->hb[h]], mb);
    for (k = 0; k < 3; k++) el[k] = s->he[h][1][k] - s->he[h][0][k];
    mvec(ma, el, e);
    {
        float l = sqrtf(dot3(e, e));
        for (k = 0; k < 3; k++) e[k] /= l > 1.0e-9f ? l : 1.0f;
    }
    na[0] = ma[L->c];
    na[1] = ma[3 + L->c];
    na[2] = ma[6 + L->c];
    nb[0] = mb[L->c];
    nb[1] = mb[3 + L->c];
    nb[2] = mb[6 + L->c];
    cross3(na, nb, x);
    return atan2f(dot3(e, x), dot3(na, nb));
}

/* Hinge h's fold held to its set, compliance alpha. */
static void bend_fix(SoftBody *s, int h, float alpha, float dt) {
    int i = s->ha[h], j = s->hb[h], k;
    float e[3], mi[9], mj[9], ii[3], ij[3], wi, wj, c, dl, r[3];
    c = fold_of(s, h, e) - s->set[h];
    qmat(s->q[i], mi);
    qmat(s->q[j], mj);
    inv_in(s, i, mi, e, ii);
    inv_in(s, j, mj, e, ij);
    wi = dot3(e, ii);
    wj = dot3(e, ij);
    if (!(wi + wj > 0.0f)) return;
    dl = -c / (wi + wj + alpha / (dt * dt));
    for (k = 0; k < 3; k++) r[k] = ij[k] * dl;
    qturn(s->q[j], r);
    for (k = 0; k < 3; k++) r[k] = -ii[k] * dl;
    qturn(s->q[i], r);
}

/* The present panels that are not loose reached from the panels from through the hinges that hold, hinge skip aside
   (-1 none). */
static unsigned reach_from(const SoftBody *s, unsigned from, int skip) {
    unsigned present = 0, reached, grow;
    int n, g;
    for (n = 0; n < s->np; n++) {
        if (!(s->gone >> n & 1u) && !(s->loose >> n & 1u)) present |= 1u << n;
    }
    reached = from & present;
    do {
        grow = reached;
        for (g = 0; g < s->nh; g++) {
            unsigned a = 1u << s->ha[g], b = 1u << s->hb[g];
            if (g == skip || (s->broken >> g & 1u) || !(present & a) || !(present & b)) continue;
            if (reached & a) grow |= b;
            if (reached & b) grow |= a;
        }
        if (grow == reached) break;
        reached = grow;
    } while (1);
    return reached;
}

unsigned soft_cluster(const SoftBody *s, unsigned from) {
    return reach_from(s, from, -1);
}

unsigned soft_needed(const SoftBody *s) {
    unsigned need = 0, present = 0, roots = 0, reach;
    int n, h;
    for (n = 0; n < s->np; n++) {
        if ((s->gone >> n & 1u) || (s->loose >> n & 1u)) continue;
        present |= 1u << n;
        if (s->hold[n] > 0.0f) roots |= 1u << n;
    }
    if (!present) return 0;
    if (s->anchor & present) roots = s->anchor & present;
    if (!roots) {
        for (n = 0; n < s->np && !(present >> n & 1u); n++) {}
        roots = 1u << n;
    }
    /* What the mounts reach now: a break that keeps all of it costs nothing (a panel they no longer reach is not held up
       by the others' hinges: spin.c lets it come off). */
    reach = reach_from(s, roots, -1);
    for (h = 0; h < s->nh; h++) {
        if (s->broken >> h & 1u) continue;
        if (reach_from(s, roots, h) != reach) need |= 1u << h;
    }
    return need;
}

int soft_step(SoftBody *s, const SoftRule *r, const SoftEnv *e, float dt, SoftContact *c, unsigned only) {
    const SoftLayout *L = &s->L;
    float wb = 6.2831853f * r->freq, soft = 1.0f - 0.6f * s->damage, wh = SOFT_HOLD_F * wb, t = e->t, h, moved = 0;
    float sa = cell(L, L->a, L->nu), sb = cell(L, L->b, L->nv);
    float x0[SOFT_BODIES][3], q0[SOFT_BODIES][4], xp[SOFT_BODIES][3], qp[SOFT_BODIES][4];
    float ab[SOFT_HINGES];
    int steps, it, n, k, g;
    if (c) memset(c, 0, sizeof(*c));
    if (!(dt > 0.0f) || s->np <= 0) return 0;
    steps = (int)ceilf(dt / SOFT_STEP);
    if (steps > 48) steps = 48;
    h = dt / (float)steps;
    memcpy(x0, s->x, sizeof(x0));
    memcpy(q0, s->q, sizeof(q0));
    /* Each hinge's bending compliance: the panel across it swinging at the rule's frequency (its inertia about its side,
       per unit mass, a third of its width squared), less what the dents took. */
    for (g = 0; g < s->nh; g++) {
        int col = g < L->nv * (L->nu - 1);
        float w = col ? sa : sb;
        ab[g] = 1.0f / (w * w / 3.0f * wb * wb * soft * (s->hk[g] > 0.0f ? s->hk[g] : 1.0f));
    }
    for (it = 0; it < steps; it++, t += h) {
        float deepest = 0;
        memcpy(xp, s->x, sizeof(xp));
        memcpy(qp, s->q, sizeof(qp));
        /* The loads: gravity less the frame's acceleration, the air past each panel, the wing's downforce, a damaged
           loose panel's flutter. */
        for (n = 0; n < s->np; n++) {
            float m[9], nn[3], u[3], un, ul, a[3], rot[3];
            if ((s->gone >> n & 1u) || !(only >> n & 1u)) continue;
            qmat(s->q[n], m);
            nn[0] = m[L->c];
            nn[1] = m[3 + L->c];
            nn[2] = m[6 + L->c];
            for (k = 0; k < 3; k++) u[k] = e->air[k] - s->v[n][k];
            un = dot3(u, nn);
            ul = sqrtf(dot3(u, u));
            for (k = 0; k < 3; k++) a[k] = e->g[k] + SOFT_RHO_SIGMA * (SOFT_CN * un * fabsf(un) * nn[k] + SOFT_CF * ul * u[k]);
            if (e->lift_on >> n & 1u) a[1] -= e->lift * dot3(e->air, e->air);
            if (s->damage > 0.0f && !(s->hold[n] > 0.0f)) {
                float fl = 0.25f * s->damage * sinf(81.68141f * t + 1.7f * (float)n) * SOFT_RHO_SIGMA * ul * ul;
                for (k = 0; k < 3; k++) a[k] += fl * nn[k];
            }
            for (k = 0; k < 3; k++) {
                s->v[n][k] += h * a[k];
                s->x[n][k] += h * s->v[n][k];
                rot[k] = h * s->w[n][k];
            }
            qturn(s->q[n], rot);
        }
        /* The constraints: the hinges' sides held together (twice), their folds held to their sets, the mounts, the
           ground. */
        for (k = 0; k < 2; k++) {
            for (g = 0; g < s->nh; g++) {
                int i = s->ha[g], j = s->hb[g], end;
                if ((s->broken >> g & 1u) || (s->gone >> i & 1u) || (s->gone >> j & 1u) || !(only >> i & only >> j & 1u)) continue;
                for (end = 0; end < 2; end++) {
                    float ri[3], rj[3];
                    arm(s, i, s->he[g][end], ri);
                    arm(s, j, s->he[g][end], rj);
                    pos_fix(s, i, ri, j, rj, 0, 0.0f, h);
                }
            }
        }
        for (g = 0; g < s->nh; g++) {
            int i = s->ha[g], j = s->hb[g];
            if ((s->broken >> g & 1u) || (s->gone >> i & 1u) || (s->gone >> j & 1u) || !(only >> i & only >> j & 1u)) continue;
            bend_fix(s, g, ab[g], h);
        }
        for (n = 0; n < s->np; n++) {
            float f = s->hold[n] * e->hold, pts[3][3], ri[3];
            int j;
            if (!(f > 0.0f) || (s->gone >> n & 1u) || !(only >> n & 1u)) continue;
            for (j = 0; j < 3; j++) memcpy(pts[j], s->c0[n], sizeof(pts[j]));
            pts[0][L->a] += 0.4f * sa;
            pts[1][L->a] -= 0.4f * sa;
            pts[2][L->b] += 0.4f * sb;
            for (j = 0; j < 3; j++) {
                arm(s, n, pts[j], ri);
                pos_fix(s, n, ri, -1, 0, pts[j], 1.0f / (wh * wh * f), h);
            }
        }
        if (e->ground_y > -1.0e29f || e->ground_p) {
            for (n = 0; n < s->np; n++) {
                float gy = e->ground_p ? e->ground_p[n] : e->ground_y;
                int cu, cv, cw;
                if ((s->gone >> n & 1u) || !(only >> n & 1u) || !(gy > -1.0e29f)) continue;
                for (cu = 0; cu < 2; cu++) {
                    for (cv = 0; cv < 2; cv++) {
                        for (cw = 0; cw < 2; cw++) {
                            float lx[3], ri[3], p[3], pen, m0[9], l0[3], p0[3], d[3], dl, ti[3], iti[3], w, P[3], rr[3];
                            /* The corners of its triangles' box. */
                            lx[0] = cu ? s->bhi[n][0] : s->blo[n][0];
                            lx[1] = cv ? s->bhi[n][1] : s->blo[n][1];
                            lx[2] = cw ? s->bhi[n][2] : s->blo[n][2];
                            arm(s, n, lx, ri);
                            for (k = 0; k < 3; k++) p[k] = s->x[n][k] + ri[k];
                            pen = gy - p[1];
                            if (!(pen > 0.0f)) continue;
                            /* Pushed up to the ground; its slide along the ground since the sub-step's start held back
                               by the friction (all of it while under mu times the push). */
                            {
                                float mm[9], up[3] = {0, 1, 0};
                                qmat(s->q[n], mm);
                                cross3(ri, up, ti);
                                inv_in(s, n, mm, ti, iti);
                                w = 1.0f + dot3(ti, iti);
                                dl = pen / w;
                                s->x[n][1] += dl;
                                P[0] = 0;
                                P[1] = dl;
                                P[2] = 0;
                                cross3(ri, P, ti);
                                inv_in(s, n, mm, ti, rr);
                                qturn(s->q[n], rr);
                            }
                            qmat(qp[n], m0);
                            for (k = 0; k < 3; k++) l0[k] = lx[k] - s->c0[n][k];
                            mvec(m0, l0, p0);
                            arm(s, n, lx, ri);
                            for (k = 0; k < 3; k++) d[k] = (s->x[n][k] + ri[k]) - (xp[n][k] + p0[k]) - e->ground_v[k] * h;
                            d[1] = 0;
                            {
                                float dlen = sqrtf(dot3(d, d)), cut, at[3];
                                if (c && pen > deepest) {
                                    deepest = pen;
                                    c->on = 1;
                                    for (k = 0; k < 3; k++) c->p[k] = s->x[n][k] + ri[k];
                                    c->slide = dlen / h;
                                }
                                if (!(dlen > 1.0e-7f)) continue;
                                cut = SOFT_MU * pen >= dlen ? 1.0f : SOFT_MU * pen / dlen;
                                for (k = 0; k < 3; k++) at[k] = s->x[n][k] + ri[k] - cut * d[k];
                                pos_fix(s, n, ri, -1, 0, at, 0.0f, h);
                            }
                        }
                    }
                }
            }
        }
        /* The velocities from the moves; the hinges' and the mounts' damping. */
        for (n = 0; n < s->np; n++) {
            float dq[4], iw = 1.0f / h;
            if ((s->gone >> n & 1u) || !(only >> n & 1u)) continue;
            for (k = 0; k < 3; k++) s->v[n][k] = (s->x[n][k] - xp[n][k]) * iw;
            /* q qp^-1 */
            dq[0] = s->q[n][0] * qp[n][0] + s->q[n][1] * qp[n][1] + s->q[n][2] * qp[n][2] + s->q[n][3] * qp[n][3];
            dq[1] = -s->q[n][0] * qp[n][1] + s->q[n][1] * qp[n][0] - s->q[n][2] * qp[n][3] + s->q[n][3] * qp[n][2];
            dq[2] = -s->q[n][0] * qp[n][2] + s->q[n][1] * qp[n][3] + s->q[n][2] * qp[n][0] - s->q[n][3] * qp[n][1];
            dq[3] = -s->q[n][0] * qp[n][3] - s->q[n][1] * qp[n][2] + s->q[n][2] * qp[n][1] + s->q[n][3] * qp[n][0];
            for (k = 0; k < 3; k++) s->w[n][k] = (dq[0] < 0 ? -2.0f : 2.0f) * dq[1 + k] * iw;
            if (s->hold[n] > 0.0f && e->hold > 0.0f) {
                float f = 2.0f * r->damp * wh * sqrtf(s->hold[n] * e->hold) * h;
                if (f > 1.0f) f = 1.0f;
                for (k = 0; k < 3; k++) {
                    s->v[n][k] *= 1.0f - f;
                    s->w[n][k] *= 1.0f - f;
                }
            }
        }
        for (g = 0; g < s->nh; g++) {
            int i = s->ha[g], j = s->hb[g];
            float ex[3], mi[9], mj[9], ii[3], ij[3], wr, f, wsum, dl;
            if ((s->broken >> g & 1u) || (s->gone >> i & 1u) || (s->gone >> j & 1u) || !(only >> i & only >> j & 1u)) continue;
            fold_of(s, g, ex);
            qmat(s->q[i], mi);
            qmat(s->q[j], mj);
            inv_in(s, i, mi, ex, ii);
            inv_in(s, j, mj, ex, ij);
            wsum = dot3(ex, ii) + dot3(ex, ij);
            if (!(wsum > 0.0f)) continue;
            wr = dot3(s->w[j], ex) - dot3(s->w[i], ex);
            f = 2.0f * r->damp * wb * sqrtf(soft) * h;
            if (f > 1.0f) f = 1.0f;
            dl = -wr * f / wsum;
            for (k = 0; k < 3; k++) {
                s->w[j][k] += ij[k] * dl;
                s->w[i][k] -= ii[k] * dl;
            }
        }
    }
    /* The folds: a hinge folded past its yield keeps the excess (its set follows), one folded past the break breaks
       where its panels stay held. */
    {
        unsigned need = 0;
        int asked = 0;
        for (g = 0; g < s->nh; g++) {
            float ex[3], f;
            int i = s->ha[g], j = s->hb[g];
            if ((s->broken >> g & 1u) || (s->gone >> i & 1u) || (s->gone >> j & 1u) || !(only >> i & only >> j & 1u)) continue;
            f = fold_of(s, g, ex);
            s->fold[g] = f;
            if (f - s->set[g] > r->yield) s->set[g] = f - r->yield;
            if (f - s->set[g] < -r->yield) s->set[g] = f + r->yield;
            if (r->brk > 0.0f && fabsf(f) > r->brk) {
                if (!asked) {
                    need = soft_needed(s);
                    asked = 1;
                }
                if (!(need >> g & 1u)) {
                    s->broken |= 1u << g;
                    asked = 0;
                }
            }
        }
    }
    for (n = 0; n < s->np; n++) {
        if ((s->gone >> n & 1u) || !(only >> n & 1u)) continue;
        for (k = 0; k < 3; k++) {
            float d = fabsf(s->x[n][k] - x0[n][k]);
            if (d > moved) moved = d;
        }
        for (k = 1; k < 4; k++) {
            float d = fabsf(s->q[n][k] - q0[n][k]);
            if (d > moved) moved = d;
        }
    }
    if (moved > 1.0e-4f) {
        s->quiet = 0;
        return 1;
    }
    s->quiet++;
    return 0;
}

void soft_refold(SoftBody *s) {
    unsigned off = s->gone | s->loose;
    float e[3];
    int h;
    for (h = 0; h < s->nh; h++) s->fold[h] = (off >> s->ha[h] & 1u) || (off >> s->hb[h] & 1u) ? 0.0f : fold_of(s, h, e);
}

float soft_hinge_gap(const SoftBody *s) {
    float most = 0;
    int g, end, k;
    for (g = 0; g < s->nh; g++) {
        int i = s->ha[g], j = s->hb[g];
        unsigned off = s->gone | s->loose;
        if ((s->broken >> g & 1u) || (off >> i & 1u) || (off >> j & 1u)) continue;
        for (end = 0; end < 2; end++) {
            float ri[3], rj[3], d = 0;
            arm(s, i, s->he[g][end], ri);
            arm(s, j, s->he[g][end], rj);
            for (k = 0; k < 3; k++) d += (s->x[i][k] + ri[k] - s->x[j][k] - rj[k]) * (s->x[i][k] + ri[k] - s->x[j][k] - rj[k]);
            if (d > most) most = d;
        }
    }
    return sqrtf(most);
}

int soft_moved(const SoftBody *s) {
    int n, k;
    for (n = 0; n < s->np; n++) {
        if ((s->gone >> n & 1u) || (s->loose >> n & 1u)) continue;
        for (k = 0; k < 3; k++) {
            if (fabsf(s->x[n][k] - s->c0[n][k]) > 1.0e-4f) return 1;
        }
        for (k = 1; k < 4; k++) {
            if (fabsf(s->q[n][k]) > 1.0e-4f) return 1;
        }
    }
    return 0;
}

float soft_side_distance(const SoftLayout *L, unsigned hinges, const float p[3]) {
    float sa = cell(L, L->a, L->nu), sb = cell(L, L->b, L->nv), most = 0;
    int u, v;
    /* A hinge between columns runs along b at its a, one between rows along a at its b; both at their hc along c. */
    for (v = 0; v < L->nv; v++) {
        for (u = 0; u + 1 < L->nu; u++) {
            float da = p[L->a] - (L->lo[L->a] + (float)(u + 1) * sa), dc = p[L->c] - L->hc[col_hinge(L, u, v)], q;
            if (!(hinges >> col_hinge(L, u, v) & 1u)) continue;
            q = sqrtf(da * da + dc * dc);
            if (q > most) most = q;
        }
    }
    for (v = 0; v + 1 < L->nv; v++) {
        for (u = 0; u < L->nu; u++) {
            float db = p[L->b] - (L->lo[L->b] + (float)(v + 1) * sb), dc = p[L->c] - L->hc[row_hinge(L, u, v)], q;
            if (!(hinges >> row_hinge(L, u, v) & 1u)) continue;
            q = sqrtf(db * db + dc * dc);
            if (q > most) most = q;
        }
    }
    return most;
}
