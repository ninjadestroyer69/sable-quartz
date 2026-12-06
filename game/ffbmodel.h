/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "physics.h"

/* The port's force feedback model (port choice ~Force Feedback Model, PC 1, Vita 0; PORTING "Force feedback: the port's
   model"): the torque the steering wheel feels, computed at every step of the player's multibody car from what the
   step gives each front wheel (physics.h, PhysFfbStep), then mapped to the device's range. Pure functions with their
   own state: the game (ffb.c) and the physics harness (tools/simtest, the curves) run the same code. Nothing here is in
   the simulation: it reads the steps and writes only its own state.

   The torque (N m at the steering wheel, + towards Steer Left) is the virtual work of each front wheel's moments about
   its steering axis through the rack: for a moment M about the axis, the wheel's angle delta per unit of the rack's
   travel f (d delta / d f, the bar's geometry), the rack's travel per unit of the steering command u (df/du =
   phi L(v) / L_max, spec_multicorps 9.2) and the command per radian of the steering wheel (1 / (Steering Wheel Range /
   2), the controller file's, the wheel's rotation as the game draws it: spec_pc_entrees 3.5), T = -M (d delta / d f)
   (df / du) / (Range / 2) (u > 0 steers right). The parts: the pneumatic trail (the self-aligning moment: the trail
   t = sqrt(g) PneumaticTrail Fz, falling with g past the slip's peak), the caster and the kingpin's offset (the lateral
   force at the contact), the scrub radius (the longitudinal force at the contact), the load (the normal force at the
   wheel's centre about the inclined axis), the patch's twist (below), and what the steering bar holds besides them
   (the legs' forces on the carriers, the steered bodies' weight and inertia: the bar's moment less the others). */

/* The patch's twist, the one effort of the steering the game's tyre does not have (its forces act at one point): at a
   standstill a turning wheel twists its contact patch, which resists as a torsion spring until the patch slides; rolling
   carries the twist out of the patch. Its law from the tyre's own data: the patch 2a x 2b (a = sqrt(2 r d - d^2) the
   lens's chord at its depth d, b half the tread's Width), the patch's lateral stiffness the game's static anchor at rest
   (spec_pneu_joueur 3.12: 75 Fmax N/m), so a torsional stiffness k = 75 Fmax (a^2 + b^2) / 3 (the polar moment of a
   uniform patch), a sliding moment Fmax r_mean (r_mean the mean distance of the patch from its centre, uniform
   pressure), relaxed over a rolling length a: dpsi/dt = w_n - (|spin| (r - d/2) / a) psi. */
/* A front patch's twist law for a step (patch_law): its stiffness k (N m per rad, times sqrt(g)), the twist at which it
   slides (cap, rad), its relaxation by rolling (relax, 1/s: |spin| (r - d/2) / s), its rubber's damping time (damp, s:
   the game's anchor's, 0.8 sqrt(Fz / (75 Fmax)), spec_pneu_joueur 3.12), the normal along the steering axis, the
   car's yaw about the normal (body, rad/s), the wheel's angle per unit of command (du) and per radian of the steering
   wheel (r). With it the player twists the patch at its own rate from the rack's side of the coupling (ffbp_wheel). */
typedef struct FfbTwist {
    float k, cap, relax, damp, n_axis, body, du, r;
} FfbTwist;

typedef struct FfbModelState {
    float psi[2];  /* each front patch's twist (rad) */
    float hop;     /* the low-pass's frequency (Hz): the car's front wheels' vertical mode (PhysFfbRef.hop) */
    float zt[2], zb[2], zu[2], zr[2]; /* the low-pass's states: the total, the base, the command, its rate */
    float u_prev;  /* the last step's command */
    double t;      /* the last step's clock */
    int have;
} FfbModelState;

/* One step's torque at the steering wheel (N m, + towards Steer Left) and its parts: the tyre's four (its normal force
   where the road pushes it, the contact patch), the other efforts on the steered bodies (their weights, the drive's
   torque on a driven front wheel), the patch's twist; total their sum. For the log: legs, the moment of rF1's legs on
   the carriers (the game pushes the upright itself at PushrodSpindle, where a car's spring pushes an arm whose joint is
   on the steering axis: left out of the total); bar, what the steering bars hold (spec_multicorps 9.3, the game's
   rack force: every effort, the steered bodies' inertia and the solver's correction of the links: each move of the rack
   is a step of the bar's end which the links' stabilisation catches up); dynamic, the bar's part that no effort gives
   (inertia and that correction). */
typedef struct FfbTorque {
    float trail, caster, scrub, load, other, twist, total;
    float felt;     /* the total through a second order low-pass (Butterworth) at the car's front wheels' vertical mode
                       (12 to 20 Hz): what the road and the car give the steering is under it (the game's bumps are 4 m
                       long and more, its suspensions' highest mode that one), the integrator's swings of the wheels' spin
                       over it (a front wheel's longitudinal force alternating at 90 to 180 Hz on the brakes or the
                       throttle) */
    float legs, bar, dynamic;
    float speed, steer_u;
    float assist_lost; /* the share of the power steering's assist the engine does not drive (PhysFfbStep.assist_lost) */
    /* for the player (FfbPlayer): base, the total less the twist through the same low-pass; u_f, the step's command
       through it; stiff_u, dT/du of the tyre's moments (N m per unit of command: PhysFfbWheel.stiffness through the
       rack), what the torque does at once when the wheel turns; tw, each patch's twist law */
    float base, u_f, stiff_u;
    float rate_f, stiff_rate; /* the command's rate through the low-pass; dT/d(du/dt), N m per unit of command a second
                                 (PhysFfbWheel.rate_stiffness through the rack): the tyres' damping of the steering */
    FfbTwist tw[2];
} FfbTorque;

/* hop: the low-pass's frequency (Hz, PhysFfbRef.hop: the mean of the two front wheels'), 0 none. */
void ffbm_reset(FfbModelState *st, float hop);
/* wheel_half: half the steering wheel's rotation (rad). */
void ffbm_step(const PhysFfbStep *in, float wheel_half, FfbModelState *st, FfbTorque *out);
/* The car's reference torque (N m): both front wheels at their peak lateral force at their static loads, on the
   ratio at SteerLockSetting (phi 1): what the car's steering gives at its grip's limit without downforce. */
float ffbm_reference(const PhysFfbRef *ref, float wheel_half);

/* The device's level from the torque (-1..1, + towards Steer Left; the strength slider's sign and FFB Gain are
   applied by the caller and the device): gain x torque / full (full: the car's torque that the level 1 stands for,
   ffbm_full), then the soft clip: linear to 0.6, then a smooth knee to 1 (0.6 + 0.4 tanh((x - 0.6) / 0.4)); *clip 1 when
   the torque asked was past the range. gain: the controller file's FFB steer force output max (the game's steering
   force's own gain: 1 by default, 1.8 in the game's G27 file; ffb.c takes 0 as 1: RealFeel's instructions set it to 0
   to silence the game's force for the plugin's, and the port has no plugin). */
float ffbm_level(float torque, float full, float gain, int *clip);
/* Force per car (PORTING "Force feedback: the same force from one car to another"): the car's torque (N m) that the
   level 1 stands for, each car's real force (the automatic force per car of 29 November 2026, every car brought to the
   same share of the wheel, was removed on 30 November 2026 by the maintainer's decision). ref the car's reference (its
   torque at the grip's limit, through the rotation it is driven with), held what the driver holds of it with its power
   steering (ref without one), mult the HDV's SteeringFFBMult (the game's multiplier of the car's force: spec_pc_entrees
   5.4, 5.5; 0, a car made for a force feedback plugin, taken as 1), wheel_nm the wheel's peak torque when known (the
   calibration's, from its maker; 0 not known), strength ~FFB Wheel Strength (the share of the wheel's force the level 1
   is held to: the caller multiplies the level by it), margin the calibration's margin before the clip (~FFB Clip
   Margin, 0.5..1, 1 none).
   The car's torque times mult in newton metres on a wheel of strength x wheel_nm, its reference (held x mult, N m at the
   rim) at most FFB_REAL_MAX_NM and at most margin x FFB_CAR_SHARE_HI of the wheel's force: past either, the car's whole
   torque scaled down to it (its shape kept). The wheel's torque not known: the reference (before its power steering)
   at half the range, over the margin.
   - FFB_REAL_MAX_NM: the heaviest efforts real race cars ask at their limit, 8 to 15 N m (Fanatec's comparison of real
     and simulated wheel torques, the steering pack's source, packs/steering/README.md), the top taken: a car of an old
     mod made for the game's force (a reference of 30 to 100 N m and more through its SteeringFFBMult) is brought to the
     heaviest real car's, never past the wheel's force;
   - FFB_CAR_SHARE_HI 0.6, the soft clip's linear end: the heaviest reference still in proportion, the load transfer,
     the downforce and the kerbs past it in the knee. */
#define FFB_REAL_MAX_NM 15.0f
#define FFB_CAR_SHARE_HI 0.6f
float ffbm_full_m(float ref, float held, float mult, float wheel_nm, float strength, float margin);
/* The minimum force (~FFB Minimum Force, 0..0.3): a gear wheel's dead zone filled without a step at zero:
   y' = m tanh(y / m) + (1 - m) y. */
float ffbm_min_force(float y, float m);

/* ---- Real Feel (port choice ~Force Feedback Model 2, the PC's since 1 December 2026; PORTING "Force feedback: Real
   Feel") ----
   The rFactor 1 plugin RealFeelPlugin.dll (TechAde, 18 October 2011) as it behaves, from a reading of its machine code
   for its behaviour only (nothing of it copied; the reading's notes stay outside the repository), with the standstill
   model it took from Leo Bodnar's LeoFFB plugin. The game hands a force feedback plugin the player car's telemetry once every
   four steps (1/90 s: the rack force of the step, spec_multicorps 9.3, the raw steering command, the speed, the front
   wheels' grip and ground) and asks it, once a frame, for the steering's value in place of its own (spec_pc_entrees
   5.4 point 9: input max x a in, a = the value given back over input max, held to [-1, 1]). Real Feel gives the rack
   force over a constant of each car, its growth limited per call, mixed with the game's value, plus the standstill
   model's force. Its settings are the player's RealFeelPlugin.ini (ffbm_rf_general, ffbm_rf_car), read, never written. */
typedef struct FfbRfSet {
    int on;            /* RealFeelIsOn */
    float input_max;   /* SteerForceInputMax: the controller file's input max the value is made for (11,500) */
    float key_delay;   /* KeyRepeatDelay (s) */
    float min_speed;   /* MinSpeed: read and kept, it acts on nothing in the plugin */
    int delimiter;     /* VehicleDelimiterSize: the characters of the car's name that name its section (32) */
    /* [General]'s defaults of a car's keys */
    float d_max_force, d_damper, d_grip_effect, d_kf, d_ks, d_a, d_kr;
    int d_smoothing;
    /* the car's (its section, else the defaults above) */
    float max_force;   /* MaxForceAtSteeringRack (N): the rack force that gives input_max; its sign the wheel's way;
                          0, the game's value left as it is */
    float damper;      /* SteeringDamper: how far the value may grow away from zero in one call (input max's units) */
    int smoothing;     /* SmoothingLevel 0..9: a triangular mean of the last smoothing + 1 rack forces */
    float grip_effect; /* FrontGripEffect */
    float mix;         /* FFBMixerRealFeelPercent: Real Feel's share of the value, the game's the rest (0..100) */
    float kf, ks, a, kr; /* the standstill model: its force (input max's units), the steering's stiffness, the rubber's
                            shape (1 at least), how fast rolling takes it away */
} FfbRfSet;
/* The plugin's own values where its file says nothing (and without a file). */
void ffbm_rf_defaults(FfbRfSet *s);
/* text: the file's text (0: none). [General] (the defaults above, the name's size); then the section of the car (the
   first of names[] the file has, each cut to the delimiter's size and to the 31 characters of the game's field; the
   section's own keys, else [General]'s defaults: a car without a section gets them, as Real Feel gives it); found: that
   section's name, "" none. Returns 1 when a section of the car was found. */
void ffbm_rf_general(FfbRfSet *s, const char *text);
int ffbm_rf_car(FfbRfSet *s, const char *text, const char *const *names, int n, char *found, size_t cap);
typedef struct FfbRf {
    float rack[10];    /* the telemetry's rack forces (N), the newest first */
    int have;
    float grip[2];     /* the front wheels' grip of the last telemetry (g, 1 gripping) */
    float last;        /* the value given back at the last call, mixed (the growth's limit starts from it) */
    /* the standstill model: armed (on its first telemetry under its speed the rubber takes the wheel where it is), the
       steering's position (Ks x the command), the last one, the anchor the rubber is stretched from and the virtual one
       a linear spring would have, its force -1..1 */
    int armed;
    double pos, prev, anchor, virt, force;
    /* the last call's parts (the logs, the recorder): the rack force used, Real Feel's value before the mix, the
       standstill model's force, the game's value, the value given back */
    float f_rack, f_rf, f_still, f_game, f_out;
} FfbRf;
void ffbm_rf_reset(FfbRf *rf);
/* One telemetry (every four steps): the rack force (N), the raw steering command (-1..1, + right), the car's horizontal
   speed (m/s), the telemetry's interval (s, 1/90), the front wheels' grip (g) and ground (TERRAIN_SOUND_*, -1 none). */
void ffbm_rf_telemetry(FfbRf *rf, const FfbRfSet *s, float rack, float steer, float speed, float dt, const float grip[2], const int ground[2]);
/* One call (once a frame, the player driving): game the game's value (input max x a); returns the value the game takes
   instead (input max's units). Not on, or a car with no force (max_force 0): the game's. */
float ffbm_rf_force(FfbRf *rf, const FfbRfSet *s, float game);
/* Its keys (once a frame with the call; ffb.c reads them): the right or the left Ctrl with a key of the numeric keypad.
   Returns 1 when the key acted, its message in msg (the plugin speaks it, or says only the number when the same kind
   of key was pressed last; the port shows it whole). */
enum {
    FFBM_RF_KEY_SMOOTH_UP = 1, FFBM_RF_KEY_SMOOTH_DOWN, FFBM_RF_KEY_FORCE_UP, FFBM_RF_KEY_FORCE_UP_BIG, FFBM_RF_KEY_FORCE_DOWN,
    FFBM_RF_KEY_FORCE_DOWN_BIG, FFBM_RF_KEY_REVERSE, FFBM_RF_KEY_RESET_MINMAX, FFBM_RF_KEY_DAMPER_DOWN, FFBM_RF_KEY_DAMPER_DOWN_BIG,
    FFBM_RF_KEY_DAMPER_UP, FFBM_RF_KEY_DAMPER_UP_BIG, FFBM_RF_KEY_DAMPER_MAX, FFBM_RF_KEY_DAMPER_ZERO, FFBM_RF_KEY_MIX_DOWN,
    FFBM_RF_KEY_MIX_UP, FFBM_RF_KEY_ONOFF
};
int ffbm_rf_key(FfbRfSet *s, int key, char *msg, size_t cap);

/* ---- the player: what the wheel receives, at the device's rate (ffb.c's thread; the harness's closed loop) ----
   The steps of a frame arrive at once, a frame after their clocks (ffb_frame runs after them); the player walks their
   clock with the real time, one ingest interval behind the newest step (that interval measured plus twice its spread)
   and interpolates between the two steps around it. live 1 (the port's): the wheel's angle read at each tick (u_live,
   the command it gives) closes the loop at the device's rate, not a frame or two later. What the car gives at an angle
   x of its steering is the steps' base plus their stiffness times how far it moved since the step read it, dT/du
   (x - u_step), the tyres' damping of the steering on its rate since the step (dT/d(du/dt) (dx/dt - du_step/dt)), and
   each patch twisted by its own rate (FfbTwist); the steps' delay then holds only what does not hang on the wheel (the
   car's answer, the road). That car sits behind the steering's compliance (the coupling of ffbp_wheel: a spring and a
   damper made for the wheel's acceleration and the loop's delay), x the rack's side, solved at each tick; the wheel
   feels the coupling, plus the column's damping on its own rate (ffbp_damping). A wheel let go thus settles instead of
   swinging on its own: a torque that grows with the angle and comes a delay late pushes the rim on as it turns back
   (the parking stiffness on a light direct drive rim, 28 November 2026's model: 2.5 to 6 Hz at rest, a weave growing at
   speed); the coupling holds what a wheel of that acceleration can hold across that delay, the slow torques as the car
   gives them. live 0: the steps' total as it is, delayed (the model of 28 November 2026, kept for the comparisons). */
/* ---- the target response, the same on every wheel (PORTING "Force feedback: the same response on every wheel") ----
   What a level asked of the wheel gives at its rim: linear from 0 to the soft clip's knee (0.6 of the range), no dead
   zone wider than the noise, flat (within 1 dB) from 0 to FFB_TARGET_BAND (twice the highest of the game's cars'
   front wheels' vertical modes, which the model's torque goes through: nothing of the car is above it), no resonance's
   peak, the torque noise of the loop no more than a clean 16-bit axis gives, the wheel's own delay and nothing added
   but what the corrections need, and the loop made for that whole delay with the coupling's margin (39 degrees).
   FfbWheelCal is what the launcher's calibration measured of a wheel (orf_ffbcal.h); zeros: a wheel not measured,
   taken as a high-end one (linear, no dead zone, no filter, no resonance, a clean 16-bit axis), its axis's noise then
   read by the thread itself (the second differences of its readings: a noisy axis is found without a calibration). */
#define FFB_TARGET_BAND 40.0f /* Hz */
/* The lowest resonance the notch cuts (30 November 2026): past the cars' front wheels' highest vertical mode (18.9 Hz),
   so that its lag (2 (z_t - z_r) / w at low frequencies) stays out of the steering's band, where the loop crosses over
   (a resonance found under it is not cut: the loop is made for the wheel as it is) */
#define FFB_NOTCH_MIN 20.0f /* Hz */
#define FFB_CURVE_NODES 5
extern const float ffb_curve_out[FFB_CURVE_NODES]; /* 0.1, 0.2, 0.3, 0.45, 0.6 of the wheel's force */
typedef struct FfbWheelCal {
    float noise;               /* the axis's noise at rest, rms, a share of its half travel; 0 not measured */
    float quantum;             /* its smallest step (the same unit); 0 a 16-bit axis's */
    float filter;              /* s: its own first order filter (its software's smoothing), 0 none */
    float res_hz, res_peak;    /* its resonance (Hz, 0 none) and how much its response rises there (x) */
    float dead;                /* its drive's dead zone (a level) */
    float curve[FFB_CURVE_NODES]; /* the level past the dead zone, a share of (1 - dead), that gives ffb_curve_out[i]
                                     of its force; 0 linear */
    float update;              /* s: the shortest interval between two updates it takes without losing force; 0 every
                                  tick */
    /* what its own software adds, left as the player set it (the calibration's travel, PC manual "The calibration that
       adapts to the wheel's software"): a centring spring the port cancels (level per unit of the axis), the part of its
       own damping past the game's column the port takes off (level per unit of the axis a second); both at the
       device's level whatever FFB Gain (the software's effects are not scaled by it) */
    float sw_spring, damp_comp;
} FfbWheelCal;
typedef struct FfbWheelCalState {
    FfbWheelCal c;
    float noise_cal;           /* the calibration's noise in commands (the axis's times the steering's scale) */
    float scale;               /* commands per unit of the axis (the steering's scale) */
    float noise_live, noise;   /* read by the thread, the one used (rms, commands) */
    float noise_for;           /* the noise the rate's filter was made for */
    float d2_acc;              /* the second differences' squares over the window */
    int d2_n, win_i, win_n;
    float win[16];             /* each window's noise: the last 4 s */
    float u1, u2, q_seen;      /* the last two readings, the smallest step seen */
    int have_u;
    float t_rate, rate_f;      /* the rate's filter (s) and its state */
    float u_f, ue_f;           /* the wheel's command and its position past the stop, through that filter */
    float ue_prev;             /* ue_f at the last tick (the software's damping taken off on its rate) */
    int have_f;
    float tau_dev;             /* the device's loop delay (the calibration's: its read, its write, its filter, the tick) */
    float tau_add;             /* what the corrections add (the rate's filter, the notch, the updates' hold) less the
                                  lead's advance */
    float ramp;                /* the dead zone's fill width (a level): three times the level's noise */
    float eq_te, eq_x, eq_y;   /* the lead (1 + s filter) / (1 + s te) and its state */
    float nb[3], na[2], nz[2]; /* the notch's biquad */
    float n_dt;                /* the tick it was made for */
    int eq_on, notch_on;
} FfbWheelCalState;
/* The static inverse: the level to send for a share y (-1..1) of the wheel's force: its dead zone filled over ramp
   (d tanh(|y| / ramp)), its curve inverted (FfbWheelCal.curve; linear between the nodes, to (1, 1) past the last). */
float ffbm_linearise(float y, const FfbWheelCal *c, float ramp);
/* The rate's filter for a noise (rms, commands) against a clean 16-bit axis's (q16, commands), a loop delay tau_d
   without it, a tick dt: the shortest first order filter whose loop noise (the coupling's damping falls as 1 / the
   loop's delay) is no more than that axis's unfiltered; 0 when the axis is no noisier. */
float ffbm_rate_filter(float noise, float q16, float tau_d, float dt);

/* What one tick of the player did, stage by stage (ffbp_tick writes it, its caller reads it: the force feedback's
   recorder, ffbrec.h; PC manual "The force feedback's recorder"). Plain values written at each tick: nothing allocated,
   nothing computed for it. */
typedef struct FfbTrace {
    float lag;                 /* s: how far behind the newest step it played */
    float car, base, u_step, k_u, c_u, speed; /* the steps around the playback's clock, interpolated: the car's torque
                                                 (N m, with its patches' twist), without it, its command, dT/du,
                                                 dT/d(du/dt), the car's speed (m/s) */
    float u_live, u_f, u_ext, rate; /* the wheel: its command read, through the rate's filter, past the stop (the
                                       axis scaled), its rate (commands a second) */
    float k_c, d_c, u_r;       /* the coupling: its spring and damper, the rack's side */
    float held;                /* the car's side held at a bound (coupled): 1 the upper, -1 the lower, 0 free */
    float coupling, damping, friction; /* N m of the car: the coupling's torque (the car behind it), the column's
                                          damping, the thread's friction */
    float ps;                  /* the power steering's scale */
    float torque;              /* N m: their sum, what the level is made from */
    float level;               /* the level at the game's full force (the soft clip, the strength, the slider's sign) */
    int clip;                  /* the torque past the range */
    float fade, mimic, stop;   /* the fade (0..1), Mimic Steering's level, the soft stop's */
    float scaled;              /* their sum times the game's gain (FFB Gain): the game's forces as the wheel gets them */
    float comp;                /* its software's effects taken off (whole: the wheel's own) */
    float shaped;              /* after its filter's lead and its resonance's cut */
    float capped;              /* held under the wheel's force (~FFB Wheel Strength) */
    float out;                 /* its dead zone filled and its curve inverted: the level sent */
    float ramp, noise;         /* the dead zone's fill width (a level), the axis's noise (commands) */
} FfbTrace;

#define FFBP_RING 1024
typedef struct FfbSample {
    double t;                  /* the step's clock */
    float total, base, u, k_u; /* N m (total with the step's own twist, base without it, both low-passed), its command
                                  (low-passed alike), dT/du */
    float rate, c_u;           /* the command's rate (low-passed alike), dT/d(du/dt) */
    float speed;               /* the car's (m/s) */
    float assist_lost;         /* the share of the power steering's assist the engine does not drive */
    FfbTwist tw[2];
} FfbSample;
typedef struct FfbPlayer {
    FfbSample s[FFBP_RING];
    unsigned head, cur;
    int synced, live;
    double tp, depth;          /* the playback's clock; how far behind the newest step it plays (s) */
    float iv_mean, iv_dev;     /* the real time between two frames' steps, its spread */
    float gain, target;        /* the fade, 0..1, over 0.1 s */
    float mimic;               /* Mimic Steering's level, added */
    float psi[2], u_prev, u_rate; /* the live twists, the wheel's last command and its rate */
    int have_prev;
    float damping;             /* the column's viscous damping, N m s per unit of command (ffbp_damping) */
    float tau;                 /* the loop's delay (s), from the wheel's angle read to its torque felt (ffbp_wheel):
                                  what the coupling is made for (without one, the stiffness's lag given back as
                                  damping, dT/du tau) */
    /* the wheel the loop drives (ffbp_wheel): its acceleration at the full level (rad/s^2, the motor's peak over the
       rim's inertia, the device's gain 1), its half rotation (rad), the game's gain (FFB Gain: the level carries it, the
       device's own at full) */
    float accel, half_dev, dev_gain;
    float k_c, d_c, u_r;       /* the coupling's spring and damper of the last tick (N m per unit of command, and a
                                  second), the rack's side of it (a command) */
    int have_r;
    float ref, wheel_nm, out_gain, min_force, sign; /* the level's mapping (ffbm_level, ffbm_min_force), the slider's sign */
    float full, range;         /* the car's torque the level 1 stands for (ffbm_full), the torque the column's damping is a
                                  share of (the car's range on the wheel: the smaller of full / strength and twice the
                                  reference) */
    float strength;            /* ~FFB Wheel Strength: every level held under it */
    /* the column's dry friction played by the thread (~FFB Device Friction 0): its level, smooth over the speed fric_v
       (commands a second) the loop's stability allows */
    int fric_on;
    float fric_level, fric_v;
    float torque, lag;         /* the last tick's torque (N m) and how far behind the newest step it played (s) */
    int clip;
    /* the soft stop at the car's rotation (ffbp_stop): on, its spring (level per unit of command past the stop) and
       damper (level per unit of command a second); u_ext, the wheel's position in commands past +-1 (the caller's, at
       each tick: ext 1), its last value */
    int stop_on, ext, have_ext;
    float stop_k, stop_d, u_ext, ext_prev, stop_level;
    /* the power steering (ffbp_power): its share of the effort at the car's reference, the speed it halves at (km/h) */
    int ps_on;
    float ps_assist, ps_speed, ps_scale;
    /* the wheel brought to the target response (ffbp_target, FfbWheelCal): the axis's noise (the calibration's and the
       one read at each tick: noise_live, from the second differences of the axis), the wheel's rate filtered over
       t_rate, the loop's delay without it (tau_dev: the device's, its filter, the tick) and with everything the port
       adds (tau); its static curve inverted (dead, curve, ramp: the dead zone filled over the noise's width) and its
       response flattened (eq: its own filter's lead; notch: its resonance cut) */
    FfbWheelCalState wcs;
    /* rule0 1: the rule of 29 November 2026, kept for the comparisons (the harness's LEGACY 1): the wheel's rate as
       read, the loop made for the device's delay alone, the minimum force of before on the car's level, none of the
       target's corrections */
    int rule0;
    /* the calibration's loop (ffbp_loop): the coupling's stiffness (1 the rule's: its damping as the square root, the
       margin's shape kept), the parking effort's cap (a share of the range the patches' sliding moment is brought to,
       0 the car's own); the software's effects taken off, the level of the last tick */
    float loop_k, still_share, comp_level;
    FfbTrace tr;               /* the last tick, stage by stage */
    /* the steps' stiffness and damping through the steps' low-pass (ffbp_band: the car's front wheels' vertical mode, Hz;
       its states, the last step's clock) */
    float band, zk[2], zc[2];
    double t_band;
    int have_band;
} FfbPlayer;
void ffbp_init(FfbPlayer *p, int live);
/* The column's damping from the controller file's FFB steer damper coefficient (the game's damper effect, played here
   from the wheel's rate instead of by the device): coef x the torque the device's whole range stands for (the direct
   drive's peak, or twice the car's reference; the smaller for a direct drive: the car's range on it), over the steering
   wheel's half rotation a second: a tenth of the range for a turn from the centre to the lock in one second at the
   game's default 0.1; times share (~FFB Damping). The column's own, not the car's torque: the output max does not lower
   it; FFB Gain (the game's force slider) scales it with the level, as the device's gain scales the game's own damper
   effect (spec_pc_entrees 18.2; 30 November 2026: before, it was made whole at the rim at any slider). After ffbp_wheel
   and the level's mapping. */
void ffbp_damping(FfbPlayer *p, float coef, float share);
/* The wheel the loop drives (defaults 400 rad/s^2, 8 ms, the game's half range, 1): what the coupling is made for. The
   twists of the patches reach the wheel through the steering's compliance (the column, the rack, the tie rods, the
   carcasses), a spring and a damper in series with them, the rack's side between: what a wheel of that acceleration can
   hold without a swing of its own across a loop of that delay, d / (G tau) and k / (G tau^2) with G the wheel's
   acceleration (a unit of command a second squared) for a newton metre of the car's torque, d 0.5 and k 0.1 (the loop's
   phase margin about 40 degrees, and stable still for a wheel twice as quick across a delay half as long again). A
   stiffer patch than that spring then gives the spring, a softer one itself: the slow torques as the physics gives
   them. Made for the wheel at the game's full force; dev_gain (FFB Gain, the game's force slider) scales every force of
   the game the player sends (the car, the column, the soft stop, Mimic Steering), as the game's device gain does
   (spec_pc_entrees 18.2; the loop at its margin at 100 %, more stable below), but carried by the level itself: the
   device's own gain is asked at full (ffb.c), so that the slider acts alike whatever a wheel's firmware does with
   DirectInput's gains (the PID's rule puts it on the level, a firmware may put it on its force past its drive's curve,
   or take it and do nothing with it: the PXN tester's, 30 November 2026, his 2 % harder than his 100 %). What corrects
   the wheel's own behaviour (its dead zone, its curve, its software's spring and damping) is made on the level sent,
   whole, never divided by the gain. */
void ffbp_wheel(FfbPlayer *p, float accel, float tau, float half, float dev_gain);
/* The level ffbp_tick returns carries the game's gain: the device's own is asked at full (the harness's wheels take
   it so; 30 November 2026) */
#define FFBP_LEVEL_CARRIES_GAIN 1
/* The soft stop at the car's rotation (steering.h: the car's rotation inside the wheel's own, the axis scaled): past
   the full command (|u_ext| > 1) the wheel meets a spring towards the inside and a damper on its rate, made for the
   wheel as the coupling is (k 0.1 / (G tau^2), d 0.8 / (G tau), G the wheel's acceleration for a level 1 in units of
   command a second squared: the device's gain, its acceleration, the half rotation of the car; the loop's phase margin
   35 degrees), the damper both ways (the way back damped as the way in: a wheel thrown into the stop stays there, no
   rebound; the spring alone would give back what it took), at most the full level, faded with the force. After
   ffbp_wheel. */
void ffbp_stop(FfbPlayer *p, int on);
/* The power steering (steerfile.h steer_assist): what the car gives the steering, at the tick, is the effort the
   driver holds against it with the assistance (T + k T^3 = F, at the car's reference ref the share assist taken,
   halved at speed_half km/h): the whole car behind the coupling (its base, stiffness, damping, twists) scaled by T / F,
   F the step's torque. Off: as it is. After the level's mapping (ref). */
void ffbp_power(FfbPlayer *p, int on, float assist, float speed_half);
/* The calibration's loop: the coupling's stiffness (~FFB Loop Stiffness, 1 the rule's 0.1 / (G tau^2), its damping
   0.5 / (G tau) times the square root) and the parking effort's cap (~FFB Standstill Force: the patches' sliding moment
   at most that share of the range, 0 the car's own). */
void ffbp_loop(FfbPlayer *p, float stiffness, float standstill);
/* The level's mapping (ffbm_full): its full, the strength; after ffbp_wheel. */
void ffbp_scale(FfbPlayer *p, float full, float strength);
/* The column's friction played by the thread, coef the level (the controller file's coefficient, a share of the car's
   range: ffb.c), 0 none; after ffbp_scale and ffbp_damping. */
void ffbp_friction(FfbPlayer *p, float coef);
/* The wheel brought to the target response (FfbWheelCal; 0: a wheel not measured), scale the commands per unit of the
   axis (the steering's scale, steering.h). After ffbp_wheel (its delay) and the level's mapping. */
void ffbp_target(FfbPlayer *p, const FfbWheelCal *c, float scale);
/* The steps' band (Hz, PhysFfbRef.hop, ffbm_reset's): their stiffness and damping go through the low-pass their
   torque, command and rate went through (ffbm_step); 0 none. At each car. */
void ffbp_band(FfbPlayer *p, float hop);
#define FFBP_BAND 1
/* A step's torque into the queue (the caller holds the lock the thread takes). */
void ffbp_push(FfbPlayer *p, const FfbTorque *tq, double t);
/* A frame's steps all pushed, interval the real time since the last frame's (s). */
void ffbp_ingested(FfbPlayer *p, float interval);
/* One tick of dt (s): the level (-1..1, + towards Steer Left) to send. have_u: u_live is the wheel's command now. */
float ffbp_tick(FfbPlayer *p, double dt, int have_u, float u_live);

