/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "padsteer.h"
#include "physics.h"

/* The player's commands at each step of 1/360 s, as the game's input layer gives them to its step (sub_4AD200, called
   by sub_57BE30 with the step's length and the game time at its end; spec_commandes 4.1, spec_reglages B.3 and B.4,
   spec_pc_entrees 1.2 and 16).

   The game reads its devices once a frame, then runs its player's steps up to the frame's game clock: every step of a
   frame takes that frame's commands. The port's steps are 1/60 s long (six of 1/360 s) and run when a whole one is due,
   so a step's six passes may stand for game time that earlier frames covered (a frame without a step, a step late by
   the time not yet run). Each frame's reading is therefore kept with its game clock (stepin_frame), and each pass takes
   the frame whose game time holds the pass's end: the commands the game's step would have read, a frame without a step
   included. The step's own work on them follows the game: the digital ramps (Keyboard Throttle, Brake, Steering,
   Clutch, Keyboard Weighted / Damping) advance by the pass's length with the frame's "pressed" bytes, a command bound
   to a half-axis gives its value, a direct gear is asked for from the eight bytes (spec_commandes 4.3).

   With the game's Fixed Rate Inputs (the controller file's key, 1 by default) and the port's ~Fixed Rate Inputs (port.h)
   on, a thread samples the three game controllers about every 9 ms into a ring of 16 (the 19 commands of the step,
   sub_4AB950), and each pass reads them at its aimed instant: the real time of its frame's clock, plus the pass's end
   minus that clock, plus the lead (half the mean of the last four (frame clock - last pass + frame time / 4), held to
   [0, 0.036 s]): analog values interpolated between the two samples around it (phase held to [-1, 2], each half-axis to
   [0, 1]), bytes from the nearer one, never back in time (sub_4AD200, sub_4625A0). */

/* The 19 commands of the step (the game's bindings 0 to 7, 17, 18, 32 to 39 and 46). */
enum {
    SI_THROTTLE,
    SI_BRAKE,
    SI_STEER_LEFT,
    SI_STEER_RIGHT,
    SI_SHIFT_UP,
    SI_SHIFT_DOWN,
    SI_NEUTRAL,
    SI_CLUTCH,
    SI_TC_OVERRIDE,
    SI_LAUNCH,
    SI_REVERSE,
    SI_GEAR1,
    SI_GEAR7 = SI_GEAR1 + 6,
    SI_HANDBRAKE,
    SI_COUNT
};
/* The controls.h command (CTL_*) of each. */
int stepin_command(int si);

/* The analog values a frame gives for the commands bound to half-axes, after the game's Analog Control Filter (one
   update a frame): steering (right - left), throttle, brake, handbrake, clutch. */
enum { SI_A_STEER, SI_A_THROTTLE, SI_A_BRAKE, SI_A_HANDBRAKE, SI_A_CLUTCH, SI_ANALOG };

typedef struct StepInFrame {
    double clock;                    /* the game clock at the end of the frame's time: its passes end in (clock before, clock] */
    double real;                     /* the real time (s) that clock was set at */
    float dt;                        /* the frame's game time (s) */
    float value[SI_COUNT];           /* the frame's reading of each command: a half-axis' value, 1 for a key or button down */
    unsigned char pressed[SI_COUNT]; /* the game's "pressed" byte, by the command's mode */
    unsigned char axis[SI_COUNT];    /* bound to a half-axis */
    float analog[SI_ANALOG];         /* the filtered values of the commands bound to axes (steering: both on axes) */
    unsigned char forced;            /* a test word drives the car: forced_v (steer, throttle, brake, handbrake) as given */
    float forced_v[4];
    /* The controller file's keys the step reads, as the frame found them. */
    unsigned char weighted, gear_hold, gears_bound, neutral_bound, alt_neutral, fixed_rate;
    float damping, k_steer, k_throttle, k_brake, k_clutch;
    int filter_mask, filter_n;
    /* The pad's steering column (port choice ~Pad FFB Steering, padsteer.h): pad 1 when the choice is on, the
       controller file's FFB Device Type is 3 (the rumble pad) and the steering one axis of a controller; its settings
       (~Pad Stick Force, ~Pad Steering Feedback, ~Pad Grip Limit, the controller file's FFB steer damper coefficient),
       the rotation the car's steering wheel is drawn with and the car's power steering (steering.h steering_power: its
       share of the effort at the car's reference, the speed it halves at; 0 none). */
    unsigned char pad;
    PadSteerSet pad_set;
    float pad_rotation;
    float pad_ps_assist, pad_ps_speed;
} StepInFrame;

/* Getting in the car: the ramps at rest, no frame kept, the aimed instants from scratch. */
void stepin_reset(void);
/* Each driving frame (main thread), before its steps: its reading. */
void stepin_frame(const StepInFrame *f);
/* The frame's `steps` steps of 1/60 s end at game time `end` (main thread, before they run). */
void stepin_steps(double end, int steps);
/* Step k of the frame begins (race_run_steps, on whichever thread runs the steps). */
void stepin_step(int k);
/* After the frame's steps (same thread): the lead of the next frame's aimed instants (sub_4625A0). */
void stepin_frame_end(void);
/* PhysInput.pass: the commands of the next pass of h seconds. */
void stepin_pass(void *ctx, float h, PhysInput *out);
/* The steering the last pass gave (the steering wheel drawn). */
float stepin_steer(void);
/* The pad's steering column now (port tool: the test word "padlog"): 1 while it drives, *out its state. */
int stepin_pad(PadSteer *out);
/* The pad's column applies (main thread): the port's choice ~Pad FFB Steering on, the controller file's FFB Device Type
   3 (the game's rumble pad, "Game Pad" on the force feedback page: never a wheel's 1) and the steering one axis of a
   controller (controls_steer_one_axis). */
int stepin_pad_gate(void);
/* Port tool (the "cmd timeacc:" line): passes read since the last call, those that took a frame other than the newest,
   those read from the thread's samples, the samples taken, the frames kept at most. */
void stepin_stats(int *passes, int *older, int *sampled, int *samples, int *kept);

/* The sampling thread (Fixed Rate Inputs): started when the controller file's key and the port's choice allow it and the
   platform can read its game controllers off the main thread (plat_joy_sample); stopped otherwise. Called once a frame
   (main thread). */
void stepin_thread_update(int want);
int stepin_thread_running(void);
/* The lead of the aimed instants (s). */
double stepin_lead(void);
