/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The steering wheel's calibration (Open-rFactor.exe, card "Force feedback": docs/PORTING_PC.md, "The wheel's
   calibration"): pure functions, the same for the launcher, its tests and the physics harness.
   - OrfWheel: a force feedback wheel on the desk (the rim and the motor as one inertia, its frictions, a drive's dead
     zone, a centring spring and a force filter of its own software, its rotation and end stops, the age of the angle
     read and the delay of the force sent, the axis's resolution): the harness's closed loop and the calibration's
     tests run it; a real wheel is never moved by the port's own tests.
   - OrfRot: the rotation, which no driver gives through DirectInput: the player turns the wheel by a quarter turn,
     the axis's travel gives the degrees of the whole rotation.
   - OrfCal: the measures, at about 1 kHz, whatever reads and drives the wheel (DirectInput in the launcher, OrfWheel in
     the tests): small forces, rising slowly, then short steps each way and the wheel let coast, braked to rest between
     them; the delay, the acceleration a level gives, the frictions, the dead zone, the wheel's own damping and spring,
     a filter of its force, fitted on the positions read. Stopped at once past a speed, an angle, a time, or when the
     position does not answer.
   - OrfCalSettings: what the port's settings become from it. */

#ifdef __cplusplus
extern "C" {
#endif

/* ---- the wheel on the desk ---- */
#define ORF_WHEEL_RING 8192 /* the delays' rings, at the step dt: 0.8 s at 0.1 ms */
typedef struct OrfWheel {
    float inertia;          /* kg m^2 */
    float peak;             /* N m at level 1 (FFB Gain 1) */
    float coulomb;          /* N m, while it turns */
    float stiction;         /* N m, to start it (>= coulomb) */
    float viscous;          /* N m s / rad */
    float dead;             /* the drive's dead zone, a share of the level: (|L| - dead) / (1 - dead) of the peak */
    float spring;           /* N m / rad: a centring spring of the wheel's own software */
    float filter;           /* s: the first order filter of the force in the wheel's own software */
    float rotation;         /* degrees, lock to lock */
    float lag_in, lag_out;  /* s: the angle's age when read, the force's delay */
    int bits;               /* the axis's resolution: 16 */
    float effect_friction;  /* N m: a friction effect the device plays (the game's, at effects level 2 and more) */
    float noise;            /* the axis's noise, units of the half range (rms) */
    float curve;            /* the drive's force curve past its dead zone: ((|L| - dead) / (1 - dead))^curve, 1 linear (0
                               taken as 1) */
    /* a second body (motor_inertia 0: one body, inertia the whole): the motor (its gears' inertia brought to the rim)
       apart from the rim (inertia), coupled through a shaft, a belt or gears of stiffness shaft (N m / rad) and
       damping shaft_damp (N m s / rad), with a play (backlash, rad at the rim, the whole gap); the frictions and the
       software's spring act on the motor's side; the axis is read on the motor (enc_rim 0) or on the rim */
    float motor_inertia, shaft, shaft_damp, backlash;
    int enc_rim;
    /* its firmware: an update taken at most every upd_period (s; the last level sent waits for it), the force cut for
       upd_glitch (s) at each update taken (a firmware that starts the effect again at each one); fw_friction 1: its
       friction effect from the sign of its own speed (its axis read every millisecond: an entry firmware), 0 smooth */
    float upd_period, upd_glitch;
    int fw_friction;
    /* its software's own effects (a direct drive's "natural" damping, friction and inertia in its maker's program, set
       by the player and left as they are): sw_damp N m s/rad and sw_fric N m (smooth over sw_fric_v rad/s) on the
       motor's speed as its firmware reads it every millisecond; sw_inertia kg m^2 against the acceleration it reads
       (the speed's difference through a second order low-pass at sw_inertia_hz); power the share of the level its
       software passes (its "power" or "strength", 0 taken as 1); the motor's cogging, N m, its period in degrees */
    float sw_damp, sw_fric, sw_fric_v, sw_inertia, sw_inertia_hz, power, cogging, cog_period;
    /* its firmware's force past a level: past sat (a share of the peak, 0 none) the force rises at sat_slope of its slope
       below (a firmware that gives less near its maximum); its force's rate limit, slew (a share of the peak a second,
       0 none: a firmware that ramps every change of its force) */
    float sat, sat_slope, slew;
    /* the game's gain as its firmware takes it (30 November 2026, the PXN tester's slider "the wrong way round"): fw_gain
       the gain it is given (DirectInput's device gain, or each effect's when its driver refuses the device's; 0 taken
       as 1), fw_gain_at where it acts: ORF_FW_GAIN_LEVEL on the level before the drive (the PID's rule: its dead zone
       and its curve then see the level times the gain), ORF_FW_GAIN_FORCE on the force after the drive's curve, or
       ORF_FW_GAIN_NONE not at all (a driver that takes it and a firmware that does nothing with it) */
    float fw_gain;
    int fw_gain_at;
    /* the state */
    double angle, rate, force, t, dt;
    double sw_e, sw_v, sw_vp, sw_a[2], sw_tq, slew_prev;
    unsigned sw_n;
    double m_angle, m_rate;  /* the motor's (two bodies) */
    unsigned n;
    float lv[ORF_WHEEL_RING];
    double an[ORF_WHEEL_RING];
    unsigned seed;
    double sent, taken, t_take, cut_until, fw_prev, fw_v;
    int has_sent, pending, engaged;
    unsigned fw_n;
    /* counted: the backlash's knocks (the gap closing at more than 0.02 rad/s between the two sides: what is heard),
       their energy (J), the updates taken */
    unsigned knocks, updates;
    double knock_e;
} OrfWheel;
enum {
    ORF_WHEEL_G29,
    ORF_WHEEL_BELT,
    ORF_WHEEL_DD8,
    ORF_WHEEL_DD15,
    ORF_WHEEL_DD25,
    ORF_WHEEL_DD15_SPRING,
    ORF_WHEEL_DD25_FILTER,
    ORF_WHEEL_PXN_GEAR,     /* an entry gear wheel: backlash, a coarse noisy axis on the rim, a firmware's friction */
    ORF_WHEEL_PXN_BELT,     /* an entry belt wheel: the belt's resonance, a firmware that starts the force again at each update */
    ORF_WHEEL_PXN_DD,       /* an entry direct drive: a slow driver, a coarse noisy encoder, the rim's resonance */
    ORF_WHEEL_DD15_BARE,    /* the user's: a 15 N m direct drive without its rim, its software's power at 50 %, a strong
                               simulated inertia, a little damping and friction of its own, its motor's cogging */
    ORF_WHEEL_PXN_TESTER,   /* the PXN tester's direct drive (30 November 2026): a light quick rim, its force about 20 ms
                               late through its firmware, less force than the line at small levels, a dry friction, cogging */
    ORF_WHEEL_PROFILES
};
enum { ORF_FW_GAIN_LEVEL, ORF_FW_GAIN_FORCE, ORF_FW_GAIN_NONE };
/* A test profile (its name in English: "Gear wheel (a G29's kind)"). */
const char *orf_wheel_profile(OrfWheel *w, int profile);
/* The state at rest at the centre, the rings for steps of dt (s). */
void orf_wheel_reset(OrfWheel *w, double dt);
/* One step of dt: the level sent now (-1..1, + the axis's way) and a hand's torque (N m); returns the axis as read now
   (-1..1, its resolution, the angle lag_in old). */
double orf_wheel_step(OrfWheel *w, double level, double hand);
/* The model's true values in the calibration's units (OrfCalResult): the acceleration of the axis at level 1, the
   friction, the damping and the spring in levels. */
void orf_wheel_truth(const OrfWheel *w, double *accel_u, double *friction, double *stiction, double *damping, double *spring);

/* ---- the rotation: a half turn by the player ---- */
#define ORF_ROT_HIST 128
/* The automatic reading (when no button is pressed): the wheel held within ORF_ROT_BAND_DEG degrees of the turn
   (the readings' span, peak to peak) for ORF_ROT_HOLD_S seconds (30 November 2026, evening: a hand's grip changed on the way, the
   PXN tester's 0.8 s at 153 degrees, is not a hold; a hand's tremor of a degree is) */
#define ORF_ROT_BAND_DEG 4.0
#define ORF_ROT_HOLD_S 1.5
typedef struct OrfRot {
    int state;              /* 0 waiting for the turn, 1 turning, 2 held: done, 3 too short or past the axis's end */
    double t0, u0, u_far, t_still, u_last, t_last, u_held;
    double v;               /* the axis's speed: a straight line through the last 100 ms (a noisy axis's still) */
    double ht[ORF_ROT_HIST], hu[ORF_ROT_HIST];
    int hn;
    double turn_deg;        /* the turn asked (180, or 90 for a short rotation): the band's degrees in the axis's units */
    double h_t0, h_min, h_max, h_sum, h_n; /* the hold: since when, the readings' span and their sum */
    int by_button;          /* 1: taken at a button's press (orf_rot_press) */
} OrfRot;
void orf_rot_start(OrfRot *r, double t, double u);
/* The same for a turn of turn_deg degrees (180 a half turn, 90 a quarter turn). */
void orf_rot_start_turn(OrfRot *r, double t, double u, double turn_deg);
int orf_rot_step(OrfRot *r, double t, double u);
/* A button pressed (its press, not held from before): the turn taken where the wheel is, its readings of the last
   100 ms averaged; 1 taken, 0 ignored (the wheel not turned enough, or at its axis's end). */
int orf_rot_press(OrfRot *r, double t);
/* The rotation (degrees, lock to lock) a turn of turn_deg gave, and that rounded to a wheel's usual one within 6 %
   (180, 200, 240, 270, 360, 450, 540, 720, 900, 1080, 1440, 2520), else to 10 degrees. */
double orf_rot_degrees(const OrfRot *r, double turn_deg);
double orf_rot_snap(double degrees);
/* The rotation the player gives (the one his wheel's software shows) against the half turn's reading: 1 when they
   agree within a hand's error (the half turn judged within 15 degrees either way, about 8 % of it), 0 else. */
int orf_rot_agrees(double given, double read);

/* ---- the measures ---- */
enum { ORF_CAL_RUNNING, ORF_CAL_DONE, ORF_CAL_STOPPED };
enum {
    ORF_WHY_NONE,
    ORF_WHY_USER,   /* stopped by the player */
    ORF_WHY_MOVES,  /* the wheel moves on its own at rest: held, or pulled by something */
    ORF_WHY_STILL,  /* the wheel does not move under the largest force tried: held, or the force off in its software */
    ORF_WHY_FAST,   /* past the speed limit */
    ORF_WHY_FAR,    /* past the angle limit */
    ORF_WHY_LOST,   /* the device no longer answers */
    ORF_WHY_LONG,   /* past the time limit */
    ORF_WHY_FIT     /* the motion cannot be read: too small, or not a wheel's */
};
enum { ORF_PH_REST, ORF_PH_FRICTION, ORF_PH_START, ORF_PH_STEPS, ORF_PH_SWEEP, ORF_PH_SPRING, ORF_PH_BACK, ORF_PH_DONE, ORF_PH_TRAVEL };
#define ORF_CAL_TRAVEL 8192        /* the travel's samples kept (every other millisecond) */
#define ORF_CAL_SPEEDS 3           /* the travel's speeds */
#define ORF_CAL_LEVELS 6           /* the force curve: six levels each way */
#define ORF_CAL_STEPS (2 * ORF_CAL_LEVELS)
#define ORF_CAL_SAMPLES 640
#define ORF_CAL_FREQS 8            /* the sweep's frequencies */
#define ORF_CAL_HIST 128
typedef struct OrfCalStep {
    double level;           /* sent, signed */
    int dir;                /* the axis's way (+1, -1) */
    double t0, u0;          /* the command's time, the axis there */
    int n, n_drive;         /* samples kept; those under the force */
    double t[ORF_CAL_SAMPLES], u[ORF_CAL_SAMPLES];
} OrfCalStep;
typedef struct OrfCalResult {
    double accel;           /* the axis's acceleration at level 1 (units of the half range a second squared, FFB Gain 1) */
    double latency;         /* s: from the force sent to the motion read (the device's write, the read's age) */
    double filter;          /* s: a first order filter of the force (the wheel's software) */
    double stiction;        /* level: to start the wheel (its dry friction at rest) */
    double friction;        /* level: its dry friction while it turns */
    double dead;            /* level: the drive's dead zone (gear wheels) */
    int pass;               /* the pass it comes from (0 the first: orf_cal_start_prior) */
    double damping;         /* level per unit of the axis a second: the wheel's own damping */
    double spring;          /* level per unit of the axis: a centring spring of the wheel's software */
    double noise;           /* the axis at rest (rms, units of the half range) */
    double quantum;         /* its smallest step (the same units) */
    double noise_fx;        /* the axis at rest under the device's own friction effect (rms) */
    int fx_chatter;         /* 1: that effect moves the wheel at rest (its firmware's friction on the sign of its own
                               noisy speed: a machine gun's) */
    /* the force curve: the levels tried (|L|) and the force each gave (a share of the line through them at level 1:
       accel); lin_rms how far they are from that line */
    int n_curve;
    double curve_l[ORF_CAL_STEPS], curve_f[ORF_CAL_STEPS], lin_rms;
    double curve_exp;       /* the drive's force against its level past the dead zone, x^curve_exp (1: in proportion) */
    double curve[5];        /* the level past the dead zone (a share of 1 - dead) for 10, 20, 30, 45, 60 % of the force;
                               0: linear (within 3 %) */
    double l_max;           /* the highest level the limits let a step try */
    double update_loss;     /* the share of the force lost with an update every 5 ms (a firmware that starts the force
                               again at each one) */
    double update;          /* s: the shortest interval between updates it then takes within 5 % of its force; 0 any */
    double hold;            /* s: how far apart the steps' own delays were (a device that takes an update every so often) */
    /* the sweep: at each frequency, the torque's response against a rigid wheel's of the delay and the filter above
       (its gain; > 1 a resonance), then the resonance found */
    int n_freq;
    double freq[ORF_CAL_FREQS], resp[ORF_CAL_FREQS];
    double res_hz, res_peak;
    int sign;               /* +1: a positive level turns the axis up */
    double duration;        /* s */
    double fit_rms;         /* the fit's residual over the motion's size */
    int rigid;              /* a rigid wheel's motion (the residual within 5 %): its loop's values are read */
    /* the travel (large turns at a watched speed, both ways, ORF_CAL_SPEEDS speeds): what holds the wheel back at each
       angle and speed. Each value with its uncertainty (one standard deviation, from the speeds' and the sides'
       spread and the samples' scatter); a value is retained only past three times it */
    int travel;             /* 1: read */
    double tr_span;         /* the angle turned each way (units of the axis) */
    double tr_speed[ORF_CAL_SPEEDS]; /* the speeds (units a second) */
    double tr_fric[ORF_CAL_SPEEDS];  /* the level that held it back at each speed (its friction and damping) */
    double tr_spring, tr_spring_sd;  /* a centring spring: level per unit of the axis */
    double tr_fric0, tr_damp, tr_damp_sd; /* its friction at no speed (level), its damping (level per unit a second) */
    double tr_cog;          /* what changes with the angle besides a spring (the motor's cogging, a rim's weight): rms,
                               level */
    double tr_offset;       /* a level that pushes it one way wherever it is (an unbalance, a pull): level */
    /* what its software adds, as the port reads it (0 none found): a centring spring (level per unit of the axis), its
       own damping past a wheel's mechanism (level per unit a second), a simulated inertia (the share of the inertia felt
       at low frequencies that is gone at high ones), the dead zone checked against the start */
    double sw_spring, sw_spring_sd, sw_inertia, accel_hf;
    int dead_checked;       /* 1: the steps' dead zone agrees with the level that started the wheel */
} OrfCalResult;
typedef struct OrfCal {
    int state, why, phase, sub;
    double t_start, t_phase, t_now;
    double half_deg;        /* the rotation's half (degrees) */
    double lim_u, lim_v;    /* the angle (from the start) and the speed limits, units of the axis */
    double u_rest, noise, level, v, u_prev, t_prev;
    double hist_u[ORF_CAL_HIST], hist_t[ORF_CAL_HIST];
    int hist_n;
    double v_slow, v_mid;   /* the speed over the window the axis's noise asks (to tell the wheel still), over 16 ms */
    double v_ctl, v_c1;     /* the speed the brake and the returns act on: through two first order filters of 16 ms (a
                               wheel's resonance, 30 Hz and more, is not driven by them) */
    double win_slow;        /* that window (s) */
    double quantum, rest_s, rest_q, rest_n;
    int sign;               /* -1, +1; 0 unknown */
    double ramp_level, ramp_u0, stiction[2];
    double prior_a, prior_tau; /* the previous pass's acceleration (0 the first pass) and its delay with its filter */
    double prior_lo, prior_hi; /* the span of net levels its steps tried */
    int pass;               /* this pass (0 the first; the caller's) */
    int no_travel;          /* a pass after the first: no travel (the first's is kept) */
    double level_cap;       /* the highest level sent: 0.6, or the game's own highest (orf_cal_set_cap) */
    double a_quick;         /* the axis's acceleration at level 1, from the last step (the brake's gain) */
    double lat_quick;
    double step_net;        /* the level over the friction for the next step */
    double net[ORF_CAL_LEVELS]; /* each level's over the friction */
    int step_i, probed, returned;
    double still_since, raw_same_since, raw_last;
    double target;          /* where S_RETURN takes the wheel */
    double sent, t_sent;    /* the level last sent and when (the controllers' every 10 ms) */
    /* the device's own friction effect: the caller plays it at fx_friction (a level, 0 none) while it is asked; its
       coefficient (the controller file's), 0: not tried */
    double fric_coef, fx_friction, noise_fx;
    /* the updates' test: a step whose level is sent again every 5 ms */
    double upd_last;
    int upd_flip;
    OrfCalStep upd, upd_coast;
    /* the sweep */
    int sw_k, sw_n;
    double sw_f, sw_amp, sw_t0, sw_u0, sw_cyc;
    double sw_ur, sw_ui, sw_lr, sw_li;
    double sw_H[ORF_CAL_FREQS][2], sw_fk[ORF_CAL_FREQS], sw_A[ORF_CAL_FREQS];
    int sw_hot[ORF_CAL_FREQS];  /* a frequency stopped on its speed (a resonance) */
    int sw_done, sw_skip;
    OrfCalStep step[ORF_CAL_STEPS];
    OrfCalStep coast[ORF_CAL_STEPS];
    OrfCalStep spr[2];      /* let go from rest each side: a spring of the wheel's software moves it */
    /* the second updates' test, the other way (a device that loses force does it both ways; a reading's scatter does
       not) */
    OrfCalStep upd2, upd2_coast;
    /* the travel: the wheel taken at a watched speed to tr_span each way and back, at ORF_CAL_SPEEDS speeds, by a
       servo made for the acceleration the steps found; the level it needed, the angle, the speed, every other
       millisecond of the even parts */
    double tr_span, tr_lim_u, tr_v[ORF_CAL_SPEEDS], tr_amax, tr_from, tr_to, tr_vseg, tr_t0, tr_int, tr_tlen, tr_vprev, tr_acc, tr_lv;
    int tr_seg, tr_n, tr_skip;
    float tr_x[ORF_CAL_TRAVEL], tr_sv[ORF_CAL_TRAVEL], tr_sa[ORF_CAL_TRAVEL], tr_l[ORF_CAL_TRAVEL];
    signed char tr_k[ORF_CAL_TRAVEL];
} OrfCal;
/* Started at t with the axis's half rotation in degrees (OrfRot); fric_coef the controller file's friction
   coefficient (the device's own effect tried at rest with it; 0 not tried). */
void orf_cal_start(OrfCal *c, double t, double half_deg, double fric_coef);
/* One sample (about every millisecond): the time (s), the axis read (-1..1), whether it was read (0: the device
   lost); returns the level to send now (-1..1), 0 once it ended; c->fx_friction the friction effect to play now. */
double orf_cal_step(OrfCal *c, double t, double u, int read_ok);
/* The passes (30 November 2026, the user's: "several passes, a result refined once there is data"): a pass planned from
   the previous one's reading (its acceleration and delay make the steps' levels, the brake, the sweep's probes and the
   travel's servo; no probe step, no travel: orf_cal_merge_travel). The caller runs passes until two in a row agree
   (orf_cal_converged) or ORF_CAL_PASSES and keeps the last when they agree on a rigid wheel's reading, else the best
   (orf_cal_better). */
#define ORF_CAL_PASSES 3
void orf_cal_start_prior(OrfCal *c, double t, double half_deg, double fric_coef, const OrfCalResult *prev);
/* 1 when two passes' readings and settings agree: the acceleration within 10 %, the delay with its filter within 2 ms,
   the friction within a hundredth of the force, the same resonance cut, the same loop stiffness. */
/* The highest level any measure sends: the card's Wheel force when it is under 0.6 (never more than the game will
   send itself in driving: everything it sends is held under that share). After orf_cal_start / orf_cal_start_prior. */
void orf_cal_set_cap(OrfCal *c, double strength);
void orf_cal_stop(OrfCal *c, int why);
double orf_cal_progress(const OrfCal *c);
/* The fits, once DONE: 0 when the motion could not be read (why ORF_WHY_FIT). */
int orf_cal_result(OrfCal *c, OrfCalResult *r);

/* ---- the port's settings from them ---- */
enum {
    ORF_WARN_SPRING = 1,
    ORF_WARN_FILTER = 2,
    ORF_WARN_DAMPING = 8,
    ORF_WARN_FRICTION = 16,
    ORF_WARN_NOISE = 32,     /* its axis is noisier than a clean 16-bit one's: the port's loop filters it */
    ORF_WARN_UPDATE = 64,    /* it loses force at frequent updates: the port sends fewer */
    ORF_WARN_RESONANCE = 128,/* a resonance: the port cuts it */
    ORF_WARN_CHATTER = 256,  /* its own friction effect moves it at rest: the port plays the friction itself */
    ORF_WARN_CURVE = 512,    /* its force is not in proportion to the level: the port inverts its curve */
    ORF_WARN_PLAY = 1024,    /* its motion is not a rigid wheel's (play in its gears, a resonance): its loop is a
                                wheel's not measured */
    ORF_WARN_INERTIA = 2048, /* its software's simulated inertia: the loop is made for the wheel as it makes it */
    ORF_WARN_SPRING_PART = 4096, /* its spring cancelled only in part (the loop's stability) */
    ORF_WARN_DAMP_PART = 8192,   /* its damping taken off only in part (the loop's stability) */
    ORF_WARN_RES_BAND = 16384    /* a resonance in the steering's band (under ORF_NOTCH_MIN): not cut */
};
/* The lowest resonance the port cuts (Hz): over the cars' front wheels' vertical modes (11.6 to 18.9 Hz in the
   installation), a notch's lag kept out of the steering's band (ffbmodel.h, FFB_NOTCH_MIN, the same) */
#define ORF_NOTCH_MIN 20.0
typedef struct OrfCalSettings {
    double rotation;        /* ~FFB Wheel Rotation: degrees */
    double accel;           /* ~FFB Wheel Acceleration: rad/s^2 at level 1 */
    double latency_ms;      /* ~FFB Wheel Latency: the loop's whole delay (the device's, its filter, the port's tick) */
    double min_force;       /* ~FFB Minimum Force: the dead zone */
    double friction_comp;   /* ~FFB Friction Compensation: the wheel's own dry friction, at most the game's coefficient */
    double damping;         /* ~FFB Damping: the share of the game's coefficient the wheel's own damping leaves */
    double torque;          /* ~FFB Wheel Torque: its peak when known (N m), 0 the automatic scale */
    /* the target response (ffbmodel.h, FfbWheelCal) */
    double noise;           /* ~FFB Wheel Noise: the axis's noise (rms, units of the half range) */
    double quantum;         /* ~FFB Wheel Resolution: its smallest step */
    double filter_ms;       /* ~FFB Wheel Filter: its own filter (ms) */
    double res_hz, res_peak;/* ~FFB Wheel Resonance (Hz), ~FFB Wheel Resonance Peak (x) */
    double res_found;       /* the resonance found (Hz), cut or not (the report) */
    double curve[5];        /* ~FFB Wheel Curve 10 .. 60 */
    double update_ms;       /* ~FFB Wheel Update (ms) */
    int device_friction;    /* ~FFB Device Friction: 1 its own friction effect plays the column's, 0 the port's thread */
    int warn;               /* ORF_WARN_*: what the wheel's own software adds that the player should know */
    /* what the port does about its software's effects (ffbmodel.h, FfbWheelCal), its software left as it is */
    double sw_spring;       /* ~FFB Software Spring: the centring spring it cancels (level per unit of the axis) */
    double damp_comp;       /* ~FFB Software Damping: the part of its own damping past the game's column it takes off
                               (level per unit of the axis a second) */
    double sw_spring_found, damp_found; /* what was found (the report says what could not be taken off) */
    /* what the scenarios set (orf_ffbtune.h): ~FFB Loop Stiffness, ~FFB Clip Margin, ~FFB Standstill Force; the game's
       force slider from which normal driving would clip without the margin (1 or more: never), the highest share of the
       wheel's force normal driving asks with it */
    double loop_k, clip_margin, standstill, clip_gain, drive_peak;
} OrfCalSettings;
int orf_cal_converged(const OrfCalResult *a, const OrfCalSettings *sa, const OrfCalResult *b, const OrfCalSettings *sb);
/* A later pass's reading given the first's travel (its friction, damping, spring, cogging), which it does not read. */
void orf_cal_merge_travel(OrfCalResult *dst, const OrfCalResult *src);
/* 1 when the reading b is better than a (a rigid wheel's, then the smaller residual of the steps' fit): the one kept. */
int orf_cal_better(const OrfCalResult *a, const OrfCalResult *b);
/* damper and friction: the controller file's FFB steer damper and friction coefficients (0.1 each when missing);
   peak_nm: the wheel's peak torque when known (its maker's from the wheels pack, orf_wheels.h, or the player's), else 0;
   drive: its drive as its maker gives it (orf_wheels.h ORF_DRIVE_*; 0 not known: a dead zone read tells a gear or a belt
   wheel from a direct drive): what its own damping and friction past the game's column are (a direct drive's software,
   taken off; a gear or a belt wheel's mechanism, left), also on a wheel whose steps could not be read. */
void orf_cal_settings(const OrfCalResult *r, double rotation, double damper, double friction, double peak_nm, int drive, OrfCalSettings *s);
/* The report's graphs: the force curve at a share x (0..1) of the range (the force measured, the target's, the
   corrected one: the wheel's own through the port's inverse), and the torque's response at f Hz (measured, target,
   corrected: the port's lead and cut times the wheel's own), its gain. */
void orf_cal_force_curve(const OrfCalResult *r, const OrfCalSettings *s, double x, double *meas, double *target, double *corr);
/* The level the port sends for a share x of the wheel's force (ffbmodel.c's ffbm_linearise, the dead zone filled at
   once). */
double orf_cal_inverse(const OrfCalSettings *s, double x);
void orf_cal_freq_resp(const OrfCalResult *r, const OrfCalSettings *s, double f, double *meas, double *target, double *corr);

#ifdef __cplusplus
}
#endif
