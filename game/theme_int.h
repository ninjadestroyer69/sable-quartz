/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* What theme.c and theme_api.c share (not for other files): the running theme, its Lua state and the host. */
#include "theme.h"

#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"

#include <stdint.h>

#define THEME_API_VERSION 1
#define THEME_NAME 64

/* theme.ini's CarView: its lines joined, 2047 characters at most (a theme beyond is refused). */
#define THEME_CARVIEW 2048

typedef struct ThemeState {
    int active;
    char name[THEME_NAME];       /* its folder's name */
    char dir[512];               /* its folder */
    char title[96];              /* theme.ini's Name */
    char car_pages[THEME_CARVIEW];  /* theme.ini's CarView lines: the pages that show the 3D car, ',' between */
    lua_State *L;
    const ThemeHost *host;
    void (*log)(const char *line);
    /* The limits: memory (bytes), time per call (microseconds). */
    size_t mem_used, mem_peak, mem_limit;
    uint64_t call_start, call_limit;
    int call_depth, timed_out;
    /* The screen. */
    int sw, sh;
    /* The frame: its number, its clock, what the game shows. */
    unsigned frame;
    uint64_t last_us;
    float dt;
    char screen_kind[16];
    char page_name[96];
    char lang_file[64];
    /* The cost: time in the theme's calls this frame and in all, frames drawn. */
    uint64_t frame_us, total_us, worst_us;
    unsigned frames;
    int cursor_hidden;
    /* Its own texts (lang/<language>.txt): the file's text, key = value lines. */
    char *texts;
    char texts_file[64];
} ThemeState;

extern ThemeState g_theme;

/* theme.c */
/* A Lua call within the limits: 1 when it returned, 0 when the theme failed (then stopped). */
int theme_call(int nargs, int nresults, const char *what);
/* The theme stops: the reason in log.txt and on the screen, the game's menus back. */
void theme_fail(const char *why);
void theme_logf(const char *fmt, ...);
/* 1 when the run is a test (its autotest.txt read): sys.shot writes pictures then only. */
int theme_test_on(void);
/* A file of the theme's folder (a relative path without "..", no drive, no root): its full path, 0 when refused. */
int theme_path(const char *rel, char *out, size_t cap);

/* theme_api.c */
void theme_api_open(lua_State *L);
void theme_api_close(void);
/* Before a frame's calls: the model of the page made again when asked (its widgets read anew). */
void theme_api_frame(void);
/* The screen's numbers for on_resize and sys.screen(): pushes the table. */
void theme_api_push_screen(lua_State *L);
/* The theme's texts read again for the dictionary's language. */
void theme_api_language(void);
/* Test helpers: the regions the theme declared this frame for a widget (ui.region), the model's widgets. */
int theme_api_region_of(const Gizmo *g, float *x, float *y, float *w, float *h);
int theme_api_free_point(const Gizmo *g, float *x, float *y, float *w, float *h);
int theme_api_model_count(void);
/* Every text of the pages' model passes here (theme_api.c): translate 1 through the game's dictionary, 0 a text the page
   shows as it is. */
const char *theme_text_tr(const char *text, int translate);
/* The region a theme named (ui.region("go", ...)) in the last frame drawn. */
int theme_api_region_tag(const char *tag, float *x, float *y, float *w, float *h);
const Gizmo *theme_api_model_gizmo(int i, int *type, int *state);
int theme_api_car_drawn(void);
/* What the theme leaves of the input (theme_input): the list under the pointer (its region of the last frame drawn)
   scrolled by rows (its place in the theme's rows, ui.first) or its selection moved by the pad (apps_list_move); the
   spinner or slider under it stepped (fresh: a press of its own, not a held button's repeat). 1 when one was there. */
int theme_api_scroll_at(float x, float y, int rows);
int theme_api_move_at(float x, float y, int delta);
int theme_api_adjust_at(float x, float y, int dir, int fresh);
/* Tests: a list's first row shown in the theme's rows (ui.first, 0-based), -1 when the theme keeps no place for it. */
int theme_api_list_first(const Gizmo *g);
/* The UTF-8 text of a code page 850 one (the game's dictionary, its files) and back. */
void cp850_to_utf8(const char *in, char *out, size_t cap);
void utf8_to_cp850(const char *in, char *out, size_t cap);
