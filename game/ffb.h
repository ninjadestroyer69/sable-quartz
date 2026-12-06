/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

/* Force feedback (spec_pc_entrees 5; step D1 of the PC version): the game's ten DirectInput effects, computed here the
   same way on every machine, played by the platform (plat.h plat_ffb_*: DirectInput 8 on the PC; nothing on the Vita,
   which has no motor). One reading of the controller file's [ Force Feedback ] keys (with Mimic Steering and Reset FFB
   Time), the effects created on the actuators the bindings name (Steer Left, Accelerate, Brake), then once a frame on
   the main thread, after the frame's steps and never in the menus, the effects updated from the car the views follow.

   The effects (5.1): 0 the steering, a periodic effect whose offset carries the force and whose magnitude the steering's
   vibration; 1 friction and 2 damper of the steering; 3..5 the springs of the three controllers; 6 the engine's and 7
   the brakes' vibrations; 8 the jolt of a collision; 9 the rumble strip, with its pull. Only FFB Effects Level 0 leaves
   them all out (FFB Device Type 0 does not).

   The port's model (port choice ~Force Feedback Model 1; ffbmodel.h): effect 0 is a constant force carrying the
   torque of each step of the player's car, played by a thread of its own at the device's rate; the steering's vibration
   moves to effect 10 (periodic); the jolt and the rumble strip are not made (the torque carries the hits and the kerbs);
   the friction's coefficient less ~FFB Friction Compensation. Real Feel (~Force Feedback Model 2, the PC's default;
   ffbmodel.h, PORTING "Force feedback: Real Feel"): the game's effects, effect 0's value replaced as the plugin replaces
   it (5.4 point 9) from the player car's telemetry; the game's gain carried by the effects' values as with the port's
   model. */

enum { FFB_STEER, FFB_FRICTION, FFB_DAMPER, FFB_SPRING0, FFB_SPRING1, FFB_SPRING2, FFB_THROTTLE, FFB_BRAKE, FFB_JOLT, FFB_RUMBLE, FFB_VIBE, FFB_EFFECTS };

/* The keys, with the game's defaults and bounds when a key is missing (5.8, sub_4A0310). */
typedef struct FfbParams {
    int device_type, level, ignore, throttle_on_steer, brake_on_steer;
    float gain;
    float steer_vibe_freq, steer_vibe_zero, steer_vibe_slope;
    int steer_vibe_wave;
    float prediction, max_change, neutral_range, neutral_function, exponent, input_max, output_max;
    float grip_function, grip_weight, grip_factor, front_grip_fract, steer_thresh;
    float friction_coef, friction_sat, damper_coef, damper_sat;
    float throttle_freq, throttle_zero, throttle_slope, throttle_thresh;
    int throttle_wave;
    float brake_freq, brake_zero, brake_slope, brake_thresh;
    int brake_wave;
    float rumble_mag, rumble_freq, rumble_pull, rumble_thresh;
    int rumble_wave;
    float jolt;
    float spring[3][8][4]; /* controller, actuator rank: saturation +, coefficient +, saturation -, coefficient - */
    int mimic;
    float reset_time;
} FfbParams;
/* get(key, default): settings_value in the game, a file's keys for the test words and the harness. */
void ffb_params_read(FfbParams *p, float (*get)(const char *key, float def));

/* The steering force of a frame (5.4 points 1 to 8, 5.5), the player driving: the front tyres' g and contact, the
   front wheels on a dry or wet surface, F (the mean of the 4 last steps' front lateral forces, N), SteeringFFBMult,
   the neutral zone's distance n and the frame's real time. */
typedef struct FfbSteerIn {
    float lat_mean, mult, neutral, dt;
    float g[2];
    int contact[2];
    int road_front;
} FfbSteerIn;
/* What carries from a frame to the next: f and a of the last frame. */
typedef struct FfbSteerState {
    float f_prev, a_prev;
} FfbSteerState;
/* Each stage, for the log: g, the grip factor m, x, y, f, the prediction f_p, the rate limit's a, the neutral factor
   and the result (offset / 10000). */
typedef struct FfbSteerOut {
    float gbar, m, x, y, f, fp, a, factor, out;
} FfbSteerOut;
/* Returns the steering offset in [-1, 1] (x 10000 for DirectInput, in the binding's direction). */
float ffb_steer_force(const FfbParams *p, const FfbSteerIn *in, FfbSteerState *st, FfbSteerOut *out);
/* The neutral zone's factor at a distance n from the neutral position (point 8): 1 with range 0. */
float ffb_neutral_factor(float n, float range, float function);
/* The distance n for a wheel on a linear centred axis (command 2p - 1) at the car's steering command, Steer Left on its
   - half (the test words' virtual wheel, the harness). */
struct PhysFfb;
float ffb_neutral_linear(const struct PhysFfb *ph);
/* The same on any axis (ffbmodel.c, the game's rule shared with the harness): curve(ctx, p) the axis's command at the
   position p (0..1) of its travel, sign the binding's (-1 for the + half), pcur the position now; vr Steer Ratio Speed,
   sens Speed Sensitive Steering (the controller file's). */
float ffb_neutral_distance(const struct PhysFfb *ph, float vr, float sens, float sign, float (*curve)(void *ctx, float p), void *ctx, float pcur);

/* ---- the game's moments (5.3) ---- */
/* Stops and frees every effect, then creates them again unless FFB Effects Level or FFB Gain is 0 (the start of the
   inputs, the Reset Force Feedback command, Reset FFB Time, the focus back in a session, the player's car given to the
   AI, the session left). */
void ffb_reset(void);
/* The log (main.c's log_line): whether the launcher's calibration of the steering wheel applies. */
void ffb_set_log(void (*fn)(const char *line));
/* The steering wheel's own rotation as the launcher's calibration measured it (degrees), when the steering's device is
   the wheel it measured and the force feedback runs (ffb_reset); 0 otherwise. */
float ffb_measured_rotation(void);
/* A session loaded (Reset FFB Time's timer from the start); its driving begins (the passage to real time: the devices
   enumerated again and the effects made again when the force feedback's options changed since, sub_4BC3B0); the
   session left for the menus (a reset: friction, damper and springs stay on, at zero force otherwise). */
void ffb_session_start(void);
void ffb_session_drive(void);
void ffb_session_end(void);
/* A force feedback option changed in the options pages while a session is loaded (states 3 to 5). */
void ffb_settings_touched(void);
/* The strength slider shown (sub_4DF100 each frame, sub_4BBA50): the same mark set while a session is loaded, cleared
   otherwise (in_session 0: the main menus). */
void ffb_settings_mark(int in_session);
/* Every effect freed, then the devices enumerated again (plat_joy_enumerate); ffb_reset makes the effects again. */
void ffb_enumerate(void);
/* The menus' button that loads the session (LOAD CIRCUIT, sub_4E3B50; spec_pc_entrees 6): with a Logitech G27 among the
   controllers, the game's devices are enumerated again and the effects made again, as the game does. */
void ffb_start_button(void);
/* Once a frame in a session, on the main thread after the frame's steps (5.4); never in the menus. */
void ffb_frame(void);
/* The port's model asked more than the wheel's range in the last half second (~FFB Clipping Shown draws it). */
int ffb_clip_shown(void);
/* The force feedback's recorder (ffbrec.h) took a mark (its key or the wheel's button) in the last 1.5 s: 1 and its number in *n
   (the screen says it, so that the driver knows it was taken). */
int ffb_mark_shown(int *n);
/* Port tool: the "prof ffb:" line of the block of measures: the frames updated, the time per frame, the effects; the
   port's model's steps, their share past the range, its thread's sends, the car's reference. */
void ffb_prof_line(char *out, size_t cap, int frames);

/* ---- test words (inputtest.c) ---- */
/* "ffblog": every frame of a session, the steering's stages and every effect's parameters to emit() (with the port's
   model also its "ffbm:" lines, every step: the torque, its parts, the level, the game's force and the RealFeel-like
   one (Real Feel's own level when it plays), the ones tools/ffb_plot.py draws; and its "ffbo:" lines, what its thread sent: the real time, the step's clock
   played, the level, how far behind the newest step it plays, the depth aimed at); with a
   controller file's name (UserData/Controller/<name>.ini) its keys instead of the profile's, and a virtual wheel (Steer
   Left on X- of the first controller, an actuator on X) when no device has force feedback or with "nopad": the effects
   are computed and logged, nothing is sent. 0 turns it off. */
void ffb_test_log(void (*emit)(const char *line), const char *root, const char *file);
/* Port tool, test word "nopad" (main.c): no device receives anything for the whole run (none is prepared: its gain
   and centring spring stay as they are); the effects are still computed, and logged with "ffblog". */
void ffb_test_mute(int on);
/* The keys of a controller file, for ffb_params_read (the harness, the test words): the file's text, a key's value. */
float ffb_file_value(const char *text, const char *key, float def);
