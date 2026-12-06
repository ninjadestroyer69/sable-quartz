/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "particles.h"

#include "gamerand.h"
#include "glview.h"
#include "omni.h"
#include "prof.h"
#include "sky.h"
#include "settings.h"
#include "shaders.h"
#include "weather.h"


#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* Reactions kept (the TDF's lines, shared when equal, or added from elsewhere); quads of one draw (16-bit indices). */
#define RX_MAX 96
#define QUADS_MAX 16383
/* Blocks of the moving effects' vertices, one written while the others are drawn or still read by the GPU: the steps
   write the next frame's beside the drawing of this one, and the display queue holds two frames (simthread.h). */
#define DYN_RING 4
/* The drops' tables (spec_meteo 4.1): 128 horizontal offsets in a 20 m disc, 16 kinds (axis and fall speed); a drop
   lives 0.39583 s, born 8 m above the camera's reference point. */
#define DROP_OFFSETS 128
#define DROP_KINDS 16
#define DROP_LIFE 0.39583f
#define DROP_RATE 2.5263f
/* NumWaypoints before the AIW is read (the memory plan): the largest installed lap is under 2 400 points. */
#define PLAN_WAYPOINTS 2048
/* The time factors (spec_effets 2.6): the table of 32 (smoke, dust, dirt, spray) and the flames' table of 4. */
static const float k_g32[32] = {0.6f, 6.1f, 5.0f, 6.1f, 3.9f, 6.1f, 5.0f, 6.1f, 2.8f, 6.1f, 5.0f, 6.1f, 3.9f, 6.1f, 5.0f, 6.1f,
                                1.7f, 6.1f, 5.0f, 6.1f, 3.9f, 6.1f, 5.0f, 6.1f, 2.8f, 6.1f, 5.0f, 6.1f, 3.9f, 6.1f, 5.0f, 6.1f};
static const float k_g4[4] = {1.7f, 2.8f, 1.7f, 3.9f};
static const float k_fx_factor[5] = {0, 0.216f, 0.36f, 0.6f, 1.0f};

/* A vertex of the effects (shaders.c, shader_effect_arrays): the materials' layout with one uv pair, 28 bytes; the
   colour's bytes are b g r a. */
typedef struct FxVert {
    float x, y, z;
    int8_t n[4];
    uint8_t c[4];
    float u, v;
} FxVert;

enum { K_NONE, K_SMOKE, K_SPRAY, K_SPARK, K_RAIN, K_MARK, K_GROOVE };

/* A place of a moving reserve: what it was prepared with (spec_effets 2.2), then its particle. */
typedef struct Puff {
    float env[3];    /* A', S', D' */
    float dur;       /* d */
    float kg;        /* growth factor 1 + 0.2 nu */
    float abase;     /* drops: 214 + 40 nu */
    float axis[3];   /* a unit axis (drops, sparks) */
    float p[3], v[3];/* smoke, spray: start and velocity; spark: position and velocity; drop: where it was born */
    float born, dies;
    float g, a0;     /* time factor, alpha at birth 0..255 */
    float speed;     /* spray: the car's speed */
    float pn[4];     /* spark: the ground's plane (n, n.p) */
    float nrm[3];    /* smoke, spray: the ground's normal at the start (the flow, spec_effets_restants 5) */
    int tag;         /* the flow tag (PART_FLOW_*, or a car) */
    uint8_t kind, live, has_plane;
} Puff;

/* A ground mark (skid, wall skid): its vertices are in the reserve's block; the wet skid fades from its ends' alphas. */
typedef struct Mark {
    float born, dies;
    float f[2];      /* wet skid: each end's factor, the kept end's then the new one's (spec_effets_restants 7.3) */
    uint8_t a[2], live, pad;
} Mark;

typedef struct Pool {
    PartReaction rx;
    int kind;
    int cap, cap4, head, used;
    Puff *pf;
    Mark *mk;
    FxVert *block;          /* marks and groove: their vertices (GPU heaps) */
    unsigned tex;
    float (*ofs)[2];        /* drops */
    float axis[DROP_KINDS][3], vf[DROP_KINDS];
    int ofs_i;
    float mf;               /* drops: Max x F */
    int live;
    int dfirst, dquads;     /* this frame's quads in the moving block */
    int order;              /* rank in the drawing order (spec 2.3) */
    int own;                /* a reaction the port added (particles_declare_own): its draws its own */
} Pool;

static Pool g_rx[RX_MAX];
static int g_rx_n;
static int g_order[RX_MAX], g_order_n;
/* Each [FEEDBACK] block's reactions. */
#define BLOCKS_MAX 160
#define BLOCK_RX 8
static signed char g_block_n[BLOCKS_MAX];
static unsigned char g_block_rx[BLOCKS_MAX][BLOCK_RX];
static float g_fx = 1.0f;
static int g_fx_level = 4;
static float g_overlay_h = 0.04f;
static int g_zbias = 1;
static int g_groove_on = 1;
/* The random tables (spec 2.6) and their shared counter. */
static float g_tu[256], g_tnu[256];
static unsigned char g_tc;
static int g_tables_made;
static double g_t;
/* The camera of the frame: its velocity (from its positions), its right and up axes. */
static float g_eye[3], g_cam_v[3], g_cam_r[3] = {1, 0, 0}, g_cam_u[3] = {0, 1, 0}, g_cam_f[3] = {0, 0, 1};
static int g_eye_ok;
static float g_frame_dt;
/* The light on a shaded effect (no NoShade in its Shader): L0NONDIRECTIONALT0 of coreshaders.mas, the vertex colour x
   saturate(material ambient + material diffuse), the system's material white for both: saturate(the scene's ambient +
   the sun's colour), no angle (spec_effets_restants 6). */
static float g_lit[3] = {1, 1, 1};
/* The drops' offsets mix the wall clock in the game (sub_5BD2A0 as a landmark): the port's own word stands for it. */
static uint32_t g_drop_mix = 0x2545F491u;
/* The moving effects' blocks; the one being written, the one the drawing reads, and what each pool has in it. */
static FxVert *g_dyn[DYN_RING];
static int g_dyn_cap, g_dyn_w, g_dyn_d = -1, g_dirty;
static int g_d_first[RX_MAX], g_d_quads[RX_MAX], g_d_used[RX_MAX], g_d_live;
static float g_d_lit[3] = {1, 1, 1}, g_d_gf;
/* The indices, shared by every draw (GPU heaps), and the two buffer objects the blocks are given to. */
static uint16_t *g_ib;
static int g_ib_quads;
static unsigned g_vbo, g_ibo;
/* The wet band's common alpha factor [4 (w_off - w_on)] in 0..1. */
static int g_wet_rx = -1;
static float g_gf;
static int g_live;
/* Each car's wetness and nearest waypoint (spray, the AI's wheels). */
#define CARS_MAX 128
static int g_car_wp[CARS_MAX];
static char g_status[400];
/* "prof fx:" counters since the last line. */
static struct {
    unsigned emit_us, frame_us, draw_us;
    unsigned long live, marks, draws, tris, backfires, walls, sparks;
    double pixels;
} g_pr;
static float g_focal = 300.0f;
static size_t g_plan_tex;

/* The game's two shared tables of 256 (sub_5BD200 as a landmark), drawn by the game's rand() when a mod loads, right
   after the generator is seeded (apps.c open_mod): first the 256 u = rand x (1/32767), then the 256
   nu = rand x (2/32767) - 1, each rounded once to float as the game's x87 does (the product and the difference are
   exact in double); the byte counter that walks both starts at 0. */
void particles_random_tables(void) {
    int i;
    for (i = 0; i < 256; i++) g_tu[i] = (float)game_rand() * (1.0f / 32767.0f);
    for (i = 0; i < 256; i++) g_tnu[i] = (float)((double)game_rand() * (double)(2.0f / 32767.0f) - 1.0);
    g_tc = 0;
    g_tables_made = 1;
}

/* Before any mod was loaded (a test of the effects alone). */
static void tables_make(void) {
    if (!g_tables_made) particles_random_tables();
}

/* The port's own draws, for the reactions it adds (particles_declare_own): set while such a reserve is made (the load,
   one thread), and read explicitly by its emission. */
static int g_own_draws;
static unsigned g_own_seq = 0x6C8E9CF5u;

static float own_u(void) {
    unsigned x = g_own_seq;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_own_seq = x;
    return (float)(x >> 8) * (1.0f / 16777216.0f);
}

static float own_nu(void) {
    /* A centred draw of the shape of the table nu (the sum of three uniforms, about -1.5 .. 1.5). */
    return own_u() + own_u() + own_u() - 1.5f;
}

/* The game's rand() for the effects' reserves, or the port's own word for its own reactions. */
static int fx_rand(void) {
    return g_own_draws ? (int)(own_u() * 32767.0f) : game_rand();
}

float particles_u(void) {
    if (g_own_draws) return own_u();
    return g_tu[g_tc++];
}

float particles_nu(void) {
    if (g_own_draws) return own_nu();
    return g_tnu[g_tc++];
}

void particles_shared_tables(const float **u, const float **nu, unsigned char **count) {
    tables_make();
    *u = g_tu;
    *nu = g_tnu;
    *count = &g_tc;
}

/* The counters move on before the read (spec_effets_restants 7.2): the first puff takes g[1]. */
float particles_g(unsigned char *counter) {
    unsigned char k = counter ? ++(*counter) : 0;
    return k_g32[k & 31];
}

float particles_flame_g(unsigned char *counter) {
    unsigned char k = counter ? ++(*counter) : 0;
    return k_g4[k & 3];
}

int particles_level(void) {
    return g_fx_level;
}

float particles_factor(void) {
    return g_fx;
}

float particles_overlay_height(void) {
    return g_overlay_h;
}

/* ---- the TDF's lines ---- */

static const char *const k_fx[16] = {"dust", "dirt", "whitesmoke", "tiresmoke", "blacksmoke", "flames", "spray", "skid",
                                     "softskid", "wetskid", "groove", "wetgroove", "particle", "spark", "rain", "wallskid"};

static int blend_of(const char *v) {
    static const char *const names[10] = {"Zero", "One", "SrcColor", "InvSrcColor", "SrcAlpha", "InvSrcAlpha", "DestAlpha", "InvDestAlpha",
                                          "DestColor", "InvDestColor"};
    int i;
    for (i = 0; i < 10; i++) {
        if (strcasecmp(v, names[i]) == 0) return i + 1;
    }
    /* "DstColor" and the others as the TDF's comment writes them. */
    if (strcasecmp(v, "DstAlpha") == 0) return 7;
    if (strcasecmp(v, "InvDstAlpha") == 0) return 8;
    if (strcasecmp(v, "DstColor") == 0) return 9;
    if (strcasecmp(v, "InvDstColor") == 0) return 10;
    return 0;
}

/* "(a, b, c)" or "a": up to n numbers; one number fills them all. */
static int vec_of(const char *v, float *out, int n) {
    int k = 0, i;
    if (*v == '(') v++;
    while (k < n) {
        char *end;
        float f;
        while (*v == ' ' || *v == ',' || *v == '\t') v++;
        f = strtof(v, &end);
        if (end == v) break;
        out[k++] = f;
        v = end;
    }
    if (k == 1)
        for (i = 1; i < n; i++) out[i] = out[0];
    return k;
}

int particles_parse(const char *text, PartReaction *out) {
    const char *p;
    char word[24];
    int i, n, have_asd = 0, have_duration = 0;
    if (!text || !out) return 0;
    for (p = text; *p && strncasecmp(p, "Reaction=", 9) != 0; p++) {
    }
    if (!*p) return 0;
    p += 9;
    for (n = 0; *p && *p != ' ' && *p != '\t' && n + 1 < (int)sizeof(word); p++) word[n++] = *p;
    word[n] = 0;
    memset(out, 0, sizeof(*out));
    out->type = -1;
    for (i = 0; i < 16; i++) {
        if (strcasecmp(word, k_fx[i]) == 0) out->type = i;
    }
    /* An unknown name ("shard" of some mods): the type is not set, the line is kept by nobody. */
    if (out->type < 0) return 0;
    /* The code's defaults (spec_effets 2.1), not the TDF comment's. */
    out->block = -1;
    out->scale[0] = out->scale[1] = out->scale[2] = 1.0f;
    out->power = 0.25f;
    out->ramp_speed = 16.0f;
    out->duration = 10.0f;
    out->asd[0] = out->asd[1] = out->asd[2] = 3.0f;
    out->distrib[0] = 0;
    out->distrib[1] = 1.0f;
    out->particle = PART_PLANE | PART_STAMPS | PART_SINGLESIDED;
    out->alpha = 1;
    out->src = 5;
    out->dst = 6;
    out->color = 0xFFFFFFFFu;
    /* Its keys, up to the next Reaction=. */
    for (;;) {
        char key[24], val[96];
        int k = 0, m = 0;
        while (*p == ' ' || *p == '\t') p++;
        if (!*p || strncasecmp(p, "Reaction=", 9) == 0) break;
        while (*p && *p != '=' && *p != ' ' && *p != '\t') {
            if (k + 1 < (int)sizeof(key)) key[k++] = *p;
            p++;
        }
        key[k] = 0;
        if (*p != '=') continue;
        p++;
        if (*p == '(') {
            while (*p && *p != ')') {
                if (m + 1 < (int)sizeof(val)) val[m++] = *p;
                p++;
            }
            if (*p == ')') p++;
        } else {
            while (*p && *p != ' ' && *p != '\t') {
                if (m + 1 < (int)sizeof(val)) val[m++] = *p;
                p++;
            }
        }
        val[m] = 0;
        if (strcasecmp(key, "Tex") == 0) {
            snprintf(out->tex, sizeof(out->tex), "%s%s", val, strchr(val, '.') ? "" : ".bmp");
        } else if (strcasecmp(key, "Max") == 0) {
            out->max = strcasecmp(val, "NumWaypoints") == 0 ? -1 : atoi(val);
        } else if (strcasecmp(key, "Scale") == 0) {
            vec_of(val, out->scale, 3);
        } else if (strcasecmp(key, "Growth") == 0) {
            vec_of(val, out->growth, 3);
        } else if (strcasecmp(key, "GrowthVel") == 0) {
            vec_of(val, out->growth_vel, 3);
        } else if (strcasecmp(key, "Power") == 0) {
            out->power = strtof(val, 0);
        } else if (strcasecmp(key, "RampSpeed") == 0) {
            out->ramp_speed = strtof(val, 0);
            if (out->ramp_speed < 1.0f) out->ramp_speed = 1.0f;
        } else if (strcasecmp(key, "OffsetVel") == 0) {
            out->offset_vel = strtof(val, 0);
        } else if (strcasecmp(key, "Duration") == 0) {
            out->duration = strtof(val, 0);
            have_duration = 1;
        } else if (strcasecmp(key, "ASDEnvelope") == 0) {
            vec_of(val, out->asd, 3);
            have_asd = 1;
        } else if (strcasecmp(key, "Distrib") == 0) {
            vec_of(val, out->distrib, 2);
            for (i = 0; i < 2; i++) out->distrib[i] = out->distrib[i] < 0 ? 0 : out->distrib[i] > 1.0f ? 1.0f : out->distrib[i];
        } else if (strcasecmp(key, "SrcBlend") == 0) {
            if (blend_of(val)) out->src = blend_of(val);
        } else if (strcasecmp(key, "DestBlend") == 0) {
            if (blend_of(val)) out->dst = blend_of(val);
        } else if (strcasecmp(key, "Color") == 0) {
            float c[4] = {255, 255, 255, 255};
            int nc = vec_of(val, c, 4), j;
            unsigned col = 0;
            if (nc == 1) c[3] = 255;
            for (j = 0; j < 4; j++) col |= (unsigned)(c[j] < 0 ? 0 : c[j] > 255 ? 255 : (int)c[j]) << (8 * j);
            out->color = col;
        } else if (strcasecmp(key, "Shader") == 0) {
            const char *s;
            out->noshade = 0;
            out->alpha = 0;
            for (s = val; *s; s++) {
                if (strncasecmp(s, "NoShade", 7) == 0) out->noshade = 1;
                if (strncasecmp(s, "AlphaChannel", 12) == 0) out->alpha = 1;
            }
        } else if (strcasecmp(key, "Pixel") == 0) {
            /* The word anywhere in the line, whatever its case (sub_49BD00). */
            const char *w;
            out->keep_detail = 0;
            for (w = val; *w && !out->keep_detail; w++) out->keep_detail = strncasecmp(w, "NoReduceDetail", 14) == 0;
        } else if (strcasecmp(key, "Particle") == 0) {
            static const char *const words[8] = {"Plane", "Box", "Cross", "GMTFile", "Stamps", "Billboards", "Deformable", "SingleSided"};
            char *t, *save = 0;
            out->particle = 0;
            for (t = strtok_r(val, "+", &save); t; t = strtok_r(0, "+", &save)) {
                for (i = 0; i < 8; i++) {
                    if (strcasecmp(t, words[i]) == 0) out->particle |= 1u << i;
                }
            }
        }
        /* TopSpeed (a key of the block), DistBetweenParticles, ASDDEnvelope, Mat, GMT, EMap: no reader in 1.255. */
    }
    /* Duration is A + S + D when the envelope is given (sub_49BD00). */
    if (have_asd) out->duration = out->asd[0] + out->asd[1] + out->asd[2];
    (void)have_duration;
    return 1;
}

/* Every value read equal: one reaction (sub_49AE90). */
static int same_reaction(const PartReaction *a, const PartReaction *b) {
    PartReaction x = *a, y = *b;
    x.block = y.block = 0;
    return memcmp(&x, &y, sizeof(x)) == 0;
}

int particles_add(const PartReaction *rx) {
    Pool *pl;
    PartReaction r;
    int i;
    if (!rx) return -1;
    r = *rx;
    /* Compare without the padding's luck: the struct is zeroed by particles_parse before it is filled. */
    for (i = 0; i < g_rx_n; i++) {
        if (same_reaction(&g_rx[i].rx, &r)) return i;
    }
    if (g_rx_n >= RX_MAX) return -1;
    pl = &g_rx[g_rx_n];
    memset(pl, 0, sizeof(*pl));
    pl->rx = r;
    return g_rx_n++;
}

static int g_declare_own;

void particles_declare_own(const char *text) {
    g_declare_own = 1;
    particles_declare(text, -1);
    g_declare_own = 0;
}

void particles_declare(const char *text, int block) {
    const char *p = text;
    while (p && *p) {
        PartReaction rx;
        const char *at = p;
        while (*at && strncasecmp(at, "Reaction=", 9) != 0) at++;
        if (!*at) break;
        if (particles_parse(at, &rx)) {
            int id;
            rx.block = block;
            id = particles_add(&rx);
            if (id >= 0) g_rx[id].own = g_declare_own;
            if (id >= 0 && block >= 0 && block < BLOCKS_MAX && g_block_n[block] < BLOCK_RX) g_block_rx[block][(int)g_block_n[block]++] = (unsigned char)id;
        }
        p = at + 9;
    }
}

int particles_block(int block, int *ids, int cap) {
    int n, i;
    if (block < 0 || block >= BLOCKS_MAX) return 0;
    n = g_block_n[block];
    if (n > cap) n = cap;
    for (i = 0; i < n; i++) ids[i] = g_block_rx[block][i];
    return n;
}

int particles_global(int type) {
    int i, id = -1;
    for (i = 0; i < g_rx_n; i++) {
        if (g_rx[i].rx.type == type) id = i;
    }
    return id;
}

const PartReaction *particles_reaction(int id) {
    return id >= 0 && id < g_rx_n ? &g_rx[id].rx : 0;
}

int particles_ready(int id) {
    return id >= 0 && id < g_rx_n && g_rx[id].cap > 0;
}

/* ---- load ---- */

static int kind_of(int type) {
    switch (type) {
    case TERRAIN_FX_DUST:
    case TERRAIN_FX_DIRT:
    case TERRAIN_FX_WHITESMOKE:
    case TERRAIN_FX_TIRESMOKE:
    case TERRAIN_FX_BLACKSMOKE:
    case TERRAIN_FX_FLAMES: return K_SMOKE;
    case TERRAIN_FX_SPRAY: return K_SPRAY;
    case TERRAIN_FX_SPARK: return K_SPARK;
    case TERRAIN_FX_RAIN: return K_RAIN;
    case TERRAIN_FX_SKID:
    case TERRAIN_FX_SOFTSKID:
    case TERRAIN_FX_WETSKID:
    case TERRAIN_FX_WALLSKID: return K_MARK;
    case TERRAIN_FX_GROOVE:
    case TERRAIN_FX_WETGROOVE: return K_GROOVE;
    default: return K_NONE; /* particle (12): a GMT per car, no TDF installed declares it (spec 12): not ported */
    }
}

/* The three passes of the reserves' making (spec 2.3), which are also the drawing order: the marks, then flames,
   parts, sparks and drops, then the rest. */
static int pass_of(int type) {
    switch (type) {
    case TERRAIN_FX_SKID:
    case TERRAIN_FX_SOFTSKID:
    case TERRAIN_FX_WETSKID:
    case TERRAIN_FX_GROOVE:
    case TERRAIN_FX_WETGROOVE:
    case TERRAIN_FX_WALLSKID: return 0;
    case TERRAIN_FX_FLAMES:
    case TERRAIN_FX_PARTICLE:
    case TERRAIN_FX_SPARK:
    case TERRAIN_FX_RAIN: return 1;
    default: return 2;
    }
}

/* Groove, wet band and wall skids keep Max whole (spec 2.2); the others Max x F rounded. */
static int cap_at(const Pool *pl, float f, int waypoints) {
    int t = pl->rx.type, max = pl->rx.max < 0 ? waypoints : pl->rx.max;
    float c;
    if (kind_of(t) == K_NONE || max <= 0) return 0;
    /* An internal system must be a Plane (sub_5EC0F0: "Plane is the only supported type"; Box and Cross alone make
       none); GMTFile takes the GMT path, which no installed reaction uses and the port does not make (spec_effets_restants
       4). */
    if (!(pl->rx.particle & PART_PLANE) || (pl->rx.particle & PART_GMTFILE)) return 0;
    if (t == TERRAIN_FX_GROOVE || t == TERRAIN_FX_WETGROOVE || t == TERRAIN_FX_WALLSKID) c = (float)max;
    else c = (float)lrintf((float)max * f);
    if (c > QUADS_MAX) c = QUADS_MAX;
    return (int)c;
}

/* The places the game prepares for a reaction (spec 2.2): Max x F rounded (Max whole for the groove, the wet band and
   the wall skids), none when its system cannot be made (no Plane, or a GMT one). A particle reaction (12) is made and
   prepared though nothing ever feeds it (spec_effets_restants 3). */
static int game_places(const Pool *pl, float f, int waypoints) {
    int t = pl->rx.type, max = pl->rx.max < 0 ? waypoints : pl->rx.max;
    if (t < 0 || max <= 0 || !(pl->rx.particle & PART_PLANE) || (pl->rx.particle & PART_GMTFILE)) return 0;
    if (t == TERRAIN_FX_GROOVE || t == TERRAIN_FX_WETGROOVE || t == TERRAIN_FX_WALLSKID) return max;
    return (int)lrintf((float)max * f);
}

static int level_now(void) {
    int lvl = (int)settings_value("Special FX", 1.0f);
    return lvl < 0 ? 0 : lvl > 4 ? 4 : lvl;
}

void particles_reset(void) {
    int i;
    for (i = 0; i < g_rx_n; i++) {
        free(g_rx[i].pf);
        free(g_rx[i].mk);
        free(g_rx[i].ofs);
        glview_block_free(g_rx[i].block);
    }
    memset(g_rx, 0, sizeof(g_rx));
    g_rx_n = 0;
    g_order_n = 0;
    memset(g_block_n, 0, sizeof(g_block_n));
    for (i = 0; i < DYN_RING; i++) {
        glview_block_free(g_dyn[i]);
        g_dyn[i] = 0;
    }
    g_dyn_cap = 0;
    g_dyn_w = 0;
    g_dyn_d = -1;
    g_dirty = g_d_live = 0;
    memset(g_d_quads, 0, sizeof(g_d_quads));
    memset(g_d_used, 0, sizeof(g_d_used));
    glview_block_free(g_ib);
    g_ib = 0;
    g_ib_quads = 0;
    g_wet_rx = -1;
    g_gf = g_d_gf = 0;
    g_live = 0;
    g_eye_ok = 0;
    g_status[0] = 0;
    tables_make();
}

/* GPU memory (port, glview.h GLM_EFFECTS): the reserves' vertices at Special FX 4 whatever the level, the moving ones
   in each of the DYN_RING blocks, and the indices. The maps are in already (particles_load_textures). */
static size_t plan_bytes(int level, int waypoints) {
    size_t marks = 0, moving = 0;
    int i, biggest = 0;
    for (i = 0; i < g_rx_n; i++) {
        int c = cap_at(&g_rx[i], k_fx_factor[level], waypoints), k = kind_of(g_rx[i].rx.type);
        if (c <= 0) continue;
        if (c > biggest) biggest = c;
        if (k == K_MARK || k == K_GROOVE) marks += (size_t)c;
        else moving += (size_t)c;
    }
    return (marks + moving * DYN_RING) * 4u * sizeof(FxVert) + (size_t)biggest * 6u * sizeof(uint16_t);
}

void particles_plan(unsigned (*tex_kib)(const char *name)) {
    size_t tex = 0;
    int i, j;
    for (i = 0; tex_kib && i < g_rx_n; i++) {
        int dup = 0;
        if (kind_of(g_rx[i].rx.type) == K_NONE || !g_rx[i].rx.tex[0] || g_rx[i].rx.max == 0) continue;
        for (j = 0; j < i && !dup; j++) dup = strcasecmp(g_rx[j].rx.tex, g_rx[i].rx.tex) == 0 && kind_of(g_rx[j].rx.type) != K_NONE && g_rx[j].rx.max != 0;
        if (!dup) tex += (size_t)tex_kib(g_rx[i].rx.tex) * 1024u;
    }
    g_plan_tex = tex;
    glview_budget_hold(GLM_EFFECTS, plan_bytes(4, PLAN_WAYPOINTS) + tex);
}

void particles_load_textures(unsigned (*tex)(const char *name, int keep)) {
    int i, j;
    if (!tex) return;
    for (i = 0; i < g_rx_n; i++) {
        if (kind_of(g_rx[i].rx.type) == K_NONE || !g_rx[i].rx.tex[0] || g_rx[i].rx.max == 0) continue;
        /* The same map for another reaction is loaded once. */
        for (j = 0; j < i; j++) {
            if (g_rx[j].tex && strcasecmp(g_rx[j].rx.tex, g_rx[i].rx.tex) == 0) {
                g_rx[i].tex = g_rx[j].tex;
                break;
            }
        }
        if (!g_rx[i].tex) g_rx[i].tex = tex(g_rx[i].rx.tex, g_rx[i].rx.keep_detail);
    }
    shader_effect_ready();
}

/* A unit axis from three reads (sub_498060, sub_49C5E0 as landmarks): (third, second, first) normalised, no draw thrown
   away; (0, 1, 0) when nil. */
static void unit_random(float out[3]) {
    float a = particles_nu(), b = particles_nu(), c = particles_nu(), l;
    out[0] = c;
    out[1] = b;
    out[2] = a;
    l = out[0] * out[0] + out[1] * out[1] + out[2] * out[2];
    if (l == 0) {
        out[0] = out[2] = 0;
        out[1] = 1.0f;
        return;
    }
    l = 1.0f / sqrtf(l);
    out[0] *= l;
    out[1] *= l;
    out[2] *= l;
}

/* A place prepared with its own draws (spec 2.2; spec_effets_restants 7.1): d, A', S', D' each x (1 + 0.2 nu), Distrib
   on u, the base alpha 214 + 40 nu, k_g, the axis, then its kind 0..15 by the game's rand() (the game's sequence, not
   the effects' tables). q 0: only the draws (a reaction the port makes no reserve for, as particle). */
static void prepare_one(const PartReaction *rx, Puff *q) {
    float dur = (1.0f + 0.2f * particles_nu()) * rx->duration, env[3], ax[3], abase, kg;
    int j, kind;
    for (j = 0; j < 3; j++) env[j] = (1.0f + 0.2f * particles_nu()) * rx->asd[j];
    if (particles_u() < rx->distrib[0]) {
        dur *= rx->distrib[1];
        env[1] *= rx->distrib[1];
        env[2] *= rx->distrib[1];
    }
    abase = 214.0f + 40.0f * particles_nu();
    kg = 1.0f + 0.2f * particles_nu();
    unit_random(ax);
    kind = fx_rand() % 16;
    if (!q) return;
    q->dur = dur;
    memcpy(q->env, env, sizeof(env));
    q->abase = abase;
    q->kg = kg;
    memcpy(q->axis, ax, sizeof(ax));
    q->kind = (uint8_t)kind;
    q->live = 0;
}

static void prepare(Pool *pl) {
    int k;
    for (k = 0; k < pl->cap; k++) prepare_one(&pl->rx, &pl->pf[k]);
}

/* c: r g b a. */
static void put_uv(FxVert *v, const float p[3], float u, float t, const uint8_t c[4]) {
    v->x = p[0];
    v->y = p[1];
    v->z = p[2];
    v->n[0] = v->n[2] = v->n[3] = 0;
    v->n[1] = 127;
    v->c[0] = c[2];
    v->c[1] = c[1];
    v->c[2] = c[0];
    v->c[3] = c[3];
    v->u = u;
    v->v = t;
}

/* The groove and the wet band (spec_effets 11; spec_effets_restants 7.4): a quad from each waypoint of the lap to the
   next, every one made (the test meant to skip two nil ends is always true); the groove centred on wp_pos + wp_perp
   (wp_path[0] + wp_groove_lat), GrooveWidth wide, the alpha of each end trunc(254 wp_galpha); the wet band on
   wp_path[1], GrooveWidthWet wide, a common alpha. The centre is probed (ground at most 1 m above it); without ground
   there, nothing is adjusted (the waypoint's height, no offsets). Else while the - side has no ground the width loses
   0.25 m and the centre moves 0.125 m to the + side, then the same for the + side; the band's height is
   max(the centre's ground, the mean of the two sides') + GrooveHeightOffset + Overlay Height and its edges follow the
   slope across, half the difference of the sides' grounds each (uv following each edge). */
static void groove_build(Pool *pl, int wet, float width, float hoff) {
    int n = track_line_count(), i, q = 0, first = -1, loops;
    float (*ea)[3], (*eb)[3], (*uv)[2];
    uint8_t *alpha, *ok;
    if (n <= 1 || width <= 0 || pl->cap <= 0) return;
    ea = malloc(sizeof(*ea) * (size_t)n);
    eb = malloc(sizeof(*eb) * (size_t)n);
    uv = malloc(sizeof(*uv) * (size_t)n);
    alpha = calloc((size_t)n, 1);
    ok = calloc((size_t)n, 1);
    if (!ea || !eb || !uv || !alpha || !ok) goto done;
    pl->block = glview_block_alloc((size_t)pl->cap * 4u * sizeof(FxVert), wet ? "wet band" : "groove");
    if (!pl->block) goto done;
    for (i = 0; i < n; i++) {
        TrackPoint p;
        float c[3], h = 0.5f * width, cut_m = 0, cut_p = 0, yc, ym = 0, yp = 0, nr[3], lat, base;
        int k;
        if (!track_line(i, &p) || p.branch != 0) continue;
        if (first < 0) first = i;
        lat = wet ? p.wet : p.path0 + p.groove_lat;
        c[0] = p.x - p.px * p.dry + p.px * lat;
        c[1] = p.y - p.py * p.dry + p.py * lat;
        c[2] = p.z - p.pz * p.dry + p.pz * lat;
        base = c[1] + 1.0f;
        if (!track_height(c[0], c[2], base, &yc, nr)) {
            /* No ground at the centre: the waypoint's height, no offsets. */
            for (k = 0; k < 3; k++) {
                ea[i][k] = c[k] + (k == 1 ? 0 : (k == 0 ? p.px : p.pz) * h);
                eb[i][k] = c[k] - (k == 1 ? 0 : (k == 0 ? p.px : p.pz) * h);
            }
        } else {
            float d;
            /* The - side, then the + side: 0.25 m less width and the centre 0.125 m away while that side has no ground. */
            while (h > 0 && !track_height(c[0] - p.px * h, c[2] - p.pz * h, base, &ym, nr)) {
                h -= 0.125f;
                c[0] += p.px * 0.125f, c[2] += p.pz * 0.125f;
                cut_m += 0.25f;
            }
            while (h > 0 && !track_height(c[0] + p.px * h, c[2] + p.pz * h, base, &yp, nr)) {
                h -= 0.125f;
                c[0] -= p.px * 0.125f, c[2] -= p.pz * 0.125f;
                cut_p += 0.25f;
            }
            if (h < 0) h = 0;
            c[1] = fmaxf(yc, 0.5f * (ym + yp)) + hoff + g_overlay_h;
            d = 0.5f * (yp - ym);
            for (k = 0; k < 3; k++) {
                ea[i][k] = c[k] + (k == 1 ? d : (k == 0 ? p.px : p.pz) * h);
                eb[i][k] = c[k] - (k == 1 ? d : (k == 0 ? p.px : p.pz) * h);
            }
        }
        uv[i][0] = cut_p / width;
        uv[i][1] = 1.0f - cut_m / width;
        {
            float a = wet ? 1.0f : p.galpha;
            alpha[i] = (uint8_t)(wet ? 255 : (int)(254.0f * (a < 0 ? 0 : a > 1.0f ? 1.0f : a)));
        }
        ok[i] = 1;
    }
    /* Round the lap from its first point, 12 000 at most. */
    for (i = first, loops = 0; i >= 0 && loops < 12000 && q < pl->cap; loops++) {
        TrackPoint p;
        int j;
        if (!track_line(i, &p)) break;
        j = p.next;
        if (j < 0 || j >= n) break;
        if (ok[i] && ok[j]) {
            FxVert *w = pl->block + 4 * q;
            uint8_t ci[4] = {255, 255, 255, alpha[i]}, cj[4] = {255, 255, 255, alpha[j]};
            put_uv(w + 0, ea[i], uv[i][0], 0, ci);
            put_uv(w + 1, eb[i], uv[i][1], 0, ci);
            put_uv(w + 2, eb[j], uv[j][1], 1.0f, cj);
            put_uv(w + 3, ea[j], uv[j][0], 1.0f, cj);
            q++;
        }
        i = j;
        if (i == first) break;
    }
    pl->used = q;
    pl->live = q;
done:
    free(ea);
    free(eb);
    free(uv);
    free(alpha);
    free(ok);
}

void particles_track_ready(const ParticlesTrack *t) {
    int nwp = track_line_count(), i, k, pass, biggest = 0, moving = 0, marks = 0;
    int lvl = level_now();
    int was = glview_mem_category(GLM_EFFECTS);
    float zb;
    g_fx_level = lvl;
    g_fx = k_fx_factor[lvl];
    g_overlay_h = settings_value("Overlay Height", 0.04f);
    if (g_overlay_h < 0) g_overlay_h = 0;
    if (g_overlay_h > 1.0f) g_overlay_h = 1.0f;
    zb = settings_value("Overlay Z Bias", 1.0f);
    g_zbias = zb >= 0 && zb <= 15.0f ? (int)zb : 0;
    g_groove_on = settings_value("Groove", 1.0f) >= 0.5f;
    /* The drawing order: the three passes, each in the list's order. */
    g_order_n = 0;
    for (pass = 0; pass < 3; pass++) {
        for (i = 0; i < g_rx_n; i++) {
            if (pass_of(g_rx[i].rx.type) == pass) {
                g_rx[i].order = g_order_n;
                g_order[g_order_n++] = i;
            }
        }
    }
    /* The reserves in the order the game makes them (spec 2.3), each place prepared with its draws as the game prepares
       every place of every reserve (marks and groove too; a reaction the port makes nothing for, as particle, only
       draws), the drops' tables after the drops' places (spec_effets_restants 7.1). */
    for (k = 0; k < g_order_n; k++) {
        Pool *pl = &g_rx[g_order[k]];
        int type = pl->rx.type, places = game_places(pl, g_fx, nwp), p;
        i = g_order[k];
        pl->kind = kind_of(type);
        pl->cap = cap_at(pl, g_fx, nwp);
        pl->cap4 = cap_at(pl, 1.0f, nwp);
        pl->head = pl->used = pl->live = 0;
        if (pl->kind != K_SMOKE && pl->kind != K_SPRAY && pl->kind != K_SPARK && pl->kind != K_RAIN) {
            for (p = 0; p < places; p++) prepare_one(&pl->rx, 0);
        }
        /* Option Groove 0: neither the groove nor the wet band (spec 11.1); their places are still prepared. */
        if (pl->kind == K_GROOVE && !g_groove_on) pl->cap = 0;
        if (pl->cap <= 0) continue;
        if (pl->cap > biggest) biggest = pl->cap;
        if (pl->kind == K_MARK) {
            pl->mk = calloc((size_t)pl->cap, sizeof(Mark));
            pl->block = pl->mk ? glview_block_alloc((size_t)pl->cap * 4u * sizeof(FxVert), "marks") : 0;
            if (!pl->mk || !pl->block) {
                free(pl->mk);
                pl->mk = 0;
                glview_block_free(pl->block);
                pl->block = 0;
                pl->cap = 0;
                continue;
            }
            marks += pl->cap;
        } else if (pl->kind == K_GROOVE) {
            groove_build(pl, type == TERRAIN_FX_WETGROOVE, type == TERRAIN_FX_WETGROOVE ? t->groove_wet_width : t->groove_width,
                         t->groove_height);
            if (!pl->block) {
                pl->cap = 0;
                continue;
            }
            if (type == TERRAIN_FX_WETGROOVE && g_wet_rx < 0) g_wet_rx = i;
            marks += pl->used;
        } else {
            pl->pf = calloc((size_t)pl->cap, sizeof(Puff));
            if (!pl->pf) {
                pl->cap = 0;
                continue;
            }
            /* A reaction the port added draws from its own sequence (particles_declare_own). */
            g_own_draws = pl->own;
            prepare(pl);
            for (p = pl->cap; p < places; p++) prepare_one(&pl->rx, 0);
            moving += pl->cap;
            if (pl->kind == K_RAIN) {
                int o;
                pl->mf = (float)(pl->rx.max < 0 ? nwp : pl->rx.max) * g_fx;
                pl->ofs = malloc(sizeof(*pl->ofs) * DROP_OFFSETS);
                /* 128 offsets in the disc of 20 m (spec_effets_restants 7.1): x = 20 nu, z from 17 random bits of a word
                   that mixes a read of u, the game's rand() and, in the game, the wall clock (the port's own word stands
                   for it); both drawn again outside the disc. */
                for (o = 0; o < DROP_OFFSETS; o++) {
                    float x, z;
                    int n = 0;
                    do {
                        uint32_t r;
                        x = 20.0f * particles_nu();
                        (void)particles_u();
                        g_drop_mix = g_drop_mix * 1664525u + 1013904223u;
                        r = (g_drop_mix >> 7) * (uint32_t)(2 * fx_rand() + 1);
                        z = ((float)(r & 0x1FFFFu) * (1.0f / 65536.0f) - 1.0f) * 20.0f;
                    } while (x * x + z * z >= 400.0f && ++n < 64);
                    if (pl->ofs) {
                        pl->ofs[o][0] = x;
                        pl->ofs[o][1] = z;
                    }
                }
                for (o = 0; o < DROP_KINDS; o++) {
                    unit_random(pl->axis[o]);
                    pl->vf[o] = -24.0f - 3.0f * particles_u();
                }
            }
            g_own_draws = 0;
        }
    }
    if (moving > 0) {
        g_dyn_cap = moving;
        for (k = 0; k < DYN_RING; k++) {
            g_dyn[k] = glview_block_alloc((size_t)moving * 4u * sizeof(FxVert), "moving effects");
            if (!g_dyn[k]) g_dyn_cap = 0;
        }
    }
    if (biggest > 0) {
        g_ib = glview_block_alloc((size_t)biggest * 6u * sizeof(uint16_t), "effects' indices");
        if (g_ib) {
            for (i = 0; i < biggest; i++) {
                g_ib[6 * i + 0] = (uint16_t)(4 * i);
                g_ib[6 * i + 1] = (uint16_t)(4 * i + 1);
                g_ib[6 * i + 2] = (uint16_t)(4 * i + 2);
                g_ib[6 * i + 3] = (uint16_t)(4 * i);
                g_ib[6 * i + 4] = (uint16_t)(4 * i + 2);
                g_ib[6 * i + 5] = (uint16_t)(4 * i + 3);
            }
            g_ib_quads = biggest;
        }
    }
    if (!g_vbo) g_vbo = gfx_buf_new();
    if (!g_ibo) g_ibo = gfx_buf_new();
    glview_mem_category(was);
    {
        size_t n = 0;
        int lost = 0;
        for (i = 0; i < g_rx_n; i++) {
            if (kind_of(g_rx[i].rx.type) != K_NONE && g_rx[i].rx.max != 0 && g_rx[i].rx.tex[0] && !g_rx[i].tex) lost++;
        }
        n += (size_t)snprintf(g_status + n, sizeof(g_status) - n,
                              "particles: Special FX %d (x%.3f), %d reactions (TDF shared), marks %d quads, moving %d places (x%d blocks), "
                              "%u KiB (level 4: %u KiB), Overlay Height %.3f, Z Bias %d, Groove %d%s",
                              g_fx_level, g_fx, g_rx_n, marks, moving, DYN_RING,
                              (unsigned)(plan_bytes(lvl, nwp) / 1024u), (unsigned)(plan_bytes(4, nwp) / 1024u), g_overlay_h, g_zbias, g_groove_on,
                              lost ? " ; textures missing" : "");
        for (i = 0; i < g_order_n && n + 40 < sizeof(g_status); i++) {
            const Pool *pl = &g_rx[g_order[i]];
            if (pl->cap <= 0) continue;
            n += (size_t)snprintf(g_status + n, sizeof(g_status) - n, "%s %s %d", i ? "," : ";", k_fx[pl->rx.type], pl->cap);
        }
    }
    for (i = 0; i < CARS_MAX; i++) g_car_wp[i] = -1;
}

void particles_session(void) {
    int i, k;
    for (i = 0; i < g_rx_n; i++) {
        Pool *pl = &g_rx[i];
        if (pl->kind == K_GROOVE) continue;
        for (k = 0; k < pl->cap; k++) {
            if (pl->pf) pl->pf[k].live = 0;
            if (pl->mk) pl->mk[k].live = 0;
        }
        pl->head = pl->used = pl->live = 0;
    }
    g_eye_ok = 0;
    g_gf = -1.0f;
}

/* ---- emission ---- */

static Puff *take(Pool *pl) {
    Puff *q;
    if (!pl->pf || pl->cap <= 0) return 0;
    q = &pl->pf[pl->head];
    pl->head = (pl->head + 1) % pl->cap;
    return q;
}

/* A smoke (sub_4986A0 as a landmark; spec_effets_restants 7.2): only with places; born at t, dies (A' + S' + D') / g
   later; alpha (190 + 64 u) x intensity; the ground under the start (at most 0.25 m above it; without, its normal up
   and 0.25 m lower); a wheel's puff stands on it at half its height, rising at half its growth; the engine's at least
   there, its rise at least what keeps its bottom on the ground over its life. */
void particles_smoke(int id, double t, const float p[3], const float v[3], float intensity, float g, int engine, int tag) {
    Pool *pl;
    Puff *q;
    const PartReaction *rx;
    float gy, life, floor_y, nr[3];
    int k;
    if (id < 0 || id >= g_rx_n) return;
    pl = &g_rx[id];
    if (pl->kind != K_SMOKE || pl->cap <= 0 || !(g > 0)) return;
    q = take(pl);
    if (!q) return;
    rx = &pl->rx;
    q->born = (float)t;
    q->g = g;
    life = (q->env[0] + q->env[1] + q->env[2]) / g;
    q->dies = q->born + life;
    memcpy(q->p, p, sizeof(q->p));
    memcpy(q->v, v, sizeof(q->v));
    q->tag = tag;
    q->a0 = (190.0f + 64.0f * particles_u()) * intensity;
    if (track_height(p[0], p[2], p[1] + 0.25f, &gy, nr)) {
        if (nr[1] < 0)
            for (k = 0; k < 3; k++) nr[k] = -nr[k];
        memcpy(q->nrm, nr, sizeof(nr));
    } else {
        q->nrm[0] = q->nrm[2] = 0;
        q->nrm[1] = 1.0f;
        gy = p[1] - 0.25f;
    }
    floor_y = gy + 0.5f * rx->scale[1];
    if (!engine) {
        q->p[1] = floor_y;
        q->v[1] = 0.5f * q->kg * rx->growth[1];
    } else {
        float vmin;
        q->p[1] = p[1] > floor_y ? p[1] : floor_y;
        vmin = 0.5f * q->kg * rx->growth[1] - (life > 0 ? (q->p[1] - floor_y) / life : 0);
        if (q->v[1] < vmin) q->v[1] = vmin;
    }
    q->live = 1;
}

/* A spray (sub_498480 as a landmark; spec_meteo 4.3; spec_effets_restants 7.2): with the car above 1 m/s and places;
   alpha (190 + 64 u) W, times |v| / RampSpeed below it; the start moved OffsetVel along the velocity, then set on the
   ground there (at most 0.25 m above it; without, 0.25 m lower); a tenth of the velocity; |v| kept for the growth. */
void particles_spray(int id, double t, const float p[3], const float vel[3], float wet, float g, int tag) {
    Pool *pl;
    Puff *s;
    float speed, a0, gy, nr[3], q[3];
    int k;
    if (id < 0 || id >= g_rx_n) return;
    pl = &g_rx[id];
    if (pl->kind != K_SPRAY) return;
    speed = sqrtf(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]);
    if (speed < 1.0f || pl->cap <= 0) return;
    s = take(pl);
    if (!s) return;
    s->born = (float)t;
    s->g = g;
    s->dies = s->born + (g > 0 ? (s->env[0] + s->env[1] + s->env[2]) / g : 0);
    a0 = (190.0f + 64.0f * particles_u()) * wet;
    if (speed < pl->rx.ramp_speed) a0 *= speed / pl->rx.ramp_speed;
    s->a0 = a0;
    s->tag = tag;
    for (k = 0; k < 3; k++) q[k] = vel[k] * (pl->rx.offset_vel / speed) + p[k];
    if (track_height(q[0], q[2], q[1] + 0.25f, &gy, nr)) {
        if (nr[1] < 0)
            for (k = 0; k < 3; k++) nr[k] = -nr[k];
        memcpy(s->nrm, nr, sizeof(nr));
    } else {
        s->nrm[0] = s->nrm[2] = 0;
        s->nrm[1] = 1.0f;
        gy = q[1] - 0.25f;
    }
    s->p[0] = q[0];
    s->p[1] = gy;
    s->p[2] = q[2];
    for (k = 0; k < 3; k++) s->v[k] = 0.1f * vel[k];
    s->speed = speed;
    s->live = 1;
}

/* A spray of sparks (sub_4991E0 as a landmark; spec_effets 10.2; spec_effets_restants 1.3): the ground's plane under
   the point asked (at most 0.25 m above it; without, none); count x F rounded sparks, each born now and dying its
   place's duration later, at the point plus a share nu of half the frame's path plus nu spread / 128 on each axis,
   raised onto the plane when under it with u spread / 128 more (that read only then), velocity plus nu spread / 64 on
   each axis; its alpha the place's base. */
void particles_sparks(int id, double t, float frame_dt, const float p[3], const float v[3], int count, int spread) {
    Pool *pl;
    float gy, nr[3], pn[4], sp = (float)spread / 128.0f;
    int n, i, k, has;
    if (id < 0 || id >= g_rx_n) return;
    pl = &g_rx[id];
    if (pl->kind != K_SPARK || pl->cap <= 0) return;
    has = track_height(p[0], p[2], p[1] + 0.25f, &gy, nr);
    if (has) {
        float l = sqrtf(nr[0] * nr[0] + nr[1] * nr[1] + nr[2] * nr[2]);
        if (!(l > 1e-6f)) {
            nr[0] = nr[2] = 0;
            nr[1] = l = 1.0f;
        }
        if (nr[1] < 0) l = -l;
        for (k = 0; k < 3; k++) pn[k] = nr[k] / l;
        pn[3] = pn[0] * p[0] + pn[1] * gy + pn[2] * p[2];
    } else {
        pn[0] = pn[2] = 0;
        pn[1] = 1.0f;
        pn[3] = -3.4028235e38f;
    }
    n = (int)lrintf((float)count * g_fx);
    for (i = 0; i < n; i++) {
        Puff *s = take(pl);
        float nu, d;
        if (!s) return;
        s->born = (float)t;
        s->dies = s->born + s->dur;
        nu = particles_nu();
        for (k = 0; k < 3; k++) s->p[k] = 0.5f * v[k] * frame_dt * nu + particles_nu() * sp + p[k];
        d = pn[0] * s->p[0] + pn[1] * s->p[1] + pn[2] * s->p[2];
        if (pn[3] > d) {
            float up = pn[3] - d + sp * particles_u();
            for (k = 0; k < 3; k++) s->p[k] += pn[k] * up;
        }
        for (k = 0; k < 3; k++) s->v[k] = particles_nu() * (float)spread / 64.0f + v[k];
        memcpy(s->pn, pn, sizeof(pn));
        s->has_plane = 1;
        s->a0 = (float)(lrintf(s->abase) & 0xFF);
        s->live = 1;
    }
}

static Mark *mark_take(Pool *pl, int *slot) {
    Mark *m;
    if (!pl->mk || !pl->block || pl->cap <= 0) return 0;
    *slot = pl->head;
    m = &pl->mk[pl->head];
    pl->head = (pl->head + 1) % pl->cap;
    if (pl->used < pl->cap) pl->used++;
    return m;
}

void particles_mark(int id, double t, const float c0[3], const float h0[3], int a0, const float c1[3], const float h1[3], int a1) {
    Pool *pl;
    Mark *m;
    FxVert *w;
    float p[3];
    uint8_t ca[4] = {255, 255, 255, 0}, cb[4] = {255, 255, 255, 0};
    int slot, k;
    if (id < 0 || id >= g_rx_n) return;
    pl = &g_rx[id];
    if (pl->kind != K_MARK || pl->rx.type == TERRAIN_FX_WALLSKID) return;
    m = mark_take(pl, &slot);
    if (!m) return;
    a0 = a0 < 0 ? 0 : a0 > 255 ? 255 : a0;
    a1 = a1 < 0 ? 0 : a1 > 255 ? 255 : a1;
    m->born = (float)t;
    m->live = 1;
    /* skid and softskid never die (only the ring takes their place back); the wet skid lives Duration (spec 8.3). */
    m->dies = pl->rx.type == TERRAIN_FX_WETSKID ? m->born + pl->rx.duration : 3.0e38f;
    ca[3] = (uint8_t)a0;
    cb[3] = (uint8_t)a1;
    if (pl->rx.type == TERRAIN_FX_WETSKID) {
        /* The game reads each end's factor from the low byte of the edge's colour (always 0xFF): 255 / 254 at the new
           end, less the frame's share of Duration at the kept one, held to 1 (spec_effets_restants 7.3); written by its
           fade at the next frame. */
        float dur = pl->rx.duration > 1e-3f ? pl->rx.duration : 1e-3f, old = 255.0f / 254.0f - g_frame_dt / dur;
        m->f[1] = 255.0f / 254.0f;
        m->f[0] = old < 0 ? 0 : old > 1.0f ? 1.0f : old;
        ca[3] = cb[3] = 0;
    }
    m->a[0] = (uint8_t)a0;
    m->a[1] = (uint8_t)a1;
    /* The game's corners (sub_49B1E0): the kept edge's + side (0, 0), the new edge's + side (0, 1), its - side (1, 1),
       the kept edge's - side (1, 0): v along, u across from the + side (spec_effets_restants 4.1). */
    w = pl->block + 4 * slot;
    for (k = 0; k < 3; k++) p[k] = c0[k] + h0[k];
    put_uv(w + 0, p, 0, 0, ca);
    for (k = 0; k < 3; k++) p[k] = c1[k] + h1[k];
    put_uv(w + 1, p, 0, 1.0f, cb);
    for (k = 0; k < 3; k++) p[k] = c1[k] - h1[k];
    put_uv(w + 2, p, 1.0f, 1.0f, cb);
    for (k = 0; k < 3; k++) p[k] = c0[k] - h0[k];
    put_uv(w + 3, p, 1.0f, 0, ca);
}

void particles_wallskid(int id, double t, const float p[3], const float n[3], float amount) {
    Pool *pl;
    Mark *m;
    FxVert *w;
    float c[3], ref[3], a1[3], a2[3], l, hx, hy, q[3];
    uint8_t col[4] = {255, 255, 255, 0};
    int slot, k, a;
    if (id < 0 || id >= g_rx_n) return;
    pl = &g_rx[id];
    if (pl->kind != K_MARK || pl->rx.type != TERRAIN_FX_WALLSKID) return;
    a = (int)lrintf(254.0f * (amount < 0 ? 0 : amount > 1.0f ? 1.0f : amount));
    if (a <= 0) return;
    m = mark_take(pl, &slot);
    if (!m) return;
    m->born = (float)t;
    m->dies = 3.0e38f;
    m->a[0] = m->a[1] = (uint8_t)a;
    m->live = 1;
    col[3] = (uint8_t)a;
    /* Centre = contact + normal x Overlay Height; axis 1 = (ref x n) normalised, ref (0, 1, 0) unless |n_y| > 0.99, then
       (1, 0, 0); axis 2 = axis 1 x n (spec 9). */
    for (k = 0; k < 3; k++) c[k] = p[k] + n[k] * g_overlay_h;
    ref[0] = ref[2] = 0;
    ref[1] = 1.0f;
    if (fabsf(n[1]) > 0.99f) {
        ref[0] = 1.0f;
        ref[1] = 0;
    }
    a1[0] = ref[1] * n[2] - ref[2] * n[1];
    a1[1] = ref[2] * n[0] - ref[0] * n[2];
    a1[2] = ref[0] * n[1] - ref[1] * n[0];
    l = sqrtf(a1[0] * a1[0] + a1[1] * a1[1] + a1[2] * a1[2]);
    if (!(l > 1e-6f)) return;
    for (k = 0; k < 3; k++) a1[k] /= l;
    /* Axis 2 = n x axis 1, normalised (sub_499A90 as a landmark); the corners p + e1 + e2 (0, 0), p + e1 - e2 (0, 1),
       p - e1 - e2 (1, 1), p - e1 + e2 (1, 0) (spec_effets_restants 4.1). */
    a2[0] = n[1] * a1[2] - n[2] * a1[1];
    a2[1] = n[2] * a1[0] - n[0] * a1[2];
    a2[2] = n[0] * a1[1] - n[1] * a1[0];
    l = sqrtf(a2[0] * a2[0] + a2[1] * a2[1] + a2[2] * a2[2]);
    if (l > 0)
        for (k = 0; k < 3; k++) a2[k] /= l;
    hx = 0.5f * pl->rx.scale[0];
    hy = 0.5f * pl->rx.scale[1];
    w = pl->block + 4 * slot;
    for (k = 0; k < 3; k++) q[k] = c[k] + a1[k] * hx + a2[k] * hy;
    put_uv(w + 0, q, 0, 0, col);
    for (k = 0; k < 3; k++) q[k] = c[k] + a1[k] * hx - a2[k] * hy;
    put_uv(w + 1, q, 0, 1.0f, col);
    for (k = 0; k < 3; k++) q[k] = c[k] - a1[k] * hx - a2[k] * hy;
    put_uv(w + 2, q, 1.0f, 1.0f, col);
    for (k = 0; k < 3; k++) q[k] = c[k] - a1[k] * hx + a2[k] * hy;
    put_uv(w + 3, q, 1.0f, 0, col);
}

/* A mark taken away: its alpha to 0 (the quad stays in the block, drawn invisible until its place is taken again). */
static void mark_clear(Pool *pl, int k) {
    FxVert *w = pl->block + 4 * k;
    int j;
    pl->mk[k].live = 0;
    for (j = 0; j < 4; j++) w[j].c[3] = 0;
}

void particles_rewind(double t) {
    int i, k;
    for (i = 0; i < g_rx_n; i++) {
        Pool *pl = &g_rx[i];
        if (pl->kind != K_MARK || !pl->mk) continue;
        for (k = 0; k < pl->cap; k++) {
            if (pl->mk[k].live && pl->mk[k].born > (float)t) mark_clear(pl, k);
        }
    }
}

/* ---- the car's wetness (spec_meteo 4.3) ---- */

float particles_car_wetness(int car, const float pos[3]) {
    float on = weather_wet_on(), off = weather_wet_off();
    int n = track_line_count(), best, i, k;
    float bd = 1e30f;
    TrackPoint p;
    if (on == off || n <= 0) return on;
    best = car >= 0 && car < CARS_MAX ? g_car_wp[car] : -1;
    if (best < 0 || best >= n) {
        for (i = 0; i < n; i++) {
            float dx, dz, d;
            if (!track_line(i, &p)) continue;
            dx = p.x - pos[0];
            dz = p.z - pos[2];
            d = dx * dx + dz * dz;
            if (d < bd) {
                bd = d;
                best = i;
            }
        }
    } else {
        int cur = best;
        for (k = 0; k < 2; k++) {
            int w = cur, steps;
            for (steps = 0; steps < 12 && w >= 0 && w < n; steps++) {
                float dx, dz, d;
                if (!track_line(w, &p)) break;
                dx = p.x - pos[0];
                dz = p.z - pos[2];
                d = dx * dx + dz * dz;
                if (d < bd) {
                    bd = d;
                    best = w;
                }
                w = k ? p.prev : p.next;
            }
        }
        if (bd > 400.0f) best = -1;
    }
    if (car >= 0 && car < CARS_MAX) g_car_wp[car] = best;
    if (best < 0 || !track_line(best, &p)) return off;
    {
        float lat = (pos[0] - (p.x - p.px * p.dry)) * p.px + (pos[1] - (p.y - p.py * p.dry)) * p.py + (pos[2] - (p.z - p.pz * p.dry)) * p.pz;
        return weather_wet_at(lat - p.wet);
    }
}

/* ---- each frame ---- */

/* Drops (spec_meteo 4.1): round(dt Max F sqrt(h) 2.5263) born each frame, Max being the reserve (the TDF's Max x F
   already), at the camera moved on by 0.25 s of its velocity, offset by (2 nu, 0, 2 nu), then each 8 m up at the next
   of the 128 offsets; alpha round(A 0.8 sqrt(h)). */
static void rain_emit(Pool *pl, float h, float dt, double t) {
    float sq = sqrtf(h), ref[3];
    int n = (int)lrintf(dt * pl->mf * g_fx * sq * DROP_RATE), i;
    if (n <= 0 || !pl->ofs) return;
    if (n > pl->cap) n = pl->cap;
    ref[0] = g_eye[0] + 0.25f * g_cam_v[0] + 2.0f * (pl->own ? own_nu() : particles_nu());
    ref[1] = g_eye[1] + 0.25f * g_cam_v[1];
    ref[2] = g_eye[2] + 0.25f * g_cam_v[2] + 2.0f * (pl->own ? own_nu() : particles_nu());
    for (i = 0; i < n; i++) {
        Puff *q = take(pl);
        float a = q->abase * 0.8f * sq;
        pl->ofs_i = (pl->ofs_i + 1) % DROP_OFFSETS;
        q->p[0] = ref[0] + pl->ofs[pl->ofs_i][0];
        q->p[1] = ref[1] + 8.0f;
        q->p[2] = ref[2] + pl->ofs[pl->ofs_i][1];
        q->born = (float)t;
        q->dies = (float)t + DROP_LIFE;
        q->a0 = a < 0 ? 0 : a > 255.0f ? 255.0f : rintf(a);
        q->live = 1;
    }
}

/* The colour of a system's vertices (spec_effets_restants 4): a Deformable system's are the particle's (white, its
   alpha); the others' are the particle's times the model quad's (Color's rgb, alpha 255 x the scene light's diffuse
   intensity, 1 without Intensity), byte by byte over 256 (white: 254). */
static void shade(const PartReaction *rx, uint8_t col[4]) {
    int k;
    if (rx->particle & PART_DEFORMABLE) {
        col[0] = col[1] = col[2] = 255;
    } else {
        for (k = 0; k < 3; k++) col[k] = (uint8_t)((255u * ((rx->color >> (8 * k)) & 255u)) >> 8);
    }
    col[3] = 255;
}

/* The alpha of a non-deformable particle's vertices: a x 255 / 256 (the light's intensity 1). */
static uint8_t stamp_alpha(int a) {
    return (uint8_t)(((unsigned)(a & 0xFF) * 255u) >> 8);
}

/* A trail quad (drops, sparks; sub_498E00, sub_498C40 as landmarks): P - W (0, 0), P + W (0, 1), P + W - T (1, 1),
   P - W - T (1, 0) (spec_effets_restants 4.1). */
static void trail_quad(FxVert *v, const float P[3], const float w[3], const float tr[3], const uint8_t col[4]) {
    float c4[3];
    int k;
    for (k = 0; k < 3; k++) c4[k] = P[k] - w[k];
    put_uv(v, c4, 0, 0, col);
    for (k = 0; k < 3; k++) c4[k] = P[k] + w[k];
    put_uv(v + 1, c4, 0, 1, col);
    for (k = 0; k < 3; k++) c4[k] = P[k] + w[k] - tr[k];
    put_uv(v + 2, c4, 1, 1, col);
    for (k = 0; k < 3; k++) c4[k] = P[k] - w[k] - tr[k];
    put_uv(v + 3, c4, 1, 0, col);
}

/* The width of a trail: T x axis brought to half Scale[y] (straight up when T x axis is nil). */
static void trail_width(const float T[3], const float a[3], float half, float W[3]) {
    float c[3], l;
    c[0] = T[1] * a[2] - T[2] * a[1];
    c[1] = T[2] * a[0] - T[0] * a[2];
    c[2] = T[0] * a[1] - T[1] * a[0];
    l = sqrtf(c[0] * c[0] + c[1] * c[1] + c[2] * c[2]);
    if (l > 1e-6f) {
        W[0] = c[0] * half / l;
        W[1] = c[1] * half / l;
        W[2] = c[2] * half / l;
    } else {
        W[0] = W[2] = 0;
        W[1] = half;
    }
}

/* ---- the flow round the cars (spec_effets_restants 5; sub_498870, sub_4989D0, sub_49D060, sub_49CCC0, sub_49D6C0,
   sub_49D360 as landmarks). Every key 0 by default and in xfg: without them nothing below acts. ---- */

#define FLOW_CARS_MAX 128
static PartFlowCar g_flow[FLOW_CARS_MAX];
static float g_flow_sum[FLOW_CARS_MAX];
static int g_flow_n, g_flow_cur = -1;
/* Vehicle Flow Offset O and Radius R, R^2, L = O + R, L sqrt 2: set when the reserves are made. */
static float g_flow_o = 3.1f, g_flow_r2 = 16.0f, g_flow_l = 7.1f, g_flow_lw = 10.04092f;
/* The options of the frame: Smoke Flow, Rainspray Flow, Spark Flow, Raindrop Flow. */
static int g_flow_smoke, g_flow_spray, g_flow_spark, g_flow_drop;

static int flow_cmp(const void *a, const void *b) {
    float x = ((const float *)a)[0], y = ((const float *)b)[0];
    return x < y ? -1 : x > y;
}

void particles_flow_cars(const PartFlowCar *cars, int n, int current) {
    struct {
        float sum;
        int i;
    } key[FLOW_CARS_MAX];
    int i;
    if (n > FLOW_CARS_MAX) n = FLOW_CARS_MAX;
    if (n < 0 || !cars) n = 0;
    /* Ranked by x + z of their centre, as the game keeps them (sub_4979B0). */
    for (i = 0; i < n; i++) {
        key[i].sum = cars[i].center[0] + cars[i].center[2];
        key[i].i = i;
    }
    qsort(key, (size_t)n, sizeof(key[0]), flow_cmp);
    for (i = 0; i < n; i++) {
        g_flow[i] = cars[key[i].i];
        g_flow_sum[i] = key[i].sum;
    }
    g_flow_n = n;
    g_flow_cur = current;
}

static const PartFlowCar *flow_car(int id) {
    int i;
    for (i = 0; i < g_flow_n; i++) {
        if (g_flow[i].id == id) return &g_flow[i];
    }
    return 0;
}

/* Over the sphere of radius R whose centre hangs O under a car's flow centre along the particle's ground normal: a
   particle whose bottom is inside is pushed out along that normal and narrows (sub_498870). */
static void flow_sphere(float p[3], float s[3], const float nv[3], const float F[3]) {
    float q[3], a, l2, h, k2, m;
    int j;
    for (j = 0; j < 3; j++) q[j] = p[j] - nv[j] * 0.5f * s[0] - (F[j] - nv[j] * g_flow_o);
    if (!(g_flow_r2 > q[0] * q[0] + q[1] * q[1] + q[2] * q[2])) return;
    a = q[0] * nv[0] + q[1] * nv[1] + q[2] * nv[2];
    l2 = 0;
    for (j = 0; j < 3; j++) {
        float d = q[j] - nv[j] * a;
        l2 += d * d;
    }
    h = g_flow_r2 - l2;
    if (!(h > 0)) return;
    k2 = sqrtf(h) - a;
    if (!(k2 > 0)) return;
    p[0] += nv[0] * k2;
    m = nv[1] * k2;
    {
        float half = s[0] * 0.5f;
        if (half >= m) half = m;
        s[0] -= half;
        p[1] += m - 0.5f * half;
    }
    p[2] += k2 * nv[2];
}

/* The cars near (x, z) whose sum x + z of the reference falls in (s - w, s + w] and within d on x and z. */
static int flow_near(const PartFlowCar *c, float sum, float x, float z, float w, float d, int box) {
    float cx = box ? c->pos[0] : c->center[0], cz = box ? c->pos[2] : c->center[2], cs = cx + cz;
    return cs > sum - w && cs <= sum + w && fabsf(cx - x) < d && fabsf(cz - z) < d;
}

/* A smoke (types 0..5) after its position and size: with Smoke Flow over every car near but the tag's, else over the
   tag's car alone. */
static void flow_smoke(const Puff *s, float c[3], float sz[3]) {
    int i;
    if (s->tag == PART_FLOW_NONE || !g_flow_n) return;
    if (g_flow_smoke) {
        for (i = 0; i < g_flow_n; i++) {
            const PartFlowCar *f = &g_flow[i];
            if (f->id == s->tag || !flow_near(f, c[0] + c[2], c[0], c[2], g_flow_lw, g_flow_l, 0)) continue;
            flow_sphere(c, sz, s->nrm, f->center);
        }
    } else if (s->tag >= 0) {
        const PartFlowCar *f = flow_car(s->tag);
        if (f && fabsf(f->center[0] - c[0]) < g_flow_l && fabsf(f->center[2] - c[2]) < g_flow_l) flow_sphere(c, sz, s->nrm, f->center);
    }
}

/* A spray: Rainspray Flow 1 over the car of the view, 2 over the others near, 3 over every car near. */
static void flow_spray(const Puff *s, float c[3], float sz[3]) {
    int i;
    if (!g_flow_n) return;
    if (g_flow_spray == 1) {
        const PartFlowCar *f = flow_car(g_flow_cur);
        if (f && fabsf(f->center[0] - c[0]) < g_flow_l && fabsf(f->center[2] - c[2]) < g_flow_l) flow_sphere(c, sz, s->nrm, f->center);
    } else if (g_flow_spray == 2 || g_flow_spray == 3) {
        int skip = (g_flow_spray & 1) ? PART_FLOW_NONE : g_flow_cur;
        for (i = 0; i < g_flow_n; i++) {
            const PartFlowCar *f = &g_flow[i];
            if (f->id == skip || !flow_near(f, c[0] + c[2], c[0], c[2], g_flow_lw, g_flow_l, 0)) continue;
            flow_sphere(c, sz, s->nrm, f->center);
        }
    }
}

/* Round a car's box (sub_4989D0): the step from p to q in the car's frame; when it crosses the box's x planes inside its
   y and z, p goes back onto the x face nearer the step's middle, carried past it by what the step went beyond. */
static void flow_box(const float q[3], float p[3], const PartFlowCar *c) {
    float lq[3], lp[3], d[3], x;
    int j, k;
    for (j = 0; j < 3; j++) {
        lq[j] = 0;
        lp[j] = 0;
        for (k = 0; k < 3; k++) {
            lq[j] += (q[k] - c->pos[k]) * c->rot[3 * j + k];
            lp[j] += (p[k] - c->pos[k]) * c->rot[3 * j + k];
        }
    }
    if (!((c->hi[0] > lq[0] && c->lo[0] < lp[0]) || (c->lo[0] < lq[0] && c->hi[0] > lp[0]))) return;
    if (!(c->hi[2] > lq[2] && c->lo[2] < lp[2]) && !(c->lo[2] < lq[2] && lp[2] < c->hi[2])) return;
    if (!(lq[1] < c->hi[1] && c->lo[1] < lp[1]) && !(c->lo[1] < lq[1] && lp[1] < c->hi[1])) return;
    if ((lq[0] + lp[0]) * 0.5f >= 0.5f * (c->lo[0] + c->hi[0])) x = lq[0] <= lp[0] ? lp[0] - lq[0] + c->hi[0] : c->hi[0];
    else x = lq[0] > lp[0] ? c->lo[0] - (lq[0] - lp[0]) : c->lo[0];
    d[0] = x;
    d[1] = lp[1];
    d[2] = lp[2];
    for (j = 0; j < 3; j++) p[j] = c->pos[j] + c->rot[j] * d[0] + c->rot[3 + j] * d[1] + c->rot[6 + j] * d[2];
}

/* A spark or a drop after its step (mode its option): 1 the car of the view within 4 m, 2 or 3 the cars near within 4 m,
   the car of the view only with Spark Flow's bit 1 (the drops read Spark Flow there too, as the game does). */
static void flow_points(int mode, const float q[3], float p[3]) {
    int i;
    if (!(mode & 3) || !g_flow_n) return;
    if (mode == 1) {
        const PartFlowCar *f = flow_car(g_flow_cur);
        if (f && fabsf(f->pos[0] - p[0]) < 4.0f && fabsf(f->pos[2] - p[2]) < 4.0f) flow_box(q, p, f);
        return;
    }
    for (i = 0; i < g_flow_n; i++) {
        const PartFlowCar *f = &g_flow[i];
        if (!flow_near(f, p[0] + p[2], p[0], p[2], 5.6568542f, 4.0f, 1)) continue;
        if (!(g_flow_spark & 1) && f->id == g_flow_cur) continue;
        flow_box(q, p, f);
    }
}

static int rain_quads(Pool *pl, double t, float dt, FxVert *v, int room) {
    float T[DROP_KINDS][3], W[DROP_KINDS][3], half = 0.5f * pl->rx.scale[1];
    uint8_t base[4];
    int k, q = 0;
    shade(&pl->rx, base);
    for (k = 0; k < DROP_KINDS; k++) {
        T[k][0] = (0 - g_cam_v[0]) / 32.0f;
        T[k][1] = (pl->vf[k] - g_cam_v[1]) / 32.0f;
        T[k][2] = (0 - g_cam_v[2]) / 32.0f;
        trail_width(T[k], pl->axis[k], half, W[k]);
    }
    pl->live = 0;
    for (k = 0; k < pl->cap; k++) {
        Puff *d = &pl->pf[k];
        float age, P[3];
        uint8_t col[4];
        if (!d->live) continue;
        age = (float)(t - d->born);
        if (age >= DROP_LIFE || age < -1.0f) {
            d->live = 0;
            continue;
        }
        /* The fall (sub_49D360): y + v_f dt, then the flow from (x, y - v_f / 32, z). */
        d->p[1] += pl->vf[d->kind] * dt;
        if (g_flow_drop & 3) {
            float qn[3] = {d->p[0], d->p[1] - pl->vf[d->kind] * 0.03125f, d->p[2]};
            flow_points(g_flow_drop, qn, d->p);
        }
        pl->live++;
        if (q >= room || d->a0 <= 0) continue;
        memcpy(P, d->p, sizeof(P));
        memcpy(col, base, 3);
        col[3] = (uint8_t)d->a0;
        trail_quad(v + 4 * q, P, W[d->kind], T[d->kind], col);
        q++;
    }
    return q;
}

/* Sparks (spec_effets 10.3): moved by their velocity, gravity, under the ground's plane put back on it with their
   velocity reflected and halved; a trail (v - v_camera) / 32 as the drops; no fading, gone at their death. */
static int spark_quads(Pool *pl, double t, float dt, FxVert *v, int room) {
    float half = 0.5f * pl->rx.scale[1];
    uint8_t col[4];
    int k, q = 0, j;
    shade(&pl->rx, col);
    pl->live = 0;
    for (k = 0; k < pl->cap; k++) {
        Puff *s = &pl->pf[k];
        float T[3], W[3];
        if (!s->live) continue;
        if ((float)t >= s->dies || (float)t < s->born) {
            s->live = 0;
            continue;
        }
        for (j = 0; j < 3; j++) s->p[j] += s->v[j] * dt;
        s->v[1] -= 9.81f * dt;
        if (s->has_plane) {
            float d = s->pn[0] * s->p[0] + s->pn[1] * s->p[1] + s->pn[2] * s->p[2] - s->pn[3];
            if (d < 0) {
                float vn = s->v[0] * s->pn[0] + s->v[1] * s->pn[1] + s->v[2] * s->pn[2];
                for (j = 0; j < 3; j++) {
                    s->p[j] -= d * s->pn[j];
                    s->v[j] -= 2.0f * vn * s->pn[j];
                    if (dt >= 0) s->v[j] *= 0.5f;
                }
            }
        }
        if (g_flow_spark & 3) {
            float qn[3];
            for (j = 0; j < 3; j++) qn[j] = s->p[j] + s->v[j] * 0.03125f;
            flow_points(g_flow_spark, qn, s->p);
        }
        pl->live++;
        if (q >= room) continue;
        for (j = 0; j < 3; j++) T[j] = (s->v[j] - g_cam_v[j]) / 32.0f;
        trail_width(T, s->axis, half, W);
        col[3] = (uint8_t)s->a0;
        if (col[3] == 0) continue;
        trail_quad(v + 4 * q, s->p, W, T, col);
        q++;
    }
    return q;
}

/* The envelope at tau = g x age: rise over A', hold over S', fall over D' (spec 5). */
static float envelope(const Puff *s, float tau) {
    if (tau < s->env[0]) return s->env[0] > 0 ? tau / s->env[0] : 1.0f;
    if (tau < s->env[0] + s->env[1]) return 1.0f;
    return s->env[2] > 0 ? 1.0f - (tau - s->env[0] - s->env[1]) / s->env[2] : 0;
}

/* The quad of a non-deformable particle (sub_5EB920, sub_5C7EC0 as landmarks; spec_effets_restants 4): the model quad
   (x and y +-1/2) scaled by its size, turned and set at its centre. Billboards: turned against the camera's heading
   only (upright, its y the world's); Stamps: against the camera's three angles, the inverse of the view's turn (its x
   the camera's right, its y the camera's up); neither: not turned (the world's XY plane). */
static void stamp_quad(FxVert *v, unsigned particle, const float c[3], float hx, float hy, const uint8_t col[4]) {
    float r[3], u[3], p[3];
    int j;
    if (particle & PART_BILLBOARDS) {
        float l = sqrtf(g_cam_f[0] * g_cam_f[0] + g_cam_f[2] * g_cam_f[2]);
        r[0] = l > 1e-6f ? g_cam_f[2] / l : 1.0f;
        r[1] = 0;
        r[2] = l > 1e-6f ? -g_cam_f[0] / l : 0;
        u[0] = u[2] = 0;
        u[1] = 1.0f;
    } else if (particle & PART_STAMPS) {
        memcpy(r, g_cam_r, sizeof(r));
        memcpy(u, g_cam_u, sizeof(u));
    } else {
        r[0] = 1.0f;
        r[1] = r[2] = 0;
        u[0] = u[2] = 0;
        u[1] = 1.0f;
    }
    for (j = 0; j < 3; j++) p[j] = c[j] - r[j] * hx + u[j] * hy;
    put_uv(v, p, 0, 0, col);
    for (j = 0; j < 3; j++) p[j] = c[j] - r[j] * hx - u[j] * hy;
    put_uv(v + 1, p, 0, 1, col);
    for (j = 0; j < 3; j++) p[j] = c[j] + r[j] * hx - u[j] * hy;
    put_uv(v + 2, p, 1, 1, col);
    for (j = 0; j < 3; j++) p[j] = c[j] + r[j] * hx + u[j] * hy;
    put_uv(v + 3, p, 1, 0, col);
}

/* The pixels a quad covers on the main view (for the log): its area over its depth squared times the focal length. */
static void count_pixels(const float c[3], float sx, float sy) {
    float d = (c[0] - g_eye[0]) * g_cam_f[0] + (c[1] - g_eye[1]) * g_cam_f[1] + (c[2] - g_eye[2]) * g_cam_f[2];
    float px, r = 0.5f * (sx > sy ? sx : sy);
    /* Wholly behind the camera: nothing drawn. */
    if (d + r < 0.1f) return;
    if (d < 0.3f) d = 0.3f;
    px = sx * sy * g_focal * g_focal / (d * d);
    if (px > 960.0f * 544.0f) px = 960.0f * 544.0f;
    g_pr.pixels += px;
}

/* Smoke, dust, dirt, flames (spec 5): position start + v age, size Scale + Growth (age k_g), alpha a0 x the envelope;
   gone when age leaves [0, life). No gravity, friction nor turn. Port: a quad whose alpha is 0 now (the start of its
   attack, the end of its decay) is not written (the same picture). */
static int smoke_quads(Pool *pl, double t, FxVert *v, int room) {
    const PartReaction *rx = &pl->rx;
    uint8_t base[4];
    int k, q = 0, j;
    shade(rx, base);
    pl->live = 0;
    for (k = 0; k < pl->cap; k++) {
        Puff *s = &pl->pf[k];
        float age = (float)(t - s->born), c[3], a;
        int ia;
        uint8_t col[4];
        if (!s->live) continue;
        if (age < 0 || (float)t >= s->dies) {
            s->live = 0;
            continue;
        }
        pl->live++;
        if (q >= room) continue;
        /* The alpha's byte as the game stores it, the rounded value's low byte (spec_effets_restants 7.2). */
        a = s->a0 * envelope(s, s->g * age);
        ia = (int)lrintf(a) & 0xFF;
        for (j = 0; j < 3; j++) c[j] = s->p[j] + s->v[j] * age;
        {
            float sz[3];
            for (j = 0; j < 3; j++) sz[j] = rx->scale[j] + rx->growth[j] * age * s->kg;
            flow_smoke(s, c, sz);
            memcpy(col, base, 3);
            col[3] = (rx->particle & PART_DEFORMABLE) ? (uint8_t)ia : stamp_alpha(ia);
            if (col[3] == 0) continue;
            stamp_quad(v + 4 * q, rx->particle, c, 0.5f * sz[0], 0.5f * sz[1], col);
            count_pixels(c, sz[0], sz[1]);
        }
        q++;
    }
    return q;
}

/* Spray (spec_meteo 4.3): the envelope read at g x age, size Scale + (Growth + GrowthVel |v|) (age / Duration)^Power,
   Duration the envelope's sum, centre start + velocity x age raised by half its height; a quad facing the camera. */
static int spray_quads(Pool *pl, double t, FxVert *v, int room) {
    const PartReaction *rx = &pl->rx;
    float dur = rx->asd[0] + rx->asd[1] + rx->asd[2];
    uint8_t base[4];
    int k, q = 0, j;
    if (!(dur > 0)) dur = 1.0f;
    shade(rx, base);
    pl->live = 0;
    for (k = 0; k < pl->cap; k++) {
        Puff *s = &pl->pf[k];
        float age, sz[3], c[3], a, f;
        uint8_t col[4];
        if (!s->live) continue;
        age = (float)(t - s->born);
        if (age < 0 || (float)t >= s->dies) {
            s->live = 0;
            continue;
        }
        pl->live++;
        if (q >= room) continue;
        a = s->a0 * envelope(s, s->g * age);
        f = powf(age / dur, rx->power);
        for (j = 0; j < 3; j++) {
            sz[j] = rx->scale[j] + (rx->growth[j] + rx->growth_vel[j] * s->speed) * f;
            c[j] = s->p[j] + s->v[j] * age;
        }
        c[1] += 0.5f * sz[1];
        flow_spray(s, c, sz);
        memcpy(col, base, 3);
        {
            int ia = (int)lrintf(a) & 0xFF;
            col[3] = (rx->particle & PART_DEFORMABLE) ? (uint8_t)ia : stamp_alpha(ia);
        }
        if (col[3] == 0) continue;
        stamp_quad(v + 4 * q, rx->particle, c, 0.5f * sz[0], 0.5f * sz[1], col);
        count_pixels(c, sz[0], sz[1]);
        q++;
    }
    return q;
}

/* The wet skids fade (spec 8.3): each end 254 x (a_end - age / Duration), a_end = its alpha / 127; gone when both ends
   are at 0. The others are written once. */
static void marks_age(Pool *pl, double t) {
    int k, j;
    if (pl->rx.type != TERRAIN_FX_WETSKID) {
        /* Nothing to age: the places taken (for the log; a mark taken back by a rewind is still counted). */
        pl->live = pl->used;
        return;
    }
    pl->live = 0;
    for (k = 0; k < pl->used; k++) {
        Mark *m = &pl->mk[k];
        if (!m->live) continue;
        if (pl->rx.type == TERRAIN_FX_WETSKID) {
            /* Each end 254 x (its factor - age / Duration), 0 past it (sub_499E00 as a landmark); gone outside its life or
               when both are 0. */
            float age = (float)(t - m->born), dur = pl->rx.duration > 1e-3f ? pl->rx.duration : 1e-3f, tau = age / dur;
            FxVert *w = pl->block + 4 * k;
            int a[2];
            for (j = 0; j < 2; j++) a[j] = tau < m->f[j] ? (int)lrintf((m->f[j] - tau) * 254.0f) & 0xFF : 0;
            if ((a[0] == 0 && a[1] == 0) || (float)t >= m->dies || age < 0) {
                mark_clear(pl, k);
                continue;
            }
            w[0].c[3] = w[3].c[3] = (uint8_t)a[0];
            w[1].c[3] = w[2].c[3] = (uint8_t)a[1];
        }
        pl->live++;
    }
}

void particles_frame(float dt, double t, const float eye[3], const float fwd[3], const float right[3], const float up[3]) {
    uint64_t t0 = prof_now();
    float h = weather_rain(), f;
    int i, used = 0;
    FxVert *dst;
    g_t = t;
    /* The camera's velocity from its positions (a cut or a jump over 150 m/s counts as still). */
    if (eye) {
        if (g_eye_ok && dt > 1e-4f) {
            float v[3], l;
            for (i = 0; i < 3; i++) v[i] = (eye[i] - g_eye[i]) / dt;
            l = v[0] * v[0] + v[1] * v[1] + v[2] * v[2];
            if (l > 150.0f * 150.0f) v[0] = v[1] = v[2] = 0;
            memcpy(g_cam_v, v, sizeof(v));
        } else if (!g_eye_ok) {
            g_cam_v[0] = g_cam_v[1] = g_cam_v[2] = 0;
        }
        memcpy(g_eye, eye, sizeof(g_eye));
        g_eye_ok = 1;
    }
    /* The camera's axes, its roll included: a Stamps quad is the model quad turned by the inverse of the camera's
       rotation (spec_effets_restants 4). */
    if (eye && fwd && right && up) {
        memcpy(g_cam_f, fwd, sizeof(g_cam_f));
        memcpy(g_cam_r, right, sizeof(g_cam_r));
        memcpy(g_cam_u, up, sizeof(g_cam_u));
    }
    {
        /* A shaded system is drawn by L0NONDIRECTIONALT0: V x sat(Camb + Cdir), no direction; its material is the
           engine's default one (ambient and diffuse white, specular and emissive black), so the light block gives Camb =
           min(1, scene ambient x I), Cdir = sun colour x I^2 (spec_shaders 13.3, spec_shaders_restes 4.6,
           spec_effets_restants 6). */
        float amb[3], sun[3], I = omni_sun_intensity();
        track_light(amb, sun, 0);
        for (i = 0; i < 3; i++) g_lit[i] = fminf(1.0f, fminf(1.0f, amb[i] * I) + sun[i] * I * I);
    }
    /* The wet band's alpha: 4 (w_off - w_on), again when it moved by more than 0.003. */
    f = 4.0f * (weather_wet_off() - weather_wet_on());
    f = f < 0 ? 0 : f > 1.0f ? 1.0f : f;
    if (g_gf < 0 || fabsf(f - g_gf) > 0.003f || (f == 0 && g_gf != 0)) g_gf = f;
    dst = g_dyn_cap > 0 ? g_dyn[g_dyn_w] : 0;
    g_live = 0;
    for (i = 0; i < g_order_n; i++) {
        Pool *pl = &g_rx[g_order[i]];
        int room;
        pl->dfirst = used;
        pl->dquads = 0;
        if (pl->cap <= 0) continue;
        if (pl->kind == K_MARK) {
            marks_age(pl, t);
            g_pr.marks += (unsigned long)pl->live;
            continue;
        }
        if (pl->kind == K_GROOVE) continue;
        room = dst ? g_dyn_cap - used : 0;
        if (room > QUADS_MAX) room = QUADS_MAX;
        switch (pl->kind) {
        case K_RAIN:
            /* The port's rain in their place (~Rain Streaks, sky.h): the game's drops neither made nor drawn. */
            if (sky_rain_streaks_on()) {
                pl->dquads = 0;
                break;
            }
            if (h > 0 && g_eye_ok) rain_emit(pl, h, dt, t);
            pl->dquads = rain_quads(pl, t, dt, dst ? dst + 4 * used : 0, room);
            break;
        case K_SPARK: pl->dquads = spark_quads(pl, t, dt, dst ? dst + 4 * used : 0, room); break;
        case K_SPRAY: pl->dquads = spray_quads(pl, t, dst ? dst + 4 * used : 0, room); break;
        case K_SMOKE: pl->dquads = smoke_quads(pl, t, dst ? dst + 4 * used : 0, room); break;
        default: break;
        }
        g_live += pl->live;
        used += pl->dquads;
    }
    g_pr.live += (unsigned long)g_live;
    g_dirty = 1;
    prof_count(PROFC_PARTICLES, g_live);
    {
        uint64_t us = prof_now() - t0;
        g_pr.frame_us += (unsigned)us;
        prof_add(PROF_PARTICLES, us);
    }
}

void particles_publish(void) {
    int i;
    if (g_dirty) {
        /* This frame's moving block is drawn; the next frame writes the following one. */
        g_dyn_d = g_dyn_w;
        g_dyn_w = (g_dyn_w + 1) % DYN_RING;
        for (i = 0; i < g_rx_n; i++) {
            g_d_first[i] = g_rx[i].dfirst;
            g_d_quads[i] = g_rx[i].dquads;
        }
        g_d_live = g_live;
        g_dirty = 0;
    }
    for (i = 0; i < g_rx_n; i++) g_d_used[i] = g_rx[i].used;
    memcpy(g_d_lit, g_lit, sizeof(g_d_lit));
    g_d_gf = g_gf;
}

/* ---- drawing ---- */

/* A TDF blend factor (D3DBLEND 1..10; anything else ONE). */
static int fx_factor(int d3d) {
    return d3d >= GFX_ZERO && d3d <= GFX_INV_DST_COLOR ? d3d : GFX_ONE;
}

static int is_mark_type(int type) {
    return type == TERRAIN_FX_SKID || type == TERRAIN_FX_SOFTSKID || type == TERRAIN_FX_WETSKID || type == TERRAIN_FX_GROOVE ||
           type == TERRAIN_FX_WETGROOVE || type == TERRAIN_FX_WALLSKID;
}

void particles_draw(int mirror, int pass) {
    uint64_t t0;
    int i, any = 0, bias = -1;
    if (!g_ib || !g_vbo || !g_order_n) return;
    gfx_mark("effects (particles)", -1);
    /* Test word "nofxdraw" (vita3k.txt): the effects are not drawn. */
    if (glview_compat_word("nofxdraw")) return;
    /* The rear view has the systems with Rearview Particles (the marks too: they are the same systems, spec 17.5). */
    if (mirror && settings_value("Rearview Particles", 0.0f) < 0.5f) return;
    t0 = prof_now();
    if (!mirror) {
        float p[16];
        glview_projection(p);
        if (p[5] > 0) g_focal = p[5] * 272.0f;
    }
    for (i = 0; i < g_order_n; i++) {
        const Pool *pl = &g_rx[g_order[i]];
        const FxVert *block;
        size_t base = 0;
        int n, id = g_order[i];
        float tint[4] = {1, 1, 1, 1};
        if (pl->cap <= 0 || !pl->tex) continue;
        /* Pass 0: the systems without AlphaChannel (start of bucket 4); pass 1: the blended ones (end of the view). */
        if ((pl->rx.alpha != 0) != (pass != 0)) continue;
        if (pl->kind == K_MARK || pl->kind == K_GROOVE) {
            n = g_d_used[id];
            block = pl->block;
            if (pl->rx.type == TERRAIN_FX_WETGROOVE) {
                if (!(g_d_gf > 0)) continue;
                tint[3] = 254.0f * g_d_gf / 255.0f;
            }
        } else {
            n = g_d_quads[id];
            if (g_dyn_d < 0 || !g_dyn[g_dyn_d]) continue;
            block = g_dyn[g_dyn_d];
            base = (size_t)g_d_first[id] * 4u * sizeof(FxVert);
        }
        if (n <= 0 || !block) continue;
        if (n > g_ib_quads) n = g_ib_quads;
        if (!pl->rx.noshade) {
            tint[0] = g_d_lit[0];
            tint[1] = g_d_lit[1];
            tint[2] = g_d_lit[2];
        }
        if (!shader_effect_bind(pl->tex, tint, pl->rx.noshade)) break;
        if (!any) {
            /* A car part drawn before may have left the alpha test on (spin.c): our programs never test. */
            gfx_basic_alpha_test(0, 0.0f);
            gfx_cull(0);
            gfx_depth_write(0);
            gfx_buf_block(GFX_INDICES, g_ibo, g_ib);
            any = 1;
        }
        {
            /* The six kinds of ground marks take the depth bias Overlay Z Bias (sub_5EB7F0). */
            int b = is_mark_type(pl->rx.type) ? g_zbias : 0;
            if (b != bias) {
                gfx_depth_bias(b);
                bias = b;
            }
        }
        /* A system with AlphaChannel is blended; one without is drawn opaque (spec_effets_restants 6). */
        if (pl->rx.alpha) {
            gfx_blend(1);
            gfx_blend_func(fx_factor(pl->rx.src), fx_factor(pl->rx.dst));
        } else {
            gfx_blend(0);
        }
        gfx_buf_block(GFX_VERTICES, g_vbo, block);
        shader_effect_arrays(base);
        gfx_draw_indexed(0, 6 * n);
        glview_count_draw(2 * n, 0);
        g_pr.draws++;
        g_pr.tris += (unsigned long)(2 * n);
    }
    if (any) {
        gfx_depth_bias(0);
        shader_unbind();
        gfx_bind_vertices(0);
        gfx_bind_indices(0);
        gfx_blend(1);
        gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
    }
    {
        uint64_t us = prof_now() - t0;
        g_pr.draw_us += (unsigned)us;
        prof_add(PROF_PART_DRAW, us);
    }
}

const char *particles_status(void) {
    return g_status;
}

int particles_live(void) {
    return g_live;
}

void particles_prof_add(unsigned us) {
    g_pr.emit_us += us;
}

void particles_prof_event(int kind) {
    if (kind == 0) g_pr.backfires++;
    else if (kind == 1) g_pr.walls++;
    else g_pr.sparks++;
}

void particles_prof_line(char *out, size_t cap, int frames) {
    float f = frames > 0 ? 1.0f / (float)frames : 0;
    snprintf(out, cap,
             "prof fx: Special FX %d, live %.0f, marks %.0f, draws %.1f, triangles %.0f, cpu emit %.3f + frame %.3f + draw %.3f ms, "
             "pixels ~%.0f (%.2f screens) a frame; in the block: backfires %lu, wall skids %lu, spark sprays %lu",
             g_fx_level, (double)g_pr.live * f, (double)g_pr.marks * f, (double)g_pr.draws * f, (double)g_pr.tris * f,
             (double)g_pr.emit_us * f / 1000.0, (double)g_pr.frame_us * f / 1000.0, (double)g_pr.draw_us * f / 1000.0, g_pr.pixels * f,
             g_pr.pixels * f / (960.0 * 544.0), g_pr.backfires, g_pr.walls, g_pr.sparks);
    memset(&g_pr, 0, sizeof(g_pr));
}
