/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "prof.h"

#include "lang.h"
#include "plat.h"

#include <stdio.h>
#include <string.h>

static uint64_t g_us[PROF_SECTIONS];
static long g_count[PROFC_COUNTERS];
/* the same for the "perf" lines (prof_take) */
static uint64_t g_take_us[PROF_SECTIONS];
static long g_take_count[PROFC_COUNTERS];

uint64_t prof_now(void) {
    return thread_now_us();
}

void prof_add(int section, uint64_t us) {
    if (section >= 0 && section < PROF_SECTIONS) {
        g_us[section] += us;
        g_take_us[section] += us;
    }
}

void prof_sub(int section, uint64_t us) {
    if (section >= 0 && section < PROF_SECTIONS) {
        g_us[section] -= us;
        g_take_us[section] -= us;
    }
}

void prof_count(int counter, int n) {
    if (counter >= 0 && counter < PROFC_COUNTERS) {
        g_count[counter] += n;
        g_take_count[counter] += n;
    }
}

void prof_line(char *out, size_t cap, int frames) {
    float f = frames > 0 ? 1.0f / (float)frames : 0.0f;
#define MS(s) ((float)g_us[s] / 1000.0f * f)
    snprintf(out, cap,
             "prof: player %.2f, ai %.2f (ctrl %.2f: plan %.2f traffic %.2f; phys %.2f, %.1f passes), offscreen %.2f "
             "(cockpit %.2f, %.1f faces; mirror %.2f), draw %.2f (cars %.2f, %.1f cars %.0f parts, track %.0f batches), "
             "hud %.2f, weather %.3f, wfx %.3f, particles %.3f (draw %.3f, %.0f live), ai line %.3f, sound %.3f ms/frame, "
             "lang %.1f lookups/frame",
             MS(PROF_PLAYER), MS(PROF_AI), MS(PROF_AI_CTRL), MS(PROF_AI_PLAN), MS(PROF_AI_TRAFFIC), MS(PROF_AI_PHYS),
             (float)g_count[PROFC_AI_PASSES] * f, MS(PROF_OFFSCREEN), MS(PROF_COCKPIT),
             (float)g_count[PROFC_UPLOADS] * f, MS(PROF_MIRROR), MS(PROF_DRAW), MS(PROF_DRAW_CARS),
             (float)g_count[PROFC_CARS] * f, (float)g_count[PROFC_CAR_PARTS] * f, (float)g_count[PROFC_TRACK_DRAWS] * f,
             MS(PROF_HUD), MS(PROF_WEATHER), MS(PROF_WEATHER_FX), MS(PROF_PARTICLES), MS(PROF_PART_DRAW),
             (float)g_count[PROFC_PARTICLES] * f, MS(PROF_AI_LINE), MS(PROF_SOUND), (float)lang_lookups_take() * f);
#undef MS
    memset(g_us, 0, sizeof(g_us));
    memset(g_count, 0, sizeof(g_count));
}

float prof_total_ms(int section) {
    return section >= 0 && section < PROF_SECTIONS ? (float)g_us[section] / 1000.0f : 0.0f;
}

void prof_take(uint64_t us[PROF_SECTIONS], long count[PROFC_COUNTERS]) {
    memcpy(us, g_take_us, sizeof(g_take_us));
    memcpy(count, g_take_count, sizeof(g_take_count));
    memset(g_take_us, 0, sizeof(g_take_us));
    memset(g_take_count, 0, sizeof(g_take_count));
}
