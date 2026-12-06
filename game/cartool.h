/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "carlist.h"
#include "race.h"
#include "uikeys.h"

#include <stddef.h>

/* Car Tool (port tool; PORTING "Car Tool (the port's own)", docs/CAR_TOOL.md): cartool.exe +cartool, from the launcher's
   Tools page; a closed program of Open-rFactor's releases (the author's decision of 5 December 2026), built of the
   engine and its own files (cartool.c, cartool_modules.c, wipertool.c). rfpc.exe links cartool_public.c instead: this
   interface, Car Tool absent (+cartool and +wipertool say so once in the log, and the game goes on). The house of the
   port's tools that set a car, all with the mouse: the car alone in a studio (a floor, a grid, its shadow, a soft light;
   no track, no session, no weather) and pages over it: the home (create a car, to come; edit a car), the list of the
   cars of the copy (carlist.h: the launcher's list, each series with its cars, the search, each car's state), the car's
   page (its modifications, one card a module with the car's state for it), then the module's own editor. A bar at the
   top on every page: the way there (Car Tool > the car > the module), Back, Quit.
   The shell (cartool.c) loads the car, draws the studio, moves its camera, reads the pointer (the machine's, or the test
   script's), keeps the rain of the studio and asks before work not saved is left (save, leave without saving, cancel);
   a module (CarToolModule) is the editor of one thing of the car. The wipers are the first (wipertool.c).
   +wipertool "<rFm>" "<VEH>" ["<track>"] opens Car Tool on that car's wipers, as the wiper tool opened. */

/* ---- main.c ---- */

/* +cartool (the home) or +wipertool (module: the wipers, on that series' car) on the command line; track: the one of
   "Try in a race" ("" the profile's). 1 Car Tool opens; 0 it is not in this program (rfpc.exe: cartool_public.c), the
   words then ignored. */
struct CarToolModule;
int cartool_start(const char *rfm, const char *veh, const char *track, const struct CarToolModule *module);
/* 1 while Car Tool is on: main.c draws its frame instead of the menus' (cartool_studio_frame). */
int cartool_studio(void);
/* Its frame, between glview_begin and the swap, the frame's keys given (main.c's queue): 0 it goes on, 1 the program
   ends, 2 "Try in a race" (main.c loads the session of the words, the car cartool_race_car names). */
int cartool_studio_frame(const UiKeys *keys);
/* 1 while a box of the studio has the keys (the list's search, a module's value being typed): main.c makes its queue as
   for the game's text boxes (uikeys_frame's typing: a key once, then again only after the repeat's delay), not with the
   menus' page modes, where the keypad's digits and Backspace come every frame while held. */
int cartool_typing(void);
/* The car of "Try in a race": its series' rFm file name ("" the profile's) and its VEH's file name. */
void cartool_race_car(char *rfm, size_t rcap, char *veh, size_t vcap);
/* 1 when the HUD and the system's cursor are Car Tool's (never: the race of "Try in a race" is the game's). */
int cartool_on(void);
/* In the race of "Try in a race": nothing taken from the car; its line over the view. */
void cartool_input(RaceInput *in);
void cartool_frame(void);
/* The test word "wtscript=<file>" (port tool): Car Tool driven by that file of the port's folder, its actions in place of
   the machine's mouse and keys (cartool.c, "the test script"; a module adds its own actions). */
void cartool_script(const char *name);

/* ---- a module ---- */

enum { CARTOOL_STAY, CARTOOL_RACE }; /* a module's frame: it goes on, or "Try in a race" */
enum { CARTOOL_NONE, CARTOOL_MINE, CARTOOL_OTHER }; /* a car's state for a module: nothing set, the player's, another's */
enum { CARTOOL_SCRIPT_NEXT, CARTOOL_SCRIPT_BUSY, CARTOOL_SCRIPT_DONE }; /* a script action: the next one now, again next
                                                                         frame, done for this frame */

typedef struct CarToolModule {
    const char *name; /* its name in English (port_tr): its card, the way at the top, the window's title */
    const char *line; /* one sentence: what it sets */
    /* 1 when it opens on that car; its state: a word or two for the list (full 0) or a sentence for the car's page,
       its kind CARTOOL_NONE, _MINE or _OTHER */
    int (*available)(const CarToolCar *car);
    int (*state)(const CarToolCar *car, int full, char *out, size_t cap);
    /* before each load of the car's model (back: from "Try in a race" to it, its work kept) */
    void (*prepare)(int back);
    /* the car loaded (cartool_view: its box and its driver's eye): its editor on it; 0 it could not */
    int (*open)(const CarToolCar *car, int back);
    /* its frame on the studio's screen under the bar (top: the bar's height, dt: seconds since the last); CARTOOL_STAY
       or CARTOOL_RACE */
    int (*frame)(float top, float dt);
    int (*dirty)(void); /* work not saved */
    void (*save)(void);
    /* left: its work not saved dropped, the car as its files have it */
    void (*close)(void);
    /* its own actions of the test script (op, the rest of the line, the action's frame f): CARTOOL_SCRIPT_*, -1 not one */
    int (*script)(const char *op, const char *rest, int f);
    /* 1 while one of its boxes has the keys (a value being typed): cartool_typing; 0 (or none) otherwise */
    int (*typing)(void);
} CarToolModule;

/* The studio's camera and view, the shell's, the module's to move (cartool.c, "the camera"). */
enum { CARTOOL_VIEW_FREE, CARTOOL_VIEW_FRONT, CARTOOL_VIEW_SIDE, CARTOOL_VIEW_TOP, CARTOOL_VIEW_REAR, CARTOOL_VIEW_COCKPIT, CARTOOL_VIEWS };
typedef struct CarToolView {
    int view; /* CARTOOL_VIEW_*: a preset, FREE once moved */
    float yaw, pitch, dist, aim[3], look_yaw, look_pitch;
    float eye[3], target[3], fw[3], rt[3], up[3], fov; /* the camera of the frame (cartool_camera) */
    float vx, vy, vw, vh;                               /* the view on the screen */
    float lo[3], hi[3], cockpit_eye[3], floor_y;        /* the car's box, its driver's eye, its floor (car space) */
} CarToolView;
extern CarToolView g_car_view;

void cartool_view_preset(int v);
void cartool_camera(void);
/* the ray through a point of the screen (car space, unit way); a point of the car on the screen: 1 done */
int cartool_view_ray(float px, float py, float o[3], float d[3]);
int cartool_project(const float p[3], float *x, float *y);
/* the camera turned about the car (the pointer moved by dx, dy pixels), the cockpit's look turned, the view moved, the
   wheel's notches (nearer, farther: toward the point `toward`, else the one under (px, py) at the camera's distance) */
void cartool_orbit(int dx, int dy);
void cartool_look(int dx, int dy);
void cartool_pan(int dx, int dy);
void cartool_zoom(int notches, const float *toward, float px, float py);
/* the studio drawn in the view (its background, floor, grid, the car's shadow, the car; cockpit: the car's inside) */
void cartool_studio_draw(int cockpit);
/* the studio's rain on the glass (the port's, rainfx_studio) on or off, its clock (the module's animation) */
void cartool_rain(int on, double clock);

/* The pointer of the frame (the machine's, or the test script's) and its keys. */
typedef struct CarToolPointer {
    int mx, my, lmx, lmy, wheel;
    unsigned buttons, pressed, released;
    int shift, ctrl;
} CarToolPointer;
const CarToolPointer *cartool_pointer(void);
/* the height of the shell's bar (a module's place starts under it) */
float cartool_bar(void);
int cartool_keys(const unsigned short **codes);
/* the character a key's code types in Car Tool's boxes (number 1: a box of a number), 0 none */
int cartool_key_char(unsigned code, int number);

/* A label drawn this frame where the test script may click it; the script's pointer put on a point, its buttons held
   or let go; a line of its log. */
void cartool_hit(const char *label, float x, float y, float w, float h);
void cartool_script_at(float x, float y);
void cartool_script_button(unsigned mask, int down);
void cartool_script_log(const char *fmt, const char *arg);
