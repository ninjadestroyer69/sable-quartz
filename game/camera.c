/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The game's automatic director (camera.h; spec_cameras 1.10). Own code after the behaviour read in the exe. */
#include "camera.h"

#include <stdio.h>

#include "gamerand.h"

static struct {
    int armed;
    int lo, hi;
    float countdown;
    int changes;
} g_dir;

/* sub_435FA0: bounds kept (lo at least 0; hi above lo, else lo + 5), then a countdown of lo + rand % (hi - lo). */
static void rearm(int lo, int hi) {
    int span;
    g_dir.lo = lo > 0 ? lo : 0;
    g_dir.hi = (hi <= 0 || hi <= lo) ? lo + 5 : hi;
    span = g_dir.hi - g_dir.lo;
    if (span < 1) span = 1;
    g_dir.countdown = (float)(g_dir.lo + game_rand() % span);
}

void camera_director_arm(int lo, int hi) {
    g_dir.armed = 1;
    rearm(lo, hi);
}

void camera_director_disarm(void) {
    g_dir.armed = 0;
}

int camera_director_armed(void) {
    return g_dir.armed;
}

int camera_director_tick(float dt, int current_mode, int *press_mode, int *twice, int *next_car) {
    static const int k_pick[4] = {CAMMODE_DRIVING, CAMMODE_SWINGMAN, CAMMODE_ONBOARD, CAMMODE_TRACKSIDE};
    int mode;
    *press_mode = 0;
    *twice = 0;
    *next_car = 0;
    if (!g_dir.armed) return 0;
    if (!(dt >= 0.0f)) dt = -dt;
    g_dir.countdown -= dt;
    if (g_dir.countdown > 0.0f) return 0;
    /* One of the four groups at random, pressed as its command; pressed again when it is not the current mode (a
       driving camera other than the nosecam, the trackside group always: its mode is never 10). One time in three, the
       next car is watched. Then the countdown again between the same bounds. */
    mode = k_pick[game_rand() % 4];
    *press_mode = mode;
    *twice = mode != current_mode;
    *next_car = game_rand() % 3 == 0;
    rearm(g_dir.lo, g_dir.hi);
    g_dir.changes++;
    return 1;
}

void camera_director_note(char *out, size_t cap) {
    snprintf(out, cap, "director: %s, %d to %d s, next in %.1f s, %d changes", g_dir.armed ? "armed" : "off", g_dir.lo, g_dir.hi,
             g_dir.countdown, g_dir.changes);
}
