/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stdint.h>

/* The game's texture animations (spec_circuits 11): the <base>NN files of a material's animated stage, played by the
   engine. One clock per material name (materials are global by name in the game): every period (1 / the stage's rate)
   of game time, the clock is "due" for one frame, and each draw of a playing mesh in a view during that frame moves its
   counter one step by the stage's mode. The file shown is <base>00 while the animation is stopped, else the entry of
   the playback order at |counter|. */

typedef struct TexAnim {
    int16_t clock;    /* its material's clock, -1 none (a plain texture) */
    uint16_t type;    /* the stage's mode word: low 4 bits 1 loop, 2 once, 3 back and forth, 4 once then the instance
                         switched off, other none; 0x100: entry 0 is skipped */
    uint8_t n;        /* entries of the playback order */
    uint8_t stop;     /* stopped: <base>00 shown, no step */
    uint8_t hold;     /* held: the entry at the counter shown, no step */
    uint8_t off;      /* mode 4 ran out: the instance is switched off */
    int16_t counter;
    uint8_t seq[16];  /* playback order (file numbers) */
} TexAnim;

/* The clock of a material (made at its first call); rate is the stage's own (images per second, 0: never due). -1 when
   the table cannot grow. */
int texanim_clock(const char *material, float rate);
/* An animation as a primitive starts in the game: playing, counter 0. clock -1 or n < 2 leaves it plain. */
void texanim_init(TexAnim *a, int clock, int type, const uint8_t *seq, int n);
/* Once a frame, before the frame's draws: dt the frame's game time (paused 0). */
void texanim_tick(float dt);
/* The mesh of a is drawn in a view: one step when its clock is due this frame. 1 when the file shown changed. */
int texanim_drawn(TexAnim *a);
/* The file number shown (0: <base>00). */
int texanim_file(const TexAnim *a);
/* The entry of the playback order the counter points at (|counter|, not bounded by this order: another stage of the
   material reads its own order with it, sub_5D1350), -1 when stopped (every stage shows its file 00) or plain. */
int texanim_entry(const TexAnim *a);
/* The engine's four calls on an animated material (sub_5D1640, sub_5D1770, sub_5D1510, sub_5D0950 as landmarks). */
void texanim_play(TexAnim *a);
void texanim_hold(TexAnim *a);
void texanim_stop(TexAnim *a);
void texanim_image(TexAnim *a, int k);
/* 1 when the stage plays by itself (mode 1 to 4). */
int texanim_moves(int type);
/* Port tool: clocks made, clocks due this frame, steps taken since the last call. */
void texanim_counts(int *clocks, int *due, unsigned *steps);
