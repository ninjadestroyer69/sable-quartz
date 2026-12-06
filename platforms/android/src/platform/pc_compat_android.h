/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include <stddef.h>
/* minimal declarations shared with reused gfx_pc.c */
const char *pc_setting(const char *key, const char *def);
int pc_setting_int(const char *key, int def);
int pc_setting_given(const char *key);
int pc_test_run(void);
int pc_dedicated(void);
const char *pc_exe_dir(void);
void pc_log(const char *fmt, ...);
void pc_log_attach(void (*fn)(const char *line));
void pc_fatal(const char *title, const char *text);
void pc_on_exit(void (*fn)(void));
struct SDL_Window;
struct SDL_Window *pc_window_open(void);
struct SDL_Window *pc_window(void);
int pc_window_windowed(void);
int pc_window_exclusive(void);
int pc_quit_requested(void);
void pc_surface_default(int *w, int *h);
void pc_gfx_test_lost(int surface);
