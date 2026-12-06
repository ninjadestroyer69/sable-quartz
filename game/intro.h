/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/*
 * The game's pictures of the start and its gamma fades (spec_pc_video 1.7, 4.7, 9.9; PORTING "Display: what step
 * D2 left open"). Common code over glview.h and display.h.
 *
 * The game fades by sliding the card's gamma ramp from one table to another, blocking, in full screen only (a window:
 * nothing, sub_604420). Its tables: 0 black, 2 identity (the only two it fades between), 1 and 3 to 10 never faded to.
 * The port makes the same picture with a multiplier over the whole screen, drawn while the time runs, on every machine
 * (a PC's window too: the image of the game in its own default, WindowedMode=0); with Config.ini's WindowedMode=1, as
 * the game, no fade at all.
 */

/* The fade from table `from` to table `to` in `seconds`, blocking (sub_4968D0 -> sub_604420): each step draws the
   picture (draw(ctx), 0: black) and darkens it to the ramp's level at that time; the last frame is at table `to`. */
void intro_fade(int from, int to, float seconds, void (*draw)(void *ctx), void *ctx);

/* A still picture of the start (sub_48E140): the file `name` from the game folder, else from OptionsDir; the ramp set
   to black at once, the picture drawn over the interface's zone (stretched, as the game), the fade from black in
   0.25 s, then `seconds` more (a key of the game's keyboard ends them when `skippable`). The picture stays on the screen
   until the next frame is drawn. Returns 1 when the file was found and shown. */
int intro_still(const char *root, const char *name, float seconds, int skippable);

/* A full picture of the game (sub_510830: the start's stills, the loading screen): the texture of a picture of
   img_w x img_h stretched over the interface's zone, its top left corner 1024 pixels at most each way, the texture's
   coordinates 0 .. (w - 0.5) / 1024 as the game's (spec_affichage_restes 1.3). */
void intro_picture(unsigned tex, int img_w, int img_h);

/* Gametitle.jpg's time (sub_510C10, spec_affichage_restes 2): 0 s for an installation the publisher's check finds
   checked, 4.5 s otherwise; the port has no such check and takes the checked case. */
#define INTRO_TITLE_SECONDS_CHECKED 0.0f
#define INTRO_TITLE_SECONDS_UNCHECKED 4.5f

/* The first reading of the menus' file (sub_510150, once a run): the start's videos (ISILogo.bik, <rFm>.bik or
   PreGame.bik: movie_intro, which also takes root and log for movie.c), then LegalNotice.jpg for 0.1 s that a key may
   cut; then, at every reading, the game's title Gametitle.jpg (INTRO_TITLE_SECONDS_CHECKED; no such file is
   installed). */
void intro_start(const char *root, void (*log)(const char *line));

/* Test word "introshots" (autotest.txt): the fades measured and four of their frames written (intro_fade_N.tga in the
   port's folder). */
void intro_test(int on);
