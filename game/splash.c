/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "splash.h"

#include "common.h"
#include "gfx.h"
#include "glview.h"
#include "jobs.h"
#include "lights.h"
#include "plat.h"
#include "port.h"
#include "prof.h"
#include "shaders.h"
#include "sky.h"
#include "track.h"
#include "water.h"
#include "weather.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The rain's splashes and the cars' spray (splash.h; PORTING "Puddles, reflections, lamps in the rain and splashes (the
   port's own)"). Nothing here is the game's: its rain is a wetness and the drops of a TDF (spec_meteo 4). The laws are
   the published ones, named where they are used:
   - the drops' sizes: Marshall and Palmer (1948), N(D) = N0 exp(-L D), N0 = 8000 m^-3 mm^-1, L = 4.1 I^-0.21 mm^-1 at
     the rain rate I (mm/h, water.h water_rain_mmh);
   - their speed at the ground: the terminal velocity measured by Gunn and Kinzer (1949), as fitted by Atlas, Srivastava
     and Sekhon (1973): v = 9.65 - 10.3 exp(-0.6 D) m/s (D in mm); the impacts per square metre and second of the drops
     above D are the integral of N(D) v(D), in closed form;
   - whether a drop splashes on a wet ground: the limit of Cossali, Coghe and Marengo (1997) between deposition and
     splash on a wetted wall, K = We Oh^-0.4 >= 2100 + 5880 H^1.44 (We the Weber number, Oh the Ohnesorge number, H the
     film's thickness over the drop's diameter), as reviewed by Yarin (2006, "Drop impact dynamics"); the road's film is
     the texture's depth the runoff fills (water.h WATER_MTD_MM), a puddle's the map's water over it; at H >= 1 (deep
     water) a crater, a crown when K passes the limit at H = 1, and the jet of its collapse (Worthington's jet);
   - the crown: its base widening as the square root of the time (Yarin and Weiss 1995: r = (D V t)^1/2 with an order-
     one prefactor taken as 1), its rim rising and flaring outward, broken into the droplets of its fingers after the
     drop's capillary time (rho D^3 / sigma)^1/2; their number growing as the square root of the Weber number (the rim's
     Rayleigh-Plateau instability, Deegan, Brunet and Eggers 2008); the droplets a fifth of the drop, thrown at a tenth of
     its speed, then ballistic under Stokes' drag with Schiller and Naumann's correction;
   - the ground: on the road the crown of the film; on a kerb (its slope drains the film thinner, PAVDRN's film going as
     the slope to the -0.3) a flatter crown, its droplets lower; on gravel and dirt the drop digs in (no crown, a few
     heavier, darker droplets); on grass it breaks on the blades (a few droplets from their tops, no crown); in a puddle
     a crater's upright crown and its jet. A rough asphalt's prompt splash (Range and Feuillebois 1998) throws droplets
     of a twentieth of a millimetre at metres a second: less than a thousandth of a pixel's light, not drawn;
   - the look: a drop refracts and reflects a field of view of about 165 degrees and so shows the light about it more
     than the ground behind it (Garg and Nayar 2004): the droplets take the scene's light (its ambient, a share of its
     sun, the lightning, the lamps), brighter when backlit (Tatarchuk 2006, ATI's ToyShop: the splashes lit by the lights
     behind them, their size, transparency and orientation drawn per splash so that one shape never repeats);
   - the far field: where a splash covers less than a few pixels it is no longer drawn by itself; its light goes to a
     veil over the wet ground (the layer of the splashes seen through, thicker at grazing angles) and to glints (its
     impacts as single flashes about a pixel wide), so that the field neither ends nor repeats (Garg and Nayar 2007:
     the drops a camera cannot resolve add up to a steady brightness). */

#define RHO_W 998.0f    /* water (kg/m3) */
#define SIGMA_W 0.0728f /* its surface tension (N/m) */
#define MU_W 1.0e-3f    /* its viscosity (Pa s) */
#define G_ACC 9.81f
#define MP_N0 8000.0f   /* Marshall and Palmer's N0 (m^-3 mm^-1) */

/* Drops by size: bands of 0.25 mm from 0.5 mm (the impacts are drawn band by band, each on its own world grid). */
#define SP_BANDS 32
#define SP_D0 0.5f
#define SP_DB 0.25f
/* The tables over the diameter (the veil's and the budget's integrals): 0.0625 mm steps. */
#define SP_DN 128
#define SP_DD 0.0625f
/* A cell's impacts come in slots of this length (s), as many slots looked back as its splashes may live; a splash
   lives at most SP_LIFE (its last droplets fade). */
#define SP_TICK 0.02f
#define SP_LIFE 0.3f
/* The splashes drawn one by one reach this far (m), faded over its last quarter; beyond, the veil. */
#define SP_RMAX 32.0f
#define SP_RSTEP 0.5f
#define SP_RN 65
/* The ground's cache: 0.5 m cells, 128 a side about the eye (+-32 m), each read once from the track. */
#define TC_SIDE 128
#define TC_CELL 0.5f
/* The ponds' cache: 1 m cells, 128 a side, the deepest standing water about each (its square and half a metre around),
   read again after a second of the sky's clock (the ponds fill and drain over minutes). */
#define PC_SIDE 128
#define PC_CELL 1.0f
/* The eye's exposure (s): a droplet is drawn as the streak it makes in it (as the rain's streaks). */
#define SP_TEXP (1.0f / 60.0f)

/* The splashes' shapes (the quad's code / 64; the program's kind 5 draws each): */
enum {
    SPS_ROAD,  /* a crown on the road's film and its fingers' droplets */
    SPS_KERB,  /* a kerb's thinner film: a flatter crown, its droplets lower */
    SPS_DEEP,  /* in a puddle: a crater's crown, its droplets and the jet of its collapse */
    SPS_JET,   /* a drop too small for a crown in a puddle: the jet alone */
    SPS_GRASS, /* broken on the blades: a few droplets from their tops */
    SPS_LOOSE, /* gravel, dirt: the drop digs in, a few heavier, darker droplets */
    SPS_WHEEL, /* the cars' wheels in standing water (the spray's bursts) */
    SPS_PUFF   /* the cars' spray: a soft puff */
};
/* The ground's kinds (the TDF's sounds of its materials, track.h TERRAIN_SOUND_*). */
enum { TK_ROAD, TK_KERB, TK_GRASS, TK_LOOSE };

/* Per shape: the droplets' launch speed over the drop's (min, max), their angle from the vertical (rad, min, max), the
   crown's flare (rad). The ranges of the published pictures: a rain drop's droplets rise a few centimetres, a puddle's
   crown stands nearly upright, a film's flares (Yarin 2006, figures of crowns on thin and thick layers). */
static const float k_alpha[6][2] = {{0.08f, 0.18f}, {0.08f, 0.18f}, {0.10f, 0.20f}, {0.0f, 0.0f}, {0.06f, 0.16f}, {0.05f, 0.12f}};
static const float k_psi[6][2] = {{0.35f, 0.70f}, {0.50f, 0.85f}, {0.15f, 0.45f}, {0.0f, 0.0f}, {0.30f, 1.20f}, {0.40f, 0.90f}};
static const float k_flare[6] = {0.50f, 0.65f, 0.25f, 0.25f, 0.0f, 0.0f};
static float g_flare_cos[6] = {1, 1, 1, 1, 1, 1}, g_flare_tan[6]; /* their cosines and tangents (tables_init) */
/* The droplets' diameter over the drop's (the shader draws 0.6 to 1.4 times it) */
static const float k_dsize[6] = {0.18f, 0.18f, 0.18f, 0.18f, 0.28f, 0.20f};

/* ---- the splashes' own sequence (never the game's rand nor game_rand: drawing only) ----
   A counter hashed (Wellons' lowbias32): a splash's numbers come from its own key (its band, cell, slot and rank), so
   that it is the same splash at every frame of its life whatever the others do. */
typedef struct SplashRng {
    uint32_t s;
} SplashRng;

static uint32_t sp_mix(uint32_t h) {
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    return h;
}

static void splash_rng_seed(SplashRng *r, uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    r->s = sp_mix(a * 0x9E3779B1u ^ sp_mix(b * 0x85EBCA77u ^ sp_mix(c * 0xC2B2AE3Du ^ sp_mix(d ^ 0x27D4EB2Fu))));
}

static float splash_rng(SplashRng *r) {
    r->s += 0x9E3779B9u;
    return (float)(sp_mix(r->s) >> 8) * (1.0f / 16777216.0f);
}

/* ---- the physics ---- */

static float smoothf(float a, float b, float x) {
    float t = (x - a) / (b - a);
    t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
    return t * t * (3.0f - 2.0f * t);
}

/* Gunn and Kinzer's terminal velocity (Atlas et al.'s fit), m/s, D in mm. */
static float sp_vt(float dmm) {
    float v = 9.65f - 10.3f * expf(-0.6f * dmm);
    return v > 0.1f ? v : 0.1f;
}

/* The impacts of the drops above D (mm) per square metre and second: N0 [9.65 / L e^-LD - 10.3 / (L + 0.6) e^-(L+0.6)D]. */
static float sp_flux(float lam, float dmm) {
    float f = MP_N0 * (9.65f / lam * expf(-lam * dmm) - 10.3f / (lam + 0.6f) * expf(-(lam + 0.6f) * dmm));
    return f > 0.0f ? f : 0.0f;
}

/* Cossali et al.'s K = We Oh^-0.4 of a drop at its terminal velocity. */
static float sp_k(float dmm) {
    float d = dmm * 1.0e-3f, v = sp_vt(dmm);
    float we = RHO_W * v * v * d / SIGMA_W, oh = MU_W / sqrtf(RHO_W * SIGMA_W * d);
    return we * powf(oh, -0.4f);
}

/* Their limit on a film h mm thick: 2100 + 5880 H^1.44 (H at most 1: deep water). */
static float sp_k_limit(float h_mm, float dmm) {
    float hh = h_mm / dmm;
    return 2100.0f + 5880.0f * powf(hh < 1.0f ? hh : 1.0f, 1.44f);
}

/* The least diameter (mm) that splashes on a film h mm thick (K grows with D, the limit falls: one crossing). */
static float sp_dc(float h_mm) {
    float lo = 0.2f, hi = 8.0f;
    int i;
    for (i = 0; i < 30; i++) {
        float m = 0.5f * (lo + hi);
        if (sp_k(m) >= sp_k_limit(h_mm, m)) hi = m;
        else lo = m;
    }
    return hi;
}

/* The capillary time of a drop (s): its crown's sheet breaks into the fingers' droplets after it. */
static float sp_tsig(float dmm) {
    float d = dmm * 1.0e-3f;
    return sqrtf(RHO_W * d * d * d / SIGMA_W);
}

/* The crown at its breakup (the mean shape: launch alpha, flare): rim height and radius (m). */
static void sp_crown(int shape, float dmm, float alpha, float *h, float *rr) {
    float d = dmm * 1.0e-3f, v = sp_vt(dmm), td = sp_tsig(dmm);
    float hc = alpha * v * g_flare_cos[shape] * td - 0.5f * G_ACC * td * td;
    if (hc < 0.0f) hc = 0.0f;
    *h = hc;
    *rr = sqrtf(v * td * d) + hc * g_flare_tan[shape];
}

/* The number of the rim's droplets: 0.4 We^1/2, 5 to 24 (spread by u). */
static int sp_fingers(float dmm, float u) {
    float d = dmm * 1.0e-3f, v = sp_vt(dmm), we = RHO_W * v * v * d / SIGMA_W;
    int n = (int)lrintf(0.4f * sqrtf(we) * (0.8f + 0.4f * u));
    return n < 5 ? 5 : n > 24 ? 24 : n;
}

/* ---- the state ---- */

/* A lane of the splashes' work (splash_field: the caller and the pool's workers, each a fixed share of the bands'
   rows): its quads, its counters, and the caches' cells it found missing or old (it reads the track and the water's
   map itself then, and the caller fills the caches after: the lanes only read them). */
#define SP_LANES 9
#define SP_MISS 1024
typedef struct SpLane {
    float *v;
    int n;
    unsigned cand, queries;
    int32_t miss_tc[SP_MISS][2], miss_pc[SP_MISS][2];
    float miss_hint[SP_MISS];
    int nmiss_tc, nmiss_pc;
} SpLane;

typedef struct PCell {
    int32_t ix, iz;
    float depth;  /* mm */
    double at;    /* the sky's clock when read (-1 never) */
} PCell;

typedef struct TCell {
    int32_t ix, iz;
    float y, sx, sz; /* the ground at the cell's centre and its slopes (dy/dx, dy/dz) */
    uint8_t state;   /* 0 unknown, 1 ground, 2 none */
    uint8_t kind;    /* TK_* */
} TCell;

static struct {
    int tried, ok, veil_tried, veil_ok;
    unsigned buf;
    float *v;     /* the frame's quads: 4 vertices of 15 floats */
    uint16_t *idx;
    int cap;
    /* the cars' places on the sky's clock and their velocity, smoothed (the spray); with ~Spray Drops their turn, their
       tyres (car space: centre and radius, width), box, their last place, each wheel's last contact and its parcels
       not yet thrown (the tread's and the standing water's), their nearest waypoint (the game's wetness) */
    struct {
        int id, seen;
        float pos[3], vel[3], fwd[3];
        double at;
        float rot[9], wheel[4][4], width[4], lo[3], hi[3], last[3], contact[4][3], owe[4];
        float owe_area[4]; /* the light (cross-sections, m2) of each wheel's drops not yet thrown in a parcel */
        int wheels, have_contact, wp;
        int vel_ok; /* its velocity measured since it came or since the clock's last cut */
    } car[GAME_SLOTS + 2];
    int ncar;
    double clock;
    /* the ground's cache and the track it was read on (its first grid slot and the water map's corner) */
    TCell *tc;
    PCell *pc;
    float tc_key[5];
    /* the bands' world grids (m) */
    float band_cell[SP_BANDS];
    /* the tables over the diameter: a road splash's mean life (s), its light over its life (opacity x m2 x s), its
       crown's width at its breakup (m); its droplets' share of its light; a grass splash's light */
    float life[SP_DN], e_road[SP_DN], e_drop[SP_DN], e_grass[SP_DN], width[SP_DN];
    /* counters of the prof line */
    uint64_t us, veil_us;
    unsigned frames, quads, veil_frames, cand, queries, field_lanes;
    float s_bud_sum, dc_sum;
    /* the lanes and the pool (~Rain Splash Workers) */
    SpLane *lane; /* allocated with the splashes (none on a machine without them) */
    int lanes;
    Jobs *jobs;
} g_sp;

/* What the frame knows (splash_draw). */
typedef struct SpFrame {
    const SplashIn *in;
    float rain, mmh, lam, dc, dc_deep;
    float fpx, cos_half, sin_half, half;
    float zoom, sh; /* the lens's 1 / tan(half the vertical field); the screen's height (pixels) */
    float fwd_h[2];
    float planes[5][4];
    float base[3];
    float drift[2];
    float s_bud;
    float dmin[SP_RN];     /* the least diameter drawn one by one at r = i SP_RSTEP (mm; 99 none) */
    float live[SP_DN];     /* the splashes alive of the drops above D_k (m^-2) */
    float live_crown[SP_DN]; /* the same, their crowns only (a splash drawn without its droplets) */
    float acc_road[SP_DN]; /* the road splashes' opacity per m2 of ground (their light over their lives times their impacts)
                              of the drops from the threshold to D_k */
    float acc_grass[SP_DN];
    LightsLamp lamps[GFX_LAMPS];
    float reach[GFX_LAMPS];
    int nl, shelter, has_water;
} SpFrame;

static float tab_at(const float *t, float dmm) {
    float x = (dmm - SP_D0) / SP_DD;
    int i;
    if (x <= 0.0f) return t[0];
    if (x >= (float)(SP_DN - 1)) return t[SP_DN - 1];
    i = (int)x;
    return t[i] + (t[i + 1] - t[i]) * (x - (float)i);
}

static float dmin_at(const SpFrame *f, float r) {
    float x = r / SP_RSTEP;
    int i;
    if (x >= (float)(SP_RN - 1)) return 99.0f;
    i = (int)x;
    return f->dmin[i] + (f->dmin[i + 1] - f->dmin[i]) * (x - (float)i);
}

/* The fade of the splashes drawn one by one over the last quarter of their reach. */
static float reach_fade(float r) {
    return 1.0f - smoothf(0.75f * SP_RMAX, SP_RMAX, r);
}

/* The tables that depend on the diameter only, and the bands' grids (once). A mean road splash: launch 0.13 of the
   impact's speed at 0.52 rad, its rim's droplets 0.18 D over their flight (a droplet's light is its area: its streak
   in the exposure only spreads it), its crown's sheet (a fifth opaque on average: the Fresnel of water over a cylinder
   seen from its side, front and back) and its rim (0.8 of a droplet's light, beaded: 0.56 on average) over half its
   breakup's size until its breakup and half as long again; a grass splash: 3.5 droplets of 0.28 D from the blades. */
static void tables_init(void) {
    int k, b;
    for (k = 0; k < 6; k++) {
        g_flare_cos[k] = cosf(k_flare[k]);
        g_flare_tan[k] = tanf(k_flare[k]);
    }
    for (k = 0; k < SP_DN; k++) {
        float dmm = SP_D0 + SP_DD * (float)k, d = dmm * 1.0e-3f, v = sp_vt(dmm), td = sp_tsig(dmm), u = 0.13f * v, h, rr;
        float tf = 2.0f * u * cosf(0.52f) / G_ACC, n = (float)sp_fingers(dmm, 0.5f), dd = 0.18f * d;
        float drop = n * 0.785f * dd * dd * 0.8f * tf;
        float sheet;
        sp_crown(SPS_ROAD, dmm, 0.13f, &h, &rr);
        sheet = (2.0f * rr * h * 0.5f * 0.2f + 2.0f * rr * 0.15f * d * 0.56f) * 1.5f * td;
        g_sp.life[k] = td + tf < SP_LIFE ? td + tf : SP_LIFE;
        g_sp.e_drop[k] = drop;
        g_sp.e_road[k] = drop + sheet;
        g_sp.e_grass[k] = 3.5f * 0.785f * (0.28f * d) * (0.28f * d) * 0.8f * (2.0f * 0.11f * v * cosf(0.75f) / G_ACC);
        g_sp.width[k] = 2.0f * rr;
    }
    /* each band's grid: a power of two holding about 4 of its impacts a slot in the strongest rain (50 mm/h: the
       game's rain at 1, water.h) */
    for (b = 0; b < SP_BANDS; b++) {
        float lam = 4.1f * powf(50.0f, -0.21f), d0 = SP_D0 + SP_DB * (float)b;
        float fb = sp_flux(lam, d0) - sp_flux(lam, d0 + SP_DB), c = 16.0f;
        if (fb > 1e-6f) c = sqrtf(4.0f / (fb * SP_TICK));
        c = exp2f(roundf(log2f(c)));
        g_sp.band_cell[b] = c < 0.25f ? 0.25f : c > 16.0f ? 16.0f : c;
    }
}

/* ---- the ground's cache ---- */

/* The ground under the 0.5 m cell (ix, iz): the track's query at its centre (any thread: track.h track_surface_mt). */
static void tc_read(TCell *c, int32_t ix, int32_t iz, float y_hint) {
    float cx = ((float)ix + 0.5f) * TC_CELL, cz = ((float)iz + 0.5f) * TC_CELL, y, n[3];
    const TrackTerrain *t = 0;
    c->ix = ix;
    c->iz = iz;
    if (track_surface_mt(cx, cz, y_hint, &y, n, &t) && n[1] > 0.3f) {
        c->state = 1;
        c->y = y;
        c->sx = -n[0] / n[1];
        c->sz = -n[2] / n[1];
        c->kind = !t ? TK_ROAD
                     : t->sound == TERRAIN_SOUND_GRASS                                     ? TK_GRASS
                     : t->sound == TERRAIN_SOUND_DIRT || t->sound == TERRAIN_SOUND_GRAVEL ? TK_LOOSE
                     : t->sound == TERRAIN_SOUND_RUMBLE                                    ? TK_KERB
                                                                                           : TK_ROAD;
    } else {
        c->state = 2;
    }
}

/* The ground's cell about (x, z): the cache's (read only by the lanes), else read now into tmp and noted for the
   caller to keep. */
static const TCell *tc_get(SpLane *ln, float x, float z, float y_hint, TCell *tmp) {
    int32_t ix = (int32_t)floorf(x / TC_CELL), iz = (int32_t)floorf(z / TC_CELL);
    const TCell *c = &g_sp.tc[(size_t)(iz & (TC_SIDE - 1)) * TC_SIDE + (size_t)(ix & (TC_SIDE - 1))];
    if (c->state && c->ix == ix && c->iz == iz) return c;
    ln->queries++;
    tc_read(tmp, ix, iz, y_hint);
    if (ln->nmiss_tc < SP_MISS && (!ln->nmiss_tc || ln->miss_tc[ln->nmiss_tc - 1][0] != ix || ln->miss_tc[ln->nmiss_tc - 1][1] != iz)) {
        ln->miss_tc[ln->nmiss_tc][0] = ix;
        ln->miss_tc[ln->nmiss_tc][1] = iz;
        ln->miss_hint[ln->nmiss_tc] = y_hint;
        ln->nmiss_tc++;
    }
    return tmp;
}

/* The deepest standing water (mm) in the 1 m cell about (x, z) and half a metre around it (3 x 3 readings of the map,
   0.75 m apart), as read within the last second: a splash there may be a puddle's (its jet lives longer). The lanes
   read the cache; a cell missing or old is read now and noted for the caller. */
static float pond_read(int32_t ix, int32_t iz) {
    int a, b;
    float m = 0.0f;
    for (a = 0; a < 3; a++)
        for (b = 0; b < 3; b++) {
            float dd = water_depth(((float)ix - 0.25f + 0.75f * (float)a) * PC_CELL, ((float)iz - 0.25f + 0.75f * (float)b) * PC_CELL);
            if (dd > m) m = dd;
        }
    return m;
}

static float pond_near(SpLane *ln, float x, float z) {
    int32_t ix = (int32_t)floorf(x / PC_CELL), iz = (int32_t)floorf(z / PC_CELL);
    const PCell *c = &g_sp.pc[(size_t)(iz & (PC_SIDE - 1)) * PC_SIDE + (size_t)(ix & (PC_SIDE - 1))];
    if (c->ix == ix && c->iz == iz && c->at >= 0.0 && g_sp.clock - c->at <= 1.0 && g_sp.clock >= c->at) return c->depth;
    if (ln->nmiss_pc < SP_MISS && (!ln->nmiss_pc || ln->miss_pc[ln->nmiss_pc - 1][0] != ix || ln->miss_pc[ln->nmiss_pc - 1][1] != iz)) {
        ln->miss_pc[ln->nmiss_pc][0] = ix;
        ln->miss_pc[ln->nmiss_pc][1] = iz;
        ln->nmiss_pc++;
    }
    return pond_read(ix, iz);
}

/* After the lanes: the caches' cells they found missing or old, kept. */
static void caches_fill(int lanes) {
    int l, i;
    for (l = 0; l < lanes; l++) {
        SpLane *ln = &g_sp.lane[l];
        for (i = 0; i < ln->nmiss_tc; i++) {
            int32_t ix = ln->miss_tc[i][0], iz = ln->miss_tc[i][1];
            TCell *c = &g_sp.tc[(size_t)(iz & (TC_SIDE - 1)) * TC_SIDE + (size_t)(ix & (TC_SIDE - 1))];
            if (c->state && c->ix == ix && c->iz == iz) continue;
            tc_read(c, ix, iz, ln->miss_hint[i]);
        }
        for (i = 0; i < ln->nmiss_pc; i++) {
            int32_t ix = ln->miss_pc[i][0], iz = ln->miss_pc[i][1];
            PCell *c = &g_sp.pc[(size_t)(iz & (PC_SIDE - 1)) * PC_SIDE + (size_t)(ix & (PC_SIDE - 1))];
            if (c->ix == ix && c->iz == iz && c->at >= 0.0 && g_sp.clock - c->at <= 1.0 && g_sp.clock >= c->at) continue;
            c->ix = ix;
            c->iz = iz;
            c->depth = pond_read(ix, iz);
            c->at = g_sp.clock;
        }
        ln->nmiss_tc = ln->nmiss_pc = 0;
    }
}

/* The cache is the track's: read again when another track (or layout) is loaded. */
static void tc_check(void) {
    float key[5] = {0, 0, 0, 0, 0}, yaw = 0, x0 = 0, z0 = 0, cell = 0;
    int tw = 0, th = 0, nt = 0;
    track_grid(0, key, &yaw);
    key[3] = yaw;
    if (water_present()) {
        water_grid(&x0, &z0, &cell, &tw, &th, &nt);
        key[4] = x0 + 0.37f * z0 + cell;
    }
    if (memcmp(key, g_sp.tc_key, sizeof(key)) != 0) {
        int i;
        memset(g_sp.tc, 0, (size_t)TC_SIDE * TC_SIDE * sizeof(TCell));
        for (i = 0; i < PC_SIDE * PC_SIDE; i++) g_sp.pc[i].at = -1.0;
        memcpy(g_sp.tc_key, key, sizeof(key));
    }
}

/* ---- the frame ---- */

/* The frame's view: the eye's focal length in pixels, its horizontal cone, the frustum's planes (world). */
static void frame_view(SpFrame *f) {
    float P[16], M[16], len;
    const float *V = f->in->view;
    int sw = 0, sh = 0, i, k;
    glview_projection(P);
    gfx_screen_size(&sw, &sh);
    f->fpx = fabsf(P[5]) * (float)(sh > 0 ? sh : 720) * 0.5f;
    f->zoom = fmaxf(fabsf(P[5]), 1e-3f);
    f->sh = (float)(sh > 0 ? sh : 720);
    f->half = atanf(1.0f / fmaxf(fabsf(P[0]), 1e-3f)) + 0.08f;
    f->cos_half = cosf(f->half);
    f->sin_half = sinf(f->half);
    /* the view's forward (-z of the eye) in the world, level */
    f->fwd_h[0] = -V[2];
    f->fwd_h[1] = -V[10];
    len = sqrtf(f->fwd_h[0] * f->fwd_h[0] + f->fwd_h[1] * f->fwd_h[1]);
    if (len < 0.2f) {
        f->cos_half = -2.0f; /* looking down: no cone */
        f->fwd_h[0] = 1.0f, f->fwd_h[1] = 0.0f;
    } else {
        f->fwd_h[0] /= len, f->fwd_h[1] /= len;
    }
    /* clip = P V p: the planes left, right, bottom, top, near of M = P V (Gribb and Hartmann) */
    gfx_mat_mul(M, P, V);
    for (i = 0; i < 5; i++) {
        int row = i < 2 ? 0 : i < 4 ? 1 : 2;
        float sgn = (i & 1) ? -1.0f : 1.0f, n;
        for (k = 0; k < 4; k++) f->planes[i][k] = M[k * 4 + 3] + sgn * M[k * 4 + row];
        n = sqrtf(f->planes[i][0] * f->planes[i][0] + f->planes[i][1] * f->planes[i][1] + f->planes[i][2] * f->planes[i][2]);
        if (n > 1e-6f)
            for (k = 0; k < 4; k++) f->planes[i][k] /= n;
    }
}

static int sphere_seen(const SpFrame *f, const float c[3], float r) {
    int i;
    for (i = 0; i < 5; i++)
        if (f->planes[i][0] * c[0] + f->planes[i][1] * c[1] + f->planes[i][2] * c[2] + f->planes[i][3] < -r) return 0;
    return 1;
}

/* The rain's tables of the frame: the flux and the splashes alive over the diameter, the veil's light, the least
   diameter drawn one by one at each distance (the pixels' criterion, then the budget's slope). */
static void frame_rain(SpFrame *f) {
    float frac, budget = port_value(PORT_RAIN_SPLASH_BUDGET), pix = port_value(PORT_RAIN_SPLASH_PIXELS), acc_r = 0, acc_g = 0;
#if defined(__ANDROID__)
    /* Mobile perf: keep splash emission budget modest on Android. */
    if (budget > 1200.0f) budget = 1200.0f;
#endif
    float dpix[SP_RN];
    int k, i;
    f->mmh = water_rain_mmh(f->rain);
    f->lam = 4.1f * powf(f->mmh > 0.05f ? f->mmh : 0.05f, -0.21f);
    f->dc = sp_dc(WATER_MTD_MM);
    f->dc_deep = sp_dc(1.0e3f);
    for (k = SP_DN - 1; k >= 0; k--) {
        float dmm = SP_D0 + SP_DD * (float)k, n = dmm >= f->dc ? sp_flux(f->lam, dmm) - sp_flux(f->lam, dmm + SP_DD) : 0.0f;
        f->live[k] = (k == SP_DN - 1 ? 0.0f : f->live[k + 1]) + n * g_sp.life[k];
        f->live_crown[k] = (k == SP_DN - 1 ? 0.0f : f->live_crown[k + 1]) + n * 1.5f * sp_tsig(dmm);
    }
    for (k = 0; k < SP_DN; k++) {
        float dmm = SP_D0 + SP_DD * (float)k, n = dmm >= f->dc ? sp_flux(f->lam, dmm) - sp_flux(f->lam, dmm + SP_DD) : 0.0f;
        f->acc_road[k] = acc_r;
        f->acc_grass[k] = acc_g;
        acc_r += n * g_sp.e_road[k];
        acc_g += n * g_sp.e_grass[k];
    }
    /* the pixels' criterion: a crown at least `pix` pixels wide at its breakup */
    for (i = 0; i < SP_RN; i++) {
        float r = (float)i * SP_RSTEP, need = pix * fmaxf(r, 0.5f) / f->fpx;
        dpix[i] = 99.0f;
        for (k = 0; k < SP_DN; k++)
            if (g_sp.width[k] >= need) {
                dpix[i] = SP_D0 + SP_DD * (float)k;
                break;
            }
    }
    /* the budget: the splashes alive in the view's cone within the reach, with the least diameter dc + s r; their
       droplets drawn (and alive) where one covers a third of a pixel across, else their crowns only */
    frac = f->cos_half < -1.5f ? 1.0f : fminf(1.0f, f->half / 3.14159265f);
    {
        float lo = 0.0f, hi = 4.0f, s = 0.0f;
        int it;
        for (it = 0; it < 18; it++) {
            float n = 0.0f;
            s = it == 0 ? 0.0f : 0.5f * (lo + hi);
            for (i = 0; i < SP_RN - 1; i++) {
                float r = ((float)i + 0.5f) * SP_RSTEP, d = fmaxf(fmaxf(f->dc, dpix[i]), f->dc + s * r);
                float dd = fmaxf(d, 0.33f * r * 1.0e3f / (k_dsize[SPS_ROAD] * f->fpx)), live;
                if (d >= 98.0f) continue;
                live = tab_at(f->live_crown, d) - tab_at(f->live_crown, dd) + tab_at(f->live, dd);
                n += frac * 6.2831853f * r * SP_RSTEP * reach_fade(r) * live;
            }
            if (it == 0) {
                if (n <= budget) break;
                continue;
            }
            if (n > budget) lo = s;
            else hi = s;
        }
        f->s_bud = s > 0.0f ? hi : 0.0f;
    }
    for (i = 0; i < SP_RN; i++) {
        float r = (float)i * SP_RSTEP;
        f->dmin[i] = fmaxf(fmaxf(f->dc, dpix[i]), f->dc + f->s_bud * r);
        if (i == SP_RN - 1) f->dmin[i] = 99.0f;
    }
}

/* The light a splash takes at p (the scene's, the lamps', backlit brighter), in the fog of its distance r. */
static void splash_light(const SpFrame *f, const float p[3], float r, float out[3]) {
    const SplashIn *in = f->in;
    float v[3], fg, sun_back;
    int k, j;
    for (k = 0; k < 3; k++) v[k] = (p[k] - in->eye[k]) / fmaxf(r, 1e-3f);
    /* the sun behind the splash, toward the eye: its droplets' forward scattering */
    sun_back = smoothf(0.6f, 1.0f, v[0] * in->sun_dir[0] + v[1] * in->sun_dir[1] + v[2] * in->sun_dir[2]);
    float lx[3] = {0, 0, 0};
    for (k = 0; k < 3; k++) out[k] = f->base[k] + in->sun[k] * 0.5f * sun_back;
    for (j = 0; j < 2 * f->nl; j++) {
        /* each entry's lamp, then a pair's second (lights.h LightsLamp) */
        const LightsLamp *l = &f->lamps[j >> 1];
        const float *lp = (j & 1) ? l->pos2 : l->pos;
        float dv[3], dl, cs, cone, att, fw, rg = fabsf(f->reach[j >> 1]);
        if ((j & 1) && !l->pair) continue;
        if (l->phys) {
            /* ~Beam Light: the lamp as a light on water (lights.c lights_drop_light), a crown or a drop taking twice
               its phase's share (extinction efficiency 2); its back light is the phase's forward peak */
            float x = 2.0f * lights_drop_light(l, j & 1, p, in->eye);
            for (k = 0; k < 3; k++) lx[k] += x * (l->head ? l->colour[k] : k == 0 ? 1.0f : k == 1 ? 0.05f : 0.02f);
            continue;
        }
        for (k = 0; k < 3; k++) dv[k] = p[k] - lp[k];
        dl = sqrtf(dv[0] * dv[0] + dv[1] * dv[1] + dv[2] * dv[2]);
        if (dl < 0.05f) dl = 0.05f;
        cs = (dv[0] * l->dir[0] + dv[1] * l->dir[1] + dv[2] * l->dir[2]) / dl;
        cone = f->reach[j >> 1] > 0.0f ? smoothf(l->cosine - 0.03f, l->cosine + 0.1f, cs) : smoothf(-0.1f, 0.6f, cs);
        att = cone / (1.0f + dl * dl / (rg * rg * 0.06f));
        /* the lamp behind the splash: brighter (Tatarchuk's backlit splashes) */
        fw = 1.0f + 2.0f * smoothf(0.5f, 1.0f, -(dv[0] * v[0] + dv[1] * v[1] + dv[2] * v[2]) / dl);
        if (f->reach[j >> 1] > 0.0f) {
            /* a head lamp: its car's colour (lights.h LightsLamp.colour, ~Beam Colour From The Mod) */
            for (k = 0; k < 3; k++) out[k] += 6.0f * l->colour[k] * att * fw;
        } else {
            out[0] += 2.0f * att * fw;
            out[1] += 0.1f * att * fw;
            out[2] += 0.04f * att * fw;
        }
    }
    /* the lamps' light through the picture's curve, as the surfaces' */
    for (k = 0; k < 3; k++) out[k] += 1.0f - expf(-lx[k]);
    fg = 1.0f;
    {
        const float *fog = in->fog;
        int mode = (int)lrintf(fog[3]);
        if (mode == 1) fg = fog[1] > fog[0] ? fminf(fmaxf((fog[1] - r) / (fog[1] - fog[0]), 0.0f), 1.0f) : (r < fog[1] ? 1.0f : 0.0f);
        else if (mode == 2) fg = expf(-fog[2] * r);
        else if (mode >= 3) fg = expf(-(fog[2] * r) * (fog[2] * r));
    }
    for (k = 0; k < 3; k++) out[k] = out[k] * fg + in->fog_color[k] * (1.0f - fg);
}

/* A quad: four vertices of 15 floats (position, normal, colour, uv 0 to 3; the program's kind 5 reads them: splash.h).
   corner: its four corners; nrm: time, code, diameter; uv1: launch speed, angle; uv2: half width, height; uv3: sine of
   the eye's elevation, the drops' drift; col: the light (its square root over 8) and the opacity. */
static int quad_put(float *buf, int n, const float corner[4][3], const float nrm[3], const float uv1[2], const float uv2[2],
                    const float uv3[2], const float light[3], float opacity) {
    static const float k_u[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    uint8_t col[4];
    float *v;
    int q, k;
    if (n >= g_sp.cap) return n;
    for (k = 0; k < 3; k++) {
        float c = sqrtf(fminf(fmaxf(light[2 - k], 0.0f) / 8.0f, 1.0f));
        col[k] = (uint8_t)lrintf(c * 255.0f);
    }
    col[3] = (uint8_t)lrintf(fminf(fmaxf(opacity, 0.0f), 1.0f) * 255.0f);
    v = buf + (size_t)n * 60;
    for (q = 0; q < 4; q++) {
        float *o = v + q * 15;
        for (k = 0; k < 3; k++) o[k] = corner[q][k];
        o[3] = nrm[0];
        o[4] = nrm[1];
        o[5] = nrm[2];
        memcpy(&o[6], col, 4);
        o[7] = k_u[q][0];
        o[8] = k_u[q][1];
        o[9] = uv1[0];
        o[10] = uv1[1];
        o[11] = uv2[0];
        o[12] = uv2[1];
        o[13] = uv3[0];
        o[14] = uv3[1];
    }
    return n + 1;
}

/* A quad facing the eye standing at c (the old spray's: across `right`, up the world's up): half width hx, height
   2 hy (from c, or about it when centred). */
static int quad_flat(int n, const float c[3], const float right[3], float hx, float hy, int centred, float t, int shape, float dens,
                     const float light[3], float opacity) {
    float corner[4][3], nrm[3], uv1[2] = {0, 0}, uv2[2] = {hx, 2.0f * hy}, uv3[2] = {0, 0};
    int q, k;
    static const float k_u[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    for (q = 0; q < 4; q++)
        for (k = 0; k < 3; k++)
            corner[q][k] = c[k] + right[k] * ((k_u[q][0] * 2.0f - 1.0f) * hx) + (k == 1 ? k_u[q][1] * 2.0f * hy - (centred ? hy : 0.0f) : 0.0f);
    nrm[0] = t;
    nrm[1] = (float)(shape * 64);
    nrm[2] = dens;
    return quad_put(g_sp.v, n, corner, nrm, uv1, uv2, uv3, light, opacity);
}

/* One impact: its place, time, drop and ground make a splash, drawn if it lives and is seen. Its droplets are drawn
   only where one of them at rest covers a tenth of a pixel (a third of a pixel across); further, the crown alone (and a
   puddle's jet), whose light is most of a splash's. */
static void splash_impact(SpLane *ln, const SpFrame *f, SplashRng *r, float x, float z, float age, float dmm, float rh) {
    const SplashIn *in = f->in;
    const TCell *tc;
    TCell tmp;
    float y, pond = 0.0f, d = dmm * 1.0e-3f, v = sp_vt(dmm), alpha, psi, ue, life, rf, ymax, hc = 0.0f, rr = 0.0f, fade, td;
    float c[3], te[3], dist, st, ct, hx, hz, len, right[3], up2[3], o[3], hq, corner[4][3], light[3], nrm[3], uv1[2], uv2[2], uv3[2];
    float u_a, u_p, u_n, u_s;
    int shape, kind, nf = 0, drops, pond_read = 0, k;
    tc = tc_get(ln, x, z, in->eye[1] + 1.0f + 0.3f * rh, &tmp);
    if (tc->state != 1) return;
    y = tc->y + tc->sx * (x - ((float)tc->ix + 0.5f) * TC_CELL) + tc->sz * (z - ((float)tc->iz + 0.5f) * TC_CELL);
    kind = tc->kind;
    c[0] = x, c[1] = y, c[2] = z;
    /* out of the view (the splash's largest reach about it) */
    {
        float sph[3] = {x, y + 0.1f, z};
        if (!sphere_seen(f, sph, 0.6f)) return;
    }
    for (k = 0; k < 3; k++) te[k] = in->eye[k] - c[k];
    dist = sqrtf(te[0] * te[0] + te[1] * te[1] + te[2] * te[2]);
    if (dist < 0.05f) return;
    td = sp_tsig(dmm);
    /* a quick end before the maps are read: the longest this splash may live here (its droplets' flight where they
       are seen, else its crown's, else a puddle's jet) */
    {
        float kd = kind == TK_GRASS ? k_dsize[SPS_GRASS] : kind == TK_LOOSE ? k_dsize[SPS_LOOSE] : k_dsize[SPS_ROAD];
        if (kd * d * f->fpx / dist >= 0.33f) {
            float um = 1.25f * 0.20f * v;
            if (age >= td + (um + sqrtf(um * um + 2.0f * G_ACC * 0.06f)) / G_ACC) return;
        } else if (kind == TK_GRASS || kind == TK_LOOSE || age >= 1.5f * td) {
            /* no crown here, or it is gone: only a puddle's jet may show */
            if (!f->has_water || age >= 2.5f * td + 2.0f * 0.17f * v / G_ACC || pond_near(ln, x, z) + WATER_MTD_MM < dmm) return;
            pond = water_depth(x, z);
            pond_read = 1;
            if (pond + WATER_MTD_MM < dmm) return;
        }
    }
    /* ~Rain Shelter: no drop falls under a roof */
    if (f->shelter && water_open(x, y + 0.05f, z) < 0.5f) return;
    if (f->has_water && !pond_read) pond = water_depth(x, z);
    u_a = splash_rng(r);
    u_p = splash_rng(r);
    u_n = splash_rng(r);
    u_s = splash_rng(r);
    /* the ground's film (mm): the road's texture filled by the runoff, and the standing water over it */
    if (pond + WATER_MTD_MM >= dmm) {
        shape = dmm >= f->dc_deep ? SPS_DEEP : SPS_JET;
    } else if (kind == TK_GRASS) {
        shape = SPS_GRASS;
    } else {
        /* deposition: the ripple alone (the wet look's); without a pond the film is the texture's (dmm >= dc here) */
        if (pond > 0.0f && sp_k(dmm) < sp_k_limit(WATER_MTD_MM + pond, dmm)) return;
        shape = kind == TK_KERB ? SPS_KERB : kind == TK_LOOSE ? SPS_LOOSE : SPS_ROAD;
    }
    alpha = k_alpha[shape][0] + (k_alpha[shape][1] - k_alpha[shape][0]) * u_a;
    psi = k_psi[shape][0] + (k_psi[shape][1] - k_psi[shape][0]) * u_p;
    ue = alpha * v;
    drops = k_dsize[shape] * d * f->fpx / dist >= 0.33f;
    if (shape > SPS_JET) td = 0.0f;
    if (shape <= SPS_DEEP) {
        nf = drops ? sp_fingers(dmm, u_n) : 0;
        sp_crown(shape, dmm, alpha, &hc, &rr);
    } else if (shape == SPS_GRASS || shape == SPS_LOOSE) {
        if (!drops) return; /* the blades' and the mud's droplets alone: none seen */
        nf = (shape == SPS_GRASS ? 2 : 3) + (int)(u_n * 3.99f);
    }
    /* the bounds (no drag: the droplets fly less far): the crown's rim; the fastest droplet (1.25 ue) at the angles of
       its spread; the jet and its drop */
    rr *= 1.4f; /* the flare drawn per splash, up to 1.25 times the shape's */
    rf = rr + 0.15f * d;
    ymax = 1.6f * hc + 0.15f * d; /* the rim leaning downwind, its beads */
    life = 1.5f * td;
    if (nf > 0) {
        float um = 1.25f * ue, pmin = fmaxf(psi - 0.15f, 0.0f), pmax = psi + 0.15f;
        float s2 = pmax < 0.785f ? sinf(2.0f * pmax) : pmin > 0.785f ? sinf(2.0f * pmin) : 1.0f, uv = um * cosf(pmin);
        float y0 = shape == SPS_GRASS ? 0.06f : hc;
        /* the droplets' flight so far bounds them too (a young splash's quad is small) */
        float sfl = fmaxf(age - (shape <= SPS_DEEP ? td : 0.0f), 0.0f) + SP_TEXP;
        rf = rr + fminf(um * um * s2 / G_ACC, um * sfl) + 1.4f * k_dsize[shape] * d + um * SP_TEXP;
        ymax = y0 + fminf(uv * uv / (2.0f * G_ACC), uv * sfl) + 1.4f * k_dsize[shape] * d;
        life = td + (uv + sqrtf(uv * uv + 2.0f * G_ACC * y0)) / G_ACC;
    }
    if (shape == SPS_DEEP || shape == SPS_JET) {
        float uj = v * (shape == SPS_DEEP ? 0.16f : 0.12f) * 1.04f;
        ymax = fmaxf(ymax, uj * uj / (2.0f * G_ACC) + 0.6f * d);
        rf = fmaxf(rf, 0.6f * d + fabsf(f->drift[0]) + fabsf(f->drift[1]) * 0.25f * 2.0f * uj / G_ACC);
        life = fmaxf(life, 2.5f * td + 2.0f * uj / G_ACC);
    }
    if (age >= life || age >= SP_LIFE) return;
    /* a splash about the eye (within three times its size): its quad would fill the view (the near plane cuts it) */
    if (dist < 3.0f * (rf + ymax)) return;
    {
        float sph[3] = {x, y + 0.5f * ymax, z};
        if (!sphere_seen(f, sph, rf + ymax)) return;
    }
    st = te[1] / dist;
    st = st < 0.02f ? 0.02f : st > 0.98f ? 0.98f : st;
    ct = sqrtf(1.0f - st * st);
    hx = te[0], hz = te[2];
    len = sqrtf(hx * hx + hz * hz);
    if (len < 1e-4f) hx = -f->fwd_h[0], hz = -f->fwd_h[1], len = 1.0f;
    hx /= len, hz /= len;
    right[0] = hz, right[1] = 0.0f, right[2] = -hx;
    up2[0] = -hx * st, up2[1] = ct, up2[2] = -hz * st;
    /* at least two pixels each way: a splash smaller than a pixel keeps its light (the program shares it out) */
    {
        float minm = 2.0f * dist / f->fpx;
        if (rf < minm) rf = minm;
        hq = ymax * ct + 2.0f * rf * st;
        if (hq < minm) hq = minm;
    }
    for (k = 0; k < 3; k++) o[k] = c[k] + (k == 0 ? hx : k == 2 ? hz : 0.0f) * rf;
    for (k = 0; k < 3; k++) {
        corner[0][k] = o[k] - right[k] * rf;
        corner[1][k] = o[k] + right[k] * rf;
        corner[2][k] = o[k] + right[k] * rf + up2[k] * hq;
        corner[3][k] = o[k] - right[k] * rf + up2[k] * hq;
    }
    /* its light; its opacity faded in at the least diameter drawn there (no splash pops in) and out at the end of a
       splash's longest life */
    fade = smoothf(dmin_at(f, rh), dmin_at(f, rh) * 1.12f + 0.05f, dmm) * (1.0f - smoothf(0.8f * SP_LIFE, SP_LIFE, age));
    if (fade <= 0.004f) return;
    splash_light(f, c, dist, light);
    nrm[0] = age;
    nrm[1] = (float)(shape * 64 + nf) + 0.98f * u_s;
    nrm[2] = d;
    uv1[0] = ue;
    uv1[1] = psi;
    uv2[0] = rf;
    uv2[1] = hq;
    uv3[0] = st;
    /* the drops' horizontal drift along the quad (their oblique impact throws the droplets downwind: a quarter of it) */
    uv3[1] = 0.25f * (f->drift[0] * right[0] + f->drift[1] * right[2]);
    ln->n = quad_put(ln->v, ln->n, corner, nrm, uv1, uv2, uv3, light, fade);
}

/* The longest a splash of a drop of dmm (mm) at r (m) may live, before its ground is known: its droplets' flight
   when they may be seen there (the largest droplets, from a blade's top at most), else its crown's, or a puddle's jet
   when the ponds' cache holds water about the cell (x, z its centre, c its side; kind its ground's at the centre, -1
   unknown: the grass's droplets, the largest). */
static float life_bound(SpLane *ln, const SpFrame *f, float dmm, float r, float x, float z, float c, int kind) {
    float v = sp_vt(dmm), td = sp_tsig(dmm), life, kd = kind == TK_GRASS ? k_dsize[SPS_GRASS] : kind == TK_LOOSE ? k_dsize[SPS_LOOSE] : k_dsize[SPS_ROAD];
    if (kind < 0) kd = k_dsize[SPS_GRASS];
    if (kd * dmm * 1.0e-3f * f->fpx / fmaxf(r, 0.05f) >= 0.33f) {
        float um = 1.25f * 0.20f * v;
        life = td + (um + sqrtf(um * um + 2.0f * G_ACC * 0.06f)) / G_ACC;
    } else {
        life = 1.5f * td;
        int pond = f->has_water;
        if (pond && c <= 4.0f * PC_CELL) {
            /* the ponds' cache at the cell's quarters (a 1 m cell and half a metre about it each) */
            float q = c <= PC_CELL ? 0.0f : 0.25f * c, m = 0.0f;
            int a;
            for (a = 0; a < (q > 0.0f ? 4 : 1); a++) m = fmaxf(m, pond_near(ln, x + ((a & 1) ? q : -q), z + ((a & 2) ? q : -q)));
            pond = m + WATER_MTD_MM >= dmm - SP_DB;
        }
        if (pond) life = fmaxf(life, 2.5f * td + 2.0f * 0.17f * v / G_ACC);
    }
    return life < SP_LIFE ? life : SP_LIFE;
}

/* The impacts about the eye, band by band: each band of diameters on its own world grid, each cell's impacts of a slot
   a Poisson count of its flux (by inversion: the same splashes while the rain stays), each impact its own numbers; a
   cell looks back over as many slots as its splashes may live. A unit of work: one band, one of SP_SLICES slices of its
   rows. */
#define SP_SLICES 4
static void field_unit(SpLane *ln, const SpFrame *f, double clock, int unit) {
    const float *eye = f->in->eye;
    int b = unit / SP_SLICES, slice = unit % SP_SLICES, cells = 0;
    long long ks = (long long)floor(clock / SP_TICK);
    float d0 = SP_D0 + SP_DB * (float)b, d1 = d0 + SP_DB, c = g_sp.band_cell[b], reach = 0.0f, fb, ex;
    int i, ix0, ix1, iz0, iz1, ix, iz, nrow;
    if (d1 <= f->dc) return;
    /* the band's reach: where its largest drops are still drawn one by one */
    for (i = 0; i < SP_RN; i++)
        if (f->dmin[i] < d1) reach = (float)i * SP_RSTEP + SP_RSTEP;
    if (reach <= 0.0f) return;
    if (reach > SP_RMAX) reach = SP_RMAX;
    fb = sp_flux(f->lam, fmaxf(d0, f->dc)) - sp_flux(f->lam, d1);
    if (fb <= 0.0f) return;
    ex = 1.0f - expf(-f->lam * SP_DB);
    ix0 = (int)floorf((eye[0] - reach) / c), ix1 = (int)floorf((eye[0] + reach) / c);
    nrow = ix1 - ix0 + 1;
    for (ix = ix0 + (nrow * slice) / SP_SLICES; ix < ix0 + (nrow * (slice + 1)) / SP_SLICES; ix++) {
        float x0 = (float)ix * c, dx = eye[0] < x0 ? x0 - eye[0] : eye[0] > x0 + c ? eye[0] - x0 - c : 0.0f, dzr;
        if (dx >= reach) continue;
        dzr = sqrtf(reach * reach - dx * dx);
        iz0 = (int)floorf((eye[2] - dzr) / c), iz1 = (int)floorf((eye[2] + dzr) / c);
        for (iz = iz0; iz <= iz1; iz++) {
            float z0 = (float)iz * c, dz, dmin_h, dg, lam_c, cell_life;
            int s, slots, ckind;
            dz = eye[2] < z0 ? z0 - eye[2] : eye[2] > z0 + c ? eye[2] - z0 - c : 0.0f;
            dmin_h = sqrtf(dx * dx + dz * dz);
            if (dmin_h >= reach) continue;
            /* the view's horizontal cone (the cell's centre, widened by its size: cos(half + w) with sin w = k) */
            if (f->cos_half > -1.5f && dmin_h > c) {
                float vx = x0 + 0.5f * c - eye[0], vz = z0 + 0.5f * c - eye[2], vl = sqrtf(vx * vx + vz * vz);
                float kk = fminf(1.0f, 0.75f * c / vl);
                if (vx * f->fwd_h[0] + vz * f->fwd_h[1] < vl * (f->cos_half * sqrtf(1.0f - kk * kk) - f->sin_half * kk)) continue;
            }
            dg = dmin_at(f, dmin_h);
            if (dg >= d1) continue;
            /* the cell out of the view (its ground at its centre) */
            {
                TCell tmp;
                const TCell *tcc = tc_get(ln, x0 + 0.5f * c, z0 + 0.5f * c, eye[1] + 1.0f + 0.3f * dmin_h, &tmp);
                ckind = -1;
                if (tcc->state == 1) {
                    float sph[3] = {x0 + 0.5f * c, tcc->y + 0.1f, z0 + 0.5f * c};
                    float pr = d1 * 1.0e-3f * f->fpx / fmaxf(dmin_h, 0.05f);
                    if (!sphere_seen(f, sph, 0.71f * c + 0.6f + 0.5f * c * (fabsf(tcc->sx) + fabsf(tcc->sz)))) continue;
                    /* the cell's grounds when they decide it (a road's droplets unseen there, a grass's seen): the
                       cache's cells under it, up to 2 m (larger cells: the grass's bound) */
                    if (k_dsize[SPS_GRASS] * pr < 0.33f) ckind = TK_ROAD;
                    else if (k_dsize[SPS_ROAD] * pr >= 0.33f) ckind = TK_GRASS;
                    else if (c <= 4.0f * TC_CELL) {
                        int a, b2, nn = c <= TC_CELL ? 1 : (int)(c / TC_CELL);
                        ckind = TK_ROAD;
                        for (a = 0; a < nn && ckind != TK_GRASS; a++)
                            for (b2 = 0; b2 < nn; b2++) {
                                TCell tq_tmp;
                                const TCell *tq = tc_get(ln, x0 + ((float)a + 0.5f) * (c / (float)nn), z0 + ((float)b2 + 0.5f) * (c / (float)nn),
                                                         eye[1] + 1.0f + 0.3f * dmin_h, &tq_tmp);
                                if (tq->state != 1) continue;
                                if (tq->kind == TK_GRASS) {
                                    ckind = TK_GRASS;
                                    break;
                                }
                                if (tq->kind == TK_LOOSE) ckind = TK_LOOSE;
                            }
                    }
                }
            }
            if (++cells > 20000) return;
            lam_c = c * c * fb * SP_TICK;
            cell_life = life_bound(ln, f, d1, dmin_h, x0 + 0.5f * c, z0 + 0.5f * c, c, ckind);
            slots = 1 + (int)ceilf(cell_life / SP_TICK);
            for (s = 0; s < slots; s++) {
                long long slot = ks - s;
                SplashRng cr;
                float u, p, cdf;
                int cnt = 0, j;
                splash_rng_seed(&cr, (uint32_t)b * 7919u + 17u, (uint32_t)ix, (uint32_t)iz, (uint32_t)slot);
                /* the cell's count in the slot: Poisson by inversion (normal past 40) */
                u = splash_rng(&cr);
                if (lam_c < 40.0f) {
                    p = expf(-lam_c);
                    cdf = p;
                    while (u > cdf && cnt < 120) {
                        cnt++;
                        p *= lam_c / (float)cnt;
                        cdf += p;
                    }
                } else {
                    float u2 = splash_rng(&cr), zz = sqrtf(-2.0f * logf(fmaxf(u, 1e-7f))) * cosf(6.2831853f * u2);
                    cnt = (int)lrintf(lam_c + zz * sqrtf(lam_c));
                    if (cnt < 0) cnt = 0;
                    if (cnt > 4000) cnt = 4000;
                }
                for (j = 0; j < cnt; j++) {
                    SplashRng r;
                    double t_i;
                    float age, x, z, rh, dmm, dm, u_d;
                    r.s = sp_mix(cr.s ^ ((uint32_t)j * 0x9E3779B1u + 0x632BE5ABu));
                    t_i = ((double)slot + (double)splash_rng(&r)) * (double)SP_TICK;
                    age = (float)(clock - t_i);
                    ln->cand++;
                    if (age < 0.0f || age >= cell_life) continue;
                    x = x0 + c * splash_rng(&r);
                    z = z0 + c * splash_rng(&r);
                    rh = sqrtf((x - eye[0]) * (x - eye[0]) + (z - eye[2]) * (z - eye[2]));
                    if (rh >= SP_RMAX) continue;
                    dm = dmin_at(f, rh);
                    if (dm >= d1) continue;
                    u_d = splash_rng(&r);
                    /* the reach's fade: fewer drawn one by one, the rest in the veil */
                    if (splash_rng(&r) > reach_fade(rh)) continue;
                    /* the drop's diameter in the band: Marshall and Palmer's exponential, truncated */
                    dmm = d0 - logf(1.0f - u_d * ex) / f->lam;
                    if (dmm < f->dc || dmm < dm) continue;
                    splash_impact(ln, f, &r, x, z, age, dmm, rh);
                    if (ln->n >= g_sp.cap) return;
                }
            }
        }
    }
}

typedef struct FieldJob {
    const SpFrame *f;
    double clock;
    int lanes;
} FieldJob;

/* A lane's share: the units k, k + lanes, k + 2 lanes ... (the same partition at every frame, whatever the threads). */
static void field_lane(void *arg, int item) {
    const FieldJob *fj = (const FieldJob *)arg;
    SpLane *ln = &g_sp.lane[item];
    int u;
    ln->n = 0;
    for (u = item; u < SP_BANDS * SP_SLICES; u += fj->lanes) field_unit(ln, fj->f, fj->clock, u);
}

/* The splashes of the frame into g_sp.v: the lanes' quads in the lanes' order; the caches kept after. */
static int splash_field(SpFrame *f, double clock) {
    FieldJob fj;
    int l, n = 0;
    fj.f = f;
    fj.clock = clock;
    fj.lanes = g_sp.lanes;
    if (g_sp.jobs) jobs_run(g_sp.jobs, field_lane, &fj, g_sp.lanes);
    else field_lane(&fj, 0);
    for (l = 0; l < g_sp.lanes; l++) {
        SpLane *ln = &g_sp.lane[l];
        int k = ln->n < g_sp.cap - n ? ln->n : g_sp.cap - n;
        if (k > 0) memcpy(g_sp.v + (size_t)n * 60, ln->v, (size_t)k * 60 * sizeof(float));
        n += k;
        g_sp.cand += ln->cand;
        g_sp.queries += ln->queries;
        ln->cand = ln->queries = 0;
    }
    caches_fill(g_sp.lanes);
    return n;
}

/* ---- the veil (the program's kind 7) ----
   Rows: 0 the drops' light (rgb) and the lamps' count; 1 to 16 the lamps (place from the eye in the world and reach,
   negative for a tail lamp; direction and the cone's cosine); 17 the projection's P0, P5, P8, P9; 18 its P10, P14, the
   nearest distance read (a closed cabin's 2 m), the clock; 19 to 21 the eye's axes in the world (rows of eye -> world)
   and the eye's place; 22, 23 the road's veil (its splashes' opacity per square metre) at 1, 2, 4 .. 128 m; 24, 25 the
   grass's; 26, 27 the splashes alive not drawn one by one (per square metre) at the same distances; 28 the glints'
   radius (m), life (s), the puddles' factor, the grass's share of glints; 29 the fog (start, end, density, mode); 30 its
   colour; 32 to 39 a pair's second lamp (place from the eye, w 1; lights.h LightsLamp). */
static void veil_draw(const SpFrame *f) {
    const SplashIn *in = f->in;
    GfxSkyParams sp;
    float P[16];
    const float *V = in->view;
    unsigned depth;
    int k;
    uint64_t t0 = prof_now();
    if (!g_sp.veil_tried) {
        g_sp.veil_tried = 1;
        g_sp.veil_ok = shader_sky_kind_ready(7);
        glview_log(g_sp.veil_ok ? "sky: the splashes' veil ready (~Rain Splash Veil)" : "sky: no splashes' veil on this machine");
    }
    if (!g_sp.veil_ok) return;
    gfx_mark("splashes' veil", -1);
    depth = gfx_screen_depth_copy();
    if (!depth) return;
    memset(&sp, 0, sizeof(sp));
    for (k = 0; k < 3; k++) sp.v[0][k] = f->base[k];
    sp.v[0][3] = (float)f->nl;
    lights_lamp_rows(&sp, f->lamps, f->nl, in->eye, f->reach);
    glview_projection(P);
    sp.v[17][0] = P[0];
    sp.v[17][1] = P[5];
    sp.v[17][2] = P[8];
    sp.v[17][3] = P[9];
    sp.v[18][0] = P[10];
    sp.v[18][1] = P[14];
    sp.v[18][2] = in->cabin ? 2.0f : 0.0f;
    sp.v[18][3] = (float)fmod(in->clock, 600.0);
    for (k = 0; k < 3; k++) {
        sp.v[19 + k][0] = V[4 * k];
        sp.v[19 + k][1] = V[4 * k + 1];
        sp.v[19 + k][2] = V[4 * k + 2];
        sp.v[19 + k][3] = in->eye[k];
    }
    /* the tables at 1, 2, 4 .. 128 m: the splashes not drawn one by one (below the least diameter drawn there, and the
       share of the others the reach's fade leaves out) */
    for (k = 0; k < 8; k++) {
        float r = exp2f((float)k), dm = r < SP_RMAX ? dmin_at(f, r) : 99.0f, w = reach_fade(r);
        float ar = tab_at(f->acc_road, dm), ag = tab_at(f->acc_grass, dm), ar_all = f->acc_road[SP_DN - 1], ag_all = f->acc_grass[SP_DN - 1];
        float lv = f->live[0] - (dm < 98.0f ? tab_at(f->live, dm) : 0.0f);
        if (dm < 98.0f) {
            int q;
            ar += (1.0f - w) * (ar_all - ar);
            ag += (1.0f - w) * (ag_all - ag);
            lv += (1.0f - w) * tab_at(f->live, dm);
            /* the splashes drawn there without their droplets (a droplet under a third of a pixel): those droplets */
            for (q = 0; q < SP_DN; q++) {
                float dq = SP_D0 + SP_DD * (float)q;
                if (dq < dm || dq < f->dc || 0.18f * dq * 1.0e-3f * f->fpx / r >= 0.33f) continue;
                ar += w * (sp_flux(f->lam, dq) - sp_flux(f->lam, dq + SP_DD)) * g_sp.e_drop[q];
            }
        }
        sp.v[22 + k / 4][k % 4] = ar;
        sp.v[24 + k / 4][k % 4] = ag;
        sp.v[26 + k / 4][k % 4] = lv;
    }
    /* the glints: a crown's radius at its breakup (a 2 mm drop's), its life; a puddle's splashes give 1.6 times the
       road's light (taller crowns and their jets), the grass's a third of its glints */
    sp.v[28][0] = 0.5f * tab_at(g_sp.width, 2.0f);
    sp.v[28][1] = tab_at(g_sp.life, 2.0f);
    sp.v[28][2] = 0.6f;
    sp.v[28][3] = 0.35f;
    for (k = 0; k < 4; k++) sp.v[29][k] = in->fog[k];
    for (k = 0; k < 3; k++) sp.v[30][k] = in->fog_color[k];
    gfx_depth_test(0);
    gfx_depth_write(0);
    gfx_cull(0);
    gfx_blend(1);
    gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
    if (shader_sky_kind_bind(7, &sp, depth)) sky_screen_quad();
    shader_unbind();
    g_sp.veil_frames++;
    g_sp.veil_us += prof_now() - t0;
}

/* ---- the spray (the cars) ---- */

#define SPRAY_PUFFS 14 /* quads along each car's plume */
#define SPRAY_CARS 24  /* the nearest cars with a plume */

void splash_car(const SplashCar *c, double now) {
    const float *pos = c->pos, *rot = c->rot;
    int i, k, id = c->id;
    if (!port_on(PORT_RAIN_SPLASHES)) return;
    for (i = 0; i < g_sp.ncar && g_sp.car[i].id != id; i++) {
    }
    if (i == g_sp.ncar) {
        if (g_sp.ncar >= (int)(sizeof(g_sp.car) / sizeof(g_sp.car[0]))) return;
        g_sp.ncar++;
        memset(&g_sp.car[i], 0, sizeof(g_sp.car[i]));
        g_sp.car[i].id = id;
        g_sp.car[i].wp = -1;
        memcpy(g_sp.car[i].pos, pos, sizeof(g_sp.car[i].pos));
        g_sp.car[i].at = now;
    }
    /* ~Spray Drops: its turn, tyres and box (its last place is kept by the spray at each frame it draws) */
    memcpy(g_sp.car[i].rot, rot, sizeof(g_sp.car[i].rot));
    g_sp.car[i].wheels = c->wheels;
    if (c->wheels) {
        memcpy(g_sp.car[i].wheel, c->wheel, sizeof(g_sp.car[i].wheel));
        memcpy(g_sp.car[i].width, c->width, sizeof(g_sp.car[i].width));
    }
    memcpy(g_sp.car[i].lo, c->lo, sizeof(g_sp.car[i].lo));
    memcpy(g_sp.car[i].hi, c->hi, sizeof(g_sp.car[i].hi));
    {
        /* Its velocity from its places on the scene's clock (sky.h sky_scene_time: a replay's own time, so the replay's
           speed does not change it and its pause keeps it), smoothed over 0.039 s (0.35 of the way a frame at 60 frames
           a second); a step back (a replay's seek) or a long jump: measured anew from the next frame; no time (a
           replay's pause): kept as it was. */
        double dt = now - g_sp.car[i].at;
        if (dt > 1e-4 && dt < 0.5) {
            float kk = g_sp.car[i].vel_ok ? 1.0f - expf(-(float)dt / 0.039f) : 1.0f;
            for (k = 0; k < 3; k++) {
                float v = (float)((pos[k] - g_sp.car[i].pos[k]) / dt);
                g_sp.car[i].vel[k] += (v - g_sp.car[i].vel[k]) * kk;
            }
            g_sp.car[i].vel_ok = 1;
        } else if (dt >= 0.5 || dt < 0) {
            memset(g_sp.car[i].vel, 0, sizeof(g_sp.car[i].vel));
            g_sp.car[i].vel_ok = 0;
        }
        if (dt > 1e-4 || dt < 0) {
            memcpy(g_sp.car[i].pos, pos, sizeof(g_sp.car[i].pos));
            g_sp.car[i].at = now;
        }
    }
    for (k = 0; k < 3; k++) g_sp.car[i].fwd[k] = rot[6 + k];
    g_sp.car[i].seen = 1;
}

/* Behind each car on a wet track, faster than 8 m/s (the 24 nearest): a plume of soft puffs along its way (its place
   less its velocity times 0.05 to 1.1 s), wider and thinner the older, denser with the speed and the wetness; a wheel
   in standing water throws its water too (a denser, taller plume and a burst of droplets at the wheel). */
static int spray_field(int n, const SpFrame *f, const float right[3], const float light[3]) {
    const float *eye = f->in->eye;
    float wet = weather_wet_on();
    int order[GAME_SLOTS + 2], no = 0, i, j, k;
    float d2[GAME_SLOTS + 2];
    if (!(wet > 0.05f || water_any())) return n;
    for (i = 0; i < g_sp.ncar; i++) {
        float sp2 = 0, dd = 0;
        for (k = 0; k < 3; k++) {
            sp2 += g_sp.car[i].vel[k] * g_sp.car[i].vel[k];
            dd += (g_sp.car[i].pos[k] - eye[k]) * (g_sp.car[i].pos[k] - eye[k]);
        }
        if (sp2 < 64.0f || dd > 250.0f * 250.0f) continue;
        for (j = no; j > 0 && d2[j - 1] > dd; j--) {
            order[j] = order[j - 1];
            d2[j] = d2[j - 1];
        }
        order[j] = i;
        d2[j] = dd;
        no++;
    }
    if (no > SPRAY_CARS) no = SPRAY_CARS;
    for (i = 0; i < no; i++) {
        const float *p = g_sp.car[order[i]].pos, *v = g_sp.car[order[i]].vel;
        float spd = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]), dens = smoothf(8.0f, 45.0f, spd) * smoothf(0.05f, 0.6f, wet), pud, grow;
        float wxz[4][2], wd[4];
        int nw = water_car_wheels(g_sp.car[order[i]].id, wxz, wd);
        pud = smoothf(0.0f, 3.0f, water_car_depth(g_sp.car[order[i]].id) - WATER_MTD_MM) * smoothf(3.0f, 20.0f, spd);
        dens += (1.0f - dens) * pud;
        /* ~Rain Shelter: a car under a roof runs on a dry road */
        if (f->shelter) dens *= water_open(p[0], p[1], p[2]);
        if (!(dens > 0.0f)) continue;
        grow = 1.0f + 0.8f * pud;
        for (j = 0; j < SPRAY_PUFFS; j++) {
            float age = 0.05f + 1.05f * powf(((float)j + 0.5f) / (float)SPRAY_PUFFS, 1.4f), c[3], w;
            for (k = 0; k < 3; k++) c[k] = p[k] - v[k] * age;
            c[1] += 0.15f + 0.5f * age * grow;
            w = (0.9f + 1.6f * age) * grow;
            n = quad_flat(n, c, right, w, (0.35f + 0.9f * age) * grow, 1, (float)j / (float)SPRAY_PUFFS, SPS_PUFF, (float)lrintf(dens * 15.0f) / 15.0f,
                          light, 1.0f);
        }
        for (j = 0; j < nw && pud > 0.0f; j++) {
            float wf = smoothf(0.0f, 3.0f, wd[j] - WATER_MTD_MM), c[3], y, nr[3];
            int bb;
            if (!(wf > 0.0f)) continue;
            c[0] = wxz[j][0];
            c[2] = wxz[j][1];
            if (!track_height_draw(c[0], c[2], p[1], &y, nr)) continue;
            c[1] = y + 0.01f;
            for (bb = 0; bb < 2; bb++) {
                float ph = (float)fmod(g_sp.clock * 2.5 + (double)bb * 0.5 + (double)j * 0.27, 1.0);
                n = quad_flat(n, c, right, (0.25f + 0.45f * wf) * grow, (0.2f + 0.4f * wf) * grow, 0, ph, SPS_WHEEL, 0.0f, light, 1.0f);
            }
        }
    }
    return n;
}

/* ---- ~Spray Drops: the drops thrown by the wheels (the cars' spray) ----
   The port's design (PORTING "The cars' spray: drops thrown by the wheels (port choice)"); nothing of it is the game's,
   whose spray is a TDF's quads (spec_meteo 4.3). The laws, named where they are used:
   - the mechanisms: Weir, Strange and Wood (1978) part a wheel's water into the bow wave and the side waves (standing
     water deeper than the tread takes away: larger drops on ballistic paths that fall back) and the tread's pickup and
     the capillary adhesion (the water the tread carries out of the contact and flings off behind and above the wheel:
     the spray proper), as Gaylard et al.'s 2017 review of the cars' surface contamination (Proc. IMechE D, doi
     10.1177/0954407017695141) and the FHWA's splash and spray study (FHWA-HRT-15-062, the four modelled for a vehicle's
     speed and the water's film) give them;
   - the water a wheel meets: its tyre's width times its speed times the water under it then: the texture's water (the
     wetness w times the road's mean texture depth, water.h WATER_MTD_MM: ~Dry Line's cell, else the game's wetness at
     the wheel by its lateral table, spec_meteo 4.3) and the standing water over the texture (water_depth, what the
     physics throws out of the pond, water_eject_add): all of the standing water thrown (what the simulation takes
     out of the pond as the wheel passes), a quarter of the
     texture's (SPR_TEX_SHARE: no measurement of it was found; the rest stays in the texture under the rubber, the road
     keeps its wetness as a car passes; with a quarter, the drops under 0.1 mm, which float away, carry off per metre
     of a car's path the order of what the game's drying law takes, 1.8 to 2.5 g against 1.2 to 1.3 g at Brianza_JR:
     weather.h weather_lat_band); the port throws the standing water as side waves (80 %) and a bow wave (20 %);
   - the drops' sizes: a rolling tyre's sheet breaks into drops of 80 to 9,000 um, their mean diameter 800 um at a Weber
     number of 2,700 and falling as We^-1/2 (Radovich and Browand, APS DFD 2010, "Experiments on spray from a rolling
     tire"), We over a groove's half width (5 mm): the mean size goes as the tyre's speed, barely with the water's depth
     or the tread (Otxoterena et al., SAE 2025-01-8763); a log-normal law (the range as +-3 sigma: sigma_g 2.2); a drop
     faster through the air than its critical Weber number allows breaks up (We_c = 12: Pilch and Erdman 1987, "Use of
     breakup time data and velocity history data to predict the maximum size of stable fragments", Int. J. Multiphase
     Flow 13): the largest left at the throw;
   - the throw: the tread's water leaves the contact's rear along the tyre at its peripheral speed (most of it low, as
     a sheet from the contact that breaks within its length: Radovich and Browand; the droplet field of a rotating tyre,
     Strohbuecker et al., SAE 2019-01-5068), its speed spread about the peripheral speed the more the smaller the drop;
     the standing water as side waves (out of each side of the tyre) and a bow wave (ahead of it);
   - the air: the car's wake, its velocity deficit (in the ground's frame the air the car drags) falling as x^-2/3 and
     its width growing as x^1/3 behind a bluff body (the self-similar axisymmetric wake: Tennekes and Lumley 1972, "A
     First Course in Turbulence", chapter 4), its turbulence about a third of its deficit (the drops carried by its vortices, the cloud
     unsteady: SAE 2022-01-0893), the session's wind near the ground (a third of the clouds', the rain's); a drop slips
     through it by its inertia (Stokes' time with Schiller and Naumann's correction) and falls by its weight: the large
     ones fall back to the road, the small ones float as a mist that thickens with the speed and lasts behind the car;
   - each parcel stands for many drops of one size (a Lagrangian spray's parcels): near the eye a parcel of a few large
     drops is drawn drop by drop (each its streak in the eye's exposure, as the splashes' droplets), the others as a
     mist (a Gaussian cloud whose optical depth is their cross-sections over its spread, Beer and Lambert's), lit by
     the sky, the sun through a forward-scattering phase function (Henyey and Greenstein, g 0.85, half of it: the
     drops' Mie lobe and their multiple scattering), the lightning and the lamps (the head lamps in their car's colour,
     the tail lamps red), in the fog of their distance. */

#define RHO_A 1.204f         /* air at 20 deg C (kg/m3) */
#define MU_A 1.81e-5f        /* its viscosity (Pa s) */
#define SPR_CAP_MAX 16000    /* the most parcels (their quads in one draw of 16-bit indices) */
#define SPR_TEX_SHARE 0.25f /* the share of the texture's water a tyre throws (above) */
#define SPR_D0 0.8e-3f       /* Radovich and Browand: the mean diameter (m) at We 2,700 ... */
#define SPR_V0 6.276f        /* ... the speed of We 2,700 over a groove's half width of 5 mm: (2700 sigma / (rho 0.005))^1/2 */
#define SPR_LNSG 0.787f      /* ln sigma_g: 80 to 9,000 um as +-3 sigma */
#define SPR_WE_CRIT 12.0f    /* Pilch and Erdman: a drop's breakup in the air */
#define SPR_PHASE_G 0.85f    /* the drops' forward scattering (Henyey and Greenstein) */
#define SPR_LIFE_MAX 8.0f    /* s: a parcel's longest life */
#define SPR_MIST_SH 0.111f   /* the widest cloud of mist drawn by every parcel: its quad's half side over the screen's
                                height (80 pixels of 720) */
#define SPR_ZOOM_REF 2.1445f /* the lens the distances of the drops' detail are given for (40 m, 300 m, 400 m): a
                                vertical field of 50 degrees, 1 / tan 25 deg; another lens moves them as it moves the
                                sizes on the screen (a lens zoomed ten times sees at 400 m what this one sees at 40) */
#define SPR_STEP 0.025f      /* s: the longest step of a parcel's flight (a long frame, a replay's fast motion, is cut
                                in such; the wake read at each step's middle) */

typedef struct SprDrop {
    float p[3], v[3], u[3]; /* place, velocity, the air's turbulent velocity about it (world) */
    float ax, az, dx, dz;   /* the wake: the car's place where it threw it, its heading (level, unit) */
    float vc, sc, hc;       /* the car's speed then (m/s), its frontal scale (m, sqrt of width x height), its height */
    float g0, gx, gz;       /* the ground under the wake's point: its height, its slopes (dy/dx, dy/dz) */
    float d, area, s2;      /* the drops' diameter (m), the sum of their cross-sections (m2), their spread's variance */
    float s2x;              /* the variance the wake's shear adds along the car's path (m2) */
    float age, fresh;       /* s; a parcel thrown this frame: its own share of the frame (s), else -1 */
    uint32_t seed;
} SprDrop;

typedef struct SprLane {
    int lo, hi, n, drops;
} SprLane;

static struct {
    int tried, ok, cap, n;
    SprDrop *d;
    float *v;         /* the frame's quads */
    uint16_t *idx;
    unsigned buf;
    double clock;
    int have_clock;
    uint32_t frame;
    float life;       /* the parcels' mean life (s), as they end: the throw's rate keeps the pool so full */
    SprLane lane[SP_LANES];
    /* the prof line's counters */
    uint64_t us;
    unsigned frames, quads, quads_drops, thrown, ended;
    double alive;
} g_spr;

static float spr_normal(SplashRng *r) {
    float u1 = splash_rng(r), u2 = splash_rng(r);
    return sqrtf(-2.0f * logf(u1 > 1e-7f ? u1 : 1e-7f)) * cosf(6.2831853f * u2);
}

/* The size law at the tyre's peripheral speed v (m/s): the mean, the area's median and the Sauter diameters (m). */
static void spr_sizes(float v, float *d_area, float *d32) {
    float mean = SPR_D0 * SPR_V0 / (v > 3.0f ? v : 3.0f), mg = mean * expf(-0.5f * SPR_LNSG * SPR_LNSG);
    *d_area = mg * expf(2.0f * SPR_LNSG * SPR_LNSG);
    *d32 = mg * expf(2.5f * SPR_LNSG * SPR_LNSG);
}

/* The wake of the car that threw parcel q at its place, age s after the throw: the air's mean velocity (world, without
   the wind), its turbulence (m/s) and Lagrangian time (s); shear (when asked) the rate its velocity changes across the
   wake there (1/s: the Gaussian profile's slope, a r / w^2). */
static void spr_wake(const SprDrop *q, float age, float um[3], float *sig, float *tl, float *shear) {
    float x0 = 2.0f * q->sc, xb = q->vc * age, k = 1.0f + xb / x0, def = powf(k, -0.6667f), w = 0.5f * q->sc * cbrtf(k);
    float ex = q->p[0] - q->ax, ez = q->p[2] - q->az, s = -ex * q->dz + ez * q->dx;
    float yg = q->g0 + q->gx * ex + q->gz * ez, yr = q->p[1] - (yg + 0.5f * q->hc), g = expf(-(s * s + yr * yr) / (2.0f * w * w));
    float a = q->vc * def * g;
    um[0] = a * q->dx;
    um[1] = 0.0f;
    um[2] = a * q->dz;
    *sig = 0.33f * a + 0.25f;
    *tl = 0.5f * w / *sig;
    if (shear) *shear = a * sqrtf(s * s + yr * yr) / (w * w);
}

/* Stokes' time of a drop of diameter d at the slip u (Schiller and Naumann). */
static float spr_tau(float d, float u) {
    float re = u * d * RHO_A / MU_A;
    return RHO_W * d * d / (18.0f * MU_A * (1.0f + 0.15f * powf(re, 0.687f)));
}

/* One parcel's flight over h seconds (the frame's lanes); 0 when it ends (on the road, gone, too thin to see). */
static int spr_fly(SprDrop *q, float h, const float wind[2], uint32_t frame) {
    int sub = (int)ceilf(h / SPR_STEP), k, j;
    SplashRng r;
    if (sub < 1) sub = 1;
    h /= (float)sub;
    splash_rng_seed(&r, q->seed, frame, 0x5EA7u, 0);
    for (j = 0; j < sub; j++) {
        float um[3], sig, tl, ua[3], sl[3], slip, tau, e, el, ws, ne, shr;
        /* the wake at the step's middle (its deficit falls fastest in the first tenths of a second: read at the step's
           start, a long step carried the drops on with the car; until 27 November 2026, so, steps of up to 0.05 s) */
        spr_wake(q, q->age + 0.5f * h, um, &sig, &tl, &shr);
        um[0] += wind[0];
        um[2] += wind[1];
        for (k = 0; k < 3; k++) {
            ua[k] = um[k] + q->u[k];
            sl[k] = q->v[k] - ua[k];
        }
        slip = sqrtf(sl[0] * sl[0] + sl[1] * sl[1] + sl[2] * sl[2]);
        tau = spr_tau(q->d, slip);
        e = expf(-h / tau);
        ws = G_ACC * tau;
        for (k = 0; k < 3; k++) {
            q->p[k] += ua[k] * h + sl[k] * tau * (1.0f - e);
            q->v[k] = ua[k] + sl[k] * e;
        }
        q->p[1] -= ws * (h - tau * (1.0f - e));
        q->v[1] -= ws * (1.0f - e);
        /* the air's turbulence about it (an Ornstein-Uhlenbeck process of its Lagrangian time), and the parcel's
           spread (Taylor's dispersion, less for a drop too heavy to follow the eddies) */
        el = expf(-h / tl);
        ne = sig * sqrtf(1.0f - el * el);
        for (k = 0; k < 3; k++) q->u[k] = q->u[k] * el + ne * spr_normal(&r);
        q->s2 += sig * sig * tl * h * tl / (tl + tau);
        /* the wake's shear stretches it along the car's path: the drops across the parcel carried at the speeds of their
           places, mixed across by the eddies over their Lagrangian time (shear dispersion, Taylor 1953 and Aris 1956:
           the variance along the flow grows as 2 S^2 s2 tl, S the shear rate; less for a drop too heavy to follow) */
        q->s2x += 2.0f * shr * shr * q->s2 * tl * h * tl / (tl + tau);
        q->age += h;
        {
            /* the road: a drop that falls faster than the air's eddies can lift it lands (the parcel ends); for the
               others the ground reflects the air's eddies (a reflecting boundary for the turbulent velocity, Wilson and
               Flesch 1993, "Flow boundaries in random-flight dispersion models", J. Appl. Meteor. 32) */
            float ex = q->p[0] - q->ax, ez = q->p[2] - q->az, yg = q->g0 + q->gx * ex + q->gz * ez + 0.5f * q->d;
            if (q->p[1] < yg) {
                if (ws > 0.5f * sig) return 0;
                q->p[1] = 2.0f * yg - q->p[1];
                if (q->u[1] < 0.0f) q->u[1] = -q->u[1];
                if (q->v[1] < 0.0f) q->v[1] = -q->v[1];
            }
        }
    }
    if (q->age > SPR_LIFE_MAX) return 0;
    /* too thin to be seen: its column's optical depth through its middle under 2e-4 (a thousand such parcels on one
       line of sight would dim it by a fifth) */
    if (q->age > 0.2f && q->area < 2.0e-4f * 3.14159265f * q->s2) return 0;
    return 1;
}

/* The light of a parcel of mist at p (r from the eye): the sky's, the sun's and the lamps' through the drops' phase
   function toward the eye (forward scattering: backlit, it glows), in the fog of its distance. The phase's angle is the
   scattering's, between the light's way (from the sun, from the lamp) and the way to the eye: its cosine the eye's
   ray's against the way toward the sun (the sun behind the cloud glows through it), against the lamp's light (a tail
   lamp's red glows about it seen from behind). Until 27 November 2026 its sign was the other: the glow about the point
   opposite the sun (a low sun's orange on the clouds seen with the sun behind the eye) and a tail lamp's on the clouds
   seen from ahead of the car. A lamp's reach is as it was (the user's choice, 27 November 2026: its red is right where
   it reaches). */
static void spr_mist_light(const SpFrame *f, const float p[3], float r, float out[3]) {
    const SplashIn *in = f->in;
    const float gg = SPR_PHASE_G * SPR_PHASE_G;
    /* the lamps against the hour's light: with ~Beam Light the exposure's (lights_tail_glint: its night's 0.06 the
       lamps' full light, nothing by day), else as the splashes take them; the sun through the clouds' share */
    float v[3], c, ph, fg = 1.0f, lamp = fminf(lights_tail_glint() / 0.06f, 1.0f), sun = 1.0f - weather_clouds_smooth(), lx[3] = {0, 0, 0};
    int k, j;
    for (k = 0; k < 3; k++) v[k] = (p[k] - in->eye[k]) / fmaxf(r, 1e-3f);
    /* the phase relative to an even scattering (4 pi p): half a Henyey-Greenstein lobe, half even; a quarter of it
       against a white surface facing the light */
    c = v[0] * in->sun_dir[0] + v[1] * in->sun_dir[1] + v[2] * in->sun_dir[2];
    ph = 0.5f + 0.5f * (1.0f - gg) / powf(1.0f + gg - 2.0f * SPR_PHASE_G * c, 1.5f);
    if (sun < 0.0f) sun = 0.0f;
    /* as the splashes: the horizon's light or the ambient, a quarter of the sun, the lightning; the sun's glow through
       the drops where its disc shows */
    for (k = 0; k < 3; k++)
        out[k] = fmaxf(in->fog_color[k] * 0.85f, in->ambient[k] * 0.9f) + in->flash * 0.6f + in->sun[k] * 0.25f * (1.0f + (ph - 1.0f) * sun);
    for (j = 0; j < 2 * f->nl && lamp > 0.0f; j++) {
        const LightsLamp *l = &f->lamps[j >> 1];
        const float *lp = (j & 1) ? l->pos2 : l->pos;
        float dv[3], dl, cs, cone, att, rg = fabsf(f->reach[j >> 1]), cl, phl;
        if ((j & 1) && !l->pair) continue;
        if (l->phys) {
            /* ~Beam Light: the lamp as a light on the mist's parcel (lights_drop_light: its optical depth holds the
               drops' extinction, once) */
            float x = lights_drop_light(l, j & 1, p, in->eye);
            for (k = 0; k < 3; k++) lx[k] += x * (l->head ? l->colour[k] : k == 0 ? 1.0f : k == 1 ? 0.05f : 0.02f);
            continue;
        }
        for (k = 0; k < 3; k++) dv[k] = p[k] - lp[k];
        dl = sqrtf(dv[0] * dv[0] + dv[1] * dv[1] + dv[2] * dv[2]);
        if (dl < 0.05f) dl = 0.05f;
        cs = (dv[0] * l->dir[0] + dv[1] * l->dir[1] + dv[2] * l->dir[2]) / dl;
        cone = f->reach[j >> 1] > 0.0f ? smoothf(l->cosine - 0.03f, l->cosine + 0.1f, cs) : smoothf(-0.1f, 0.6f, cs);
        if (!(cone > 0.0f)) continue;
        att = lamp * cone / (1.0f + dl * dl / (rg * rg * 0.06f));
        /* the scattering's angle: the light goes on along dv, the eye looks along v (toward the eye: -v) */
        cl = -(dv[0] * v[0] + dv[1] * v[1] + dv[2] * v[2]) / dl;
        phl = 0.25f * (0.5f + 0.5f * (1.0f - gg) / powf(1.0f + gg - 2.0f * SPR_PHASE_G * cl, 1.5f));
        if (f->reach[j >> 1] > 0.0f) {
            for (k = 0; k < 3; k++) out[k] += 6.0f * l->colour[k] * att * phl;
        } else {
            out[0] += 2.0f * att * phl;
            out[1] += 0.1f * att * phl;
            out[2] += 0.04f * att * phl;
        }
    }
    for (k = 0; k < 3; k++) out[k] += 1.0f - expf(-lx[k]);
    {
        const float *fog = in->fog;
        int mode = (int)lrintf(fog[3]);
        if (mode == 1) fg = fog[1] > fog[0] ? fminf(fmaxf((fog[1] - r) / (fog[1] - fog[0]), 0.0f), 1.0f) : (r < fog[1] ? 1.0f : 0.0f);
        else if (mode == 2) fg = expf(-fog[2] * r);
        else if (mode >= 3) fg = expf(-(fog[2] * r) * (fog[2] * r));
    }
    for (k = 0; k < 3; k++) out[k] = out[k] * fg + in->fog_color[k] * (1.0f - fg);
}

/* A quad facing the eye at c (the view's right and up), half sizes hx, hy. */
static int spr_quad(float *buf, int n, int cap, const float c[3], const float rt[3], const float up[3], float hx, float hy,
                    const float nrm[3], const float uv1[2], const float uv2[2], const float uv3[2], const float light[3],
                    float opacity) {
    static const float k_u[4][2] = {{0, 0}, {1, 0}, {1, 1}, {0, 1}};
    float corner[4][3];
    int q, k;
    if (n >= cap) return n;
    for (q = 0; q < 4; q++)
        for (k = 0; k < 3; k++) corner[q][k] = c[k] + rt[k] * ((k_u[q][0] * 2.0f - 1.0f) * hx) + up[k] * ((k_u[q][1] * 2.0f - 1.0f) * hy);
    return quad_put(buf, n, corner, nrm, uv1, uv2, uv3, light, opacity);
}

typedef struct SprJob {
    const SpFrame *f;
    float dt, wind[2], rt[3], up[3], cam_v[3], cam_w[3];
    float zr;      /* a distance from the eye as the reference lens would show it (SPR_ZOOM_REF over the view's) */
    float mist_px; /* the widest cloud drawn by every parcel (pixels: SPR_MIST_SH of the screen's height) */
    int lanes;
} SprJob;

/* A parcel's velocity as the eye sees it, over the exposure: less the eye's own and its turn's (w x (p - eye), dv the
   parcel from the eye): a camera panning after a car sees its drops as it sees the car. */
static void spr_seen(const SprJob *j, const SprDrop *q, const float dv[3], float sv[3]) {
    const float *w = j->cam_w;
    sv[0] = (q->v[0] - j->cam_v[0] - (w[1] * dv[2] - w[2] * dv[1])) * SP_TEXP;
    sv[1] = (q->v[1] - j->cam_v[1] - (w[2] * dv[0] - w[0] * dv[2])) * SP_TEXP;
    sv[2] = (q->v[2] - j->cam_v[2] - (w[0] * dv[1] - w[1] * dv[0])) * SP_TEXP;
}

/* A lane's parcels: their flight over the frame, then each one's quad (written in the lane's own range of g_spr.v). */
static void spr_lane(void *arg, int item) {
    const SprJob *j = (const SprJob *)arg;
    const SpFrame *f = j->f;
    const float *eye = f->in->eye;
    SprLane *ln = &g_spr.lane[item];
    float *out = g_spr.v + (size_t)ln->lo * 60;
    int i, n = 0, cap = ln->hi - ln->lo;
    ln->drops = 0;
    for (i = ln->lo; i < ln->hi; i++) {
        SprDrop *q = &g_spr.d[i];
        float h = q->fresh >= 0.0f ? q->fresh : j->dt, dv[3], r, sd, nd, light[3], nrm[3], uv1[2], uv2[2], uv3[2] = {0, 0};
        uint32_t s8 = q->seed >> 8;
        int k;
        q->fresh = -1.0f;
        if (h > 0.0f && !spr_fly(q, h, j->wind, g_spr.frame)) {
            q->fresh = q->age; /* ended (its life kept): taken out after the lanes */
            q->age = -1.0f;
            continue;
        }
        for (k = 0; k < 3; k++) dv[k] = q->p[k] - eye[k];
        r = sqrtf(dv[0] * dv[0] + dv[1] * dv[1] + dv[2] * dv[2]);
        if (r * j->zr > 400.0f) {
            q->fresh = q->age;
            q->age = -1.0f;
            continue;
        }
        sd = sqrtf(q->s2);
        nd = q->area / (0.785398f * q->d * q->d);
        if (nd <= 8.5f) {
            /* a few drops: each its streak in the eye's exposure (its velocity against the eye's) */
            float sv[3], sx, sy, hx, hy, c[3];
            int nn = (int)lrintf(nd);
            if (nn < 1) {
                /* less than a drop on average: one, as likely as its share */
                SplashRng rr;
                splash_rng_seed(&rr, q->seed, 0x0D20u, 0, 0);
                if (splash_rng(&rr) >= nd) continue;
                nn = 1;
            }
            spr_seen(j, q, dv, sv);
            sx = sv[0] * j->rt[0] + sv[1] * j->rt[1] + sv[2] * j->rt[2];
            sy = sv[0] * j->up[0] + sv[1] * j->up[1] + sv[2] * j->up[2];
            hx = 1.5f * sd + 0.5f * fabsf(sx) + q->d;
            hy = 1.5f * sd + 0.5f * fabsf(sy) + q->d;
            if (r < 0.3f || !sphere_seen(f, q->p, hx + hy)) continue;
            /* the quad's middle at the streak's: the drops drawn from their place back along the streak */
            for (k = 0; k < 3; k++) c[k] = q->p[k] - 0.5f * sv[k];
            splash_light(f, q->p, r, light);
            nrm[0] = q->age;
            nrm[1] = (float)(8 * 64 + nn) + (float)(s8 & 1023u) * (1.0f / 1024.0f) * 0.999f;
            nrm[2] = q->d;
            uv1[0] = sx;
            uv1[1] = sy;
            uv2[0] = hx;
            uv2[1] = hy;
            uv3[0] = sd;
            n = spr_quad(out, n, cap, c, j->rt, j->up, hx, hy, nrm, uv1, uv2, uv3, light, 1.0f);
            ln->drops++;
        } else {
            /* a mist: a Gaussian cloud of the drops, its column's optical depth through its middle area / (pi s2) (their
               extinction twice their cross-sections); where a drop covers a fifth of a pixel or more, its drops drawn
               as a field of streaks of that density (shape 10), else the even cloud (shape 9) */
            float tau = q->area / (3.14159265f * q->s2), hx = 2.5f * sd, fade, dp = q->d * f->fpx / fmaxf(r, 0.1f);
            if (tau < 2.0e-4f) continue;
            /* the eye within it: its quad would fill the view (faded as the eye comes in) */
            fade = smoothf(1.0f * sd, 2.5f * sd, r);
            if (!(fade > 0.0f)) continue;
            /* the drops a pixel holds about the cloud's middle: told apart where they are few (a twentieth or less),
               on a cloud drawn by every parcel (below); all three by the sizes on the screen (until 27 November 2026
               also within 40 m of the eye: a zoomed camera saw as a mist the drops the driver saw) */
            if (dp >= 0.2f && hx * f->fpx / r <= j->mist_px && nd / (6.2831853f * q->s2) * (r / f->fpx) * (r / f->fpx) <= 0.05f) {
                float sv[3], sx, sy;
                spr_seen(j, q, dv, sv);
                sx = sv[0] * j->rt[0] + sv[1] * j->rt[1] + sv[2] * j->rt[2];
                sy = sv[0] * j->up[0] + sv[1] * j->up[1] + sv[2] * j->up[2];
                hx += 0.5f * sqrtf(sx * sx + sy * sy);
                if (!sphere_seen(f, q->p, hx)) continue;
                spr_mist_light(f, q->p, r, light);
                nrm[0] = q->age;
                nrm[1] = (float)(10 * 64) + (float)(s8 & 1023u) * (1.0f / 1024.0f) * 0.999f;
                nrm[2] = q->d;
                uv1[0] = sx;
                uv1[1] = sy;
                uv2[0] = hx;
                uv2[1] = sd;
                uv3[0] = nd;
                n = spr_quad(out, n, cap, q->p, j->rt, j->up, hx, hx, nrm, uv1, uv2, uv3, light, fade);
                ln->drops++;
                continue;
            }
            {
                /* its picture: the cloud stretched along the car's path by the wake's shear (s2x, its heading on the
                   screen hs) and spread along its way on the screen over the eye's exposure (a uniform motion's
                   variance, the way's square over 12: a cloud passing a still camera blurred as its drops are
                   streaked, sharp to a camera panning after it); the quad along the two axes of that covariance, its
                   optical depth through the middle the drops' over the area it now covers */
                float sv[3], sx, sy, hs[2], ca, cb, cc, m, dd, l1, l2, th, c1, s1, rt2[3], up2[3], h1, h2, sd3;
                spr_seen(j, q, dv, sv);
                sx = sv[0] * j->rt[0] + sv[1] * j->rt[1] + sv[2] * j->rt[2];
                sy = sv[0] * j->up[0] + sv[1] * j->up[1] + sv[2] * j->up[2];
                hs[0] = q->dx * j->rt[0] + q->dz * j->rt[2];
                hs[1] = q->dx * j->up[0] + q->dz * j->up[2];
                ca = q->s2 + q->s2x * hs[0] * hs[0] + sx * sx * (1.0f / 12.0f);
                cb = q->s2x * hs[0] * hs[1] + sx * sy * (1.0f / 12.0f);
                cc = q->s2 + q->s2x * hs[1] * hs[1] + sy * sy * (1.0f / 12.0f);
                m = 0.5f * (ca + cc);
                dd = sqrtf(0.25f * (ca - cc) * (ca - cc) + cb * cb);
                l1 = m + dd;
                l2 = fmaxf(m - dd, 1e-8f);
                th = 0.5f * atan2f(2.0f * cb, ca - cc);
                c1 = cosf(th);
                s1 = sinf(th);
                for (k = 0; k < 3; k++) {
                    rt2[k] = c1 * j->rt[k] + s1 * j->up[k];
                    up2[k] = c1 * j->up[k] - s1 * j->rt[k];
                }
                h1 = 2.5f * sqrtf(l1);
                h2 = 2.5f * sqrtf(l2);
                tau = q->area / (3.14159265f * sqrtf(l1 * l2));
                /* the eye within it, by its longest axis */
                sd3 = sqrtf(q->s2 + q->s2x);
                fade = smoothf(1.0f * sd3, 2.5f * sd3, r);
                if (!(fade > 0.0f) || !sphere_seen(f, q->p, h1)) continue;
                /* a cloud wider on the screen than SPR_MIST_SH of its height: drawn by one parcel in k of them (k its
                   area over that one's; which ones by their seeds, the same from frame to frame), its optical depth k
                   times: the near clouds overlap by the hundred, their mean kept for a k-th of the pixels' work (a
                   share of the screen, whatever its pixels: until 27 November 2026, 80 pixels, so that a larger screen
                   thinned more). A parcel whose draw x lies near the share kept fades in and out over a quarter of it
                   (its weight (keep - x) / (keep / 4) + 1/2 between 0 and 1, whose mean over x is still the share):
                   until 27 November 2026 a cloud came and went at once as its size crossed its draw, the near mist
                   flickering by whole clouds. */
                {
                    float rp = sqrtf(h1 * h2) * f->fpx / r, keep = j->mist_px / fmaxf(rp, 1.0f);
                    keep *= keep;
                    if (keep < 1.0f) {
                        float x = (float)(sp_mix(q->seed ^ 0x6B3Fu) >> 8) * (1.0f / 16777216.0f), wk = (keep - x) / (0.25f * keep) + 0.5f;
                        if (!(wk > 0.0f)) continue;
                        tau *= (wk < 1.0f ? wk : 1.0f) / keep;
                    }
                }
                spr_mist_light(f, q->p, r, light);
                nrm[0] = q->age;
                nrm[1] = (float)(9 * 64) + (float)(s8 & 1023u) * (1.0f / 1024.0f) * 0.999f;
                nrm[2] = tau;
                uv1[0] = 2.5f;
                uv1[1] = q->age;
                uv2[0] = h1;
                uv2[1] = h2;
                n = spr_quad(out, n, cap, q->p, rt2, up2, h1, h2, nrm, uv1, uv2, uv3, light, fade);
            }
        }
    }
    ln->n = n;
}

/* The game's wetness under a wheel at (x, z) of car c (spec_meteo 4.3, its lateral table from the AIW's nearest
   waypoint, as particles_car_wetness reads it for the game's spray): kept on the car's own waypoint, searched about
   its last one. */
static float spr_game_wet(int ci, float x, float z) {
    float on = weather_wet_on(), off = weather_wet_off(), bd = 1e30f;
    int n = track_line_count(), best = g_sp.car[ci].wp, i, k;
    TrackPoint p;
    if (on == off || n <= 0) return on;
    if (best < 0 || best >= n) {
        for (i = 0; i < n; i++) {
            float ex, ez, d;
            if (!track_line(i, &p)) continue;
            ex = p.x - g_sp.car[ci].pos[0];
            ez = p.z - g_sp.car[ci].pos[2];
            d = ex * ex + ez * ez;
            if (d < bd) bd = d, best = i;
        }
    } else {
        int cur = best;
        for (k = 0; k < 2; k++) {
            int w = cur, steps;
            for (steps = 0; steps < 12 && w >= 0 && w < n; steps++) {
                float ex, ez, d;
                if (!track_line(w, &p)) break;
                ex = p.x - g_sp.car[ci].pos[0];
                ez = p.z - g_sp.car[ci].pos[2];
                d = ex * ex + ez * ez;
                if (d < bd) bd = d, best = w;
                w = k ? p.prev : p.next;
            }
        }
        if (bd > 400.0f) best = -1;
    }
    g_sp.car[ci].wp = best;
    if (best < 0 || !track_line(best, &p)) return off;
    return weather_wet_at((x - (p.x - p.px * p.dry)) * p.px + (z - (p.z - p.pz * p.dry)) * p.pz - p.wet);
}

/* The parcels each wheel of each car throws this frame (the drawing thread). The throw's rate keeps the pool about
   four fifths full (its parcels' mean life); a wheel takes its share of it by the light its drops give (their
   cross-sections a second) and by its car's size on the screen (its nearness to the eye as the reference lens shows it:
   a zoomed camera's far car is near) and its spray's place in the view (a fifth outside it: its drops ready when the
   view turns to it), each parcel carrying its share of that light. Until 27 November 2026 the nearness was the
   distance's alone: a camera far from the field, zoomed or not, shared the pool evenly among its cars, each one's
   spray drawn by fewer, heavier parcels, paler and coarser than the driver saw it. A parcel is thrown at a moment of
   the frame, at the wheel's place then (its contact between its last frame's and this one's), and flies the part of
   the frame since. */
static void spr_throw(const SpFrame *f, float dt) {
    const float *eye = f->in->eye;
    float rate[GAME_SLOTS + 2][4], wsum = 0.0f, share[GAME_SLOTS + 2][4], water[GAME_SLOTS + 2][4][2], dsz[GAME_SLOTS + 2][2];
    float budget, zr = SPR_ZOOM_REF / f->zoom;
    int ci, w;
    memset(rate, 0, sizeof(rate));
    for (ci = 0; ci < g_sp.ncar; ci++) {
        float *cv = g_sp.car[ci].vel, spd = sqrtf(cv[0] * cv[0] + cv[1] * cv[1] + cv[2] * cv[2]), fw[3], vr, dist, near, d32, da;
        const float *R = g_sp.car[ci].rot;
        int seen;
        if (!g_sp.car[ci].wheels) continue;
        for (w = 0; w < 3; w++) fw[w] = -R[6 + w];
        vr = fabsf(cv[0] * fw[0] + cv[1] * fw[1] + cv[2] * fw[2]);
        spr_sizes(vr, &da, &d32);
        dsz[ci][0] = da;
        dsz[ci][1] = d32;
        if (spd < 3.0f) continue;
        {
            float ex = g_sp.car[ci].pos[0] - eye[0], ey = g_sp.car[ci].pos[1] - eye[1], ez = g_sp.car[ci].pos[2] - eye[2], tc[3];
            dist = sqrtf(ex * ex + ey * ey + ez * ez) * zr;
            /* its spray in the view: the trail's middle half a second behind it, as far about as it goes in 0.6 s
               and 3 m */
            for (w = 0; w < 3; w++) tc[w] = g_sp.car[ci].pos[w] - 0.5f * cv[w];
            seen = sphere_seen(f, tc, 3.0f + 0.6f * spd);
        }
        if (dist > 300.0f) continue;
        near = (seen ? 1.0f : 0.2f) / (1.0f + (dist / 40.0f) * (dist / 40.0f));
        for (w = 0; w < 4; w++) {
            const float *wh = g_sp.car[ci].wheel[w];
            float cx, cy, cz, b = g_sp.car[ci].width[w] > 0.05f ? g_sp.car[ci].width[w] : 0.25f, wet, pond, open = 1.0f, a;
            int k;
            float c[3];
            for (k = 0; k < 3; k++) c[k] = g_sp.car[ci].pos[k] + wh[0] * R[k] + (wh[1] - wh[3]) * R[3 + k] + wh[2] * R[6 + k];
            cx = c[0], cy = c[1], cz = c[2];
            /* the water under the wheel now: ~Dry Line's cell (the game's w_off off the map), else the game's wetness
               at the wheel; the standing water over the texture */
            if (water_surface_present()) {
                wet = water_surface_wet(cx, cz);
                if (wet < 0.0f) wet = weather_wet_off();
            } else {
                wet = spr_game_wet(ci, cx, cz);
            }
            pond = water_depth(cx, cz) - WATER_MTD_MM;
            if (pond < 0.0f) pond = 0.0f;
            /* ~Rain Shelter: the ground under a roof is dry to the eye */
            if (f->shelter) open = water_open(cx, cy + 0.05f, cz);
            water[ci][w][0] = RHO_W * b * spd * SPR_TEX_SHARE * wet * WATER_MTD_MM * 1.0e-3f * open;
            water[ci][w][1] = RHO_W * b * spd * pond * 1.0e-3f * open;
            /* their light a second: the cross-sections of a mass m of drops, 1.5 m / (rho D32) */
            a = (water[ci][w][0] + water[ci][w][1]) * 1.5f / (RHO_W * d32);
            rate[ci][w] = a;
            share[ci][w] = a > 0.0f ? a * near : 0.0f;
            wsum += share[ci][w];
        }
    }
    if (g_spr.life < 0.2f) g_spr.life = 0.2f;
    budget = 0.8f * (float)g_spr.cap / g_spr.life * dt;
    for (ci = 0; ci < g_sp.ncar; ci++) {
        const float *R = g_sp.car[ci].rot, *cv = g_sp.car[ci].vel;
        float fw[3], up[3], sd[3], hd[2], len, spd, vr, sc, hc;
        int k, have = g_sp.car[ci].have_contact;
        if (!g_sp.car[ci].wheels) continue;
        if (have) {
            /* a car moved farther than it could roll in the frame (put back on the track, in its garage): no path
               between its two places */
            float ex = g_sp.car[ci].pos[0] - g_sp.car[ci].last[0], ez = g_sp.car[ci].pos[2] - g_sp.car[ci].last[2];
            float lim = sqrtf(cv[0] * cv[0] + cv[1] * cv[1] + cv[2] * cv[2]) * dt * 3.0f + 1.0f;
            if (ex * ex + ez * ez > lim * lim) have = 0;
        }
        for (k = 0; k < 3; k++) {
            fw[k] = -R[6 + k];
            up[k] = R[3 + k];
            sd[k] = R[k];
        }
        len = sqrtf(fw[0] * fw[0] + fw[2] * fw[2]);
        hd[0] = len > 1e-3f ? fw[0] / len : 1.0f;
        hd[1] = len > 1e-3f ? fw[2] / len : 0.0f;
        spd = sqrtf(cv[0] * cv[0] + cv[1] * cv[1] + cv[2] * cv[2]);
        vr = fabsf(cv[0] * fw[0] + cv[1] * fw[1] + cv[2] * fw[2]);
        /* the wake's scale: the model's width and height (a car of 1.8 m by 1.2 m without its box) */
        {
            float wd = g_sp.car[ci].hi[0] - g_sp.car[ci].lo[0], ht = g_sp.car[ci].hi[1] - g_sp.car[ci].lo[1];
            if (!(wd > 0.5f && wd < 6.0f)) wd = 1.8f;
            if (!(ht > 0.4f && ht < 5.0f)) ht = 1.2f;
            sc = sqrtf(wd * ht);
            hc = ht;
        }
        for (w = 0; w < 4; w++) {
            const float *wh = g_sp.car[ci].wheel[w];
            float c[3], c0[3], cnt, b = g_sp.car[ci].width[w] > 0.05f ? g_sp.car[ci].width[w] : 0.25f, rad = wh[3];
            float tot = water[ci][w][0] + water[ci][w][1], pw;
            int m, nthrow;
            for (k = 0; k < 3; k++) c[k] = g_sp.car[ci].pos[k] + wh[0] * R[k] + (wh[1] - wh[3]) * R[3 + k] + wh[2] * R[6 + k];
            for (k = 0; k < 3; k++) c0[k] = have ? g_sp.car[ci].contact[w][k] : c[k];
            memcpy(g_sp.car[ci].contact[w], c, sizeof(c));
            if (!(rate[ci][w] > 0.0f) || !(wsum > 0.0f) || spd < 3.0f) {
                g_sp.car[ci].owe[w] = 0.0f;
                g_sp.car[ci].owe_area[w] = 0.0f;
                continue;
            }
            cnt = budget * share[ci][w] / wsum;
            if (cnt > 400.0f) cnt = 400.0f;
            g_sp.car[ci].owe[w] += cnt;
            /* the frame's water goes with the next parcels thrown: a wheel's share of less than a parcel a frame (a far
               car, a high frame rate, a replay in slow motion) throws its water in fewer, heavier parcels. Until 27
               November 2026 a frame without a parcel lost its water: the spray thinned as the frames came faster (a
               replay at x1/8 drew less than half of it, a far car's less than its share) */
            g_sp.car[ci].owe_area[w] += rate[ci][w] * dt;
            nthrow = (int)g_sp.car[ci].owe[w];
            g_sp.car[ci].owe[w] -= (float)nthrow;
            if (nthrow <= 0) continue;
            pw = water[ci][w][1] / tot;
            for (m = 0; m < nthrow && g_spr.n < g_spr.cap; m++) {
                SprDrop *q = &g_spr.d[g_spr.n];
                SplashRng r;
                float s, p0[3], vel[3], um[3], sig, tl, rel, dmax, z, area_one;
                int kind;
                splash_rng_seed(&r, (uint32_t)(g_sp.car[ci].id + 7), (uint32_t)w, g_spr.frame, (uint32_t)m);
                memset(q, 0, sizeof(*q));
                q->seed = sp_mix((uint32_t)(g_sp.car[ci].id * 4 + w) * 0x9E3779B1u ^ g_spr.frame * 0x85EBCA77u ^ (uint32_t)m);
                s = ((float)m + splash_rng(&r)) / (float)nthrow; /* how long ago in the frame it was thrown (share) */
                for (k = 0; k < 3; k++) p0[k] = c[k] + (c0[k] - c[k]) * s;
                kind = splash_rng(&r) < pw ? (splash_rng(&r) < 0.8f ? 1 : 2) : 0;
                if (kind == 0) {
                    /* the tread's water: off the tyre at the angle th from the contact's rear, at its peripheral speed
                       (most of it low: the contact's sheet), spread the more the smaller the drop */
                    float th = 0.12f + 1.25f * splash_rng(&r) * splash_rng(&r), lat = (splash_rng(&r) - 0.5f) * b;
                    float sp = 1.0f + 0.15f * spr_normal(&r), lv = 0.12f * vr * spr_normal(&r);
                    for (k = 0; k < 3; k++) {
                        p0[k] += rad * (1.0f - cosf(th)) * up[k] - rad * sinf(th) * fw[k] + lat * sd[k];
                        vel[k] = cv[k] + vr * sp * (sinf(th) * up[k] - cosf(th) * fw[k]) + lv * sd[k];
                    }
                    q->s2 = 0.25f * b * b;
                } else if (kind == 1) {
                    /* a side wave: out of either side of the tyre, along with it, low */
                    float sg = splash_rng(&r) < 0.5f ? -1.0f : 1.0f, a1 = splash_rng(&r), a2 = splash_rng(&r);
                    for (k = 0; k < 3; k++) {
                        p0[k] += 0.5f * b * sg * sd[k] + 0.02f * up[k];
                        vel[k] = cv[k] * (0.6f + 0.3f * a1) + spd * ((0.2f + 0.3f * a2) * sg * sd[k] + (0.15f + 0.25f * a1) * up[k]);
                    }
                    q->s2 = 0.01f;
                } else {
                    /* the bow wave: ahead of the tyre, pushed on */
                    float a1 = splash_rng(&r), lv = 0.2f * spr_normal(&r);
                    for (k = 0; k < 3; k++) {
                        p0[k] += 0.3f * rad * fw[k] + 0.02f * up[k];
                        vel[k] = cv[k] * (1.0f + 0.2f * a1) + spd * ((0.1f + 0.15f * a1) * up[k] + lv * sd[k]);
                    }
                    q->s2 = 0.01f;
                }
                memcpy(q->p, p0, sizeof(q->p));
                memcpy(q->v, vel, sizeof(q->v));
                q->ax = g_sp.car[ci].pos[0] - (g_sp.car[ci].pos[0] - g_sp.car[ci].last[0]) * (have ? s : 0.0f);
                q->az = g_sp.car[ci].pos[2] - (g_sp.car[ci].pos[2] - g_sp.car[ci].last[2]) * (have ? s : 0.0f);
                q->dx = hd[0];
                q->dz = hd[1];
                q->vc = spd;
                q->sc = sc;
                q->hc = hc;
                /* the ground: the contact's height carried to the wake's point along the car's up (its slopes) */
                q->gx = fabsf(up[1]) > 0.3f ? -up[0] / up[1] : 0.0f;
                q->gz = fabsf(up[1]) > 0.3f ? -up[2] / up[1] : 0.0f;
                q->g0 = c[1] - q->gx * (c[0] - q->ax) - q->gz * (c[2] - q->az) - 0.02f;
                /* its size: the log-normal law by area, the largest the air lets fly at its speed through it */
                z = spr_normal(&r);
                q->d = dsz[ci][0] * expf(SPR_LNSG * z);
                spr_wake(q, 0.0f, um, &sig, &tl, 0);
                rel = sqrtf((vel[0] - um[0]) * (vel[0] - um[0]) + vel[1] * vel[1] + (vel[2] - um[2]) * (vel[2] - um[2]));
                dmax = SPR_WE_CRIT * SIGMA_W / (RHO_A * fmaxf(rel * rel, 1.0f));
                if (q->d > dmax) q->d = dmax;
                if (q->d < 1.0e-5f) q->d = 1.0e-5f;
                if (q->d > 8.0e-3f) q->d = 8.0e-3f;
                /* its share of the wheel's light since its last parcel */
                area_one = g_sp.car[ci].owe_area[w] / (float)nthrow;
                q->area = area_one;
                q->age = 0.0f;
                /* it flies the part of the frame since its throw (until 27 November 2026 the rest of the frame: a parcel
                   thrown at the frame's start stood where it was thrown, one thrown at its end flew a whole frame ahead
                   of the wheel; at 60 frames a second a few decimetres, a replay in fast motion metres) */
                q->fresh = s * dt;
                g_spr.n++;
                g_spr.thrown++;
            }
            g_sp.car[ci].owe_area[w] = 0.0f;
        }
        memcpy(g_sp.car[ci].last, g_sp.car[ci].pos, sizeof(g_sp.car[ci].last));
        g_sp.car[ci].have_contact = 1;
    }
}

/* ~Spray Drops' frame: the parcels thrown, flown and drawn (after the splashes). */
static void spray_drops(const SpFrame *f) {
    const SplashIn *in = f->in;
    const float *V = in->view;
    SprJob job;
    GfxSkyParams sp;
    GfxLayout l;
    double dtd;
    uint64_t t0 = prof_now();
    int i, n = 0, lanes;
    if (!g_spr.tried) {
        g_spr.tried = 1;
        g_spr.cap = (int)port_value(PORT_SPRAY_DROPS);
#if defined(__ANDROID__)
        /* Mobile perf: large spray-drop caps are too expensive on GLES2. */
        if (g_spr.cap > 1400) g_spr.cap = 1400;
#endif
        if (g_spr.cap > SPR_CAP_MAX) g_spr.cap = SPR_CAP_MAX;
        if (g_spr.cap < 64) g_spr.cap = 64;
        g_spr.d = calloc((size_t)g_spr.cap, sizeof(SprDrop));
        g_spr.v = calloc((size_t)g_spr.cap * 60, sizeof(float));
        g_spr.idx = calloc((size_t)g_spr.cap * 6, sizeof(uint16_t));
        g_spr.buf = gfx_buf_new();
        g_spr.ok = g_spr.d && g_spr.v && g_spr.idx && g_spr.buf ? 1 : -1;
        g_spr.life = 1.5f;
        if (g_spr.ok > 0)
            for (i = 0; i < g_spr.cap; i++) {
                uint16_t b = (uint16_t)(i * 4), *t = g_spr.idx + i * 6;
                t[0] = b, t[1] = (uint16_t)(b + 1), t[2] = (uint16_t)(b + 2), t[3] = b, t[4] = (uint16_t)(b + 2), t[5] = (uint16_t)(b + 3);
            }
        {
            char line[160];
            snprintf(line, sizeof(line), g_spr.ok > 0 ? "sky: the spray's drops ready (~Spray Drops %d)" : "sky: no spray's drops on this machine (%d)", g_spr.cap);
            glview_log(line);
        }
    }
    if (g_spr.ok <= 0) return;
    /* the frame's time on the sky's clock: a cut back (a replay's seek) or a long jump forgets the parcels */
    dtd = g_spr.have_clock ? in->clock - g_spr.clock : 0.0;
    if (dtd < 0.0 || dtd > 0.5) {
        g_spr.n = 0;
        for (i = 0; i < g_sp.ncar; i++) {
            g_sp.car[i].have_contact = 0;
            memset(g_sp.car[i].owe_area, 0, sizeof(g_sp.car[i].owe_area));
        }
        dtd = 0.0;
    }
    g_spr.clock = in->clock;
    g_spr.have_clock = 1;
    if (dtd > 0.0) {
        g_spr.frame++;
        spr_throw(f, (float)dtd);
    }
    /* the lanes: each a fixed share of the pool (the same parcels whatever the threads) */
    memset(&job, 0, sizeof(job));
    job.f = f;
    job.dt = (float)dtd;
    job.wind[0] = f->drift[0];
    job.wind[1] = f->drift[1];
    job.rt[0] = V[0], job.rt[1] = V[4], job.rt[2] = V[8];
    job.up[0] = V[1], job.up[1] = V[5], job.up[2] = V[9];
    sky_camera_velocity(job.cam_v);
    sky_camera_turn(job.cam_w);
    job.zr = SPR_ZOOM_REF / f->zoom;
    job.mist_px = SPR_MIST_SH * f->sh;
    lanes = g_sp.lanes > 0 ? g_sp.lanes : 1;
    if (lanes > SP_LANES) lanes = SP_LANES;
    job.lanes = lanes;
    for (i = 0; i < lanes; i++) {
        g_spr.lane[i].lo = (int)((long long)g_spr.n * i / lanes);
        g_spr.lane[i].hi = (int)((long long)g_spr.n * (i + 1) / lanes);
        g_spr.lane[i].n = 0;
    }
    if (g_sp.jobs && lanes > 1) jobs_run(g_sp.jobs, spr_lane, &job, lanes);
    else
        for (i = 0; i < lanes; i++) spr_lane(&job, i);
    /* the quads together, the ended parcels taken out (their mean life kept) */
    for (i = 0; i < lanes; i++) {
        SprLane *ln = &g_spr.lane[i];
        if (ln->n > 0 && ln->lo != n) memmove(g_spr.v + (size_t)n * 60, g_spr.v + (size_t)ln->lo * 60, (size_t)ln->n * 60 * sizeof(float));
        n += ln->n;
        g_spr.quads_drops += (unsigned)ln->drops;
    }
    for (i = 0; i < g_spr.n;) {
        if (g_spr.d[i].age < 0.0f) {
            g_spr.ended++;
            g_spr.life += (g_spr.d[i].fresh - g_spr.life) * 0.002f;
            g_spr.d[i] = g_spr.d[--g_spr.n];
        } else {
            i++;
        }
    }
    g_spr.alive += g_spr.n;
    g_spr.frames++;
    g_spr.quads += (unsigned)n;
    if (n > 0 && gfx_buf_data(g_spr.buf, GFX_VERTICES, (size_t)n * 4 * 60, g_spr.v, 1, "spray drops")) {
        memset(&sp, 0, sizeof(sp));
        sp.v[1][3] = (float)fmod(in->clock, 600.0);
        memset(&l, 0, sizeof(l));
        l.stride = 60;
        l.off[1] = 12;
        l.off[2] = 24;
        l.off[3] = 28;
        l.off[4] = 36;
        l.off[5] = 44;
        l.off[6] = 52;
        l.present = 0x7Fu;
        gfx_depth_test(1);
        gfx_depth_write(0);
        gfx_depth_func(GFX_LEQUAL);
        gfx_cull(0);
        gfx_blend(1);
        gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
        if (shader_sky_kind_bind(5, &sp, sky_noise_tex())) {
            shader_modelview(in->view);
            gfx_bind_vertices(g_spr.buf);
            shader_sky_arrays(&l);
            gfx_draw_indexed_client(g_spr.idx, n * 6);
            gfx_bind_vertices(0);
        }
        shader_unbind();
    }
    g_spr.us += prof_now() - t0;
}

/* ---- the draw ---- */

void splash_draw(const SplashIn *in) {
    float rain = weather_rain(), wet = weather_wet_on();
    SpFrame f;
    GfxSkyParams sp;
    GfxLayout l;
    gfx_mark("rain splashes", -1);
    uint64_t t0;
    int n = 0, i, k;
    if (!port_on(PORT_RAIN_SPLASHES) || g_sp.ok < 0) return;
    if (in->main_view) {
        g_sp.clock = in->clock;
        for (i = 0; i < g_sp.ncar; i++) {
            if (!g_sp.car[i].seen) {
                g_sp.car[i--] = g_sp.car[--g_sp.ncar];
                continue;
            }
            g_sp.car[i].seen = 0;
        }
    }
    /* ~Spray Drops: also while drops fly, or a cell of ~Dry Line's or the path's other side is wet */
    if (rain < 0.02f && wet < 0.05f &&
        !(port_value(PORT_SPRAY_DROPS) > 0.0f && (g_spr.n > 0 || water_surface_any() || weather_wet_off() >= 0.05f || water_any())))
        return;
    if (!g_sp.tried) {
        g_sp.tried = 1;
        {
            float _budget = port_value(PORT_RAIN_SPLASH_BUDGET);
#if defined(__ANDROID__)
            if (_budget > 750.0f) _budget = 750.0f;
#endif
            g_sp.cap = (int)_budget + SPRAY_CARS * (SPRAY_PUFFS + 8) + 64;
        }
        if (g_sp.cap * 4 > 65535) g_sp.cap = 65535 / 4;
        g_sp.v = calloc((size_t)g_sp.cap * 60, sizeof(float));
        g_sp.idx = calloc((size_t)g_sp.cap * 6, sizeof(uint16_t));
        g_sp.tc = calloc((size_t)TC_SIDE * TC_SIDE, sizeof(TCell));
        g_sp.pc = calloc((size_t)PC_SIDE * PC_SIDE, sizeof(PCell));
        g_sp.buf = gfx_buf_new();
        g_sp.ok = g_sp.v && g_sp.idx && g_sp.tc && g_sp.pc && g_sp.buf && shader_sky_kind_ready(5) && sky_noise_tex() ? 1 : -1;
        /* ~Rain Splash Workers: the pool the impacts are drawn on (-1: the machine's cores but one, 4 at most) */
        if (g_sp.ok > 0) {
            int w = (int)port_value(PORT_RAIN_SPLASH_WORKERS), l;
            if (w < 0) {
                w = thread_core_count() - 1;
                if (w > 4) w = 4;
            }
            if (w > SP_LANES - 1) w = SP_LANES - 1;
            if (w > 0) {
                g_sp.jobs = jobs_create("rfv_splash", w, THREAD_CORE_ANY, 256 * 1024);
                if (g_sp.jobs && jobs_workers(g_sp.jobs) == 0) {
                    jobs_free(g_sp.jobs);
                    g_sp.jobs = 0;
                }
            }
            g_sp.lanes = 1 + (g_sp.jobs ? jobs_workers(g_sp.jobs) : 0);
            g_sp.lane = calloc((size_t)g_sp.lanes, sizeof(SpLane));
            if (!g_sp.lane) g_sp.ok = -1;
            for (l = 0; l < g_sp.lanes && g_sp.ok > 0; l++) {
                g_sp.lane[l].v = calloc((size_t)g_sp.cap * 60, sizeof(float));
                if (!g_sp.lane[l].v) g_sp.ok = -1;
            }
        }
        if (g_sp.ok > 0) {
            for (i = 0; i < g_sp.cap; i++) {
                uint16_t b = (uint16_t)(i * 4), *t = g_sp.idx + i * 6;
                t[0] = b, t[1] = (uint16_t)(b + 1), t[2] = (uint16_t)(b + 2), t[3] = b, t[4] = (uint16_t)(b + 2), t[5] = (uint16_t)(b + 3);
            }
            tables_init();
            for (i = 0; i < PC_SIDE * PC_SIDE; i++) g_sp.pc[i].at = -1.0;
        }
        {
            char line[160];
            snprintf(line, sizeof(line), g_sp.ok > 0 ? "sky: the splashes and the spray ready (~Rain Splashes; %d lane(s), ~Rain Splash Workers %d)"
                                                     : "sky: no splashes on this machine (%d, %d)",
                     g_sp.lanes, (int)port_value(PORT_RAIN_SPLASH_WORKERS));
            glview_log(line);
        }
    }
    if (g_sp.ok <= 0) return;
    t0 = prof_now();
    memset(&f, 0, sizeof(f));
    f.in = in;
    f.rain = rain;
    f.shelter = port_on(PORT_RAIN_SHELTER) && water_roofs() > 0;
    f.has_water = water_any();
    /* the drops show the light about them (Garg and Nayar): the sky's, the horizon's light the wet look mirrors (the
       fog's colour, as track.c's programs take it), a share of the sun, the lightning */
    for (k = 0; k < 3; k++) f.base[k] = fmaxf(in->fog_color[k] * 0.85f, in->ambient[k] * 0.9f) + in->sun[k] * 0.25f + in->flash * 0.6f;
    /* the drops' horizontal velocity: a third of the clouds' wind (the rain's streaks') */
    f.drift[0] = 0.3f * in->wind[0];
    f.drift[1] = 0.3f * in->wind[1];
    /* ~Headlights In Rain: the lamps of the cars whose headlights are shown, their reach as the rain's (sky_rain_draw) */
    f.nl = port_on(PORT_HEADLIGHTS_IN_RAIN) ? lights_lamps(in->eye, f.lamps, GFX_LAMPS) : 0;
    for (k = 0; k < f.nl; k++)
        f.reach[k] = (f.lamps[k].head ? 55.0f : lights_beam_light() ? -2.1f : -14.0f) * (f.lamps[k].pair ? sqrtf(f.lamps[k].share) : 1.0f);
    frame_view(&f);
    if (in->main_view && rain >= 0.02f) {
        frame_rain(&f);
        /* the veil first: it lies on the ground, under the splashes */
        if (port_on(PORT_RAIN_SPLASH_VEIL)) veil_draw(&f);
        tc_check();
        n = splash_field(&f, in->clock);
#if defined(__ANDROID__)
        if (n > 24) n = 24;
#endif
        g_sp.s_bud_sum += f.s_bud;
        g_sp.dc_sum += f.dc;
    }
    {
        /* the spray: lit as before (the scene's light in its fog at 10 m) */
        float right[3], len, light[3], fg = 1.0f;
        const float *fog = in->fog;
        int mode = (int)lrintf(fog[3]);
        right[0] = in->view[0];
        right[1] = 0.0f;
        right[2] = in->view[8];
        len = sqrtf(right[0] * right[0] + right[2] * right[2]);
        if (len < 1e-4f) right[0] = 1.0f, right[2] = 0.0f, len = 1.0f;
        right[0] /= len;
        right[2] /= len;
        if (mode == 1) fg = fog[1] > fog[0] ? fminf(fmaxf((fog[1] - 10.0f) / (fog[1] - fog[0]), 0.0f), 1.0f) : 1.0f;
        else if (mode == 2) fg = expf(-fog[2] * 10.0f);
        else if (mode >= 3) fg = expf(-(fog[2] * 10.0f) * (fog[2] * 10.0f));
        for (k = 0; k < 3; k++) {
            float c = in->ambient[k] * 0.9f + in->sun[k] * 0.3f + in->flash * 0.5f, m = 0.5f + 0.5f * fg;
            light[k] = in->fog_color[k] + (c - in->fog_color[k]) * m;
        }
        if (port_value(PORT_SPRAY_DROPS) > 0.0f) spray_drops(&f);
        else if (in->main_view) n = spray_field(n, &f, right, light);
    }
    if (n <= 0) {
        g_sp.us += prof_now() - t0;
        return;
    }
    if (!gfx_buf_data(g_sp.buf, GFX_VERTICES, (size_t)n * 4 * 60, g_sp.v, 1, "splashes")) return;
    memset(&sp, 0, sizeof(sp));
    sp.v[1][3] = (float)fmod(in->clock, 600.0);
    memset(&l, 0, sizeof(l));
    l.stride = 60;
    l.off[1] = 12;
    l.off[2] = 24;
    l.off[3] = 28;
    l.off[4] = 36;
    l.off[5] = 44;
    l.off[6] = 52;
    l.present = 0x7Fu;
    gfx_depth_test(1);
    gfx_depth_write(0);
    gfx_depth_func(GFX_LEQUAL);
    gfx_cull(0);
    gfx_blend(1);
    gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
    if (shader_sky_kind_bind(5, &sp, sky_noise_tex())) {
        shader_modelview(in->view);
        gfx_bind_vertices(g_sp.buf);
        shader_sky_arrays(&l);
        gfx_draw_indexed_client(g_sp.idx, n * 6);
        gfx_bind_vertices(0);
    }
    shader_unbind();
    g_sp.us += prof_now() - t0;
    g_sp.frames++;
    g_sp.quads += (unsigned)n;
}

void splash_prof_part(char *out, size_t cap) {
    double fr = g_sp.frames ? (double)g_sp.frames : 1.0, sf = g_spr.frames ? (double)g_spr.frames : 1.0;
    int n = snprintf(out, cap,
                     "splashes and spray %s (%u frames, %.0f quads, %.0f impacts looked at, %.1f ground reads, %.3f ms a frame; least drop "
                     "%.2f mm, budget's slope %.3f mm/m, %d lane(s)); veil %s (%u frames, %.3f ms a frame)",
                     g_sp.ok > 0 ? "on" : "off", g_sp.frames, (double)g_sp.quads / fr, (double)g_sp.cand / fr, (double)g_sp.queries / fr,
                     (double)g_sp.us / 1000.0 / fr, (double)g_sp.dc_sum / fr, (double)g_sp.s_bud_sum / fr, g_sp.lanes, g_sp.veil_ok > 0 ? "on" : "off",
                     g_sp.veil_frames, g_sp.veil_frames ? (double)g_sp.veil_us / 1000.0 / (double)g_sp.veil_frames : 0.0);
    /* ~Spray Drops: the parcels in the air, thrown and ended a frame, the quads drawn (of them a few drops each), the
       processor's time, the parcels' mean life */
    if (g_spr.tried && n > 0 && (size_t)n < cap)
        snprintf(out + n, cap - (size_t)n, "; spray drops %s (%u frames, %.0f parcels, %.1f thrown and %.1f ended a frame, %.0f quads of which %.0f drops, %.3f ms a frame, life %.2f s)",
                 g_spr.ok > 0 ? "on" : "off", g_spr.frames, g_spr.alive / sf, (double)g_spr.thrown / sf, (double)g_spr.ended / sf,
                 (double)g_spr.quads / sf, (double)g_spr.quads_drops / sf, (double)g_spr.us / 1000.0 / sf, (double)g_spr.life);
    g_sp.us = g_sp.veil_us = 0;
    g_sp.frames = g_sp.quads = g_sp.veil_frames = g_sp.cand = g_sp.queries = 0;
    g_sp.s_bud_sum = g_sp.dc_sum = 0.0f;
    g_spr.us = 0;
    g_spr.frames = g_spr.quads = g_spr.quads_drops = g_spr.thrown = g_spr.ended = 0;
    g_spr.alive = 0.0;
}

/* ---- the programs' text (CG syntax, written once; the backends wrap it: sky.c sky_program_text) ---- */

/* Part 0's addition (functions, before every sky program's body): a droplet's streak's coverage of the pixel P, drawn
   at least half a pixel wide, its light kept (the droplet's own area over the area drawn: a streak in the exposure
   spreads the droplet, as a camera's or the eye's does); an ellipse's outline; a droplet's
   place under gravity and Stokes' drag (time tau); the quad's place of a point of the splash (x across, y up, z toward
   the eye; the quad's base W toward the eye, seen at the elevation st, ct); the seed's hashes; Stokes' time of a
   droplet of diameter d at the speed u with Schiller and Naumann's correction; a hash of a cell (Hoskins' without
   sine: exact for the large cells' numbers). */
static const char k_funcs[] =
    "float sp_seg(float2 P, float2 a, float2 b, float rr, float px) {\n"
    " float2 ab = b - a;\n"
    " float L = length(ab);\n"
    " float h = L > 1e-7 ? saturate(dot(P - a, ab) / (L * L)) : 0.0;\n"
    " float d = length(P - a - ab * h);\n"
    " float R = max(rr, 0.5 * px);\n"
    " return (1.0 - smoothstep(R - 0.5 * px, R + 0.5 * px, d)) * (3.14159 * rr * rr) / (R * (3.14159 * R + 2.0 * L));\n"
    "}\n"
    "float sp_ring(float2 P, float2 c, float ax, float by, float wd, float px) {\n"
    " float2 s = float2(max(ax, 1e-6), max(by, 1e-6));\n"
    " float2 q = (P - c) / s;\n"
    " float e = max(length(q), 1e-6);\n"
    " float g = length(q / s) / e;\n"
    " float d = abs(e - 1.0) / max(g, 1e-6);\n"
    " float R = max(wd * 0.5, 0.5 * px);\n"
    " return (1.0 - smoothstep(R - 0.5 * px, R + 0.5 * px, d)) * (wd * 0.5 / R);\n"
    "}\n"
    "float3 sp_ball(float3 p0, float3 u, float s, float tau) {\n"
    " float e = 1.0 - exp(-s / tau);\n"
    " float3 p = p0 + u * (tau * e);\n"
    " p.y -= 9.81 * tau * (s - tau * e);\n"
    " return p;\n"
    "}\n"
    "float2 sp_proj(float3 p, float W, float st, float ct) { return float2(p.x, p.y * ct + (W - p.z) * st); }\n"
    "float sp_h(float s, float i) { return frac(sin(s * 91.3458 + i * 47.853) * 43758.5453); }\n"
    "float sp_tau(float d, float u) { return 998.0 * d * d / (18.0 * 1.81e-5 * (1.0 + 0.15 * pow(max(u * d / 1.5e-5, 0.0), 0.687))); }\n"
    "float sp_drop(float2 P, float t, float t0, float3 p0, float3 u, float d, float px, float W, float st, float ct) {\n"
    " float s = t - t0;\n"
    " if (s <= 0.0) return 0.0;\n"
    " float tau = sp_tau(d, length(u));\n"
    " float3 p1 = sp_ball(p0, u, s, tau);\n"
    " if (p1.y < 0.0) return 0.0;\n"
    " float3 pa = sp_ball(p0, u, max(s - SP_TEXP, 0.0), tau);\n"
    " return sp_seg(P, sp_proj(pa, W, st, ct), sp_proj(p1, W, st, ct), d * 0.5, px);\n"
    "}\n"
    "float sp_hash2(float2 p) {\n"
    " float3 p3 = frac(float3(p.x, p.y, p.x) * 0.1031);\n"
    " p3 += dot(p3, float3(p3.y, p3.z, p3.x) + 33.33);\n"
    " return frac((p3.x + p3.y) * p3.z);\n"
    "}\n";

/* The splashes and the spray (GfxProgFeat.sky 5). vE: the quad's corner (0..1, y up) and the time since the impact (s);
   vK: the code (shape x 64 + the rim's droplets + the seed), the drop's diameter (m), the droplets' launch speed (m/s)
   and angle from the vertical (rad); vQ: the quad's half width and height (m), the sine of the eye's elevation, the
   droplets' drift across (m/s); vC: the light (its square x 8) and the opacity. The splash is drawn as the eye sees it
   from its elevation: its crown (the rim's ellipse beaded by its fingers and leaning downwind; the sheet, a water film
   seen through, mirroring the light about it by Schlick's Fresnel of water at the angle the eye meets it, front and
   back: nearly clear across its middle, bright at its silhouette; its flare drawn per splash; spread over its growth in
   the eye's exposure), the rim's droplets (the
   fingers' tips while the sheet holds, then each its own flight, spread by the seed: azimuth, speed, angle, size), the
   puddle's jet and the drop it pinches off; each element's coverage of the pixel added as transparencies combine. A
   rough asphalt's prompt splash is not drawn: its droplets (a twentieth of a millimetre at metres a second) give less
   than a thousandth of a pixel's light. Shapes 6 and 7: the cars' wheel bursts and spray puffs (the first version's);
   8 to 10 (~Spray Drops): a parcel of a few drops, a parcel of mist, a parcel of mist near the eye drawn as its drops'
   streaks (spr_lane gives their numbers). */
static const char k_splash[] =
    " float code = vK.x;\n"
    " float shp = floor(code / 64.0 + 1e-4);\n"
    " float N = floor(code - shp * 64.0 + 1e-4);\n"
    " float seed = code - shp * 64.0 - N;\n"
    " float3 lit = vC.rgb * vC.rgb * 8.0;\n"
    " float a = 0.0;\n"
    " if (shp < 5.5) {\n"
    "  float W = vQ.x;\n"
    "  float st = vQ.z;\n"
    "  float ct = sqrt(max(1.0 - st * st, 0.0));\n"
    "  float2 P = float2((vE.x * 2.0 - 1.0) * W, vE.y * vQ.y);\n"
    "  float px = max(fwidth(P.x), 1e-6);\n"
    "  float t = vE.z;\n"
    "  float D = vK.y;\n"
    "  float ue = vK.z;\n"
    "  float psi = vK.w;\n"
    "  float dr = vQ.w;\n"
    "  float V = max(9.65 - 10.3 * exp(-600.0 * D), 0.1);\n"
    "  float tsig = sqrt(998.0 * D * D * D / 0.0728);\n"
    "  float fl = (shp < 0.5 ? 0.5 : (shp < 1.5 ? 0.65 : 0.25)) * (0.75 + 0.5 * sp_h(seed, 201.0));\n"
    "  float tc = min(t, tsig);\n"
    "  float hc = max(ue * cos(fl) * tc - 4.905 * tc * tc, 0.0);\n"
    "  float rb = sqrt(V * tc * D);\n"
    "  float rr = rb + hc * tan(fl);\n"
    /* the crown: shapes 0 to 2, until its breakup and half as long again */
    "  if (shp < 2.5 && t < 1.5 * tsig) {\n"
    "   float fade = 1.0 - saturate((t - tsig) / (0.5 * tsig));\n"
    /* the crown over the eye's exposure: drawn at its middle, its rim and walls as wide as it grew in it (their light
       spread as much) */
    "   float te = min(max(t - SP_TEXP, 0.0), tsig);\n"
    "   float h0 = max(ue * cos(fl) * te - 4.905 * te * te, 0.0);\n"
    "   float rb0 = sqrt(V * te * D);\n"
    "   float r0 = rb0 + h0 * tan(fl);\n"
    "   float blur = max(abs(rr - r0), abs(hc - h0) * ct);\n"
    "   float hcm = 0.5 * (hc + h0);\n"
    "   float rbm = 0.5 * (rb + rb0);\n"
    "   float rrm = 0.5 * (rr + r0);\n"
    /* the oblique drop's crown leans: its rim higher downwind (the drift across the quad over the launch speed) */
    "   float tilt = clamp(dr / max(ue, 0.05), -0.6, 0.6);\n"
    "   float yb = W * st;\n"
    "   float yr = hcm * ct + W * st + tilt * hcm * ct * clamp(P.x / max(rrm, 1e-6), -1.0, 1.0);\n"
    "   float wall = 0.15 * D;\n"
    "   float keep = wall / (wall + blur);\n"
    /* the rim beaded by its fingers (their count from the Weber number, the droplets' own law): a thread of water that
       shows the light about it as the droplets do (0.8); the sheet's silhouette (seen at grazing incidence, where
       Schlick's Fresnel of water passes a half), its face nearly clear */
    "   float2 qr = (P - float2(0.0, yr)) / float2(max(rrm, 1e-6), max(rrm * st, 1e-6));\n"
    "   float nf0 = clamp(floor(0.4 * sqrt(998.0 * V * V * D / 0.0728) * (0.8 + 0.4 * sp_h(seed, 203.0))), 5.0, 24.0);\n"
    "   float bead = 0.5 + 0.5 * cos(nf0 * atan2(qr.y, qr.x) + 6.2831853 * sp_h(seed, 205.0));\n"
    "   float cv = sp_ring(P, float2(0.0, yr), rrm, rrm * st, wall * (0.7 + 0.8 * bead) + blur, px) * 0.8 * (0.4 + 0.6 * bead) * keep;\n"
    "   cv += sp_seg(P, float2(-rbm, yb), float2(-rrm, yr), 0.25 * wall + 0.5 * blur, px) * 0.5 * keep * (1.0 - cv);\n"
    "   cv += sp_seg(P, float2(rbm, yb), float2(rrm, yr), 0.25 * wall + 0.5 * blur, px) * 0.5 * keep * (1.0 - cv);\n"
    "   float k = saturate((P.y - yb) / max(yr - yb, 1e-6));\n"
    "   float xe = lerp(rbm, rrm, k);\n"
    "   float inside = (1.0 - smoothstep(xe - px, xe + px, abs(P.x))) * step(yb - rbm * st, P.y) * step(P.y, yr + rrm * st);\n"
    "   float uf = saturate(abs(P.x) / max(xe, 1e-6));\n"
    "   cv += inside * min(2.0 * (0.02 + 0.98 * pow(1.0 - sqrt(max(1.0 - uf * uf, 0.0)), 5.0)), 1.0) * keep * (1.0 - cv);\n"
    "   a += cv * fade * (1.0 - a);\n"
    "  }\n"
    /* the rim's droplets (the crown's fingers), the blades' (grass) or the mud's (loose ground): each its own flight
       under gravity and Stokes' drag (its time from the splash's mean droplet, as its size squared), drawn as its streak
       in the exposure */
    "  float ds = shp < 3.5 ? 0.18 : (shp < 4.5 ? 0.28 : 0.2);\n"
    "  float y0 = shp > 3.5 && shp < 4.5 ? 0.02 + 0.04 * sp_h(seed, 99.0) : hc;\n"
    "  float tau0 = sp_tau(D * ds, ue);\n"
    "  for (int i = 0; i < 24; i++) {\n"
    "   if (float(i) >= N) break;\n"
    "   float h1 = sp_h(seed, float(i));\n"
    "   float h2 = sp_h(seed, float(i) + 31.0);\n"
    "   float h3 = sp_h(seed, float(i) + 57.0);\n"
    "   float h4 = 0.6 + 0.8 * sp_h(seed, float(i) + 83.0);\n"
    "   float ph = shp > 3.5 ? 6.2831853 * h1 : 6.2831853 * ((float(i) + 0.5 + 0.45 * (h1 - 0.5)) / N + seed);\n"
    "   float u = ue * (0.75 + 0.5 * h2);\n"
    "   float ps = psi + 0.3 * (h3 - 0.5);\n"
    "   float d = D * ds * h4;\n"
    "   float3 dir = float3(cos(ph), 0.0, sin(ph));\n"
    "   float3 p0 = shp > 3.5 ? float3(0.0, y0, 0.0) : float3(dir.x * rr, hc, dir.z * rr);\n"
    "   float c = 0.0;\n"
    "   if (shp < 2.5 && t < tsig) {\n"
    "    float2 pt = sp_proj(p0, W, st, ct);\n"
    "    c = sp_seg(P, pt, pt, d * 0.5 * (t / tsig), px) * 0.6;\n"
    "   } else {\n"
    "    float s = t - (shp < 2.5 ? tsig : 0.0);\n"
    "    float tau = tau0 * h4 * h4;\n"
    "    float3 u3 = dir * (u * sin(ps)) + float3(dr, u * cos(ps), 0.0);\n"
    /* the droplet's x on the quad lies between its start's and where its launch alone takes it by now (drag only
       shortens it): the pixels outside skip it */
    "    float xr = u3.x * min(s, tau);\n"
    "    float xm = 0.5 * d + px + abs(u3.x) * SP_TEXP;\n"
    "    if (P.x > min(p0.x, p0.x + xr) - xm && P.x < max(p0.x, p0.x + xr) + xm) {\n"
    "     float e = 1.0 - exp(-s / tau);\n"
    "     float3 p1 = p0 + u3 * (tau * e);\n"
    "     p1.y -= 9.81 * tau * (s - tau * e);\n"
    "     float3 v1 = u3 * (1.0 - e);\n"
    "     v1.y -= 9.81 * tau * e;\n"
    "     if (p1.y > 0.0) c = sp_seg(P, sp_proj(p1 - v1 * min(s, SP_TEXP), W, st, ct), sp_proj(p1, W, st, ct), d * 0.5, px) * 0.8;\n"
    "    }\n"
    "   }\n"
    "   a += c * (1.0 - a);\n"
    "  }\n"
    /* a puddle's jet (Worthington's) after the crater's collapse, and the drop it pinches off */
    "  if (shp > 1.5 && shp < 3.5) {\n"
    "   float tj = 2.5 * tsig;\n"
    "   float s = t - tj;\n"
    "   if (s > 0.0) {\n"
    "    float uj = V * (shp < 2.5 ? 0.10 + 0.06 * sp_h(seed, 7.0) : 0.07 + 0.05 * sp_h(seed, 7.0));\n"
    "    float ta = uj / 9.81;\n"
    "    float sr = min(s, ta);\n"
    "    float hj = uj * sr - 4.905 * sr * sr;\n"
    "    float hcol = s < ta ? hj : hj - 9.81 * (s - ta) * (s - ta);\n"
    "    float2 b0 = sp_proj(float3(0.0, 0.0, 0.0), W, st, ct);\n"
    "    if (hcol > 0.0) a += sp_seg(P, b0, sp_proj(float3(0.0, hcol, 0.0), W, st, ct), 0.2 * D, px) * 0.55 * (1.0 - a);\n"
    "    a += sp_drop(P, t, tj, float3(0.0, 0.0, 0.0), float3(dr, uj * 1.04, 0.0), 0.6 * D, px, W, st, ct) * 0.7 * (1.0 - a);\n"
    "   }\n"
    "  }\n"
    "  if (shp > 4.5) lit *= 0.7;\n"
    " } else if (shp < 6.5) {\n"
    /* the wheels' bursts in standing water (the first version's crown of eight droplets) */
    "  float ph = vE.z;\n"
    "  float2 q = float2(vE.x * 2.0 - 1.0, vE.y);\n"
    "  float r = ph * 0.9;\n"
    "  a = (1.0 - smoothstep(0.0, 0.06, abs(length(float2(q.x, q.y * 6.0)) - r))) * (1.0 - ph) * 0.5 * step(q.y, 0.12);\n"
    "  for (int i = 0; i < 8; i++) {\n"
    "   float an = (float(i) + 0.5) / 8.0 * 3.14159 * 2.0;\n"
    "   float sx = cos(an) * (0.35 + 0.25 * sin(an * 3.0));\n"
    "   float vy = 0.6 + 0.3 * cos(an * 5.0);\n"
    "   float2 d = float2(sx * ph * 1.1, vy * 4.0 * ph * (1.0 - ph) * 0.9 + 0.02);\n"
    "   float rr = 0.07 * (1.0 - 0.6 * ph);\n"
    "   float2 e = (q - d) / float2(rr, rr * 1.3);\n"
    "   a = max(a, (1.0 - smoothstep(0.4, 1.0, dot(e, e))) * (1.0 - ph * ph));\n"
    "  }\n"
    "  a *= 0.85;\n"
    " } else if (shp < 7.5) {\n"
    /* a spray's puff: a soft cloud of the volume's noise, its edge faded, thinner the older (its phase) */
    "  float ph = vE.z;\n"
    "  float2 q = vE.xy * 2.0 - 1.0;\n"
    "  float n = sk_noise(float3(vE.x * 9.0 + ph * 37.0, vE.y * 9.0 + SKY_ROW(1).w * 2.0, 17.5 + ph * 20.0)).a;\n"
    "  float edge = 1.0 - smoothstep(0.35, 1.0, length(q));\n"
    "  a = edge * smoothstep(0.3, 0.75, n) * vK.y * 0.4 * (1.0 - ph * 0.85);\n"
    " } else if (shp < 8.5) {\n"
    /* ~Spray Drops: a parcel of a few drops (N), each at its place in the parcel's spread (vQ.z, by the seed) drawn as
       its streak in the eye's exposure (vK.zw across the quad, the quad's middle the streak's), its diameter vK.y
       (0.85 to 1.15 times it), its coverage of the pixel kept as the splashes' droplets */
    "  float2 P = float2((vE.x * 2.0 - 1.0) * vQ.x, (vE.y * 2.0 - 1.0) * vQ.y);\n"
    "  float px = max(fwidth(P.x), 1e-6);\n"
    "  for (int i = 0; i < 9; i++) {\n"
    "   if (float(i) >= N) break;\n"
    "   float2 o = (float2(sp_h(seed, float(i)), sp_h(seed, float(i) + 31.0)) * 2.0 - 1.0) * (1.2 * vQ.z);\n"
    "   float d = vK.y * (0.85 + 0.3 * sp_h(seed, float(i) + 57.0));\n"
    "   a += sp_seg(P, o - 0.5 * vK.zw, o + 0.5 * vK.zw, d * 0.5, px) * 0.8 * (1.0 - a);\n"
    "  }\n"
    " } else if (shp > 9.5) {\n"
    /* ~Spray Drops: a parcel of mist near the eye, its drops (vQ.z of them, diameter vK.y, Gaussian over the spread
       vQ.y) drawn as a field of streaks (vK.zw, the eye's exposure): the quad cut in cells along the streak as long as
       it and as wide as holds a drop or so (at least two diameters, a pixel), up to two drops a cell by Poisson's law
       of the density there (the hashes of the cell), each its streak; their sum taken to the cloud's optical depth
       there (its mean kept) */
    "  float2 P = (vE.xy * 2.0 - 1.0) * vQ.x;\n"
    "  float px = max(fwidth(P.x), 1e-6);\n"
    "  float D = vK.y;\n"
    "  float L = length(vK.zw);\n"
    "  float2 ax = L > 1e-6 ? vK.zw / L : float2(1.0, 0.0);\n"
    "  float2 R = float2(dot(P, ax), P.y * ax.x - P.x * ax.y);\n"
    "  float rho = vQ.z * exp(-0.5 * dot(P, P) / (vQ.y * vQ.y)) / (6.2831853 * vQ.y * vQ.y);\n"
    "  float lx = L + 2.0 * D;\n"
    "  float c = max(max(2.0 * D, px), 1.0 / max(rho * lx, 1e-6));\n"
    "  float2 cs = float2(lx + c, c);\n"
    "  float lam = rho * cs.x * cs.y;\n"
    "  float e0 = exp(-lam);\n"
    "  float ed = (1.0 - e0) + (1.0 - e0 * (1.0 + lam));\n"
    "  float2 cl = floor(R / cs);\n"
    "  float fs = 0.0;\n"
    "  for (int i = -1; i <= 1; i++) {\n"
    "   for (int j = -1; j <= 1; j++) {\n"
    "    float2 cc = cl + float2(float(i), float(j));\n"
    "    float2 cm = cc - floor(cc / 4096.0) * 4096.0;\n"
    "    float h = sp_hash2(cm + float2(seed * 97.0, 0.71));\n"
    "    float k = h < e0 ? 0.0 : (h < e0 * (1.0 + lam) ? 1.0 : 2.0);\n"
    "    for (int m = 0; m < 2; m++) {\n"
    "     if (float(m) >= k) break;\n"
    "     float2 o = (cc + float2(sp_hash2(cm + float2(seed * 13.0 + float(m), 3.1)), sp_hash2(cm + float2(seed * 29.0 + float(m), 5.3)))) * cs;\n"
    "     fs += sp_seg(R, o - float2(0.5 * L, 0.0), o + float2(0.5 * L, 0.0), 0.5 * D * (0.85 + 0.3 * sp_h(seed, float(m) + h * 7.0)), px);\n"
    "    }\n"
    "   }\n"
    "  }\n"
    "  float tl = rho * 1.5707963 * D * D;\n"
    "  float ef = ed * 0.7853982 * D * D / (cs.x * cs.y);\n"
    "  float w = saturate(1.0 - dot(vE.xy * 2.0 - 1.0, vE.xy * 2.0 - 1.0));\n"
    "  a = 1.0 - exp(-tl * fs / max(ef, 1e-12) * w * w);\n"
    " } else {\n"
    /* ~Spray Drops: a parcel of mist, a Gaussian cloud of its drops (vK.z its quad's half side in standard deviations
       along each of the quad's axes, spr_lane's: the wake's stretch and the exposure's): its optical depth vK.y through
       its middle, torn by the wake's eddies as the volume's noise gives them (its seed; its age vK.w, the eddies turning
       over in about half a second): its edge moved in and out by billows of its own size (the noise's G, Worley cells
       two to four across the cloud) and their wisps (B, cells half as large), its density shaded by the wisps; the
       radius's scale s with the density times s^2, so that each line out of the middle keeps its drops (the mean kept;
       G and B average 0.478, sky.c's atlas); to nothing at the quad's edge. Until 27 November 2026 the noise was read
       over a few of its texels across the quad: an even Gaussian blob. */
    "  float2 u = vE.xy * 2.0 - 1.0;\n"
    "  float2 q = u * vK.z;\n"
    "  float3 so = float3(seed * 37.0, seed * 53.0, seed * 11.0 + vK.w * 2.0);\n"
    "  float nb = sk_noise(float3(vE.x * 24.0, vE.y * 24.0, 0.0) + so).g;\n"
    "  float nw = sk_noise(float3(vE.x * 32.0 + 17.0, vE.y * 32.0 + 29.0, 0.0) + so).b;\n"
    "  float s = 1.0 + 1.6 * (0.478 - (0.7 * nb + 0.3 * nw));\n"
    "  float w = saturate(1.0 - dot(u, u));\n"
    "  a = 1.0 - exp(-vK.y * s * s * exp(-0.5 * dot(q, q) * s * s) * (0.522 + nw) * w * w);\n"
    " }\n"
    " float4 o = float4(lit, saturate(a) * vC.a);\n";

/* The splashes' veil (GfxProgFeat.sky 7): a quad over the main view (vE.xy its point, -1..1), T0 the view's depth read
   at the pixel (SKY_DEPTH_HERE). The pixel's point (eye space from the projection, rows 17 and 18; the world from rows
   19 to 21); a surface facing up (its normal from the derivatives), in the open (SKY_SHELTER) and past a closed cabin's
   2 m: the splashes not drawn one by one over it (rows 22 to 27 by its distance, the road's or the grass's by the water
   map's paved cells, more in a puddle: SKY_WATER) seen through as a layer, its optical depth their opacity per square
   metre over the cosine of the eye's ray with the ground; part of it as glints: in cells of the world holding a third
   of a splash each, a glint now and then (one splash: a flash fading over its life, its light the mean of the splashes
   not drawn by itself) about as wide as a crown or a pixel and as tall as half of it on the screen, their share
   falling as more cells fall in the pixel (then the even veil); lit by row 0 and the lamps as the
   splashes, in the fog (rows 29, 30). */
static const char k_veil[] =
    " float4 o = float4(0.0, 0.0, 0.0, 0.0);\n"
    " float2 q = vE.xy;\n"
    " float zd = SKY_DEPTH_HERE();\n"
    " if (zd < 0.99999) {\n"
    "  float dist = SKY_ROW(18).y / ((zd * 2.0 - 1.0) + SKY_ROW(18).x);\n"
    "  float3 pe = float3((q.x + SKY_ROW(17).z) / SKY_ROW(17).x * dist, (q.y + SKY_ROW(17).w) / SKY_ROW(17).y * dist, -dist);\n"
    "  float3 pw = float3(dot(SKY_ROW(19).xyz, pe), dot(SKY_ROW(20).xyz, pe), dot(SKY_ROW(21).xyz, pe));\n"
    "  float3 wp = pw + float3(SKY_ROW(19).w, SKY_ROW(20).w, SKY_ROW(21).w);\n"
    "  float3 dx = ddx(pw);\n"
    "  float3 dy = ddy(pw);\n"
    "  float3 nn = cross(dx, dy);\n"
    "  float nl = length(nn);\n"
    "  float r = length(pw);\n"
    "  nn *= dot(nn, pw) > 0.0 ? -1.0 : 1.0;\n"
    "  float face = nl > 1e-12 ? smoothstep(0.8, 0.93, nn.y / nl) : 0.0;\n"
    "  face *= step(SKY_ROW(18).z, r);\n"
    "  if (face > 0.0) face *= SKY_SHELTER(wp);\n"
    "  if (face > 0.0) {\n"
    "   float3 w = SKY_WATER(wp.xz);\n"
    "   float lr = clamp(log2(max(r, 1.0)), 0.0, 7.0);\n"
    "   float4 k0 = max(1.0 - abs(lr - float4(0.0, 1.0, 2.0, 3.0)), 0.0);\n"
    "   float4 k1 = max(1.0 - abs(lr - float4(4.0, 5.0, 6.0, 7.0)), 0.0);\n"
    "   float ap = dot(k0, SKY_ROW(22)) + dot(k1, SKY_ROW(23));\n"
    "   float ag = dot(k0, SKY_ROW(24)) + dot(k1, SKY_ROW(25));\n"
    "   float nlive = dot(k0, SKY_ROW(26)) + dot(k1, SKY_ROW(27));\n"
    "   float av = lerp(ag, ap, w.z) * (1.0 + SKY_ROW(28).z * w.x);\n"
    "   float c = max(abs(dot(pw, nn)) / (r * nl), 0.03);\n"
    "   float tau = av * face / c;\n"
    /* the glints: two levels of cells (powers of two from 1 cm) about the size holding 0.3 of a glint, each glint one
       splash, its light (the mean opacity of a splash not drawn by itself, the veil's over the splashes alive) spread
       over its patch of ground at the eye's angle */
    "   float A = max(nl, 1e-10);\n"
    "   float pa = max(min(length(dx), length(dy)), 1e-5);\n"
    "   float pl = max(max(length(dx), length(dy)), 1e-5);\n"
    "   float ng = max(nlive * lerp(SKY_ROW(28).w, 1.0, w.z), 1e-3);\n"
    "   float ei = av / ng;\n"
    "   float sz = sqrt(0.3 / ng);\n"
    "   float lv = log2(sz / 0.01);\n"
    "   float l0 = floor(lv);\n"
    "   float fl = lv - l0;\n"
    "   float gs = 0.0;\n"
    "   float2 vh = normalize(pw.xz + float2(1e-6, 0.0));\n"
    "   for (int L = 0; L < 2; L++) {\n"
    "    float s = 0.01 * exp2(l0 + float(L));\n"
    "    float wl = L == 0 ? 1.0 - fl : fl;\n"
    "    float p = 1.0 - exp(-ng * s * s);\n"
    "    float2 cl = floor(wp.xz / s);\n"
    "    float2 cm = cl - floor(cl / 4096.0) * 4096.0;\n"
    "    float lk = l0 + float(L);\n"
    "    float h0 = sp_hash2(cm + float2(lk * 7.1, 0.37));\n"
    "    float T = SKY_ROW(28).y;\n"
    "    float sl = floor(SKY_ROW(18).w / T + h0);\n"
    "    float ph = SKY_ROW(18).w / T + h0 - sl;\n"
    "    float slm = sl - floor(sl / 1024.0) * 1024.0;\n"
    "    if (sp_hash2(cm + float2(slm * 0.618 + lk, 1.7)) < p) {\n"
    "     float2 cc = (cl + 0.15 + 0.7 * float2(sp_hash2(cm + float2(slm, 3.1 + lk)), sp_hash2(cm + float2(slm, 5.3 + lk)))) * s;\n"
    "     float2 dv = wp.xz - cc;\n"
    "     float ra = min(max(SKY_ROW(28).x, 0.6 * pa), 0.45 * s);\n"
    "     float rl = min(max(0.5 * SKY_ROW(28).x / c, 0.6 * pl), 0.45 * s);\n"
    "     float e = length(float2(dot(dv, vh) / rl, dot(dv, float2(-vh.y, vh.x)) / ra));\n"
    "     float env = 4.0 * (1.0 - ph) * (1.0 - ph) * (1.0 - ph);\n"
    "     gs += wl * (1.0 - smoothstep(0.6, 1.0, e)) * env * ei * face / (c * 2.14 * ra * rl);\n"
    "    }\n"
    "   }\n"
    "   float ws = 1.0 / (1.0 + A / (sz * sz));\n"
    "   tau = tau * (1.0 - ws) + ws * gs;\n"
    "   float al = 1.0 - exp(-tau);\n"
    /* the light: the drops' and the lamps', backlit brighter, in the fog */
    "   float3 lit = SKY_ROW(0).rgb;\n"
    "   float3 pl2 = float3(0.0, 0.0, 0.0);\n"
    "   for (int i = 0; i < 8; i++) {\n"
    "    if (float(i) >= SKY_ROW(0).w) break;\n"
    "    float4 lp = SKY_ROW(1 + 2 * i);\n"
    "    float4 ld = SKY_ROW(2 + 2 * i);\n"
    /* one lamp, or a pair: the second at row 32 + i (w 1); a head lamp's light at row 40 + i (its car's colour) */
    "    for (int e = 0; e < 2; e++) {\n"
    "    if (e == 1 && SKY_ROW(32 + i).w < 0.5) break;\n"
    "    float3 lpos = e == 0 ? lp.xyz : SKY_ROW(32 + i).xyz;\n"
    "    float4 lq = SKY_ROW(40 + i);\n"
    /* ~Beam Light: the lamp as a light on the splashes (lk_drop, twice its phase's share, as a crown) */
    "    if (lq.w != 0.0) {\n"
    "     pl2 += (lp.w > 0.0 ? lq.rgb : float3(1.0, 0.05, 0.02)) * (2.0 * lk_drop(lpos, lp, ld, lq.w, pw));\n"
    "     continue;\n"
    "    }\n"
    "    float3 dv3 = pw - lpos;\n"
    "    float dl = max(length(dv3), 0.05);\n"
    "    float cs = dot(dv3 / dl, ld.xyz);\n"
    "    float cone = lp.w > 0.0 ? smoothstep(ld.w - 0.03, ld.w + 0.1, cs) : smoothstep(-0.1, 0.6, cs);\n"
    "    float rg = abs(lp.w);\n"
    "    float att = cone / (1.0 + dl * dl / (rg * rg * 0.06));\n"
    "    float fw = 1.0 + 2.0 * smoothstep(0.5, 1.0, dot(dv3 / dl, -pw / r));\n"
    "    lit += (lp.w > 0.0 ? SKY_ROW(40 + i).rgb : float3(1.0, 0.05, 0.02) * 2.0) * (att * fw);\n"
    "    }\n"
    "   }\n"
    "   lit += float3(1.0, 1.0, 1.0) - exp(-pl2);\n"
    "   float4 fg = SKY_ROW(29);\n"
    "   float f = fg.w < 0.5 ? 1.0 : (fg.w < 1.5 ? saturate((fg.y - r) / max(fg.y - fg.x, 1e-3)) : (fg.w < 2.5 ? exp(-fg.z * r) : exp(-(fg.z * r) * (fg.z * r))));\n"
    "   o = float4(lerp(SKY_ROW(30).rgb, lit, f), al);\n"
    "  }\n"
    " }\n";

size_t splash_program_text(int kind, char *out, size_t cap) {
    int n;
    if (!out || !cap) return 0;
    if (kind == 0) n = snprintf(out, cap, "#define SP_TEXP %.6f\n%s", (double)SP_TEXP, k_funcs);
    else n = snprintf(out, cap, "%s", kind == 5 ? k_splash : kind == 7 ? k_veil : "");
    return n < 0 ? 0 : (size_t)n < cap ? (size_t)n : cap - 1;
}

/* The parcels of ~Spray Drops about a car's glass (splash.h). A parcel's radius twice its spread's deviation (at least
   its drops' size); its amount its drops' cross-section over its disc, twenty times (a parcel's drops cover a hundredth
   of its disc in a dense spray: the glass under it wet a fifth). */
int splash_spray_near(const float pos[3], const float rot[9], const float vel[3], const float lo[3], const float hi[3], float *out, int cap) {
    int i, n = 0, k;
    if (!out || cap <= 0 || !g_spr.d || !port_on(PORT_RAIN_SPLASHES)) return 0;
    for (i = 0; i < g_spr.n && n < cap; i++) {
        const SprDrop *q = &g_spr.d[i];
        float d[3], c[3], r, a;
        for (k = 0; k < 3; k++) d[k] = q->p[k] - pos[k];
        for (k = 0; k < 3; k++) c[k] = rot[k * 3] * d[0] + rot[k * 3 + 1] * d[1] + rot[k * 3 + 2] * d[2];
        r = 2.0f * sqrtf(q->s2 > 0.0f ? q->s2 : 0.0f);
        if (r < q->d) r = q->d;
        if (c[1] < lo[1] - 2.0f || c[1] > hi[1] + 1.0f || c[0] + r < lo[0] || c[0] - r > hi[0] || c[2] + r < lo[2] || c[2] - r > hi[2]) continue;
        a = 20.0f * q->area / (3.14159265f * r * r + 1e-6f);
        out[n * 8 + 0] = c[0];
        out[n * 8 + 1] = c[2];
        out[n * 8 + 2] = c[1];
        out[n * 8 + 3] = r;
        for (k = 0; k < 3; k++) d[k] = q->v[k] - vel[k];
        for (k = 0; k < 3; k++) out[n * 8 + 4 + k] = rot[k * 3] * d[0] + rot[k * 3 + 1] * d[1] + rot[k * 3 + 2] * d[2];
        out[n * 8 + 7] = a > 1.0f ? 1.0f : a;
        n++;
    }
    return n;
}
