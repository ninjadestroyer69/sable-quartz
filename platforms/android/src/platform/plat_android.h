/* internal helpers shared by android platform units */
#pragma once
#include "plat.h"
#include <SDL3/SDL.h>
#include <stddef.h>
#include <stdint.h>
#include <stdarg.h>

void android_log(const char *fmt, ...);
void android_log_line(const char *line);
/* the last GL/platform operation, written by the crash handler */
extern char g_last_op[256];
const char *android_game_root(void);
const char *android_run_root(void);
const char *android_port_dir(void);
void android_paths_init(void);
void android_fs_init(void);

SDL_Window *android_window(void);
void android_input_init(void);
void android_input_pump(void);
void android_audio_shutdown(void);
void android_request_close(void);
