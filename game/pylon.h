/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* The number pylon of a track (spec_circuits 11.1; onscreen.cpp, sub_4BAF80 and sub_4B7670 as landmarks): every second
   the scene's texture named by the GDB's ScoreboardBackground is put back to its picture and the car numbers of the
   first ScoreboardMaxEntries places are written on it in the ScoreboardFont, from (StartX, StartY) by (IncX, IncY). */

/* While the track's files are open: the GDB's keys, the font and the background's picture. read gives a file of the
   scene's window (0 when it has none). */
void pylon_load(int (*read)(const char *name, uint8_t **data, size_t *size));
void pylon_unload(void);
/* The key the scene's textures are matched by (the background's name without extension, upper case), "" without a
   pylon. */
const char *pylon_key(void);
/* Each frame of a session (main thread): 1 when the second is up and the picture is to be made again now. */
int pylon_due(void);
/* The picture made with numbers[0..n) (places 1 to n, MaxEntries at most), written into the texture the scene shows. */
void pylon_draw(const char *const *numbers, int n);
/* The texture the scene's batches show instead of the background, 0 before the first picture. */
unsigned pylon_texture(void);
/* The car number of a VEH (its Number key, 7 characters at most as the game keeps it), "" none. */
void pylon_number_of(const char *veh_path, char *out, size_t cap);
/* One line for log.txt. */
void pylon_report(char *out, size_t cap);
