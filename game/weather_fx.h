/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "rfm.h"
#include "weather.h"

#include <stddef.h>

/* The weather in a running session outside the physics (spec_meteo 4.5, 5, 6.4, 7.3, 8): the cars' rain lights, the AI
   headlights, the wet sounds, the storms, the monitor's conditions and the random weather file of mode 4. race.c calls
   it; it reads weather.c and the track, and keeps no state of the cars beyond its draws. */

/* Session start (after weather_restart): each car's rain light threshold 0.01 + 0.14u and period 0.67 (1 + nu / 32)
   (spec 4.5), the AI headlights off, the wet sounds set (spec 5.1). cars: the session's vehicles, the player first. */
void wfx_session(int cars);
/* Once per frame after the weather's frame: the wet sounds when w_on moved by more than 0.01 (over 0.03 wet), the
   storms' events reached (wfx_storm), the AI headlights (spec 6.4). */
void wfx_frame(float dt, double t, int ai_count);
/* The one entry point of the storms (spec 5.2): WEATHER_EV_LIGHTNING (no effect in 1.255: the flash is set and cleared
   with no reader) or WEATHER_EV_THUNDER (Ambient\thunder_<file>.wav at the intensity, when installed). Anything that
   wants a storm (a later mod, the user's idea of storms on every track) calls it. */
void wfx_storm(int kind, float intensity, int file, float delay);
/* The storms' events as they happen (the replay's recorder: class 1, 6 and class 2, 1). */
void wfx_set_storm_hook(void (*hook)(int kind, float intensity));
/* The rain light of car (0 the player, 1 + i the AI i) at session time t: lit while (w over its threshold or forced)
   and (t mod its period) < 0.335 s. forced: the game's flag of the car (spec_phares 5.4, 5.5), the player's pit limiter
   available and switched on. */
int wfx_rain_light(int car, double t, int forced);
/* The AI's headlights (spec_phares 3.1, spec_meteo 6.4): on when the sun's brightness is under L = 0.94 - 0.9 r on a
   HeadlightsRequired track, or when w over r; off when the brightness is over L + 0.03 and w = 0. r = 0: the game's
   field is never written (spec_phares 3.2). wfx_ai_force_off: the rule's last step (the engine stopped at the car's
   place, race.c). wfx_sc_headlights: the safety car's, the same rule. */
int wfx_ai_headlights(int ai);
void wfx_ai_force_off(int ai);
int wfx_sc_headlights(void);

/* The monitor's weather widgets (spec 7.3): APP_TEXTVALUE_WEATHERAMBIENTTEMP ("%d C." rounded, or "%d F."),
   ...TRACKTEMP (the same, then " (Wet)" when w over 0.05), ...CURRENT and ...PROJECTED (Sunny, Overcast, Raining,
   Monsoon by the class of the conditions). 1 when the kind is one of them and a session runs. */
int wfx_monitor_text(const char *kind, int imperial, char *out, size_t cap);

/* Mode 4 (spec 8): at the track's load, the random weather of 6 days written to
   ux0:data/rfvita/weather/<GDB name>weather.txt (the port's data folder, never the game's or the track's), from the
   GDB's Average Day Temp and Average Rain, each session's Day and Start (the GDB's, then the rFm's DefaultScoring;
   12:00 and day 0 without; the test day and the race take RaceStartingTime of the PLR when it is 0 or more). The
   session reads it back as a Weather block (wfx_mode4_block, 0 when there is none: the weather falls back on Sunny). */
int wfx_mode4_prepare(const char *root, const char *gdb_path, const Rfm *rfm);
int wfx_mode4_block(int session, WeatherBlock *out);
/* The seed the mode 4 file was drawn from (0 none), and the file drawn again from another seed (a multiplayer client
   takes the server's, spec_multijoueur 9.1); 1 written. */
unsigned wfx_mode4_seed(void);
int wfx_mode4_again(unsigned seed);

/* For the log: storms, thunder played or missing, the mode 4 file. */
const char *wfx_status(void);
