/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "vfx.h"

#include "gamerand.h"
#include "particles.h"
#include "port.h"
#include "prof.h"
#include "settings.h"
#include "track.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

/* The emission's types at a wheel and at the engine. */
enum { WE_DUST, WE_DIRT, WE_SMOKE, WE_COUNT };
enum { EE_WHITE, EE_BLACK, EE_FLAMES, EE_COUNT };

typedef struct Emit {
    double t;
    float x, z;
    int ok;
} Emit;

typedef struct VfxWheel {
    /* The last pass's intensities (spec 3): A (tyre smoke, hard skids), B (dirt, soft skids), W, |v| - 2 (dust); the
       skid integer (spec_effets_restants 2.1: floor(16 B) for the player, 20 for an AI car, read only by the compact
       state). */
    float A, B, W, dust;
    int contact, skid_int;
    Emit last[WE_COUNT];
    unsigned char gc[WE_COUNT];
    /* The kept edge of its skids (spec 8.1): centre, half width, the three alphas (skid, softskid, wetskid); when it
       was kept without a probe (~FX Lazy Skid Probe), its height is the wheel's and its direction waits for the probe. */
    int kept, probed;
    float kc[3], kh[3], kdir[3];
    int ka[3];
} VfxWheel;

typedef struct VfxCar {
    VfxWheel w[4];
    Emit eng[EE_COUNT];
    unsigned char egc[EE_COUNT], spray_gc;
    float eng_i[EE_COUNT];   /* the engine's intensities of the last pass */
    float fire;
    /* Backfire (spec 7.2): start, on, the image computed last and the one set. */
    double bf_t0;
    int bf_on, bf_k, bf_shown, bf_sound;
    /* The sparks of the last pass (spec_effets_restants 2.1): the places asked, the last one's count, spread and
       velocity; the car's fixed places (car space) and rims' radii, kept for the replay. */
    unsigned spark_mask;
    int spark_count, spark_spread;
    float spark_vel[3];
    float places[25][3], rim_r[4], engine_at[3];
    int has_places;
    /* The compact state of the last pass, the last one sent and when (spec_effets_restants 2.3). */
    uint8_t last_state[VFX_STATE], sent[VFX_STATE];
    /* Its discs' glow, 0..1 (spec_objets_etat 7): the compact state's bytes 4 and 5. */
    float glow[4];
    double sent_t;
    int sent_ok, state_nil;
    /* The replay's state: when it was given. */
} VfxCar;

static VfxCar g_car[VFX_CARS];
static int g_lazy = 1;
/* The events the recorder has not taken yet (vfx_take_records): room for 256, then a heap block for a bigger field
   (each car of the game's slots may give its state, a backfire and wall skids in one step). */
#define RECORDS 256
static VfxRecord g_rec0[RECORDS];
static VfxRecord *g_rec = g_rec0;
static int g_rec_n, g_rec_room = RECORDS;

static float clampf(float x, float lo, float hi) {
    return x < lo ? lo : x > hi ? hi : x;
}

void vfx_reset(void) {
    int i;
    /* Port choice PORT_FX_LAZY_SKID_PROBE (port.h), rfvita_options.ini: ~FX Lazy Skid Probe="0" probes every wheel at
       every frame as the game does. */
    g_lazy = port_on(PORT_FX_LAZY_SKID_PROBE);
    memset(g_car, 0, sizeof(g_car));
    for (i = 0; i < VFX_CARS; i++) g_car[i].state_nil = 1;
    g_rec_n = 0;
}

static VfxCar *car_of(int car) {
    return car >= 0 && car < VFX_CARS ? &g_car[car] : 0;
}

static void record(int car, int kind, double t, const uint8_t *state, int state_n, const float *wall) {
    VfxRecord *r;
    if (g_rec_n >= g_rec_room) {
        int room = 2 * g_rec_room;
        VfxRecord *grown = g_rec == g_rec0 ? malloc(sizeof(VfxRecord) * (size_t)room) : realloc(g_rec, sizeof(VfxRecord) * (size_t)room);
        if (!grown) return;
        if (g_rec == g_rec0) memcpy(grown, g_rec0, sizeof(g_rec0));
        g_rec = grown;
        g_rec_room = room;
    }
    r = &g_rec[g_rec_n++];
    r->car = car;
    r->kind = kind;
    r->t = t;
    r->state_n = state_n;
    if (state) memcpy(r->state, state, sizeof(r->state));
    if (wall) memcpy(r->wall, wall, sizeof(r->wall));
}

int vfx_take_records(VfxRecord *out, int cap) {
    int n = g_rec_n < cap ? g_rec_n : cap;
    if (out && n > 0) memcpy(out, g_rec, sizeof(VfxRecord) * (size_t)n);
    if (n < g_rec_n) memmove(g_rec, g_rec + n, sizeof(VfxRecord) * (size_t)(g_rec_n - n));
    g_rec_n -= n;
    return n;
}

/* The spacing of the emission (spec_effets 14.1): 0.05 / F s and 0.8 / F m with F the PLR's Special FX now (level 0
   has no reserve; the spacing of level 1 is kept). */
static void spacing(float *tmin, float *dmin) {
    static const float k[5] = {0.216f, 0.216f, 0.36f, 0.6f, 1.0f};
    int lvl = (int)settings_value("Special FX", 1.0f);
    float f = k[lvl < 0 ? 0 : lvl > 4 ? 4 : lvl];
    *tmin = 0.05f / f;
    *dmin = 0.8f / f;
}

/* Due when the time since the last emission of that kind passed its spacing either way, or the horizontal distance
   did (sub_49DB30 as a landmark). */
static int due(const Emit *e, double t, const float p[3], float tmin, float dmin) {
    float dx, dz;
    if (!e->ok) return 1;
    if (fabs(t - e->t) > (double)tmin) return 1;
    dx = p[0] - e->x;
    dz = p[2] - e->z;
    return dx * dx + dz * dz > dmin * dmin;
}

static void emitted(Emit *e, double t, const float p[3]) {
    e->ok = 1;
    e->t = t;
    e->x = p[0];
    e->z = p[2];
}

/* What a pass emits (live or replayed). */
typedef struct VfxIn {
    float hub[4][3], hub_vel[4][3];
    const TrackTerrain *ter[4];
    float engine[3], vel[3], center[3];
    float eng_i[EE_COUNT];
    int any_contact;
    float car_wet;
} VfxIn;

/* The flow tag of a particle (spec_effets_restants 5): wheels and engine, with their emitter flow option and Smoke Flow
   both on every car, one of them the emitting car, neither none. */
static int flow_tag(int car, int emitter_flow) {
    int smoke = settings_value("Smoke Flow", 0.0f) != 0;
    if (emitter_flow) return smoke ? PART_FLOW_ALL : car;
    return smoke ? car : PART_FLOW_NONE;
}

/* The wheels' particles (spec_effets 4.1; spec_effets_restants 7.2): four sub-steps at t + (k - 3) 6.25 ms, each
   reaction of the block under the wheel in its order: dust while |v| > 2 m/s at min(1, (|v| - 2) / TopSpeed) spaced 3
   times wider, dirt at B, tyre smoke at A, each spaced from its own last emission on that wheel, which is kept before
   the particle is made (a second reaction of a kind fails its spacing in the same sub-step; an empty reserve still
   takes the date); the start offset by (0.25 nu, 0, 0.25 nu), a tenth of the wheel's velocity, the time factor's
   counter moved on before it is read. */
static void emit_wheels(int car, VfxCar *vc, const VfxIn *in, double t, float tmin, float dmin) {
    int i, k, r, tag = flow_tag(car, settings_value("Tire Emitter Flow", 0.0f) != 0);
    for (i = 0; i < 4; i++) {
        VfxWheel *w = &vc->w[i];
        int ids[8], n, blk;
        float v[3];
        if (!w->contact || !in->ter[i]) continue;
        if (!(w->dust > 0) && !(w->A != 0) && !(w->B != 0)) continue;
        blk = track_terrain_block(in->ter[i]);
        n = blk >= 0 ? particles_block(blk, ids, 8) : 0;
        if (n <= 0) continue;
        for (k = 0; k < 3; k++) v[k] = 0.1f * in->hub_vel[i][k];
        for (k = 0; k < 4; k++) {
            double tk = t + (double)(k - 3) * 0.00625;
            float p[3], q[3];
            int j;
            for (j = 0; j < 3; j++) p[j] = in->hub[i][j] + in->hub_vel[i][j] * (float)(k - 3) * 0.00625f;
            for (r = 0; r < n; r++) {
                const PartReaction *rx = particles_reaction(ids[r]);
                int type = rx ? rx->type : -1, e;
                float inten;
                if (type == TERRAIN_FX_DUST) {
                    if (!(w->dust > 0)) continue;
                    e = WE_DUST;
                    inten = fminf(1.0f, w->dust * in->ter[i]->top_speed);
                    if (!due(&w->last[e], tk, p, 3.0f * tmin, 3.0f * dmin)) continue;
                } else if (type == TERRAIN_FX_DIRT) {
                    if (w->B == 0) continue;
                    e = WE_DIRT;
                    inten = w->B;
                    if (!due(&w->last[e], tk, p, tmin, dmin)) continue;
                } else if (type == TERRAIN_FX_TIRESMOKE) {
                    if (w->A == 0) continue;
                    e = WE_SMOKE;
                    inten = w->A;
                    if (!due(&w->last[e], tk, p, tmin, dmin)) continue;
                } else {
                    continue;
                }
                emitted(&w->last[e], tk, p);
                q[0] = p[0] + 0.25f * particles_nu();
                q[1] = p[1];
                q[2] = p[2] + 0.25f * particles_nu();
                particles_smoke(ids[r], tk, q, v, inten, particles_g(&w->gc[e]), 0, tag);
            }
        }
    }
}

/* The car's centre (spec_effets 3.4; spec_effets_restants 7.2): with W > 0 and a wheel on the ground, the spray of the
   block under the centre (a probe of 1.2 m), once per pass at its last sub-step: the start offset by (0.25 nu, 0,
   0.25 nu) here, the particle doing the rest. */
static void emit_spray(int car, VfxCar *vc, const VfxIn *in, double t) {
    float gy, nr[3];
    const TrackTerrain *ter = 0;
    int ids[8], n, r, blk;
    if (!(in->car_wet > 0) || !in->any_contact) return;
    if (!track_surface(in->center[0], in->center[2], in->center[1] + 1.2f, &gy, nr, &ter) || !ter) return;
    blk = track_terrain_block(ter);
    n = blk >= 0 ? particles_block(blk, ids, 8) : 0;
    for (r = 0; r < n; r++) {
        const PartReaction *rx = particles_reaction(ids[r]);
        float q[3];
        if (!rx || rx->type != TERRAIN_FX_SPRAY) continue;
        q[0] = in->center[0] + 0.25f * particles_nu();
        q[1] = in->center[1];
        q[2] = in->center[2] + 0.25f * particles_nu();
        particles_spray(ids[r], t, q, in->vel, in->car_wet, particles_g(&vc->spray_gc), car);
    }
}

/* The engine (spec_effets 6.2): white and black smoke spaced T_min / D_min from 0.25 m, the flames 0.3 times that from
   0.15 m with the flames' table, at the engine's emission point, a tenth of the body's velocity plus 0.25 m/s up. */
static void emit_engine(int car, VfxCar *vc, const VfxIn *in, double t, float tmin, float dmin) {
    static const int types[EE_COUNT] = {TERRAIN_FX_WHITESMOKE, TERRAIN_FX_BLACKSMOKE, TERRAIN_FX_FLAMES};
    int e, k, j, tag = flow_tag(car, settings_value("Engine Emitter Flow", 0.0f) != 0);
    float v[3];
    for (j = 0; j < 3; j++) v[j] = 0.1f * in->vel[j] + (j == 1 ? 0.25f : 0.0f);
    for (k = 0; k < 4; k++) {
        double tk = t + (double)(k - 3) * 0.00625;
        float p[3];
        for (j = 0; j < 3; j++) p[j] = in->engine[j] + in->vel[j] * (float)(k - 3) * 0.00625f;
        for (e = 0; e < EE_COUNT; e++) {
            int id = particles_global(types[e]);
            float tm = e == EE_FLAMES ? 0.3f * tmin : tmin, dm = e == EE_FLAMES ? 0.3f * dmin : dmin, spread = e == EE_FLAMES ? 0.15f : 0.25f, q[3];
            if (in->eng_i[e] == 0 || id < 0) continue;
            if (!due(&vc->eng[e], tk, p, tm, dm)) continue;
            emitted(&vc->eng[e], tk, p);
            q[0] = p[0] + spread * particles_nu();
            q[1] = p[1];
            q[2] = p[2] + spread * particles_nu();
            particles_smoke(id, tk, q, v, in->eng_i[e], e == EE_FLAMES ? particles_flame_g(&vc->egc[e]) : particles_g(&vc->egc[e]), 1, tag);
        }
    }
}

/* The compact state (spec_effets_restants 2.1) of what the car's last pass kept: per wheel B and A x 7 and the skid
   integer / 8 (wheel 0 in the high byte of the first word), the disc glows (x 15, 4 bits each, wheel 0 the high ones of
   the word of bytes 4 and 5; spec_objets_etat 7), the engine (white x 3,
   black and flames x 7), and with sparks asked their count and spread (the last place's, 4 bits each), the mask of the
   29 places and the last place's velocity coded. Rounded as the game does (x + 0.5 cut). */
static int round_up(float x) {
    return (int)floorf(x + 0.5f);
}

/* The game's coding of a velocity on 32 bits (sub_490C90 as a landmark): x and z on 11 bits, y on 10, each a step of
   1/8 near 0 and of 1/4 past 63.875 (31.875 for y), bounded at 191.5 (95.5). */
static int code_axis(float v, float near, float off, float far, int bits) {
    int flag = 1 << (bits - 1), s;
    if (v <= near && v >= -near) s = (int)lrintf(v * 8.0f) & ~flag;
    else if (v < -near) s = v >= -far ? (int)lrintf((v + off) * 4.0f) : -(flag - 1);
    else s = v <= far ? ((int)lrintf((v - off) * 4.0f) | flag) : (flag | (flag - 1));
    return s & ((flag << 1) - 1);
}

static uint32_t code_velocity(const float v[3]) {
    uint32_t x = (uint32_t)code_axis(v[0], 63.875f, 63.75f, 191.5f, 11), y = (uint32_t)code_axis(v[1], 31.875f, 31.75f, 95.5f, 10),
             z = (uint32_t)code_axis(v[2], 63.875f, 63.75f, 191.5f, 11);
    return x | y << 11 | z << 21;
}

static float decode_axis(uint32_t field, int bits, float off) {
    int flag = 1 << (bits - 1), vb = bits - 1, s = (int)(field & (uint32_t)(flag - 1));
    float v;
    if (s & (1 << (vb - 1))) s -= 1 << vb;
    if (field & (uint32_t)flag) {
        v = (float)s * 0.25f;
        return v >= 0 ? v + off : v - off;
    }
    return (float)s * 0.125f;
}

static void decode_velocity(uint32_t c, float v[3]) {
    v[0] = decode_axis(c & 0x7FFu, 11, 63.75f);
    v[1] = decode_axis(c >> 11 & 0x3FFu, 10, 31.75f);
    v[2] = decode_axis(c >> 21 & 0x7FFu, 11, 63.75f);
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static uint32_t get32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void compact_of(const VfxCar *vc, uint8_t out[VFX_STATE]) {
    uint32_t wheels = 0;
    int i;
    memset(out, 0, VFX_STATE);
    for (i = 0; i < 4; i++) {
        int a = round_up(7.0f * clampf(vc->w[i].A, 0, 1)), b = round_up(7.0f * clampf(vc->w[i].B, 0, 1));
        int s = vc->w[i].skid_int < 24 ? vc->w[i].skid_int >> 3 : 3;
        wheels = wheels << 8 | (uint32_t)((b + 8 * (a + 8 * (s & 3))) & 0xFF);
    }
    put32(out, wheels);
    {
        unsigned g = 0;
        for (i = 0; i < 4; i++) g = g << 4 | (unsigned)(round_up(15.0f * clampf(vc->glow[i], 0, 1)) & 15);
        out[4] = (uint8_t)g;
        out[5] = (uint8_t)(g >> 8);
    }
    {
        int wh = round_up(3.0f * clampf(vc->eng_i[EE_WHITE], 0, 1)), bl = round_up(7.0f * clampf(vc->eng_i[EE_BLACK], 0, 1));
        int fl = round_up(7.0f * clampf(vc->eng_i[EE_FLAMES], 0, 1));
        out[6] = (uint8_t)(wh + 4 * (bl + 8 * fl));
    }
    if (vc->spark_mask) {
        int n = vc->spark_count > 15 ? 15 : vc->spark_count, s = vc->spark_spread > 15 ? 15 : vc->spark_spread;
        out[7] = (uint8_t)(s + 16 * n);
        put32(out + 8, vc->spark_mask);
        put32(out + 12, code_velocity(vc->spark_vel));
    }
}

/* The state's sending (sub_594EB0 as a landmark): at least 0.125 s after the last one, only when it changed, or at
   once past 4 s; the next is due nu / 32 later (one read of the table). 6 bytes when the engine byte and the mask are
   nil. */
static void compact_send(int car, VfxCar *vc, double t) {
    uint8_t st[VFX_STATE];
    double dt = t - vc->sent_t;
    compact_of(vc, st);
    memcpy(vc->last_state, st, sizeof(st));
    vc->state_nil = 1;
    {
        int i;
        for (i = 0; i < VFX_STATE; i++) vc->state_nil &= st[i] == 0;
    }
    if (vc->sent_ok && dt < 0.125) return;
    if (vc->sent_ok && dt <= 4.0 && memcmp(st, vc->sent, sizeof(st)) == 0) return;
    vc->sent_t = t + (double)(particles_nu() * 0.03125f);
    vc->sent_ok = 1;
    memcpy(vc->sent, st, sizeof(st));
    record(car, 0, t, st, st[6] == 0 && get32(st + 8) == 0 ? 6 : VFX_STATE, 0);
}

/* The sparks of a pass (spec_effets_restants 1.3): each place asked, its point in the world (the car's fixed point, or
   the wheel's centre lowered along the car's vertical: 0.15 m live, the rim's radius replayed), the global spark
   reaction. */
static void emit_sparks(VfxCar *vc, const float pos[3], const float rot[9], const float hub[4][3], double t, float frame_dt,
                        unsigned mask, const PhysFxSpark *req, int count, int spread, const float vel[3], int replay) {
    int sid = particles_global(TERRAIN_FX_SPARK), k, j;
    if (!mask || sid < 0) return;
    for (k = 0; k < PHYS_FX_SPARKS; k++) {
        float p[3];
        const float *v = req ? req[k].vel : vel;
        if (!(mask >> k & 1u)) continue;
        if (k >= PHYS_FX_RIM) {
            int i = k - PHYS_FX_RIM;
            float drop = replay ? vc->rim_r[i] : 0.15f;
            for (j = 0; j < 3; j++) p[j] = hub[i][j] - rot[3 + j] * drop;
        } else {
            /* The place's point, fixed in the car (spec_effets_restants 1.1): a request brings only its count, spread and
               velocity. */
            const float *l = vc->places[k];
            if (!vc->has_places) continue;
            for (j = 0; j < 3; j++) p[j] = pos[j] + rot[j] * l[0] + rot[3 + j] * l[1] + rot[6 + j] * l[2];
        }
        particles_sparks(sid, t, frame_dt, p, v, req ? req[k].count : count, req ? req[k].spread : spread);
        particles_prof_event(2);
    }
}

void vfx_pass(int car, const PhysFx *fx, const PhysFxEvents *ev, double t, float frame_dt, float throttle) {
    VfxCar *vc = car_of(car);
    VfxIn in;
    PhysFxSpark req[PHYS_FX_SPARKS];
    unsigned mask = 0;
    float tmin, dmin;
    uint64_t t0 = prof_now();
    int i, k;
    if (!vc || !fx) return;
    memset(&in, 0, sizeof(in));
    for (k = 0; k < 3; k++) {
        in.center[k] = 0.25f * (fx->hub[0][k] + fx->hub[1][k] + fx->hub[2][k] + fx->hub[3][k]);
        in.engine[k] = fx->engine[k];
        in.vel[k] = fx->vel[k];
    }
    memcpy(vc->places, fx->places, sizeof(vc->places));
    memcpy(vc->rim_r, fx->rim_r, sizeof(vc->rim_r));
    for (k = 0; k < 3; k++) {
        float d[3] = {fx->engine[0] - fx->pos[0], fx->engine[1] - fx->pos[1], fx->engine[2] - fx->pos[2]};
        vc->engine_at[k] = fx->rot[3 * k] * d[0] + fx->rot[3 * k + 1] * d[1] + fx->rot[3 * k + 2] * d[2];
    }
    vc->has_places = 1;
    in.car_wet = particles_car_wetness(car, in.center);
    /* The wheels (spec 3.1, 3.2): in contact when Fmax > 0; sigma = 1 - sqrt(g); A = [(sigma - 0.6) / 0.3], B = [2 (sigma -
       0.4)], dust |v| - 2, W the wetness under the wheel (the car's for an AI car); on the wet the tyre smoke, the hard
       skids and the dust stop, the dirt and the soft skids stay. */
    for (i = 0; i < 4; i++) {
        VfxWheel *w = &vc->w[i];
        memcpy(in.hub[i], fx->hub[i], sizeof(in.hub[i]));
        memcpy(in.hub_vel[i], fx->hub_vel[i], sizeof(in.hub_vel[i]));
        in.ter[i] = fx->ter[i];
        w->contact = fx->fmax[i] > 0;
        if (w->contact) {
            float g = clampf(fx->g[i], 0, 1), sig = 1.0f - sqrtf(g), v;
            w->A = clampf((sig - 0.6f) / 0.3f, 0, 1);
            w->B = clampf(2.0f * (sig - 0.4f), 0, 1);
            v = sqrtf(fx->hub_vel[i][0] * fx->hub_vel[i][0] + fx->hub_vel[i][1] * fx->hub_vel[i][1] + fx->hub_vel[i][2] * fx->hub_vel[i][2]);
            w->dust = v - 2.0f;
            w->W = fx->ai ? in.car_wet : fx->wet[i];
            if (w->W > 0) {
                w->A = 0;
                w->dust = 0;
            }
            in.any_contact = 1;
        } else {
            w->A = w->B = w->dust = w->W = 0;
        }
        w->skid_int = fx->ai ? 20 : (int)(w->B * 16.0f);
    }
    spacing(&tmin, &dmin);
    /* The game's order (sub_59B9E0, sub_577A50 as landmarks): the wheels, the engine, the sparks, the spray. */
    emit_wheels(car, vc, &in, t, tmin, dmin);
    /* The engine (spec 3.1, 3.2, 6.1): P1 white smoke, P2 black smoke, P3 flames. The player: a negative P (a partial
       failure) is |P| lambda, the overheating raises the white smoke to min(0.3, 0.05 (T - T_warn)) u + 0.2 lambda; an AI
       car's sentinel is half its throttle times (w / w_max)^3. */
    for (k = 0; k < EE_COUNT; k++) {
        float p = fx->p[k];
        if (fx->ai) {
            if (p == -789.0f) {
                float r = clampf(fx->ai_w_frac, 0, 2.0f);
                p = 0.5f * clampf(throttle, 0, 1) * r * r * r;
            } else if (p < 0) {
                p = -p;
            }
        } else if (p < 0) {
            p = -p * fx->lambda;
        }
        in.eng_i[k] = p;
    }
    if (!fx->ai && fx->oil_warn > 0 && fx->oil > fx->oil_warn) {
        float hot = fminf(0.3f, 0.05f * (fx->oil - fx->oil_warn)) * particles_u() + 0.2f * fx->lambda;
        if (in.eng_i[EE_WHITE] < hot) in.eng_i[EE_WHITE] = hot;
    }
    memcpy(vc->eng_i, in.eng_i, sizeof(vc->eng_i));
    vc->fire = in.eng_i[EE_FLAMES];
    emit_engine(car, vc, &in, t, tmin, dmin);
    vc->spark_mask = 0;
    if (ev) {
        int wid = particles_global(TERRAIN_FX_WALLSKID);
        /* An AI car's bottom (spec_effets_restants 1.2): the side its physics pass drew (rand() % 2) for its last
           request is the place asked. */
        memcpy(req, ev->spark, sizeof(req));
        mask = ev->spark_mask;
        for (k = 0; k < 2; k++) {
            int place;
            if (!ev->aib_n[k]) continue;
            place = PHYS_FX_BOTTOM + 2 * k + (ev->aib_side[k] & 1);
            memcpy(req[place].pos, fx->places[place], sizeof(req[place].pos));
            memcpy(req[place].vel, ev->aib_v[k], sizeof(req[place].vel));
            req[place].count = 15;
            req[place].spread = 10;
            mask |= 1u << place;
        }
        /* Sparks (spec 10.2) with the global reaction; kept for the compact state: the last place's. */
        vc->spark_mask = mask;
        for (k = 0; k < PHYS_FX_SPARKS; k++) {
            if (!(mask >> k & 1u)) continue;
            vc->spark_count = req[k].count;
            vc->spark_spread = req[k].spread;
            memcpy(vc->spark_vel, req[k].vel, sizeof(vc->spark_vel));
        }
        emit_sparks(vc, fx->pos, fx->rot, fx->hub, t, frame_dt, mask, req, 0, 0, 0, 0);
        /* Wall skids (spec 9), recorded for the replay. */
        for (k = 0; k < ev->wall_n; k++) {
            const PhysFxWall *w = &ev->wall[k];
            float rec[7];
            if (particles_ready(wid)) particles_wallskid(wid, t, w->pos, w->n, w->amount);
            memcpy(rec, w->pos, sizeof(w->pos));
            memcpy(rec + 3, w->n, sizeof(w->n));
            rec[6] = w->amount;
            record(car, 2, t, 0, 0, rec);
            particles_prof_event(1);
        }
    }
    emit_spray(car, vc, &in, t);
    /* The compact state for the replay (spec_effets_restants 2.3). */
    compact_send(car, vc, t);
    particles_prof_add((unsigned)(prof_now() - t0));
}

void vfx_set_glow(int car, const float glow[4]) {
    VfxCar *vc = car_of(car);
    int i;
    if (!vc) return;
    for (i = 0; i < 4; i++) vc->glow[i] = glow ? glow[i] : 0.0f;
}

void vfx_state_glow(const uint8_t state[VFX_STATE], float glow[4]) {
    unsigned g = (unsigned)state[4] | (unsigned)state[5] << 8;
    int i;
    for (i = 0; i < 4; i++) glow[i] = (float)(g >> (12 - 4 * i) & 15u) / 15.0f;
}

int vfx_compact(int car, uint8_t out[VFX_STATE]) {
    VfxCar *vc = car_of(car);
    if (!vc) return 0;
    memcpy(out, vc->last_state, VFX_STATE);
    return !vc->state_nil;
}

void vfx_pass_replay(int car, const uint8_t state[VFX_STATE], const float pos[3], const float rot[9], const float vel[3],
                     const float hub[4][3], const float radius[4], double t, float frame_dt) {
    VfxCar *vc = car_of(car);
    VfxIn in;
    float tmin, dmin;
    uint32_t wheels;
    uint64_t t0 = prof_now();
    int i, k;
    if (!vc || !state) return;
    memset(&in, 0, sizeof(in));
    for (k = 0; k < 3; k++) {
        in.center[k] = pos[k];
        in.vel[k] = vel[k];
    }
    /* The engine's point of the car as its live passes gave it, else the middle of the rear wheels. */
    for (k = 0; k < 3; k++) in.engine[k] = 0.5f * (hub[2][k] + hub[3][k]);
    in.car_wet = particles_car_wetness(car, pos);
    wheels = get32(state);
    /* Decoded as the game decodes a distant car (spec 3.3; spec_effets_restants 2.3): A and B / 7, the skid integer; a
       wheel touches when its centre less its radius is under the ground (a probe of 1.2 m); the dust |v| - 2 and W the
       car's where the wheel touches; the same cuts on the wet. */
    for (i = 0; i < 4; i++) {
        VfxWheel *w = &vc->w[i];
        int byte = (int)(wheels >> (8 * (3 - i)) & 0xFFu);
        float gy, nr[3], v;
        const TrackTerrain *ter = 0;
        memcpy(in.hub[i], hub[i], sizeof(in.hub[i]));
        memcpy(in.hub_vel[i], vel, sizeof(in.hub_vel[i]));
        w->A = (float)((byte >> 3) & 7) / 7.0f;
        w->B = (float)(byte & 7) / 7.0f;
        w->skid_int = (byte >> 3) & ~7;
        w->contact = 0;
        if (track_surface(hub[i][0], hub[i][2], hub[i][1] + 1.2f, &gy, nr, &ter)) {
            in.ter[i] = ter;
            w->contact = hub[i][1] - (radius ? radius[i] : 0) < gy;
        }
        v = sqrtf(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]);
        w->dust = w->contact ? v - 2.0f : 0;
        w->W = w->contact ? in.car_wet : 0;
        if (w->W > 0) {
            w->A = 0;
            w->dust = 0;
        }
        if (w->contact) in.any_contact = 1;
    }
    spacing(&tmin, &dmin);
    emit_wheels(car, vc, &in, t, tmin, dmin);
    in.eng_i[EE_WHITE] = (float)(state[6] & 3) / 3.0f;
    in.eng_i[EE_BLACK] = (float)((state[6] >> 2) & 7) / 7.0f;
    in.eng_i[EE_FLAMES] = (float)((state[6] >> 5) & 7) / 7.0f;
    memcpy(vc->eng_i, in.eng_i, sizeof(vc->eng_i));
    vc->fire = in.eng_i[EE_FLAMES];
    if (vc->has_places) {
        /* The engine's point: the live passes' (car space), put on the replayed pose. */
        float l[3];
        memcpy(l, vc->engine_at, sizeof(l));
        for (k = 0; k < 3; k++) in.engine[k] = pos[k] + rot[k] * l[0] + rot[3 + k] * l[1] + rot[6 + k] * l[2];
    }
    emit_engine(car, vc, &in, t, tmin, dmin);
    {
        /* The sparks of the state (spec_effets_restants 2.3): every place of the mask, the state's count, spread and
           velocity, again at each pass while the state holds them. */
        unsigned mask = get32(state + 8);
        float v[3];
        decode_velocity(get32(state + 12), v);
        if (mask) emit_sparks(vc, pos, rot, hub, t, frame_dt, mask, 0, state[7] >> 4, state[7] & 15, v, 1);
    }
    emit_spray(car, vc, &in, t);
    particles_prof_add((unsigned)(prof_now() - t0));
}

/* The probe under a wheel for its skid (spec 8.1): a vertical probe; the terrain's block. */
static int skid_probe(float x, float z, float y, float out[3], float n[3], const TrackTerrain **ter) {
    float gy;
    *ter = 0;
    if (!track_surface(x, z, y + 0.1f, &gy, n, ter)) return 0;
    out[0] = x;
    out[1] = gy + particles_overlay_height();
    out[2] = z;
    if (n[1] < 0) {
        n[0] = -n[0];
        n[1] = -n[1];
        n[2] = -n[2];
    }
    return 1;
}

static void half_vector(const float n[3], const float dir[3], float hw, float out[3]) {
    float c[3], l;
    c[0] = n[1] * dir[2] - n[2] * dir[1];
    c[1] = n[2] * dir[0] - n[0] * dir[2];
    c[2] = n[0] * dir[1] - n[1] * dir[0];
    l = sqrtf(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
    if (l > 1e-6f) {
        out[0] = c[0] * hw / l;
        out[1] = c[1] * hw / l;
        out[2] = c[2] * hw / l;
    } else {
        out[0] = out[1] = out[2] = 0;
    }
}

/* Skids (spec_effets 8.1): at every frame, the wheel's contact point probed, raised by Overlay Height; once it moved
   more than 0.1 m from the kept edge: its half width h (n x direction) normalised, and when the segment is under 20 m
   (else a teleport) a quad for each skid reaction of the block under the wheel, alpha 254 A (skid), 254 B
   (softskid), 63.5 W (wetskid) at the new end, the kept edge's at the other, none when both are nil; then this
   edge is kept. */
void vfx_skids(int car, const float contact[4][3], const float half[4], double t) {
    VfxCar *vc = car_of(car);
    uint64_t t0 = prof_now();
    int i, k;
    if (!vc) return;
    for (i = 0; i < 4; i++) {
        VfxWheel *w = &vc->w[i];
        float p[3], n[3], d[3], len, dir[3], h[3];
        int a[3], any, ids[8], nb = 0, r, blk;
        const TrackTerrain *ter = 0;
        if (contact[i][1] < -1.0e29f || !(half[i] > 0)) continue;
        a[0] = (int)lrintf(254.0f * clampf(w->A, 0, 1));
        a[1] = (int)lrintf(254.0f * clampf(w->B, 0, 1));
        a[2] = (int)lrintf(63.5f * clampf(w->W, 0, 1));
        any = a[0] || a[1] || a[2] || w->ka[0] || w->ka[1] || w->ka[2];
        if (g_lazy && !any && w->kept) {
            /* Port: no mark can be laid; the edge follows the wheel without a probe (its height and direction are
               found if a mark later starts from it). */
            for (k = 0; k < 3; k++) d[k] = contact[i][k] - w->kc[k];
            len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
            if (len > 0.1f) {
                memcpy(w->kc, contact[i], sizeof(w->kc));
                for (k = 0; k < 3; k++) w->kdir[k] = d[k] / len;
                w->probed = 0;
            }
            continue;
        }
        if (!skid_probe(contact[i][0], contact[i][2], contact[i][1], p, n, &ter)) continue;
        if (!w->kept) {
            memcpy(w->kc, p, sizeof(w->kc));
            memset(w->kh, 0, sizeof(w->kh));
            w->ka[0] = w->ka[1] = w->ka[2] = 0;
            w->kept = w->probed = 1;
            continue;
        }
        for (k = 0; k < 3; k++) d[k] = p[k] - w->kc[k];
        len = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        if (!(len > 0.1f)) continue;
        for (k = 0; k < 3; k++) dir[k] = d[k] / len;
        half_vector(n, dir, half[i], h);
        if (!w->probed) {
            /* The edge kept without a probe gets its ground now (a fixed point: the same answer as then). */
            float q[3], nq[3];
            const TrackTerrain *tq = 0;
            if (skid_probe(w->kc[0], w->kc[2], w->kc[1] + 0.5f, q, nq, &tq)) {
                memcpy(w->kc, q, sizeof(w->kc));
                half_vector(nq, w->kdir, half[i], w->kh);
            } else {
                memcpy(w->kh, h, sizeof(w->kh));
            }
            w->probed = 1;
        }
        if (len < 20.0f && ter) {
            blk = track_terrain_block(ter);
            nb = blk >= 0 ? particles_block(blk, ids, 8) : 0;
            for (r = 0; r < nb; r++) {
                const PartReaction *rx = particles_reaction(ids[r]);
                int s = rx ? (rx->type == TERRAIN_FX_SKID ? 0 : rx->type == TERRAIN_FX_SOFTSKID ? 1 : rx->type == TERRAIN_FX_WETSKID ? 2 : -1) : -1;
                if (s < 0 || !particles_ready(ids[r])) continue;
                if (!w->ka[s] && !a[s]) continue;
                particles_mark(ids[r], t, w->kc, w->kh, w->ka[s], p, h, a[s]);
            }
        }
        memcpy(w->kc, p, sizeof(w->kc));
        memcpy(w->kh, h, sizeof(w->kh));
        memcpy(w->ka, a, sizeof(w->ka));
        w->probed = 1;
    }
    particles_prof_add((unsigned)(prof_now() - t0));
}

int vfx_backfire(int car, double t) {
    VfxCar *vc = car_of(car);
    int r, snd;
    if (!vc) return 0;
    vc->bf_t0 = t;
    vc->bf_on = 1;
    /* One of the three sounds, a third each, by the game's rand() (spec_effets 7.2): < 10 922 the third, < 21 844 the
       second, else the first. */
    r = game_rand();
    snd = r < 10922 ? 3 : r < 21844 ? 2 : 1;
    vc->bf_sound = snd;
    record(car, 1, t, 0, 0, 0);
    particles_prof_event(0);
    return snd;
}

int vfx_backfire_frame(int car, double t, int frames) {
    VfxCar *vc = car_of(car);
    float s = settings_value("Backfire Anim Speed", 30.0f), dt;
    int k = 0;
    if (!vc) return 0;
    if (s < 1.0f) s = 1.0f;
    dt = (float)(t - vc->bf_t0);
    if (vc->bf_on && dt > 0 && dt < 32.0f / s) k = (int)floorf(dt * s + 0.5f + 0.5f);
    if (k != vc->bf_k) {
        vc->bf_k = k;
        /* Set only when the material has that image (sub_5D0950): past its last, the last one set stays. */
        if (k < frames) vc->bf_shown = k;
    }
    return vc->bf_shown;
}

int vfx_take_backfire_sound(int car) {
    VfxCar *vc = car_of(car);
    int s;
    if (!vc) return 0;
    s = vc->bf_sound;
    vc->bf_sound = 0;
    return s;
}

float vfx_fire(int car) {
    VfxCar *vc = car_of(car);
    return vc ? vc->fire : 0;
}

void vfx_wallskid(double t, const float pos[3], const float n[3], float amount) {
    int wid = particles_global(TERRAIN_FX_WALLSKID);
    if (particles_ready(wid)) particles_wallskid(wid, t, pos, n, amount);
}

void vfx_set_places(int car, const float places[25][3], const float rim_r[4], const float engine_at[3]) {
    VfxCar *vc = car_of(car);
    if (!vc || vc->has_places || !places) return;
    memcpy(vc->places, places, sizeof(vc->places));
    if (rim_r) memcpy(vc->rim_r, rim_r, sizeof(vc->rim_r));
    if (engine_at) memcpy(vc->engine_at, engine_at, sizeof(vc->engine_at));
    vc->has_places = 1;
}
