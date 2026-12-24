/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "lights.h"

#include "common.h"
#include "glview.h"
#include "plat.h"
#include "port.h"
#include "prof.h"
#include "settings.h"
#include "shaders.h"
#include "sky.h"
#include "spin.h"
#include "track.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* The beams of the frame: one per car whose headlights are shown (spec_phares 6.1), at most the game's 105 slots. */
typedef struct Car {
    int id, watched;
    LightsProjector proj;
    float pos[3], rot[9];
} Car;

static Car g_car[GAME_SLOTS + 1];
static int g_ncar;

/* Each projector's lists of receivers are made again when 0.1033 s of the machine's clock have passed since they last
   were (spec_phares 6.4: the game's stopwatch of the projector, started at each refresh); between two the lists stay
   and only the texture follows the car. One state per car (its id + 2: -2 the safety car). */
#define LIGHTS_REFRESH_US 103300u
typedef struct BeamState {
    uint64_t stamp;
    unsigned epoch;
    float plane[6][4];
} BeamState;
static BeamState g_beam_state[GAME_SLOTS + 3];
static int g_mirror_beams;
static int g_cars_lit;

/* "prof lights:" (port tool): beams drawn, receivers (track pieces, objects, car parts), their triangles, the pass's
   time, summed over the frames since the last line; the beams in the air (~Beam In Air): their frames, lamps, time. */
static struct {
    unsigned beams, track_draws, track_tris, car_draws, car_tris, refreshes;
    uint64_t us;
    unsigned air_frames, air_lamps;
    uint64_t air_us;
    float k_sum;
    unsigned k_n;
} g_st;

/* ---- the beams as light (~Beam Light; PORTING "Headlight beams as light (port choice)") ----
   The game lays its projector's picture over what the beam reaches as a screen (spec_phares 6.5): brighter, whatever the
   surface and the distance. With the choice each beam is a light: what it reaches gets the receiver's colour x the lamps'
   colour x the illuminance there, x the eye's exposure of the hour, added. */

/* The lamps' colour: the one the port already gives the cars' head lamps (their glints on the wet ground, the rain
   they light), a warm white. */
static const float k_lamp_colour[3] = {1.0f, 0.93f, 0.80f};
/* A dipped beam's vertical profile (ECE R112, class B passing beam): its hot spot under the lamps' horizontal, toward
   the far end of the road it lights (the test points 50V and 75R: 0.86 and 0.57 degree, the 50 m and 75 m points of a
   lamp 0.75 m high), the cut-off from two thirds of that drop (the point 75R gives at least half the peak) up to the
   horizontal, above which the glare zone allows a few hundred candelas (3 % of the peak) up to 4 degrees, nothing
   higher. Under the hot spot the intensity falls as the drop grows (I ~ 1 / tan): the foreground at 5 m gets about a
   tenth of the peak, as the regulation's zone I keeps it. The hot spot of each car is aimed at the far end of its
   stencil on level ground (where the projector's square's upper side meets the floor's plane: the reach the mod gave
   its beam; car_hot): 0.6 degree for the 26 m projectors of most mods (their HEADLIGHT1 lights the road to 57 m), 0.3
   for the long lights' (105 m); between 0.2 and 1.7 degrees (tan 0.004 to 0.03); 0.86 degree when the beam does not
   reach the ground. */
#define BEAM_HOT_TAN 0.015f
#define BEAM_GLARE 0.03f
/* Water drops' phase function (the beams in the air, the rain's drops): two Henyey-Greenstein terms, the usual fit of
   water droplets': 90 % forward with g = 0.8, 10 % backward with g = -0.3. */
#define AIR_G 0.8f
#define AIR_GB -0.3f
#define AIR_GW 0.1f
/* The natural light on level ground under a clear sky by the sun's height (the usual tables: a high sun about 100,000
   lux direct and 15,000 from the sky; 700 at sunset; 3.4 at the end of civil twilight, 0.008 of nautical twilight,
   0.0006 under the stars): log10 of the lux at heights in degrees. */
static const float k_nat_deg[12] = {-18.0f, -12.0f, -6.0f, -0.8f, 0.0f, 5.0f, 10.0f, 20.0f, 30.0f, 45.0f, 60.0f, 90.0f};
static const float k_nat_log[12] = {-3.2f, -2.1f, 0.53f, 2.6f, 2.85f, 3.8f, 4.15f, 4.5f, 4.74f, 4.93f, 5.0f, 5.06f};
/* The game's night is a moonlit night: its GDB's night directional light is the moon's (every ISI track 30/255), a full
   moon high in the sky about 0.25 lux; the night's natural light never goes under it. */
#define NAT_MOON_LUX 0.25f
#define NAT_DAY_LUX 115000.0f

/* A tail lamp's intensity: ECE R7's rear position lamps give 4 to 17 cd. */
#define TAIL_CD 10.0f

static int g_light;          /* the beams are lights this frame */
static float g_light_cd;     /* each lamp's peak intensity (cd) */
static float g_exposure;     /* scene light per lux this frame */

/* The main view's beams for the air (~Beam In Air): for each of its pictures (one, or three with SubViews: each drawn
   with its own camera), the cars whose beams it drew (indices in g_car), its eye, matrix and projection, filled by its
   pass; the pictures of the frame in the order drawn (g_air_count of them, the last AIR_VIEWS kept). */
#define AIR_VIEWS 3
typedef struct AirView {
    int car[GAME_SLOTS + 1], n;
    float eye[3], view[16], proj[16];
} AirView;
static AirView g_airv[AIR_VIEWS];
static unsigned g_air_count;

static float lum3(const float c[3]) {
    return 0.2126f * c[0] + 0.7152f * c[1] + 0.0722f * c[2];
}

static float nat_lux(float sine) {
    float deg = asinf(sine < -1.0f ? -1.0f : sine > 1.0f ? 1.0f : sine) * 57.29578f, lg;
    int i;
    if (deg <= k_nat_deg[0]) lg = k_nat_log[0];
    else if (deg >= k_nat_deg[11]) lg = k_nat_log[11];
    else {
        for (i = 0; i < 11 && deg > k_nat_deg[i + 1]; i++) {
        }
        lg = k_nat_log[i] + (k_nat_log[i + 1] - k_nat_log[i]) * (deg - k_nat_deg[i]) / (k_nat_deg[i + 1] - k_nat_deg[i]);
    }
    return powf(10.0f, lg) + NAT_MOON_LUX;
}

/* The eye's exposure of the hour: the scene's light per lux. The game's picture is each hour's light as an eye adapted
   to it sees it. Its two ends are known: its full day (the GDB's day ambient plus its day sun on level ground) is the
   clear sky's 115,000 lux, its night (the night ambient plus the moon's directional light) the moonlit night's 0.25
   lux. Between them the eye adapts as the natural light by the power that joins the two (about 0.83 on the ISI
   tracks: (5,10,23) and (30,30,30) at night, (80,89,126) and (255,255,255) by day), never beyond the night's.
   The weather: the light the scene is drawn with, not the hour alone (30 November 2026, the user's report: "in full
   day, even when it is dark, they hardly light"). By that law the picture's light k E goes as E^(1 - a): a scene the
   port's sky draws at r times the clear sky's light of the same hour (sky.c sky_light_ratio: the ambient and the sun
   on level ground, the clouds' and the rain's dimming) shows a natural light r^(1 / (1 - a)) times the clear sky's
   one, and the eye adapts to that. Until then an overcast sky let a quarter of the light through whatever the scene
   showed, and the rain nothing more: Mills_Long in the rain at 13:00 (the scene at 0.26 of the clear sky's light)
   had 3.77e-5 per lux, the beams 0.1 % of the road's luminance ahead; now 2.55e-3, 3.9 %. */
/* The game's law of adaptation (above): kd and kn its full day's and its night's exposures, a the power that joins
   them; 0 when the GDB's night is not darker than its day (no law: kd alone). */
static int adapt_law(float *kd, float *kn, float *a) {
    float da[3], ds[3], na[3], ns[3];
    track_tod_colours(2, da, ds);
    track_tod_colours(0, na, ns);
    *kd = (lum3(da) + lum3(ds)) / NAT_DAY_LUX;
    *kn = (lum3(na) + lum3(ns)) / NAT_MOON_LUX;
    *a = 0.0f;
    if (!(*kd > 0.0f)) *kd = 1.0f / NAT_DAY_LUX;
    if (!(*kn > *kd)) return 0;
    *a = logf(*kn / *kd) / logf(NAT_DAY_LUX / (NAT_MOON_LUX + 0.0006f));
    if (*a > 1.0f) *a = 1.0f;
    return 1;
}

/* The natural light the scene is lit by (lux): the hour's, dimmed as the scene's light is (the weather), by the law. */
static float natural_light(float a) {
    float e = nat_lux(track_sun_sine()), r = sky_light_ratio();
    if (r < 1.0f) e *= powf(r > 1e-4f ? r : 1e-4f, 1.0f / fmaxf(1.0f - a, 0.05f));
    return e < 1e-6f ? 1e-6f : e;
}

static float beam_exposure(void) {
    float kd, kn, a, e;
    if (!adapt_law(&kd, &kn, &a)) return kd;
    e = kd * powf(NAT_DAY_LUX / natural_light(a), a);
    return e < kd ? kd : e > kn ? kn : e;
}

float lights_scene_lux(float *adapt) {
    float kd, kn, a;
    if (!adapt_law(&kd, &kn, &a)) a = 0.0f;
    if (adapt) *adapt = a;
    return natural_light(a);
}

float lights_day_lux(void) {
    return NAT_DAY_LUX;
}

float lights_clear_lux(float sun_sine) {
    return nat_lux(sun_sine);
}

int lights_view_camera(int views, int k, float eye[3], float view[16], float proj[16]) {
    const AirView *a;
    if (views <= 0 || views > AIR_VIEWS || (unsigned)views > g_air_count || k < 0 || k >= views) return 0;
    a = &g_airv[(g_air_count - (unsigned)views + (unsigned)k) % AIR_VIEWS];
    memcpy(eye, a->eye, sizeof(a->eye));
    memcpy(view, a->view, sizeof(a->view));
    memcpy(proj, a->proj, sizeof(a->proj));
    return 1;
}

int lights_beam_light(void) {
    return g_light;
}

void lights_frame_begin(int mirror_beams) {
    g_ncar = 0;
    g_mirror_beams = mirror_beams;
    g_cars_lit = 0;
    g_air_count = 0;
    g_light_cd = port_value(PORT_BEAM_LIGHT);
    g_light = g_light_cd > 0.0f;
    g_exposure = g_light ? beam_exposure() : 0.0f;
    if (g_light) {
        g_st.k_sum += g_exposure;
        g_st.k_n++;
    }
}

void lights_car(int id, const LightsProjector *proj, const float pos[3], const float rot[9], int on, int watched) {
    Car *c;
    /* The headlights switch the beam of a car with both head lamp instances; another keeps its Active= (sub_58D890,
       spec_phares 6.1). */
    if (proj && proj->fixed >= 0) on = proj->fixed;
    if (!on || !proj || !proj->valid || !proj->tex || g_ncar >= (int)(sizeof(g_car) / sizeof(g_car[0]))) return;
    c = &g_car[g_ncar++];
    c->id = id;
    c->watched = watched;
    c->proj = *proj;
    memcpy(c->pos, pos, sizeof(c->pos));
    memcpy(c->rot, rot, sizeof(c->rot));
    /* Headlights On Cars (PLR, the scene's flag 0x200000 set at the track's load in the game) and Dyn=True; the console
       lights the track alone (the port's choice PORT_NO_BEAMS_ON_CARS). */
    if (proj->dyn && settings_value("Headlights On Cars", 1.0f) > 0.0f && !port_on(PORT_NO_BEAMS_ON_CARS)) g_cars_lit = 1;
}

static float dot3(const float a[3], const float b[3]);
static void cross3(const float a[3], const float b[3], float out[3]);
static int norm3(float v[3]);
static void rot_vec(const float rot[9], const float v[3], float out[3]);

/* A car's lamps in the world: each side's head and tail lamp (the same place twice for one lamp), the car's forward (its
   projector's direction on the car's level), up and right axes, and the tangent of the beam's half width: three
   quarters of the projector's square (1.3 R, spec_phares 6.2) at its centre seen from the lamps, where the stencil
   (HEADLIGHT1) is lit across. */
typedef struct Lamps {
    float head[2][3], tail[2][3], fwd[3], up[3], right[3];
    float tan_w, hot;
} Lamps;

/* A car's lamps' colour: its mod's (LightsProjector.colour, ~Beam Colour From The Mod), else the warm white. */
static const float *car_colour(const LightsProjector *p) {
    return p->colour[0] + p->colour[1] + p->colour[2] > 0.0f ? p->colour : k_lamp_colour;
}

/* The middle of a car's two head lamps, car space. */
static void head_mid(const LightsProjector *p, float out[3]) {
    int k;
    for (k = 0; k < 3; k++) out[k] = 0.5f * (p->head[0][k] + p->head[1][k]);
}

/* The tangent of a car's hot spot's drop (above, BEAM_HOT_TAN): the lamps' height over the floor against the distance
   to the stencil's far end on the floor's plane, car space (the projector's axes as beam_camera makes them). */
static float car_hot(const LightsProjector *p) {
    float d[3], u[3], top[3], hm[3], t, dx, dz, far, h;
    int k;
    head_mid(p, hm);
    memcpy(d, p->dir, sizeof(d));
    if (!norm3(d) || !(p->radius > 0.0f)) return BEAM_HOT_TAN;
    u[0] = d[0];
    u[1] = -d[2];
    u[2] = d[1];
    norm3(u);
    for (k = 0; k < 3; k++) top[k] = p->pos[k] + u[k] * 1.3f * p->radius;
    if (d[1] > -0.01f) return BEAM_HOT_TAN;
    t = (p->floor - top[1]) / d[1];
    dx = top[0] + t * d[0] - hm[0];
    dz = top[2] + t * d[2] - hm[2];
    far = sqrtf(dx * dx + dz * dz);
    h = hm[1] - p->floor;
    if (!(far > 1.0f) || !(h > 0.05f)) return BEAM_HOT_TAN;
    t = h / far;
    return t < 0.004f ? 0.004f : t > 0.03f ? 0.03f : t;
}

static void car_lamps(const Car *c, Lamps *l) {
    static const float k_up[3] = {0.0f, 1.0f, 0.0f};
    float f[3], hm[3], dx, dz, d;
    int k, s;
    l->hot = car_hot(&c->proj);
    f[0] = c->proj.dir[0];
    f[1] = 0.0f;
    f[2] = c->proj.dir[2];
    if (!norm3(f)) {
        f[0] = f[1] = 0.0f;
        f[2] = -1.0f;
    }
    rot_vec(c->rot, f, l->fwd);
    rot_vec(c->rot, k_up, l->up);
    cross3(l->fwd, l->up, l->right);
    for (s = 0; s < 2; s++) {
        rot_vec(c->rot, c->proj.head[s], l->head[s]);
        rot_vec(c->rot, c->proj.tail[s], l->tail[s]);
        for (k = 0; k < 3; k++) {
            l->head[s][k] += c->pos[k];
            l->tail[s][k] += c->pos[k];
        }
    }
    head_mid(&c->proj, hm);
    dx = c->proj.pos[0] - hm[0];
    dz = c->proj.pos[2] - hm[2];
    d = sqrtf(dx * dx + dz * dz);
    l->tan_w = d > 1.0f ? 0.75f * 1.3f * c->proj.radius / d : 1.0f;
    if (l->tan_w < 0.1f) l->tan_w = 0.1f;
    if (l->tan_w > 1.5f) l->tan_w = 1.5f;
}

int lights_lamps(const float eye[3], LightsLamp *out, int max) {
    return lights_lamps_some(eye, out, max, 1);
}

int lights_lamps_some(const float eye[3], LightsLamp *out, int max, int heads) {
    int order[GAME_SLOTS + 1], n = 0, i, j, k, got = 0;
    float d2[GAME_SLOTS + 1];
    for (i = 0; i < g_ncar; i++) {
        float d[3];
        for (k = 0; k < 3; k++) d[k] = g_car[i].pos[k] - eye[k];
        d2[i] = dot3(d, d);
        for (j = n; j > 0 && d2[order[j - 1]] > d2[i]; j--) order[j] = order[j - 1];
        order[j] = i;
        n++;
    }
    for (i = 0; i < n && got + (heads ? 2 : 1) <= max; i++) {
        Lamps l;
        if (!g_light) {
            /* Without ~Beam Light, the lamps as the port had them before it: the projector as a headlamp (its place and
               direction, the cosine of its opening, spec_phares 6.2: tan = 1.3 Radius / Offset) and a tail lamp (the
               projector's place mirrored to the car's rear across its origin along the projector's direction). */
            const Car *c = &g_car[order[i]];
            float dl[3], fwd, back[3], t, tn;
            memcpy(dl, c->proj.dir, sizeof(dl));
            if (!norm3(dl)) continue;
            if (heads) {
                rot_vec(c->rot, c->proj.pos, out[got].pos);
                rot_vec(c->rot, dl, out[got].dir);
                for (k = 0; k < 3; k++) out[got].pos[k] += c->pos[k];
                t = c->proj.offset > 1e-3f ? 1.3f * c->proj.radius / c->proj.offset : 0.5f;
                tn = 1.0f / sqrtf(1.0f + t * t);
                out[got].cosine = tn < 0.5f ? 0.5f : tn > 0.98f ? 0.98f : tn;
                out[got].head = 1;
                memcpy(out[got].pos2, out[got].pos, sizeof(out[got].pos2));
                memcpy(out[got].colour, k_lamp_colour, sizeof(out[got].colour));
                out[got].share = 1.0f;
                out[got].pair = 0;
                out[got].phys = 0;
                got++;
            }
            fwd = dot3(c->proj.pos, dl);
            for (k = 0; k < 3; k++) back[k] = c->proj.pos[k] - 2.0f * fwd * dl[k];
            rot_vec(c->rot, back, out[got].pos);
            rot_vec(c->rot, dl, out[got].dir);
            for (k = 0; k < 3; k++) {
                out[got].pos[k] += c->pos[k];
                out[got].dir[k] = -out[got].dir[k];
            }
            out[got].cosine = 0.0f;
            out[got].head = 0;
            memcpy(out[got].pos2, out[got].pos, sizeof(out[got].pos2));
            memset(out[got].colour, 0, sizeof(out[got].colour));
            out[got].share = 1.0f;
            out[got].pair = 0;
            out[got].phys = 0;
            got++;
            continue;
        }
        car_lamps(&g_car[order[i]], &l);
        if (heads) {
            /* the head lamps, each side's: their beam dipped to the hot spot, the cone's half width */
            memcpy(out[got].pos, l.head[0], sizeof(out[got].pos));
            memcpy(out[got].pos2, l.head[1], sizeof(out[got].pos2));
            for (k = 0; k < 3; k++) out[got].dir[k] = l.fwd[k] - l.hot * l.up[k];
            norm3(out[got].dir);
            out[got].cosine = 1.0f / sqrtf(1.0f + l.tan_w * l.tan_w);
            /* the car's lamps' colour, as their light on the ground (~Beam Colour From The Mod) */
            memcpy(out[got].colour, car_colour(&g_car[order[i]].proj), sizeof(out[got].colour));
            out[got].head = 1;
            out[got].share = 0.5f;
            out[got].pair = 1;
            /* as a light (lights_drop_light): each lamp ~Beam Light's peak, the beam's profiles */
            out[got].phys = 1;
            out[got].light = g_light_cd * g_exposure;
            memcpy(out[got].fwd, l.fwd, sizeof(l.fwd));
            memcpy(out[got].up, l.up, sizeof(l.up));
            out[got].hot = l.hot;
            out[got].tan_w = l.tan_w;
            got++;
        }
        /* the tail lamps, each side's, toward the rear */
        memcpy(out[got].pos, l.tail[0], sizeof(out[got].pos));
        memcpy(out[got].pos2, l.tail[1], sizeof(out[got].pos2));
        for (k = 0; k < 3; k++) out[got].dir[k] = -l.fwd[k];
        out[got].cosine = 0.0f;
        memset(out[got].colour, 0, sizeof(out[got].colour));
        out[got].head = 0;
        out[got].share = 0.5f;
        out[got].pair = 1;
        out[got].phys = 1;
        out[got].light = TAIL_CD * g_exposure;
        for (k = 0; k < 3; k++) out[got].fwd[k] = -l.fwd[k];
        memcpy(out[got].up, l.up, sizeof(l.up));
        out[got].hot = 0.0f;
        out[got].tan_w = 0.0f;
        got++;
    }
    return got;
}

/* ---- the lamps' light on the rain's water (~Headlights In Rain with ~Beam Light) ----
   The rain lit by the lamps as the road is (30 November 2026, the user's report: "we see the drops too much and not
   enough of the road with the headlights on"). The road takes k E x its colour, E = I V H cos / d^2 (above). Water
   under the same lamp: a drop scatters the light it intercepts (twice its cross-section: large drops' extinction
   efficiency 2, half of it the diffraction peak) by its phase function p (the air's droplets', AIR_G..: 0.9 HG(0.8) +
   0.1 HG(-0.3), the usual fit of water drops'), so it looks as bright as k E x 2 pi p(theta): about 0.16 of a white
   surface facing the lamp seen from behind the lamps (theta 180 degrees, one's own lamps), many times it against the
   light (an oncoming car's lamps). The same intensity I, profile V (nothing above the cut-off but the glare's 3 %, a
   tenth under the hot spot at 5 m) and H (the stencil's half width), and the same exposure k as the beams: by day
   nothing, at night the drops within some ten metres of the lamps. Until then the drops took the lamps' colour x 6 /
   (1 + d^2 / (0.06 x 39^2)) whatever the hour and wherever above or below the cut-off: at 10 m 2.9 for each lamp of a
   pair, by day as by night, and the rain over the road ahead a curtain of lit streaks to 50 m. */
static float drop_phase(float c) {
    float a = 1.0f + AIR_G * AIR_G - 2.0f * AIR_G * c, b = 1.0f + AIR_GB * AIR_GB - 2.0f * AIR_GB * c;
    a = a > 1e-4f ? a : 1e-4f;
    b = b > 1e-4f ? b : 1e-4f;
    return ((1.0f - AIR_GW) * (1.0f - AIR_G * AIR_G) / (a * sqrtf(a)) + AIR_GW * (1.0f - AIR_GB * AIR_GB) / (b * sqrtf(b))) / 12.566371f;
}

float lights_drop_light(const LightsLamp *l, int second, const float p[3], const float eye[3]) {
    const float *lp = second ? l->pos2 : l->pos;
    float lv[3], ev[3], r2, r, el, c, prof;
    int k;
    if (!l->phys || !(l->light > 0.0f)) return 0.0f;
    for (k = 0; k < 3; k++) {
        lv[k] = p[k] - lp[k];
        ev[k] = eye[k] - p[k];
    }
    r2 = dot3(lv, lv);
    if (r2 < 0.0025f) r2 = 0.0025f;
    r = sqrtf(r2);
    el = sqrtf(dot3(ev, ev));
    c = el > 1e-3f ? dot3(lv, ev) / (r * el) : 1.0f;
    if (l->head) {
        float rt[3], f = dot3(lv, l->fwd), dr, hz, tn, vp, hp, a;
        if (!(f > 0.0f)) return 0.0f;
        cross3(l->fwd, l->up, rt);
        dr = -dot3(lv, l->up);
        hz = r2 - dr * dr;
        hz = sqrtf(hz > 1e-4f ? hz : 1e-4f);
        tn = dr / hz;
        /* the dipped beam's vertical profile (lights_air's, the beam's) and its soft half width */
        {
            float g0 = -tn <= 0.0f ? 0.0f : -tn >= 0.07f ? 1.0f : (-tn / 0.07f) * (-tn / 0.07f) * (3.0f - 2.0f * (-tn / 0.07f));
            float t1 = 0.67f * l->hot, s1 = tn <= 0.0f ? 0.0f : tn >= t1 ? 1.0f : (tn / t1) * (tn / t1) * (3.0f - 2.0f * (tn / t1));
            vp = (BEAM_GLARE * (1.0f - g0) + (1.0f - BEAM_GLARE * (1.0f - g0)) * s1) * (tn > l->hot ? l->hot / tn : 1.0f);
        }
        a = fabsf(dot3(lv, rt)) / f;
        {
            float e0 = 0.55f * l->tan_w, e1 = l->tan_w, t = a <= e0 ? 0.0f : a >= e1 ? 1.0f : (a - e0) / (e1 - e0);
            hp = 1.0f - t * t * (3.0f - 2.0f * t);
        }
        prof = vp * hp;
    } else {
        /* a tail lamp: its half space toward the rear, softly */
        float cs = dot3(lv, l->fwd) / r, t = cs <= -0.1f ? 0.0f : cs >= 0.6f ? 1.0f : (cs + 0.1f) / 0.7f;
        prof = t * t * (3.0f - 2.0f * t);
    }
    return l->light * prof / r2 * 3.14159265f * drop_phase(c);
}

static const char k_drop[] =
    "float lk_hg(float g, float c) { float a = max(1.0 + g * g - 2.0 * g * c, 1e-4); return (1.0 - g * g) / (12.566371 * a * sqrt(a)); }\n"
    "float lk_drop(float3 lpos, float4 lp, float4 ld, float hot, float3 pw) {\n"
    " float3 lv = pw - lpos;\n"
    " float r2 = max(dot(lv, lv), 0.0025);\n"
    " float r = sqrt(r2);\n"
    " float c = dot(lv / r, -pw / max(length(pw), 1e-3));\n"
    " float prof;\n"
    " if (lp.w > 0.0) {\n"
    "  float3 up = normalize(float3(0.0, 1.0, 0.0) - ld.xyz * ld.y);\n"
    "  float3 rt = cross(ld.xyz, up);\n"
    "  float f = dot(lv, ld.xyz);\n"
    "  if (f <= 0.0) return 0.0;\n"
    "  float dr = -dot(lv, up);\n"
    "  float tn = dr / sqrt(max(r2 - dr * dr, 1e-4));\n"
    "  float vp = lerp(LK_GLARE * (1.0 - smoothstep(0.0, 0.07, -tn)), 1.0, smoothstep(0.0, 0.67 * hot, tn)) * min(1.0, hot / max(tn, hot));\n"
    "  prof = vp * (1.0 - smoothstep(0.55 * ld.w, ld.w, abs(dot(lv, rt)) / f));\n"
    " } else {\n"
    "  prof = smoothstep(-0.1, 0.6, dot(lv / r, ld.xyz));\n"
    " }\n"
    " return abs(lp.w) * prof / r2 * 3.14159265 * ((1.0 - LK_GW) * lk_hg(LK_G, c) + LK_GW * lk_hg(LK_GB, c));\n"
    "}\n";

void lights_lamp_rows(GfxSkyParams *sp, const LightsLamp *l, int n, const float eye[3], const float *reach) {
    int j, k;
    for (j = 0; j < n; j++) {
        for (k = 0; k < 3; k++) {
            sp->v[1 + 2 * j][k] = l[j].pos[k] - eye[k];
            sp->v[2 + 2 * j][k] = l[j].phys ? l[j].fwd[k] : l[j].dir[k];
            sp->v[32 + j][k] = l[j].pos2[k] - eye[k];
            sp->v[40 + j][k] = (l[j].phys ? 1.0f : 6.0f) * l[j].colour[k];
        }
        sp->v[32 + j][3] = l[j].pair ? 1.0f : 0.0f;
        if (l[j].phys) {
            sp->v[1 + 2 * j][3] = l[j].head ? l[j].light : -l[j].light;
            sp->v[2 + 2 * j][3] = l[j].tan_w;
            sp->v[40 + j][3] = l[j].head ? (l[j].hot > 1e-4f ? l[j].hot : 1e-4f) : -1.0f;
        } else {
            sp->v[1 + 2 * j][3] = reach[j];
            sp->v[2 + 2 * j][3] = l[j].cosine;
            sp->v[40 + j][3] = 0.0f;
        }
    }
}

size_t lights_drop_text(char *out, size_t cap) {
    int n;
    if (!out || !cap) return 0;
    n = snprintf(out, cap, "#define LK_GLARE %.4f\n#define LK_G %.4f\n#define LK_GB %.4f\n#define LK_GW %.4f\n%s", (double)BEAM_GLARE,
                 (double)AIR_G, (double)AIR_GB, (double)AIR_GW, k_drop);
    return n < 0 ? 0 : (size_t)n < cap ? (size_t)n : cap - 1;
}

int lights_cars_lit(void) {
    return g_ncar > 0 && g_cars_lit;
}

static float dot3(const float a[3], const float b[3]) {
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

static void cross3(const float a[3], const float b[3], float out[3]) {
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

static int norm3(float v[3]) {
    float l = sqrtf(dot3(v, v));
    if (!(l > 1e-8f)) return 0;
    v[0] /= l;
    v[1] /= l;
    v[2] /= l;
    return 1;
}

/* car space -> world (the physics' rotation, column-major as spin.c's rot_apply reads it) */
static void rot_vec(const float rot[9], const float v[3], float out[3]) {
    int k;
    for (k = 0; k < 3; k++) out[k] = rot[k] * v[0] + rot[3 + k] * v[1] + rot[6 + k] * v[2];
}

/* A projector's camera in the world (spec_phares 6.2): right, up, forward axes, the apex A = Pos - Offset x forward,
   tan of the half opening 1.3 R / Offset, near and far distances from the apex. */
typedef struct Cam {
    float r[3], u[3], f[3], a[3], pos[3];
    float tanh, near_d, far_d;
} Cam;

static int beam_camera(const Car *c, Cam *k) {
    const LightsProjector *p = &c->proj;
    float d[3], up[3], dw[3], uw[3];
    int i;
    memcpy(d, p->dir, sizeof(d));
    if (!norm3(d) || !(p->offset > 0.0f) || !(p->radius > 0.0f)) return 0;
    /* The up axis: the direction turned a quarter turn about x (up and forward for a beam that goes down). */
    up[0] = d[0];
    up[1] = -d[2];
    up[2] = d[1];
    rot_vec(c->rot, d, dw);
    rot_vec(c->rot, up, uw);
    rot_vec(c->rot, p->pos, k->pos);
    for (i = 0; i < 3; i++) k->pos[i] += c->pos[i];
    /* right = forward x up, forward again = up x right (the game's order). */
    cross3(dw, uw, k->r);
    if (!norm3(k->r)) return 0;
    memcpy(k->u, uw, sizeof(k->u));
    norm3(k->u);
    cross3(k->u, k->r, k->f);
    if (!norm3(k->f)) return 0;
    for (i = 0; i < 3; i++) k->a[i] = k->pos[i] - k->f[i] * p->offset;
    k->tanh = 1.3f * p->radius / p->offset;
    k->near_d = p->offset - 2.5f * p->radius;
    k->far_d = p->offset + 150.0f * p->radius;
    return k->tanh > 0.0f;
}

/* The volume's planes, inside where n.p + d >= 0. */
static void beam_planes(const Cam *k, float pl[6][4]) {
    float n[3];
    int i, j;
    for (j = 0; j < 4; j++) {
        /* x <= t z, x >= -t z, y <= t z, y >= -t z */
        const float *ax = j < 2 ? k->r : k->u;
        float s = (j & 1) ? 1.0f : -1.0f;
        for (i = 0; i < 3; i++) n[i] = k->f[i] * k->tanh + s * ax[i];
        norm3(n);
        memcpy(pl[j], n, sizeof(n));
        pl[j][3] = -dot3(n, k->a);
    }
    memcpy(pl[4], k->f, sizeof(float) * 3);
    pl[4][3] = -(dot3(k->f, k->a) + k->near_d);
    for (i = 0; i < 3; i++) pl[5][i] = -k->f[i];
    pl[5][3] = dot3(k->f, k->a) + k->far_d;
}

/* The eight corners of the volume. */
static void beam_corners(const Cam *k, float out[8][3]) {
    int c, i;
    for (c = 0; c < 8; c++) {
        float z = (c & 4) ? k->far_d : k->near_d, h = z * k->tanh;
        float sx = (c & 1) ? h : -h, sy = (c & 2) ? h : -h;
        for (i = 0; i < 3; i++) out[c][i] = k->a[i] + k->f[i] * z + k->r[i] * sx + k->u[i] * sy;
    }
}

int lights_box_out(const LightsBeam *b, const float c[3], const float e[3]) {
    int i;
    for (i = 0; i < 6; i++) {
        const float *n = b->plane[i];
        if (n[0] * c[0] + n[1] * c[1] + n[2] * c[2] + n[3] + fabsf(n[0]) * e[0] + fabsf(n[1]) * e[1] + fabsf(n[2]) * e[2] < 0.0f) return 1;
    }
    return 0;
}

int lights_sphere_out(const LightsBeam *b, const float c[3], float r) {
    int i;
    for (i = 0; i < 6; i++) {
        const float *n = b->plane[i];
        if (n[0] * c[0] + n[1] * c[1] + n[2] * c[2] + n[3] < -r) return 1;
    }
    return 0;
}

int lights_sphere_out_then(const LightsBeam *b, const float c[3], float r) {
    int i;
    for (i = 0; i < 6; i++) {
        const float *n = b->rplane[i];
        if (n[0] * c[0] + n[1] * c[1] + n[2] * c[2] + n[3] < -r) return 1;
    }
    return 0;
}

/* GL column-major out = a x b. */
static void mat_mul(float out[16], const float a[16], const float b[16]) {
    float t[16];
    int r, c;
    for (c = 0; c < 4; c++) {
        for (r = 0; r < 4; r++) {
            t[c * 4 + r] = a[r] * b[c * 4] + a[4 + r] * b[c * 4 + 1] + a[8 + r] * b[c * 4 + 2] + a[12 + r] * b[c * 4 + 3];
        }
    }
    memcpy(out, t, sizeof(t));
}

/* The view's inverse (its 3x3 is orthonormal, a mirror included: the transpose). */
static void view_inverse(const float v[16], float out[16]) {
    int i, j;
    memset(out, 0, 16 * sizeof(float));
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) out[j * 4 + i] = v[i * 4 + j];
    }
    for (i = 0; i < 3; i++) out[12 + i] = -(out[i] * v[12] + out[4 + i] * v[13] + out[8 + i] * v[14]);
    out[15] = 1.0f;
}

/* The texture matrix (spec_phares 6.2): q.x = (0.5 / t) x + (0.5 + 0.5 / W) z, q.y = -(0.5 / t) y + (0.5 + 0.5 / H) z,
   q.w = z, with x, y, z the point's coordinates on the projector's axes from its apex; then from eye space. */
static void beam_texture(const Cam *k, const LightsProjector *p, const float inv_view[16], float out[16]) {
    float w[16], ox = 0.5f + 0.5f / (float)(p->tex_w > 0 ? p->tex_w : 512), oy = 0.5f + 0.5f / (float)(p->tex_h > 0 ? p->tex_h : 512);
    float sx = 0.5f / k->tanh, row[3][3];
    int i;
    for (i = 0; i < 3; i++) {
        row[0][i] = sx * k->r[i] + ox * k->f[i];
        row[1][i] = -sx * k->u[i] + oy * k->f[i];
        row[2][i] = k->f[i];
    }
    memset(w, 0, sizeof(w));
    for (i = 0; i < 3; i++) {
        w[i * 4 + 0] = row[0][i];
        w[i * 4 + 1] = row[1][i];
        w[i * 4 + 3] = row[2][i];
    }
    w[12] = -dot3(row[0], k->a);
    w[13] = -dot3(row[1], k->a);
    w[15] = -dot3(row[2], k->a);
    mat_mul(out, w, inv_view);
}

typedef struct Pick {
    int car;
    float key;
    Cam cam;
} Pick;

int lights_view_pass(const float eye[3], const float view[16], int in_mirror) {
    Pick pick[GAME_SLOTS + 1];
    int n = 0, i, j, most, drawn = 0;
    float bias = track_lod_bias(), inv[16], proj[16];
    AirView *air = 0;
    uint64_t t0;
    if (!in_mirror) {
        /* the main view's beams for the air (~Beam In Air): those this pass draws, this picture's camera */
        air = &g_airv[g_air_count++ % AIR_VIEWS];
        air->n = 0;
        memcpy(air->eye, eye, sizeof(air->eye));
        memcpy(air->view, view, sizeof(air->view));
        glview_projection(air->proj);
    }
    if (!g_ncar || (in_mirror && !g_mirror_beams)) return 0;
#ifdef __ANDROID__
    /* Android GLES has no headlight projector implementation (gles_prog_projector is empty),
       so skip the projector pass to avoid white scenery in rain races with AI cars. */
    return 0;
#endif
    t0 = prof_now();
    for (i = 0; i < g_ncar; i++) {
        const Car *c = &g_car[i];
        Pick *pk = &pick[n];
        float dx, dy, dz, d2, corners[8][3];
        if (!beam_camera(c, &pk->cam)) continue;
        /* Within LODOut x the view's multiplier of the camera (spec_phares 6.3), and not wholly outside a side of the
           view. */
        dx = pk->cam.pos[0] - eye[0];
        dy = pk->cam.pos[1] - eye[1];
        dz = pk->cam.pos[2] - eye[2];
        d2 = dx * dx + dy * dy + dz * dz;
        if (d2 * bias > c->proj.lod_out * c->proj.lod_out) continue;
        beam_corners(&pk->cam, corners);
        if (track_points_out_of_view(corners, 8)) continue;
        pk->car = i;
        pk->key = c->watched ? 0.0f : d2;
        n++;
    }
    /* Max Headlights (0..256, 256): past it, the nearest first, the watched car's first of all. The console's own cap
       is the port's choice PORT_MAX_BEAMS (port.h). */
    most = (int)settings_value("Max Headlights", 256.0f);
    if (most < 0) most = 0;
    if (most > 256) most = 256;
    {
        int cap = (int)port_value(PORT_MAX_BEAMS);
        if (cap > 0 && cap < most) most = cap;
    }
    if (n > most) {
        for (i = 1; i < n; i++) {
            Pick t = pick[i];
            for (j = i; j > 0 && pick[j - 1].key > t.key; j--) pick[j] = pick[j - 1];
            pick[j] = t;
        }
        n = most;
    }
    if (n <= 0) {
        g_st.us += prof_now() - t0;
        return 0;
    }
    view_inverse(view, inv);
    /* The view's planes moved by +0.0008 and +0.01, as the game's pass sets them; depth tested, not written. */
    glview_projection_planes(glview_scene_near_plane() + 0.0008f, glview_scene_far_plane() + 0.01f, proj);
    shader_proj_frame(proj);
    gfx_depth_test(1);
    gfx_depth_write(0);
    gfx_depth_func(GFX_LEQUAL);
    gfx_blend(1);
    for (i = 0; i < n; i++) {
        const Car *c = &g_car[pick[i].car];
        const Cam *k = &pick[i].cam;
        LightsBeam b;
        float lw[3], le[3];
        memset(&b, 0, sizeof(b));
        b.car = c->id;
        b.dyn = c->proj.dyn && g_cars_lit;
        beam_planes(k, b.plane);
        if (c->id + 2 >= 0 && c->id + 2 < (int)(sizeof(g_beam_state) / sizeof(g_beam_state[0]))) {
            /* The projector's stopwatch: its lists are made again now, or kept. */
            BeamState *bs = &g_beam_state[c->id + 2];
            uint64_t now = thread_now_us();
            if (!bs->epoch || now - bs->stamp >= LIGHTS_REFRESH_US) {
                bs->stamp = now;
                bs->epoch++;
                memcpy(bs->plane, b.plane, sizeof(bs->plane));
                b.refresh = 1;
                g_st.refreshes++;
            }
            b.epoch = bs->epoch;
            memcpy(b.rplane, bs->plane, sizeof(b.rplane));
        } else {
            b.refresh = 1;
            memcpy(b.rplane, b.plane, sizeof(b.rplane));
        }
        beam_texture(k, &c->proj, inv, b.pp.tex);
        /* Towards the lamp, eye space: the view's rotation of -forward. */
        for (j = 0; j < 3; j++) lw[j] = -k->f[j];
        for (j = 0; j < 3; j++) le[j] = view[j] * lw[0] + view[4 + j] * lw[1] + view[8 + j] * lw[2];
        norm3(le);
        memcpy(b.pp.dir, le, sizeof(le));
        b.pp.dir[3] = 0;
        b.pp.alpha = 1.0f;
        b.tex = c->proj.tex;
        b.src = c->proj.src;
        b.dst = c->proj.dst;
        b.light = g_light;
        if (g_light) {
            /* ~Beam Light: each side's lamp's place, the car's up and forward axes in the view's eye space; one lamp's
               colour x its peak intensity x the eye's exposure; the stencil, the picture's smooth copy (spin.c
               beam_stencil) */
            Lamps l;
            car_lamps(c, &l);
            for (j = 0; j < 3; j++) {
                b.pp.lamp[j] = view[j] * l.head[0][0] + view[4 + j] * l.head[0][1] + view[8 + j] * l.head[0][2] + view[12 + j];
                b.pp.lamp2[j] = view[j] * l.head[1][0] + view[4 + j] * l.head[1][1] + view[8 + j] * l.head[1][2] + view[12 + j];
                b.pp.up[j] = view[j] * l.up[0] + view[4 + j] * l.up[1] + view[8 + j] * l.up[2];
                b.pp.fwd[j] = view[j] * l.fwd[0] + view[4 + j] * l.fwd[1] + view[8 + j] * l.fwd[2];
                b.pp.col[j] = car_colour(&c->proj)[j] * g_light_cd * g_exposure;
            }
            /* lamp2.w: 1 the stencil is the smooth copy, 0 the picture itself (no copy: its brightness held in the
               program) */
            b.pp.lamp2[3] = c->proj.stencil ? 1.0f : 0.0f;
            if (c->proj.stencil) b.tex = c->proj.stencil;
            b.pp.lamp[3] = l.hot;
            b.pp.up[3] = BEAM_GLARE;
            {
                /* Each lamp casts the picture from its own place: moved by its offset from the pair's middle, in the
                   picture's coordinates (spec_phares 6.2: u = 0.5 + 0.5 x / (z tan), v = 0.5 - 0.5 y / (z tan), x, y,
                   z on the projector's right, up and forward axes from its apex; z taken at its Pos, Offset away: the
                   almost parallel projection's, within 1 % over the ground it lights). The second lamp's is the
                   opposite. */
                float half[3], zt = c->proj.offset * k->tanh;
                for (j = 0; j < 3; j++) half[j] = 0.5f * (l.head[0][j] - l.head[1][j]);
                b.pp.fwd[3] = zt > 1e-3f ? -0.5f * dot3(half, k->r) / zt : 0.0f;
                b.pp.col[3] = zt > 1e-3f ? 0.5f * dot3(half, k->u) / zt : 0.0f;
            }
            if (air) air->car[air->n++] = pick[i].car;
        }
        {
            unsigned d, t;
            track_project(&b, &d, &t);
            g_st.track_draws += d;
            g_st.track_tris += t;
            if (b.dyn) {
                spin_project(&b, &d, &t);
                g_st.car_draws += d;
                g_st.car_tris += t;
            }
        }
        drawn++;
    }
    shader_unbind();
    gfx_cull(0);
    gfx_bind_vertices(0);
    gfx_bind_indices(0);
    gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
    g_st.beams += (unsigned)drawn;
    g_st.us += prof_now() - t0;
    return drawn;
}

float lights_tail_glint(void) {
    /* The wet look's glints (rfpc's sun_wet) go as the lamp's colour x its lobe's scale (2 on rough wet asphalt, its
       power 40) x reach^2 / d^2 far from it (the reach 25 m); as a light the pair gives exposure x 2 x 10 cd / d^2 x
       the lobe normalized ((40 + 8) / 8): the colour that matches. Before the choice: half the head lamps'. */
    return g_light ? g_exposure * 2.0f * TAIL_CD * (48.0f / 8.0f) / (2.0f * 25.0f * 25.0f) : 0.5f;
}

void lights_receiver_blend(const LightsBeam *lb, int blended) {
    if (lb->light) gfx_blend_func(blended ? GFX_SRC_ALPHA : GFX_ONE, GFX_ONE);
    else if (blended) gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
    else gfx_blend_func(lb->src, lb->dst);
}

/* ---- the beams in the air (~Beam In Air) ----
   Each of the two lamps of the main view's beams (of the 8 cars nearest the eye: 16 lamps, each side's at its own place)
   as a point source of the beam's profile: the dipped beam's vertical profile (above), across a soft cone of the
   stencil's half width about the car's forward; its light scattered toward the eye
   by the mist the weather adds (track_fog_mist: its droplets, by a two-term Henyey-Greenstein phase function, the
   usual fit of water droplets': 90 % forward with g = 0.8, 10 % backward with g = -0.3; a glow about the lamps one
   faces, a fainter veil in one's own beams, the "white wall" of a fog) and by the clear air's own
   molecules (Rayleigh: 1.16e-5 per m at 550 nm, its phase 3 / (16 pi) (1 + cos^2)), dimmed by the scene's whole fog
   on its way. Marched along the pixel's ray from the eye to the scene's depth, over the part in front of each lamp,
   within 150 m of it and inside its beam (under its cut-off's top, across its half width), in 16 steps spread by their
   angle seen from that lamp (equiangular: the 1 / r^2 of a point light cancelled, its noise with it), jittered per
   pixel. Shown as the surfaces are: the same exposure (radiance x pi x the scene's light per lux), the same curve. */
/* the cars whose lamps light the air (two each) */
#define AIR_LAMPS 8
#define AIR_REACH 150.0f
#define AIR_RAYLEIGH 1.16e-5f

static const char k_air[] =
    " float2 q = vE.xy;\n"
    " float3 rd = normalize(float3((q.x + SKY_ROW(34).z) / SKY_ROW(34).x, (q.y + SKY_ROW(34).w) / SKY_ROW(34).y, -1.0));\n"
    " float2 uv = q * 0.5 + 0.5;\n"
    " float2 du = float2(SKY_ROW(36).x + uv.x * SKY_ROW(36).z, SKY_ROW(36).y + (1.0 - uv.y) * SKY_ROW(36).w);\n"
    " float zd = SKY_TEX(du).r;\n"
    " float ts = zd >= 0.99999 ? 1e6 : SKY_ROW(35).y / ((zd * 2.0 - 1.0) + SKY_ROW(35).x) / max(-rd.z, 1e-4);\n"
    " float tmax = min(ts, SKY_ROW(33).w);\n"
    " float jit = frac(sin(dot(floor((q * 0.5 + 0.5) * SKY_ROW(37).xy * 2.0), float2(12.9898, 78.233))) * 43758.5453);\n"
    " float g = SKY_ROW(32).w;\n"
    " float gb = SKY_ROW(37).z;\n"
    " float gw = SKY_ROW(37).w;\n"
    " float3 L = float3(0.0, 0.0, 0.0);\n"
    " for (int i = 0; i < 8; i++) {\n"
    "  if (float(i) >= SKY_ROW(32).z) break;\n"
    "  float4 fw = SKY_ROW(i * 4 + 2);\n"
    "  float4 up = SKY_ROW(i * 4 + 3);\n"
    "  float3 rt = cross(fw.xyz, up.xyz);\n"
    /* each of the car's two lamps, each side's */
    "  for (int e = 0; e < 2; e++) {\n"
    "  float4 lp = SKY_ROW(i * 4 + e);\n"
    /* the part of the ray in front of the lamps: dot(rd t - lp, fw) > 0 */
    "  float a = dot(rd, fw.xyz);\n"
    "  float b = dot(lp.xyz, fw.xyz);\n"
    "  float t0 = 0.0;\n"
    "  float t1 = tmax;\n"
    "  if (a > 1e-4) t0 = max(t0, b / a); else if (a < -1e-4) t1 = min(t1, b / a); else if (b > 0.0) continue;\n"
    /* and within the reach of the lamps */
    "  float tc = dot(lp.xyz, rd);\n"
    "  float bb = dot(lp.xyz, lp.xyz) - tc * tc;\n"
    "  float rr = SKY_ROW(33).w * SKY_ROW(33).w;\n"
    "  if (bb >= rr) continue;\n"
    "  float hw = sqrt(rr - bb);\n"
    "  t0 = max(t0, tc - hw);\n"
    "  t1 = min(t1, tc + hw);\n"
    /* and inside the beam: under the cut-off (4 degrees above the lamps' horizontal: the glare zone's top) and within
       its half width each side */
    "  for (int pl = 0; pl < 3; pl++) {\n"
    "   float3 n = pl == 0 ? up.xyz - 0.07 * fw.xyz : (pl == 1 ? rt : -rt) - fw.w * fw.xyz;\n"
    "   float nd = dot(n, rd);\n"
    "   float nq = dot(n, lp.xyz);\n"
    "   if (nd > 1e-5) t1 = min(t1, nq / nd); else if (nd < -1e-5) t0 = max(t0, nq / nd); else if (nq < 0.0) t1 = -1.0;\n"
    "  }\n"
    "  if (t1 <= t0) continue;\n"
    /* equiangular samples about the lamps (the integrand goes as 1 / r^2: its noise cancelled) */
    "  float D = sqrt(max(bb, 0.0025));\n"
    "  float ta = atan((t0 - tc) / D);\n"
    "  float tb = atan((t1 - tc) / D);\n"
    "  float s = 0.0;\n"
    "  for (int k = 0; k < 16; k++) {\n"
    "   float t = tc + D * tan(lerp(ta, tb, (float(k) + jit) / 16.0));\n"
    "   float3 lv = rd * t - lp.xyz;\n"
    "   float r2 = max(dot(lv, lv), 0.04);\n"
    "   float f = dot(lv, fw.xyz);\n"
    "   if (f <= 0.0) continue;\n"
    "   float dr = -dot(lv, up.xyz);\n"
    "   float hz = sqrt(max(r2 - dr * dr, 1e-4));\n"
    "   float tn = dr / hz;\n"
    "   float vp = lerp(BEAM_GLARE * (1.0 - smoothstep(0.0, 0.07, -tn)), 1.0, smoothstep(0.0, 0.67 * up.w, tn)) * min(1.0, up.w / max(tn, up.w));\n"
    "   float hp = 1.0 - smoothstep(0.55 * fw.w, fw.w, abs(dot(lv, rt)) / f);\n"
    "   float r = sqrt(r2);\n"
    "   float c = dot(lv / r, -rd);\n"
    "   float ph = SKY_ROW(32).x * ((1.0 - gw) * (1.0 - g * g) / (12.566371 * pow(max(1.0 + g * g - 2.0 * g * c, 1e-4), 1.5)) +\n"
    "              gw * (1.0 - gb * gb) / (12.566371 * pow(max(1.0 + gb * gb - 2.0 * gb * c, 1e-4), 1.5))) +\n"
    "              AIR_RAYLEIGH * 0.0596831 * (1.0 + c * c);\n"
    "   s += vp * hp * ph * exp(-SKY_ROW(32).y * (r + t));\n"
    "  }\n"
    "  L += SKY_ROW(38 + i).rgb * (lp.w * s * (tb - ta) / (16.0 * D));\n"
    "  }\n"
    " }\n"
    " float3 x = L * 3.14159265;\n"
    " float4 o = float4(float3(1.0, 1.0, 1.0) - exp(-x), 1.0);\n";

size_t lights_air_text(char *out, size_t cap) {
    int n;
    if (!out || !cap) return 0;
    n = snprintf(out, cap, "#define BEAM_GLARE %.4f\n#define AIR_RAYLEIGH %.4g\n%s", (double)BEAM_GLARE,
                 (double)AIR_RAYLEIGH, k_air);
    return n < 0 ? 0 : (size_t)n < cap ? (size_t)n : cap - 1;
}

/* One picture's rows (sp: the cars' lamps and colours, rows 0 to 31 and 38 to 45; its projection, rows 34 and 35; the
   count, row 32): the AIR_LAMPS cars nearest its eye among those whose beams it drew. Their count. */
static int air_view_rows(const AirView *a, GfxSkyParams *sp) {
    int order[GAME_SLOTS + 1], n = 0, i, j, k;
    float d2[GAME_SLOTS + 1];
    for (i = 0; i < 32; i++) memset(sp->v[i], 0, sizeof(sp->v[i]));
    for (i = 38; i < 38 + AIR_LAMPS; i++) memset(sp->v[i], 0, sizeof(sp->v[i]));
    /* the nearest lamps first */
    for (i = 0; i < a->n; i++) {
        const Car *c = &g_car[a->car[i]];
        float d[3];
        for (k = 0; k < 3; k++) d[k] = c->pos[k] - a->eye[k];
        d2[i] = dot3(d, d);
        for (j = n; j > 0 && d2[order[j - 1]] > d2[i]; j--) order[j] = order[j - 1];
        order[j] = i;
        n++;
    }
    if (n > AIR_LAMPS) n = AIR_LAMPS;
    for (i = 0; i < n; i++) {
        const float *v = a->view;
        Lamps l;
        float f[3];
        car_lamps(&g_car[a->car[order[i]]], &l);
        for (k = 0; k < 3; k++) f[k] = l.fwd[k];
        /* rows 4 i and 4 i + 1: each side's lamp and its intensity; 4 i + 2: the forward and the half width's
           tangent; 4 i + 3: the up axis and the hot spot's tangent */
        for (j = 0; j < 3; j++) {
            sp->v[i * 4][j] = v[j] * l.head[0][0] + v[4 + j] * l.head[0][1] + v[8 + j] * l.head[0][2] + v[12 + j];
            sp->v[i * 4 + 1][j] = v[j] * l.head[1][0] + v[4 + j] * l.head[1][1] + v[8 + j] * l.head[1][2] + v[12 + j];
            sp->v[i * 4 + 2][j] = v[j] * f[0] + v[4 + j] * f[1] + v[8 + j] * f[2];
            sp->v[i * 4 + 3][j] = v[j] * l.up[0] + v[4 + j] * l.up[1] + v[8 + j] * l.up[2];
        }
        sp->v[i * 4][3] = sp->v[i * 4 + 1][3] = g_light_cd * g_exposure;
        sp->v[i * 4 + 2][3] = l.tan_w;
        sp->v[i * 4 + 3][3] = l.hot;
        /* row 38 + i: the car's lamps' colour (~Beam Colour From The Mod) */
        for (j = 0; j < 3; j++) sp->v[38 + i][j] = car_colour(&g_car[a->car[order[i]]].proj)[j];
    }
    /* the view's projection: x / -z = (ndc x + P8) / P0, y likewise; the depth's distance P14 / (ndc z + P10) */
    sp->v[34][0] = a->proj[0];
    sp->v[34][1] = a->proj[5];
    sp->v[34][2] = a->proj[8];
    sp->v[34][3] = a->proj[9];
    sp->v[35][0] = a->proj[10];
    sp->v[35][1] = a->proj[14];
    sp->v[32][2] = (float)n;
    return n;
}

void lights_air_draw(int views, const float *rect) {
    GfxSkyParams sp;
    int i, sw, sh, v, first, lamps = 0;
    float mist, fog_now, top = 0.0f;
    unsigned depth;
    uint64_t t0;
    static int tried, ok;
    if (!g_light || !g_air_count || views <= 0 || !port_on(PORT_BEAM_IN_AIR)) return;
    /* The frame's last `views` pictures are those of the main view just drawn, in their order (race.c main_views). */
    if (views > AIR_VIEWS) views = AIR_VIEWS;
    if ((unsigned)views > g_air_count) views = (int)g_air_count;
    first = (int)(g_air_count - (unsigned)views);
    for (v = 0, i = 0; v < views; v++) i += g_airv[(first + v) % AIR_VIEWS].n;
    if (!i) return;
    t0 = prof_now();
    mist = track_fog_mist(&fog_now);
    memset(&sp, 0, sizeof(sp));
    /* Drawn when the weather adds a mist to the clear air (dry and clear, the air's own glow would show only about the
       lamps one faces: the pass is not worth its cost) and when the most it can show (a lamp's peak seen 1 m from it,
       across 2 m of its beam, the phases' forward peaks) reaches half a level of the picture (not by day). */
    top = 2.0f * g_light_cd * g_exposure * 3.14159265f * 2.0f *
          (mist * (1.0f - AIR_GW) * (1.0f - AIR_G * AIR_G) / (12.566371f * powf(1.0f - AIR_G, 3.0f)) + AIR_RAYLEIGH * 0.119366f);
    if (mist < AIR_RAYLEIGH || top < 0.5f / 255.0f) {
        g_st.air_us += prof_now() - t0;
        return;
    }
    if (!tried) {
        tried = 1;
        ok = shader_sky_kind_ready(6);
        glview_log(ok ? "lights: the beams in the air ready (~Beam In Air)" : "lights: no beams in the air on this machine");
    }
    if (!ok) return;
    gfx_mark("beams in the air", -1);
    depth = gfx_screen_depth_copy();
    if (!depth) return;
    gfx_screen_size(&sw, &sh);
    sp.v[32][0] = mist;
    sp.v[32][1] = fog_now + AIR_RAYLEIGH;
    sp.v[32][3] = AIR_G;
    sp.v[37][2] = AIR_GB;
    sp.v[37][3] = AIR_GW;
    sp.v[33][3] = AIR_REACH;
    gfx_scissor(0, 0, 0, 0, 0);
    gfx_depth_test(0);
    gfx_depth_write(0);
    gfx_cull(0);
    gfx_blend(1);
    gfx_blend_func(GFX_ONE, GFX_ONE);
    /* Each picture with its own camera, over its own rectangle of the one depth's copy (the three views of SubViews:
       until 27 November 2026 the centre's camera was used across the whole screen). */
    for (v = 0; v < views; v++) {
        const AirView *a = &g_airv[(first + v) % AIR_VIEWS];
        float x = rect[v * 4], y = rect[v * 4 + 1], w = rect[v * 4 + 2], h = rect[v * 4 + 3];
        int n;
        if (!a->n || !(n = air_view_rows(a, &sp))) continue;
        /* the view in the depth's copy (row 0 the screen's top; the view's y from the screen's bottom) */
        sp.v[36][0] = x / (float)sw;
        sp.v[36][1] = ((float)sh - (y + h)) / (float)sh;
        sp.v[36][2] = w / (float)sw;
        sp.v[36][3] = h / (float)sh;
        /* the jitter's scale: the view's half size in pixels */
        sp.v[37][0] = w * 0.5f;
        sp.v[37][1] = h * 0.5f;
        gfx_viewport((int)x, (int)y, (int)w, (int)h);
        if (shader_sky_kind_bind(6, &sp, depth)) sky_screen_quad();
        lamps += n * 2;
    }
    shader_unbind();
    gfx_blend_func(GFX_SRC_ALPHA, GFX_INV_SRC_ALPHA);
    glview_end_scene();
    g_st.air_frames++;
    g_st.air_lamps += (unsigned)lamps;
    g_st.air_us += prof_now() - t0;
}

void lights_prof_line(char *out, size_t cap, int frames) {
    float f = frames > 0 ? 1.0f / (float)frames : 0.0f;
    snprintf(out, cap,
             "prof lights: %.2f beams/frame, their lists made again %.2f times/frame; receivers: track %.1f draws %.0f tris, cars %.1f "
             "draws %.0f tris; pass %.3f ms/frame (Max Headlights %d, Headlights On Cars %d; ~Max Beams %d, ~No Beams On Cars %d, "
             "~Beam Pieces %d); ~Beam Light %g cd, exposure %.3g per lux; ~Beam In Air %d: %u frames, %.1f lamps, %.3f ms/frame",
             (float)g_st.beams * f, (float)g_st.refreshes * f, (float)g_st.track_draws * f, (float)g_st.track_tris * f,
             (float)g_st.car_draws * f, (float)g_st.car_tris * f, (float)g_st.us / 1000.0f * f, (int)settings_value("Max Headlights", 256.0f),
             settings_value("Headlights On Cars", 1.0f) > 0.0f, (int)port_value(PORT_MAX_BEAMS), port_on(PORT_NO_BEAMS_ON_CARS),
             port_on(PORT_BEAM_PIECES), (double)port_value(PORT_BEAM_LIGHT), g_st.k_n ? (double)(g_st.k_sum / (float)g_st.k_n) : 0.0,
             port_on(PORT_BEAM_IN_AIR), g_st.air_frames, g_st.air_frames ? (double)g_st.air_lamps / (double)g_st.air_frames : 0.0,
             (double)g_st.air_us / 1000.0 * (double)f);
    memset(&g_st, 0, sizeof(g_st));
}
