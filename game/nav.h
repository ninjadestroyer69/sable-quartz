/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "menu.h"

/* Navigation core of the menus (docs/PORTING.md, "Menus: navigation"; spec_menus_avant_piste 1,
   spec_menus_seance_options 1): the current page and the pages it was opened from, the game mode, the state of the
   widgets. Page handlers (apps.c, garage.c...) may call these functions from a button's action. */

/* Game modes, numbered as the exe (dword_755B88). */
enum {
    GAME_MODE_NONE = 0,
    GAME_MODE_PRACTICE = 1,     /* "TESTING": a test day */
    GAME_MODE_QUICKRACE = 2,    /* "Check, then goto quickrace": no UI.OSC button uses it */
    GAME_MODE_GRANDPRIX = 3,    /* "RACE WEEKEND" */
    GAME_MODE_CHAMPIONSHIP = 4, /* "RACE SEASON" */
    GAME_MODE_MULTIPLAYER = 5,  /* not on the Vita */
    GAME_MODE_REPLAY = 6
};
int nav_game_mode(void);
void nav_set_game_mode(int mode);

/* ---- pages ----
   The current page and a history of the pages it was opened from (most recent last).
   - nav_open (Do_Page): a page already in the history unwinds it to that page (Back buttons and tabs leading to a
     page seen before), any other page is pushed on it. Opening the current page changes nothing.
   - nav_back (Do_Last_Page, the Circle button): back count pages; 0 when the history is empty.
   - nav_root: the current page becomes the only one (loading or leaving a session: main.c does it whenever the
     session starts or ends, so Circle never goes back across a session change). */
void nav_init(Menu *menu, const char *start_page);
Menu *nav_menu(void);
int nav_layer_index(void);
int nav_page_index(void);
Layer *nav_layer(void);
Page *nav_page(void);
/* 1 when the page exists (it is then current); a missing page changes nothing and is logged by main.c. */
int nav_open(const char *name);
int nav_back(int count);
void nav_root(void);
int nav_depth(void);
/* 1 when the current page has this name. */
int nav_is(const char *name);
/* Under a modal page (Layer="Modal"): the last page of the history that is not modal, drawn under it (*layer its
   layer). 0 when the current page is not modal or nothing is under it. */
const Page *nav_under(Layer **layer);
/* Called by nav_open / nav_back / nav_root when a page could not be found (main.c logs it). */
void nav_set_log(void (*log)(const char *line));

/* ---- widget states ----
   The game asks every button each frame whether it is shown (the classes' update method, spec_menus_seance_options
   1.1): a hidden widget is neither drawn nor pressed, a disabled one is drawn with its attribute's fifth frame (the
   dark "...0400" image of UIbttn.mas) and swallows presses. nav_widget_state combines the port's own rule (network and
   video export gizmos are hidden: Gizmo.port_hidden) with the page handlers' (apps_widget_state in apps.c, which
   dispatches to garage.c and the others). */
enum { WIDGET_SHOWN, WIDGET_DISABLED, WIDGET_HIDDEN };
int nav_widget_state(const Gizmo *g);

/* "Toggle Credits" (code 37 of EXIT GAME's "More Credits"): presses so far; non-zero shows the mod's credits. */
int nav_credits_toggles(void);
void nav_toggle_credits(void);
