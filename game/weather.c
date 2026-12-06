/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "weather.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "simmath.h" /* last: the C library's transcendental functions are poisoned after it */

/* The session's weather (spec_annexes_physique 6). Times in seconds; H, the time of day, in seconds after midnight;
   Omega = 2 pi / 86 400. */

#define DAY 86400.0
#define OMEGA (6.283185307179586 / DAY)

/* The weather's update and its frame run outside the game's world pass, from its frame (sub_5C3C80 -> sub_5C3730), with
   the x87 at Direct3D's 24 bits: every addition, subtraction, multiplication and division rounded to 24 bits of
   mantissa (spec_multicorps 23, 24). Their arguments, fields and constants are floats but Omega (a double, 2 pi /
   86 400) and the cosines (fcos: 64 bits whatever the precision, kept in the register): float arithmetic here, as on
   the console; a product by Omega is the float of the double product, and a cosine the double function of the 24-bit
   argument, its next operation's result rounded to a float. Within the rounding of a double rounded again (a 53-bit
   result on a 24-bit midpoint, about one operation in 2^29) and of the cosine's own (the x87's 64 bits against the
   port's double), the game's numbers on both machines. */
static float om24(float x) {
    return (float)((double)x * OMEGA);
}

/* Modes 0..3 (Sunny, Overcast, Raining, Monsoon): the daily air a + b (-cos(Omega (H - 4500))) and the conditions. */
static const float k_cycle[4][3] = {{20.5f, 6.5f, 0.30f}, {17.5f, 5.5f, 0.65f}, {15.0f, 5.0f, 0.82f}, {13.5f, 4.5f, 0.94f}};
/* The lateral table (spec 6.5): share of w_off - w_on at d = 0, 0.25 .. 3.75 m from the line. The driest band is at
   0.75 m. */
static const float k_lat[WEATHER_LAT] = {0.05f, 0.03f, 0.01f, 0.0f, 0.01f, 0.06f, 0.14f, 0.25f,
                                         0.37f, 0.50f, 0.63f, 0.75f, 0.86f, 0.94f, 0.99f, 1.00f};

static struct {
    int on;              /* restarted at least once */
    int mode;            /* 0..3 the daily cycle, 5 the block's steps */
    double start;        /* seconds after midnight */
    float scale;
    float cond0;         /* modes 0..3 */
    int nsteps;          /* modes 4/5: the block's start (t = 0) then its steps */
    WeatherStep step[WEATHER_STEPS + 1];
    WeatherState s;
    float countdown;
    double t;            /* the latest session time given */
    /* Outside the physics (spec_meteo): the steps read (the block's, or mode 4's chronology while its file is made)
       and the last step found; the session, the wet track flag (7.1), the parc ferme's flag (7.2, kept over the
       event), the projection's e (7.3). */
    const WeatherStep *st;
    int nst, cursor;
    int session, wetted, parc;
    float eps;
    unsigned seed;       /* the session's seed (WeatherSetup.seed) */
} g_w = {0, 0, 9.0 * 3600.0, 1.0f, 0.30f, 0, {{0, 0, 0}}, {0, 0, 0, 0, 20.0f, 21.5f, 0.30f, {0}, 0}, 1.0f, 0,
         0, 0, 0, 0, 0, 0, 0, 0};

/* The port's own draws (spec_annexes_physique 0: only the laws count): u uniform in [0, 1), nu centred normal. The
   sequence starts again from the session's seed at each restart (its historical start with seed 0). */
#define RNG_START 0x2545F491u
static unsigned g_rng = RNG_START;

static unsigned seed_state(unsigned seed) {
    unsigned x = seed;
    if (!seed) return RNG_START;
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x ? x : RNG_START;
}

static float rnd_u(unsigned *s) {
    unsigned x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x;
    return (float)(x >> 8) * (1.0f / 16777216.0f);
}

static float rnd_n(unsigned *s) {
    float a = rnd_u(s), b = rnd_u(s);
    if (a < 1e-7f) a = 1e-7f;
    return sqrtf(-2.0f * sim_logf(a)) * sim_cosf(6.2831853f * b);
}

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : v > hi ? hi : v;
}

/* Clouds and rain of the conditions (sub_5C2020): c <= 0.6 none; (0.6, 0.65] clouds 20 (c - 0.6); (0.65, 0.7]
   clouds; above, clouds and rain min(1, (c - 0.7) / 0.3). */
static void clouds_rain(float c, float *clouds, float *rain) {
    if (c <= 0.6f) {
        *clouds = 0;
        *rain = 0;
    } else if (c <= 0.65f) {
        *clouds = 20.0f * (c - 0.6f);
        *rain = 0;
    } else if (c <= 0.7f) {
        *clouds = 1.0f;
        *rain = 0;
    } else {
        *clouds = 1.0f;
        *rain = sim_fminf(1.0f, (c - 0.7f) / 0.3f);
    }
}

static void lat_table(WeatherState *s) {
    int k;
    for (k = 0; k < WEATHER_LAT; k++) s->lat[k] = s->wet_on + k_lat[k] * (s->wet_off - s->wet_on);
}

/* Air and conditions of the block's steps at weather time t: linear between the step at or before t and the next, the
   last one's after it (sub_5C3730, at 24 bits: float arithmetic). Before the first step, the line of the first two
   carried back, as the game's: its pointer starts at the first step and only the steps the time reaches move it on, so
   that an earlier time takes the first two (the 30 updates before the start, from -300 s, sub_5C6860). */
static void steps_at(float t, float *air, float *cond) {
    const WeatherStep *st = g_w.st ? g_w.st : g_w.step;
    int n = g_w.st ? g_w.nst : g_w.nsteps, i;
    if (n <= 0) {
        *air = 20.0f;
        *cond = 0;
        return;
    }
    if (n == 1) {
        *air = st[0].air;
        *cond = st[0].cond;
        return;
    }
    if (t >= st[n - 1].t) {
        *air = st[n - 1].air;
        *cond = st[n - 1].cond;
        return;
    }
    /* The step before t, from the last one found (the times only go forward but a replay or a restart may go back). */
    i = g_w.cursor > 0 && g_w.cursor < n - 1 ? g_w.cursor : 0;
    while (i > 0 && t < st[i].t) i--;
    while (i + 2 < n && t >= st[i + 1].t) i++;
    g_w.cursor = i;
    {
        /* The game's operations in its order: f = (t - t_a) / (t_b - t_a), air = (air_b - air_a) f + air_a,
           conditions = f (c_b - c_a) + c_a. */
        const WeatherStep *a = &st[i], *b = &st[i + 1];
        float f = b->t > a->t ? (t - a->t) / (b->t - a->t) : 1.0f;
        *air = (b->air - a->air) * f + a->air;
        *cond = f * (b->cond - a->cond) + a->cond;
    }
}

static double day_of(double t) {
    double h = fmod(g_w.start + t, DAY);
    return h < 0 ? h + DAY : h;
}

/* One update (sub_5C3730, spec 6.3) of dt_m seconds of weather time, at weather time t and hour h (s after midnight),
   with n vehicles: the game's operations in its order, at 24 bits (om24). */
static void update(float dt_m, float t, float h, int n) {
    WeatherState *s = &g_w.s;
    /* The daily law's cosine and the sun's term, both worked out first: -cos((h - 4500) Omega), and
       sigma = (1 - cos(Omega (h - 8100))) x 0.5 stored as a float. */
    double cday = -sim_cos((double)om24(h - 4500.0f));
    float sigma = ((float)(1.0 - sim_cos((double)om24(h - 8100.0f)))) * 0.5f, target, tp, air, c;
    /* 1. Air and conditions: a + b (-cos), as (-cos) x b + a. */
    if (g_w.mode <= 3) {
        const float *k = k_cycle[g_w.mode];
        air = (float)(cday * (double)k[1]) + k[0];
        c = g_w.cond0;
    } else {
        steps_at(t, &air, &c);
    }
    s->air = air;
    s->cond = c;
    /* 2. Clouds and rain. */
    clouds_rain(c, &s->clouds, &s->rain);
    /* 3, 4. The rain wets both to h at once; without rain the path dries with the cars and the track's heat, off the
       path with the heat only, never under h: w_on less (N K1 + T K2 + K1) dt_m, w_off less (T K2 + K1) dt_m, with the
       game's floats K1 = 1 / 86 400 and K2 = 0.1 / 86 400, T the track's temperature held at 0 or more. */
    tp = s->track >= 0 ? s->track : 0;
    if (s->rain > s->wet_on) {
        s->wet_on = s->rain;
    } else if (s->wet_on > 0) {
        s->wet_on = s->wet_on - ((float)n * 1.1574074e-5f + tp * 1.1574074e-6f + 1.1574074e-5f) * dt_m;
        if (s->wet_on < s->rain) s->wet_on = s->rain;
    }
    if (s->rain > s->wet_off) {
        s->wet_off = s->rain;
    } else if (s->wet_off > 0) {
        s->wet_off = s->wet_off - (tp * 1.1574074e-6f + 1.1574074e-5f) * dt_m;
        if (s->wet_off < s->rain) s->wet_off = s->rain;
    }
    /* 5. The lateral table. */
    lat_table(s);
    /* 7. Outside the physics: the wet track flag, and the parc ferme's from the qualifying on (spec_meteo 7.1, 7.2). */
    if (s->wet_off > 0) {
        g_w.wetted = 1;
        if (g_w.session >= 5) g_w.parc = 1;
    }
    /* 6. The track toward air + 1.5 - 3 (mean wetness) + 6 (1 - c) sun(H) + 0.1 N, the sun's term at its highest near
       14:15, with a 500 s time constant: target = (((w_on + w_off) x 0.5 x -3 + 1.5) + (1 - c) sigma x 6) + N x 0.1
       + air; under the float 499.99997 s, track = dt_m (target - track) x 0.002 + track, else the target. */
    target = (s->wet_on + s->wet_off) * 0.5f * -3.0f + 1.5f + (1.0f - c) * sigma * 6.0f + (float)n * 0.1f + air;
    if (dt_m < 499.99997f) {
        s->track = dt_m * (target - s->track) * 0.002f + s->track;
    } else {
        s->track = target;
    }
}

static void storms_prepare(float lightning_p, float thunder_p);

/* The air of the daily law of the modes 0..3 (k_cycle) at the conditions c, between the rows of the two modes around
   it (Sunny 0.30, Overcast 0.65, Raining 0.82, Monsoon 0.94), at the hour h (s after midnight). */
static float variable_air(float c, double h) {
    int r = c <= 0.65f ? 0 : c <= 0.82f ? 1 : 2;
    float f = (c - k_cycle[r][2]) / (k_cycle[r + 1][2] - k_cycle[r][2]);
    float a, b;
    f = clampf(f, 0, 1.0f);
    a = k_cycle[r][0] + f * (k_cycle[r + 1][0] - k_cycle[r][0]);
    b = k_cycle[r][1] + f * (k_cycle[r + 1][1] - k_cycle[r][1]);
    return (float)(a + b * -sim_cos(OMEGA * (h - 4500.0)));
}

/* The Variable weather's chronology (weather.h WEATHER_MODE_VARIABLE): 24 h of weather time in steps. Spells: 0 clear,
   1 fair (cumulus), 2 cloudy, 3 overcast, 4 drizzle, 5 rain, 6 downpour (the storms' rain); each spell's conditions
   about a target drawn in its band, the next spell drawn by the table (mostly a neighbour, now and then a front that
   jumps). Inside a wet spell the target is drawn again at each step with an even chance (the rain's intensity wanders:
   drizzle, showers, downpours); in a fair or cloudy spell a step may bring a shower (a cumulonimbus passing: the
   conditions toward 0.82 to 0.97 for one to three steps). The conditions glide half of the way to the target at each
   step, so that a change of spell takes two to four steps. The bands follow the game's law of the conditions
   (clouds_rain: rain from 0.70, full at 1.0; weather_class_of: Sunny under 0.6165, Overcast to 0.70, Raining to 0.88). */
static void variable_steps(void) {
    static const float k_lo[7] = {0.03f, 0.30f, 0.58f, 0.645f, 0.71f, 0.77f, 0.88f};
    static const float k_hi[7] = {0.28f, 0.56f, 0.64f, 0.70f, 0.77f, 0.88f, 0.99f};
    static const float k_next[7][7] = {{0, 0.55f, 0.20f, 0.10f, 0.05f, 0.05f, 0.05f},
                                       {0.30f, 0, 0.30f, 0.15f, 0.05f, 0.10f, 0.10f},
                                       {0.10f, 0.25f, 0, 0.25f, 0.15f, 0.15f, 0.10f},
                                       {0.05f, 0.10f, 0.20f, 0, 0.30f, 0.25f, 0.10f},
                                       {0, 0.10f, 0.20f, 0.25f, 0, 0.30f, 0.15f},
                                       {0, 0.05f, 0.20f, 0.20f, 0.20f, 0, 0.35f},
                                       {0, 0.10f, 0.20f, 0.15f, 0.15f, 0.40f, 0}};
    static const float k_first[7] = {0.22f, 0.24f, 0.16f, 0.12f, 0.09f, 0.10f, 0.07f};
    double t = 0, spell_end;
    float c, target, u = rnd_u(&g_rng), acc = 0;
    int spell = 6, n = 0, k, shower = 0;
    for (k = 0; k < 7; k++) {
        acc += k_first[k];
        if (u < acc) {
            spell = k;
            break;
        }
    }
    target = k_lo[spell] + rnd_u(&g_rng) * (k_hi[spell] - k_lo[spell]);
    c = target;
    spell_end = (15.0 + 45.0 * rnd_u(&g_rng)) * 60.0;
    while (n < WEATHER_STEPS + 1 && t <= DAY) {
        float aim;
        g_w.step[n].t = (float)t;
        g_w.step[n].cond = c;
        g_w.step[n].air = variable_air(c, day_of(t));
        n++;
        t += (3.0 + 4.0 * rnd_u(&g_rng)) * 60.0;
        if (t >= spell_end) {
            float v = rnd_u(&g_rng), a = 0;
            int next = spell;
            for (k = 0; k < 7; k++) {
                a += k_next[spell][k];
                if (v < a) {
                    next = k;
                    break;
                }
            }
            spell = next;
            target = k_lo[spell] + rnd_u(&g_rng) * (k_hi[spell] - k_lo[spell]);
            spell_end = t + (15.0 + 45.0 * rnd_u(&g_rng)) * 60.0;
            shower = 0;
        } else if (spell >= 4) {
            /* The rain's intensity wanders inside its band. */
            if (rnd_u(&g_rng) < 0.5f) target = k_lo[spell] + rnd_u(&g_rng) * (k_hi[spell] - k_lo[spell]);
        } else if (spell == 1 || spell == 2) {
            /* A shower passing over a fair or cloudy sky. */
            if (shower > 0) shower--;
            else if (rnd_u(&g_rng) < 0.12f) shower = 1 + (int)(rnd_u(&g_rng) * 3.0f);
        }
        aim = shower > 0 ? 0.82f + 0.15f * rnd_u(&g_rng) : target;
        /* Half of the way toward it, with a little scatter of its own. */
        c += 0.5f * (aim - c) + 0.02f * (rnd_u(&g_rng) - 0.5f);
        c = clampf(c, 0.02f, 0.99f);
    }
    g_w.nsteps = n;
}

void weather_restart(const WeatherSetup *su) {
    WeatherState *s = &g_w.s;
    int k, mode = su ? su->mode : 0;
    memset(s, 0, sizeof(*s));
    g_w.on = 1;
    /* Every draw of this session from its seed (the chronology, the storms, the projection's e). */
    g_w.seed = su ? su->seed : 0;
    g_rng = seed_state(g_w.seed);
    g_w.start = su ? su->start : 9.0 * 3600.0;
    g_w.scale = su ? su->scale : 1.0f;
    g_w.nsteps = 0;
    g_w.st = 0;
    g_w.nst = 0;
    g_w.cursor = 0;
    g_w.session = su ? su->session : 0;
    g_w.wetted = 0;
    if (!su || su->new_event) g_w.parc = 0;
    if (mode == WEATHER_MODE_VARIABLE) {
        /* The port's Variable weather: its chronology from time 0; the state of its first step, wet when it rains. */
        g_w.mode = WEATHER_MODE_VARIABLE;
        variable_steps();
        s->cond = g_w.step[0].cond;
        clouds_rain(s->cond, &s->clouds, &s->rain);
        s->wet_on = s->wet_off = s->rain;
        s->air = g_w.step[0].air;
        s->track = s->air + 1.5f;
    } else if ((mode == 4 || mode == 5) && su && su->have_block) {
        /* The GDB's block (spec 6.7): its start at time 0, then its steps. */
        const WeatherBlock *b = &su->block;
        int n = b->nsteps < WEATHER_STEPS ? b->nsteps : WEATHER_STEPS;
        g_w.mode = 5;
        g_w.step[0].t = 0;
        g_w.step[0].air = b->air;
        g_w.step[0].cond = b->cond;
        for (k = 0; k < n; k++) g_w.step[k + 1] = b->step[k];
        g_w.nsteps = n + 1;
        s->cond = b->cond;
        clouds_rain(b->cond, &s->clouds, &s->rain);
        s->wet_on = b->wet_on;
        s->wet_off = b->wet_off;
        s->air = b->air;
        s->track = b->track;
    } else if (mode == 4 || mode == 5) {
        /* 4 or 5 without a block (sub_5C6860 falls to the modes' switch, whose default is 0.30): one step at time 0,
           air 20, conditions 0.30, which the mode's interpolation of the steps keeps (sub_5C3730): the air stays at
           20 deg C (no daily law), clouds and rain 0; wetnesses 0, track 20. */
        g_w.mode = 5;
        g_w.step[0].t = 0;
        g_w.step[0].air = 20.0f;
        g_w.step[0].cond = 0.30f;
        g_w.nsteps = 1;
        s->cond = 0.30f;
        clouds_rain(s->cond, &s->clouds, &s->rain);
        s->wet_on = s->wet_off = s->rain;
        s->air = s->track = 20.0f;
    } else {
        /* Modes 0..3: one step at time 0, air 20, the mode's conditions; clouds and rain by them, both wetnesses at the
           rain, air and track 20. */
        g_w.mode = mode >= 0 && mode <= 3 ? mode : 0;
        g_w.cond0 = su && su->test_cond > 0 ? su->test_cond : k_cycle[g_w.mode][2];
        s->cond = g_w.cond0;
        clouds_rain(g_w.cond0, &s->clouds, &s->rain);
        s->wet_on = s->wet_off = s->rain;
        s->air = s->track = 20.0f;
    }
    lat_table(s);
    if (s->wet_off > 0) {
        g_w.wetted = 1;
        if (g_w.session >= 5) g_w.parc = 1;
    }
    /* Thirty updates of 10 s up to the start, one car: the track has gone 45 % of the way to its target. Their hour is the
       start's plus t, not taken modulo the day (sub_5C6860). */
    for (k = 0; k < 30; k++) {
        float t = -300.0f + 10.0f * (float)k;
        update(10.0f, t, (float)g_w.start + t, 1);
    }
    g_w.countdown = 1.0f;
    g_w.t = 0;
    /* The smoothed clouds start at the clouds (spec_meteo 3.7); the projection's e is drawn once per session. */
    s->clouds_s = s->clouds;
    g_w.eps = 0.05f * rnd_n(&g_rng);
    storms_prepare(su ? su->lightning_p : 1.0f, su ? su->thunder_p : 1.5f);
}

void weather_fixed(float air, float track, float rain, float wet_on, float wet_off) {
    WeatherState *s = &g_w.s;
    memset(s, 0, sizeof(*s));
    s->air = air;
    s->track = track;
    s->rain = rain;
    s->clouds = rain > 0 ? 1.0f : 0;
    s->wet_on = wet_on;
    s->wet_off = wet_off;
    s->clouds_s = s->clouds;
    lat_table(s);
    g_w.on = 0;
}

static int g_ev_n, g_ev_i;

/* The weather time of a session time and its hour as the game's frame works them out (sub_5C3C80, at 24 bits): the
   session clock (a double) x the scale, then the start (a float) added and the day taken off (fmod, exact). */
static float weather_t24(double session_t) {
    return (float)(session_t * (double)g_w.scale);
}

static float hour24(float t) {
    return fmodf(t + (float)g_w.start, 86400.0f);
}

int weather_frame(float frame_dt, double session_t, int cars) {
    int ran = 0;
    g_w.t = session_t;
    if (!g_w.on) return 0;
    /* sub_5C3C80: the countdown less the frame's time; under 0, an update of (1 - countdown) x the scale. */
    g_w.countdown -= frame_dt;
    if (g_w.countdown < 0) {
        float t = weather_t24(session_t);
        update((1.0f - g_w.countdown) * g_w.scale, t, hour24(t), cars);
        g_w.countdown = 1.0f;
        ran = 1;
    }
    /* The smoothed clouds (spec_meteo 3.2): r n + (1 - r) n with r = |dt| / (|dt| + countdown) while the countdown runs,
       so that they reach the clouds linearly by the next update. */
    if (g_w.countdown > 0) {
        float dt = fabsf(frame_dt), r = dt / (dt + g_w.countdown);
        g_w.s.clouds_s = r * g_w.s.clouds + (1.0f - r) * g_w.s.clouds_s;
    } else {
        g_w.s.clouds_s = g_w.s.clouds;
    }
    return ran;
}

void weather_view_time(double session_t) {
    g_w.t = session_t;
}

unsigned weather_seed(void) {
    return g_w.seed;
}

double weather_time(void) {
    return g_w.t * g_w.scale;
}

void weather_replay_seed(unsigned seed, int mode) {
    g_w.seed = seed;
    g_rng = seed_state(seed);
    if (mode == WEATHER_MODE_VARIABLE) {
        /* The chronology as the session drew it (its first draws), the replay's state left as it is. */
        g_w.mode = WEATHER_MODE_VARIABLE;
        g_w.st = 0;
        g_w.nst = 0;
        g_w.cursor = 0;
        variable_steps();
    } else if (mode >= 0 && mode <= 3) {
        g_w.mode = mode;
        g_w.cond0 = k_cycle[mode][2];
    }
}

/* ---- the replay's weather (spec_replay 10.6; sub_5C1D20, sub_5C23A0, sub_5C2470, sub_5C3C80 in a playback) ---- */

static void put_u16(unsigned char *p, unsigned v) {
    p[0] = (unsigned char)(v & 0xFF);
    p[1] = (unsigned char)(v >> 8);
}

static unsigned get_u16(const unsigned char *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8);
}

static int round_fpu(double v) {
    return (int)lrint(v);
}

void weather_pack(unsigned char out[14]) {
    const WeatherState *s = &g_w.s;
    const float share[4] = {s->clouds, s->rain, s->wet_on, s->wet_off};
    int k, a = round_fpu(s->air * 128.0), t = round_fpu(s->track * 128.0);
    /* The four shares x 65535, truncated as the game converts them; air and track x 128 rounded (16 bits each); a byte of
       the parc ferme's flag (bit 7) and the start of the day in quarters of an hour (rounded); the scale x 4 (rounded). */
    for (k = 0; k < 4; k++) put_u16(out + 2 * k, (unsigned)(int)(share[k] * 65535.0f) & 0xFFFFu);
    put_u16(out + 8, (unsigned)a & 0xFFFFu);
    put_u16(out + 10, (unsigned)t & 0xFFFFu);
    out[12] = (unsigned char)(((g_w.parc ? 1u : 0u) << 7) + (unsigned)round_fpu(g_w.start * 0.0011111111));
    out[13] = (unsigned char)round_fpu(g_w.scale * 4.0);
}

void weather_replay_state(const unsigned char in[14]) {
    WeatherState *s = &g_w.s;
    s->clouds = (float)get_u16(in) * 0.000015259022f;
    s->rain = (float)get_u16(in + 2) * 0.000015259022f;
    s->wet_on = (float)get_u16(in + 4) * 0.000015259022f;
    s->wet_off = (float)get_u16(in + 6) * 0.000015259022f;
    s->air = (float)(short)get_u16(in + 8) * 0.0078125f;
    s->track = (float)(short)get_u16(in + 10) * 0.0078125f;
    g_w.parc = in[12] >> 7;
    g_w.start = (double)(in[12] & 0x7F) * 900.0;
    g_w.scale = (float)in[13] * 0.25f;
    /* The smoothed clouds glide over 2 s when they are within 0.5 of the clouds, else they jump (the countdown at 0). */
    g_w.countdown = fabsf(s->clouds_s - s->clouds) <= 0.5f ? 2.0f : 0.0f;
    lat_table(s);
}

/* The server's state on a multiplayer client (spec_multijoueur 9.1; the game's class 1 subtype 4 applied live by
   sub_5C2470): the clouds, the rain, both wetnesses, the air, the track and the parc ferme's flag become the server's;
   the start and the scale stay those of the session's setup (they came with it exactly), and the client's own update
   goes on from there. The smoothed clouds glide when within 0.5 of the clouds, else jump (a client that joins). */
void weather_net_state(const unsigned char in[14]) {
    WeatherState *s = &g_w.s;
    s->clouds = (float)get_u16(in) * 0.000015259022f;
    s->rain = (float)get_u16(in + 2) * 0.000015259022f;
    s->wet_on = (float)get_u16(in + 4) * 0.000015259022f;
    s->wet_off = (float)get_u16(in + 6) * 0.000015259022f;
    s->air = (float)(short)get_u16(in + 8) * 0.0078125f;
    s->track = (float)(short)get_u16(in + 10) * 0.0078125f;
    g_w.parc = in[12] >> 7;
    if (s->wet_off > 0) g_w.wetted = 1;
    if (fabsf(s->clouds_s - s->clouds) > 0.5f) s->clouds_s = s->clouds;
    lat_table(s);
}

void weather_replay_frame(float dt) {
    /* No update in a playback: the countdown runs with the replay's time (up again when it goes back) and the smoothed
       clouds follow by its size. */
    float d = fabsf(dt);
    g_w.countdown -= dt;
    if (g_w.countdown > 0) {
        float r = d / (d + g_w.countdown);
        g_w.s.clouds_s = r * g_w.s.clouds + (1.0f - r) * g_w.s.clouds_s;
    } else {
        g_w.s.clouds_s = g_w.s.clouds;
    }
}

void weather_state(WeatherState *out) {
    if (out) *out = g_w.s;
}

float weather_clouds(void) {
    return g_w.s.clouds;
}

float weather_rain(void) {
    return g_w.s.rain;
}

float weather_wet_on(void) {
    return g_w.s.wet_on;
}

float weather_wet_off(void) {
    return g_w.s.wet_off;
}

float weather_air(void) {
    return g_w.s.air;
}

float weather_track(void) {
    return g_w.s.track;
}

float weather_lat_band(void) {
    float s = 0.0f;
    int k;
    /* the table's 15 intervals of 0.25 m, each the mean of its ends (it is read linearly between them), both sides */
    for (k = 0; k + 1 < WEATHER_LAT; k++) s += 0.25f * (2.0f - k_lat[k] - k_lat[k + 1]) * 0.5f;
    return 2.0f * s;
}

float weather_wet_at(float d) {
    float x = fabsf(d) * 4.0f;
    int k = (int)x;
    if (k >= WEATHER_LAT - 1) return g_w.s.lat[WEATHER_LAT - 1];
    return g_w.s.lat[k] + (x - (float)k) * (g_w.s.lat[k + 1] - g_w.s.lat[k]);
}

/* The hour as the game's frame keeps it at each frame (sub_5C3C80: the weather's +100, a float of 24 bits). */
double weather_day_seconds(void) {
    return hour24(weather_t24(g_w.t));
}

float weather_day_hours(void) {
    return (float)(weather_day_seconds() / 3600.0);
}

float weather_scale(void) {
    return g_w.scale;
}

double weather_start(void) {
    return g_w.start;
}

int weather_mode(void) {
    return g_w.mode;
}

float weather_scale_of(float raw) {
    if (!(raw > 0)) return 0;
    if (raw > 60.0f) raw = 60.0f;
    /* Truncated to the quarter (spec_meteo 2.1: floor(4 sigma) / 4). */
    return floorf(raw * 4.0f) * 0.25f;
}

/* A number of the text as a share (a percentage over 100), or a name of the list; -1 for neither. */
static float named_or_percent(const char *text, const char *const *names, const float *values, int n) {
    char buf[48];
    char *end;
    size_t len;
    double v;
    int k;
    if (!text) return -1.0f;
    while (*text && isspace((unsigned char)*text)) text++;
    len = strlen(text);
    if (len >= sizeof(buf)) len = sizeof(buf) - 1;
    memcpy(buf, text, len);
    buf[len] = 0;
    while (len > 0 && (isspace((unsigned char)buf[len - 1]) || buf[len - 1] == '"')) buf[--len] = 0;
    for (k = 0; k < n; k++) {
        if (strcasecmp(buf, names[k]) == 0) return values[k];
    }
    v = strtod(buf, &end);
    if (end == buf) return -1.0f;
    return (float)(v / 100.0);
}

float weather_conditions_of(const char *text) {
    static const char *const names[7] = {"Best", "Nice", "Clear", "Overcast", "Drizzle", "Rain", "Monsoon"};
    static const float values[7] = {0.03f, 0.30f, 0.60f, 0.65f, 0.73f, 0.85f, 0.97f};
    return named_or_percent(text, names, values, 7);
}

float weather_wetness_of(const char *text) {
    static const char *const names[5] = {"Dry", "Damp", "Wet", "Soaked", "Monsoon"};
    static const float values[5] = {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};
    return named_or_percent(text, names, values, 5);
}

/* ---- outside the physics (spec_meteo) ---- */

float weather_clouds_smooth(void) {
    return g_w.s.clouds_s;
}

int weather_track_wetted(void) {
    return g_w.wetted;
}

int weather_parc_lifted(void) {
    return g_w.parc;
}

int weather_class_of(float c) {
    return c < 0.6165f ? 0 : c < 0.70f ? 1 : c < 0.88f ? 2 : 3;
}

float weather_cond_now(void) {
    float air, c;
    if (g_w.mode <= 3) return g_w.cond0;
    steps_at(weather_t24(g_w.t), &air, &c);
    return c;
}

float weather_cond_ahead(float seconds) {
    const WeatherStep *st = g_w.st ? g_w.st : g_w.step;
    int n = g_w.st ? g_w.nst : g_w.nsteps, i;
    double t = g_w.t * g_w.scale + seconds;
    if (g_w.mode <= 3 || n <= 0) return weather_cond_now();
    /* The steps read from the first (the cursor stays the update's). */
    if (t <= st[0].t || n == 1) return st[0].cond;
    if (t >= st[n - 1].t) return st[n - 1].cond;
    for (i = 0; i + 1 < n && t >= st[i + 1].t; i++) {
    }
    if (!(st[i + 1].t > st[i].t)) return st[i + 1].cond;
    return st[i].cond + (float)((t - st[i].t) / (st[i + 1].t - st[i].t)) * (st[i + 1].cond - st[i].cond);
}

float weather_cond_projected(void) {
    double now = g_w.t * g_w.scale, end = now + (g_w.session == 7 ? 5400.0 : 3000.0);
    float lo = weather_cond_now(), hi = lo;
    int i;
    if (g_w.mode > 3) {
        for (i = 0; i < g_w.nsteps; i++) {
            float c = g_w.step[i].cond;
            if (g_w.step[i].t <= now || g_w.step[i].t > end) continue;
            if (c < lo) lo = c;
            if (c > hi) hi = c;
        }
    }
    return clampf(0.5f * (lo + hi) + g_w.eps, 0, 1.0f);
}

/* Storms (spec_meteo 5.2). */
#define STORM_EVENTS 1024
#define STORM_STEPS 720
static WeatherEvent g_ev[STORM_EVENTS];

static void storm_add(int kind, double t, float intensity) {
    if (g_ev_n >= STORM_EVENTS) return;
    g_ev[g_ev_n].kind = kind;
    g_ev[g_ev_n].t = t;
    g_ev[g_ev_n].intensity = intensity;
    g_ev[g_ev_n].file = 1 + (int)(rnd_u(&g_rng) * 3.0f) % 3;
    g_ev[g_ev_n].delay = -1.0f;
    g_ev_n++;
}

static void storms_prepare(float lightning_p, float thunder_p) {
    static float r[STORM_STEPS];
    float theta = 0.375f + 0.125f * rnd_n(&g_rng);
    double T;
    int k, any = 0, i;
    g_ev_n = g_ev_i = 0;
    /* 720 updates of 10 s (two hours of session) from a copy of the weather, given back after. */
    {
        WeatherState keep_s = g_w.s;
        int keep_wetted = g_w.wetted, keep_parc = g_w.parc, keep_cursor = g_w.cursor;
        for (k = 0; k < STORM_STEPS; k++) {
            float t = 10.0f * (float)k * g_w.scale;
            update(10.0f * g_w.scale, t, hour24(t), 1);
            r[k] = g_w.s.rain - theta;
            if (r[k] > 0) any = 1;
        }
        g_w.s = keep_s;
        g_w.wetted = keep_wetted;
        g_w.parc = keep_parc;
        g_w.cursor = keep_cursor;
    }
    if (!any) return;
    /* A cursor over the two hours by 2 + 2u s: near the rain over the threshold, a storm with the probability
       0.12 - 0.06 X, X the distance to the nearest such step over 300 s. */
    for (T = 0; T < 7200.0; T += 2.0 + 2.0 * rnd_u(&g_rng)) {
        float rho = 0, D = 1e9f, X, I;
        for (k = 0; k < STORM_STEPS; k++) {
            float d, q;
            if (!(r[k] > 0)) continue;
            d = (float)fabs(T - 10.0 * k);
            q = d > 0 ? sim_fminf(r[k] / d, 0.005f) : 0.005f;
            if (q > rho) rho = q;
            if (d < D) D = d;
        }
        if (!(rho > 0) || !(D < 300.0f)) continue;
        X = D / 300.0f;
        if (!(rnd_u(&g_rng) < 0.12f - 0.06f * X)) continue;
        I = sim_fminf(1.0f, 0.8f + 50.0f * rho - 0.3f * X - 0.35f * rnd_u(&g_rng));
        if (!(I > 0)) continue;
        {
            /* The same draws in the same order as before; the storm's two events then carry the delay between them. */
            int li = -1;
            if (rnd_u(&g_rng) < lightning_p - 0.5f * X && g_ev_n < STORM_EVENTS) {
                li = g_ev_n;
                storm_add(WEATHER_EV_LIGHTNING, T, I);
            }
            if (rnd_u(&g_rng) < thunder_p - 0.5f * X) {
                double tt = T + rnd_u(&g_rng) * (X + 1.0f) + 6.0f * X;
                int ti = g_ev_n;
                storm_add(WEATHER_EV_THUNDER, tt, I);
                if (li >= 0 && ti < g_ev_n) g_ev[li].delay = g_ev[ti].delay = (float)(tt - T);
            }
        }
    }
    /* In time order (insertion: the thunder of a storm may follow the next storm's lightning). */
    for (i = 1; i < g_ev_n; i++) {
        WeatherEvent e = g_ev[i];
        int j = i;
        while (j > 0 && g_ev[j - 1].t > e.t) {
            g_ev[j] = g_ev[j - 1];
            j--;
        }
        g_ev[j] = e;
    }
}

int weather_storm_next(double session_t, WeatherEvent *out) {
    if (!g_w.on || g_ev_i >= g_ev_n || g_ev[g_ev_i].t > session_t) return 0;
    if (out) *out = g_ev[g_ev_i];
    g_ev_i++;
    return 1;
}

int weather_storm_count(void) {
    return g_ev_n;
}

/* ---- mode 4: <track>weather.txt (spec_meteo 8) ---- */

static size_t text_add(char *out, size_t cap, size_t at, const char *fmt, ...) __attribute__((format(printf, 4, 5)));

static size_t text_add(char *out, size_t cap, size_t at, const char *fmt, ...) {
    va_list ap;
    int n;
    if (at >= cap) return cap;
    va_start(ap, fmt);
    n = vsnprintf(out + at, cap - at, fmt, ap);
    va_end(ap);
    if (n < 0 || (size_t)n >= cap - at) return cap;
    return at + (size_t)n;
}

size_t weather_random_text(float avg_temp, float avg_rain, const double start[8], unsigned seed, char *out, size_t cap) {
    static const char *const k_names[8] = {"TestDay", "Practice1", "Practice2", "Practice3", "Practice4", "Qualify", "Warmup", "Race"};
    const double span = 6.0 * DAY;
    int max_steps = (int)(span / 120.0) + 4, n = 0, s, order[8], i, j, k;
    WeatherStep *tl;
    WeatherState at[8];
    unsigned rs = seed ? seed : 0x9E3779B9u;
    float Tm = clampf(avg_temp, 0, 50.0f), cm = clampf(avg_rain, 0, 1.0f);
    float ec, vc, eT, vT = 0, B, c_prev = -1.0f;
    double t;
    size_t len = 0;
    if (!out || cap < 64) return 0;
    tl = malloc(sizeof(WeatherStep) * (size_t)max_steps);
    if (!tl) return 0;
    /* The chronology: two damped random walks, the conditions' and the temperature's (spec 8.1). */
    ec = clampf(0.4f * rnd_n(&rs), -1.0f, 1.0f);
    vc = clampf(0.4f * rnd_n(&rs) * 0.005625f, -0.1f, 0.1f);
    eT = clampf(5.0f * rnd_n(&rs), -12.5f, 12.5f);
    B = clampf(360.0f * rnd_n(&rs), -900.0f, 900.0f);
    for (t = 0; t < span && n < max_steps; n++) {
        double h = fmod(t, DAY);
        int day = h >= 8.0 * 3600.0 && h < 16.0 * 3600.0;
        float c = clampf(ec + cm, 0, 1.0f);
        if (c > 0.6f && c < 0.65f) c = c < 0.625f ? 0.60f : 0.65f;
        if (c_prev < 0) c_prev = c;
        tl[n].t = (float)t;
        tl[n].cond = c;
        tl[n].air = (Tm - 10.0f) + 10.0f * (float)sim_sin(3.14159265358979 * h / DAY) - 5.0f * (c_prev - 0.5f) + eT;
        c_prev = c;
        B = clampf(B, day ? -280.0f : -900.0f, day ? 280.0f : 900.0f);
        t += (day ? 400.0 : 1200.0) + B;
        vc = clampf(0.85f * (0.013f * rnd_n(&rs) + vc - 0.005625f * ec), -0.1f, 0.1f);
        ec = clampf(ec + vc, -1.0f, 1.0f);
        vT = clampf(0.9f * (0.19f * rnd_n(&rs) + vT - 0.0025f * eT), -2.0f, 2.0f);
        eT = clampf(eT + vT, -12.5f, 12.5f);
    }
    /* Each session's state at its start: the weather run by 10 s (one car) from 0 to it over the chronology, the
       sessions met in time order. The weather's own state is kept and given back. */
    for (i = 0; i < 8; i++) order[i] = i;
    for (i = 1; i < 8; i++) {
        for (j = i; j > 0 && start[order[j - 1]] > start[order[j]]; j--) {
            int x = order[j];
            order[j] = order[j - 1];
            order[j - 1] = x;
        }
    }
    {
        WeatherState keep = g_w.s;
        int keep_mode = g_w.mode, keep_wet = g_w.wetted, keep_parc = g_w.parc, keep_cursor = g_w.cursor, keep_nst = g_w.nst;
        const WeatherStep *keep_st = g_w.st;
        double keep_start = g_w.start;
        WeatherState *ws = &g_w.s;
        memset(ws, 0, sizeof(*ws));
        g_w.mode = 5;
        g_w.start = 0;
        g_w.st = tl;
        g_w.nst = n;
        g_w.cursor = 0;
        ws->cond = tl[0].cond;
        clouds_rain(ws->cond, &ws->clouds, &ws->rain);
        ws->wet_on = ws->wet_off = ws->rain;
        ws->air = tl[0].air;
        ws->track = ws->air + 1.5f;
        lat_table(ws);
        t = 0;
        for (i = 0; i < 8; i++) {
            double to = start[order[i]];
            if (to > span) to = span;
            for (; t + 10.0 <= to; t += 10.0) update(10.0f, (float)t, (float)day_of(t), 1);
            at[order[i]] = *ws;
        }
        g_w.s = keep;
        g_w.mode = keep_mode;
        g_w.start = keep_start;
        g_w.st = keep_st;
        g_w.nst = keep_nst;
        g_w.wetted = keep_wet;
        g_w.parc = keep_parc;
        g_w.cursor = keep_cursor;
    }
    /* The file (sub_5C39C0): a Weather block, each session's start and its following steps up to 1 500 min (test
       day, race) or 180 min (the others) in Minute sub-blocks. */
    len = text_add(out, cap, len, "Weather\n{\n");
    for (s = 0; s < 8; s++) {
        double limit = (s == 0 || s == 7 ? 1500.0 : 180.0) * 60.0;
        len = text_add(out, cap, len, "  %s\n  {\n", k_names[s]);
        len = text_add(out, cap, len, "    Conditions=%.2f\n    OnPathWetness=%.2f\n    OffPathWetness=%.2f\n", 100.0f * at[s].cond,
                       100.0f * at[s].wet_on, 100.0f * at[s].wet_off);
        len = text_add(out, cap, len, "    AmbientTemp=%.2f\n    TrackTemp=%.2f\n", at[s].air, at[s].track);
        for (k = 0; k < n; k++) {
            double m = (double)tl[k].t - start[s];
            if (m <= 0) continue;
            if (m > limit) break;
            len = text_add(out, cap, len, "    Minute=%.2f\n    {\n      Conditions=%.2f\n      AmbientTemp=%.2f\n    }\n", m / 60.0,
                           100.0f * tl[k].cond, tl[k].air);
        }
        len = text_add(out, cap, len, "  }\n");
    }
    len = text_add(out, cap, len, "}\n");
    free(tl);
    return len < cap ? len : 0;
}

/* One key of a session's block (in_step: inside a step's braces, or after a step line without braces). */
typedef struct TextBlock {
    WeatherBlock *b;
    int has_cond, has_on, has_off, has_air, has_track, step_open, step_braced;
    WeatherStep *cur;   /* the step being read; past WEATHER_STEPS, a spare whose values are dropped */
    WeatherStep spare;
} TextBlock;

static void text_key(TextBlock *tb, const char *key, const char *val, int in_braces) {
    WeatherBlock *b = tb->b;
    int in_step = tb->step_open && tb->cur && (in_braces || !tb->step_braced);
    float v;
    if (strcasecmp(key, "Minute") == 0 || strcasecmp(key, "Lap") == 0) {
        WeatherStep *st = b->nsteps < WEATHER_STEPS ? &b->step[b->nsteps] : &tb->spare;
        if (b->nsteps > 0) {
            *st = b->step[b->nsteps - 1];
        } else {
            st->air = tb->has_air ? b->air : 20.0f;
            st->cond = tb->has_cond ? b->cond : 0;
        }
        st->t = strtof(val, 0) * (strcasecmp(key, "Minute") == 0 ? 60.0f : 92.0f);
        if (b->nsteps < WEATHER_STEPS) b->nsteps++;
        tb->cur = st;
        tb->step_open = 1;
        tb->step_braced = 0;
    } else if (strcasecmp(key, "Conditions") == 0) {
        if ((v = weather_conditions_of(val)) < 0) return;
        if (in_step) tb->cur->cond = v;
        else b->cond = v, tb->has_cond = 1;
    } else if (strcasecmp(key, "AmbientTemp") == 0) {
        v = strtof(val, 0);
        if (in_step) tb->cur->air = v;
        else b->air = v, tb->has_air = 1;
    } else if (strcasecmp(key, "TrackTemp") == 0) {
        b->track = strtof(val, 0);
        tb->has_track = 1;
    } else if (strcasecmp(key, "TrackWetness") == 0) {
        if ((v = weather_wetness_of(val)) < 0) return;
        b->wet_on = b->wet_off = v;
        tb->has_on = tb->has_off = 1;
    } else if (strcasecmp(key, "OnPathWetness") == 0) {
        if ((v = weather_wetness_of(val)) < 0) return;
        b->wet_on = v;
        tb->has_on = 1;
    } else if (strcasecmp(key, "OffPathWetness") == 0) {
        if ((v = weather_wetness_of(val)) < 0) return;
        b->wet_off = v;
        tb->has_off = 1;
    }
}

int weather_text_block(const char *text, int session, WeatherBlock *out) {
    static const char *const k_names[8] = {"TestDay", "Practice1", "Practice2", "Practice3", "Practice4", "Qualify", "Warmup", "Race"};
    char names[4][40], pending[48] = "";
    const char *p = text;
    int depth = 0, found = 0, wx_seen = 0, ses_seen = 0;
    TextBlock tb;
    if (!text || !out || session < 0 || session > 7) return 0;
    memset(out, 0, sizeof(*out));
    memset(&tb, 0, sizeof(tb));
    tb.b = out;
    memset(names, 0, sizeof(names));
    while (*p) {
        char line[160], *c, *t, *eq;
        size_t n = 0;
        int mine;
        while (*p && *p != '\n' && *p != '\r') {
            if (n + 1 < sizeof(line)) line[n++] = *p;
            p++;
        }
        while (*p == '\n' || *p == '\r') p++;
        line[n] = 0;
        if ((c = strstr(line, "//")) != 0) *c = 0;
        t = line;
        while (*t == ' ' || *t == '\t') t++;
        for (c = t + strlen(t); c > t && (c[-1] == ' ' || c[-1] == '\t'); c--) c[-1] = 0;
        if (!*t) continue;
        mine = depth >= 2 && strcasecmp(names[0], "Weather") == 0 && strcasecmp(names[1], k_names[session]) == 0;
        if ((c = strchr(t, '{')) != 0) {
            *c = 0;
            if (*t) snprintf(pending, sizeof(pending), "%s", t);
            if (depth < 4) snprintf(names[depth], sizeof(names[0]), "%s", pending);
            /* The first child of a name only (sub_60D3A0, spec_circuits 9): a later Weather block, or a later block of the
               session in it, is read as no block. */
            if (depth == 0 && strcasecmp(names[0], "Weather") == 0) {
                if (wx_seen) names[0][0] = 0;
                wx_seen = 1;
            }
            if (depth == 1 && strcasecmp(names[0], "Weather") == 0 && strcasecmp(names[1], k_names[session]) == 0) {
                if (ses_seen) names[1][0] = 0;
                ses_seen = 1;
            }
            if (depth == 2 && mine && tb.step_open) tb.step_braced = 1;
            depth++;
            pending[0] = 0;
            continue;
        }
        if (strchr(t, '}')) {
            if (depth == 3 && mine && tb.step_braced) tb.step_open = tb.step_braced = 0;
            if (depth > 0) depth--;
            continue;
        }
        if (!(eq = strchr(t, '='))) {
            snprintf(pending, sizeof(pending), "%s", t);
            continue;
        }
        *eq = 0;
        if (mine && (depth == 2 || depth == 3)) {
            char *key = t, *val = eq + 1;
            for (c = key + strlen(key); c > key && (c[-1] == ' ' || c[-1] == '\t'); c--) c[-1] = 0;
            while (*val == ' ' || *val == '\t') val++;
            text_key(&tb, key, val, depth == 3);
            found = 1;
        }
    }
    if (!found) return 0;
    /* Start values as the GDB's block (spec_annexes_physique 6.7). */
    if (!tb.has_cond) out->cond = 0;
    if (!tb.has_air) out->air = 20.0f;
    if (!tb.has_track) out->track = out->air + 1.5f;
    if (out->wet_on > out->wet_off) out->wet_off = out->wet_on;
    return 1;
}

double weather_clock_of(const char *text) {
    double v[3] = {0, 0, 0};
    int k;
    if (!text) return -1.0;
    for (k = 0; k < 3; k++) {
        char *end;
        while (*text == ' ' || *text == '\t') text++;
        v[k] = strtod(text, &end);
        if (end == text) {
            if (k == 0) return -1.0;
            break;
        }
        text = end;
        if (*text != ':') {
            k++;
            break;
        }
        text++;
    }
    return v[0] * 3600.0 + v[1] * 60.0 + v[2];
}
