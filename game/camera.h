/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

/* Cameras: the game's automatic director (spec_cameras 1.10; sub_43C210, sub_435FA0 as landmarks). race.c keeps the
   cameras themselves and applies what the director picks. */

/* The camera manager's modes the director compares (sub_435F10): 11 nosecam, 12 cockpit, 13 TV cockpit, 14 swingman
   (and the vehicle set's other cameras), 15 onboard, the trackside group's 1, 2, 4, 8 or 9 (CYCLE). */
enum { CAMMODE_TRACKSIDE = 10, CAMMODE_DRIVING = 11, CAMMODE_COCKPIT = 12, CAMMODE_TV = 13, CAMMODE_SWINGMAN = 14,
       CAMMODE_ONBOARD = 15 };

/* Armed between lo and hi whole seconds (the interface's call: [AUTOLAUNCH] QuickRace, 1 and 15); the first change after
   lo + a draw below hi - lo seconds. Disarmed by camera_director_disarm. While armed the camera commands are not read. */
void camera_director_arm(int lo, int hi);
void camera_director_disarm(void);
int camera_director_armed(void);
/* What the director does this frame (dt: the frame's game time, a replay's |step|): 0 nothing; else *press_mode the
   group's mode to press (CAMMODE_DRIVING, _SWINGMAN, _ONBOARD or _TRACKSIDE), *twice 1 when it is to be pressed a
   second time (the group is not the current mode), *next_car 1 when the watched car moves to the next one. */
int camera_director_tick(float dt, int current_mode, int *press_mode, int *twice, int *next_car);
/* One line for log.txt: armed, bounds, countdown, changes made. */
void camera_director_note(char *out, size_t cap);
