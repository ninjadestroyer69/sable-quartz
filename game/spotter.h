/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The spotter (spec_son 10; CommMain.cpp and CommTrigger.cpp of the game): the commentary script (GameData\Commentary),
   its queue of events read into the voice stream, and the triggers that ask for its phrases. */

/* Reads the script (spec_son 10.1) from the game's root: the series' CommentarySeries folder (else CommentaryDir) with
   the Config's CommentaryFile, then Commentary.ini; CommentaryDir with the same two; then CommentaryEnglish-USA.ini in
   GameData\Commentary and in CommentaryDir. Nothing else. Drops the script read before. */
void spotter_load(const char *root);
void spotter_free(void);

/* The start of a session (Sound::Restart): every event's last play at -1, the end of the last play at -1, no wait.
   The queue is left as it is, as in the game. */
void spotter_restart(void);

/* The voice stream stopped by the sound system (Sound's stop of every voice and stream, sub_548820: the stream's own
   stop, sub_5485C0, closes its file and empties its list): the files of the event being read that have not played yet
   are dropped with it. */
void spotter_stream_stopped(void);

/* The track left (Sound::Post, sub_54B4F0 -> sub_54FE10): the commentary object emptied, its queue of events with it
   (the game reads its script again at the next track's Sound::Init; the port keeps the one read). */
void spotter_post(void);

/* Asks for an event by name (spec_son 10.5), with its three inputs. forced: the plug-ins' flag (not the detail nor the
   probability while "Spotter Detail" is above 0). The clock is the session's (spotter_frame). */
void spotter_event(const char *name, double in1, double in2, double in3, int forced);

/* The end of a lap of the player's car (spec_son 10.6): "PlayerLaptime" with the lap's time under "Spotter Laptimes"
   (1: not in a race, 2: always, otherwise never); session 0..7 (7 the race). */
void spotter_player_lap(float laptime, int session);

/* A car as the spotter sees it (spec_son 10.7): pose (rot column-major, the car axes +x left, +y up, +z rear, in the
   world), world velocity, angular velocity in its axes, its box from the origin (front along -z, rear along +z, left
   along +x, right along -x; the feelers' extents with the game's margins) and whether it counts. */
typedef struct SpotCar {
    float pos[3], rot[9], vel[3], spin[3];
    float front, rear, left, right;
    int id;          /* the caller's (its acceleration is kept by id between two looks) */
    int present;     /* on the track, out of the pit lane */
} SpotCar;

/* One frame of the session's sound (sub_54F1E0): the trigger of the cars around (every 0.25 s of the clock), then the
   queue. clock: the session's seconds (stopped in a pause). oval: the track's TrackType is one of the game's ovals
   (track_is_oval). racing: the player's car is on the green flag (not formation, caution, finished; not in the pit lane:
   player->present). player null: no player's car (monitor), only the queue runs. */
typedef struct SpotFrame {
    double clock;
    int session;
    int oval;
    int racing;
    const SpotCar *player;
    const SpotCar *cars;
    int count;
} SpotFrame;
void spotter_frame(const SpotFrame *f);

/* Test word "spotlog": a line for each phrase asked and each event played. The script's errors are always written (the
   game's trace). Lines go out through sound_test_take. */
void spotter_test_log(int on);
void spotter_take_log(void (*emit)(const char *line));

/* The port's tools: the box of a car from its feelers (lo, hi from the CG, car axes) and its CG (car axes, from the
   origin): front = max(-z) + 0.05, rear = max(z) + 0.05, left = 0.75 max(x), right = 0.75 max(-x) (sub_5A1630). */
void spotter_box(const float lo[3], const float hi[3], const float cg[3], SpotCar *out);
