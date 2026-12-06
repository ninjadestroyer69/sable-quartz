/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "plat.h"

#include <stdint.h>

/* The game's random generator (PORTING "The game's random generator"): rand() and srand() of the C run-time rFactor
   was built with (MSVC 2005; in the exe, srand at 0x63FDB1 and rand at 0x63FDBE as landmarks). Each thread keeps one
   word w; a draw makes it w * 214013 + 2531011 and gives its bits 16 to 30: 0 .. GAME_RAND_MAX. A new thread's word is
   1 (thread_rand_state, plat.h), and the simulation's steps carry theirs from thread to thread (ThreadState), so the
   draws are the same in series and beside the drawing.

   Every draw of the port that stands for one of the game's rand() goes through here. The game seeds the generator with
   the clock (GetTickCount) when it loads a mod, then draws its two shared tables of 256 (apps.c open_mod,
   particles_random_tables); a test run (autotest.txt) takes a fixed seed. The port's own sequences (the damage and
   preparation draws of physics.c, the weather's, the debris of spin.c, the rain lights of weather_fx.c) stay apart. */

#define GAME_RAND_MAX 32767

static inline int game_rand(void) {
    unsigned long long *w = thread_rand_state();
    uint32_t v = (uint32_t)*w * 214013u + 2531011u;
    *w = v;
    return (int)((v >> 16) & 0x7FFF);
}

static inline void game_srand(unsigned seed) {
    *thread_rand_state() = seed;
}

/* A uniform draw in [0, 1] made as the game makes the values of its shared table u (rand x 1/32767 in float,
   sub_5BD200): for the port's draws of a u where the game reads that table (the table's own order cannot be kept: the
   game's effects read it at each frame). */
static inline float game_rand_u(void) {
    return (float)game_rand() * (1.0f / 32767.0f);
}
