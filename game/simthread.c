/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "simthread.h"

#include "jobs.h"
#include "plat.h"

#include <string.h>

/* The batch handed over: the frame's input and step count, the main thread's per-thread state (the game's generator,
   FPSCR) going in
   and the simulation thread's coming back. The semaphores order every access: the main thread writes the job before
   posting `job` and reads it after taking `done`; the simulation thread the other way round. */
static struct {
    Thread th;
    ThreadSema job, done, window, req_done;
    int ready;
    RaceInput in;
    int steps;
    ThreadState state;
    int running;      /* a batch runs beside the main thread (set before `job`, cleared after `done`) */
    int excl;         /* the batch asked for the main thread to be out of its GL work, and got it */
    uint64_t busy_us; /* the batch's own time */
    uint64_t idle_us; /* the simulation thread's wait for it */
    uint64_t excl_wait_us;
    const char *excl_why;
    /* A call the steps hand to the main thread (sim_on_main): posted on `done`, answered on `req_done`. */
    int req;
    void (*req_fn)(void *arg);
    void *req_arg;
} g_sim;

static SimStats g_stats;

static void sim_main(void *arg) {
    (void)arg;
    for (;;) {
        uint64_t t0 = thread_now_us();
        thread_sema_wait(&g_sim.job);
        g_sim.idle_us = thread_now_us() - t0;
        thread_state_set(&g_sim.state);
        t0 = thread_now_us();
        race_run_steps(&g_sim.in, g_sim.steps);
        g_sim.busy_us = thread_now_us() - t0;
        thread_state_get(&g_sim.state);
        thread_sema_post(&g_sim.done);
    }
}

static int sim_init(void) {
    if (g_sim.ready) return g_sim.ready > 0;
    g_sim.ready = -1;
    if (thread_sema_create(&g_sim.job, "rfv_sim_job", 0) || thread_sema_create(&g_sim.done, "rfv_sim_done", 0) ||
        thread_sema_create(&g_sim.window, "rfv_sim_window", 0) || thread_sema_create(&g_sim.req_done, "rfv_sim_req", 0))
        return 0;
    /* The main thread keeps core 0 (vitaGL, the drawing), the steps take core 1; the audio threads go anywhere. The
       steps' stack: the AI tick and the multibody solver keep large locals (1 MiB, the main thread's order). */
    thread_pin_self(0);
    if (thread_create(&g_sim.th, "rfv_sim", sim_main, 0, 1, 1024 * 1024)) return 0;
    g_sim.ready = 1;
    return 1;
}

void sim_batch_start(const RaceInput *in, int steps) {
    if (!sim_init()) {
        /* No thread: the steps run here, as in a serial frame. */
        race_run_steps(in, steps);
        g_stats.serial_frames++;
        return;
    }
    g_sim.in = *in;
    g_sim.steps = steps;
    g_sim.excl = 0;
    g_sim.excl_why = 0;
    g_sim.excl_wait_us = 0;
    thread_state_get(&g_sim.state);
    g_sim.running = 1;
    thread_sema_post(&g_sim.job);
}

void sim_window_done(void) {
    if (g_sim.running) thread_sema_post(&g_sim.window);
}

uint64_t sim_batch_wait(void) {
    uint64_t t0;
    if (!g_sim.running) return 0;
    t0 = thread_now_us();
    for (;;) {
        thread_sema_wait(&g_sim.done);
        if (!g_sim.req) break;
        {
            /* A call of the steps (sim_on_main), with their sequence of the game's generator, handed back with it. */
            ThreadState mine, theirs;
            thread_state_get(&mine);
            theirs = mine;
            theirs.rand_next = g_sim.state.rand_next;
            thread_state_set(&theirs);
            g_sim.req_fn(g_sim.req_arg);
            thread_state_get(&theirs);
            g_sim.state.rand_next = theirs.rand_next;
            thread_state_set(&mine);
            g_sim.req = 0;
            thread_sema_post(&g_sim.req_done);
        }
    }
    g_stats.main_wait_us += thread_now_us() - t0;
    /* The window's token is taken by the batch's exclusive request, or here. */
    if (!g_sim.excl) thread_sema_wait(&g_sim.window);
    g_sim.running = 0;
    {
        /* The game's generator goes on from where the steps left it; the main thread keeps its own FPSCR (the same). */
        ThreadState mine;
        thread_state_get(&mine);
        mine.rand_next = g_sim.state.rand_next;
        thread_state_set(&mine);
    }
    g_stats.batches++;
    g_stats.sim_us += g_sim.busy_us;
    g_stats.sim_idle_us += g_sim.idle_us;
    if (g_sim.excl) {
        g_stats.exclusive++;
        g_stats.excl_wait_us += g_sim.excl_wait_us;
        if (g_sim.excl_why) {
            strncpy(g_stats.last_why, g_sim.excl_why, sizeof(g_stats.last_why) - 1);
            g_stats.last_why[sizeof(g_stats.last_why) - 1] = 0;
        }
    }
    return g_sim.busy_us;
}

int sim_parallel(void) {
    return g_sim.running && g_sim.ready > 0 && thread_self_is(&g_sim.th);
}

void sim_exclusive(const char *why) {
    uint64_t t0;
    if (!sim_parallel() || g_sim.excl) return;
    t0 = thread_now_us();
    thread_sema_wait(&g_sim.window);
    g_sim.excl = 1;
    g_sim.excl_why = why;
    g_sim.excl_wait_us = thread_now_us() - t0;
}

void sim_on_main(void (*fn)(void *arg), void *arg, const char *why) {
    ThreadState s;
    if (!sim_parallel()) {
        fn(arg);
        return;
    }
    sim_exclusive(why);
    thread_state_get(&s);
    g_sim.state.rand_next = s.rand_next;
    g_sim.req_fn = fn;
    g_sim.req_arg = arg;
    g_sim.req = 1;
    thread_sema_post(&g_sim.done);
    thread_sema_wait(&g_sim.req_done);
    s.rand_next = g_sim.state.rand_next;
    thread_state_set(&s);
}

/* ---- stage E: the steps' workers (simthread.h) ---- */

static Jobs *g_work;
static int g_work_n;

void sim_workers_set(int workers) {
    int cores = thread_core_count();
    if (workers < 0) {
        /* The useful count: the AI cars' passes, given out while the steps' thread runs the controllers (which cost
           more), keep two workers busy at most; more wait for nothing and slow the steps (measured on PC, 12 AI: 1 and
           2 workers 3 to 4 % faster than none, 8 and 16 slower; see the manual). Fewer on a machine with fewer cores. */
        workers = cores - 1 < 2 ? cores - 1 : 2;
    }
    if (workers > SIM_LANES_MAX - 1) workers = SIM_LANES_MAX - 1;
    if (workers < 0) workers = 0;
    if (workers == g_work_n && (workers == 0 || g_work)) return;
    jobs_free(g_work);
    g_work = 0;
    g_work_n = workers;
    if (workers > 0) {
        /* From core 2 on (the main thread keeps core 0 and the simulation thread core 1); the stack of the AI cars'
           passes (small locals) with room to spare. */
        g_work = jobs_create("rfv_simwork", workers, 2, 256 * 1024);
        if (g_work && jobs_workers(g_work) == 0) {
            jobs_free(g_work);
            g_work = 0;
        }
        if (!g_work) g_work_n = 0;
    }
}

int sim_workers(void) {
    return g_work ? jobs_workers(g_work) : 0;
}

static int g_pushed;

void sim_work_open(void) {
    jobs_open(g_work);
}

void sim_work_push(int seq, void (*fn)(void *arg, int item, int lane), void *arg, int item) {
    if (!g_work) {
        uint64_t t0 = thread_now_us();
        fn(arg, item, 0);
        g_stats.lane_us[0] += thread_now_us() - t0;
        return;
    }
    jobs_push(g_work, seq, fn, arg, item);
    g_pushed++;
    if (seq % jobs_workers(g_work) + 2 > g_stats.work_lanes) g_stats.work_lanes = seq % jobs_workers(g_work) + 2;
}

void sim_work_drain(void) {
    uint64_t t0;
    if (!g_work) return;
    t0 = thread_now_us();
    jobs_drain(g_work);
    if (!g_pushed) return;
    g_stats.drain_wait_us += thread_now_us() - t0;
    jobs_take_busy(g_work, g_stats.lane_us);
    g_stats.pushed += g_pushed;
    g_stats.drains++;
    g_pushed = 0;
}

void sim_work_wait(void) {
    uint64_t t0;
    if (!g_work) return;
    t0 = thread_now_us();
    jobs_wait(g_work);
    g_stats.drain_wait_us += thread_now_us() - t0;
}

void sim_work_spin(int on) {
    jobs_spin(g_work, on);
}

void sim_stats_add_serial(void) {
    g_stats.serial_frames++;
}

void sim_stats_add_window(uint64_t us) {
    g_stats.window_us += us;
}

void sim_stats_take(SimStats *out) {
    *out = g_stats;
    out->workers = sim_workers();
    memset(&g_stats, 0, sizeof(g_stats));
}
