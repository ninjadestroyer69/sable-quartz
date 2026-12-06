/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The game's texture animations (texanim.h; spec_circuits 11). Own code after the behaviour read in the exe. */
#include "texanim.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "common.h"

typedef struct Clock {
    char name[64];
    float period; /* 1 / rate, the stage's value as the game keeps it */
    float acc;
    int due;
} Clock;

static Clock *g_clock;
static int g_clock_n, g_clock_cap, g_due_n;
static unsigned g_steps;

int texanim_clock(const char *material, float rate) {
    int i;
    if (!material) material = "";
    for (i = 0; i < g_clock_n; i++) {
        if (strcasecmp(g_clock[i].name, material) == 0) return i;
    }
    if (g_clock_n >= g_clock_cap) {
        int cap = g_clock_cap ? g_clock_cap * 2 : 64;
        Clock *grown = realloc(g_clock, (size_t)cap * sizeof(Clock));
        if (!grown || cap > 32767) return -1;
        g_clock = grown;
        g_clock_cap = cap;
    }
    memset(&g_clock[g_clock_n], 0, sizeof(Clock));
    str_copy(g_clock[g_clock_n].name, sizeof(g_clock[0].name), material);
    /* The loader keeps 1 / rate: a rate of 0 is a period no frame reaches. */
    g_clock[g_clock_n].period = rate != 0.0f ? 1.0f / rate : INFINITY;
    return g_clock_n++;
}

void texanim_init(TexAnim *a, int clock, int type, const uint8_t *seq, int n) {
    memset(a, 0, sizeof(*a));
    a->clock = -1;
    if (clock < 0 || n < 1 || !seq) return;
    if (n > (int)sizeof(a->seq)) n = (int)sizeof(a->seq);
    a->clock = (int16_t)clock;
    a->type = (uint16_t)type;
    a->n = (uint8_t)n;
    memcpy(a->seq, seq, (size_t)n);
}

void texanim_tick(float dt) {
    int i;
    if (!(dt >= 0.0f)) dt = 0.0f;
    g_due_n = 0;
    for (i = 0; i < g_clock_n; i++) {
        Clock *c = &g_clock[i];
        /* Under the period the time adds up and the clock rests; reached, it is due for this frame and keeps the rest of
           the division (this frame's time is not added). */
        if (c->period > c->acc) {
            c->due = 0;
            c->acc += dt;
        } else {
            c->due = 1;
            c->acc = fmodf(c->acc, c->period);
            g_due_n++;
        }
    }
}

int texanim_moves(int type) {
    int mode = type & 0xF;
    return mode >= 1 && mode <= 4;
}

int texanim_drawn(TexAnim *a) {
    int c, n, before;
    if (a->clock < 0 || a->clock >= g_clock_n || a->stop || a->hold || !g_clock[a->clock].due) return 0;
    n = a->n;
    c = a->counter;
    if (c >= n) return 0;
    before = texanim_file(a);
    switch (a->type & 0xF) {
    case 1:
        if (++c >= n) c = n - c;
        break;
    case 2:
        if (c < n - 1) c++;
        if (c >= n) c = n - 1;
        break;
    case 3:
        if (c == n - 1) c = -c;
        c++;
        break;
    case 4:
        if (++c >= n) {
            a->off = 1;
            c = -1;
        }
        break;
    default:
        return 0;
    }
    if ((a->type & 0x100) && c == 0) c = 1;
    a->counter = (int16_t)c;
    g_steps++;
    return texanim_file(a) != before;
}

int texanim_file(const TexAnim *a) {
    int k;
    if (a->clock < 0 || a->stop || !a->n) return 0;
    k = a->counter < 0 ? -a->counter : a->counter;
    if (k >= a->n) k = a->n - 1;
    return a->seq[k];
}

int texanim_entry(const TexAnim *a) {
    if (a->clock < 0 || a->stop || !a->n) return -1;
    return a->counter < 0 ? -a->counter : a->counter;
}

void texanim_play(TexAnim *a) {
    if (a->clock < 0) return;
    a->stop = 0;
    a->hold = 0;
    a->counter = (a->type & 0x100) ? 1 : 0;
}

void texanim_hold(TexAnim *a) {
    if (a->clock < 0) return;
    a->hold = 1;
    a->counter = (a->type & 0x100) ? 1 : 0;
}

void texanim_stop(TexAnim *a) {
    if (a->clock < 0) return;
    a->stop = 1;
    a->counter = 0;
}

void texanim_image(TexAnim *a, int k) {
    if (a->clock < 0) return;
    if (k < a->n) a->counter = (int16_t)k;
}

void texanim_counts(int *clocks, int *due, unsigned *steps) {
    if (clocks) *clocks = g_clock_n;
    if (due) *due = g_due_n;
    if (steps) *steps = g_steps;
    g_steps = 0;
}
