/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "menu.h"

#include <stddef.h>

/* Menu themes (port choice ~Menu Theme; docs/MODDING_THEMES.md, manual "Menu themes (port choice)"): the menus, the
   monitor and the loading screen drawn by a theme, a folder of Lua scripts (theme.ini, main.lua...) of the themes'
   folder (plat_themes_dir). The theme draws every page of UI.OSC and the port's own pages with its own layout and acts on
   them through the functions the OSC pages call (the main loop's, given as a ThemeHost, and apps.c's): it never copies
   their logic, and with ~Menu Theme 0 (the default) nothing here runs. A theme not found, refused or stopped by an error
   (its script's file and line in log.txt, a message on the screen) gives the game's menus back for the rest of the run.
   Lua 5.4 runs in a sandbox (base without the loading of files or binary chunks, string, table, math, utf8), with a
   memory limit and a time limit per call. */

/* What a widget is for a theme (theme_api.c's "type"). */
enum {
    THEME_W_TEXT,      /* a text or a value (its captured texts) */
    THEME_W_BUTTON,    /* pressed: its class's action, then its OSC actions */
    THEME_W_LIST,      /* rows; a row picked */
    THEME_W_SPINNER,   /* a value stepped left or right */
    THEME_W_SLIDER,    /* a value placed between its ends */
    THEME_W_CHECK,     /* on or off */
    THEME_W_TOGGLE,    /* a button whose caption follows a value (APP_TOGGLE*) */
    THEME_W_TEXTBOX,   /* a text typed */
    THEME_W_PICTURE,   /* a picture of the page (the theme may leave it out) */
    THEME_W_SHOWROOM,  /* the 3D car (the theme draws car.view) */
    THEME_W_VIEW,      /* the session's 3D view (the theme draws gfx.view) */
    THEME_W_VIDEO,     /* a Bink video widget */
    THEME_W_TIMELINE,  /* the replay studio's timeline (pressed at a place) */
    THEME_W_NAVBAR,    /* the main menus' navigation bar: its branches and tabs */
    THEME_W_TYPES
};

/* The main loop's side (main.c): the page's widgets as it draws and presses them. Each function runs on the main thread
   between two frames of the menus, as a press of the pad or the mouse would. */
typedef struct ThemeHost {
    /* A widget of the page this frame: its type (THEME_W_*), its rectangle in the menus' 800 x 600 and its WIDGET_* state
       (nav.h); 0 when the page neither draws nor presses it. */
    int (*widget)(const Gizmo *g, int *type, int *w, int *h, int *state);
    /* The widget drawn by the page's own drawing while ui_capture holds the texts (nothing reaches the screen). */
    void (*capture)(const Gizmo *g);
    /* A press of the widget at (x, y) of the menus' space (its middle when x < 0), as the pad's cross on it: the class's
       action, then its OSC actions (Do_Page, Run_Code, Do_Last_Page, SimulateClick), the click's sound. 0 when it took
       none (hidden, greyed). */
    int (*press)(const Gizmo *g, int x, int y);
    /* A row of a list picked as a press on it picks it, then the list's OSC actions. */
    int (*list_select)(const Gizmo *g, int row);
    /* The navbar: its branch open (0 none), a tab chosen (as a press on it), a branch opened or folded. */
    int (*branch)(void);
    void (*tab)(int branch, int index);
    /* Do_Last_Page (the Circle button, the game's Escape without an EscTarget); Run_Code; Do_Page. */
    void (*back)(void);
    void (*code)(const char *code);
    int (*open)(const char *page);
    /* The EXIT button (the Start button): EXIT GAME's page, and on that page the game ends. */
    void (*exit)(void);
    /* The page's EnterTarget (0) or EscTarget (1), as the game's keys press them; 0 when the page has none. */
    int (*key_target)(int esc);
    /* The status line (a code's answer), "" none; cleared. */
    const char *(*status)(void);
    void (*clear_status)(void);
    /* The port's box of the files a server asks for (main.c dlbox_*): 1 while it is open, its lines ('\n' between) and
       its two answers' captions; an answer (1 download, 0 not). */
    int (*download)(char *text, size_t cap, char *yes, char *no, size_t bcap);
    void (*download_answer)(int yes);
    /* The monitor's camera groups (race.h, the port's camera buttons): pressed as their button is. */
    void (*camera)(int group);
    /* The game's mouse turning the showroom (spin_showroom_turn with the player file's Miscellaneous). */
    void (*car_turn)(int held, int x, int y);
    /* The widget's sounds (its Sound_Focus / Sound_Click). */
    void (*sound)(const Gizmo *g, int click);
    /* The page's tab before (-1) or after (1), pressed as the pad's L1 / R1 press it; 0 when the page has none. */
    int (*page_tab)(int dir);
} ThemeHost;

/* The input of a frame of the menus (main.c): the mouse in pixels of the screen, the pad's buttons, the game's queue of
   keys (uikeys.h codes). */
typedef struct ThemeInput {
    int mouse, mx, my;          /* a mouse is there, its pixel */
    unsigned buttons;           /* PLAT_MOUSE_* held */
    int wheel;                  /* +1 forward, -1 backward */
    unsigned pad_pressed;       /* PLAT_BTN_* pressed this frame */
    unsigned pad_held;
    int lx, ly, rx, ry;         /* the sticks, 0..255 */
    int stick_rows;             /* the rows the right stick scrolls this frame (the menus' rule), + down */
    const unsigned short *keys; /* the queue's codes (DIK | UIKEY_*) */
    int key_n;
    int typing;                 /* a text box has the keyboard (the queue is its own) */
    int touch, tx, ty;          /* a finger on the front screen (the Vita), its pixel */
} ThemeInput;

/* The theme of this run (~Menu Theme, rfpc.ini's MenuTheme or ~Menu Theme Name), read at the start after the menus. */
void theme_start(const char *game_root, const ThemeHost *host, void (*log)(const char *line));
/* 1 while a theme draws the menus. */
int theme_active(void);
/* The frame's input, handed to the theme (on_input); what it leaves, the defaults: Enter, Escape, the pad as the game's
   menus read it (docs/MODDING_THEMES.md, "The theme's life"). */
void theme_input(const ThemeInput *in);
/* The frame of the menus or the monitor drawn by the theme (on_frame), between glview_begin and the swap: 0 when no
   theme draws (stopped now: the game's menus draw this frame). */
int theme_draw(void);
/* The run ends: the theme's state closed. */
void theme_shutdown(void);
/* Test words of autotest.txt (main.c): "themetest" visits every page in the theme, takes its picture and checks its
   widgets; "themefail=loop|error|memory" makes the theme fail that way. */
void theme_test_words(const char *autotest_text);
void theme_test_frame(void);
/* 1 while "themetest" runs (the menus held, no track loaded). */
int theme_testing(void);
/* "themesizes=WxH,...": the theme's frame at each size drawn into a target before the frame (theme_offscreen, main.c before
   glview_begin), shown and read back tile by tile, written as a TGA (docs/MODDING_THEMES.md, "Testing a theme"). */
void theme_offscreen(void);
int theme_capturing(void);
/* A driving frame (main.c): the player's lap sampled for game.trace while a theme runs (on_frame does not run in the car);
   nothing without a theme. */
void theme_trace_frame(void);
/* A driving frame for the test words (themeflow's steps in the car). */
void theme_drive_frame(void);
/* One line for log.txt: the theme's state, its memory and its time per frame. */
void theme_report(char *out, size_t cap);
