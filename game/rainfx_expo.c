/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The port's rain on the cars: each vertex's exposure to the rain and its heat (rainfx.h rainfx_expo_model). */
#include "rainfx.h"

#include "common.h"
#include "gfx.h"
#include "glview.h"
#include "jobs.h"
#include "plat.h"
#include "prof.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The directions of the sky a vertex is tried against, the side of each one's depth map, the share of them seen that
   counts as fully exposed, the vertex's step out along its normal before it is tried (the port's: 2 cm, against a
   surface finding itself), the file's version (2: the glass shelters what the cockpit's view draws; 3: not the glass
   the cockpit's view draws itself, whose water lies outside it). */
#define RX_DIRS 256
#define RX_SIDE 2048
#define RX_FULL 0.28f
#define RX_LIFT 0.02f
#define RX_VERSION 3u

typedef struct RxJob {
    const RainExpoIn *in;
    float c[3], r;        /* the sphere every vertex is in */
    int chunks;
    int nverts;
    const int *first;     /* each part's first vertex in the model's list */
    uint16_t **seen;      /* per chunk: the directions each vertex saw */
} RxJob;

static float dot3(const float *a, const float *b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* The k-th direction of the upper half of the sky, equal solid angles (its cosine to the up axis uniform, the azimuth
   on the golden angle): car space, +y up. */
static void rx_dir(int k, float d[3], float u[3], float v[3]) {
    float y = ((float)k + 0.5f) / (float)RX_DIRS, s = sqrtf(fmaxf(1.0f - y * y, 0.0f)), a = (float)k * 2.39996323f, l;
    d[0] = s * cosf(a);
    d[1] = y;
    d[2] = s * sinf(a);
    /* u: horizontal, across d; v = d x u */
    u[0] = -d[2];
    u[1] = 0.0f;
    u[2] = d[0];
    l = sqrtf(u[0] * u[0] + u[2] * u[2]);
    if (l < 1e-6f) {
        u[0] = 1.0f;
        u[2] = 0.0f;
    } else {
        u[0] /= l;
        u[2] /= l;
    }
    v[0] = d[1] * u[2] - d[2] * u[1];
    v[1] = d[2] * u[0] - d[0] * u[2];
    v[2] = d[0] * u[1] - d[1] * u[0];
}

/* One triangle into the depth map (the highest toward the sky kept). x, y in texels, z the height along d. */
static void rx_tri(float *map, const float *a, const float *b, const float *c) {
    float minx = fminf(a[0], fminf(b[0], c[0])), maxx = fmaxf(a[0], fmaxf(b[0], c[0]));
    float miny = fminf(a[1], fminf(b[1], c[1])), maxy = fmaxf(a[1], fmaxf(b[1], c[1]));
    float area = (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0]);
    int x0, x1, y0, y1, x, y;
    if (fabsf(area) < 1e-12f) return;
    x0 = (int)floorf(minx);
    x1 = (int)ceilf(maxx);
    y0 = (int)floorf(miny);
    y1 = (int)ceilf(maxy);
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > RX_SIDE - 1) x1 = RX_SIDE - 1;
    if (y1 > RX_SIDE - 1) y1 = RX_SIDE - 1;
    for (y = y0; y <= y1; y++) {
        float py = (float)y + 0.5f;
        for (x = x0; x <= x1; x++) {
            float px = (float)x + 0.5f;
            float w0 = ((b[0] - px) * (c[1] - py) - (b[1] - py) * (c[0] - px)) / area;
            float w1 = ((c[0] - px) * (a[1] - py) - (c[1] - py) * (a[0] - px)) / area;
            float w2 = 1.0f - w0 - w1, z;
            if (w0 < 0.0f || w1 < 0.0f || w2 < 0.0f) continue;
            z = w0 * a[2] + w1 * b[2] + w2 * c[2];
            if (z > map[(size_t)y * RX_SIDE + x]) map[(size_t)y * RX_SIDE + x] = z;
        }
    }
}

/* The parts of one role (occluder, or glass) into the map, seen from d (u, v across it). */
static void rx_parts(const RxJob *j, float *map, const float *d, const float *u, const float *v, int glass) {
    const RainExpoIn *in = j->in;
    float scale = (float)RX_SIDE * 0.5f / j->r;
    int p, i;
    for (p = 0; p < in->nparts; p++) {
        const RainExpoPart *pt = &in->parts[p];
        if (!(glass ? pt->glass : pt->occluder) || !pt->verts || !pt->idx) continue;
        for (i = 0; i + 2 < pt->icount; i += 3) {
            float q[3][3];
            int e, m;
            for (e = 0; e < 3; e++) {
                const float *s = pt->verts + (size_t)pt->idx[i + e] * 8;
                float r[3];
                for (m = 0; m < 3; m++) r[m] = s[m] - j->c[m];
                q[e][0] = (dot3(r, u) * scale) + (float)RX_SIDE * 0.5f;
                q[e][1] = (dot3(r, v) * scale) + (float)RX_SIDE * 0.5f;
                q[e][2] = dot3(r, d);
            }
            rx_tri(map, q[0], q[1], q[2]);
        }
    }
}

/* Each vertex of the outside's parts and of the glass (late 0) or of the rest the cockpit's view draws (1), stepped out
   along its normal: seen from d when nothing of the map stands above it toward d (a texel and a half of slack, the
   map's own step). */
static void rx_try(const RxJob *j, const float *map, const float *d, const float *u, const float *v, uint16_t *seen,
                   int late) {
    const RainExpoIn *in = j->in;
    float scale = (float)RX_SIDE * 0.5f / j->r, texel = 2.0f * j->r / (float)RX_SIDE;
    int p, i;
    for (p = 0; p < in->nparts; p++) {
        const RainExpoPart *pt = &in->parts[p];
        if (!pt->verts || (pt->inside && !pt->glass) != late) continue;
        for (i = 0; i < pt->vcount; i++) {
            const float *s = pt->verts + (size_t)i * 8;
            float r[3], x, y, z;
            int m, ix, iy;
            for (m = 0; m < 3; m++) r[m] = s[m] + s[3 + m] * RX_LIFT - j->c[m];
            x = dot3(r, u) * scale + (float)RX_SIDE * 0.5f;
            y = dot3(r, v) * scale + (float)RX_SIDE * 0.5f;
            z = dot3(r, d);
            ix = (int)x;
            iy = (int)y;
            if (ix < 0 || iy < 0 || ix >= RX_SIDE || iy >= RX_SIDE || z >= map[(size_t)iy * RX_SIDE + ix] - 1.5f * texel)
                seen[j->first[p] + i]++;
        }
    }
}

/* A chunk of the directions: each one's depth map of the occluding parts and the outside's vertices tried against it,
   the glass's too (the cockpit's own windscreen: its water lies outside it, under the same sky as the body's glass);
   then the glass added to it and the other vertices the cockpit's view draws tried (behind its windows a closed
   cockpit stays dry, an open one still takes the rain from above). */
static void rx_chunk(void *arg, int item) {
    RxJob *j = (RxJob *)arg;
    const RainExpoIn *in = j->in;
    float *map = malloc(sizeof(float) * RX_SIDE * RX_SIDE);
    uint16_t *seen = j->seen[item];
    int k, p, insides = 0;
    for (p = 0; p < in->nparts; p++) insides |= in->parts[p].inside && !in->parts[p].glass && in->parts[p].verts;
    if (!map || !seen) {
        free(map);
        return;
    }
    for (k = item; k < RX_DIRS; k += j->chunks) {
        float d[3], u[3], v[3];
        size_t t;
        rx_dir(k, d, u, v);
        for (t = 0; t < (size_t)RX_SIDE * RX_SIDE; t++) map[t] = -1e30f;
        rx_parts(j, map, d, u, v, 0);
        rx_try(j, map, d, u, v, seen, 0);
        if (insides) {
            rx_parts(j, map, d, u, v, 1);
            rx_try(j, map, d, u, v, seen, 1);
        }
    }
    free(map);
}

/* The heat of a point: each ellipsoid's sat(k 0.2 (1 - d)^2), d its distance scaled by the radii, combined as a screen. */
static float rx_heat(const RainExpoIn *in, const float *p) {
    float h = 0.0f;
    int e;
    for (e = 0; e < in->nheat; e++) {
        const float *q = in->heat[e];
        float dx = (p[0] - q[0]) / q[3], dy = (p[1] - q[1]) / q[4], dz = (p[2] - q[2]) / q[5];
        float d = sqrtf(dx * dx + dy * dy + dz * dz), c;
        if (d >= 1.0f) continue;
        c = q[6] * 0.2f * (1.0f - d) * (1.0f - d);
        if (c > 1.0f) c = 1.0f;
        h = h * (1.0f - c) + c;
    }
    return h;
}

static uint64_t rx_fnv(uint64_t h, const void *data, size_t n) {
    const uint8_t *b = (const uint8_t *)data;
    size_t i;
    for (i = 0; i < n; i++) {
        h ^= b[i];
        h *= 1099511628211ull;
    }
    return h;
}

static void rx_cache_path(uint64_t key, char *out, size_t cap) {
    snprintf(out, cap, "%s/rainexp/%016llx.bin", plat_cache_dir(), (unsigned long long)key);
}

GlTex rainfx_expo_model(const RainExpoIn *in, int *first) {
    GlTex none = {0, 0, 0};
    GlTex tex;
    RxJob job;
    int p, n = 0, rows, k, from_cache = 0, kept = 0, dropped = 0, cock_n = 0, cock_sum = 0;
    uint8_t *rg = 0, *rgba;
    uint64_t key = 14695981039346656037ull, t0 = prof_now();
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    char path[PATH_CAP], line[320];
    unsigned version = RX_VERSION;
    if (!in || in->nparts <= 0) return none;
    for (p = 0; p < in->nparts; p++) {
        const RainExpoPart *pt = &in->parts[p];
        first[p] = n;
        if (pt->verts) n += pt->vcount;
    }
    if (n <= 0) return none;
    /* the key: the version and the settings, every part's vertices (place, normal), triangles and role, the heat */
    key = rx_fnv(key, &version, sizeof(version));
    for (p = 0; p < in->nparts; p++) {
        const RainExpoPart *pt = &in->parts[p];
        int i;
        key = rx_fnv(key, &pt->vcount, sizeof(pt->vcount));
        key = rx_fnv(key, &pt->occluder, sizeof(pt->occluder));
        key = rx_fnv(key, &pt->glass, sizeof(pt->glass));
        key = rx_fnv(key, &pt->inside, sizeof(pt->inside));
        if (!pt->verts) continue;
        for (i = 0; i < pt->vcount; i++) key = rx_fnv(key, pt->verts + (size_t)i * 8, 6 * sizeof(float));
        if ((pt->occluder || pt->glass) && pt->idx) key = rx_fnv(key, pt->idx, sizeof(uint16_t) * (size_t)pt->icount);
    }
    key = rx_fnv(key, in->heat, sizeof(in->heat[0]) * (size_t)in->nheat);
    rg = malloc((size_t)n * 2);
    if (!rg) return none;
    rx_cache_path(key, path, sizeof(path));
    {
        FILE *f = fopen(path, "rb");
        if (f) {
            uint32_t head[2] = {0, 0};
            if (fread(head, sizeof(head), 1, f) == 1 && head[0] == 0x31505852u && head[1] == (uint32_t)n &&
                fread(rg, 1, (size_t)n * 2, f) == (size_t)n * 2)
                from_cache = 1;
            fclose(f);
        }
    }
    if (!from_cache) {
        Jobs *pool;
        int cores = thread_core_count(), c;
        for (p = 0; p < in->nparts; p++) {
            const RainExpoPart *pt = &in->parts[p];
            int i, m;
            if (!pt->verts) continue;
            for (i = 0; i < pt->vcount; i++)
                for (m = 0; m < 3; m++) {
                    float v = pt->verts[(size_t)i * 8 + m];
                    if (v < lo[m]) lo[m] = v;
                    if (v > hi[m]) hi[m] = v;
                }
        }
        memset(&job, 0, sizeof(job));
        job.in = in;
        for (k = 0; k < 3; k++) job.c[k] = 0.5f * (lo[k] + hi[k]);
        job.r = 0.5f * sqrtf((hi[0] - lo[0]) * (hi[0] - lo[0]) + (hi[1] - lo[1]) * (hi[1] - lo[1]) + (hi[2] - lo[2]) * (hi[2] - lo[2])) + RX_LIFT + 0.05f;
        job.chunks = cores - 1 > 8 ? 8 : cores - 1 < 1 ? 1 : cores - 1;
        job.nverts = n;
        job.first = first;
        job.seen = calloc((size_t)job.chunks, sizeof(uint16_t *));
        if (!job.seen) {
            free(rg);
            return none;
        }
        for (c = 0; c < job.chunks; c++) job.seen[c] = calloc((size_t)n, sizeof(uint16_t));
        pool = job.chunks > 1 ? jobs_create("rain exposure", job.chunks - 1, THREAD_CORE_ANY, 256 * 1024) : 0;
        if (pool) {
            jobs_run(pool, rx_chunk, &job, job.chunks);
            jobs_free(pool);
        } else {
            for (c = 0; c < job.chunks; c++) rx_chunk(&job, c);
        }
        /* exposure = sat(seen / (256 x 0.28)) on 0..127, heat on 0..255; a part none of whose vertices passes 10/127
           takes none (a closed cockpit's inside stays dry) */
        for (p = 0; p < in->nparts; p++) {
            const RainExpoPart *pt = &in->parts[p];
            int i, top = 0;
            if (!pt->verts) continue;
            for (i = 0; i < pt->vcount; i++) {
                int v = first[p] + i, s = 0, e;
                for (c = 0; c < job.chunks; c++) s += job.seen[c] ? job.seen[c][v] : RX_DIRS / job.chunks;
                e = (int)(127.0f * fminf((float)s / ((float)RX_DIRS * RX_FULL), 1.0f) + 0.5f);
                rg[(size_t)v * 2] = (uint8_t)e;
                rg[(size_t)v * 2 + 1] = (uint8_t)(255.0f * rx_heat(in, pt->verts + (size_t)i * 8) + 0.5f);
                if (e > top) top = e;
            }
            if (pt->inside) {
                for (i = 0; i < pt->vcount && top > 10; i++) cock_sum += rg[(size_t)(first[p] + i) * 2];
                cock_n += pt->vcount;
            }
            if (top <= 10) {
                for (i = 0; i < pt->vcount; i++) rg[(size_t)(first[p] + i) * 2] = 0;
                dropped++;
            } else {
                kept++;
            }
        }
        for (c = 0; c < job.chunks; c++) free(job.seen[c]);
        free(job.seen);
        {
            char dir[PATH_CAP];
            FILE *f;
            snprintf(dir, sizeof(dir), "%s/rainexp", plat_cache_dir());
            plat_mkdir(plat_cache_dir());
            plat_mkdir(dir);
            f = fopen(path, "wb");
            if (f) {
                uint32_t head[2] = {0x31505852u, (uint32_t)n};
                fwrite(head, sizeof(head), 1, f);
                fwrite(rg, 1, (size_t)n * 2, f);
                fclose(f);
            }
        }
    }
    /* the texture: 1024 vertices a row, R the exposure (0..127), G the heat */
    rows = (n + 1023) / 1024;
    rgba = calloc((size_t)rows * 1024, 4);
    if (!rgba) {
        free(rg);
        return none;
    }
    for (k = 0; k < n; k++) {
        rgba[(size_t)k * 4] = rg[(size_t)k * 2];
        rgba[(size_t)k * 4 + 1] = rg[(size_t)k * 2 + 1];
        rgba[(size_t)k * 4 + 3] = 255;
    }
    tex = gfx_tex_rgba(rgba, 1024, rows, 0);
    free(rgba);
    if (in->keep) {
        *in->keep = rg;
        rg = 0;
    }
    free(rg);
    if (from_cache) {
        snprintf(line, sizeof(line), "rain on the cars: %s: the exposure of %d vertices read from the cache (%.1f ms)", in->name ? in->name : "a car",
                 n, (double)(prof_now() - t0) * 1e-3);
    } else {
        snprintf(line, sizeof(line), "rain on the cars: %s: the exposure of %d vertices made (%d directions, %d x %d maps; %d parts kept, %d dry; "
                 "drawn in the cockpit's view %d vertices, their mean exposure %.2f; %.0f ms)", in->name ? in->name : "a car", n, RX_DIRS, RX_SIDE,
                 RX_SIDE, kept, dropped, cock_n, cock_n ? (double)cock_sum / (127.0 * cock_n) : 0.0, (double)(prof_now() - t0) * 1e-3);
    }
    glview_log(line);
    if (tex.w != 1024) {
        /* (the GPU's memory short: a smaller texture would not map vertices to texels) */
        gfx_tex_free(tex.tex);
        return none;
    }
    return tex;
}
