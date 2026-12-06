/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "occl.h"

#include "common.h"
#include "plat.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ---- back faces by piece ---- */

static int tri_normal(const uint8_t *v, int stride, const uint16_t *idx, double n[3], double *len) {
    const float *a = (const float *)(const void *)(v + (size_t)idx[0] * (size_t)stride);
    const float *b = (const float *)(const void *)(v + (size_t)idx[1] * (size_t)stride);
    const float *c = (const float *)(const void *)(v + (size_t)idx[2] * (size_t)stride);
    double e1[3], e2[3], l1, l2;
    int k;
    for (k = 0; k < 3; k++) {
        e1[k] = (double)b[k] - (double)a[k];
        e2[k] = (double)c[k] - (double)a[k];
    }
    /* The back normal: the right-hand normal of the stored order (see occl.h). */
    n[0] = e1[1] * e2[2] - e1[2] * e2[1];
    n[1] = e1[2] * e2[0] - e1[0] * e2[2];
    n[2] = e1[0] * e2[1] - e1[1] * e2[0];
    *len = sqrt(n[0] * n[0] + n[1] * n[1] + n[2] * n[2]);
    if (*len == 0.0) return 0; /* no area: no pixel */
    l1 = sqrt(e1[0] * e1[0] + e1[1] * e1[1] + e1[2] * e1[2]);
    l2 = sqrt(e2[0] * e2[0] + e2[1] * e2[1] + e2[2] * e2[2]);
    return *len < 1e-9 * l1 * l2 ? -1 : 1; /* -1: a sliver whose side cannot be told */
}

void occl_cone_make(OcclCone *out, const void *verts, int stride, const uint16_t *idx, int count) {
    const uint8_t *v = verts;
    double sum[3] = {0, 0, 0}, len, mind = 2.0, q[3], cut;
    int i, k, used = 0;
    out->axis[0] = out->axis[1] = out->axis[2] = 0;
    out->cut = 255;
    for (i = 0; i + 2 < count; i += 3) {
        double n[3], ln;
        int r = tri_normal(v, stride, idx + i, n, &ln);
        if (r < 0) return;
        if (!r) continue;
        for (k = 0; k < 3; k++) sum[k] += n[k] / ln;
        used++;
    }
    if (!used) return;
    len = sqrt(sum[0] * sum[0] + sum[1] * sum[1] + sum[2] * sum[2]);
    if (len < 1e-6) return;
    /* The axis as it is stored, then the cone around that one. */
    for (k = 0; k < 3; k++) q[k] = floor(sum[k] / len * 127.0 + 0.5);
    len = sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
    if (len < 1.0) return;
    for (i = 0; i + 2 < count; i += 3) {
        double n[3], ln, d;
        if (!tri_normal(v, stride, idx + i, n, &ln)) continue;
        d = (n[0] * q[0] + n[1] * q[1] + n[2] * q[2]) / (ln * len);
        if (d < mind) mind = d;
    }
    /* Too open a cone tests nothing worth its cost. */
    mind -= 0.02;
    if (mind < 0.05) return;
    cut = ceil((sqrt(1.0 - mind * mind) + 1e-4) * 254.0);
    if (cut > 254.0) return;
    for (k = 0; k < 3; k++) out->axis[k] = (int8_t)q[k];
    out->cut = (uint8_t)cut;
}

float occl_q_margin(float q, float near_plane) {
    /* 1/w steps of a 24-bit depth buffer are 1 / (near 2^24) wide at best; four times that and a part in 20 000. */
    float n = near_plane > 1e-3f ? near_plane : 1e-3f;
    return 4.0f / (n * 16777216.0f) + q * 5e-5f;
}

static void mat_mul(const float *a, const float *b, float *m) {
    int r, c;
    for (c = 0; c < 4; c++)
        for (r = 0; r < 4; r++) m[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
}

/* ---- the tests of a view ---- */

void occl_piece_make(OcclPiece *out, const void *verts, int stride, const uint16_t *idx, int count, float grow, int cone) {
    const uint8_t *v = verts;
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    int i, k;
    for (i = 0; i < count; i++) {
        const float *p = (const float *)(const void *)(v + (size_t)idx[i] * (size_t)stride);
        for (k = 0; k < 3; k++) {
            if (p[k] < lo[k]) lo[k] = p[k];
            if (p[k] > hi[k]) hi[k] = p[k];
        }
    }
    for (k = 0; k < 3; k++) {
        out->c[k] = 0.5f * (lo[k] + hi[k]);
        /* A hair more than half the span: the centre's rounding never leaves a vertex outside. */
        out->e[k] = 0.5f * (hi[k] - lo[k]) * 1.0001f + 1e-4f + grow;
    }
    out->cone.axis[0] = out->cone.axis[1] = out->cone.axis[2] = 0;
    out->cone.cut = 255;
    out->rq = 0.0f;
    if (cone) occl_cone_make(&out->cone, verts, stride, idx, count);
    if (out->cone.cut != 255) {
        float r = sqrtf(out->e[0] * out->e[0] + out->e[1] * out->e[1] + out->e[2] * out->e[2]);
        float q0 = (float)out->cone.axis[0], q1 = (float)out->cone.axis[1], q2 = (float)out->cone.axis[2];
        out->rq = (r * 1.02f + 0.01f) * sqrtf(q0 * q0 + q1 * q1 + q2 * q2) * 1.0001f;
    }
}

/* Counts of the frames since the last "prof cull:" line. [0] objects, [1] pieces. */
static struct {
    unsigned long tested[2], out[2], tris_by[3], sent_anyway, draws;
    uint64_t us_test, us_clock;
} S;

static struct {
    int on, w, h;
    unsigned parts;
    float proj[16], near_plane, far_plane;
    float half_w, half_h, margin_x, margin_y;
    float focal_min; /* pixels a metre spans at a metre, the smaller of the two directions */
} V;

void occl_view_begin(int mirror, int w, int h, const float proj[16], float near_plane, float far_plane, unsigned parts) {
    float fx, fy;
    (void)mirror;
    V.on = parts != 0 && w > 0 && h > 0;
    V.parts = parts;
    V.w = w;
    V.h = h;
    V.near_plane = near_plane;
    V.far_plane = far_plane;
    V.half_w = 0.5f * (float)w;
    V.half_h = 0.5f * (float)h;
    /* An eighth of a pixel and the float's own error around a rectangle. */
    V.margin_x = 0.126f + 1e-4f * (float)w;
    V.margin_y = 0.126f + 1e-4f * (float)h;
    memcpy(V.proj, proj, sizeof(V.proj));
    fx = fabsf(proj[0]) * V.half_w;
    fy = fabsf(proj[5]) * V.half_h;
    V.focal_min = fx < fy ? fx : fy;
}

void occl_view_end(void) {
    V.on = 0;
}

int occl_view_on(void) {
    return V.on;
}

void occl_xf(OcclXf *x, const float mv[16]) {
    int k;
    mat_mul(V.proj, mv, x->m);
    /* The eye in the model's space: -R^T t of a rigid model-view. */
    for (k = 0; k < 3; k++) x->eye[k] = -(mv[k * 4] * mv[12] + mv[k * 4 + 1] * mv[13] + mv[k * 4 + 2] * mv[14]);
}

void occl_count_out(int reason, int tris) {
    S.tris_by[reason == OCCL_BY_VIEW ? 0 : reason == OCCL_BY_BACK ? 1 : 2] += (unsigned long)tris;
}

void occl_count_sent(int tris) {
    S.sent_anyway += (unsigned long)tris;
}

void occl_count_draws(int n) {
    S.draws += (unsigned long)n;
}

/* No pixel centre in the rectangle of the box's eight corners, in x or in y. The centre of the box falls between
   the pixel centres k + 0.5 and k + 1.5; the rectangle holds none when every corner does too, the margin kept:
   X_i = (x_i / w_i * 0.5 + 0.5) * W, so k + 0.5 + m < X_i < k + 1.5 - m is two products by w_i > 0. */
static int box_small(const OcclXf *x, const float c[3], const float e[3], float cx, float cy, float cw) {
    const float *m = x->m;
    float ax[3] = {m[0] * e[0], m[4] * e[1], m[8] * e[2]};
    float ay[3] = {m[1] * e[0], m[5] * e[1], m[9] * e[2]};
    float aw[3] = {m[3] * e[0], m[7] * e[1], m[11] * e[2]};
    float kx = floorf((cx / cw * 0.5f + 0.5f) * (float)V.w - 0.5f), ky = floorf((cy / cw * 0.5f + 0.5f) * (float)V.h - 0.5f);
    /* X_i > a  <=>  x_i * half_w > (a - half_w) * w_i */
    float xlo = kx + 0.5f + V.margin_x - V.half_w, xhi = kx + 1.5f - V.margin_x - V.half_w;
    float ylo = ky + 0.5f + V.margin_y - V.half_h, yhi = ky + 1.5f - V.margin_y - V.half_h;
    int i, in_x = 1, in_y = 1;
    (void)c;
    for (i = 0; i < 8 && (in_x || in_y); i++) {
        float sx = i & 1 ? 1.0f : -1.0f, sy = i & 2 ? 1.0f : -1.0f, sz = i & 4 ? 1.0f : -1.0f;
        float pw = cw + sx * aw[0] + sy * aw[1] + sz * aw[2];
        if (in_x) {
            float px = (cx + sx * ax[0] + sy * ax[1] + sz * ax[2]) * V.half_w;
            if (!(px > xlo * pw && px < xhi * pw)) in_x = 0;
        }
        if (in_y) {
            float py = (cy + sx * ay[0] + sy * ay[1] + sz * ay[2]) * V.half_h;
            if (!(py > ylo * pw && py < yhi * pw)) in_y = 0;
        }
    }
    return in_x || in_y;
}

static int test(const OcclXf *x, const float c[3], const float e[3], const OcclCone *cone, float rq, unsigned tests, int *inside) {
    const float *m = x->m;
    /* Clip w of the box: its centre's, plus or minus its extent (the eight corners lie within). */
    float cw = m[3] * c[0] + m[7] * c[1] + m[11] * c[2] + m[15];
    float ew = fabsf(m[3]) * e[0] + fabsf(m[7]) * e[1] + fabsf(m[11]) * e[2];
    float wmin = cw - ew, wmax = cw + ew, cx = 0.0f, cy = 0.0f;
    int have_xy = 0;
    if (inside) *inside = 0;
    if ((tests & OCCL_BY_VIEW) || inside) {
        float ex, ey;
        cx = m[0] * c[0] + m[4] * c[1] + m[8] * c[2] + m[12];
        cy = m[1] * c[0] + m[5] * c[1] + m[9] * c[2] + m[13];
        ex = fabsf(m[0]) * e[0] + fabsf(m[4]) * e[1] + fabsf(m[8]) * e[2];
        ey = fabsf(m[1]) * e[0] + fabsf(m[5]) * e[1] + fabsf(m[9]) * e[2];
        have_xy = 1;
        if (tests & OCCL_BY_VIEW) {
            /* Wholly nearer than the near plane or past the far one; or, every corner in front of the eye, every x
               past every w on one side (a thousandth of the half width kept), or every y. */
            if (wmax < V.near_plane * 0.999f || wmin > V.far_plane * 1.001f) return OCCL_BY_VIEW;
            if (wmin > 0.0f) {
                float lim = wmax * 1.001f + 1e-6f;
                if (cx - ex > lim || cx + ex < -lim || cy - ey > lim || cy + ey < -lim) return OCCL_BY_VIEW;
            }
        }
        if (inside) {
            float lim = wmin * 0.999f;
            *inside = wmin > V.near_plane * 1.01f && wmax < V.far_plane * 0.999f && cx + ex < lim && cx - ex > -lim && cy + ey < lim &&
                      cy - ey > -lim;
        }
    }
    if ((tests & OCCL_BY_BACK) && cone && cone->cut != 255) {
        /* (e - c).axis >= cut |e - c| + r, times the stored axis' length q and squared: no square root. The back normals
           point at an eye that sees only backs. */
        float d0 = x->eye[0] - c[0], d1 = x->eye[1] - c[1], d2 = x->eye[2] - c[2];
        float q0 = (float)cone->axis[0], q1 = (float)cone->axis[1], q2 = (float)cone->axis[2];
        float along = d0 * q0 + d1 * q1 + d2 * q2 - rq, cut = (float)cone->cut * (1.0f / 254.0f);
        if (along > 0.0f && along * along >= cut * cut * (q0 * q0 + q1 * q1 + q2 * q2) * (d0 * d0 + d1 * d1 + d2 * d2) * 1.0001f)
            return OCCL_BY_BACK;
    }
    if ((tests & OCCL_BY_SMALL) && wmin > V.near_plane * 1.01f) {
        /* Each side of the rectangle spans at least 2 e_min focal / w pixels: no need to look when that is over one. */
        float emin = e[0] < e[1] ? e[0] : e[1];
        if (e[2] < emin) emin = e[2];
        if (2.0f * emin * V.focal_min < wmax) {
            if (!have_xy) {
                cx = m[0] * c[0] + m[4] * c[1] + m[8] * c[2] + m[12];
                cy = m[1] * c[0] + m[5] * c[1] + m[9] * c[2] + m[13];
            }
            if (box_small(x, c, e, cx, cy, cw)) return OCCL_BY_SMALL;
        }
    }
    return 0;
}

static int counted(const OcclXf *x, const float c[3], const float e[3], const OcclCone *cone, float rq, unsigned tests, int *inside, int tris,
                   int piece) {
    static unsigned n;
    int res;
    if ((++n & 63u) == 0) {
        /* One test in 64 is timed, and the clock's own cost (read a third time) taken off: a test lasts less than one
           tick, the sum over many is what counts. */
        uint64_t t0 = thread_now_us(), t1, t2;
        res = test(x, c, e, cone, rq, tests, inside);
        t1 = thread_now_us();
        t2 = thread_now_us();
        S.us_test += (t1 - t0) * 64u;
        S.us_clock += (t2 - t1) * 64u;
    } else {
        res = test(x, c, e, cone, rq, tests, inside);
    }
    S.tested[piece]++;
    if (res) {
        S.out[piece]++;
        occl_count_out(res, tris);
    }
    return res;
}

int occl_test_box(const OcclXf *x, const float c[3], const float e[3], int tris, int *inside) {
    if (inside) *inside = 0;
    if (!V.on) return 0;
    return counted(x, c, e, 0, 0.0f, V.parts, inside, tris, 0);
}

unsigned occl_piece_tests(const OcclXf *x, const float c[3], const float e[3], float emin, int cones, int inside) {
    const float *m = x->m;
    unsigned tests = 0;
    if (!V.on) return 0;
    if (!inside) tests |= OCCL_BY_VIEW;
    if (cones) tests |= OCCL_BY_BACK;
    {
        /* The object's farthest clip w: a piece's rectangle spans at least 2 emin focal / w pixels each way. */
        float wmax = m[3] * c[0] + m[7] * c[1] + m[11] * c[2] + m[15] + fabsf(m[3]) * e[0] + fabsf(m[7]) * e[1] + fabsf(m[11]) * e[2];
        if (2.0f * emin * V.focal_min < wmax) tests |= OCCL_BY_SMALL;
    }
    return tests & V.parts;
}

int occl_test_piece(const OcclXf *x, const OcclPiece *piece, int tris, unsigned tests) {
    if (!V.on || !tests) return 0;
    return counted(x, piece->c, piece->e, &piece->cone, piece->rq, tests, 0, tris, 1);
}

void occl_stats_line(char *out, size_t cap, int frames) {
    float f = frames > 0 ? 1.0f / (float)frames : 0.0f;
    unsigned long all = S.tris_by[0] + S.tris_by[1] + S.tris_by[2];
    snprintf(out, cap,
             "prof cull: objects %.0f tested, %.0f left out; pieces %.0f tested, %.0f left out; triangles left out %.0f a frame "
             "(outside the view %.0f, all backs %.0f, no pixel centre %.0f), %.0f of them sent after all to save %s; draws added "
             "%.1f; core 0 tests %.3f ms a frame",
             (float)S.tested[0] * f, (float)S.out[0] * f, (float)S.tested[1] * f, (float)S.out[1] * f, (float)all * f,
             (float)S.tris_by[0] * f, (float)S.tris_by[1] * f, (float)S.tris_by[2] * f, (float)S.sent_anyway * f, "draws",
             (float)S.draws * f, (float)(S.us_test > S.us_clock ? S.us_test - S.us_clock : 0) * 0.001f * f);
    memset(&S, 0, sizeof(S));
}

/* ---- the reference picture ---- */

/* The surfaces that hide in each round: all the opaque ones, the watched car's, the track's, the other cars', none. */
enum { RND_ALL, RND_OWN, RND_TRACK, RND_CAR, RND_NONE, RND_BIG1, RND_BIG2, RND_COUNT };
/* Rounds BIG1 and BIG2: only the track's triangles of at least this many pixels (their rectangles' test alone). */
static const double k_big_px[2] = {400.0, 100.0};
static unsigned long g_big_tris[2];
static double g_big_min;

typedef struct RefDraw {
    const uint8_t *v;
    const uint16_t *idx;
    int stride, count;
    float mvp[16];
    float eye[3];   /* the eye in the mesh's space */
    uint8_t kind, mode, cull;
    int piece0;
} RefDraw;

typedef struct RefPiece {
    uint8_t drop;
    uint8_t vis;     /* bit r: a pixel passes when only round r's surfaces hide */
    uint16_t tris;
    uint16_t in_view; /* triangles that reach the screen's rectangle in front of the near plane */
    uint16_t front;   /* of those, the ones facing the eye (or double-sided) */
    uint16_t tri_vis; /* triangles with a visible pixel (all surfaces hiding) */
    uint16_t geo_back; /* triangles whose plane turns its back to the eye (the cone's own rule) */
    uint32_t px;      /* visible pixels, all surfaces hiding */
    /* The piece as a box test sees it: the screen rectangle of its triangles (pixels) and their nearest 1/w; box_vis,
       bit r: the rectangle is not wholly behind round r's surfaces (bit RND_NONE: it holds a pixel centre). */
    float bx0, bx1, by0, by1, bq;
    uint8_t box_vis, clipped;
} RefPiece;

static struct {
    int every, dump, frame, on;
    int view, w, h, front_ccw;
    float proj[16], near_plane, far_plane;
    RefDraw *draws;
    int ndraw, cap_draw;
    RefPiece *pieces;
    int npiece, cap_piece;
    float *depth;
    int depth_px;
    uint32_t *ids; /* dump only */
    unsigned long facing_same, facing_other, facing_other_big;
    int overflow; /* draws that found no room */
} R;

static void *(*g_ref_alloc)(size_t bytes);
static void (*g_ref_release)(void *block);

void occl_ref_memory(void *(*alloc)(size_t bytes), void (*release)(void *block)) {
    g_ref_alloc = alloc;
    g_ref_release = release;
}

static void *ref_alloc(size_t bytes) {
    return g_ref_alloc ? g_ref_alloc(bytes) : malloc(bytes);
}

static void ref_release(void *p) {
    if (!p) return;
    if (g_ref_release) g_ref_release(p);
    else free(p);
}

void occl_ref_setup(int every, int dump) {
    R.every = every;
    R.dump = dump;
    R.frame = 0;
}

void occl_ref_tick(void) {
    R.on = 0;
    if (R.every <= 0) return;
    R.frame++;
    if (R.frame % R.every == 0) R.on = 1;
}

int occl_ref_on(void) {
    return R.on;
}

void occl_ref_begin(int view, int w, int h, const float proj[16], int front_ccw, float near_plane, float far_plane) {
    if (!R.on) return;
    R.view = view;
    R.w = w;
    R.h = h;
    R.front_ccw = front_ccw;
    R.near_plane = near_plane;
    R.far_plane = far_plane;
    memcpy(R.proj, proj, sizeof(R.proj));
    R.ndraw = R.npiece = 0;
    if (R.depth_px < w * h) {
        ref_release(R.depth);
        R.depth = ref_alloc((size_t)w * (size_t)h * sizeof(float));
        R.depth_px = R.depth ? w * h : 0;
        if (R.dump) {
            ref_release(R.ids);
            R.ids = ref_alloc((size_t)w * (size_t)h * sizeof(uint32_t));
        }
    }
    if (!R.draws) {
        R.cap_draw = 8192;
        R.draws = ref_alloc((size_t)R.cap_draw * sizeof(RefDraw));
        if (!R.draws) R.cap_draw = 0;
    }
    if (!R.pieces) {
        R.cap_piece = 40960;
        R.pieces = ref_alloc((size_t)R.cap_piece * sizeof(RefPiece));
        if (!R.pieces) R.cap_piece = 0;
    }
}

void occl_ref_draw(const OcclDraw *d) {
    RefDraw *rd;
    int n, p;
    if (!R.on || !R.depth || !d->verts || !d->idx || d->count < 3) return;
    n = (d->count + OCCL_PIECE_IDX - 1) / OCCL_PIECE_IDX;
    if (R.ndraw + 1 > R.cap_draw || R.npiece + n > R.cap_piece) {
        R.overflow++;
        return;
    }
    rd = &R.draws[R.ndraw++];
    rd->v = d->verts;
    rd->idx = d->idx;
    rd->stride = d->stride;
    rd->count = d->count;
    rd->kind = (uint8_t)d->kind;
    rd->mode = (uint8_t)d->mode;
    rd->cull = (uint8_t)d->cull;
    rd->piece0 = R.npiece;
    mat_mul(R.proj, d->mv, rd->mvp);
    {
        /* The eye in the mesh's space: -R^T t of a rigid model-view. */
        const float *m = d->mv;
        int k;
        for (k = 0; k < 3; k++) rd->eye[k] = -(m[k * 4] * m[12] + m[k * 4 + 1] * m[13] + m[k * 4 + 2] * m[14]);
    }
    for (p = 0; p < n; p++) {
        RefPiece *pc = &R.pieces[R.npiece++];
        int i0 = p * OCCL_PIECE_IDX, c = i0 + OCCL_PIECE_IDX < d->count ? OCCL_PIECE_IDX : d->count - i0;
        memset(pc, 0, sizeof(*pc));
        pc->drop = (uint8_t)(d->drop_all | (d->drop ? d->drop[p] : 0));
        pc->tris = (uint16_t)(c / 3);
    }
}

/* Clip-space vertex; cut: the point where the edge a-b meets a plane, the same bits from either triangle that shares
   the edge (the ends are taken in one fixed order). */
typedef struct CV {
    float x, y, z, w;
} CV;

static int cv_before(const CV *a, const CV *b) {
    if (a->x != b->x) return a->x < b->x;
    if (a->y != b->y) return a->y < b->y;
    if (a->z != b->z) return a->z < b->z;
    return a->w < b->w;
}

static CV cv_cut(const CV *a, const CV *b, double da, double db) {
    CV o;
    double t;
    if (!cv_before(a, b)) {
        const CV *s = a;
        double ds = da;
        a = b;
        b = s;
        da = db;
        db = ds;
    }
    t = da / (da - db);
    o.x = (float)((double)a->x + t * ((double)b->x - (double)a->x));
    o.y = (float)((double)a->y + t * ((double)b->y - (double)a->y));
    o.z = (float)((double)a->z + t * ((double)b->z - (double)a->z));
    o.w = (float)((double)a->w + t * ((double)b->w - (double)a->w));
    return o;
}

#define GUARD 4.0
static double plane_dist(const CV *v, int plane) {
    switch (plane) {
    case 0: return (double)v->z + (double)v->w;            /* near */
    case 1: return GUARD * (double)v->w - (double)v->x;
    case 2: return GUARD * (double)v->w + (double)v->x;
    case 3: return GUARD * (double)v->w - (double)v->y;
    default: return GUARD * (double)v->w + (double)v->y;
    }
}

static int clip_poly(CV *p, int n) {
    CV out[12];
    int plane, i, m;
    for (plane = 0; plane < 5 && n >= 3; plane++) {
        int any_out = 0;
        for (i = 0; i < n; i++) {
            if (plane_dist(&p[i], plane) < 0.0) any_out = 1;
        }
        if (!any_out) continue;
        m = 0;
        for (i = 0; i < n; i++) {
            const CV *a = &p[i], *b = &p[(i + 1) % n];
            double da = plane_dist(a, plane), db = plane_dist(b, plane);
            if (da >= 0.0) out[m++] = *a;
            if ((da >= 0.0) != (db >= 0.0)) out[m++] = cv_cut(a, b, da, db);
        }
        n = m;
        memcpy(p, out, (size_t)n * sizeof(CV));
    }
    return n < 3 ? 0 : n;
}

/* Screen vertex: pixels snapped to 1/256 (exact in the doubles below), q = 1/w. */
typedef struct SVtx {
    double x, y, q;
} SVtx;

/* The edge function of p-q at (x, y), from the ends in one fixed order: the two triangles that share an edge get the
   same number, and a pixel exactly on it goes to one of them only. */
static double edge_fn(const SVtx *p, const SVtx *q, double x, double y, int *flip) {
    if (p->y > q->y || (p->y == q->y && p->x > q->x)) {
        const SVtx *s = p;
        p = q;
        q = s;
        *flip = 1;
    } else {
        *flip = 0;
    }
    return (q->x - p->x) * (y - p->y) - (q->y - p->y) * (x - p->x);
}

typedef struct RastOut {
    unsigned long px; /* pixels that passed */
} RastOut;

/* One screen triangle: write (nearest wins) or test against the depth buffer. */
static unsigned raster(const SVtx *a, const SVtx *b, const SVtx *c, int write, uint32_t id) {
    double minx = fmin(a->x, fmin(b->x, c->x)), maxx = fmax(a->x, fmax(b->x, c->x));
    double miny = fmin(a->y, fmin(b->y, c->y)), maxy = fmax(a->y, fmax(b->y, c->y));
    int x0 = (int)ceil(minx - 0.5), x1 = (int)floor(maxx - 0.5), y0 = (int)ceil(miny - 0.5), y1 = (int)floor(maxy - 0.5);
    const SVtx *ev[3][2] = {{a, b}, {b, c}, {c, a}};
    const SVtx *opp[3] = {c, a, b};
    double A[3], B[3], C[3];
    int want_pos[3], k, x, y;
    double den, gx, gy;
    unsigned passed = 0;
    float q_far = 1.0f / R.far_plane;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= R.w) x1 = R.w - 1;
    if (y1 >= R.h) y1 = R.h - 1;
    if (x0 > x1 || y0 > y1) return 0;
    for (k = 0; k < 3; k++) {
        const SVtx *p = ev[k][0], *q = ev[k][1];
        int flip;
        double at_opp = edge_fn(p, q, opp[k]->x, opp[k]->y, &flip);
        if (at_opp == 0.0) return 0;
        if (flip) {
            const SVtx *s = p;
            p = q;
            q = s;
        }
        /* E(x, y) = A x + B y + C */
        A[k] = -(q->y - p->y);
        B[k] = q->x - p->x;
        C[k] = -(q->x - p->x) * p->y + (q->y - p->y) * p->x;
        want_pos[k] = at_opp > 0.0;
    }
    den = (b->x - a->x) * (c->y - a->y) - (c->x - a->x) * (b->y - a->y);
    if (den == 0.0) return 0;
    gx = ((b->q - a->q) * (c->y - a->y) - (c->q - a->q) * (b->y - a->y)) / den;
    gy = ((c->q - a->q) * (b->x - a->x) - (b->q - a->q) * (c->x - a->x)) / den;
    for (y = y0; y <= y1; y++) {
        double py = (double)y + 0.5;
        float *row = R.depth + (size_t)y * (size_t)R.w;
        for (x = x0; x <= x1; x++) {
            double px = (double)x + 0.5;
            float q;
            int in = 1;
            for (k = 0; k < 3 && in; k++) {
                double e = A[k] * px + B[k] * py + C[k];
                in = want_pos[k] ? e >= 0.0 : e < 0.0;
            }
            if (!in) continue;
            q = (float)(a->q + gx * (px - a->x) + gy * (py - a->y));
            if (q < q_far) continue;
            if (write) {
                if (q > row[x]) {
                    row[x] = q;
                    if (R.ids) R.ids[(size_t)y * (size_t)R.w + (size_t)x] = id;
                }
            } else if (q >= row[x] - occl_q_margin(row[x], R.near_plane)) {
                passed++;
            }
        }
    }
    return passed;
}

/* A piece's triangles through the clipper to the rasteriser. write: the opaque surfaces into the depth buffer;
   otherwise the test, with the counts of round `rnd` kept in the piece. */
static void piece_run(const RefDraw *d, RefPiece *pc, int p, int write, int rnd) {
    int i0 = p * OCCL_PIECE_IDX, i1 = i0 + OCCL_PIECE_IDX < d->count ? i0 + OCCL_PIECE_IDX : d->count, i, k, t;
    const float *m = d->mvp;
    unsigned long px = 0;
    unsigned in_view = 0, front = 0, tri_vis = 0, geo_back = 0;
    float bx0 = 1e30f, bx1 = -1e30f, by0 = 1e30f, by1 = -1e30f, bq = 0.0f;
    int clipped = 0;
    for (i = i0; i + 2 < i1; i += 3) {
        CV poly[12];
        SVtx sv[12];
        int n, facing;
        double area = 0.0;
        unsigned got = 0;
        const float *pos[3];
        for (k = 0; k < 3; k++) {
            const float *v = (const float *)(const void *)(d->v + (size_t)d->idx[i + k] * (size_t)d->stride);
            pos[k] = v;
            poly[k].x = m[0] * v[0] + m[4] * v[1] + m[8] * v[2] + m[12];
            poly[k].y = m[1] * v[0] + m[5] * v[1] + m[9] * v[2] + m[13];
            poly[k].z = m[2] * v[0] + m[6] * v[1] + m[10] * v[2] + m[14];
            poly[k].w = m[3] * v[0] + m[7] * v[1] + m[11] * v[2] + m[15];
        }
        if (!write && rnd == RND_ALL) {
            /* The cone's rule on this triangle: its back normal towards the eye. */
            double e1[3], e2[3], n3[3], s;
            for (k = 0; k < 3; k++) {
                e1[k] = (double)pos[1][k] - (double)pos[0][k];
                e2[k] = (double)pos[2][k] - (double)pos[0][k];
            }
            n3[0] = e1[1] * e2[2] - e1[2] * e2[1];
            n3[1] = e1[2] * e2[0] - e1[0] * e2[2];
            n3[2] = e1[0] * e2[1] - e1[1] * e2[0];
            s = n3[0] * ((double)d->eye[0] - pos[0][0]) + n3[1] * ((double)d->eye[1] - pos[0][1]) + n3[2] * ((double)d->eye[2] - pos[0][2]);
            if (s > 0.0) geo_back++;
            t = s > 0.0;
        } else {
            t = -1;
        }
        /* Wholly outside one side of the view: nothing on the screen. */
        if ((poly[0].x > poly[0].w && poly[1].x > poly[1].w && poly[2].x > poly[2].w) ||
            (poly[0].x < -poly[0].w && poly[1].x < -poly[1].w && poly[2].x < -poly[2].w) ||
            (poly[0].y > poly[0].w && poly[1].y > poly[1].w && poly[2].y > poly[2].w) ||
            (poly[0].y < -poly[0].w && poly[1].y < -poly[1].w && poly[2].y < -poly[2].w) ||
            (poly[0].z < -poly[0].w && poly[1].z < -poly[1].w && poly[2].z < -poly[2].w) ||
            (poly[0].z > poly[0].w && poly[1].z > poly[1].w && poly[2].z > poly[2].w))
            continue;
        if (poly[0].z < -poly[0].w || poly[1].z < -poly[1].w || poly[2].z < -poly[2].w) clipped = 1;
        n = clip_poly(poly, 3);
        if (!n) continue;
        for (k = 0; k < n; k++) {
            double iw = 1.0 / (double)poly[k].w;
            sv[k].x = floor(((double)poly[k].x * iw * 0.5 + 0.5) * (double)R.w * 256.0 + 0.5) / 256.0;
            sv[k].y = floor(((double)poly[k].y * iw * 0.5 + 0.5) * (double)R.h * 256.0 + 0.5) / 256.0;
            sv[k].q = iw;
            if (sv[k].x < bx0) bx0 = (float)sv[k].x;
            if (sv[k].x > bx1) bx1 = (float)sv[k].x;
            if (sv[k].y < by0) by0 = (float)sv[k].y;
            if (sv[k].y > by1) by1 = (float)sv[k].y;
            if (iw > bq) bq = (float)iw;
        }
        for (k = 0; k < n; k++) {
            const SVtx *s0 = &sv[k], *s1 = &sv[(k + 1) % n];
            area += s0->x * s1->y - s1->x * s0->y;
        }
        in_view++;
        if (area == 0.0) continue;
        if (write && g_big_min > 0.0) {
            if (fabs(area) * 0.5 < g_big_min) continue;
            g_big_tris[rnd - RND_BIG1]++;
        }
        facing = (area > 0.0) == (R.front_ccw != 0);
        if (t >= 0) {
            if ((t == 0) == facing) R.facing_same++;
            else {
                R.facing_other++;
                /* Apart from the triangles seen edge-on (under a pixel of area) or cut by the near plane, none should
                   differ. */
                if (n == 3 && fabs(area) * 0.5 >= 1.0) R.facing_other_big++;
            }
        }
        if (d->cull && !facing) continue;
        front++;
        for (k = 1; k + 1 < n; k++) got += raster(&sv[0], &sv[k], &sv[k + 1], write, (uint32_t)(d - R.draws) + 1u);
        px += got;
        if (got) tri_vis++;
    }
    if (write) return;
    if (px) pc->vis |= (uint8_t)(1u << rnd);
    if (rnd == RND_ALL) {
        pc->bx0 = bx0;
        pc->bx1 = bx1;
        pc->by0 = by0;
        pc->by1 = by1;
        pc->bq = bq;
        pc->clipped = (uint8_t)clipped;
        pc->in_view = (uint16_t)in_view;
        pc->front = (uint16_t)front;
        pc->tri_vis = (uint16_t)tri_vis;
        pc->geo_back = (uint16_t)geo_back;
        pc->px = (uint32_t)px;
    }
}

static void dump_ppm(const char *what) {
    char path[PATH_CAP];
    FILE *f;
    int x, y;
    snprintf(path, sizeof(path), "%s/occl_ref_%s.ppm", plat_port_dir(), what);
    f = fopen(path, "wb");
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", R.w, R.h);
    for (y = R.h - 1; y >= 0; y--) {
        for (x = 0; x < R.w; x++) {
            uint32_t id = R.ids[(size_t)y * (size_t)R.w + (size_t)x];
            float q = R.depth[(size_t)y * (size_t)R.w + (size_t)x];
            uint8_t rgb[3] = {0, 0, 0};
            if (id) {
                /* The draw's hue, darker with the distance. */
                uint32_t hsh = id * 2654435761u;
                float z = 1.0f / q, l = 1.0f / (1.0f + z * 0.01f);
                rgb[0] = (uint8_t)((64 + ((hsh >> 8) & 127)) * l);
                rgb[1] = (uint8_t)((64 + ((hsh >> 16) & 127)) * l);
                rgb[2] = (uint8_t)((64 + ((hsh >> 24) & 127)) * l);
            }
            fwrite(rgb, 1, 3, f);
        }
    }
    fclose(f);
}

/* What if a mesh's triangles were sorted before being cut into pieces (the port keeps the file's order): by place
   (Morton order of the centroids), or by the side they face (6 classes) then by place. For each order, the triangles
   of the pieces that lie outside the view, show only backs, or hold no pixel centre in the rectangle of their own
   vertices (the best a box could do). Order 0 is the file's, for comparison. */
typedef struct WhatKey {
    uint32_t key, tri;
} WhatKey;

static int what_cmp(const void *a, const void *b) {
    const WhatKey *x = a, *y = b;
    if (x->key != y->key) return x->key < y->key ? -1 : 1;
    return x->tri < y->tri ? -1 : x->tri > y->tri;
}

static uint32_t spread10(uint32_t v) {
    v &= 1023u;
    v = (v | (v << 16)) & 0x030000FFu;
    v = (v | (v << 8)) & 0x0300F00Fu;
    v = (v | (v << 4)) & 0x030C30C3u;
    v = (v | (v << 2)) & 0x09249249u;
    return v;
}

static void what_if(const RefDraw *d, unsigned long acc[3][4]) {
    int ntri = d->count / 3, t, k, order;
    WhatKey *keys;
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    const float *m = d->mvp;
    if (ntri < 1) return;
    keys = ref_alloc((size_t)ntri * sizeof(WhatKey));
    if (!keys) return;
    for (t = 0; t < ntri * 3; t++) {
        const float *v = (const float *)(const void *)(d->v + (size_t)d->idx[t] * (size_t)d->stride);
        for (k = 0; k < 3; k++) {
            if (v[k] < lo[k]) lo[k] = v[k];
            if (v[k] > hi[k]) hi[k] = v[k];
        }
    }
    for (order = 0; order < 3; order++) {
        int p, np = (ntri + OCCL_PIECE_IDX / 3 - 1) / (OCCL_PIECE_IDX / 3);
        for (t = 0; t < ntri; t++) {
            const float *v[3];
            float c[3], e1[3], e2[3], n[3];
            uint32_t mort = 0, cls = 0;
            for (k = 0; k < 3; k++) v[k] = (const float *)(const void *)(d->v + (size_t)d->idx[t * 3 + k] * (size_t)d->stride);
            for (k = 0; k < 3; k++) {
                float span = hi[k] - lo[k];
                c[k] = (v[0][k] + v[1][k] + v[2][k]) / 3.0f;
                e1[k] = v[1][k] - v[0][k];
                e2[k] = v[2][k] - v[0][k];
                mort |= spread10((uint32_t)(span > 0 ? (c[k] - lo[k]) / span * 1023.0f : 0.0f)) << k;
            }
            n[0] = e1[1] * e2[2] - e1[2] * e2[1];
            n[1] = e1[2] * e2[0] - e1[0] * e2[2];
            n[2] = e1[0] * e2[1] - e1[1] * e2[0];
            k = fabsf(n[0]) > fabsf(n[1]) ? (fabsf(n[0]) > fabsf(n[2]) ? 0 : 2) : (fabsf(n[1]) > fabsf(n[2]) ? 1 : 2);
            cls = (uint32_t)(k * 2 + (n[k] < 0));
            keys[t].tri = (uint32_t)t;
            keys[t].key = order == 0 ? (uint32_t)t : order == 1 ? mort : (cls << 29) | (mort >> 1);
        }
        if (order) qsort(keys, (size_t)ntri, sizeof(WhatKey), what_cmp);
        for (p = 0; p < np; p++) {
            int t0 = p * (OCCL_PIECE_IDX / 3), t1 = t0 + OCCL_PIECE_IDX / 3 < ntri ? t0 + OCCL_PIECE_IDX / 3 : ntri;
            int out[4] = {1, 1, 1, 1}, backs = 1, front_ok = 1;
            float x0 = 1e30f, x1 = -1e30f, y0 = 1e30f, y1 = -1e30f;
            unsigned long n = (unsigned long)(t1 - t0);
            for (t = t0; t < t1; t++) {
                const float *v[3];
                double e1[3], e2[3], n3[3], sd;
                for (k = 0; k < 3; k++) {
                    float cx, cy, cw;
                    v[k] = (const float *)(const void *)(d->v + (size_t)d->idx[keys[t].tri * 3 + (uint32_t)k] * (size_t)d->stride);
                    cx = m[0] * v[k][0] + m[4] * v[k][1] + m[8] * v[k][2] + m[12];
                    cy = m[1] * v[k][0] + m[5] * v[k][1] + m[9] * v[k][2] + m[13];
                    cw = m[3] * v[k][0] + m[7] * v[k][1] + m[11] * v[k][2] + m[15];
                    if (!(cx > cw)) out[0] = 0;
                    if (!(cx < -cw)) out[1] = 0;
                    if (!(cy > cw)) out[2] = 0;
                    if (!(cy < -cw)) out[3] = 0;
                    if (cw > R.near_plane * 1.01f) {
                        float px = (cx / cw * 0.5f + 0.5f) * (float)R.w, py = (cy / cw * 0.5f + 0.5f) * (float)R.h;
                        if (px < x0) x0 = px;
                        if (px > x1) x1 = px;
                        if (py < y0) y0 = py;
                        if (py > y1) y1 = py;
                    } else {
                        front_ok = 0;
                    }
                }
                for (k = 0; k < 3; k++) {
                    e1[k] = (double)v[1][k] - (double)v[0][k];
                    e2[k] = (double)v[2][k] - (double)v[0][k];
                }
                n3[0] = e1[1] * e2[2] - e1[2] * e2[1];
                n3[1] = e1[2] * e2[0] - e1[0] * e2[2];
                n3[2] = e1[0] * e2[1] - e1[1] * e2[0];
                sd = n3[0] * ((double)d->eye[0] - v[0][0]) + n3[1] * ((double)d->eye[1] - v[0][1]) + n3[2] * ((double)d->eye[2] - v[0][2]);
                if (!(sd > 0.0)) backs = 0;
            }
            acc[order][0] += n;
            if (front_ok && (out[0] || out[1] || out[2] || out[3])) acc[order][1] += n;
            else if (d->cull && backs) acc[order][2] += n;
            else if (front_ok && (floorf(x1 + 0.126f - 0.5f) < ceilf(x0 - 0.126f - 0.5f) || floorf(y1 + 0.126f - 0.5f) < ceilf(y0 - 0.126f - 0.5f)))
                acc[order][3] += n;
        }
    }
    ref_release(keys);
}

/* The box test of a piece against the round's depth buffer: 1 when a pixel centre of its rectangle is not surely in
   front of the box's nearest point. */
static int box_seen(const RefPiece *pc, int rnd) {
    int x0 = (int)ceilf(pc->bx0 - 0.5f - 0.125f), x1 = (int)floorf(pc->bx1 - 0.5f + 0.125f);
    int y0 = (int)ceilf(pc->by0 - 0.5f - 0.125f), y1 = (int)floorf(pc->by1 - 0.5f + 0.125f), x, y;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= R.w) x1 = R.w - 1;
    if (y1 >= R.h) y1 = R.h - 1;
    if (x0 > x1 || y0 > y1) return 0;
    if (rnd == RND_NONE) return 1;
    if (pc->clipped) return 1;
    for (y = y0; y <= y1; y++) {
        const float *row = R.depth + (size_t)y * (size_t)R.w;
        for (x = x0; x <= x1; x++) {
            if (pc->bq >= row[x] - occl_q_margin(row[x], R.near_plane)) return 1;
        }
    }
    return 0;
}

void occl_ref_end(const char *what, void (*log)(const char *line)) {
    static const char *const k_kind[OCCL_KINDS] = {"track", "own", "cars"};
    /* By kind, triangles: sent; in pieces with nothing in the view; all backs; hidden by the watched car alone; by the
       track alone; by the other cars alone; by several together; seen; their triangles with a pixel; left out by the
       port; of those, with a visible pixel (must be 0); by reason. */
    unsigned long sent[OCCL_KINDS] = {0}, out[OCCL_KINDS] = {0}, back[OCCL_KINDS] = {0}, hown[OCCL_KINDS] = {0};
    unsigned long htrk[OCCL_KINDS] = {0}, hcar[OCCL_KINDS] = {0}, hmix[OCCL_KINDS] = {0}, seen[OCCL_KINDS] = {0};
    unsigned long tvis[OCCL_KINDS] = {0}, drop[OCCL_KINDS] = {0}, bad[OCCL_KINDS] = {0}, bad_px[OCCL_KINDS] = {0};
    unsigned long by[OCCL_KINDS][6], geo_back_tris[OCCL_KINDS] = {0}, cone_can[OCCL_KINDS] = {0}, nopix[OCCL_KINDS] = {0};
    /* Not exclusive, among the pieces with a pixel when nothing hides: hidden by each kind of surface alone and by all;
       and what a box test could tell: no pixel centre in the rectangle, the rectangle behind each kind, behind all. */
    unsigned long each[OCCL_KINDS][4], box[OCCL_KINDS][7];
    int rnd, i, p, k;
    char line[900];
    if (!R.on || !R.depth) return;
    memset(by, 0, sizeof(by));
    g_big_tris[0] = g_big_tris[1] = 0;
    for (rnd = 0; rnd < RND_COUNT; rnd++) {
        int npx = R.w * R.h;
        for (i = 0; i < npx; i++) R.depth[i] = 0.0f;
        if (R.ids && rnd == RND_ALL) memset(R.ids, 0, (size_t)npx * sizeof(uint32_t));
        for (i = 0; i < R.ndraw; i++) {
            const RefDraw *d = &R.draws[i];
            int n = (d->count + OCCL_PIECE_IDX - 1) / OCCL_PIECE_IDX;
            if (d->mode != OCCL_OPAQUE || rnd == RND_NONE) continue;
            if (rnd == RND_OWN && d->kind != OCCL_OWN) continue;
            if ((rnd == RND_TRACK || rnd >= RND_BIG1) && d->kind != OCCL_TRACK) continue;
            g_big_min = rnd >= RND_BIG1 ? k_big_px[rnd - RND_BIG1] : 0.0;
            if (rnd == RND_CAR && d->kind != OCCL_CAR) continue;
            for (p = 0; p < n; p++) piece_run(d, &R.pieces[d->piece0 + p], p, 1, rnd);
        }
        if (rnd != RND_ALL) {
            /* The rectangles need round ALL's tests first (they are measured there). */
            for (i = 0; i < R.npiece; i++) {
                if (box_seen(&R.pieces[i], rnd)) R.pieces[i].box_vis |= (uint8_t)(1u << rnd);
            }
        }
        if (R.ids && rnd == RND_ALL && R.dump) {
            dump_ppm(what);
        }
        g_big_min = 0.0;
        for (i = 0; i < R.ndraw && rnd < RND_BIG1; i++) {
            const RefDraw *d = &R.draws[i];
            int n = (d->count + OCCL_PIECE_IDX - 1) / OCCL_PIECE_IDX;
            for (p = 0; p < n; p++) piece_run(d, &R.pieces[d->piece0 + p], p, 0, rnd);
        }
        if (rnd == RND_ALL) {
            for (i = 0; i < R.npiece; i++) {
                if (box_seen(&R.pieces[i], rnd)) R.pieces[i].box_vis |= 1u;
            }
        }
    }
    memset(each, 0, sizeof(each));
    memset(box, 0, sizeof(box));
    for (i = 0; i < R.ndraw; i++) {
        const RefDraw *d = &R.draws[i];
        int n = (d->count + OCCL_PIECE_IDX - 1) / OCCL_PIECE_IDX;
        k = d->kind < OCCL_KINDS ? d->kind : 0;
        for (p = 0; p < n; p++) {
            const RefPiece *pc = &R.pieces[d->piece0 + p];
            unsigned long t = pc->tris;
            if (pc->drop) {
                int b;
                drop[k] += t;
                for (b = 0; b < 6; b++) {
                    if (pc->drop & (1u << b)) {
                        by[k][b] += t;
                        break;
                    }
                }
                if (pc->vis & 1u) {
                    bad[k] += t;
                    bad_px[k] += pc->px;
                    if (bad[k] == t) {
                        snprintf(line, sizeof(line),
                                 "occl ref %s: LEFT OUT BUT SEEN: %s draw %d piece %d of %d (reason %u, %u px, %u of %u triangles seen, mode %d)",
                                 what, k_kind[k], i, p, n, (unsigned)pc->drop, (unsigned)pc->px, (unsigned)pc->tri_vis, (unsigned)pc->tris,
                                 (int)d->mode);
                        log(line);
                    }
                }
                continue;
            }
            sent[k] += t;
            if (pc->vis & (1u << RND_NONE)) {
                if (!(pc->vis & (1u << RND_OWN))) each[k][0] += t;
                if (!(pc->vis & (1u << RND_TRACK))) each[k][1] += t;
                if (!(pc->vis & (1u << RND_CAR))) each[k][2] += t;
                if (!(pc->vis & 1u)) each[k][3] += t;
            }
            if (pc->in_view) {
                if (!(pc->box_vis & (1u << RND_NONE))) box[k][0] += t;
                else {
                    if (!(pc->box_vis & (1u << RND_OWN))) box[k][1] += t;
                    if (!(pc->box_vis & (1u << RND_TRACK))) box[k][2] += t;
                    if (!(pc->box_vis & (1u << RND_CAR))) box[k][3] += t;
                    if (!(pc->box_vis & 1u)) box[k][4] += t;
                    if (!(pc->box_vis & (1u << RND_BIG1))) box[k][5] += t;
                    if (!(pc->box_vis & (1u << RND_BIG2))) box[k][6] += t;
                }
            }
            geo_back_tris[k] += pc->geo_back;
            if (d->cull && pc->geo_back == pc->tris) cone_can[k] += t;
            if (!pc->in_view) out[k] += t;
            else if (!pc->front) back[k] += t;
            else if (!(pc->vis & (1u << RND_NONE))) nopix[k] += t;
            else if (pc->vis & 1u) {
                seen[k] += t;
                tvis[k] += pc->tri_vis;
            } else if (!(pc->vis & (1u << RND_OWN))) hown[k] += t;
            else if (!(pc->vis & (1u << RND_TRACK))) htrk[k] += t;
            else if (!(pc->vis & (1u << RND_CAR))) hcar[k] += t;
            else hmix[k] += t;
        }
    }
    for (k = 0; k < OCCL_KINDS; k++) {
        /* Opaque and tested meshes only (a blended one must keep its order). */
        unsigned long acc[3][4];
        memset(acc, 0, sizeof(acc));
        for (i = 0; i < R.ndraw; i++) {
            if ((int)R.draws[i].kind == k && R.draws[i].mode != OCCL_BLENDED) what_if(&R.draws[i], acc);
        }
        if (acc[0][0]) {
            snprintf(line, sizeof(line),
                     "occl ref %s %s what if: %lu triangles (not blended); file order: outside %lu, backs %lu, no centre %lu; by "
                     "place: %lu, %lu, %lu; by facing then place: %lu, %lu, %lu",
                     what, k_kind[k], acc[0][0], acc[0][1], acc[0][2], acc[0][3], acc[1][1], acc[1][2], acc[1][3], acc[2][1], acc[2][2],
                     acc[2][3]);
            log(line);
        }
    }
    for (k = 0; k < OCCL_KINDS; k++) {
        if (!sent[k] && !drop[k]) continue;
        snprintf(line, sizeof(line),
                 "occl ref %s %s: sent %lu; outside %lu, backs %lu, no pixel %lu, hidden own %lu, track %lu, cars %lu, mixed %lu, seen %lu "
                 "(tris seen %lu); backs by plane %lu, whole pieces %lu; left out %lu (view %lu, back %lu, small %lu, depth %lu, "
                 "other %lu, other %lu), wrongly %lu (%lu px)%s",
                 what, k_kind[k], sent[k], out[k], back[k], nopix[k], hown[k], htrk[k], hcar[k], hmix[k], seen[k], tvis[k], geo_back_tris[k],
                 cone_can[k], drop[k], by[k][0], by[k][1], by[k][2], by[k][3], by[k][4], by[k][5], bad[k], bad_px[k],
                 R.overflow ? " (some draws found no room)" : "");
        log(line);
        snprintf(line, sizeof(line),
                 "occl ref %s %s more: hidden (each alone) by own %lu, by track %lu, by cars %lu, by all %lu; a box test: no pixel "
                 "centre %lu, behind own %lu, behind track %lu, behind cars %lu, behind all %lu, behind the track's big triangles %lu "
                 "(%lu of them), mid %lu (%lu)",
                 what, k_kind[k], each[k][0], each[k][1], each[k][2], each[k][3], box[k][0], box[k][1], box[k][2], box[k][3], box[k][4],
                 box[k][5], g_big_tris[0], box[k][6], g_big_tris[1]);
        log(line);
    }
    if (R.facing_other) {
        snprintf(line, sizeof(line), "occl ref %s: facing rule agrees on %lu triangles, differs on %lu (%lu of them whole and of a pixel or more)", what,
                 R.facing_same, R.facing_other, R.facing_other_big);
        log(line);
    }
    R.ndraw = R.npiece = 0;
}
