/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

/* The server's plausibility checks of the cars its clients drive (port choice ~MP Cheat Checks; docs/MULTIPLAYER.md,
   "Cheating"; manual, "Multiplayer: the cheating checks"). The game checks none of a received car's values: a state is
   taken when it is the sender's own car's and newer, a crossing as it came (spec_multijoueur 12.1, 12.2). The port's
   server reads each state a client sends of its own car, and each line that car crosses, against what a car can do,
   with margins wide enough that a car driven honestly is never reported: a move longer than its speeds allow to no
   place the game puts a car, a speed above its gearing's, positions that disagree with the speeds sent with them, a car
   high over the ground without falling, a clock ahead of the server's, a lap's line crossed far from the line, a lap
   driven far shorter than the track or faster than the car's top speed allows. What the game allows stays allowed: the
   garage by Escape, the pits, the grid and the track's teleport places, contacts, rollovers, landings, lost states, a
   car taken over by another driver or the AI (net.c starts its watch afresh).

   Pure arithmetic over the states and the world's answers given to it: no game file, no machine, nothing of the
   simulation read or written (the world's questions are the track's and the AIW's, which write nothing). net.c owns one
   per slot of a car a client drives. */

enum {
    NETCHEAT_JUMP = 1, /* a move longer than its speeds allow, to no place the game puts a car */
    NETCHEAT_SPEED,    /* a speed above its gearing's, with a margin */
    NETCHEAT_MOTION,   /* its positions and the speeds sent with them disagree */
    NETCHEAT_HOVER,    /* high over the ground (or over none) without falling */
    NETCHEAT_CLOCK,    /* its states stamped ahead of the server's clock */
    NETCHEAT_LINE,     /* the lap's line crossed far from the line */
    NETCHEAT_CUT,      /* a lap driven far shorter than the track */
    NETCHEAT_LAPTIME,  /* a lap faster than its top speed allows */
    NETCHEAT_BAD,      /* a state with numbers no car has (not finite, or past 1,000 km or 10 km/s) */
    /* the re-simulation's (netreplay.h; net.c reports them): */
    NETCHEAT_RESIM,     /* its own commands, run again on the server's copy of its car, do not give what it sent */
    NETCHEAT_UNCHECKED, /* the re-simulation's asks refused (or left unanswered) in a row where nothing excuses it */
    NETCHEAT_KINDS
};

/* What the checks ask of the track (net.c gives the game's own answers: the garages, the AIW, the ground). */
typedef struct NetCheatWorld {
    void *ctx;
    /* 1 when p is a place the game puts a car: a garage, the pit lane and its stalls, a grid place, a teleport place */
    int (*place)(void *ctx, const float p[3]);
    /* 1 with the height of p over the ground under it; 0 no ground under it */
    int (*ground)(void *ctx, const float p[3], float *height);
    /* 1 with p's distance into the lap (0 .. lap) when p is on the lap's course (not a pit lane); *hint: last time's */
    int (*along)(void *ctx, const float p[3], int *hint, float *along);
    float top; /* the car's top speed by its gearing (m/s, its vehicle's with the AI's setup), 0 unknown */
    float lap; /* the lap's length (m), 0 unknown */
    float rtt; /* the round trip to its machine (s) */
} NetCheatWorld;

/* A report: the evidence in numbers. */
typedef struct NetCheatReport {
    int kind;    /* NETCHEAT_* */
    double t;    /* the session clock of the evidence */
    float value; /* what was measured (m, m/s, s) */
    float limit; /* its bound */
    float span;  /* over what (s) */
} NetCheatReport;

#define NETCHEAT_RING 400 /* the recent positions kept: 4 s at the fastest rate the modern network sends (NET_HZ_MAX, 100 a
                             second; the game's fastest was 32) */
#define NETCHEAT_XQ 8     /* the crossings waiting for the positions around them */

typedef struct NetCheatCar {
    int on;
    double ts, wall; /* the last state's stamp (session clock) and the server's wall clock at its arrival */
    float p[3], v[3];
    /* the motion's window: its start, the displacement its speeds give, their path, a contact or a landing in it */
    int w_on, w_hit, w_bad;
    double w_t0;
    float w_p0[3], w_s[3], w_path;
    /* the windows past their bound (reported or not: one alone is not), the last one's end, residual and bound */
    unsigned w_past;
    double w_past_t;
    float w_past_res, w_past_tol;
    int fast, air, ahead;
    double fast_t0, air_t0, ahead_w0; /* fast_t0: the first state of the run past the speed cap */
    /* the lap under way: begun at a line by this driver with nothing moved since, sector 1 seen, its path and its
       largest gap between two states */
    int lap_on, s1, hint;
    double lap_t0;
    float lap_path, lap_gap;
    /* the recent positions */
    int r_n, r_head;
    double r_t[NETCHEAT_RING];
    float r_p[NETCHEAT_RING][3];
    /* the crossings waiting */
    int x_n;
    double x_t[NETCHEAT_XQ];
    unsigned char x_line[NETCHEAT_XQ];
    /* the last report of each kind (one per 10 s of a kind), the moves to a place of the game, and the largest
       ratio of a measure to its bound seen of each kind (the margins, logged) */
    double last[NETCHEAT_KINDS];
    unsigned moves;
    float worst[NETCHEAT_KINDS];
} NetCheatCar;

/* Forget the car (a new driver, a new session): its next state starts the watch. */
void netcheat_reset(NetCheatCar *c);
/* A state of the car: wall the server's wall clock (s) at its arrival, now the server's session clock then, stamp its
   own (the common clock), p and v its position and velocity (world), flags its NETCHEAT_F_*. The reports found go to out
   (at most cap); their count is returned. *moved (may be 0): 1 when the car was moved to a place of the game (its watch
   started again). */
#define NETCHEAT_F_PITS 1 /* the state says the car is in the pits (where the game places a car in its stall) */
int netcheat_state(NetCheatCar *c, const NetCheatWorld *w, double wall, double now, double stamp, const float p[3], const float v[3],
                   unsigned flags, NetCheatReport *out, int cap, int *moved);
/* A line the car crossed by its machine's word (0 the lap's, 1 sector 1, 2 sector 2) at the common clock t: judged
   once the states around t have come. */
void netcheat_cross(NetCheatCar *c, int line, double t);
/* The kind's name for the log ("jump", "speed"...). */
const char *netcheat_kind_name(int kind);
/* The report's evidence as a line ("moved 412 m in 0.05 s, at most 18 m"), each format through tr (port_tr for the
   host's own screen, 0 for the English sent to the administrators and written in the log). */
int netcheat_text(const NetCheatReport *r, const char *(*tr)(const char *), char *out, size_t cap);
