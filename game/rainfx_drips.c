/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The drops leaving the wet cars (~Rain Car Drips): the port's own, after a clean-room behaviour spec of a known rain
   effect (docs/PORTING.md "Rain on the cars (the port's own, after a clean-room spec)", the spec's 12.2). Not the game's:
   rFactor 1.255 has no water on its cars. Drawing only: they read the weather, the cars' drawn places and wetness maps,
   the water under the wheels and the drops leaving the open glass, write nothing the simulation reads, draw from their
   own sequence (never the game's), send nothing over the network. The tyres' own water (the tread's throw, the wake, the
   rooster tail) is ~Spray Drops' (splash.c): not drawn again here. */
#include "rainfx.h"

#include "common.h"
#include "gfx.h"
#include "glview.h"
#include "port.h"
#include "prof.h"
#include "shaders.h"
#include "sky.h"
#include "track.h"
#include "water.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DR_CAP 2000          /* the spec's limit of the cars' drops */
#define DR_RINGS 512         /* the rings on the ground at once */
#define DR_SLOTS 136         /* the draw ids -2 .. 133 */
#define DR_NEAR 32           /* the cars of a frame kept (the nearest to the eye) */
#define DR_REACH 20.0f       /* the cars that shed drops: within this of the eye (m) */
#define DR_STEP (1.0f / 120.0f) /* the spec's quantities are per 1/120 s (12.0) */
#define DR_BODY_PTS 512      /* a model's points on its surfaces facing up, under 0.8 m */
#define DR_EDGE_PTS 256      /* a model's points on its edges */
#define DR_VF 9              /* floats a vertex: position, normal, colour, uv */
#define DR_PEND 128          /* the drops blown off the open glass waiting for the next step */

struct RainDripModel {
    int nbody, nedge;
    float body[DR_BODY_PTS][6];   /* place, outward normal (car space) */
    float edge[DR_EDGE_PTS][6];   /* place, the outward way off the edge */
    float wheel[4][4];            /* each wheel's centre and radius (car space; radius 0: none) */
    float lo_y;                   /* the model's lowest point (its ground) */
};

typedef struct Drip {
    float p[3], v[3];
    float life, rate, age, r;     /* its life (1 at birth), its fall a second, its age (s), its radius (m) */
    float src_v[3];               /* the velocity of the car it left (its streak is the velocity against it) */
    float ground[4];              /* the road's plane under the car it left: n, d (n.p = d) */
    float seed;
    float key;                    /* its distance to the eye squared (the sort) */
} Drip;

typedef struct Ring {
    float p[3], n[3];
    float age;
} Ring;

typedef struct DripCar {
    int id;
    const RainDripModel *m;
    float pos[3], rot[9], vel[3];
    float dist, speed;
} DripCar;

typedef struct DripSlot {
    float pos[3], vel[3];
    double clock;          /* the sky's clock of its last place */
    float owe;             /* the emission's time owed (s) */
    float wacc[4];         /* each wheel's water carried (the spec's accumulator) */
    float ground[4];
    int kin, have_ground;
} DripSlot;

static struct {
    Drip d[DR_CAP];
    int n;
    Ring ring[DR_RINGS];
    int nring;
    DripSlot slot[DR_SLOTS];
    DripCar car[DR_NEAR];
    int ncar;
    double car_clock;      /* the frame the cars were taken in */
    double step_clock;     /* the frame the drops were moved on */
    float pend[DR_PEND][7]; /* the open glass's drops: place, velocity (world), the car's slot */
    int npend;
    uint32_t rng;
    int tried, ok;
    unsigned buf;
    float *v;
    uint16_t *idx;
    int vcap;
    uint64_t us;
    unsigned frames, born, rings_born, drawn, from_glass;
    unsigned born_frame;
} D = {.rng = 0x7D1C3A95u};

static float sat(float x) {
    return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
}

/* The drips' own sequence (xorshift32), never the game's. */
static float dr_rnd(void) {
    D.rng ^= D.rng << 13;
    D.rng ^= D.rng >> 17;
    D.rng ^= D.rng << 5;
    return (float)(D.rng >> 8) * (1.0f / 16777216.0f);
}

static float dot3(const float *a, const float *b) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* car space -> world (the rows of rot are the car's axes) */
static void to_world(const float *pos, const float *rot, const float *c, float *w) {
    int k;
    for (k = 0; k < 3; k++) w[k] = (pos ? pos[k] : 0.0f) + rot[k] * c[0] + rot[3 + k] * c[1] + rot[6 + k] * c[2];
}

/* ---- the model's sources (made once at its load) ---- */

/* A model's own sequence for its points (the same points at each load). */
static uint32_t mrng_next(uint32_t *s) {
    *s ^= *s << 13;
    *s ^= *s >> 17;
    *s ^= *s << 5;
    return *s;
}

static float mrng_unit(uint32_t *s) {
    return (float)(mrng_next(s) >> 8) * (1.0f / 16777216.0f);
}

typedef struct EdgeKey {
    int32_t a[3], b[3];
    int tri;
    int used;
} EdgeKey;

static void qpos(const float *p, int32_t *q) {
    int k;
    for (k = 0; k < 3; k++) q[k] = (int32_t)lrintf(p[k] * 1000.0f);
}

static uint32_t edge_hash(const int32_t *a, const int32_t *b) {
    uint32_t h = 2166136261u;
    int k;
    for (k = 0; k < 3; k++) h = (h ^ (uint32_t)a[k]) * 16777619u;
    for (k = 0; k < 3; k++) h = (h ^ (uint32_t)b[k]) * 16777619u;
    return h;
}

/* an edge's two ends in a fixed order (the same edge from either triangle) */
static void edge_order(int32_t *a, int32_t *b) {
    int k;
    for (k = 0; k < 3; k++) {
        if (a[k] < b[k]) return;
        if (a[k] > b[k]) break;
    }
    if (k < 3) {
        int32_t t[3];
        memcpy(t, a, sizeof(t));
        memcpy(a, b, sizeof(t));
        memcpy(b, t, sizeof(t));
    }
}

static void tri_normal(const float *a, const float *b, const float *c, float *n, float *area) {
    float u[3], w[3], l;
    int k;
    for (k = 0; k < 3; k++) {
        u[k] = b[k] - a[k];
        w[k] = c[k] - a[k];
    }
    n[0] = u[1] * w[2] - u[2] * w[1];
    n[1] = u[2] * w[0] - u[0] * w[2];
    n[2] = u[0] * w[1] - u[1] * w[0];
    l = sqrtf(dot3(n, n));
    *area = 0.5f * l;
    if (l > 1e-12f)
        for (k = 0; k < 3; k++) n[k] /= l;
}

static int in_wheel(const RainDripModel *m, const float *p) {
    int w;
    for (w = 0; w < 4; w++) {
        float d[3], r = m->wheel[w][3] * 1.05f;
        int k;
        if (!(m->wheel[w][3] > 0.0f)) continue;
        for (k = 0; k < 3; k++) d[k] = p[k] - m->wheel[w][k];
        if (dot3(d, d) < r * r) return 1;
    }
    return 0;
}

/* The surfaces facing up (a triangle's normal 0.5 or more up) under 0.8 m over the model's lowest point, and the edges
   of the surfaces facing up (an edge no other triangle of the part shares, or whose other side faces sideways or down:
   a wing's or the roof's edge), of the opaque parts of its nearest level of detail, not its wheels nor what only the
   cockpit's view draws; points drawn on them by their areas and lengths. */
RainDripModel *rainfx_drips_model(const RainExpoIn *in, const float wheel[4][4], float lo_y) {
    RainDripModel *m;
    double body_sum = 0.0, edge_sum = 0.0;
    uint32_t seed = 0x9E3779B9u;
    int pass, p;
    if (!port_on(PORT_RAIN_CAR_DRIPS) || !in || in->nparts <= 0) return 0;
    m = calloc(1, sizeof(*m));
    if (!m) return 0;
    memcpy(m->wheel, wheel, sizeof(m->wheel));
    m->lo_y = lo_y;
    /* two passes: the sums, then the points (each a share of the sum, drawn in order) */
    for (pass = 0; pass < 2; pass++) {
        double body_at = 0.0, edge_at = 0.0, body_next = 0.0, edge_next = 0.0;
        if (pass == 1) {
            if (body_sum <= 0.0 && edge_sum <= 0.0) break;
            body_next = body_sum * mrng_unit(&seed) / DR_BODY_PTS;
            edge_next = edge_sum * mrng_unit(&seed) / DR_EDGE_PTS;
        }
        for (p = 0; p < in->nparts; p++) {
            const RainExpoPart *pp = &in->parts[p];
            EdgeKey *tab = 0;
            int t, nt, cap = 0;
            if (!pp->verts || !pp->occluder || pp->inside || pp->wheel || pp->icount < 3) continue;
            nt = pp->icount / 3;
            for (t = 0; t < 3 * nt; t++) seed += (uint32_t)pp->idx[t] * 2654435761u;
            /* the part's edges: each triangle's three, by their ends' places to the millimetre */
            cap = 1;
            while (cap < nt * 6) cap <<= 1;
            tab = calloc((size_t)cap, sizeof(*tab));
            if (!tab) continue;
            for (t = 0; t < nt; t++) {
                int e;
                for (e = 0; e < 3; e++) {
                    int32_t a[3], b[3];
                    uint32_t h;
                    int at;
                    qpos(pp->verts + (size_t)pp->idx[t * 3 + e] * 8, a);
                    qpos(pp->verts + (size_t)pp->idx[t * 3 + (e + 1) % 3] * 8, b);
                    edge_order(a, b);
                    h = edge_hash(a, b);
                    for (at = (int)(h & (uint32_t)(cap - 1));; at = (at + 1) & (cap - 1)) {
                        EdgeKey *k = &tab[at];
                        if (!k->used) {
                            memcpy(k->a, a, sizeof(a));
                            memcpy(k->b, b, sizeof(b));
                            k->tri = t;
                            k->used = 1;
                            break;
                        }
                        if (!memcmp(k->a, a, sizeof(a)) && !memcmp(k->b, b, sizeof(b))) {
                            /* shared: the second triangle's index kept as a negative mark past the first's */
                            k->used = 2 + t;
                            break;
                        }
                    }
                }
            }
            for (t = 0; t < nt; t++) {
                const float *a = pp->verts + (size_t)pp->idx[t * 3] * 8, *b = pp->verts + (size_t)pp->idx[t * 3 + 1] * 8,
                            *c = pp->verts + (size_t)pp->idx[t * 3 + 2] * 8;
                float n[3], area, cen[3];
                int e, k;
                tri_normal(a, b, c, n, &area);
                if (!(n[1] >= 0.5f) || !(area > 0.0f)) continue;
                for (k = 0; k < 3; k++) cen[k] = (a[k] + b[k] + c[k]) / 3.0f;
                if (in_wheel(m, cen)) continue;
                if (cen[1] - lo_y < 0.8f) {
                    if (pass == 0) {
                        body_sum += area;
                    } else {
                        body_at += area;
                        while (body_next < body_at && m->nbody < DR_BODY_PTS) {
                            /* a point of the triangle at random, its normal the face's */
                            float u = mrng_unit(&seed), w = mrng_unit(&seed), *o = m->body[m->nbody++];
                            if (u + w > 1.0f) {
                                u = 1.0f - u;
                                w = 1.0f - w;
                            }
                            for (k = 0; k < 3; k++) {
                                o[k] = a[k] + (b[k] - a[k]) * u + (c[k] - a[k]) * w;
                                o[3 + k] = n[k];
                            }
                            body_next += body_sum / DR_BODY_PTS;
                        }
                    }
                }
                for (e = 0; e < 3; e++) {
                    const float *ea = pp->verts + (size_t)pp->idx[t * 3 + e] * 8, *eb = pp->verts + (size_t)pp->idx[t * 3 + (e + 1) % 3] * 8;
                    int32_t qa[3], qb[3];
                    uint32_t h;
                    int at, other = -1, edge = 0;
                    float len;
                    qpos(ea, qa);
                    qpos(eb, qb);
                    edge_order(qa, qb);
                    h = edge_hash(qa, qb);
                    for (at = (int)(h & (uint32_t)(cap - 1)); tab[at].used; at = (at + 1) & (cap - 1)) {
                        if (!memcmp(tab[at].a, qa, sizeof(qa)) && !memcmp(tab[at].b, qb, sizeof(qb))) {
                            if (tab[at].used >= 2) other = tab[at].tri == t ? tab[at].used - 2 : tab[at].tri;
                            break;
                        }
                    }
                    if (other < 0) {
                        edge = 1;
                    } else {
                        const float *oa = pp->verts + (size_t)pp->idx[other * 3] * 8, *ob = pp->verts + (size_t)pp->idx[other * 3 + 1] * 8,
                                    *oc = pp->verts + (size_t)pp->idx[other * 3 + 2] * 8;
                        float on[3], oarea;
                        tri_normal(oa, ob, oc, on, &oarea);
                        edge = on[1] < 0.2f;
                    }
                    if (!edge) continue;
                    {
                        float d[3];
                        for (k = 0; k < 3; k++) d[k] = eb[k] - ea[k];
                        len = sqrtf(dot3(d, d));
                    }
                    if (pass == 0) {
                        edge_sum += len;
                    } else {
                        edge_at += len;
                        while (edge_next < edge_at && m->nedge < DR_EDGE_PTS) {
                            /* a point of the edge at random; the way off it: across the edge, along the face, away from
                               the triangle's centre */
                            float u = mrng_unit(&seed), *o = m->edge[m->nedge++], out[3], l;
                            for (k = 0; k < 3; k++) {
                                o[k] = ea[k] + (eb[k] - ea[k]) * u;
                                out[k] = o[k] - cen[k];
                            }
                            l = sqrtf(dot3(out, out));
                            for (k = 0; k < 3; k++) o[3 + k] = l > 1e-6f ? out[k] / l : 0.0f;
                            edge_next += edge_sum / DR_EDGE_PTS;
                        }
                    }
                }
            }
            free(tab);
        }
    }
    if (m->nbody <= 0 && m->nedge <= 0) {
        free(m);
        return 0;
    }
    {
        char line[200];
        snprintf(line, sizeof(line), "rainfx: %s's drips: %d points on its surfaces facing up (%.2f m2 under 0.8 m), %d on its edges (%.1f m)",
                 in->name ? in->name : "a car", m->nbody, body_sum, m->nedge, edge_sum);
        glview_log(line);
    }
    return m;
}

void rainfx_drips_model_free(RainDripModel *m) {
    free(m);
}

/* ---- the cars of the frame ---- */

void rainfx_drips_car(int id, const RainDripModel *m, const float pos[3], const float rot[9], float dist) {
    const RainFxNow *now = rainfx_now();
    int slot = id + 2, i, k, far_i = -1;
    DripSlot *s;
    DripCar *c;
    float far_d = -1.0f;
    if (!m || !port_on(PORT_RAIN_CAR_DRIPS) || slot < 0 || slot >= DR_SLOTS) return;
    if (D.car_clock != now->clock) {
        D.car_clock = now->clock;
        D.ncar = 0;
    }
    for (i = 0; i < D.ncar; i++)
        if (D.car[i].id == id) return; /* drawn already this frame (the rear view's, then the main view's) */
    s = &D.slot[slot];
    /* its velocity from its places on the sky's clock, smoothed (0.05 s); a jump measured anew */
    if (s->kin && now->clock > s->clock) {
        float dt = (float)(now->clock - s->clock), kv = 1.0f - expf(-dt / 0.05f), vn[3];
        for (k = 0; k < 3; k++) vn[k] = (pos[k] - s->pos[k]) / dt;
        if (dt > 0.5f || dot3(vn, vn) > 150.0f * 150.0f) {
            s->kin = 0;
        } else {
            for (k = 0; k < 3; k++) s->vel[k] += (vn[k] - s->vel[k]) * kv;
        }
    } else if (now->clock < s->clock) {
        s->kin = 0;
    }
    if (!s->kin) {
        memset(s->vel, 0, sizeof(s->vel));
        memset(s->wacc, 0, sizeof(s->wacc));
        s->kin = 1;
    }
    memcpy(s->pos, pos, sizeof(s->pos));
    s->clock = now->clock;
    /* the road's plane under it: its up through its wheels' lowest points (the spray's rule: a drop's ground is the
       plane of the road where it left the car) */
    {
        float lo[3] = {0.0f, m->lo_y, 0.0f}, g[3];
        int nw = 0;
        float sy = 0.0f;
        for (k = 0; k < 4; k++)
            if (m->wheel[k][3] > 0.0f) {
                sy += m->wheel[k][1] - m->wheel[k][3];
                nw++;
            }
        if (nw > 0) lo[1] = sy / (float)nw;
        to_world(pos, rot, lo, g);
        for (k = 0; k < 3; k++) s->ground[k] = rot[3 + k];
        s->ground[3] = dot3(s->ground, g);
        s->have_ground = 1;
    }
    if (D.ncar >= DR_NEAR) {
        for (i = 0; i < D.ncar; i++)
            if (D.car[i].dist > far_d) {
                far_d = D.car[i].dist;
                far_i = i;
            }
        if (dist >= far_d) return;
        c = &D.car[far_i];
    } else {
        c = &D.car[D.ncar++];
    }
    c->id = id;
    c->m = m;
    memcpy(c->pos, pos, sizeof(c->pos));
    memcpy(c->rot, rot, sizeof(c->rot));
    memcpy(c->vel, s->vel, sizeof(c->vel));
    c->dist = dist;
    c->speed = sqrtf(dot3(s->vel, s->vel));
}

void rainfx_drips_glass(int id, const float pos[3], const float rot[9], const float vel[3], const float *esc, int n) {
    int i, k, slot = id + 2;
    if (!port_on(PORT_RAIN_CAR_DRIPS) || slot < 0 || slot >= DR_SLOTS) return;
    for (i = 0; i < n && D.npend < DR_PEND; i++) {
        const float *e = esc + (size_t)i * 8;
        float *o = D.pend[D.npend++], v[3];
        /* its place and velocity (car space, m/s) into the world, the car's velocity with it */
        to_world(pos, rot, e, o);
        to_world(0, rot, e + 3, v);
        for (k = 0; k < 3; k++) o[3 + k] = v[k] + vel[k];
        o[6] = (float)slot;
    }
}

/* ---- the drops' life ---- */

static Drip *dr_new(const DripSlot *s, const float p[3], const float v[3], float rate) {
    Drip *q;
    int k;
    if (D.n >= DR_CAP) return 0;
#if defined(__ANDROID__)
    if (D.born_frame >= 16) return 0;
#endif
    q = &D.d[D.n++];
    memcpy(q->p, p, sizeof(q->p));
    memcpy(q->v, v, sizeof(q->v));
    memcpy(q->src_v, s->vel, sizeof(q->src_v));
    for (k = 0; k < 4; k++) q->ground[k] = s->have_ground ? s->ground[k] : (k == 1 ? 1.0f : 0.0f);
    if (!s->have_ground) q->ground[3] = p[1] - 1.0f;
    q->life = 1.0f;
    q->rate = rate;
    q->age = 0.0f;
    /* its size 1 to 2 mm (the spec's quad of 4 x that) */
    q->r = 0.001f + 0.001f * dr_rnd();
    q->seed = dr_rnd();
    D.born++;
    D.born_frame++;
    return q;
}

/* A car's drops of one 1/120 s step: its wet body's, its edges' when soaked, its wheel arches' out of the water. */
static void dr_emit_car(const DripCar *c, DripSlot *s, float h) {
    const RainDripModel *m = c->m;
    float rain = weather_rain();
    float mean = rainfx_car_wet_mean(c->id), n, w, p[3], v[3], wxz[4][2], wd[4];
    int k, i, nw;
    /* When rain is active but car wetness hasn't accumulated yet, allow light dripping. */
    if (rain > 0.01f && mean < rain * 0.35f) mean = rain * 0.35f;
    /* the body: its surfaces facing up under 0.8 m, kept by the wetness of the map's cell there (the spec's 12.2): two
       candidates a step at speed, half a candidate at rest (the port's count: the spec leaves it open) */
    if (m->nbody > 0 && mean > 0.0f) {
        n = 2.0f * (0.25f + 0.75f * sat(c->speed / 30.0f));
        while (n > 0.0f) {
            const float *b;
            if (n < 1.0f && dr_rnd() >= n) break;
            n -= 1.0f;
            b = m->body[(int)(dr_rnd() * (float)m->nbody) % m->nbody];
            w = rainfx_car_wet_at(c->id, b[0], b[2]);
            if (rain > 0.01f && w < rain * 0.25f) w = rain * 0.25f;
            if (dr_rnd() >= w) continue;
            /* born 2 mm off the surface, leaving it along its normal (0.2 to 0.8 m/s), with the car's velocity */
            {
                float off[3], nv[3];
                for (k = 0; k < 3; k++) off[k] = b[k] + b[3 + k] * 0.002f;
                to_world(c->pos, c->rot, off, p);
                to_world(0, c->rot, b + 3, nv);
                for (k = 0; k < 3; k++) v[k] = c->vel[k] + nv[k] * (0.2f + 0.6f * dr_rnd());
            }
            dr_new(s, p, v, 2.0f);
        }
    }
    /* the edges: once the car is soaked (its cell's wetness past half: the water runs off), a candidate a step, kept by
       twice that wetness's part past half; they fall from 2 mm under the edge, living 2 s (the spec's slow ones) */
    if (m->nedge > 0 && mean > 0.5f) {
        const float *e = m->edge[(int)(dr_rnd() * (float)m->nedge) % m->nedge];
        w = rainfx_car_wet_at(c->id, e[0], e[2]);
        if (rain > 0.01f && w < rain * 0.25f) w = rain * 0.25f;
        if (dr_rnd() < sat(2.0f * (w - 0.5f))) {
            float off[3];
            for (k = 0; k < 3; k++) off[k] = e[k] + e[3 + k] * 0.002f;
            off[1] -= 0.002f;
            to_world(c->pos, c->rot, off, p);
            dr_new(s, p, c->vel, 0.5f);
        }
    }
    /* the wheels: the water each carries (the spec's accumulator, down by e^(-6 h), (1 - sat(1.5 dt))^4 written per
       second: its 17.3; up by the depth under it (m) x its turn (rad/s) x 3 h x the speed); under 0.15 it drips from the
       arch (the accumulator x 15 drops a step), over it the tread throws it (~Spray Drops' part) */
    nw = water_car_wheels(c->id, wxz, wd);
    for (i = 0; i < 4; i++) {
        const float *wh = m->wheel[i];
        float omega, depth = i < nw ? wd[i] * 0.001f : 0.0f;
        if (!(wh[3] > 0.0f)) continue;
        omega = c->speed / wh[3];
        s->wacc[i] = s->wacc[i] * expf(-6.0f * h) + depth * omega * 3.0f * h * c->speed;
        if (s->wacc[i] > 0.0f && s->wacc[i] < 0.15f) {
            n = s->wacc[i] * 15.0f;
            while (n > 0.0f) {
                float off[3];
                if (n < 1.0f && dr_rnd() >= n) break;
                n -= 1.0f;
                /* under the arch: over the tyre, from its front to its back, 5 % out of its radius */
                for (k = 0; k < 3; k++) off[k] = wh[k];
                off[1] += wh[3] * 1.05f;
                off[2] += wh[3] * (dr_rnd() - 0.5f);
                to_world(c->pos, c->rot, off, p);
                dr_new(s, p, c->vel, 2.0f);
            }
        }
    }
}

/* The frame's step: the births owed by the cars within 20 m (per 1/120 s), the open glass's drops, then every drop and
   ring moved on (the spec's 12.2, in its order). */
static void dr_step(void) {
    const RainFxNow *now = rainfx_now();
    float dt = now->dt, wind2[2], wind[3], lim = port_value(PORT_RAIN_CAR_DRIPS), budget;
    int i, k, j, cap;
    DripCar *near[8];
    float wheel[32][4];
    int nnear = 0, nwheel = 0;
    if (dt <= 0.0f) return;
    D.born_frame = 0;
    cap = lim >= (float)DR_CAP ? DR_CAP : lim > 0.0f ? (int)lim : 0;
    budget = 0.75f * (float)cap;
    sky_ground_wind(wind2);
    wind[0] = wind2[0];
    wind[1] = 0.0f;
    wind[2] = wind2[1];
    /* the cars' births */
    for (i = 0; i < D.ncar; i++) {
        DripCar *c = &D.car[i];
        DripSlot *s = &D.slot[c->id + 2];
        if (c->dist > DR_REACH) {
            s->owe = 0.0f;
            continue;
        }
        s->owe += dt;
        if (s->owe > 0.25f) s->owe = 0.25f;
        while (s->owe >= DR_STEP) {
            s->owe -= DR_STEP;
            if (D.n < cap) dr_emit_car(c, s, DR_STEP);
        }
    }
    /* the drops off the open glass: 3D drops from its edge, down its slope, living 2 s */
    for (i = 0; i < D.npend; i++) {
        const float *e = D.pend[i];
        int slot = (int)e[6];
        if (slot >= 0 && slot < DR_SLOTS && D.n < cap && dr_new(&D.slot[slot], e, e + 3, 0.5f)) D.from_glass++;
    }
    D.npend = 0;
    /* the near cars: their air (4 at most) and their wheels (8 at most), by their distance to the eye */
    for (i = 0; i < D.ncar && nnear < 8; i++) {
        int best = -1;
        float bd = 1e30f;
        for (j = 0; j < D.ncar; j++) {
            int taken = 0, t;
            for (t = 0; t < nnear; t++) taken |= near[t] == &D.car[j];
            if (!taken && D.car[j].dist < bd) {
                bd = D.car[j].dist;
                best = j;
            }
        }
        if (best < 0) break;
        near[nnear++] = &D.car[best];
    }
    for (j = 0; j < nnear; j++) {
        int w;
        for (w = 0; w < 4; w++) {
            const float *wh = near[j]->m->wheel[w];
            if (!(wh[3] > 0.0f)) continue;
            to_world(near[j]->pos, near[j]->rot, wh, wheel[nwheel]);
            wheel[nwheel++][3] = wh[3];
        }
    }
    for (i = 0; i < D.n;) {
        Drip *q = &D.d[i];
        float gd;
        int dead = 0;
        q->age += dt;
        /* its life: 2 a second (0.5 the slow ones), 20 past the budget's rank */
        q->life -= dt * ((float)i >= budget ? 20.0f : q->rate);
        /* the air: its velocity toward the wind's, at 0.5 a second times its age */
        {
            float a = 1.0f - expf(-0.5f * q->age * dt);
            for (k = 0; k < 3; k++) q->v[k] += (wind[k] - q->v[k]) * a;
        }
        /* the near cars' air (4 at most): a bubble of radius 4 sqrt(s) m, s = sat(speed / 90 - 0.05) (m/s), pushing the
           drop out from its centre, then carrying it at the car's speed */
        for (j = 0; j < nnear && j < 4; j++) {
            const DripCar *c = near[j];
            float s = sat(c->speed / 90.0f - 0.05f), R, dd[3], dl;
            if (!(s > 0.0f)) continue;
            R = 4.0f * sqrtf(s);
            for (k = 0; k < 3; k++) dd[k] = q->p[k] - c->pos[k];
            dl = sqrtf(dot3(dd, dd));
            if (dl < R && dl > 1e-3f) {
                float f = 1.0f - dl / R, a = 1.0f - expf(-4.0f * f * dt);
                for (k = 0; k < 3; k++) q->v[k] += dd[k] / dl * (10.0f * s * f * dt) + (c->vel[k] - q->v[k]) * a;
            }
        }
        /* the gravity, the move */
        q->v[1] -= 9.81f * dt;
        for (k = 0; k < 3; k++) q->p[k] += q->v[k] * dt;
        /* the near cars' wheels (8 cars at most): a drop in a wheel's sphere is gone */
        for (j = 0; j < nwheel && !dead; j++) {
            float dd[3];
            for (k = 0; k < 3; k++) dd[k] = q->p[k] - wheel[j][k];
            if (dot3(dd, dd) < wheel[j][3] * wheel[j][3]) dead = 1;
        }
        /* the ground: within 5 mm of the road's plane it lands, a ring in the water where the road is wet */
        gd = dot3(q->ground, q->p) - q->ground[3];
        if (!dead && gd < 0.005f) {
            if (now->W > 0.0f && D.nring < DR_RINGS) {
                Ring *r = &D.ring[D.nring++];
                for (k = 0; k < 3; k++) {
                    r->p[k] = q->p[k] - q->ground[k] * gd;
                    r->n[k] = q->ground[k];
                }
                r->age = 0.0f;
                D.rings_born++;
            }
            dead = 1;
        }
        /* the followed car's closed cabin: none inside its glass, behind its cover */
        if (!dead && rainfx_glass_cabin_holds(q->p)) dead = 1;
        if (dead || q->life <= 0.0f) {
            D.d[i] = D.d[--D.n];
        } else {
            i++;
        }
    }
    /* the rings: 0.5 s each */
    for (i = 0; i < D.nring;) {
        D.ring[i].age += dt;
        if (D.ring[i].age >= 0.5f) D.ring[i] = D.ring[--D.nring];
        else i++;
    }
}

/* ---- the draw ---- */

static int by_far(const void *a, const void *b) {
    float dx = ((const Drip *)a)->key, dy = ((const Drip *)b)->key;
    return dx > dy ? -1 : dx < dy;
}

static float fog_keep(const float *fog, float r) {
    int mode = (int)lrintf(fog[3]);
    if (mode == 1) return fog[1] > fog[0] ? sat((fog[1] - r) / (fog[1] - fog[0])) : (r < fog[1] ? 1.0f : 0.0f);
    if (mode == 2) return expf(-fog[2] * r);
    if (mode >= 3) return expf(-(fog[2] * r) * (fog[2] * r));
    return 1.0f;
}

static void put_vertex(float *o, const float p[3], float shape, float lr, float alpha, const uint8_t col[4], float u, float v) {
    memcpy(o, p, 3 * sizeof(float));
    o[3] = shape;
    o[4] = lr;
    o[5] = alpha;
    memcpy(&o[6], col, 4);
    o[7] = u;
    o[8] = v;
}

static uint8_t byte_of(float x) {
    return (uint8_t)lrintf(sat(x) * 255.0f);
}

void rainfx_drips_draw(const RainDripsView *in) {
    const RainFxNow *now = rainfx_now();
    GfxSkyParams sp;
    GfxLayout l;
    float P[16], fpx, amb[3], sun[3], dir[3], ls[3], len;
    const float *V = in->view;
    uint64_t t0;
    int i, k, nq = 0, sw = 0, sh = 0, need;
    if (!port_on(PORT_RAIN_CAR_DRIPS) || D.ok < 0 || !in || !in->eye || !in->view) return;
    t0 = prof_now();
    if (D.step_clock != now->clock) {
        D.step_clock = now->clock;
        dr_step();
        D.frames++;
    }
    if (!D.tried) {
        D.tried = 1;
        D.ok = shader_sky_kind_ready(11) && (D.buf = gfx_buf_new()) != 0 ? 1 : -1;
        glview_log(D.ok > 0 ? "rainfx: the cars' drips ready (~Rain Car Drips)" : "rainfx: no cars' drips on this machine");
        if (D.ok < 0) {
            D.n = D.nring = 0;
            return;
        }
    }
    if (D.n <= 0 && D.nring <= 0) {
        D.us += prof_now() - t0;
        return;
    }
    need = D.n + D.nring;
    if (need > D.vcap) {
        float *nv = realloc(D.v, (size_t)(DR_CAP + DR_RINGS) * 4 * DR_VF * sizeof(float));
        uint16_t *ni = realloc(D.idx, (size_t)(DR_CAP + DR_RINGS) * 6 * sizeof(uint16_t));
        if (nv) D.v = nv;
        if (ni) D.idx = ni;
        if (!nv || !ni) {
            D.us += prof_now() - t0;
            return;
        }
        D.vcap = DR_CAP + DR_RINGS;
        for (i = 0; i < D.vcap; i++) {
            static const uint16_t q6[6] = {0, 1, 2, 0, 2, 3};
            for (k = 0; k < 6; k++) D.idx[i * 6 + k] = (uint16_t)(i * 4 + q6[k]);
        }
    }
    glview_projection(P);
    gfx_screen_size(&sw, &sh);
    fpx = fabsf(P[5]) * (float)(sh > 0 ? sh : 720) * 0.5f;
    track_light(amb, sun, dir);
    /* toward the sun (track_light's direction is where the light goes) */
    len = sqrtf(dot3(dir, dir));
    for (k = 0; k < 3; k++) ls[k] = len > 1e-6f ? -dir[k] / len : (k == 1 ? 1.0f : 0.0f);
    /* the farthest first (the spec's sort key) */
    for (i = 0; i < D.n; i++) {
        float dv[3];
        for (k = 0; k < 3; k++) dv[k] = D.d[i].p[k] - in->eye[k];
        D.d[i].key = dot3(dv, dv);
    }
    qsort(D.d, (size_t)D.n, sizeof(D.d[0]), by_far);
    for (i = 0; i < D.n; i++) {
        const Drip *q = &D.d[i];
        float dv[3], r, vr[3], vs[3], vl, ax[3], ac[3], px, rd, a, hl, h[3], gu, gv, c[3], fwd[3];
        uint8_t col[4];
        float *o = D.v + (size_t)nq * 4 * DR_VF;
        for (k = 0; k < 3; k++) dv[k] = q->p[k] - in->eye[k];
        r = sqrtf(dot3(dv, dv));
        if (r < 0.05f) continue;
        for (k = 0; k < 3; k++) fwd[k] = dv[k] / r;
        /* in front of the eye */
        if (-(V[2] * dv[0] + V[6] * dv[1] + V[10] * dv[2]) <= 0.05f) continue;
        /* its streak: its velocity against the car it left, over 0.01 s, across the eye's way */
        for (k = 0; k < 3; k++) vr[k] = (q->v[k] - q->src_v[k]) * 0.01f;
        for (k = 0; k < 3; k++) vs[k] = vr[k] - fwd[k] * dot3(vr, fwd);
        vl = sqrtf(dot3(vs, vs));
        if (vl > 1e-6f) {
            for (k = 0; k < 3; k++) ax[k] = vs[k] / vl;
        } else {
            /* none: the eye's right */
            ax[0] = V[0];
            ax[1] = V[4];
            ax[2] = V[8];
        }
        ac[0] = fwd[1] * ax[2] - fwd[2] * ax[1];
        ac[1] = fwd[2] * ax[0] - fwd[0] * ax[2];
        ac[2] = fwd[0] * ax[1] - fwd[1] * ax[0];
        /* a drop under three quarters of a pixel drawn at that size, its alpha its share of it */
        px = r / fpx;
        rd = q->r > 0.75f * px ? q->r : 0.75f * px;
        a = (q->r / rd) * (q->r / rd) * sat(q->life * 4.0f);
        hl = 0.5f * vl / rd;
        /* the sun's glint: where the drop's normal halves the sun's way and the eye's (in the quad's axes, its radii) */
        for (k = 0; k < 3; k++) h[k] = ls[k] - fwd[k];
        len = sqrtf(dot3(h, h));
        for (k = 0; k < 3; k++) h[k] = len > 1e-6f ? h[k] / len : 0.0f;
        gu = 0.8f * dot3(h, ax);
        gv = 0.8f * dot3(h, ac);
        col[0] = byte_of(0.5f + 0.5f * gu);
        col[1] = byte_of(0.5f + 0.5f * gv);
        col[2] = byte_of(fog_keep(in->fog, r));
        col[3] = byte_of(q->seed);
        /* the quad: half 2 radii across, 2 radii past the streak's core along (the drop's radius 1 in its uv) */
        for (k = 0; k < 3; k++) c[k] = q->p[k] - 0.5f * vs[k];
        {
            static const float s4[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
            int qv;
            for (qv = 0; qv < 4; qv++) {
                float pp[3], ua = s4[qv][0] * (2.0f + hl), ub = s4[qv][1] * 2.0f;
                for (k = 0; k < 3; k++) pp[k] = c[k] + ax[k] * (ua * rd) + ac[k] * (ub * rd);
                put_vertex(o + qv * DR_VF, pp, 0.0f, hl, a, col, ua, ub);
            }
        }
        nq++;
    }
    for (i = 0; i < D.nring; i++) {
        const Ring *g = &D.ring[i];
        float t = g->age / 0.5f, rr = 0.04f * (0.25f + 0.75f * t), half = 0.045f, dv[3], r, px, a, u[3], w[3], ul;
        uint8_t col[4];
        float *o = D.v + (size_t)nq * 4 * DR_VF;
        for (k = 0; k < 3; k++) dv[k] = g->p[k] - in->eye[k];
        r = sqrtf(dot3(dv, dv));
        px = r / fpx;
        /* a ring under a pixel is not seen */
        if (rr < px || -(V[2] * dv[0] + V[6] * dv[1] + V[10] * dv[2]) <= 0.05f) continue;
        a = (1.0f - t) * (1.0f - t);
        /* on the ground: two axes in its plane */
        u[0] = 1.0f - g->n[0] * g->n[0];
        u[1] = -g->n[0] * g->n[1];
        u[2] = -g->n[0] * g->n[2];
        ul = sqrtf(dot3(u, u));
        for (k = 0; k < 3; k++) u[k] = ul > 1e-6f ? u[k] / ul : (k == 0 ? 1.0f : 0.0f);
        w[0] = g->n[1] * u[2] - g->n[2] * u[1];
        w[1] = g->n[2] * u[0] - g->n[0] * u[2];
        w[2] = g->n[0] * u[1] - g->n[1] * u[0];
        col[0] = col[1] = 128;
        col[2] = byte_of(fog_keep(in->fog, r));
        col[3] = 0;
        {
            static const float s4[4][2] = {{-1, -1}, {1, -1}, {1, 1}, {-1, 1}};
            int qv;
            for (qv = 0; qv < 4; qv++) {
                float pp[3];
                /* 2 mm over the road (its depth test) */
                for (k = 0; k < 3; k++) pp[k] = g->p[k] + g->n[k] * 0.002f + u[k] * (s4[qv][0] * half) + w[k] * (s4[qv][1] * half);
                put_vertex(o + qv * DR_VF, pp, 1.0f, rr / half, a, col, s4[qv][0], s4[qv][1]);
            }
        }
        nq++;
    }
    if (nq > 0 && gfx_buf_data(D.buf, GFX_VERTICES, (size_t)nq * 4 * DR_VF * sizeof(float), D.v, 1, "cars' drips")) {
        float env[3], thr[3];
        memset(&sp, 0, sizeof(sp));
        /* the light (the scene's): row 0 the sun's glint (its colour, twice, while it is up), row 1 the light seen through
           a drop (the scene's mean about it: the ambient and the horizon's, the fog's colour), row 2 the light it mirrors
           (the horizon's, brighter), row 3 the fog's colour */
        for (k = 0; k < 3; k++) {
            env[k] = 1.2f * in->fog_color[k];
            thr[k] = 0.5f * (amb[k] + in->fog_color[k]);
            sp.v[0][k] = 2.0f * sun[k] * sat(5.0f * ls[1]);
            sp.v[1][k] = thr[k];
            sp.v[2][k] = env[k];
            sp.v[3][k] = in->fog_color[k];
        }
        memset(&l, 0, sizeof(l));
        l.stride = DR_VF * 4;
        l.off[1] = 12;
        l.off[2] = 24;
        l.off[3] = 28;
        l.present = 15u;
        gfx_depth_test(1);
        gfx_depth_write(0);
        gfx_depth_func(GFX_LEQUAL);
        gfx_cull(0);
        gfx_blend(1);
        gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
        if (shader_sky_kind_bind(11, &sp, sky_noise_tex())) {
            shader_modelview(in->view);
            gfx_bind_vertices(D.buf);
            shader_sky_arrays(&l);
            gfx_draw_indexed_client(D.idx, nq * 6);
            gfx_bind_vertices(0);
            D.drawn += (unsigned)nq;
        }
        shader_unbind();
    }
    D.us += prof_now() - t0;
}

void rainfx_drips_reset(void) {
    D.n = D.nring = D.npend = D.ncar = 0;
    memset(D.slot, 0, sizeof(D.slot));
    D.car_clock = D.step_clock = -1.0;
}

void rainfx_drips_prof_line(char *out, size_t cap) {
    snprintf(out, cap,
             "prof rainfx drips: %s, %u frames, %.3f ms a frame on the processor, %d drops and %d rings now, %.1f quads drawn a frame, %u born (%u off "
             "the open glass), %u rings",
             D.ok > 0 ? "on" : D.ok < 0 ? "off" : "not yet", D.frames, D.frames ? (double)D.us / 1000.0 / (double)D.frames : 0.0, D.n, D.nring,
             D.frames ? (double)D.drawn / (double)D.frames : 0.0, D.born, D.from_glass, D.rings_born);
    D.us = 0;
    D.frames = D.drawn = D.born = D.rings_born = D.from_glass = 0;
}

/* The program's text of the sky's kind 11, CG syntax: a quad (vE: its uv, in the drop's radii; vK: its shape (0 a drop,
   1 a ring), the drop's half streak or the ring's radius (of the quad's half side), its alpha; vC: the glint's place in
   the quad (0..1 a side), the fog's keep, the drop's own value), the rows 0 to 3 of rainfx_drips_draw.
   A drop: its core along its streak, its outline ragged by a noise of its angle (12 % of its radius), its edge soft from
   three quarters; a ball of water: the light seen through it at its middle, the light it mirrors toward its rim
   (Schlick's Fresnel of water, 0.02), the sun's glint where its normal halves the sun's way and the eye's.
   A ring: its wall a fifth of its radius, the light it mirrors. In the fog of its distance. */
static const char k_drips[] =
    " float4 kS = SKY_ROW(0);\n"
    " float4 kT = SKY_ROW(1);\n"
    " float4 kE = SKY_ROW(2);\n"
    " float4 kF = SKY_ROW(3);\n"
    " float2 u = vE.xy;\n"
    " float3 col;\n"
    " float al;\n"
    " if (vK.x < 0.5) {\n"
    "  float ax = max(abs(u.x) - vK.y, 0.0);\n"
    "  float2 q = float2(ax * sign(u.x), u.y);\n"
    "  float an = atan2(q.y, q.x) * 1.2732395 + 4.0;\n"
    "  float fa = frac(an);\n"
    "  float s0 = floor(an);\n"
    "  float n0 = sk_hash(float2(s0 - 8.0 * floor(s0 / 8.0), vC.w * 97.0));\n"
    "  float s1 = s0 + 1.0;\n"
    "  float n1 = sk_hash(float2(s1 - 8.0 * floor(s1 / 8.0), vC.w * 97.0));\n"
    "  float rad = 1.0 + 0.12 * (lerp(n0, n1, fa * fa * (3.0 - 2.0 * fa)) - 0.5);\n"
    "  float d = length(q) / rad;\n"
    "  float cov = 1.0 - smoothstep(0.75, 1.0, d);\n"
    "  if (cov <= 0.002) discard;\n"
    "  float nz = sqrt(saturate(1.0 - d * d));\n"
    "  float fr = 0.02 + 0.98 * pow(1.0 - nz, 5.0);\n"
    "  float2 g = vC.xy * 2.0 - 1.0;\n"
    "  float2 dg = q / rad - g;\n"
    "  float gl = exp(-dot(dg, dg) * 30.0);\n"
    "  col = lerp(kT.rgb, kE.rgb, fr) + kS.rgb * gl;\n"
    "  al = cov * vK.z;\n"
    " } else {\n"
    "  float r = length(u);\n"
    "  float wd = 0.2 * vK.y;\n"
    "  float ring = 1.0 - smoothstep(0.0, wd, abs(r - vK.y));\n"
    "  if (ring <= 0.002) discard;\n"
    "  col = kE.rgb;\n"
    "  al = ring * vK.z * 0.6;\n"
    " }\n"
    " col = lerp(kF.rgb, col, vC.z);\n"
    " float4 o = float4(col, al);\n";

size_t rainfx_drips_program_text(char *out, size_t cap) {
    size_t n;
    if (!out || !cap) return 0;
    n = strlen(k_drips);
    if (n >= cap) n = cap - 1;
    memcpy(out, k_drips, n);
    out[n] = 0;
    return n;
}
