/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The port's windscreen: the glass's unwrap and its fixed maps (rainfx.h; ~Rain Windscreen; docs/PORTING.md "Rain on the
   cars (the port's own, after a clean-room spec)"). Not the game's: rFactor 1.255 has no water on its glass. */
#include "rainfx.h"

#include "common.h"
#include "gfx.h"
#include "glview.h"
#include "plat.h"
#include "port.h"
#include "prof.h"
#include "splash.h"
#include "water.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RG_VERSION 2u
#define RG_MAP 512                    /* the fixed maps' side */
#define RG_GUTTER (8.0f / 2048.0f)    /* the islands' gutter in the atlas (8 texels of the water's 2048) */
#define RG_CG_MAX 4000                /* the conjugate gradients' most iterations an island */
#define RG_CORNER 9                   /* floats a corner: u v, x y z, nx ny nz (outward), exposure */
#define RG_MIN_AREA 0.002f            /* an island smaller (m^2) is left out (a strip, a bolt's glass) */
#define RG_EDGE 6.0f                  /* the edge's reach in texels of the maps */

struct RainGlassModel {
    int nverts;
    unsigned uv_tex;
    float *corner;
    int ncorner;
    float s, kmean, area;
    float lo[3], hi[3];
    int open, islands;
    RainGlassMaps maps;
    int maps_made;
    /* ~Rain Wipers: its wipers (the port's from its windscreen, or its own: rainfx_glass_own_wipers); the windscreen's
       plane (a point, across, up its slope, outward) and the glass's height over it (RG_WGX x RG_WGU over wg0..wg1) */
    RainWiper wp[RAIN_WIPERS];
    int nwp, own;
    /* the wipers deduced from its windscreen (kept while a car's own or its wiper file's take their place: the wiper
       tool switches between them); the wiper file's cycle (s; 0 the rain's) */
    RainWiper dwp[RAIN_WIPERS];
    int dnwp, dsaved;
    float fperiod;
    float wc[3], wx[3], wu[3], wn[3];
    float wg0[2], wg1[2];
    float *wgrid;
};

#define RG_WGX 48
#define RG_WGU 32

static float rg_sat(float x) {
    return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
}

static uint64_t rg_fnv(uint64_t h, const void *p, size_t n) {
    const uint8_t *b = (const uint8_t *)p;
    size_t i;
    for (i = 0; i < n; i++) {
        h ^= b[i];
        h *= 1099511628211ull;
    }
    return h;
}

static void v3sub(const float *a, const float *b, float *o) {
    o[0] = a[0] - b[0];
    o[1] = a[1] - b[1];
    o[2] = a[2] - b[2];
}

static void v3cross(const float *a, const float *b, float *o) {
    o[0] = a[1] * b[2] - a[2] * b[1];
    o[1] = a[2] * b[0] - a[0] * b[2];
    o[2] = a[0] * b[1] - a[1] * b[0];
}

static float v3dot(const float *a, const float *b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static float v3len(const float *a) {
    return sqrtf(v3dot(a, a));
}

static void v3norm(float *a) {
    float l = v3len(a);
    if (l > 1e-9f) {
        a[0] /= l;
        a[1] /= l;
        a[2] /= l;
    }
}

static int uf_find(int *par, int i) {
    while (par[i] != i) {
        par[i] = par[par[i]];
        i = par[i];
    }
    return i;
}

/* ---- one island: its vertices (P, 3 a vertex), its triangles (T, local), flattened into UV (2 a vertex) ---- */

typedef struct Island {
    int nv, nt;
    float *P;     /* places */
    int *T;       /* triangles */
    float *UV;    /* the result (metres, turned along its main axis, from 0) */
    float w, h;   /* its box in metres */
    float ox, oy; /* its place in the atlas (metres) */
    int part;     /* the part it belongs to */
    int *vmap;    /* its vertices' indices in the part */
    float sign;   /* the outward side of its normals (+1 or -1) */
    int kept;
    float area3;  /* its area (m^2) */
    struct Island *of; /* the island it lies on (a layer of the same glass), 0 none */
    int *dt;      /* then each vertex's triangle in it */
    float *dw;    /* and its weights there (b, c) */
} Island;

/* The squared distance from p to the triangle abc, the closest point's weights of b and c (Ericson, "Real-Time
   Collision Detection", 5.1.5). */
static float tri_closest(const float *p, const float *a, const float *b, const float *c, float *wb, float *wc) {
    float ab[3], ac[3], ap[3], bp[3], cp[3], q[3], d1, d2, d3, d4, d5, d6, va, vb, vc, den, v, w;
    int k;
    v3sub(b, a, ab);
    v3sub(c, a, ac);
    v3sub(p, a, ap);
    d1 = v3dot(ab, ap);
    d2 = v3dot(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f) {
        v = w = 0.0f;
        goto out;
    }
    v3sub(p, b, bp);
    d3 = v3dot(ab, bp);
    d4 = v3dot(ac, bp);
    if (d3 >= 0.0f && d4 <= d3) {
        v = 1.0f;
        w = 0.0f;
        goto out;
    }
    vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f) {
        v = d1 / (d1 - d3);
        w = 0.0f;
        goto out;
    }
    v3sub(p, c, cp);
    d5 = v3dot(ab, cp);
    d6 = v3dot(ac, cp);
    if (d6 >= 0.0f && d5 <= d6) {
        v = 0.0f;
        w = 1.0f;
        goto out;
    }
    vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f) {
        v = 0.0f;
        w = d2 / (d2 - d6);
        goto out;
    }
    va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && (d4 - d3) >= 0.0f && (d5 - d6) >= 0.0f) {
        w = (d4 - d3) / ((d4 - d3) + (d5 - d6));
        v = 1.0f - w;
        goto out;
    }
    den = 1.0f / (va + vb + vc);
    v = vb * den;
    w = vc * den;
out:
    for (k = 0; k < 3; k++) q[k] = a[k] + ab[k] * v + ac[k] * w - p[k];
    *wb = v;
    *wc = w;
    return v3dot(q, q);
}

/* An island lying on the island o: every vertex within 5 cm of it (its weights kept); 1 when it does. */
static int island_on(Island *is, Island *o) {
    int i, t;
    if (!is->dt) is->dt = malloc((size_t)is->nv * sizeof(int));
    if (!is->dw) is->dw = malloc((size_t)is->nv * 2 * sizeof(float));
    if (!is->dt || !is->dw) return 0;
    for (i = 0; i < is->nv; i++) {
        float best = 1e30f;
        for (t = 0; t < o->nt; t++) {
            float wb, wc, d = tri_closest(is->P + i * 3, o->P + o->T[t * 3] * 3, o->P + o->T[t * 3 + 1] * 3, o->P + o->T[t * 3 + 2] * 3, &wb, &wc);
            if (d < best) {
                best = d;
                is->dt[i] = t;
                is->dw[i * 2] = wb;
                is->dw[i * 2 + 1] = wc;
            }
        }
        if (best > 0.05f * 0.05f) return 0;
    }
    return 1;
}

static int cmp_area(const void *a, const void *b) {
    const Island *x = *(Island *const *)a, *y = *(Island *const *)b;
    return x->area3 < y->area3 ? 1 : x->area3 > y->area3 ? -1 : 0;
}

/* The signed areas' count of folded triangles (area <= 0 against the winding) */
static int island_folds(const Island *is, const float *uv) {
    int t, n = 0;
    for (t = 0; t < is->nt; t++) {
        const float *a = uv + is->T[t * 3] * 2, *b = uv + is->T[t * 3 + 1] * 2, *c = uv + is->T[t * 3 + 2] * 2;
        float area = (b[0] - a[0]) * (c[1] - a[1]) - (c[0] - a[0]) * (b[1] - a[1]);
        if (!(area > 0.0f)) n++;
    }
    return n;
}

/* The island's main axes (e1 the longest, e2, e3 the least: about its normal) and its centre. */
static void island_axes(const Island *is, float *c, float *e1, float *e2, float *e3) {
    double m[3] = {0, 0, 0}, cv[3][3];
    float v[3][3];
    int i, a, b, it;
    for (i = 0; i < is->nv; i++)
        for (a = 0; a < 3; a++) m[a] += is->P[i * 3 + a];
    for (a = 0; a < 3; a++) c[a] = (float)(m[a] / (is->nv > 0 ? is->nv : 1));
    memset(cv, 0, sizeof(cv));
    for (i = 0; i < is->nv; i++)
        for (a = 0; a < 3; a++)
            for (b = 0; b < 3; b++) cv[a][b] += (double)(is->P[i * 3 + a] - c[a]) * (is->P[i * 3 + b] - c[b]);
    /* power iterations: the largest axis, then the next with the first taken out */
    for (a = 0; a < 3; a++)
        for (b = 0; b < 3; b++) v[a][b] = a == b ? 1.0f : 0.0f;
    for (a = 0; a < 2; a++) {
        float x[3] = {0.577f, 0.577f, 0.577f};
        if (a == 1) {
            /* a start not along the first */
            x[0] = -v[0][1];
            x[1] = v[0][0];
            x[2] = 0.3f;
        }
        for (it = 0; it < 64; it++) {
            float y[3], l;
            int k;
            for (k = 0; k < 3; k++) y[k] = (float)(cv[k][0] * x[0] + cv[k][1] * x[1] + cv[k][2] * x[2]);
            if (a == 1) {
                float d = v3dot(y, v[0]);
                for (k = 0; k < 3; k++) y[k] -= d * v[0][k];
            }
            l = v3len(y);
            if (!(l > 1e-12f)) break;
            for (k = 0; k < 3; k++) x[k] = y[k] / l;
        }
        if (a == 1) {
            float d = v3dot(x, v[0]), l;
            int k;
            for (k = 0; k < 3; k++) x[k] -= d * v[0][k];
            l = v3len(x);
            if (l > 1e-6f)
                for (k = 0; k < 3; k++) x[k] /= l;
        }
        memcpy(v[a], x, sizeof(x));
    }
    v3cross(v[0], v[1], v[2]);
    memcpy(e1, v[0], sizeof(v[0]));
    memcpy(e2, v[1], sizeof(v[1]));
    memcpy(e3, v[2], sizeof(v[2]));
}

/* The least squares conformal map (Levy, Petitjean, Ray, Maillot 2002): per triangle, in its own plane's frame
   (q0 at 0, q1 on x, q2 above), the conformality's two equations sum_j (u_j e_jx - v_j e_jy) = 0 and
   sum_j (u_j e_jy + v_j e_jx) = 0 (e_j the edge facing vertex j), weighted by 1 / (2 sqrt(area)); two vertices pinned;
   the least squares by conjugate gradients on the normal equations (CGLS) from the start given in uv. 1 when it
   converged. */
static int island_lscm(const Island *is, float *uv, int pin0, int pin1) {
    int nt = is->nt, nv = is->nv, t, j, it, ok = 0;
    float *E = malloc((size_t)nt * 7 * sizeof(float)); /* e0x e0y e1x e1y e2x e2y weight */
    double *x = malloc((size_t)nv * 2 * sizeof(double)), *p = malloc((size_t)nv * 2 * sizeof(double));
    double *s = malloc((size_t)nv * 2 * sizeof(double)), *r = malloc((size_t)nt * 2 * sizeof(double));
    double *q = malloc((size_t)nt * 2 * sizeof(double));
    double gamma, gamma0;
    if (!E || !x || !p || !s || !r || !q) goto done;
    for (t = 0; t < nt; t++) {
        const float *a = is->P + is->T[t * 3] * 3, *b = is->P + is->T[t * 3 + 1] * 3, *c = is->P + is->T[t * 3 + 2] * 3;
        float ab[3], ac[3], n[3], ex[3], ey[3], l, q1x, q2x, q2y, area;
        v3sub(b, a, ab);
        v3sub(c, a, ac);
        v3cross(ab, ac, n);
        area = 0.5f * v3len(n);
        l = v3len(ab);
        if (!(area > 1e-10f) || !(l > 1e-8f)) {
            memset(E + t * 7, 0, 7 * sizeof(float));
            continue;
        }
        for (j = 0; j < 3; j++) {
            ex[j] = ab[j] / l;
            n[j] /= 2.0f * area;
        }
        v3cross(n, ex, ey);
        q1x = l;
        q2x = v3dot(ac, ex);
        q2y = v3dot(ac, ey);
        /* e0 = q2 - q1, e1 = q0 - q2, e2 = q1 - q0 */
        E[t * 7 + 0] = q2x - q1x;
        E[t * 7 + 1] = q2y;
        E[t * 7 + 2] = -q2x;
        E[t * 7 + 3] = -q2y;
        E[t * 7 + 4] = q1x;
        E[t * 7 + 5] = 0.0f;
        E[t * 7 + 6] = 1.0f / (2.0f * sqrtf(area));
    }
    for (j = 0; j < nv * 2; j++) x[j] = uv[j];
#define FREE(i) ((i) != pin0 && (i) != pin1)
    /* r = -(A x) over the rows (the pinned values in it: the right side) */
    for (t = 0; t < nt; t++) {
        const float *e = E + t * 7;
        double r0 = 0, r1 = 0;
        for (j = 0; j < 3; j++) {
            int i = is->T[t * 3 + j];
            r0 += x[i * 2] * e[j * 2] - x[i * 2 + 1] * e[j * 2 + 1];
            r1 += x[i * 2] * e[j * 2 + 1] + x[i * 2 + 1] * e[j * 2];
        }
        r[t * 2] = -r0 * e[6];
        r[t * 2 + 1] = -r1 * e[6];
    }
    /* s = A^T r (free unknowns only) */
#define ATR(out)                                                                     \
    do {                                                                             \
        memset(out, 0, (size_t)nv * 2 * sizeof(double));                             \
        for (t = 0; t < nt; t++) {                                                   \
            const float *e = E + t * 7;                                              \
            double w0 = r[t * 2] * e[6], w1 = r[t * 2 + 1] * e[6];                   \
            for (j = 0; j < 3; j++) {                                                \
                int i = is->T[t * 3 + j];                                            \
                if (!FREE(i)) continue;                                              \
                out[i * 2] += w0 * e[j * 2] + w1 * e[j * 2 + 1];                     \
                out[i * 2 + 1] += -w0 * e[j * 2 + 1] + w1 * e[j * 2];                \
            }                                                                        \
        }                                                                            \
    } while (0)
    ATR(s);
    memcpy(p, s, (size_t)nv * 2 * sizeof(double));
    gamma = 0;
    for (j = 0; j < nv * 2; j++) gamma += s[j] * s[j];
    gamma0 = gamma;
    for (it = 0; it < RG_CG_MAX && gamma > gamma0 * 1e-14 && gamma > 1e-30; it++) {
        double qq = 0, alpha, g2;
        for (t = 0; t < nt; t++) {
            const float *e = E + t * 7;
            double q0 = 0, q1 = 0;
            for (j = 0; j < 3; j++) {
                int i = is->T[t * 3 + j];
                q0 += p[i * 2] * e[j * 2] - p[i * 2 + 1] * e[j * 2 + 1];
                q1 += p[i * 2] * e[j * 2 + 1] + p[i * 2 + 1] * e[j * 2];
            }
            q[t * 2] = q0 * e[6];
            q[t * 2 + 1] = q1 * e[6];
            qq += q[t * 2] * q[t * 2] + q[t * 2 + 1] * q[t * 2 + 1];
        }
        if (!(qq > 0)) break;
        alpha = gamma / qq;
        for (j = 0; j < nv * 2; j++) x[j] += alpha * p[j];
        for (j = 0; j < nt * 2; j++) r[j] -= alpha * q[j];
        ATR(s);
        g2 = 0;
        for (j = 0; j < nv * 2; j++) g2 += s[j] * s[j];
        for (j = 0; j < nv * 2; j++) p[j] = s[j] + (g2 / gamma) * p[j];
        gamma = g2;
    }
#undef ATR
#undef FREE
    ok = 1;
    for (j = 0; j < nv * 2; j++) {
        if (!isfinite(x[j])) ok = 0;
        uv[j] = (float)x[j];
    }
done:
    free(E);
    free(x);
    free(p);
    free(s);
    free(r);
    free(q);
    return ok;
}

/* The island flattened: the plane fit, the conformal map from it; the one folding least (none of either folding more
   than 1 % of its triangles: the island left out); at the metric scale, turned along its main axis, from 0. */
static int island_flatten(Island *is) {
    float c[3], e1[3], e2[3], e3[3], *uv0, lo = 1e30f, hi = -1e30f, a3 = 0.0f, auv = 0.0f, k;
    int i, t, pin0 = 0, pin1 = 0, f0, f1, use = -1;
    double mxx = 0, mxy = 0, myy = 0, mx = 0, my = 0;
    island_axes(is, c, e1, e2, e3);
    uv0 = malloc((size_t)is->nv * 2 * sizeof(float));
    is->UV = malloc((size_t)is->nv * 2 * sizeof(float));
    if (!uv0 || !is->UV) {
        free(uv0);
        return 0;
    }
    for (i = 0; i < is->nv; i++) {
        float d[3], a;
        v3sub(is->P + i * 3, c, d);
        uv0[i * 2] = v3dot(d, e1);
        uv0[i * 2 + 1] = v3dot(d, e2);
        a = uv0[i * 2];
        if (a < lo) {
            lo = a;
            pin0 = i;
        }
        if (a > hi) {
            hi = a;
            pin1 = i;
        }
    }
    /* the plane's side the windings turn: mirrored if most fold */
    if (island_folds(is, uv0) * 2 > is->nt)
        for (i = 0; i < is->nv; i++) uv0[i * 2] = -uv0[i * 2];
    f0 = island_folds(is, uv0);
    memcpy(is->UV, uv0, (size_t)is->nv * 2 * sizeof(float));
    if (pin0 != pin1 && island_lscm(is, is->UV, pin0, pin1)) {
        f1 = island_folds(is, is->UV);
        if (f1 * 100 <= is->nt && f1 <= f0) use = 1;
    }
    if (use < 0 && f0 * 100 <= is->nt) {
        memcpy(is->UV, uv0, (size_t)is->nv * 2 * sizeof(float));
        use = 0;
    }
    free(uv0);
    if (use < 0) return 0;
    /* the metric scale */
    for (t = 0; t < is->nt; t++) {
        const int *T = is->T + t * 3;
        float ab[3], ac[3], n[3];
        const float *a = is->UV + T[0] * 2, *b = is->UV + T[1] * 2, *cc = is->UV + T[2] * 2;
        v3sub(is->P + T[1] * 3, is->P + T[0] * 3, ab);
        v3sub(is->P + T[2] * 3, is->P + T[0] * 3, ac);
        v3cross(ab, ac, n);
        a3 += 0.5f * v3len(n);
        auv += 0.5f * fabsf((b[0] - a[0]) * (cc[1] - a[1]) - (cc[0] - a[0]) * (b[1] - a[1]));
    }
    if (!(auv > 1e-12f)) return 0;
    k = sqrtf(a3 / auv);
    /* turned along its main axis (a turn keeps the map conformal), from 0 */
    for (i = 0; i < is->nv; i++) {
        is->UV[i * 2] *= k;
        is->UV[i * 2 + 1] *= k;
        mx += is->UV[i * 2];
        my += is->UV[i * 2 + 1];
    }
    mx /= is->nv;
    my /= is->nv;
    for (i = 0; i < is->nv; i++) {
        double x = is->UV[i * 2] - mx, y = is->UV[i * 2 + 1] - my;
        mxx += x * x;
        mxy += x * y;
        myy += y * y;
    }
    {
        double ang = 0.5 * atan2(2.0 * mxy, mxx - myy);
        float cs = (float)cos(ang), sn = (float)sin(ang), x0 = 1e30f, y0 = 1e30f, x1 = -1e30f, y1 = -1e30f;
        for (i = 0; i < is->nv; i++) {
            float x = (float)(is->UV[i * 2] - mx), y = (float)(is->UV[i * 2 + 1] - my);
            float u = cs * x + sn * y, v = -sn * x + cs * y;
            is->UV[i * 2] = u;
            is->UV[i * 2 + 1] = v;
            if (u < x0) x0 = u;
            if (u > x1) x1 = u;
            if (v < y0) y0 = v;
            if (v > y1) y1 = v;
        }
        for (i = 0; i < is->nv; i++) {
            is->UV[i * 2] -= x0;
            is->UV[i * 2 + 1] -= y0;
        }
        is->w = x1 - x0;
        is->h = y1 - y0;
    }
    return 1;
}

static int cmp_height(const void *a, const void *b) {
    const Island *x = *(Island *const *)a, *y = *(Island *const *)b;
    return x->h < y->h ? 1 : x->h > y->h ? -1 : 0;
}

/* Shelves in a square of side S (metres): 1 when every island fits. */
static int pack_try(Island **list, int n, float S) {
    float g = RG_GUTTER * S, x = 0.0f, y = 0.0f, sh = 0.0f;
    int i;
    for (i = 0; i < n; i++) {
        Island *is = list[i];
        float w = is->w + g, h = is->h + g;
        if (w > S) return 0;
        if (x + w > S) {
            y += sh;
            x = 0.0f;
            sh = 0.0f;
        }
        if (y + h > S) return 0;
        is->ox = x + 0.5f * g;
        is->oy = y + 0.5f * g;
        x += w;
        if (h > sh) sh = h;
    }
    return 1;
}

static void rg_cache_path(uint64_t key, char *out, size_t cap) {
    snprintf(out, cap, "%s/rainglass/%016llx.bin", plat_cache_dir(), (unsigned long long)key);
}

/* ---- the port's wipers from the windscreen (rainfx.h; ~Rain Wipers) ---- */

/* The glass's height over the windscreen's plane at (x across, u up the slope) of it, bilinear on the grid. */
static float wiper_height(const RainGlassModel *g, float x, float u) {
    float fx = (x - g->wg0[0]) / (g->wg1[0] - g->wg0[0]) * (float)(RG_WGX - 1);
    float fu = (u - g->wg0[1]) / (g->wg1[1] - g->wg0[1]) * (float)(RG_WGU - 1);
    const float *h = g->wgrid;
    int ix, iu;
    float tx, tu;
    if (!h) return 0.0f;
    fx = fx < 0.0f ? 0.0f : fx > (float)(RG_WGX - 1) ? (float)(RG_WGX - 1) : fx;
    fu = fu < 0.0f ? 0.0f : fu > (float)(RG_WGU - 1) ? (float)(RG_WGU - 1) : fu;
    ix = (int)fx;
    iu = (int)fu;
    if (ix > RG_WGX - 2) ix = RG_WGX - 2;
    if (iu > RG_WGU - 2) iu = RG_WGU - 2;
    tx = fx - (float)ix;
    tu = fu - (float)iu;
    return (h[iu * RG_WGX + ix] * (1.0f - tx) + h[iu * RG_WGX + ix + 1] * tx) * (1.0f - tu) +
           (h[(iu + 1) * RG_WGX + ix] * (1.0f - tx) + h[(iu + 1) * RG_WGX + ix + 1] * tx) * tu;
}

/* The windscreen: the glass facing ahead (its outward normal 0.4 or more along the car's -z, not facing down), its plane
   through its area's centre along its mean normal; one blade from the middle of its lowest edge (rainfx.h). */
static void glass_wipers_deduce(RainGlassModel *g) {
    double area = 0.0, cn[3] = {0.0, 0.0, 0.0}, cc[3] = {0.0, 0.0, 0.0};
    float N[3], C[3], X[3], U[3], xmin = 1e30f, xmax = -1e30f, umin = 1e30f, umax = -1e30f, um0 = 1e30f, um1 = -1e30f;
    float xmid, W, L, *grid, pp[3], hb;
    unsigned char *take;
    int t, k, i, j, n = g->ncorner / 3, pass;
    g->nwp = 0;
    if (g->open || n <= 0) return;
    take = calloc((size_t)n, 1);
    if (!take) return;
    for (t = 0; t < n; t++) {
        const float *c0 = g->corner + (size_t)t * 3 * RG_CORNER, *c1 = c0 + RG_CORNER, *c2 = c1 + RG_CORNER;
        float ab[3], ac[3], fn[3], nt[3], a;
        v3sub(c1 + 2, c0 + 2, ab);
        v3sub(c2 + 2, c0 + 2, ac);
        v3cross(ab, ac, fn);
        a = 0.5f * v3len(fn);
        for (k = 0; k < 3; k++) nt[k] = c0[5 + k] + c1[5 + k] + c2[5 + k];
        v3norm(nt);
        if (-nt[2] < 0.4f || nt[1] < -0.2f || !(a > 0.0f)) continue;
        take[t] = 1;
    }
    /* the windscreen: the largest piece of them (triangles joined by a shared corner, to the millimetre), not a lamp's
       cover ahead of it */
    {
        int *par = malloc(sizeof(int) * (size_t)n), cap = 1, *slot, best = -1;
        double *sum;
        while (cap < n * 6) cap <<= 1;
        slot = malloc(sizeof(int) * (size_t)cap);
        sum = calloc((size_t)n, sizeof(double));
        if (!par || !slot || !sum) {
            free(par);
            free(slot);
            free(sum);
            free(take);
            return;
        }
        for (t = 0; t < n; t++) par[t] = t;
        for (i = 0; i < cap; i++) slot[i] = -1;
        for (t = 0; t < n; t++) {
            if (!take[t]) continue;
            for (j = 0; j < 3; j++) {
                const float *c = g->corner + ((size_t)t * 3 + (size_t)j) * RG_CORNER + 2;
                int q[3], at;
                uint32_t h = 2166136261u;
                for (k = 0; k < 3; k++) {
                    q[k] = (int)floorf(c[k] * 1000.0f + 0.5f);
                    h = (h ^ (uint32_t)q[k]) * 16777619u;
                }
                for (at = (int)(h & (uint32_t)(cap - 1));; at = (at + 1) & (cap - 1)) {
                    int o = slot[at];
                    if (o < 0) {
                        slot[at] = t * 3 + j;
                        break;
                    } else {
                        const float *oc = g->corner + (size_t)o * RG_CORNER + 2;
                        if ((int)floorf(oc[0] * 1000.0f + 0.5f) == q[0] && (int)floorf(oc[1] * 1000.0f + 0.5f) == q[1] &&
                            (int)floorf(oc[2] * 1000.0f + 0.5f) == q[2]) {
                            int ra = uf_find(par, t), rb = uf_find(par, o / 3);
                            par[ra] = rb;
                            break;
                        }
                    }
                }
            }
        }
        for (t = 0; t < n; t++) {
            const float *c0 = g->corner + (size_t)t * 3 * RG_CORNER, *c1 = c0 + RG_CORNER, *c2 = c1 + RG_CORNER;
            float ab[3], ac[3], fn[3];
            if (!take[t]) continue;
            v3sub(c1 + 2, c0 + 2, ab);
            v3sub(c2 + 2, c0 + 2, ac);
            v3cross(ab, ac, fn);
            sum[uf_find(par, t)] += 0.5 * v3len(fn);
        }
        for (t = 0; t < n; t++)
            if (sum[t] > 0.0 && (best < 0 || sum[t] > sum[best])) best = t;
        for (t = 0; t < n; t++) {
            const float *c0 = g->corner + (size_t)t * 3 * RG_CORNER, *c1 = c0 + RG_CORNER, *c2 = c1 + RG_CORNER;
            float ab[3], ac[3], fn[3], nt[3], a;
            if (!take[t]) continue;
            if (uf_find(par, t) != best) {
                take[t] = 0;
                continue;
            }
            v3sub(c1 + 2, c0 + 2, ab);
            v3sub(c2 + 2, c0 + 2, ac);
            v3cross(ab, ac, fn);
            a = 0.5f * v3len(fn);
            for (k = 0; k < 3; k++) nt[k] = c0[5 + k] + c1[5 + k] + c2[5 + k];
            v3norm(nt);
            area += a;
            for (k = 0; k < 3; k++) {
                cn[k] += nt[k] * a;
                cc[k] += (c0[2 + k] + c1[2 + k] + c2[2 + k]) / 3.0f * a;
            }
        }
        free(par);
        free(slot);
        free(sum);
    }
    if (area < 0.12) {
        free(take);
        return;
    }
    for (k = 0; k < 3; k++) {
        N[k] = (float)cn[k];
        C[k] = (float)(cc[k] / area);
    }
    v3norm(N);
    X[0] = 1.0f - N[0] * N[0];
    X[1] = -N[0] * N[1];
    X[2] = -N[0] * N[2];
    v3norm(X);
    v3cross(X, N, U);
    /* its span across and up, and up in its middle fifth either side */
    for (pass = 0; pass < 2; pass++)
        for (t = 0; t < n; t++) {
            if (!take[t]) continue;
            for (j = 0; j < 3; j++) {
                const float *c = g->corner + ((size_t)t * 3 + (size_t)j) * RG_CORNER;
                float d[3], x, u;
                v3sub(c + 2, C, d);
                x = v3dot(d, X);
                u = v3dot(d, U);
                if (!pass) {
                    xmin = x < xmin ? x : xmin;
                    xmax = x > xmax ? x : xmax;
                    umin = u < umin ? u : umin;
                    umax = u > umax ? u : umax;
                } else if (fabsf(x - 0.5f * (xmin + xmax)) < 0.2f * (xmax - xmin)) {
                    um0 = u < um0 ? u : um0;
                    um1 = u > um1 ? u : um1;
                }
            }
        }
    xmid = 0.5f * (xmin + xmax);
    W = xmax - xmin;
    L = fminf(um1 - um0 - 0.08f, 0.5f * W - 0.06f);
    if (W < 0.5f || um1 - um0 < 0.25f || L < 0.25f) {
        free(take);
        return;
    }
    /* the glass's height over the plane: its triangles laid on the grid, the outermost kept, the holes filled from the
       nearest along each column, then each row */
    grid = malloc(sizeof(float) * RG_WGX * RG_WGU);
    if (!grid) {
        free(take);
        return;
    }
    g->wg0[0] = xmin - 0.05f;
    g->wg1[0] = xmax + 0.05f;
    g->wg0[1] = umin - 0.08f;
    g->wg1[1] = umax + 0.02f;
    for (i = 0; i < RG_WGX * RG_WGU; i++) grid[i] = -1e30f;
    for (t = 0; t < n; t++) {
        float gx[3], gu[3], gh[3], area2;
        int x0, x1, u0, u1, x, u;
        if (!take[t]) continue;
        for (j = 0; j < 3; j++) {
            const float *c = g->corner + ((size_t)t * 3 + (size_t)j) * RG_CORNER;
            float d[3];
            v3sub(c + 2, C, d);
            gx[j] = (v3dot(d, X) - g->wg0[0]) / (g->wg1[0] - g->wg0[0]) * (float)(RG_WGX - 1);
            gu[j] = (v3dot(d, U) - g->wg0[1]) / (g->wg1[1] - g->wg0[1]) * (float)(RG_WGU - 1);
            gh[j] = v3dot(d, N);
        }
        area2 = (gx[1] - gx[0]) * (gu[2] - gu[0]) - (gx[2] - gx[0]) * (gu[1] - gu[0]);
        if (fabsf(area2) < 1e-9f) continue;
        x0 = (int)floorf(fminf(gx[0], fminf(gx[1], gx[2])));
        x1 = (int)ceilf(fmaxf(gx[0], fmaxf(gx[1], gx[2])));
        u0 = (int)floorf(fminf(gu[0], fminf(gu[1], gu[2])));
        u1 = (int)ceilf(fmaxf(gu[0], fmaxf(gu[1], gu[2])));
        if (x0 < 0) x0 = 0;
        if (u0 < 0) u0 = 0;
        if (x1 > RG_WGX - 1) x1 = RG_WGX - 1;
        if (u1 > RG_WGU - 1) u1 = RG_WGU - 1;
        for (u = u0; u <= u1; u++)
            for (x = x0; x <= x1; x++) {
                float w0 = ((gx[1] - (float)x) * (gu[2] - (float)u) - (gx[2] - (float)x) * (gu[1] - (float)u)) / area2;
                float w1 = ((gx[2] - (float)x) * (gu[0] - (float)u) - (gx[0] - (float)x) * (gu[2] - (float)u)) / area2;
                float w2 = 1.0f - w0 - w1, h;
                if (w0 < -0.02f || w1 < -0.02f || w2 < -0.02f) continue;
                h = w0 * gh[0] + w1 * gh[1] + w2 * gh[2];
                if (h > grid[u * RG_WGX + x]) grid[u * RG_WGX + x] = h;
            }
    }
    free(take);
    for (pass = 0; pass < 2; pass++) {
        int na = pass ? RG_WGU : RG_WGX, nb = pass ? RG_WGX : RG_WGU;
        for (i = 0; i < na; i++) {
            int dir;
            for (dir = 0; dir < 2; dir++) {
                float last = -1e30f;
                for (j = 0; j < nb; j++) {
                    int b = dir ? nb - 1 - j : j, at = pass ? i * RG_WGX + b : b * RG_WGX + i;
                    if (grid[at] > -1e29f) last = grid[at];
                    else if (last > -1e29f) grid[at] = last;
                }
            }
        }
    }
    for (i = 0; i < RG_WGX * RG_WGU; i++)
        if (grid[i] < -1e29f) grid[i] = 0.0f;
    g->wgrid = grid;
    memcpy(g->wc, C, sizeof(C));
    memcpy(g->wx, X, sizeof(X));
    memcpy(g->wu, U, sizeof(U));
    memcpy(g->wn, N, sizeof(N));
    /* the blade: its pivot 3 cm under the lowest edge's middle, on the glass's height there; about the inward normal,
       from 8 degrees above the bottom on the +x side over the top to 8 degrees above it on the other */
    hb = wiper_height(g, xmid, um0 - 0.03f);
    for (k = 0; k < 3; k++) pp[k] = C[k] + X[k] * xmid + U[k] * (um0 - 0.03f) + N[k] * hb;
    memset(&g->wp[0], 0, sizeof(g->wp[0]));
    memcpy(g->wp[0].pivot, pp, sizeof(pp));
    for (k = 0; k < 3; k++) {
        g->wp[0].axis[k] = -N[k];
        g->wp[0].ref[k] = 0.99026807f * X[k] + 0.13917310f * U[k];
    }
    g->wp[0].r0 = 0.35f * L;
    g->wp[0].r1 = L;
    g->wp[0].sweep = 2.8623399f;
    g->wp[0].half = 0.012f;
    g->wp[0].tol = 0.12f;
    g->wp[0].law = 0;
    g->nwp = 1;
}

RainGlassModel *rainfx_glass_model(const RainGlassIn *in, int *first) {
    RainGlassModel *g;
    Island *isl = 0, **list = 0;
    int nisl = 0, cap = 0, p, n = 0, i, t, from_cache = 0, kept = 0, left = 0, shared = 0;
    uint16_t *uvq = 0;
    uint8_t *flags = 0;
    uint64_t key = 14695981039346656037ull, t0 = prof_now();
    unsigned version = RG_VERSION;
    float S = 0.0f, uvarea = 0.0f;
    char path[PATH_CAP], line[300];
    if (!in || in->nparts <= 0) return 0;
    for (p = 0; p < in->nparts; p++) {
        first[p] = n;
        n += in->parts[p].vcount;
    }
    if (n <= 0) return 0;
    g = calloc(1, sizeof(*g));
    uvq = malloc((size_t)n * 4);
    flags = calloc((size_t)n, 1);
    if (!g || !uvq || !flags) goto fail;
    g->nverts = n;
    g->open = in->open;
    /* the key: the version, the body's box (the outward side), every part's vertices, triangles and view */
    key = rg_fnv(key, &version, sizeof(version));
    key = rg_fnv(key, in->lo, sizeof(in->lo));
    key = rg_fnv(key, in->hi, sizeof(in->hi));
    for (p = 0; p < in->nparts; p++) {
        const RainGlassPart *pt = &in->parts[p];
        key = rg_fnv(key, &pt->vcount, sizeof(pt->vcount));
        key = rg_fnv(key, &pt->icount, sizeof(pt->icount));
        key = rg_fnv(key, &pt->inside, sizeof(pt->inside));
        for (i = 0; i < pt->vcount; i++) key = rg_fnv(key, pt->verts + (size_t)i * 8, 6 * sizeof(float));
        key = rg_fnv(key, pt->idx, sizeof(uint16_t) * (size_t)pt->icount);
    }
    rg_cache_path(key, path, sizeof(path));
    {
        FILE *f = fopen(path, "rb");
        if (f) {
            uint32_t head[4] = {0, 0, 0, 0};
            if (fread(head, sizeof(head), 1, f) == 1 && head[0] == 0x314c4752u && head[1] == (uint32_t)n &&
                fread(uvq, 4, (size_t)n, f) == (size_t)n && fread(flags, 1, (size_t)n, f) == (size_t)n) {
                from_cache = 1;
                g->islands = (int)head[2];
                shared = (int)head[3];
            }
            fclose(f);
        }
    }
    if (!from_cache) {
        float c[3];
        for (i = 0; i < 3; i++) c[i] = 0.5f * (in->lo[i] + in->hi[i]);
        for (i = 0; i < n; i++) uvq[i * 2] = uvq[i * 2 + 1] = 0xFFFF;
        /* the islands: each part's triangles joined by their shared vertices */
        for (p = 0; p < in->nparts; p++) {
            const RainGlassPart *pt = &in->parts[p];
            int *par = malloc((size_t)pt->vcount * sizeof(int)), *root = malloc((size_t)pt->vcount * sizeof(int));
            int *loc = malloc((size_t)pt->vcount * sizeof(int));
            if (!par || !root || !loc) {
                free(par);
                free(root);
                free(loc);
                goto fail;
            }
            for (i = 0; i < pt->vcount; i++) {
                par[i] = i;
                root[i] = -1;
            }
            for (t = 0; t + 2 < pt->icount; t += 3) {
                int a, b, d;
                if (pt->idx[t] >= pt->vcount || pt->idx[t + 1] >= pt->vcount || pt->idx[t + 2] >= pt->vcount) continue;
                a = uf_find(par, pt->idx[t]);
                b = uf_find(par, pt->idx[t + 1]);
                par[b] = a;
                d = uf_find(par, pt->idx[t + 2]);
                par[d] = a;
            }
            for (t = 0; t + 2 < pt->icount; t += 3) {
                int r;
                Island *is;
                if (pt->idx[t] >= pt->vcount || pt->idx[t + 1] >= pt->vcount || pt->idx[t + 2] >= pt->vcount) continue;
                r = uf_find(par, pt->idx[t]);
                if (root[r] < 0) {
                    if (nisl == cap) {
                        Island *nw = realloc(isl, (size_t)(cap ? cap * 2 : 16) * sizeof(Island));
                        if (!nw) {
                            free(par);
                            free(root);
                            free(loc);
                            goto fail;
                        }
                        isl = nw;
                        cap = cap ? cap * 2 : 16;
                    }
                    memset(&isl[nisl], 0, sizeof(Island));
                    isl[nisl].part = p;
                    root[r] = nisl++;
                }
                is = &isl[root[r]];
                is->nt++;
            }
            /* their vertices and triangles */
            for (i = 0; i < pt->vcount; i++) loc[i] = -1;
            for (t = 0; t < nisl; t++)
                if (isl[t].part == p && !isl[t].T) {
                    isl[t].T = malloc((size_t)isl[t].nt * 3 * sizeof(int));
                    isl[t].vmap = malloc((size_t)pt->vcount * sizeof(int));
                    isl[t].P = malloc((size_t)pt->vcount * 3 * sizeof(float));
                    if (!isl[t].T || !isl[t].vmap || !isl[t].P) {
                        free(par);
                        free(root);
                        free(loc);
                        goto fail;
                    }
                    isl[t].nt = 0;
                }
            for (t = 0; t + 2 < pt->icount; t += 3) {
                Island *is;
                int k;
                if (pt->idx[t] >= pt->vcount || pt->idx[t + 1] >= pt->vcount || pt->idx[t + 2] >= pt->vcount) continue;
                is = &isl[root[uf_find(par, pt->idx[t])]];
                for (k = 0; k < 3; k++) {
                    int v = pt->idx[t + k];
                    if (loc[v] < 0) {
                        loc[v] = is->nv;
                        is->vmap[is->nv] = v;
                        memcpy(is->P + is->nv * 3, pt->verts + (size_t)v * 8, 3 * sizeof(float));
                        is->nv++;
                    }
                    is->T[is->nt * 3 + k] = loc[v];
                }
                is->nt++;
            }
            free(par);
            free(root);
            free(loc);
        }
        /* each flattened; the small ones and the folding ones left out */
        for (t = 0; t < nisl; t++) {
            Island *is = &isl[t];
            const RainGlassPart *pt = &in->parts[is->part];
            float a3 = 0.0f, side = 0.0f;
            int k;
            for (i = 0; i < is->nt; i++) {
                float ab[3], ac[3], nn[3];
                v3sub(is->P + is->T[i * 3 + 1] * 3, is->P + is->T[i * 3] * 3, ab);
                v3sub(is->P + is->T[i * 3 + 2] * 3, is->P + is->T[i * 3] * 3, ac);
                v3cross(ab, ac, nn);
                a3 += 0.5f * v3len(nn);
            }
            is->area3 = a3;
            if (a3 < RG_MIN_AREA || !island_flatten(is)) {
                left++;
                continue;
            }
            /* the outward side: the normals away from the body's centre */
            for (i = 0; i < is->nv; i++) {
                float d[3];
                v3sub(is->P + i * 3, c, d);
                side += v3dot(pt->verts + (size_t)is->vmap[i] * 8 + 3, d);
            }
            is->sign = side < 0.0f ? -1.0f : 1.0f;
            /* the atlas turns with the outward normal (u, v, n right handed): mirrored when its windings turn the other
               way to it */
            {
                float turn = 0.0f;
                for (i = 0; i < is->nt; i++) {
                    float ab[3], ac[3], nn[3], nv[3] = {0, 0, 0};
                    for (k = 0; k < 3; k++) {
                        const float *vn = pt->verts + (size_t)is->vmap[is->T[i * 3 + k]] * 8 + 3;
                        nv[0] += vn[0];
                        nv[1] += vn[1];
                        nv[2] += vn[2];
                    }
                    v3sub(is->P + is->T[i * 3 + 1] * 3, is->P + is->T[i * 3] * 3, ab);
                    v3sub(is->P + is->T[i * 3 + 2] * 3, is->P + is->T[i * 3] * 3, ac);
                    v3cross(ab, ac, nn);
                    turn += v3dot(nn, nv) * is->sign;
                }
                if (turn < 0.0f)
                    for (i = 0; i < is->nv; i++) is->UV[i * 2] = is->w - is->UV[i * 2];
            }
            is->kept = 1;
            kept++;
        }
        list = malloc((size_t)(kept > 0 ? kept : 1) * sizeof(Island *));
        if (!list) goto fail;
        for (t = 0, i = 0; t < nisl; t++)
            if (isl[t].kept) list[i++] = &isl[t];
        /* a glass drawn twice (the cockpit's mesh and the body's, its faces inside and outside): an island lying on a
           larger one (each vertex within 5 cm of it) takes its places from it, every layer showing the same water;
           the others packed */
        if (kept > 0) {
            int np = 0, j;
            qsort(list, (size_t)kept, sizeof(Island *), cmp_area);
            for (i = 0; i < kept; i++) {
                Island *is = list[i];
                for (j = 0; j < np && !is->of; j++)
                    if (island_on(is, list[j])) is->of = list[j];
                if (is->of) {
                    shared++;
                    continue;
                }
                free(is->dt);
                free(is->dw);
                is->dt = 0;
                is->dw = 0;
                list[np++] = is;
            }
            kept = np;
        }
        if (kept > 0) {
            float sum = 0.0f;
            qsort(list, (size_t)kept, sizeof(Island *), cmp_height);
            for (i = 0; i < kept; i++) sum += (list[i]->w + 0.02f) * (list[i]->h + 0.02f);
            S = sqrtf(sum / 0.9f);
            for (i = 0; i < 400 && !pack_try(list, kept, S); i++) S *= 1.02f;
            if (i == 400) goto fail;
            for (i = 0; i < kept; i++) {
                Island *is = list[i];
                int k;
                for (k = 0; k < is->nv; k++) {
                    int v = first[is->part] + is->vmap[k];
                    float u = (is->ox + is->UV[k * 2]) / S, w = (is->oy + is->UV[k * 2 + 1]) / S;
                    int qu = (int)(rg_sat(u) * 65534.0f + 0.5f), qv = (int)(rg_sat(w) * 65534.0f + 0.5f);
                    uvq[v * 2] = (uint16_t)qu;
                    uvq[v * 2 + 1] = (uint16_t)qv;
                    flags[v] = (uint8_t)(1 | (is->sign < 0.0f ? 2 : 0));
                }
            }
            /* the layers: their places from the island under them */
            for (t = 0; t < nisl; t++) {
                Island *is = &isl[t], *o = is->of;
                int k;
                if (!o) continue;
                for (k = 0; k < is->nv; k++) {
                    int v = first[is->part] + is->vmap[k], m;
                    const int *T = o->T + is->dt[k] * 3;
                    float w[3], u = 0.0f, ww = 0.0f;
                    w[1] = is->dw[k * 2];
                    w[2] = is->dw[k * 2 + 1];
                    w[0] = 1.0f - w[1] - w[2];
                    for (m = 0; m < 3; m++) {
                        u += w[m] * (o->ox + o->UV[T[m] * 2]) / S;
                        ww += w[m] * (o->oy + o->UV[T[m] * 2 + 1]) / S;
                    }
                    uvq[v * 2] = (uint16_t)(int)(rg_sat(u) * 65534.0f + 0.5f);
                    uvq[v * 2 + 1] = (uint16_t)(int)(rg_sat(ww) * 65534.0f + 0.5f);
                    flags[v] = (uint8_t)(1 | 4 | (is->sign < 0.0f ? 2 : 0));
                }
            }
        }
        g->islands = kept;
        {
            char dir[PATH_CAP];
            FILE *f;
            snprintf(dir, sizeof(dir), "%s/rainglass", plat_cache_dir());
            plat_mkdir(plat_cache_dir());
            plat_mkdir(dir);
            f = fopen(path, "wb");
            if (f) {
                uint32_t head[4] = {0x314c4752u, (uint32_t)n, (uint32_t)kept, (uint32_t)shared};
                fwrite(head, sizeof(head), 1, f);
                fwrite(uvq, 4, (size_t)n, f);
                fwrite(flags, 1, (size_t)n, f);
                fclose(f);
            }
        }
    }
    /* the corners of the atlas's triangles (a triangle whose three vertices are in it), the box, the areas */
    {
        int nc = 0;
        float a3 = 0.0f;
        for (p = 0; p < in->nparts; p++) {
            const RainGlassPart *pt = &in->parts[p];
            for (t = 0; t + 2 < pt->icount; t += 3)
                if (pt->idx[t] < pt->vcount && pt->idx[t + 1] < pt->vcount && pt->idx[t + 2] < pt->vcount &&
                    ((flags[first[p] + pt->idx[t]] & flags[first[p] + pt->idx[t + 1]] & flags[first[p] + pt->idx[t + 2]] & 5) == 1))
                    nc += 3;
        }
        if (nc <= 0) goto fail;
        g->corner = malloc((size_t)nc * RG_CORNER * sizeof(float));
        if (!g->corner) goto fail;
        for (i = 0; i < 3; i++) {
            g->lo[i] = 1e30f;
            g->hi[i] = -1e30f;
        }
        for (p = 0; p < in->nparts; p++) {
            const RainGlassPart *pt = &in->parts[p];
            for (t = 0; t + 2 < pt->icount; t += 3) {
                float uvt[3][2], ab[3], ac[3], nn[3];
                int k;
                if (!(pt->idx[t] < pt->vcount && pt->idx[t + 1] < pt->vcount && pt->idx[t + 2] < pt->vcount &&
                      ((flags[first[p] + pt->idx[t]] & flags[first[p] + pt->idx[t + 1]] & flags[first[p] + pt->idx[t + 2]] & 5) == 1)))
                    continue;
                for (k = 0; k < 3; k++) {
                    int v = pt->idx[t + k], gv = first[p] + v, m;
                    float *o = g->corner + (size_t)g->ncorner * RG_CORNER;
                    const float *src = pt->verts + (size_t)v * 8;
                    float sg = (flags[gv] & 2) ? -1.0f : 1.0f, nl;
                    o[0] = uvt[k][0] = (float)uvq[gv * 2] / 65534.0f;
                    o[1] = uvt[k][1] = (float)uvq[gv * 2 + 1] / 65534.0f;
                    for (m = 0; m < 3; m++) {
                        o[2 + m] = src[m];
                        o[5 + m] = src[3 + m] * sg;
                        if (src[m] < g->lo[m]) g->lo[m] = src[m];
                        if (src[m] > g->hi[m]) g->hi[m] = src[m];
                    }
                    nl = v3len(o + 5);
                    if (nl > 1e-6f)
                        for (m = 0; m < 3; m++) o[5 + m] /= nl;
                    o[8] = in->expo ? (float)in->expo[(size_t)(pt->expo_first + v) * 2] / 127.0f : 1.0f;
                    if (o[8] > 1.0f) o[8] = 1.0f;
                    g->ncorner++;
                }
                v3sub(pt->verts + (size_t)pt->idx[t + 1] * 8, pt->verts + (size_t)pt->idx[t] * 8, ab);
                v3sub(pt->verts + (size_t)pt->idx[t + 2] * 8, pt->verts + (size_t)pt->idx[t] * 8, ac);
                v3cross(ab, ac, nn);
                a3 += 0.5f * v3len(nn);
                uvarea += 0.5f * fabsf((uvt[1][0] - uvt[0][0]) * (uvt[2][1] - uvt[0][1]) - (uvt[2][0] - uvt[0][0]) * (uvt[1][1] - uvt[0][1]));
            }
        }
        g->area = a3;
        g->s = a3 > 0.0f ? 1.5083317f * sqrtf(uvarea / a3) : 1.0f;
        g->kmean = uvarea > 0.0f ? sqrtf(a3 / uvarea) : 1.0f;
    }
    glass_wipers_deduce(g);
    /* the vertices' places: 1024 a row, u and v on 16 bits (none: 65535) */
    {
        int rows = (n + 1023) / 1024;
        uint8_t *rgba = calloc((size_t)rows * 1024, 4);
        GlTex tex;
        if (!rgba) goto fail;
        for (i = 0; i < n; i++) {
            unsigned u = (flags[i] & 1) ? uvq[i * 2] : 0xFFFFu, v = (flags[i] & 1) ? uvq[i * 2 + 1] : 0xFFFFu;
            rgba[(size_t)i * 4] = (uint8_t)(u >> 8);
            rgba[(size_t)i * 4 + 1] = (uint8_t)(u & 255u);
            rgba[(size_t)i * 4 + 2] = (uint8_t)(v >> 8);
            rgba[(size_t)i * 4 + 3] = (uint8_t)(v & 255u);
        }
        tex = gfx_tex_rgba(rgba, 1024, rows, 0);
        free(rgba);
        if (!tex.tex || tex.w != 1024) {
            if (tex.tex) gfx_tex_free(tex.tex);
            goto fail;
        }
        g->uv_tex = tex.tex;
    }
    snprintf(line, sizeof(line), "rain on the cars: %s: the glass's unwrap %s (%d islands, %d more lying on them, %d left out; %.2f m2 of glass, "
             "scale s %.3f, %.2f m an atlas, %d triangles; %.1f ms)", in->name ? in->name : "a car", from_cache ? "read from the cache" : "made",
             g->islands, shared, left, (double)g->area, (double)g->s, (double)g->kmean, g->ncorner / 3, (double)(prof_now() - t0) * 1e-3);
    glview_log(line);
    if (g->nwp > 0) {
        snprintf(line, sizeof(line), "rain on the cars: %s: the port's wiper from its windscreen: its arm %.2f m, its blade from %.2f m",
                 in->name ? in->name : "a car", (double)g->wp[0].r1, (double)g->wp[0].r0);
        glview_log(line);
    }
    for (t = 0; t < nisl; t++) {
        free(isl[t].P);
        free(isl[t].T);
        free(isl[t].UV);
        free(isl[t].vmap);
        free(isl[t].dt);
        free(isl[t].dw);
    }
    free(isl);
    free(list);
    free(uvq);
    free(flags);
    return g;
fail:
    if (isl)
        for (t = 0; t < nisl; t++) {
            free(isl[t].P);
            free(isl[t].T);
            free(isl[t].UV);
            free(isl[t].vmap);
            free(isl[t].dt);
            free(isl[t].dw);
        }
    free(isl);
    free(list);
    free(uvq);
    free(flags);
    if (g) {
        free(g->corner);
        free(g->wgrid);
        if (g->uv_tex) gfx_tex_free(g->uv_tex);
        free(g);
    }
    for (p = 0; p < in->nparts; p++) first[p] = -1;
    return 0;
}

unsigned rainfx_glass_uv_tex(const RainGlassModel *g) {
    return g ? g->uv_tex : 0;
}

void rainfx_glass_maps_free(RainGlassModel *g) {
    int k;
    if (!g || !g->maps_made) return;
    for (k = 0; k < 5; k++)
        if (g->maps.tex[k]) gfx_tex_free(g->maps.tex[k]);
    memset(&g->maps, 0, sizeof(g->maps));
    g->maps_made = 0;
}

static void glass_forget(RainGlassModel *g);

void rainfx_glass_free(RainGlassModel *g) {
    if (!g) return;
    glass_forget(g);
    rainfx_glass_maps_free(g);
    if (g->uv_tex) gfx_tex_free(g->uv_tex);
    free(g->corner);
    free(g->wgrid);
    free(g);
}

/* ---- the fixed maps (rainfx_glass_maps) ---- */

typedef struct RgTexel {
    float p[3], n[3], tu[3], expo, lift;
    int on; /* 1 drawn, 2 dilated */
} RgTexel;

int rainfx_glass_maps(RainGlassModel *g, RainGlassMaps *out) {
    RgTexel *tx;
    float *dist, pad = 0.01f, lo[3], hi[3], lc[3] = {0, 0, 0}, lr, ztop = 1e30f, ytop;
    uint8_t *buf[5];
    int i, k, t, x, y, pass, ok = 1, N = RG_MAP, en = 0;
    uint64_t t0 = prof_now();
    char line[200];
    double esum = 0.0;
    if (!g || !out) return 0;
    if (g->maps_made) {
        *out = g->maps;
        return 1;
    }
    tx = calloc((size_t)N * N, sizeof(RgTexel));
    dist = malloc((size_t)N * N * sizeof(float));
    for (k = 0; k < 5; k++) buf[k] = malloc((size_t)N * N * 4);
    if (!tx || !dist || !buf[0] || !buf[1] || !buf[2] || !buf[3] || !buf[4]) {
        ok = 0;
        goto done;
    }
    for (k = 0; k < 3; k++) {
        lo[k] = g->lo[k] - pad;
        hi[k] = g->hi[k] + pad;
    }
    /* the default lifted zone: the top middle of the glass on its front edge (its highest corners' forward most),
       radius 0.4 x its width */
    ytop = g->hi[1] - 0.05f * (g->hi[1] - g->lo[1]);
    for (i = 0; i < g->ncorner; i++) {
        const float *c = g->corner + (size_t)i * RG_CORNER;
        if (c[3] >= ytop && c[4] < ztop) ztop = c[4];
    }
    lc[0] = 0.5f * (g->lo[0] + g->hi[0]);
    lc[1] = g->hi[1];
    lc[2] = ztop < 1e29f ? ztop : g->lo[2];
    lr = 0.4f * (g->hi[0] - g->lo[0]);
    if (lr < 0.05f) lr = 0.05f;
    /* the triangles rasterised at the texels' centres */
    for (t = 0; t + 2 < g->ncorner; t += 3) {
        const float *c0 = g->corner + (size_t)t * RG_CORNER, *c1 = c0 + RG_CORNER, *c2 = c1 + RG_CORNER;
        float x0 = c0[0] * N, y0 = c0[1] * N, x1 = c1[0] * N, y1 = c1[1] * N, x2 = c2[0] * N, y2 = c2[1] * N;
        float area = (x1 - x0) * (y2 - y0) - (x2 - x0) * (y1 - y0), du1, dv1, du2, dv2, det, dp1[3], dp2[3], tu[3];
        int bx0, by0, bx1, by1;
        if (fabsf(area) < 1e-9f) continue;
        du1 = c1[0] - c0[0];
        dv1 = c1[1] - c0[1];
        du2 = c2[0] - c0[0];
        dv2 = c2[1] - c0[1];
        det = du1 * dv2 - du2 * dv1;
        v3sub(c1 + 2, c0 + 2, dp1);
        v3sub(c2 + 2, c0 + 2, dp2);
        for (k = 0; k < 3; k++) tu[k] = (dp1[k] * dv2 - dp2[k] * dv1) / det;
        bx0 = (int)floorf(fminf(x0, fminf(x1, x2)));
        by0 = (int)floorf(fminf(y0, fminf(y1, y2)));
        bx1 = (int)ceilf(fmaxf(x0, fmaxf(x1, x2)));
        by1 = (int)ceilf(fmaxf(y0, fmaxf(y1, y2)));
        if (bx0 < 0) bx0 = 0;
        if (by0 < 0) by0 = 0;
        if (bx1 > N - 1) bx1 = N - 1;
        if (by1 > N - 1) by1 = N - 1;
        for (y = by0; y <= by1; y++)
            for (x = bx0; x <= bx1; x++) {
                float px = (float)x + 0.5f, py = (float)y + 0.5f;
                float w0 = ((x1 - px) * (y2 - py) - (x2 - px) * (y1 - py)) / area;
                float w1 = ((x2 - px) * (y0 - py) - (x0 - px) * (y2 - py)) / area;
                float w2 = 1.0f - w0 - w1, nl, d[3];
                RgTexel *e = &tx[(size_t)y * N + x];
                if (w0 < -1e-4f || w1 < -1e-4f || w2 < -1e-4f) continue;
                for (k = 0; k < 3; k++) {
                    e->p[k] = w0 * c0[2 + k] + w1 * c1[2 + k] + w2 * c2[2 + k];
                    e->n[k] = w0 * c0[5 + k] + w1 * c1[5 + k] + w2 * c2[5 + k];
                    e->tu[k] = tu[k];
                }
                nl = v3len(e->n);
                if (nl > 1e-6f)
                    for (k = 0; k < 3; k++) e->n[k] /= nl;
                e->expo = w0 * c0[8] + w1 * c1[8] + w2 * c2[8];
                v3sub(e->p, lc, d);
                e->lift = 0.3f * (1.0f - rg_sat(3.0f * v3len(d) / lr - 2.0f));
                e->on = 1;
            }
    }
    /* the edge: a chamfer distance (3-4) from the texels off the glass, in texels */
    for (i = 0; i < N * N; i++) dist[i] = tx[i].on ? 1e9f : 0.0f;
    for (pass = 0; pass < 2; pass++) {
        int ys = pass ? N - 1 : 0, ye = pass ? -1 : N, st = pass ? -1 : 1;
        for (y = ys; y != ye; y += st)
            for (x = pass ? N - 1 : 0; x != (pass ? -1 : N); x += st) {
                float *d = &dist[(size_t)y * N + x];
                int nx = x - st, ny = y - st;
                if (nx >= 0 && nx < N && *d > dist[(size_t)y * N + nx] + 3.0f) *d = dist[(size_t)y * N + nx] + 3.0f;
                if (ny >= 0 && ny < N) {
                    if (*d > dist[(size_t)ny * N + x] + 3.0f) *d = dist[(size_t)ny * N + x] + 3.0f;
                    if (nx >= 0 && nx < N && *d > dist[(size_t)ny * N + nx] + 4.0f) *d = dist[(size_t)ny * N + nx] + 4.0f;
                    if (x + st >= 0 && x + st < N && *d > dist[(size_t)ny * N + x + st] + 4.0f) *d = dist[(size_t)ny * N + x + st] + 4.0f;
                }
            }
    }
    /* the dilation: two rings of texels off the islands take their drawn neighbours' mean */
    for (pass = 0; pass < 2; pass++) {
        for (y = 0; y < N; y++)
            for (x = 0; x < N; x++) {
                RgTexel *e = &tx[(size_t)y * N + x], sum;
                int cnt = 0, dy, dx;
                if (e->on) continue;
                memset(&sum, 0, sizeof(sum));
                for (dy = -1; dy <= 1; dy++)
                    for (dx = -1; dx <= 1; dx++) {
                        const RgTexel *q;
                        if ((!dx && !dy) || x + dx < 0 || y + dy < 0 || x + dx >= N || y + dy >= N) continue;
                        q = &tx[(size_t)(y + dy) * N + x + dx];
                        if (q->on != 1 && !(pass == 1 && q->on == 3)) continue;
                        for (k = 0; k < 3; k++) {
                            sum.p[k] += q->p[k];
                            sum.n[k] += q->n[k];
                            sum.tu[k] += q->tu[k];
                        }
                        sum.expo += q->expo;
                        sum.lift += q->lift;
                        cnt++;
                    }
                if (!cnt) continue;
                for (k = 0; k < 3; k++) {
                    e->p[k] = sum.p[k] / cnt;
                    e->n[k] = sum.n[k] / cnt;
                    e->tu[k] = sum.tu[k] / cnt;
                }
                e->expo = sum.expo / cnt;
                e->lift = sum.lift / cnt;
                e->on = pass == 0 ? 3 : 2;
            }
        for (i = 0; i < N * N; i++)
            if (tx[i].on == 3 && pass == 1) tx[i].on = 2;
    }
    /* the five maps */
    for (i = 0; i < N * N; i++) {
        const RgTexel *e = &tx[i];
        uint8_t *a0 = buf[0] + (size_t)i * 4, *a1 = buf[1] + (size_t)i * 4, *a2 = buf[2] + (size_t)i * 4, *a3 = buf[3] + (size_t)i * 4,
                *a4 = buf[4] + (size_t)i * 4;
        float tl = v3len(e->tu);
        memset(a0, 0, 4);
        memset(a1, 0, 4);
        memset(a2, 0, 4);
        memset(a3, 0, 4);
        memset(a4, 0, 4);
        if (!e->on) continue;
        if (e->on == 1) {
            esum += e->expo;
            en++;
        }
        for (k = 0; k < 3; k++) {
            unsigned q = (unsigned)(rg_sat((e->p[k] - lo[k]) / (hi[k] - lo[k])) * 65535.0f + 0.5f);
            a0[k] = (uint8_t)(q >> 8);
            a1[k] = (uint8_t)(q & 255u);
            a2[k] = (uint8_t)(rg_sat(e->n[k] * 0.5f + 0.5f) * 255.0f + 0.5f);
            a3[k] = (uint8_t)(rg_sat((tl > 1e-9f ? e->tu[k] / tl : 0.0f) * 0.5f + 0.5f) * 255.0f + 0.5f);
        }
        a0[3] = e->on == 1 ? 255 : 0;
        a1[3] = (uint8_t)(rg_sat(e->expo) * 255.0f + 0.5f);
        a2[3] = (uint8_t)(rg_sat(1.0f - dist[i] / (3.0f * RG_EDGE)) * 255.0f + 0.5f);
        a3[3] = (uint8_t)(rg_sat(tl / (2.0f * g->kmean)) * 255.0f + 0.5f);
        a4[0] = g->open ? 255 : 0;
        a4[1] = (uint8_t)(rg_sat(0.5f + 0.5f * e->lift) * 255.0f + 0.5f);
        /* B: none (until 4 December 2026 the wipers' sweep, fixed here when the maps were made: the wiper tool's
           changes and a file's blades then wiped only within the sweep of the maps' making; the backend now tests each
           wiper at the place itself, as it is each frame) */
        a4[2] = 0;
        a4[3] = 0;
    }
    memset(&g->maps, 0, sizeof(g->maps));
    for (k = 0; k < 5 && ok; k++) {
        GlTex tt = gfx_tex_rgba(buf[k], N, N, 0);
        g->maps.tex[k] = tt.tex;
        if (!tt.tex || tt.w != N) ok = 0;
    }
    if (!ok) {
        for (k = 0; k < 5; k++)
            if (g->maps.tex[k]) gfx_tex_free(g->maps.tex[k]);
        memset(&g->maps, 0, sizeof(g->maps));
        goto done;
    }
    memcpy(g->maps.lo, lo, sizeof(lo));
    memcpy(g->maps.hi, hi, sizeof(hi));
    g->maps.s = g->s;
    g->maps.kmean = g->kmean;
    g->maps.area = g->area;
    memcpy(g->maps.lift, lc, sizeof(lc));
    g->maps.lift[3] = lr;
    g->maps.open = g->open;
    g->maps.expo = en > 0 ? (float)(esum / en) : 0.0f;
    g->maps_made = 1;
    *out = g->maps;
    snprintf(line, sizeof(line), "rain on the cars: the windscreen's fixed maps made (%d x %d, %d triangles, %.1f ms)", N, N, g->ncorner / 3,
             (double)(prof_now() - t0) * 1e-3);
    glview_log(line);
done:
    free(tx);
    free(dist);
    for (k = 0; k < 5; k++) free(buf[k]);
    return ok;
}

/* ---- the windscreen's water each frame (rainfx.h rainfx_glass_frame) ---- */

#define RG_PLACES 40960
#define RG_SPRAY 1024

static struct {
    int id;                    /* the active car's draw id */
    RainGlassModel *seen;      /* its unwrap as spin.c drew it, at frame seen_frame */
    float pos[3], rot[9];
    unsigned seen_frame;
    RainGlassModel *g;         /* the glass whose maps are made */
    RainGlassMaps maps;
    RainGlassModel *failed;    /* its maps could not be made: not tried again */
    unsigned frame;
    int live, inside;
    float tm[4];               /* the timers' fractions */
    float dry;                 /* seconds without rain nor wetness */
    int kin;                   /* its kinematics known */
    float kpos[3], vel[3], vprev[3], acc[3];
    float phase, mouth[3];
    int have_mouth;
    uint32_t rng;
    int ring;
    float spray[RG_SPRAY * 8];
    float own[2 * RAIN_WIPERS]; /* its model's own wipers' angles (rainfx_wipers_now), when own_ok */
    int own_ok;
    float wang[RAIN_WIPERS];   /* its wipers' angles at the last frame */
    int wseen;
} G = {.dry = 1e9f, .rng = 0x9E3779B9u};

static void glass_forget(RainGlassModel *g) {
    if (G.seen == g) G.seen = 0;
    if (G.failed == g) G.failed = 0;
    if (G.g == g) {
        G.g = 0;
        G.live = 0;
        /* (the backend lets its pictures go at the next frame: no glass given) */
    }
}

static uint32_t rg_rand(void) {
    G.rng ^= G.rng << 13;
    G.rng ^= G.rng >> 17;
    G.rng ^= G.rng << 5;
    return G.rng;
}

static float rg_unit(void) {
    return (float)(rg_rand() >> 8) * (1.0f / 16777216.0f);
}

void rainfx_glass_seen(int id, RainGlassModel *g, const float pos[3], const float rot[9], const float *own) {
    if (!g || id != G.id || !pos || !rot) return;
    G.seen = g;
    memcpy(G.pos, pos, sizeof(G.pos));
    memcpy(G.rot, rot, sizeof(G.rot));
    G.seen_frame = G.frame;
    G.own_ok = own != 0;
    if (own) memcpy(G.own, own, sizeof(G.own));
}

/* ---- the wipers' motion (rainfx.h; ~Rain Wipers) ---- */

#define RG_WSLOTS 136 /* the draw ids -2 .. 133 */

static struct {
    double clock;   /* the sky's clock it was moved to */
    float phase;    /* in its cycle (0 parked) */
    float parked;   /* how long it has stood parked (s) */
    float wait;     /* the start's delay left (s) */
    int started;
    double run;     /* the cycles run since it started (a delayed blade's phase) */
} g_ws[RG_WSLOTS];

static void glass_wipers_save(RainGlassModel *g) {
    if (g->dsaved) return;
    memcpy(g->dwp, g->wp, sizeof(g->dwp));
    g->dnwp = g->nwp;
    g->dsaved = 1;
}

void rainfx_glass_set_wipers(RainGlassModel *g, const RainWiper *w, int n, float period) {
    int k;
    if (!g || !w || n <= 0) return;
    if (n > RAIN_WIPERS) n = RAIN_WIPERS;
    glass_wipers_save(g);
    memcpy(g->wp, w, sizeof(RainWiper) * (size_t)n);
    g->nwp = n;
    /* own: one of them the game's (its angles the model's) */
    g->own = 0;
    for (k = 0; k < n; k++) g->own |= w[k].law == 1;
    g->fperiod = period > 0.0f ? period : 0.0f;
}

void rainfx_glass_reset_wipers(RainGlassModel *g) {
    if (!g || !g->dsaved) return;
    memcpy(g->wp, g->dwp, sizeof(g->wp));
    g->nwp = g->dnwp;
    g->own = 0;
    g->fperiod = 0.0f;
}

int rainfx_glass_deduced(const RainGlassModel *g, RainWiper out[RAIN_WIPERS]) {
    const RainWiper *w = g && g->dsaved ? g->dwp : g ? g->wp : 0;
    int n = !g ? 0 : g->dsaved ? g->dnwp : g->own ? 0 : g->nwp;
    if (n <= 0) return 0;
    if (n > RAIN_WIPERS) n = RAIN_WIPERS;
    memcpy(out, w, sizeof(RainWiper) * (size_t)n);
    return n;
}

int rainfx_glass_wipers(const RainGlassModel *g, RainWiper out[RAIN_WIPERS]) {
    if (!g || g->nwp <= 0 || !port_on(PORT_RAIN_WIPERS) || !port_on(PORT_RAIN_WINDSCREEN)) return 0;
    memcpy(out, g->wp, sizeof(RainWiper) * (size_t)g->nwp);
    return g->nwp;
}

int rainfx_glass_nearest(const RainGlassModel *g, const float p[3], float q[3]) {
    float best = 1e30f;
    int t, k, hit = 0;
    if (!g || !g->corner) return 0;
    for (t = 0; t + 2 < g->ncorner; t += 3) {
        const float *a = g->corner + (size_t)t * RG_CORNER + 2, *b = a + RG_CORNER, *c = b + RG_CORNER;
        float wb, wc, d = tri_closest(p, a, b, c, &wb, &wc);
        if (d < best) {
            best = d;
            for (k = 0; k < 3; k++) q[k] = a[k] + (b[k] - a[k]) * wb + (c[k] - a[k]) * wc;
            hit = 1;
        }
    }
    return hit;
}

int rainfx_wipers_now(int id, const RainGlassModel *g, const float *own, RainWiperNow out[RAIN_WIPERS]) {
    const RainFxNow *w = rainfx_now();
    int k, slot = id + 2;
    float T, dt, share;
    if (!g || g->nwp <= 0 || !port_on(PORT_RAIN_WIPERS) || !port_on(PORT_RAIN_WINDSCREEN)) return 0;
    if (g->own) {
        int port = 0;
        /* the game's: as it turns them, from their first angle to their second at an even speed and back */
        for (k = 0; k < g->nwp; k++) {
            const RainWiper *wp = &g->wp[k];
            float a = own ? own[k * 2] - wp->a0 : 0.0f, f;
            if (wp->law != 1) {
                port = 1;
                continue;
            }
            a = a < 0.0f ? 0.0f : a > wp->sweep ? wp->sweep : a;
            f = wp->sweep > 0.0f ? a / wp->sweep : 0.0f;
            out[k].angle = a;
            out[k].phase = own && own[k * 2 + 1] > 0.5f ? 1.0f - 0.5f * f : 0.5f * f;
            out[k].period = wp->rate > 0.0f ? 2.0f * wp->sweep / wp->rate : 0.0f;
            out[k].parked = 0.0f;
        }
        if (!port) return g->nwp;
    }
    if (slot < 0 || slot >= RG_WSLOTS) return 0;
    T = g->fperiod > 0.0f ? g->fperiod : w->wipe_period > 0.0f ? w->wipe_period : 2.0f;
    /* each car's own share of a cycle before it starts (the port's: the field's wipers out of step) */
    share = (float)(slot + 1) * 0.61803399f;
    share -= floorf(share);
    if (!g_ws[slot].started || w->clock < g_ws[slot].clock) {
        g_ws[slot].started = 1;
        g_ws[slot].clock = w->clock;
        g_ws[slot].phase = 0.0f;
        g_ws[slot].parked = 1e4f;
        g_ws[slot].wait = share * T;
        g_ws[slot].run = 0.0;
    }
    dt = (float)(w->clock - g_ws[slot].clock);
    dt = dt < 0.0f ? 0.0f : dt > 0.25f ? 0.25f : dt;
    g_ws[slot].clock = w->clock;
    if (dt > 0.0f) {
        if (w->wipe) {
            if (g_ws[slot].phase <= 0.0f && g_ws[slot].wait > 0.0f) {
                g_ws[slot].wait -= dt;
                g_ws[slot].parked += dt;
            } else {
                g_ws[slot].phase += dt / T;
                g_ws[slot].phase -= floorf(g_ws[slot].phase);
                g_ws[slot].parked = 0.0f;
                g_ws[slot].run += (double)(dt / T);
            }
        } else {
            /* off: the cycle finished, then parked */
            g_ws[slot].wait = share * T;
            if (g_ws[slot].phase > 0.0f) {
                g_ws[slot].phase += dt / T;
                g_ws[slot].run += (double)(dt / T);
                if (g_ws[slot].phase >= 1.0f) g_ws[slot].phase = 0.0f;
                g_ws[slot].parked = 0.0f;
            } else {
                g_ws[slot].parked += dt;
                g_ws[slot].run = 0.0;
            }
        }
    }
    for (k = 0; k < g->nwp; k++) {
        float ph = g_ws[slot].phase;
        if (g->wp[k].law == 1) continue;
        /* a blade of a wiper file behind the others (Delay=): its own phase, parked until its wait has run */
        if (g->wp[k].delay > 0.0f && ph > 0.0f) {
            double r = g_ws[slot].run - (double)(g->wp[k].delay / T);
            ph = r <= 0.0 ? 0.0f : (float)(r - floor(r));
        }
        out[k].angle = g->wp[k].sweep * 0.5f * (1.0f - cosf(6.2831853f * ph));
        out[k].phase = ph;
        out[k].period = T;
        out[k].parked = ph > 0.0f ? 0.0f : g_ws[slot].parked;
    }
    return g->nwp;
}

/* A box along stations (4 corners each, from v0): its sides between each two, its ends closed. */
static int box_faces(uint16_t *idx, int ni, int icap, int v0, int stations) {
    int s, f;
    for (s = 0; s + 1 < stations; s++)
        for (f = 0; f < 4; f++) {
            int a = v0 + s * 4 + f, b = v0 + s * 4 + (f + 1) % 4;
            if (ni + 6 > icap) return ni;
            idx[ni++] = (uint16_t)a;
            idx[ni++] = (uint16_t)b;
            idx[ni++] = (uint16_t)(b + 4);
            idx[ni++] = (uint16_t)a;
            idx[ni++] = (uint16_t)(b + 4);
            idx[ni++] = (uint16_t)(a + 4);
        }
    for (s = 0; s < 2; s++) {
        int e = v0 + (s ? (stations - 1) * 4 : 0);
        if (ni + 6 > icap) return ni;
        idx[ni++] = (uint16_t)e;
        idx[ni++] = (uint16_t)(e + 1);
        idx[ni++] = (uint16_t)(e + 2);
        idx[ni++] = (uint16_t)e;
        idx[ni++] = (uint16_t)(e + 2);
        idx[ni++] = (uint16_t)(e + 3);
    }
    return ni;
}

int rainfx_wipers_mesh(const RainGlassModel *g, const RainWiperNow *now, float *xyz, int cap, uint16_t *idx, int icap) {
    int k, i, j, nv = 0, ni = 0;
    if (!g || !g->wgrid || !now) return 0;
    for (k = 0; k < g->nwp; k++) {
        const RainWiper *w = &g->wp[k];
        float z0[3], dir[3], side[3], ca = cosf(now[k].angle), sa = sinf(now[k].angle);
        /* the game's are the model's own pieces, drawn with it */
        if (w->law == 1) continue;
        /* the blade (9 stations along the glass, 18 mm wide, 14 mm high) and the arm (from the pivot to the blade's
           middle, 2 cm over the glass, 14 mm wide, 12 mm high) */
        static const int stations[2] = {9, 2};
        v3cross(w->axis, w->ref, z0);
        for (i = 0; i < 3; i++) dir[i] = ca * w->ref[i] + sa * z0[i];
        v3cross(w->flat ? w->axis : g->wn, dir, side);
        v3norm(side);
        for (j = 0; j < 2; j++) {
            int v0 = nv, st = stations[j];
            if (nv + st * 4 > cap) return ni;
            for (i = 0; i < st; i++) {
                float r = j == 0 ? w->r0 + (w->r1 - w->r0) * (float)i / (float)(st - 1) : (i == 0 ? 0.0f : 0.5f * (w->r0 + w->r1));
                float q[3], d[3], x, u, h, base[3], hw = j == 0 ? 0.009f : 0.007f, lo = j == 0 ? 0.0015f : 0.016f, hi = j == 0 ? 0.0155f : 0.028f;
                int c, m;
                for (m = 0; m < 3; m++) q[m] = w->pivot[m] + dir[m] * r;
                if (w->flat) {
                    /* its own glass (a wiper file's): on the plane across its axis through its pivot, either side */
                    memcpy(base, q, sizeof(base));
                    lo = -hi;
                } else {
                    v3sub(q, g->wc, d);
                    x = v3dot(d, g->wx);
                    u = v3dot(d, g->wu);
                    h = wiper_height(g, x, u);
                    for (m = 0; m < 3; m++) base[m] = g->wc[m] + g->wx[m] * x + g->wu[m] * u + g->wn[m] * h;
                }
                for (c = 0; c < 4; c++) {
                    float sd = (c == 0 || c == 3) ? -hw : hw, up = c < 2 ? lo : hi;
                    for (m = 0; m < 3; m++) xyz[(size_t)nv * 3 + m] = base[m] + side[m] * sd + (w->flat ? w->axis[m] : g->wn[m]) * up;
                    nv++;
                }
            }
            ni = box_faces(idx, ni, icap, v0, st);
        }
    }
    return ni;
}

int rainfx_glass_on(int id, const RainGlassModel *g) {
    return G.live && g && id == G.id && g == G.g;
}

int rainfx_glass_cabin(void) {
    return G.live && G.inside && !G.maps.open;
}

int rainfx_glass_closed(int id) {
    return G.live && G.id == id ? !G.maps.open : -1;
}

/* world -> car (the rows are the car's axes) */
static void to_car(const float *rot, const float *w, float *c) {
    int k;
    for (k = 0; k < 3; k++) c[k] = rot[k * 3] * w[0] + rot[k * 3 + 1] * w[1] + rot[k * 3 + 2] * w[2];
}

int rainfx_glass_cabin_holds(const float p[3]) {
    float d[3], c[3];
    int k;
    if (!rainfx_glass_cabin()) return 0;
    for (k = 0; k < 3; k++) d[k] = p[k] - G.pos[k];
    to_car(G.rot, d, c);
    return c[0] > G.maps.lo[0] && c[0] < G.maps.hi[0] && c[2] > G.maps.lo[2] && c[2] < G.maps.hi[2] && c[1] < G.maps.hi[1] &&
           c[1] > G.maps.lo[1] - 0.3f;
}

void rainfx_glass_frame(int id, int inside, const float eye[3]) {
    const RainFxNow *w = rainfx_now();
    GfxRainGlass gg;
    RainGlassModel *g;
    float dt = w->dt, vc[3], ac[3], air[3], down[3] = {0.0f, -1.0f, 0.0f}, gc[3], rv[3], v, la, c, Eg, A, ratio, n, open;
    int k, reset = 0, emit;
    static const float rate[4] = {40.0f, 5.0f, 2.5f, 0.5f};
    if (!port_on(PORT_RAIN_WINDSCREEN) || !port_on(PORT_RAIN_CAR_WET) || !gfx_rain_able()) return;
    G.frame++;
    G.inside = inside;
    if (id != G.id) {
        G.id = id;
        G.seen = 0;
    }
    g = G.seen && G.seen_frame + 2 >= G.frame ? G.seen : 0;
    G.dry = (w->I > 0.0f || w->W > 0.0f) ? 0.0f : G.dry + dt;
    if (g != G.g || G.dry > 60.0f || !g) {
        if (G.g) rainfx_glass_maps_free(G.g);
        G.g = 0;
    }
    if (!g || G.dry > 60.0f || g == G.failed) {
        if (G.live) {
            memset(&gg, 0, sizeof(gg));
            gfx_rain_glass(&gg);
            G.live = 0;
        }
        return;
    }
    if (!G.g) {
        if (!rainfx_glass_maps(g, &G.maps)) {
            G.failed = g;
            return;
        }
        G.g = g;
        reset = 1;
        G.kin = 0;
        G.have_mouth = 0;
        memset(G.tm, 0, sizeof(G.tm));
    }
    /* the car's velocity and accelerations from its places (world), smoothed */
    if (dt > 0.0f) {
        if (G.kin) {
            float kv = 1.0f - expf(-dt / 0.05f), ka = 1.0f - expf(-dt / 0.15f);
            for (k = 0; k < 3; k++) {
                float vn = (G.pos[k] - G.kpos[k]) / dt;
                G.vprev[k] = G.vel[k];
                G.vel[k] += (vn - G.vel[k]) * kv;
                G.acc[k] += ((G.vel[k] - G.vprev[k]) / dt - G.acc[k]) * ka;
            }
            /* a jump (a replay's seek, a reset to the pits): measured anew */
            if (sqrtf(G.vel[0] * G.vel[0] + G.vel[1] * G.vel[1] + G.vel[2] * G.vel[2]) > 150.0f) G.kin = 0;
        }
        if (!G.kin) {
            memset(G.vel, 0, sizeof(G.vel));
            memset(G.acc, 0, sizeof(G.acc));
            G.kin = 1;
        }
        memcpy(G.kpos, G.pos, sizeof(G.kpos));
    }
    to_car(G.rot, G.vel, vc);
    to_car(G.rot, G.acc, ac);
    to_car(G.rot, down, gc);
    v = sqrtf(vc[0] * vc[0] + vc[1] * vc[1] + vc[2] * vc[2]);
    for (k = 0; k < 3; k++) air[k] = -vc[k];
    memset(&gg, 0, sizeof(gg));
    for (k = 0; k < 5; k++) gg.maps[k] = G.maps.tex[k];
    gg.reset = reset;
    gg.s = G.maps.s;
    gg.kmean = G.maps.kmean;
    gg.dt = dt;
    gg.t = (float)fmod(w->clock, 1000.0);
    for (k = 0; k < 4; k++) {
        G.tm[k] += dt * rate[k];
        gg.steps[k] = floorf(G.tm[k]);
        G.tm[k] -= gg.steps[k];
    }
    gg.I = w->I;
    gg.W = w->W;
    gg.D = w->D;
    gg.q = w->q;
    memcpy(gg.lo, G.maps.lo, sizeof(gg.lo));
    memcpy(gg.hi, G.maps.hi, sizeof(gg.hi));
    /* the open sky over the car (~Rain Shelter's map at its top) */
    {
        float top[3];
        for (k = 0; k < 3; k++) top[k] = G.pos[k] + G.rot[3 + k] * G.maps.hi[1];
        open = water_open(top[0], top[1], top[2]);
    }
    gg.open = open;
    gg.open_cockpit = G.maps.open && port_on(PORT_RAIN_CAR_DRIPS);
    /* the emission */
    c = w->I * 5.0f;
    c = c < 0.0f ? 0.0f : c > 1.0f ? 1.0f : c;
    Eg = 2.0f * G.maps.expo * open;
    Eg = Eg > 1.0f ? 1.0f : Eg;
    A = 2.0f * c / (c + 1.0f) * Eg;
    ratio = sqrtf(w->fall * w->fall + v * v) / w->fall;
    if (ratio < A) ratio = A;
    n = ceilf((22500.0f + 45000.0f * A) * dt * (ratio > 1.0f ? 1.0f : ratio) / (gg.s * gg.s));
    la = 120.0f * dt;
    n *= la > 1.0f ? 1.0f : la;
    emit = n < 1.0f ? (rg_unit() < n ? 1 : 0) : (int)n;
    if (w->I <= 0.0f) emit = 0;
    gg.emit = emit > RG_PLACES ? RG_PLACES : emit;
    gg.ring = G.ring;
    G.ring = (G.ring + gg.emit) % RG_PLACES;
    gg.A = A;
    gg.p_land = w->q * Eg;
    gg.p_speed = (ratio - 1.0f) / ratio;
    gg.p_fresh = 1.111f - 0.02f * v;
    gg.p_fresh = gg.p_fresh < 0.0f ? 0.0f : gg.p_fresh > 1.0f ? 1.0f : gg.p_fresh;
    gg.budget = (0.4f + 0.6f * (w->I > 1.0f ? 1.0f : w->I)) * 40000.0f;
    /* the rain's way against the car (world: falling, the car's velocity taken off), in the car's frame */
    {
        float rw[3] = {-G.vel[0], -w->fall - G.vel[1], -G.vel[2]}, l;
        to_car(G.rot, rw, rv);
        l = sqrtf(rv[0] * rv[0] + rv[1] * rv[1] + rv[2] * rv[2]);
        for (k = 0; k < 3; k++) gg.rain[k] = l > 1e-4f ? rv[k] / l : (k == 1 ? -1.0f : 0.0f);
        gg.rain[3] = w->fall;
    }
    /* the force on the water (g): the gravity, 0.8 of the car's accelerations against it, the air */
    for (k = 0; k < 3; k++) gg.force[k] = gc[k] - 0.8f * ac[k] / 9.81f + 0.0005f * air[k] * v;
    memcpy(gg.air, air, sizeof(air));
    gg.air[3] = v;
    gg.up[1] = 1.0f;
    /* the spray of the car ahead */
    gg.nspray = splash_spray_near(G.pos, G.rot, G.vel, G.maps.lo, G.maps.hi, G.spray, RG_SPRAY);
    gg.spray = G.spray;
    {
        float box = (G.maps.hi[0] - G.maps.lo[0]) * (G.maps.hi[2] - G.maps.lo[2]), st = 0.0f;
        for (k = 0; k < gg.nspray; k++) {
            float r = G.spray[k * 8 + 3], sh = 3.14159265f * r * r / (box > 0.01f ? box : 0.01f);
            st += G.spray[k * 8 + 7] * (sh > 1.0f ? 1.0f : sh);
        }
        gg.up[3] = st > 1.0f ? 1.0f : st;
    }
    /* the breath (~Rain Breath Fog): the mouth 0.1 m ahead of the eye (the car's -z ahead), from the cockpit */
    if (inside && eye) {
        float d[3];
        for (k = 0; k < 3; k++) d[k] = eye[k] - G.pos[k];
        to_car(G.rot, d, G.mouth);
        G.mouth[2] -= 0.1f;
        G.have_mouth = 1;
    }
    if (G.have_mouth && port_on(PORT_RAIN_BREATH_FOG)) {
        const float b = 0.5f;
        float ex, sp = 2.0f - 0.18f * v;
        G.phase += dt * (3.14159265f * b + 1.5707963f * (1.0f - b));
        G.phase = fmodf(G.phase, 6.2831853f);
        ex = sinf(G.phase);
        ex = 0.2f * (ex > 0.0f ? ex : 0.0f);
        memcpy(gg.mouth, G.mouth, sizeof(G.mouth));
        gg.mouth[3] = ex * (sp < 0.0f ? 0.0f : sp > 1.0f ? 1.0f : sp);
    }
    /* the wipers (~Rain Wipers): each its sweep's frame, its angle at the last frame and now (the backend wipes the
       whole sector between them: no blade's place skipped however far it turned) */
    {
        RainWiper wp[RAIN_WIPERS];
        RainWiperNow wn[RAIN_WIPERS];
        int nw = rainfx_glass_wipers(g, wp), nn = nw > 0 ? rainfx_wipers_now(G.id, g, G.own_ok ? G.own : 0, wn) : 0;
        if (nn < nw) nw = nn;
        for (k = 0; k < nw; k++) {
            float *b = &gg.wipe[k][0][0];
            memcpy(b, wp[k].pivot, 3 * sizeof(float));
            b[3] = wp[k].r0;
            memcpy(b + 4, wp[k].axis, 3 * sizeof(float));
            b[7] = wp[k].r1;
            memcpy(b + 8, wp[k].ref, 3 * sizeof(float));
            b[11] = wp[k].sweep;
            b[12] = reset || !G.wseen ? wn[k].angle : G.wang[k];
            b[13] = wn[k].angle;
            b[14] = wp[k].half;
            b[15] = wp[k].tol;
            gg.wipe_line[k][0] = wp[k].off;
            if (fabsf(b[13] - b[12]) > 1e-6f) gg.wipe_moving = 1;
            G.wang[k] = wn[k].angle;
        }
        G.wseen = nw > 0;
        gg.nwipe = nw;
    }
    gg.seed = (float)(rg_rand() & 0xFFFFFFu);
    gfx_rain_glass(&gg);
    G.live = 1;
    /* ~Rain Car Drips: the drops that reached an open edge of the glass (the backend's list, read back a few frames
       later) go on as the cars' 3D drops (the spec's 12.1, step 7) */
    if (G.maps.open && dt > 0.0f) {
        float esc[64 * 8];
        int ne = gfx_rain_glass_escaped(esc, 64);
        if (ne > 0) rainfx_drips_glass(G.id, G.pos, G.rot, G.vel, esc, ne);
    }
}