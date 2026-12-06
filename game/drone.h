/* SPDX-License-Identifier: GPL-3.0-or-later */
#ifndef DRONE_H
#define DRONE_H

/* The drone camera (port choice ~Drone Camera; docs/PORTING_PC.md, "The drone camera (the port's own)"): a camera of the
   port's, not of the game's, flown like a drone in place of the track's spectator cameras. race.c starts it from the
   view shown (drone_start), moves it once a frame by the frame's real time (drone_frame, from cameras_frame: a replay
   paused or slowed down is flown through as well) and draws through it (drone_view). It reads nothing of the simulation
   but the watched car's drawn pose and writes nothing to it; nothing of it is sent in a multiplayer session. */

/* The car the drone may come back behind: an identity (another one ends the return), where it is drawn this frame and
   its axes as rows (x, y up, z its rear), as race.c's watched car (g_fpos, g_frot). */
typedef struct DroneCar {
    int id;
    float pos[3];
    float rot[9];
} DroneCar;

/* Starts the drone at the view shown: its eye, the point it looks at, its up (its bank kept, then eased out), its
   vertical field of view (degrees) and its move (m/s, the eye's from the frame before: the drone leaves with it). */
void drone_start(const float eye[3], const float target[3], const float up[3], float fov, const float vel[3]);
/* The drone left: the camera that replaced it draws. */
void drone_stop(void);
/* 1 while the drone flies. */
int drone_active(void);
/* The command pressed again: back behind the watched car, smoothly, and following it there until the drone is moved;
   fov the lens it takes there (the swingman's). */
void drone_return(float fov);
/* The frame's move, once a frame before any view: dt the frame's real time (s), car the watched car. */
void drone_frame(float dt, const DroneCar *car);
/* The drone's view: its eye, a point it looks at, its up, its vertical field of view (degrees) and its velocity. */
void drone_view(float eye[3], float target[3], float up[3], float *fov, float vel[3]);
/* The picture the drone's view is drawn in this frame (pixels of the surface: the whole screen in the car, the monitor's
   picture there): where its help is written and where the mouse's right button and wheel are its own. */
void drone_picture(float x, float y, float w, float h);
/* Its help (the commands, 6 s at its start) and its notes (the speed, the lens, the return; 2 s) over its picture, after
   the picture and the HUD; nothing when it was not drawn this frame. */
void drone_draw(void);
/* 1 when the mouse's wheel at (x, y) (pixels of the surface) is the drone's: it flies, its picture was drawn and the
   pointer is over it or held by the look. The menus' wheel is then nothing. */
int drone_wheel_owned(int x, int y);
/* The XInput pads (plat_joy_xpad) fly it too, where main.c allows it once a frame before the frame is drawn (on: its
   picture is the whole screen and no menu is there to navigate; 0 gives every pad back at once): the left stick moves
   it, the right stick turns it, RT and LT raise and lower it, RB and LB zoom in and out (held: continuous), the cross
   pad's up and down set its speed's step (held: repeated). Their elements are then taken from the commands
   (controls_mask_joy), and the menus' pad gives them up (drone_pad_owned: 1 while the pad is the drone's). */
void drone_pad_allow(int on);
int drone_pad_owned(void);
/* Test words (main.c): "dronefly" flies the same scripted flight from the drone's start whatever the frames (its time
   split at each change of the script's commands; from rest, the keyboard, the mouse and the pads left out, the speed's
   step 10 and never kept), "dronelog" logs the drone's place, velocity, angles and lens at each frame ("drone:" lines)
   and the pads' commands in a frame they give any ("drone pad:" lines). */
void drone_test(int fly, int log);

#endif
