/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "ffbmodel.h"

#include <stddef.h>
#include <stdint.h>

/* The force feedback's recorder (PC manual, "The force feedback's recorder"; rfpc.ini's FFBRecord, off by default: the
   launcher's card "Force feedback", "Record the force feedback (for a report)"). A file a session in the port's folder,
   <port>/ffbrec/ffb_<date>_<time>.ffbrec, for a player or a tester to send what happened in his wheel: numbers only
   (the program's revision, the wheel's product name and USB identity as DirectInput gives them, the force feedback's
   settings), then at each tick of the force feedback's thread what it read, every stage of the model and what it sent
   with the device's answer and its time; each step of the car's torque; each frame's ingestion; the events (the marks
   the driver makes with a key or a button of his wheel, the clips, the peaks, a device lost and back, a pause, a car,
   the settings made again).
   No cost in the force feedback's thread: it copies its tick into a ring allocated at the first session (nothing
   allocated, nothing written to the disk, no lock); the frame does the same with its steps. A thread of the recorder's
   own drains the rings every 50 ms, packs each stream in columns, compresses them (zlib) and writes them in slots: the
   session's start (FFBREC_HEAD_SLOTS) then a ring of its last minutes (FFBREC_RING_SLOTS), the oldest slot written over,
   so that the file never passes FFBREC_MAX_BYTES; at most FFBREC_KEEP recordings are kept in the folder (the oldest
   removed when a new one starts). The simulation reads none of it.

   The file (little endian; read by tools/ffbrec.py):
   - its first FFBREC_HEADER_BYTES: "ORFFBREC", u32 the format (1), u32 the text's length, the header's text (UTF-8, lines
     "key=value": the revision, the wheel, the settings, each stream's fields "name:scale:unit" with ';' between), zeros;
   - then slots of FFBREC_SLOT_BYTES: "ORSL", u32 its number in the order written (0, 1, ...), u32 the bytes used (these
     16 included), u32 0; then chunks: "ORCH", u8 its stream (1 ticks, 2 steps, 3 frames, 4 events), three bytes 0, u32
     its number in its stream, u32 its records, u32 the raw length, u32 the compressed length, f64 its first record's
     time, then the zlib data. Slot k of the file is written k-th while k < FFBREC_HEAD_SLOTS, then the ring's slots in
     turn (the slot numbers give the order back);
   - a stream of records (ticks, steps, frames), raw: for each field of the header's list, in that order, every record's
     value over the field's scale rounded to an int32 (NaN: -2^31), the first as it is and each next as its difference
     from the one before (mod 2^32); events: lines of text "t=<s> <kind> key=value ...". Times: seconds since the
     recording's start (the ticks, the frames, the events), the steps' own clock (the steps). */

#define FFBREC_HEADER_BYTES 65536
#define FFBREC_SLOT_BYTES 65536
#define FFBREC_HEAD_SLOTS 32
#define FFBREC_RING_SLOTS 224
#define FFBREC_MAX_BYTES (FFBREC_HEADER_BYTES + (FFBREC_HEAD_SLOTS + FFBREC_RING_SLOTS) * FFBREC_SLOT_BYTES)
#define FFBREC_KEEP 10

/* One tick of the force feedback's thread (ffb.c, out_tick): its time, the wheel's reading, the level's sending and the
   device's answer, the player's stages (FfbTrace), an event of the tick (FFBREC_EV_*, 0 none) and its two values. */
enum { FFBREC_EV_CLIP_ON = 1, FFBREC_EV_CLIP_OFF, FFBREC_EV_PEAK, FFBREC_EV_LOST, FFBREC_EV_BACK, FFBREC_EV_FAILED, FFBREC_EV_SLOW };
typedef struct FfbRecTick {
    uint64_t t_us;       /* thread_now_us, under the player's lock */
    uint32_t seq;        /* ffbrec_seq under the player's lock: the order of the ticks, the steps and the frames */
    float dt;            /* s since the last tick */
    float read_us;       /* the wheel's reading (controls_sample_steer) */
    float call_us;       /* the level's sending (plat_ffb_update), 0 none */
    int32_t hr;          /* its result (plat_ffb_last_result) */
    int sent, level;     /* sent at this tick, the level last sent (x 10000) */
    int have_u;          /* the wheel read */
    double tp;           /* the steps' clock played */
    int ev;
    float ev_a, ev_b;
    FfbTrace tr;
    /* Real Feel's (~Force Feedback Model 2: a tick a frame, no thread): the telemetry's rack force (N), its value before
       the mix, the standstill model's force (-1..1), the game's value (input max's units) */
    float rf_rack, rf_value, rf_still, rf_game;
} FfbRecTick;

/* One step of the car's torque as the frame queued it (ffb.c, model_frame): its clock and when it was queued, the
   torque and its parts
   (FfbTorque), the level the frame made of it (at the game's full force) and its clip, the car driven by the player. */
typedef struct FfbRecStep {
    double t;
    uint64_t t_us;       /* when the frame queued it (thread_now_us) */
    uint32_t seq;        /* ffbrec_seq, after it was queued */
    FfbTorque tq;
    float level;
    int clip, own;
} FfbRecStep;

/* One frame's ingestion: its time, its last step's clock, the real time since the last frame's steps, the steps queued
   (the player's), the player's aim
   (the fade's target), Mimic Steering's level, the playback's depth behind the newest step. */
typedef struct FfbRecFrame {
    uint64_t t_us;
    uint32_t seq;
    double t_step;       /* the clock of the last step it queued (its steps: the player's after the frame before's) */
    float interval;
    int steps, own;
    float target, mimic, depth;
} FfbRecFrame;

/* Opens a recording (the main thread, at a session's start): the rings the first time, the file in <port>/ffbrec (the
   oldest past FFBREC_KEEP removed), its header (header: the text, lines "key=value", the fields added here), the
   writer's thread. 1 opened (its path: ffbrec_path), 0 not. */
int ffbrec_open(const char *header);
const char *ffbrec_path(void);
/* 1 while a recording is open (any thread). */
int ffbrec_on(void);
/* The next number of the order in which the player's lock saw the ticks, the steps queued and the frames' ingestion
   (and the events): taken under that lock, it lets a replay give the player everything in the same order (any thread). */
uint32_t ffbrec_seq(void);
/* The force feedback's thread: its tick (copied, nothing else). */
void ffbrec_tick(const FfbRecTick *r);
/* The frame: a step, a frame's ingestion, an event (one line "kind key=value ...", printf's format; its time now). */
void ffbrec_step(const FfbRecStep *r);
void ffbrec_frame(const FfbRecFrame *r);
void ffbrec_event(const char *fmt, ...);
/* The session's end (the main thread): the writer drains the rings and closes the file; summary (when given) says
   what was written: the time recorded, the records, the bytes, the records the rings could not hold. */
void ffbrec_close(char *summary, size_t cap);
/* The header's helper: "key=value\n" appended to buf (cap its size), printf's format for the value. */
void ffbrec_kv(char *buf, size_t cap, const char *key, const char *fmt, ...);
