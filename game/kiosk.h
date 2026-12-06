/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

/* The kiosk of Config.ini's [AUTOLAUNCH] (spec_petits_systemes 9; config.cpp, sub_5BCB80 to sub_5BD100 as landmarks):
   after LaunchTime seconds at the main menu without a move of the mouse or a key (the Vita: the pad, its sticks and its
   screens), the game launches its mode by itself: QuickRace a race of the AI alone at the monitor under the automatic
   director, Movie the DEMO_PAGE; the first key in the session brings the main menu back. main.c drives it; this file
   keeps what Config.ini says and the counters. */

enum { KIOSK_NONE = 0, KIOSK_QUICKRACE = 1, KIOSK_REPLAY = 2, KIOSK_MULTISERVER = 3, KIOSK_MULTICLIENT = 4, KIOSK_MOVIE = 5 };

/* Config.ini's [AUTOLAUNCH] of the game folder (sub_495250): Mode (a name of the six, without case; another: 0),
   LaunchTime (whole seconds), VCRCycle, VCRFile, IPAddress. Nothing without the section. */
void kiosk_read(const char *root);
int kiosk_mode(void);
float kiosk_launch_time(void);
/* VCRFile ("" none) and VCRCycle: the game stores them, nothing it shows reads them (spec 9). */
const char *kiosk_vcr_file(void);
int kiosk_vcr_cycle(void);

/* The main menu's idle counter (sub_5BCE00), each frame of the menus: at_main 1 on MAIN MENU (or no page), unchanged 1
   when nothing of the mouse, the keys, the pad and the screens moved since the frame before, dt the frame's real time
   (taken at 0.5 s at most). Another page or a move sets it to 0. 1 when LaunchTime is reached (the counter back to 0). */
int kiosk_idle(int at_main, int unchanged, float dt);
void kiosk_idle_reset(void);
float kiosk_idle_time(void);

/* Launched by the kiosk (+20) and the session's first frame done (+21). */
void kiosk_set_launched(int on);
int kiosk_launched(void);
/* 1 once per launch, at the first frame of the launched session (sub_5BCD10). */
int kiosk_first_frame(void);

/* The test log's line: the mode, LaunchTime, the idle time, launched. */
void kiosk_note(char *out, size_t cap);
