/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "jobs.h"

#include "common.h"
#include "plat.h"

/* See jobs.h. Work comes in cycles: jobs_open wakes the workers (one post of each worker's semaphore), which then wait
   for their entries without sleeping; jobs_push appends an entry to one worker's queue (a ring: one writer, the
   producer's tail; one reader, its worker's head); jobs_drain closes the cycle: each worker runs what is left in its
   ring, posts `done` and sleeps on its semaphore again. A worker waiting for entries spins, then naps 50 us at a time
   once 200 us went by without one (the producer is in a long piece of its own work). Ordering: the entry is written
   before the tail is published (release), read after it is seen (acquire); the producer's state before jobs_open is
   seen by the workers after their wake, and their work before `done` by the producer after its wait. */
/* A worker's ring holds a cycle of the steps' pipeline whole with one worker: every car of the game's slots (105) run
   ahead in one tick (a fuller ring is drained first, the same result a little later). */
#define JOBS_RING 128

typedef struct JobsEntry {
    void (*fn)(void *arg, int item, int lane);
    void *arg;
    int item;
} JobsEntry;

typedef struct JobsLane {
    struct Jobs *jobs;
    int lane;
    ThreadSema start;
    JobsEntry ring[JOBS_RING];
    unsigned tail;     /* entries put (the producer's; read by the worker, acquire) */
    unsigned head;     /* entries taken (the worker's) */
    unsigned queued;   /* entries put in this cycle (the producer's) */
    uint64_t busy_us;  /* the worker's time on its entries, taken by jobs_take_busy */
} JobsLane;

struct Jobs {
    Thread *threads;
    JobsLane *lane;
    int workers;
    ThreadSema done;
    ThreadMutex lock;
    ThreadState state;
    int open;          /* a cycle runs: the workers wait for entries (the producer's; read by the workers, acquire) */
    int spin;          /* the workers waiting for entries do not nap (jobs_spin) */
    int cycle;         /* the producer's view: jobs_open called and not yet jobs_drain */
    /* jobs_run: the items taken one by one under the mutex */
    void (*fn)(void *arg, int item);
    void *arg;
    int count, next;
    volatile int quit;
};

static int take(Jobs *j) {
    int item;
    thread_mutex_lock(&j->lock);
    item = j->next < j->count ? j->next++ : -1;
    thread_mutex_unlock(&j->lock);
    return item;
}

static void worker(void *arg) {
    JobsLane *l = arg;
    Jobs *j = l->jobs;
    for (;;) {
        uint64_t idle0;
        thread_sema_wait(&l->start);
        if (j->quit) break;
        thread_state_set(&j->state);
        idle0 = thread_now_us();
        for (;;) {
            unsigned tail = __atomic_load_n(&l->tail, __ATOMIC_ACQUIRE);
            if (l->head != tail) {
                JobsEntry e = l->ring[l->head % JOBS_RING];
                uint64_t t0 = thread_now_us();
                e.fn(e.arg, e.item, l->lane);
                idle0 = thread_now_us();
                l->busy_us += idle0 - t0;
                /* Published after the work (release): jobs_wait reads it (acquire) before the work's results. */
                __atomic_store_n(&l->head, l->head + 1, __ATOMIC_RELEASE);
                continue;
            }
            if (!__atomic_load_n(&j->open, __ATOMIC_ACQUIRE)) {
                /* Closed: what was put before the close is visible now; done once it is all run. */
                if (__atomic_load_n(&l->tail, __ATOMIC_ACQUIRE) == l->head) break;
                continue;
            }
            if (!__atomic_load_n(&j->spin, __ATOMIC_RELAXED) && thread_now_us() - idle0 > 200) thread_sleep_us(50);
        }
        thread_sema_post(&j->done);
    }
}

Jobs *jobs_create(const char *name, int workers, int first_core, int stack_bytes) {
    Jobs *j = xmalloc(sizeof(Jobs));
    int cores = thread_core_count(), k;
    memset(j, 0, sizeof(*j));
    j->done.id = j->lock.id = -1;
    if (workers < 0) workers = 0;
    if (cores < 1) cores = 1;
    if (thread_sema_create(&j->done, name, 0) != 0 || thread_mutex_create(&j->lock, name) != 0) {
        thread_sema_free(&j->done);
        thread_mutex_free(&j->lock);
        free(j);
        return 0;
    }
    j->threads = workers ? xmalloc((size_t)workers * sizeof(Thread)) : 0;
    j->lane = workers ? xmalloc((size_t)workers * sizeof(JobsLane)) : 0;
    if (workers) memset(j->lane, 0, (size_t)workers * sizeof(JobsLane));
    for (k = 0; k < workers; k++) {
        int core = first_core == THREAD_CORE_ANY ? THREAD_CORE_ANY : ((first_core > 0 ? first_core : 0) + k) % cores;
        j->lane[k].jobs = j;
        j->lane[k].lane = k + 1;
        if (thread_sema_create(&j->lane[k].start, name, 0) != 0) break;
        if (thread_create(&j->threads[k], name, worker, &j->lane[k], core, stack_bytes) != 0) {
            thread_sema_free(&j->lane[k].start);
            break;
        }
    }
    j->workers = k;
    return j;
}

void jobs_open(Jobs *j) {
    int k;
    if (!j || !j->workers || j->cycle) return;
    thread_state_get(&j->state);
    for (k = 0; k < j->workers; k++) j->lane[k].queued = 0;
    __atomic_store_n(&j->open, 1, __ATOMIC_RELEASE);
    j->cycle = 1;
    for (k = 0; k < j->workers; k++) thread_sema_post(&j->lane[k].start);
}

void jobs_push(Jobs *j, int seq, void (*fn)(void *arg, int item, int lane), void *arg, int item) {
    JobsLane *l;
    JobsEntry *e;
    int k;
    if (!j || !j->workers) {
        fn(arg, item, 0);
        return;
    }
    k = seq % j->workers;
    if (k < 0) k += j->workers;
    l = &j->lane[k];
    if (j->cycle && l->queued >= JOBS_RING) jobs_drain(j);
    if (!j->cycle) jobs_open(j);
    e = &l->ring[l->tail % JOBS_RING];
    e->fn = fn;
    e->arg = arg;
    e->item = item;
    l->queued++;
    __atomic_store_n(&l->tail, l->tail + 1, __ATOMIC_RELEASE);
}

void jobs_drain(Jobs *j) {
    int k;
    if (!j || !j->cycle) return;
    __atomic_store_n(&j->open, 0, __ATOMIC_RELEASE);
    for (k = 0; k < j->workers; k++) thread_sema_wait(&j->done);
    j->cycle = 0;
}

void jobs_wait(Jobs *j) {
    int k;
    if (!j || !j->workers || !j->cycle) return;
    for (k = 0; k < j->workers; k++) {
        JobsLane *l = &j->lane[k];
        while (__atomic_load_n(&l->head, __ATOMIC_ACQUIRE) != l->tail) {
        }
    }
}

void jobs_spin(Jobs *j, int on) {
    if (j) __atomic_store_n(&j->spin, on ? 1 : 0, __ATOMIC_RELAXED);
}

static void run_taken(void *arg, int item, int lane) {
    Jobs *j = arg;
    (void)item;
    (void)lane;
    while ((item = take(j)) >= 0) j->fn(j->arg, item);
}

void jobs_run(Jobs *j, void (*fn)(void *arg, int item), void *arg, int count) {
    int k, item;
    if (!j || !j->workers) {
        for (item = 0; item < count; item++) fn(arg, item);
        return;
    }
    jobs_drain(j);
    j->fn = fn;
    j->arg = arg;
    j->count = count;
    j->next = 0;
    for (k = 0; k < j->workers; k++) jobs_push(j, k, run_taken, j, 0);
    while ((item = take(j)) >= 0) fn(arg, item);
    jobs_drain(j);
}

void jobs_take_busy(Jobs *j, uint64_t *busy_us) {
    int k;
    if (!j) return;
    for (k = 0; k < j->workers; k++) {
        busy_us[k + 1] += j->lane[k].busy_us;
        j->lane[k].busy_us = 0;
    }
}

int jobs_workers(const Jobs *j) {
    return j ? j->workers : 0;
}

void jobs_free(Jobs *j) {
    int k;
    if (!j) return;
    jobs_drain(j);
    j->quit = 1;
    for (k = 0; k < j->workers; k++) thread_sema_post(&j->lane[k].start);
    for (k = 0; k < j->workers; k++) {
        thread_join(&j->threads[k]);
        thread_sema_free(&j->lane[k].start);
    }
    thread_sema_free(&j->done);
    thread_mutex_free(&j->lock);
    free(j->threads);
    free(j->lane);
    free(j);
}
