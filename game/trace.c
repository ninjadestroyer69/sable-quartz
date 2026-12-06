/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "trace.h"

#include "common.h"
#include "fsutil.h"
#include "plat.h"
#include "rfm.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The game's trace (trace.h; spec_finitions_pc 2.2): a level, the time of the last line or below 0 without "+logtime",
   trace.txt and tracedyn.txt in the log folder. Written from the main thread only, as the game's. */
static struct {
    int level;
    float time;
    FILE *file, *dyn;
    char dir[PATH_CAP];
} g_tr = {0, -1.0f, 0, 0, ""};

static double tick_seconds(void) {
    return (double)plat_tick_ms() * 0.001;
}

/* <LogDir> of Config.ini (UserData\Log\ by default) under the port's own folder for the game's, made if missing. */
static void log_dir(const char *root) {
    char rel[160], *c;
    const char *base = plat_own_root(root);
    size_t n;
    rfm_config_value(root, "LogDir", "UserData\\Log\\", rel, sizeof(rel));
    for (c = rel; *c; c++) {
        if (*c == '\\') *c = '/';
    }
    while (rel[0] == '/') memmove(rel, rel + 1, strlen(rel));
    n = strlen(rel);
    if (n && rel[n - 1] == '/') rel[n - 1] = 0;
    if (!rel[0] || !resolve_from(base, rel, g_tr.dir, sizeof(g_tr.dir))) snprintf(g_tr.dir, sizeof(g_tr.dir), "%s/%s", base, rel);
    make_dirs(g_tr.dir);
}

void trace_init(const char *game_root, const char *command_line) {
    const char *w;
    if (!command_line) command_line = "";
    /* "trace=N" anywhere in the line (sub_5BD5A0), then "+logtime": the time of each line from now on. */
    w = strstr(command_line, "trace=");
    if (w) g_tr.level = atoi(w + 6);
    if (strstr(command_line, "+logtime")) g_tr.time = (float)tick_seconds();
    if (g_tr.level <= 0) return;
    log_dir(game_root);
    {
        char path[PATH_CAP + 16];
        snprintf(path, sizeof(path), "%s/trace.txt", g_tr.dir);
        g_tr.file = fopen(path, "w");
    }
    /* No file: no trace (the level back to 0, as sub_5BD410). */
    if (!g_tr.file) {
        g_tr.level = 0;
        return;
    }
    fprintf(g_tr.file, "\nTRACE LEVEL = %d", g_tr.level);
    fflush(g_tr.file);
}

int trace_level(void) {
    return g_tr.level;
}

void trace_at(int level, const char *file, int line, const char *fmt, ...) {
    const char *name = file, *c;
    va_list ap;
    if (!g_tr.file || g_tr.level < level) return;
    for (c = file; *c; c++) {
        if (*c == '/' || *c == '\\') name = c + 1;
    }
    if (g_tr.time < 0.0f) {
        fprintf(g_tr.file, "\n%-12.12s%5d: ", name, line);
    } else {
        g_tr.time = (float)tick_seconds();
        fprintf(g_tr.file, "\n%7.1fs: %-12.12s%5d: ", (double)g_tr.time, name, line);
    }
    va_start(ap, fmt);
    vfprintf(g_tr.file, fmt, ap);
    va_end(ap);
    fflush(g_tr.file);
}

void trace_frame(void) {
    if (g_tr.level < 3) {
        if (g_tr.dyn) fclose(g_tr.dyn);
        g_tr.dyn = 0;
        return;
    }
    if (g_tr.dyn && ftell(g_tr.dyn) >= 15000) {
        fclose(g_tr.dyn);
        g_tr.dyn = 0;
    }
    if (!g_tr.dyn) {
        char path[PATH_CAP + 16];
        snprintf(path, sizeof(path), "%s/tracedyn.txt", g_tr.dir);
        g_tr.dyn = fopen(path, "w");
    }
}

void trace_stage(char c) {
    if (g_tr.level < 3 || !g_tr.dyn) return;
    fputc(c, g_tr.dyn);
    fflush(g_tr.dyn);
}
