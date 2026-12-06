/* SPDX-License-Identifier: GPL-3.0-or-later AND MIT */
/* Parts derived from DirectXTex (BC.cpp; Copyright (c) Microsoft Corporation, MIT licence): THIRD_PARTY_NOTICES.md. */
/* The DXT1 / DXT5 encoder and the triangle filter of D3DX (d3dx9_30), as the system's DLL computes them.

   The encoder is the one Microsoft publishes in DirectXTex (BC.cpp, MIT licence: endpoints fitted by Newton's method on
   the line through the block, the alpha fitted on 6 or 8 steps), with what d3dx9_30 does differently, measured as a
   black box (scratch probes: d3dxprobe, fputrace; docs/PORTING.md "DXT encoder and D3DX's filter"):
   - the alpha fit moves its ends the wrong way (point minus step) and weighs its top step 8/7;
   - the fit of the axis sums the first of its four diagonals as r + (g + b);
   - the index stage reads the texels as converted (byte times 1/255), not the alpha quantized to 8 bits;
   - the arithmetic is x87 at 24 bits of precision (Direct3D 9 sets it when rFactor makes its device, without
     D3DCREATE_FPU_PRESERVE, sub_5F0830): the loops that convert floats to integers run with rounding toward zero (the
     control word set around them), the rest rounds to nearest. Here: float operations (nearest) and their copies that
     round toward zero, in software (exact on any IEEE machine) or, five times faster, with the machine's own rounding
     mode around the same loops, used once a check has shown it gives the software's blocks (d3dxdxt_core.h holds the
     encoder, compiled once for each). */
#include "d3dxdxt.h"

#include <fenv.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- rounding toward zero ---- */

/* An exact double cut to float toward zero (its 29 low bits dropped; normal floats only, as everything here). */
static float ztrunc(double d) {
    union {
        double d;
        uint64_t u;
    } v;
    v.d = d;
    v.u &= ~(uint64_t)0x1FFFFFFFu;
    return (float)v.d;
}
static float zmul(float a, float b) { return ztrunc((double)a * (double)b); } /* exact in double */
static float zdiv(float a, float b) { return ztrunc((double)a / (double)b); } /* never within a double's rounding of a float */
static float zadd(float a, float b) {
    double s = (double)a + (double)b, bb = s - (double)a, err = ((double)a - (s - bb)) + ((double)b - bb);
    union {
        double d;
        uint64_t u;
    } v;
    v.d = s;
    /* The rounded sum is a float but the exact one is a little nearer zero: the float below. */
    if (err != 0.0 && (v.u & 0x1FFFFFFFu) == 0 && ((err < 0.0) != (s < 0.0))) return nextafterf((float)s, 0.0f);
    return ztrunc(s);
}
static float zsub(float a, float b) { return zadd(a, -b); }
/* (int)(v * k + 0.5) in a loop that converts. */
static int zq(float v, float k) { return (int)zadd(zmul(v, k), 0.5f); }

/* Nearest: plain float operations, one at a time (the build has no fused or reassociated float arithmetic). */
static float nadd(float a, float b) { return a + b; }
static float nsub(float a, float b) { return a - b; }
static float nmul(float a, float b) { return a * b; }
static float ndiv(float a, float b) { return a / b; }

typedef struct {
    float r, g, b;
} C3;

static const C3 LUM = {0.2125f / 0.7154f, 1.0f, 0.0721f / 0.7154f};
static const C3 LUMINV = {0.7154f / 0.2125f, 1.0f, 0.7154f / 0.0721f};
/* D3DX's constants, compile-time values (never computed under another rounding). */
static const float K1_31 = 1.0f / 31.0f, K1_63 = 1.0f / 63.0f, K1_255 = 1.0f / 255.0f, K1_3 = 1.0f / 3.0f, K2_3 = 2.0f / 3.0f,
                   K1_5 = 1.0f / 5.0f, K1_7 = 1.0f / 7.0f;

float d3dx_unorm8(unsigned v) { return (float)v * K1_255; }

void d3dx_unorm_table(int bits, float table[256]) {
    int e;
    for (e = 0; e < 256; e++) {
        if (bits >= 8 || bits <= 0) table[e] = d3dx_unorm8((unsigned)e);
        else table[e] = (float)(e >> (8 - bits)) * (1.0f / (float)((1 << bits) - 1));
    }
}

/* ---- the encoder: in software ---- */

#define ENC(n) n##_sw
#define RZ_ON
#define RZ_OFF
#include "d3dxdxt_core.h"
#undef ENC
#undef RZ_ON
#undef RZ_OFF

/* ---- the encoder: the machine's rounding mode around the loops that convert ---- */

/* Each operation fenced (its operands and its result pass through an empty volatile asm, which keeps its place among the
   fesetround calls): none can be moved across a change of rounding (GCC moves plain float operations across calls, even
   with -frounding-math). */
#if defined(__arm__)
#define FENCE(x) __asm__ volatile("" : "+t"(x))
#elif defined(__x86_64__) || defined(__i386__)
#define FENCE(x) __asm__ volatile("" : "+x"(x))
#else
#define FENCE(x) __asm__ volatile("" : "+m"(x))
#endif
static float hw_add(float a, float b) {
    float r;
    FENCE(a);
    FENCE(b);
    r = a + b;
    FENCE(r);
    return r;
}
static float hw_sub(float a, float b) { return hw_add(a, -b); }
static float hw_mul(float a, float b) {
    float r;
    FENCE(a);
    FENCE(b);
    r = a * b;
    FENCE(r);
    return r;
}
static float hw_div(float a, float b) {
    float r;
    FENCE(a);
    FENCE(b);
    r = a / b;
    FENCE(r);
    return r;
}
static int hw_q(float v, float k) { return (int)hw_add(hw_mul(v, k), 0.5f); }
#define ENC(n) n##_hw
#if defined(__x86_64__)
/* x86-64: the floats are SSE's, whose rounding is MXCSR's (bits 13-14): set directly, about seven times cheaper than
   fesetround, which also sets the unused x87 word and asks the CPU for SSE at each call (the encoder sets it a dozen
   times a block). The check below still decides whether this copy is used. */
#include <xmmintrin.h>
#define RZ_ON _mm_setcsr((_mm_getcsr() & ~0x6000u) | 0x6000u)
#define RZ_OFF _mm_setcsr(_mm_getcsr() & ~0x6000u)
#else
#define RZ_ON fesetround(FE_TOWARDZERO)
#define RZ_OFF fesetround(FE_TONEAREST)
#endif
/* the operations that round to nearest are fenced too: none may slip into a loop that rounds toward zero */
#define nadd(a, b) hw_add(a, b)
#define nsub(a, b) hw_sub(a, b)
#define nmul(a, b) hw_mul(a, b)
#define ndiv(a, b) hw_div(a, b)
#define zadd(a, b) hw_add(a, b)
#define zsub(a, b) hw_sub(a, b)
#define zmul(a, b) hw_mul(a, b)
#define zdiv(a, b) hw_div(a, b)
#define zq(v, k) hw_q(v, k)
#include "d3dxdxt_core.h"
#undef ENC
#undef RZ_ON
#undef RZ_OFF
#undef zadd
#undef zsub
#undef zmul
#undef zdiv
#undef zq
#undef nadd
#undef nsub
#undef nmul
#undef ndiv

/* The machine's copy is used once it gives the software's blocks on 1200 blocks made to fall on the encoder's ties
   (two-value blocks, ramps, near-flat blocks, alphas at 0 and 255): a compiler that moved an operation across a change
   of rounding, or a machine without the mode, fails it and the software runs. */
static int g_machine = -1;
/* The hash of the software copy's blocks of the check on the PC (bit for bit with d3dx9_30): a machine that finds
   another number computes the software copy differently. */
#define D3DX_CHECK_HASH 0x8a48862fu
static char g_mismatch[320];
const char *d3dx_dxt_mismatch(void) { return g_mismatch; }

static int machine_ok(void) {
    uint32_t r = 0x2545F491u, hash = 2166136261u;
    int n, differ = 0;
    char first[120] = "";
    for (n = 0; n < 600; n++) {
        float px[16][4];
        uint8_t a[16], b[16];
        unsigned base[4], v[3][4];
        int k, c, dxt5;
        for (c = 0; c < 4; c++) {
            r = r * 1664525u + 1013904223u, base[c] = (r >> 24) & 255u;
            for (k = 0; k < 3; k++) r = r * 1664525u + 1013904223u, v[k][c] = (r >> 24) & 255u;
        }
        for (k = 0; k < 16; k++) {
            for (c = 0; c < 4; c++) {
                unsigned x;
                r = r * 1664525u + 1013904223u;
                switch (n % 6) {
                case 0: x = (r >> 24) & 255u; break;                                  /* noise */
                case 1: x = v[(r >> 30) & 1u][c]; break;                              /* two values */
                case 2: x = base[c] + (unsigned)k * ((v[0][c] >> 4) + 1u); break;      /* ramps */
                case 3: x = base[c] + ((r >> 28) & 7u); break;                        /* near flat */
                case 4: x = c == 3 ? ((r >> 30) == 0 ? 0u : (r >> 30) == 1 ? 255u : v[0][3]) : v[(r >> 29) % 3u][c]; break;
                default: x = v[(r >> 29) % 3u][c]; break;                             /* three values */
                }
                px[k][c] = d3dx_unorm8(x & 255u);
            }
        }
        for (dxt5 = 0; dxt5 < 2; dxt5++) {
            int j, len = dxt5 ? 16 : 8;
            block_sw((const float (*)[4])px, dxt5, a);
            block_hw((const float (*)[4])px, dxt5, b);
            /* the software copy's blocks hashed (FNV-1a): the same number on every machine */
            for (j = 0; j < len; j++) hash = (hash ^ a[j]) * 16777619u;
            if (memcmp(a, b, (size_t)len) != 0 && differ++ == 0) {
                char *o = first;
                o += sprintf(o, ", the first: block %d DXT%d software ", n, dxt5 ? 5 : 1);
                for (j = 0; j < len; j++) o += sprintf(o, "%02x", a[j]);
                o += sprintf(o, " machine ");
                for (j = 0; j < len; j++) o += sprintf(o, "%02x", b[j]);
            }
        }
    }
    snprintf(g_mismatch, sizeof(g_mismatch), "D3DX's encoder check: 1200 blocks, software copy %08x (the PC's: %08x), %d differ with the machine's rounding%s",
             (unsigned)hash, D3DX_CHECK_HASH, differ, first);
    return differ == 0;
}

int d3dx_dxt_rounding_mode(void) {
    /* bit 0: a division, 1: a product, 2: a sum rounded toward zero once asked (1/3, 0.1 x 0.1, 1 - 1e-8: each rounds away from zero to nearest) */
    volatile float a = 1.0f, b = 3.0f, c = 0.1f, d = 0.1f, e = 1.0f, f = 1e-8f, z[3], n[3];
    fesetround(FE_TOWARDZERO);
    z[0] = a / b, z[1] = c * d, z[2] = e - f;
    fesetround(FE_TONEAREST);
    n[0] = a / b, n[1] = c * d, n[2] = e - f;
    return (z[0] != n[0]) | (z[1] != n[1]) << 1 | (z[2] != n[2]) << 2;
}

int d3dx_dxt_machine(void) {
    if (g_machine < 0) g_machine = machine_ok();
    return g_machine;
}

void d3dx_dxt_block(const float px[16][4], int dxt5, uint8_t *out) {
    if (d3dx_dxt_machine()) block_hw(px, dxt5, out);
    else block_sw(px, dxt5, out);
}

void d3dx_dxt_level(const float *px, int w, int h, int dxt5, uint8_t *out) {
    int bw = (w + 3) / 4, bh = (h + 3) / 4, bx, by, k, block = dxt5 ? 16 : 8;
    for (by = 0; by < bh; by++) {
        for (bx = 0; bx < bw; bx++) {
            float b[16][4];
            for (k = 0; k < 16; k++) {
                /* A level under 4 texels a side repeats across its block. */
                int x = (bx * 4 + (k & 3)) % w, y = (by * 4 + (k >> 2)) % h;
                memcpy(b[k], px + ((size_t)y * (size_t)w + (size_t)x) * 4, sizeof(b[k]));
            }
            d3dx_dxt_block((const float (*)[4])b, dxt5, out + ((size_t)by * (size_t)bw + (size_t)bx) * (size_t)block);
        }
    }
}

/* ---- triangle filter (rounding to nearest) ---- */

/* The weight of source texel i in destination texel j of an s:1 side (s a power of two): a tent one texel wide on each
   side of the texel's centre, integrated over the destination's span, over s. Its eighths at each end spill into the
   neighbours, around the edge (wrapping); the parts landing on one destination add up. */
static int tri_weights(int n, int s, int i, int *dst, float *wt) {
    int m = n / s, j = i / s, k = 0, at = i % s;
    float self = 1.0f, lo = 0.0f, hi = 0.0f;
    if (s == 1) self = 0.75f, lo = 0.125f, hi = 0.125f;
    else if (at == 0) self = 0.875f, lo = 0.125f;
    else if (at == s - 1) self = 0.875f, hi = 0.125f;
    {
        int jl = (j + m - 1) % m, jh = (j + 1) % m, cand[3];
        float cw[3];
        int c;
        cand[0] = jl, cw[0] = lo, cand[1] = j, cw[1] = self, cand[2] = jh, cw[2] = hi;
        /* in the order of the destinations */
        for (c = 0; c < 3; c++) {
            int d, found = -1;
            if (cw[c] == 0.0f) continue;
            for (d = 0; d < k; d++) {
                if (dst[d] == cand[c]) found = d;
            }
            if (found >= 0) wt[found] += cw[c] / (float)s;
            else dst[k] = cand[c], wt[k] = cw[c] / (float)s, k++;
        }
        /* sorted by destination */
        for (c = 1; c < k; c++) {
            int e = c;
            while (e > 0 && dst[e - 1] > dst[e]) {
                int td = dst[e];
                float tw = wt[e];
                dst[e] = dst[e - 1], wt[e] = wt[e - 1];
                dst[e - 1] = td, wt[e - 1] = tw;
                e--;
            }
        }
    }
    return k;
}

int d3dx_taps(D3dxTaps *t, int n, int m) {
    int s = n / m, j, k = 0, cap;
    memset(t, 0, sizeof(*t));
    t->n = n, t->m = m;
    cap = n + 2 * m + 4;
    t->start = (int *)malloc(sizeof(int) * (size_t)(m + 1));
    t->src = (int *)malloc(sizeof(int) * (size_t)cap);
    t->wt = (float *)malloc(sizeof(float) * (size_t)cap);
    if (!t->start || !t->src || !t->wt) {
        d3dx_taps_free(t);
        return 0;
    }
    for (j = 0; j < m; j++) {
        int first = s == 1 ? j - 1 : j * s - 1, last = s == 1 ? j + 1 : j * s + s, i, k0 = k, c;
        t->start[j] = k;
        for (i = first; i <= last; i++) {
            int si = ((i % n) + n) % n, d[3], nd, e;
            float w3[3];
            /* a small side wraps onto itself: one tap a source texel */
            for (e = k0; e < k && t->src[e] != si; e++) {
            }
            if (e < k) continue;
            nd = tri_weights(n, s, si, d, w3);
            for (c = 0; c < nd; c++) {
                if (d[c] == j && k < cap) t->src[k] = si, t->wt[k] = w3[c], k++;
            }
        }
        /* in reading order */
        for (c = k0 + 1; c < k; c++) {
            int e = c;
            while (e > k0 && t->src[e - 1] > t->src[e]) {
                int ts = t->src[e];
                float tw = t->wt[e];
                t->src[e] = t->src[e - 1], t->wt[e] = t->wt[e - 1];
                t->src[e - 1] = ts, t->wt[e - 1] = tw;
                e--;
            }
        }
    }
    t->start[m] = k;
    return 1;
}

void d3dx_taps_free(D3dxTaps *t) {
    free(t->start);
    free(t->src);
    free(t->wt);
    memset(t, 0, sizeof(*t));
}

void d3dx_triangle_texel(const uint8_t *rgba, int w, const D3dxTaps *tx, const D3dxTaps *ty, const float conv[4][256], int x, int y, float out[4]) {
    int a, b, c;
    out[0] = out[1] = out[2] = out[3] = 0.0f;
    if (tx->n == tx->m && ty->n == ty->m) {
        /* the same size: D3DX copies */
        const uint8_t *s = rgba + ((size_t)y * (size_t)w + (size_t)x) * 4;
        for (c = 0; c < 4; c++) out[c] = conv[c][s[c]];
        return;
    }
    for (a = ty->start[y]; a < ty->start[y + 1]; a++) {
        const uint8_t *row = rgba + (size_t)ty->src[a] * (size_t)w * 4;
        for (b = tx->start[x]; b < tx->start[x + 1]; b++) {
            const uint8_t *s = row + (size_t)tx->src[b] * 4;
            float wgt = nmul(ty->wt[a], tx->wt[b]);
            for (c = 0; c < 4; c++) out[c] = nadd(out[c], nmul(conv[c][s[c]], wgt));
        }
    }
}

int d3dx_triangle(const uint8_t *rgba, int w, int h, int dw, int dh, const float conv[4][256], float *out) {
    D3dxTaps tx, ty;
    int x, y;
    if (!d3dx_taps(&tx, w, dw)) return 0;
    if (!d3dx_taps(&ty, h, dh)) {
        d3dx_taps_free(&tx);
        return 0;
    }
    for (y = 0; y < dh; y++) {
        for (x = 0; x < dw; x++) d3dx_triangle_texel(rgba, w, &tx, &ty, conv, x, y, out + ((size_t)y * (size_t)dw + (size_t)x) * 4);
    }
    d3dx_taps_free(&tx);
    d3dx_taps_free(&ty);
    return 1;
}