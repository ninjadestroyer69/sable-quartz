/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stdint.h>

/* Work split between cores (port tool, not in the game; PORTING "Platform layer and the port's choices per platform"
   and "Simulation spread over several threads"): a pool of worker threads, each bound to a core, each with its own
   queue of work. Built on the platform's threads and semaphores (plat.h), so it is the same on every machine: three
   cores on the Vita, all of them on a PC (thread_core_count).
   Items must be independent: each writes only its own results, read by the caller once they are done, so that the
   outcome does not depend on which thread ran which item (a result identical to the serial order stays the caller's
   to keep: no sum shared between items, no game_rand() in them). The workers take the calling thread's state
   (thread_state_get: rounding of the floating point unit, the game's generator) at each piece of work.
   Used by the steps (simthread.h, stage E). One producer per pool: every call from the same thread. */

typedef struct Jobs Jobs;

/* A pool of `workers` threads (0: the caller alone), the k-th bound to core (first_core + k) modulo
   thread_core_count() (first_core THREAD_CORE_ANY: none bound, the system places them), with stack_bytes of stack
   each. 0 when the system refuses. */
Jobs *jobs_create(const char *name, int workers, int first_core, int stack_bytes);
/* Runs fn(arg, item) for item 0 .. count-1 over the workers and the calling thread, the items taken as the threads
   come; returns once all are done. */
void jobs_run(Jobs *jobs, void (*fn)(void *arg, int item), void *arg, int count);
/* A cycle of work put while the calling thread goes on. jobs_open wakes the workers, which then wait for work without
   sleeping (call it a little before the first jobs_push: the wake-up is hidden behind the caller's own work; jobs_push
   opens the cycle itself otherwise). jobs_push runs fn(arg, item, lane) on worker seq modulo workers (lane = that + 1),
   after what was put on it before (at once on the calling thread, lane 0, without workers). The worker is chosen by seq
   alone: the caller numbers its pieces of work, so the partition never depends on the time. jobs_drain waits until
   everything put is done and lets the workers sleep again. */
void jobs_open(Jobs *jobs);
void jobs_push(Jobs *jobs, int seq, void (*fn)(void *arg, int item, int lane), void *arg, int item);
void jobs_drain(Jobs *jobs);
/* Within a cycle: waits until everything put so far is done, the cycle staying open (the workers keep waiting without
   sleeping). jobs_spin(1): until jobs_spin(0), a worker waiting for work never naps (work that comes often, each piece
   short: the player's tyres, PORTING "Cost of the simulation"). */
void jobs_wait(Jobs *jobs);
void jobs_spin(Jobs *jobs, int on);
/* Adds each worker's time on its work since the last call to busy_us[1 ..] (after jobs_drain). */
void jobs_take_busy(Jobs *jobs, uint64_t *busy_us);
/* The pool's workers (0 for a pool of the caller alone). */
int jobs_workers(const Jobs *jobs);
/* Waits for what was put, stops and frees the workers. */
void jobs_free(Jobs *jobs);
