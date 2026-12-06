/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* The Replay Studio of rFactor 1 ("ReplayFridge", spec_replay 9): a timeline whose type-1 track holds clips, each a
   piece of the replay (its times on the timeline and in the replay), the camera it is seen with, bookmarks and video
   effects; the edits (Split, Copy, Delete, Move, bookmarks) with an undo history; the timeline's speeds; the block it
   writes in the .Vcr. Every file played back is played through it (sub_53FE80). */

/* Speeds of the timeline (sub_543810, sub_541F90). */
enum {
    STUDIO_RR8, STUDIO_RR4, STUDIO_BACK, STUDIO_SLOW_BACK, STUDIO_PAUSE, STUDIO_PLAY, STUDIO_SLOW_FWD, STUDIO_FF4, STUDIO_FF8,
    STUDIO_FRAME
};

/* A clip's camera (sub_5445A0, sub_541C80): the camera manager's group (1, 2, 4, 8 the track's camera groups, 9 their
   cycle, 11 nose, 12 cockpit, 13 TV cockpit, 14 onboard, 15 swingman), the camera's name, the watched car's slot. */
typedef struct StudioCamera {
    int group;
    char name[64];
    int target;
} StudioCamera;

/* The byte stream of the .Vcr block (spec_replay 9.4): read returns 0 at a short read. */
typedef struct StudioIO {
    void *ctx;
    int (*read)(void *ctx, void *out, size_t n);
    void (*write)(void *ctx, const void *data, size_t n);
} StudioIO;

/* No track, time 0, paused (a recording's block: sub_5455C0). */
void studio_clear(void);
/* The .Vcr block (sub_545490 / sub_5430D0). studio_read takes an undo image (sub_4501D0 then sub_53FDB0). */
int studio_read(StudioIO *io);
void studio_write(StudioIO *io);
/* State of the studio (sub_53F8C0): 0 none, 1 a file played in the studio; the export states 2 and 3 are not ported
   (spec_replay 13). */
void studio_set_active(int on);
int studio_active(void);
/* Each frame of a file playback (sub_540D80, sub_543810): the new timeline of a block without a type-1 track (one clip
   from start to end of the replay, the camera given, sub_5455E0), then the speed; wrap: Replay Wraparound. Returns the
   replay time the timeline shows. paused: the game is paused (the timeline holds). */
double studio_frame(double dt, double rec_start, double rec_end, const StudioCamera *cam, int wrap, int paused);
/* The timeline's time, its range [start ; end], the replay time of its time (sub_5434A0). */
double studio_time(void);
void studio_range(double *start, double *end);
double studio_source(double t);
/* Places the time (sub_541FE0): only within [start ; end]; returns 1 when placed. The replay jumps to the given time
   until the next frame maps it (literal: the time is not mapped there). */
int studio_seek(double t);
int studio_speed(void);
void studio_set_speed(int s);
float studio_fps(void);
/* Clips of the type-1 track in order: in / out on the timeline; the current one (the clip of the time, the last at the
   end: sub_53F690), -1 none. */
int studio_clip_count(void);
int studio_clip(int i, float *in, float *out);
int studio_current_clip(void);
/* The current clip's camera (applied each frame to the picture, sub_50C600 -> sub_541DE0); 0 without clip. */
int studio_clip_camera(StudioCamera *out);
/* The camera became another one during the playback (sub_44B5F0 -> sub_541C80): it is the current clip's from now on
   (an undo image when it changed). */
void studio_camera_changed(const StudioCamera *cam);
/* The edits at the time (spec_replay 9.7). cam: the active camera (a copy takes its name, sub_544840). Each returns 1
   when something was done. */
int studio_split(const StudioCamera *cam);
int studio_copy(const StudioCamera *cam);
int studio_delete(void);
int studio_move(int right);
void studio_next_clip(int forward);
void studio_bookmark_add(void);
void studio_bookmark_remove(void);
void studio_bookmark_remove_all(void);
void studio_bookmark_next(int forward);
/* Ctrl+Z / Ctrl+Y (sub_53F730, sub_53F790). */
int studio_undo(void);
int studio_redo(void);
/* The edited flag (byte_AEDFD4): raised by the edits, lowered by Save and Save As. */
int studio_edited(void);
void studio_set_edited(int on);
/* The windows the Save keeps (sub_44C470): per clip [source in - 3 ; source out + 3]; 0 when the studio has no clip
   (the whole recording). min_src / max_src: the range written. */
int studio_windows(float *win, int cap, float *min_src, float *max_src);
/* Thumbnails of the clips (sub_541B30): the clip's dirty flag, taken by the drawing (1 when it is to be made again). */
int studio_clip_take_dirty(int i);
/* The port's place of clip i's picture (race_studio_thumb), 0 none; a new clip, a copy and a clip read again have none.
   studio_clip_cam: its camera (group, name, the watched car's slot). */
int studio_clip_thumb(int i);
void studio_clip_set_thumb(int i, int id);
int studio_clip_cam(int i, StudioCamera *out);
/* One line about the timeline for the test log. */
int studio_debug_line(char *out, size_t cap);
