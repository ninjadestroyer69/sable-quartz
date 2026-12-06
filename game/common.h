/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <ctype.h>
#include <limits.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The room for a path the port keeps or builds (bytes, the final 0 included): a game folder deep in a PC's disk and a
   mod's longest relative path both fit (Windows names a path in up to 260 UTF-16 units, which UTF-8 may write longer).
   Every buffer that holds a folder (the game's, the port's own, its caches) or an absolute path has it; names and
   relative paths keep their own sizes. snprintf cuts what is longer, never past the buffer. */
#define PATH_CAP 512

/* A number read from a file as a float, made an int as the game's x86 code makes it (its truncating conversion): the
   value truncated toward zero, and for a NaN or a value outside int's range the processor's "integer indefinite",
   INT_MIN, where C leaves the conversion undefined (found by the CI's fuzzing of the AIW reader, 4 December 2026). */
static inline int file_ftoi(float f) {
    return f >= -2147483648.0f && f < 2147483648.0f ? (int)f : INT_MIN;
}

/* The game's field (spec_nombre_adversaires 1): 105 vehicle slots, 0 to 103 the field (the player and up to 103
   opponents), 104 the safety car. A table kept per car of a session is sized from these, or allocated for the session
   (ai_capacity), never smaller (PORTING "Number of opponents (the game's rule)"). */
#define GAME_FIELD_MAX 104
#define GAME_OPPONENTS_MAX (GAME_FIELD_MAX - 1)
#define GAME_SLOTS (GAME_FIELD_MAX + 1)

/* Memory that must be had (small blocks, tables): never 0. When the heap refuses, the emergency reserve (mem_reserve)
   is given back to it and the request made again; only a request that still fails stops the program, after a line
   in the log. Anything large that a load can do without (a texture, a decoded picture, a file) is asked with malloc
   or mem_try and its refusal handled by the caller (PORTING "The newlib heap, decoding and raising the textures"). */
void *xmalloc(size_t size);
void *xrealloc(void *ptr, size_t size);
/* malloc for what a load can do without: 0, and the refusal noted under `what` (mem_fail), when the heap has no such
   block or when a block of 64 KiB or more would leave the heap less than its floor (mem_floor, 4 MiB on the console:
   what xmalloc's callers still need). mem_room: the same test without taking the block. */
void *mem_try(size_t size, const char *what);
int mem_room(size_t size);
/* Game geometry (a track's collision, ground and trigger triangles, its free objects: what the physics and the AI
   stand on) comes before anything drawn. mem_must / mem_must_realloc: a block for it, taken below the floor that
   mem_try keeps; when the heap refuses, the emergency reserve goes back to the heap, then the function set by
   mem_set_relief is called (track.c gives up its largest lot of drawn vertices, which is then not drawn) and the
   request made again until it passes or nothing is left to give: only then 0, noted under `what`. Never an abort:
   the caller says the load failed. mem_need(1): until mem_need(0) every mem_try is a mem_must (the file of a game
   mesh read by mas.c). The relief function runs on the calling thread: only the loading thread asks this way. */
void *mem_must(size_t size, const char *what);
void *mem_must_realloc(void *ptr, size_t size, const char *what);
void mem_set_relief(int (*fn)(size_t size));
void mem_need(int on);
/* A block that belongs with the large ones whatever its size (the platform's large-block space on the console,
   plat_large_malloc; plain malloc elsewhere): 0 when there is no room. Grown with realloc and freed with free like any
   other. */
void *mem_large(size_t size);
/* The heap: its size, what is in use, its floor (plat.h, port.h); 0 where they are not known (a heap of no fixed size,
   the PC harness). */
size_t mem_heap_size(void);
size_t mem_heap_used(void);
size_t mem_floor(void);
/* A refused request its caller handles (kind 0), the reserve given back (1), a request that stops the program (2):
   counted, and told to the function set by mem_set_log (main.c writes the log's "heap:" lines). */
void mem_fail(const char *what, size_t bytes);
void mem_set_log(void (*fn)(const char *what, size_t bytes, int kind));
/* The emergency reserve: a block kept aside (taken again when it was given back and the heap has room). */
void mem_reserve(size_t bytes);
unsigned mem_fail_count(void);
char *xstrdup(const char *text);
void str_tolower(char *text);
void str_copy(char *dst, size_t dst_size, const char *src);
/* A speed of the rules in km/h as the game keeps it in m/s (sub_489470: the lane's limit Vp, flt_9D4B6C): the km/h
   times 0.2777777777777778 in double, stored as a float. 80 km/h gives 22.222221 m/s, one float under 80 / 3.6f
   (22.222223). spec_commandes 23.4. */
float game_kph_ms(float kph);
int str_eq(const char *a, const char *b);
char *str_trim(char *text);
/* Names at the file systems' boundary (spec_langue 3.3). The game's paths are ANSI bytes (Windows page 1252: a GDB's or
   a dictionary's text, a name typed in its code page 850 and handed to Windows as it is); the port's file systems take
   UTF-8 (the Vita's, the PC's). str_ansi_to_utf8: page 1252 to UTF-8. path_to_system: a path as the platform hands it
   to the system: each segment that is not valid UTF-8 read as page 1252 (the others, ASCII and the system's own
   UTF-8 names, unchanged); `in` itself when nothing changes, else buf. name_from_system: a name the system lists, in
   place, as the game's ANSI bytes when every character has one (else left as it is). The platform layers call them. */
#define PATH_CAP_SEG 256
void str_ansi_to_utf8(const char *in, char *out, size_t cap);
const char *path_to_system(const char *in, char *buf, size_t cap);
void name_from_system(char *name, size_t cap);
/* Two names of a folder compared as Windows' file systems compare them (a loose file the game opens by its ANSI bytes,
   spec_shared 2.3): the names in page 1252 (name_from_system gives a listing's names so), the ASCII letters and the
   page's own letters without case (0xE0 and 0xC0, 0xFF and 0x9F), every other byte as it is; 0 when equal.
   name_fs_upper: one byte so (for a hash that must agree with name_fs_cmp). */
int name_fs_cmp(const char *a, const char *b);
unsigned name_fs_upper(unsigned c);
