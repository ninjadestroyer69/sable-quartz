/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The re-simulation by sampling (multiplayer, the cheating step's second part; docs/MULTIPLAYER.md, "Cheating: the
   re-simulation"; manual, "Multiplayer: the re-simulation"). The game checks nothing of a received car
   (spec_multijoueur 12.1, 12.2); the plausibility checks (netcheat.h) bound what a car can do, and a car made stronger
   within those bounds passes them. Here the server picks, now and then and after the fact, a short stretch of a
   client's driving, asks for its commands and its car's state at its start, runs those steps again in its own copy of
   the player's physics (physrp.h) with the car's files and setup as the server has them, and compares where the car
   went with the states the client sent while it drove. A car whose files were changed in memory, or whose commands were
   made up afterwards, goes elsewhere than it said.

   The client's side records its own car's calls of phys_step as race.c makes them (the environment the session gave
   each, the commands of each step of 1/360 s, the car's state twice a second, the car's hash before and after each call:
   a car touched between two calls by anything but the steps breaks the record there) and answers the server's asks
   with a window (netrpwin.h, deflated). The server's side keeps the states each client sent, asks, puts the parts
   together, replays one window at a time in slices of each frame and judges: equal, apart (a report after the second
   apart in the last four), or not judged (a contact, a draw of the game's tables, the wet, the pits, a precision or a
   physics other than the server's, ...). A client's refusals the server cannot confirm from what it sees
   (no car near it, no water, no pit) are counted; six in a row are reported.

   Main thread only: the copy's physics answers its questions from this file's window. Nothing of the game's simulation
   is read but by the accessors that write nothing (phys_rp_*), and the copy's draws of the game's randomness are put
   back (thread_rand_state). */

#include <stddef.h>
#include <stdint.h>

#include "common.h"
#include "physics.h"

/* What the session's load gives (race.c), the same for the recorder's self-test and the server's copy. */
typedef struct NetReplayTrack {
    const char *gdb_path;
    const char *veh_path;        /* the player's car (the self-test's) */
    float tire_wear, fuel_mult;  /* the GDB's PlayerTireWear, PlayerFuelMult */
    const float *draft;          /* the series' Drafting{} (7 values) and its mask; 0 none */
    unsigned draft_mask;
    const PhysLine *line;        /* the aids' line (0 none) */
    PhysTrackQuery query;        /* the walls' query of the collision pass */
} NetReplayTrack;
/* At a session's load (after the player's car's) and at its end (0): the copy forgotten. */
void netreplay_track(const NetReplayTrack *t);
void netreplay_set_log(void (*say)(const char *line));

/* ---- the recorder (the machine that drives the car) ---- */
/* On while this machine drives its own car in a server's session (net.c, each frame), or for the test word. */
void netreplay_record(int on);
/* race.c around the player's phys_step: just before (the session's clock then), each step's commands (race_pass_input,
   once they are final), just after, after the session's clock moved (its new value), and each contact of the call
   (PhysImpact.rec_kind). */
void netreplay_call_begin(double clock0);
void netreplay_pass(const PhysInput *in);
void netreplay_call_end(const PhysInput *in, float dt);
void netreplay_call_after(double clock1);
void netreplay_contact(int rec_kind);

/* The refusals (the wire's status of a window not sent): why the client has no window for the span asked. */
enum {
    NETREPLAY_OK = 0,
    NETREPLAY_NODATA,  /* nothing recorded over the span (not driving, or no longer kept) */
    NETREPLAY_BREAK,   /* the car was touched between two calls in the span (a pit stop, a garage, a reset) */
    NETREPLAY_CONTACT, /* a contact in the span */
    NETREPLAY_DRAW,    /* the physics drew from the game's tables (damage, failures, the starter, misfires) */
    NETREPLAY_BROKEN,  /* (never sent: a broken car replays as the client's broke, the window judged) */
    NETREPLAY_WET,     /* rain, a wet track, standing water or a wet surface */
    NETREPLAY_PIT,     /* in the pit lane */
    NETREPLAY_AID,     /* Brake Help on: its speeds are the client's own AI's */
    NETREPLAY_BIG,     /* the window would be too big */
    NETREPLAY_STEPS,   /* a call whose steps were not all asked for their commands */
    NETREPLAY_REASONS
};
const char *netreplay_reason_name(int reason);

/* The client's answer to an ask (serial, span in the session's clock): 1 a window made (its parts then come from
   netreplay_answer_part), 0 a refusal (*status). The window is deflated (its bytes kept until the next ask). */
int netreplay_answer(uint16_t serial, double t0, double t1, int *status);
/* The next part of the window being sent (NET_RP_PART bytes at most): 1 with part, parts, total and its bytes; 0 none
   left or not yet (budget: the bytes this frame may take). */
int netreplay_answer_part(int budget, uint16_t *serial, int *part, int *parts, int *total, uint8_t *data, int *len);

/* ---- the server ---- */
/* The car a client drives, as the server loads it: its VEH's path, its record's upgrade code, its own race model's body
   (ai_own_body), the ballast the server gave it (kg). */
typedef struct NetReplayCar {
    char veh[PATH_CAP];
    uint8_t code[8];
    int body;
    float ballast;
} NetReplayCar;
/* A slot's watch forgotten (another driver, the session's end, the server closed: slot -1 every one). */
void netreplay_judge_reset(int slot);
/* Each frame for each slot a client drives: 1 when an ask is to be sent now (serial, span). clock: the newest stamp
   received from it; wall: the server's wall clock (s). */
int netreplay_judge_due(int slot, double newest, double wall, uint16_t *serial, double *t0, double *t1);
/* A state the client sent of its car: its stamp, position, velocity, in the pits, another car within reach (the
   server's view), lost pieces. */
void netreplay_judge_state(int slot, double stamp, const float p[3], const float v[3], int pits, int near);
/* A part of a window or a refusal (status not 0) received: 1 accepted (0 not the ask's, or malformed). */
int netreplay_judge_part(int slot, uint16_t serial, int status, int part, int parts, int total, const uint8_t *data, int len,
                         double wall);

/* A judged window (or a refusal, a timeout), for the log and the reports. */
enum { NETREPLAY_V_EQUAL = 1, NETREPLAY_V_APART, NETREPLAY_V_SKIP, NETREPLAY_V_REFUSED, NETREPLAY_V_TIMEOUT };
typedef struct NetReplayVerdict {
    int slot, kind;
    int reason;          /* a skip's or a refusal's NETREPLAY_*, or the server's own (netreplay_skip_name) */
    int confirmed;       /* a refusal the server's view confirms */
    double t0, t1;       /* the window's span (session clock) */
    int calls, steps, states, bytes, raw;
    float gap, vgap;     /* the largest position and speed gap to the states the client sent (m, m/s) */
    int far;             /* states past the tolerance */
    int hash_equal;      /* the state after the last call equal to the client's own */
    int broken;          /* the car broken (a piece, a wheel, a tyre, the engine lost, a hub moved) */
    int inside, timing;  /* its states inside the span, those stamped at no call's end */
    double untimed, untimed_d; /* the first of those, the nearest call's end from it (s) */
    float load_ms, run_ms;
    int report;          /* 1: net.c reports it (NETCHEAT_RESIM): the second window apart of the last four, or the
                            sixth refusal in a row the server cannot confirm */
    int apart_n, refusal_streak;
} NetReplayVerdict;
const char *netreplay_skip_name(int reason);
/* The replays' work this frame (at most budget_ms of it; the server's copy loaded when the car changes): 1 when a
   verdict came (*v), to be asked again until 0. car: the car of a slot (0 when the slot has none now); wet: the
   server's own track wet now. */
int netreplay_judge_work(double wall, float budget_ms, int (*car)(int slot, NetReplayCar *out), int wet, NetReplayVerdict *v);
/* The server's totals for the log: windows judged, apart, skipped, refused, bytes, replay time. */
void netreplay_judge_totals(char *out, size_t cap);

/* ---- tests ---- */
/* Test words: "mprpself" (this machine's own windows replayed on its own copy every few seconds, single player too:
   the replay's exactness, each difference's field named), "mpcheat=cmd,T" (the window's commands made up from T s:
   netreplay_fake_commands). */
void netreplay_test_read(const char *text);
void netreplay_fake_commands(int on);
/* The self-test's frame (race.c, after the call's bookkeeping): a window of its own record replayed now and then. */
void netreplay_self_frame(double clock);
