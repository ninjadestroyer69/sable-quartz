/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The port's rain on the cars: the weather's quantities (rainfx.h). */
#include "rainfx.h"

#include "glview.h"
#include "water.h"
#include "weather.h"

#include <math.h>
#include <string.h>

static RainFxNow g_now;
static int g_started;
static float g_lag_e;       /* E followed by the lag (without the water's map) */
static double g_fill_at;    /* when the ponds' water was last summed (the sky's clock) */
static float g_fill;
static unsigned g_frame_no; /* the frame they were taken in (glview_frame_number) */
static float g_studio = -1.0f; /* the wiper tool's rain (rainfx_studio), < 0 the weather's */

void rainfx_studio(float h) {
    g_studio = h;
    g_started = 0;
}

static float sat(float x) {
    return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
}

void rainfx_frame(double clock) {
    float h, mmh, I, W, E, dt;
    /* once a frame: the cars are captured again for the cockpit's rear view (race.c capture_cars), and that second call,
       on the same clock, would leave the frame a step of 0 (the windscreen's water and the tiled maps then standing
       still in the cockpit) */
    if (g_started && glview_frame_number() == g_frame_no) return;
    g_frame_no = glview_frame_number();
    h = g_studio >= 0.0f ? g_studio : weather_rain();
    dt = g_started ? (float)(clock - g_now.clock) : 0.0f;
    /* a replay's jump, a pause: no step */
    if (!(dt > 0.0f)) dt = 0.0f;
    if (dt > 0.25f) dt = 0.25f;
    mmh = water_rain_mmh(h);
    I = sat(0.05f * sqrtf(mmh > 0.0f ? mmh : 0.0f));
    W = g_studio >= 0.0f ? 0.0f : 0.2f * sat(weather_wet_off());
    if (I > W) W = I;
    /* E: the ponds' water with the map (summed twice a second: its sum walks every pond), else the lag toward I^0.1 */
    if (g_studio < 0.0f && water_present()) {
        if (!g_started || clock < g_fill_at || clock - g_fill_at >= 0.5) {
            g_fill = sat(water_fill());
            g_fill_at = clock;
        }
        E = g_fill;
        g_lag_e = E;
    } else {
        float target = I > 0.0f ? powf(I, 0.1f) : 0.0f;
        if (!g_started) g_lag_e = target;
        g_lag_e += (target - g_lag_e) * (1.0f - powf(0.9999f, dt * 60.0f));
        E = sat(g_lag_e);
    }
    g_now.I = I;
    g_now.W = W;
    g_now.E = E;
    g_now.D = 1.0f - sat(fmaxf(3.0f * I, 100.0f * W));
    g_now.q = I > 0.0f ? sat(80.0f * I) * powf(I, 0.15f) : 0.0f;
    g_now.fall = 10.0f + 15.0f * I;
    g_now.rings = sat((I - 0.005f) * 200.0f);
    /* the wipers' switch (10.5): on past 0.003, off under 0.002 (both); their cycle by the rain */
    if (I > 0.003f || W > 0.003f) g_now.wipe = 1;
    else if (I < 0.002f && W < 0.002f) g_now.wipe = 0;
    g_now.wipe_period = I >= 0.1f ? 1.2f : 2.0f;
    g_now.dt = dt;
    g_now.clock = clock;
    g_started = 1;
}

const RainFxNow *rainfx_now(void) {
    return &g_now;
}
