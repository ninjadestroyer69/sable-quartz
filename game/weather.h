/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

/* The session's weather (spec_annexes_physique 6.1 to 6.4, 6.7): the time of day, the air, the track, the clouds, the
   rain h and the two wetnesses of the track, on the path (w_on) and off it (w_off), with the lateral table the
   player's wheels read (6.5). One clock: the time of day H = (start + session time x scale) modulo 24 h is the same for
   the weather, the sky and the light (track.c) and the day / night VisGroups (race.c).

   Pure module (no files, no settings): race.c gathers the options and the GDB's block into a WeatherSetup at each
   session restart, then calls weather_frame once per frame. The PC harness drives it the same way. */

#define WEATHER_LAT 16    /* the lateral table: wetness at 0, 0.25 .. 3.75 m from the line, constant beyond */
#define WEATHER_STEPS 320 /* Minute / Lap steps of a block (a mode 4 race block has up to ~300 over its 1 500 min) */

/* A step of the weather (spec 6.7): weather time (s), air (deg C), conditions (0..1). */
typedef struct WeatherStep {
    float t, air, cond;
} WeatherStep;

/* A session's sub-block of the GDB's Weather block (spec 6.7), as track.c reads it: starting conditions, wetnesses
   on and off the path (0..1, w_off already raised to w_on), air and track (deg C), then its Minute / Lap steps in the
   file's order. */
typedef struct WeatherBlock {
    float cond, wet_on, wet_off, air, track;
    int nsteps;
    WeatherStep step[WEATHER_STEPS];
} WeatherBlock;

/* What a session restart gives the weather (spec 6.2, 6.4). mode: the PLR's Weather (0 Sunny, 1 Overcast, 2 Raining,
   3 Monsoon, 4 random by <track>weather.txt, 5 the GDB's block); start: seconds after midnight; scale: the weather's
   time scale (TimeScaledWeather, RaceTimeScale or s, held to [0, 60] and truncated to the quarter by the caller,
   weather_scale_of); block: the session's GDB block for modes 4 and 5 (have_block 0: none, the mode falls back). */
typedef struct WeatherSetup {
    int mode;
    double start;
    float scale;
    int have_block;
    WeatherBlock block;
    /* Outside the physics (spec_meteo): the session (0 test day .. 7 race; qualifying and later set the parc ferme's
       rain flag), 1 for the first session of an event (that flag cleared), the PLR's Lightning Probability and Thunder
       Probability (the storms of the session, spec_meteo 5.2). */
    int session, new_event;
    float lightning_p, thunder_p;
    /* The session's weather seed (the port's: PORTING "Dynamic sky, clouds, weathers and storms (the port's own)"):
       every draw of the weather's own sequence at this restart (the Variable weather's chronology, the storms, the
       projection's e) and the port's sky of the session start from it; race.c draws a new one at each session (test
       word "wseed=N": a fixed one), writes it to the log and records it in the replay. 0: the sequence's historical start
       (the harness). */
    unsigned seed;
    /* Test word "wcond=C" only (pictures of a rain's strength): the conditions of the modes 0..3 (0: the mode's). */
    float test_cond;
} WeatherSetup;

/* The state after the last once-a-second update. lat: the lateral table (all w_on when w_on = w_off). clouds_s: the
   smoothed clouds n (spec_meteo 3.2), moved at every frame toward the clouds until the next update. */
typedef struct WeatherState {
    float clouds, rain, wet_on, wet_off, air, track;
    float cond;
    float lat[WEATHER_LAT];
    float clouds_s;
} WeatherState;

/* A session restart (spec 6.2): the starting state of the mode, then 30 updates of 10 s from start - 300 s to
   start - 10 s with one car. The mode used: 0..3, or 5 with a block (4 and 5 without one fall back on Sunny). */
void weather_restart(const WeatherSetup *setup);
/* The port's Variable weather (~Variable Weather; not the game's: PORTING "Dynamic sky, clouds, weathers and storms (the
   port's own)"): WeatherSetup.mode WEATHER_MODE_VARIABLE. At each restart a chronology of steps is drawn from the
   weather's own sequence seeded by the session's seed (never gamerand.h): spells of clear, fair, cloudy, overcast,
   drizzly, rainy and stormy weather that follow one another by a table (each held 15 to 60 min of weather time), with
   showers in the fair and cloudy spells and the rain's intensity wandering inside the wet ones; the conditions glide
   toward each step's over the steps (one every 3 to 7 min), the air of the game's daily law of the modes 0..3 taken
   at the step's conditions; then the game's own update follows the steps as it does a GDB block's (clouds and rain
   from the conditions, the track's wetness, its drying, the storms). The same draws in the same order whatever the
   machine or the threads. */
#define WEATHER_MODE_VARIABLE 6
/* The seed of the last restart (WeatherSetup.seed, or the one a replay gave: weather_replay_seed). */
unsigned weather_seed(void);
/* A replay's seed (its port event, played back from a file): the seed and the mode it was recorded with, the Variable
   weather's chronology drawn again from it (what the sky reads of the conditions: weather_cond_now), the state the
   replay plays back left as it is. */
void weather_replay_seed(unsigned seed, int mode);
/* The weather's time of the session (s): the latest session time given (weather_frame, weather_view_time) times the
   scale. The port's sky moves its clouds on it, so that a replay shows them where the session had them. */
double weather_time(void);
/* Once per frame (spec 6.3): frame duration, session time (s) and number of vehicles in the session. The update runs
   when the countdown passes under 0 (then back to 1 s), with dt_m = scale x the time since the last one. Returns 1
   when it ran. */
int weather_frame(float frame_dt, double session_t, int cars);
/* The session time the time of day is read at, without an update (a replay shows its own moment). */
void weather_view_time(double session_t);
/* The replay's weather (spec_replay 10.6). weather_pack: the state as the game records it (class 1, sub-type 4,
   sub_5C1D20): clouds, rain, w_on, w_off x 65535 truncated, air and track x 128 rounded (16 bits each, little-endian),
   the parc ferme's flag in bit 7 with the start of the day in quarters of an hour, the scale x 4. weather_replay_state:
   such a state played back from a file (sub_5C2470): the state, the flag, the start and the scale (the time of day then
   runs with the replay's time), the lateral table; the smoothed clouds glide over 2 s when within 0.5 of the clouds,
   else jump. weather_replay_frame: a playback's frame (sub_5C3C80 without its update), dt the replay's time moved. */
void weather_pack(unsigned char out[14]);
void weather_replay_state(const unsigned char in[14]);
void weather_replay_frame(float dt);
/* A multiplayer client's weather from the server's packed state (weather_pack's form): the state and the parc ferme's
   flag, not the start nor the scale; the update goes on from it. */
void weather_net_state(const unsigned char in[14]);
/* A frozen weather (tests, the PC harness): the given state and its lateral table, no update until the next restart. */
void weather_fixed(float air, float track, float rain, float wet_on, float wet_off);

/* The state (copy) and its parts, for the physics and for the rendering (rain, spray, wet track). */
void weather_state(WeatherState *out);
float weather_clouds(void);
float weather_rain(void);
float weather_wet_on(void);
float weather_wet_off(void);
float weather_air(void);
float weather_track(void);
/* The wetness at d metres across from the dry line (the lateral table, interpolated, constant past 3.75 m). */
float weather_wet_at(float d);
/* The lateral table's band (m): the width over which the path's drying counts in full, both sides of the line, the
   integral of 1 - k(d) of the table's shares (lat = w_on + k (w_off - w_on)): the path's band the game's cars dry
   (~Dry Line, water.h water_dry_car). */
float weather_lat_band(void);
/* Time of day: seconds after midnight (0..86400) and hours, at the latest time given; the scale and start. */
double weather_day_seconds(void);
float weather_day_hours(void);
float weather_scale(void);
double weather_start(void);
int weather_mode(void);

/* Outside the physics (spec_meteo). The smoothed clouds n (3.2, the fog and the cloud layers read it). The wet track
   flag (7.1): w_off above 0 at the restart or at an update of this session (the pit menu shows the WetWeather
   compounds then). The parc ferme's flag (7.2): w_off above 0 at an update of a qualifying or a later session of this
   event (ParcFerme 2 is lifted). */
float weather_clouds_smooth(void);
int weather_track_wetted(void);
int weather_parc_lifted(void);
/* The class of conditions c (spec_meteo 7.3, sub_5C2150): under 0.6165 0 (Sunny), under 0.70 1 (Overcast), under 0.88
   2 (Raining), else 3 (Monsoon). The monitor's current conditions: c of the steps at the latest session time (the mode's
   c for 0..3); its projected ones: (min + max) / 2 of c over the steps of the next 90 min of weather time (race) or
   50 min (other sessions), the current c among them, + e (0.05 nu, drawn at each restart), held to [0, 1]. */
int weather_class_of(float cond);
float weather_cond_now(void);
/* The conditions `seconds` of weather time ahead (the steps of modes 4, 5 and Variable; the mode's for 0..3), for
   the port's sky (it darkens before the rain comes). */
float weather_cond_ahead(float seconds);
float weather_cond_projected(void);

/* The storms of the session (spec_meteo 5.2), prepared at each restart from a run of the weather saved and given back
   (720 updates of 10 s with one car, weather time 10 x scale each): lightning (1) and thunder (2) events with their
   session time and intensity 0..1, the thunder's file 1..3 drawn. weather_storm_next gives, one per call, the events
   whose time the session time has reached (0 when none is due). */
enum { WEATHER_EV_LIGHTNING = 1, WEATHER_EV_THUNDER = 2 };
typedef struct WeatherEvent {
    int kind;
    double t;
    float intensity;
    int file;
    /* The delay between the storm's lightning and its thunder (s), on both events of a storm that has the two, else -1
       (the port's sky and sounds place the bolt and choose the thunder's sound by it; not the game's: nothing of the
       game reads its lightning). */
    float delay;
} WeatherEvent;
int weather_storm_next(double session_t, WeatherEvent *out);
int weather_storm_count(void);

/* Mode 4 (spec_meteo 8): the game writes <track>weather.txt at the track's load from a random walk of 6 days and reads
   it back as a Weather block. avg_temp / avg_rain: the GDB's Average Day Temp (25 without, held to [0, 50]) and Average
   Rain (0.30 without, held to [0, 1]); start[s]: each session's start in seconds from midnight of day 0 (its Day x 86400
   + its start). Writes the file's text (a Weather block of the 8 sessions) into out; returns its length (0 when cap is
   too small). seed: the port's own sequence. */
size_t weather_random_text(float avg_temp, float avg_rain, const double start[8], unsigned seed, char *out, size_t cap);
/* Reads a session's block (0..7) of a Weather block text as the GDB's is read (spec_annexes_physique 6.7): the text's
   first level is Weather, its second the sessions, its third their Minute / Lap steps. Returns 1 when found. */
int weather_text_block(const char *text, int session, WeatherBlock *out);

/* The scale of the PLR's value: held to [0, 60], truncated to the quarter (spec 6.4, spec_meteo 2.1). */
float weather_scale_of(float raw);
/* GDB values (spec 6.7): Conditions (Best 0.03, Nice 0.30, Clear 0.60, Overcast 0.65, Drizzle 0.73, Rain 0.85,
   Monsoon 0.97, or a percentage) and the wetnesses (Dry 0, Damp 0.25, Wet 0.5, Soaked 0.75, Monsoon 1, or a
   percentage); -1 when the text is neither. */
float weather_conditions_of(const char *text);
float weather_wetness_of(const char *text);
/* A start time of the GDB, h:m[:s] (seconds after midnight); -1 when the text is not one. */
double weather_clock_of(const char *text);
