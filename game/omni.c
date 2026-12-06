/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "omni.h"

#include "common.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* The scene's lights (spec_eclairage 1): every type kept, in the SCN's order (the game's list of the scene). Installed
   scenes have at most 70; the table holds more. */
#define LIGHTS_MAX 512

typedef struct Light {
    char name[16];   /* upper case, 15 characters as the game keeps */
    int type;
    float pos[3];
    float range;
    float col[3];    /* colour x Intensity^2 (spec 3.2) */
    float intensity;
    int on;
    int moveable;
    float eye[3];    /* position in the current view's eye space (omni_view) */
} Light;

static Light *g_light;
static int g_count, g_omni, g_live;
static unsigned g_epoch = 1;
static float g_sun_i = 1.0f;
static int g_sun_set;

/* The night lamps' state (spec 5): -1 at a session's start, then the last state all the lamps reached; the clock of
   the last frame it held; the threshold. */
static int g_night_state = -1;
static double g_night_since;
static float g_night_threshold = 0.825f;
static unsigned g_night_switches;

void omni_clear(void) {
    free(g_light);
    g_light = 0;
    g_count = g_omni = g_live = 0;
    g_sun_i = 1.0f;
    g_sun_set = 0;
    g_epoch++;
    g_night_state = -1;
    g_night_switches = 0;
}

static void set_on(Light *l, int on) {
    on = on != 0;
    if (l->on == on) return;
    l->on = on;
    if (l->type == OMNI_OMNI) {
        g_live += on ? 1 : -1;
        g_epoch++;
    }
}

void omni_scene_light(const char *name, int type, const float pos[3], const float color[3], float range, float intensity, int active,
                      int moveable) {
    Light *l;
    int k;
    if (type != OMNI_DIRECTIONAL && type != OMNI_OMNI && type != OMNI_VOLUME && type != OMNI_SPOT) return;
    if (type == OMNI_DIRECTIONAL && !g_sun_set) {
        /* The first directional takes the scene's default one's place: the time of day drives it and the materials take
           its intensity (spec 1.1, 7). */
        g_sun_i = intensity;
        g_sun_set = 1;
    }
    if (!g_light) g_light = calloc(LIGHTS_MAX, sizeof(Light));
    if (!g_light || g_count >= LIGHTS_MAX) return;
    l = &g_light[g_count++];
    memset(l, 0, sizeof(*l));
    str_copy(l->name, sizeof(l->name), name ? name : "");
    for (k = 0; l->name[k]; k++) l->name[k] = (char)toupper((unsigned char)l->name[k]);
    l->type = type;
    for (k = 0; k < 3; k++) {
        l->pos[k] = pos ? pos[k] : 0.0f;
        /* The colour already x its intensity, then once more (sub_5EE120, sub_5EE1D0). */
        l->col[k] = (color ? color[k] : 0.0f) * intensity * intensity;
    }
    l->range = range;
    l->intensity = intensity;
    l->moveable = moveable != 0;
    if (type == OMNI_OMNI) g_omni++;
    set_on(l, active);
    g_epoch++;
}

int omni_take(const char *name) {
    static const int order[2] = {OMNI_DIRECTIONAL, OMNI_OMNI};
    char up[64];
    int i, t;
    str_copy(up, sizeof(up), name ? name : "");
    for (i = 0; up[i]; i++) up[i] = (char)toupper((unsigned char)up[i]);
    for (t = 0; t < 2; t++) {
        for (i = 0; i < g_count; i++) {
            Light *l = &g_light[i];
            if (l->type != order[t] || strcmp(l->name, up) != 0) continue;
            if (l->type != OMNI_OMNI) return 0;
            set_on(l, 0);
            g_omni--;
            memmove(l, l + 1, (size_t)(g_count - i - 1) * sizeof(Light));
            g_count--;
            g_epoch++;
            return 1;
        }
    }
    return 0;
}

float omni_sun_intensity(void) {
    return g_sun_i;
}

int omni_count(void) {
    return g_omni;
}

int omni_live(void) {
    return g_live;
}

unsigned omni_epoch(void) {
    return g_epoch;
}

/* A candidate and its squared distance (sorting the nearest). */
typedef struct Cand {
    float d2;
    short id;
} Cand;

static int touches(const Light *l, const float c[3], float r, float *d2_out) {
    float d2 = 0.0f, s = l->range + r;
    int k;
    for (k = 0; k < 3; k++) {
        float x = l->pos[k] - c[k];
        d2 += x * x;
    }
    *d2_out = d2;
    return s * s >= d2;
}

/* Stable insertion sort by the squared distance (the game's qsort leaves equal distances in no given order). */
static void by_distance(Cand *c, int n) {
    int i, j;
    for (i = 1; i < n; i++) {
        Cand t = c[i];
        for (j = i; j > 0 && c[j - 1].d2 > t.d2; j--) c[j] = c[j - 1];
        c[j] = t;
    }
}

static void keep(Cand *c, int n, OmniList *out) {
    int i;
    if (n > OMNI_LIST) by_distance(c, n);
    out->n = n > OMNI_LIST ? OMNI_LIST : n;
    for (i = 0; i < out->n; i++) out->id[i] = c[i].id;
}

void omni_list_for(const float c[3], float r, OmniList *out) {
    Cand cand[LIGHTS_MAX];
    int i, n = 0;
    out->n = 0;
    if (!g_live) return;
    for (i = 0; i < g_count; i++) {
        const Light *l = &g_light[i];
        float d2;
        if (l->type != OMNI_OMNI || !l->on) continue;
        if (!touches(l, c, r, &d2)) continue;
        cand[n].d2 = l->moveable ? d2 + 1000000.0f : d2;
        cand[n].id = (short)i;
        n++;
    }
    keep(cand, n, out);
}

int omni_candidates(const float c[3], float r, short *ids, int cap) {
    int i, n = 0;
    for (i = 0; i < g_count; i++) {
        float d2;
        if (g_light[i].type != OMNI_OMNI || !touches(&g_light[i], c, r, &d2)) continue;
        if (n < cap) ids[n] = (short)i;
        n++;
    }
    return n;
}

void omni_list_from(const short *cand, int n, const float c[3], OmniList *out) {
    Cand on[LIGHTS_MAX];
    int i, m = 0;
    out->n = 0;
    if (!g_live) return;
    for (i = 0; i < n; i++) {
        const Light *l = &g_light[cand[i]];
        float d2 = 0.0f;
        int k;
        if (!l->on) continue;
        for (k = 0; k < 3; k++) {
            float x = l->pos[k] - c[k];
            d2 += x * x;
        }
        on[m].d2 = l->moveable ? d2 + 1000000.0f : d2;
        on[m].id = cand[i];
        m++;
    }
    keep(on, m, out);
}

void omni_view(const float v[16]) {
    int i;
    for (i = 0; i < g_count; i++) {
        Light *l = &g_light[i];
        int k;
        if (l->type != OMNI_OMNI) continue;
        for (k = 0; k < 3; k++) l->eye[k] = v[k] * l->pos[0] + v[4 + k] * l->pos[1] + v[8 + k] * l->pos[2] + v[12 + k];
    }
}

void omni_params(const OmniList *list, GfxMatParams *m) {
    int i, n = list ? list->n : 0;
    memset(m->op, 0, sizeof(m->op));
    memset(m->oc, 0, sizeof(m->oc));
    m->on = 0.0f;
    for (i = 0; i < n && i < OMNI_LIST; i++) {
        const Light *l = &g_light[list->id[i]];
        m->op[i][0] = l->eye[0];
        m->op[i][1] = l->eye[1];
        m->op[i][2] = l->eye[2];
        m->op[i][3] = l->range * l->range;
        m->oc[i][0] = l->col[0];
        m->oc[i][1] = l->col[1];
        m->oc[i][2] = l->col[2];
        m->oc[i][3] = l->range > 0.0f ? 1.0f / l->range : 0.0f;
    }
    m->on = (float)(n < OMNI_LIST ? n : OMNI_LIST);
}

/* The registers a mod's shader with OmniLight constants reads (spec_eclairage 3.2): per light of the list (n at most 6),
   pos[i] = (world position, range^2), col[i] = (colour x Intensity^2, 1 / range). Returns n. */
int omni_registers(const OmniList *list, float pos[][4], float col[][4]) {
    int i, n = list ? list->n : 0;
    if (n > OMNI_LIST) n = OMNI_LIST;
    for (i = 0; i < n; i++) {
        const Light *l = &g_light[list->id[i]];
        pos[i][0] = l->pos[0];
        pos[i][1] = l->pos[1];
        pos[i][2] = l->pos[2];
        pos[i][3] = l->range * l->range;
        col[i][0] = l->col[0];
        col[i][1] = l->col[1];
        col[i][2] = l->col[2];
        col[i][3] = l->range > 0.0f ? 1.0f / l->range : 0.0f;
    }
    return n;
}

/* ---- the night lamps (spec 5, sub_5C3C80 as a landmark) ---- */

void omni_session_start(float threshold) {
    g_night_state = -1;
    /* The game's clock of the last steady state is -64 s at a session's start: every lamp is past its delay at once. */
    g_night_since = -1e9;
    g_night_threshold = threshold;
}

static int is_lamp(const Light *l) {
    return strncmp(l->name, "NIGHTLIGHT", 10) == 0;
}

void omni_night_step(double t, float bright) {
    /* Delays by the lamp's rank among the lamps (rank mod 8), and the three flicker patterns of a lamp being lit:
       on over ]0, p3], off over ]p3, p2], on over ]p2, p1], off over ]p1, p0], on after p0 (seconds past its delay). */
    static const float k_delay[8] = {0.0f, 2.3f, 1.3f, 4.4f, 0.8f, 2.6f, 4.0f, 2.0f};
    static const float k_flick[3][5] = {{0.6f, 0.5f, 0.4f, 0.1f, 0.0f}, {0.65f, 0.5f, 0.35f, 0.05f, 0.0f}, {0.55f, 0.5f, 0.3f, 0.15f, 0.0f}};
    int want = g_night_threshold > bright, i, rank = 0, done = 1;
    double e;
    if (g_night_state == want) {
        g_night_since = t;
        return;
    }
    if (g_night_since < -1e8) g_night_since = t - 64.0;
    e = t - g_night_since;
    for (i = 0; i < g_count; i++) {
        Light *l = &g_light[i];
        float d;
        int on;
        if (!is_lamp(l)) continue;
        rank++;
        d = k_delay[rank % 8];
        if (!want) {
            /* Going out: each lamp after its delay. */
            if ((double)d >= e) {
                on = 1;
                done = 0;
            } else {
                on = 0;
            }
        } else {
            /* Lit: the patterns B, C, A, B... for the lamps 1, 2, 3, 4... (k_flick holds A, B, C). */
            const float *p = k_flick[rank % 3];
            if (e > (double)(p[0] + d)) {
                on = 1;
            } else {
                done = 0;
                if ((double)(p[1] + d) < e) on = 0;
                else if ((double)(p[2] + d) < e) on = 1;
                else if ((double)(p[3] + d) >= e) on = e > (double)(d + p[4]);
                else on = 0;
            }
        }
        if (on != l->on) g_night_switches++;
        set_on(l, on);
    }
    if (done) g_night_state = want;
}

int omni_glow_lamp(const char *instance) {
    char want[48];
    int i;
    if (!instance) return -1;
    for (i = 0; i < g_count; i++) {
        if (!is_lamp(&g_light[i])) continue;
        snprintf(want, sizeof(want), "NIGHTLIGHT%sGLOW", g_light[i].name + 10);
        if (strcasecmp(want, instance) == 0) return i;
    }
    return -1;
}

int omni_on(int light) {
    return light >= 0 && light < g_count && g_light[light].on;
}

void omni_status(char *out, size_t cap) {
    int i, lamps = 0, on = 0;
    for (i = 0; i < g_count; i++) {
        if (!is_lamp(&g_light[i])) continue;
        lamps++;
        on += g_light[i].on;
    }
    snprintf(out, cap, "lights: %d in the scene, %d omni (%d on), %d night lamps (%d on, %u switches, state %d, threshold %.3f), sun Intensity %.2f",
             g_count, g_omni, g_live, lamps, on, g_night_switches, g_night_state, g_night_threshold, g_sun_i);
}
