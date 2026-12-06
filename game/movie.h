/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

#include "menu.h"

/*
 * The game's Bink videos (spec_pc_video 4.7, 9.9, 9.15; PORTING "Bink videos"): the start's videos and the
 * championship's, played over the whole interface (sub_48F2E0), and the menus' animated backgrounds (the OSC's Bink
 * widgets, Generic_BinkAnimation). Common code over bink.h (FFmpeg), glview.h, display.h and audio.h.
 */

/* The installation and the log (once, before any other call). */
void movie_init(const char *root, void (*log)(const char *line));
/* The dedicated program (main.c "+dedicated"; spec_multijoueur 7.4): rFactor Dedicated.exe links no video player (its
   Bink opener returns nothing), so no video ever opens: from then on every video is absent (not played, nothing drawn,
   a video texture keeps its material's map). */
void movie_none(void);
/* The menus' archives (the OSC's Source_MAS) while they are open, 0 when they close: where the game's engine still
   looks, by the file's own name, for a video its path does not give (sub_5DE270; spec_pc_video 9.15). */
struct MasLibrary;
void movie_set_library(const struct MasLibrary *lib);

/* A full-screen video (sub_48F2E0): `path` stretched over the interface's zone at its own rate, its first sound track
   at SoundFX Volume, the menus' music paused while it plays, the cursor hidden; a key of the game's keyboard ends it
   (on the Vita a button: port choice ~Pad Skips Videos); at its end the fade to black and back (0.25 s each, none with
   WindowedMode=1). Its last frame is decoded but not shown, as the game. Returns 0 at once, nothing done, when the
   file cannot be opened. */
int movie_play(const char *path);
/* MovieDir (Config.ini, the current rFm's ConfigOverrides) + name; with play_movies, only when the profile's Play
   Movies is on. Returns 1 when it played. */
int movie_play_dir(const char *name, int play_movies);

/* The start's videos (sub_510150, the first reading of the menus' file, whatever Play Movies): MovieDir\ISILogo.bik,
   then MovieDir\<the current rFm's file name>.bik, and only when that one did not play MovieDir\PreGame.bik. Before
   them (a test run included), two "movie:" lines say where the game looks with the profile's series and what those
   folders hold: MovieDir and where it comes from (the rFm's ConfigOverrides or Config.ini, with Config.ini's own folder
   when the rFm overrides it), GamesDir and the series' background, OptionsAnim. */
void movie_intro(void);

/* The championship's videos after a race of the championship came back to the menus (sub_4BDA30; spec 9.15), in the
   game's order: winRace.bik when the player won the race; windrivers.bik when the season ended with the player first
   among the drivers; winconstructors.bik when it ended with his team first among the constructors. Each with Play
   Movies. */
void movie_championship_race(int won_race, int season_ended, int drivers_first, int constructors_first);
/* MovieDir\<the last element of the track's path>.bik (sub_4BCDD0, the season's next track chosen), with Play Movies. */
void movie_championship_track(const char *track_path);
/* MovieDir\Championship.bik when the menus leave for a race of the championship (sub_4BC3B0), with Play Movies. */
void movie_championship_start(void);

/* An OSC widget of Bink drawn at its place (menu space, the gizmo's box w x h): the video stretched over it. 1 when the
   gizmo is one of the game's Bink widgets (drawn, or nothing without its file), 0 for any other gizmo.
   APP_PICTURE_TEAMTHEMEMAINBINK: GamesDir + <current rFm>.bik (its Caption1 ignored); APP_PICTURE_TEAMTHEMELOGOBINK:
   GamesDir + <current rFm>_logo.bik; APP_PICTURE_TEAMCOLOREDBINK and GENERIC_BINKANIMATION: Caption1. Found as named,
   else under OptionsAnim. */
int movie_widget_draw(const Gizmo *g, int w, int h);
/* Once a frame of the main loop, before the drawing: the backgrounds not drawn the frame before are closed (their page
   left, the menus left for the track). */
void movie_widgets_frame(void);
/* Port choice ~Series Refresh (apps.c series_refresh): every menu animation closed, opened again at its next drawing
   with the new series' files (OptionsAnim, GamesDir's <rFm>.bik), as a start on it opens them. */
void movie_widgets_forget(void);

/* A material's texture that is a Bink video (spec_pc_video 9.15, "Other uses": the engine takes a texture named
   *.BIK as a video, the jumbo screens of Jacksonville, Orchard Lake and Lienz): the video's own size, no sound, its
   bytes read by the caller the way it reads the scene's textures (a folder of the scene's search, else an archive:
   they become the video's). movie_texture_open returns an id (0: no video: not a Bink file, no room); the same name
   opened again shares the video. movie_texture gives the texture to draw with now; like the game, the video moves
   when its texture is taken for a draw, at its own rate in real time (at most a frame a picture of the game), and only
   with the profile's Play Movies; never taken, it stays where it is. movie_textures_close frees them all (the scene
   left). */
int movie_texture_open(const char *name, uint8_t *data, size_t size);
unsigned movie_texture(int id);
void movie_textures_close(void);
/* Test word "movies=A,B" (autotest.txt, port tool): movie_test_words reads it, movie_test_run plays MovieDir\A, then
   MovieDir\B... once the test's series is set (rfm=), whatever Play Movies (the console's copy of the data, whose
   profile series keeps its own MovieDir). "binkcheck": the frames' conversion checked against its C steps (bink.h).
   A test run skips the start's videos (movie_intro) unless its words hold "introvideos". */
void movie_test_words(const char *autotest_text);
void movie_test_run(void);

/* Port tool: the "prof movie:" line (decoding, conversion and upload of the backgrounds since the last call, their
   memory); "" when no background played since. */
void movie_prof_line(char *out, size_t cap);
