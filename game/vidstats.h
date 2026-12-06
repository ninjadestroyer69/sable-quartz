/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/*
 * The game's frame counter and texture memory gauge (spec_affichage_restes 5; sub_48D840, sub_48D990, sub_48DA40,
 * sub_48F620, sub_602890, sub_5FF5E0 as landmarks). Common code over glview.h, display.h and plat.h.
 *
 * Ctrl+F (the left Ctrl held, F pressed) at the end of a frame: the counter hidden <-> shown, and a count of states e
 * (mod 4) that shows the gauge for 2 and 3: from the start, the counter alone, the gauge alone, both, none. The counter:
 * the frames of the last second, Arial 12 bold white at the top right of the interface's zone (the system's text: a PC;
 * none on the Vita, which has no keyboard to press it). The gauge: four rectangles at the top left of the screen, the
 * texture memory left over that at the start.
 */

/* Once the display is open (the gauge's memory at the start). */
void vidstats_init(void);
/* A scene loaded (the counter made again, hidden: VidMan::Init). */
void vidstats_scene_start(void);
/* A session (re)started (the count of states back to 0: Game::Restart). */
void vidstats_restart(void);
/* The end of a frame of the main loop, before the limiter and the swap (menus, race, the in-car menu): Ctrl+F, the
   counter (counted, drawn), then the gauge. */
void vidstats_frame(void);
/* One line for log.txt: the states shown ("vidstats: ..."). */
void vidstats_report(char *out, unsigned cap);
