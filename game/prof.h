/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* Frame cost accounting for the "prof:" line of log.txt (port tool, not in the game): time in each part of the
   60 Hz steps and of the drawing, summed over the frames since the last line, and a few counts. */
enum {
    PROF_PLAYER,      /* the player's physics step */
    PROF_AI,          /* the whole AI update (all its 40 Hz ticks) */
    PROF_AI_CTRL,     /* AI controllers (every car's driving decisions) */
    PROF_AI_PLAN,     /* inside the controllers: the speed planner (plan_speed) */
    PROF_AI_TRAFFIC,  /* inside the controllers: traffic (traffic_step) */
    PROF_AI_PHYS,     /* AI physics passes (phys_step_ai) */
    PROF_OFFSCREEN,   /* offscreen views: mirror, monitor picture */
    PROF_DRAW,        /* the main view */
    PROF_DRAW_CARS,   /* inside the views: cars (spin_draw_car) */
    PROF_HUD,         /* the game's HUD */
    PROF_COCKPIT,     /* inside offscreen: cockpit gauges and displays (cockpit_update + cockpit_render) */
    PROF_MIRROR,      /* inside offscreen: the rear view */
    PROF_WEATHER,     /* the weather's frame (its once-a-second update) and its copy to the physics */
    PROF_PARTICLES,   /* the effects' frame: drops born, aged, their quads written; spray (spec_meteo 4) */
    PROF_PART_DRAW,   /* the effects' draws (wet band, particles), every view */
    PROF_WEATHER_FX,  /* the weather outside the physics: rain lights, AI headlights, wet sounds, storms, the cars' spray */
    PROF_AI_LINE,     /* the AI's wet line, 20 waypoints a frame while it moves (spec_meteo 6.2) */
    PROF_SOUND,       /* the vehicles' sounds, the ambience and the voices of the steps (sound_field_frame; the mixer
                         runs on its own thread: "prof sound:" of audio.c) */
    PROF_SECTIONS
};

enum {
    PROFC_TRACK_DRAWS, /* track batches drawn */
    PROFC_CAR_PARTS,   /* car parts drawn */
    PROFC_CARS,        /* cars drawn */
    PROFC_AI_PASSES,   /* AI physics passes */
    PROFC_UPLOADS,     /* cockpit faces rebuilt and sent to the GPU */
    PROFC_PARTICLES,   /* live particles drawn */
    PROFC_COUNTERS
};

uint64_t prof_now(void);
void prof_add(int section, uint64_t us);
/* Takes time back from a section that measured a span another section ran inside (the AI's general pass inside the
   player's step). */
void prof_sub(int section, uint64_t us);
void prof_count(int counter, int n);
/* Means per frame over the frames since the last call, then the totals are reset. */
void prof_line(char *out, size_t cap, int frames);
/* A section's total since the last prof_line, in ms (read before prof_line resets it). */
float prof_total_ms(int section);
/* The "perf" lines' own totals (main.c, PC manual "The performance lines of the journal"): every section and counter
   since the last call, copied out, then started again; apart from those of prof_line, which only the block of
   measures of the driving frames takes. */
void prof_take(uint64_t us[PROF_SECTIONS], long count[PROFC_COUNTERS]);
