/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The game's ground: construction and queries (hat.h; spec_sol_hat). The game's functions are named as landmarks only;
   every operation is written in the order the game computes it, in double, so that the heights come out as the game's
   (checked against the files it writes, tools/hatcheck.py). */
#include "hat.h"

#include <stdlib.h>
#include <string.h>

#include "simmath.h"

/* ---------- memory ---------- */

typedef struct Mem {
    HatAlloc alloc;
    size_t now, peak;
    int failed;
} Mem;

static void *mem_get(Mem *m, size_t bytes) {
    size_t *p;
    if (m->failed) return 0;
    p = m->alloc ? m->alloc(bytes + 16) : malloc(bytes + 16);
    if (!p) {
        m->failed = 1;
        return 0;
    }
    p[0] = bytes;
    m->now += bytes;
    if (m->now > m->peak) m->peak = m->now;
    return (char *)p + 16;
}

static void mem_put(Mem *m, void *q) {
    if (q) {
        size_t *p = (size_t *)((char *)q - 16);
        m->now -= p[0];
        free(p);
    }
}

static void *mem_grow(Mem *m, void *q, size_t old_bytes, size_t bytes) {
    void *n = mem_get(m, bytes);
    if (n && q) memcpy(n, q, old_bytes);
    if (n) mem_put(m, q);
    return n;
}

/* ---------- points, nodes, lists ---------- */

/* A point: x and z as the meshes give them, its height in double. */
typedef struct Pt {
    double h;
    float x, z;
} Pt;

/* A node of a list: a corner or the middle of a side, shared by the triangles that name it (the same x, z and first
   height). h4 is the height it was made with, h16 the height the smoothing gives it. */
typedef struct Node {
    double h4, h16;
    float x, z;
    unsigned cnt : 31; /* the triangles that name it */
    unsigned mid : 1;  /* a middle (the second pool) */
    int adj;           /* its first triangle in the list's table (list_adjacency) */
} Node;

/* A triangle of a list: corner 0, middle 0-1, corner 1, middle 1-2, corner 2, middle 2-0. */
typedef struct Rec {
    int n[6];
    uint8_t ter, pit, flag;
} Rec;

typedef struct List {
    Mem *mem;
    Rec *r;
    int n, cap;
    Node *nd;
    int nn, ncap;
    int *slot[2]; /* the two pools: corners, middles (1 + the node, 0 empty) */
    int mask[2], used[2];
} List;

/* The pools' tables go once a list is whole: nothing looks a node up after that. */
static void list_seal(List *l) {
    mem_put(l->mem, l->slot[0]);
    mem_put(l->mem, l->slot[1]);
    l->slot[0] = l->slot[1] = 0;
}

static void list_free(List *l) {
    mem_put(l->mem, l->r);
    mem_put(l->mem, l->nd);
    mem_put(l->mem, l->slot[0]);
    mem_put(l->mem, l->slot[1]);
    l->r = 0;
    l->nd = 0;
    l->slot[0] = l->slot[1] = 0;
    l->n = l->cap = l->nn = l->ncap = 0;
}

static uint32_t pt_hash(const Pt *p) {
    /* Equal values hash alike: the two zeros are equal for the game's comparisons. */
    float x = p->x == 0 ? 0.0f : p->x, z = p->z == 0 ? 0.0f : p->z;
    double h = p->h == 0 ? 0.0 : p->h;
    uint32_t a, b;
    uint64_t c;
    memcpy(&a, &x, 4);
    memcpy(&b, &z, 4);
    memcpy(&c, &h, 8);
    c ^= (uint64_t)a * 0x9E3779B97F4A7C15ull;
    c ^= ((uint64_t)b + 0x7F4A7C15u) * 0xC2B2AE3D27D4EB4Full;
    c ^= c >> 29;
    c *= 0xBF58476D1CE4E5B9ull;
    c ^= c >> 32;
    return (uint32_t)c;
}

static int pool_rehash(List *l, int pool, int size) {
    int *s = mem_get(l->mem, (size_t)size * sizeof(int)), i;
    if (!s) return 0;
    memset(s, 0, (size_t)size * sizeof(int));
    mem_put(l->mem, l->slot[pool]);
    l->slot[pool] = s;
    l->mask[pool] = size - 1;
    for (i = 0; i < l->nn; i++) {
        if ((int)l->nd[i].mid == pool) {
            Pt p = {l->nd[i].h4, l->nd[i].x, l->nd[i].z};
            uint32_t k = pt_hash(&p) & (uint32_t)l->mask[pool];
            while (s[k]) k = (k + 1) & (uint32_t)l->mask[pool];
            s[k] = i + 1;
        }
    }
    return 1;
}

/* The node of a pool with this x, z and height, made when it is not there (sub_552C70). -1 without memory. */
static int pool_node(List *l, int pool, const Pt *p) {
    uint32_t k;
    Node *nd;
    if (!l->slot[pool] || l->used[pool] * 10 >= (l->mask[pool] + 1) * 7) {
        if (!pool_rehash(l, pool, l->slot[pool] ? (l->mask[pool] + 1) * 2 : 4096)) return -1;
    }
    k = pt_hash(p) & (uint32_t)l->mask[pool];
    while (l->slot[pool][k]) {
        const Node *q = &l->nd[l->slot[pool][k] - 1];
        if (q->x == p->x && q->z == p->z && q->h4 == p->h) return l->slot[pool][k] - 1;
        k = (k + 1) & (uint32_t)l->mask[pool];
    }
    if (l->nn >= l->ncap) {
        int cap = l->ncap ? l->ncap + l->ncap / 4 + 1024 : 4096;
        Node *n2 = mem_grow(l->mem, l->nd, (size_t)l->nn * sizeof(Node), (size_t)cap * sizeof(Node));
        if (!n2) return -1;
        l->nd = n2;
        l->ncap = cap;
    }
    nd = &l->nd[l->nn];
    nd->x = p->x;
    nd->z = p->z;
    nd->h4 = nd->h16 = p->h;
    nd->cnt = 0;
    nd->mid = (unsigned)pool;
    nd->adj = 0;
    l->slot[pool][k] = l->nn + 1;
    l->used[pool]++;
    return l->nn++;
}

/* Room for a list of about this many triangles, corners and middles (the arrays grow past it). 0 without memory. */
static int list_reserve(List *l, int recs, int corners, int mids) {
    int k, size;
    l->r = mem_get(l->mem, (size_t)(recs + 1) * sizeof(Rec));
    l->nd = mem_get(l->mem, (size_t)(corners + mids + 1) * sizeof(Node));
    if (!l->r || !l->nd) return 0;
    l->cap = recs + 1;
    l->ncap = corners + mids + 1;
    for (k = 0; k < 2; k++) {
        int want = (k ? mids : corners) + (k ? mids : corners) / 2 + 16;
        for (size = 4096; size < want; size *= 2) {
        }
        if (!pool_rehash(l, k, size)) return 0;
    }
    return 1;
}

/* The middle of two points (sub_551920): each coordinate the mean, x and z rounded to float. */
static Pt pt_mid(const Pt *a, const Pt *b) {
    Pt m;
    m.x = (float)(((double)a->x + (double)b->x) * 0.5);
    m.h = (a->h + b->h) * 0.5;
    m.z = (float)(0.5 * ((double)a->z + (double)b->z));
    return m;
}

/* A triangle joins a list (sub_552DC0): its corners and the middles of its sides are the pools' nodes; mids, when
   given, become the heights of the three middles. 0 without memory. */
static int list_add(List *l, const Pt *a, const Pt *b, const Pt *c, int ter, int pit, const double *mids) {
    Rec *r;
    Pt m01 = pt_mid(a, b), m12 = pt_mid(b, c), m20 = pt_mid(c, a);
    int k;
    if (l->n >= l->cap) {
        int cap = l->cap ? l->cap + l->cap / 4 + 1024 : 8192;
        Rec *r2 = mem_grow(l->mem, l->r, (size_t)l->n * sizeof(Rec), (size_t)cap * sizeof(Rec));
        if (!r2) return 0;
        l->r = r2;
        l->cap = cap;
    }
    r = &l->r[l->n];
    r->n[0] = pool_node(l, 0, a);
    r->n[2] = pool_node(l, 0, b);
    r->n[4] = pool_node(l, 0, c);
    r->n[1] = pool_node(l, 1, &m01);
    r->n[3] = pool_node(l, 1, &m12);
    r->n[5] = pool_node(l, 1, &m20);
    for (k = 0; k < 6; k++) {
        if (r->n[k] < 0) return 0;
    }
    r->ter = (uint8_t)ter;
    r->pit = (uint8_t)pit;
    r->flag = 0;
    for (k = 0; k < 6; k++) l->nd[r->n[k]].cnt++;
    if (mids) {
        l->nd[r->n[1]].h16 = mids[0];
        l->nd[r->n[3]].h16 = mids[1];
        l->nd[r->n[5]].h16 = mids[2];
    }
    l->n++;
    return 1;
}

static Pt node_pt(const Node *n) {
    Pt p;
    p.x = n->x;
    p.h = n->h16;
    p.z = n->z;
    return p;
}

/* The square of the distance of two points (sub_551960, sub_551990): the differences of x and z rounded to float. */
static double pt_dist2(const Pt *a, const Pt *b) {
    float dx = (float)((double)a->x - (double)b->x), dz = (float)((double)a->z - (double)b->z);
    double dh = a->h - b->h;
    return (double)dz * (double)dz + (double)dx * (double)dx + dh * dh;
}

/* A triangle of the scene joins the first list (sub_553BC0): while its longest side is over 150 m it is cut in two at
   that side's middle. */
static int list_add_cut(List *l, const Pt *a, const Pt *b, const Pt *c, int ter, int pit, int *cuts) {
    double d01 = pt_dist2(a, b), d12 = pt_dist2(b, c), d20 = pt_dist2(c, a);
    Pt m;
    if (d01 >= d12 && d01 >= d20 && d01 > 22500.0) {
        m = pt_mid(a, b);
        ++*cuts;
        return list_add_cut(l, a, &m, c, ter, pit, cuts) && list_add_cut(l, &m, b, c, ter, pit, cuts);
    }
    if (d12 < d01 || d12 < d20 || d12 <= 22500.0) {
        if (d01 <= d20 && d12 <= d20 && 22500.0 < d20) {
            m = pt_mid(c, a);
            ++*cuts;
            return list_add_cut(l, a, b, &m, ter, pit, cuts) && list_add_cut(l, &m, b, c, ter, pit, cuts);
        }
        return list_add(l, a, b, c, ter, pit, 0);
    }
    m = pt_mid(b, c);
    ++*cuts;
    return list_add_cut(l, a, b, &m, ter, pit, cuts) && list_add_cut(l, a, &m, c, ter, pit, cuts);
}

/* ---------- smoothing (sub_552650, sub_551DD0) ---------- */

#define NODE_TRIS 11 /* the game keeps a node's first 11 triangles, and smooths no node with more */

/* The table of each node's triangles, in the list's order (the first NODE_TRIS). */
static int *list_adjacency(List *l) {
    int *adj, i, k, total = 0;
    for (i = 0; i < l->nn; i++) {
        l->nd[i].adj = total;
        total += l->nd[i].cnt < NODE_TRIS ? (int)l->nd[i].cnt : NODE_TRIS;
        l->nd[i].cnt = 0;
    }
    adj = mem_get(l->mem, (size_t)(total + 1) * sizeof(int));
    if (!adj) return 0;
    for (i = 0; i < l->n; i++) {
        for (k = 0; k < 6; k++) {
            Node *nd = &l->nd[l->r[i].n[k]];
            if (nd->cnt < NODE_TRIS) adj[nd->adj + (int)nd->cnt] = i;
            nd->cnt++;
        }
    }
    return adj;
}

/* ---------- the fold between two sides, as the game's processor computes it ----------

   The game computes |atan(t1) - atan(t2)| with the x87's own arc tangent, which gives 64 bits: the first one is
   stored as a double (rounded to 53 bits), the second stays in its register with its 64 bits, and their difference
   is rounded to 53 bits. A double arc tangent misses that by one unit of the last place now and then, and the
   surfaces fitted next amplify it. So both are computed here to some 80 bits (a double and what it leaves, from the
   same C source on every machine: no call of the system), rounded to 64 bits as the register holds them, and the
   difference is rounded once. Checked against the game's files: tools/hatcheck.py. */

typedef struct DD {
    double hi, lo;
} DD;

/* atan(k / 256), k = 0..256, and pi / 2 (tools/hat_atan_table.py). */
static const DD k_atan[257] = {
    {0x0.0p+0, 0x0.0p+0},
    {0x1.ffff5555bbbb7p-9, 0x1.4bb12afb6b6d5p-64},
    {0x1.fffd555bbba97p-8, 0x1.68062351fbbe6p-63},
    {0x1.7ffb80184c30ap-7, -0x1.725017508234bp-61},
    {0x1.fff555bbb729bp-7, -0x1.220c39d4dff50p-61},
    {0x1.3ff595f18a700p-6, -0x1.213eac36cfb2cp-60},
    {0x1.7fee0184a5c36p-6, -0x1.43189fc0a354bp-60},
    {0x1.bfe36df291712p-6, -0x1.e1bec7756100ep-61},
    {0x1.ffd55bba97625p-6, -0x1.5ec431444912cp-60},
    {0x1.1fe1a5c2ec497p-5, 0x1.886091e8fc4cbp-59},
    {0x1.3fd65f169c9d9p-5, 0x1.7230a716461b5p-61},
    {0x1.5fc89a5fa3b2dp-5, 0x1.2bb73bf4e7f99p-59},
    {0x1.7fb818430da2ap-5, -0x1.86ef8f794f105p-63},
    {0x1.9fa49986984dfp-5, 0x1.322907af0abc2p-59},
    {0x1.bf8ddf139c444p-5, -0x1.89fe34b2a7fa8p-59},
    {0x1.df73a9f9f1882p-5, -0x1.251b5c410bcb4p-62},
    {0x1.ff55bb72cfdeap-5, -0x1.c934d86d23f1dp-60},
    {0x1.0f99ea71d52a7p-4, -0x1.2069feec3624fp-61},
    {0x1.1f86dbf082d59p-4, -0x1.095dc7732ef81p-59},
    {0x1.2f719318a4a9ap-4, 0x1.3fd1779b9801fp-63},
    {0x1.3f59f0e7c559dp-4, 0x1.ac4ce285df847p-58},
    {0x1.4f3fd677292fbp-4, 0x1.008d36264979ep-59},
    {0x1.5f2324fd2d7b2p-4, 0x1.8a8da4401318ep-58},
    {0x1.6f03bdcea4b0dp-4, -0x1.3f00e512fa17dp-60},
    {0x1.7ee182602f10fp-4, -0x1.cfb654c0c3d98p-58},
    {0x1.8ebc54478fb28p-4, 0x1.732880cad24ccp-59},
    {0x1.9e94153cfdcf1p-4, 0x1.a332e1d69c47ep-58},
    {0x1.ae68a71c722b8p-4, 0x1.c014e6910b9dbp-59},
    {0x1.be39ebe6f07c3p-4, 0x1.f7b8f29a05987p-58},
    {0x1.ce07c5c3cca32p-4, 0x1.138e6425918a7p-59},
    {0x1.ddd21701eba6ep-4, 0x1.94effcd76fe58p-58},
    {0x1.ed98c2190043bp-4, -0x1.3a598592c7b13p-61},
    {0x1.fd5ba9aac2f6ep-4, -0x1.cd37686760c17p-59},
    {0x1.068d584212b3ep-3, -0x1.9e2d283019bfdp-57},
    {0x1.0e6adccf40882p-3, -0x1.d71a31bb98d0dp-57},
    {0x1.1646541060850p-3, 0x1.6bcee8ae7ea92p-57},
    {0x1.1e1fafb043727p-3, -0x1.b485914dacf8cp-59},
    {0x1.25f6e171a535cp-3, 0x1.7c6d7bde1a310p-57},
    {0x1.2dcbdb2fba1ffp-3, 0x1.8f28705561534p-58},
    {0x1.359e8edeb99a4p-3, -0x1.a5fd74e4604c6p-57},
    {0x1.3d6eee8c6626cp-3, 0x1.61a3b0ce9281bp-57},
    {0x1.453cec6092a9ep-3, 0x1.1f653b3a5a78bp-57},
    {0x1.4d087a9da4f17p-3, 0x1.1f323f1adf158p-57},
    {0x1.54d18ba11570ap-3, 0x1.18282f2884073p-57},
    {0x1.5c9811e3ec26ap-3, -0x1.054ab2c010f3dp-58},
    {0x1.645bfffb3aa74p-3, -0x1.f536b677c2cb4p-60},
    {0x1.6c1d4898933d9p-3, -0x1.2954a7603c427p-58},
    {0x1.73dbde8a7d202p-3, -0x1.5ad0f6d4a665dp-58},
    {0x1.7b97b4bce5b02p-3, 0x1.347b0b4f881cap-58},
    {0x1.8350be398ebc8p-3, -0x1.5a91332b9c90dp-58},
    {0x1.8b06ee2879c29p-3, -0x1.118cd30308c4fp-57},
    {0x1.92ba37d050272p-3, -0x1.0d3ded0ff4764p-57},
    {0x1.9a6a8e96c8626p-3, 0x1.cf601e7b4348ep-59},
    {0x1.a217e601081a6p-3, -0x1.0def8a60af374p-57},
    {0x1.a9c231b403279p-3, 0x1.0e8bbe89cca85p-57},
    {0x1.b1696574d780cp-3, -0x1.85ab8fc15a673p-58},
    {0x1.b90d7529260a2p-3, 0x1.17b10d2e0e5abp-61},
    {0x1.c0ae54d768467p-3, -0x1.04cdbf55f26dcp-57},
    {0x1.c84bf8a742e6ep-3, -0x1.95bdd0682ea26p-58},
    {0x1.cfe654e1d5395p-3, 0x1.47b9a3f71eafbp-57},
    {0x1.d77d5df205736p-3, 0x1.c648d1534597ep-57},
    {0x1.df110864c9d9ep-3, -0x1.5818b53bf4781p-60},
    {0x1.e6a148e96ec4dp-3, 0x1.866b22029f765p-57},
    {0x1.ee2e1451d980dp-3, -0x1.9a7708c46ba91p-58},
    {0x1.f5b75f92c80ddp-3, 0x1.8ab6e3cf7afbdp-57},
    {0x1.fd3d1fc40dbe4p-3, 0x1.37146f3a1c5eap-59},
    {0x1.025fa510665b6p-2, -0x1.672df6832fa48p-56},
    {0x1.061eea03d6291p-2, -0x1.5f760db154301p-59},
    {0x1.09dc597d86362p-2, 0x1.62e47390cb865p-56},
    {0x1.0d97ee509acb3p-2, 0x1.47c317bd5a3ebp-56},
    {0x1.1151a362431cap-2, -0x1.4dc8dc9077b9fp-56},
    {0x1.150973a9ce547p-2, -0x1.796ba7f9ca328p-56},
    {0x1.18bf5a30bf178p-2, 0x1.30ca4748b1bf9p-57},
    {0x1.1c735212dd884p-2, -0x1.7d9ac78cb2f2ep-57},
    {0x1.2025567e47c96p-2, -0x1.1832328f4290ep-57},
    {0x1.23d562b381042p-2, -0x1.c531716200088p-58},
    {0x1.278372057ef46p-2, -0x1.077cdd36dfc81p-56},
    {0x1.2b2f7fd9b5fe2p-2, 0x1.423cfc1c2d443p-61},
    {0x1.2ed987a823cfep-2, 0x1.b91258ea012cap-57},
    {0x1.328184fb58952p-2, -0x1.a95f0a9939f2fp-56},
    {0x1.362773707ebccp-2, -0x1.963a544b672d8p-57},
    {0x1.39cb4eb76157cp-2, -0x1.2f4da5a214713p-56},
    {0x1.3d6d129271134p-2, 0x1.137ca41cc958ap-56},
    {0x1.410cbad6c7d33p-2, -0x1.b0c8bae13b512p-56},
    {0x1.44aa436c2af0ap-2, -0x1.5d5e43c55b3bap-56},
    {0x1.4845a84d0c21bp-2, 0x1.1e28a7563c6a6p-56},
    {0x1.4bdee586890e7p-2, -0x1.e4dc77c22a757p-57},
    {0x1.4f75f73869979p-2, -0x1.95a1cf7ff1108p-58},
    {0x1.530ad9951cd4ap-2, -0x1.2566480884082p-57},
    {0x1.569d88e1b4cd8p-2, -0x1.fec61e713cfe2p-57},
    {0x1.5a2e0175e0f4ep-2, 0x1.13b7a8f82e457p-56},
    {0x1.5dbc3fbbe768dp-2, 0x1.ea0ec1b76f7dap-57},
    {0x1.614840309cfe2p-2, -0x1.a725715711f00p-56},
    {0x1.64d1ff635c1c6p-2, -0x1.fa403e7c0fdbep-56},
    {0x1.685979f5fa6fep-2, -0x1.257814d1ada9cp-59},
    {0x1.6bdeac9cbd76dp-2, -0x1.a5c563e6de828p-58},
    {0x1.6f61941e4def1p-2, -0x1.c63aae6f6e918p-56},
    {0x1.72e22d53aa2aap-2, -0x1.d9c934e79f27cp-56},
    {0x1.7660752817502p-2, -0x1.dd11791cc7600p-59},
    {0x1.79dc6899118d1p-2, 0x1.b7413a0ef606dp-61},
    {0x1.7d5604b63b3f7p-2, 0x1.69c885c2b249ap-56},
    {0x1.80cd46a14b1d1p-2, -0x1.e79f99684fa19p-56},
    {0x1.84422b8df95d7p-2, 0x1.d76a0299b41b6p-56},
    {0x1.87b4b0c1ebedcp-2, -0x1.6dcfaa2fa470fp-56},
    {0x1.8b24d394a1b25p-2, 0x1.b6d0ba3748fa8p-56},
    {0x1.8e92916f5cde8p-2, 0x1.4c0a7e12bfafbp-56},
    {0x1.91fde7cd0c662p-2, 0x1.1074188054b53p-56},
    {0x1.9566d43a34907p-2, 0x1.9b01537e0af2bp-57},
    {0x1.98cd5454d6b18p-2, 0x1.9e6c988fd0a77p-56},
    {0x1.9c3165cc58107p-2, 0x1.b669602250cfbp-59},
    {0x1.9f93066168002p-2, -0x1.c827047c9439ap-56},
    {0x1.a2f233e5e530bp-2, 0x1.814d5f797086bp-58},
    {0x1.a64eec3cc23fdp-2, -0x1.24dec1b50b7ffp-56},
    {0x1.a9a92d59e98cfp-2, 0x1.2e42dff75d817p-59},
    {0x1.ad00f5422058bp-2, 0x1.fc4c33891d2e8p-56},
    {0x1.b056420ae9344p-2, -0x1.9313946363455p-56},
    {0x1.b3a911da65c6cp-2, 0x1.ae187b1ca5040p-56},
    {0x1.b6f962e737efcp-2, -0x1.ca53464981e71p-58},
    {0x1.ba473378624a5p-2, 0x1.519a1b46e4affp-56},
    {0x1.bd9281e528192p-2, -0x1.4b15439af6b66p-56},
    {0x1.c0db4c94ec9f0p-2, -0x1.cc1ce70934c34p-56},
    {0x1.c42191ff11eb7p-2, -0x1.b17df434b3eeep-56},
    {0x1.c76550aad71f9p-2, -0x1.74b8bff7043e4p-56},
    {0x1.caa6872f3631bp-2, 0x1.9506781636f48p-61},
    {0x1.cde53432c1351p-2, -0x1.a2cfa4418f1adp-56},
    {0x1.d121566b7f2adp-2, 0x1.be67835886c30p-56},
    {0x1.d45aec9ec862bp-2, 0x1.89421163ef92dp-57},
    {0x1.d791f5a1226f5p-2, -0x1.4017ea5b64a76p-57},
    {0x1.dac670561bb4fp-2, 0x1.a2b7f222f65e2p-56},
    {0x1.ddf85bb026974p-2, 0x1.43bbb0c0a1226p-57},
    {0x1.e127b6b0744b0p-2, -0x1.2b0986398d4abp-58},
    {0x1.e4548066cf51ap-2, 0x1.3a3aa12ce98f2p-59},
    {0x1.e77eb7f175a34p-2, 0x1.0e53dc1bf3435p-56},
    {0x1.eaa65c7cf28c4p-2, 0x1.2fb2ceca3bf05p-57},
    {0x1.edcb6d43f8435p-2, -0x1.fc976330884e4p-58},
    {0x1.f0ede98f393d0p-2, -0x1.2f40a87cb1894p-56},
    {0x1.f40dd0b541418p-2, -0x1.a3992dc382a23p-57},
    {0x1.f72b221a4e495p-2, 0x1.489c20f7eb740p-58},
    {0x1.fa45dd3029259p-2, -0x1.ca563dc28d8b5p-56},
    {0x1.fd5e0175fdf83p-2, 0x1.3a87b1ec49b15p-57},
    {0x1.0039c73c1a40cp-1, -0x1.b32c949c9d593p-55},
    {0x1.01c341e82422dp-1, 0x1.3db44fcca90eep-55},
    {0x1.034b709250488p-1, 0x1.8f9b38d855410p-56},
    {0x1.04d25314342e6p-1, -0x1.1c8636442c767p-55},
    {0x1.0657e94db30d0p-1, -0x1.d5b495f6349e6p-56},
    {0x1.07dc3324e9b38p-1, 0x1.b70c9e04450acp-56},
    {0x1.095f30861a590p-1, -0x1.121b20a15a9f3p-56},
    {0x1.0ae0e1639866cp-1, 0x1.075abf2de445ap-56},
    {0x1.0c6145b5b43dap-1, 0x1.974fa13b5404fp-58},
    {0x1.0de05d7aa6f7dp-1, -0x1.83684b1c529abp-56},
    {0x1.0f5e28b67e295p-1, 0x1.311b17ec990d0p-65},
    {0x1.10daa77307a0dp-1, 0x1.69c33d44c7b05p-55},
    {0x1.1255d9bfbd2a9p-1, -0x1.2bdaee1c0ee35p-58},
    {0x1.13cfbfb1b056ep-1, 0x1.3110e6fc3ed38p-55},
    {0x1.154859637646ap-1, -0x1.4ba7c548bf3c3p-55},
    {0x1.16bfa6f5137e1p-1, 0x1.9606fe141bd35p-56},
    {0x1.1835a88be7c13p-1, 0x1.c621cec00c301p-55},
    {0x1.19aa5e5299f9ap-1, -0x1.a606c2c58f835p-55},
    {0x1.1b1dc87904285p-1, -0x1.21e8c8aef8f29p-57},
    {0x1.1c8fe7341f64fp-1, 0x1.28bbc9d5e792ap-56},
    {0x1.1e00babdefeb4p-1, -0x1.928df287a668fp-58},
    {0x1.1f7043557138ap-1, 0x1.6c659f6d7dd47p-56},
    {0x1.20de813e823b2p-1, -0x1.791d753ebb744p-55},
    {0x1.224b74c1d192ap-1, 0x1.d6d3df88a60c4p-55},
    {0x1.23b71e2cc9e6ap-1, 0x1.c421c9f38224ep-57},
    {0x1.25217dd17e501p-1, 0x1.56aa88c1b679cp-55},
    {0x1.268a940696da6p-1, 0x1.d1348a04c73ccp-58},
    {0x1.27f261273d1b3p-1, 0x1.43bf36151dd9fp-55},
    {0x1.2958e59308e31p-1, -0x1.09e73b0c6c087p-56},
    {0x1.2abe21aded073p-1, 0x1.c28c001ad022ep-55},
    {0x1.2c2215e024466p-1, -0x1.4b810da3a4be1p-59},
    {0x1.2d84c2961e48cp-1, -0x1.f25420a36e506p-56},
    {0x1.2ee628406cbcap-1, 0x1.c5d5e9ff0cf8dp-55},
    {0x1.30464753b090bp-1, -0x1.3e71261da18f3p-56},
    {0x1.31a52048874bep-1, 0x1.40cab87a7ac24p-55},
    {0x1.3302b39b78856p-1, 0x1.5dd2ed87ba82bp-55},
    {0x1.345f01cce37bbp-1, 0x1.1021137c71102p-55},
    {0x1.35ba0b60ecccep-1, 0x1.e3ba19b9368b9p-55},
    {0x1.3713d0df6c504p-1, -0x1.4f789e031606dp-58},
    {0x1.386c52d3db11fp-1, -0x1.b78e1cbebe6a0p-55},
    {0x1.39c391cd4171ap-1, -0x1.2304331d8bf46p-55},
    {0x1.3b198e5e2564bp-1, -0x1.2f9221f0752acp-56},
    {0x1.3c6e491c78dc5p-1, -0x1.e145094fd0ba7p-55},
    {0x1.3dc1c2a188504p-1, 0x1.2ce6370f4e971p-55},
    {0x1.3f13fb89e96f4p-1, 0x1.ecf8b492644f0p-56},
    {0x1.4064f47569f49p-1, -0x1.aad88f91bf2b2p-55},
    {0x1.41b4ae06fea41p-1, 0x1.3d60a53277652p-57},
    {0x1.430328e4b26d6p-1, -0x1.131591070b99fp-55},
    {0x1.445065b795b56p-1, -0x1.f76d0163f79c8p-56},
    {0x1.459c652badc7fp-1, 0x1.199698e8e135cp-55},
    {0x1.46e727efe4716p-1, -0x1.39b9b1b844cc9p-57},
    {0x1.4830aeb5f7bfep-1, -0x1.a265666764a73p-58},
    {0x1.4978fa3269ee1p-1, 0x1.2419a87f2a458p-56},
    {0x1.4ac00b1c71762p-1, 0x1.b20e72382b900p-55},
    {0x1.4c05e22de94e5p-1, -0x1.c0ac1f09f2edfp-55},
    {0x1.4d4a8023414e8p-1, 0x1.e3a891daa88b0p-57},
    {0x1.4e8de5bb6ec04p-1, 0x1.4a33dbeb3796cp-55},
    {0x1.4fd013b7dd17ep-1, 0x1.d513f3e7c24b5p-56},
    {0x1.51110adc5ed81p-1, 0x1.23dcd6832a63ep-56},
    {0x1.5250cbef1e9fbp-1, -0x1.539b7a3228870p-58},
    {0x1.538f57b89061fp-1, -0x1.1bb74abda520cp-55},
    {0x1.54ccaf0362c8fp-1, 0x1.8a3247f8f43c1p-55},
    {0x1.5608d29c70c34p-1, 0x1.9939cf0de8088p-55},
    {0x1.5743c352b33bap-1, -0x1.ea00d34c87ea6p-55},
    {0x1.587d81f732fbbp-1, -0x1.5e5c9d8c5a950p-56},
    {0x1.59b60f5cfab9ep-1, -0x1.1b04c41026bc5p-55},
    {0x1.5aed6c5909517p-1, 0x1.7312f714a9436p-55},
    {0x1.5c2399c244261p-1, -0x1.31bd4e9e56b35p-55},
    {0x1.5d58987169b18p-1, 0x1.0028e4bc5e7cap-57},
    {0x1.5e8c6941043d0p-1, -0x1.0bf75be451e70p-56},
    {0x1.5fbf0d0d5cc4ap-1, -0x1.b4cfd000b7158p-58},
    {0x1.60f084b46e05fp-1, -0x1.dbb8699945193p-55},
    {0x1.6220d115d7b8ep-1, -0x1.2b785350ee8c1p-57},
    {0x1.634ff312d1f3bp-1, 0x1.9d2f315f2b598p-55},
    {0x1.647deb8e20b90p-1, -0x1.eca04023a51cfp-58},
    {0x1.65aabb6c07b03p-1, -0x1.7939b3af32729p-57},
    {0x1.66d663923e087p-1, -0x1.6ea6febe8bbbap-56},
    {0x1.6800e4e7e2858p-1, -0x1.8ea6a1b3e90f0p-58},
    {0x1.692a40556fb6ap-1, 0x1.d94b95a8ea2ccp-55},
    {0x1.6a5276c4b0576p-1, -0x1.f6b659c46a69ep-55},
    {0x1.6b798920b3d99p-1, -0x1.a80386188c50ep-55},
    {0x1.6c9f7855c3198p-1, 0x1.c09de29bd280dp-56},
    {0x1.6dc44551553afp-1, -0x1.bf8863573828ep-58},
    {0x1.6ee7f10204aefp-1, 0x1.692eea3066272p-55},
    {0x1.700a7c5784634p-1, -0x1.8c34d25aadef6p-56},
    {0x1.712be84295198p-1, 0x1.5cd90337d8881p-55},
    {0x1.724c35b4fae7bp-1, 0x1.948b32db3499bp-58},
    {0x1.736b65a172dffp-1, 0x1.775fd06a892d1p-56},
    {0x1.748978fba8e0fp-1, 0x1.7b2a6165884a1p-59},
    {0x1.75a670b82d8d8p-1, 0x1.ee4ac4c729087p-55},
    {0x1.76c24dcc6c6c0p-1, 0x1.1952551adc83dp-55},
    {0x1.77dd112ea22c7p-1, 0x1.732608fc10d3dp-55},
    {0x1.78f6bbd5d315ep-1, 0x1.406a089803740p-55},
    {0x1.7a0f4eb9c19a2p-1, 0x1.13c67cd815f57p-57},
    {0x1.7b26cad2e50fep-1, -0x1.ce80df30411fbp-55},
    {0x1.7c3d311a6092bp-1, 0x1.bb3cb2d303288p-55},
    {0x1.7d528289fa093p-1, 0x1.560821e2f3aa9p-55},
    {0x1.7e66c01c114fep-1, -0x1.c82b88b760b8dp-55},
    {0x1.7f79eacb97898p-1, 0x1.fd5ca80ead221p-55},
    {0x1.808c03940694bp-1, -0x1.00f327715f6a5p-55},
    {0x1.819d0b7158a4dp-1, -0x1.bf76229d3b917p-56},
    {0x1.82ad036000005p-1, 0x1.4592fce924d24p-56},
    {0x1.83bbec5cdee22p-1, 0x1.3107104ffc6c3p-57},
    {0x1.84c9c7653f7ebp-1, -0x1.83611fe0a3e8fp-60},
    {0x1.85d69576cc2c5p-1, 0x1.6b66e7fc8b8c3p-57},
    {0x1.86e2578f87ae5p-1, 0x1.022b1375cfe34p-55},
    {0x1.87ed0eadc5a2ap-1, 0x1.0af5ad957f4bcp-56},
    {0x1.88f6bbd023119p-1, -0x1.32d1d25aba660p-58},
    {0x1.89ff5ff57f1f8p-1, -0x1.55b9a5e177a1bp-55},
    {0x1.8b06fc1cf3dffp-1, -0x1.0fb312656db6dp-55},
    {0x1.8c0d9145cf49dp-1, 0x1.bea4076dc4333p-55},
    {0x1.8d13206f8c4cbp-1, -0x1.b018cbaa89a8bp-56},
    {0x1.8e17aa99cc05ep-1, -0x1.ec182ab042f61p-56},
    {0x1.8f1b30c44f167p-1, 0x1.dd1cab93933fdp-57},
    {0x1.901db3eeef187p-1, 0x1.68665e5603c8fp-55},
    {0x1.911f35199833bp-1, 0x1.3ae8a0edbf522p-57},
    {0x1.921fb54442d18p-1, 0x1.1a62633145c07p-55},
};
static const DD k_half_pi = {0x1.921fb54442d18p+0, 0x1.1a62633145c07p-54};

static inline DD dd_sum(double a, double b) {
    DD r;
    double bb;
    r.hi = a + b;
    bb = r.hi - a;
    r.lo = (a - (r.hi - bb)) + (b - bb);
    return r;
}

/* a x b exactly (Dekker: no fused multiply here or on the console). */
static inline DD dd_prod(double a, double b) {
    DD r;
    double c = 134217729.0 * a, ah = c - (c - a), al = a - ah;
    double d = 134217729.0 * b, bh = d - (d - b), bl = b - bh;
    r.hi = a * b;
    r.lo = ((ah * bh - r.hi) + ah * bl + al * bh) + al * bl;
    return r;
}

/* atan(t), within about 2^-78. */
static DD dd_atan(double t) {
    DD u, r, a;
    double x = fabs(t), r2, tail;
    int k, inv = 0;
    if (!(x == x)) {
        u.hi = t;
        u.lo = 0.0;
        return u;
    }
    if (x > 1.0) {
        /* atan(x) = pi / 2 - atan(1 / x) */
        if (x > 1.0e300) {
            a = k_half_pi;
            goto sign;
        }
        inv = 1;
        u.hi = 1.0 / x;
        {
            DD p = dd_prod(u.hi, x);
            u.lo = ((1.0 - p.hi) - p.lo) / x;
        }
    } else {
        u.hi = x;
        u.lo = 0.0;
    }
    k = (int)(u.hi * 256.0 + 0.5);
    if (k == 0) {
        r = u;
    } else {
        /* atan(u) = atan(c) + atan((u - c) / (1 + u c)), c = k / 256 */
        double c = (double)k * 0.00390625, q, m, inv;
        DD num = dd_sum(u.hi - c, u.lo), p = dd_prod(c, u.hi), den = dd_sum(1.0, p.hi), pq;
        den.lo += p.lo + c * u.lo;
        inv = 1.0 / den.hi;
        q = num.hi * inv;
        pq = dd_prod(q, den.hi);
        m = (((num.hi - pq.hi) - pq.lo) + num.lo - q * den.lo) * inv;
        r = dd_sum(q, m);
    }
    r2 = r.hi * r.hi;
    tail = r.hi * r2 * (-0.3333333333333333 + r2 * (0.2 + r2 * (-0.14285714285714285 + r2 * 0.1111111111111111)));
    a = dd_sum(r.hi, tail);
    a.lo += r.lo;
    if (k) {
        DD b = dd_sum(k_atan[k].hi, a.hi);
        b.lo += k_atan[k].lo + a.lo;
        a = dd_sum(b.hi, b.lo);
    } else {
        a = dd_sum(a.hi, a.lo);
    }
    if (inv) {
        DD b = dd_sum(k_half_pi.hi, -a.hi);
        b.lo += k_half_pi.lo - a.lo;
        a = dd_sum(b.hi, b.lo);
    }
sign:
    if (t < 0) {
        a.hi = -a.hi;
        a.lo = -a.lo;
    }
    return a;
}

/* What v.hi leaves of v once v is rounded to 64 bits (the x87 register): v.lo on the grid of 2^-63 of v's size, the
   half way going to the even side. */
static inline double dd_low64(DD v) {
    uint64_t bits, w;
    double unit, inv, t;
    int e;
    memcpy(&bits, &v.hi, 8);
    e = (int)((bits >> 52) & 0x7FF);
    /* Just under a power of two the grid is twice as fine. */
    if ((bits & 0xFFFFFFFFFFFFFull) == 0 && v.lo != 0 && (v.lo < 0) != (v.hi < 0)) e--;
    if (e < 128 || e == 0x7FF) return 0.0; /* nothing, or not a number: no height comes of it */
    w = (uint64_t)(e - 63) << 52;
    memcpy(&unit, &w, 8);
    w = (uint64_t)(2109 - e) << 52;
    memcpy(&inv, &w, 8);
    t = v.lo * inv;
    t = (t + 6755399441055744.0) - 6755399441055744.0;
    return t * unit;
}

#ifdef HAT_FOLD_TEST
double HAT_FOLD_TEST(double t1, double t2);
#define fold_of HAT_FOLD_TEST
#else
static double fold_of(double t1, double t2) {
    DD a = dd_atan(t1), b = dd_atan(t2), s;
    double first = a.hi + dd_low64(a), low = dd_low64(b);
    s = dd_sum(first, -b.hi);
    return fabs(s.hi + (s.lo - low));
}
#endif

typedef struct Near {
    int key, node, prev, next;
} Near;

/* A node's smoothed height (sub_551DD0): from the triangles around it that are not steep (their normal's y at least
   0.7) and for each neighbour node along their sides, the height at which the line joining the neighbour before and
   the neighbour after passes over (or under) the line from the node to that neighbour, weighed down to nothing as the
   fold between the two sides reaches 0.15 rad. Half the sum, kept within 2.5 cm, is added to the node's height. */
static void node_smooth(List *l, const int *adj, int ni) {
    Node *N = &l->nd[ni];
    Near e[4 * NODE_TRIS];
    int ne = 0, t, k, j;
    double sum = 0.0;
    if (N->cnt > NODE_TRIS || N->cnt <= 1) return;
    for (t = 0; t < (int)N->cnt; t++) {
        const Rec *T = &l->r[adj[N->adj + t]];
        const Node *p0 = &l->nd[T->n[0]], *p1 = &l->nd[T->n[2]], *p2 = &l->nd[T->n[4]];
        double ax = (double)p0->x - (double)p1->x, az = (double)p0->z - (double)p1->z;
        double bx = (double)p2->x - (double)p1->x, bz = (double)p2->z - (double)p1->z;
        double ny = az * bx - bz * ax;
        double nz = ax * (p2->h4 - p1->h4) - (p0->h4 - p1->h4) * bx;
        double s = nz * nz + ny * ny;
        double nx = bz * (p0->h4 - p1->h4) - (p2->h4 - p1->h4) * az;
        double len = sqrt(nx * nx + s);
        int lst[4], m, at;
        if (!(len > 0.0 && ny / len >= 0.7)) continue;
        for (at = 0; at < 6; at++) {
            if (T->n[at] == ni) break;
        }
        m = 4;
        switch (at) {
        case 0: lst[0] = T->n[1]; lst[1] = T->n[5]; m = 2; break;
        case 1: lst[0] = T->n[2]; lst[1] = T->n[3]; lst[2] = T->n[5]; lst[3] = T->n[0]; break;
        case 2: lst[0] = T->n[3]; lst[1] = T->n[1]; m = 2; break;
        case 3: lst[0] = T->n[4]; lst[1] = T->n[5]; lst[2] = T->n[1]; lst[3] = T->n[2]; break;
        case 4: lst[0] = T->n[5]; lst[1] = T->n[3]; m = 2; break;
        default: lst[0] = T->n[0]; lst[1] = T->n[1]; lst[2] = T->n[3]; lst[3] = T->n[4]; break;
        }
        for (k = 0; k < m; k++) {
            for (j = 0; j < ne; j++) {
                if (e[j].node == lst[k] && e[j].key == T->ter) break;
            }
            if (j == ne) {
                e[ne].node = lst[k];
                e[ne].prev = e[ne].next = -1;
                ne++;
            }
            e[j].key = T->ter;
            if (e[j].prev < 0 && k != 0) e[j].prev = lst[k - 1];
            if (e[j].next < 0 && k < m - 1) e[j].next = lst[k + 1];
        }
    }
    for (j = 0; j < ne; j++) {
        const Node *a, *b, *c;
        double dx, dh, dz, bx, bh, bz, cx, ch, cz, ux, uy, uz, wx, wy, wz, q, sb, sc, hb, hc, fold;
        if (e[j].next < 0 || e[j].prev < 0) continue;
        a = &l->nd[e[j].node];
        b = &l->nd[e[j].next];
        c = &l->nd[e[j].prev];
        dx = (double)a->x - (double)N->x;
        dh = a->h4 - N->h4;
        dz = (double)a->z - (double)N->z;
        bx = (double)b->x - (double)N->x;
        bh = b->h4 - N->h4;
        bz = (double)b->z - (double)N->z;
        cx = (double)c->x - (double)N->x;
        ch = c->h4 - N->h4;
        cz = (double)c->z - (double)N->z;
        /* u: level, across the line to the neighbour; w: in its vertical plane, square to it, up. */
        ux = dh * 0.0 - dz;
        uz = dx - dh * 0.0;
        uy = dz * 0.0 - dx * 0.0;
        wx = dz * uy - uz * dh;
        wy = uz * dx - dz * ux;
        wz = dh * ux - dx * uy;
        q = uz * uz + uy * uy + ux * ux;
        if (0.0 != q) {
            double r = 1.0 / sqrt(q);
            ux = ux * r;
            uy = uy * r;
            uz = uz * r;
        }
        q = wz * wz + wx * wx + wy * wy;
        if (0.0 != q) {
            double r = 1.0 / sqrt(q);
            wx = wx * r;
            wy = wy * r;
            wz = r * wz;
        }
        sb = ux * bx + (bz * uz + uy * bh);
        sc = ux * cx + (uy * ch + uz * cz);
        hc = cx * wx + cz * wz + ch * wy;
        hb = bx * wx + wz * bz + bh * wy;
        /* One on each side of the plane, strictly. */
        if (!((sb < 0.0 && sc > 0.0) || (sb > 0.0 && sc < 0.0))) continue;
        fold = fold_of(hb / sb, hc / sc);
        if (fold > 0.15) continue;
        sum = (hb + sb / (sb - sc) * (hc - hb)) / wy * (1.0 - fold * 6.666666666666667) * 0.5 + sum;
    }
    if (sum > 0.025) sum = 0.025;
    else if (sum < -0.025) sum = -0.025;
    N->h16 = sum + N->h4;
}

/* The smoothing of a list (sub_552650): every node's height; then a middle's is the mean of that and of the mean of
   its side's two smoothed corners. 0 without memory. */
static int list_smooth(List *l) {
    int *adj = list_adjacency(l), i;
    if (!adj) return 0;
    for (i = 0; i < l->nn; i++) node_smooth(l, adj, i);
    mem_put(l->mem, adj);
    for (i = 0; i < l->n; i++) {
        const int *n = l->r[i].n;
        Node *nd = l->nd;
        nd[n[1]].h4 = (nd[n[0]].h16 + nd[n[2]].h16) * 0.5;
        nd[n[3]].h4 = (nd[n[4]].h16 + nd[n[2]].h16) * 0.5;
        nd[n[5]].h4 = (nd[n[4]].h16 + nd[n[0]].h16) * 0.5;
    }
    for (i = 0; i < l->nn; i++) {
        if (l->nd[i].mid) l->nd[i].h16 = (l->nd[i].h4 + l->nd[i].h16) * 0.5;
    }
    for (i = 0; i < l->n; i++) {
        const int *n = l->r[i].n;
        Node *nd = l->nd;
        int k;
        for (k = 0; k < 3; k++) {
            const Node *a = &nd[n[2 * k]], *b = &nd[n[(2 * k + 2) % 6]];
            Node *m = &nd[n[2 * k + 1]];
            m->x = (float)(((double)a->x + (double)b->x) * 0.5);
            m->h4 = (a->h4 + b->h4) * 0.5;
            m->z = (float)(0.5 * ((double)a->z + (double)b->z));
        }
    }
    return 1;
}

/* ---------- the surface of a triangle (sub_554420) ---------- */

/* Gauss-Jordan as the game does it (sub_60CD10): no choice of pivot, a row is swapped in only for a pivot that is
   exactly 0; the row is scaled by the pivot's inverse; a zero term is passed over. rows of n + 1 terms. */
static int solve(double m[6][7], int n) {
    int k, j, i;
    for (k = 0; k < n; k++) {
        if (m[k][k] == 0.0) {
            for (j = k + 1; j < n; j++) {
                if (m[j][k] != 0.0) break;
            }
            if (j == n) return -1;
            for (i = k; i <= n; i++) {
                double t = m[k][i];
                m[k][i] = m[j][i];
                m[j][i] = t;
            }
        }
        if (m[k][k] != 1.0) {
            double s = 1.0 / m[k][k];
            for (i = k + 1; i <= n; i++) m[k][i] = m[k][i] * s;
        }
        for (j = 0; j < n; j++) {
            if (j != k && m[j][k] != 0.0) {
                double f = -m[j][k];
                for (i = k + 1; i <= n; i++) {
                    if (m[k][i] != 0.0) m[j][i] = m[k][i] * f + m[j][i];
                }
            }
        }
    }
    return 0;
}

/* The surface's height at (x, z), in the game's order (sub_5533A0). */
static inline double poly_h(const double *c, double x, double z) {
    return x * (c[2] * z + c[0] * x + c[3]) + z * (c[1] * z + c[4]) + c[5];
}

/* A side of a triangle from corner (ax, az) to corner (bx, bz), the game's terms (sub_554420): A = az - bz,
   B = bx - ax, C = B' az + ax A, B' the difference in double, each rounded to float; cd is C before its rounding. The
   build and every query work them out here, so that they are the same floats (hat.h: they are not kept). */
static inline void side_terms(float ax, float az, float bx, float bz, float *A, float *B, float *C, double *cd) {
    double bd = (double)bx - (double)ax;
    *A = (float)((double)az - (double)bz);
    *B = (float)bd;
    *cd = bd * (double)az + (double)ax * (double)*A;
    *C = (float)*cd;
}

/* The second degree surface through the three corners and the three middles (the plane of the corners when it misses
   one of the six by more than 1 mm), and the three sides (turn: bit k when side k is turned so that the third corner is
   inside). 0, or -1 for a triangle without area in (x, z). */
static int poly_fit(double c[6], uint8_t *turn, const Node *n0, const Node *m01, const Node *n1, const Node *m12, const Node *n2,
                    const Node *m20, int plane) {
    const Node *cn[3] = {n0, n1, n2}, *md[3] = {m01, m12, m20};
    double m[6][7], mx[3], mz[3];
    float e[9];
    int k;
    *turn = 0;
    for (k = 0; k < 3; k++) {
        const Node *a = cn[k], *b = cn[(k + 1) % 3], *o = cn[(k + 2) % 3];
        float A, B, C;
        double cd;
        side_terms(a->x, a->z, b->x, b->z, &A, &B, &C, &cd);
        if ((double)o->z * (double)B + (double)A * (double)o->x < cd) {
            A = -A;
            B = -B;
            C = -C;
            *turn |= (uint8_t)(1u << k);
        }
        e[3 * k] = A;
        e[3 * k + 1] = B;
        e[3 * k + 2] = C;
    }
    if (0.0 != e[0]) {
        if (-1.0 / (double)e[0] * (double)e[3] * (double)e[1] + (double)e[4] == 0.0) return -1;
    } else {
        if (0.0 == e[3]) return -1;
        if (-1.0 / (double)e[3] * (double)e[0] * (double)e[4] + (double)e[1] == 0.0) return -1;
    }
    if (plane) goto flat;
    mx[0] = ((double)n1->x + (double)n0->x) * 0.5;
    mz[0] = ((double)n1->z + (double)n0->z) * 0.5;
    mx[1] = ((double)n2->x + (double)n1->x) * 0.5;
    mz[1] = ((double)n2->z + (double)n1->z) * 0.5;
    mx[2] = ((double)n0->x + (double)n2->x) * 0.5;
    mz[2] = 0.5 * ((double)n0->z + (double)n2->z);
    for (k = 0; k < 3; k++) {
        double x = cn[k]->x, z = cn[k]->z;
        m[k][0] = x * x;
        m[k][1] = z * z;
        m[k][2] = z * x;
        m[k][3] = x;
        m[k][4] = z;
        m[k][5] = 1.0;
        m[k][6] = cn[k]->h16;
        m[3 + k][0] = mx[k] * mx[k];
        m[3 + k][1] = mz[k] * mz[k];
        m[3 + k][2] = mz[k] * mx[k];
        m[3 + k][3] = mx[k];
        m[3 + k][4] = mz[k];
        m[3 + k][5] = 1.0;
        m[3 + k][6] = md[k]->h16;
    }
    solve(m, 6);
    for (k = 0; k < 6; k++) c[k] = m[k][6];
    for (k = 0; k < 3; k++) {
        if (fabs(poly_h(c, (double)cn[k]->x, (double)cn[k]->z) - cn[k]->h16) > 0.001 || fabs(poly_h(c, mx[k], mz[k]) - md[k]->h16) > 0.001) break;
    }
    if (k < 3) {
    flat:
        for (k = 0; k < 3; k++) {
            m[k][0] = cn[k]->x;
            m[k][1] = cn[k]->z;
            m[k][2] = 1.0;
            m[k][3] = cn[k]->h16;
        }
        if (solve(m, 3) != 0) return -1;
        c[0] = c[1] = c[2] = 0.0;
        c[3] = m[0][3];
        c[4] = m[1][3];
        c[5] = m[2][3];
        return 1;
    }
    return 0;
}

/* ---------- the filter (sub_555990, sub_555720) ---------- */

/* Two surfaces agree at a node (sub_553E80): within half a millimetre. */
static int poly_agree(const double *p, const double *q, const Node *n) {
    double x = n->x, z = n->z;
    return fabs(z * (p[1] * z + p[4]) + x * (p[2] * z + p[0] * x + p[3]) + p[5] - (z * (q[1] * z + q[4]) + x * (q[2] * z + q[0] * x + q[3]) + q[5])) <
           0.0005;
}

/* The six nodes of the triangle the four pieces g[0..3] were cut from (sub_553D60). */
static void whole_nodes(const Rec *g, int n[6]) {
    n[0] = g[0].n[0];
    n[1] = g[0].n[2];
    n[2] = g[1].n[2];
    n[3] = g[1].n[4];
    n[4] = g[2].n[4];
    n[5] = g[2].n[0];
}

/* The six nodes of one of the two halves of that triangle, cut from the middle of side `side` (1 to 3) to the corner
   opposite (sub_553DA0). */
static void half_nodes(const Rec *g, int side, int second, int n[6]) {
    int r = side - 1, a = side % 3, b = (side + 1) % 3;
    if (second) {
        n[0] = g[a].n[2 * r];
        n[1] = g[a].n[2 * r + 1];
        n[2] = g[a].n[2 * a];
        n[3] = g[b].n[2 * a];
        n[4] = g[b].n[2 * b];
        n[5] = g[b].n[2 * r + 1];
    } else {
        n[0] = g[r].n[2 * r];
        n[1] = g[r].n[2 * r + 1];
        n[2] = g[r].n[2 * a];
        n[3] = g[b].n[2 * r + 1];
        n[4] = g[b].n[2 * b];
        n[5] = g[b].n[2 * r];
    }
}

static int fit_nodes(const List *l, const int n[6], double c[6]) {
    uint8_t turn;
    const Node *nd = l->nd;
    return poly_fit(c, &turn, &nd[n[0]], &nd[n[1]], &nd[n[2]], &nd[n[3]], &nd[n[4]], &nd[n[5]], 0);
}

/* What becomes of the four pieces of a triangle (sub_555720): 4, the triangle whole again (its surface agrees with
   the pieces' at the quarters of its sides and inside); 1 to 3, two halves, when only that side is bent; 0, the four
   pieces. p: the four pieces' surfaces. q: the last surface fitted (the game's own buffer: a fit that fails leaves the
   one before). */
static int group_kind(const List *l, const Rec *g, double p[4][6], double q[6]) {
    int bent[3] = {0, 0, 0}, nb = 0, k, s, n[6];
    const Node *nd = l->nd;
    whole_nodes(g, n);
    fit_nodes(l, n, q);
    for (k = 0; k < 3; k++) {
        for (s = k; s < k + 2; s++) {
            int i = s != 3 ? s : 0;
            if (!poly_agree(p[i], q, &nd[g[i].n[2 * k + 1]])) {
                nb++;
                bent[k] = 1;
                break;
            }
        }
    }
    if (nb > 1) return 0;
    if (nb == 0) {
        for (k = 0; k < 3; k++) {
            int nx = k == 2 ? 0 : k + 1;
            if (!poly_agree(p[k], q, &nd[g[k].n[2 * nx + 1]])) break;
        }
        if (k == 3) return 4;
        bent[0] = bent[1] = bent[2] = 1;
    }
    for (k = 0; k < 3; k++) {
        int a = (k + 1) % 3, b = (k + 2) % 3;
        if (!bent[k]) continue;
        half_nodes(g, k + 1, 0, n);
        fit_nodes(l, n, q);
        if (!poly_agree(p[k], q, &nd[g[k].n[2 * a + 1]])) continue;
        half_nodes(g, k + 1, 1, n);
        fit_nodes(l, n, q);
        if (!poly_agree(p[a], q, &nd[g[a].n[2 * b + 1]])) continue;
        return k + 1;
    }
    return 0;
}

/* A triangle of the final list, as the cut list gives it: its corners (their heights become its own), the heights of
   the middles of its sides. Kept aside until the cut list is gone (the build's peak). */
typedef struct Fin {
    Pt p[3];
    double m[3];
    uint8_t ter, pit;
} Fin;

static void fin_set(Fin *f, const List *s, const int n[6], const Rec *from) {
    const Node *nd = s->nd;
    f->p[0] = node_pt(&nd[n[0]]);
    f->p[1] = node_pt(&nd[n[2]]);
    f->p[2] = node_pt(&nd[n[4]]);
    f->m[0] = nd[n[1]].h16;
    f->m[1] = nd[n[3]].h16;
    f->m[2] = nd[n[5]].h16;
    f->ter = from->ter;
    f->pit = from->pit;
}

/* ---------- triangles over one another (sub_552730, sub_552560) ---------- */

/* A triangle's sides, each moved 1 mm inwards (sub_551BC0). */
static void shrunk_sides(const List *l, const Rec *t, double s[9]) {
    int i;
    for (i = 0; i < 3; i++) {
        const Node *a = &l->nd[t->n[2 * i]], *b = &l->nd[t->n[2 * ((i + 1) % 3)]], *o = &l->nd[t->n[2 * ((i + 2) % 3)]];
        double A = (double)a->z - (double)b->z, B = (double)b->x - (double)a->x;
        double C = B * (double)a->z + (double)a->x * A;
        if ((double)o->z * B + (double)o->x * A < C) {
            A = -A;
            B = -B;
            C = -C;
        }
        s[3 * i] = A;
        s[3 * i + 1] = B;
        s[3 * i + 2] = sqrt(B * B + A * A) * 0.001 + C;
    }
}

static int inside_shrunk(const double s[9], const Node *p) {
    int i;
    for (i = 0; i < 3; i++) {
        if (!((double)p->x * s[3 * i] + (double)p->z * s[3 * i + 1] > s[3 * i + 2])) return 0;
    }
    return 1;
}

/* Two sides cross away from their ends (sub_552390): more than 1 mm from each end of both. */
static int sides_cross(const List *l, int i1, int i2, int i3, int i4) {
    const Node *p1 = &l->nd[i1], *p2 = &l->nd[i2], *p3 = &l->nd[i3], *p4 = &l->nd[i4];
    double x1, z1, dx, dz, x3, dz2, inv, dx2, k, den, t, u, len, len2;
    if (i1 == i3 || i1 == i4) return 0;
    if (i2 == i3 && i2 == i4) return 0;
    if (p1->x == p2->x) {
        const Node *sw;
        if (p3->x == p4->x) return 0;
        sw = p1;
        p1 = p3;
        p3 = sw;
        sw = p2;
        p2 = p4;
        p4 = sw;
    }
    x1 = p1->x;
    dx = (double)p2->x - x1;
    z1 = p1->z;
    dz = (double)p2->z - z1;
    x3 = p3->x;
    dz2 = (double)p4->z - (double)p3->z;
    inv = 1.0 / dx;
    dx2 = (double)p4->x - x3;
    k = -(dz * inv);
    den = k * dx2 + dz2;
    if (0.0 == den) return 0;
    t = (z1 + k * x1 - ((double)p3->z + k * x3)) / den;
    if (t <= 0.0 || !(t < 1.0)) return 0;
    u = ((double)p3->x + t * dx2 - x1) * inv;
    if (u <= 0.0 || u >= 1.0) return 0;
    len = sqrt(dz * dz + dx * dx);
    if (u * len <= 0.001 || u * len >= len - 0.001) return 0;
    len2 = sqrt(dx2 * dx2 + dz2 * dz2);
    return t * len2 > 0.001 && t * len2 < len2 - 0.001;
}

/* Triangle a lies over triangle b (sub_552560): a corner of one strictly inside the other shrunk by 1 mm, or sides
   that cross. The game compares each side of a with the side of b of the same rank only. */
static int tris_overlap(const List *l, const Rec *a, const Rec *b) {
    double s[9];
    int k;
    shrunk_sides(l, a, s);
    for (k = 0; k < 3; k++) {
        if (inside_shrunk(s, &l->nd[b->n[2 * k]])) return 1;
    }
    shrunk_sides(l, b, s);
    for (k = 0; k < 3; k++) {
        if (inside_shrunk(s, &l->nd[a->n[2 * k]])) return 1;
    }
    for (k = 0; k < 3; k++) {
        int nx = k == 2 ? 0 : k + 1;
        if (sides_cross(l, a->n[2 * k], a->n[2 * nx], b->n[2 * k], b->n[2 * nx])) return 1;
    }
    return 0;
}

typedef struct Box {
    float x0, x1, z0, z1;
    int tri;
} Box;

static int box_cmp(const void *a, const void *b) {
    const Box *p = a, *q = b;
    if (q->x0 < p->x0) return 1;
    if (q->x0 > p->x0) return -1;
    return p->tri < q->tri ? -1 : p->tri > q->tri;
}

static void rec_box(const List *l, const Rec *r, Box *b) {
    const Node *a = &l->nd[r->n[0]], *c = &l->nd[r->n[2]], *d = &l->nd[r->n[4]];
    b->x0 = a->x < c->x ? (a->x < d->x ? a->x : d->x) : (c->x < d->x ? c->x : d->x);
    b->x1 = a->x > c->x ? (a->x > d->x ? a->x : d->x) : (c->x > d->x ? c->x : d->x);
    b->z0 = a->z < c->z ? (a->z < d->z ? a->z : d->z) : (c->z < d->z ? c->z : d->z);
    b->z1 = a->z > c->z ? (a->z > d->z ? a->z : d->z) : (c->z > d->z ? c->z : d->z);
}

/* The flag of every triangle of the final list (sub_552730). 0 without memory. */
static int list_flags(List *l) {
    Box *bx = mem_get(l->mem, (size_t)(l->n + 1) * sizeof(Box));
    int i, j;
    if (!bx) return 0;
    for (i = 0; i < l->n; i++) {
        l->r[i].flag = 0;
        rec_box(l, &l->r[i], &bx[i]);
        bx[i].tri = i;
    }
    qsort(bx, (size_t)l->n, sizeof(Box), box_cmp);
    for (i = 0; i < l->n; i++) {
        for (j = i + 1; j < l->n; j++) {
            if (bx[i].x1 < bx[j].x0) break;
            if (bx[j].z0 < bx[i].z1 && bx[j].z1 > bx[i].z0 && tris_overlap(l, &l->r[bx[i].tri], &l->r[bx[j].tri])) {
                l->r[bx[i].tri].flag = 1;
                l->r[bx[j].tri].flag = 1;
            }
        }
    }
    mem_put(l->mem, bx);
    return 1;
}

/* ---------- the build ---------- */

#define HAT_CELL 8.0f

/* Port: the box a cell's search rejects a triangle on (x0, x1, z0, z1), its corners' wider by more than anything the
   sides' rounding lets in. The build and the queries work it out here from the corners: the same floats. */
static inline void tri_box(const float *a, const float *c, const float *d, float out[4]) {
    float x0 = a[0] < c[0] ? (a[0] < d[0] ? a[0] : d[0]) : (c[0] < d[0] ? c[0] : d[0]);
    float x1 = a[0] > c[0] ? (a[0] > d[0] ? a[0] : d[0]) : (c[0] > d[0] ? c[0] : d[0]);
    float z0 = a[1] < c[1] ? (a[1] < d[1] ? a[1] : d[1]) : (c[1] < d[1] ? c[1] : d[1]);
    float z1 = a[1] > c[1] ? (a[1] > d[1] ? a[1] : d[1]) : (c[1] > d[1] ? c[1] : d[1]);
    float span, far_, m;
    far_ = fabsf(x0) > fabsf(x1) ? fabsf(x0) : fabsf(x1);
    if (fabsf(z0) > far_) far_ = fabsf(z0);
    if (fabsf(z1) > far_) far_ = fabsf(z1);
    span = x1 - x0 > z1 - z0 ? x1 - x0 : z1 - z0;
    m = 1e-3f * span + 1e-6f * far_ + 1e-3f;
    out[0] = x0 - m;
    out[1] = x1 + m;
    out[2] = z0 - m;
    out[3] = z1 + m;
}

/* A cell's corner (cx, cz), as the build and the queries take it. */
static inline float cell_x0(const Hat *hat, int cx) {
    return hat->x0 + (float)cx * hat->cell;
}

static inline float cell_z0(const Hat *hat, int cz) {
    return hat->z0 + (float)cz * hat->cell;
}

/* A place in a cell from its corner c0, in 1/65535 of the cell (scale = 65535 / cell), held to the cell. It never
   decreases as v grows: the cell's box of a triangle (its x0 and x1, z0 and z1 taken so) keeps every point of the cell
   that the float box keeps, so it only spares the look at the corners of the triangles it leaves out. */
static inline uint16_t cell_q(float v, float c0, float scale) {
    float q = (v - c0) * scale;
    if (!(q > 0.0f)) return 0;
    if (q >= 65535.0f) return 65535;
    return (uint16_t)q;
}

static int hat_cells(Hat *hat, Mem *mem, const float *box) {
    float x0 = 1e30f, z0 = 1e30f, x1 = -1e30f, z1 = -1e30f;
    int i, pass, *fill, cells;
    for (i = 0; i < hat->count; i++) {
        const float *b = box + (size_t)i * 4;
        if (b[0] < x0) x0 = b[0];
        if (b[1] > x1) x1 = b[1];
        if (b[2] < z0) z0 = b[2];
        if (b[3] > z1) z1 = b[3];
    }
    hat->cell = HAT_CELL;
    hat->x0 = x0;
    hat->z0 = z0;
    hat->w = (int)((x1 - x0) / HAT_CELL) + 1;
    hat->h = (int)((z1 - z0) / HAT_CELL) + 1;
    /* A scene wider than the table: larger cells. */
    while (hat->w > 2048 || hat->h > 2048) {
        hat->cell *= 2.0f;
        hat->w = (int)((x1 - x0) / hat->cell) + 1;
        hat->h = (int)((z1 - z0) / hat->cell) + 1;
    }
    cells = hat->w * hat->h;
    hat->start = mem_get(mem, ((size_t)cells + 1) * sizeof(int));
    fill = mem_get(mem, ((size_t)cells + 1) * sizeof(int));
    if (!hat->start || !fill) {
        mem_put(mem, fill);
        return 0;
    }
    memset(hat->start, 0, ((size_t)cells + 1) * sizeof(int));
    memset(fill, 0, ((size_t)cells + 1) * sizeof(int));
    for (pass = 0; pass < 2; pass++) {
        float scale = 65535.0f / hat->cell;
        for (i = 0; i < hat->count; i++) {
            const float *b = box + (size_t)i * 4;
            int cx0 = (int)((b[0] - x0) / hat->cell), cx1 = (int)((b[1] - x0) / hat->cell);
            int cz0 = (int)((b[2] - z0) / hat->cell), cz1 = (int)((b[3] - z0) / hat->cell);
            int cx, cz;
            if (cx0 < 0) cx0 = 0;
            if (cz0 < 0) cz0 = 0;
            if (cx1 >= hat->w) cx1 = hat->w - 1;
            if (cz1 >= hat->h) cz1 = hat->h - 1;
            for (cz = cz0; cz <= cz1; cz++) {
                for (cx = cx0; cx <= cx1; cx++) {
                    int c = cz * hat->w + cx;
                    if (pass == 0) {
                        hat->start[c + 1]++;
                    } else {
                        int at = hat->start[c] + fill[c]++;
                        float ox = cell_x0(hat, cx), oz = cell_z0(hat, cz);
                        uint16_t *q = hat->kbox + (size_t)at * 4;
                        hat->items[at] = i;
                        q[0] = cell_q(b[0], ox, scale);
                        q[1] = cell_q(b[1], ox, scale);
                        q[2] = cell_q(b[2], oz, scale);
                        q[3] = cell_q(b[3], oz, scale);
                    }
                }
            }
        }
        if (pass == 0) {
            int c;
            for (c = 0; c < cells; c++) hat->start[c + 1] += hat->start[c];
            hat->items = mem_get(mem, ((size_t)hat->start[cells] + 1) * sizeof(int));
            hat->kbox = mem_get(mem, ((size_t)hat->start[cells] + 1) * 4 * sizeof(uint16_t));
            if (!hat->items || !hat->kbox) {
                mem_put(mem, fill);
                return 0;
            }
        }
    }
    mem_put(mem, fill);
    return 1;
}

void hat_check_free(HatCheck *check) {
    Mem mem;
    memset(&mem, 0, sizeof(mem));
    mem_put(&mem, check);
}

size_t hat_bytes(const Hat *hat) {
    size_t cells = (size_t)hat->w * (size_t)hat->h + 1, items = hat->start ? (size_t)hat->start[cells - 1] : 0;
    if (!hat->tri) return 0;
    return (size_t)hat->count * sizeof(HatTri) + (size_t)hat->vcount * 2 * sizeof(float) + cells * sizeof(int) +
           items * (sizeof(int) + 4 * sizeof(uint16_t));
}

void hat_free(Hat *hat) {
    Mem mem;
    memset(&mem, 0, sizeof(mem));
    mem_put(&mem, hat->tri);
    mem_put(&mem, hat->vxz);
    mem_put(&mem, hat->start);
    mem_put(&mem, hat->items);
    mem_put(&mem, hat->kbox);
    memset(hat, 0, sizeof(*hat));
}

int hat_build(Hat *hat, const HatIn *in, int n, const float *dry, const float *sink, int ter_count, int planes, HatCheck **check,
              HatAlloc alloc) {
    Mem mem;
    List a, s, f;
    uint8_t *kind = 0;
    float *box = 0;
    int *remap = 0;
    Fin *fin = 0;
    HatCheck *chk = 0;
    int i, k, ok = 0, groups, nfin = 0;
    double q[6] = {0, 0, 0, 0, 0, 0};
    memset(&mem, 0, sizeof(mem));
    mem.alloc = alloc;
    memset(&a, 0, sizeof(a));
    memset(&s, 0, sizeof(s));
    memset(&f, 0, sizeof(f));
    a.mem = s.mem = f.mem = &mem;
    memset(hat, 0, sizeof(*hat));
    if (check) *check = 0;
    hat->in_count = n;
    hat->planes_only = planes;
    /* The scene's triangles (sub_5569B0): those whose material has a terrain block with a Dry that is not 0, and
       whose normal (P0 - P1) x (P2 - P1), normed, has a y of 0.001 or more. The normal's function (sub_587C20) gives
       up unless 0 < l2 (its x87 test, fcomp then "test ah, 5" and jp: equal and unordered fail alike): a triangle with
       a vertex that is not a number is left out as a flat one is. Until 1 December 2026 the port left out l2 <= 0 only:
       such a triangle (two NaN corners in a mesh of RallyWorld's BalcondeBizkaia/Goiuriaoiz) went on to the cut of the
       long sides, whose comparisons never end with a NaN, and the load ended in a stack overflow. */
    if (!list_reserve(&a, n, n / 2 + n / 8 + 64, n + n / 2 + n / 8 + 64)) goto done;
    for (i = 0; i < n; i++) {
        const float *p = in[i].p;
        double ax = (double)p[0] - (double)p[3], ay = (double)p[1] - (double)p[4], az = (double)p[2] - (double)p[5];
        double by = (double)p[7] - (double)p[4], bz = (double)p[8] - (double)p[5], bx = (double)p[6] - (double)p[3];
        double nx = bz * ay - by * az, ny = az * bx - bz * ax, nz = ax * by - ay * bx;
        double l2 = nz * nz + ny * ny + nx * nx;
        Pt pa, pb, pc;
        if (in[i].ter >= ter_count || dry[in[i].ter] == 0) continue;
        if (!(l2 > 0.0)) continue;
        if ((double)(float)(ny * (1.0 / sqrt(l2))) < 0.001) continue;
        pa.x = p[0];
        pa.h = p[1];
        pa.z = p[2];
        pb.x = p[3];
        pb.h = p[4];
        pb.z = p[5];
        pc.x = p[6];
        pc.h = p[7];
        pc.z = p[8];
        hat->used++;
        if (!list_add_cut(&a, &pa, &pb, &pc, in[i].ter, in[i].pit, &hat->cut)) goto done;
    }
    if (a.n == 0) {
        /* The game then makes one triangle of a centimetre at the origin. */
        Pt pa = {0.0, 0.0f, 0.0f}, pb = {0.0, 0.01f, 0.0f}, pc = {0.0, 0.0f, 0.01f};
        if (!list_add(&a, &pa, &pb, &pc, 0, 0, 0)) goto done;
    }
    list_seal(&a);
    if (planes) {
        /* The port's fallback (hat.h): the scene's triangles as they are, each one its plane. */
        f = a;
        memset(&a, 0, sizeof(a));
        a.mem = &mem;
        hat->kept1 = f.n;
    } else {
        /* The first smoothing, then every triangle cut in four at the middles of its sides (sub_555990). */
        if (!list_smooth(&a)) goto done;
        if (!list_reserve(&s, 4 * a.n, a.nn + a.nn / 16 + 64, 6 * a.n + a.n / 2 + 64)) goto done;
        for (i = 0; i < a.n; i++) {
            const Rec *r = &a.r[i];
            Pt p[6];
            for (k = 0; k < 6; k++) p[k] = node_pt(&a.nd[r->n[k]]);
            if (!list_add(&s, &p[0], &p[1], &p[5], r->ter, r->pit, 0) || !list_add(&s, &p[1], &p[2], &p[3], r->ter, r->pit, 0) ||
                !list_add(&s, &p[5], &p[3], &p[4], r->ter, r->pit, 0) || !list_add(&s, &p[3], &p[5], &p[1], r->ter, r->pit, 0)) {
                goto done;
            }
        }
        groups = a.n;
        list_free(&a);
        list_seal(&s);
        if (!list_smooth(&s)) goto done;
        kind = mem_get(&mem, (size_t)groups + 1);
        if (!kind) goto done;
        for (i = 0; i < groups; i++) {
            const Rec *g = &s.r[4 * i];
            double p[4][6];
            for (k = 0; k < 4; k++) {
                if (fit_nodes(&s, g[k].n, p[k]) < 0) break;
            }
            kind[i] = k < 4 ? 4 : (uint8_t)group_kind(&s, g, p, q);
            nfin += kind[i] == 0 ? 4 : kind[i] == 4 ? 1 : 2;
        }
        /* Where pieces go back together, the heights at the quarters of the whole triangle's sides are its surface's,
           but for the side that stays bent. */
        for (i = 0; i < groups; i++) {
            const Rec *g = &s.r[4 * i];
            int nn[6];
            Node *nd = s.nd;
            if (!kind[i]) continue;
            whole_nodes(g, nn);
            fit_nodes(&s, nn, q);
            if (kind[i] != 1) {
                nd[g[0].n[1]].h16 = poly_h(q, (double)nd[g[0].n[1]].x, (double)nd[g[0].n[1]].z);
                nd[g[1].n[1]].h16 = poly_h(q, (double)nd[g[1].n[1]].x, (double)nd[g[1].n[1]].z);
            }
            if (kind[i] != 2) {
                nd[g[1].n[3]].h16 = poly_h(q, (double)nd[g[1].n[3]].x, (double)nd[g[1].n[3]].z);
                nd[g[2].n[3]].h16 = poly_h(q, (double)nd[g[2].n[3]].x, (double)nd[g[2].n[3]].z);
            }
            if (kind[i] != 3) {
                nd[g[2].n[5]].h16 = poly_h(q, (double)nd[g[2].n[5]].x, (double)nd[g[2].n[5]].z);
                nd[g[0].n[5]].h16 = poly_h(q, (double)nd[g[0].n[5]].x, (double)nd[g[0].n[5]].z);
            }
        }
        /* The final list's triangles, set aside while the cut list goes. */
        fin = mem_get(&mem, (size_t)(nfin + 1) * sizeof(Fin));
        if (!fin) goto done;
        nfin = 0;
        for (i = 0; i < groups; i++) {
            const Rec *g = &s.r[4 * i];
            int nn[6];
            switch (kind[i]) {
            case 0:
                hat->kept4++;
                for (k = 0; k < 4; k++) fin_set(&fin[nfin++], &s, g[k].n, g);
                break;
            case 1:
            case 2:
            case 3:
                hat->kept2++;
                for (k = 0; k < 2; k++) {
                    half_nodes(g, kind[i], k, nn);
                    fin_set(&fin[nfin++], &s, nn, g);
                }
                break;
            default:
                hat->kept1++;
                whole_nodes(g, nn);
                fin_set(&fin[nfin++], &s, nn, g);
                break;
            }
        }
        mem_put(&mem, kind);
        kind = 0;
        list_free(&s);
        if (!list_reserve(&f, nfin, nfin / 2 + nfin / 8 + 64, nfin + nfin / 2 + nfin / 8 + 64)) goto done;
        for (i = 0; i < nfin; i++) {
            if (!list_add(&f, &fin[i].p[0], &fin[i].p[1], &fin[i].p[2], fin[i].ter, fin[i].pit, fin[i].m)) goto done;
        }
        mem_put(&mem, fin);
        fin = 0;
        list_seal(&f);
    }
    /* A triangle with two corners at the same (x, z) goes: the last one takes its place, and is not looked at
       (sub_551CF0). */
    for (i = 0; i < f.n; i++) {
        const Node *p0 = &f.nd[f.r[i].n[0]], *p1 = &f.nd[f.r[i].n[2]], *p2 = &f.nd[f.r[i].n[4]];
        if ((p1->x == p0->x && p1->z == p0->z) || (p2->x == p1->x && p2->z == p1->z) || (p0->x == p2->x && p0->z == p2->z)) {
            f.r[i] = f.r[f.n - 1];
            f.n--;
            hat->removed++;
        }
    }
    if (!list_flags(&f)) goto done;
    /* The corners, each node once, in the order the triangles first name them (hat.h: the sides and the boxes are
       worked out from them). */
    remap = mem_get(&mem, (size_t)(f.nn + 1) * sizeof(int));
    if (!remap) goto done;
    for (i = 0; i < f.nn; i++) remap[i] = -1;
    for (i = 0; i < f.n; i++) {
        for (k = 0; k < 3; k++) {
            int c = f.r[i].n[2 * k];
            if (remap[c] < 0) remap[c] = hat->vcount++;
        }
    }
    hat->vxz = mem_get(&mem, ((size_t)hat->vcount + 1) * 2 * sizeof(float));
    if (!hat->vxz) goto done;
    for (i = 0; i < f.nn; i++) {
        if (remap[i] < 0) continue;
        hat->vxz[2 * remap[i]] = f.nd[i].x;
        hat->vxz[2 * remap[i] + 1] = f.nd[i].z;
    }
    /* The surfaces, lowered by the material's Sink (sub_554420 as the tree's leaves call it). */
    hat->tri = mem_get(&mem, (size_t)(f.n + 1) * sizeof(HatTri));
    box = mem_get(&mem, (size_t)(f.n + 1) * 4 * sizeof(float));
    if (check) chk = mem_get(&mem, (size_t)(f.n + 1) * sizeof(HatCheck));
    if (!hat->tri || !box || (check && !chk)) goto done;
    memset(hat->tri, 0, (size_t)(f.n + 1) * sizeof(HatTri)); /* the bytes between the fields too: hat_write */
    for (i = 0; i < f.n; i++) {
        const Rec *r = &f.r[i];
        HatTri *t = &hat->tri[hat->count];
        const Node *nd = f.nd;
        int fit = poly_fit(t->c, &t->turn, &nd[r->n[0]], &nd[r->n[1]], &nd[r->n[2]], &nd[r->n[3]], &nd[r->n[4]], &nd[r->n[5]], planes);
        if (fit < 0) {
            /* No area in (x, z): no point is inside it. */
            hat->failed++;
            continue;
        }
        hat->planes += fit;
        t->c[5] = t->c[5] - (double)sink[r->ter < ter_count ? r->ter : 0];
        t->ter = r->ter;
        t->pit = r->pit;
        t->flag = r->flag;
        for (k = 0; k < 3; k++) t->v[k] = remap[r->n[2 * k]];
        hat->flagged += r->flag;
        /* Port: the box the cells reject on, wider than anything the sides' rounding lets in. */
        tri_box(hat->vxz + 2 * t->v[0], hat->vxz + 2 * t->v[1], hat->vxz + 2 * t->v[2], box + (size_t)hat->count * 4);
        if (chk) {
            HatCheck *c = &chk[hat->count];
            for (k = 0; k < 3; k++) {
                c->x[k] = nd[r->n[2 * k]].x;
                c->z[k] = nd[r->n[2 * k]].z;
                c->h[k] = nd[r->n[2 * k]].h16;
                c->m[k] = nd[r->n[2 * k + 1]].h16;
            }
        }
        hat->count++;
    }
    mem_put(&mem, remap);
    remap = 0;
    list_free(&f);
    if (!hat_cells(hat, &mem, box)) goto done;
    ok = 1;
done:
    mem_put(&mem, kind);
    mem_put(&mem, box);
    mem_put(&mem, remap);
    mem_put(&mem, fin);
    list_free(&a);
    list_free(&s);
    list_free(&f);
    hat->peak_kib = (unsigned)(mem.peak / 1024u);
    if (!ok) {
        mem_put(&mem, chk);
        mem_put(&mem, hat->tri);
        mem_put(&mem, hat->vxz);
        mem_put(&mem, hat->start);
        mem_put(&mem, hat->items);
        mem_put(&mem, hat->kbox);
        hat->tri = 0;
        hat->vxz = 0;
        hat->vcount = 0;
        hat->start = hat->items = 0;
        hat->kbox = 0;
        hat->count = 0;
        return 0;
    }
    if (check) *check = chk;
    return 1;
}

/* ---------- the ground kept in a file (the port's cache; the game keeps its own in UserData/LOG/HAT) ---------- */

typedef struct HatFile {
    uint32_t tri_size, count, w, h, items, planes_only, vcount;
    float x0, z0, cell;
    uint32_t stats[10];
} HatFile;

static uint32_t sum_bytes(uint32_t h, const void *p, size_t n) {
    const uint8_t *b = p;
    size_t i;
    for (i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
    return h;
}

int hat_write(const Hat *hat, HatIo out, void *ctx) {
    HatFile f;
    uint32_t sum = 2166136261u;
    size_t cells = (size_t)hat->w * (size_t)hat->h + 1, items, vb = (size_t)hat->vcount * 2 * sizeof(float);
    if (!hat->tri || !hat->start || !hat->vxz) return 0;
    items = (size_t)hat->start[cells - 1];
    memset(&f, 0, sizeof(f));
    f.tri_size = (uint32_t)sizeof(HatTri);
    f.count = (uint32_t)hat->count;
    f.w = (uint32_t)hat->w;
    f.h = (uint32_t)hat->h;
    f.items = (uint32_t)items;
    f.planes_only = (uint32_t)hat->planes_only;
    f.vcount = (uint32_t)hat->vcount;
    f.x0 = hat->x0;
    f.z0 = hat->z0;
    f.cell = hat->cell;
    f.stats[0] = (uint32_t)hat->in_count;
    f.stats[1] = (uint32_t)hat->used;
    f.stats[2] = (uint32_t)hat->cut;
    f.stats[3] = (uint32_t)hat->kept4;
    f.stats[4] = (uint32_t)hat->kept2;
    f.stats[5] = (uint32_t)hat->kept1;
    f.stats[6] = (uint32_t)hat->removed;
    f.stats[7] = (uint32_t)hat->flagged;
    f.stats[8] = (uint32_t)hat->planes;
    f.stats[9] = (uint32_t)hat->failed;
    sum = sum_bytes(sum, &f, sizeof(f));
    sum = sum_bytes(sum, hat->tri, (size_t)hat->count * sizeof(HatTri));
    sum = sum_bytes(sum, hat->vxz, vb);
    sum = sum_bytes(sum, hat->start, cells * sizeof(int));
    sum = sum_bytes(sum, hat->items, items * sizeof(int));
    sum = sum_bytes(sum, hat->kbox, items * 4 * sizeof(uint16_t));
    return out(ctx, &f, sizeof(f)) && out(ctx, hat->tri, (size_t)hat->count * sizeof(HatTri)) && out(ctx, hat->vxz, vb) &&
           out(ctx, hat->start, cells * sizeof(int)) && out(ctx, hat->items, items * sizeof(int)) &&
           out(ctx, hat->kbox, items * 4 * sizeof(uint16_t)) && out(ctx, &sum, sizeof(sum));
}

int hat_read(Hat *hat, HatIo in, void *ctx, HatAlloc alloc) {
    Mem mem;
    HatFile f;
    uint32_t sum = 2166136261u, want = 0;
    size_t cells, items, vb;
    memset(&mem, 0, sizeof(mem));
    mem.alloc = alloc;
    memset(hat, 0, sizeof(*hat));
    if (!in(ctx, &f, sizeof(f)) || f.tri_size != sizeof(HatTri) || f.count == 0 || f.count > 0x1000000u || f.w == 0 || f.h == 0 ||
        f.w > 2048u || f.h > 2048u || f.items > 0x8000000u || f.vcount == 0 || f.vcount > 0x3000000u) {
        return 0;
    }
    cells = (size_t)f.w * f.h + 1;
    items = f.items;
    vb = (size_t)f.vcount * 2 * sizeof(float);
    hat->tri = mem_get(&mem, ((size_t)f.count + 1) * sizeof(HatTri));
    hat->vxz = mem_get(&mem, vb + 2 * sizeof(float));
    hat->start = mem_get(&mem, cells * sizeof(int));
    hat->items = mem_get(&mem, (items + 1) * sizeof(int));
    hat->kbox = mem_get(&mem, (items + 1) * 4 * sizeof(uint16_t));
    if (hat->tri && hat->vxz && hat->start && hat->items && hat->kbox && in(ctx, hat->tri, (size_t)f.count * sizeof(HatTri)) &&
        in(ctx, hat->vxz, vb) && in(ctx, hat->start, cells * sizeof(int)) && in(ctx, hat->items, items * sizeof(int)) &&
        in(ctx, hat->kbox, items * 4 * sizeof(uint16_t)) && in(ctx, &want, sizeof(want))) {
        sum = sum_bytes(sum, &f, sizeof(f));
        sum = sum_bytes(sum, hat->tri, (size_t)f.count * sizeof(HatTri));
        sum = sum_bytes(sum, hat->vxz, vb);
        sum = sum_bytes(sum, hat->start, cells * sizeof(int));
        sum = sum_bytes(sum, hat->items, items * sizeof(int));
        sum = sum_bytes(sum, hat->kbox, items * 4 * sizeof(uint16_t));
        if (sum == want && (size_t)hat->start[cells - 1] == items) {
            hat->count = (int)f.count;
            hat->vcount = (int)f.vcount;
            hat->w = (int)f.w;
            hat->h = (int)f.h;
            hat->x0 = f.x0;
            hat->z0 = f.z0;
            hat->cell = f.cell;
            hat->planes_only = (int)f.planes_only;
            hat->in_count = (int)f.stats[0];
            hat->used = (int)f.stats[1];
            hat->cut = (int)f.stats[2];
            hat->kept4 = (int)f.stats[3];
            hat->kept2 = (int)f.stats[4];
            hat->kept1 = (int)f.stats[5];
            hat->removed = (int)f.stats[6];
            hat->flagged = (int)f.stats[7];
            hat->planes = (int)f.stats[8];
            hat->failed = (int)f.stats[9];
            return 1;
        }
    }
    mem_put(&mem, hat->tri);
    mem_put(&mem, hat->vxz);
    mem_put(&mem, hat->start);
    mem_put(&mem, hat->items);
    mem_put(&mem, hat->kbox);
    memset(hat, 0, sizeof(*hat));
    return 0;
}

/* ---------- queries ---------- */

/* One triangle against the query (sub_5533A0): the point inside its three sides (on a side is inside), its surface
   not higher than y + up, and nearer y than the best so far. The sides come from the corners (side_terms), turned as
   the build found them: the floats the build had. */
static inline int tri_try(const Hat *hat, const HatTri *t, double x, double y, double z, double up, double *best, double *h) {
    const float *p[3];
    double hh, dh, cd;
    int k;
    p[0] = hat->vxz + 2 * t->v[0];
    p[1] = hat->vxz + 2 * t->v[1];
    p[2] = hat->vxz + 2 * t->v[2];
    for (k = 0; k < 3; k++) {
        const float *a = p[k], *b = p[k == 2 ? 0 : k + 1];
        float A, B, C;
        side_terms(a[0], a[1], b[0], b[1], &A, &B, &C, &cd);
        if (t->turn & (1u << k)) {
            A = -A;
            B = -B;
            C = -C;
        }
        if ((double)A * x + (double)B * z < (double)C) return 0;
    }
    hh = poly_h(t->c, x, z);
    dh = hh - y;
    if (dh > up) return 0;
    dh = fabs(dh);
    if (!(dh < *best)) return 0;
    *best = dh;
    *h = hh;
    return 1;
}

int hat_query(const Hat *hat, double x, double y, double z, double up, int hint, int keep_flagged, const unsigned char *pit_on, double *h,
              unsigned *tests) {
    double best = (double)1e37f;
    int found = 0, cx, cz, c, k;
    float xf = (float)x, zf = (float)z, scale;
    uint16_t qx, qz;
    const uint16_t *q;
    if (!hat->tri || !hat->start) return 0;
    if (hint > 0 && hint <= hat->count) {
        const HatTri *t = &hat->tri[hint - 1];
        if ((keep_flagged || !t->flag) && !(pit_on && t->pit && !pit_on[t->pit]) && tri_try(hat, t, x, y, z, up, &best, h)) return hint;
    }
    cx = (int)((xf - hat->x0) / hat->cell);
    cz = (int)((zf - hat->z0) / hat->cell);
    if (cx < 0 || cz < 0 || cx >= hat->w || cz >= hat->h) return 0;
    c = cz * hat->w + cx;
    *tests += (unsigned)(hat->start[c + 1] - hat->start[c]);
    /* The cell's boxes in 16 bits keep at least every triangle the float box keeps; the float box, worked out again
       from the corners, then leaves out exactly what it always did. */
    scale = 65535.0f / hat->cell;
    qx = cell_q(xf, cell_x0(hat, cx), scale);
    qz = cell_q(zf, cell_z0(hat, cz), scale);
    q = hat->kbox + (size_t)hat->start[c] * 4;
    for (k = hat->start[c]; k < hat->start[c + 1]; k++, q += 4) {
        const HatTri *t;
        float b[4];
        if (qx < q[0] || qx > q[1] || qz < q[2] || qz > q[3]) continue;
        t = &hat->tri[hat->items[k]];
        if (pit_on && t->pit && !pit_on[t->pit]) continue;
        /* Strictly inside the 16-bit box, the point is inside the float box: cell_q never decreases, so xf < b[0]
           would give qx <= q[0] (and xf > b[1], qx >= q[1]). Only a point on an edge of the 16-bit box needs the float
           box worked out. */
        if (!(qx > q[0] && qx < q[1] && qz > q[2] && qz < q[3])) {
            tri_box(hat->vxz + 2 * t->v[0], hat->vxz + 2 * t->v[1], hat->vxz + 2 * t->v[2], b);
            if (xf < b[0] || xf > b[1] || zf < b[2] || zf > b[3]) continue;
        }
        if (tri_try(hat, t, x, y, z, up, &best, h)) found = hat->items[k] + 1;
    }
    return found;
}

void hat_normal(const HatTri *t, double x, double z, float n[3]) {
    double fx = (float)x, fz = (float)z;
    double gx = fx * t->c[0] * 2.0 + fz * t->c[2] + t->c[3];
    double gz = 2.0 * (fz * t->c[1]) + fx * t->c[2] + t->c[4];
    double r = 1.0 / sqrt(gz * gz + gx * gx + 1.0);
    n[0] = (float)-(gx * r);
    n[1] = (float)r;
    n[2] = (float)-(gz * r);
}
