/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The calibration's scenarios (docs/PORTING_PC.md, "The calibration that adapts to the wheel's software"): once the
   wheel is measured, the launcher replays driving scenarios on its model (never on the real wheel) with the port's own
   force feedback player (game/ffbmodel.h) and sets the port's settings that matter so that every scenario approaches the
   target: no swing of the wheel's own, no buzz, no lag past the loop's, the clip rare, at the game's force slider the
   player chose. Pure functions, the same for the launcher and the physics harness (tools/simtest, ffbtune). */

#include "orf_ffbcal.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The scenarios: a car in the port's units (the level 1 its whole range at the wheel's force 100 %), its torque, its
   stiffness and the patches' twist at rest in shares of its reference (a car's torque at the grip's limit); their sizes
   from the base game's cars in the harness (PC manual: a stiffness of 3 to 6 references per unit of the steering command
   rolling, 40 to 75 at rest, the patches sliding at about 20). */
enum {
    ORF_SC_REST,      /* at rest, the hand turns the wheel by 30 degrees and back: the parking effort */
    ORF_SC_SLOW,      /* 30 km/h, the hand steers slowly to and fro */
    ORF_SC_CORNER,    /* a long corner, a relaxed hand holds the wheel */
    ORF_SC_BRAKE,     /* braking into a corner: the front's load rises by half, then falls */
    ORF_SC_DRIFT,     /* the rear steps out: the torque reverses in a quarter of a second, a relaxed hand */
    ORF_SC_KERB,      /* kerbs at 15 Hz */
    ORF_SC_HIT,       /* a knock of a reference for 50 ms */
    ORF_SC_LETGO,     /* let go at 10 degrees at 100 km/h */
    ORF_SC_COUNT
};
typedef struct OrfTuneScore {
    double swing;     /* the largest swing of the wheel's own (degrees, over the last second, let go) */
    double cross;     /* its crossings of the centre a second, let go */
    double buzz;      /* the motor's force above 10 Hz (rms, a share of the wheel's force), held by a relaxed hand */
    double clip;      /* the share of the time the force asked was past the range */
    double peak;      /* the highest level asked (before the clip) */
    double lag;       /* s: the time the wheel's force takes to follow the car's (63 % of a step of the car's torque) */
    double still;     /* the parking effort's highest level */
    double detail;    /* the kerb's 15 Hz at the motor over what the car asks (1: all of it) */
    double cost;      /* their weighted sum */
} OrfTuneScore;
/* What the scenarios set (the port's choices of the card "Force feedback"), and the game's force (FFB Gain) from
   which the wheel would clip in normal driving. */
typedef struct OrfTuneOut {
    double loop_k, clip_margin, standstill, damping, min_force, friction_comp, sw_spring, damp_comp;
    double clip_gain;            /* the game's force slider (0..1) past which the scenarios' peaks reach the range; 1+ none */
    OrfTuneScore before[ORF_SC_COUNT], after[ORF_SC_COUNT];
    double cost_before, cost_after;
    int evaluations;
} OrfTuneOut;
typedef struct OrfTuneIn {
    double rotation;             /* the wheel's rotation (degrees) */
    double gain;                 /* the game's force slider (FFB Gain, 0..1) */
    double strength;             /* ~FFB Wheel Strength */
    double damper, friction;     /* the controller file's FFB steer damper and friction coefficients */
    double car_share;            /* the share of the range a car's reference takes (the force per car's) */
} OrfTuneIn;
/* The wheel's model from what the calibration read (its acceleration, delay, filter, frictions, damping, spring,
   simulated inertia, curve, noise, updates, resonance), its force as one unit. */
void orf_tune_model(const OrfCalResult *r, double rotation, OrfWheel *w);
/* One scenario on a wheel with the settings: its score. */
void orf_tune_run(const OrfWheel *w, const OrfCalSettings *s, const OrfTuneIn *in, int scenario, const OrfTuneOut *set, OrfTuneScore *sc);
/* A scenario's cost (the target's order: no swing, no buzz, the clip rare, quick, detailed). */
double orf_tune_cost(int scenario, const OrfTuneScore *sc);
/* The search: from the calibration's settings s, each of the port's settings the scenarios tell in turn (twice over),
   the one whose scenarios' cost is the lowest kept; s updated, the scores before and after in out. */
void orf_tune(const OrfWheel *w, OrfCalSettings *s, const OrfTuneIn *in, OrfTuneOut *out);

#ifdef __cplusplus
}
#endif
