/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <stdint.h>

/*
 * The game's Bink videos (.bik), read with FFmpeg (libavformat's bink demuxer, libavcodec's bink and binkaudio
 * decoders: LGPL 2.1, built by cmake/ffmpeg.cmake; PORTING "Bink videos"). What the game asks of binkw32.dll, nothing
 * more: open a file, decode the next frame into 32-bit pixels, the sound of its first track, back to the first frame.
 * The file is read through the platform's files (plat.h), never loaded whole. Common code; FFmpeg is called from one
 * thread at a time (the program's main thread: it is built without threads).
 */

typedef struct BinkFile BinkFile;

/* Opens a video: 0 when the file is missing or is no Bink video FFmpeg reads (bink_error says why). sound: decode its
   first sound track (the game's full-screen videos), else none (the menus' backgrounds: BINKSNDTRACK with no track). */
BinkFile *bink_open(const char *path, int sound);
/* The same from the file's bytes (malloc'd: they become the video's, freed with it, also when it cannot be opened): the
   game opens a video from memory when its path does not open and the engine's search finds it in an archive (a MAS's
   member, read whole). */
BinkFile *bink_open_memory(uint8_t *data, size_t size, int sound);
void bink_close(BinkFile *b);

int bink_width(const BinkFile *b);
int bink_height(const BinkFile *b);
/* Frames the file holds, and their rate (frames per second, from its header). */
int bink_frames(const BinkFile *b);
double bink_fps(const BinkFile *b);
/* The sound decoded: its rate in Hz (0: none) and channels (1 or 2). */
int bink_sound_rate(const BinkFile *b);
int bink_sound_channels(const BinkFile *b);

/* Decodes the next frame (the sound packets met on the way decoded too) into rgba: width x height RGBA8, row 0 first,
   alpha from the video's alpha plane (255 without one). After the last frame the file goes back to its first, as
   Bink does. Returns the number of the frame decoded (0 the first), -1 on an error. */
int bink_next(BinkFile *b, uint8_t *rgba);
/* Back to the first frame (BinkGoto 1): the next bink_next decodes it. */
int bink_rewind(BinkFile *b);

/* Sound decoded and not yet used: *count interleaved 16-bit stereo frames at bink_sound_rate from the pointer returned
   (valid until the next call on the file); bink_sound_drop removes the first n once given to the mixer. */
const int16_t *bink_sound_peek(const BinkFile *b, int *count);
void bink_sound_drop(BinkFile *b, int n);

/* Port tool (the "movie" log lines): microseconds spent since the opening decoding the frames (FFmpeg) and converting
   them to RGBA (bink_yuv420_rgba). */
void bink_times(const BinkFile *b, uint64_t *decode_us, uint64_t *convert_us);

/* Why the last bink_open failed (FFmpeg's message, or the port's). */
const char *bink_error(void);
/* FFmpeg's version and licence, for the log ("FFmpeg 7.1.5 (libavcodec 61.19.101), LGPL version 2.1 or later"). */
const char *bink_version(void);

/* The conversion of a frame (bink.c): 4:2:0 planes, alpha optional, to RGBA8 by RAD's own rule (the bytes of the game's
   binkw32.dll), in NEON where the machine has it and in C otherwise, the same bytes. Pure; exposed for the tests. */
void bink_yuv420_rgba(const uint8_t *y, int y_stride, const uint8_t *u, int u_stride, const uint8_t *v, int v_stride, const uint8_t *a,
                      int a_stride, int w, int h, uint8_t *rgba);
/* Test word "binkcheck": the conversion against its C steps over every Y, Cb and Cr; the rows that differ (0). */
int bink_conversion_check(void);
