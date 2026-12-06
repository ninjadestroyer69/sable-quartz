/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/*
 * The game's loading screen (spec_affichage_restes 1; sub_48FC10, sub_5C95F0, sub_4900B0, sub_4612F0 as landmarks).
 * Common code over glview.h and display.h; PORTING "Loading screen and what remains of the display (the game's rule)".
 *
 * The picture: <scene file without its extension>_LOADING.JPG (else .BMP, else .TGA) stretched over the interface's
 * zone as the start's stills (intro_picture), a white frame of one pixel and a bar of the rFm's Loading Bar Color, no
 * text; without the file nothing is drawn nor presented for the whole load (the screen keeps its last picture). The
 * fraction: 0.8 x c / N while the scene loads (N its MeshFile lines, c the scene files opened plus the meshes loaded; a
 * picture at the first file at once, then only when more than a second has passed), 0.8 at the scene's end, then
 * 0.8 + 0.2 k / n after each car k of n, then 1 (the picture let go).
 *
 * Every function does nothing outside loadbar_begin .. loadbar_end (a load without its screen).
 */

/* A race load with its screen starts / ends (main.c around race_load). loadbar_end gives back what is left. */
void loadbar_begin(void);
void loadbar_end(void);

/* The scene (track.c): its file and its MeshFile lines counted the game's way (sub_5DFC10: every line of every
   Instance block, nested ones too, whatever its VisGroups). */
void loadbar_scene_start(const char *scn_path, int meshfiles);
/* A scene file opened (sub_5E0AF0, "first"): the colour and the picture read, a picture at once. */
void loadbar_scene_file(void);
/* The meshes the game would have loaded so far (sub_5DB570, one per MeshFile line of a kept instance): a picture when
   more than a second has passed since the last. */
void loadbar_scene_meshes(int loaded);
/* The scene's callback removed, then the picture at 0.8 (sub_4900B0's end). */
void loadbar_scene_end(void);

/* The cars (sub_4612F0): a picture at 0.8, then one after each car of the n: 0.8 + 0.2 k / n (k = n gives exactly 1). */
void loadbar_vehicles_start(int n);
void loadbar_vehicle(void);
/* The last picture, at 1 (the picture let go). */
void loadbar_finish(void);

/* A frame of the port (vitaGL's memory, port choice ~Load Pauses; race.c, track.c, glview.c's budget): the last
   picture presented again, the one the game's screen still shows; black before the first (the game would still show
   the menus). */
void loadbar_port_frame(void);

/* Test word "loadshots" (autotest.txt): each picture written as loadbar_NN.tga into the port's folder. */
void loadbar_test(int on);

/* One line for log.txt: what the last load showed ("loadbar: ..."). */
void loadbar_report(char *out, unsigned cap);
/* A menu theme's loading screen (theme.c; port choice ~Menu Theme): while set, every picture of the load is the theme's
   (draw_fn draws it between the frame's start and its presentation; 0 when it could not: the game's picture then). */
void loadbar_set_theme(int (*draw_fn)(float fraction));
/* The track's loading picture while a load shows (its texture and size), 0 without one. */
int loadbar_picture(unsigned *tex, int *w, int *h);
