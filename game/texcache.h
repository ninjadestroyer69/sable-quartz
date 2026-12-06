/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "common.h"
#include "fsutil.h"

/* ---- The cars' large textures, capped once and kept on the card (port; PORTING "Car texture cache") ----
   A choice of the port, not of the game: ~Texture Max Size (rfvita_options.ini, 1024 by default, 0 the game's sizes)
   caps the textures of the car models; the game's own rules (Texture Detail and the overrides, the levels the GPU
   memory budget adds) then apply to the capped texture as they would to a file of that size, and a map the game
   never reduces (stage flag 0x1) is left alone.
   The cap is exact without the cache: a DDS loses its stored levels above the cap (image_dds_cut, never compressed
   again: a DDS without a stored level at the cap keeps its size), a BMP / TGA is decoded by bands at the cap's level
   (image_decode_level). The cache only keeps that result so that a load reads 1 MiB instead of inflating 5 or 16:
   one file a texture under ux0:data/rfvita/cache/textures/, never a file of the game or of a mod, and the folder can
   be deleted at any time (everything is made again).
   An entry is the capped texture as the load hands it on: the capped DDS file (header and stored levels, the bytes
   image_dds_cut leaves), or the RGBA texels image_decode_level gives at the cap, with the game's colour keys of a
   material stage (image.h: key 0 for a stage the game does not key, image_stage_key for one it keys). Its key: the
   source file's path, the member's name, offset and size in a MAS, the source file's size and modification date,
   the colour keys, the cap and the format's version (TEXCACHE_VERSION: 2 since the game's colour keys, 21 November
   2026, which changed the texels of the pictures keyed or with opaque magenta; 3 since the 32-bit BMPs that Direct3D
   reads with an alpha channel, 30 November 2026, whose texels keep their alpha, and the entry's flag 2 that says the
   picture's file has one; 4 since every file kind Direct3D reads, 5 December 2026, which refuses a top-origin RLE TGA
   whose packet crosses a row and reads the 16-bit, grey and colour-mapped ones). */
#define TEXCACHE_VERSION 4u

typedef struct TexcacheProgress {
    int phase;          /* 0 looking for the large textures, 1 converting, 2 not enough room on the card */
    int done, total;    /* phase 0: files and archives looked into; phase 1: textures */
    int failed;
    uint64_t read_bytes, written_bytes;
    uint64_t need_bytes, free_bytes; /* phase 2: the estimate of what is still to write, the card's free bytes */
    unsigned elapsed_s;
    int left_s; /* -1 not known yet */
} TexcacheProgress;

/* Draws a frame of the start-up screen; returns 1 when the player asks to go on to the game (the rest is converted
   at the next start). In phase 2 it returns 1 once the player has read the message. */
typedef int (*TexcacheFrame)(void *ctx, const TexcacheProgress *p);

/* cap: ~Texture Max Size (0: the game's sizes, no cache); use_cache: ~Texture Cache (0: the cap without the cache). */
void texcache_setup(const char *root, int cap, int use_cache);
int texcache_cap(void);
/* The catalogue's scan gives every file under GameData\Vehicles with its listing stamp (content.c): the archives and
   the loose textures are noted for texcache_startup, which then opens only what is new or changed. */
void texcache_scan_begin(void);
void texcache_scan_file(const char *path, const char *name, const FsStamp *st);
/* At start-up, after the catalogue: finds the large textures of the installed cars, checks the card's room, converts
   what is missing on the free cores and keeps the index. test_stop > 0: stops as if skipped after that many textures;
   test_kill > 0: calls kill() after that many (tests: the game quit in the middle). */
void texcache_startup(TexcacheFrame frame, void *ctx, void (*log)(const char *line), int test_stop, int test_kill, void (*kill)(void));

/* Test (autotest "texfree=N"): the card is taken to have that many bytes free. */
void texcache_test_free(uint64_t bytes);

/* A car's load. texcache_get: the entry of the texture taken from that file (member "" for a loose file) when there
   is one and it is up to date: the capped DDS file (*w = 0) or the RGBA texels at the cap (*w, *h), malloc'd; 0
   otherwise, the load then reads the file itself. A DDS entry does not depend on the colour key. *falpha (may be 0):
   for a picture, image_file_alpha of its file as the entry was made (a 32-bit BMP's needs its texels, which the load
   does not read). */
int texcache_get(const char *path, const char *member, uint32_t key, uint8_t **data, size_t *size, int *w, int *h, int *falpha);
/* The load read a file itself in `us` microseconds and capped it (capped 1): counted for the log; when the cache
   does not know the file (a file outside GameData\Vehicles, a new colour key), it is noted for the next start. */
void texcache_note_whole(const char *path, const char *member, uint32_t key, size_t file_bytes, uint64_t us, int capped);
/* The time `models` car models took to load (spin.c; 0: time that goes with models already counted, the textures of a
   field's models made together), for the same line. */
void texcache_note_model(uint64_t us, int models);
/* The line of log.txt on the loads since the last one: 1 when there is something to say and no load is going on. */
int texcache_take_line(char *out, size_t cap);
/* Test (autotest "texverify"): every `stride`-th entry compared byte for byte with what the load makes of the whole
   file (image_dds_cut, image_decode_level). */
void texcache_verify(int stride, TexcacheFrame frame, void *ctx, void (*log)(const char *line));
