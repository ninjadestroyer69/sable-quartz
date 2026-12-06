/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The kiosk of Config.ini's [AUTOLAUNCH] (kiosk.h; spec_petits_systemes 9). Own code after the behaviour read in the exe. */
#include "kiosk.h"

#include "common.h"
#include "fsutil.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static struct {
    int mode, vcr_cycle;
    float launch_time;
    char vcr_file[PATH_CAP];
    char ip[64];
    float idle;
    int launched, seen;
} g_k;

/* The six names of Mode= (off_742E00): the first is no mode. */
static const char *const k_modes[6] = {"None", "QuickRace", "Replay", "MultiServer", "MultiClient", "Movie"};

static void trim(char *s) {
    size_t n = strlen(s), i = 0;
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '"')) s[--n] = 0;
    while (s[i] == ' ' || s[i] == '\t' || s[i] == '"') i++;
    if (i) memmove(s, s + i, strlen(s + i) + 1);
}

void kiosk_read(const char *root) {
    char path[PATH_CAP];
    uint8_t *data = 0;
    size_t size = 0;
    const char *p;
    int in = 0;
    memset(&g_k, 0, sizeof(g_k));
    if (!root || !find_ci(root, "Config.ini", path, sizeof(path)) || !read_file(path, &data, &size) || !data) {
        free(data);
        return;
    }
    data = xrealloc(data, size + 1);
    data[size] = 0;
    for (p = (const char *)data; p && *p;) {
        const char *e = strchr(p, '\n');
        char line[PATH_CAP + 32], key[32], *eq, *c;
        size_t n = e ? (size_t)(e - p) : strlen(p);
        if (n >= sizeof(line)) n = sizeof(line) - 1;
        memcpy(line, p, n);
        line[n] = 0;
        p = e ? e + 1 : 0;
        c = strstr(line, "//");
        if (c) *c = 0;
        trim(line);
        if (line[0] == '[') {
            /* The section's lines run to the next section (sub_60AE60 returns 1 at a section). */
            in = strstr(line, "[AUTOLAUNCH]") != 0;
            continue;
        }
        if (!in || !(eq = strchr(line, '='))) continue;
        *eq = 0;
        str_copy(key, sizeof(key), line);
        trim(key);
        trim(eq + 1);
        if (strcasecmp(key, "Mode") == 0) {
            int m;
            g_k.mode = 0;
            for (m = 0; m < 6; m++) {
                if (strcasecmp(eq + 1, k_modes[m]) == 0) g_k.mode = m;
            }
        } else if (strcasecmp(key, "LaunchTime") == 0) {
            g_k.launch_time = (float)atoi(eq + 1);
        } else if (strcasecmp(key, "VCRCycle") == 0) {
            g_k.vcr_cycle = atoi(eq + 1) != 0;
        } else if (strcasecmp(key, "VCRFile") == 0) {
            str_copy(g_k.vcr_file, sizeof(g_k.vcr_file), eq + 1);
        } else if (strcasecmp(key, "IPAddress") == 0) {
            str_copy(g_k.ip, sizeof(g_k.ip), eq + 1);
        }
    }
    free(data);
}

int kiosk_mode(void) {
    return g_k.mode;
}

float kiosk_launch_time(void) {
    return g_k.launch_time;
}

const char *kiosk_vcr_file(void) {
    return g_k.vcr_file;
}

int kiosk_vcr_cycle(void) {
    return g_k.vcr_cycle;
}

int kiosk_idle(int at_main, int unchanged, float dt) {
    if (!g_k.mode) return 0;
    if (!at_main) {
        g_k.idle = 0;
        return 0;
    }
    if (dt > 0.5f) dt = 0.5f;
    if (dt < 0) dt = 0;
    g_k.idle = unchanged ? g_k.idle + dt : 0;
    if (g_k.launch_time <= g_k.idle) {
        g_k.idle = 0;
        return 1;
    }
    return 0;
}

void kiosk_idle_reset(void) {
    g_k.idle = 0;
}

float kiosk_idle_time(void) {
    return g_k.idle;
}

void kiosk_set_launched(int on) {
    g_k.launched = on != 0;
    g_k.seen = 0;
}

int kiosk_launched(void) {
    return g_k.launched;
}

int kiosk_first_frame(void) {
    if (!g_k.launched || g_k.seen) return 0;
    g_k.seen = 1;
    return 1;
}

void kiosk_note(char *out, size_t cap) {
    snprintf(out, cap, "kiosk: [AUTOLAUNCH] Mode %d (%s), LaunchTime %.0f s, VCRCycle %d, VCRFile \"%s\", idle %.2f s, launched %d",
             g_k.mode, k_modes[g_k.mode >= 0 && g_k.mode < 6 ? g_k.mode : 0], (double)g_k.launch_time, g_k.vcr_cycle, g_k.vcr_file,
             (double)g_k.idle, g_k.launched);
}
