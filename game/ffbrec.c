/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ffbrec.h"

#include "common.h"
#include "plat.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <zlib.h>

/* The force feedback's recorder (ffbrec.h; PC manual, "The force feedback's recorder"). */

/* ---- the streams' fields: name, scale (the value stored is the value over it, an int32), unit ---- */

typedef struct RecField {
    const char *name;
    double scale;
    const char *unit;
} RecField;

static const RecField k_tick_f[] = {
    {"t", 1e-5, "s"},          {"seq", 1, ""},              {"dt", 1e-7, "s"},           {"read_us", 0.1, "us"},     {"call_us", 0.1, "us"},     {"hr", 1, "code"},
    {"sent", 1, ""},           {"level_sent", 1, "1/10000"}, {"have_u", 1, ""},          {"tp", 1e-5, "s"},          {"lag", 1e-6, "s"},
    {"car", 1e-4, "N m"},      {"base", 1e-4, "N m"},       {"u_step", 1e-6, "command"}, {"k_u", 1e-3, "N m/command"}, {"c_u", 1e-4, "N m s/command"},
    {"speed", 1e-4, "m/s"},    {"u_live", 1e-6, "command"}, {"u_f", 1e-6, "command"},   {"u_ext", 1e-6, "command"}, {"rate", 1e-5, "command/s"},
    {"k_c", 1e-3, "N m/command"}, {"d_c", 1e-4, "N m s/command"}, {"u_r", 1e-6, "command"}, {"held", 1, ""}, {"coupling", 1e-4, "N m"}, {"damping", 1e-4, "N m"},
    {"friction", 1e-4, "N m"}, {"ps", 1e-5, ""},            {"torque", 1e-4, "N m"},    {"level", 1e-6, "level"},   {"clip", 1, ""},
    {"fade", 1e-5, ""},        {"mimic", 1e-6, "level"},    {"stop", 1e-6, "level"},    {"scaled", 1e-6, "level"},  {"comp", 1e-6, "level"},
    {"shaped", 1e-6, "level"}, {"capped", 1e-6, "level"},   {"out", 1e-6, "level"},     {"ramp", 1e-7, "level"},    {"noise", 1e-9, "command"},
    {"ev", 1, ""},             {"ev_a", 1e-6, ""},          {"ev_b", 1e-6, ""},
    {"rf_rack", 1e-2, "N"},    {"rf_value", 1e-2, "input max"}, {"rf_still", 1e-6, ""},  {"rf_game", 1e-2, "input max"},
};
#define TICK_NF ((int)(sizeof(k_tick_f) / sizeof(k_tick_f[0])))

static void tick_values(const FfbRecTick *r, uint64_t t0, double *v) {
    const FfbTrace *s = &r->tr;
    double a[TICK_NF] = {(double)(r->t_us - t0) * 1e-6, (double)r->seq, r->dt, r->read_us, r->call_us, (double)r->hr, r->sent, r->level, r->have_u, r->tp, s->lag,
                         s->car, s->base, s->u_step, s->k_u, s->c_u, s->speed, s->u_live, s->u_f, s->u_ext, s->rate,
                         s->k_c, s->d_c, s->u_r, s->held, s->coupling, s->damping, s->friction, s->ps, s->torque, s->level, s->clip,
                         s->fade, s->mimic, s->stop, s->scaled, s->comp, s->shaped, s->capped, s->out, s->ramp, s->noise,
                         r->ev, r->ev_a, r->ev_b, r->rf_rack, r->rf_value, r->rf_still, r->rf_game};
    memcpy(v, a, sizeof(a));
}

static const RecField k_step_f[] = {
    {"t", 1e-5, "s"},        {"t_push", 1e-5, "s"},    {"seq", 1, ""},           {"own", 1, ""},           {"felt", 1e-4, "N m"},   {"total", 1e-4, "N m"},   {"trail", 1e-4, "N m"},
    {"caster", 1e-4, "N m"}, {"scrub", 1e-4, "N m"},   {"load", 1e-4, "N m"},   {"other", 1e-4, "N m"},   {"twist", 1e-4, "N m"},
    {"legs", 1e-4, "N m"},   {"bar", 1e-4, "N m"},     {"dynamic", 1e-4, "N m"}, {"base", 1e-4, "N m"},   {"speed", 1e-4, "m/s"},
    {"steer_u", 1e-6, "command"}, {"u_f", 1e-6, "command"}, {"stiff_u", 1e-3, "N m/command"}, {"rate_f", 1e-5, "command/s"},
    {"stiff_rate", 1e-4, "N m s/command"}, {"assist_lost", 1e-5, ""}, {"level", 1e-6, "level"}, {"clip", 1, ""},
    {"tw0_k", 1e-2, "N m/rad"}, {"tw0_cap", 1e-8, "rad"}, {"tw0_relax", 1e-3, "1/s"}, {"tw0_damp", 1e-8, "s"}, {"tw0_n", 1e-6, ""},
    {"tw0_body", 1e-6, "rad/s"}, {"tw0_du", 1e-7, "rad/command"}, {"tw0_r", 1e-7, "rad/rad"},
    {"tw1_k", 1e-2, "N m/rad"}, {"tw1_cap", 1e-8, "rad"}, {"tw1_relax", 1e-3, "1/s"}, {"tw1_damp", 1e-8, "s"}, {"tw1_n", 1e-6, ""},
    {"tw1_body", 1e-6, "rad/s"}, {"tw1_du", 1e-7, "rad/command"}, {"tw1_r", 1e-7, "rad/rad"},
};
#define STEP_NF ((int)(sizeof(k_step_f) / sizeof(k_step_f[0])))

static void step_values(const FfbRecStep *r, uint64_t t0, double *v) {
    const FfbTorque *q = &r->tq;
    int i, k = 0;
    v[k++] = r->t, v[k++] = (double)(r->t_us - t0) * 1e-6, v[k++] = (double)r->seq, v[k++] = r->own, v[k++] = q->felt, v[k++] = q->total, v[k++] = q->trail;
    v[k++] = q->caster, v[k++] = q->scrub, v[k++] = q->load, v[k++] = q->other, v[k++] = q->twist;
    v[k++] = q->legs, v[k++] = q->bar, v[k++] = q->dynamic, v[k++] = q->base, v[k++] = q->speed;
    v[k++] = q->steer_u, v[k++] = q->u_f, v[k++] = q->stiff_u, v[k++] = q->rate_f, v[k++] = q->stiff_rate, v[k++] = q->assist_lost;
    v[k++] = r->level, v[k++] = r->clip;
    for (i = 0; i < 2; i++) {
        const FfbTwist *w = &q->tw[i];
        v[k++] = w->k, v[k++] = w->cap, v[k++] = w->relax, v[k++] = w->damp, v[k++] = w->n_axis, v[k++] = w->body, v[k++] = w->du, v[k++] = w->r;
    }
}

static const RecField k_frame_f[] = {
    {"t", 1e-5, "s"}, {"seq", 1, ""}, {"t_step", 1e-5, "s"}, {"interval", 1e-6, "s"}, {"steps", 1, ""}, {"own", 1, ""}, {"target", 1e-3, ""}, {"mimic", 1e-6, "level"},
    {"depth", 1e-6, "s"},
};
#define FRAME_NF ((int)(sizeof(k_frame_f) / sizeof(k_frame_f[0])))

static void frame_values(const FfbRecFrame *r, uint64_t t0, double *v) {
    v[0] = (double)(r->t_us - t0) * 1e-6, v[1] = (double)r->seq, v[2] = r->t_step, v[3] = r->interval, v[4] = r->steps, v[5] = r->own, v[6] = r->target;
    v[7] = r->mimic, v[8] = r->depth;
}

/* ---- the rings: one producer, one consumer (the recorder's thread) ---- */

typedef struct Ring {
    unsigned char *buf;
    unsigned cap, size;
    unsigned head, tail; /* head the producer's, tail the consumer's (atomic loads and stores) */
    unsigned dropped;
} Ring;

static int ring_make(Ring *r, unsigned cap, unsigned size) {
    if (!r->buf) {
        r->buf = malloc((size_t)cap * size);
        if (!r->buf) return 0;
    }
    r->cap = cap, r->size = size;
    __atomic_store_n(&r->head, 0, __ATOMIC_RELEASE);
    __atomic_store_n(&r->tail, 0, __ATOMIC_RELEASE);
    r->dropped = 0;
    return 1;
}

static void ring_push(Ring *r, const void *rec) {
    unsigned h = __atomic_load_n(&r->head, __ATOMIC_RELAXED), t = __atomic_load_n(&r->tail, __ATOMIC_ACQUIRE);
    if (!r->buf || h - t >= r->cap) {
        r->dropped++;
        return;
    }
    memcpy(r->buf + (size_t)(h % r->cap) * r->size, rec, r->size);
    __atomic_store_n(&r->head, h + 1, __ATOMIC_RELEASE);
}

/* Up to n records into out; their number. */
static unsigned ring_pop(Ring *r, void *out, unsigned n) {
    unsigned t = __atomic_load_n(&r->tail, __ATOMIC_RELAXED), h = __atomic_load_n(&r->head, __ATOMIC_ACQUIRE), k = 0;
    while (t != h && k < n) {
        memcpy((unsigned char *)out + (size_t)k * r->size, r->buf + (size_t)(t % r->cap) * r->size, r->size);
        t++, k++;
    }
    __atomic_store_n(&r->tail, t, __ATOMIC_RELEASE);
    return k;
}

/* ---- the recorder ---- */

#define TICKS_RING 8192  /* 20 s of ticks */
#define STEPS_RING 8192  /* 22 s of steps */
#define FRAMES_RING 2048
#define EVENTS_RING 512
#define STAGE_MAX 1024   /* records of a stream gathered before a chunk */
#define EVENT_LINE 512
#define EVENT_TEXT 16384

typedef struct EventRec {
    uint64_t t_us;
    uint32_t seq;
    char text[EVENT_LINE];
} EventRec;

static struct {
    volatile int on;          /* producers may push */
    int open;
    Ring ticks, steps, frames, events;
    Thread th;
    volatile int run;
    int fd;
    char path[PATH_CAP];
    uint64_t t0;
    /* the writer's */
    FfbRecTick *st_tick;
    FfbRecStep *st_step;
    FfbRecFrame *st_frame;
    EventRec *st_ev;
    unsigned n_tick, n_step, n_frame;
    char *ev_text;
    size_t ev_len;
    double ev_t0;
    double *vals;
    uint32_t *cols;
    unsigned char *zbuf;
    size_t zcap;
    unsigned char slot_hdr[16];
    unsigned slot_no, slot_used;
    unsigned chunk_no[5];
    uint64_t last_flush, written, records[5];
    uint32_t seq;
    int failed;
} R;

int ffbrec_on(void) {
    return R.on;
}

uint32_t ffbrec_seq(void) {
    return __atomic_fetch_add(&R.seq, 1u, __ATOMIC_RELAXED);
}

const char *ffbrec_path(void) {
    return R.path;
}

void ffbrec_tick(const FfbRecTick *r) {
    if (R.on) ring_push(&R.ticks, r);
}

void ffbrec_step(const FfbRecStep *r) {
    if (R.on) ring_push(&R.steps, r);
}

void ffbrec_frame(const FfbRecFrame *r) {
    if (R.on) ring_push(&R.frames, r);
}

void ffbrec_event(const char *fmt, ...) {
    EventRec e;
    va_list ap;
    if (!R.on) return;
    e.t_us = thread_now_us();
    e.seq = ffbrec_seq();
    va_start(ap, fmt);
    vsnprintf(e.text, sizeof(e.text), fmt, ap);
    va_end(ap);
    ring_push(&R.events, &e);
}

void ffbrec_kv(char *buf, size_t cap, const char *key, const char *fmt, ...) {
    size_t n = strlen(buf), v;
    va_list ap;
    if (n + 2 >= cap) return;
    n += (size_t)snprintf(buf + n, cap - n, "%s=", key);
    if (n + 2 >= cap) {
        buf[cap - 2 > n ? n : cap - 2] = 0;
        return;
    }
    v = n;
    va_start(ap, fmt);
    vsnprintf(buf + n, cap - n, fmt, ap);
    va_end(ap);
    n = strlen(buf);
    /* one line each: a value's own line ends become blanks */
    for (; v < n; v++) {
        if (buf[v] == '\n' || buf[v] == '\r') buf[v] = ' ';
    }
    if (n + 1 < cap) buf[n] = '\n', buf[n + 1] = 0;
}

/* ---- the writer ---- */

static void put_u32(unsigned char *p, uint32_t v) {
    p[0] = (unsigned char)v, p[1] = (unsigned char)(v >> 8), p[2] = (unsigned char)(v >> 16), p[3] = (unsigned char)(v >> 24);
}

static int write_at(uint64_t off, const void *buf, size_t n) {
    if (R.failed || R.fd < 0) return 0;
    if (plat_sys_seek(R.fd, (int64_t)off, PLAT_SEEK_SET) < 0 || plat_write(R.fd, buf, n) != (int)n) {
        R.failed = 1;
        return 0;
    }
    R.written += n;
    return 1;
}

static uint64_t slot_offset(unsigned no) {
    unsigned k = no < FFBREC_HEAD_SLOTS ? no : FFBREC_HEAD_SLOTS + (no - FFBREC_HEAD_SLOTS) % FFBREC_RING_SLOTS;
    return (uint64_t)FFBREC_HEADER_BYTES + (uint64_t)k * FFBREC_SLOT_BYTES;
}

static void slot_header(void) {
    memcpy(R.slot_hdr, "ORSL", 4);
    put_u32(R.slot_hdr + 4, R.slot_no);
    put_u32(R.slot_hdr + 8, R.slot_used);
    put_u32(R.slot_hdr + 12, 0);
    write_at(slot_offset(R.slot_no), R.slot_hdr, 16);
}

/* A chunk into the current slot (a new one when it does not fit): its header and data, then the slot's header. */
static void put_chunk(int stream, unsigned count, uint32_t raw_len, const unsigned char *z, uint32_t z_len, double t0) {
    unsigned char h[32];
    if (16u + 32u + z_len > FFBREC_SLOT_BYTES) return;
    if (R.slot_used + 32u + z_len > FFBREC_SLOT_BYTES) {
        /* the next slot: its header first (a ring's slot then holds nothing of its old chunks) */
        R.slot_no++;
        R.slot_used = 16;
        slot_header();
    }
    memcpy(h, "ORCH", 4);
    h[4] = (unsigned char)stream, h[5] = h[6] = h[7] = 0;
    put_u32(h + 8, R.chunk_no[stream]++);
    put_u32(h + 12, count);
    put_u32(h + 16, raw_len);
    put_u32(h + 20, z_len);
    memcpy(h + 24, &t0, 8);
    write_at(slot_offset(R.slot_no) + R.slot_used, h, 32);
    write_at(slot_offset(R.slot_no) + R.slot_used + 32, z, z_len);
    R.slot_used += 32 + z_len;
    slot_header();
    R.records[stream] += count;
}

static int compress_into(const unsigned char *src, size_t n, uLongf *z_len) {
    *z_len = (uLongf)R.zcap;
    return compress2(R.zbuf, z_len, src, (uLong)n, 6) == Z_OK;
}

/* n records of a stream of columns: each field's values over its scale, as int32 deltas; split when it would not fit
   a slot. */
static void put_columns(int stream, const void *recs, unsigned n) {
    const RecField *f = stream == 1 ? k_tick_f : stream == 2 ? k_step_f : k_frame_f;
    int nf = stream == 1 ? TICK_NF : stream == 2 ? STEP_NF : FRAME_NF, j;
    unsigned i;
    uLongf zl;
    double t0;
    if (!n) return;
    for (i = 0; i < n; i++) {
        double *v = R.vals + (size_t)i * nf;
        if (stream == 1) tick_values((const FfbRecTick *)recs + i, R.t0, v);
        else if (stream == 2) step_values((const FfbRecStep *)recs + i, R.t0, v);
        else frame_values((const FfbRecFrame *)recs + i, R.t0, v);
    }
    t0 = R.vals[0];
    for (j = 0; j < nf; j++) {
        uint32_t prev = 0;
        for (i = 0; i < n; i++) {
            double x = R.vals[(size_t)i * nf + j] / f[j].scale;
            int32_t q;
            uint32_t u;
            if (x != x) q = INT32_MIN;
            else if (x > 2147483647.0) q = INT32_MAX;
            else if (x < -2147483647.0) q = -INT32_MAX;
            else q = (int32_t)lrint(x);
            u = (uint32_t)q;
            put_u32((unsigned char *)&R.cols[(size_t)j * n + i], u - prev);
            prev = u;
        }
    }
    if (!compress_into((const unsigned char *)R.cols, (size_t)n * nf * 4, &zl)) return;
    if (16u + 32u + zl > FFBREC_SLOT_BYTES && n > 1) {
        size_t sz = stream == 1 ? sizeof(FfbRecTick) : stream == 2 ? sizeof(FfbRecStep) : sizeof(FfbRecFrame);
        unsigned h = n / 2;
        put_columns(stream, recs, h);
        put_columns(stream, (const unsigned char *)recs + h * sz, n - h);
        return;
    }
    put_chunk(stream, n, (uint32_t)((size_t)n * nf * 4), R.zbuf, (uint32_t)zl, t0);
}

static void put_events(void) {
    uLongf zl;
    unsigned lines = 0;
    size_t k;
    if (!R.ev_len) return;
    for (k = 0; k < R.ev_len; k++) lines += R.ev_text[k] == '\n';
    if (compress_into((const unsigned char *)R.ev_text, R.ev_len, &zl)) put_chunk(4, lines, (uint32_t)R.ev_len, R.zbuf, (uint32_t)zl, R.ev_t0);
    R.ev_len = 0;
}

static void event_line(double t, const char *text) {
    char line[EVENT_LINE + 32];
    size_t l;
    int n = snprintf(line, sizeof(line), "t=%.5f %s\n", t, text);
    if (n <= 0) return;
    l = (size_t)n < sizeof(line) ? (size_t)n : sizeof(line) - 1;
    line[l - 1] = '\n';
    if (R.ev_len + l >= EVENT_TEXT) put_events();
    if (R.ev_len == 0) R.ev_t0 = t;
    memcpy(R.ev_text + R.ev_len, line, l);
    R.ev_len += l;
}

/* The rings drained into the streams' stages; a stage written when full, every stage once a second, all at the end. */
static void drain(int final) {
    uint64_t now = thread_now_us();
    int flush = final || now - R.last_flush >= 1000000u;
    for (;;) {
        unsigned got = 0, k;
        k = ring_pop(&R.ticks, R.st_tick + R.n_tick, STAGE_MAX - R.n_tick);
        /* the ticks' events as lines too */
        for (unsigned i = R.n_tick; i < R.n_tick + k; i++) {
            const FfbRecTick *t = &R.st_tick[i];
            static const char *const names[] = {"", "clip_on", "clip_off", "peak", "lost", "back", "failed", "slow"};
            if (t->ev > 0 && t->ev <= FFBREC_EV_SLOW) {
                char s[120];
                snprintf(s, sizeof(s), "%s a=%.6g b=%.6g seq=%u", names[t->ev], (double)t->ev_a, (double)t->ev_b, t->seq);
                event_line((double)(t->t_us - R.t0) * 1e-6, s);
            }
        }
        R.n_tick += k, got += k;
        if (R.n_tick == STAGE_MAX) put_columns(1, R.st_tick, R.n_tick), R.n_tick = 0;
        k = ring_pop(&R.steps, R.st_step + R.n_step, STAGE_MAX - R.n_step);
        R.n_step += k, got += k;
        if (R.n_step == STAGE_MAX) put_columns(2, R.st_step, R.n_step), R.n_step = 0;
        k = ring_pop(&R.frames, R.st_frame + R.n_frame, STAGE_MAX - R.n_frame);
        R.n_frame += k, got += k;
        if (R.n_frame == STAGE_MAX) put_columns(3, R.st_frame, R.n_frame), R.n_frame = 0;
        {
            EventRec e;
            while (ring_pop(&R.events, &e, 1)) {
                char s[EVENT_LINE + 24];
                e.text[EVENT_LINE - 1] = 0;
                snprintf(s, sizeof(s), "%s seq=%u", e.text, e.seq);
                event_line((double)(e.t_us - R.t0) * 1e-6, s);
                got++;
            }
        }
        if (!got) break;
    }
    if (flush) {
        put_columns(1, R.st_tick, R.n_tick), R.n_tick = 0;
        put_columns(2, R.st_step, R.n_step), R.n_step = 0;
        put_columns(3, R.st_frame, R.n_frame), R.n_frame = 0;
        put_events();
        R.last_flush = now;
    }
}

static void writer(void *arg) {
    (void)arg;
    while (R.run) {
        thread_sleep_us(50000);
        drain(0);
    }
    drain(1);
}

/* ---- the file ---- */

static int name_cmp(const void *a, const void *b) {
    return strcmp((const char *)a, (const char *)b);
}

/* The folder's recordings past FFBREC_KEEP - 1, the oldest first (their names hold their date), removed. */
static void keep_newest(const char *dir) {
    static char names[256][64];
    int n = 0, d = plat_sys_dir_open(dir), i;
    PlatDirEntry e;
    if (d < 0) return;
    while (n < 256 && plat_sys_dir_read(d, &e) > 0) {
        size_t l = strlen(e.name);
        if (!e.st.is_dir && l > 11 && l < 64 && !strncmp(e.name, "ffb_", 4) && !strcmp(e.name + l - 7, ".ffbrec")) snprintf(names[n++], 64, "%s", e.name);
    }
    plat_sys_dir_close(d);
    qsort(names, (size_t)n, 64, name_cmp);
    for (i = 0; i + (FFBREC_KEEP - 1) < n; i++) {
        char p[PATH_CAP];
        snprintf(p, sizeof(p), "%s/%s", dir, names[i]);
        plat_remove(p);
    }
}

static void fields_line(char *buf, size_t cap, const char *key, const RecField *f, int n) {
    size_t l = strlen(buf);
    int j;
    l += (size_t)snprintf(buf + l, l < cap ? cap - l : 0, "%s=", key);
    for (j = 0; j < n && l < cap; j++) l += (size_t)snprintf(buf + l, cap - l, "%s%s:%.0e:%s", j ? ";" : "", f[j].name, f[j].scale, f[j].unit);
    if (l + 1 < cap) buf[l] = '\n', buf[l + 1] = 0;
}

/* The program's end in a session: the file closed with everything the rings hold (plat_at_exit). */
static void at_exit(void) {
    ffbrec_close(0, 0);
}

int ffbrec_open(const char *header) {
    char dir[PATH_CAP], *text;
    unsigned char *hb;
    size_t tl;
    long long now = plat_unix_time();
    time_t tt = (time_t)now;
    struct tm *lt = localtime(&tt);
    if (R.open) return 1;
    R.failed = 0;
    if (!ring_make(&R.ticks, TICKS_RING, sizeof(FfbRecTick)) || !ring_make(&R.steps, STEPS_RING, sizeof(FfbRecStep)) ||
        !ring_make(&R.frames, FRAMES_RING, sizeof(FfbRecFrame)) || !ring_make(&R.events, EVENTS_RING, sizeof(EventRec)))
        return 0;
    if (!R.st_tick) {
        size_t nf = (size_t)(TICK_NF > STEP_NF ? TICK_NF : STEP_NF);
        R.st_tick = malloc(sizeof(FfbRecTick) * STAGE_MAX);
        R.st_step = malloc(sizeof(FfbRecStep) * STAGE_MAX);
        R.st_frame = malloc(sizeof(FfbRecFrame) * STAGE_MAX);
        R.ev_text = malloc(EVENT_TEXT);
        R.vals = malloc(sizeof(double) * nf * STAGE_MAX);
        R.cols = malloc(sizeof(uint32_t) * nf * STAGE_MAX);
        R.zcap = compressBound((uLong)(sizeof(uint32_t) * nf * STAGE_MAX));
        R.zbuf = malloc(R.zcap);
    }
    if (!R.st_tick || !R.st_step || !R.st_frame || !R.ev_text || !R.vals || !R.cols || !R.zbuf) return 0;
    snprintf(dir, sizeof(dir), "%s/ffbrec", plat_port_dir());
    plat_port_dir_make();
    plat_mkdir(dir);
    keep_newest(dir);
    if (lt)
        snprintf(R.path, sizeof(R.path), "%s/ffb_%04d-%02d-%02d_%02d-%02d-%02d.ffbrec", dir, lt->tm_year + 1900, lt->tm_mon + 1, lt->tm_mday, lt->tm_hour, lt->tm_min,
                 lt->tm_sec);
    else snprintf(R.path, sizeof(R.path), "%s/ffb_%lld.ffbrec", dir, now);
    R.fd = plat_sys_open(R.path, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC);
    if (R.fd < 0) {
        R.path[0] = 0;
        return 0;
    }
    /* the header: "ORFFBREC", the format, the text with the fields */
    hb = calloc(1, FFBREC_HEADER_BYTES);
    text = calloc(1, FFBREC_HEADER_BYTES);
    if (!hb || !text) {
        free(hb);
        free(text);
        plat_sys_close(R.fd);
        R.fd = -1;
        return 0;
    }
    snprintf(text, FFBREC_HEADER_BYTES - 16, "%s", header ? header : "");
    if (lt) {
        char d[40];
        snprintf(d, sizeof(d), "%04d-%02d-%02d %02d:%02d:%02d", lt->tm_year + 1900, lt->tm_mon + 1, lt->tm_mday, lt->tm_hour, lt->tm_min, lt->tm_sec);
        ffbrec_kv(text, FFBREC_HEADER_BYTES - 16, "started", "%s", d);
    }
    ffbrec_kv(text, FFBREC_HEADER_BYTES - 16, "slots", "%d %d %d %d", FFBREC_HEADER_BYTES, FFBREC_SLOT_BYTES, FFBREC_HEAD_SLOTS, FFBREC_RING_SLOTS);
    fields_line(text, FFBREC_HEADER_BYTES - 16, "fields.ticks", k_tick_f, TICK_NF);
    fields_line(text, FFBREC_HEADER_BYTES - 16, "fields.steps", k_step_f, STEP_NF);
    fields_line(text, FFBREC_HEADER_BYTES - 16, "fields.frames", k_frame_f, FRAME_NF);
    tl = strlen(text);
    memcpy(hb, "ORFFBREC", 8);
    put_u32(hb + 8, 1);
    put_u32(hb + 12, (uint32_t)tl);
    memcpy(hb + 16, text, tl);
    R.written = 0;
    write_at(0, hb, FFBREC_HEADER_BYTES);
    free(hb);
    free(text);
    R.slot_no = 0, R.slot_used = 16;
    memset(R.chunk_no, 0, sizeof(R.chunk_no));
    memset(R.records, 0, sizeof(R.records));
    R.n_tick = R.n_step = R.n_frame = 0;
    R.ev_len = 0;
    R.seq = 0;
    R.t0 = thread_now_us();
    R.last_flush = R.t0;
    slot_header();
    R.run = 1;
    if (thread_create(&R.th, "ffb_rec", writer, 0, THREAD_CORE_ANY, 128 * 1024) != 0) {
        plat_sys_close(R.fd);
        R.fd = -1;
        R.path[0] = 0;
        return 0;
    }
    R.open = 1;
    R.on = 1;
    plat_at_exit(at_exit);
    return 1;
}

void ffbrec_close(char *summary, size_t cap) {
    char line[160];
    double span;
    if (!R.open) {
        if (summary && cap) summary[0] = 0;
        return;
    }
    span = (double)(thread_now_us() - R.t0) * 1e-6;
    snprintf(line, sizeof(line), "end span=%.3f dropped_ticks=%u dropped_steps=%u dropped_frames=%u dropped_events=%u", span, R.ticks.dropped, R.steps.dropped,
             R.frames.dropped, R.events.dropped);
    ffbrec_event("%s", line);
    R.on = 0;
    /* the producers' last pushes in flight (a tick takes microseconds) */
    thread_sleep_us(5000);
    R.run = 0;
    thread_join(&R.th);
    plat_sys_close(R.fd);
    R.fd = -1;
    R.open = 0;
    if (summary && cap)
        snprintf(summary, cap, "%.1f s, %llu ticks, %llu steps, %llu frames, %llu events, %u slots, %.0f KiB written%s; not kept: %u ticks, %u steps", span,
                 (unsigned long long)R.records[1], (unsigned long long)R.records[2], (unsigned long long)R.records[3], (unsigned long long)R.records[4],
                 R.slot_no + 1, (double)R.written / 1024.0, R.failed ? " (a write failed)" : "", R.ticks.dropped, R.steps.dropped);
}
