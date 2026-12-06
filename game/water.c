/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "water.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "simmath.h" /* last: the C library's transcendental functions are poisoned after it */

/* The standing water of a track (water.h; PORTING "Standing water, puddles and aquaplaning (port choices)"). */

#define T WATER_TILE
#define TC WATER_TILE_CELLS
#define MTD_M (WATER_MTD_MM * 0.001f)
/* PAVDRN's sheet flow (water.h): y = [n a I / (36.1 S^0.5)]^0.6 mm with n = 0.0823 N_R^-0.174, N_R = q / nu, q = a I
   (m2/s); worked out, y = K (a I)^0.4956 S^-0.3 with K = (0.0823 / 36.1)^0.6 (3.6e6 nu)^0.1044 = 0.02970 (nu = 1.0e-6
   m2/s, water at 20 deg C). Check: a = 6 m, I = 25 mm/h, S = 2 %: 1.151 mm either way. */
#define FILM_K 0.02970f
#define FILM_EA 0.4956f
#define FILM_ES 0.3f
/* The least slope the sheet flow is reckoned with: 0.3 %, the least grade of a curbed high-type pavement (AASHTO, A
   Policy on Geometric Design of Highways and Streets); a flatter cell is taken as that (the film it would have where
   the water still runs). */
#define S_MIN 0.003f
/* A cell is in a depression when its filled height is above its own by more than this (m): the heights are floats. */
#define DEPTH_EPS 1.0e-6f
#define CARS 128

typedef struct Pond {
    int first, n;      /* its cells' depths under the spill in g_w.pcap[first..first + n), deepest first */
    int cum;           /* their prefix sums in g_w.pcum[cum..cum + n] */
    int spill;         /* the cell its water leaves by: the first of its cells the flood reached */
    int rank;          /* that cell's rank in the flood: the ponds that drain into it have a larger one */
    int down;          /* the pond its overflow runs into, -1 none */
    float own;         /* m2 of its own catchment */
    float spill_y;     /* m: its spill's height (its water's when full) */
    double vmax;       /* m3 */
    int tile_first, tile_n;
} Pond;

typedef struct Eject {
    int car;
    float x, z, ds, width;
} Eject;

static struct {
    int on;
    float x0, z0, cell, inv;
    int tw, th, nt;
    int32_t *tile;     /* tw x th: the tile's index, -1 none */
    int16_t *tpos;     /* nt x 2: the tile's place */
    uint16_t *cap;     /* per cell: its depth under its pond's spill, 0.01 mm */
    int32_t *pid;      /* per cell: its pond + 1, 0 none */
    uint16_t *film;    /* per cell: g - g_med of the runoff, in film_q units */
    uint8_t *flag;     /* per cell: WATER_IN, WATER_PAVED */
    uint16_t *roof;    /* per cell: 0 open, else 1 + the roof's height over roof_base in 5 cm */
    float roof_base;   /* m: the map's lowest ground less 1 m */
    float film_q, g_med;
    int np;
    Pond *pond;
    float *pcap;
    double *pcum;
    int *porder;       /* the ponds, those that drain into others first */
    int32_t *ptile;
    uint8_t *tfilm;    /* per tile: a cell of it has runoff */
    uint8_t *tdirty;   /* per tile: its texels changed since they were last given */
    uint8_t *twet;     /* per tile: its texels last given held water */
    uint32_t hash;
    WaterStats st;
    /* the session */
    double *vol, *inflow, *saved;
    float *def;
    uint16_t *recq; /* per pond: its fill last recorded (a 255th), 0xFFFF none yet */
    int rec_cursor;
    float kfilm, rain, woff;
    int nwet; /* the ponds holding water */
    float saved_kfilm, saved_rain, saved_woff;
    int have_saved;
    unsigned serial;
    Eject *ej;
    int nej, cej;
    /* ~Dry Line and ~Sun Drying (water.h): per cell its distance code (lat), per block its horizon (hz); the session's
       surface: per cell its wetness (sw), temperature (stemp) and last recorded 255th (sq), per block the sun's share
       (ssun, a 255th), per tile its texels changed (tsd); the tyres' wheels of the step (dj) */
    uint8_t *lat, *hz;
    float *sw, *stemp, *sw_saved;
    uint8_t *sq, *ssun, *tsd;
    int surf, surf_sun, srec_full, srec_cursor, srec_end, s_have_saved, s_idle;
    float s_rain, s_track, s_max, s_scale;
    unsigned s_serial;
    struct SurfDry {
        int car, n;
        float per_metre;
        WaterDryWheel w[4];
    } *dj;
    int ndj, cdj;
    unsigned s_wheels, s_lines;
    double s_taken;
    float car_depth[CARS];
    float car_wheel[CARS][4][3];
    int car_wheels[CARS];
    unsigned car_stamp[CARS], stamp;
} g_w;

/* ---- helpers ---- */

static int cell_of(int gx, int gz) {
    int t;
    if (gx < 0 || gz < 0 || gx >= g_w.tw * T || gz >= g_w.th * T) return -1;
    t = g_w.tile[(gz / T) * g_w.tw + gx / T];
    if (t < 0) return -1;
    return t * TC + (gz % T) * T + gx % T;
}

static void cell_xy(int c, int *gx, int *gz) {
    int t = c / TC, k = c % TC;
    *gx = g_w.tpos[2 * t] * T + k % T;
    *gz = g_w.tpos[2 * t + 1] * T + k / T;
}

float water_rain_mmh(float rain) {
    if (!(rain > 0.0f)) return 0.0f;
    if (rain > 1.0f) rain = 1.0f;
    return 50.0f * sim_powf(rain, 2.381f);
}

/* The runoff's depth per unit of g (mm) at the rain h: K I^0.4956. */
static float film_k(float rain) {
    float i = water_rain_mmh(rain);
    return i > 0.0f ? FILM_K * sim_powf(i, FILM_EA) : 0.0f;
}

/* The deficit D (m: the spill's height less the water's) of a pond holding v m3: with its cells' depths c_1 >= c_2 >=
   ... and S_k their sums, v = A (S_k - k D) for the k cells deeper than D (A a cell's area). */
static float deficit(const Pond *p, double v) {
    const float *c = g_w.pcap + p->first;
    const double *s = g_w.pcum + p->cum;
    double q = v / ((double)g_w.cell * (double)g_w.cell);
    int lo = 1, hi = p->n;
    if (q >= s[p->n]) return 0.0f;
    if (!(q > 0.0)) return c[0];
    while (lo < hi) {
        int m = (lo + hi) / 2;
        double vk = s[m] - (double)m * (m < p->n ? (double)c[m] : 0.0);
        if (vk >= q) hi = m;
        else lo = m + 1;
    }
    return (float)((s[lo] - q) / (double)lo);
}

/* A cell's standing water (mm): its pond's depth over it (what the physics finds). */
static float cell_pond_mm(int c) {
    int p;
    if (c < 0 || g_w.roof[c]) return 0.0f;
    p = g_w.pid[c];
    if (p) {
        float h = (float)g_w.cap[c] * 1.0e-5f - g_w.def[p - 1];
        if (h > 0.0f) return h * 1000.0f;
    }
    return 0.0f;
}

/* A cell's water as it is drawn (mm): its pond's depth over it and the runoff's excess, which fills the road's texture at
   the most (the runoff never stands over it, and the physics does not feel it: water.h). */
static float cell_mm(int c) {
    float d = 0.0f;
    int p;
    if (c < 0 || g_w.roof[c]) return 0.0f;
    p = g_w.pid[c];
    if (p) {
        float h = (float)g_w.cap[c] * 1.0e-5f - g_w.def[p - 1];
        if (h > 0.0f) d = h * 1000.0f;
    }
    if (g_w.film[c] && g_w.kfilm > 0.0f) d += sim_fminf(WATER_MTD_MM, g_w.kfilm * g_w.film_q * (float)g_w.film[c]);
    return d;
}

static void tile_dirty(int t) {
    int tx = g_w.tpos[2 * t], tz = g_w.tpos[2 * t + 1], dx, dz;
    for (dz = -1; dz <= 1; dz++)
        for (dx = -1; dx <= 1; dx++) {
            int x = tx + dx, z = tz + dz, u;
            if (x < 0 || z < 0 || x >= g_w.tw || z >= g_w.th) continue;
            u = g_w.tile[z * g_w.tw + x];
            if (u >= 0) g_w.tdirty[u] = 1;
        }
}

static void pond_set(int p, double v) {
    const Pond *q = &g_w.pond[p];
    float d;
    int k;
    if (v < 0.0) v = 0.0;
    if (v > q->vmax) v = q->vmax;
    g_w.nwet += (v > 0.0) - (g_w.vol[p] > 0.0);
    g_w.vol[p] = v;
    d = deficit(q, v);
    if (d != g_w.def[p]) {
        g_w.def[p] = d;
        for (k = 0; k < q->tile_n; k++) tile_dirty(g_w.ptile[q->tile_first + k]);
        g_w.serial++;
    }
}

static void film_set(float k) {
    int t;
    if (k == g_w.kfilm) return;
    g_w.kfilm = k;
    for (t = 0; t < g_w.nt; t++) {
        if (g_w.tfilm[t]) tile_dirty(t);
    }
    g_w.serial++;
}

/* ---- the build ---- */

typedef struct HeapItem {
    float key;
    uint32_t seq;
    int32_t c;
} HeapItem;

static int heap_less(const HeapItem *a, const HeapItem *b) {
    return a->key < b->key || (a->key == b->key && a->seq < b->seq);
}

static void heap_push(HeapItem *h, int *n, HeapItem it) {
    int i = (*n)++;
    while (i > 0) {
        int p = (i - 1) / 2;
        if (!heap_less(&it, &h[p])) break;
        h[i] = h[p];
        i = p;
    }
    h[i] = it;
}

static HeapItem heap_pop(HeapItem *h, int *n) {
    HeapItem top = h[0], last = h[--(*n)];
    int i = 0;
    for (;;) {
        int l = 2 * i + 1, r = l + 1, m = i;
        const HeapItem *best = &last;
        if (l < *n && heap_less(&h[l], best)) m = l, best = &h[l];
        if (r < *n && heap_less(&h[r], best)) m = r;
        if (m == i) break;
        h[i] = h[m];
        i = m;
    }
    if (*n > 0) h[i] = last;
    return top;
}

static int cmp_float_up(const void *a, const void *b) {
    float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y ? 1 : 0;
}

static int cmp_float_down(const void *a, const void *b) {
    return cmp_float_up(b, a);
}

static int *g_sort_rank;
static int g_water_stats;
void water_test_stats(int on) {
    g_water_stats = on;
}
static int getenv_water_stats(void) {
    return g_water_stats;
}
static int cmp_pond_rank(const void *a, const void *b) {
    int x = *(const int *)a, y = *(const int *)b;
    /* the larger rank first: the ponds that drain into others before them */
    return g_sort_rank[y] - g_sort_rank[x];
}

static uint32_t fnv(uint32_t h, const void *p, size_t n) {
    const uint8_t *b = p;
    size_t i;
    for (i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}

void water_free(void) {
    free(g_w.tile);
    free(g_w.tpos);
    free(g_w.cap);
    free(g_w.pid);
    free(g_w.film);
    free(g_w.flag);
    free(g_w.roof);
    free(g_w.pond);
    free(g_w.pcap);
    free(g_w.pcum);
    free(g_w.porder);
    free(g_w.ptile);
    free(g_w.tfilm);
    free(g_w.tdirty);
    free(g_w.twet);
    free(g_w.vol);
    free(g_w.inflow);
    free(g_w.saved);
    free(g_w.def);
    free(g_w.recq);
    free(g_w.ej);
    free(g_w.lat);
    free(g_w.hz);
    free(g_w.sw);
    free(g_w.stemp);
    free(g_w.sw_saved);
    free(g_w.sq);
    free(g_w.ssun);
    free(g_w.tsd);
    free(g_w.dj);
    memset(&g_w, 0, sizeof(g_w));
}

int water_present(void) {
    return g_w.on;
}

/* The session's arrays, from the ponds (the build and the cache's read). */
static int session_alloc(void) {
    int np = g_w.np > 0 ? g_w.np : 1, t;
    g_w.vol = calloc((size_t)np, sizeof(double));
    g_w.inflow = calloc((size_t)np, sizeof(double));
    g_w.saved = calloc((size_t)np, sizeof(double));
    g_w.def = calloc((size_t)np, sizeof(float));
    g_w.recq = malloc(sizeof(uint16_t) * (size_t)np);
    g_w.tdirty = calloc((size_t)(g_w.nt > 0 ? g_w.nt : 1), 1);
    g_w.twet = calloc((size_t)(g_w.nt > 0 ? g_w.nt : 1), 1);
    if (!g_w.vol || !g_w.inflow || !g_w.saved || !g_w.def || !g_w.recq || !g_w.tdirty || !g_w.twet) return 0;
    if (g_w.lat) {
        size_t n = (size_t)g_w.nt * TC;
        g_w.sw = calloc(n, sizeof(float));
        g_w.stemp = calloc(n, sizeof(float));
        g_w.sq = calloc(n, 1);
        g_w.ssun = malloc((size_t)g_w.nt * WATER_BLOCKS);
        g_w.tsd = malloc((size_t)g_w.nt);
        if (!g_w.sw || !g_w.stemp || !g_w.sq || !g_w.ssun || !g_w.tsd) return 0;
        memset(g_w.ssun, 255, (size_t)g_w.nt * WATER_BLOCKS);
        memset(g_w.tsd, 1, (size_t)g_w.nt);
        g_w.surf = 1;
        g_w.surf_sun = g_w.hz != 0;
        g_w.srec_full = 1;
    }
    memset(g_w.recq, 0xFF, sizeof(uint16_t) * (size_t)np);
    for (t = 0; t < g_w.np; t++) g_w.def[t] = g_w.pond[t].n > 0 ? g_w.pcap[g_w.pond[t].first] : 0.0f;
    g_w.nwet = 0;
    for (t = 0; t < g_w.nt; t++) g_w.tdirty[t] = 1;
    g_w.inv = 1.0f / g_w.cell;
    g_w.hash = fnv(2166136261u, &g_w.np, sizeof(g_w.np));
    g_w.hash = fnv(g_w.hash, &g_w.nt, sizeof(g_w.nt));
    if (g_w.np > 0) g_w.hash = fnv(g_w.hash, g_w.pcap, sizeof(float) * (size_t)(g_w.pond[g_w.np - 1].first + g_w.pond[g_w.np - 1].n));
    return 1;
}

int water_build(const WaterBuildIn *in, WaterStats *st) {
    int n, c, k, i, hn = 0, ranks = 0, np = 0, ncap = 0, ntile = 0;
    uint32_t seq = 0;
    float *filled = 0, *acc = 0, *g = 0, *slope = 0, gmax = 0;
    int32_t *recv = 0, *order = 0, *rank = 0, *stack = 0;
    uint8_t *seen = 0;
    HeapItem *heap = 0;
    static const int k_dx[8] = {1, -1, 0, 0, 1, 1, -1, -1}, k_dz[8] = {0, 0, 1, -1, 1, -1, 1, -1};
    water_free();
    memset(st, 0, sizeof(*st));
    if (!in || in->ntiles <= 0 || !(in->cell > 0)) return 0;
    n = in->ntiles * TC;
    g_w.x0 = in->x0;
    g_w.z0 = in->z0;
    g_w.cell = in->cell;
    g_w.tw = in->tw;
    g_w.th = in->th;
    g_w.nt = in->ntiles;
    g_w.tile = malloc(sizeof(int32_t) * (size_t)in->tw * (size_t)in->th);
    g_w.tpos = malloc(sizeof(int16_t) * 2 * (size_t)in->ntiles);
    g_w.cap = calloc((size_t)n, sizeof(uint16_t));
    g_w.pid = calloc((size_t)n, sizeof(int32_t));
    g_w.film = calloc((size_t)n, sizeof(uint16_t));
    g_w.flag = malloc((size_t)n);
    g_w.roof = calloc((size_t)n, sizeof(uint16_t));
    g_w.tfilm = calloc((size_t)in->ntiles, 1);
    filled = malloc(sizeof(float) * (size_t)n);
    acc = calloc((size_t)n, sizeof(float));
    recv = malloc(sizeof(int32_t) * (size_t)n);
    order = malloc(sizeof(int32_t) * (size_t)n);
    rank = malloc(sizeof(int32_t) * (size_t)n);
    seen = calloc((size_t)n, 1);
    heap = malloc(sizeof(HeapItem) * (size_t)n);
    if (!g_w.tile || !g_w.tpos || !g_w.cap || !g_w.pid || !g_w.film || !g_w.flag || !g_w.roof || !g_w.tfilm || !filled || !acc || !recv ||
        !order || !rank || !seen || !heap)
        goto fail;
    memcpy(g_w.tile, in->tile_of, sizeof(int32_t) * (size_t)in->tw * (size_t)in->th);
    for (i = 0; i < in->tw * in->th; i++) {
        int t = in->tile_of[i];
        if (t >= 0 && t < in->ntiles) {
            g_w.tpos[2 * t] = (int16_t)(i % in->tw);
            g_w.tpos[2 * t + 1] = (int16_t)(i / in->tw);
        }
    }
    memcpy(g_w.flag, in->flag, (size_t)n);
    /* ~Dry Line, ~Sun Drying: the cells' distances to the wet line and the blocks' horizons, kept as given */
    if (in->lat) {
        g_w.lat = malloc((size_t)n);
        if (!g_w.lat) goto fail;
        memcpy(g_w.lat, in->lat, (size_t)n);
        if (in->horizon) {
            g_w.hz = malloc((size_t)in->ntiles * WATER_BLOCKS * WATER_SUN_DIRS);
            if (!g_w.hz) goto fail;
            memcpy(g_w.hz, in->horizon, (size_t)in->ntiles * WATER_BLOCKS * WATER_SUN_DIRS);
        }
    }
    /* ~Rain Shelter: the roofs over the cells, from the map's base (its lowest ground less 1 m) in 5 cm */
    {
        float lo = 1e30f;
        for (c = 0; c < n; c++) {
            if ((in->flag[c] & WATER_IN) && in->y[c] < lo) lo = in->y[c];
        }
        g_w.roof_base = lo < 1e29f ? lo - 1.0f : 0.0f;
        for (c = 0; c < n && in->roof; c++) {
            float r = in->roof[c];
            int q;
            if (!(in->flag[c] & WATER_IN) || !(r < 1e29f)) continue;
            q = (int)((r - g_w.roof_base) / 0.05f + 0.5f) + 1;
            g_w.roof[c] = (uint16_t)(q < 1 ? 1 : q > 0x7FFF ? 0x7FFF : q); /* from 0x8000 the drawing's ponds (water_tile_texels) */
            st->roofed++;
        }
    }
    /* The flood (Barnes et al. 2014, "Priority-Flood"): the outlets first, at their own heights (the cells that are not
       paved take the water in; a paved cell beside the corridor's edge lets it out of the map), then from the lowest
       cell reached each neighbour not yet reached, raised to it if lower: the filled surface, and the drainage tree (a
       cell drains into the one it was reached from; on a filled flat, toward its outlet). Ties go in the order reached:
       the same answer on every machine. */
    for (c = 0; c < n; c++) {
        recv[c] = -1;
        filled[c] = in->y[c];
        if (!(in->flag[c] & WATER_IN)) continue;
        st->cells++;
        if (in->flag[c] & WATER_PAVED) st->paved++;
    }
    for (c = 0; c < n; c++) {
        int gx, gz, outlet = 0;
        if (!(in->flag[c] & WATER_IN)) continue;
        if (!(in->flag[c] & WATER_PAVED)) {
            outlet = 1;
        } else {
            cell_xy(c, &gx, &gz);
            for (k = 0; k < 8 && !outlet; k++) {
                int m = cell_of(gx + k_dx[k], gz + k_dz[k]);
                if (m < 0 || !(in->flag[m] & WATER_IN)) outlet = 1;
            }
        }
        if (outlet) {
            HeapItem it = {filled[c], seq++, c};
            seen[c] = 1;
            heap_push(heap, &hn, it);
            st->outlets++;
        }
    }
    while (hn > 0) {
        HeapItem it = heap_pop(heap, &hn);
        int gx, gz;
        c = it.c;
        rank[c] = ranks;
        order[ranks++] = c;
        cell_xy(c, &gx, &gz);
        for (k = 0; k < 8; k++) {
            int m = cell_of(gx + k_dx[k], gz + k_dz[k]);
            HeapItem nx;
            if (m < 0 || seen[m] || !(in->flag[m] & WATER_IN)) continue;
            seen[m] = 1;
            if (filled[m] < filled[c]) filled[m] = filled[c];
            recv[m] = c;
            nx.key = filled[m];
            nx.seq = seq++;
            nx.c = m;
            heap_push(heap, &hn, nx);
        }
    }
    free(heap);
    heap = 0;
    /* The slope of each paved cell (the surface's own, by its neighbours; the film's S), and the accumulation: each
       paved cell's own area, passed down the tree to its receiver while that is paved (from the highest ranks down). */
    slope = malloc(sizeof(float) * (size_t)n);
    if (!slope) goto fail;
    for (c = 0; c < n; c++) {
        int gx, gz, l, r, u, d;
        float sx = 0, sz = 0, s;
        slope[c] = S_MIN;
        if ((in->flag[c] & (WATER_IN | WATER_PAVED)) != (WATER_IN | WATER_PAVED)) continue;
        cell_xy(c, &gx, &gz);
        l = cell_of(gx - 1, gz);
        r = cell_of(gx + 1, gz);
        u = cell_of(gx, gz - 1);
        d = cell_of(gx, gz + 1);
        if (l >= 0 && !(in->flag[l] & WATER_IN)) l = -1;
        if (r >= 0 && !(in->flag[r] & WATER_IN)) r = -1;
        if (u >= 0 && !(in->flag[u] & WATER_IN)) u = -1;
        if (d >= 0 && !(in->flag[d] & WATER_IN)) d = -1;
        if (l >= 0 && r >= 0) sx = (in->y[r] - in->y[l]) / (2.0f * in->cell);
        else if (r >= 0) sx = (in->y[r] - in->y[c]) / in->cell;
        else if (l >= 0) sx = (in->y[c] - in->y[l]) / in->cell;
        if (u >= 0 && d >= 0) sz = (in->y[d] - in->y[u]) / (2.0f * in->cell);
        else if (d >= 0) sz = (in->y[d] - in->y[c]) / in->cell;
        else if (u >= 0) sz = (in->y[c] - in->y[u]) / in->cell;
        s = sqrtf(sx * sx + sz * sz);
        slope[c] = s > S_MIN ? s : S_MIN;
        acc[c] = g_w.roof[c] ? 0.0f : in->cell * in->cell;
    }
    /* The sheet flow spreads: each paved cell, from the farthest upstream down, gives what reached it to its lower
       neighbours in proportion to the slope to each to the power 1.1 (Freeman 1991, "Calculating catchment area with
       divergent flow based on a regular grid"), a neighbour that takes the water in (not paved, off the map) keeping its
       share; on a flat (no lower neighbour) all of it goes down the flood's tree, toward the outlet. */
    for (i = ranks - 1; i >= 0; i--) {
        int gx, gz, r, nb[8];
        float w[8], sum = 0;
        c = order[i];
        if (!(in->flag[c] & WATER_PAVED) || !(acc[c] > 0)) continue;
        cell_xy(c, &gx, &gz);
        for (k = 0; k < 8; k++) {
            int m = cell_of(gx + k_dx[k], gz + k_dz[k]);
            float dh;
            nb[k] = m;
            w[k] = 0;
            if (m < 0 || !(in->flag[m] & WATER_IN) || rank[m] >= rank[c]) continue;
            dh = filled[c] - filled[m];
            if (!(dh > 0)) continue;
            w[k] = sim_powf(dh / (in->cell * (k < 4 ? 1.0f : 1.41421356f)), 1.1f);
            sum += w[k];
        }
        if (sum > 0) {
            for (k = 0; k < 8; k++) {
                if (w[k] > 0 && (in->flag[nb[k]] & WATER_PAVED)) acc[nb[k]] += acc[c] * (w[k] / sum);
            }
        } else {
            r = recv[c];
            if (r >= 0 && (in->flag[r] & WATER_PAVED)) acc[r] += acc[c];
        }
    }
    /* The runoff's g = a^0.4956 S^-0.3 of each paved cell, its median over them, and the excess kept. */
    g = malloc(sizeof(float) * (size_t)(st->paved > 0 ? st->paved : 1));
    if (!g) goto fail;
    if (getenv_water_stats()) {
        /* port tool: the slopes' and the areas' quantiles of the paved cells (the log) */
        int np2 = 0, flat = 0;
        for (c = 0; c < n; c++) {
            if ((in->flag[c] & (WATER_IN | WATER_PAVED)) != (WATER_IN | WATER_PAVED)) continue;
            g[np2++] = slope[c];
            if (slope[c] <= S_MIN) flat++;
        }
        if (np2 > 0) {
            qsort(g, (size_t)np2, sizeof(float), cmp_float_up);
            st->s_q[0] = g[np2 / 10];
            st->s_q[1] = g[np2 / 2];
            st->s_q[2] = g[np2 * 9 / 10];
            st->flat = flat;
        }
        np2 = 0;
        for (c = 0; c < n; c++) {
            if ((in->flag[c] & (WATER_IN | WATER_PAVED)) != (WATER_IN | WATER_PAVED)) continue;
            g[np2++] = acc[c] / in->cell;
        }
        if (np2 > 0) {
            qsort(g, (size_t)np2, sizeof(float), cmp_float_up);
            st->a_q[0] = g[np2 / 10];
            st->a_q[1] = g[np2 / 2];
            st->a_q[2] = g[np2 * 9 / 10];
        }
    }
    for (c = 0, i = 0; c < n; c++) {
        if ((in->flag[c] & (WATER_IN | WATER_PAVED)) != (WATER_IN | WATER_PAVED)) continue;
        acc[c] = sim_powf(acc[c] / in->cell, FILM_EA) * sim_powf(slope[c], -FILM_ES);
        g[i++] = acc[c];
    }
    if (i > 0) {
        qsort(g, (size_t)i, sizeof(float), cmp_float_up);
        g_w.g_med = g[i / 2];
    }
    for (c = 0; c < n; c++) {
        float e;
        if ((in->flag[c] & (WATER_IN | WATER_PAVED)) != (WATER_IN | WATER_PAVED)) continue;
        e = acc[c] - g_w.g_med;
        if (e > gmax) gmax = e;
    }
    g_w.film_q = gmax > 0 ? gmax / 65535.0f : 0.0f;
    for (c = 0; c < n; c++) {
        float e;
        if ((in->flag[c] & (WATER_IN | WATER_PAVED)) != (WATER_IN | WATER_PAVED)) continue;
        e = acc[c] - g_w.g_med;
        if (e > 0 && g_w.film_q > 0 && !g_w.roof[c]) {
            int q = (int)(e / g_w.film_q + 0.5f);
            g_w.film[c] = (uint16_t)(q > 65535 ? 65535 : q);
            if (g_w.film[c]) g_w.tfilm[c / TC] = 1;
        }
    }
    free(g);
    g = 0;
    free(slope);
    slope = 0;
    /* acc is g now; the accumulation is needed again for the ponds' catchments: recount it. */
    for (c = 0; c < n; c++) acc[c] = (in->flag[c] & (WATER_IN | WATER_PAVED)) == (WATER_IN | WATER_PAVED) && !g_w.roof[c] ? in->cell * in->cell : 0.0f;
    for (i = ranks - 1; i >= 0; i--) {
        int r;
        c = order[i];
        r = recv[c];
        if (!(in->flag[c] & WATER_PAVED) || r < 0 || !(in->flag[r] & WATER_PAVED)) continue;
        acc[r] += acc[c];
    }
    /* The ponds: the paved cells raised by the flood, joined with their neighbours at the same filled height; kept when
       the deepest is deeper than the texture (shallower, its water lies in the texture: no standing water). */
    stack = malloc(sizeof(int32_t) * (size_t)n);
    if (!stack) goto fail;
    memset(seen, 0, (size_t)n);
    for (i = 0; i < ranks; i++) {
        int top = 0, cnt = 0, first_rank = 0x7FFFFFFF, spill = -1;
        float deepest = 0;
        c = order[i];
        if (seen[c] || !(in->flag[c] & WATER_PAVED) || g_w.roof[c] || !(filled[c] - in->y[c] > DEPTH_EPS)) continue;
        seen[c] = 1;
        stack[top++] = c;
        while (top > 0) {
            int m = stack[--top], gx, gz;
            float d = filled[m] - in->y[m];
            if (d > deepest) deepest = d;
            if (rank[m] < first_rank) first_rank = rank[m], spill = m;
            cnt++;
            /* the component's cells are listed in acc's place later: mark them by a negative pid for now */
            g_w.pid[m] = -(np + 1);
            cell_xy(m, &gx, &gz);
            for (k = 0; k < 8; k++) {
                int q = cell_of(gx + k_dx[k], gz + k_dz[k]);
                if (q < 0 || seen[q] || !(in->flag[q] & WATER_PAVED) || g_w.roof[q] || filled[q] != filled[m] || !(filled[q] - in->y[q] > DEPTH_EPS)) continue;
                seen[q] = 1;
                stack[top++] = q;
            }
        }
        if (deepest * 1000.0f < WATER_MTD_MM || in->ponds_off || (in->pond_max > 0.0f && deepest > in->pond_max)) {
            /* too shallow: no pond (its cells stay without one); the same for a map of the ground's (WaterBuildIn
               pond_max, ponds_off) */
            if (deepest * 1000.0f < WATER_MTD_MM) st->ponds_small++;
            else if (in->ponds_off) st->ponds_off++;
            else st->ponds_deep++;
            {
                /* clear the marks of this component */
                int top2 = 0, gx, gz;
                stack[top2++] = spill;
                g_w.pid[spill] = 0;
                while (top2 > 0) {
                    int m = stack[--top2];
                    cell_xy(m, &gx, &gz);
                    for (k = 0; k < 8; k++) {
                        int q = cell_of(gx + k_dx[k], gz + k_dz[k]);
                        if (q < 0 || g_w.pid[q] != -(np + 1)) continue;
                        g_w.pid[q] = 0;
                        stack[top2++] = q;
                    }
                }
            }
            continue;
        }
        {
            Pond *grown = realloc(g_w.pond, sizeof(Pond) * (size_t)(np + 1));
            if (!grown) goto fail;
            g_w.pond = grown;
        }
        memset(&g_w.pond[np], 0, sizeof(Pond));
        g_w.pond[np].n = cnt;
        g_w.pond[np].spill = spill;
        g_w.pond[np].spill_y = filled[spill];
        g_w.pond[np].rank = first_rank;
        g_w.pond[np].down = -1;
        ncap += cnt;
        if (deepest > st->deepest) st->deepest = deepest;
        np++;
    }
    /* the marks become the ponds' numbers; each pond's cells' depths, deepest first, with their sums */
    g_w.np = np;
    g_w.pcap = malloc(sizeof(float) * (size_t)(ncap > 0 ? ncap : 1));
    g_w.pcum = malloc(sizeof(double) * (size_t)(ncap + np + 1));
    g_w.porder = malloc(sizeof(int) * (size_t)(np > 0 ? np : 1));
    if (!g_w.pcap || !g_w.pcum || !g_w.porder) goto fail;
    {
        int at = 0, cat = 0;
        for (i = 0; i < np; i++) {
            g_w.pond[i].first = at;
            g_w.pond[i].cum = cat;
            at += g_w.pond[i].n;
            cat += g_w.pond[i].n + 1;
            g_w.pond[i].n = 0;
        }
    }
    for (c = 0; c < n; c++) {
        int p;
        float d;
        if (g_w.pid[c] >= 0) continue;
        p = -g_w.pid[c] - 1;
        g_w.pid[c] = p + 1;
        d = filled[c] - in->y[c];
        {
            int q = (int)(d * 100000.0f + 0.5f);
            g_w.cap[c] = (uint16_t)(q > 65535 ? 65535 : q < 1 ? 1 : q);
        }
        g_w.pcap[g_w.pond[p].first + g_w.pond[p].n++] = (float)g_w.cap[c] * 1.0e-5f;
    }
    for (i = 0; i < np; i++) {
        Pond *p = &g_w.pond[i];
        double s = 0;
        int j, r;
        qsort(g_w.pcap + p->first, (size_t)p->n, sizeof(float), cmp_float_down);
        g_w.pcum[p->cum] = 0;
        for (j = 0; j < p->n; j++) {
            s += (double)g_w.pcap[p->first + j];
            g_w.pcum[p->cum + j + 1] = s;
        }
        p->vmax = s * (double)in->cell * (double)in->cell;
        st->vmax += (float)p->vmax;
        st->area += (float)p->n * in->cell * in->cell;
        /* the pond below: down the tree from the spill until another pond's cell, or the water leaves */
        r = recv[p->spill];
        while (r >= 0 && (in->flag[r] & WATER_PAVED)) {
            if (g_w.pid[r] && g_w.pid[r] - 1 != i) {
                p->down = g_w.pid[r] - 1;
                break;
            }
            r = recv[r];
        }
    }
    /* its own catchment: what reaches its spill less what reaches the spills of the ponds that overflow into it */
    for (i = 0; i < np; i++) g_w.pond[i].own = acc[g_w.pond[i].spill];
    for (i = 0; i < np; i++) {
        int d = g_w.pond[i].down;
        if (d >= 0) g_w.pond[d].own -= acc[g_w.pond[i].spill];
    }
    for (i = 0; i < np; i++) {
        float least = (float)g_w.pond[i].n * in->cell * in->cell;
        if (g_w.pond[i].own < least) g_w.pond[i].own = least;
        g_w.porder[i] = i;
    }
    {
        /* the ponds ordered by their spills' ranks, the larger first (the spill of a pond's cell is its own rank's) */
        int *rk = malloc(sizeof(int) * (size_t)(np > 0 ? np : 1));
        if (!rk) goto fail;
        for (i = 0; i < np; i++) rk[i] = g_w.pond[i].rank;
        g_sort_rank = rk;
        qsort(g_w.porder, (size_t)np, sizeof(int), cmp_pond_rank);
        free(rk);
        g_sort_rank = 0;
    }
    /* each pond's tiles */
    {
        int32_t *last = malloc(sizeof(int32_t) * (size_t)in->ntiles);
        if (!last) goto fail;
        for (i = 0; i < in->ntiles; i++) last[i] = -1;
        g_w.ptile = 0;
        /* a first pass counts, a second fills */
        {
            int *cnt = calloc((size_t)(np > 0 ? np : 1), sizeof(int));
            int at = 0;
            if (!cnt) {
                free(last);
                goto fail;
            }
            for (c = 0; c < n; c++) {
                int p = g_w.pid[c] - 1, t = c / TC;
                if (p < 0 || last[t] == p) continue;
                last[t] = p;
                cnt[p]++;
            }
            for (i = 0; i < np; i++) {
                g_w.pond[i].tile_first = at;
                at += cnt[i];
                g_w.pond[i].tile_n = 0;
            }
            ntile = at;
            g_w.ptile = malloc(sizeof(int32_t) * (size_t)(ntile > 0 ? ntile : 1));
            if (!g_w.ptile) {
                free(cnt);
                free(last);
                goto fail;
            }
            for (i = 0; i < in->ntiles; i++) last[i] = -1;
            for (c = 0; c < n; c++) {
                int p = g_w.pid[c] - 1, t = c / TC, j, dup = 0;
                if (p < 0 || last[t] == p) continue;
                last[t] = p;
                /* a pond's cells may come back to a tile after another pond's: no tile twice */
                for (j = 0; j < g_w.pond[p].tile_n; j++) {
                    if (g_w.ptile[g_w.pond[p].tile_first + j] == t) dup = 1;
                }
                if (dup) continue;
                if (g_w.pond[p].tile_n < cnt[p]) g_w.ptile[g_w.pond[p].tile_first + g_w.pond[p].tile_n++] = t;
            }
            free(cnt);
        }
        free(last);
    }
    st->ponds = np;
    st->g_med = g_w.g_med;
    free(filled);
    free(acc);
    free(recv);
    free(order);
    free(rank);
    free(seen);
    free(stack);
    if (!session_alloc()) {
        water_free();
        return 0;
    }
    g_w.st = *st;
    g_w.on = 1;
    return 1;
fail:
    free(filled);
    free(acc);
    free(recv);
    free(order);
    free(rank);
    free(seen);
    free(heap);
    free(g);
    free(slope);
    free(stack);
    water_free();
    memset(st, 0, sizeof(*st));
    return 0;
}

size_t water_bytes(void) {
    size_t n = (size_t)g_w.nt * TC, b;
    if (!g_w.on) return 0;
    b = sizeof(int32_t) * (size_t)g_w.tw * (size_t)g_w.th + 4 * (size_t)g_w.nt + n * (2 + 4 + 2 + 1 + 2) + 3 * (size_t)g_w.nt;
    b += sizeof(Pond) * (size_t)g_w.np + sizeof(int) * (size_t)g_w.np;
    if (g_w.np > 0) {
        size_t cells = (size_t)(g_w.pond[g_w.np - 1].first + g_w.pond[g_w.np - 1].n);
        b += cells * sizeof(float) + (cells + (size_t)g_w.np) * sizeof(double);
        b += sizeof(int32_t) * (size_t)(g_w.pond[g_w.np - 1].tile_first + g_w.pond[g_w.np - 1].tile_n);
    }
    b += (size_t)g_w.np * (3 * sizeof(double) + sizeof(float) + sizeof(uint16_t));
    if (g_w.lat) b += n * (1 + 2 * sizeof(float) + 1) + (size_t)g_w.nt * (WATER_BLOCKS + 1);
    if (g_w.hz) b += (size_t)g_w.nt * WATER_BLOCKS * WATER_SUN_DIRS;
    return b;
}

/* ---- the cache ---- */

#define CACHE_MAGIC 0x31525457u /* "WTR1" */

typedef struct IoSum {
    WaterIo fn;
    void *ctx;
    uint32_t sum;
    int ok;
} IoSum;

static void io_put(IoSum *s, const void *p, size_t n) {
    if (!s->ok || !n) return;
    if (!s->fn(s->ctx, (void *)p, n)) s->ok = 0;
    s->sum = fnv(s->sum, p, n);
}

static void io_get(IoSum *s, void *p, size_t n) {
    if (!s->ok || !n) return;
    if (!s->fn(s->ctx, p, n)) {
        s->ok = 0;
        return;
    }
    s->sum = fnv(s->sum, p, n);
}

static size_t pond_cells(void) {
    return g_w.np > 0 ? (size_t)(g_w.pond[g_w.np - 1].first + g_w.pond[g_w.np - 1].n) : 0;
}

static size_t pond_tiles(void) {
    return g_w.np > 0 ? (size_t)(g_w.pond[g_w.np - 1].tile_first + g_w.pond[g_w.np - 1].tile_n) : 0;
}

int water_write(WaterIo out, void *ctx) {
    IoSum s = {out, ctx, 2166136261u, 1};
    uint32_t head[8];
    size_t n = (size_t)g_w.nt * TC, pc = pond_cells(), pt = pond_tiles();
    uint32_t sum;
    if (!g_w.on) return 0;
    head[0] = CACHE_MAGIC;
    head[1] = WATER_VERSION;
    head[2] = (uint32_t)g_w.tw;
    head[3] = (uint32_t)g_w.th;
    head[4] = (uint32_t)g_w.nt;
    head[5] = (uint32_t)g_w.np;
    head[6] = (uint32_t)pc;
    head[7] = (uint32_t)pt;
    io_put(&s, head, sizeof(head));
    io_put(&s, &g_w.x0, sizeof(float));
    io_put(&s, &g_w.z0, sizeof(float));
    io_put(&s, &g_w.cell, sizeof(float));
    io_put(&s, &g_w.film_q, sizeof(float));
    io_put(&s, &g_w.g_med, sizeof(float));
    io_put(&s, &g_w.roof_base, sizeof(float));
    io_put(&s, &g_w.st, sizeof(g_w.st));
    io_put(&s, g_w.tile, sizeof(int32_t) * (size_t)g_w.tw * (size_t)g_w.th);
    io_put(&s, g_w.tpos, sizeof(int16_t) * 2 * (size_t)g_w.nt);
    io_put(&s, g_w.cap, sizeof(uint16_t) * n);
    io_put(&s, g_w.pid, sizeof(int32_t) * n);
    io_put(&s, g_w.film, sizeof(uint16_t) * n);
    io_put(&s, g_w.flag, n);
    io_put(&s, g_w.roof, sizeof(uint16_t) * n);
    io_put(&s, g_w.tfilm, (size_t)g_w.nt);
    io_put(&s, g_w.pond, sizeof(Pond) * (size_t)g_w.np);
    io_put(&s, g_w.pcap, sizeof(float) * pc);
    io_put(&s, g_w.pcum, sizeof(double) * (pc + (size_t)g_w.np));
    io_put(&s, g_w.porder, sizeof(int) * (size_t)g_w.np);
    io_put(&s, g_w.ptile, sizeof(int32_t) * pt);
    {
        /* ~Dry Line, ~Sun Drying: which of the cells' distances and the blocks' horizons follow */
        uint32_t has = (g_w.lat ? 1u : 0u) | (g_w.hz ? 2u : 0u);
        io_put(&s, &has, sizeof(has));
        if (g_w.lat) io_put(&s, g_w.lat, n);
        if (g_w.hz) io_put(&s, g_w.hz, (size_t)g_w.nt * WATER_BLOCKS * WATER_SUN_DIRS);
    }
    sum = s.sum;
    if (s.ok && !out(ctx, &sum, sizeof(sum))) s.ok = 0;
    return s.ok;
}

int water_read(WaterIo in, void *ctx, WaterStats *st) {
    IoSum s = {in, ctx, 2166136261u, 1};
    uint32_t head[8], sum = 0;
    size_t n, pc, pt;
    water_free();
    io_get(&s, head, sizeof(head));
    if (!s.ok || head[0] != CACHE_MAGIC || head[1] != WATER_VERSION || head[4] == 0 || head[4] > (1u << 24) ||
        (uint64_t)head[2] * head[3] > (1u << 26))
        return 0;
    g_w.tw = (int)head[2];
    g_w.th = (int)head[3];
    g_w.nt = (int)head[4];
    g_w.np = (int)head[5];
    pc = head[6];
    pt = head[7];
    n = (size_t)g_w.nt * TC;
    io_get(&s, &g_w.x0, sizeof(float));
    io_get(&s, &g_w.z0, sizeof(float));
    io_get(&s, &g_w.cell, sizeof(float));
    io_get(&s, &g_w.film_q, sizeof(float));
    io_get(&s, &g_w.g_med, sizeof(float));
    io_get(&s, &g_w.roof_base, sizeof(float));
    io_get(&s, &g_w.st, sizeof(g_w.st));
    if (!s.ok || !(g_w.cell > 0)) {
        water_free();
        return 0;
    }
    g_w.tile = malloc(sizeof(int32_t) * (size_t)g_w.tw * (size_t)g_w.th);
    g_w.tpos = malloc(sizeof(int16_t) * 2 * (size_t)g_w.nt);
    g_w.cap = malloc(sizeof(uint16_t) * n);
    g_w.pid = malloc(sizeof(int32_t) * n);
    g_w.film = malloc(sizeof(uint16_t) * n);
    g_w.flag = malloc(n);
    g_w.roof = malloc(sizeof(uint16_t) * n);
    g_w.tfilm = malloc((size_t)g_w.nt);
    g_w.pond = malloc(sizeof(Pond) * (size_t)(g_w.np > 0 ? g_w.np : 1));
    g_w.pcap = malloc(sizeof(float) * (pc > 0 ? pc : 1));
    g_w.pcum = malloc(sizeof(double) * (pc + (size_t)g_w.np + 1));
    g_w.porder = malloc(sizeof(int) * (size_t)(g_w.np > 0 ? g_w.np : 1));
    g_w.ptile = malloc(sizeof(int32_t) * (pt > 0 ? pt : 1));
    if (!g_w.tile || !g_w.tpos || !g_w.cap || !g_w.pid || !g_w.film || !g_w.flag || !g_w.roof || !g_w.tfilm || !g_w.pond || !g_w.pcap ||
        !g_w.pcum || !g_w.porder || !g_w.ptile) {
        water_free();
        return 0;
    }
    io_get(&s, g_w.tile, sizeof(int32_t) * (size_t)g_w.tw * (size_t)g_w.th);
    io_get(&s, g_w.tpos, sizeof(int16_t) * 2 * (size_t)g_w.nt);
    io_get(&s, g_w.cap, sizeof(uint16_t) * n);
    io_get(&s, g_w.pid, sizeof(int32_t) * n);
    io_get(&s, g_w.film, sizeof(uint16_t) * n);
    io_get(&s, g_w.flag, n);
    io_get(&s, g_w.roof, sizeof(uint16_t) * n);
    io_get(&s, g_w.tfilm, (size_t)g_w.nt);
    io_get(&s, g_w.pond, sizeof(Pond) * (size_t)g_w.np);
    io_get(&s, g_w.pcap, sizeof(float) * pc);
    io_get(&s, g_w.pcum, sizeof(double) * (pc + (size_t)g_w.np));
    io_get(&s, g_w.porder, sizeof(int) * (size_t)g_w.np);
    io_get(&s, g_w.ptile, sizeof(int32_t) * pt);
    {
        uint32_t has = 0;
        io_get(&s, &has, sizeof(has));
        if (s.ok && (has & 1u)) {
            g_w.lat = malloc(n);
            if (!g_w.lat) s.ok = 0;
            else io_get(&s, g_w.lat, n);
        }
        if (s.ok && (has & 2u)) {
            g_w.hz = malloc((size_t)g_w.nt * WATER_BLOCKS * WATER_SUN_DIRS);
            if (!g_w.hz) s.ok = 0;
            else io_get(&s, g_w.hz, (size_t)g_w.nt * WATER_BLOCKS * WATER_SUN_DIRS);
        }
    }
    {
        uint32_t want = s.sum;
        if (!s.ok || !in(ctx, &sum, sizeof(sum)) || sum != want || pond_cells() != pc || pond_tiles() != pt) {
            water_free();
            return 0;
        }
    }
    if (!session_alloc()) {
        water_free();
        return 0;
    }
    *st = g_w.st;
    g_w.on = 1;
    return 1;
}

/* ---- the session ---- */

void water_restart(float rain, float w_off) {
    int p;
    if (!g_w.on) return;
    for (p = 0; p < g_w.np; p++) {
        pond_set(p, w_off > 0.0f ? g_w.pond[p].vmax : 0.0);
    }
    memset(g_w.recq, 0xFF, sizeof(uint16_t) * (size_t)(g_w.np > 0 ? g_w.np : 1));
    g_w.rec_cursor = 0;
    g_w.rain = rain;
    g_w.woff = w_off;
    film_set(film_k(rain));
    g_w.nej = 0;
    memset(g_w.car_depth, 0, sizeof(g_w.car_depth));
    memset(g_w.car_wheels, 0, sizeof(g_w.car_wheels));
    g_w.serial++;
}

void water_weather(double dt, float rain, float w_off) {
    double i_ms;
    int j;
    if (!g_w.on) return;
    /* drying: the volume follows w_off down (the game's drying law, spec_annexes_physique 6.3); a dry track holds none */
    if (!(w_off > 0.0f)) {
        for (j = 0; j < g_w.np; j++) {
            if (g_w.vol[j] > 0.0) pond_set(j, 0.0);
        }
    } else if (w_off < g_w.woff && g_w.woff > 0.0f) {
        double f = (double)w_off / (double)g_w.woff;
        for (j = 0; j < g_w.np; j++) {
            if (g_w.vol[j] > 0.0) pond_set(j, g_w.vol[j] * f);
        }
    }
    g_w.woff = w_off;
    g_w.rain = rain;
    /* filling: each pond its own catchment's rain (I mm/h over its area, for dt), the overflow down the tree */
    i_ms = (double)water_rain_mmh(rain) / 3.6e6;
    if (i_ms > 0.0 && dt > 0.0 && w_off > 0.0f) {
        for (j = 0; j < g_w.np; j++) g_w.inflow[j] = 0.0;
        for (j = 0; j < g_w.np; j++) {
            int p = g_w.porder[j];
            const Pond *q = &g_w.pond[p];
            double v = g_w.vol[p] + (double)q->own * i_ms * dt + g_w.inflow[p];
            if (v > q->vmax) {
                if (q->down >= 0) g_w.inflow[q->down] += v - q->vmax;
                v = q->vmax;
            }
            if (v != g_w.vol[p]) pond_set(p, v);
        }
    }
    film_set(film_k(rain));
}

void water_eject_add(int car, float x, float z, float ds, float width) {
    if (!g_w.on || !(ds > 0.0f) || !(width > 0.0f)) return;
    if (g_w.nej >= g_w.cej) {
        int cap = g_w.cej ? g_w.cej * 2 : 256;
        Eject *grown = realloc(g_w.ej, sizeof(Eject) * (size_t)cap);
        if (!grown) return;
        g_w.ej = grown;
        g_w.cej = cap;
    }
    g_w.ej[g_w.nej].car = car;
    g_w.ej[g_w.nej].x = x;
    g_w.ej[g_w.nej].z = z;
    g_w.ej[g_w.nej].ds = ds;
    g_w.ej[g_w.nej].width = width;
    g_w.nej++;
}

static void surface_dry_apply(void);

int water_dry_apply(void) {
    int n = 0, i;
    if (!g_w.on || g_w.ndj <= 0) return 0;
    for (i = 0; i < g_w.ndj; i++) n += g_w.dj[i].n;
    surface_dry_apply();
    return n;
}

int water_eject_apply(void) {
    int i, n = g_w.nej;
    if (!g_w.on) return 0;
    /* ~Dry Line: the tyres' drying of the step first (in the order the wheels came), then the ponds' water thrown out */
    if (g_w.ndj > 0) surface_dry_apply();
    g_w.stamp++;
    for (i = 0; i < g_w.nej; i++) {
        const Eject *e = &g_w.ej[i];
        int gx = (int)floorf((e->x - g_w.x0) * g_w.inv), gz = (int)floorf((e->z - g_w.z0) * g_w.inv), c = cell_of(gx, gz), car = e->car;
        float d = water_depth(e->x, e->z);
        if (car >= 0 && car < CARS) {
            if (g_w.car_stamp[car] != g_w.stamp) {
                g_w.car_stamp[car] = g_w.stamp;
                g_w.car_depth[car] = 0.0f;
                g_w.car_wheels[car] = 0;
            }
            if (d > g_w.car_depth[car]) g_w.car_depth[car] = d;
            if (g_w.car_wheels[car] < 4) {
                float *o = g_w.car_wheel[car][g_w.car_wheels[car]++];
                o[0] = e->x;
                o[1] = e->z;
                o[2] = d;
            }
        }
        if (c >= 0 && g_w.pid[c]) {
            int p = g_w.pid[c] - 1;
            float wft = (float)g_w.cap[c] * 1.0e-5f - g_w.def[p] - MTD_M;
            /* the water above the texture in the tyre's way leaves the pond (thrown out as spray and bow wave) */
            if (wft > 0.0f && g_w.vol[p] > 0.0) pond_set(p, g_w.vol[p] - (double)e->width * (double)e->ds * (double)wft);
        }
    }
    g_w.nej = 0;
    return n;
}

float water_car_depth(int car) {
    return car >= 0 && car < CARS && g_w.car_stamp[car] + 2u > g_w.stamp ? g_w.car_depth[car] : 0.0f;
}

void water_state_line(char *out, size_t cap) {
    double v = 0;
    int p;
    for (p = 0; p < g_w.np; p++) v += g_w.vol[p];
    snprintf(out, cap, "ponds holding water %d of %d, %.1f L held, the runoff %.3f mm a unit of g", g_w.nwet, g_w.np, v * 1000.0, (double)g_w.kfilm);
}

int water_car_wheels(int car, float xz[4][2], float depth[4]) {
    int k, n;
    if (car < 0 || car >= CARS || g_w.car_stamp[car] + 2u <= g_w.stamp) return 0;
    n = g_w.car_wheels[car];
    for (k = 0; k < n; k++) {
        xz[k][0] = g_w.car_wheel[car][k][0];
        xz[k][1] = g_w.car_wheel[car][k][1];
        depth[k] = g_w.car_wheel[car][k][2];
    }
    return n;
}

unsigned water_serial(void) {
    return g_w.serial;
}

int water_any(void) {
    return g_w.on && (g_w.nwet > 0 || (g_w.kfilm > 0.0f && g_w.film_q > 0.0f));
}

float water_fill(void) {
    double v = 0.0, m = 0.0;
    int p;
    if (!g_w.on || !g_w.vol) return 0.0f;
    for (p = 0; p < g_w.np; p++) {
        v += g_w.vol[p];
        m += g_w.pond[p].vmax;
    }
    return m > 0.0 ? (float)(v / m) : 0.0f;
}

/* ---- the replay ---- */

int water_record(unsigned char *out, int cap, int *more) {
    int n = 4, p, scanned;
    *more = 0;
    if (!g_w.on || cap < 8) return 0;
    out[0] = 'W';
    out[1] = (unsigned char)WATER_RECORD_VERSION;
    out[2] = (unsigned char)(g_w.hash & 255u);
    out[3] = (unsigned char)((g_w.hash >> 8) & 255u);
    for (scanned = 0, p = g_w.rec_cursor; scanned < g_w.np; scanned++, p = p + 1 < g_w.np ? p + 1 : 0) {
        const Pond *q = &g_w.pond[p];
        int v = q->vmax > 0 ? (int)(g_w.vol[p] / q->vmax * 255.0 + 0.5) : 0;
        if (v > 255) v = 255;
        if (v == g_w.recq[p]) continue;
        if (n + 4 > cap) {
            *more = 1;
            g_w.rec_cursor = p;
            return n;
        }
        out[n++] = (unsigned char)(p & 255);
        out[n++] = (unsigned char)((p >> 8) & 255);
        out[n++] = (unsigned char)((p >> 16) & 255);
        out[n++] = (unsigned char)v;
        g_w.recq[p] = (uint16_t)v;
    }
    g_w.rec_cursor = 0;
    return n > 4 ? n : 0;
}

void water_replay_reset(void) {
    int p;
    if (!g_w.on) return;
    for (p = 0; p < g_w.np; p++) pond_set(p, 0.0);
}

void water_replay_apply(const unsigned char *data, int size) {
    int i;
    if (!g_w.on || size < 4 || data[0] != 'W' || data[1] != (unsigned char)WATER_RECORD_VERSION || data[2] != (unsigned char)(g_w.hash & 255u) ||
        data[3] != (unsigned char)((g_w.hash >> 8) & 255u))
        return;
    for (i = 4; i + 4 <= size; i += 4) {
        int p = data[i] | (data[i + 1] << 8) | (data[i + 2] << 16);
        if (p < 0 || p >= g_w.np) continue;
        pond_set(p, g_w.pond[p].vmax * (double)data[i + 3] / 255.0);
    }
}

void water_replay_rain(float rain) {
    if (!g_w.on) return;
    film_set(film_k(rain));
}

void water_save(void) {
    if (!g_w.on) return;
    memcpy(g_w.saved, g_w.vol, sizeof(double) * (size_t)g_w.np);
    g_w.saved_kfilm = g_w.kfilm;
    g_w.saved_rain = g_w.rain;
    g_w.saved_woff = g_w.woff;
    g_w.have_saved = 1;
}

void water_restore(void) {
    int p;
    if (!g_w.on || !g_w.have_saved) return;
    for (p = 0; p < g_w.np; p++) pond_set(p, g_w.saved[p]);
    film_set(g_w.saved_kfilm);
    g_w.rain = g_w.saved_rain;
    g_w.woff = g_w.saved_woff;
    g_w.have_saved = 0;
}

/* ---- readers ---- */

float water_depth(float x, float z) {
    float fx, fz, u, v, a, b, c, d;
    int ix, iz;
    if (!g_w.on || g_w.nwet <= 0) return 0.0f;
    fx = (x - g_w.x0) * g_w.inv - 0.5f;
    fz = (z - g_w.z0) * g_w.inv - 0.5f;
    ix = (int)floorf(fx);
    iz = (int)floorf(fz);
    u = fx - (float)ix;
    v = fz - (float)iz;
    a = cell_pond_mm(cell_of(ix, iz));
    b = cell_pond_mm(cell_of(ix + 1, iz));
    c = cell_pond_mm(cell_of(ix, iz + 1));
    d = cell_pond_mm(cell_of(ix + 1, iz + 1));
    if (a == 0.0f && b == 0.0f && c == 0.0f && d == 0.0f) return 0.0f;
    return (a + (b - a) * u) + ((c + (d - c) * u) - (a + (b - a) * u)) * v;
}

/* A cell's open sky at height y: no roof, or the point above it. */
static float cell_open(int c, float y) {
    if (c < 0 || !g_w.roof[c]) return 1.0f;
    return y > g_w.roof_base + (float)(g_w.roof[c] - 1) * 0.05f ? 1.0f : 0.0f;
}

float water_open(float x, float y, float z) {
    float fx, fz, u, v, a, b, c, d;
    int ix, iz;
    if (!g_w.on || !g_w.st.roofed) return 1.0f;
    fx = (x - g_w.x0) * g_w.inv - 0.5f;
    fz = (z - g_w.z0) * g_w.inv - 0.5f;
    ix = (int)floorf(fx);
    iz = (int)floorf(fz);
    u = fx - (float)ix;
    v = fz - (float)iz;
    a = cell_open(cell_of(ix, iz), y);
    b = cell_open(cell_of(ix + 1, iz), y);
    c = cell_open(cell_of(ix, iz + 1), y);
    d = cell_open(cell_of(ix + 1, iz + 1), y);
    return (a + (b - a) * u) + ((c + (d - c) * u) - (a + (b - a) * u)) * v;
}

int water_roofs(void) {
    return g_w.on ? g_w.st.roofed : 0;
}

float water_roof_base(void) {
    return g_w.roof_base;
}

void water_grid(float *x0, float *z0, float *cell, int *tw, int *th, int *ntiles) {
    *x0 = g_w.x0;
    *z0 = g_w.z0;
    *cell = g_w.cell;
    *tw = g_w.tw;
    *th = g_w.th;
    *ntiles = g_w.on ? g_w.nt : 0;
}

int water_tile_at(int tx, int tz) {
    if (!g_w.on || tx < 0 || tz < 0 || tx >= g_w.tw || tz >= g_w.th) return -1;
    return g_w.tile[tz * g_w.tw + tx];
}

int water_tile_texels(int t, uint8_t *rgba, int force) {
    int i, j, wet = 0, bx, bz;
    if (!g_w.on || t < 0 || t >= g_w.nt) return 0;
    if (!force && !g_w.tdirty[t]) return 0;
    g_w.tdirty[t] = 0;
    bx = g_w.tpos[2 * t] * T - 1;
    bz = g_w.tpos[2 * t + 1] * T - 1;
    for (j = 0; j < WATER_SLOT; j++)
        for (i = 0; i < WATER_SLOT; i++) {
            int c = cell_of(bx + i, bz + j);
            uint8_t *o = rgba + ((size_t)j * WATER_SLOT + (size_t)i) * 4;
            float d = cell_mm(c);
            unsigned code = c >= 0 ? g_w.roof[c] : 0u;
            int q;
            if (c >= 0 && g_w.pid[c] && !code) {
                /* a pond holding water: its level (water.h water_tile_texels) */
                int p = g_w.pid[c] - 1;
                float h = (float)g_w.cap[c] * 1.0e-5f - g_w.def[p];
                if (h > 0.0f) {
                    float l = (g_w.pond[p].spill_y - g_w.def[p] - g_w.roof_base) / WATER_LEVEL_STEP;
                    code = l >= 0.0f && l < 32766.0f ? 0x8000u + (unsigned)(l + 0.5f) : 0xFFFFu;
                }
            }
            q = (int)(d * 10.0f + 0.5f);
            o[0] = (uint8_t)(q > 255 ? 255 : q);
            o[1] = c >= 0 && (g_w.flag[c] & WATER_PAVED) ? 255 : 0;
            o[2] = (uint8_t)(code >> 8);
            o[3] = (uint8_t)(code & 255u);
            if (q > 0) wet = 1;
        }
    if (!wet && !g_w.twet[t] && !force) return 0;
    g_w.twet[t] = (uint8_t)wet;
    return 1;
}

int water_picture(uint8_t *rgba, int w, int h, float x0, float z0, float mpp, float rain) {
    int i, j;
    float kf = film_k(rain), ymin = 1e30f, ymax = -1e30f;
    if (!g_w.on) return 0;
    (void)ymin;
    (void)ymax;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) {
            float x = x0 + ((float)i + 0.5f) * mpp, z = z0 + ((float)j + 0.5f) * mpp;
            int c = cell_of((int)floorf((x - g_w.x0) * g_w.inv), (int)floorf((z - g_w.z0) * g_w.inv));
            uint8_t *o = rgba + ((size_t)j * (size_t)w + (size_t)i) * 4;
            float d = 0.0f;
            int r = 18, g = 18, b = 22;
            if (c >= 0 && (g_w.flag[c] & WATER_IN)) {
                if (g_w.flag[c] & WATER_PAVED) r = g = b = 92;
                else r = 46, g = 70, b = 40;
                if (g_w.roof[c]) {
                    /* under a roof (~Rain Shelter): orange, striped */
                    int stripe = ((i + j) / 3) & 1;
                    r = stripe ? 210 : 150, g = stripe ? 120 : 85, b = 30;
                }
                if (g_w.pid[c]) d += (float)g_w.cap[c] * 0.01f;
                if (g_w.film[c] && kf > 0.0f) d += sim_fminf(WATER_MTD_MM, kf * g_w.film_q * (float)g_w.film[c]);
                if (d > 0.0f) {
                    /* water above the texture: from pale blue (just over it) to deep blue (1 cm); within it: a faint tint */
                    float a, s;
                    if (d > WATER_MTD_MM) {
                        s = (d - WATER_MTD_MM) / 10.0f;
                        if (s > 1.0f) s = 1.0f;
                        a = 0.55f + 0.45f * s;
                        r = (int)((float)r * (1.0f - a) + (90.0f - 80.0f * s) * a);
                        g = (int)((float)g * (1.0f - a) + (170.0f - 120.0f * s) * a);
                        b = (int)((float)b * (1.0f - a) + 255.0f * a);
                    } else {
                        a = 0.35f * d / WATER_MTD_MM;
                        r = (int)((float)r * (1.0f - a) + 60.0f * a);
                        g = (int)((float)g * (1.0f - a) + 140.0f * a);
                        b = (int)((float)b * (1.0f - a) + 200.0f * a);
                    }
                }
            }
            o[0] = (uint8_t)r;
            o[1] = (uint8_t)g;
            o[2] = (uint8_t)b;
            o[3] = 255;
        }
    return 1;
}

void water_line(char *out, size_t cap) {
    const WaterStats *s = &g_w.st;
    if (!g_w.on) {
        snprintf(out, cap, "water: no map");
        return;
    }
    snprintf(out, cap,
             "water: %d cells of %.2f m (%d paved, %d outlets, %d under a roof), %d tiles, %d ponds (%d shallower than the texture left "
             "out), %.1f m2 of them, %.2f m3 at most, the deepest %.1f mm; the runoff's median g %.3f; %u KiB",
             s->cells, (double)g_w.cell, s->paved, s->outlets, s->roofed, g_w.nt, s->ponds, s->ponds_small, (double)s->area, (double)s->vmax,
             (double)(s->deepest * 1000.0f), (double)s->g_med, (unsigned)(water_bytes() / 1024u));
    if (s->ponds_deep > 0 || s->ponds_off > 0) {
        size_t n = strlen(out);
        if (s->ponds_off > 0)
            snprintf(out + n, cap > n ? cap - n : 0, "; a map of the ground at cells wider than the choice's: its %d depressions hold no pond", s->ponds_off);
        else
            snprintf(out + n, cap > n ? cap - n : 0, "; a map of the ground: %d depressions deeper than %.1f mm (its mesh's) hold no pond", s->ponds_deep,
                     (double)WATER_GROUND_POND_MM);
    }
    if (s->s_q[1] > 0) {
        size_t n = strlen(out);
        snprintf(out + n, cap > n ? cap - n : 0, "; the paved cells' slopes %.4f / %.4f / %.4f (10 / 50 / 90 %%, %d at the least, %.3f), specific areas %.1f / %.1f / %.1f m",
                 (double)s->s_q[0], (double)s->s_q[1], (double)s->s_q[2], s->flat, (double)S_MIN, (double)s->a_q[0], (double)s->a_q[1], (double)s->a_q[2]);
    }
}

void water_ponds_log(void (*say)(const char *line), int n) {
    double *sx, *sz;
    int *order, c, p, k;
    if (!g_w.on || g_w.np <= 0 || n <= 0) return;
    sx = calloc((size_t)g_w.np, sizeof(double));
    sz = calloc((size_t)g_w.np, sizeof(double));
    order = malloc(sizeof(int) * (size_t)g_w.np);
    if (!sx || !sz || !order) {
        free(sx);
        free(sz);
        free(order);
        return;
    }
    for (c = 0; c < g_w.nt * TC; c++) {
        int gx, gz;
        if (!g_w.pid[c]) continue;
        cell_xy(c, &gx, &gz);
        sx[g_w.pid[c] - 1] += g_w.x0 + ((double)gx + 0.5) * g_w.cell;
        sz[g_w.pid[c] - 1] += g_w.z0 + ((double)gz + 0.5) * g_w.cell;
    }
    for (p = 0; p < g_w.np; p++) order[p] = p;
    /* the largest first (a selection: n is small) */
    for (k = 0; k < n && k < g_w.np; k++) {
        int best = k, j;
        char line[200];
        const Pond *q;
        for (j = k + 1; j < g_w.np; j++) {
            if (g_w.pond[order[j]].vmax > g_w.pond[order[best]].vmax) best = j;
        }
        p = order[best];
        order[best] = order[k];
        order[k] = p;
        q = &g_w.pond[p];
        snprintf(line, sizeof(line), "water: pond %d at (%.1f, %.2f, %.1f): %.1f m2, %.0f L full, %.1f mm deep at most, its own catchment %.0f m2", p,
                 sx[p] / (double)q->n, (double)q->spill_y, sz[p] / (double)q->n, (double)q->n * (double)g_w.cell * (double)g_w.cell, q->vmax * 1000.0,
                 (double)g_w.pcap[q->first] * 1000.0, (double)q->own);
        say(line);
    }
    free(sx);
    free(sz);
    free(order);
}

static uint64_t g_cost_us[WATER_COSTS];
static unsigned g_cost_n[WATER_COSTS], g_cost_calls[WATER_COSTS];

void water_cost_add(int part, uint64_t us, unsigned n) {
    if (part < 0 || part >= WATER_COSTS) return;
    g_cost_us[part] += us;
    g_cost_n[part] += n;
    g_cost_calls[part]++;
}

void water_prof_line(char *out, size_t cap, int frames) {
    double f = frames > 0 ? 1.0 / (double)frames : 0.0;
    snprintf(out, cap,
             "prof water: the weather's updates %.4f ms a frame (%u), the wheels' water %.4f ms (%u steps, %.1f wheels a step), the "
             "drawing's tiles %.4f ms (%u sent); ponds %d, holding water %d, the runoff %s; the map %u KiB",
             (double)g_cost_us[WATER_COST_WEATHER] / 1000.0 * f, g_cost_calls[WATER_COST_WEATHER], (double)g_cost_us[WATER_COST_WHEELS] / 1000.0 * f,
             g_cost_calls[WATER_COST_WHEELS], g_cost_calls[WATER_COST_WHEELS] ? (double)g_cost_n[WATER_COST_WHEELS] / (double)g_cost_calls[WATER_COST_WHEELS] : 0.0,
             (double)g_cost_us[WATER_COST_TEXELS] / 1000.0 * f, g_cost_n[WATER_COST_TEXELS], g_w.np, g_w.nwet,
             g_w.kfilm > 0.0f ? "running" : "dry", (unsigned)(water_bytes() / 1024u));
    if (g_w.surf) {
        size_t n = strlen(out);
        snprintf(out + n, cap > n ? cap - n : 0, "; ~Dry Line: the surface's updates %.4f ms a frame (%u), the tyres' drying %.4f ms (%u wheels), the surface's tiles %.4f ms (%u sent)",
                 (double)g_cost_us[WATER_COST_SURFACE] / 1000.0 * f, g_cost_calls[WATER_COST_SURFACE], (double)g_cost_us[WATER_COST_DRY] / 1000.0 * f,
                 g_cost_n[WATER_COST_DRY], (double)g_cost_us[WATER_COST_STEXELS] / 1000.0 * f, g_cost_n[WATER_COST_STEXELS]);
    }
    memset(g_cost_us, 0, sizeof(g_cost_us));
    memset(g_cost_n, 0, sizeof(g_cost_n));
    memset(g_cost_calls, 0, sizeof(g_cost_calls));
}

/* ---- ~Dry Line and ~Sun Drying: the surface's wetness per cell (water.h; PORTING "A dry line drawn by the cars, and
   the sun drying the track (port choices)") ---- */

/* The game's day (s): its drying law is dt (1 + N + 0.1 max(T, 0)) / 86,400 on the path, without N off it. */
#define SURF_DAY 86400.0
/* The evaporation of a wet surface (Priestley and Taylor 1972, "On the assessment of surface heat flux and evaporation
   using large-scale parameters", Monthly Weather Review 100): alpha Delta / (Delta + gamma) of the energy it takes goes
   into evaporating its water, alpha 1.26; never more than all of it. Delta the slope of the saturation vapour pressure
   at the surface's temperature, gamma the psychrometric constant 0.665e-3 P kPa / deg C at P = 101.3 kPa (the sea's
   level: the files give no altitude), the latent heat 2.45 MJ / kg, the water 1,000 kg / m3 (FAO-56: Allen, Pereira,
   Raes and Smith 1998, "Crop evapotranspiration", eqs. 7, 8 and 13). */
#define PT_ALPHA 1.26f
#define PSY_GAMMA 0.0673645f
#define LAMBDA_V 2.45e6f
#define RHO_W 1000.0f
/* The energy that evaporates a wetness of 1 over a square metre (J / m2): the water of the road's texture, MTD x rho x
   lambda (1.12 MJ). */
#define SURF_J_PER_WM2 ((double)MTD_M * (double)RHO_W * (double)LAMBDA_V)
/* The sun: the direct normal irradiance of a clear sky 1353 x 0.7^(AM^0.678) W / m2 (Meinel and Meinel 1976, "Applied
   Solar Energy"), the air mass AM of Kasten and Young (1989, "Revised optical air mass tables and approximation
   formula", Applied Optics 28); the asphalt's absorptivity 0.90, 1 less the solar reflectance of an aged asphalt at its
   darkest (about 0.05 new, 0.10 to 0.20 aged: Lawrence Berkeley National Laboratory's Heat Island Group, "Cool
   pavements"); the sun's disc 0.53 degrees across (the shade's edge). */
#define SUN_ABSORB 0.90f
#define SUN_DISC 0.00925f
/* The tyre's heat into the water (each wheel's share of its car's drying, surface_dry_apply): two bodies touching for t
   take from each other 2 dT e1 e2 / (e1 + e2) sqrt(t / pi)
   a square metre, and a heat made between them goes e1 / (e1 + e2) into body 1 (Carslaw and Jaeger 1959, "Conduction of
   Heat in Solids", chapter 2; e = sqrt(k rho c) the effusivity): the tread a soft rubber (k 0.13 W / m K, rho 1,100 kg / m3,
   c 2,010 J / kg K: e 536.1) and the film water at 300 K (k 0.613, rho 997, c 4,179: e 1,598.1; Incropera and DeWitt,
   "Fundamentals of Heat and Mass Transfer", tables A.3 and A.6). */
#define EFF_RUBBER 536.13f
#define EFF_WATER 1598.14f
#define EFF_PAIR (EFF_RUBBER * EFF_WATER / (EFF_RUBBER + EFF_WATER))
#define SLIP_TO_WATER (EFF_WATER / (EFF_RUBBER + EFF_WATER))

/* The weather's update of the surface, spread over WATER_SURF_SLICES frames (a slice of the tiles each, in their order:
   one pass over every cell takes about 3 ms on the PC for Brianza_JR, a frame's spike once a second otherwise): its
   inputs taken at the update, the sun's direction and beam worked out then. */
static struct {
    int on, cursor, last0, last1;
    WaterSurfWeather in;
    float elev, dirf, beam, mx;
    int lit;
    double dt;
} g_sp;

int water_surface_present(void) {
    return g_w.on && g_w.surf;
}

int water_surface_sun(void) {
    return g_w.on && g_w.surf && g_w.surf_sun;
}

unsigned water_surface_serial(void) {
    return g_w.s_serial;
}

int water_surface_any(void) {
    return water_surface_present() && g_w.s_max > 0.01f;
}

int water_surface_dry(void) {
    return water_surface_present() && !(g_w.s_max > 0.0f);
}

int water_dry_any(void) {
    return water_surface_present() && g_w.s_max > g_w.s_rain;
}

/* The share Priestley and Taylor's law evaporates of the energy a wet surface at t (deg C) takes. */
static float pt_exact(float t) {
    float a, d, s;
    a = t + 237.3f;
    d = 4098.0f * 0.6108f * sim_expf(17.27f * t / a) / (a * a);
    s = PT_ALPHA * d / (d + PSY_GAMMA);
    return s < 1.0f ? s : 1.0f;
}

/* The same read in a table of every quarter of a degree from -30 to 80 deg C, linearly between (the table made once from
   simmath: the same on every machine), held at its ends. */
#define PT_T0 (-30.0f)
#define PT_STEPS 440
static float g_pt_tab[PT_STEPS + 1];
static int g_pt_made;

static float pt_share(float t) {
    float x;
    int i;
    if (!g_pt_made) {
        for (i = 0; i <= PT_STEPS; i++) g_pt_tab[i] = pt_exact(PT_T0 + 0.25f * (float)i);
        g_pt_made = 1;
    }
    x = (t - PT_T0) * 4.0f;
    if (!(x > 0.0f)) return g_pt_tab[0];
    if (!(x < (float)PT_STEPS)) return g_pt_tab[PT_STEPS];
    i = (int)x;
    return g_pt_tab[i] + (x - (float)i) * (g_pt_tab[i + 1] - g_pt_tab[i]);
}

/* The clear sky's direct light on a level ground (W / m2) at the sun's height s (the sine of its elevation). */
static float sun_beam_level(float s) {
    float e, am;
    if (!(s > 0.0f)) return 0.0f;
    if (s > 1.0f) s = 1.0f;
    e = sim_asinf(s) * 57.2957795f;
    am = 1.0f / (s + 0.50572f * sim_powf(e + 6.07995f, -1.6364f));
    return 1353.0f * sim_powf(0.7f, sim_powf(am, 0.678f)) * s;
}

static int block_of(int c) {
    int t = c / TC, k = c % TC;
    return t * WATER_BLOCKS + ((k / T) >> 1) * (T >> 1) + ((k % T) >> 1);
}

static int q255(float w) {
    int q = (int)(w * 255.0f + 0.5f);
    return q < 0 ? 0 : q > 255 ? 255 : q;
}

/* The lateral table at d m (weather.h: 16 values 0.25 m apart, the last beyond). */
static float lat_at(const float *lat, int nlat, float d) {
    float x = d * 4.0f;
    int k = (int)x;
    if (nlat <= 0) return 0.0f;
    if (!(x < (float)(nlat - 1))) return lat[nlat - 1];
    return lat[k] + (x - (float)k) * (lat[k + 1] - lat[k]);
}

void water_surface_restart(float w_on, float w_off, const float *lat, int nlat, float track) {
    int c, n;
    (void)w_on;
    if (!water_surface_present()) return;
    n = g_w.nt * TC;
    g_w.s_max = 0;
    for (c = 0; c < n; c++) {
        int d = g_w.lat[c];
        g_w.sw[c] = d == WATER_LAT_NONE || !lat ? w_off : lat_at(lat, nlat, (float)d * 0.0625f);
        g_w.stemp[c] = track;
        if (g_w.sw[c] > g_w.s_max) g_w.s_max = g_w.sw[c];
    }
    memset(g_w.tsd, 1, (size_t)g_w.nt);
    g_w.s_rain = 0;
    g_w.s_track = track;
    g_sp.on = 0;
    g_w.s_idle = 0;
    g_w.srec_full = 1;
    g_w.srec_cursor = 0;
    g_w.srec_end = 0;
    g_w.ndj = 0;
    g_w.s_serial++;
}

/* The sun's share over a block: the share of its disc above the block's horizon in the sun's direction (between the
   two nearest of the WATER_SUN_DIRS), 1 without a horizon. */
/* A horizon's code q = 255 t / (1 + t) (track.c, exact arithmetic) as its elevation (rad): the table of the 256 codes made
   once from simmath. */
static float g_hz_ang[256];
static int g_hz_made;

static float hz_angle(int q) {
    if (!g_hz_made) {
        int i;
        for (i = 0; i < 255; i++) g_hz_ang[i] = sim_atanf((float)i / (255.0f - (float)i));
        g_hz_ang[255] = 1.5707963f;
        g_hz_made = 1;
    }
    return g_hz_ang[q & 255];
}

static float block_sun(int b, float elev, float dirf) {
    const uint8_t *h;
    int i0, i1;
    float f, hz;
    if (!g_w.hz) return 1.0f;
    h = g_w.hz + (size_t)b * WATER_SUN_DIRS;
    i0 = (int)dirf;
    f = dirf - (float)i0;
    i0 %= WATER_SUN_DIRS;
    i1 = (i0 + 1) % WATER_SUN_DIRS;
    hz = hz_angle(h[i0]) + f * (hz_angle(h[i1]) - hz_angle(h[i0]));
    f = (elev - hz) / SUN_DISC + 0.5f;
    return f < 0.0f ? 0.0f : f > 1.0f ? 1.0f : f;
}


static void surface_slice(int t0, int t1) {
    const WaterSurfWeather *in = &g_sp.in;
    int t, k, sun = g_w.surf_sun;
    double dt = g_sp.dt;
    for (t = t0; t < t1; t++) {
        int changed = 0;
        for (k = 0; k < WATER_BLOCKS; k++) {
            int b = t * WATER_BLOCKS + k, bx = (k % (T >> 1)) * 2, bz = (k / (T >> 1)) * 2, j;
            float s = 1.0f;
            if (sun) {
                s = g_sp.lit ? block_sun(b, g_sp.elev, g_sp.dirf) : 0.0f;
                if ((uint8_t)q255(s) != g_w.ssun[b]) changed = 1;
                g_w.ssun[b] = (uint8_t)q255(s);
            }
            for (j = 0; j < 4; j++) {
                int c = t * TC + (bz + (j >> 1)) * T + bx + (j & 1);
                float w = g_w.sw[c], tc = sun ? g_w.stemp[c] : in->track;
                int q0 = q255(w);
                /* the game's: the rain wets the cell to h at once; else it dries, never under h */
                if (in->rain > w) {
                    w = in->rain;
                } else if (w > 0.0f) {
                    double r = (1.0 + 0.1 * (double)sim_fmaxf(tc, 0.0f)) / SURF_DAY;
                    /* ~Sun Drying: the sun's light the cell absorbs, evaporating its water by Priestley and Taylor's share */
                    if (g_sp.beam > 0.0f && s > 0.0f) r += (double)(s * g_sp.beam * pt_share(tc)) / SURF_J_PER_WM2;
                    w -= (float)(dt * r);
                    if (w < in->rain) w = in->rain;
                    if (w < 0.0f) w = 0.0f;
                }
                g_w.sw[c] = w;
                if (w > g_sp.mx) g_sp.mx = w;
                if (q255(w) != q0) changed = 1;
                if (sun) {
                    /* the game's law of the track's temperature (spec_annexes_physique 6.3) for the cell: its own wetness,
                       the sun's term where the sun reaches it, after the drying */
                    float target = in->air + 1.5f - 3.0f * w + 6.0f * (1.0f - in->cond) * in->sigma * s + 0.1f * (float)in->cars;
                    if (dt < 500.0) tc += (float)(0.002 * dt * (double)(target - tc));
                    else tc = target;
                    g_w.stemp[c] = tc;
                }
            }
        }
        if (changed) g_w.tsd[t] = 1;
    }
}

int water_surface_pending(void) {
    return water_surface_present() && g_sp.on;
}

void water_surface_last_slice(int *t0, int *t1) {
    *t0 = g_sp.last0;
    *t1 = g_sp.last1;
}

int water_surface_weather_step(void) {
    int per, t1;
    if (!water_surface_pending()) return 0;
    per = (g_w.nt + WATER_SURF_SLICES - 1) / WATER_SURF_SLICES;
    t1 = g_sp.cursor + per < g_w.nt ? g_sp.cursor + per : g_w.nt;
    surface_slice(g_sp.cursor, t1);
    g_sp.last0 = g_sp.cursor;
    g_sp.last1 = t1;
    g_sp.cursor = t1;
    g_w.s_serial++;
    if (g_sp.cursor < g_w.nt) return 0;
    g_sp.on = 0;
    g_w.s_max = g_sp.mx;
    return 1;
}

int water_surface_weather(const WaterSurfWeather *in) {
    if (!water_surface_present()) return 0;
    /* an update not done yet (never with WATER_SURF_SLICES frames under a second): its rest first */
    while (g_sp.on) water_surface_weather_step();
    memset(&g_sp, 0, sizeof(g_sp));
    /* a dry track without rain: nothing of the surface can change (its temperatures are read only by its drying): no
       pass; when it is wet again its cells start from the track's temperature, as at a restart */
    if (!(g_w.s_max > 0.0f) && !(in->rain > 0.0f)) {
        g_w.s_idle = 1;
        g_w.s_rain = 0.0f;
        g_w.s_track = in->track;
        g_w.s_scale = in->scale > 0.0f ? in->scale : 1.0f;
        g_sp.last0 = g_sp.last1 = 0;
        return 1;
    }
    if (g_w.s_idle && g_w.surf_sun) {
        int c, n = g_w.nt * TC;
        for (c = 0; c < n; c++) g_w.stemp[c] = in->track;
    }
    g_w.s_idle = 0;
    g_sp.in = *in;
    g_sp.dt = in->dt > 0.0 ? in->dt : 0.0;
    g_sp.lit = g_w.surf_sun && in->sun.ok && in->sun.dir[1] > -SUN_DISC;
    g_w.s_rain = in->rain > 0.0f ? in->rain : 0.0f;
    g_w.s_track = in->track;
    g_w.s_scale = in->scale > 0.0f ? in->scale : 1.0f;
    /* the tyres' gate until the last slice: what the cells hold, the rain they rise to */
    if (g_w.s_rain > g_w.s_max) g_w.s_max = g_w.s_rain;
    if (g_sp.lit) {
        float a = sim_atan2f(in->sun.dir[2], in->sun.dir[0]), y = in->sun.dir[1];
        if (a < 0.0f) a += 6.2831853f;
        g_sp.dirf = a * ((float)WATER_SUN_DIRS / 6.2831853f);
        if (!(g_sp.dirf < (float)WATER_SUN_DIRS) || !(g_sp.dirf >= 0.0f)) g_sp.dirf = 0.0f;
        g_sp.elev = sim_asinf(y < -1.0f ? -1.0f : y > 1.0f ? 1.0f : y);
        /* the light a sunlit cell absorbs: the clear sky's beam on the level ground, the game's share of the sun 1 - c */
        g_sp.beam = SUN_ABSORB * sun_beam_level(y) * (1.0f - in->cond);
        if (!(g_sp.beam > 0.0f)) g_sp.beam = 0.0f;
    }
    g_sp.on = 1;
    return water_surface_weather_step();
}

void water_dry_car(int car, const WaterDryWheel *w, int mask, float per_metre) {
    struct SurfDry *d;
    int k;
    if (!water_surface_present() || !w || !mask || !(per_metre > 0.0f)) return;
    if (g_w.ndj >= g_w.cdj) {
        int cap = g_w.cdj ? g_w.cdj * 2 : 64;
        struct SurfDry *grown = realloc(g_w.dj, sizeof(*grown) * (size_t)cap);
        if (!grown) return;
        g_w.dj = grown;
        g_w.cdj = cap;
    }
    d = &g_w.dj[g_w.ndj];
    d->car = car;
    d->n = 0;
    d->per_metre = per_metre;
    for (k = 0; k < 4; k++) {
        if (!(mask & (1 << k)) || !(w[k].ds > 0.0f) || !(w[k].width > 0.0f)) continue;
        d->w[d->n++] = w[k];
    }
    if (d->n > 0) g_w.ndj++;
}

/* The four cells about (x, z) (the bilinear reading's) and their weights; -1 off the map. */
static void cells4(float x, float z, int c[4], float wt[4]) {
    float fx = (x - g_w.x0) * g_w.inv - 0.5f, fz = (z - g_w.z0) * g_w.inv - 0.5f, u, v;
    int ix = (int)floorf(fx), iz = (int)floorf(fz);
    u = fx - (float)ix;
    v = fz - (float)iz;
    c[0] = cell_of(ix, iz);
    c[1] = cell_of(ix + 1, iz);
    c[2] = cell_of(ix, iz + 1);
    c[3] = cell_of(ix + 1, iz + 1);
    wt[0] = (1.0f - u) * (1.0f - v);
    wt[1] = u * (1.0f - v);
    wt[2] = (1.0f - u) * v;
    wt[3] = u * v;
}

static float cells_read(const float *a, float x, float z, float none) {
    int c[4], k;
    float wt[4], s = 0.0f, ws = 0.0f;
    cells4(x, z, c, wt);
    for (k = 0; k < 4; k++) {
        if (c[k] < 0) continue;
        s += wt[k] * a[c[k]];
        ws += wt[k];
    }
    return ws > 1e-6f ? s / ws : none;
}

float water_surface_wet(float x, float z) {
    if (!water_surface_present()) return -1.0f;
    return cells_read(g_w.sw, x, z, -1.0f);
}

float water_surface_temp(float x, float z) {
    if (!water_surface_present() || !g_w.surf_sun) return g_w.s_track;
    return cells_read(g_w.stemp, x, z, g_w.s_track);
}

float water_surface_sunlit(float x, float z) {
    int c[4], k;
    float wt[4], s = 0.0f, ws = 0.0f;
    if (!water_surface_present() || !g_w.surf_sun) return 1.0f;
    cells4(x, z, c, wt);
    for (k = 0; k < 4; k++) {
        if (c[k] < 0) continue;
        s += wt[k] * (float)g_w.ssun[block_of(c[k])] * (1.0f / 255.0f);
        ws += wt[k];
    }
    return ws > 1e-6f ? s / ws : 1.0f;
}

/* The heat a wheel gave the water in its step (J): its sliding's share (the friction's heat parted by the effusivities)
   and its warm tread's conduction over its footprint's time (its length the load over the pressure and the width: a
   footprint at the tyre's pressure), over the area it rolled; tc the water's temperature. */
static double wheel_heat(const WaterDryWheel *w, float tc) {
    double e = (double)(SLIP_TO_WATER * w->f * w->vs * w->dt);
    if (w->v > 0.1f && w->p > 0.0f && w->fz > 0.0f && w->t_tread > tc) {
        float tcon = w->fz / (w->p * 1000.0f * w->width) / w->v;
        e += (double)(2.0f * (w->t_tread - tc) * EFF_PAIR * sqrtf(tcon / 3.14159265f) * w->width * w->ds);
    }
    return e > 0.0 ? e : 0.0;
}

/* The step's cars (water_dry_car's order). Each car dries, per metre it rolled (its wheels' mean), the game's drying of
   a car over its band for the time the reference lap takes to cover that metre (per_metre: the band's width times the
   reference lap, on the weather's clock as the game's N term): a lap of it takes from the cells under its wheels the
   water the game's car takes from its path's band in a lap. Its wheels share it by the heat each gave the water (its
   sliding and its warm tread over its footprint: its width, load, slip and heat), by their areas when none gave any;
   each wheel's share leaves the cells under it (bilinear, as it reads them), never under the rain h. */
static void surface_dry_apply(void) {
    int i, j, k;
    float floor_w = g_w.s_rain, a = g_w.cell * g_w.cell, scale = g_w.s_scale > 0.0f ? g_w.s_scale : 1.0f;
    for (i = 0; i < g_w.ndj; i++) {
        const struct SurfDry *d = &g_w.dj[i];
        double e[4], sum = 0.0, ds = 0.0, area = 0.0, total;
        for (j = 0; j < d->n; j++) {
            e[j] = wheel_heat(&d->w[j], water_surface_temp(d->w[j].x, d->w[j].z));
            sum += e[j];
            ds += (double)d->w[j].ds;
            area += (double)(d->w[j].width * d->w[j].ds);
        }
        if (d->n <= 0 || !(area > 0.0)) continue;
        total = (double)d->per_metre * (ds / (double)d->n) * (double)scale / SURF_DAY;
        for (j = 0; j < d->n; j++) {
            const WaterDryWheel *w = &d->w[j];
            double q = total * (sum > 0.0 ? e[j] / sum : (double)(w->width * w->ds) / area);
            float wt[4];
            int c[4];
            cells4(w->x, w->z, c, wt);
            for (k = 0; k < 4; k++) {
                float was, now;
                if (c[k] < 0 || !(wt[k] > 0.0f)) continue;
                was = g_w.sw[c[k]];
                if (!(was > floor_w)) continue;
                now = was - (float)(q * (double)wt[k] / (double)a);
                if (now < floor_w) now = floor_w;
                g_w.sw[c[k]] = now;
                g_w.s_taken += (double)(was - now) * (double)a;
                if (q255(now) != q255(was)) g_w.tsd[c[k] / TC] = 1;
            }
            g_w.s_wheels++;
        }
    }
    g_w.ndj = 0;
    g_w.s_serial++;
}

int water_surface_texels(int t, uint8_t *rgba, int force) {
    int i, j, bx, bz;
    if (!water_surface_present() || t < 0 || t >= g_w.nt) return 0;
    if (!force && !g_w.tsd[t]) return 0;
    g_w.tsd[t] = 0;
    bx = g_w.tpos[2 * t] * T - 1;
    bz = g_w.tpos[2 * t + 1] * T - 1;
    for (j = 0; j < WATER_SLOT; j++)
        for (i = 0; i < WATER_SLOT; i++) {
            int c = cell_of(bx + i, bz + j), q;
            uint8_t *o = rgba + ((size_t)j * WATER_SLOT + (size_t)i) * 4;
            float tc;
            if (c < 0) {
                o[0] = o[1] = o[2] = o[3] = 0;
                continue;
            }
            /* R the wetness weighted by A, as the drawing reads it (wt_surf: R / A, bilinear): a cell of no ground (the
               corridor's edge, a cell left out under two levels) weighs nothing. Until 2 December 2026 R kept such a
               cell's own wetness while A was 0: R / A rose past 1 within a cell of them (up to 20 where the ground's
               share fell to 0.02), the wet look's darkening and mirror multiplied by it: white or black lines at the
               corridor's edges, where the runoff gathers, and blocks at the cells' grid on a map of the ground
               (MetropolitanExpress: its cells under two levels left out all over its decks). */
            o[0] = (g_w.flag[c] & WATER_IN) ? (uint8_t)q255(g_w.sw[c]) : 0;
            o[1] = g_w.surf_sun ? g_w.ssun[block_of(c)] : 255;
            tc = g_w.surf_sun ? g_w.stemp[c] : g_w.s_track;
            q = (int)((tc + 20.0f) * 4.0f + 0.5f);
            o[2] = (uint8_t)(q < 0 ? 0 : q > 255 ? 255 : q);
            /* the drawing reads only the cells with a ground (the corridor's): A weighs the bilinear reading */
            o[3] = (g_w.flag[c] & WATER_IN) ? 255 : 0;
        }
    return 1;
}

void water_surface_line(char *out, size_t cap) {
    double sum = 0, sun_sum = 0, sh_sum = 0, tsum = 0;
    float lo = 1e30f, hi = -1e30f;
    int c, n = 0, ns = 0, nh = 0;
    if (!water_surface_present()) {
        snprintf(out, cap, "no surface");
        return;
    }
    for (c = 0; c < g_w.nt * TC; c++) {
        float w;
        if ((g_w.flag[c] & (WATER_IN | WATER_PAVED)) != (WATER_IN | WATER_PAVED)) continue;
        w = g_w.sw[c];
        sum += w;
        tsum += g_w.surf_sun ? g_w.stemp[c] : g_w.s_track;
        n++;
        if (w < lo) lo = w;
        if (w > hi) hi = w;
        if (g_w.surf_sun) {
            if (g_w.ssun[block_of(c)] >= 128) sun_sum += w, ns++;
            else sh_sum += w, nh++;
        }
    }
    if (!n) lo = hi = 0;
    snprintf(out, cap,
             "the paved cells' wetness %.3f mean, %.3f to %.3f, their temperature %.1f C mean; in the sun %.3f (%d cells), in the shade %.3f "
             "(%d); the tyres %u wheels, %.3f L taken since the last line",
             n ? sum / n : 0.0, (double)lo, (double)hi, n ? tsum / n : 0.0, ns ? sun_sum / ns : 0.0, ns, nh ? sh_sum / nh : 0.0, nh,
             g_w.s_wheels, g_w.s_taken * (double)MTD_M * 1000.0);
    g_w.s_wheels = 0;
    g_w.s_taken = 0;
}

int water_surface_picture(uint8_t *rgba, int w, int h, float x0, float z0, float mpp) {
    int i, j;
    if (!water_surface_present()) return 0;
    for (j = 0; j < h; j++)
        for (i = 0; i < w; i++) {
            float x = x0 + ((float)i + 0.5f) * mpp, z = z0 + ((float)j + 0.5f) * mpp;
            int c = cell_of((int)floorf((x - g_w.x0) * g_w.inv), (int)floorf((z - g_w.z0) * g_w.inv));
            uint8_t *o = rgba + ((size_t)j * (size_t)w + (size_t)i) * 4;
            int r = 18, g = 18, b = 22;
            if (c >= 0 && (g_w.flag[c] & WATER_IN)) {
                float wv = g_w.sw[c], sh = g_w.surf_sun ? (float)g_w.ssun[block_of(c)] / 255.0f : 1.0f, k = 0.78f + 0.22f * sh;
                if (wv < 0.0f) wv = 0.0f;
                if (wv > 1.0f) wv = 1.0f;
                if (g_w.flag[c] & WATER_PAVED) {
                    /* dry: near white; wet: deep blue (0.6 of the game's wetness already dark); a little darker in the shade */
                    float rr = 240.0f - 380.0f * wv, gg = 240.0f - 300.0f * wv, bb = 240.0f - 140.0f * wv;
                    r = (int)((rr > 10.0f ? rr : 10.0f) * k);
                    g = (int)((gg > 30.0f ? gg : 30.0f) * k);
                    b = (int)((bb > 90.0f ? bb : 90.0f) * k);
                } else {
                    r = (int)((120.0f - 90.0f * wv) * k);
                    g = (int)((170.0f - 90.0f * wv) * k);
                    b = (int)((90.0f - 30.0f * wv) * k);
                }
            }
            o[0] = (uint8_t)r;
            o[1] = (uint8_t)g;
            o[2] = (uint8_t)b;
            o[3] = 255;
        }
    return 1;
}

/* ---- the surface in the replay: the map's cells (those with a ground) whose wetness changed by a 63rd since the last
   record, as runs ---- */

#define REC_Q 63

static int q_rec(float w) {
    int q = (int)(w * (float)REC_Q + 0.5f);
    return q < 0 ? 0 : q > REC_Q ? REC_Q : q;
}

static int put_varint(unsigned char *o, int at, int cap, unsigned v) {
    do {
        if (at >= cap) return -1;
        o[at++] = (unsigned char)((v & 127u) | (v > 127u ? 128u : 0u));
        v >>= 7;
    } while (v);
    return at;
}

static int get_varint(const unsigned char *d, int at, int size, unsigned *v) {
    unsigned x = 0;
    int sh = 0;
    while (at < size && sh < 28) {
        unsigned b = d[at++];
        x |= (b & 127u) << sh;
        sh += 7;
        if (!(b & 128u)) {
            *v = x;
            return at;
        }
    }
    return -1;
}

static int surf_changed(int c) {
    if (!(g_w.flag[c] & WATER_IN)) return 0;
    return g_w.srec_full || q_rec(g_w.sw[c]) != g_w.sq[c];
}

void water_surface_record_range(int t0, int t1) {
    if (!water_surface_present()) return;
    if (t0 < 0) t0 = 0;
    if (t1 > g_w.nt) t1 = g_w.nt;
    g_w.srec_cursor = t0 * TC;
    g_w.srec_end = (t1 > t0 ? t1 : t0) * TC;
}

int water_surface_record(unsigned char *out, int cap, int *more) {
    int n = 7, c, total, pos, all;
    *more = 0;
    if (!water_surface_present() || cap < 16) return 0;
    all = g_w.nt * TC;
    total = g_w.srec_end > 0 && g_w.srec_end <= all ? g_w.srec_end : all;
    out[0] = 'D';
    out[1] = (unsigned char)WATER_SURF_VERSION;
    out[2] = (unsigned char)(g_w.hash & 255u);
    out[3] = (unsigned char)((g_w.hash >> 8) & 255u);
    c = g_w.srec_cursor;
    while (c < total && !surf_changed(c)) c++;
    if (c >= total) {
        g_w.srec_cursor = total;
        if (total >= all) g_w.srec_full = 0;
        return 0;
    }
    out[4] = (unsigned char)(c & 255);
    out[5] = (unsigned char)((c >> 8) & 255);
    out[6] = (unsigned char)((c >> 16) & 255);
    pos = c;
    for (;;) {
        int run = 0, at, k;
        while (c < total && !surf_changed(c)) c++;
        if (c >= total) break;
        while (c + run < total && surf_changed(c + run)) run++;
        at = put_varint(out, n, cap, (unsigned)(c - pos));
        if (at < 0 || at + 3 >= cap) break;
        if (run > cap - at - 3) run = cap - at - 3;
        at = put_varint(out, at, cap, (unsigned)run);
        if (at < 0 || at + run > cap) break;
        for (k = 0; k < run; k++) {
            int q = q_rec(g_w.sw[c + k]);
            out[at + k] = (unsigned char)q;
            g_w.sq[c + k] = (uint8_t)q;
        }
        n = at + run;
        c += run;
        pos = c;
    }
    while (c < total && !surf_changed(c)) c++;
    if (c < total) {
        *more = 1;
        g_w.srec_cursor = c;
    } else {
        g_w.srec_cursor = total;
        if (total >= all) g_w.srec_full = 0;
    }
    return n > 7 ? n : 0;
}

void water_surface_replay_reset(void) {
    if (!water_surface_present()) return;
    memset(g_w.sw, 0, sizeof(float) * (size_t)g_w.nt * TC);
    memset(g_w.tsd, 1, (size_t)g_w.nt);
    g_w.s_max = 0;
    g_w.s_serial++;
}

void water_surface_replay_apply(const unsigned char *d, int size) {
    int at = 7, total, pos;
    if (!water_surface_present() || size < 8 || d[0] != 'D' || d[1] != (unsigned char)WATER_SURF_VERSION || d[2] != (unsigned char)(g_w.hash & 255u) ||
        d[3] != (unsigned char)((g_w.hash >> 8) & 255u))
        return;
    total = g_w.nt * TC;
    pos = d[4] | (d[5] << 8) | (d[6] << 16);
    while (at < size) {
        unsigned gap, run, k;
        at = get_varint(d, at, size, &gap);
        if (at < 0) break;
        at = get_varint(d, at, size, &run);
        if (at < 0 || at + (int)run > size) break;
        pos += (int)gap;
        for (k = 0; k < run && pos + (int)k < total; k++) {
            float w = (float)(d[at + (int)k] > REC_Q ? REC_Q : d[at + (int)k]) * (1.0f / (float)REC_Q);
            g_w.sw[pos + (int)k] = w;
            g_w.tsd[(pos + (int)k) / TC] = 1;
            if (w > g_w.s_max) g_w.s_max = w;
        }
        at += (int)run;
        pos += (int)run;
    }
    g_w.s_serial++;
}

void water_surface_save(void) {
    size_t n;
    if (!water_surface_present()) return;
    n = (size_t)g_w.nt * TC;
    if (!g_w.sw_saved) g_w.sw_saved = malloc(sizeof(float) * n);
    if (!g_w.sw_saved) return;
    memcpy(g_w.sw_saved, g_w.sw, sizeof(float) * n);
    g_w.s_have_saved = 1;
}

void water_surface_restore(void) {
    size_t n, c;
    if (!water_surface_present() || !g_w.s_have_saved) return;
    n = (size_t)g_w.nt * TC;
    memcpy(g_w.sw, g_w.sw_saved, sizeof(float) * n);
    g_w.s_max = 0;
    for (c = 0; c < n; c++) {
        if (g_w.sw[c] > g_w.s_max) g_w.s_max = g_w.sw[c];
    }
    memset(g_w.tsd, 1, (size_t)g_w.nt);
    g_w.s_have_saved = 0;
    g_w.srec_full = 1;
    g_w.s_serial++;
}
