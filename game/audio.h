/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* 48 kHz stereo mixer on the platform's sound output (plat.h). Voices play cached samples; streams decode MP3 on a
   feeder thread. */

/* AUDIO_BUS_MOVIE: the videos' sound (movie.c), at the volume its stream is given (sound.c never sets this bus). */
enum { AUDIO_BUS_UI, AUDIO_BUS_MUSIC, AUDIO_BUS_FX, AUDIO_BUS_ENGINE, AUDIO_BUS_VOICE, AUDIO_BUS_AMBIENT, AUDIO_BUS_MOVIE, AUDIO_BUSES };
enum { AUDIO_GROUP_UI, AUDIO_GROUP_CAR, AUDIO_GROUP_TRACK, AUDIO_GROUP_MISC, AUDIO_GROUP_CAR2, AUDIO_GROUPS };
/* AUDIO_STREAM_MOVIE: fed by the caller (audio_stream_feed), never a file. */
enum { AUDIO_STREAM_MUSIC, AUDIO_STREAM_VOICE, AUDIO_STREAM_AMBIENT, AUDIO_STREAM_PIT, AUDIO_STREAM_MOVIE, AUDIO_STREAMS };

#define AUDIO_RATE 48000
/* The game's bound: Miles 7.0d (its mss32.dll) mixes 64 samples at most (DIG_MIXER_CHANNELS, 64 by default), which the
   game never changes (it sets only two other preferences, sub_548060, sub_54A140; spec_finitions_pc 4.2). */
#define AUDIO_VOICES 64

typedef struct AudioSample AudioSample;

int audio_init(void);
void audio_shutdown(void);
/* Port tools. The "prof sound:" line: the mixer's blocks since the last call, their time, voices and streams.
   The test word "soundrec=S": the next S seconds of the output kept and written as a WAV (16-bit stereo, 48 kHz) to
   path once full (audio_test_record_done, called every frame, returns 1 then). */
void audio_prof_line(char *out, size_t cap);
void audio_test_record(const char *path, float seconds);
int audio_test_record_done(void);

/* OR into the group of audio_sample() to keep stereo files as mono (half the memory). */
#define AUDIO_MONO 0x100

/* WAV or MP3 file decoded once per path; freed with its group (voices using it are stopped first). */
AudioSample *audio_sample(const char *path, int group);
/* Port tool ("carsurvey"): whether audio_sample would take the file at path, from its first bytes only (modfs_peek: an
   archive's member is not unpacked): 1 taken, 0 refused (why says why: the format, the channels, the rate...). An MP3 is
   taken when its first bytes are an ID3 tag or an MPEG frame. */
int audio_probe(const char *path, char *why, size_t cap);
void audio_free_group(int group);
/* Port tool: samples loaded and refused since the last call, KiB of the loaded ones, the last one refused and why. */
void audio_load_stats(unsigned *ok, unsigned *failed, unsigned *kib, const char **name, const char **why);
float audio_sample_seconds(const AudioSample *s);

/* Returns a voice handle or -1. pan -1 left .. 1 right, pitch 1 = original speed. Looping voices fade in.
   Voices split volume between the channels (0.5 each when centred, 0.2/0.8 at full pan); streams play at full
   volume on both. audio_set() changes glide in over ~25 ms. */
int audio_play(AudioSample *s, int bus, float volume, float pan, float pitch, int loop);
void audio_set(int voice, float volume, float pan, float pitch);
/* Moves a voice to this share (0..1) of its sample: a loop that starts anywhere (the game's crowd). */
void audio_seek(int voice, float share);
void audio_stop(int voice);
int audio_active(int voice);
void audio_stop_bus(int bus);
int audio_bus_voices(int bus);
void audio_bus_volume(int bus, float volume);
void audio_bus_pause(int bus, int paused);

/* MP3 from a loose file, or "archive.mas|member" for a member of a MAS archive. Opening happens on the feeder thread. */
void audio_stream_play(int stream, const char *path, int bus, float volume, int loop);
void audio_stream_volume(int stream, float volume);
void audio_stream_pause(int stream, int paused);
void audio_stream_stop(int stream);
/* 1 from audio_stream_play until the stream has played out or failed to open. */
int audio_stream_busy(int stream);
/* 1 while the stream is paused (audio_stream_pause). */
int audio_stream_paused(int stream);
/* A stream the caller feeds instead of a file (a video's sound, movie.c; only AUDIO_STREAM_MOVIE): 16-bit stereo frames
   at `rate` Hz given by audio_stream_push, played as they come; audio_stream_stop ends it. 0 without the sound
   output. */
int audio_stream_feed(int stream, int bus, float volume, int rate);
/* Interleaved stereo frames written to a fed stream's ring: returns how many it took (fewer when the ring is full). */
int audio_stream_push(int stream, const int16_t *frames, int count);
/* Frames written to a fed stream and not yet played. */
int audio_stream_queued(int stream);
