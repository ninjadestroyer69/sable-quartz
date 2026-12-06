/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "objects.h"

#include "prof.h"
#include "replay.h"
#include "settings.h"
#include "track.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "simmath.h" /* last: the C library's transcendental functions are poisoned after it */
#include "simreal.h"
/* The free objects run in the game's world pass at 53 bits (sub_4625A0, sub_558BF0; spec_multicorps 23): their float
   expressions evaluated so on the PC, their functions on the value as evaluated (simeval.h, PORT_AI_FLOAT_EVAL). */
#include "simeval.h"

/* Free objects of the track and the cars' parts (spec_circuits 1.7, 4; spec_collisions_joueur 12, 25; spec_contact 17).
   Behaviour notes only: the game's CollObjects / DynMan / searchgrid code (sub_444640, sub_443930..sub_443CA0,
   sub_4441B0, sub_558680, sub_558370, sub_558BF0, sub_559C50, sub_557A60, sub_557E50, sub_59AC10, sub_445A50 as
   landmarks) was not reproduced. */

#define OBJ_STEP PR(0.0125)        /* the 40 Hz pass in two steps */
#define OBJ_GONE PR(1.0e9)         /* where a taken away object goes */
#define OBJ_FORCE_MAX PR(131072.0) /* ground contact force bound, N */
#define OBJ_G PR(9.81)
#define OBJ_PTS 9               /* contact points: the origin and up to 8 */
#define OBJ_RECS 16             /* an object's pass keeps 16 records (sub_557A30) */
#define GRID_CARS 256           /* car keys of the search grid */

typedef struct ObjDef {
    float mass, inertia[3], spring, damper, mu;
} ObjDef;

static const char *const k_prefix[OBJ_TYPES] = {"CONE", "POST", "SIGN", "WHEEL", "WING", "PART"};
/* Type defaults (spec 4.3): mass, inertia, ground spring, damper and friction. A sign's inertia comes from its mesh box. */
static const ObjDef k_def[OBJ_TYPES] = {
    {2.5f, {0.25f, 0.2f, 0.25f}, 1425.6f, 72.0f, 0.8f},
    {1.2f, {0.5f, 0.1f, 0.5f}, 400.0f, 40.0f, 0.8f},
    {5.0f, {4.0f, 2.0f, 6.0f}, 1024.0f, 44.8f, 0.7f},
    {15.0f, {0.7f, 0.5f, 0.5f}, 5625.0f, 45.0f, 1.0f},
    {10.0f, {1.0f, 0.5f, 1.5f}, 3600.0f, 60.0f, 0.6f},
    {10.0f, {1.0f, 0.5f, 1.5f}, 3600.0f, 60.0f, 0.6f},
};
/* Places the car parts take in front of the track's objects of their type (spec 4.1): 105 cars x 4 wheels, x 2 wings,
   x 12 parts. The replay numbers the track's objects after them. */
static const int k_reserved[OBJ_TYPES] = {0, 0, 0, 420, 210, 1260};

/* What moves, and what an instant replay keeps aside. */
typedef struct ObjState {
    preal pos[3], rot[9], vel[3], avel[3];
    preal mom[3];           /* angular momentum (world): what the steps carry; the spin avel is I_world^-1 mom */
    preal old[3];           /* where the travel segment starts: the centre at the last step's second evaluation */
    preal wp_at[3];         /* where the nearest AIW point was last searched */
    preal f2, a2;           /* the last evaluation's |F|^2 / m and |I^-1 T|^2 (the sleep's third and fourth tests) */
    double hold_end;        /* awake until then (25 s after a hit, or the moment it stopped) */
    double life_end;        /* a car's part: Parts Duration after it came off; 1e30 else */
    double hit_t, last_ev;  /* last hit, last replay event */
    double ev_t;            /* event time kept by a replay scan */
    int awake, gone, wp, used;
    int rp_state;           /* the replay's state (sub_441C90, its +12): 0 moved since its last event, 1 written, 2 launched */
    int tri[OBJ_PTS + 1];   /* the ground probes' triangles of last time (track_ground) */
} ObjState;

typedef struct Obj {
    char name[32];
    int type, number;
    float mass, inertia[3], spring, damper, mu;
    float drag, drag_ang, hold, sleep_rate;
    float radius;           /* the search grid's: its farthest vertex from the origin (sub_589790) */
    float reach;            /* its contact points' (sub_558680: out by the sag) */
    float pts[OBJ_PTS][3];  /* about the origin, 0 the origin itself */
    int npts;
    float wheel_x, wheel_r; /* a wheel's cylinder: half width and radius, the sag in (sub_558370) */
    float *v;               /* the vertices of its first mesh (the cars' vertex test), about the origin */
    int nv;
    float *big;             /* the vertices of its largest mesh (the contact points' sampling) */
    int nbig;
    float *tv;              /* a CollTarget mesh's vertices and triangles (other objects' points meet them; a sign's,
                               the cars' feelers), about the origin; tri in the file's order */
    int ntv;
    int *tri;
    int nt;
    float lo[3], hi[3];     /* the box of its mesh about the origin */
    float pos0[3];
    int car, index;         /* a car's part: its car's key and its place; -1 a track object */
    int shadow;             /* a car's part: a shadow of its own (ObjPartMesh.shadow) */
    int cell[4];            /* its cells when listed: x0, x1, z0, z1 */
    int list;               /* in the grid's lists: 0 none, 1 awake (A), 2 asleep (B) */
    int wake_at;            /* its place in the awake list, -1 */
    unsigned seen;          /* the query that last met it */
    ObjState s;
} Obj;

static Obj *g_obj;
static ObjState *g_saved;
static int g_n, g_cap, g_track_n; /* the table grows with the scene (Targa Florio has more than 1 024); the track's first */
static double g_now;
static int g_record = 1;
static int g_integrated, g_integrated_prev; /* objects integrated at this pass and the last (the sleep test's N) */
static double g_last_pass = -1.0e30;        /* the session's last 40 Hz pass of the objects */
static int g_st_hits, g_st_removed, g_st_unfinite;
static unsigned g_st_us;
/* The poses the drawing reads (objects_publish): the steps move the objects while the main thread may draw (simthread.h). */
typedef struct DrawnPose {
    float pos[3], rot[9];
    int gone;
    int car, type, index, shadow; /* a car's part: what the drawing needs to find its instance */
} DrawnPose;
static DrawnPose *g_drawn;
static int g_drawn_n, g_drawn_cap;

/* ---------- the search grid (spec_collisions_joueur 25; searchgrid.cpp) ----------
   Entries: an object (its id, >= 0) or a car (-2 - its key). The awake list holds the cars and the awake objects in
   the order they joined, a leaver's place taken by the last one. Each of the 8 x 8 cells has a list of awake entries
   (A), made again at each pass in the awake list's order, and one of sleeping objects (B); an entry is in every cell its
   square (centre +- radius) covers. A query meets the cells of its square, x then z, each one's A then B, each entry
   once. (The grid's outside list, met last, never brings an entry the cells did not: not kept.) */
typedef struct Cell {
    int *a, na, ca;
    int *b, nb, cb;
} Cell;
static Cell g_cell[64];
static double g_gx0, g_gsx, g_gz0, g_gsz;
static int *g_wake, g_nwake, g_cwake;
typedef struct GridCar {
    int at;           /* its place in the awake list, -1 out */
    float cg[3], r;   /* objects_car_place */
    unsigned seen;
} GridCar;
static GridCar g_gcar[GRID_CARS];
static unsigned g_query;

/* ---------- small vector helpers ---------- */

static preal dot3(const preal a[3], const preal b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* Copies between the state's reals and the floats of the definitions, the interfaces and the replay. */
static void to_preal(preal *d, const float *s, int n) {
    int k;
    for (k = 0; k < n; k++) d[k] = s[k];
}

static void to_float(float *d, const preal *s, int n) {
    int k;
    for (k = 0; k < n; k++) d[k] = (float)s[k];
}

/* The same for the definitions' geometry (their meshes and points, float as the game keeps them). */
static float dot3f(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void cross3(const preal a[3], const preal b[3], preal out[3]) {
    preal x = a[1] * b[2] - a[2] * b[1], y = a[2] * b[0] - a[0] * b[2], z = a[0] * b[1] - a[1] * b[0];
    out[0] = x;
    out[1] = y;
    out[2] = z;
}

/* rot is column-major: column k is the body's axis k in the world. */
static void to_world(const preal rot[9], const preal v[3], preal out[3]) {
    int k;
    preal x = v[0], y = v[1], z = v[2];
    for (k = 0; k < 3; k++) out[k] = rot[k] * x + rot[3 + k] * y + rot[6 + k] * z;
}

/* A point of the definition's geometry (float) turned by the state's axes. */
static void to_world_g(const preal rot[9], const float v[3], preal out[3]) {
    int k;
    preal x = v[0], y = v[1], z = v[2];
    for (k = 0; k < 3; k++) out[k] = rot[k] * x + rot[3 + k] * y + rot[6 + k] * z;
}

static void to_body(const preal rot[9], const preal v[3], preal out[3]) {
    preal x = dot3(rot, v), y = dot3(rot + 3, v), z = dot3(rot + 6, v);
    out[0] = x;
    out[1] = y;
    out[2] = z;
}

static void identity(preal rot[9]) {
    memset(rot, 0, 9 * sizeof(preal));
    rot[0] = rot[4] = rot[8] = PR(1.0);
}

/* rot turned by the rotation vector w (rad) about world axes: the exact rotation of angle |w| about w, applied to the
   axes (the body's sub_634B20). Nothing makes the axes orthonormal again: the game does not either. */
static void turn(preal rot[9], const preal w[3]) {
    preal a2 = dot3(w, w), a, u[3], c, s, t, out[9];
    int k;
    if (a2 == PR(0.0)) return;
    a = PR_SQRT(a2);
    for (k = 0; k < 3; k++) u[k] = w[k] / a;
    c = PR_COS(a);
    s = PR_SIN(a);
    t = PR(1.0) - c;
    for (k = 0; k < 3; k++) {
        const preal *v = rot + 3 * k;
        preal uv[3], d = dot3(u, v);
        cross3(u, v, uv);
        out[3 * k] = v[0] * c + uv[0] * s + u[0] * d * t;
        out[3 * k + 1] = v[1] * c + uv[1] * s + u[1] * d * t;
        out[3 * k + 2] = v[2] * c + uv[2] * s + u[2] * d * t;
    }
    memcpy(rot, out, sizeof(out));
}

/* The world inverse inertia R diag(1/I) R^T applied to a world vector (sub_622FD0, sub_557620). */
static void inv_inertia(const Obj *o, const preal rot[9], const preal tq[3], preal out[3]) {
    preal b[3];
    int k;
    to_body(rot, tq, b);
    for (k = 0; k < 3; k++) b[k] /= o->inertia[k] > PR(1.0e-4) ? o->inertia[k] : PR(1.0e-4);
    to_world(rot, b, out);
}

/* The world inertia R diag(I) R^T applied to a world vector: the angular momentum of a spin (sub_623100). */
static void world_inertia(const Obj *o, const preal rot[9], const preal w[3], preal out[3]) {
    preal b[3];
    int k;
    to_body(rot, w, b);
    for (k = 0; k < 3; k++) b[k] *= o->inertia[k] > PR(1.0e-4) ? o->inertia[k] : PR(1.0e-4);
    to_world(rot, b, out);
}

/* The spin set (sub_624710): the angular momentum follows from it. */
static void set_spin(Obj *o, const preal w[3]) {
    memcpy(o->s.avel, w, sizeof(o->s.avel));
    world_inertia(o, o->s.rot, w, o->s.mom);
}

/* 1 / effective mass of a body at arm r along n: 1/m + n.((I^-1 (r x n)) x r). */
static preal point_k(preal mass, const float inertia[3], const preal rot[9], const preal r[3], const preal n[3]) {
    preal rn[3], b[3], w[3], q[3];
    int k;
    if (!(mass > 0)) return 0;
    if (!(inertia[0] > 0 && inertia[1] > 0 && inertia[2] > 0)) return PR(1.0) / mass;
    cross3(r, n, rn);
    to_body(rot, rn, b);
    for (k = 0; k < 3; k++) b[k] /= inertia[k];
    to_world(rot, b, w);
    cross3(w, r, q);
    return PR(1.0) / mass + dot3(n, q);
}

/* An object's point velocity at the world point c (v + w x r). */
static void obj_point_vel(const Obj *o, const preal c[3], preal u[3]) {
    preal r[3];
    int k;
    for (k = 0; k < 3; k++) r[k] = c[k] - o->s.pos[k];
    cross3(o->s.avel, r, u);
    for (k = 0; k < 3; k++) u[k] += o->s.vel[k];
}

/* ---------- the grid's lists ---------- */

static int grid_cell(double v, double x0, double s) {
    int c = (int)((v - x0) * s);
    return c < 0 ? 0 : c > 7 ? 7 : c;
}

static void cells_of(const preal c[3], preal r, int out[4]) {
    out[0] = grid_cell((double)c[0] - r, g_gx0, g_gsx);
    out[1] = grid_cell((double)c[0] + r, g_gx0, g_gsx);
    out[2] = grid_cell((double)c[2] - r, g_gz0, g_gsz);
    out[3] = grid_cell((double)c[2] + r, g_gz0, g_gsz);
}

static int list_push(int **arr, int *n, int *cap, int e) {
    if (*n >= *cap) {
        int nc = *cap ? *cap + 8 : 8;
        int *grown = realloc(*arr, (size_t)nc * sizeof(int));
        if (!grown) return 0;
        *arr = grown;
        *cap = nc;
    }
    (*arr)[(*n)++] = e;
    return 1;
}

/* Out of a list: its place taken by the last one (sub_445C40, sub_445CF0). */
static void list_drop(int *arr, int *n, int e) {
    int i;
    for (i = 0; i < *n; i++) {
        if (arr[i] == e) {
            arr[i] = arr[--(*n)];
            return;
        }
    }
}

static void cells_add(int e, const int c[4], int awake) {
    int x, z;
    for (x = c[0]; x <= c[1]; x++) {
        for (z = c[2]; z <= c[3]; z++) {
            Cell *ce = &g_cell[8 * x + z];
            if (awake) list_push(&ce->a, &ce->na, &ce->ca, e);
            else list_push(&ce->b, &ce->nb, &ce->cb, e);
        }
    }
}

static void cells_drop(int e, int awake) {
    int i;
    for (i = 0; i < 64; i++) {
        if (awake) list_drop(g_cell[i].a, &g_cell[i].na, e);
        else list_drop(g_cell[i].b, &g_cell[i].nb, e);
    }
}

static void wake_push(int e) {
    if (list_push(&g_wake, &g_nwake, &g_cwake, e)) {
        if (e >= 0) g_obj[e].wake_at = g_nwake - 1;
        else g_gcar[-2 - e].at = g_nwake - 1;
    }
}

/* Out of the awake list (sub_442240): the last one takes its place. */
static void wake_drop(int e) {
    int at = e >= 0 ? g_obj[e].wake_at : g_gcar[-2 - e].at, last;
    if (at < 0 || at >= g_nwake) return;
    last = g_wake[--g_nwake];
    if (at < g_nwake) {
        g_wake[at] = last;
        if (last >= 0) g_obj[last].wake_at = at;
        else g_gcar[-2 - last].at = at;
    }
    if (e >= 0) g_obj[e].wake_at = -1;
    else g_gcar[-2 - e].at = -1;
}

/* An object into the sleeping lists at its cells (sub_446470). */
static void obj_list_asleep(int id) {
    Obj *o = &g_obj[id];
    cells_of(o->s.pos, o->radius, o->cell);
    cells_add(id, o->cell, 0);
    o->list = 2;
}

/* An object out of the grid's lists and the awake list. */
static void obj_unlist(int id) {
    Obj *o = &g_obj[id];
    if (o->wake_at >= 0) {
        wake_drop(id);
        cells_drop(id, 1);
    } else if (o->list == 2) {
        cells_drop(id, 0);
    }
    o->list = 0;
}

/* Awake (sub_443E00): into the awake list, out of the sleeping lists, into the awake ones at its cells. */
static void obj_list_awake(int id) {
    Obj *o = &g_obj[id];
    if (o->wake_at >= 0) return;
    wake_push(id);
    if (o->list == 2) cells_drop(id, 0);
    cells_of(o->s.pos, o->radius, o->cell);
    cells_add(id, o->cell, 1);
    o->list = 1;
}

/* Asleep (sub_443E30): out of the awake list and every awake list of the cells, into the sleeping ones. */
static void obj_list_sleep(int id) {
    wake_drop(id);
    cells_drop(id, 1);
    obj_list_asleep(id);
}

void objects_car_enter(int key) {
    if (key < 0 || key >= GRID_CARS || g_gcar[key].at >= 0) return;
    wake_push(-2 - key);
}

void objects_car_leave(int key) {
    if (key < 0 || key >= GRID_CARS || g_gcar[key].at < 0) return;
    wake_drop(-2 - key);
    cells_drop(-2 - key, 1);
}

void objects_cars_clear(void) {
    int k;
    for (k = 0; k < GRID_CARS; k++) {
        if (g_gcar[k].at >= 0) objects_car_leave(k);
    }
}

void objects_car_place(int key, const float cg[3], float radius) {
    if (key < 0 || key >= GRID_CARS) return;
    memcpy(g_gcar[key].cg, cg, sizeof(g_gcar[key].cg));
    g_gcar[key].r = radius;
}

/* ---------- loading ---------- */

int objects_type_of(const char *instance) {
    int t;
    if (!instance) return -1;
    for (t = 0; t < OBJ_TYPES; t++) {
        if (strncasecmp(instance, k_prefix[t], strlen(k_prefix[t])) == 0) return t;
    }
    return -1;
}

static void obj_free_mesh(Obj *o) {
    if (o->big != o->v) free(o->big);
    free(o->v);
    free(o->tv);
    free(o->tri);
    o->v = o->big = o->tv = 0;
    o->tri = 0;
    o->nv = o->nbig = o->ntv = o->nt = 0;
}

void objects_clear(void) {
    int i;
    for (i = 0; i < g_n; i++) obj_free_mesh(&g_obj[i]);
    for (i = 0; i < 64; i++) {
        free(g_cell[i].a);
        free(g_cell[i].b);
    }
    memset(g_cell, 0, sizeof(g_cell));
    free(g_wake);
    g_wake = 0;
    g_nwake = g_cwake = 0;
    for (i = 0; i < GRID_CARS; i++) g_gcar[i].at = -1;
    free(g_obj);
    free(g_saved);
    free(g_drawn);
    g_drawn = 0;
    g_drawn_n = g_drawn_cap = 0;
    g_obj = 0;
    g_cap = 0;
    g_saved = 0;
    g_n = g_track_n = 0;
    g_integrated = g_integrated_prev = 0;
    g_last_pass = -1.0e30;
}

int objects_count(void) {
    return g_n;
}

int objects_of_type(int type) {
    int i, n = 0;
    for (i = 0; i < g_track_n; i++) n += g_obj[i].type == type;
    return n;
}

int objects_type(int id) {
    return id >= 0 && id < g_n ? g_obj[id].type : -1;
}

float objects_mass(int id) {
    return id >= 0 && id < g_n ? g_obj[id].mass : 0;
}

static Obj *obj_new(void) {
    Obj *o;
    if (g_n >= g_cap) {
        int cap = g_cap ? g_cap * 2 : 1024, i;
        Obj *grown = mem_must_realloc(g_obj, (size_t)cap * sizeof(Obj), "the table of the free objects");
        if (!grown) return 0;
        memset(grown + g_cap, 0, (size_t)(cap - g_cap) * sizeof(Obj));
        for (i = g_cap; i < cap; i++) grown[i].wake_at = -1;
        g_obj = grown;
        g_cap = cap;
    }
    o = &g_obj[g_n];
    memset(o, 0, sizeof(*o));
    o->wake_at = -1;
    o->car = -1;
    return o;
}

static void obj_defaults(Obj *o, int type) {
    o->mass = k_def[type].mass;
    memcpy(o->inertia, k_def[type].inertia, sizeof(o->inertia));
    o->spring = k_def[type].spring;
    o->damper = k_def[type].damper;
    o->mu = k_def[type].mu;
    /* Body defaults (sub_557700): quadratic drag 0.001 / 0.0005 (a sign 0.005 / 0.005), kept awake 25 s after a hit (a
       wheel 50), sleep rate 0.04 (a wheel 0.02). */
    o->drag = type == OBJ_SIGN ? 0.005f : 0.001f;
    o->drag_ang = type == OBJ_SIGN ? 0.005f : 0.0005f;
    o->hold = type == OBJ_WHEEL ? 50.0f : 25.0f;
    o->sleep_rate = type == OBJ_WHEEL ? 0.02f : 0.04f;
}

int objects_add(const char *name, int type, int number, const GmtMesh *mesh, int coll, float cg[3]) {
    Obj *o;
    float sum[3] = {0, 0, 0}, lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f}, w;
    int nv = 0, nt = 0, i, k, p;
    if (!mesh || type < 0 || type >= OBJ_TYPES) return -1;
    for (p = 0; p < mesh->prim_count; p++) {
        nv += mesh->prims[p].vcount;
        nt += mesh->prims[p].icount / 3;
    }
    if (nv <= 0) return -1;
    o = obj_new();
    if (!o) return -1;
    /* Game geometry (common.h mem_must): asked before anything drawn. */
    o->v = mem_must((size_t)nv * 3 * sizeof(float), "the points of a free object");
    if (coll && nt > 0) {
        o->tv = mem_must((size_t)nv * 3 * sizeof(float), "the points of a free object");
        o->tri = mem_must((size_t)nt * 3 * sizeof(int), "the triangles of a free object");
    }
    if (!o->v || (coll && nt > 0 && (!o->tv || !o->tri))) {
        obj_free_mesh(o);
        return -1;
    }
    str_copy(o->name, sizeof(o->name), name ? name : "");
    o->type = type;
    o->number = number;
    {
        int base = 0;
        for (p = 0; p < mesh->prim_count; p++) {
            const GmtPrim *pr = &mesh->prims[p];
            for (i = 0; i < pr->vcount; i++) {
                const float *v = pr->verts + (size_t)i * 8;
                for (k = 0; k < 3; k++) {
                    o->v[o->nv * 3 + k] = v[k];
                    sum[k] += v[k];
                    if (v[k] < lo[k]) lo[k] = v[k];
                    if (v[k] > hi[k]) hi[k] = v[k];
                }
                o->nv++;
            }
            base += pr->vcount;
        }
        if (o->tri) {
            /* The triangles in the mesh's own order (the game's test, sub_5DC880), each as three vertex numbers. */
            int t, *off = malloc(((size_t)mesh->prim_count + 1) * sizeof(int));
            if (off) {
                off[0] = 0;
                for (p = 0; p < mesh->prim_count; p++) off[p + 1] = off[p] + mesh->prims[p].vcount;
            }
            if (!off) {
                /* No room for the primitives' offsets: no triangles. */
            } else if (mesh->tris && mesh->tri_count > 0) {
                for (t = 0; t < mesh->tri_count && o->nt < nt; t++) {
                    const GmtTri *tr = &mesh->tris[t];
                    if (tr->prim < 0 || tr->prim >= mesh->prim_count) continue;
                    for (k = 0; k < 3; k++) o->tri[o->nt * 3 + k] = off[tr->prim] + tr->v[k];
                    o->nt++;
                }
            } else {
                for (p = 0; p < mesh->prim_count; p++) {
                    const GmtPrim *pr = &mesh->prims[p];
                    for (i = 0; i + 2 < pr->icount; i += 3) {
                        for (k = 0; k < 3; k++) o->tri[o->nt * 3 + k] = off[p] + pr->indices[i + k];
                        o->nt++;
                    }
                }
            }
            free(off);
        }
        (void)base;
    }
    /* Centre of gravity (sub_442B20): 0.3 x the vertices' mean + 0.7 x the box centre; a sign 0.65 / 0.35. The object's
       origin is put on it and the mesh recentred. */
    w = type == OBJ_SIGN ? 0.65f : 0.3f;
    for (k = 0; k < 3; k++) cg[k] = w * sum[k] / (float)o->nv + (1.0f - w) * 0.5f * (lo[k] + hi[k]);
    o->radius = 0;
    for (i = 0; i < o->nv; i++) {
        float *v = o->v + i * 3, d;
        for (k = 0; k < 3; k++) v[k] -= cg[k];
        d = dot3f(v, v);
        if (d > o->radius) o->radius = d;
    }
    o->radius = sqrtf(o->radius);
    if (o->tv) {
        memcpy(o->tv, o->v, (size_t)o->nv * 3 * sizeof(float));
        o->ntv = o->nv;
    }
    o->big = o->v;
    o->nbig = o->nv;
    for (k = 0; k < 3; k++) {
        o->lo[k] = lo[k] - cg[k];
        o->hi[k] = hi[k] - cg[k];
        o->pos0[k] = cg[k];
    }
    obj_defaults(o, type);
    if (type == OBJ_SIGN) {
        /* A sign's inertia is its mesh box's (sub_443A50): (m / 12)(dy^2 + dz^2)... */
        float dx = hi[0] - lo[0], dy = hi[1] - lo[1], dz = hi[2] - lo[2];
        o->inertia[0] = o->mass / 12.0f * (dy * dy + dz * dz);
        o->inertia[1] = o->mass / 12.0f * (dx * dx + dz * dz);
        o->inertia[2] = o->mass / 12.0f * (dx * dx + dy * dy);
    }
    g_track_n = g_n + 1;
    return g_n++;
}

/* GDB override "KEY = (mass, Ix, Iy, Iz, spring, damper, friction)": 0 keeps the value, a negative one scales it. */
static void gdb_override(Obj *o, const char *key) {
    float v[7], *dst[7];
    int n = track_gdb_tuple(key, v, 7), i;
    dst[0] = &o->mass;
    dst[1] = &o->inertia[0];
    dst[2] = &o->inertia[1];
    dst[3] = &o->inertia[2];
    dst[4] = &o->spring;
    dst[5] = &o->damper;
    dst[6] = &o->mu;
    for (i = 0; i < n; i++) {
        if (v[i] > 0) *dst[i] = v[i];
        else if (v[i] < 0) *dst[i] *= -v[i];
    }
}

/* The contact points of a mesh object (sub_558680): the vertices of its largest mesh, the farthest from the origin
   first, then each time the one farthest from those already taken (the first of equals), 8 at most; each pushed out
   from the origin by the sag s = (m / k) sqrt 2 + 0.015 m when it lies beyond s, the reach the farthest of those; then
   the origin is point 0 and the first one taken comes last. */
static void obj_mesh_points(Obj *o) {
    float pts[OBJ_PTS][3], sag = (float)((double)o->mass / (double)o->spring * 1.4142135623730951 + 0.015);
    int n = 0, want = o->nbig < 8 ? o->nbig : 8, i, j;
    o->reach = 0;
    while (n < want) {
        float best = -1.0f, bp[3] = {0, 0, 0};
        for (i = 0; i < o->nbig; i++) {
            const float *v = o->big + i * 3;
            float score;
            if (n == 0) {
                score = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
            } else {
                score = 3.4028235e38f;
                for (j = 0; j < n; j++) {
                    float dx = v[0] - pts[j][0], dy = v[1] - pts[j][1], dz = v[2] - pts[j][2], d = dx * dx + dy * dy + dz * dz;
                    if (d < score) score = d;
                }
            }
            if (best < score) {
                best = score;
                memcpy(bp, v, sizeof(bp));
            }
        }
        memcpy(pts[n++], bp, sizeof(bp));
    }
    for (i = 0; i < n; i++) {
        float d = sqrtf(dot3f(pts[i], pts[i]));
        if (d > sag) {
            float e = d + sag, f = e / d;
            if (e > o->reach) o->reach = e;
            for (j = 0; j < 3; j++) pts[i][j] *= f;
        }
    }
    memset(o->pts, 0, sizeof(o->pts));
    for (i = 1; i < n; i++) memcpy(o->pts[i], pts[i], sizeof(pts[i]));
    if (n > 0) memcpy(o->pts[n], pts[0], sizeof(pts[0]));
    o->npts = n > 0 ? n + 1 : 0;
}

/* A wheel's nine points (sub_558370): its cylinder's half width (half the box's x) and radius (half the larger of its y
   and z), each with the sag m / k; the reach their diagonal. The points follow the wheel's turn (wheel_points). */
static void obj_wheel_shape(Obj *o) {
    float s = o->mass / o->spring, ey = o->hi[1] - o->lo[1], ez = o->hi[2] - o->lo[2];
    o->wheel_x = (o->hi[0] - o->lo[0]) * 0.5f + s;
    o->wheel_r = s + 0.5f * (ez >= ey ? ez : ey);
    o->reach = sqrtf(o->wheel_x * o->wheel_x + o->wheel_r * o->wheel_r);
    o->npts = 9;
    memset(o->pts, 0, sizeof(o->pts));
}

/* A wheel's points at its turn (sub_558470): the world's down in the wheel's plane (y, z), d; the side of x that is lower;
   on that side the rim down, at +90 degrees, up, at -90 degrees, and the hub; on the other side the rim down, +90, -90. */
static void wheel_points(Obj *o, const preal rot[9]) {
    preal down[3] = {-rot[1], -rot[4], -rot[7]}, l = PR_SQRT(down[1] * down[1] + down[2] * down[2]), x = o->wheel_x, dy, dz;
    if (down[0] < 0) x = -x;
    if (l == PR(0.0)) {
        dy = o->wheel_r;
        dz = PR(0.0);
    } else {
        dy = down[1] * o->wheel_r / l;
        dz = down[2] * o->wheel_r / l;
    }
    o->pts[1][0] = x, o->pts[1][1] = dy, o->pts[1][2] = dz;
    o->pts[2][0] = x, o->pts[2][1] = dz, o->pts[2][2] = -dy;
    o->pts[3][0] = x, o->pts[3][1] = -dy, o->pts[3][2] = -dz;
    o->pts[4][0] = x, o->pts[4][1] = -dz, o->pts[4][2] = dy;
    o->pts[5][0] = x, o->pts[5][1] = PR(0.0), o->pts[5][2] = PR(0.0);
    o->pts[6][0] = -x, o->pts[6][1] = dy, o->pts[6][2] = dz;
    o->pts[7][0] = -x, o->pts[7][1] = dz, o->pts[7][2] = -dy;
    o->pts[8][0] = -x, o->pts[8][1] = -dz, o->pts[8][2] = dy;
}

static void obj_place(Obj *o);

void objects_finish(void) {
    int i, t, most = 0;
    (void)most;
    track_search_grid(&g_gx0, &g_gsx, &g_gz0, &g_gsz);
    for (i = 0; i < g_n; i++) {
        Obj *o = &g_obj[i];
        gdb_override(o, k_prefix[o->type]);
        gdb_override(o, o->name);
        if (o->type == OBJ_WHEEL) obj_wheel_shape(o);
        else obj_mesh_points(o);
    }
    free(g_saved);
    /* Small, and needed: the instant replay keeps the live state there. */
    g_saved = g_n > 0 ? xmalloc((size_t)g_n * sizeof(ObjState)) : 0;
    if (g_saved) memset(g_saved, 0, (size_t)g_n * sizeof(ObjState));
    /* Into the grid's sleeping lists in the game's order of creation (sub_444640): the cones, the posts, the signs, the
       track's wheels, wings and parts, each type by its number. */
    for (i = 0; i < g_n; i++) obj_place(&g_obj[i]);
    for (t = 0; t < OBJ_TYPES; t++) {
        int num, best;
        for (num = -1;;) {
            best = -1;
            for (i = 0; i < g_n; i++) {
                const Obj *o = &g_obj[i];
                if (o->type != t || o->number <= num) continue;
                if (best < 0 || o->number < g_obj[best].number) best = i;
            }
            if (best < 0) break;
            obj_list_asleep(best);
            num = g_obj[best].number;
        }
    }
}

int objects_pose(int id, float pos[3], float rot[9]) {
    const Obj *o;
    if (id < 0 || id >= g_n) return 0;
    o = &g_obj[id];
    if (o->s.gone || !o->s.used || (!o->nv && !o->npts)) return 0;
    to_float(pos, o->s.pos, 3);
    to_float(rot, o->s.rot, 9);
    return 1;
}

void objects_publish(void) {
    int i;
    if (g_n > g_drawn_cap) {
        DrawnPose *grown = realloc(g_drawn, (size_t)g_cap * sizeof(DrawnPose));
        if (!grown) {
            g_drawn_n = 0;
            return;
        }
        g_drawn = grown;
        g_drawn_cap = g_cap;
    }
    for (i = 0; i < g_n; i++) {
        const Obj *o = &g_obj[i];
        to_float(g_drawn[i].pos, o->s.pos, 3);
        to_float(g_drawn[i].rot, o->s.rot, 9);
        g_drawn[i].gone = o->s.gone || !o->s.used || (!o->nv && !o->npts);
        g_drawn[i].car = o->car;
        g_drawn[i].type = o->type;
        g_drawn[i].index = o->index;
        g_drawn[i].shadow = o->shadow;
    }
    g_drawn_n = g_n;
}

int objects_drawn_count(void) {
    return g_drawn_n;
}

int objects_drawn_piece(int id, int *car, int *type, int *index, int *shadow, float pos[3], float rot[9]) {
    const DrawnPose *d;
    if (id < 0 || id >= g_drawn_n) return 0;
    d = &g_drawn[id];
    if (d->gone || d->car < 0) return 0;
    *car = d->car;
    *type = d->type;
    *index = d->index;
    *shadow = d->shadow;
    memcpy(pos, d->pos, 3 * sizeof(float));
    memcpy(rot, d->rot, 9 * sizeof(float));
    return 1;
}

int objects_pose_drawn(int id, float pos[3], float rot[9]) {
    if (id < 0 || id >= g_drawn_n || g_drawn[id].gone) return 0;
    memcpy(pos, g_drawn[id].pos, 3 * sizeof(float));
    memcpy(rot, g_drawn[id].rot, 9 * sizeof(float));
    return 1;
}

float objects_radius(int id) {
    return id >= 0 && id < g_n ? g_obj[id].radius : 0;
}

void objects_set_clock(double now) {
    g_now = now;
}

void objects_record(int on) {
    g_record = on;
}

/* ---------- the road (spec 4.4, 4.6): the nearest AIW waypoint and its widths ---------- */

/* The nearest waypoint as the game finds it for an object (sub_41AEE0 with the collision widths; track_nearest_wp): from
   the last one, else a full search. Until 16 November 2026 (night) the port walked downhill over the neighbours by the
   horizontal distance to the line point, with a full search beyond 20 m. */
static int wp_nearest(int hint, const preal p[3]) {
    float q[3] = {(float)p[0], (float)p[1], (float)p[2]};
    return track_nearest_wp(q, hint, 0);
}

/* The point's offset from the waypoint's wp_pos along its perpendicular (> 0 right). */
static preal wp_lateral(const TrackPoint *t, const preal p[3]) {
    preal wx = t->x - t->px * t->dry, wz = t->z - t->pz * t->dry, wy = t->y - t->py * t->dry;
    return (p[0] - wx) * t->px + (p[1] - wy) * t->py + (p[2] - wz) * t->pz;
}

/* Taken away when stopped (sub_557890: the nearest waypoint searched again): a cone, post or sign whose offset from the
   road's edge on its side (the road widths) is under its reach + 1 m; a car's part always (sub_519CA0). */
static int obj_removable(const Obj *o) {
    TrackPoint t;
    preal lat;
    int wp;
    if (o->type >= OBJ_WHEEL) return 1;
    wp = wp_nearest(-1, o->s.pos);
    if (wp < 0 || !track_line(wp, &t)) return 0;
    lat = wp_lateral(&t, o->s.pos);
    lat = lat >= 0 ? lat - t.width_r : -lat - t.width_l;
    return o->reach + PR(1.0) > lat;
}

/* On the road's surface (sub_558BF0): within the AIW's collision widths (the smallest of the waypoint and its two
   neighbours on each side) less the segments' radius and 0.5 m. The nearest waypoint is searched again once the
   object has moved 0.75 m. */
static int obj_on_road(Obj *o, const preal pos[3], preal rseg) {
    TrackPoint t, q;
    preal d[3], lat, wl, wr, rr = rseg + PR(0.5);
    int k, s;
    for (k = 0; k < 3; k++) d[k] = pos[k] - o->s.wp_at[k];
    if (o->s.wp < 0 || dot3(d, d) > PR(0.5625)) {
        o->s.wp = wp_nearest(o->s.wp, pos);
        memcpy(o->s.wp_at, pos, sizeof(o->s.wp_at));
    }
    if (o->s.wp < 0 || !track_line(o->s.wp, &t)) return 0;
    wl = t.coll_l;
    wr = t.coll_r;
    for (s = 0; s < 2; s++) {
        int w = s ? t.next : t.prev;
        if (w < 0 || !track_line(w, &q)) continue;
        if (q.coll_l < wl) wl = q.coll_l;
        if (q.coll_r < wr) wr = q.coll_r;
    }
    lat = wp_lateral(&t, pos);
    return lat - wr + rr < PR(0.0) && lat + wl - rr > PR(0.0);
}

/* ---------- replay events (spec 4.8) ---------- */

static void obj_event(Obj *o, double t) {
    ReplayObject r;
    /* A part of a car without a vehicle slot (the safety car) has no number in the replay. */
    if (!g_record || (o->car >= 0 && o->number < 0)) return;
    r.number = o->car >= 0 ? o->number : k_reserved[o->type] + o->number;
    r.t = t;
    /* The state before this event goes with it (bits 27..28), then it is "written" (sub_441C90). */
    r.state = o->s.rp_state;
    o->s.rp_state = 1;
    to_float(r.pos, o->s.pos, 3);
    to_float(r.rot, o->s.rot, 9);
    to_float(r.vel, o->s.vel, 3);
    to_float(r.spin, o->s.avel, 3);
    /* A half the air tore off (~Part Torn Off By The Air): the port's event, which the game neither records nor reads. */
    if (o->car >= 0 && o->index >= PHYS_CHUNK) replay_chunk(&r);
    else replay_object(o->type, &r);
    o->s.last_ev = t;
}

/* ---------- state ---------- */

static void obj_place(Obj *o) {
    memset(&o->s, 0, sizeof(o->s));
    to_preal(o->s.pos, o->pos0, 3);
    to_preal(o->s.old, o->pos0, 3);
    identity(o->s.rot);
    o->s.wp = -1;
    o->s.last_ev = g_now;
    o->s.life_end = 1.0e30;
    o->s.used = 1;
}

void objects_reset(void) {
    int i, t;
    /* The track's objects (sub_4440C0, sub_443E60): back to their pose, out of the awake list or the sleeping lists,
       into the sleeping lists again, in the order of creation. The cars' parts are taken away. */
    for (i = g_track_n; i < g_n; i++) {
        obj_unlist(i);
        obj_free_mesh(&g_obj[i]);
        g_obj[i].s.used = 0;
    }
    g_n = g_track_n;
    for (t = 0; t < OBJ_TYPES; t++) {
        int num, best;
        for (num = -1;;) {
            best = -1;
            for (i = 0; i < g_track_n; i++) {
                const Obj *o = &g_obj[i];
                if (o->type != t || o->number <= num) continue;
                if (best < 0 || o->number < g_obj[best].number) best = i;
            }
            if (best < 0) break;
            obj_unlist(best);
            obj_place(&g_obj[best]);
            obj_list_asleep(best);
            num = g_obj[best].number;
        }
    }
    g_integrated = 0;
    g_last_pass = -1.0e30;
}

/* A sleeping object wakes (sub_443D40): its rest state at its last event (5 s back at most) and its state just before
   the hit go to the replay; it joins the awake list. */
static void obj_wake(int id, double now) {
    Obj *o = &g_obj[id];
    if (o->wake_at >= 0) return;
    {
        double rest = o->s.last_ev;
        if (now - 5.0 >= rest) rest = now - 5.0;
        else if (now < rest) rest = now;
        obj_event(o, rest);
        obj_event(o, now - 0.01);
    }
    obj_list_awake(id);
    g_st_hits++;
}

/* An impulse J at the world point p (sub_444000, sub_558B70): the object wakes, its last hit is now and it is kept
   awake for its hold; the impulse goes into its velocity (J / m) and its angular momentum (r x J, sub_6248A0), the spin
   following from the momentum. */
static void obj_hit(int id, const preal j[3], const preal p[3], double now) {
    Obj *o = &g_obj[id];
    preal r[3], tq[3];
    int k;
    if (o->s.gone) return;
    obj_wake(id, now);
    o->s.hit_t = now;
    o->s.hold_end = now + o->hold;
    for (k = 0; k < 3; k++) {
        o->s.vel[k] += j[k] * (PR(1.0) / o->mass);
        r[k] = p[k] - o->s.pos[k];
    }
    cross3(r, j, tq);
    for (k = 0; k < 3; k++) o->s.mom[k] += tq[k];
    inv_inertia(o, o->s.rot, o->s.mom, o->s.avel);
}

/* An object moved by d along n (sub_441BC0, sub_557810): its pose, without speed. */
static void obj_move(Obj *o, const preal n[3], preal d) {
    int k;
    for (k = 0; k < 3; k++) o->s.pos[k] += n[k] * d;
}

/* ---------- the ground (sub_558BF0) ---------- */

/* A ground contact of a segment: the point where it goes under the surface and the normal there. */
typedef struct Hit {
    int on;
    preal h[3], n[3];
} Hit;

/* The ground under the point (road): the HAT surface (Sink in it) + Sink + 2 cm, and its normal; 0 none. */
static int road_height(Obj *o, int slot, const preal p[3], preal *y, preal n[3]) {
    const TrackTerrain *t = 0;
    float gy, nn[3] = {0, 1, 0};
    if (!track_ground(p[0], p[1], p[2], 10.0f, &o->s.tri[slot], &gy, nn, &t)) return 0;
    *y = gy + (t ? t->sink : PR(0.0)) + PR(0.02);
    if (nn[1] < 0) {
        nn[0] = -nn[0];
        nn[1] = -nn[1];
        nn[2] = -nn[2];
    }
    n[0] = nn[0];
    n[1] = nn[1];
    n[2] = nn[2];
    return 1;
}

/* The segments of one evaluation: 0 the travel one, from the start (world) to the origin; k >= 1 from the origin to
   point k. On the road, the surface under each end; beyond, the track's collision triangles (the game's query about the
   origin, radius rseg). */
static void ground_hits(Obj *o, const preal pos[3], const preal rot[9], const preal start[3], preal rseg, Hit *hits) {
    preal ends[OBJ_PTS][3];
    int k, a, n = o->npts;
    memset(hits, 0, (size_t)(n > 0 ? n : 1) * sizeof(Hit));
    if (n <= 0) return;
    for (k = 0; k < n; k++) {
        to_world_g(rot, o->pts[k], ends[k]);
        for (a = 0; a < 3; a++) ends[k][a] += pos[a];
    }
    if (obj_on_road(o, pos, rseg)) {
        preal y[OBJ_PTS + 1], nm[OBJ_PTS + 1][3], ys, ns[3];
        int has[OBJ_PTS + 1], hs;
        hs = road_height(o, OBJ_PTS, start, &ys, ns);
        for (k = 0; k < n; k++) has[k] = road_height(o, k, ends[k], &y[k], nm[k]);
        for (k = 0; k < n; k++) {
            const preal *pa = k == 0 ? start : pos, *pb = ends[k];
            preal ya, yb, na[3], nb[3], da, db, u, l;
            int ha, hb;
            if (k == 0) {
                ha = hs, ya = ys, memcpy(na, ns, sizeof(na));
                hb = has[0], yb = y[0], memcpy(nb, nm[0], sizeof(nb));
            } else {
                ha = has[0], ya = y[0], memcpy(na, nm[0], sizeof(na));
                hb = has[k], yb = y[k], memcpy(nb, nm[k], sizeof(nb));
            }
            if (!ha || !hb) continue;
            da = pa[1] - ya;
            db = pb[1] - yb;
            if (!(da > PR(0.0)) || !(db < PR(0.0))) continue;
            u = da / (da - db);
            for (a = 0; a < 3; a++) {
                hits[k].h[a] = pa[a] + (pb[a] - pa[a]) * u;
                hits[k].n[a] = na[a] + (nb[a] - na[a]) * u;
            }
            l = PR_SQRT(dot3(hits[k].n, hits[k].n));
            if (l != PR(0.0))
                for (a = 0; a < 3; a++) hits[k].n[a] /= l;
            hits[k].on = 1;
        }
        return;
    }
    {
        PhysFeelerHit fh[OBJ_PTS];
        float pf[3], sf[3], ef[OBJ_PTS][3];
        int m;
        /* The track's query takes floats (its triangles are). */
        for (a = 0; a < 3; a++) {
            pf[a] = pos[a];
            sf[a] = start[a];
            for (k = 0; k < n; k++) ef[k][a] = ends[k][a];
        }
        /* The travel segment from its own start; the others from the origin. */
        m = track_feelers_game(pf, rseg, sf, (const float (*)[3])ef, 1, fh);
        if (m & 1) {
            for (a = 0; a < 3; a++) {
                hits[0].h[a] = start[a] + fh[0].t * (ends[0][a] - start[a]);
                hits[0].n[a] = fh[0].n[a];
            }
            hits[0].on = 1;
        }
        if (n > 1) {
            m = track_feelers_game(pf, rseg, pf, (const float (*)[3])(ef + 1), n - 1, fh + 1);
            for (k = 1; k < n; k++) {
                if (!(m >> (k - 1) & 1)) continue;
                for (a = 0; a < 3; a++) {
                    hits[k].h[a] = pos[a] + fh[k].t * (ends[k][a] - pos[a]);
                    hits[k].n[a] = fh[k].n[a];
                }
                hits[k].on = 1;
            }
        }
    }
}

/* Forces of one evaluation at the given state (sub_558BF0): gravity; drag -c v^2 by axis on the speed and the spin, the
   vector of the squares held to 16384; the ground at points 1.. of the evaluation's hits: depth d = (H - F).n,
   F = k d - c v_n while d >= 0 (halved when it pulls; 0 when d < 0), held to 131072 N, friction mu F against the
   point's velocity along the surface (held to 1 m/s), at C = (H + F) / 2; several contacts share the largest
   (largest / sum). */
static void forces(const Obj *o, const preal pos[3], const preal rot[9], const preal vel[3], const preal avel[3], const Hit *hits, preal f[3],
                   preal tq[3]) {
    preal fc[OBJ_PTS][3], fmag[OBJ_PTS], arm[OBJ_PTS][3], sq[3], l2, fmax = 0, fsum = 0;
    int k, a, nc = 0;
    f[0] = f[2] = 0;
    f[1] = -OBJ_G * o->mass;
    tq[0] = tq[1] = tq[2] = 0;
    for (a = 0; a < 3; a++) sq[a] = vel[a] * vel[a];
    l2 = sq[0] * sq[0] + sq[1] * sq[1] + sq[2] * sq[2];
    if (l2 > PR(268435456.0)) {
        preal s = PR(16384.0) / PR_SQRT(l2);
        for (a = 0; a < 3; a++) sq[a] *= s;
    }
    for (a = 0; a < 3; a++) f[a] += (vel[a] > 0 ? -o->drag : o->drag) * sq[a];
    for (a = 0; a < 3; a++) sq[a] = avel[a] * avel[a];
    l2 = sq[0] * sq[0] + sq[1] * sq[1] + sq[2] * sq[2];
    if (l2 > PR(268435456.0)) {
        preal s = PR(16384.0) / PR_SQRT(l2);
        for (a = 0; a < 3; a++) sq[a] *= s;
    }
    for (a = 0; a < 3; a++) tq[a] += (avel[a] > 0 ? -o->drag_ang : o->drag_ang) * sq[a];
    for (k = 1; k < o->npts; k++) {
        preal F[3], c[3], u[3], ut[3], d, vn, fn, l, fv[3];
        if (!hits[k].on) continue;
        to_world_g(rot, o->pts[k], F);
        for (a = 0; a < 3; a++) {
            F[a] += pos[a];
            c[a] = PR(0.5) * (hits[k].h[a] + F[a]);
            arm[nc][a] = c[a] - pos[a];
            fv[a] = hits[k].h[a] - F[a];
        }
        d = dot3(fv, hits[k].n);
        cross3(avel, arm[nc], u);
        for (a = 0; a < 3; a++) u[a] += vel[a];
        vn = dot3(u, hits[k].n);
        if (d >= 0) {
            fn = d * o->spring - o->damper * vn;
            if (fn < 0) fn *= PR(0.5);
        } else {
            fn = 0;
        }
        if (PR_FABS(fn) > OBJ_FORCE_MAX) fn = fn > 0 ? OBJ_FORCE_MAX : -OBJ_FORCE_MAX;
        for (a = 0; a < 3; a++) ut[a] = u[a] - vn * hits[k].n[a];
        l = dot3(ut, ut);
        if (l > PR(1.0)) {
            l = PR(1.0) / PR_SQRT(l);
            for (a = 0; a < 3; a++) ut[a] *= l;
        }
        for (a = 0; a < 3; a++) fc[nc][a] = fn * hits[k].n[a] - o->mu * fn * ut[a];
        fmag[nc] = PR_SQRT(dot3(fc[nc], fc[nc]));
        if (fmag[nc] > fmax) fmax = fmag[nc];
        fsum += fmag[nc];
        nc++;
    }
    for (k = 0; k < nc; k++) {
        preal t[3], s = nc > 1 && fsum > 0 ? fmax / fsum : PR(1.0);
        for (a = 0; a < 3; a++) {
            fc[k][a] *= s;
            f[a] += fc[k][a];
        }
        cross3(arm[k], fc[k], t);
        for (a = 0; a < 3; a++) tq[a] += t[a];
    }
}

/* One step of 12.5 ms by the midpoint (sub_558BF0 over the body's sub_623410 and sub_623640). The body carries its
   place, axes, velocity and angular momentum L; its spin is always I_world^-1 L (the world inverse inertia of its axes
   of the moment), never integrated on its own. The first evaluation's forces F0 and torque T0 take the start state half
   a step on (place by the velocity, velocity by F0 / m, axes turned by the spin, L by T0); at that midpoint the second
   evaluation's F1 and T1 take the start state a whole step on (place by the midpoint velocity, velocity by F1 / m, axes
   turned by the midpoint spin, L by T1). The first evaluation's segments all start at the origin; at the midpoint the
   travel segment starts where the last midpoint was (that place kept), its radius the larger of that travel and the
   reach. After the step, a travel segment that went under the ground at the midpoint puts the origin back over it
   along its normal (1 cm), takes the whole velocity along that normal away, and the next travel segment starts from
   that corrected place. */
static void obj_step(Obj *o) {
    ObjState *s = &o->s;
    Hit hits[OBJ_PTS];
    preal f[3], tq[3], pm[3], vm[3], wm[3], lm[3], rm[9], tw[3], h = OBJ_STEP, start[3], d[3], rseg, im = PR(1.0) / o->mass;
    int k;
    if (o->type == OBJ_WHEEL) wheel_points(o, s->rot);
    memcpy(start, s->pos, sizeof(start));
    ground_hits(o, s->pos, s->rot, start, o->reach, hits);
    forces(o, s->pos, s->rot, s->vel, s->avel, hits, f, tq);
    memcpy(rm, s->rot, sizeof(rm));
    for (k = 0; k < 3; k++) {
        pm[k] = s->pos[k] + s->vel[k] * (PR(0.5) * h);
        vm[k] = s->vel[k] + im * (PR(0.5) * h) * f[k];
        lm[k] = s->mom[k] + tq[k] * (PR(0.5) * h);
        tw[k] = s->avel[k] * (PR(0.5) * h);
    }
    turn(rm, tw);
    inv_inertia(o, rm, lm, wm);
    for (k = 0; k < 3; k++) d[k] = s->old[k] - pm[k];
    memcpy(start, s->old, sizeof(start));
    memcpy(s->old, pm, sizeof(s->old));
    rseg = PR_SQRT(dot3(d, d));
    if (rseg < o->reach) rseg = o->reach;
    if (o->type == OBJ_WHEEL) wheel_points(o, rm);
    ground_hits(o, pm, rm, start, rseg, hits);
    forces(o, pm, rm, vm, wm, hits, f, tq);
    for (k = 0; k < 3; k++) {
        s->pos[k] += vm[k] * h;
        s->vel[k] += im * h * f[k];
        s->mom[k] += tq[k] * h;
        tw[k] = wm[k] * h;
    }
    turn(s->rot, tw);
    inv_inertia(o, s->rot, s->mom, s->avel);
    {
        /* The sleep's third and fourth tests read the last evaluation's force and torque, the torque through the world
           inverse inertia of the new axes (sub_559C50). */
        preal iwt[3];
        inv_inertia(o, s->rot, tq, iwt);
        s->f2 = dot3(f, f) / o->mass;
        s->a2 = dot3(iwt, iwt);
    }
    if (o->npts > 0 && hits[0].on) {
        preal p0[3], dv[3], up, vn;
        to_world_g(s->rot, o->pts[0], p0);
        for (k = 0; k < 3; k++) dv[k] = hits[0].h[k] - (p0[k] + s->pos[k]);
        up = dot3(dv, hits[0].n) + PR(0.01);
        obj_move(o, hits[0].n, up);
        /* The place moved is also where the next travel segment starts (sub_557810 writes it there). */
        memcpy(s->old, s->pos, sizeof(s->old));
        vn = dot3(s->vel, hits[0].n);
        for (k = 0; k < 3; k++) s->vel[k] -= vn * hits[0].n[k];
    }
}

/* Every number of the state a number (not NaN, not infinite). */
static int obj_finite(const ObjState *s) {
    preal sum = PR(0.0);
    int k;
    for (k = 0; k < 3; k++) sum += s->pos[k] + s->vel[k] + s->mom[k] + s->avel[k];
    for (k = 0; k < 9; k++) sum += s->rot[k];
    return sum - sum == PR(0.0);
}

/* One awake object at the pass (sub_559C50). Returns 0 when it leaves the awake list. */
static int obj_advance(int id, double now) {
    Obj *o = &g_obj[id];
    ObjState *s = &o->s;
    double until = s->hold_end <= s->life_end ? s->hold_end : s->life_end;
    if (!o->nv && !o->npts) return 0;
    if (until >= now) {
        double k1, k2, lim;
        obj_step(o);
        obj_step(o);
        g_integrated++;
        if (!obj_finite(s)) {
            /* Port safety, not a rule of the game: with the game's integration and its bounded forces only values the
               files cannot give (a mass, inertia, spring of 0 or not a number) could make a state that is not a number.
               Such an object is taken away at once as a removal (its replay event says so), counted and logged
               (objects_take_unfinite), and never met by a car, drawn or written as it was. */
            memset(s->vel, 0, sizeof(s->vel));
            memset(s->avel, 0, sizeof(s->avel));
            memset(s->mom, 0, sizeof(s->mom));
            identity(s->rot);
            s->pos[0] = s->pos[1] = s->pos[2] = OBJ_GONE;
            s->gone = 1;
            g_st_unfinite++;
            return 0;
        }
        if (s->vel[1] < -PR(100.0)) {
            /* Falling for good: stopped. */
            memset(s->vel, 0, sizeof(s->vel));
            memset(s->avel, 0, sizeof(s->avel));
            memset(s->mom, 0, sizeof(s->mom));
            s->hold_end = now;
            return 1;
        }
        /* Asleep when nearly still: k1 = [1, 5] of 5 (t - hit) rate, k2 = max(1, 0.05 N); awake while |v|^2 >= 0.04 (k1 k2)^2,
           |w|^2 >= 0.0009 (k1 k2)^2, |F|^2 / m >= 0.04 (k1 k2)^2 or |I^-1 T|^2 >= 0.0009 (k1 k2)^2. */
        k1 = (now - s->hold_end + o->hold) * o->sleep_rate * 5.0;
        k1 = k1 < 1.0 ? 1.0 : k1 > 5.0 ? 5.0 : k1;
        k2 = 0.05 * (double)g_integrated_prev;
        if (k2 < 1.0) k2 = 1.0;
        lim = k1 * k2 * (k1 * k2);
        if (0.04 * lim <= (double)dot3(s->vel, s->vel) || (double)dot3(s->avel, s->avel) >= 0.0009 * lim || 0.04 * lim <= (double)s->f2 ||
            (double)s->a2 >= 0.0009 * lim)
            return 1;
        memset(s->vel, 0, sizeof(s->vel));
        memset(s->avel, 0, sizeof(s->avel));
        memset(s->mom, 0, sizeof(s->mom));
        s->hold_end = now;
        return 1;
    }
    /* Held still: Debris Removal seconds after it stopped (or at the end of its life, if sooner), a removable object is
       taken away; it leaves the awake list either way. */
    {
        double t0 = s->hold_end + settings_value("Debris Removal", PR(30.0));
        if (t0 > s->life_end) t0 = s->life_end;
        memset(s->vel, 0, sizeof(s->vel));
        memset(s->avel, 0, sizeof(s->avel));
        memset(s->mom, 0, sizeof(s->mom));
        if (t0 < now) {
            /* A replay played back takes objects away by its events only. */
            if (g_record && obj_removable(o)) {
                s->pos[0] = s->pos[1] = s->pos[2] = OBJ_GONE;
                s->gone = 1;
                g_st_removed++;
            }
            return 0;
        }
        return 1;
    }
}

void objects_advance(double now) {
    uint64_t t0 = prof_now();
    int i;
    g_now = now;
    g_last_pass = now;
    g_integrated_prev = g_integrated;
    g_integrated = 0;
    /* The awake lists of the cells are made again (sub_446430), in the awake list's order. */
    for (i = 0; i < 64; i++) g_cell[i].na = 0;
    for (i = 0; i < g_nwake; i++) {
        int e = g_wake[i];
        if (e >= 0) {
            Obj *o = &g_obj[e];
            int stay = o->s.gone ? 0 : obj_advance(e, now);
            /* Moved by this step: written again at the next frame of a recording (sub_441F00). */
            if (stay) o->s.rp_state = 0;
            cells_of(o->s.pos, o->radius, o->cell);
            cells_add(e, o->cell, 1);
            o->list = 1;
            if (!stay) {
                /* It leaves (sub_441C90, sub_443E30): its event, then the sleeping lists; the last one takes its place. */
                obj_event(o, now);
                obj_list_sleep(e);
                i--;
            }
        } else {
            GridCar *c = &g_gcar[-2 - e];
            int cells[4];
            preal cg[3] = {c->cg[0], c->cg[1], c->cg[2]};
            cells_of(cg, c->r, cells);
            cells_add(e, cells, 1);
        }
    }
    g_st_us += (unsigned)(prof_now() - t0);
}

/* A pass owed when none ran for more than a tick (the cars' passes run them otherwise, a little before or after the
   session's clock of the frame). */
double objects_tick_due(double now) {
    if (!g_n) return 0;
    if (g_last_pass < -1.0e29 || g_last_pass > now + 0.05) g_last_pass = now;
    return g_last_pass + 0.05 <= now ? g_last_pass + 0.025 : 0;
}

/* ---------- contacts with a car (spec_collisions_joueur 12.1, 12.2; sub_59AC10) ---------- */

/* The query of a car's pass (sub_446940): the entries of the cells of the square p +- rq, x then z, each cell's awake
   ones then its sleeping ones, each once, the car itself left out; an object only when its sphere meets the query's.
   Cars as -2 - key (their sphere is the caller's). */
static int cb_candidates(int self, const float pf[3], float rq, int *out, int cap) {
    int c[4], x, z, i, n = 0;
    preal rr, p[3];
    to_preal(p, pf, 3);
    cells_of(p, rq, c);
    g_query++;
    for (x = c[0]; x <= c[1]; x++) {
        for (z = c[2]; z <= c[3]; z++) {
            const Cell *ce = &g_cell[8 * x + z];
            int pass;
            for (pass = 0; pass < 2; pass++) {
                const int *arr = pass ? ce->b : ce->a;
                int cnt = pass ? ce->nb : ce->na;
                for (i = 0; i < cnt && n < cap; i++) {
                    int e = arr[i];
                    if (e < 0) {
                        GridCar *gc = &g_gcar[-2 - e];
                        if (-2 - e == self || gc->seen == g_query) continue;
                        gc->seen = g_query;
                        out[n++] = e;
                    } else {
                        Obj *o = &g_obj[e];
                        preal d[3];
                        int k;
                        if (o->seen == g_query || o->s.gone) continue;
                        for (k = 0; k < 3; k++) d[k] = o->s.pos[k] - p[k];
                        rr = o->radius + rq;
                        if (dot3(d, d) > rr * rr) continue;
                        o->seen = g_query;
                        out[n++] = e;
                    }
                }
            }
        }
    }
    return n;
}

static int cb_kind(int obj) {
    return obj >= 0 && obj < g_n && !g_obj[obj].s.gone ? g_obj[obj].type : -1;
}

static int cb_body(int obj, PhysObjBody *b) {
    const Obj *o;
    if (obj < 0 || obj >= g_n) return 0;
    o = &g_obj[obj];
    to_float(b->pos, o->s.pos, 3);
    to_float(b->rot, o->s.rot, 9);
    to_float(b->vel, o->s.vel, 3);
    to_float(b->avel, o->s.avel, 3);
    memcpy(b->inertia, o->inertia, sizeof(b->inertia));
    b->mass = o->mass;
    return 1;
}

/* H inside the face a, b, c (normal nn = (c - a) x (b - a)) as the game tests it (sub_5DC310). */
static int tri_inside(const float *a, const float *b, const float *c, const preal nn[3], const preal h[3]) {
    const float *v[3];
    preal ax = PR_FABS(nn[0]), ay = PR_FABS(nn[1]), az = PR_FABS(nn[2]), sg;
    int i, j, k, e;
    v[0] = a;
    v[1] = b;
    v[2] = c;
    if (ay >= ax) i = az >= ay ? 2 : 1;
    else i = az >= ax ? 2 : 0;
    sg = nn[i] > 0 ? PR(1.0) : -PR(1.0);
    j = (i + 1) % 3;
    k = (i + 2) % 3;
    for (e = 0; e < 3; e++) {
        const float *p = v[e], *q = v[(e + 1) % 3];
        preal cr = (q[j] - p[j]) * (h[k] - p[k]) - (q[k] - p[k]) * (h[j] - p[j]);
        if (sg * cr > 0) return 0;
    }
    return 1;
}

/* Segments from st (one start) to ends[] against an object's CollTarget triangles at its pose (sub_5DC880): one-sided,
   the last cut in the triangles' order kept for a segment. Fills hp, hn (world) of the segments cut; their mask. */
static unsigned obj_cut(const Obj *o, const preal st[3], const preal (*ends)[3], int n, preal (*hp)[3], preal (*hn)[3]) {
    preal sl[3], q[3], fl[32][3];
    unsigned mask = 0;
    int t, j, k;
    if (!o->tri || o->nt <= 0 || n > 32) return 0;
    for (k = 0; k < 3; k++) q[k] = st[k] - o->s.pos[k];
    to_body(o->s.rot, q, sl);
    for (j = 0; j < n; j++) {
        for (k = 0; k < 3; k++) q[k] = ends[j][k] - o->s.pos[k];
        to_body(o->s.rot, q, fl[j]);
    }
    for (t = 0; t < o->nt; t++) {
        const float *a = o->tv + o->tri[t * 3] * 3, *b = o->tv + o->tri[t * 3 + 1] * 3, *c = o->tv + o->tri[t * 3 + 2] * 3;
        preal e1[3], e2[3], nn[3], ds, len;
        for (k = 0; k < 3; k++) {
            e1[k] = c[k] - a[k];
            e2[k] = b[k] - a[k];
        }
        cross3(e1, e2, nn);
        len = PR_SQRT(dot3(nn, nn));
        if (!(len > PR(1.0e-12))) continue;
        for (k = 0; k < 3; k++) nn[k] /= len;
        ds = nn[0] * (sl[0] - a[0]) + nn[1] * (sl[1] - a[1]) + nn[2] * (sl[2] - a[2]);
        if (!(ds > 0)) continue;
        for (j = 0; j < n; j++) {
            preal df = nn[0] * (fl[j][0] - a[0]) + nn[1] * (fl[j][1] - a[1]) + nn[2] * (fl[j][2] - a[2]), u, h[3];
            if (!(df < 0)) continue;
            u = ds - df >= PR(1.0e-9) ? ds / (ds - df) : PR(0.0);
            for (k = 0; k < 3; k++) h[k] = sl[k] + u * (fl[j][k] - sl[k]);
            if (!tri_inside(a, b, c, nn, h)) continue;
            to_world(o->s.rot, h, hp[j]);
            for (k = 0; k < 3; k++) hp[j][k] += o->s.pos[k];
            to_world(o->s.rot, nn, hn[j]);
            mask |= 1u << j;
        }
    }
    return mask;
}

/* A sign (spec 12.2; sub_441A70 case 2): the car's segments, started 0.025 s of the sign's speed ahead, against its
   triangles. */
static unsigned cb_cut(const PhysObjCar *car, int obj, float (*hp)[3], float (*hn)[3]) {
    const Obj *o;
    preal st[3], ends[32][3], p[32][3], q[32][3];
    unsigned mask;
    int k, j;
    if (obj < 0 || obj >= g_n || !car->s || car->n <= 0 || car->n > 32) return 0;
    o = &g_obj[obj];
    for (k = 0; k < 3; k++) st[k] = car->s[k] + PR(0.025) * o->s.vel[k];
    for (j = 0; j < car->n; j++) to_preal(ends[j], car->ends[j], 3);
    mask = obj_cut(o, st, (const preal (*)[3])ends, car->n, p, q);
    for (j = 0; j < car->n; j++) {
        if (!(mask >> j & 1)) continue;
        to_float(hp[j], p[j], 3);
        to_float(hn[j], q[j], 3);
    }
    return mask;
}

/* Cone, post, wheel, wing, part (spec 12.1; sub_59AC10): the object's centre within the car's box widened by the
   object's radius; then the vertices of its first mesh, in the car's frame from the CG, strictly inside the box; the
   nearest the CG is kept. Push: from that vertex towards the CG's far side, R_grid - distance (R_grid = R_max + 0.1 m),
   plus the way out through the nearer of the x and z faces; depth 10 % of it, the normal the push (up without one),
   the car pushed along it; C the vertex less the depth along it. The impulse: the car's point speed along the surface
   (no wheel) less the object's whole speed, held to 1 m/s; mu 0.2; both effective masses. */
static int cb_vertex(const PhysObjCar *car, int obj, PhysObjContact *q) {
    const Obj *o;
    preal best = PR(3.4028235e38), qb[3] = {0, 0, 0}, d, len, push[3], dir[3], no[3], ql[3], dv[3], ex, ez;
    preal rc[3], ro[3], u[3], uo[3], w[3], vn, kk, jn, pv[3];
    /* The car's side and the record are floats (the interface, PhysObjCar, PhysObjContact): taken in the state's reals. */
    preal ccg[3], crot[9], cvel[3], cavel[3], qc[3], qn[3], qe[3];
    int i, k, found = 0;
    if (obj < 0 || obj >= g_n) return 0;
    o = &g_obj[obj];
    if (!o->v || o->nv <= 0) return 0;
    to_preal(ccg, car->cg, 3);
    to_preal(crot, car->rot, 9);
    to_preal(cvel, car->vel, 3);
    to_preal(cavel, car->avel, 3);
    for (k = 0; k < 3; k++) dv[k] = o->s.pos[k] - ccg[k];
    to_body(crot, dv, ql);
    for (k = 0; k < 3; k++) {
        if (car->lo[k] - o->radius > ql[k] || ql[k] > car->hi[k] + o->radius) return 0;
    }
    for (i = 0; i < o->nv; i++) {
        preal vw[3];
        to_world_g(o->s.rot, o->v + i * 3, vw);
        for (k = 0; k < 3; k++) dv[k] = vw[k] + o->s.pos[k] - ccg[k];
        to_body(crot, dv, ql);
        if (!(ql[0] > car->lo[0] && car->hi[0] > ql[0] && ql[1] > car->lo[1] && car->hi[1] > ql[1] && ql[2] > car->lo[2] && car->hi[2] > ql[2]))
            continue;
        d = dot3(ql, ql);
        if (best > d) {
            best = d;
            memcpy(qb, ql, sizeof(qb));
            found = 1;
        }
    }
    if (!found) return 0;
    memset(q, 0, sizeof(*q));
    d = PR_SQRT(best);
    len = car->rmax + PR(0.1) - d;
    if (len < 0) len = 0;
    for (k = 0; k < 3; k++) push[k] = d > 0 ? -qb[k] * (len / d) : -qb[k];
    ex = qb[0] >= 0 ? car->hi[0] - qb[0] : qb[0] - car->lo[0];
    ez = qb[2] >= 0 ? car->hi[2] - qb[2] : qb[2] - car->lo[2];
    if (ez <= ex) push[2] += qb[2] >= 0 ? -ez : ez;
    else push[0] += qb[0] >= 0 ? -ex : ex;
    for (k = 0; k < 3; k++) push[k] *= PR(0.1);
    len = PR_SQRT(dot3(push, push));
    q->delta = len;
    if (len > 0) {
        for (k = 0; k < 3; k++) dir[k] = push[k] / len;
    } else {
        dir[0] = dir[2] = 0;
        dir[1] = PR(1.0);
    }
    to_world(crot, dir, no);
    for (k = 0; k < 3; k++) {
        ql[k] = qb[k] - push[k];
    }
    to_world(crot, ql, qc);
    for (k = 0; k < 3; k++) {
        qc[k] += ccg[k];
        qn[k] = no[k];
        rc[k] = qc[k] - ccg[k];
        ro[k] = qc[k] - o->s.pos[k];
    }
    cross3(cavel, rc, u);
    for (k = 0; k < 3; k++) u[k] += cvel[k];
    obj_point_vel(o, qc, uo);
    vn = dot3(u, qn) - dot3(uo, qn);
    kk = point_k(car->mass, car->inertia, crot, rc, qn) + point_k(o->mass, o->inertia, o->s.rot, ro, qn);
    {
        preal un = dot3(u, qn);
        for (k = 0; k < 3; k++) w[k] = u[k] - un * qn[k] - uo[k];
    }
    q->slide = PR_SQRT(dot3(w, w));
    if (dot3(w, w) > PR(1.0)) {
        preal s = PR(1.0) / PR_SQRT(dot3(w, w));
        for (k = 0; k < 3; k++) w[k] *= s;
    }
    jn = vn < 0 && kk > 0 ? -vn / kk : 0;
    for (k = 0; k < 3; k++) pv[k] = jn * qn[k] - PR(0.2) * jn * w[k];
    q->j = PR_SQRT(dot3(pv, pv));
    for (k = 0; k < 3; k++) qe[k] = q->j > 0 ? pv[k] / q->j : 0;
    q->fric = PR(0.2) * jn * PR_SQRT(dot3(w, w));
    q->meff = kk > 0 ? PR(1.0) / kk : 0;
    q->vn = vn;
    q->share = car->mass > 0 ? o->mass / (car->mass + o->mass) : PR(1.0);
    to_float(q->c, qc, 3);
    to_float(q->n, qn, 3);
    to_float(q->e, qe, 3);
    q->obj = obj;
    q->feeler = -1;
    q->kind = o->type;
    return 1;
}

/* The object's side of a car's record (sub_444000 for the object): the opposite impulse at the point (it wakes), and its
   part of the depth along -n, once the car's records are done. */
static void cb_react(const PhysObjContact *c, float j, float delta) {
    Obj *o;
    preal imp[3], cc[3], cn[3];
    int k;
    if (!c || c->obj < 0 || c->obj >= g_n) return;
    o = &g_obj[c->obj];
    if (o->s.gone) return;
    to_preal(cc, c->c, 3);
    to_preal(cn, c->n, 3);
    for (k = 0; k < 3; k++) imp[k] = -j * c->e[k];
    if (j > 0) obj_hit(c->obj, imp, cc, g_now);
    obj_move(o, cn, -delta * (PR(1.0) - c->share));
}

static void cb_launch(int car, int type, int index, const float coll[7], const float pos[3], const float rot[9], const float vel[3],
                      const float spin[3]);
static const PhysObjects k_phys = {cb_candidates, cb_kind, cb_body, cb_cut, cb_vertex, cb_react, cb_launch};

const PhysObjects *objects_phys(void) {
    return &k_phys;
}

/* ---------- objects against objects (sub_557A60, sub_557E50) ----------
   Each object of the awake list (those woken meanwhile too) meets, in the grid's order, the objects within
   max(0.05 |v|, its reach) of it: its segments (the travel one from 0.025 s of the speed difference ahead, the others
   from its origin to its points) against the other's CollTarget triangles. A record per segment cut: C = (H + F) / 2,
   the face's normal, depth (H - F).n; the whole speed difference held to 1 m/s, mu 0.25, both effective masses; 16 at
   most. Shared (max / sum), the impulses to both, then the depth by the masses. */
typedef struct OORec {
    int other, k;
    preal c[3], n[3], delta, j, e[3];
} OORec;

static void obj_pass_one(int ai, double now) {
    Obj *a = &g_obj[ai];
    OORec rec[OBJ_RECS];
    preal reach, p[3], jmax = 0, jsum = 0, dmax = 0, dsum = 0, ends[OBJ_PTS][3];
    int cq[4], x, z, i, n = 0, k, m;
    if (a->s.gone || a->npts <= 0) return;
    reach = PR(0.05) * PR_SQRT(dot3(a->s.vel, a->s.vel));
    if (reach < a->reach) reach = a->reach;
    memcpy(p, a->s.pos, sizeof(p));
    if (a->type == OBJ_WHEEL) wheel_points(a, a->s.rot);
    for (k = 0; k < a->npts; k++) {
        to_world_g(a->s.rot, a->pts[k], ends[k]);
        for (m = 0; m < 3; m++) ends[k][m] += p[m];
    }
    cells_of(p, reach, cq);
    g_query++;
    for (x = cq[0]; x <= cq[1]; x++) {
        for (z = cq[2]; z <= cq[3]; z++) {
            const Cell *ce = &g_cell[8 * x + z];
            int pass;
            for (pass = 0; pass < 2; pass++) {
                const int *arr = pass ? ce->b : ce->a;
                int cnt = pass ? ce->nb : ce->na;
                for (i = 0; i < cnt; i++) {
                    int e = arr[i];
                    Obj *b;
                    preal d[3], rr, hp[OBJ_PTS][3], hn[OBJ_PTS][3], st[3], dvl[3];
                    unsigned cut;
                    if (e < 0 || e == ai) continue;
                    b = &g_obj[e];
                    if (b->seen == g_query || b->s.gone) continue;
                    for (k = 0; k < 3; k++) d[k] = b->s.pos[k] - p[k];
                    rr = b->radius + reach;
                    if (dot3(d, d) > rr * rr) continue;
                    b->seen = g_query;
                    if (!b->tri) continue;
                    /* The travel segment: from 0.025 s of the speed difference ahead (in the object's frame) to the origin. */
                    for (k = 0; k < 3; k++) {
                        dvl[k] = PR(0.025) * (b->s.vel[k] - a->s.vel[k]);
                        st[k] = p[k] + dvl[k];
                    }
                    cut = obj_cut(b, st, (const preal (*)[3])ends, 1, hp, hn);
                    if (a->npts > 1) cut |= obj_cut(b, p, (const preal (*)[3])(ends + 1), a->npts - 1, hp + 1, hn + 1) << 1;
                    for (k = 0; k < a->npts && n < OBJ_RECS; k++) {
                        OORec *r = &rec[n];
                        preal ua[3], ub[3], w[3], vn, kk, jn, pv[3], ra[3], rb[3], fv[3];
                        if (!(cut >> k & 1)) continue;
                        r->other = e;
                        r->k = k;
                        for (m = 0; m < 3; m++) {
                            r->c[m] = PR(0.5) * (hp[k][m] + ends[k][m]);
                            r->n[m] = hn[k][m];
                            fv[m] = hp[k][m] - ends[k][m];
                            ra[m] = r->c[m] - a->s.pos[m];
                            rb[m] = r->c[m] - b->s.pos[m];
                        }
                        r->delta = dot3(fv, r->n);
                        obj_point_vel(a, r->c, ua);
                        obj_point_vel(b, r->c, ub);
                        vn = dot3(ua, r->n) - dot3(ub, r->n);
                        kk = point_k(a->mass, a->inertia, a->s.rot, ra, r->n) + point_k(b->mass, b->inertia, b->s.rot, rb, r->n);
                        for (m = 0; m < 3; m++) w[m] = ua[m] - ub[m];
                        if (dot3(w, w) > PR(1.0)) {
                            preal s = PR(1.0) / PR_SQRT(dot3(w, w));
                            for (m = 0; m < 3; m++) w[m] *= s;
                        }
                        jn = vn < 0 && kk > 0 ? -vn / kk : 0;
                        for (m = 0; m < 3; m++) pv[m] = jn * r->n[m] - PR(0.25) * jn * w[m];
                        r->j = PR_SQRT(dot3(pv, pv));
                        for (m = 0; m < 3; m++) r->e[m] = r->j > 0 ? pv[m] / r->j : 0;
                        n++;
                    }
                }
            }
        }
    }
    if (!n) return;
    for (i = 0; i < n; i++) {
        if (rec[i].j > jmax) jmax = rec[i].j;
        jsum += rec[i].j;
        if (rec[i].delta > dmax) dmax = rec[i].delta;
        dsum += rec[i].delta;
    }
    if (n > 1) {
        preal sj = jsum > 0 ? jmax / jsum : PR(1.0), sd = dsum > 0 ? dmax / dsum : PR(1.0);
        for (i = 0; i < n; i++) {
            rec[i].j *= sj;
            rec[i].delta *= sd;
        }
    }
    for (i = 0; i < n; i++) {
        preal imp[3];
        for (k = 0; k < 3; k++) imp[k] = rec[i].j * rec[i].e[k];
        obj_hit(ai, imp, rec[i].c, now);
        for (k = 0; k < 3; k++) imp[k] = -imp[k];
        obj_hit(rec[i].other, imp, rec[i].c, now);
    }
    for (i = 0; i < n; i++) {
        Obj *b = &g_obj[rec[i].other];
        preal s = rec[i].delta * a->mass / (b->mass + a->mass);
        obj_move(a, rec[i].n, rec[i].delta - s);
        obj_move(b, rec[i].n, -s);
    }
}

void objects_pass(double now) {
    uint64_t t0 = prof_now();
    int i;
    g_now = now;
    for (i = 0; i < g_nwake; i++) {
        if (g_wake[i] >= 0) obj_pass_one(g_wake[i], now);
    }
    g_st_us += (unsigned)(prof_now() - t0);
}

/* ---------- the cars' parts (spec_circuits 4.9; sub_445A50, sub_443510, sub_4418D0, sub_444220) ---------- */

static ObjPartSource g_part_src;
static ObjSlotCar g_slot_car;

void objects_set_part_source(ObjPartSource src, ObjSlotCar car_of_slot) {
    g_part_src = src;
    g_slot_car = car_of_slot;
}

/* The object of a car's piece set up from the car's instance (sub_443510 on it): its mesh, its values (the type's at the
   first time, else those it had) under the GDB's keys (the type's, then the instance's name), its contact points from
   them (the object's reset, vt[0]); then, when given, the damage file's seven values over them (sub_4418D0). The same
   object comes back for the same piece, in the lists it was in. -1 when the car has no such instance. pivot gets where
   its instance was (its grid centre until the next pass, sub_441730): the instance's pivot on the car the first time,
   its last place after. */
static int obj_part_make(int car, int type, int index, const float coll[7], float pivot[3]) {
    ObjPartMesh m;
    Obj *o, keep;
    int id = -1, i, k, again;
    if (!g_part_src || type < OBJ_WHEEL || type > OBJ_PART) return -1;
    memset(&m, 0, sizeof(m));
    if (!g_part_src(car, type, index, &m) || (!m.nbig && !m.nfirst)) return -1;
    for (i = g_track_n; i < g_n; i++) {
        if (g_obj[i].car == car && g_obj[i].type == type && g_obj[i].index == index) {
            id = i;
            break;
        }
    }
    again = id >= 0;
    if (again) {
        o = &g_obj[id];
        if (pivot) {
            if (o->s.used) to_float(pivot, o->s.pos, 3);
            else memcpy(pivot, m.pivot, 3 * sizeof(float));
        }
        obj_free_mesh(o);
        keep = *o;
        memset(o, 0, sizeof(*o));
        /* Its place in the lists and its values stay. */
        o->wake_at = keep.wake_at;
        o->list = keep.list;
        memcpy(o->cell, keep.cell, sizeof(o->cell));
        o->s = keep.s;
    } else {
        o = obj_new();
        if (!o) return -1;
        id = g_n++;
        {
            /* The instant replay keeps its state too (a track without objects had no buffer). */
            ObjState *grown = realloc(g_saved, (size_t)g_cap * sizeof(ObjState));
            if (grown) g_saved = grown;
        }
        if (pivot) memcpy(pivot, m.pivot, 3 * sizeof(float));
        o->s.wp = -1;
        o->s.life_end = 1.0e30;
    }
    o->car = car;
    o->index = index;
    o->type = type;
    /* Its number in the replay: vehicle slot x 4 + wheel, x 2 + wing, x 12 + DEBRIS (none without a slot); a half the air
       tore off (~Part Torn Off By The Air, the port's event: replay_chunk), (slot x 14 + its piece) x 2 + its half - 1. */
    if (index >= PHYS_CHUNK)
        o->number = m.slot < 0 ? -1 : (m.slot * 14 + (type == OBJ_WING ? 0 : 2) + index % PHYS_CHUNK) * 2 + index / PHYS_CHUNK - 1;
    else
        o->number = m.slot < 0 ? -1 : type == OBJ_WHEEL ? m.slot * 4 + index : type == OBJ_WING ? m.slot * 2 + index : m.slot * 12 + index;
    str_copy(o->name, sizeof(o->name), m.name ? m.name : "");
    o->shadow = m.shadow;
    if (m.nfirst > 0) {
        o->v = malloc((size_t)m.nfirst * 3 * sizeof(float));
        if (o->v) {
            memcpy(o->v, m.first, (size_t)m.nfirst * 3 * sizeof(float));
            o->nv = m.nfirst;
        }
    }
    if (m.nbig > 0) {
        o->big = malloc((size_t)m.nbig * 3 * sizeof(float));
        if (o->big) {
            memcpy(o->big, m.big, (size_t)m.nbig * 3 * sizeof(float));
            o->nbig = m.nbig;
        }
    }
    memcpy(o->lo, m.lo, sizeof(o->lo));
    memcpy(o->hi, m.hi, sizeof(o->hi));
    o->radius = m.grid_r;
    obj_defaults(o, type);
    if (again) {
        o->mass = keep.mass;
        memcpy(o->inertia, keep.inertia, sizeof(o->inertia));
        o->spring = keep.spring;
        o->damper = keep.damper;
        o->mu = keep.mu;
    }
    gdb_override(o, k_prefix[type]);
    gdb_override(o, o->name);
    if (type == OBJ_WHEEL) obj_wheel_shape(o);
    else obj_mesh_points(o);
    if (coll) {
        o->mass = coll[0];
        for (k = 0; k < 3; k++) o->inertia[k] = coll[1 + k];
        o->spring = coll[4];
        o->damper = coll[5];
        o->mu = coll[6];
    }
    return id;
}

/* Into the awake list (sub_443E00) when not in it: out of the sleeping lists, into the awake ones at the cells of c. */
static void obj_part_wake(int id, const preal c[3]) {
    Obj *o = &g_obj[id];
    if (o->wake_at >= 0) return;
    wake_push(id);
    if (o->list == 2) cells_drop(id, 0);
    cells_of(c, o->radius, o->cell);
    cells_add(id, o->cell, 1);
    o->list = 1;
}

/* A piece knocked off (physics.c through PhysObjects.launch; sub_445A50, sub_444220): its life ends Parts Duration (PLR,
   1 000 s) from now, its last stop is now and its hold runs from now (set before the state, nothing goes to the replay:
   the replay has the piece from its first stop); it takes the launch state and joins the awake list at once. */
static void cb_launch(int car, int type, int index, const float coll[7], const float pos[3], const float rot[9], const float vel[3],
                      const float spin[3]) {
    float c0[3];
    preal c0p[3], w[3];
    int id = obj_part_make(car, type, index, coll, c0);
    Obj *o;
    if (id < 0) return;
    o = &g_obj[id];
    o->s.used = 1;
    o->s.gone = 0;
    o->s.wp = -1;
    o->s.life_end = g_now + settings_value("Parts Duration", PR(1000.0));
    o->s.hit_t = g_now;
    o->s.hold_end = g_now + o->hold;
    o->s.last_ev = g_now;
    /* Launched (spec_replay 10.2: the state 2 of its first event). */
    o->s.rp_state = 2;
    to_preal(o->s.pos, pos, 3);
    to_preal(o->s.old, pos, 3);
    to_preal(o->s.rot, rot, 9);
    to_preal(o->s.vel, vel, 3);
    /* The spin given, the angular momentum from it with the axes just set (sub_444220: the pose, then sub_624710). */
    to_preal(w, spin, 3);
    set_spin(o, w);
    memcpy(o->pos0, pos, sizeof(o->pos0));
    to_preal(c0p, c0, 3);
    obj_part_wake(id, c0p);
    /* A wake (sub_443E00) for the counts. */
    g_st_hits++;
}

int objects_part_of(int car, int type, int index) {
    int i;
    for (i = g_track_n; i < g_n; i++) {
        const Obj *o = &g_obj[i];
        if (o->car == car && o->type == type && o->index == index && o->s.used && !o->s.gone) return i;
    }
    return -1;
}

void objects_parts_drop(int car) {
    int i;
    for (i = g_track_n; i < g_n; i++) {
        Obj *o = &g_obj[i];
        if (o->car != car || !o->s.used) continue;
        obj_unlist(i);
        o->s.used = 0;
        o->s.gone = 1;
    }
}

/* Each frame of a recording (sub_441F00): every awake object once a quarter of a second, else those moved since their
   last event. */
static double g_rp_all_t = -1.0e30;

void objects_replay_frame(double now) {
    int i;
    if (!g_record) return;
    if (fabs(now - g_rp_all_t) > 0.25) {
        g_rp_all_t = now;
        for (i = 0; i < g_nwake; i++) {
            if (g_wake[i] >= 0) obj_event(&g_obj[g_wake[i]], now);
        }
        return;
    }
    for (i = 0; i < g_nwake; i++) {
        int e = g_wake[i];
        if (e >= 0 && g_obj[e].s.rp_state != 1) obj_event(&g_obj[e], now);
    }
}

/* ---------- instant replay and playback ---------- */

static int g_saved_n;

void objects_save(void) {
    int i;
    if (!g_saved) return;
    for (i = 0; i < g_n; i++) {
        g_saved[i] = g_obj[i].s;
        g_saved[i].awake = g_obj[i].wake_at >= 0;
    }
    g_saved_n = g_n;
}

/* The live state back: each object in the list it was in. */
void objects_restore(void) {
    int i;
    if (!g_saved) return;
    for (i = 0; i < g_n && i < g_saved_n; i++) {
        int now_awake = g_obj[i].wake_at >= 0;
        g_obj[i].s = g_saved[i];
        if (g_obj[i].s.gone) {
            obj_unlist(i);
        } else if (g_obj[i].s.awake && !now_awake) {
            obj_list_awake(i);
        } else if (!g_obj[i].s.awake && now_awake) {
            obj_list_sleep(i);
        } else if (!g_obj[i].s.awake && g_obj[i].list == 2) {
            cells_drop(i, 0);
            obj_list_asleep(i);
        }
    }
}

void objects_scan_begin(int mode) {
    int i;
    for (i = 0; i < g_n; i++) g_obj[i].s.ev_t = mode == 2 ? 1.0e30 : -1.0e30;
}

/* An event puts the object back in the recorded state and wakes it (sub_444220); its physics plays it on to the next
   one. A state at 1e9 m is a removal. A car's piece not in the awake list is first set up again from the car's instance
   (sub_445660 -> sub_443510: the type's and the GDB's values, not the damage file's). */
static void obj_take_event(int id, const ReplayObject *r, double now, int mode);

void objects_replay_event(int type, const void *data, int size, double now, int mode) {
    static const int per[OBJ_TYPES] = {1, 1, 1, 4, 2, 12};
    ReplayObject r;
    int i, id = -1;
    if (type < 0 || type >= OBJ_TYPES || !replay_object_read(data, size, &r)) return;
    for (i = 0; i < g_n && id < 0; i++) {
        const Obj *q = &g_obj[i];
        /* (A half the air tore off has its own numbers: objects_replay_chunk.) */
        if (q->car >= 0 && q->index >= PHYS_CHUNK) continue;
        if (q->type == type && (q->car >= 0 ? q->number : k_reserved[type] + q->number) == r.number) id = i;
    }
    if (mode == 0 && type >= OBJ_WHEEL && r.number >= 0 && r.number < k_reserved[type] && g_slot_car &&
        (id < 0 || g_obj[id].wake_at < 0)) {
        int car = g_slot_car(r.number / per[type]);
        if (car >= 0) id = obj_part_make(car, type, r.number % per[type], 0, 0);
        if (id >= 0) g_obj[id].s.used = 1;
    }
    obj_take_event(id, &r, now, mode);
}

/* ~Part Torn Off By The Air (port.h): a half's event (REPLAY_EV_CHUNK), as an object's; its number (slot x 14 + piece) x 2
   + half - 1 sets it up from its car's instance when it is not in the awake list. */
void objects_replay_chunk(const void *data, int size, double now, int mode) {
    ReplayObject r;
    int i, id = -1;
    if (!replay_object_read(data, size, &r) || r.number < 0) return;
    for (i = g_track_n; i < g_n && id < 0; i++) {
        const Obj *q = &g_obj[i];
        if (q->car >= 0 && q->index >= PHYS_CHUNK && q->number == r.number) id = i;
    }
    if (mode == 0 && g_slot_car && (id < 0 || g_obj[id].wake_at < 0)) {
        int piece = (r.number / 2) % 14, half = r.number % 2 + 1, car = g_slot_car(r.number / 28);
        if (car >= 0) id = obj_part_make(car, piece < 2 ? OBJ_WING : OBJ_PART, (piece < 2 ? piece : piece - 2) + PHYS_CHUNK * half, 0, 0);
        if (id >= 0) g_obj[id].s.used = 1;
    }
    obj_take_event(id, &r, now, mode);
}

/* The object id takes a replay's event (its recorded state, below). */
static void obj_take_event(int id, const ReplayObject *rp, double now, int mode) {
    ReplayObject r = *rp;
    Obj *o;
    if (id < 0 || (g_obj[id].car >= 0 && !g_obj[id].s.used)) return;
    o = &g_obj[id];
    if (mode == 1 && r.t < o->s.ev_t) return;
    if (mode == 2 && r.t > o->s.ev_t) return;
    o->s.ev_t = r.t;
    to_preal(o->s.pos, r.pos, 3);
    to_preal(o->s.rot, r.rot, 9);
    to_preal(o->s.vel, r.vel, 3);
    {
        preal w[3];
        to_preal(w, r.spin, 3);
        set_spin(o, w);
    }
    to_preal(o->s.old, r.pos, 3);
    /* A removed object is at 1e9 m; the game's packing holds its height at 4 096 m (spec_replay 10.2). */
    o->s.gone = r.pos[1] >= 4095.0f;
    if (o->s.gone) {
        obj_unlist(id);
        return;
    }
    obj_list_awake(id);
    o->s.hold_end = now + o->hold;
    o->s.hit_t = now;
    o->s.wp = -1;
}

/* Port test tool (test word "conehit"): the track's first object of the type set down at (x, z), its base on the
   ground, still and asleep; its id, -1 none. */
int objects_test_drop(int type, float x, float z) {
    float gy, n[3];
    const TrackTerrain *t = 0;
    int i, tri = 0;
    for (i = 0; i < g_track_n; i++) {
        Obj *o = &g_obj[i];
        if (o->type != type || o->s.gone) continue;
        if (!track_ground(x, 1000.0f, z, 0.0f, &tri, &gy, n, &t)) return -1;
        obj_unlist(i);
        obj_place(o);
        o->s.pos[0] = x;
        o->s.pos[1] = gy + (t ? t->sink : 0.0f) - o->lo[1] + 0.02f;
        o->s.pos[2] = z;
        memcpy(o->s.old, o->s.pos, sizeof(o->s.old));
        obj_list_asleep(i);
        return i;
    }
    return -1;
}

/* Port test tool: an object's state for the log. */
int objects_test_state(int id, float pos[3], float up[3], float *speed, int *awake) {
    const Obj *o;
    if (id < 0 || id >= g_n) return 0;
    o = &g_obj[id];
    to_float(pos, o->s.pos, 3);
    to_float(up, o->s.rot + 3, 3);
    *speed = (float)PR_SQRT(dot3(o->s.vel, o->s.vel));
    *awake = o->wake_at >= 0;
    return 1;
}

int objects_take_unfinite(void) {
    int n = g_st_unfinite;
    g_st_unfinite = 0;
    return n;
}

void objects_stats(int *awake, int *hits, int *removed, unsigned *us) {
    int i, n = 0;
    for (i = 0; i < g_nwake; i++) n += g_wake[i] >= 0;
    if (awake) *awake = n;
    if (hits) *hits = g_st_hits;
    if (removed) *removed = g_st_removed;
    if (us) *us = g_st_us;
    g_st_hits = g_st_removed = 0;
    g_st_us = 0;
}
