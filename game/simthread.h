/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stdint.h>

#include "race.h"

/* The race's 60 Hz steps on a second core while the main thread draws the previous state (port tool, "Simulation on
   several cores" in PORTING.md). The steps are race_run_steps, the same code in the same order as on the main thread;
   only the thread changes. A frame in parallel:
     main: prepare the views from state N-1 | sim_batch_start | GL work of the views | sim_window_done | sim_batch_wait | HUD
     sim:                                     race_run_steps -> state N .................................|
   The main thread reads the simulation's state only while the batch is not running (the views' preparation, the HUD). */

/* Hands the steps of this frame to the simulation thread (created at the first call, core 1) and returns at once. */
void sim_batch_start(const RaceInput *in, int steps);
/* The main thread is done with the GL work that may run beside the steps: an exclusive request of the steps
   (sim_exclusive) goes through from here. Called once per batch, before sim_batch_wait. */
void sim_window_done(void);
/* Waits for the steps to end; returns their time on the simulation thread (us). The main thread then takes the
   simulation thread's sequence of the game's generator back (gamerand.h). */
uint64_t sim_batch_wait(void);

/* On the simulation thread while a batch runs beside the main thread's drawing (the steps' own test: state the drawing
   reads is then kept for sim_publish instead of being changed at once). 0 on the main thread and in serial frames. */
int sim_parallel(void);
/* The steps are about to change what the main thread may be drawing with (a model, a texture, the GL): on the
   simulation thread during a parallel batch, waits until the main thread is out of its GL work (sim_window_done); the
   batch then runs alone to its end. Elsewhere returns at once. why: counted in the "prof thr:" line. */
void sim_exclusive(const char *why);
/* fn(arg) on the main thread, the steps waiting (after sim_exclusive): what only the main thread may do, vitaGL (a model
   loaded by a step). Elsewhere fn(arg) at once. */
void sim_on_main(void (*fn)(void *arg), void *arg, const char *why);

/* Stage E (port; PORTING "Simulation spread over several threads"): inside the steps, work handed to worker threads
   while the steps go on, whatever thread runs the steps (the main thread in a serial frame, the simulation thread
   beside the drawing). The result never depends on the number of workers nor on their timing: each piece of work goes
   to a worker chosen by its number alone (a fixed partition) and writes only its own results, which the steps' thread
   uses afterwards in the serial order. sim_workers_set: the workers wanted (port choice ~Simulation Workers: 0 none,
   the steps as before; < 0 the useful count, two: see the manual), set by the main thread between frames, never while
   steps run; the pool is made, resized or freed then (cores 2 and up: the Vita's free core). */
void sim_workers_set(int workers);
/* The workers of the pool (0: none, the steps run every item themselves). */
int sim_workers(void);
/* fn(arg, item, lane) on a worker while the steps go on (the steps' pipeline): the seq-th piece of work of the cycle
   goes to worker seq modulo the workers, whatever the time; sim_work_drain waits for all of them (and ends the cycle).
   What the pieces read must not change before the drain. Without workers, at once on the steps' thread. sim_work_open
   wakes the workers ahead of the first piece (jobs_open), so that their wake-up is hidden behind the steps' work. */
void sim_work_open(void);
void sim_work_push(int seq, void (*fn)(void *arg, int item, int lane), void *arg, int item);
void sim_work_drain(void);
/* Within a cycle: waits for the pieces given so far, the cycle staying open; sim_work_spin: the workers do not nap
   meanwhile (jobs.h). */
void sim_work_wait(void);
void sim_work_spin(int on);

/* Port tool, the "prof thr:" line: per frame, the simulation thread's busy time and the main thread's waits; and the
   "prof work:" line: the pipeline's cycles and pieces, the steps' wait at its end, each worker's busy time. */
#define SIM_LANES_MAX 64
typedef struct SimStats {
    int batches, serial_frames, exclusive;
    uint64_t sim_us, sim_idle_us, main_wait_us, window_us, excl_wait_us;
    char last_why[32];
    int workers, work_lanes;
    uint64_t lane_us[SIM_LANES_MAX];
    int pushed, drains;
    uint64_t drain_wait_us; /* the steps' wait for the pipeline's pieces at its end */
} SimStats;
void sim_stats_take(SimStats *out);
void sim_stats_add_serial(void);
void sim_stats_add_window(uint64_t us);
