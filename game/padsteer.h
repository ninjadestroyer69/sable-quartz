/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "ffbmodel.h"
#include "physics.h"

/* The pad's steering by the force feedback (port choice ~Pad FFB Steering; PORTING "The pad's steering by the force
   feedback"). Not in the game: with a pad, the game's stick sets the steering command at once (the rack takes it, Speed
   Sensitive Steering scaling it down with the speed), an input that knows nothing of the car. With this choice, and
   only when the controller file's force feedback is the game's rumble pad (FFB Device Type 3, "Game Pad") and the
   steering is a pad's stick (Steer Left and Steer Right the two halves of one axis), a virtual steering column sits
   between the stick and the rack: the stick is the driver's hands pushing on it, and the car's own torque on the
   steering (the port's force feedback model, ffbmodel.h: the front tyres' and the geometry's moments about the steering
   axes, at full strength whatever the force feedback's settings) pushes on the same column. The steering is soft, comes
   back by itself, and counter-steers by itself when the rear lets go and the stick is released.

   The column, in the steering command's units (u -1..1, the share of the lock, + to the right), its torques in levels
   of the car's torque, the level 1 for R, the car's reference: its steering torque at the front tyres' grip limit
   without downforce (the behaviour reference's force feedback is its car's torque brought to its whole range, -1..1,
   which the car fills at its grip limit: its push's factor 2 -+ that force spans 1 to 3). Of the first order, as the
   behaviour reference: its angle moves at the rate the torques give it over its damping, no inertia (a steering
   wheel's, through the car's rotation, made the column and a light open-wheeler weave once released at 150 to 200
   km/h: PORTING "The pad's steering by the force feedback (port choice)", the second version):
     c u' = hands + car + yaw
   - car: the car's torque on the column through the force feedback's soft clip (ffbm_level), its stiffness (the
     torque's change with u, taken implicitly: stable whatever the step) and the tyres' own damping of the steering, from
     the last step (PhysPadStep);
   - hands: the stick x pushes with PAD_HAND_PUSH times ~Pad Stick Force F at full travel, through the game's own axis
     curve (spec_reglages B.2: g(x) = s x + (1 - s) x |x|) with s = 1 / F: the push's slope at the centre stays
     PAD_HAND_PUSH whatever F, so that F sets the push at full travel (the turn in) and never the centre's response (the
     straight line's small corrections); firmer against a load and lighter with one (the arms stiffen as they oppose a
     torque: Pick and Cole, "Dynamic properties of a driver's arms holding a steering wheel", Proc. IMechE Part D 221,
     2007): times (1 + q / 2) against the car's level q, (1 - q / 2) with it (q held to [0, 1]); the push eases off as
     the front tyres slide: by PAD_UNDERSTEER_CUT times their slip (a share of their peak slip, PhysPadStep.use) over
     PAD_SLIP_GIVEN_UP, twice that with the column at the lock on the stick's side and nothing with it at the other
     lock, at most PAD_UNDERSTEER_CUT (the driver stops turning in a front that slides); the stick released, the hands
     let go;
   - yaw: the column turned back against the car's yaw, PAD_YAW_GAIN of the rate (rad/s) in shares of the lock a second,
     more as the car's level grows (a drift car's gyro: the behaviour reference's);
   - c, the column's damping: the hands' (the level 1 turns the column through its whole lock in one second, the unit
     of the behaviour reference: PAD_DAMPING) and the column's own, the controller file's FFB steer damper coefficient
     (the game's damper effect of the steering, in the same levels per lock a second);
   At rest the car's torque is the tyres' twist (the parking effort), held to the level 1: the stick fully over turns the
   wheels to 90 % of the lock in about half a second (~Pad Stick Force 1), and they stay where the stick leaves them.

   The car's power steering (~Steering Per Car, steering.h steering_power: its share a of the effort at R, the speed it
   halves at), by the force feedback's rule for a wheel (ffbmodel.h ffbp_power): the car's torque F on the column is the
   effort T the hands hold with the assistance (steerfile.h steer_assist: T + k T^3 = F, (1 - a) R held at R, none
   around the centre; a at the car's speed, times what the engine drives of it: PhysFfbStep.assist_lost), the whole car
   (its torque, stiffness and damping) scaled before the soft clip. The column's level 1 is what the hands hold at the
   car's grip limit, (1 - a) R, as R is without an assistance: the column brings every car's grip limit to the level 1
   (the reference's "car's torque brought to its whole range", the stick covering the grip over the same travel whatever
   the car's weight), and an assisted car's is the effort its driver holds there. So the scale is T / F / (1 - a): 1 at
   the grip limit, 1 / (1 - a) around the centre (the valve closed: the unassisted torque, the centre's firmness against
   a limit the assistance lightened). Taken over R instead (the wheel's force feedback without a known wheel torque,
   lighter everywhere but at the centre), the stick would reach an assisted car's grip at a fraction of its travel: the
   Ferrari 360 at 60 % on the bench went from 1.0 to 3.8 deg of the wheels for a stick at 0.3 at 200 km/h, to its front's
   peak, and weaved released (7 crossings of the centre against 4). The column works in shares of the lock: the car's
   rotation, which the drawn wheel turns through, changes nothing in it.

   The front's grip limit (port choice ~Pad Grip Limit, its intensity G, 0..1): the hands push the column the way the
   front tyres' force across the car pulls (towards more of their slip: PhysPadStep.pull) no further than the command at
   which their whole slip reaches their peak slip (PhysPadStep.room: their TBC's peak at their load and speed, as the
   tyre's step reads it; the two weighted by their grip): the column stops there, G of what the hands would have taken
   it past it given up; past the peak (the car's motion took the slip there), G of the hands' push that way is given up
   and the car's own torque brings the column back. Nothing changes before the peak, so the steering answers as before;
   the stick fully over takes the column to the angle at which the front tyres work at their peak slip and not beyond:
   an angle that follows the speed, the load, the wet and the car, since it is the tyre's own slip. Towards less front
   slip nothing is limited: a counter-steer that lines the front wheels up with their path is free, and at a
   manoeuvre's speed the full lock leaves the front under its peak; the car's own torque and the yaw's are never held.

   The behaviour reference: the "joypad assist" script of Custom Shaders Patch for Assetto Corsa (a third party's Lua
   script, read for its behaviour only; nothing of it is copied): the steering angle integrates a rate made of the
   stick's push (modulated by the force feedback and the front tyres' slip), the car's force feedback and the yaw rate.

   Pure functions with their own state: the game (stepin.c, at each pass of 1/360 s) and the physics harness
   (tools/simtest, padsteer mode) run the same code. */

#define PAD_DAMPING 1.0f        /* s: the level 1 turns the column a whole lock a second */
#define PAD_HAND_PUSH 2.2f      /* the push's slope at the centre, and a stick fully over with ~Pad Stick Force 1 (levels) */
#define PAD_UNDERSTEER_CUT 0.7f /* the most of the push given up as the front tyres slide */
#define PAD_SLIP_GIVEN_UP 5.0f  /* the front tyres' slip (shares of their peak slip) at which it is, the column straight */
#define PAD_YAW_GAIN 1.0f       /* shares of the lock a second per rad/s of the car's yaw */

/* The settings the launcher offers: force, the stick's push at full travel (1 the rule's; the centre's slope stays the
   rule's); feedback, the car's torque in the column (1 the car's own); grip, the front's grip limit's intensity
   (~Pad Grip Limit, 0 none, 1 the whole); and the controller file's steering column damping, the game's own for a force
   feedback wheel: damper, its FFB steer damper coefficient (a share of the level 1 per lock a second; 0 below 0). */
typedef struct PadSteerSet {
    float force, feedback, damper, grip;
} PadSteerSet;

typedef struct PadSteer {
    /* the car's */
    float ref;      /* R (N m per unit of the command), the column's level 1; 0: no reference (the column does not drive) */
    float full;     /* the force feedback's level 1 for the pad's motors (padsteer_full: 2 R) */
    float rotation; /* degrees */
    float hop;      /* the force feedback's low-pass (PhysFfbRef.hop's mean): the torque's felt, which the motors read */
    float ps_assist, ps_speed; /* its power steering (padsteer_power): the share of the effort at R, the speed it halves at
                                  (km/h, 0 every speed); 0 none */
    /* the column */
    float u, v;     /* its position (-1..1) and its rate (1/s) */
    FfbModelState ms;
    FfbTorque tq;   /* the last step's torque (the model's, with a half rotation of 1: per unit of the command) */
    float u_step, v_step, yaw, use, lock; /* what the last step read and gave */
    float room, pull; /* the front tyres' command left to their peak (weighted by their grip), their force across (PhysPadStep) */
    float speed, lost; /* the car's speed (m/s) and the share of the power steering the engine does not drive (PhysFfbStep) */
    double tq_t;    /* its clock */
    unsigned seen;  /* the last step's number taken */
    int have;
    /* the last pass's parts (the log, the bench), in levels: the car's torque, its stiffness, the hands', the yaw's; the cut;
       the command the grip limit took off the hands' (0 none); the power steering's scale of the car's torque
       (padsteer_power_scale, 1 none) */
    float q, k, hands, gyro, cut, limit, ps;
} PadSteer;

void padsteer_reset(PadSteer *p);
/* The car's power steering (steering.h steering_power; kept by padsteer_reset): assist its share of the effort at R
   (0: none), speed_half the speed (km/h) it halves at (0: every speed alike). */
void padsteer_power(PadSteer *p, float assist, float speed_half);
/* The power steering's scale of a torque F (any unit, ref the car's reference in it) in the column's levels, at speed v
   (m/s), lost the share of the assist the engine does not drive: T / F / (1 - a) (steerfile.h steer_assist's effort T
   and share a at that speed: what the hands hold, the level 1 what they hold at ref), 1 without an assist. T / F is the
   rule of the wheel's force feedback (ffbmodel.c ffbp_power). The pad's motors (ffb.c, padsteer_shock) keep the car's
   torque as it is: the column carries the power steering. */
float padsteer_power_scale(float F, float ref, float assist, float speed_half, float v, float lost);
/* The force feedback's level 1 for the pad's motors (N m per unit of the command): the force feedback's for a wheel whose
   force it does not know, the car's reference at half the range (ffbm_full_m): 2 R. The column's own level 1 is R. */
float padsteer_full(float ref);
/* The car (at each new car, phys_generation): its reference from the static pose (phys_ffb_reference) and the rotation
   (degrees) its steering wheel is drawn with (kept: a new rotation makes the column again). 0 when the column cannot
   drive it (no multibody car, no reference). */
int padsteer_car(PadSteer *p, const PhysFfbRef *ref, float rotation);
/* One pass of h seconds: the stick x (-1..1, after the controller's curve), the player's last step (have 0: none yet);
   returns the steering command the pass gives the car. */
float padsteer_pass(PadSteer *p, const PadSteerSet *set, float x, float h, const PhysPadStep *st, int have);

/* The pad's motors while the column drives (ffb.c): the column shows the car's torque as the steering's motion, so the
   steering's motor (the rumble pad's Y, the right one) plays only what the column cannot follow: the torque's part
   quicker than the column's own response, a first order low-pass taken off it at the column's corner, (its stiffness,
   at least 1, over its damping) / 2 pi: a front wheel's knock, a landing, the bumps; never the steady load that would
   fill the motor (spec_pc_entrees 5.2: the game's rumble pad's steering on Y). t: the car's torque in levels (the force
   feedback's step, ffbm_step's felt, over padsteer_full of the reference with the same half rotation), k its stiffness
   in the column's levels (stiff_u over the reference R), damp the column's damping (s), dt the step. Returns the quick
   part (levels). */
typedef struct PadShock {
    float lp;
    int have;
} PadShock;
float padsteer_shock(PadShock *s, float t, float k, float damp, float dt);
