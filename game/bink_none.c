/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The video player of a program that plays none (bink.h): cartool.exe, Car Tool, links this piece instead of bink.c, so
   that it carries no FFmpeg (cmake/sources.cmake, RFV_SOURCES_VIDEO_NONE; docs/RELEASING.md). Every video is refused,
   as a missing file is: movie.c then shows none, the way it does when a video is absent. rfpc.exe and the Vita link
   bink.c and play the game's videos. */
#include "bink.h"

#include <stdlib.h>

static const char k_none[] = "this program plays no video (Car Tool)";

BinkFile *bink_open(const char *path, int sound) {
    (void)path;
    (void)sound;
    return 0;
}

BinkFile *bink_open_memory(uint8_t *data, size_t size, int sound) {
    (void)size;
    (void)sound;
    free(data);
    return 0;
}

void bink_close(BinkFile *b) {
    (void)b;
}

int bink_width(const BinkFile *b) {
    (void)b;
    return 0;
}

int bink_height(const BinkFile *b) {
    (void)b;
    return 0;
}

int bink_frames(const BinkFile *b) {
    (void)b;
    return 0;
}

double bink_fps(const BinkFile *b) {
    (void)b;
    return 0.0;
}

int bink_sound_rate(const BinkFile *b) {
    (void)b;
    return 0;
}

int bink_sound_channels(const BinkFile *b) {
    (void)b;
    return 0;
}

int bink_next(BinkFile *b, uint8_t *rgba) {
    (void)b;
    (void)rgba;
    return -1;
}

int bink_rewind(BinkFile *b) {
    (void)b;
    return -1;
}

const int16_t *bink_sound_peek(const BinkFile *b, int *count) {
    (void)b;
    if (count) *count = 0;
    return 0;
}

void bink_sound_drop(BinkFile *b, int n) {
    (void)b;
    (void)n;
}

void bink_times(const BinkFile *b, uint64_t *decode_us, uint64_t *convert_us) {
    (void)b;
    if (decode_us) *decode_us = 0;
    if (convert_us) *convert_us = 0;
}

const char *bink_error(void) {
    return k_none;
}

const char *bink_version(void) {
    return "no video player (no FFmpeg): Car Tool shows no video";
}

int bink_conversion_check(void) {
    return -1;
}
