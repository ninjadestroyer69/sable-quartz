/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The game's mouse in the menus (spec_pc_video 9.8; PORTING "Menu mouse (PC) and touch screen (Vita)"), the
   rules that do not depend on a widget: one event a frame from the buttons and the wheel, by the game's priority
   (wheel, then right, then middle, then left), the double-click (a left press 0.55 s at most after the one before), the
   time the left button has been held as the widgets read it, and the repeats of the arrows held (a list's, a
   spinner's). Which widget gets the event is the menus' business (main.c, apps.c). The port's choice ~Touch Gestures
   (port.h) decides whether the menus' pointer works this way (0, the PC) or as a finger (1, the Vita's touch screen). */

typedef enum MenuMouseEvent {
    MM_IDLE,          /* no button: the widget under the cursor is looked for (hover) */
    MM_PRESS,         /* the left button pressed this frame */
    MM_DOUBLE,        /* pressed 0.55 s at most after the left press before: a press, then the double-click */
    MM_HELD,          /* held since the frame before: the widget pressed keeps it (capture) */
    MM_RELEASE,       /* released this frame: to the widget pressed */
    MM_RIGHT_PRESS,   /* the right button (no effect in the base widget) */
    MM_RIGHT_HELD,
    MM_RIGHT_RELEASE,
    MM_MIDDLE_PRESS,  /* the middle button (no widget takes it) */
    MM_MIDDLE_HELD,
    MM_MIDDLE_RELEASE,
    MM_WHEEL_UP,      /* the wheel turned forward this frame, however many notches */
    MM_WHEEL_DOWN
} MenuMouseEvent;

/* The buttons, as PLAT_MOUSE_* (plat.h). */
enum { MM_LEFT = 1, MM_RIGHT = 2, MM_MIDDLE = 4 };

typedef struct MenuMouse {
    unsigned buttons;  /* the buttons at the frame before */
    float since_press; /* seconds since the last left press (the double-click) */
    float held;        /* seconds the left button has been held before this frame (what the widgets read) */
    float held_sum;    /* the same, this frame counted, for the next frame */
} MenuMouse;

/* Starts again from these buttons (nothing pressed nor released at the next frame): the menus shown again. */
void menumouse_reset(MenuMouse *m, unsigned buttons);
/* This frame's event from the buttons held now (MM_LEFT...), the wheel's messages since the last frame (+ forward) and
   the frame's real time dt in seconds. m->held is then the time the widgets read. */
MenuMouseEvent menumouse_event(MenuMouse *m, unsigned buttons, int wheel, float dt);
/* A list's arrow held (the game's list, held more than 0.25 s): 1 when it moves one line this frame (every frame). */
int menumouse_list_repeat(float held);
/* A spinner's arrow held: t is its own clock, 0 at the press; dt the frame's time. The steps due this frame (the first
   0.85 s after the press, then one every 0.05 s; five at most in one frame). */
int menumouse_spin_repeat(float *t, float dt);
