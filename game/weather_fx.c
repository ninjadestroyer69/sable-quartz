/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "weather_fx.h"

#include "common.h"
#include "fsutil.h"
#include "lang.h"
#include "plat.h"
#include "prof.h"
#include "port.h"
#include "settings.h"
#include "sky.h"
#include "sound.h"
#include "track.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#define CARS 128
/* The safety car's headlights (spec_phares 3: the AI's rule). */
#define SC_SLOT (CARS - 1)

static struct {
    int on;
    float theta[CARS], period[CARS];
    unsigned char head[CARS];
    float wet_on_said;
    int wet_said;
    int lightning, thunder, thunder_missing;
    char *m4_text;
    char m4_path[PATH_CAP];
    int m4_ok;
    /* The mode 4 file's draw: its seed and what it was made from (wfx_mode4_again makes it again from another seed). */
    unsigned m4_seed;
    char m4_root[PATH_CAP], m4_gdb[PATH_CAP];
    const Rfm *m4_rfm;
    char status[400];
} g_fx = {0};

static unsigned g_rs = 0x3C6EF372u;

static float rnd_u(void) {
    unsigned x = g_rs;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rs = x;
    return (float)(x >> 8) * (1.0f / 16777216.0f);
}

static float rnd_n(void) {
    float a = rnd_u(), b = rnd_u();
    if (a < 1e-7f) a = 1e-7f;
    return sqrtf(-2.0f * logf(a)) * cosf(6.2831853f * b);
}

void wfx_session(int cars) {
    int i;
    (void)cars;
    g_fx.on = 1;
    for (i = 0; i < CARS; i++) {
        g_fx.theta[i] = 0.01f + 0.14f * rnd_u();
        g_fx.period[i] = 0.67f * (1.0f + rnd_n() / 32.0f);
        if (g_fx.period[i] < 0.34f) g_fx.period[i] = 0.34f;
        g_fx.head[i] = 0;
    }
    g_fx.wet_on_said = weather_wet_on();
    g_fx.wet_said = g_fx.wet_on_said > 0.03f;
    sound_set_wet(g_fx.wet_said);
    g_fx.lightning = g_fx.thunder = g_fx.thunder_missing = 0;
    /* The port's weather sounds: the rain's file, the thunders when this session has storms. */
    sound_weather_session(weather_storm_count() > 0);
}

static void (*g_storm_hook)(int kind, float intensity);

void wfx_set_storm_hook(void (*hook)(int kind, float intensity)) {
    g_storm_hook = hook;
}

void wfx_storm(int kind, float intensity, int file, float delay) {
    /* The game sends its storms' events through its messages, which its replay records (spec_replay 10.6). */
    if (g_storm_hook) g_storm_hook(kind, intensity);
    if (kind == WEATHER_EV_LIGHTNING) {
        /* 1.255 sets its flash to intensity / 255 and clears it at the next frame; nothing reads it. The port's sky
           (sky.h) draws the bolt, as far as its thunder's delay says. */
        g_fx.lightning++;
        sky_lightning(intensity, delay);
    } else if (kind == WEATHER_EV_THUNDER) {
        /* The port's sounds (~Weather Sounds): the bolt's distance from the delay (sound at 343 m/s; a thunder whose
           lightning was not drawn is far); else the game's files, which no installation has. */
        int ok = port_on(PORT_WEATHER_SOUNDS) ? sound_weather_thunder(delay >= 0 ? fmaxf(400.0f, 343.0f * delay) : 8000.0f, intensity)
                                              : sound_thunder(file, intensity);
        if (ok) g_fx.thunder++;
        else g_fx.thunder_missing++;
    }
}

void wfx_frame(float dt, double t, int ai_count) {
    uint64_t t0 = prof_now();
    float on = weather_wet_on(), wbar = 0.5f * (on + weather_wet_off()), br, L;
    int i, req;
    WeatherEvent ev;
    (void)dt;
    if (!g_fx.on) return;
    /* Wet sounds, at a move of w_on over 0.01 (spec 5.1). */
    if (fabsf(on - g_fx.wet_on_said) > 0.01f) {
        g_fx.wet_on_said = on;
        if ((on > 0.03f) != g_fx.wet_said) {
            g_fx.wet_said = on > 0.03f;
            sound_set_wet(g_fx.wet_said);
        }
    }
    /* The storms' events (spec 5.2). */
    while (weather_storm_next(t, &ev)) wfx_storm(ev.kind, ev.intensity, ev.file, ev.delay);
    /* The port's rain sound (~Weather Sounds). */
    sound_weather_rain(weather_rain());
    /* AI headlights (spec_phares 3.1; spec_meteo 6.4), r = 0 (the field is never written: spec_phares 3.2): L = 0.94.
       The safety car is a car of the AI: the same rule, its own state (slot SC_SLOT). The rule's last step, off while the
       engine stands still at the car's place, is wfx_ai_force_off (race.c). */
    br = track_brightness();
    req = track_headlights_required();
    L = 0.94f;
    for (i = 0; i < CARS; i++) {
        if (i >= ai_count && i != SC_SLOT) continue;
        if ((br < L && req) || wbar > 0) g_fx.head[i] = 1;
        else if (br > L + 0.03f && wbar == 0) g_fx.head[i] = 0;
    }
    prof_add(PROF_WEATHER_FX, prof_now() - t0);
}

int wfx_rain_light(int car, double t, int forced) {
    float wbar = 0.5f * (weather_wet_on() + weather_wet_off());
    if (!g_fx.on || car < 0 || car >= CARS) return 0;
    if (!forced && !(wbar > g_fx.theta[car])) return 0;
    return fmod(t < 0 ? 0 : t, (double)g_fx.period[car]) < 0.335;
}

int wfx_ai_headlights(int ai) {
    return g_fx.on && ai >= 0 && ai < CARS && g_fx.head[ai];
}

void wfx_ai_force_off(int ai) {
    if (ai >= 0 && ai < CARS) g_fx.head[ai] = 0;
}

int wfx_sc_headlights(void) {
    return g_fx.on && g_fx.head[SC_SLOT];
}

int wfx_monitor_text(const char *kind, int imperial, char *out, size_t cap) {
    static const char *const k_class[4] = {"Sunny", "Overcast", "Raining", "Monsoon"};
    if (!kind || !out || !cap || strncmp(kind, "APP_TEXTVALUE_WEATHER", 21) != 0) return 0;
    kind += 21;
    if (!g_fx.on) return 0;
    if (strcmp(kind, "AMBIENTTEMP") == 0 || strcmp(kind, "TRACKTEMP") == 0) {
        int track = kind[0] == 'T';
        float c = track ? weather_track() : weather_air(), v = imperial ? (c + 40.0f) * 1.8f - 40.0f : c;
        float wbar = 0.5f * (weather_wet_on() + weather_wet_off());
        char wet[40] = "";
        /* The game's texts (sub_4E03B0, sub_4E0450): "%d %s" with "C." / "F." through the dictionary, the value + 0.5
           cut to an integer; the track's adds " (%s)" when wet: the text of "Wet", else that of "Wet Compound", else
           "Wet" itself. */
        if (track && wbar > 0.05f) {
            const char *t = lang_tr("Wet");
            if (strcmp(t, "Wet") == 0) t = lang_tr("Wet Compound");
            if (strcmp(t, "Wet Compound") == 0) t = "Wet";
            snprintf(wet, sizeof(wet), " (%s)", t);
        }
        snprintf(out, cap, "%d %s%s", (int)(v + 0.5f), lang_tr(imperial ? "F." : "C."), wet);
        return 1;
    }
    if (strcmp(kind, "CURRENT") == 0) {
        str_copy(out, cap, k_class[weather_class_of(weather_cond_now())]);
        return 1;
    }
    if (strcmp(kind, "PROJECTED") == 0) {
        str_copy(out, cap, k_class[weather_class_of(weather_cond_projected())]);
        return 1;
    }
    return 0;
}

/* ---- mode 4 ---- */

static double session_abs_start(int s, const Rfm *rfm) {
    static const char *const ses[8] = {"TestDay", "Practice1", "Practice2", "Practice3", "Practice4", "Qualify", "Warmup", "Race"};
    static const char *const days[4] = {"Thursday", "Friday", "Saturday", "Sunday"};
    char key[32], v[72] = "";
    double start = 12.0 * 3600.0, c;
    int day = 0, k;
    /* Day: Thursday 1, Friday 2, Saturday 3, Sunday 4, else 0 (the GDB, then the rFm's DefaultScoring). */
    snprintf(key, sizeof(key), "%sDay", ses[s]);
    if (!track_gdb_text(key, v, sizeof(v)) && rfm) str_copy(v, sizeof(v), rfm->ses_day[s]);
    for (k = 0; k < 4; k++) {
        if (strncasecmp(v, days[k], strlen(days[k])) == 0) day = k + 1;
    }
    snprintf(key, sizeof(key), "%sStart", ses[s]);
    v[0] = 0;
    if (!track_gdb_text(key, v, sizeof(v)) && rfm) str_copy(v, sizeof(v), rfm->ses_start[s]);
    if ((c = weather_clock_of(v)) >= 0) start = c;
    if (s == 0 || s == 7) {
        float m = settings_value("RaceStartingTime", -1.0f);
        if (m >= 0 && m < 1440.0f) start = (double)(int)m * 60.0;
    }
    return day * 86400.0 + start;
}

static int mode4_make(const char *root, const char *gdb_path, const Rfm *rfm, unsigned seed);

int wfx_mode4_prepare(const char *root, const char *gdb_path, const Rfm *rfm) {
    return mode4_make(root, gdb_path, rfm, (unsigned)thread_now_us() | 1u);
}

unsigned wfx_mode4_seed(void) {
    return g_fx.m4_ok ? g_fx.m4_seed : 0;
}

/* The mode 4 file drawn again from a given seed (a multiplayer client takes the server's: the same file, so the same
   weather's steps, on both machines), from what the last one was made from. */
int wfx_mode4_again(unsigned seed) {
    char root[PATH_CAP], gdb[PATH_CAP];
    if (!g_fx.m4_gdb[0] || !seed) return 0;
    str_copy(root, sizeof(root), g_fx.m4_root);
    str_copy(gdb, sizeof(gdb), g_fx.m4_gdb);
    return mode4_make(root, gdb, g_fx.m4_rfm, seed);
}

static int mode4_make(const char *root, const char *gdb_path, const Rfm *rfm, unsigned seed) {
    const size_t cap = 160 * 1024;
    double start[8];
    char dir[PATH_CAP];
    size_t len;
    int s;
    free(g_fx.m4_text);
    g_fx.m4_text = 0;
    g_fx.m4_ok = 0;
    g_fx.m4_path[0] = 0;
    if (!gdb_path) return 0;
    g_fx.m4_seed = seed;
    str_copy(g_fx.m4_root, sizeof(g_fx.m4_root), root ? root : "");
    str_copy(g_fx.m4_gdb, sizeof(g_fx.m4_gdb), gdb_path);
    g_fx.m4_rfm = rfm;
    for (s = 0; s < 8; s++) start[s] = session_abs_start(s, rfm);
    g_fx.m4_text = malloc(cap);
    if (!g_fx.m4_text) return 0;
    len = weather_random_text(track_gdb_value("Average Day Temp", 25.0f), track_gdb_value("Average Rain", 0.30f), start, seed,
                              g_fx.m4_text, cap);
    if (!len) {
        free(g_fx.m4_text);
        g_fx.m4_text = 0;
        return 0;
    }
    /* <LogDir>weather.txt (sub_5C6860: "%sweather.txt" with the log folder, the one of trace.txt and results.xml): one
       file, written again at each track's load; the port's under its own folder for the game's (plat_own_root), never
       the game's UserData. */
    {
        char rel[160], *c;
        const char *base = plat_own_root(root);
        size_t n;
        rfm_config_value(root, "LogDir", "UserData\\Log\\", rel, sizeof(rel));
        for (c = rel; *c; c++) {
            if (*c == '\\') *c = '/';
        }
        while (rel[0] == '/') memmove(rel, rel + 1, strlen(rel));
        n = strlen(rel);
        if (n && rel[n - 1] == '/') rel[n - 1] = 0;
        if (!rel[0] || !resolve_from(base, rel, dir, sizeof(dir))) snprintf(dir, sizeof(dir), "%s/%s", base, rel);
    }
    make_dirs(dir);
    snprintf(g_fx.m4_path, sizeof(g_fx.m4_path), "%s/weather.txt", dir);
    write_file(g_fx.m4_path, g_fx.m4_text, len);
    /* Read back from the file as the game does (from memory when it could not be written). */
    {
        uint8_t *data = 0;
        size_t size = 0;
        if (read_file(g_fx.m4_path, &data, &size) && size > 0) {
            char *t = realloc(data, size + 1);
            if (t) {
                t[size] = 0;
                free(g_fx.m4_text);
                g_fx.m4_text = t;
            } else {
                free(data);
            }
        }
    }
    g_fx.m4_ok = 1;
    return 1;
}

int wfx_mode4_block(int session, WeatherBlock *out) {
    if (!g_fx.m4_ok || !g_fx.m4_text) return 0;
    return weather_text_block(g_fx.m4_text, session, out);
}

const char *wfx_status(void) {
    int i, heads = 0;
    for (i = 0; i < CARS; i++) heads += g_fx.head[i];
    snprintf(g_fx.status, sizeof(g_fx.status),
             "weather outside the physics: storms %d (lightning %d, thunder played %d, files missing %d), sounds %s, AI headlights %d, rain light threshold/period player %.3f/%.3f, mode 4 %s",
             weather_storm_count(), g_fx.lightning, g_fx.thunder, g_fx.thunder_missing, g_fx.wet_said ? "wet" : "dry", heads, g_fx.theta[0],
             g_fx.period[0], g_fx.m4_ok ? g_fx.m4_path : "-");
    return g_fx.status;
}
