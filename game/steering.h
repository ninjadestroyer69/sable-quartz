/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The steering wheel's rotation and the power steering of the player's car (port choice ~Steering Per Car; PORTING "The
   steering wheel's rotation and the power steering of each car"). The game turns the drawn steering wheel s x R / 2
   degrees, s the steering command (-1..1, the whole axis of the controller) and R the controller file's Steering Wheel
   Range, the same for every car (spec_cameras 5.1.3): the player sets his wheel's driver to R for a wheel that turns as
   the drawn one. Each car can have its own rotation (steerfile.h: the player's file from the launcher, a modder's file,
   the steering pack's for a car of the game, the HDV's comment; else R, the game's). The rotation the car is driven with is the car's, at most the wheel's own
   (the calibration's for the wheel it measured, else R): the steering's axis is scaled so that the car's full lock is
   at the car's rotation (controls.c: the axis's travel times wheel / car before the controller's curve), the drawn
   wheel turns through it (1 for 1 with the real wheel), and the force feedback holds the wheel there with a soft stop
   (ffbmodel.h, ffbp_stop) and gives the car's torque through that rotation. With the car's rotation the wheel's own,
   nothing changes: the simulation reads the same command. Without a real steering wheel (steering_real_wheel: a pad, the
   keyboard) nothing bounds the car's rotation: the drawn wheel turns through the car's own, the axis is not scaled (the
   stick or the keys fully over give the car's full lock, as in the game) and the pad's steering column (padsteer.h)
   takes the car's rotation and its power steering. Off (the Vita, ~Steering Per Car 0): the game's rule. */

/* The player's car loaded (race.c, after phys_load): its files read (the HDV phys_hdv_path names). */
void steering_car(void);
/* No car (the end of a session): the game's rule until the next. */
void steering_reset(void);
/* A real steering wheel steers the player's car: the steering is one axis of a controller (Steer Left and Steer Right
   its two halves, controls_steer_one_axis) and the controller file does not call that controller the game's rumble pad
   (FFB Device Type 3, "Game Pad" on the force feedback page, the type the pad's steering column needs too), unless the
   port's calibration measured it as a wheel (ffb_measured_rotation: the wheel it measured, or the rotation the player
   gave). The keyboard, buttons, two separate axes or a pad: no steering wheel. Read at each call (the controls can change
   in the garage). */
int steering_real_wheel(void);
/* The rotation the player's car is driven with (degrees, lock to lock), the force feedback's: the car's inside the
   wheel's own with a real wheel (steering_real_wheel), the car's own without one; without a car or with ~Steering Per
   Car 0, the wheel's own (its whole travel is the full lock). */
float steering_rotation(void);
/* The rotation the player's car's steering wheel is drawn with: steering_rotation() (1 for 1 with the real wheel; the
   car's own without one); without a car or with ~Steering Per Car 0, Steering Wheel Range (the game's rule, spec_cameras
   5.1.3). */
float steering_drawn_rotation(void);
/* The wheel's own rotation (degrees): the calibration's for the wheel it measured, else Steering Wheel Range. */
float steering_wheel_rotation(void);
/* The axis's scale: the wheel's own rotation over the car's (>= 1); 1 when the car turns the whole wheel, and always 1
   without a real wheel (the stick fully over is the car's full lock). */
float steering_scale(void);
/* The power steering of the player's car: 1 with one, *assist its share of the effort at the car's reference torque,
   *speed_half the speed (km/h) at which it halves (0: every speed alike). The force feedback of a wheel (ffb.c) and the
   pad's steering column (padsteer.h, through stepin.h) take it, by the same rule (steerfile.h steer_assist). */
int steering_power(float *assist, float *speed_half);
/* The log's line function (main.c's log_line). */
void steering_set_log(void (*fn)(const char *line));
