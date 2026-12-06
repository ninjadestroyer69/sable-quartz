/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* A remote car as the game shows it (spec_multijoueur 11): a car simulated on another machine, shown here from its
   latest state stamped with the common clock: the state extrapolated to the time shown (11.2, sub_5C0B30), the shown car
   pulled to that target by springs in sub-steps of 0.025 s (11.3, sub_524DA0, sub_524A10, sub_524CD0), hidden past
   Extrapolation Time (11.4), collidable within Collision Fade Thresh (11.5). Pure arithmetic, no machine, no game file;
   net.c owns one per slot and race.c asks it at each AI tick. */

typedef struct NetCarState {
    double stamp;          /* the common clock of the state, s */
    int session;           /* the session it belongs to (spec_multijoueur 11.4: another session's state is not shown) */
    float pos[3], rot[9];  /* world; rot column-major, car axes +x left, +y up, +z rear */
    float vel[3];          /* world, m/s */
    float spin[3];         /* car axes, rad/s */
    float acc[3];          /* world, m/s2 (x and z: the record keeps no vertical acceleration) */
    float susp[4], wheel[4];
    float engine, throttle, brake, steer;
    int gear, headlights, in_pits, driver;
    unsigned parts;
} NetCarState;

/* The game's Multiplayer.ini keys of the prediction (spec_multijoueur 2), within their bounds. */
typedef struct NetCarParams {
    float extrapolation_time; /* Extrapolation Time, s (2) */
    float position_spring;    /* Position Spring (16, 8..512) at 1000 ms of latency */
    float position_max;       /* its bound, 512 */
    float orientation_spring; /* Orientation Spring (28, 14..512) */
    float orientation_max;    /* its bound, 512 */
    float damping;            /* Damping Multiplier (1, 0.25..4) */
    float fade;               /* the server's Collision Fade Thresh, s (0.7) */
    float path_prediction;    /* Path Prediction (1, 0..1): how much the AI path bends the extrapolation */
    /* The AI path at a place (ai.c ai_path_at through net.c): its velocity (its direction times its reference speed) and
       its normal; 0 none. Without it (or at Path Prediction 0) the extrapolation is straight. */
    int (*path)(void *ctx, const float pos[3], float vel[3], float up[3]);
    void *path_ctx;
} NetCarParams;

typedef struct NetRemote {
    int has;               /* a state was received */
    NetCarState s;         /* the latest */
    /* The shown car: the springs' state (world). */
    int shown_ok;
    double shown_t;
    float pos[3], vel[3], rot[9], w[3];
    /* The last target (the extrapolated state at shown_t): what the drawing carries the pose by. */
    float tvel[3], tw[3];
    double used_stamp; /* the stamp of the state the last step was made from */
} NetRemote;

/* The extrapolated state of s at the common time t (sub_5C0B30, the AI path's bend with p's Path Prediction and path):
   position, orientation, velocity and world angular velocity. */
void netcar_extrapolate(const NetCarState *s, double t, const NetCarParams *p, float pos[3], float rot[9], float vel[3], float w[3]);
/* The shown car at the common time t, its springs run in steps of 0.025 s from the last time shown (latency: the car's
   node's latency, s): 1 shown (pos, rot; vel and w the target's), 0 hidden (no state, another session, or older than
   Extrapolation Time). *collide: the state younger than the fade threshold. */
int netcar_shown(NetRemote *r, double t, int session, float latency, const NetCarParams *p, float pos[3], float rot[9],
                 float vel[3], float w[3], int *collide);
/* The shown car's ground (port: the game's remote cars collide with the track, spec_multijoueur 11.5; the port has no
   collision pass for a car it does not simulate): its origin kept at or above floor_y. */
void netcar_floor(NetRemote *r, float floor_y);
/* A new state: kept when it is newer, of another session, or 5 s older than the one kept (spec_multijoueur 9.1,
   sub_533AC0). 1 kept. */
int netcar_take(NetRemote *r, const NetCarState *s);
/* The impulse factor of a contact between two cars whose states are stamped ta and tb (spec_multijoueur 11.5,
   spec_contact 6.2): max(0, 1 - |ta - tb| / fade). */
float netcar_fade(double ta, double tb, float fade);
/* A contact's share given to the shown car (spec_contact 8 point 4: 75 % of its change of velocity, world dv and dw,
   added to the state the network predicts), until its springs take it back to its machine's states. */
void netcar_kick(NetRemote *r, const float dv[3], const float dw[3]);
/* A contact's share of the depth given to the shown car (spec_contact 9: 75 % of its translation dp, world m). */
void netcar_move(NetRemote *r, const float dp[3]);
