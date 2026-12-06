/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "net.h"

#include "ai.h"
#include "apps.h"
#include "build_id.h"
#include "common.h"
#include "dedicated.h"
#include "fsutil.h"
#include "garage.h"
#include "lang.h"
#include "netauth.h"
#include "netcar.h"
#include "netcheat.h"
#include "netaddr.h"
#include "netdht.h"
#include "netdl.h"
#include "netfind.h"
#include "netflow.h"
#include "netgate.h"
#include "nethash.h"
#include "netrel.h"
#include "netreplay.h"
#include "netsvm.h"
#include "objects.h"
#include "particles.h"
#include "physics.h"
#include "plat.h"
#include "port.h"
#include "porttext.h"
#include "profile.h"
#include "race.h"
#include "replay.h"
#include "results.h"
#include "rfm.h"
#include "settings.h"
#include "track.h"
#include "water.h"
#include "weather.h"
#include "weather_fx.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

/* The multiplayer's session (net.h; docs/MULTIPLAYER.md step 2, PORTING "Multiplayer (step 2)"; the game's rule:
   spec_multijoueur). Everything here runs on the main thread between the frames' steps, but for the two functions the
   steps call (remote_pose, net_take_cross, through ai.c) and net_cross (race.c's crossings, from the steps): those
   read what net_frame left and queue what it will send, never a socket. */

#ifndef RFV_NET_ID
#define RFV_NET_ID "unknown"
#endif

#define LIST_MAX 64
#define CHAT_LINES 32
#define XQ 16

/* ---- the log ---- */

static NetLogFn g_log;

void net_set_log(NetLogFn fn) {
    g_log = fn;
}

static void say(const char *fmt, ...) {
    char line[512];
    va_list ap;
    if (!g_log) return;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    g_log(line);
}

static double now_s(void) {
    return (double)thread_now_us() * 1.0e-6;
}

/* ---- Multiplayer.ini (spec_multijoueur 2): the keys the port reads, the game's defaults and bounds ---- */

typedef struct Opt {
    const char *key;
    float def, lo, hi, v;
} Opt;

/* (Net Connection Type and Upstream / Downstream Rated KBPS are not read: the modern network measures the line, ~MP Net
   Rate, the author's choice of 4 December 2026) */
static Opt g_opt[] = {
    {"Net Join Timeout", 150, 10, 1200, 0},
    {"Query Port Start", 34297, 1025, 65535, 0},
    {"Port Start", 34397, 1025, 65535, 0},
    {"Allow Chat In Car", 1, 0, 1, 0},
    {"Leave/Join Messages", 3, 0, 3, 0},
    {"Extrapolation Time", 2.0f, 0, 3.4028235e38f, 0},
    {"Position Spring", 16, 8, 512, 0},
    {"Orientation Spring", 28, 14, 512, 0},
    {"Damping Multiplier", 1, 0.25f, 4, 0},
    {"Path Prediction", 1, 0, 1, 0},
    {"Remote Vehicle Collision", 200, 0, 3.4028235e38f, 0},
    {"Spectator Mode", 0, 0, 1, 0},
    {"Collision Fade Thresh", 0.7f, 0, 65, 0},
    {"Closed MP Qualify Sessions", 0, 0, 1, 0},
    {"Spectators When Closed", 0, 0, 1, 0},
    {"Report Mismatches", 3, 0, 3, 0},
    {"Mismatch Response", 1, 0, 3, 0},
    {"Forced Driving View", 0, 0, 4, 0},
    {"Must Be Stopped", 1, 0, 1, 0},
    {"Allow AI Toggle", 0, 0, 1, 0},
    {"Allow Spectators", 1, 0, 1, 0},
    {"Allow Passengers", 1, 0, 1, 0},
    {"Allow Hotswaps", 0, 0, 1, 0},
    {"Allow Spectator Chat", 1, 0, 1, 0},
    {"Allow Passenger Chat", 1, 0, 1, 0},
    {"Driver Swap Setups", 1, 0, 1, 0},
    {"Max MP Players", 16, 2, 104, 0},
    {"Max Data Per Client", 9999, 10, 9999, 0},
    {"Unique Vehicle Check", 0, 0, 1, 0},
    {"Server Session End Timeout", 300, 0, 3.4028235e38f, 0},
    {"Enable Autodownloads", 0, 0, 1, 0},
    {"Request Autodownloads", 0, 0, 1, 0},
    {"Minimum AI", 0, 0, 32, 0},
    {"Maximum AI", 32, 0, 32, 0},
    /* a server's session lengths (spec_seances 3.1; 0 the GDB's; race.h RaceWeekend's mp_minutes) */
    {"Practice 1 Time", 20, 0, 165, 0},
    {"Qualifying Time", 10, 0, 165, 0},
    {"Qualifying Laps", 255, 0, 255, 0},
    {"Warmup Time", 5, 0, 165, 0},
    /* the dedicated server's and its votes' (step 5; spec_multijoueur 5.2.1, 7.1, 8.6: rFactor.exe registers them in
       Multiplayer.ini, which the game reads and writes whole; the dedicated program, dedicated.exe, reads them) */
    {"Dedicated Target Rate", 250, 32, 1024, 0},
    {"Pause While Zero Players", 1, 0, 1, 0},
    {"Delay Between Sessions", 30, 5, 900000, 0},
    {"Delay After Race", 90, 0, 900000, 0},
    {"Allow Hotlap Completion", 16, 1, 63, 0},
    {"Vote Percentage Add AI", 50, 0, 100, 0},
    {"Vote Percentage Next Session", 60, 0, 100, 0},
    {"Vote Percentage Other", 70, 0, 100, 0},
    {"Vote Min Voters", 2, 1, 104, 0},
    {"Vote Max Race Restarts", 1, 0, 2147483647.0f, 0},
    {"Admin Functionality", 1, 0, 3, 0},
    {"Allow Any Event", 1, 0, 2, 0},
    {"Gamelist AutoRefresh (LAN)", 1, 0, 1, 0},
    {"Multiplayer Enum Type", 1, 0, 1, 0},
    {"Concurrent Server Updates", 400, 1, 1000, 0},
    {"Game List Sort Method", 1, 0, 4, 0},
    {"Display Laggy Labels", 0, 0, 1, 0},
    {"Show Seating", 0, 0, 1, 0},
    {"Delay Vehicle Graphics", 1, 0, 1, 0},
    {"Temporary Vehicle Graphics", 10, 0, 104, 0},
    {"Allowed Traction Control", 3, 0, 3, 0},
    {"Allowed Antilock Brakes", 2, 0, 2, 0},
    {"Allowed Stability Control", 2, 0, 2, 0},
    {"Allowed Auto Shift", 3, 0, 3, 0},
    {"Allowed Auto Clutch", 1, 0, 1, 0},
    {"Allowed Invulnerability", 0, 0, 1, 0},
    {"Allowed Opposite Lock", 1, 0, 1, 0},
    {"Allowed Steering Help", 2, 0, 3, 0},
    {"Allowed Brake Help", 2, 0, 2, 0},
    {"Allowed Spin Recovery", 1, 0, 1, 0},
    {"Allowed Auto Pit", 1, 0, 1, 0},
    {"Allowed Auto Lift", 1, 0, 1, 0},
    {"Allowed Auto Blip", 1, 0, 1, 0},
};
#define OPTS ((int)(sizeof(g_opt) / sizeof(g_opt[0])))
/* The thirteen aids in the server information's order and the player file's keys they cap (spec_multijoueur 8.7). */
static const char *const k_aid_plr[NET_AIDS] = {"Throttle Control", "Antilock Brakes", "Stability Control", "Shift Mode", "Auto Clutch",
                                                "Invulnerability", "Opposite Lock", "Steering Help", "Brake Help", "Spin Recovery",
                                                "Autopit", "Auto Lift", "Auto Blip"};
static const char *const k_aid_key[NET_AIDS] = {"Allowed Traction Control", "Allowed Antilock Brakes", "Allowed Stability Control",
                                                "Allowed Auto Shift", "Allowed Auto Clutch", "Allowed Invulnerability", "Allowed Opposite Lock",
                                                "Allowed Steering Help", "Allowed Brake Help", "Allowed Spin Recovery", "Allowed Auto Pit",
                                                "Allowed Auto Lift", "Allowed Auto Blip"};

/* The server's current rules in its information (spec_multijoueur 9.3: the start, the flag rules, the multipliers, the
   failures, the time scale and start, the fixed upgrades...), in this order; a client takes them for the session as its
   current values (the game's CURNT copy, spec_reglages E.1) and its own come back when it leaves (keep_restore). */
static const char *const k_rule_key[NET_RULES] = {
    "Formation Lap", "Force Formation", "Flag Rules", "Grid Walkthrough", "Reconnaissance", "Recon Pit Open", "Recon Pit Closed",
    "Recon Timer", "BlueFlags", "ParcFerme", "Damage Multiplier", "Fuel Consumption Multiplier", "Tire Wear Multiplier",
    "Failure Rate", "RaceTimeScale", "RaceStartingTime", "Safety Car Thresh", "Safety Car Collidable", "CrashRecovery",
    "Speed Compensation", "TimeScaledWeather", "PrivateQualifying", "FreeSettings", "Fixed Upgrades"};
#define KEPT_MAX 48
static struct {
    char key[48];
    float old;
} g_kept[KEPT_MAX];
static int g_kept_n;

/* A value of the player file for the session, its own (or none) kept for its return. */
static void keep_set(const char *key, float v) {
    int k;
    for (k = 0; k < g_kept_n && strcmp(g_kept[k].key, key) != 0; k++) {
    }
    if (k == g_kept_n) {
        if (g_kept_n >= KEPT_MAX) return;
        str_copy(g_kept[k].key, sizeof(g_kept[k].key), key);
        g_kept[k].old = settings_raw(key);
        g_kept_n++;
    }
    settings_test_value(key, v);
}

static void keep_restore(void) {
    int k;
    for (k = 0; k < g_kept_n; k++) settings_test_value(g_kept[k].key, g_kept[k].old);
    g_kept_n = 0;
}

static char g_game_name[NET_GAME_MAX + 1], g_join_password[64], g_admin_password[64], g_motd[96], g_super_password[64];
static char g_profile_dir[PATH_CAP];

static Opt *opt_find(const char *key) {
    int i;
    for (i = 0; i < OPTS; i++) {
        if (strcasecmp(g_opt[i].key, key) == 0) return &g_opt[i];
    }
    return 0;
}

static int g_opts_loaded;

float net_option(const char *key, float fallback) {
    const Opt *o = opt_find(key);
    return o ? (g_opts_loaded ? o->v : o->def) : fallback;
}

static void opt_set(const char *key, float v) {
    Opt *o = opt_find(key);
    if (!o) return;
    if (v < o->lo) v = o->lo;
    if (v > o->hi) v = o->hi;
    o->v = v;
}

/* A key="value" line's value, quotes removed. */
static int ini_value(const char *line, const char *key, char *out, size_t cap) {
    size_t kl = strlen(key), n = 0;
    const char *p = line;
    while (*p == ' ' || *p == '\t') p++;
    if (strncasecmp(p, key, kl) != 0) return 0;
    p += kl;
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '=') return 0;
    p++;
    while (*p == ' ' || *p == '\t') p++;
    if (*p == '"') {
        p++;
        while (*p && *p != '"' && n + 1 < cap) out[n++] = *p++;
    } else {
        while (*p && *p != '/' && *p != '\r' && *p != '\n' && n + 1 < cap) out[n++] = *p++;
        while (n > 0 && (out[n - 1] == ' ' || out[n - 1] == '\t')) n--;
    }
    out[n] = 0;
    return 1;
}

static int g_test_port, g_test_aitoggle;
static float own_hz(void);

static int g_role; /* (defined below with the session's state) */

static int g_room_max; /* a program's room in place of Max MP Players (net_room_set: the dedicated server's circuit list's
                          [SETTINGS] MaxClients=), kept across the loads of Multiplayer.ini; 0 none */

void net_options_load(const char *profile_dir) {
    static const char *const k_declared[3] = {"Net Connection Type", "Upstream Rated KBPS", "Downstream Rated KBPS"};
    char path[PATH_CAP], *text = 0, val[128], declared[160] = "";
    int fd, n = 0, i;
    for (i = 0; i < OPTS; i++) g_opt[i].v = g_opt[i].def;
    g_opts_loaded = 1;
    str_copy(g_game_name, sizeof(g_game_name), "Open-rFactor");
    g_join_password[0] = g_admin_password[0] = g_motd[0] = g_super_password[0] = 0;
    str_copy(g_profile_dir, sizeof(g_profile_dir), profile_dir ? profile_dir : "");
    if (profile_dir && profile_dir[0]) {
        snprintf(path, sizeof(path), "%s/Multiplayer.ini", profile_dir);
        fd = plat_open(path, PLAT_O_READ);
        if (fd >= 0) {
            text = xmalloc(65537);
            n = plat_read(fd, text, 65536);
            plat_close(fd);
            if (n < 0) n = 0;
            text[n] = 0;
        }
    }
    if (text) {
        char *line = text;
        while (*line) {
            char *e = strchr(line, '\n');
            if (e) *e = 0;
            for (i = 0; i < OPTS; i++) {
                if (ini_value(line, g_opt[i].key, val, sizeof(val))) opt_set(g_opt[i].key, (float)atof(val));
            }
            /* the declared connection: said, not read (~MP Net Rate) */
            for (i = 0; i < 3; i++) {
                if (ini_value(line, k_declared[i], val, sizeof(val)) && strlen(declared) + strlen(k_declared[i]) + strlen(val) + 6 < sizeof(declared))
                    snprintf(declared + strlen(declared), sizeof(declared) - strlen(declared), "%s%s %s", declared[0] ? ", " : "", k_declared[i], val);
            }
            if (ini_value(line, "Default Game Name", val, sizeof(val)) && val[0]) str_copy(g_game_name, sizeof(g_game_name), val);
            if (ini_value(line, "Join Password", val, sizeof(val))) str_copy(g_join_password, sizeof(g_join_password), val);
            if (ini_value(line, "Admin Password", val, sizeof(val))) str_copy(g_admin_password, sizeof(g_admin_password), val);
            if (ini_value(line, "SuperAdminPassword", val, sizeof(val))) str_copy(g_super_password, sizeof(g_super_password), val);
            if (ini_value(line, "MOTD", val, sizeof(val))) str_copy(g_motd, sizeof(g_motd), val);
            if (!e) break;
            line = e + 1;
        }
        free(text);
    }
    if (g_test_port > 0) {
        opt_set("Port Start", (float)g_test_port);
        opt_set("Query Port Start", (float)(g_test_port - 100));
    }
    if (g_test_aitoggle) opt_set("Allow AI Toggle", 1);
    /* a program's room (net_room_set: the dedicated server's circuit list's MaxClients=) in place of Max MP Players */
    if (g_room_max > 0) opt_set("Max MP Players", (float)g_room_max);
    /* A running server keeps its password's key only (netauth.h). */
    if (g_role == NET_ROLE_HOST) netauth_wipe(g_join_password, sizeof(g_join_password));
    say("net: Multiplayer.ini %s: the modern network at %.0f Hz (~MP Net Rate; the declared connection ignored%s%s), ports %g / %g, "
        "springs %g / %g x%g, extrapolation %g s, fade %g s, max players %g",
        text ? "read" : "not found (the game's defaults)", (double)own_hz(), declared[0] ? ": " : "", declared,
        net_option("Port Start", 0), net_option("Query Port Start", 0),
        net_option("Position Spring", 0), net_option("Orientation Spring", 0), net_option("Damping Multiplier", 0),
        net_option("Extrapolation Time", 0), net_option("Collision Fade Thresh", 0), net_option("Max MP Players", 0));
}

/* A key of Multiplayer.ini changed by the rules page (settings.c's second file): bounded as the game registers it, and
   written in the profile's file at once (the game writes the whole file with the profile, sub_45C600 -> sub_447EE0:
   every key on its line, its comment after it). The file's own lines are kept: the key's line has its value replaced
   between its quotes, its comment kept; a key the file lacks is added at the end of "[ Multiplayer Server Options ]"
   (the file made with its two section lines when there is none). Its line ends are the file's. */
static void ini_set_value(const char *key, const char *num, int secret) {
    char path[PATH_CAP], *text = 0, *out, *line, *sec = 0;
    int fd, n = 0, found = 0, crlf = 0;
    size_t kl = strlen(key), at = 0, cap;
    if (!g_profile_dir[0]) return;
    snprintf(path, sizeof(path), "%s/Multiplayer.ini", g_profile_dir);
    fd = plat_open(path, PLAT_O_READ);
    text = xmalloc(65537);
    if (fd >= 0) {
        n = plat_read(fd, text, 65536);
        plat_close(fd);
        if (n < 0) n = 0;
    }
    text[n] = 0;
    crlf = strstr(text, "\r\n") != 0 || n == 0;
    cap = (size_t)n + kl + strlen(num) + 256;
    out = xmalloc(cap);
    if (n == 0) at += (size_t)snprintf(out, cap, "[MULTIPLAYER]\r\n[ Multiplayer Server Options ]\r\n");
    for (line = text; line && *line;) {
        char *e = strchr(line, '\n'), *p = line;
        size_t len = e ? (size_t)(e - line + 1) : strlen(line);
        while (*p == ' ' || *p == '\t') p++;
        if (!found && strncasecmp(p, key, kl) == 0) {
            const char *q = p + kl;
            while (*q == ' ' || *q == '\t') q++;
            if (*q == '=') {
                /* key="value" // comment: the value between the quotes replaced. */
                const char *v0 = strchr(q, '"'), *v1 = v0 ? strchr(v0 + 1, '"') : 0;
                if (v0 && v1 && v1 < line + len) {
                    memcpy(out + at, line, (size_t)(v0 + 1 - line));
                    at += (size_t)(v0 + 1 - line);
                    at += (size_t)snprintf(out + at, cap - at, "%s", num);
                    memcpy(out + at, v1, len - (size_t)(v1 - line));
                    at += len - (size_t)(v1 - line);
                } else {
                    at += (size_t)snprintf(out + at, cap - at, "%s=\"%s\"%s", key, num, crlf ? "\r\n" : "\n");
                }
                found = 1;
                line = e ? e + 1 : 0;
                continue;
            }
        }
        if (strncmp(p, "[ Multiplayer Server Options ]", 30) == 0) sec = out + at + len;
        memcpy(out + at, line, len);
        at += len;
        line = e ? e + 1 : 0;
    }
    if (!found) {
        /* At the end of the server section (before the next section line), or of the file. */
        char add[300];
        size_t al = (size_t)snprintf(add, sizeof(add), "%s=\"%s\"%s", key, num, crlf ? "\r\n" : "\n"), off;
        if (at > 0 && out[at - 1] != '\n') at += (size_t)snprintf(out + at, cap - at, "%s", crlf ? "\r\n" : "\n");
        off = at;
        if (sec) {
            char *q = sec;
            while (q < out + at && *q != '[') {
                char *e = memchr(q, '\n', (size_t)(out + at - q));
                if (!e) break;
                q = e + 1;
            }
            off = (size_t)(q - out);
        } else {
            at += (size_t)snprintf(out + at, cap - at, "[ Multiplayer Server Options ]%s", crlf ? "\r\n" : "\n");
            off = at;
        }
        memmove(out + off + al, out + off, at - off);
        memcpy(out + off, add, al);
        at += al;
    }
    if (!write_file(path, out, at)) say("net: %s could not be written", path);
    else if (secret) say("net: Multiplayer.ini: %s written", key);
    else say("net: Multiplayer.ini: %s=\"%s\" written", key, num);
    free(out);
    free(text);
}

static void ini_set_line(const char *key, float v) {
    char num[32];
    snprintf(num, sizeof(num), "%d", (int)v);
    ini_set_value(key, num, 0);
}

/* The creation page's three fields (spec_multijoueur 3.4: online game name, password, message of the day) are
   Multiplayer.ini's Default Game Name, Join Password and MOTD, as the game registers them (sub_447130): shown from the
   file when the page opens, written to it when the server opens. Quotes and control characters are left out (the
   file's value is between quotes). */
const char *net_server_text(int which) {
    return which == 0 ? g_game_name : which == 1 ? g_join_password : g_motd;
}

void net_server_texts_set(const char *name, const char *password, const char *motd) {
    const char *in[3] = {name, password, motd};
    static const char *const key[3] = {"Default Game Name", "Join Password", "MOTD"};
    char *dst[3] = {g_game_name, g_join_password, g_motd};
    size_t cap[3] = {sizeof(g_game_name), sizeof(g_join_password), sizeof(g_motd)};
    int k;
    for (k = 0; k < 3; k++) {
        char clean[128];
        size_t i, o = 0;
        if (!in[k]) continue;
        for (i = 0; in[k][i] && o + 1 < sizeof(clean) && o + 1 < cap[k]; i++) {
            unsigned char c = (unsigned char)in[k][i];
            if (c >= 32 && c != 127 && c != '"') clean[o++] = (char)c;
        }
        clean[o] = 0;
        if (k == 0 && !clean[0]) str_copy(clean, sizeof(clean), "Open-rFactor");
        if (strcmp(clean, dst[k]) == 0) continue;
        str_copy(dst[k], cap[k], clean);
        ini_set_value(key[k], clean, k == 1);
    }
}

void net_option_set(const char *key, float v) {
    Opt *o = opt_find(key);
    if (!o) return;
    opt_set(key, v);
    ini_set_line(o->key, o->v);
}

/* The downloads (netdl.h; docs/MULTIPLAYER.md, step 3): the game's server serves its files with Enable Autodownloads
   and its client asks for them with Request Autodownloads, both 0 by default and both needed (spec_multijoueur 14);
   the port choice ~Mod Downloads (1 by default) turns both on whatever the file says. The box still asks the player at
   each join. */
int net_downloads_served(void) {
    return port_on(PORT_MOD_DOWNLOADS) || net_option("Enable Autodownloads", 0) > 0.5f;
}

static int downloads_asked(void) {
    return port_on(PORT_MOD_DOWNLOADS) || net_option("Request Autodownloads", 0) > 0.5f;
}

/* ---- the rates: the modern network (~MP Net Rate; docs/MULTIPLAYER.md, "The modern network") ----

   The author's choice of 4 December 2026: one modern network, no declared connection and no mode of the game's. The
   game's rule stays in spec_multijoueur 10 for the record: a client's car at 4 to 35 Hz from its declared upload and its
   server's (10.2), the relay at an interval by the client's class and each other car at 6 to 32 Hz from its declared
   download (10.4), within a budget made of the declared rates (10.3); nothing measured, the 64 / 64 kbit/s of the
   game's default held every remote car to 10 states a second. The port sends at the lower of this machine's rate and the
   other end's, each stream at what its line carries (netflow.h, NetFlowRate: its own measures of the connection's
   datagrams), never under the game's slowest; when the bytes run short, the game's order (10.4). */

#define HZ_CLIENT_LEAST 4.0f /* the game's slowest client car (10.2) */
#define HZ_RELAY_LEAST 6.0f  /* the game's slowest relayed car (10.4) */
#define RATE_ROOM 1.25f      /* the bytes a stream may use over its cars' own: the effects and the session's messages
                                beside them (the relay's carry, 10.4: a quarter of a second's budget) */
/* The session's other regular messages, quicker with the modern network for what the clients show (none is a rule of
   the race): the clock's questions (the game's each second, 11.1: 4 a second, the remote cars on a clock that has
   more answers to choose the shortest round trip from), the standings at a change (0.5 s at most before: 0.1 s), the
   local yellows while they move (0.25 s at most before: 0.1 s). The cars' effects go with each relay, the weather (it
   changes over minutes) and the backup's state (no display) keep their pace. */
#define CLOCK_ASK_GAP 0.25
#define STANDINGS_GAP 0.1
#define YELLOWS_GAP 0.1

static float own_hz(void) {
    float v = port_value(PORT_MP_NET_RATE);
    return v < NET_HZ_MIN ? (float)NET_HZ_MIN : v > NET_HZ_MAX ? (float)NET_HZ_MAX : v;
}

/* The rate of a stream to or from a machine of rate other (Hz, 0 not known): the lower of the two. */
static float hz_with(unsigned other) {
    float o = own_hz();
    return other >= NET_HZ_MIN && (float)other < o ? (float)other : o;
}

/* A stream's round trip since the last frame for its rate: the least of the reliable layer's (its datagrams'
   acknowledgements, which wait for the other end's next datagram) and the clock's question and answer (answered at once,
   4 a second), the latter taken. */
static float rate_rtt(float rel, float *clk) {
    float s = *clk > 0 && (rel <= 0 || *clk < rel) ? *clk : rel;
    *clk = 0;
    return s;
}

/* The bytes of one relay of n cars, every one in full (the relay's own count, 10.4: 7 and its state each, a CARS
   message's header and count for each NET_CARS_MAX). */
static float relay_bytes(int n) {
    return n <= 0 ? 0.0f : (float)n * (7 + NET_CAR_BYTES) + (float)((n + NET_CARS_MAX - 1) / NET_CARS_MAX) * (NET_HEADER + 1);
}

/* The next send of a stream at the interval iv: the game's from now; with ~MP Smooth Cars on its due time (the last
   due + iv: a frame's lateness not lost each time, the stream's rate kept), from now when that is already past. */
static double due_next(double due, double iv, double now) {
    return port_on(PORT_MP_SMOOTH_CARS) && due + iv > now ? due + iv : now + iv;
}

/* The server's Max Data Per Client (kbit/s, the host's own bound of each client, 10.3) as usable bytes a second: a peer's
   rate (sub_5337D0). */
static float usable_peer(float kbps) {
    float b = kbps * 1024.0f / 8.0f;
    return b * (b < 5000 ? 0.70f : b < 10000 ? 0.75f : b < 500000 ? 0.80f : 0.85f);
}

/* ---- the state of the session ---- */

typedef struct Peer {
    int on;
    PlatAddr addr;
    uint8_t join_nonce[16]; /* the nonce of the join that made it (another one from its address: a new join) */
    uint32_t token;
    NetConn conn;
    int node;
    char name[NET_NAME_MAX + 1];
    uint8_t nation, platform, spectator;
    uint16_t uid, hz; /* hz: its rate (~MP Net Rate of its machine, its join's) */
    int slot;
    int unthrottled;
    int admin;        /* 0 none, 1 regular, 2 the super-administrator (/admin, spec_multijoueur 5.1) */
    int ready;        /* its ready message came (a car's driver, a spectator, or one without a slot in the race): it gets
                         the session's messages from then on */
    double joined, last_car, last_hello;
    double relay_t, relay_at; /* the next relay due, the last one made */
    uint32_t fx_next;         /* the next record of the effects' ring it has not been sent (protocol 15) */
    int fx_on;
    float carry;
    float credit[NET_SLOTS];
    /* The modern network: the relay's own rate to it (the bytes its line carries), its rate now (Hz), the relays and car
       states sent since the last line of the log */
    NetFlowRate rate;
    float rate_hz;
    unsigned relays_n, cars_n;
    float clk_rtt; /* the round trip of its last answer to the server's clock question, not yet given to rate (s, 0) */
    unsigned turn;    /* the relay's turn for one without a car: which cars come first in full (step 5) */
    unsigned cars_in;
    float ping, ping_best;  /* the clock's round trip to it (its answers to the server's questions), s */
    double ask_t;
    int ride;         /* a passenger's car: the slot it rides (spec_multijoueur 6.2), -1 none */
    char rveh[NET_VEH_MAX + 1]; /* the car its ready message named and its code (a spectator's own, for a hot swap) */
    uint8_t rcode[8];
    int closing;      /* booted: dropped once its BYE is acknowledged or 2 s passed */
    double close_at;
    /* Its setups (netsvm.h, spec_multijoueur 6.3): the one being received, when the last whole one came; the fixed setup
       last sent to it (its file: sent again only when another one is due, sub_526AE0) and the session it was looked
       for in. */
    NetSvmRx *svm;
    double svm_t;
    char fixed_sent[PATH_CAP];
    int fixed_serial;
    /* Step 5: the join's channel key (netauth.h: the server's half made again from the cookie at the JOIN, kept for the
       connection: the server's state sealed to its backup) and the join's cookie; its player key proved at the join
       (zeros none); a backup that failed (named, never keyed or deaf to the others) and until when it is not named again. */
    uint8_t chan[NETAUTH_KEY], cookie[16], pkey[32];
    double bk_bad_until;
    /* Its reconnection secret (16 random bytes, its slot's once it drives), the held car its join takes back (its slot
       + 1, 0 none) and the session clock it becomes its (0 not yet given). */
    uint8_t secret[16];
    int back;
    double back_at;
    /* Its sealed commands (NET_SEAL): the count of the last one taken (each next one above it) */
    uint32_t seal_n;
} Peer;

typedef struct Slot {
    int used, node, local, role, ai;
    int vslot;    /* the local vehicle slot that shows it (the server: the slot itself; a client: 1 + its field entry) */
    char name[NET_NAME_MAX + 1], veh[NET_VEH_MAX + 1], skin[NET_VEH_MAX + 1];
    uint8_t nation, upgrade[8];
    uint16_t uid;
    /* The latest state (the server's pool: its own cars sampled; a client's car received). */
    int has;
    double stamp;
    int8_t gear;
    uint8_t data[NET_CAR_BYTES];
    float pos[3], vel[3], prev_vel[3];
    double prev_t;
    /* this machine's car's pit stop last sent and when (protocol 15, stops_frame) */
    NetStop stop_sent;
    double stop_t;
    NetRemote rc;
    float latency;
    float ride;
    /* Crossings received, for the steps. */
    int xq_n;
    uint8_t xq_line[XQ];
    double xq_t[XQ];
    float xq_into[XQ];
    double gap_t; /* "mpgap": the last shown time written */
    int status;   /* the car's finish status as last sent or received (NET_EV_STATUS) */
    int hidden;   /* shown hidden at the last frame (a late car, spec_multijoueur 11.4): its changes logged */
    int wp_hint;  /* its waypoint on the AI path last found (Path Prediction) */
    /* Its pit and garage (spec_multijoueur 8.10): on the server the last sent in its vehicle record (-2 none sent), on a
       client the server's (gknown once received). */
    int gpit, gspot, gknown;
    /* Its penalty mass (/setmass, kg; the vehicle's +15812) and where this machine last put it (the AI index or -1 the
       machine's own car, and the session's serial: a new session's cars take it again). */
    int ballast, bal_ai, bal_serial;
    /* Its co-drivers (the passengers riding it, spec_multijoueur 6.2: the vehicle's drivers after its participant) and
       the driver changes it had (its hot swaps). */
    int co_n, swaps;
    char co_name[3][NET_NAME_MAX + 1];
    uint16_t co_uid[3];
    /* (the server: the co-driver its hot swap under way goes to, its SWAPAT's name: the setup's parts follow him) */
    char swap_to[NET_NAME_MAX + 1];
    /* Its contacts with this machine's cars (a remote car's): the run of contacts under way, logged when it ends. */
    int kick_by, kick_n;
    double kick_t0, kick_t1;
    float kick_max;
    /* Step 5 (the server's, ~MP Car Hold): its driver's reconnection secret (made at his join, sealed to him under the
       join's channel key) and his player key proved at that join (zeros none); a car the server's AI holds for its
       departed driver and until when (now_s); its laps' control for the results (ControlAndAids: the lap under way's,
       bit 0 the AI, bit 1 the player; 0 the car never held) and its laps counted so far. */
    uint8_t secret[16], pkey[32];
    int held;
    double held_until;
    unsigned ctl_cur;
    int ctl_laps;
} Slot;

static int g_role;
static int g_sock = -1, g_qsock = -1, g_lsock = -1;
static uint16_t g_game_port; /* step 5: a server taken over listens on its client socket's port (0: Port Start's) */
static int g_loop_only;
static PlatAddr g_bind;
static uint8_t g_identity[32];
static char g_build[NET_BUILD_MAX + 1];
static NetServerInfo g_si;
static Peer *g_peer;            /* the server's clients (NET_PEERS) */
static Peer g_srv;              /* a client's server */
static Slot g_slot[NET_SLOTS];
static int g_own_slot = -1;
/* The server's own car's slot: 0 on the machine that opened the server; on a machine that took a server over (step 5,
   the host's migration) the slot it had as a client, the slots being the session's and never renumbered. */
static int g_host_own;
/* Step 5: this server is a dedicated server (net_ded_set: the dedicated program, dedicated.exe): no car of its own
   (g_host_own -1); its circuit list, its automatic advance and its votes are the program's (dedicated.h ded_command,
   ded_net_frame; the section "step 5: a server without a car of its own"). */
static int g_ded;
static int g_bye_next; /* the next net_close is the server's change of circuit (BYE 7: its clients join it again) */
static int own_slot(void) {
    return g_role == NET_ROLE_HOST ? g_host_own : g_own_slot;
}
/* Step 5 (port choice ~Host Migration): the session's Ed25519 key pair, the server's (made at its opening; on a machine
   that took the server over, its backup key of the epoch); its private half never leaves its machine. */
static uint8_t g_sess_sk[64], g_sess_pk[32];
static int mg_key_proved(const NetJoin *j);
static void mg_join_retake(NetJoin *j);
static void mg_name_send(Peer *only);
/* The driver who comes back (below): the server's hold of a departed driver's car (s, ~MP Car Hold or /carhold) and its
   own player's slot secret. */
static float g_hold_s;
static uint8_t g_own_secret[16];
static int back_slot(const NetJoin *j);
static void admin_by_key(Peer *pe);
static void hex_text(const uint8_t *b, int n, char *out);
static int back_ready(Peer *pe);
static int car_hold(int s, const PhysInner *in);
static int mg_hold_take(int s, double now);
static void hold_frame(double now);
static void back_proof(const uint8_t secret[16], const NetJoin *j, uint8_t out[32]);
static int zero_bytes(const uint8_t *p, int n);
static int g_close_all; /* "/close": the host closes the server for everyone (no migration) */
static uint8_t g_secret[16];
static int g_next_node = 1;
/* A client's join. */
static int g_join_state;
static char g_join_why[128];
static uint8_t g_nonce[16], g_cookie[16];
static double g_join_t0, g_hello_t;
static int g_joined_sent, g_ready_sent;
static char g_password[64];
static int g_test_dl = -1;
/* The password's channel (netauth.h; docs/MULTIPLAYER.md, step 3). The client: its key pair for the join, the server's
   public key, salt and flags from its CHALLENGE, and the sealed proof its JOIN carries (made once per CHALLENGE; the
   typed password is wiped once its key is made). */
static uint8_t g_c_secret[NETAUTH_KEY], g_c_pub[NETAUTH_KEY], g_s_pub[NETAUTH_KEY];
static uint8_t g_box_nonce[NETAUTH_NONCE], g_box_mac[NETAUTH_MAC], g_box[NETAUTH_PROOF];
static int g_s_password, g_box_made;
/* Step 5: the client's channel key with its server (netauth_channel at its CHALLENGE; kept for the connection: the
   server's state its backup receives is sealed under it), and the session's Ed25519 public key (its SESSION). */
static uint8_t g_chan[NETAUTH_KEY], g_sess_c_pk[32];
static int g_chan_ok;
/* Step 5: a driver's way back to his car: the slot the server gave him and the reconnection secret it sealed to him at
   that join (kept past the connection's end: its loss, a host who left and whose backup holds his car); this join's
   secret (its SESSION); the server's hold, s. */
static struct {
    int on, slot;
    uint8_t secret[16];
} g_back;
/* Step 5's rest: the two machines' return (docs/MULTIPLAYER.md, "Step 5: the two machines' return"). A server a lone
   backup took over (no client could say whether the first server was gone: two machines, its own line cut) asks the
   first server's address whether that session is still open there, each 2 s for 10 minutes (PROBE); the first server
   answers with the nonce signed by its session key (HOME); this one then closes (BYE 8 to its clients, the first
   server's address in it) and joins the first one again, its car held there and its secret proving it. The first
   server's password key (its Argon2id key and salt, which a backup receives in its state; the clear password is never
   kept) proves that join, for 150 s at most. The first server answers only the addresses of the backups it named. */
static struct {
    int on, said;
    PlatAddr addr;
    uint32_t token;
    uint8_t sid[8], pk[32], nonce[24];
    uint16_t epoch;
    double next, until;
} g_ret;
static int g_ret_bye;
static PlatAddr g_ret_to;
static struct {
    int on;
    double until;
    uint8_t salt[16], key[32];
} g_ret_pw;
/* Protocol 19: the joined server's password key (its proof's), kept while connected: a car the server still refuses
   (two drivers at once) brings its driver back to the vehicle choice through a join again, proved with it (g_ret_pw). */
static struct {
    int on;
    uint8_t salt[16], key[32];
} g_upw;
static struct {
    uint16_t epoch;
    PlatAddr addr;
} g_named[4];
static int g_named_n;
static double g_home_t;
static uint8_t g_jsecret[16];
static int g_jsecret_ok, g_hold_c;
static uint32_t g_seal_n; /* step 5: this client's sealed commands sent (NET_SEAL's count) */
/* The server: its secret for the join key pairs (each made from the cookie and the client's key: nothing kept per address
   before the JOIN), its password's Argon2id key and salt (the clear password is not kept), and the addresses whose
   proofs failed: three failures, then a wait of 10 s that doubles at each further one (15 min at most); a success
   forgets them. */
static uint8_t g_kx_key[NETAUTH_KEY], g_pw_salt[NETAUTH_SALT], g_pw_key[NETAUTH_KEY];
static int g_pw_on;
#define PWFAIL_MAX 64
static struct {
    PlatAddr host;
    int fails;
    double until, last;
} g_pwfail[PWFAIL_MAX];
static uint8_t g_ready_code[8]; /* the ready message's upgrade code (its own slot's record) */
/* Passengers and hot swaps (spec_multijoueur 6.2) on a client: the car ridden (-1 none); a swap under way (1 this
   machine's driver loses the car at g_swap_t, 2 this passenger gains it then), its slot and co-driver; the setup
   received with a swap (Driver Swap Setups). */
static int g_ride = -1, g_swap_mode, g_swap_slot = -1, g_swap_pit;
static double g_swap_t;
static char g_swap_name[NET_NAME_MAX + 1];
/* Step 5's rest: the host's own player once he gave his car at a hot swap (as the game's host: sub_461870, sub_528A10,
   sub_52D580 have no check of the host): he rides it (g_ride), its co-driver by this name, node, Unique ID and nation
   until the car comes back to him. */
static struct {
    char name[NET_NAME_MAX + 1];
    int node;
    uint16_t uid;
    uint8_t nation;
} g_hp;
static uint16_t g_setup_v[4096];
static int g_setup_total, g_setup_got;
/* The clock (spec_multijoueur 11.1). */
static uint32_t g_clock_seq;
static double g_clock_ask_t;
static float g_rtt, g_rtt_best;
static double g_pending_shift;
static int g_synced;
/* A client's own car's sending. */
static double g_send_t;
/* The modern network (~MP Net Rate): the own car's stream's rate (the bytes its line to the server carries; top 0: not
   begun), its rate now (Hz), the states sent since the last line of the log. */
static NetFlowRate g_own_rate;
static float g_own_hz;
static unsigned g_own_sent_n;
static float g_clk_rtt; /* the round trip of the server's last clock answer, not yet given to g_own_rate (s, 0) */
/* Crossings of this machine's cars, from the steps (net_cross), sent by net_frame. */
static struct {
    int slot, line, lap;
    double t;
    float into;
    uint8_t fuel;
} g_xout[XQ];
static int g_xout_n;
/* Chat. */
static char g_chat[CHAT_LINES][NET_CHAT_MAX + NET_NAME_MAX + 8];
static int g_chat_n;
static double g_quick_t;
/* The list (LAN search, added servers, the Internet list's addresses: netfind.h). */
static struct {
    NetServerInfo si;
    PlatAddr addr;  /* the session's address (its game port) */
    PlatAddr qaddr; /* the query port's address it answered from */
    int ping;
    uint32_t nonce;
    double sent;
    int version; /* its protocol's version (another one's server: listed by its header alone) */
    int source;  /* LQ_* where its address came from */
    PlatAddr via; /* the introducer that opened its way (port 0: none) */
    int way;     /* LW_*: how its answer came (directly, by a rendezvous through the DHT, through an introducer) */
    double kept; /* a punched way kept open: its query port asked last (~NAT Keepalive) */
    /* The same server in the other family (IPv4 when the row is IPv6's: port 0 none): its session and query addresses, how
       it was reached; a join tries it when the row's own does not answer. */
    PlatAddr alt, alt_q;
    int alt_way;
    /* Shown from its signed record (netfind.h's NetFindRec) before it answered: since when (0: it answered). */
    double pend_t;
} g_list[LIST_MAX];
static int g_list_n;
static uint32_t g_list_nonce;
static double g_list_sent;
/* The addresses to ask (the Internet list, the favourites, the addresses typed): at most Concurrent Server Updates
   asked at once (spec_multijoueur 10.5), each asked again after a second, three times. */
enum { LQ_LAN = 0, LQ_TYPED = 1, LQ_BOOKMARK = 2, LQ_SEEN = 3, LQ_DHT = 4, LQ_ANY = 5, LQ_MET = 6 };
static const char *const k_lq_name[] = {"the LAN", "an address typed", "a favourite", "the servers already seen", "the DHT",
                                        "the DHT's key of every version", "a player met"};
#define LQ_MAX 256
/* How an address of the list is tried, in this order (docs/MULTIPLAYER.md, "Step 4: the rendezvous"): directly (its
   address from the DHT is the router's opened port when a server's router opened it), then by a rendezvous through the
   DHT (~DHT Rendezvous), then through an introducer. */
enum { LW_DIRECT = 0, LW_RDV = 1, LW_INTRO = 2 };
/* A list's rendezvous through the DHT: given up after so long (2 December 2026's trial: the server's box opened late, its
   reads and the client's stores missing each other for half a minute; the client stores again all along, every 10 s) */
#define RDV_LIST_TIME 150.0
/* An address of the DHT, never answered, is no server of the port until its own address is found under its rendezvous
   key (netfind_rdv_proven): no query sent to it meanwhile, left out after so long without the proof. */
#define RDV_PROOF_TIME 40.0
static struct {
    PlatAddr a;
    int source, tries, intro, way;
    int rec_ok; /* its signed record found and tied to it (netfind_server_probe): a server of the port */
    double sent, t0, rdv_t0;
} g_lq[LQ_MAX];
static int g_lq_n;
static double g_list_t0, g_dht_start_t;
static int g_list_first;
static char g_test_boot[160];
static int g_test_list, g_unreach_n;
static void internet_start(void);
/* The Internet's ways in (below, "the Internet's ways in"): declared here for the session's opening and closing. */
static PlatAddr g_nat;
static int g_nat_on;
static char g_test_gateway[40], g_test_gateway6[64];
static int g_test_router, g_test_reach;
static int g_tsock[2], g_rsock, g_reach, g_registered, g_my_intro_n, g_reg_n, g_gate_asked, g_gate_done, g_join_intro, g_symmetric;
static unsigned short g_seen_game_port, g_public_port, g_public_port6;
static void reach_start(int from_page);
static void gate_log(const char *line);
static void ways_frame(double now);
static int intro_ask(int sock, int which, const PlatAddr *target);
static int addr_usable(const PlatAddr *a);
static int g_introducer_n;
static PlatAddr g_join_via, g_join_target;
static int g_join_intro_n;
static double g_join_intro_t;
/* The rendezvous through the DHT (below, "the rendezvous through the DHT"): declared here for the session's opening,
   its join and its closing. */
static void rdv_reset(void);
static int join_try_alt(double now);
/* (the join's query addresses, below: the host remembered once accepted) */
static PlatAddr g_join_q, g_join_alt_q;
static int g_reach6;
static int g_test_v6 = -1; /* "mpipv6=0|1" (test), -1 ~IPv6's value */
/* The server's identifier for this opening (its information's sid: one row of the list in both families). */
static uint8_t g_sid[8];
static int sid_set(const uint8_t sid[8]) {
    int k;
    for (k = 0; k < 8; k++) {
        if (sid[k]) return 1;
    }
    return 0;
}

/* A server of this machine (the user's trial of 2 December 2026): 1 the one it runs now, known by its opening's
   identifier whatever address answered (a virtual private network's, another of its IPv6 addresses); 2 another one
   under this machine's host key (a server of this machine that no longer runs, its record still in the DHT); 0 none.
   The game never shows a host his own server: its JOIN tab opens the monitor while his session is loaded, and leaving
   it closes the server (spec_multijoueur 8.8.1). */
static int own_server(const uint8_t sid[8], const uint8_t key[32]) {
    const uint8_t *me = netfind_player_key();
    int k, set = 0;
    if (g_role == NET_ROLE_HOST && sid_set(sid) && memcmp(sid, g_sid, 8) == 0) return 1;
    for (k = 0; k < 32; k++) set |= key[k];
    return set && me && memcmp(key, me, 32) == 0 ? 2 : 0;
}
static void rdv_found(const PlatAddr *peer);
static void rdv_reached(const PlatAddr *from, int sock_kind);
static void rdv_nat_in(int sock, const PlatAddr *from, const NetNat *m);
static void rdv_frame(double now);
static int rdv_reflect_in(const PlatAddr *from, const uint8_t *d, int n);
static void rdv_join_begin(int k);
static int rdv_join_late(double now);
static int rdv_join_steps(double now);
static int hold_session(void);
static const char *way_text(int way, int si_way);
static double g_join_click_t;
static int g_join_way;
/* Stats. */
static unsigned g_cars_sent, g_cars_recv, g_dropped, g_refused_pk;
/* The downloads' flow's datagrams and bytes each way since the last line of counts (netflow.h; outside the reliable
   layer's counts). */
static uint64_t g_fl_out, g_fl_in, g_fl_bytes_out, g_fl_bytes_in; /* (the server's sender thread adds to the first two) */
static double g_stats_t;
static double g_rate_out, g_rate_in; /* the last stats window's bytes a second out and in (net_flow_rates) */
/* Gap lines (mpgap). */
static int g_gap;
/* Test words. */
static int g_test_host, g_test_lan, g_test_kick_done, g_test_leave_done, g_test_chat_done, g_test_drive, g_drive_serial = -1;
static int g_test_run; /* a test run (net_test_read): the DHT at start only with "mpdhtboot=" */
static float g_test_join_wait;
static float g_test_ride = -1, g_test_swap = -1, g_test_swap_v;
static int g_test_ride_host; /* "mpride=T,host": the host's own car ridden (step 5's rest) */
static float g_test_kick = -1, g_test_leave = -1, g_test_chat_at = -1, g_test_quit = -1, g_test_silent0 = -1, g_test_silent1 = -1;
/* "mppit=T" (test, the remote cars' pit crews): from the session clock T each of this machine's own cars asks for a stop
   once a session, the first time it is on the track (the AI driving its player's car; on the server its AI cars too). */
static float g_test_pit = -1;
static int g_test_pit_serial = -1;
static unsigned char g_test_pit_asked[NET_SLOTS];
/* "mpcheat=KIND,T" (test, the cheating checks of 3 December 2026): a client's cheat from its session clock T, in what it
   sends of its own car (its simulation untouched): "jump" its positions 300 m ahead along its heading at T from then
   on (a teleport), "speed" its speeds sent 1.5 times, "clock" its stamps running 25 % fast, "line" a lap's line
   crossed where the car is (after sector 1, a lap faked) every 30 s. The re-simulation's (3 December 2026, its car's
   simulation changed on this machine alone, as a cheat writing into the game's memory would; what it sends is what its
   car does): "power" the engine's torque 1.2 times, "grip" the tyres' forces 1.5 times, "mass" the car 0.8 times as
   heavy, "cmd" the commands of its re-simulation's windows made up (netreplay_fake_commands). */
enum { TC_NONE, TC_JUMP, TC_SPEED, TC_CLOCK, TC_LINE, TC_POWER, TC_GRIP, TC_MASS, TC_CMD };
static int g_test_cheat;
static float g_test_cheat_t = -1;
static int g_test_cheat_on;
static float g_test_cheat_off[3];
static double g_test_cheat_line;
static double g_quit_t0;
/* "mpcut=T,D" (test, step 5): the client's line cut at its session clock T for D s (default 27; nothing sent, nothing
   received); "mpretake=S": its next join claims slot S's car with a wrong secret (a stolen claim). */
static float g_test_cut = -1, g_test_cut_len = 27;
static double g_cut_t0;
static int g_cut_on, g_test_retake = -1;
/* "mpvanish=S" (test, step 5): this machine gone S s (real time) after its session began, without a word to anyone (as
   a crash or a cut line: no farewell; its backup takes the server over). */
static float g_test_vanish = -1;
/* "mpreflmute=K" (test, 3 December 2026): from the run's second join (a return), the session socket's reflection gets
   no answer from the K freshest nodes of the DHT's table (their answers dropped here), as the three nodes a driver's
   return asked on the author's trial. */
static int g_test_refl_mute, g_join_n;
/* "mpsay=K,T,TEXT" (test): a chat line or a command typed when the session of kind K reaches its clock T. */
#define SAY_MAX 8
static struct {
    int kind, done, serial;
    float t;
    char text[NET_CHAT_MAX + 1];
} g_test_say[SAY_MAX];
static int g_test_say_n;
static char g_test_join[96], g_test_name[NET_NAME_MAX + 1], g_test_chat[NET_CHAT_MAX + 1], g_test_kick_name[NET_NAME_MAX + 1];

static NetCarParams g_params;
/* The drivers who left (spec_multijoueur 8.8): name, Unique ID, VEH, upgrade code and laps, for their return. */
#define GONE_MAX 64
static struct {
    char name[NET_NAME_MAX + 1], veh[NET_VEH_MAX + 1];
    uint16_t uid;
    uint8_t upgrade[8];
    int laps;
} g_gone[GONE_MAX];
static int g_gone_n;
/* A datagram or a message refused (malformed, out of its bounds, not this sender's, a wrong token or cookie): counted
   (the "net:" line), the first 20 named in the log with the reader that refused it. Never partly applied. */
static void refused(const char *where) {
    static int said;
    g_refused_pk++;
    if (said < 20) {
        said++;
        say("net: a datagram refused (%s)", where);
    }
}
/* The session followed (spec_multijoueur 8.1): the server's serial last told (a restart is a new session); a client's
   latest known server session (its kind, serial and how it began) and the server serial its own session follows (0 none
   yet). */
static int g_host_serial = -1;
static int g_srv_kind = -1, g_srv_how, g_srv_serial = -1, g_follow_serial = -1;
/* The server's race control, grid and standings last sent (a change is sent at once, the local yellows every 0.25 s at
   most), and its grid edited by Edit Grid or /editgrid in this session (a joiner after it is warned). */
static NetControl g_ctl_sent;
static double g_ctl_t;
static int g_ctl_ok, g_grid_edited;
static NetStandings g_grid_sent, g_stand_sent;
static double g_stand_t;
/* A client's latest race control of the server (applied once its session is the same). */
static NetControl g_ctl_in;
static int g_ctl_in_ok;

int net_role(void) {
    return g_role;
}

int net_active(void) {
    return g_role != NET_ROLE_NONE;
}

int net_spectating(void) {
    /* (a player's server whose host gave his car at a hot swap: he rides it, without a car of his own) */
    if (g_role == NET_ROLE_HOST) return !g_ded && g_host_own < 0 && g_ride >= 0;
    return g_role == NET_ROLE_CLIENT && g_own_slot < 0 && (net_option("Spectator Mode", 0) > 0.5f || g_ride >= 0);
}

int net_own_slot(void) {
    return g_own_slot;
}

int net_ai_toggle_ok(void) {
    return g_role != NET_ROLE_CLIENT || (g_si.bits & NET_SI_AI_TOGGLE) != 0;
}

const NetServerInfo *net_server(void) {
    return g_role == NET_ROLE_NONE && g_join_state != NET_JOIN_ACCEPTED ? 0 : &g_si;
}

void net_loopback_only(int on) {
    g_loop_only = on;
}

/* ---- test words ---- */

static void word_text(const char *text, const char *word, char *out, size_t cap) {
    const char *t = strstr(text, word);
    size_t k = 0;
    out[0] = 0;
    if (!t) return;
    t += strlen(word);
    while (*t > ' ' && k + 1 < cap) out[k++] = *t++ == '_' ? ' ' : t[-1];
    out[k] = 0;
}

void net_test_read(const char *text) {
    const char *t;
    char buf[160];
    g_test_run = 1;
    g_test_host = strstr(text, "mphost") != 0;
    g_test_lan = strstr(text, "mplan") != 0;
    /* "mplist": the server list opened at the menus as the JOIN tab opens it (the LAN, the favourites and the Internet
       list at once); "mpdhtboot=A:P,B:P": a test's stand-ins for the public bootstrap nodes (the local DHT of
       tools/netdht, on the loopback). */
    g_test_list = strstr(text, "mplist") != 0;
    word_text(text, "mpdhtboot=", g_test_boot, sizeof(g_test_boot));
    /* "mpnat=127.0.0.1:P": behind tools/natsim.py's simulated NAT; "mpgateway=127.0.0.1:P": its simulated router (or
       tools/natsim.py's router alone); "mprouter=0|1": the creation page's box for the run; "mpreach": the network
       settings' Hosting Test at the menus. Only on the loopback (a test run). */
    {
        char a[64] = "";
        word_text(text, "mpnat=", a, sizeof(a));
        memset(&g_nat, 0, sizeof(g_nat));
        g_nat_on = na_parse(a, &g_nat) && na_loopback(&g_nat);
        word_text(text, "mpgateway=", g_test_gateway, sizeof(g_test_gateway));
        a[0] = 0;
        word_text(text, "mprouter=", a, sizeof(a));
        g_test_router = a[0] ? atoi(a) : -1;
        if (g_test_router >= 0) port_override(PORT_ROUTER_PORT, (float)g_test_router);
        g_test_reach = strstr(text, "mpreach") != 0;
        /* "mpipv6=0|1": IPv6 beside IPv4 for the run (~IPv6's value else) */
        a[0] = 0;
        word_text(text, "mpipv6=", a, sizeof(a));
        g_test_v6 = a[0] ? atoi(a) != 0 : -1;
        /* "mpgateway6=[::1]:P": a test's IPv6 gateway (PCP at P + 1) */
        word_text(text, "mpgateway6=", g_test_gateway6, sizeof(g_test_gateway6));
    }
    g_gap = strstr(text, "mpgap") != 0;
    g_test_aitoggle = strstr(text, "mpaitoggle") != 0;
    g_test_drive = strstr(text, "mpdrive") != 0;
    word_text(text, "mpjoin=", g_test_join, sizeof(g_test_join));
    /* "mpjoinwait=S": mpjoin=list clicks S s after the list showed the server (a player's own time to read the list) */
    t = strstr(text, "mpjoinwait=");
    g_test_join_wait = t ? (float)atof(t + 11) : 0.0f;
    word_text(text, "mpname=", g_test_name, sizeof(g_test_name));
    word_text(text, "mppass=", g_password, sizeof(g_password));
    {
        /* "mpdl=accept" / "mpdl=refuse": the download box answered by the test, 2 s after it opens (netdl.h). */
        char a[16] = "";
        word_text(text, "mpdl=", a, sizeof(a));
        g_test_dl = strcmp(a, "accept") == 0 ? 1 : strcmp(a, "refuse") == 0 ? 0 : -1;
        a[0] = 0;
        word_text(text, "mpdlfree=", a, sizeof(a));
        t = strstr(text, "mpdlbad=");
        netdl_test(t ? atoi(t + 8) : 0, a[0] ? atof(a) : -1.0);
    }
    word_text(text, "mpkickname=", g_test_kick_name, sizeof(g_test_kick_name));
    g_test_say_n = 0;
    for (t = strstr(text, "mpsay="); t && g_test_say_n < SAY_MAX; t = strstr(t + 6, "mpsay=")) {
        int kind = -1, at = 0, k = 0;
        float tt = 0;
        const char *p;
        if (sscanf(t + 6, "%d,%f,%n", &kind, &tt, &at) < 2 || at <= 0) continue;
        p = t + 6 + at;
        while (p[k] > ' ' && k < NET_CHAT_MAX) {
            g_test_say[g_test_say_n].text[k] = p[k] == '_' ? ' ' : p[k];
            k++;
        }
        g_test_say[g_test_say_n].text[k] = 0;
        g_test_say[g_test_say_n].kind = kind;
        g_test_say[g_test_say_n].t = tt;
        g_test_say[g_test_say_n].done = 0;
        g_test_say_n++;
    }
    t = strstr(text, "mpport=");
    g_test_port = t ? atoi(t + 7) : 0;
    t = strstr(text, "mpkick=");
    g_test_kick = t ? (float)atof(t + 7) : -1;
    t = strstr(text, "mpquit=");
    g_test_quit = t ? (float)atof(t + 7) : -1;
    t = strstr(text, "mpvanish=");
    g_test_vanish = t ? (float)atof(t + 9) : -1;
    t = strstr(text, "mpreflmute=");
    g_test_refl_mute = t ? atoi(t + 11) : 0;
    t = strstr(text, "mpcut=");
    g_test_cut = t ? (float)atof(t + 6) : -1;
    if (t && strchr(t, ',') && strchr(t, ',') < t + 16) g_test_cut_len = (float)atof(strchr(t, ',') + 1);
    t = strstr(text, "mpretake=");
    g_test_retake = t ? atoi(t + 9) : -1;
    if (g_test_retake >= NET_SC_SLOT) g_test_retake = -1;
    t = strstr(text, "mpsilent=");
    if (t && sscanf(t + 9, "%f,%f", &g_test_silent0, &g_test_silent1) != 2) g_test_silent0 = g_test_silent1 = -1;
    t = strstr(text, "mpcheat=");
    g_test_cheat = !t                             ? TC_NONE
                   : strncmp(t + 8, "jump", 4) == 0  ? TC_JUMP
                   : strncmp(t + 8, "speed", 5) == 0 ? TC_SPEED
                   : strncmp(t + 8, "clock", 5) == 0 ? TC_CLOCK
                   : strncmp(t + 8, "line", 4) == 0  ? TC_LINE
                   : strncmp(t + 8, "power", 5) == 0 ? TC_POWER
                   : strncmp(t + 8, "grip", 4) == 0  ? TC_GRIP
                   : strncmp(t + 8, "mass", 4) == 0  ? TC_MASS
                   : strncmp(t + 8, "cmd", 3) == 0   ? TC_CMD
                                                     : TC_NONE;
    netreplay_test_read(text);
    g_test_cheat_t = g_test_cheat && strchr(t, ',') && strchr(t, ',') < t + 20 ? (float)atof(strchr(t, ',') + 1) : -1;
    t = strstr(text, "mppit=");
    g_test_pit = t ? (float)atof(t + 6) : -1;
    t = strstr(text, "mpleave=");
    g_test_leave = t ? (float)atof(t + 8) : -1;
    t = strstr(text, "mpride=");
    g_test_ride = t ? (float)atof(t + 7) : -1;
    g_test_ride_host = t && strchr(t, ',') && strchr(t, ',') < t + 16 && strncmp(strchr(t, ',') + 1, "host", 4) == 0;
    t = strstr(text, "mpswap=");
    g_test_swap = t ? (float)atof(t + 7) : -1;
    g_test_swap_v = 0;
    if (t && strchr(t, ',') && strchr(t, ',') < t + 16) g_test_swap_v = (float)atof(strchr(t, ',') + 1);
    word_text(text, "mpchat=", buf, sizeof(buf));
    if (buf[0]) {
        char *at = strrchr(buf, '@');
        g_test_chat_at = at ? (float)atof(at + 1) : 10.0f;
        if (at) *at = 0;
        str_copy(g_test_chat, sizeof(g_test_chat), buf);
    }
}

int net_test_host(void) {
    return g_test_host;
}

/* The client's server gone once its join was accepted (its farewell, a boot, 25 s without a word): the game's network
   frame (sub_533310) says "Connection lost", then 5 s later leaves the session for the main menu (main.c,
   spec_multijoueur 8.8.1). 0 none pending. */
static double g_lost_t;
static void show(const char *line);

static void server_gone(const char *line) {
    if (g_join_state == NET_JOIN_ACCEPTED) {
        g_lost_t = now_s();
        say("net: the server is gone (%s): the main menu in 5 s", line);
    }
    show(line);
}

/* Step 5: the dedicated server loads its next circuit (BYE 7): this client joins it again at the same address once the
   session is left (main.c), its car kept (the game's clients load the next circuit inside the session; the port's server
   reloads its track, its clients come back). */
static struct {
    int on, pick; /* pick: the server refused its car (protocol 19): CLIENT TEAM SELECT again, nothing pressed */
    char addr[80];
} g_rejoin;

static void addr_text(const PlatAddr *a, char *out, size_t cap);

static void rejoin_note(void) {
    g_rejoin.on = 1;
    g_rejoin.pick = 0;
    addr_text(&g_srv.addr, g_rejoin.addr, sizeof(g_rejoin.addr));
    say("net: the dedicated server loads its next circuit: this machine joins %s again", g_rejoin.addr);
}

/* Step 5's rest: the first server's address to join once the session is left (BYE 8, or this machine's own server
   closed for it). */
static void rejoin_to(const PlatAddr *a) {
    g_rejoin.on = 1;
    g_rejoin.pick = 0;
    addr_text(a, g_rejoin.addr, sizeof(g_rejoin.addr));
    say("net: the server goes back to the first server: this machine joins %s", g_rejoin.addr);
}

int net_rejoin_take(char *addr, size_t cap) {
    int pick = g_rejoin.pick;
    if (!g_rejoin.on) return 0;
    g_rejoin.on = g_rejoin.pick = 0;
    str_copy(addr, cap, g_rejoin.addr);
    return pick ? 2 : 1;
}

int net_session_lost(void) {
    if (g_lost_t <= 0 || now_s() - g_lost_t < 5.0) return 0;
    g_lost_t = 0;
    return 1;
}

const char *net_test_join(void) {
    return g_test_join;
}

float net_test_join_wait(void) {
    return g_test_join_wait;
}

int net_test_download(void) {
    return g_test_dl;
}

int net_test_lan(void) {
    return g_test_lan;
}

int net_test_list(void) {
    return g_test_list;
}

int net_test_reach(void) {
    return g_test_reach;
}

/* ---- identity, sockets, sending ---- */

/* The network identity (docs/MULTIPLAYER.md, "The decisions"): the protocol's version and a hash of the code that
   touches the simulation (build_id.cmake's RFV_NET_ID), tagged "unofficial build" by a build from the sources (the
   official release's build defines RFV_OFFICIAL_BUILD with its version). */
static void identity_make(void) {
    NetSha256 h;
    char text[160];
#ifdef RFV_OFFICIAL_BUILD
    str_copy(g_build, sizeof(g_build), RFV_OFFICIAL_BUILD);
#else
    str_copy(g_build, sizeof(g_build), "unofficial build");
#endif
    snprintf(text, sizeof(text), "Open-rFactor network identity|protocol %d|%s|%s", NET_PROTOCOL, g_build, RFV_NET_ID);
    net_sha256_init(&h);
    net_sha256_add(&h, text, strlen(text));
    net_sha256_end(&h, g_identity);
}

static int addr_eq(const PlatAddr *a, const PlatAddr *b) {
    return na_eq(a, b);
}

static void addr_text(const PlatAddr *a, char *out, size_t cap) {
    na_text(a, out, cap);
}

/* IPv6 beside IPv4 on every socket of the multiplayer (~IPv6; the test word "mpipv6=0" a run without it). */
static int v6_on(void) {
    return g_test_v6 >= 0 ? g_test_v6 : port_on(PORT_IPV6);
}

static int open_sock(int port, int broadcast) {
    PlatAddr at = g_bind;
    at.port = (unsigned short)port;
    return plat_udp_open(&at, (broadcast ? PLAT_UDP_BROADCAST : 0) | (v6_on() ? PLAT_UDP_BOTH : 0));
}

static int nat_wrap_send(int sock, const PlatAddr *to, const uint8_t *d, int n);
static int net_recv(int sock, PlatAddr *from, uint8_t *d, int cap);

static void send_raw(int sock, const PlatAddr *to, const uint8_t *d, int n) {
    if (g_cut_on) return;
    if (sock >= 0 && n > 0) nat_wrap_send(sock, to, d, n);
}

/* An unreliable message on a connection (with its acknowledgements). */
static void send_msg(Peer *p, int type, const uint8_t *payload, int len) {
    uint8_t dg[NET_MTU];
    int n = netrel_pack(&p->conn, now_s(), p->token, type, payload, len, dg);
    send_raw(g_sock, &p->addr, dg, n);
}

/* A reliable message: queued, then sent (and sent again) by flush_conn. 0 when the connection's window is full. */
static int send_rel(Peer *p, int type, const uint8_t *payload, int len) {
    uint8_t dg[NET_MTU];
    int n;
    if (!netrel_queue(&p->conn, type, payload, len)) return 0;
    while ((n = netrel_due(&p->conn, now_s(), p->token, dg)) > 0) send_raw(g_sock, &p->addr, dg, n);
    return 1;
}

/* A message outside any connection (the handshake, the list): a header without numbers. */
static void send_bare(int sock, const PlatAddr *to, int type, const uint8_t *payload, int len) {
    uint8_t dg[NET_MTU];
    NetHeader h;
    if (len < 0 || len > NET_PAYLOAD) return;
    memset(&h, 0, sizeof(h));
    h.version = NET_PROTOCOL;
    h.type = (uint8_t)type;
    h.len = (uint16_t)len;
    net_header_write(dg, &h);
    if (len) memcpy(dg + NET_HEADER, payload, (size_t)len);
    send_raw(sock, to, dg, NET_HEADER + len);
}

static void flush_conn(Peer *p, double now) {
    uint8_t dg[NET_MTU];
    int n;
    while ((n = netrel_due(&p->conn, now, p->token, dg)) > 0) send_raw(g_sock, &p->addr, dg, n);
    /* Acknowledgements owed (a reliable message, or NET_REL_ACK_EVERY datagrams received without one sent: the other
       side's measures of its line, ~MP Net Rate), or a second without anything sent: an empty datagram (the keep-alive). */
    if (p->conn.ack_owed > 0 || p->conn.in_unacked >= NET_REL_ACK_EVERY || now - p->conn.last_send > 1.0) send_msg(p, NET_NONE, 0, 0);
}

/* ---- the slots and the field ---- */

static void slot_clear(int s) {
    memset(&g_slot[s], 0, sizeof(g_slot[s]));
    g_slot[s].ai = -1;
    g_slot[s].vslot = -1;
    g_slot[s].wp_hint = -1;
    g_slot[s].gpit = g_slot[s].gspot = -2;
    g_slot[s].bal_ai = -2;
    g_slot[s].bal_serial = -1;
}

/* A slot's car's pit and garage on this machine (-1/-1 none): the host's player is slot 0, a field car its AI index. */
static void slot_garage(int s, int *pit, int *spot) {
    *pit = *spot = -1;
    if (s < 0 || s >= NET_SLOTS || !g_slot[s].used) return;
    if ((g_role == NET_ROLE_HOST && s == g_host_own) || s == g_own_slot) ai_garage(-1, pit, spot);
    else if (g_slot[s].ai >= 0) ai_garage(g_slot[s].ai, pit, spot);
}

/* The AI path for a slot's car (Path Prediction): ai.c's from its last waypoint. */
static int slot_path(void *ctx, const float pos[3], float vel[3], float up[3]) {
    Slot *sl = (Slot *)ctx;
    return ai_path_at(pos, &sl->wp_hint, vel, up);
}

/* The AI index of each slot and the slot of each AI index, made again at every frame on the main thread (a new session
   builds the field again, ai_start): the steps read the table made before them. A slot's car simulated elsewhere is
   marked remote again there. */
static int g_ai_net[GAME_SLOTS];

static void map_build(void) {
    int i, n = ai_count(), s;
    for (i = 0; i < GAME_SLOTS; i++) g_ai_net[i] = -1;
    for (s = 0; s < NET_SLOTS; s++) {
        if (g_slot[s].used && s != g_own_slot && !(g_role == NET_ROLE_HOST && s == g_host_own)) g_slot[s].ai = -1;
    }
    for (i = 0; i < n && i < GAME_SLOTS; i++) {
        int v = ai_slot(i);
        for (s = 0; s < NET_SLOTS; s++) {
            Slot *sl = &g_slot[s];
            if (!sl->used || sl->vslot != v || s == g_own_slot || (g_role == NET_ROLE_HOST && s == g_host_own) || !ai_present(i)) continue;
            sl->ai = i;
            g_ai_net[i] = s;
            if (!sl->local && !ai_remote(i)) ai_set_remote(i, 1);
            break;
        }
    }
}

static int slot_of_ai(int ai) {
    return ai >= 0 && ai < GAME_SLOTS ? g_ai_net[ai] : -1;
}

/* A field car's latency as the labels show it (sub_4BA630 -> sub_524090, sub_524010): a remote car's, its node's latency
   (sub_523610; the port's measure, the springs' own: on the server the client's round trip by half, on a client its own
   to the server by half), 1; else 0 (the machine's own cars). *laggy: above the server's Collision Fade Thresh. */
int net_car_latency(int ai_index, float *latency, int *laggy) {
    int s = slot_of_ai(ai_index);
    if (latency) *latency = 0;
    if (laggy) *laggy = 0;
    if (g_role == NET_ROLE_NONE || s < 0 || g_slot[s].local) return 0;
    if (latency) *latency = g_slot[s].latency;
    if (laggy) *laggy = fabsf(g_slot[s].latency) > g_params.fade;
    return 1;
}

/* The seats of a car (sub_51E260 -> sub_51B0E0, sub_4B5F20, sub_4B5F30, sub_4B7070): its drivers (the participant, then
   the passengers riding it: sub_532CE0), this machine's seat in it counted from the driver at the wheel (-1 not in it),
   and this machine's role (3 a driver, 2 a passenger, 0 a spectator). ai_index -1: this machine's own car. */
int net_seating(int ai_index, int *count, int *own, int *role) {
    int s = ai_index < 0 ? own_slot() : slot_of_ai(ai_index), k;
    *count = 1;
    *own = -1;
    *role = g_role == NET_ROLE_HOST || g_own_slot >= 0 ? 3 : g_ride >= 0 ? 2 : 0;
    if (g_role == NET_ROLE_NONE || s < 0 || !g_slot[s].used) return 0;
    if (g_role == NET_ROLE_HOST) {
        int n = 0;
        for (k = 0; g_peer && k < NET_PEERS; k++) n += g_peer[k].on && g_peer[k].ride == s;
        *count = 1 + (n < 3 ? n : 3);
    } else {
        *count = 1 + (g_slot[s].co_n < 3 ? g_slot[s].co_n : 3);
    }
    if ((g_role == NET_ROLE_HOST && s == g_host_own) || s == g_own_slot) {
        *own = 0;
    } else if (g_ride == s) {
        char me[64], team[8], cls[8];
        apps_driver(me, sizeof(me), team, sizeof(team), cls, sizeof(cls));
        if (g_test_name[0]) str_copy(me, sizeof(me), g_test_name);
        for (k = 0; k < g_slot[s].co_n && k < 3; k++) {
            if (strcmp(g_slot[s].co_name[k], me) == 0) *own = 1 + k;
        }
    }
    return 1;
}

int net_slot_ai(int slot) {
    return slot >= 0 && slot < NET_SLOTS && g_slot[slot].used ? g_slot[slot].ai : -1;
}

int net_slot_info(int slot, char *name, size_t ncap, char *veh, size_t vcap, int *role, int *ping) {
    const Slot *sl;
    int k;
    if (slot < 0 || slot >= NET_SLOTS || !g_slot[slot].used) return 0;
    sl = &g_slot[slot];
    if (name) str_copy(name, ncap, sl->name);
    if (veh) str_copy(veh, vcap, sl->veh);
    if (role) *role = sl->role;
    if (ping) {
        *ping = -1;
        if (g_role == NET_ROLE_HOST && g_peer) {
            for (k = 0; k < NET_PEERS; k++) {
                if (g_peer[k].on && g_peer[k].node == sl->node) *ping = (int)(g_peer[k].ping * 1000.0f + 0.5f);
            }
        } else if (g_role == NET_ROLE_CLIENT) {
            *ping = (int)(g_rtt * 1000.0f + 0.5f);
        }
    }
    return 1;
}

static void vehicle_of(int s, NetVehicle *v) {
    const Slot *sl = &g_slot[s];
    memset(v, 0, sizeof(*v));
    v->slot = (uint8_t)s;
    v->role = sl->used ? (uint8_t)(sl->role | NET_VR_PRESENT) : 0;
    str_copy(v->name, sizeof(v->name), sl->name);
    str_copy(v->veh, sizeof(v->veh), sl->veh);
    str_copy(v->skin, sizeof(v->skin), sl->skin);
    v->nation = sl->nation;
    v->unique_id = sl->uid;
    memcpy(v->upgrade, sl->upgrade, 8);
    if (sl->ai >= 0) {
        int laps = 0;
        float best = 0;
        ai_timing(sl->ai, &laps, &best, 0, 0);
        v->laps = (uint16_t)(laps > 0 ? laps : 0);
        v->time_ms = best > 0 ? (uint32_t)(best * 1000.0f) : 0;
    } else if (sl->local && sl->used && race_active()) {
        /* The machine's own player car (the host's slot 0): its laps and best lap too, as every slot's record carries
           them (sub_530560's laps word and time); until 1 December 2026 the host's own car went with 0 and a joiner
           counted its laps from its join. */
        int laps = race_lap();
        float best = race_best_lap();
        v->laps = (uint16_t)(laps > 0 ? (laps < 9999 ? laps : 9999) : 0);
        v->time_ms = best > 0 ? (uint32_t)(best * 1000.0f) : 0;
    }
    {
        /* Its co-drivers: on the server the passengers riding it (sub_5278B0: three at most after its participant), on
           a client the server's. */
        int k;
        if (g_role == NET_ROLE_HOST) {
            for (k = 0; g_peer && k < NET_PEERS && v->co_n < 3; k++) {
                if (!g_peer[k].on || g_peer[k].ride != s) continue;
                str_copy(v->co_name[v->co_n], sizeof(v->co_name[0]), g_peer[k].name);
                v->co_uid[v->co_n++] = g_peer[k].uid;
            }
            /* (step 5's rest: the host who gave this car rides it, its co-driver) */
            if (!g_ded && g_host_own < 0 && g_ride == s && g_hp.name[0] && v->co_n < 3) {
                str_copy(v->co_name[v->co_n], sizeof(v->co_name[0]), g_hp.name);
                v->co_uid[v->co_n++] = g_hp.uid;
            }
        } else {
            for (k = 0; k < sl->co_n && k < 3; k++) {
                str_copy(v->co_name[k], sizeof(v->co_name[0]), sl->co_name[k]);
                v->co_uid[k] = sl->co_uid[k];
            }
            v->co_n = (uint8_t)(sl->co_n < 3 ? sl->co_n : 3);
        }
    }
    {
        /* The car's garage as this server searched it (spec_multijoueur 8.10). */
        int pit, spot;
        slot_garage(s, &pit, &spot);
        v->pit = (int8_t)(pit >= 0 && pit <= 51 && spot >= 0 && spot <= 2 ? pit : -1);
        v->spot = (int8_t)(v->pit >= 0 ? spot : -1);
    }
}

static void base_name(const char *path, char *out, size_t cap) {
    const char *b = path, *c;
    for (c = path; c && *c; c++) {
        if (*c == '/' || *c == '\\') b = c + 1;
    }
    str_copy(out, cap, b ? b : "");
}

/* The slot whose car this machine shows as vehicle slot v (-1 none). On the machine that opened the server every slot is
   its vehicle slot (its player slot 0, a field car its own); on one that took a server over they differ. */
static int slot_by_vslot(int v) {
    int s;
    if (v < 0) return -1;
    if (v < NET_SLOTS && g_slot[v].used && g_slot[v].vslot == v) return v;
    for (s = 0; s < NET_SLOTS; s++) {
        if (g_slot[s].used && g_slot[s].vslot == v) return s;
    }
    return -1;
}

/* A free slot for a new car of the server: its vehicle slot when that one is free (always, on the machine that opened
   the server), else the first free one; -1 none. The safety car's slot is never given. */
static int slot_free_for(int v) {
    int s;
    if (v >= 0 && v < NET_SC_SLOT && !g_slot[v].used) return v;
    for (s = 1; s < NET_SC_SLOT; s++) {
        if (!g_slot[s].used) return s;
    }
    return -1;
}

/* The server's own cars: its player (slot 0) and every AI car it simulates (their vehicle slots). */
static void host_slots(void) {
    int i, n = ai_count();
    char name[64], team[8], cls[8];
    if (g_host_own >= 0 && !g_slot[g_host_own].used) {
        slot_clear(0);
        g_slot[0].used = 1;
        g_slot[0].local = 1;
        g_slot[0].role = NET_VR_HOST;
        g_slot[0].vslot = 0;
        apps_driver(name, sizeof(name), team, sizeof(team), cls, sizeof(cls));
        str_copy(g_slot[0].name, sizeof(g_slot[0].name), g_test_name[0] ? g_test_name : name);
        str_copy(g_slot[0].veh, sizeof(g_slot[0].veh), apps_net_vehicle_file());
        {
            /* Its record's code is its ready message's (sub_52C6E0 runs on the host too, "Setting self as server node"):
               the owned car's installed levels or, with Fixed Upgrades, the class package's (spec_multijoueur 9.4). */
            char pkg[48];
            int k = apps_net_ready_code(g_slot[0].upgrade, pkg, sizeof(pkg));
            say("net: the host's record: vehicle %s, upgrade code %02x%02x%02x%02x %02x%02x%02x%02x (%s%s%s)", g_slot[0].veh, g_slot[0].upgrade[0],
                g_slot[0].upgrade[1], g_slot[0].upgrade[2], g_slot[0].upgrade[3], g_slot[0].upgrade[4], g_slot[0].upgrade[5], g_slot[0].upgrade[6],
                g_slot[0].upgrade[7], k == 2 ? "Fixed Upgrades: the class package " : k == 1 ? "the installed levels" : "a car not owned",
                k == 2 ? pkg : "", "");
        }
    }
    for (i = 0; i < n; i++) {
        int s = ai_slot(i), v = s;
        if (s <= 0 || s >= NET_SLOTS || !ai_present(i) || ai_remote(i)) continue;
        if (slot_by_vslot(v) >= 0 || (s = slot_free_for(v)) < 0) continue;
        slot_clear(s);
        g_slot[s].used = 1;
        g_slot[s].local = 1;
        g_slot[s].role = NET_VR_AI;
        g_slot[s].ai = i;
        g_slot[s].vslot = v;
        ai_driver(i, name, sizeof(name), 0, 0, 0, 0);
        str_copy(g_slot[s].name, sizeof(g_slot[s].name), name);
        base_name(ai_vehicle_file(i), g_slot[s].veh, sizeof(g_slot[s].veh));
        ai_upgrade_code(i, g_slot[s].upgrade);
    }
}

/* ---- the server's information ---- */

static int used_on(void);

static void build_si(void) {
    int k, players = 0;
    NetServerInfo *s = &g_si;
    memset(s, 0, sizeof(*s));
    str_copy(s->name, sizeof(s->name), g_game_name);
    str_copy(s->rfm, sizeof(s->rfm), apps_net_rfm_file());
    base_name(apps_track_path(), s->track, sizeof(s->track));
    {
        char *dot = strrchr(s->track, '.');
        if (dot) *dot = 0;
    }
    str_copy(s->build, sizeof(s->build), g_build);
    memcpy(s->identity, g_identity, 32);
    /* the session's port: the server's opened port (Port Start or one of the 9 after it), or the client's socket of a
       machine that took the server over (step 5) */
    s->game_port = g_game_port ? g_game_port : (uint16_t)net_option("Port Start", 34397);
    s->session = (uint8_t)(race_active() ? race_session_kind() : 0);
    for (k = 0; k < NET_SLOTS; k++) players += g_slot[k].used && !(g_slot[k].role & NET_VR_AI);
    s->max_players = (uint8_t)net_option("Max MP Players", 16);
    s->players = (uint8_t)(players < s->max_players ? players : s->max_players);
    {
        /* The weekend as the server's race.c made it (its sessions, lengths and lap limits), the race's laps and minutes
           among them; the current values of its rules (in game mode 5 the profile's MULTI ones, settings_multi). */
        int kind[NET_SESSIONS], laps[NET_SESSIONS], n;
        float secs[NET_SESSIONS];
        n = race_active() ? race_session_table(kind, secs, laps, NET_SESSIONS) : 0;
        for (k = 0; k < n; k++) {
            s->ses_kind[k] = (uint8_t)(kind[k] < 0 ? 0 : kind[k] > 7 ? 7 : kind[k]);
            s->ses_ms[k] = secs[k] > 0 ? (uint32_t)fminf(1440.0f * 60000.0f, secs[k] * 1000.0f + 0.5f) : 0;
            s->ses_laps[k] = (uint16_t)(laps[k] < 0 ? 0 : laps[k] > 1500 ? 1500 : laps[k]);
            if (kind[k] == 7) {
                s->race_laps = s->ses_laps[k];
                s->race_minutes = (uint16_t)fminf(1440.0f, secs[k] / 60.0f + 0.5f);
            }
        }
        if (n <= 0) {
            n = 1;
            s->ses_kind[0] = 7;
        }
        s->ses_n = (uint8_t)n;
        s->serial = (uint16_t)(race_active() ? race_session_serial(0) : 0);
    }
    for (k = 0; k < NET_RULES; k++) s->rule[k] = fminf(1.0e6f, fmaxf(-1.0e6f, settings_value(k_rule_key[k], 0)));
    s->rule_n = NET_RULES;
    s->start_type = (uint8_t)fminf(4, fmaxf(0, settings_value("Formation Lap", 3)));
    s->time_scale = (uint8_t)fminf(60, fmaxf(0, settings_value("RaceTimeScale", 1)));
    s->start_minute = (uint16_t)fminf(1439, fmaxf(0, settings_value("RaceStartingTime", 840)));
    s->flag_rules = (uint8_t)fminf(2, fmaxf(0, settings_value("Flag Rules", 2)));
    s->damage = (uint8_t)fminf(200, fmaxf(0, settings_value("Damage Multiplier", 50)));
    s->fuel_mult = (uint8_t)fminf(7, fmaxf(0, settings_value("Fuel Consumption Multiplier", 1)));
    s->tyre_mult = (uint8_t)fminf(7, fmaxf(0, settings_value("Tire Wear Multiplier", 1)));
    s->mech_fail = (uint8_t)fminf(2, fmaxf(0, settings_value("Failure Rate", 2)));
    s->fixed_upgrades = (uint8_t)(settings_value("Fixed Upgrades", 0) > 0.5f);
    s->fixed_setups = (uint8_t)(settings_value("Fixed Setups", 0) > 0.5f);
    s->parc_ferme = (uint8_t)(settings_value("ParcFerme", 0) > 0.5f);
    s->ai_strength = (uint8_t)fminf(120, fmaxf(0, settings_value("AI Driver Strength", 90)));
    for (k = 0; k < NET_AIDS; k++) s->aids[k] = (uint8_t)net_option(k_aid_key[k], 0);
    s->forced_view = (uint8_t)net_option("Forced Driving View", 0);
    s->fade_ms = (uint16_t)(net_option("Collision Fade Thresh", 0.7f) * 1000.0f + 0.5f);
    s->hz = (uint16_t)(own_hz() + 0.5f);
    if (net_option("Must Be Stopped", 1) > 0.5f) s->bits |= NET_SI_MUST_STOP;
    if (net_option("Allow Spectators", 1) > 0.5f) s->bits |= NET_SI_SPECTATORS;
    if (net_option("Allow Passengers", 1) > 0.5f) s->bits |= NET_SI_PASSENGERS;
    if (net_option("Allow Hotswaps", 0) > 0.5f) s->bits |= NET_SI_HOTSWAPS;
    if (net_option("Allow Spectator Chat", 1) > 0.5f) s->bits |= NET_SI_SPEC_CHAT;
    if (net_option("Allow Passenger Chat", 1) > 0.5f) s->bits |= NET_SI_PASS_CHAT;
    if (net_option("Allow AI Toggle", 0) > 0.5f) s->bits |= NET_SI_AI_TOGGLE;
    if (net_option("Driver Swap Setups", 1) > 0.5f) s->bits |= NET_SI_SWAP_SETUPS;
    if (g_pw_on) s->bits |= NET_SI_PASSWORD;
    /* step 5: a dedicated server (spec_multijoueur 5.2: the dedicated bit, +108 bit 0; the clients' /vote goes to it) */
    if (g_ded) s->bits |= NET_SI_DEDICATED;
    if (net_downloads_served()) s->bits |= NET_SI_AUTODOWNLOADS;
    if (net_option("Closed MP Qualify Sessions", 0) > 0.5f && s->session == 5) s->bits |= NET_SI_CLOSED;
    {
        int acc = (int)port_value(PORT_ACCEPT_PLATFORMS);
        if (acc & 1) s->bits |= NET_SI_ACCEPT_PC;
        if (acc & 2) s->bits |= NET_SI_ACCEPT_VITA;
        if (acc & 4) s->bits |= NET_SI_ACCEPT_ANDROID;
    }
    if (used_on()) s->bits |= NET_SI_USED_CARS;
    s->public_port = g_public_port;
    s->public_port6 = g_public_port6;
    memcpy(s->sid, g_sid, 8);
    {
        /* protocol 12: this host's public key (its signed record in the DHT; the players who join remember it by it) */
        const uint8_t *key = netfind_player_key();
        if (key) memcpy(s->key, key, 32);
    }
    {
        /* how the Internet reaches it: its hosting test's outcome (reachable: the router's opened ports or as it is; not
           reachable: a rendezvous through the DHT or an introducer) */
        NetGateResult gr;
        netgate_result(&gr);
        s->way = g_reach == 2 ? (gr.state == NETGATE_OPEN ? NET_WAY_ROUTER : NET_WAY_OPEN) : g_reach == 3 ? NET_WAY_CLOSED : NET_WAY_UNKNOWN;
        s->way6 = g_reach6 == 2 ? (gr.state6 == NETGATE_OPEN ? NET_WAY_ROUTER : NET_WAY_OPEN) : g_reach6 == 3 ? NET_WAY_CLOSED : NET_WAY_UNKNOWN;
    }
}

/* ---- the server ---- */

static void drop_peer(Peer *pe, const char *why, int announce);
static void cap_aids(void);
static void host_ride(Peer *pe, const NetEvent *e);
static void host_swap(Peer *pe, const NetEvent *e);
static void client_swap_in(const NetEvent *e);
static void decode_car(const NetCar *c, NetCarState *st);
static int sample_slot(int s, int car);
static int remote_pose(int index, double clock, AiRemote *o);
static void nc_peer_gone(const Peer *pe, const char *why);

static Peer *peer_by_addr(const PlatAddr *a) {
    int k;
    for (k = 0; g_peer && k < NET_PEERS; k++) {
        if (g_peer[k].on && addr_eq(&g_peer[k].addr, a)) return &g_peer[k];
    }
    return 0;
}

static Peer *peer_by_slot(int s) {
    int k;
    for (k = 0; g_peer && k < NET_PEERS; k++) {
        if (g_peer[k].on && g_peer[k].slot == s && s >= 0) return &g_peer[k];
    }
    return 0;
}

static int peers_on(void) {
    int k, n = 0;
    for (k = 0; g_peer && k < NET_PEERS; k++) n += g_peer[k].on;
    return n;
}

static void cookie_of(const PlatAddr *a, const uint8_t nonce[16], long bucket, uint8_t out[16]) {
    uint8_t m[1 + 16 + 2 + 16 + 8 + 1];
    int k;
    memset(m, 0, sizeof(m));
    m[0] = a->v6;
    memcpy(m + 1, a->ip, (size_t)na_len(a));
    m[17] = (uint8_t)a->port, m[18] = (uint8_t)(a->port >> 8);
    memcpy(m + 19, nonce, 16);
    for (k = 0; k < 8; k++) m[35 + k] = (uint8_t)((uint64_t)(int64_t)bucket >> (8 * k));
    for (k = 0; k < 2; k++) {
        uint64_t h;
        int b;
        m[43] = (uint8_t)k;
        h = net_siphash(g_secret, m, sizeof(m));
        for (b = 0; b < 8; b++) out[8 * k + b] = (uint8_t)(h >> (8 * b));
    }
}

/* The server's key pair for a join: its secret made from its own key, the cookie (the address, the client's nonce and the
   time bucket) and the client's public key, so that the JOIN finds it again with nothing kept (netauth.h). */
static void join_keys(const uint8_t cookie[16], const uint8_t client_pub[NETAUTH_KEY], uint8_t secret[NETAUTH_KEY], uint8_t pub[NETAUTH_KEY]) {
    uint8_t m[16 + NETAUTH_KEY];
    memcpy(m, cookie, 16);
    memcpy(m + 16, client_pub, NETAUTH_KEY);
    netauth_derive(g_kx_key, m, sizeof(m), secret);
    netauth_keypair(secret, pub);
}

/* The failures of an address (its IP: another port is the same machine). */
static int pwfail_slot(const PlatAddr *a, int make) {
    int k, old = 0;
    for (k = 0; k < PWFAIL_MAX; k++) {
        if (g_pwfail[k].fails > 0 && na_host_eq(&g_pwfail[k].host, a)) return k;
        if (g_pwfail[k].last < g_pwfail[old].last) old = k;
    }
    if (!make) return -1;
    memset(&g_pwfail[old], 0, sizeof(g_pwfail[old]));
    g_pwfail[old].host = *a;
    return old;
}

static double pw_wait_left(const PlatAddr *a, double now) {
    int k = pwfail_slot(a, 0);
    if (k < 0) return 0;
    /* An hour without a try forgets the failures. */
    if (now - g_pwfail[k].last > 3600.0 && now >= g_pwfail[k].until) {
        g_pwfail[k].fails = 0;
        return 0;
    }
    return now < g_pwfail[k].until ? g_pwfail[k].until - now : 0;
}

static void pw_failed(const PlatAddr *a, double now) {
    int k = pwfail_slot(a, 1);
    char t[64];
    g_pwfail[k].fails++;
    g_pwfail[k].last = now;
    addr_text(a, t, sizeof(t));
    if (g_pwfail[k].fails >= 3) {
        double wait = 10.0;
        int i;
        for (i = 3; i < g_pwfail[k].fails && wait < 900.0; i++) wait *= 2.0;
        if (wait > 900.0) wait = 900.0;
        g_pwfail[k].until = now + wait;
        say("net: %d bad passwords from %s: its next join waits %.0f s", g_pwfail[k].fails, t, wait);
    } else {
        say("net: a bad password from %s (%d)", t, g_pwfail[k].fails);
    }
}

static void pw_ok(const PlatAddr *a) {
    int k = pwfail_slot(a, 0);
    if (k >= 0) g_pwfail[k].fails = 0, g_pwfail[k].until = 0;
}

/* The client's sealed proof for the server's CHALLENGE: the password's key (Argon2id with the server's salt), its HMAC
   of the cookie, the nonces and both keys, sealed under the channel's key. Without a password typed, zeros (the server
   then refuses: "Bad password."). */
static void client_proof(const NetChallenge *c) {
    uint8_t key[NETAUTH_KEY], pkey[NETAUTH_KEY], proof[NETAUTH_PROOF], ad[32];
    memset(g_box_nonce, 0, sizeof(g_box_nonce));
    memset(g_box_mac, 0, sizeof(g_box_mac));
    memset(g_box, 0, sizeof(g_box));
    g_box_made = 1;
    if (g_ret_pw.on && now_s() > g_ret_pw.until) {
        netauth_wipe(&g_ret_pw, sizeof(g_ret_pw));
        g_ret_pw.on = 0;
    }
    if ((c->flags & NET_CH_PASSWORD) && !g_password[0] && g_ret_pw.on && memcmp(c->salt, g_ret_pw.salt, NETAUTH_SALT) == 0) {
        /* step 5's rest: the join again of the first server, proved with its password's key (no password typed) */
        memcpy(pkey, g_ret_pw.key, NETAUTH_KEY);
        say("net: the first server's password proved with its key, kept since this machine left it");
    } else if (!(c->flags & NET_CH_PASSWORD) || !g_password[0]) {
        if (c->flags & NET_CH_PASSWORD) say("net: the server asks a password and none was typed");
        return;
    } else {
        uint64_t t0 = thread_now_us();
        if (!netauth_password_key(g_password, c->salt, pkey)) {
            say("net: the password's key could not be made (no memory)");
            return;
        }
        say("net: the password's key made (Argon2id, %d KiB, %d passes, %.0f ms); the password sealed in the join, never sent",
            NETAUTH_ARGON_KIB, NETAUTH_ARGON_PASSES, (double)(thread_now_us() - t0) / 1000.0);
    }
    if (!netauth_channel(g_c_secret, c->pub, g_c_pub, c->pub, g_nonce, c->cookie, key)) {
        say("net: the server's key is not valid");
        netauth_wipe(pkey, sizeof(pkey));
        return;
    }
    if (port_on(PORT_MP_USED_CARS)) {
        g_upw.on = 1;
        memcpy(g_upw.salt, c->salt, NETAUTH_SALT);
        memcpy(g_upw.key, pkey, NETAUTH_KEY);
    }
    netauth_proof(pkey, c->cookie, g_nonce, g_c_pub, c->pub, proof);
    memcpy(ad, c->cookie, 16);
    memcpy(ad + 16, g_nonce, 16);
    plat_random(g_box_nonce, sizeof(g_box_nonce));
    netauth_seal(key, g_box_nonce, ad, proof, g_box_mac, g_box);
    netauth_wipe(pkey, sizeof(pkey));
    netauth_wipe(key, sizeof(key));
    netauth_wipe(proof, sizeof(proof));
}

static void refuse(const PlatAddr *to, int reason, const char *text) {
    NetRefuse r;
    uint8_t pl[NET_PAYLOAD];
    char a[64];
    r.reason = (uint8_t)reason;
    str_copy(r.text, sizeof(r.text), text);
    send_bare(g_sock, to, NET_REFUSE, pl, net_write_refuse(pl, NET_PAYLOAD, &r));
    addr_text(to, a, sizeof(a));
    say("net: join from %s refused: %s", a, text);
}

/* The ban list (spec_multijoueur 5.3, 13.6): UserData's bans.txt, "address unique-id name" a line (sub_5246C0); a joiner
   scores the matching dotted parts of the address (up to 4), +2 the same name, +2 the same profile number; 4 or more
   refuses him. */
static int banned(const PlatAddr *a, const char *name, uint16_t uid) {
    char path[PATH_CAP], *text, *line;
    int fd, n, hit = 0;
    snprintf(path, sizeof(path), "%s/UserData/bans.txt", plat_own_root(apps_root()));
    fd = plat_open(path, PLAT_O_READ);
    if (fd < 0) return 0;
    text = xmalloc(65537);
    n = plat_read(fd, text, 65536);
    plat_close(fd);
    text[n > 0 ? n : 0] = 0;
    for (line = text; line && *line && !hit;) {
        char *e = strchr(line, '\n'), ip[64], bname[64];
        int id = 0, score = 0, part = 0, got;
        if (e) *e = 0;
        bname[0] = 0;
        got = sscanf(line, "%63s %d %63[^\r\n]", ip, &id, bname);
        if (got >= 2) {
            unsigned d[4] = {0, 0, 0, 0};
            PlatAddr b6;
            if (!a->v6 && sscanf(ip, "%u.%u.%u.%u", &d[0], &d[1], &d[2], &d[3]) == 4) {
                while (part < 4 && d[part] == a->ip[part]) part++;
            } else if (a->v6 && na_host_parse(ip, &b6) && na_host_eq(&b6, a)) {
                /* (an IPv6 address: the whole of it, the game's file having only IPv4's numbers) */
                part = 4;
            }
            score = part + (got >= 3 && strcasecmp(bname, name) == 0 ? 2 : 0) + ((int16_t)uid == id ? 2 : 0);
            hit = score >= 4;
        }
        line = e ? e + 1 : 0;
    }
    free(text);
    return hit;
}

/* ---- the downloads' channel (netdl.h): FILES messages on the session's reliable layer ---- */

static void dl_log(const char *line) {
    say("%s", line);
}

static int dl_send(int peer, const uint8_t *pl, int n) {
    if (g_role == NET_ROLE_CLIENT) return peer == -1 && g_srv.token && send_rel(&g_srv, NET_FILES, pl, n);
    if (!g_peer || peer < 0 || peer >= NET_PEERS || !g_peer[peer].on) return 0;
    return send_rel(&g_peer[peer], NET_FILES, pl, n);
}

/* A bare datagram of the downloads' flow (netflow.h: NET_FDATA to a client, NET_FACK to the server): the connection's
   token, none of the reliable layer's numbers (its window and acknowledgements are the flow's own). 1 the socket took
   it. */
static int dl_raw(int peer, int type, const uint8_t *pl, int n) {
    uint8_t dg[NET_MTU];
    NetHeader h;
    Peer *p;
    if (n < 0 || n > NET_PAYLOAD) return 0;
    if (g_role == NET_ROLE_CLIENT) {
        if (peer != -1 || !g_srv.token) return 0;
        p = &g_srv;
    } else {
        if (!g_peer || peer < 0 || peer >= NET_PEERS || !g_peer[peer].on) return 0;
        p = &g_peer[peer];
    }
    memset(&h, 0, sizeof(h));
    h.version = NET_PROTOCOL;
    h.type = (uint8_t)type;
    h.token = p->token;
    h.len = (uint16_t)n;
    net_header_write(dg, &h);
    if (n > 0) memcpy(dg + NET_HEADER, pl, (size_t)n);
    if (g_sock < 0 || nat_wrap_send(g_sock, &p->addr, dg, NET_HEADER + n) <= 0) return 0;
    /* (the server's segments are sent by netdl's sender thread: the counts added atomically) */
    __atomic_add_fetch(&g_fl_out, 1, __ATOMIC_RELAXED);
    __atomic_add_fetch(&g_fl_bytes_out, (uint64_t)(NET_HEADER + n), __ATOMIC_RELAXED);
    return 1;
}

static int dl_room(int peer) {
    if (!g_peer || peer < 0 || peer >= NET_PEERS || !g_peer[peer].on) return 0;
    return NET_REL_WINDOW - netrel_pending(&g_peer[peer].conn);
}

/* What this machine has of an item of the server's (the track by its GDB, a car by its VEH: the catalogue's). */
static int dl_known(int kind, const char *name) {
    if (kind == NET_DL_TRACK) return apps_net_track_known(name);
    if (kind == NET_DL_VEHICLE) return apps_net_vehicle_known(name);
    return 0;
}

/* The server's items: its series, its track, the field's cars (its own, its AI, its clients'), offered to each joiner. */
static void dl_items_update(void) {
    char paths[NET_SLOTS][PATH_CAP];
    const char *pp[NET_SLOTS];
    const Rfm *rfm = apps_rfm();
    int s, n = 0;
    if (g_role != NET_ROLE_HOST) return;
    for (s = 0; s < NET_SLOTS; s++) {
        if (!g_slot[s].used || (g_slot[s].role & NET_VR_SPECTATOR)) continue;
        if (s == 0 && g_slot[s].local) str_copy(paths[n], sizeof(paths[n]), apps_vehicle_path());
        else if (!apps_net_vehicle_path(g_slot[s].veh, paths[n], sizeof(paths[n]))) continue;
        pp[n] = paths[n];
        n++;
    }
    netdl_host_items(rfm ? rfm->path : "", apps_track_path(), pp, n);
}

static void host_hello(const PlatAddr *from, const uint8_t *p, int n) {
    NetHello h;
    NetChallenge c;
    uint8_t pl[NET_PAYLOAD];
    if (!net_read_hello(p, n, &h)) {
        refused(__func__);
        return;
    }
    if (memcmp(h.identity, g_identity, 32) != 0) {
        refuse(from, NET_REFUSE_VERSION, "Incompatible game versions.");
        return;
    }
    memset(&c, 0, sizeof(c));
    memcpy(c.nonce, h.nonce, 16);
    cookie_of(from, h.nonce, (long)(now_s() / 10.0), c.cookie);
    {
        /* The server's key for this join (made again from the cookie at the JOIN), its salt and whether it asks a
           password (netauth.h). */
        uint8_t secret[NETAUTH_KEY];
        join_keys(c.cookie, h.pub, secret, c.pub);
        netauth_wipe(secret, sizeof(secret));
    }
    if (g_pw_on) {
        memcpy(c.salt, g_pw_salt, NETAUTH_SALT);
        c.flags = NET_CH_PASSWORD;
    }
    send_bare(g_sock, from, NET_CHALLENGE, pl, net_write_challenge(pl, NET_PAYLOAD, &c));
}

static void send_session(Peer *pe) {
    NetSession s;
    uint8_t pl[NET_PAYLOAD];
    memset(&s, 0, sizeof(s));
    build_si();
    s.token = pe->token;
    s.node = (uint8_t)pe->node;
    s.clock = race_clock();
    s.si = g_si;
    memcpy(s.skey, g_sess_pk, 32);
    if (!zero_bytes(pe->chan, NETAUTH_KEY)) {
        /* step 5: its reconnection secret, sealed under the join's channel key (the additional data: the cookie and its
           nonce); only its machine can open it */
        uint8_t ad[32], plain[32];
        memcpy(ad, pe->cookie, 16);
        memcpy(ad + 16, pe->join_nonce, 16);
        memset(plain, 0, sizeof(plain));
        memcpy(plain, pe->secret, 16);
        plat_random(s.box_nonce, sizeof(s.box_nonce));
        netauth_lock(pe->chan, s.box_nonce, ad, sizeof(ad), plain, sizeof(plain), s.box_mac, s.box);
        netauth_wipe(plain, sizeof(plain));
    }
    s.hold = (uint16_t)(g_hold_s <= 0 ? 0 : g_hold_s >= 3600 ? 3600 : (int)(g_hold_s + 0.5f));
    send_rel(pe, NET_SESSION, pl, net_write_session(pl, NET_PAYLOAD, &s));
}

/* ---- protocol 19: the cars in use (docs/MULTIPLAYER.md, "The cars in use"; ~MP Used Cars) ----
   The game's Unique Vehicle Check (spec_multijoueur 13.5) refuses a driver's car only once his track is loaded and his
   ready message read: he joined, loaded, then is sent away. The port's server with the check on says which cars its
   slots hold (the check's own list, host_ready: every car of the session, the AI's too) and whose; the client's vehicle
   list marks them and refuses one before LOAD CIRCUIT (apps.c). The server's check stays the game's, the last word when
   two drivers take one car at the same time. */

/* A held car's tag: its driver's player key (the one he proved at his join, back_slot's) hashed with the server's
   identifier, so that its driver knows his car and a list of one server says nothing of its drivers on another. */
static void used_tag(const uint8_t key[32], const uint8_t sid[8], uint8_t tag[8]) {
    uint8_t m[32], out[NETAUTH_KEY];
    memset(m, 0, sizeof(m));
    memcpy(m, "Open-rFactor cars in use", 24);
    memcpy(m + 24, sid, 8);
    netauth_derive(key, m, sizeof(m), out);
    memcpy(tag, out, 8);
    netauth_wipe(out, sizeof(out));
}

/* The server says its cars in use: Unique Vehicle Check on, and the port's choice. */
static int used_on(void) {
    return g_role == NET_ROLE_HOST && port_on(PORT_MP_USED_CARS) && net_option("Unique Vehicle Check", 0) > 0.5f;
}

/* The server's list as it last sent it (its serial moves on at each change). */
static struct {
    uint16_t serial;
    int n;
    NetUsedCar car[NET_USED_MAX];
    double t;
} g_usrv;

/* The cars the check compares a driver's VEH with: every used slot that has a VEH. */
static int used_build(NetUsedCar *car) {
    int s, n = 0;
    for (s = 0; s < NET_SLOTS && n < NET_USED_MAX; s++) {
        const Slot *sl = &g_slot[s];
        if (!sl->used || !sl->veh[0]) continue;
        memset(&car[n], 0, sizeof(car[n]));
        car[n].slot = (uint8_t)s;
        car[n].held = (uint8_t)(sl->held ? 1 : 0);
        if (sl->held && !zero_bytes(sl->pkey, 32)) used_tag(sl->pkey, g_sid, car[n].tag);
        str_copy(car[n].veh, sizeof(car[n].veh), sl->veh);
        str_copy(car[n].name, sizeof(car[n].name), sl->name);
        n++;
    }
    return n;
}

/* The parts of a list: reliable to a connection (pe), else bare to a list's query (its nonce). */
static void used_parts(const NetUsedCar *car, int n, uint32_t nonce, Peer *pe, int sock, const PlatAddr *to) {
    static NetUsed u;
    uint8_t pl[NET_PAYLOAD];
    int p, parts = n > 0 ? (n + NET_USED_PART - 1) / NET_USED_PART : 1;
    for (p = 0; p < parts; p++) {
        int c = n - p * NET_USED_PART, len;
        if (c > NET_USED_PART) c = NET_USED_PART;
        if (c < 0) c = 0;
        memset(&u, 0, sizeof(u));
        u.nonce = nonce;
        memcpy(u.sid, g_sid, 8);
        u.serial = g_usrv.serial;
        u.part = (uint8_t)p;
        u.parts = (uint8_t)parts;
        u.total = (uint8_t)n;
        u.count = (uint8_t)c;
        if (c) memcpy(u.car, car + p * NET_USED_PART, (size_t)c * sizeof(NetUsedCar));
        len = net_write_used(pl, NET_PAYLOAD, &u);
        if (len <= 0) return;
        if (pe) send_rel(pe, NET_USED, pl, len);
        else send_bare(sock, to, NET_USED, pl, len);
    }
}

/* The list made again: changed, its serial moves on and every connection gets it (the drivers still choosing their car
   on CLIENT TEAM SELECT, and those who may come back to it); only: a connection that gets it anyway (its acceptance). */
static void used_refresh(Peer *only) {
    static NetUsedCar car[NET_USED_MAX];
    int n, k, changed;
    if (!used_on() || !g_peer) return;
    n = used_build(car);
    changed = n != g_usrv.n || (n && memcmp(car, g_usrv.car, (size_t)n * sizeof(NetUsedCar)) != 0);
    if (changed) {
        g_usrv.serial++;
        g_usrv.n = n;
        if (n) memcpy(g_usrv.car, car, (size_t)n * sizeof(NetUsedCar));
        say("net: the cars in use: %d (list %u)", n, (unsigned)g_usrv.serial);
    }
    for (k = 0; k < NET_PEERS; k++) {
        Peer *pe = &g_peer[k];
        if (!pe->on || pe->closing || (!changed && pe != only)) continue;
        used_parts(g_usrv.car, g_usrv.n, 0, pe, -1, 0);
    }
}

static void used_frame(double now) {
    if (now - g_usrv.t < 0.5) return;
    g_usrv.t = now;
    used_refresh(0);
}

/* The client's: the list of one server (the row asked on the Join page, then the joined server's), complete, and the
   parts of the one being received. */
static struct {
    int have, n;
    uint8_t sid[8];
    uint32_t nonce; /* the bare answers' (the list's query), 0 none asked */
    PlatAddr from;  /* where the query went */
    NetUsedCar car[NET_USED_MAX];
    int rx_on, rx_serial, rx_parts, rx_total;
    uint8_t rx_got[NET_USED_PARTS];
    NetUsedCar rx[NET_USED_MAX];
} g_ucl;

static void used_forget(void) {
    memset(&g_ucl, 0, sizeof(g_ucl));
}

static void used_in(const NetUsed *u) {
    int p;
    if (memcmp(u->sid, g_ucl.sid, 8) != 0) return;
    if (!g_ucl.rx_on || u->serial != g_ucl.rx_serial || u->parts != g_ucl.rx_parts || u->total != g_ucl.rx_total) {
        g_ucl.rx_on = 1;
        g_ucl.rx_serial = u->serial;
        g_ucl.rx_parts = u->parts;
        g_ucl.rx_total = u->total;
        memset(g_ucl.rx_got, 0, sizeof(g_ucl.rx_got));
    }
    if (g_ucl.rx_got[u->part]) return;
    g_ucl.rx_got[u->part] = 1;
    /* (the reader keeps part x NET_USED_PART + count within total, at most NET_USED_MAX) */
    if (u->count) memcpy(g_ucl.rx + u->part * NET_USED_PART, u->car, (size_t)u->count * sizeof(NetUsedCar));
    for (p = 0; p < u->parts && g_ucl.rx_got[p]; p++) {
    }
    if (p < u->parts) return;
    g_ucl.have = 1;
    g_ucl.n = u->total;
    if (u->total) memcpy(g_ucl.car, g_ucl.rx, (size_t)u->total * sizeof(NetUsedCar));
    g_ucl.rx_on = 0;
    {
        char line[600];
        size_t at = (size_t)snprintf(line, sizeof(line), "net: the server's cars in use (list %u): %d", (unsigned)u->serial, u->total);
        for (p = 0; p < u->total && at < sizeof(line); p++)
            at += (size_t)snprintf(line + at, sizeof(line) - at, "%s %s (%s%s)", p ? "," : ":", g_ucl.car[p].veh, g_ucl.car[p].name,
                                   g_ucl.car[p].held ? ", held" : "");
        say("%s", line);
    }
}

/* This player's own car among them: his slot in the session, or a car held for him (its tag, his player key's). */
static int used_mine(const NetUsedCar *c) {
    const uint8_t *key = netfind_player_key();
    uint8_t tag[8];
    if (g_role == NET_ROLE_CLIENT && g_own_slot >= 0 && c->slot == g_own_slot) return 1;
    if (!c->held || !key || zero_bytes(c->tag, 8)) return 0;
    used_tag(key, g_ucl.sid, tag);
    return memcmp(tag, c->tag, 8) == 0;
}

void net_used_ask(int row) {
    NetQuery q;
    uint8_t pl[NET_PAYLOAD];
    if (row < 0 || row >= g_list_n || g_lsock < 0 || g_role != NET_ROLE_NONE) return;
    if (!g_ucl.have || memcmp(g_ucl.sid, g_list[row].si.sid, 8) != 0) {
        used_forget();
        memcpy(g_ucl.sid, g_list[row].si.sid, 8);
    }
    if (!port_on(PORT_MP_USED_CARS) || !(g_list[row].si.bits & NET_SI_USED_CARS) || g_list[row].version != NET_PROTOCOL ||
        !sid_set(g_list[row].si.sid))
        return;
    memset(&q, 0, sizeof(q));
    q.nonce = g_list_nonce;
    q.ask = NET_ASK_USED;
    g_ucl.nonce = g_list_nonce;
    g_ucl.from = g_list[row].qaddr;
    send_bare(g_lsock, &g_list[row].qaddr, NET_QUERY, pl, net_write_query(pl, NET_PAYLOAD, &q));
    say("net: \"%s\" asked for its cars in use", g_list[row].si.name);
}

int net_used_car(const char *veh, char *name, size_t cap) {
    int k;
    if (!port_on(PORT_MP_USED_CARS) || g_role != NET_ROLE_CLIENT || !g_ucl.have || !veh || !veh[0] ||
        memcmp(g_ucl.sid, g_si.sid, 8) != 0)
        return 0;
    for (k = 0; k < g_ucl.n; k++) {
        const NetUsedCar *c = &g_ucl.car[k];
        if (strcasecmp(c->veh, veh) != 0 || used_mine(c)) continue;
        if (name && cap) str_copy(name, cap, c->name);
        return 1;
    }
    return 0;
}

void net_used_line(char *out, size_t cap) {
    size_t at;
    int k;
    if (!cap) return;
    at = (size_t)snprintf(out, cap, "%s, %d car(s)", g_ucl.have ? "a list" : "no list", g_ucl.have ? g_ucl.n : 0);
    for (k = 0; g_ucl.have && k < g_ucl.n && at < cap; k++) {
        const NetUsedCar *c = &g_ucl.car[k];
        at += (size_t)snprintf(out + at, cap - at, "%s %s by %s%s%s", k ? "," : ":", c->veh, c->name, c->held ? " (held)" : "",
                               used_mine(c) ? " (this player's)" : "");
    }
}

static void host_join(const PlatAddr *from, const uint8_t *p, int n) {
    NetJoin j;
    uint8_t want[16];
    long bucket = (long)(now_s() / 10.0);
    Peer *pe;
    int k, back;
    if (!net_read_join(p, n, &j)) {
        refused(__func__);
        return;
    }
    cookie_of(from, j.nonce, bucket, want);
    if (memcmp(want, j.cookie, 16) != 0) {
        cookie_of(from, j.nonce, bucket - 1, want);
        if (memcmp(want, j.cookie, 16) != 0) {
            refused(__func__);
            return;
        }
    }
    pe = peer_by_addr(from);
    /* The same join again: its acceptance is already on its way (the reliable layer sends it again). */
    if (pe && memcmp(pe->join_nonce, j.nonce, 16) == 0) return;
    if (g_pw_on) {
        /* The password's proof (netauth.h): the channel's key from the server's join key pair (made again from the cookie)
           and the client's public key, the box opened, its HMAC compared with the one the server's Argon2id key gives.
           Three failures from an address, then a growing wait: "Bad password." meanwhile, nothing checked. */
        uint8_t secret[NETAUTH_KEY], spub[NETAUTH_KEY], key[NETAUTH_KEY], got[NETAUTH_PROOF], mine[NETAUTH_PROOF], ad[32];
        double now = now_s(), wait = pw_wait_left(from, now);
        int ok;
        if (wait > 0) {
            char t[64];
            addr_text(from, t, sizeof(t));
            say("net: a join from %s while it waits (%.0f s left): Bad password.", t, wait);
            refuse(from, NET_REFUSE_PASSWORD, "Bad password.");
            return;
        }
        join_keys(j.cookie, j.pub, secret, spub);
        memcpy(ad, j.cookie, 16);
        memcpy(ad + 16, j.nonce, 16);
        ok = netauth_channel(secret, j.pub, j.pub, spub, j.nonce, j.cookie, key) && netauth_open(key, j.box_nonce, ad, j.box_mac, j.box, got);
        if (ok) {
            netauth_proof(g_pw_key, j.cookie, j.nonce, j.pub, spub, mine);
            ok = netauth_equal(got, mine);
        }
        netauth_wipe(secret, sizeof(secret));
        netauth_wipe(key, sizeof(key));
        netauth_wipe(got, sizeof(got));
        netauth_wipe(mine, sizeof(mine));
        if (!ok) {
            pw_failed(from, now);
            refuse(from, NET_REFUSE_PASSWORD, "Bad password.");
            return;
        }
        pw_ok(from);
    }
    /* Another join from its address (the program started again): the old connection goes. */
    if (pe) drop_peer(pe, "joined again", 1);
    if (banned(from, j.name, j.unique_id)) {
        refuse(from, NET_REFUSE_BANNED, "You are banned from this server.");
        return;
    }
    /* step 5: a driver who comes back for the car the server's AI holds (his secret's proof, or his player key): his
       place is kept, the session's closing and the players' count do not refuse him */
    back = back_slot(&j);
    build_si();
    if (back < 0 && 1 + peers_on() >= (int)net_option("Max MP Players", 16)) {
        refuse(from, NET_REFUSE_FULL, "The game is full.");
        return;
    }
    if (j.spectator && net_option("Allow Spectators", 1) < 0.5f) {
        refuse(from, NET_REFUSE_CLOSED, "Spectators Disallowed");
        return;
    }
    if (back < 0 && (g_si.bits & NET_SI_CLOSED) && !(j.spectator && net_option("Spectators When Closed", 0) > 0.5f)) {
        refuse(from, NET_REFUSE_CLOSED, "Current session closed.");
        return;
    }
    for (k = 0; k < NET_PEERS && g_peer[k].on; k++) {
    }
    if (k == NET_PEERS) {
        refuse(from, NET_REFUSE_FULL, "The game is full.");
        return;
    }
    /* the platforms this server takes (~Accept Platforms, ticked at its creation): a filter of the list, and a refusal */
    if (j.platform >= 1 && j.platform <= 3 && !((int)port_value(PORT_ACCEPT_PLATFORMS) & (1 << (j.platform - 1)))) {
        refuse(from, NET_REFUSE_PLATFORM, "This server does not take this platform.");
        return;
    }
    pe = &g_peer[k];
    memset(pe, 0, sizeof(*pe));
    pe->on = 1;
    pe->fixed_serial = -2;
    pe->addr = *from;
    memcpy(pe->join_nonce, j.nonce, 16);
    do {
        plat_random(&pe->token, sizeof(pe->token));
    } while (pe->token == 0);
    netrel_init(&pe->conn, now_s());
    pe->node = g_next_node++;
    if (g_next_node > 104) g_next_node = 1;
    str_copy(pe->name, sizeof(pe->name), j.name);
    {
        /* protocol 12: the player remembered (netfind.h), its list socket's addresses kept only on the join's own host
           (a client names its own machine, never another) */
        PlatAddr la[2];
        int ln = 0;
        memset(la, 0, sizeof(la));
        if (!from->v6) {
            memcpy(la[ln].ip, j.list4, 4);
            la[ln].port = (unsigned short)(j.list4[4] << 8 | j.list4[5]);
            if (la[ln].port && na_host_eq(&la[ln], from)) ln++;
        } else {
            la[ln].v6 = 1;
            memcpy(la[ln].ip, j.list6, 16);
            la[ln].port = (unsigned short)(j.list6[16] << 8 | j.list6[17]);
            if (la[ln].port && na_host_eq(&la[ln], from)) ln++;
        }
        netfind_met(j.key, j.name, 0, la, ln);
    }
    pe->nation = j.nation;
    pe->platform = j.platform;
    pe->spectator = j.spectator;
    pe->uid = j.unique_id;
    pe->hz = j.hz;
    pe->slot = -1;
    pe->ride = -1;
    pe->joined = pe->last_car = now_s();
    pe->relay_t = now_s();
    plat_random(pe->secret, sizeof(pe->secret));
    pe->back = back + 1;
    {
        char a[64];
        addr_text(from, a, sizeof(a));
        say("net: %s (node %d, %s) joining from %s, its rate %u Hz (the cars to it at %.0f Hz at most)%s", pe->name, pe->node,
            pe->platform == 1 ? "PC" : "other", a, pe->hz, (double)hz_with(pe->hz), back >= 0 ? ", for his held car" : "");
    }
    {
        /* step 5: the channel's key of this join, kept for the connection (its half made again from the cookie) */
        uint8_t secret[NETAUTH_KEY], spub[NETAUTH_KEY];
        join_keys(j.cookie, j.pub, secret, spub);
        if (!netauth_channel(secret, j.pub, j.pub, spub, j.nonce, j.cookie, pe->chan)) memset(pe->chan, 0, sizeof(pe->chan));
        netauth_wipe(secret, sizeof(secret));
        memcpy(pe->cookie, j.cookie, 16);
        /* its player key, proved by its signature of this join (zeros: none proved) */
        if (mg_key_proved(&j)) memcpy(pe->pkey, j.key, 32);
    }
    send_session(pe);
    /* protocol 19: the cars in use, for its vehicle choice (CLIENT TEAM SELECT) */
    used_refresh(pe);
    /* The session's files offered once it is accepted (after its password: nothing before it, netdl.h). */
    netdl_host_offer((int)(pe - g_peer));
}

static void broadcast_rel(int type, const uint8_t *pl, int n, const Peer *except) {
    int k;
    for (k = 0; g_peer && k < NET_PEERS; k++) {
        Peer *pe = &g_peer[k];
        if (!pe->on || pe == except || !pe->ready || pe->closing) continue;
        send_rel(pe, type, pl, n);
    }
}

static void system_message(const char *text);

static void co_take(Slot *sl, const NetVehicle *v);

static void host_own_drivers(int s);

static void send_vehicle_all(int s, const Peer *except) {
    NetVehicle v;
    uint8_t pl[NET_PAYLOAD];
    vehicle_of(s, &v);
    co_take(&g_slot[s], &v);
    g_slot[s].gpit = v.pit;
    g_slot[s].gspot = v.spot;
    broadcast_rel(NET_VEHICLE, pl, net_write_vehicle(pl, NET_PAYLOAD, &v), except);
    if (g_role == NET_ROLE_HOST && s == g_host_own) host_own_drivers(s);
}

/* The server's garages (spec_multijoueur 8.10): a car's garage found or changed since its record went (the host's player
   searched at its first placement, the race's search again, a car added) goes again to every client. */
static void host_garage_watch(void) {
    int s;
    for (s = 0; s < NET_SLOTS; s++) {
        int pit, spot;
        if (!g_slot[s].used || (g_slot[s].role & NET_VR_SPECTATOR)) continue;
        slot_garage(s, &pit, &spot);
        if (pit == g_slot[s].gpit && spot == g_slot[s].gspot) continue;
        send_vehicle_all(s, 0);
        say("net: slot %d (%s): garage %d/%d sent", s, g_slot[s].name, pit, spot);
    }
}

static void send_session_ev(Peer *only);
static void send_event(Peer *only, NetEvent *e);
static void host_control(double now, Peer *only);
static void host_grid(Peer *only);
static void host_standings(double now, Peer *only);
static void host_weather(Peer *only);
static void host_hubs(Peer *only);
static uint32_t stamp_ms(double t);

/* A client's car joins the session (spec_multijoueur 8.2): its slot, its car added to the field as a remote car, the
   verify with every car's laps, every vehicle record to it and its own to the others. */
static void host_ready(Peer *pe, const uint8_t *p, int n) {
    NetReady r;
    NetVerify v;
    NetVehicle vh;
    uint8_t pl[NET_PAYLOAD];
    int e, ai, s, k, vs;
    char line[160];
    if (!net_read_ready(p, n, &r)) {
        refused(__func__);
        return;
    }
    memset(&v, 0, sizeof(v));
    v.slot = 255;
    v.clock = race_clock();
    if (pe->slot >= 0) return;
    pe->ready = 1;
    str_copy(pe->rveh, sizeof(pe->rveh), r.veh);
    memcpy(pe->rcode, r.upgrade, 8);
    /* step 5: a driver back for his held car takes it as a hot swap's co-driver does (below, back_ready) */
    if (pe->back && back_ready(pe)) return;
    if (r.spectator || pe->spectator) {
        /* A spectator: no slot, every car and the session's messages (spec_multijoueur 6.1). */
        pe->spectator = 1;
        send_rel(pe, NET_VERIFY, pl, net_write_verify(pl, NET_PAYLOAD, &v));
        /* Every car's record, as the game's nodes all have every slot's (a spectator watches every car and may ride one). */
        for (k = 0; k < NET_SLOTS; k++) {
            if (!g_slot[k].used) continue;
            vehicle_of(k, &vh);
            send_rel(pe, NET_VEHICLE, pl, net_write_vehicle(pl, NET_PAYLOAD, &vh));
        }
        send_session_ev(pe);
        host_control(now_s(), pe);
        host_weather(pe);
        /* protocol 20: every car's hubs as they stand (he watches every car) */
        host_hubs(pe);
        mg_name_send(pe);
        say("net: %s has joined as a spectator", pe->name);
        snprintf(line, sizeof(line), "%s has entered the game.", pe->name);
        system_message(line);
        admin_by_key(pe);
        return;
    }
    /* No slot in the race (sub_531170): "Not Ready In Time For Race". */
    if (race_session_is_race()) {
        v.why = 1;
        send_rel(pe, NET_VERIFY, pl, net_write_verify(pl, NET_PAYLOAD, &v));
        say("net: %s: Not Ready In Time For Race", pe->name);
        return;
    }
    /* Unique Vehicle Check (spec_multijoueur 13.5). */
    if (net_option("Unique Vehicle Check", 0) > 0.5f) {
        for (s = 0; s < NET_SLOTS; s++) {
            if (g_slot[s].used && strcasecmp(g_slot[s].veh, r.veh) == 0) {
                NetBye b = {5, "Unique Vehicle Check"};
                send_rel(pe, NET_BYE, pl, net_write_bye(pl, NET_PAYLOAD, &b));
                pe->closing = 1;
                pe->close_at = now_s() + 2.0;
                return;
            }
        }
    }
    e = apps_net_entry_add(r.veh, pe->name, r.upgrade);
    /* A car of the session from now on (Add AI's way: its results' entry with it). */
    ai = e >= 0 ? race_add_ai() : -1;
    if (ai < 0) {
        /* "Server Does Not Recognize Vehicle" (spec_multijoueur 13.5). */
        NetBye b = {5, "Server Does Not Recognize Vehicle"};
        send_rel(pe, NET_BYE, pl, net_write_bye(pl, NET_PAYLOAD, &b));
        pe->closing = 1;
        pe->close_at = now_s() + 2.0;
        say("net: %s's vehicle %s not added (%s)", pe->name, r.veh, e < 0 ? "not installed" : "the field is full");
        return;
    }
    ai_set_remote(ai, 1);
    vs = ai_slot(ai);
    s = vs > 0 && vs < NET_SLOTS ? slot_free_for(vs) : -1;
    if (s <= 0 || s >= NET_SLOTS) {
        ai_boot(ai);
        return;
    }
    if (race_net_delay_graphics() && race_net_temp_body() > 0) {
        /* Delay Vehicle Graphics (sub_480B90): shown with the temporary vehicle until the monitor or the next session. */
        ai_net_temp_body(ai, race_net_temp_body());
        say("net: %s's car shown with the temporary vehicle meanwhile (Delay Vehicle Graphics)", pe->name);
    }
    slot_clear(s);
    g_slot[s].used = 1;
    g_slot[s].node = pe->node;
    g_slot[s].ai = ai;
    g_slot[s].vslot = vs;
    g_slot[s].role = 0;
    str_copy(g_slot[s].name, sizeof(g_slot[s].name), pe->name);
    str_copy(g_slot[s].veh, sizeof(g_slot[s].veh), r.veh);
    str_copy(g_slot[s].skin, sizeof(g_slot[s].skin), r.skin);
    memcpy(g_slot[s].upgrade, r.upgrade, 8);
    g_slot[s].nation = pe->nation;
    g_slot[s].uid = pe->uid;
    memcpy(g_slot[s].secret, pe->secret, 16);
    memcpy(g_slot[s].pkey, pe->pkey, 32);
    pe->slot = s;
    pe->last_car = now_s();
    host_slots();
    dl_items_update();
    v.slot = (uint8_t)s;
    for (k = 0; k < NET_SLOTS && v.count < NET_SLOTS; k++) {
        if (!g_slot[k].used) continue;
        vehicle_of(k, &vh);
        v.car_slot[v.count] = (uint8_t)k;
        v.laps[v.count] = vh.laps;
        v.time_ms[v.count] = vh.time_ms;
        v.count++;
    }
    send_rel(pe, NET_VERIFY, pl, net_write_verify(pl, NET_PAYLOAD, &v));
    for (k = 0; k < NET_SLOTS; k++) {
        if (!g_slot[k].used || k == s) continue;
        vehicle_of(k, &vh);
        send_rel(pe, NET_VEHICLE, pl, net_write_vehicle(pl, NET_PAYLOAD, &vh));
    }
    /* Its own record too (the game sends every node the joiner's, sub_530560): its garage as this server searched it. */
    send_vehicle_all(s, 0);
    send_session_ev(pe);
    mg_name_send(pe);
    host_control(now_s(), pe);
    host_grid(pe);
    /* The standings as they stand (sent to the others at their last change only): until 1 December 2026 a joiner kept its
       own order until the next change. */
    host_standings(now_s(), pe);
    host_weather(pe);
    /* protocol 20: every car's hubs as they stand */
    host_hubs(pe);
    {
        int gp, gs;
        slot_garage(s, &gp, &gs);
        say("net: %s(%d) %s has joined as a participant, vehicle %s, upgrade code %02x%02x%02x%02x %02x%02x%02x%02x, garage %d/%d", pe->name, s,
            "(remote car)", r.veh, r.upgrade[0], r.upgrade[1], r.upgrade[2], r.upgrade[3], r.upgrade[4], r.upgrade[5], r.upgrade[6], r.upgrade[7], gp, gs);
    }
    snprintf(line, sizeof(line), "%s has entered the game.", pe->name);
    system_message(line);
    admin_by_key(pe);
    /* sub_530820: a joiner after the qualifying order was edited. */
    if (g_grid_edited) system_message("New client joined after qualifying positions were manually edited.  Please re-check qualifying order!");
    /* A driver coming back (sub_530820): the same name, Unique ID, VEH and upgrade code get his laps back. */
    for (k = g_gone_n - 1; k >= 0; k--) {
        if (strcmp(g_gone[k].name, pe->name) != 0) continue;
        if (g_gone[k].uid == pe->uid && strcasecmp(g_gone[k].veh, r.veh) == 0 && memcmp(g_gone[k].upgrade, r.upgrade, 8) == 0) {
            ai_remote_laps(ai, g_gone[k].laps);
            snprintf(line, sizeof(line), "%s returned with matching vehicle/upgrades: restoring score (%d laps)", pe->name, g_gone[k].laps);
        } else {
            snprintf(line, sizeof(line), "%s may have returned with a different vehicle or upgrades (all session joins recorded)", pe->name);
        }
        system_message(line);
        g_gone[k] = g_gone[--g_gone_n];
        break;
    }
}

/* The file check (spec_multijoueur 13.2-13.4; the port's SHA-256 in place of the game's salted sums): the server's own
   sums of the same files; a mismatch is announced and handled by Mismatch Response. */
static int file_sums(NetCheck *c, const char *veh_file);

static void host_check(Peer *pe, const uint8_t *p, int n) {
    NetCheck got, mine;
    char line[160];
    int k, j, bad = 0;
    static const char *const kind_name[] = {"", "GDB", "rFm", "vehicle", "HDV", "tyres", "engine", "gears", "terrain", "SCN", "AIW"};
    if (!net_read_check(p, n, &got) || pe->slot < 0) {
        refused(__func__);
        return;
    }
    file_sums(&mine, g_slot[pe->slot].veh);
    for (k = 0; k < got.count; k++) {
        int found = 0;
        for (j = 0; j < mine.count; j++) {
            if (mine.kind[j] != got.kind[k]) continue;
            found = 1;
            if (memcmp(mine.sha[j], got.sha[k], 32) != 0) {
                int resp = (int)net_option("Mismatch Response", 1);
                const char *what = got.kind[k] < (int)(sizeof(kind_name) / sizeof(kind_name[0])) ? kind_name[got.kind[k]] : "file";
                bad++;
                snprintf(line, sizeof(line), "%s \"%s\" mismatch%s", pe->name, what,
                         resp == 0 ? ": server allows mismatches" : resp == 3 ? ": will be kicked from qualifying or race" : ": will be kicked from race");
                if (net_option("Report Mismatches", 3) > 0.5f) system_message(line);
                if (resp == 2 || (resp >= 1 && race_session_is_race())) {
                    NetBye b = {5, "Mismatch Detected"};
                    uint8_t pl[NET_PAYLOAD];
                    send_rel(pe, NET_BYE, pl, net_write_bye(pl, NET_PAYLOAD, &b));
                    pe->closing = 1;
                    pe->close_at = now_s() + 2.0;
                }
            }
        }
        (void)found;
    }
    say("net: %s's file check: %d sums, %d mismatch(es)", pe->name, got.count, bad);
}

/* ---- files' sums (SHA-256 of whole files through plat.h: the mod archives' members as files) ---- */

static int sha_file(const char *path, uint8_t out[32]) {
    NetSha256 h;
    uint8_t buf[16384];
    int fd = plat_open(path, PLAT_O_READ), n;
    if (fd < 0) return 0;
    net_sha256_init(&h);
    while ((n = plat_read(fd, buf, sizeof(buf))) > 0) net_sha256_add(&h, buf, (size_t)n);
    plat_close(fd);
    net_sha256_end(&h, out);
    return 1;
}

static int file_sums(NetCheck *c, const char *veh_file) {
    const char *gdb = apps_track_path();
    const Rfm *rfm;
    memset(c, 0, sizeof(*c));
    if (gdb && gdb[0] && sha_file(gdb, c->sha[c->count])) c->kind[c->count++] = 1;
    rfm = apps_rfm();
    if (rfm && rfm->path[0] && sha_file(rfm->path, c->sha[c->count])) c->kind[c->count++] = 2;
    if (veh_file && veh_file[0]) {
        /* The vehicle: its VEH among the installed (the client's choice, by name). */
        const char *mine = apps_vehicle_path();
        char b[NET_VEH_MAX + 1];
        base_name(mine, b, sizeof(b));
        if (strcasecmp(b, veh_file) == 0 && sha_file(mine, c->sha[c->count])) c->kind[c->count++] = 3;
    }
    return c->count;
}

/* ---- events, chat, commands ---- */

static void chat_keep(const char *line) {
    if (g_chat_n == CHAT_LINES) {
        memmove(g_chat[0], g_chat[1], sizeof(g_chat[0]) * (CHAT_LINES - 1));
        g_chat_n--;
    }
    str_copy(g_chat[g_chat_n++], sizeof(g_chat[0]), line);
}

int net_chat_line(int i, char *out, size_t cap) {
    if (i < 0 || i >= g_chat_n) return 0;
    str_copy(out, cap, g_chat[g_chat_n - 1 - i]);
    return 1;
}

static void show(const char *line) {
    chat_keep(line);
    race_chat_show(line, net_option("Allow Chat In Car", 1) > 0.5f);
    say("net chat: %s", line);
}

/* A system message of the server (class 5): shown here and sent to every client. */
static void system_message(const char *text) {
    NetChat c;
    uint8_t pl[NET_PAYLOAD];
    show(text);
    if (g_role != NET_ROLE_HOST) return;
    c.from = 255;
    c.to = 255;
    str_copy(c.text, sizeof(c.text), text);
    broadcast_rel(NET_CHAT, pl, net_write_chat(pl, NET_PAYLOAD, &c), 0);
}

static const char *slot_name(int s) {
    if (s == NET_SC_SLOT && !g_slot[s].used) return "Safety Car";
    return s >= 0 && s < NET_SLOTS && g_slot[s].used ? g_slot[s].name : "?";
}

/* The slash commands (spec_multijoueur 4.3) typed on this machine; 1 handled here (not sent). */
static int command_local(const char *text) {
    char line[160];
    if (strncasecmp(text, "/ping", 5) == 0) {
        if (g_role == NET_ROLE_CLIENT)
            snprintf(line, sizeof(line), "Ping: %dms (Best: %dms)", (int)(g_rtt * 1000.0f + 0.5f), (int)(g_rtt_best * 1000.0f + 0.5f));
        else
            snprintf(line, sizeof(line), "Ping: 0ms (Best: 0ms)");
        show(line);
        return 1;
    }
    if (strncasecmp(text, "/vote", 5) == 0 || strncasecmp(text, "/callvote", 9) == 0) {
        /* Votes only with a dedicated server (spec_multijoueur 5.2: rFactor.exe's sub_52DD70 looks at the server
           information's dedicated bit); with one, the command goes to it (sealed, as every command). */
        if (g_role == NET_ROLE_CLIENT && (g_si.bits & NET_SI_DEDICATED)) return 0;
        show("Voting not available on non-dedicated servers");
        return 1;
    }
    if (strcasecmp(text, "/mykey") == 0) {
        /* step 5 (the port's): this machine's player key, for a server's admin_keys.txt (its public half only) */
        const uint8_t *key = netfind_player_key();
        char hx[65];
        if (!key || zero_bytes(key, 32)) {
            show(port_tr("No player key on this machine."));
        } else {
            hex_text(key, 32, hx);
            snprintf(line, sizeof(line), port_tr("Your player key: %s"), hx);
            show(line);
        }
        return 1;
    }
    if (strncasecmp(text, "/set ", 5) == 0) {
        char what[16];
        int v = 0;
        /* The game's /set upload and /set download (spec_multijoueur 4.3: the declared rates, 10.1): taken, without any
           effect (the modern network measures the line, ~MP Net Rate), and said in the log. */
        if (sscanf(text + 5, "%15s %d", what, &v) == 2 && (strcasecmp(what, "upload") == 0 || strcasecmp(what, "download") == 0)) {
            say("net: \"/set %s %d\" ignored: no declared connection, the modern network measures the line (~MP Net Rate %.0f Hz)", what, v,
                (double)own_hz());
            return 1;
        }
        return 0;
    }
    return 0;
}

/* A line to one client (from the server), or shown here for the host's own player. */
static void reply(Peer *to, const char *line) {
    uint8_t pl[NET_PAYLOAD];
    if (to) {
        NetChat c;
        memset(&c, 0, sizeof(c));
        c.from = 255;
        c.to = (uint8_t)to->node;
        str_copy(c.text, sizeof(c.text), line);
        send_rel(to, NET_CHAT, pl, net_write_chat(pl, NET_PAYLOAD, &c));
    } else {
        show(line);
    }
}

/* A client's administrator level in its vehicle record's role (NET_VR_ADMIN: the monitor's Monitor Admin Postfix). */
static void admin_role(Peer *pe) {
    int s = pe ? pe->slot : -1;
    if (s < 0 || s >= NET_SLOTS || !g_slot[s].used) return;
    g_slot[s].role = (g_slot[s].role & ~NET_VR_ADMIN) | (pe->admin ? NET_VR_ADMIN : 0);
    send_vehicle_all(s, 0);
}

/* A slot named in a command: its number (0..104), else the driver's name (the rest of the line from there). */
static int slot_named(const char *arg) {
    char *end;
    long v;
    int s;
    while (*arg == ' ') arg++;
    if (!*arg) return -1;
    v = strtol(arg, &end, 10);
    if (end != arg && (*end == 0 || *end == ' ') && v >= 0 && v < NET_SLOTS) return g_slot[v].used ? (int)v : -1;
    for (s = 0; s < NET_SLOTS; s++) {
        if (g_slot[s].used && strcasecmp(g_slot[s].name, arg) == 0) return s;
    }
    return -1;
}

/* An event of the administrator for a slot's car: to the machine that drives it (or to every machine: all). */
static void admin_event(int s, NetEvent *e, int all) {
    Peer *pe;
    e->slot = (uint8_t)s;
    e->stamp_ms = stamp_ms(race_clock());
    if (all) {
        send_event(0, e);
        return;
    }
    pe = peer_by_slot(s);
    if (pe) send_event(pe, e);
}

static int command_admin(const char *text, Peer *from);

/* A slot's penalty mass (sub_526630, on every machine): kept for the slot (a new session's cars take it again,
   mass_watch), given to its car here (the machine's own car's physics, a field car's shown mass), written in the results
   and said: "<kg> kg penalty mass applied to <name>" (lb with Measurement Units 1). */
static void mass_put(int s) {
    Slot *sl = &g_slot[s];
    int own = (g_role == NET_ROLE_HOST && s == g_host_own) || s == g_own_slot;
    if (own) {
        phys_set_ballast((float)sl->ballast, 1);
        ai_player_ballast((float)sl->ballast);
        results_car_ballast(0, (float)sl->ballast);
        sl->bal_ai = -1;
    } else if (sl->ai >= 0) {
        ai_set_ballast(sl->ai, (float)sl->ballast);
        results_car_ballast(ai_slot(sl->ai), (float)sl->ballast);
        sl->bal_ai = sl->ai;
    } else {
        return;
    }
    sl->bal_serial = (int)race_session_serial(0);
    say("net: slot %d (%s): penalty mass %d kg on %s (its car's penalty mass now %.1f kg)", s, slot_name(s), sl->ballast,
        own ? "this machine's own car" : "the shown car", own ? (double)phys_ballast() : (double)ai_ballast(sl->ai));
}

static void mass_apply(int s, int kg) {
    char line[160];
    if (s < 0 || s >= NET_SLOTS || !g_slot[s].used) return;
    g_slot[s].ballast = kg;
    if (race_active()) mass_put(s);
    if (settings_value("Measurement Units", 0.0f) == 1.0f)
        snprintf(line, sizeof(line), "%.1f %s %s %s", kg * 2.205375731937313, lang_tr("lb"), lang_tr("penalty mass applied to"), slot_name(s));
    else
        snprintf(line, sizeof(line), "%.1f %s %s %s", (double)kg, lang_tr("kg"), lang_tr("penalty mass applied to"), slot_name(s));
    show(line);
}

/* Each frame: the results' drivers of a car this machine shows are its record's (the participant, then its co-drivers:
   the vehicle's drivers of the game, sub_532CE0), not the names its VEH lists; given again whenever its entry holds
   others (a new session's entry, a driver change, the car's entry moved to another field car by a swap). Until 1
   December 2026 a cache per slot (the names and the session) skipped the entry of a car the old driver's machine shows
   after handing it over: that entry took the player's drivers (results_car_take), the old driver's name first. */
static void results_names_watch(void) {
    int s;
    if (!race_active()) return;
    for (s = 0; s < NET_SLOTS; s++) {
        Slot *sl = &g_slot[s];
        char names[4][64];
        int n = 0, k, rs;
        if (!sl->used || sl->ai < 0 || sl->local || (sl->role & NET_VR_SPECTATOR) || !sl->name[0]) continue;
        str_copy(names[n++], sizeof(names[0]), sl->name);
        for (k = 0; k < sl->co_n && n < 4; k++) str_copy(names[n++], sizeof(names[0]), sl->co_name[k]);
        rs = ai_slot(sl->ai);
        if (rs < 0 || results_drivers_same(rs, (const char (*)[64])names, n)) continue;
        results_drivers(rs, (const char (*)[64])names, n, 0);
        say("net: slot %d (%s): its results' drivers on this machine: %s%s%s%s%s%s%s (field car %d)", s, sl->name, names[0], n > 1 ? ", " : "",
            n > 1 ? names[1] : "", n > 2 ? ", " : "", n > 2 ? names[2] : "", n > 3 ? ", " : "", n > 3 ? names[3] : "", sl->ai);
    }
}

/* Each frame: a slot with a penalty mass whose car changed (a new session's field, a car loaded again) takes it again. */
static void mass_watch(void) {
    int s;
    if (!race_active()) return;
    for (s = 0; s < NET_SLOTS; s++) {
        Slot *sl = &g_slot[s];
        int own = (g_role == NET_ROLE_HOST && s == g_host_own) || s == g_own_slot;
        if (!sl->used || sl->ballast <= 0) continue;
        if (sl->bal_serial == (int)race_session_serial(0) && sl->bal_ai == (own ? -1 : sl->ai)) continue;
        mass_put(s);
    }
}

/* /batch <file> (spec_multijoueur 4.3): the commands of a file of the profile's folder, one a line (an administrator's
   or the host's; "Must be administrator to run batch commands"). The name is a plain file name: no folder, no "..". */
static void command_batch(const char *name, Peer *from) {
    char path[PATH_CAP], *text, *line;
    int fd, n, run = 0;
    while (*name == ' ') name++;
    if (!name[0] || strchr(name, '/') || strchr(name, '\\') || strchr(name, ':') || strstr(name, "..") || strlen(name) > 64) {
        reply(from, "batch: a file name of the profile's folder");
        return;
    }
    snprintf(path, sizeof(path), "%s/%s", g_profile_dir, name);
    fd = plat_open(path, PLAT_O_READ);
    if (fd < 0) {
        reply(from, "batch: file not found");
        return;
    }
    text = xmalloc(16385);
    n = plat_read(fd, text, 16384);
    plat_close(fd);
    text[n > 0 ? n : 0] = 0;
    for (line = text; line && *line && run < 128;) {
        char *e = strchr(line, '\n');
        size_t l;
        if (e) *e = 0;
        l = strlen(line);
        while (l > 0 && (line[l - 1] == '\r' || line[l - 1] == ' ')) line[--l] = 0;
        if (line[0] == '/' && strncasecmp(line, "/batch", 6) != 0 && net_text_ok(line, NET_CHAT_MAX)) {
            command_admin(line, from);
            run++;
        }
        line = e ? e + 1 : 0;
    }
    free(text);
    say("net: batch %s: %d command(s)", name, run);
}

/* ---- step 5: the administrators by a key (the port's; docs/MULTIPLAYER.md "Step 5: what is built"; manual
   "Multiplayer: the server that moves and the driver who comes back") ----

   The game's administrators come by a password (spec_multijoueur 5.1: /admin, now sealed, NET_SEAL). The port's: the
   server's profile folder may hold admin_keys.txt, a line a key: "super" or "admin", the player key's 64 hexadecimal
   digits (as /mykey shows it on the player's machine), then a name ('#' a comment). A driver whose join proved one of
   these keys (his player key's signature, netfind_player_sign; the private half never leaves his machine) is that
   administrator at once, without a password. The super-administrator or the host gives a connected driver's key a right
   with /adminkey <name> [admin|super|none], written to the file. The list goes to the backup with the server's state:
   the rights survive a migration (the machine that takes the server keeps them for the session, its own file untouched). */
#define AKEY_MAX 32
typedef struct AKey {
    uint8_t level, key[32];
    char name[NET_NAME_MAX + 1];
} AKey;
static AKey g_akey[AKEY_MAX];
static int g_akey_n, g_akey_file;

static int hex_bytes(const char *h, uint8_t *out, int n) {
    int k;
    for (k = 0; k < 2 * n; k++) {
        int c = h[k], v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
        if (v < 0) return 0;
        if (k & 1) out[k / 2] = (uint8_t)(out[k / 2] | v);
        else out[k / 2] = (uint8_t)(v << 4);
    }
    return 1;
}

static void hex_text(const uint8_t *b, int n, char *out) {
    static const char d[] = "0123456789abcdef";
    int k;
    for (k = 0; k < n; k++) {
        out[2 * k] = d[b[k] >> 4];
        out[2 * k + 1] = d[b[k] & 15];
    }
    out[2 * n] = 0;
}

/* admin_keys.txt read at the server's opening (its lines bounded: 32 keys, 16 KiB). */
static void akeys_load(void) {
    char path[PATH_CAP], *text, *line;
    int fd, n, bad = 0;
    g_akey_n = 0;
    g_akey_file = 1;
    if (!g_profile_dir[0]) return;
    snprintf(path, sizeof(path), "%s/admin_keys.txt", g_profile_dir);
    fd = plat_open(path, PLAT_O_READ);
    if (fd < 0) return;
    text = xmalloc(16385);
    n = plat_read(fd, text, 16384);
    plat_close(fd);
    text[n > 0 ? n : 0] = 0;
    for (line = text; line && *line;) {
        char *e = strchr(line, '\n'), *p = line, *q;
        AKey a;
        size_t l;
        if (e) *e = 0;
        l = strlen(line);
        while (l > 0 && (line[l - 1] == '\r' || line[l - 1] == ' ' || line[l - 1] == '\t')) line[--l] = 0;
        while (*p == ' ' || *p == '\t') p++;
        memset(&a, 0, sizeof(a));
        if (strncasecmp(p, "super", 5) == 0 && (p[5] == ' ' || p[5] == '\t')) a.level = 2;
        else if (strncasecmp(p, "admin", 5) == 0 && (p[5] == ' ' || p[5] == '\t')) a.level = 1;
        if (a.level) {
            p += 5;
            while (*p == ' ' || *p == '\t') p++;
            for (q = p; *q && *q != ' ' && *q != '\t'; q++) {}
            if (q - p == 64 && hex_bytes(p, a.key, 32) && !zero_bytes(a.key, 32) && g_akey_n < AKEY_MAX) {
                while (*q == ' ' || *q == '\t') q++;
                str_copy(a.name, sizeof(a.name), q);
                if (!net_text_ok(a.name, NET_NAME_MAX)) a.name[0] = 0;
                g_akey[g_akey_n++] = a;
            } else {
                bad++;
            }
        } else if (*p && *p != '#') {
            bad++;
        }
        line = e ? e + 1 : 0;
    }
    free(text);
    say("net: admin_keys.txt: %d administrator key(s)%s", g_akey_n, bad ? ", some lines not read" : "");
}

static void akeys_save(void) {
    char path[PATH_CAP], hx[65], *out;
    size_t at = 0, cap = 512 + (size_t)AKEY_MAX * (80 + NET_NAME_MAX);
    int k;
    if (!g_akey_file || !g_profile_dir[0]) return;
    out = xmalloc(cap);
    at += (size_t)snprintf(out, cap,
                           "# Open-rFactor: this server's administrators by their player key (a player's /mykey shows his).\r\n"
                           "# A line: super or admin, the key's 64 hexadecimal digits, a name.\r\n");
    for (k = 0; k < g_akey_n && at < cap; k++) {
        hex_text(g_akey[k].key, 32, hx);
        at += (size_t)snprintf(out + at, cap - at, "%s %s %s\r\n", g_akey[k].level == 2 ? "super" : "admin", hx, g_akey[k].name);
    }
    snprintf(path, sizeof(path), "%s/admin_keys.txt", g_profile_dir);
    if (!write_file(path, out, at < cap ? at : cap - 1)) say("net: %s could not be written", path);
    else say("net: admin_keys.txt written: %d key(s)", g_akey_n);
    free(out);
}

static int akey_level(const uint8_t key[32]) {
    int k;
    if (zero_bytes(key, 32)) return 0;
    for (k = 0; k < g_akey_n; k++)
        if (memcmp(g_akey[k].key, key, 32) == 0) return g_akey[k].level;
    return 0;
}

/* A key's right (0 none: out of the list); 0 when the list is full. */
static int akey_set(const uint8_t key[32], int level, const char *name) {
    int k;
    for (k = 0; k < g_akey_n && memcmp(g_akey[k].key, key, 32) != 0; k++) {}
    if (level <= 0) {
        if (k < g_akey_n) {
            memmove(&g_akey[k], &g_akey[k + 1], sizeof(AKey) * (size_t)(g_akey_n - k - 1));
            g_akey_n--;
        }
        return 1;
    }
    if (k == g_akey_n) {
        if (g_akey_n >= AKEY_MAX) return 0;
        memset(&g_akey[k], 0, sizeof(g_akey[k]));
        memcpy(g_akey[k].key, key, 32);
        g_akey_n++;
    }
    g_akey[k].level = (uint8_t)level;
    str_copy(g_akey[k].name, sizeof(g_akey[k].name), name);
    return 1;
}

/* A client's right as the game says it (spec_multijoueur 5.1: its status to him, the change to everyone, the vehicle
   record's role). */
static void admin_status(Peer *pe, int level) {
    char line[160];
    if (level == pe->admin) return;
    if (level && !pe->admin) {
        snprintf(line, sizeof(line), "%s has become an administrator", pe->name);
        system_message(line);
    }
    if (!level) {
        snprintf(line, sizeof(line), "%s is no longer an administrator", pe->name);
        system_message(line);
    }
    pe->admin = level;
    snprintf(line, sizeof(line), "Your new admin status is: %s", level == 2 ? "Super" : level == 1 ? "Regular" : "None");
    reply(pe, line);
    admin_role(pe);
}

/* A driver whose join proved a key of the list: its right at once (never lower than one he has). */
static void admin_by_key(Peer *pe) {
    int level = zero_bytes(pe->pkey, 32) ? 0 : akey_level(pe->pkey);
    if (level <= pe->admin) return;
    say("net: %s is an administrator by his player key (%s)", pe->name, level == 2 ? "super" : "regular");
    admin_status(pe, level);
}

/* The administrator's commands on the server (spec_multijoueur 4.3; sub_52DD70 runs them where the session is decided):
   from the host's own player (from 0) or a client made administrator by /admin. 1 handled. */
static int command_admin(const char *text, Peer *from) {
    char line[200], name[NET_NAME_MAX + 1];
    int s, v = 0, w = 0, k;
    NetEvent e;
    memset(&e, 0, sizeof(e));
    if (from && !from->admin) {
        if (strncasecmp(text, "/batch", 6) == 0) reply(from, "Must be administrator to run batch commands");
        else reply(from, "Must be administrator");
        return 1;
    }
    if (strncasecmp(text, "/apwd ", 6) == 0) {
        /* The super-administrator's: a new administrator password, the regular administrators dropped. */
        if (from && from->admin != 2) {
            reply(from, "Must be administrator");
            return 1;
        }
        str_copy(g_admin_password, sizeof(g_admin_password), text + 6);
        for (k = 0; g_peer && k < NET_PEERS; k++) {
            if (!g_peer[k].on || g_peer[k].admin != 1) continue;
            g_peer[k].admin = 0;
            reply(&g_peer[k], "Your new admin status is: None");
            admin_role(&g_peer[k]);
        }
        system_message("Administrator password has been reset");
        return 1;
    }
    if (strncasecmp(text, "/editgrid ", 10) == 0) {
        /* /editgrid <place> <name> (the batch template's form): the car to that place of the race's grid, before the
           race's start ("moved to position ... on the grid by the administrator", spec_multijoueur 8.4). */
        int id[NET_SLOTS + 1], n, at = -1, want, c;
        if (sscanf(text + 10, "%d %23[^\r\n]", &want, name) != 2 || (s = slot_named(name)) < 0) {
            reply(from, "editgrid: /editgrid <place> <driver>");
            return 1;
        }
        /* The order the race will start in: in the warm-up, or in the race before its start's procedure. */
        if (!(race_session_kind() == 6 || (race_session_is_race() && !race_start_begun()))) {
            reply(from, "editgrid: the race's grid, in the warm-up or before the race's start");
            return 1;
        }
        n = race_grid_order(id, NET_SLOTS);
        c = s == g_host_own ? -1 : g_slot[s].ai;
        for (k = 0; k < n; k++) at = id[k] == c ? k : at;
        if (at < 0 || want < 1) return 1;
        if (want > n) want = n;
        memmove(&id[at], &id[at + 1], sizeof(int) * (size_t)(n - at - 1));
        memmove(&id[want], &id[want - 1], sizeof(int) * (size_t)(n - want));
        id[want - 1] = c;
        race_grid_set(id, n);
        g_grid_edited = 1;
        snprintf(line, sizeof(line), "%s moved to position %d on the grid by the administrator", g_slot[s].name, want);
        system_message(line);
        return 1;
    }
    if (strncasecmp(text, "/addpenalty ", 12) == 0 || strncasecmp(text, "/subpenalty ", 12) == 0 || strncasecmp(text, "/changelaps ", 12) == 0) {
        /* /addpenalty <slot> <n>: -2 longest line, -1 drive-through, 0..60 a stop/go of n s; /subpenalty <type> <slot>:
           one of type 0 stop/go, 1 drive-through, 2 longest line, 3 all of them; /changelaps <slot> <n>: -10..10 laps
           (spec_multijoueur 4.3; the slot a number or a driver's name). */
        NetPenalty pn;
        int sub = text[1] == 's' || text[1] == 'S', laps = text[1] == 'c' || text[1] == 'C';
        char arg[64];
        memset(&pn, 0, sizeof(pn));
        if (sub ? sscanf(text + 12, "%d %63[^\r\n]", &v, arg) != 2 : sscanf(text + 12, "%63s %d", arg, &v) != 2) {
            reply(from, laps ? "changelaps: /changelaps <slot> <n>" : sub ? "subpenalty: /subpenalty <type> <slot>" : "addpenalty: /addpenalty <slot> <n>");
            return 1;
        }
        s = slot_named(arg);
        if (s < 0 || (laps ? (v < -10 || v > 10 || v == 0) : sub ? (v < 0 || v > 3) : (v < -2 || v > 60))) return 1;
        if (laps) {
            net_make_laps(&e, v);
            if (s == g_host_own) race_net_laps(v);
            else if (g_slot[s].ai >= 0) ai_change_laps(g_slot[s].ai, v);
            admin_event(s, &e, 1);
            snprintf(line, sizeof(line), "lap adjustment applied to %s (%+d)", g_slot[s].name, v);
            system_message(line);
            return 1;
        }
        if (s != g_host_own && g_slot[s].local) {
            reply(from, "penalties: not for an AI car (spec_drapeaux 3.8)");
            return 1;
        }
        pn.add = (uint8_t)!sub;
        pn.type = (uint8_t)(sub ? v : v == -2 ? 2 : v == -1 ? 1 : 0);
        pn.secs = (uint8_t)(!sub && v >= 0 ? v : 0);
        if (s == g_host_own) race_net_penalty(pn.add, pn.type, pn.secs);
        else {
            net_make_penalty(&e, &pn);
            admin_event(s, &e, 0);
        }
        say("net: %s penalty type %d (%d s) %s %s", sub ? "removed" : "added", pn.type, pn.secs, sub ? "from" : "to", g_slot[s].name);
        return 1;
    }
    if (strncasecmp(text, "/throwyellow", 12) == 0 && (text[12] == 0 || text[12] == ' ')) {
        /* With Flag Rules 2, the full-course caution pending; a number of laps over 1 for its length (sub_48A810). */
        v = 0;
        if (text[12] == ' ') v = atoi(text + 13);
        if (!race_net_throw_yellow(v)) reply(from, "throwyellow: only in a race under way with Flag Rules 2");
        return 1;
    }
    if (strcasecmp(text, "/clearyellow") == 0) {
        race_net_throw_yellow(-1);
        return 1;
    }
    if (strcasecmp(text, "/restartwarmup") == 0) {
        /* Back to the warm-up from the warm-up or the race (sub_529880 with 6): every machine follows. */
        if (race_session_kind() == 6 || race_session_kind() == 7) race_goto_session(6);
        return 1;
    }
    if (strncasecmp(text, "/racelength ", 12) == 0) {
        /* /racelength <criterion> <a> [b]: 1 laps a, 2 minutes a, 3 laps a and minutes b (0, the share of the track's
           length, needs the weekend's track tables: not here). */
        int crit = -1;
        w = 0;
        if (sscanf(text + 12, "%d %d %d", &crit, &v, &w) < 2 || crit < 1 || crit > 3 || v < 0) {
            reply(from, "racelength: /racelength <1 laps | 2 minutes | 3 laps minutes> <n> [m]");
            return 1;
        }
        race_net_race_length(crit == 2 ? 0 : v > 1500 ? 1500 : v, crit == 1 ? 0 : crit == 2 ? (float)(v > 1440 ? 1440 : v) : (float)(w > 1440 ? 1440 : w));
        snprintf(line, sizeof(line), "Race length: %d laps, %d minutes", race_lap_limit(), (int)(race_net_race_minutes() + 0.5f));
        system_message(line);
        return 1;
    }
    if (strncasecmp(text, "/unthrottle", 11) == 0 && (text[11] == 0 || text[11] == ' ')) {
        /* The client named gets Max Data Per Client (spec_multijoueur 10.3): "Unthrottled Client: <name>". */
        Peer *pe = 0;
        for (k = 0; g_peer && k < NET_PEERS; k++) {
            g_peer[k].unthrottled = 0;
            if (g_peer[k].on && text[11] == ' ' && strcasecmp(g_peer[k].name, text + 12) == 0) pe = &g_peer[k];
        }
        if (pe) pe->unthrottled = 1;
        snprintf(line, sizeof(line), "Unthrottled Client: %s", pe ? pe->name : "");
        system_message(line);
        return 1;
    }
    if (strncasecmp(text, "/batch", 6) == 0 && (text[6] == 0 || text[6] == ' ')) {
        command_batch(text[6] ? text + 7 : "", from);
        return 1;
    }
    if (strncasecmp(text, "/adminkey ", 10) == 0) {
        /* step 5 (the port's): /adminkey <name> [admin|super|none], the super-administrator's or the host's: a connected
           driver's proved player key (the host's own by his name) given that right, kept in admin_keys.txt */
        char who[NET_NAME_MAX + 1];
        const char *arg = text + 10, *sp;
        const uint8_t *key = 0;
        Peer *pe = 0;
        int level = 1;
        if (from && from->admin != 2) {
            reply(from, "Must be administrator");
            return 1;
        }
        while (*arg == ' ') arg++;
        sp = strrchr(arg, ' ');
        if (sp && strcasecmp(sp + 1, "super") == 0) level = 2;
        else if (sp && strcasecmp(sp + 1, "none") == 0) level = 0;
        else if (!(sp && strcasecmp(sp + 1, "admin") == 0)) sp = 0;
        str_copy(who, sizeof(who), arg);
        if (sp && (size_t)(sp - arg) < sizeof(who)) who[sp - arg] = 0;
        for (k = 0; g_peer && k < NET_PEERS; k++)
            if (g_peer[k].on && !g_peer[k].closing && strcasecmp(g_peer[k].name, who) == 0) pe = &g_peer[k];
        if (pe && !zero_bytes(pe->pkey, 32)) key = pe->pkey;
        else if (!pe && strcasecmp(slot_name(g_host_own), who) == 0) key = netfind_player_key();
        if (!key || zero_bytes(key, 32)) {
            snprintf(line, sizeof(line), port_tr("%s has no player key proved here."), who);
            reply(from, line);
            return 1;
        }
        if (!akey_set(key, level, who)) {
            snprintf(line, sizeof(line), port_tr("The administrators' keys are full (%d)."), AKEY_MAX);
            reply(from, line);
            return 1;
        }
        akeys_save();
        if (pe) admin_status(pe, level);
        snprintf(line, sizeof(line), port_tr("%s's key: %s."), who, level == 2 ? "super" : level == 1 ? "admin" : "none");
        reply(from, line);
        say("net: /adminkey: %s's key %s (%d key(s) in the list)", who, level == 2 ? "super" : level == 1 ? "admin" : "out", g_akey_n);
        return 1;
    }
    if (strncasecmp(text, "/boot ", 6) == 0) {
        /* step 5 (the port's: a client administrator's monitor Boot, net_admin_button): the car named leaves as by the
           host's Boot (a client's car: "You have been booted", spec_multijoueur 5.3; an AI's: removed) */
        s = slot_named(text + 6);
        if (s < 0 || !g_slot[s].used) return 1;
        if (s == g_host_own) {
            reply(from, "Cannot boot server.");
            return 1;
        }
        if (g_slot[s].ai >= 0 && !(peer_by_slot(s) && net_boot_ai(g_slot[s].ai, ""))) race_boot(g_slot[s].ai);
        say("net: /boot: %s (slot %d)", g_slot[s].name, s);
        return 1;
    }
    if (strcasecmp(text, "/addai") == 0) {
        /* step 5 (the port's: a client administrator's monitor Add AI): as the host's button */
        if (!race_can_add_ai() || race_add_ai() < 0) {
            snprintf(line, sizeof(line), "Could not generate AI opponent with filter %s", apps_opponent_filter());
            reply(from, line);
        } else {
            net_field_changed();
            say("net: /addai: an AI car added");
        }
        return 1;
    }
    if (strcasecmp(text, "/restartrace") == 0 || strcasecmp(text, "/restartweekend") == 0 || strcasecmp(text, "/nextsession") == 0) {
        /* step 5 (the port's: a client administrator's monitor Restart Race, Restart Weekend; the host's Next Session):
           as the host's buttons */
        if (text[8] == 'r' || text[8] == 'R') {
            if (!race_session_is_race()) return 1;
            race_restart_race();
        } else if (text[8] == 'w' || text[8] == 'W') {
            race_restart_weekend();
        } else {
            race_next_session();
        }
        say("net: %s run", text);
        return 1;
    }
    if (strncasecmp(text, "/carhold", 8) == 0 && (text[8] == 0 || text[8] == ' ')) {
        /* step 5 (the port's): /carhold <s>, how long the server's AI holds a departed driver's car (0: unloaded at once,
           the game's; 3600 at most); alone, the value now */
        if (text[8] == ' ') {
            v = atoi(text + 9);
            g_hold_s = (float)(v < 0 ? 0 : v > 3600 ? 3600 : v);
        }
        snprintf(line, sizeof(line), port_tr("Car hold: %d s"), (int)(g_hold_s + 0.5f));
        reply(from, line);
        say("net: /carhold: %d s", (int)(g_hold_s + 0.5f));
        return 1;
    }
    if (strncasecmp(text, "/setmass ", 9) == 0) {
        /* /setmass <car> <kg>: 0 to 255 kg on the car (sub_52DD70 -> sub_526630: class 2 subtype 6, the slot and the mass,
           applied on every machine: the driver's machine in its car's physics, every machine in its shown car's mass and
           its results' PenaltyMass). The car a slot number or a driver's name. */
        char arg[64];
        if (sscanf(text + 9, "%63s %d", arg, &v) != 2 || (s = slot_named(arg)) < 0 || v < 0 || v > 255) {
            reply(from, "setmass: /setmass <slot> <kg 0..255>");
            return 1;
        }
        net_make_mass(&e, v);
        admin_event(s, &e, 1);
        mass_apply(s, v);
        return 1;
    }
    snprintf(line, sizeof(line), "%.40s: unknown command", text);
    reply(from, line);
    return 1;
}

/* The server's administrator commands and the whisper (spec_multijoueur 4.3, 5.1), from its own player (s 0) or a
   client's slot; 1 handled. */
static int command_host(int from_slot, const char *text, Peer *from) {
    char line[200];
    uint8_t pl[NET_PAYLOAD];
    if (strncasecmp(text, "/w ", 3) == 0 || strncasecmp(text, "/whisper ", 9) == 0) {
        const char *t = strchr(text, ' ') + 1, *sp = strchr(t, ' ');
        char who[NET_NAME_MAX + 1];
        int s;
        if (!sp) return 1;
        str_copy(who, sizeof(who) < (size_t)(sp - t + 1) ? sizeof(who) : (size_t)(sp - t + 1), t);
        snprintf(line, sizeof(line), "%s (whisper): %s", slot_name(from_slot), sp + 1);
        for (s = 0; s < NET_SLOTS; s++) {
            if (!g_slot[s].used || strcasecmp(g_slot[s].name, who) != 0) continue;
            if (s == g_host_own || g_slot[s].local) {
                show(line);
            } else {
                Peer *pe = peer_by_slot(s);
                NetChat c;
                if (!pe) continue;
                c.from = (uint8_t)from_slot;
                c.to = (uint8_t)pe->node;
                str_copy(c.text, sizeof(c.text), line);
                send_rel(pe, NET_CHAT, pl, net_write_chat(pl, NET_PAYLOAD, &c));
            }
        }
        return 1;
    }
    if (strcasecmp(text, "/close") == 0 && !from) {
        /* step 5 (the port's): the host closes the server for everyone, as the game's leaving does, instead of passing it
           to its backup (~Host Migration); he goes back to the menus */
        g_close_all = 1;
        g_lost_t = now_s() - 5.0;
        say("net: /close: the host closes the server for everyone");
        return 1;
    }
    if (strncasecmp(text, "/admin", 6) == 0 && (text[6] == 0 || text[6] == ' ')) {
        /* /admin <password> (spec_multijoueur 5.1): the Admin Password makes a regular administrator, the
           SuperAdminPassword the super-administrator (one, and three regular at most); /admin alone, none again. */
        const char *pw = text[6] == ' ' ? text + 7 : "";
        int level = 0, n = 0, k;
        if (!from) return 1;
        for (k = 0; g_peer && k < NET_PEERS; k++) n += g_peer[k].on && g_peer[k].admin == 1;
        if (!pw[0]) {
            if (from->admin) {
                snprintf(line, sizeof(line), "%s is no longer an administrator", from->name);
                system_message(line);
            }
            from->admin = 0;
        } else if (!g_admin_password[0] && !g_super_password[0]) {
            reply(from, "Administrator password is not set on the server");
            return 1;
        } else {
            if (g_super_password[0] && strcmp(pw, g_super_password) == 0) level = 2;
            else if (g_admin_password[0] && strcmp(pw, g_admin_password) == 0 && (from->admin == 1 || n < 3)) level = 1;
            if (level && !from->admin) {
                snprintf(line, sizeof(line), "%s has become an administrator", from->name);
                system_message(line);
            }
            from->admin = level;
        }
        snprintf(line, sizeof(line), "Your new admin status is: %s", from->admin == 2 ? "Super" : from->admin == 1 ? "Regular" : "None");
        reply(from, line);
        admin_role(from);
        return 1;
    }
    /* step 5: the dedicated server's votes and /shutdownserver (dedicated.h: the dedicated program's; none in rfpc.exe) */
    if (text[0] == '/' && g_ded && from && ded_command((int)(from - g_peer), text)) return 1;
    if (text[0] == '/') return command_admin(text, from);
    return 0;
}

/* Step 5: a sealed command's additional data (a tag, the connection's token, the count). */
static void seal_ad(uint32_t token, uint32_t count, uint8_t ad[12]) {
    memcpy(ad, "seal", 4);
    ad[4] = (uint8_t)(token >> 24), ad[5] = (uint8_t)(token >> 16), ad[6] = (uint8_t)(token >> 8), ad[7] = (uint8_t)token;
    ad[8] = (uint8_t)(count >> 24), ad[9] = (uint8_t)(count >> 16), ad[10] = (uint8_t)(count >> 8), ad[11] = (uint8_t)count;
}

/* A client's command to its server sealed under the join's channel key (NET_SEAL); 0 not sent (no channel). */
static int seal_send(const char *text) {
    NetSeal m;
    uint8_t pl[NET_PAYLOAD], ad[12];
    size_t n = text ? strlen(text) : 0;
    if (g_role != NET_ROLE_CLIENT || !g_chan_ok || n == 0 || n > NET_CHAT_MAX) return 0;
    memset(&m, 0, sizeof(m));
    m.count = ++g_seal_n;
    m.size = (uint8_t)n;
    plat_random(m.nonce, sizeof(m.nonce));
    seal_ad(g_srv.token, m.count, ad);
    netauth_lock(g_chan, m.nonce, ad, sizeof(ad), (const uint8_t *)text, n, m.mac, m.data);
    send_rel(&g_srv, NET_SEAL, pl, net_write_seal(pl, NET_PAYLOAD, &m));
    return 1;
}

int net_chat_send(const char *text) {
    NetChat c;
    uint8_t pl[NET_PAYLOAD];
    char line[NET_CHAT_MAX + NET_NAME_MAX + 4];
    if (!text || !text[0] || g_role == NET_ROLE_NONE) return 0;
    if (command_local(text)) return 1;
    memset(&c, 0, sizeof(c));
    str_copy(c.text, sizeof(c.text), text);
    if (g_role == NET_ROLE_HOST) {
        if (command_host(g_host_own, text, 0)) return 1;
        /* the dedicated server (no car of its own: its launcher's page, dedicated.cmd): the server's own message */
        if (g_ded) {
            system_message(c.text);
            return 1;
        }
        snprintf(line, sizeof(line), "%s: %s", slot_name(g_host_own), c.text);
        c.from = (uint8_t)g_host_own;
        c.to = 255;
        str_copy(c.text, sizeof(c.text), line);
        show(line);
        broadcast_rel(NET_CHAT, pl, net_write_chat(pl, NET_PAYLOAD, &c), 0);
        return 1;
    }
    if (text[0] == '/') {
        /* step 5: a command travels sealed (the /admin password, the administrators' commands; NET_SEAL) */
        if (!seal_send(c.text)) show(port_tr("The command was not sent: no encrypted channel with the server."));
        return 1;
    }
    c.from = (uint8_t)(g_own_slot >= 0 ? g_own_slot : 255);
    c.to = 255;
    send_rel(&g_srv, NET_CHAT, pl, net_write_chat(pl, NET_PAYLOAD, &c));
    return 1;
}

void net_quick_chat(const char *text) {
    char line[NET_CHAT_MAX + 1];
    size_t n;
    double now = now_s();
    if (!text || g_role == NET_ROLE_NONE || now - g_quick_t < 0.667) return;
    g_quick_t = now;
    str_copy(line, sizeof(line), text);
    n = strlen(line);
    while (n > 0 && line[n - 1] == ' ') line[--n] = 0;
    if (line[0]) net_chat_send(line);
}

/* A client's line, its chat's or its sealed command's: the pace, the spectators' and passengers' rules, the commands,
   else to everyone. */
static void host_line(Peer *pe, const char *text) {
    NetChat c;
    uint8_t pl[NET_PAYLOAD];
    char line[NET_CHAT_MAX + NET_NAME_MAX + 4];
    memset(&c, 0, sizeof(c));
    str_copy(c.text, sizeof(c.text), text);
    /* At most one line every 0.667 s from a client (the game's Quick Chat pace, spec_multijoueur 4.2). */
    if (now_s() - pe->last_hello < 0.667) {
        g_dropped++;
        return;
    }
    pe->last_hello = now_s();
    if (pe->spectator && pe->ride < 0 && net_option("Allow Spectator Chat", 1) < 0.5f && c.text[0] != '/') {
        reply(pe, "Chatting Disallowed");
        return;
    }
    if (pe->ride >= 0 && net_option("Allow Passenger Chat", 1) < 0.5f && c.text[0] != '/') {
        reply(pe, "Chatting Disallowed");
        return;
    }
    if (command_host(pe->slot, c.text, pe)) return;
    snprintf(line, sizeof(line), "%s: %s", pe->name, c.text);
    show(line);
    c.from = (uint8_t)(pe->slot >= 0 ? pe->slot : 255);
    c.to = 255;
    str_copy(c.text, sizeof(c.text), line);
    broadcast_rel(NET_CHAT, pl, net_write_chat(pl, NET_PAYLOAD, &c), 0);
}

static void host_chat(Peer *pe, const uint8_t *p, int n) {
    NetChat c;
    if (!net_read_chat(p, n, &c)) {
        refused(__func__);
        return;
    }
    if (c.text[0] == '/') {
        /* step 5: a command travels sealed (NET_SEAL): one in clear is refused, its words never read */
        say("net: %s's command in clear refused (the commands travel sealed)", pe->name);
        refused(__func__);
        return;
    }
    host_line(pe, c.text);
}

/* Step 5: a client's sealed command: opened with the connection's channel key, its count above the last one taken (a
   replay refused), then run as a chat line's command. */
static void host_seal(Peer *pe, const uint8_t *p, int n) {
    NetSeal m;
    uint8_t ad[12];
    char text[NET_CHAT_MAX + 1];
    if (!net_read_seal(p, n, &m) || m.count <= pe->seal_n) {
        refused(__func__);
        return;
    }
    seal_ad(pe->token, m.count, ad);
    if (!netauth_unlock(pe->chan, m.nonce, ad, sizeof(ad), m.mac, m.data, m.size, (uint8_t *)text)) {
        refused(__func__);
        return;
    }
    text[m.size] = 0;
    pe->seal_n = m.count;
    if (text[0] != '/' || !net_text_ok(text, NET_CHAT_MAX)) refused(__func__);
    else host_line(pe, text);
    netauth_wipe(text, sizeof(text));
}

static void drop_peer(Peer *pe, const char *why, int announce);

/* ---- passengers and driver swaps (spec_multijoueur 6.2; sub_52D580, sub_52AE90, sub_461870, sub_528A10, sub_528670,
   sub_531170 cases 37 to 39) ---- */

/* A slot's driver's peer (a client's car, the host's own once he gave it), or 0 (the host's own, an AI car, none). */
static Peer *driver_peer(int s) {
    return s >= 0 && s < NET_SLOTS && g_slot[s].used ? peer_by_slot(s) : 0;
}

/* A line to a slot's driver: the host's own player here, a client's by its connection. */
static void to_driver(int s, const char *line) {
    if (s == g_host_own && g_role == NET_ROLE_HOST) show(line);
    else if (driver_peer(s)) reply(driver_peer(s), line);
}

/* The server: a spectator rides a car or stops (class 3 subtype 39: the notice to the drivers of the car left and of the
   car taken, "is now riding with you." / "is no longer riding with you."; the vehicle's drivers made again with it,
   sub_5278B0). Allow Passengers, a human's car only (an AI's refuses him). */
static void host_ride(Peer *pe, const NetEvent *e) {
    NetRide r;
    char line[160];
    int old = pe->ride;
    if (!net_read_ride(e, &r) || pe->slot >= 0) {
        refused(__func__);
        return;
    }
    if (r.ride != 255) {
        int s = r.ride;
        if (net_option("Allow Passengers", 1) < 0.5f) {
            reply(pe, "Passengers Disallowed");
            return;
        }
        if (!g_slot[s].used || (g_slot[s].role & (NET_VR_AI | NET_VR_SPECTATOR))) {
            snprintf(line, sizeof(line), "%s has refused you as a passenger.", slot_name(s));
            reply(pe, line);
            return;
        }
    }
    pe->ride = r.ride == 255 ? -1 : r.ride;
    if (old >= 0 && old != pe->ride) {
        snprintf(line, sizeof(line), "%s is no longer riding with you.", pe->name);
        to_driver(old, line);
        send_vehicle_all(old, 0);
    }
    if (pe->ride >= 0 && pe->ride != old) {
        snprintf(line, sizeof(line), "%s is now riding with you.", pe->name);
        to_driver(pe->ride, line);
        send_vehicle_all(pe->ride, 0);
    }
    say("net: %s rides %s%s", pe->name, pe->ride >= 0 ? "the car of " : "no car", pe->ride >= 0 ? slot_name(pe->ride) : "");
}

/* The co-driver peer of a slot's car named so (sub_528430: a passenger of that car whose name is the driver's), or 0. */
static Peer *codriver_peer(int s, const char *name) {
    int k;
    for (k = 0; g_peer && k < NET_PEERS; k++) {
        if (g_peer[k].on && g_peer[k].ride == s && g_peer[k].slot < 0 && strcmp(g_peer[k].name, name) == 0) return &g_peer[k];
    }
    return 0;
}

/* The host rides car s and is its co-driver of that name (he gave it at a hot swap). */
static int host_rides(int s, const char *name) {
    return g_role == NET_ROLE_HOST && !g_ded && g_host_own < 0 && g_ride == s && g_hp.name[0] && name && strcmp(name, g_hp.name) == 0;
}

/* The car of slot s changes hands at a hot swap's time (sub_52D580): its node and driver are the co-driver's (a client
   `to`, or the host who rides it when 0); the driver before rides it (a client `from`, or the host when 0, who keeps his
   name and node to take it back); its record sent again, the change counted in the results. */
static void slot_driver_change(int s, Peer *from, Peer *to) {
    Slot *sl = &g_slot[s];
    char line[160], names[4][64], before[NET_NAME_MAX + 1];
    int n = 0, k;
    str_copy(before, sizeof(before), sl->name);
    if (from) {
        from->slot = -1;
        from->spectator = 1;
        from->ride = s;
    } else {
        str_copy(g_hp.name, sizeof(g_hp.name), sl->name);
        g_hp.node = sl->node;
        g_hp.uid = sl->uid;
        g_hp.nation = sl->nation;
        g_host_own = -1;
        g_own_slot = -1; /* (a server taken over kept its client's slot there) */
        g_ride = s;
        sl->role &= ~NET_VR_HOST;
    }
    if (to) {
        sl->node = to->node;
        str_copy(sl->name, sizeof(sl->name), to->name);
        sl->uid = to->uid;
        sl->nation = to->nation;
        to->slot = s;
        to->spectator = 0;
        to->ride = -1;
        to->ready = 1;
        to->last_car = now_s();
    } else {
        sl->node = g_hp.node;
        str_copy(sl->name, sizeof(sl->name), g_hp.name);
        sl->uid = g_hp.uid;
        sl->nation = g_hp.nation;
        sl->role |= NET_VR_HOST;
        g_host_own = s;
        g_ride = -1;
    }
    sl->swap_to[0] = 0;
    sl->swaps++;
    if (sl->ai >= 0) {
        ai_net_driver(sl->ai, sl->name);
        str_copy(names[n++], sizeof(names[0]), sl->name);
        str_copy(names[n++], sizeof(names[0]), before);
        for (k = 0; k < sl->co_n && n < 4; k++) {
            if (strcmp(sl->co_name[k], before) != 0 && strcmp(sl->co_name[k], sl->name) != 0) str_copy(names[n++], sizeof(names[0]), sl->co_name[k]);
        }
        results_drivers(ai_slot(sl->ai), (const char (*)[64])names, n, 0);
        results_driver_changes(ai_slot(sl->ai), sl->swaps);
    }
    send_vehicle_all(s, 0);
    snprintf(line, sizeof(line), "%s took over %s's car", sl->name, before);
    say("net: %s (slot %d, %d driver change(s))", line, s, sl->swaps);
}

static void client_swap_in(const NetEvent *e);

/* The server: a hot swap from the car's driver. Its time (class 3 subtype 38) to the co-driver; the setup's parts and the
   state (class 3 subtype 37) to the co-driver, then the slot is the co-driver's (its node, its name; the driver becomes a
   passenger of the car), its record sent again, the change counted in the results. */
static void host_swap(Peer *pe, const NetEvent *e) {
    Peer *co;
    uint8_t pl[NET_PAYLOAD];
    NetSwap w;
    int s = pe->slot, host_co;
    if (e->kind == NET_EV_SETUP) {
        if (pe->ride >= 0 || s < 0) return;
        /* to the co-driver the swap under way goes to (its SWAPAT named him): the host himself takes them here */
        if (host_rides(s, g_slot[s].swap_to)) {
            client_swap_in(e);
            return;
        }
        co = g_slot[s].swap_to[0] ? codriver_peer(s, g_slot[s].swap_to) : 0;
        {
            int k;
            for (k = 0; g_peer && k < NET_PEERS && !co; k++) {
                if (g_peer[k].on && g_peer[k].ride == s && g_peer[k].slot < 0) co = &g_peer[k];
            }
        }
        if (co) send_rel(co, NET_EVENT, pl, net_write_event(pl, NET_PAYLOAD, e));
        return;
    }
    if (!net_read_swap(e, &w) || w.slot != s || s < 0) {
        refused(__func__);
        return;
    }
    co = codriver_peer(s, w.name);
    /* (step 5's rest: or the host, who gave this car and rides it, as the game's: sub_528A10 looks for a passenger of
       that name, the host's node among them) */
    host_co = !co && host_rides(s, w.name);
    /* Allow Hotswaps is the command's (sub_461870); a stop's DRIVER line swaps without it (sub_560670 tests only that the
       driver rides the car, sub_528670). */
    if ((!co && !host_co) || (!w.pit && net_option("Allow Hotswaps", 0) < 0.5f)) {
        reply(pe, "HotSwapping Disallowed");
        return;
    }
    if (co) send_rel(co, NET_EVENT, pl, net_write_event(pl, NET_PAYLOAD, e));
    if (e->kind == NET_EV_SWAPAT) {
        /* The game asks nothing of the co-driver's own car (sub_461870, sub_528A10: a passenger of the car; riding it
           needed its VEH installed, "Vehicle File Missing"): his machine takes the slot's vehicle (sub_581220). */
        str_copy(g_slot[s].swap_to, sizeof(g_slot[s].swap_to), w.name);
        if (host_co) client_swap_in(e);
        say("net: %s of %s's car to %s at %.2f s%s", w.pit ? "the pit stop's driver swap" : "hot swap", pe->name, co ? co->name : g_hp.name, (double)w.at,
            co && (strcasecmp(co->rveh, g_slot[s].veh) != 0 || memcmp(co->rcode, g_slot[s].upgrade, 8) != 0) ? " (his machine loads the slot's car)"
            : host_co ? " (the host takes his car back)" : "");
        return;
    }
    /* The car is the co-driver's now (sub_52D580): its node and driver; the driver rides it. The host who takes his car
       back takes it here first, as a client's machine does (sub_52D580's passenger with the take-over bit). */
    if (host_co) client_swap_in(e);
    slot_driver_change(s, pe, co);
}

/* A client's Passenger Select (sub_52D580 -> sub_52AE90): a spectator (no car of its own) with the server's Allow
   Passengers rides the car it watches, or stops riding it when it is the one ridden; an AI car refuses it, a vehicle not
   installed here cannot be ridden. "You are now riding with:" / "You are no longer riding with:". */
void net_passenger_select(int ai_index) {
    NetEvent e;
    NetRide r;
    char line[160];
    int s = slot_of_ai(ai_index);
    if (g_role != NET_ROLE_CLIENT || g_own_slot >= 0 || g_join_state != NET_JOIN_ACCEPTED) return;
    if (!(g_si.bits & NET_SI_PASSENGERS)) {
        show("Passengers Disallowed");
        return;
    }
    memset(&r, 0, sizeof(r));
    r.old = (uint8_t)(g_ride >= 0 ? g_ride : 255);
    if (s >= 0 && s == g_ride) {
        r.ride = 255;
        snprintf(line, sizeof(line), "%s %s", lang_tr("You are no longer riding with:"), slot_name(s));
        g_ride = -1;
        race_net_ride(-1);
    } else {
        if (s < 0 || (g_slot[s].role & NET_VR_AI)) {
            snprintf(line, sizeof(line), "%s has refused you as a passenger.", s >= 0 ? slot_name(s) : "?");
            show(line);
            return;
        }
        if (!apps_net_vehicle_known(g_slot[s].veh)) {
            show("Vehicle File Missing");
            return;
        }
        r.ride = (uint8_t)s;
        g_ride = s;
        race_net_ride(ai_index);
        snprintf(line, sizeof(line), "%s %s", lang_tr("You are now riding with:"), slot_name(s));
    }
    show(line);
    memset(&e, 0, sizeof(e));
    e.slot = 255;
    e.stamp_ms = stamp_ms(race_clock());
    net_make_ride(&e, &r);
    send_event(0, &e);
}

/* A client's Driver Hot Swap (sub_461870): with the server's Allow Hotswaps, the car its player drives (not the AI) and a
   co-driver riding it, the next driver after the current (sub_528A10: the passenger of that name) takes it after the
   player file's Driver Hotswap Delay: the time to him (class 3 subtype 38), "You Lose Control In:" meanwhile, then the
   car's state and its setup (sub_528670); his machine loads the slot's car meanwhile, whatever car he chose (sub_581220).
   Without the permission "HotSwapping Disallowed". The host's own car too, as the game's host (sub_461870 has no check
   of the host; step 5's rest): host_hand_ask, its co-driver riding it. 1 handled (a session). */
static void host_hand_ask(int pit, const char *name, double at);

int net_hotswap(void) {
    NetEvent e;
    NetSwap w;
    Slot *sl;
    float delay;
    if (g_role == NET_ROLE_NONE) return 0;
    if (g_role == NET_ROLE_HOST) {
        if (g_ded || g_host_own < 0 || net_option("Allow Hotswaps", 0) < 0.5f) {
            show(lang_tr("HotSwapping Disallowed"));
            return 1;
        }
        sl = &g_slot[g_host_own];
        if (g_swap_mode || sl->co_n <= 0 || !race_driving() || race_player_ai()) return 1;
        delay = settings_value("Driver Hotswap Delay", 3.0f);
        if (delay < 0) delay = 0;
        if (delay > 10000.0f) delay = 10000.0f;
        host_hand_ask(0, sl->co_name[0], race_clock() + delay);
        return 1;
    }
    if (!(g_si.bits & NET_SI_HOTSWAPS) || g_own_slot < 0) {
        show(lang_tr("HotSwapping Disallowed"));
        return 1;
    }
    sl = &g_slot[g_own_slot];
    if (g_swap_mode || sl->co_n <= 0 || !race_driving() || race_player_ai()) return 1;
    delay = settings_value("Driver Hotswap Delay", 3.0f);
    if (delay < 0) delay = 0;
    if (delay > 10000.0f) delay = 10000.0f;
    memset(&w, 0, sizeof(w));
    w.slot = (uint8_t)g_own_slot;
    w.at = (float)(race_clock() + delay);
    str_copy(w.name, sizeof(w.name), sl->co_name[0]);
    memset(&e, 0, sizeof(e));
    e.slot = (uint8_t)g_own_slot;
    e.stamp_ms = stamp_ms(race_clock());
    net_make_swap(&e, &w);
    send_event(0, &e);
    g_swap_mode = 1;
    g_swap_pit = 0;
    g_swap_t = w.at;
    g_swap_slot = g_own_slot;
    str_copy(g_swap_name, sizeof(g_swap_name), w.name);
    say("net: hot swap asked: %s takes the car at %.2f s", w.name, (double)w.at);
    return 1;
}

/* A client's swap at a pit stop (sub_560670): the pit menu's DRIVER line on a co-driver riding the car makes the swap at
   the stop's end (its service with the driver's time, then half a second: the time to him, class 3 subtype 38,
   sub_528A10), then as the command's: "You Lose Control In:" until then, the car's state and setup at that time. */
/* The host gives his own car (step 5's rest, as the game's host): the time to the co-driver riding it (class 3 subtype
   38), then swap_frame's countdown, state and setup to him, the car his and the host its passenger. */
static void host_hand_ask(int pit, const char *name, double at) {
    NetEvent e;
    NetSwap w;
    uint8_t pl[NET_PAYLOAD];
    int s = g_host_own;
    Peer *co = s >= 0 ? codriver_peer(s, name) : 0;
    if (!co) return;
    memset(&w, 0, sizeof(w));
    w.slot = (uint8_t)s;
    w.at = (float)at;
    w.pit = (uint8_t)pit;
    str_copy(w.name, sizeof(w.name), name);
    memset(&e, 0, sizeof(e));
    e.slot = (uint8_t)s;
    e.stamp_ms = stamp_ms(race_clock());
    net_make_swap(&e, &w);
    send_rel(co, NET_EVENT, pl, net_write_event(pl, NET_PAYLOAD, &e));
    str_copy(g_slot[s].swap_to, sizeof(g_slot[s].swap_to), name);
    g_swap_mode = 1;
    g_swap_pit = pit;
    g_swap_t = w.at;
    g_swap_slot = s;
    str_copy(g_swap_name, sizeof(g_swap_name), name);
    say("net: %s asked on the host's own car: %s takes it at %.2f s", pit ? "the pit stop's driver swap" : "hot swap", name, (double)w.at);
}

static void pit_swap_watch(void) {
    char name[64];
    double at;
    NetEvent e;
    NetSwap w;
    if (g_role == NET_ROLE_HOST && !g_ded && g_host_own >= 0 && !g_swap_mode && race_net_pit_swap(name, sizeof(name), &at)) {
        host_hand_ask(1, name, at);
        return;
    }
    if (g_role != NET_ROLE_CLIENT || g_own_slot < 0 || !race_net_pit_swap(name, sizeof(name), &at)) return;
    if (g_swap_mode) return;
    memset(&w, 0, sizeof(w));
    w.slot = (uint8_t)g_own_slot;
    w.at = (float)at;
    w.pit = 1;
    str_copy(w.name, sizeof(w.name), name);
    memset(&e, 0, sizeof(e));
    e.slot = (uint8_t)g_own_slot;
    e.stamp_ms = stamp_ms(race_clock());
    net_make_swap(&e, &w);
    send_event(0, &e);
    g_swap_mode = 1;
    g_swap_pit = 1;
    g_swap_t = w.at;
    g_swap_slot = g_own_slot;
    str_copy(g_swap_name, sizeof(g_swap_name), w.name);
    say("net: the pit stop's driver swap asked: %s takes the car at %.2f s", w.name, (double)w.at);
}

/* A client's hot swap from the server: its time (this passenger will take the car), the setup's parts, the state. */
static void client_swap_in(const NetEvent *e) {
    NetSwap w;
    if (e->kind == NET_EV_SETUP) {
        NetSetup st;
        int k;
        if (!net_read_setup(e, &st)) return;
        g_setup_total = st.total;
        for (k = 0; k < st.count && st.first + k < 4096; k++) g_setup_v[st.first + k] = st.v[k];
        g_setup_got += st.count;
        return;
    }
    /* (step 5: or the held car this machine came back for, its slot as the server gave it before) */
    if (!net_read_swap(e, &w) || own_slot() >= 0 || (w.slot != g_ride && !(g_role == NET_ROLE_CLIENT && g_back.on && w.slot == g_back.slot))) return;
    if (e->kind == NET_EV_SWAPAT) {
        Slot *sl = &g_slot[w.slot];
        char path[PATH_CAP];
        g_swap_mode = 2;
        g_swap_t = w.at;
        g_swap_slot = w.slot;
        g_setup_total = g_setup_got = 0;
        say("net: hot swap: this machine takes %s's car at %.2f s", slot_name(w.slot), (double)w.at);
        /* The slot's car loaded now, during the countdown (sub_581220 at the take-over makes the player's physics from the
           slot's vehicle, whatever car this machine chose: its VEH and its record's upgrade code). */
        if (apps_net_vehicle_path(sl->veh, path, sizeof(path)) && race_net_vehicle(path, sl->upgrade)) {
            say("net: hot swap: the slot's car %s, upgrade code %02x%02x%02x%02x %02x%02x%02x%02x, ready here", sl->veh, sl->upgrade[0], sl->upgrade[1],
                sl->upgrade[2], sl->upgrade[3], sl->upgrade[4], sl->upgrade[5], sl->upgrade[6], sl->upgrade[7]);
        } else {
            say("net: hot swap: the slot's car %s cannot be loaded here", sl->veh);
        }
        return;
    }
    {
        /* The take-over (sub_52D580's passenger with its bit: the car its own, the setup kept but for the steering lock
           and the brake pressure, the physics made again, then sub_59F670(0, 1) from the remote car and sub_572CE0's
           inner state, "GO!"): the car in motion where this machine shows it now (the remote car's place, axes and
           velocity at the session's clock), the field's shown car of the slot goes and the player's car takes its place;
           this machine drives the slot from now on. */
        NetInner ni;
        PhysInner in;
        AiRemote o;
        float pos[3], rot[9], vel[3], w3[3];
        int s = w.slot, k, kept = 0, have = 0, in_pits = 0;
        double now = race_clock();
        Slot *sl = &g_slot[s];
        memset(&o, 0, sizeof(o));
        if (sl->ai >= 0 && remote_pose(sl->ai, now, &o) && o.shown) {
            memcpy(pos, o.pos, sizeof(pos));
            memcpy(rot, o.rot, sizeof(rot));
            memcpy(vel, o.vel, sizeof(vel));
            in_pits = o.in_pits;
            have = 1;
        } else if (sl->rc.has) {
            /* Not shown (silent past Extrapolation Time): its latest state carried to now as the game extrapolates. */
            netcar_extrapolate(&sl->rc.s, now, &g_params, pos, rot, vel, w3);
            in_pits = sl->rc.s.in_pits;
            have = 1;
        }
        memset(&in, 0, sizeof(in));
        if (net_inner_unpack(w.inner, &ni)) {
            for (k = 0; k < 4; k++) {
                int j;
                in.off[k] = ni.off[k];
                in.flat[k] = ni.flat[k];
                in.bend[k] = ni.bend[k];
                for (j = 0; j < 3; j++) in.tread[k][j] = ni.tread[k][j];
                in.carcass[k] = ni.carcass[k];
                in.wear[k] = ni.wear[k];
                in.brake_temp[k] = ni.brake_temp[k];
                in.disc[k] = ni.disc[k];
                in.disc_fail[k] = ni.disc_fail[k];
            }
            in.fuel = ni.fuel;
            for (k = 0; k < 7; k++) in.aero[k] = ni.aero[k];
            in.life = ni.life;
        }
        if (w.setups && g_setup_total > 0 && g_setup_got >= g_setup_total && g_setup_total == phys_setting_count()) {
            for (k = 0; k < g_setup_total; k++) {
                PhysSetting *ps = phys_setting(k);
                if (!ps || strstr(ps->key, "SteerLock") || strstr(ps->key, "BrakePressure")) continue;
                if (g_setup_v[k] < ps->count) ps->setting = g_setup_v[k];
                kept++;
            }
            phys_apply_settings();
        }
        if (sl->ai >= 0) {
            /* The car's laps in this machine's results, now its player's entry (the game's same vehicle). */
            race_net_results_take(sl->ai, 1);
            race_boot(sl->ai);
        }
        sl->ai = -1;
        sl->local = 1;
        sl->vslot = 0;
        sl->has = 0;
        /* (the host who takes his car back: its record his again in host_swap, slot_driver_change) */
        if (g_role == NET_ROLE_HOST) g_host_own = s;
        else g_own_slot = s;
        g_ride = -1;
        g_swap_mode = 0;
        /* step 5: the way back to it from now on is this join's secret */
        if (g_role == NET_ROLE_CLIENT && g_jsecret_ok) {
            g_back.on = 1;
            g_back.slot = s;
            memcpy(g_back.secret, g_jsecret, 16);
        }
        race_net_countdown(lang_tr("You Gain Control In:"), "");
        if (have) {
            float v = sqrtf(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]);
            AiNetScore sc;
            race_net_take_car(pos, rot, vel, in_pits, &in, w.laps);
            /* The driver's scoring (the game's class 5 subtype 4 after the swap): laps, the lap under way, best, last. */
            memset(&sc, 0, sizeof(sc));
            sc.laps = w.laps;
            sc.lap_open = w.lap_open;
            sc.s1 = w.s1;
            sc.lap_start = w.lap_start;
            sc.split[0] = w.split[0];
            sc.split[1] = w.split[1];
            sc.best = w.best;
            sc.last = w.last;
            race_net_score_set(&sc);
            say("net: hot swap: this machine drives %s's car now (slot %d, %d laps, %.2f l, setup %s: %d settings) at %.3f s, taken at "
                "%.3f,%.3f,%.3f, %.2f m/s (%.1f km/h)",
                w.name[0] ? w.name : "?", s, w.laps, (double)in.fuel, w.setups ? "passed" : "not passed", kept, now, (double)pos[0], (double)pos[1],
                (double)pos[2], (double)v, (double)v * 3.6);
        } else {
            /* No state of the car here at all: it is taken where it stands in this machine's garage. */
            race_start_drive();
            say("net: hot swap: this machine drives %s's car now (slot %d): no state of it here, from its garage", w.name[0] ? w.name : "?", s);
        }
    }
}

/* The driver's machine after a hand-over: its slot's car becomes a field car shown from the network (the game's vehicle
   stays and becomes a remote one, sub_59F670(2, 1)), its last own state as its latest (the co-driver's states take over
   from it, as newer ones), the passenger's view in it. */
static void shown_from_own(int s, const AiNetScore *score) {
    Slot *sl = &g_slot[s];
    int e, ai;
    NetCar c;
    NetCarState st;
    e = apps_net_entry_add(sl->veh, g_swap_name, sl->upgrade);
    ai = e >= 0 && race_active() ? race_add_ai() : -1;
    if (ai < 0) {
        say("net: hot swap: slot %d's car cannot be shown here (%s)", s, sl->veh);
        return;
    }
    ai_set_remote(ai, 1);
    sl->ai = ai;
    sl->vslot = ai_slot(ai);
    /* The same vehicle's scoring and results (the game's car stays and keeps them): the player's laps, lap open, sectors,
       best and last laps, and its results' laps, now the field car's. */
    ai_net_score_set(ai, score);
    race_net_results_take(ai, 0);
    memset(&c, 0, sizeof(c));
    c.slot = (uint8_t)s;
    c.gear = sl->gear;
    c.stamp_ms = stamp_ms(sl->stamp);
    memcpy(c.data, sl->data, NET_CAR_BYTES);
    memset(&sl->rc, 0, sizeof(sl->rc));
    decode_car(&c, &st);
    st.stamp = sl->stamp;
    netcar_take(&sl->rc, &st);
    {
        float gy;
        int tri = 0;
        if (track_ground_mt(st.pos[0], st.pos[1] + 1.0f, st.pos[2], 0.5f, &tri, &gy, 0, 0)) sl->ride = st.pos[1] - gy;
        else sl->ride = -1.0e9f;
    }
    map_build();
    race_net_ride(ai);
    say("net: hot swap: slot %d's car shown here as a remote car (field car %d) from its state at %.3f s, its %d laps, best %.3f s", s, ai, sl->stamp,
        score->laps, (double)score->best);
}

/* Each frame on a client: a swap's countdown, and the driver's hand-over at its time (the setup's parts with Driver Swap
   Setups, the state, then the player out of the car and a passenger of it). */
static void swap_frame(void) {
    char text[96];
    double now = race_clock();
    Peer *co;
    int n;
    if (!g_swap_mode || !race_active()) return;
    n = (int)floor(g_swap_t + 0.5 - now);
    if (g_swap_mode == 2) {
        if (now <= g_swap_t + 10.0) {
            snprintf(text, sizeof(text), "%s %d %s", lang_tr("You Gain Control In:"), n < 0 ? 0 : n, lang_tr(n <= 1 ? "second" : "seconds"));
            race_net_countdown(lang_tr("You Gain Control In:"), text);
        } else {
            g_swap_mode = 0;
            race_net_countdown(lang_tr("You Gain Control In:"), "");
        }
        return;
    }
    if (now < g_swap_t) {
        snprintf(text, sizeof(text), "%s %d %s", lang_tr("You Lose Control In:"), n, lang_tr(n <= 1 ? "second" : "seconds"));
        race_net_countdown(lang_tr("You Lose Control In:"), text);
        return;
    }
    race_net_countdown(lang_tr("You Lose Control In:"), "");
    /* (the host's own car: its co-driver riding it, the setup's parts and the state to him alone) */
    co = g_role == NET_ROLE_HOST && own_slot() >= 0 ? codriver_peer(own_slot(), g_swap_name) : 0;
    if (g_role == NET_ROLE_HOST && !co) {
        say("net: hot swap of the host's own car: %s no longer rides it, the swap given up", g_swap_name);
        g_swap_mode = 0;
        return;
    }
    if (own_slot() >= 0 && sample_slot(own_slot(), 0)) {
        NetEvent e;
        NetSwap w;
        AiNetScore score;
        Slot *sl = &g_slot[own_slot()];
        int s = own_slot(), k, total = phys_setting_count(),
            with = (g_role == NET_ROLE_HOST ? net_option("Driver Swap Setups", 1) > 0.5f : (g_si.bits & NET_SI_SWAP_SETUPS) != 0) && total > 0 && total <= 4096;
        if (with) {
            /* The setup in parts (sub_528670 with Driver Swap Setups: the garage's settings). */
            for (k = 0; k < total; k += NET_SETUP_PART) {
                NetSetup st;
                int j;
                memset(&st, 0, sizeof(st));
                st.first = (uint16_t)k;
                st.total = (uint16_t)total;
                st.count = (uint8_t)(total - k < NET_SETUP_PART ? total - k : NET_SETUP_PART);
                for (j = 0; j < st.count; j++) st.v[j] = (uint16_t)phys_setting(k + j)->setting;
                memset(&e, 0, sizeof(e));
                e.slot = (uint8_t)s;
                e.stamp_ms = stamp_ms(now);
                net_make_setup(&e, &st);
                send_event(co, &e);
            }
        }
        memset(&w, 0, sizeof(w));
        w.slot = (uint8_t)s;
        w.at = (float)now;
        str_copy(w.name, sizeof(w.name), g_swap_name);
        w.has_state = 1;
        {
            /* The car's inner state (sub_56B270): the game's 120 bytes. */
            PhysInner in;
            NetInner ni;
            memset(&ni, 0, sizeof(ni));
            if (phys_inner_get(&in)) {
                for (k = 0; k < 4; k++) {
                    int j;
                    ni.off[k] = (uint8_t)in.off[k];
                    ni.corner[k] = (uint8_t)in.off[k];
                    ni.flat[k] = (uint8_t)in.flat[k];
                    ni.bend[k] = in.bend[k];
                    for (j = 0; j < 3; j++) ni.tread[k][j] = in.tread[k][j];
                    ni.carcass[k] = in.carcass[k];
                    ni.wear[k] = in.wear[k];
                    ni.brake_temp[k] = in.brake_temp[k];
                    ni.disc[k] = in.disc[k];
                    ni.disc_fail[k] = in.disc_fail[k];
                }
                ni.fuel = in.fuel;
                for (k = 0; k < 7; k++) ni.aero[k] = in.aero[k];
                ni.life = (float)(in.life > 3.4028235e38 ? 3.4028235e38 : in.life);
            }
            net_inner_pack(&ni, w.inner);
        }
        w.laps = (uint16_t)(race_lap() > 0 ? race_lap() : 0);
        w.setups = (uint8_t)with;
        w.pit = (uint8_t)g_swap_pit;
        race_net_score_get(&score);
        w.laps = (uint16_t)(score.laps > 0 ? (score.laps < 9999 ? score.laps : 9999) : 0);
        w.lap_open = (uint8_t)(score.lap_open != 0);
        w.s1 = (uint8_t)(score.s1 & 3);
        w.lap_start = score.lap_open ? score.lap_start : -1.0f;
        w.split[0] = score.split[0];
        w.split[1] = score.split[1];
        w.best = score.best;
        w.last = score.last;
        memset(&e, 0, sizeof(e));
        e.slot = (uint8_t)s;
        e.stamp_ms = stamp_ms(now);
        net_make_swap(&e, &w);
        send_event(co, &e);
        {
            float v = sqrtf(sl->vel[0] * sl->vel[0] + sl->vel[1] * sl->vel[1] + sl->vel[2] * sl->vel[2]);
            say("net: hot swap: %s takes this machine's car (slot %d, %d laps, %.2f l, the setup %s) at %.3f s, left at %.3f,%.3f,%.3f, %.2f m/s "
                "(%.1f km/h)",
                g_swap_name, s, w.laps, (double)phys_fuel(), with ? "passed" : "not passed", now, (double)sl->pos[0], (double)sl->pos[1],
                (double)sl->pos[2], (double)v, (double)v * 3.6);
        }
        /* This machine rides the car now: the player leaves it, and the slot's car is a remote car here at once, shown
           from its last state (sub_59F670(2, 1): the vehicle keeps its pose and becomes remote, its driver the co-driver,
           sub_47F770), until the co-driver's states come. */
        race_net_hand_car();
        sl->local = 0;
        if (g_role == NET_ROLE_HOST) {
            /* the host's own car is its co-driver's now: shown here as his, the host its passenger (sub_52D580) */
            shown_from_own(s, &score);
            slot_driver_change(s, 0, co);
        } else {
            g_own_slot = -1;
            g_ride = s;
            shown_from_own(s, &score);
        }
    }
    g_swap_mode = 0;
}

/* Step 5 (the port's): a client made administrator presses the monitor's Boot, Add AI, Restart Race or Restart Weekend:
   the command sent to the server, sealed, which runs it as the host's own buttons; 1 sent. */
int net_admin_button(const char *kind, int ai_pick) {
    char line[NET_CHAT_MAX + 1];
    int s;
    if (g_role != NET_ROLE_CLIENT || g_own_slot < 0 || !(g_slot[g_own_slot].role & NET_VR_ADMIN)) return 0;
    if (strcmp(kind, "APP_BUTTON_MULTIPLAYER_KICK") == 0) {
        s = slot_of_ai(ai_pick);
        if (s < 0 || !g_slot[s].used) return 0;
        snprintf(line, sizeof(line), "/boot %s", g_slot[s].name);
    } else if (strcmp(kind, "APP_BUTTON_MULTIPLAYER_ADDAI") == 0) {
        str_copy(line, sizeof(line), "/addai");
    } else if (strcmp(kind, "APP_BUTTON_MULTIPLAYER_RESTART_RACE") == 0) {
        str_copy(line, sizeof(line), "/restartrace");
    } else if (strcmp(kind, "APP_BUTTON_MULTIPLAYER_RESTART_EVENT") == 0) {
        str_copy(line, sizeof(line), "/restartweekend");
    } else {
        return 0;
    }
    say("net: %s pressed by an administrator: %s sent to the server, sealed", kind, line);
    return seal_send(line);
}

int net_boot_ai(int ai_index, const char *reason) {
    int s = slot_of_ai(ai_index);
    Peer *pe = s >= 0 ? peer_by_slot(s) : 0;
    NetBye b;
    uint8_t pl[NET_PAYLOAD];
    char line[160];
    if (g_role != NET_ROLE_HOST || !pe) return 0;
    b.reason = 1;
    snprintf(b.text, sizeof(b.text), "You have been booted%s%s", reason && reason[0] ? ": " : "", reason ? reason : "");
    send_rel(pe, NET_BYE, pl, net_write_bye(pl, NET_PAYLOAD, &b));
    snprintf(line, sizeof(line), "%s was removed from the game: %s", pe->name, reason && reason[0] ? reason : "Booted");
    system_message(line);
    pe->closing = 1;
    pe->close_at = now_s() + 2.0;
    return 1;
}

/* A client gone (left, booted, timed out): its car unloaded (spec_multijoueur 8.8), the others told. */
static void drop_peer(Peer *pe, const char *why, int announce) {
    char line[160];
    int s = pe->slot;
    if (g_peer && pe >= g_peer && pe < g_peer + NET_PEERS) netdl_host_drop((int)(pe - g_peer));
    say("net: %s dropped: %s (sent %u datagrams, %u again; received %u, %u duplicates)", pe->name, why, pe->conn.pkts_out, pe->conn.resent,
        pe->conn.pkts_in, pe->conn.dups);
    nc_peer_gone(pe, why);
    if (s >= 0 && s < NET_SC_SLOT && g_slot[s].used && announce && car_hold(s, 0)) {
        /* step 5 (~MP Car Hold, the port's): a driver who left or whose line went silent (not one booted) keeps his car;
           the server's AI drives it until he comes back or the hold ends (hold_frame) */
        send_vehicle_all(s, pe);
        snprintf(line, sizeof(line), port_tr("%s left: the AI holds his car for %d s."), pe->name, (int)(g_hold_s + 0.5f));
        system_message(line);
        say("net: %s's car (slot %d) held by the AI for %.0f s (%s)", pe->name, s, (double)g_hold_s, why);
        free(pe->svm);
        pe->svm = 0;
        pe->on = 0;
        return;
    }
    if (s >= 0 && s < NET_SLOTS && g_slot[s].used) {
        /* Its record kept for its return (sub_52A480). */
        int laps = 0, k = g_gone_n < GONE_MAX ? g_gone_n++ : GONE_MAX - 1;
        float best = 0;
        if (g_slot[s].ai >= 0) ai_timing(g_slot[s].ai, &laps, &best, 0, 0);
        str_copy(g_gone[k].name, sizeof(g_gone[k].name), g_slot[s].name);
        str_copy(g_gone[k].veh, sizeof(g_gone[k].veh), g_slot[s].veh);
        g_gone[k].uid = g_slot[s].uid;
        memcpy(g_gone[k].upgrade, g_slot[s].upgrade, 8);
        g_gone[k].laps = laps;
        if (g_slot[s].ai >= 0) race_boot(g_slot[s].ai);
        slot_clear(s);
        send_vehicle_all(s, pe);
    }
    if (announce) {
        snprintf(line, sizeof(line), "%s left the game.", pe->name);
        system_message(line);
    }
    free(pe->svm);
    pe->svm = 0;
    pe->on = 0;
}

/* Edit Grid's Accept on the host's page (sub_4C1550 -> sub_522420): the qualifying order edited by hand; a joiner after
   it makes the server warn (sub_530820). */
void net_grid_edited(void) {
    char line[400];
    int id[NET_SLOTS + 1], n, k;
    size_t at;
    if (g_role != NET_ROLE_HOST) return;
    g_grid_edited = 1;
    n = race_grid_order(id, NET_SLOTS);
    at = (size_t)snprintf(line, sizeof(line), "net: Edit Grid: the qualifying order enacted:");
    for (k = 0; k < n && at < sizeof(line); k++) {
        int sl = id[k] < 0 ? 0 : slot_of_ai(id[k]);
        at += (size_t)snprintf(line + at, sizeof(line) - at, " %d.%s", k + 1, slot_name(sl));
    }
    say("%s", line);
}

void net_field_changed(void) {
    int s;
    if (g_role != NET_ROLE_HOST) return;
    dl_items_update();
    for (s = 0; s < NET_SLOTS; s++) {
        int was = g_slot[s].used;
        if (s == g_host_own) continue;
        if (was && g_slot[s].local && (g_slot[s].ai < 0 || !ai_present(g_slot[s].ai))) {
            slot_clear(s);
            send_vehicle_all(s, 0);
        }
    }
    for (s = 0; s < ai_count(); s++) {
        int v = ai_slot(s), k;
        if (v > 0 && v < NET_SLOTS && ai_present(s) && !ai_remote(s) && slot_by_vslot(v) < 0) {
            host_slots();
            if ((k = slot_by_vslot(v)) >= 0) send_vehicle_all(k, 0);
        }
    }
}

/* ---- crossings ---- */

void net_cross(int vslot, int line, double crossing, float into, int lap, float fuel) {
    int s = -1;
    if (g_role == NET_ROLE_NONE || g_xout_n >= XQ || line < 0 || line > 2) return;
    if (vslot == 0) s = own_slot();
    else if (g_role == NET_ROLE_HOST && vslot > 0 && vslot < NET_SLOTS && (s = slot_by_vslot(vslot)) >= 0 && !g_slot[s].local) s = -1;
    if (s < 0) return;
    if (g_gap) say("mpgap cross out s=%d line=%d lap=%d t=%.3f", s, line, lap, crossing);
    g_xout[g_xout_n].slot = s;
    g_xout[g_xout_n].line = line;
    g_xout[g_xout_n].lap = lap < 0 ? 0 : lap > 9999 ? 9999 : lap;
    g_xout[g_xout_n].t = crossing;
    g_xout[g_xout_n].into = into < -1.0f ? -1.0f : into;
    g_xout[g_xout_n].fuel = (uint8_t)(fuel <= 0 ? 0 : fuel >= 1 ? 255 : (int)(fuel * 255.0f + 0.5f));
    g_xout_n++;
}

/* The server's safety car crossed a line (ai.c, on the steps' thread): slot 104's crossing to every client. */
static void sc_cross(int line, double crossing) {
    if (g_role != NET_ROLE_HOST || g_xout_n >= XQ || line < 0 || line > 2) return;
    g_xout[g_xout_n].slot = NET_SC_SLOT;
    g_xout[g_xout_n].line = line;
    g_xout[g_xout_n].lap = 0;
    g_xout[g_xout_n].t = crossing;
    g_xout[g_xout_n].into = -1.0f;
    g_xout[g_xout_n].fuel = 0;
    g_xout_n++;
}

int net_take_cross(int ai_index, int *line, double *crossing, float *into) {
    int s = ai_index == -2 ? NET_SC_SLOT : slot_of_ai(ai_index);
    Slot *sl;
    if (s < 0) return 0;
    sl = &g_slot[s];
    if (sl->xq_n <= 0) return 0;
    *line = sl->xq_line[0];
    *crossing = sl->xq_t[0];
    *into = sl->xq_into[0];
    sl->xq_n--;
    memmove(sl->xq_line, sl->xq_line + 1, (size_t)sl->xq_n);
    memmove(sl->xq_t, sl->xq_t + 1, sizeof(double) * (size_t)sl->xq_n);
    memmove(sl->xq_into, sl->xq_into + 1, sizeof(float) * (size_t)sl->xq_n);
    return 1;
}

static void cross_in(const NetEvent *e) {
    NetCrossing c;
    Slot *sl;
    if (!net_read_crossing(e, &c) || e->slot >= NET_SLOTS) return;
    sl = &g_slot[e->slot];
    {
        /* The server's safety car's crossings come for slot 104 (a client takes them, sub_5B2A90). */
        int sc = e->slot == NET_SC_SLOT && g_role == NET_ROLE_CLIENT, no = (!sl->used && !sc) || sl->local || e->slot == g_own_slot || sl->xq_n >= XQ;
        if (g_gap || sc) say("%s cross in s=%d line=%d lap=%d t=%.3f%s", sc ? "net: the safety car's" : "mpgap", e->slot, c.line, c.lap, c.crossing,
                             no ? " (not taken)" : "");
        if (no) return;
    }
    sl->xq_line[sl->xq_n] = c.line;
    sl->xq_t[sl->xq_n] = c.crossing;
    sl->xq_into[sl->xq_n] = c.into_lap;
    sl->xq_n++;
}

static void send_crossings(void) {
    int k;
    for (k = 0; k < g_xout_n; k++) {
        NetEvent e;
        NetCrossing c;
        uint8_t pl[NET_PAYLOAD];
        int n;
        memset(&e, 0, sizeof(e));
        c.line = (uint8_t)g_xout[k].line;
        c.lap = (uint16_t)g_xout[k].lap;
        c.crossing = g_xout[k].t;
        c.into_lap = g_xout[k].into;
        c.fuel = g_xout[k].fuel;
        e.slot = (uint8_t)g_xout[k].slot;
        e.stamp_ms = (uint32_t)(g_xout[k].t > 0 ? g_xout[k].t * 1000.0 : 0);
        net_make_crossing(&e, &c);
        n = net_write_event(pl, NET_PAYLOAD, &e);
        if (g_role == NET_ROLE_HOST) broadcast_rel(NET_EVENT, pl, n, 0);
        else send_rel(&g_srv, NET_EVENT, pl, n);
    }
    g_xout_n = 0;
}

/* ---- the pit stops (protocol 15): what the animated crew of a remote car follows ----

   The game applies its crew's event to a remote car (sub_5A7520, sub_491C60: the replay's too); the port's animated crew
   (crew.h) of a remote car follows the stop its own machine serves: the state (in the lane, served, leaving), the crew's
   call and the car's approach, the service's start and release, each wheel's jacks, the fuel's flow, the tyres changed
   and a stop/go served alone. Each machine sends its own cars' (a client its car, the server its player's and its AI
   cars'), reliably, when it changes (0.25 s apart at most but at a change of state); the server passes a client's to the
   others. Its times are on the session clock, which every machine shares (spec_multijoueur 11.1). The stall, the garage
   and the wheels' places are each machine's own (the garages are the server's: they agree). */
static void stop_pack(const AiCrewStop *a, NetStop *o) {
    int w;
    memset(o, 0, sizeof(*o));
    if (!a || a->call < 0) return;
    o->state = (uint8_t)(a->heading ? 2 : a->stop ? 3 : 4);
    o->plan = (uint8_t)(a->plan & 15);
    o->stopgo = (uint8_t)(a->stopgo != 0);
    o->call = a->call;
    o->app = a->app;
    o->t0 = a->t0;
    o->until = a->until;
    for (w = 0; w < 4; w++) {
        o->up[w] = a->up[w];
        o->down[w] = a->down[w];
    }
    o->flow_t0 = a->flow_t0;
    o->flow_end = a->flow_end;
}

static void stops_frame(double now) {
    int s;
    if (!race_active()) return;
    for (s = 0; s < NET_SLOTS; s++) {
        Slot *sl = &g_slot[s];
        AiCrewStop a;
        NetStop n;
        int have;
        if (!sl->used) continue;
        if (s == own_slot()) have = race_net_stop(&a);
        else if (g_role == NET_ROLE_HOST && sl->local && sl->ai >= 0 && ai_present(sl->ai) && !ai_remote(sl->ai)) have = ai_crew_stop(sl->ai, &a) && a.call >= 0;
        else continue;
        stop_pack(have ? &a : 0, &n);
        if (memcmp(&n, &sl->stop_sent, sizeof(n)) == 0 || (n.state == sl->stop_sent.state && now < sl->stop_t + 0.25)) continue;
        {
            NetEvent e;
            uint8_t pl[NET_PAYLOAD];
            int len;
            memset(&e, 0, sizeof(e));
            e.slot = (uint8_t)s;
            e.stamp_ms = stamp_ms(race_clock());
            net_make_stop(&e, &n);
            len = net_write_event(pl, NET_PAYLOAD, &e);
            if (g_role == NET_ROLE_HOST) broadcast_rel(NET_EVENT, pl, len, 0);
            else send_rel(&g_srv, NET_EVENT, pl, len);
            if (g_gap) say("mpgap stop out s=%d state=%d call=%.2f app=%.2f t0=%.2f until=%.2f plan=%d stopgo=%d", s, n.state, (double)n.call,
                           (double)n.app, (double)n.t0, (double)n.until, n.plan, n.stopgo);
        }
        sl->stop_sent = n;
        sl->stop_t = now;
    }
}

/* A remote car's stop (a client's on the server: passed to the other clients). */
static void stop_in(const NetEvent *e, const uint8_t *pl, int len, const Peer *from) {
    NetStop n;
    AiCrewStop a;
    const Slot *sl;
    int w;
    if (!net_read_stop(e, &n) || e->slot >= NET_SLOTS) {
        refused(__func__);
        return;
    }
    if (from) broadcast_rel(NET_EVENT, pl, len, from);
    sl = &g_slot[e->slot];
    if (g_gap) say("mpgap stop in s=%d state=%d call=%.2f app=%.2f t0=%.2f until=%.2f plan=%d stopgo=%d", e->slot, n.state, (double)n.call,
                   (double)n.app, (double)n.t0, (double)n.until, n.plan, n.stopgo);
    if (!sl->used || sl->local || e->slot == own_slot() || sl->ai < 0 || !ai_remote(sl->ai)) return;
    memset(&a, 0, sizeof(a));
    a.call = n.state ? n.call : -1.0f;
    a.heading = n.state == 2;
    a.stop = n.state == 3;
    a.app = n.app;
    a.t0 = n.t0;
    a.until = n.until;
    for (w = 0; w < 4; w++) {
        a.up[w] = n.up[w];
        a.down[w] = n.down[w];
    }
    a.flow_t0 = n.flow_t0;
    a.flow_end = n.flow_end;
    a.plan = n.plan;
    a.stopgo = n.stopgo;
    ai_remote_stop(sl->ai, &a);
}

/* ---- the damaged cars seen by the others (protocol 20; docs/MULTIPLAYER.md, "The damaged cars seen by the others") ----

   The game sends a car's class 1 events to the other machines (spec_multijoueur 9.1), its dents among them (sub_5A5250:
   class 1 sub-type 7, its point and vector), and they dent the car there as here; the port's hubs (~Hub Damage: a wheel
   moved, turned, rubbing or locked, the pieces hanging, the halves the air tore off) are the port's own and go the same
   way. Each machine sends its own cars' (a client its car, the server its player's and its AI cars') as its physics
   leaves them (race.c dents_take), reliably: a dent lost would leave the body otherwise for good. The server passes a
   client's to the others and gives a joiner every car's hubs as they stand (a dent before its join it does not see, as
   in the game). Until 4 December 2026 none went: a remote car's wheel its own machine had locked turned no more and
   stood in its place, its hub drawn straight, its body whole. */
#define DMG_RING 256
static struct {
    uint8_t slot;
    NetDamage d;
} g_dmg_out[DMG_RING];
static int g_dmg_out_n, g_dmg_lost;
static double g_dmg_ev_out, g_dmg_b_out, g_dmg_ev_in; /* since the last statistics' line: events and bytes sent, events taken */

void net_damage_local(int car, const NetDamage *d) {
    int s, k;
    if (g_role == NET_ROLE_NONE || !race_active() || !d || d->kind > 1 || (d->kind == 0 && (d->count < 1 || d->count > NET_DMG_OPS))) return;
    s = car == 0 ? own_slot() : g_role == NET_ROLE_HOST ? slot_of_ai(car - 1) : -1;
    if (s < 0 || s >= NET_SLOTS || !g_slot[s].used || (car && !g_slot[s].local)) return;
    /* A body's operations join the last ones of the same car not sent yet. */
    if (d->kind == 0 && g_dmg_out_n > 0) {
        NetDamage *last = &g_dmg_out[g_dmg_out_n - 1].d;
        if (g_dmg_out[g_dmg_out_n - 1].slot == s && last->kind == 0 && last->count + d->count <= NET_DMG_OPS) {
            for (k = 0; k < d->count; k++) last->op[last->count++] = d->op[k];
            return;
        }
    }
    if (g_dmg_out_n >= DMG_RING) {
        g_dmg_lost++;
        return;
    }
    g_dmg_out[g_dmg_out_n].slot = (uint8_t)s;
    g_dmg_out[g_dmg_out_n].d = *d;
    g_dmg_out_n++;
}

static int ready_peers(const Peer *except) {
    int k, n = 0;
    for (k = 0; g_peer && k < NET_PEERS; k++) {
        const Peer *pe = &g_peer[k];
        if (pe->on && pe != except && pe->ready && !pe->closing) n++;
    }
    return n;
}

/* This machine's cars' damage of the frame's steps, out: to every client (the server), to the server (a client). */
static void damage_frame(void) {
    int k;
    if (g_dmg_lost) {
        say("net: damage: %d change(s) of this machine's cars not sent (more than %d in a frame)", g_dmg_lost, DMG_RING);
        g_dmg_lost = 0;
    }
    for (k = 0; k < g_dmg_out_n; k++) {
        NetEvent e;
        uint8_t pl[NET_PAYLOAD];
        int len;
        memset(&e, 0, sizeof(e));
        e.slot = g_dmg_out[k].slot;
        e.stamp_ms = stamp_ms(race_clock());
        net_make_damage(&e, &g_dmg_out[k].d);
        len = net_write_event(pl, NET_PAYLOAD, &e);
        if (len <= 0) continue;
        if (g_role == NET_ROLE_HOST) {
            int n = ready_peers(0);
            broadcast_rel(NET_EVENT, pl, len, 0);
            g_dmg_ev_out += n;
            g_dmg_b_out += (double)n * len;
        } else {
            send_rel(&g_srv, NET_EVENT, pl, len);
            g_dmg_ev_out += 1;
            g_dmg_b_out += len;
        }
        if (g_gap) say("mpgap damage out s=%d kind=%d count=%d", e.slot, g_dmg_out[k].d.kind, g_dmg_out[k].d.count);
    }
    g_dmg_out_n = 0;
}

/* A remote car's damage (a client's own car's on the server: passed to the other clients). */
static void damage_in(const NetEvent *e, const uint8_t *pl, int len, const Peer *from) {
    NetDamage d;
    const Slot *sl;
    if (!net_read_damage(e, &d) || e->slot >= NET_SLOTS) {
        refused(__func__);
        return;
    }
    g_dmg_ev_in += 1;
    if (from) {
        int n = ready_peers(from);
        broadcast_rel(NET_EVENT, pl, len, from);
        g_dmg_ev_out += n;
        g_dmg_b_out += (double)n * len;
    }
    sl = &g_slot[e->slot];
    if (g_gap) say("mpgap damage in s=%d kind=%d count=%d", e->slot, d.kind, d.count);
    if (!sl->used || sl->local || e->slot == own_slot() || sl->ai < 0 || !ai_remote(sl->ai)) return;
    race_damage_remote(sl->ai, &d);
}

/* Every car's hubs as they stand, to a joiner (only: one client). */
static void host_hubs(Peer *only) {
    int s;
    for (s = 0; s < NET_SLOTS; s++) {
        const Slot *sl = &g_slot[s];
        NetDamage d;
        NetEvent e;
        uint8_t pl[NET_PAYLOAD];
        int len, car;
        if (!sl->used || s == only->slot) continue;
        car = s == own_slot() ? 0 : sl->ai >= 0 ? 1 + sl->ai : -1;
        if (car < 0 || !race_net_hubs(car, &d)) continue;
        memset(&e, 0, sizeof(e));
        e.slot = (uint8_t)s;
        e.stamp_ms = stamp_ms(race_clock());
        net_make_damage(&e, &d);
        len = net_write_event(pl, NET_PAYLOAD, &e);
        if (len <= 0) continue;
        send_rel(only, NET_EVENT, pl, len);
        g_dmg_ev_out += 1;
        g_dmg_b_out += len;
    }
}

/* ---- the server's weather (spec_multijoueur 9.1: class 1 subtypes 4 and 5) ---- */

/* The server's session weather last told (its serial), and its state last sent and when. */
static int g_wx_serial = -1;
static uint8_t g_wx_sent[14];
static double g_wx_t;
/* A client's latest setup and state from the server, and the serial whose setup it applied. */
static NetWeather g_wx_in, g_wx_in_state;
static int g_wx_in_ok, g_wx_in_state_ok, g_wx_applied = -1;

/* The server: its session's setup (to every client at each new session, to a joiner), then its state (at once after the
   setup; then when it differs from the last sent or 2.5 s after it, as the game records it, rp_weather_record; 0.5 s
   apart at least: the weather's update runs once a second). only: one client. */
static void host_weather(Peer *only) {
    NetEvent e;
    NetWeather w;
    int mode;
    if (!race_active()) return;
    memset(&w, 0, sizeof(w));
    w.serial = (uint16_t)race_session_serial(0);
    race_net_weather_setup(&w.seed, &mode, &w.start, &w.scale);
    w.mode = (uint8_t)(mode < 0 || mode > 6 ? 0 : mode);
    w.m4_seed = wfx_mode4_seed();
    if (w.start < 0) w.start = 0;
    if (w.start > 86400.0) w.start = 86400.0;
    track_cloud_maps(w.cloud_s, w.cloud_r, sizeof(w.cloud_s));
    memset(&e, 0, sizeof(e));
    e.slot = 255;
    e.stamp_ms = stamp_ms(race_clock());
    net_make_weather(&e, &w);
    send_event(only, &e);
    w.what = 1;
    weather_pack(w.state);
    net_make_weather(&e, &w);
    send_event(only, &e);
    if (!only) {
        say("net: the weather of session %u sent: seed 0x%08X, Weather mode %u, start %.0f s, scale %.2f, mode 4 seed 0x%08X, clouds \"%s\" \"%s\"",
            (unsigned)w.serial, w.seed, (unsigned)w.mode, w.start, (double)w.scale, w.m4_seed, w.cloud_s, w.cloud_r);
        memcpy(g_wx_sent, w.state, sizeof(g_wx_sent));
        g_wx_t = now_s();
    }
}

static void host_weather_watch(double now) {
    NetEvent e;
    NetWeather w;
    int serial;
    if (!race_active()) return;
    serial = (int)(race_session_serial(0) & 0xFFFFu);
    if (serial != g_wx_serial) {
        g_wx_serial = serial;
        host_weather(0);
        return;
    }
    memset(&w, 0, sizeof(w));
    w.what = 1;
    w.serial = (uint16_t)serial;
    weather_pack(w.state);
    if (memcmp(w.state, g_wx_sent, sizeof(w.state)) == 0 && now - g_wx_t < 2.5) return;
    if (now - g_wx_t < 0.5) return;
    memset(&e, 0, sizeof(e));
    e.slot = 255;
    e.stamp_ms = stamp_ms(race_clock());
    net_make_weather(&e, &w);
    send_event(0, &e);
    memcpy(g_wx_sent, w.state, sizeof(g_wx_sent));
    g_wx_t = now;
}

/* A client: the setup of the session it follows starts its weather again with the server's; then each state. */
static void client_weather_apply(void) {
    if (g_wx_in_ok && (int)g_wx_in.serial == g_follow_serial && g_wx_applied != g_follow_serial && race_active()) {
        race_net_weather(g_wx_in.seed, g_wx_in.mode, g_wx_in.m4_seed, g_wx_in.start, g_wx_in.scale, g_wx_in.cloud_s, g_wx_in.cloud_r);
        g_wx_applied = g_follow_serial;
        say("net: the server's weather for session %d: seed 0x%08X, Weather mode %u, start %.0f s, scale %.2f, clouds \"%s\" \"%s\"",
            g_follow_serial, g_wx_in.seed, (unsigned)g_wx_in.mode, g_wx_in.start, (double)g_wx_in.scale, g_wx_in.cloud_s, g_wx_in.cloud_r);
    }
    if (g_wx_in_state_ok && g_wx_applied == g_follow_serial && (int)g_wx_in_state.serial == g_follow_serial && race_active()) {
        race_net_weather_state(g_wx_in_state.state);
        g_wx_in_state_ok = 0;
    }
}

static void weather_in(const NetEvent *e) {
    NetWeather w;
    if (!net_read_weather(e, &w)) {
        refused(__func__);
        return;
    }
    if (w.what == 0) {
        g_wx_in = w;
        g_wx_in_ok = 1;
    } else {
        g_wx_in_state = w;
        g_wx_in_state_ok = 1;
    }
}

/* ---- the setups sent and fixed (spec_multijoueur 6.3; docs/MULTIPLAYER.md, step 3) ---- */

/* The game's message holds the garage's notches (class 5 subtype 38, sub_5B3D30) and its receiver writes them as a .svm
   (sub_5B77B0); the port's holds the .svm text the sender's garage writes, notes blanked (netsvm.h), in parts on the
   reliable layer (NET_SVM). Only a text a bounded reader took (netsvm_check) is relayed, kept or loaded; it is written
   only under the profile's Settings folder (garage.c), never run. */
static uint16_t g_svm_serial;
static NetSvmRx g_svm_crx;           /* a client's setup being received (the server's relay, one at a time) */
static char g_svm_out[NET_SVM_MAX + 2];
static double g_svm_press = -10.0;   /* the vote page's Setup pressed (its 3 s, sub_4C2540) */

/* This machine's own car's slot: the server's is always slot 0 (the port's server drives it), a client's the one the
   server gave it (-1 none: a spectator, a passenger). */
static int svm_own(void) {
    return own_slot();
}

/* One setup to one peer, in parts; 0 when its reliable window cannot take them all now (nothing sent then). */
static int svm_send(Peer *p, int what, int from, int to, const char *text, int n) {
    NetSvm m;
    uint8_t pl[NET_PAYLOAD], sha[32];
    int k, parts = (n + NET_SVM_PART - 1) / NET_SVM_PART;
    if (!p || n <= 0 || n > NET_SVM_MAX) return 0;
    net_sha256(text, (size_t)n, sha);
    /* Its parts and room for the session's own messages (the downloads keep to half the window, netdl.c). */
    if (netrel_pending(&p->conn) + parts > NET_REL_WINDOW - 4) return 0;
    g_svm_serial++;
    for (k = 0; k < parts; k++) {
        int at = k * NET_SVM_PART, len = n - at < NET_SVM_PART ? n - at : NET_SVM_PART;
        memset(&m, 0, sizeof(m));
        m.what = (uint8_t)what;
        m.from = (uint8_t)from;
        m.to = (uint8_t)to;
        m.serial = g_svm_serial;
        m.part = (uint8_t)k;
        m.parts = (uint8_t)parts;
        m.total = (uint16_t)n;
        m.len = (uint16_t)len;
        memcpy(m.data, text + at, (size_t)len);
        memcpy(m.sha, sha, 32);
        if (!send_rel(p, NET_SVM, pl, net_write_svm(pl, NET_PAYLOAD, &m))) return 0;
    }
    return 1;
}

/* A setup another player sent, kept as the game keeps it (sub_526750 with Keep Received Setups: 0 not accepted, 1 kept
   until the next track, 2 until the program ends, 3 for ever): Settings/Received/<sender's name><NN>.svm, then
   "<name> sent a garage setup (see Received folder)" in the chat box (sub_521680). */
static void svm_keep(int from, const char *text) {
    int keep = (int)settings_value("Keep Received Setups", 1);
    const char *name = from >= 0 && from < NET_SLOTS && g_slot[from].used ? g_slot[from].name : lang_tr("Unknown");
    char base[64], path[PATH_CAP], line[NET_CHAT_MAX + NET_NAME_MAX + 8];
    if (keep <= 0) {
        say("net: setup: %s's setup not kept (Keep Received Setups 0)", name);
        return;
    }
    netsvm_file_base(name, base, sizeof(base));
    if (!garage_received_save(base, text, path, sizeof(path))) {
        say("net: setup: %s's setup could not be written (no player's folder?)", name);
        return;
    }
    say("net: setup: %s's setup kept as %s (%d bytes)", name, path, (int)strlen(text));
    snprintf(line, sizeof(line), "%s %s", name, lang_tr("sent a garage setup (see Received folder)"));
    show(line);
}

/* The server's relay of a setup (sub_524280): to the node of every client's car but the sender's whose slot is the
   target, or to all of them for 255 ("everybody or player selected in grid"); a spectator has no car and gets none. */
static void svm_relay(const Peer *except, int from, int to, const char *text, int n) {
    int k, sent = 0, busy = 0;
    for (k = 0; g_peer && k < NET_PEERS; k++) {
        Peer *q = &g_peer[k];
        if (!q->on || !q->ready || q == except || q->slot < 0 || q->spectator || q->slot == from) continue;
        if (to != 255 && to != q->slot) continue;
        if (svm_send(q, NET_SVM_SENT, from, to, text, n)) sent++;
        else busy++;
    }
    say("net: setup: %s's setup relayed to %d client(s)%s", slot_name(from), sent,
        busy ? ", not to the ones whose window is full" : "");
}

/* The vote page's Setup (sub_4C2540 code 167): this player's garage setup to the others, or to the driver picked in the
   monitor's grid (ai_pick: its field entry; -1 this machine's own car; -2 none: everybody). Pressed again only 3 s
   later. 1 sent ("You sent a garage setup."). */
int net_send_setup(int ai_pick) {
    char *raw, why[96];
    double now = now_s();
    int n, to;
    if (g_role != NET_ROLE_HOST && g_role != NET_ROLE_CLIENT) return 0;
    if (now - g_svm_press < 3.0) return 0;
    g_svm_press = now;
    /* A car of its own (sub_41A570): a spectator or a passenger has no setup to send. */
    if (svm_own() < 0 || net_spectating()) return 0;
    raw = garage_setup_text();
    if (!raw) return 0;
    n = netsvm_check(raw, (int)strlen(raw), g_svm_out, (int)sizeof(g_svm_out), 1, why, sizeof(why));
    free(raw);
    if (!n) {
        say("net: setup: the garage's setup not sent: %s", why);
        return 0;
    }
    to = ai_pick >= 0 ? slot_of_ai(ai_pick) : ai_pick == -1 ? svm_own() : 255;
    if (to < 0 || to >= NET_SLOTS) to = 255;
    if (g_role == NET_ROLE_CLIENT) {
        if (!svm_send(&g_srv, NET_SVM_SENT, g_own_slot, to, g_svm_out, n)) {
            say("net: setup: not sent, the connection's window is full");
            return 0;
        }
        say("net: setup: the garage's setup sent to the server for %s (%d bytes)", to == 255 ? "everybody" : slot_name(to), n);
    } else {
        svm_relay(0, 0, to, g_svm_out, n);
    }
    return 1;
}

/* The game's Request Replay (APP_Button_Multiplayer_Request_Replay, sub_4C2540 code 166 -> sub_522C50): a client asks
   the server's file REPLAYFILE (the transfer's type 2, spec_multijoueur 14), which the server turns into its current
   replay (sub_51F720); the port's download (netdl.h: manifest, the box, the SHA-256, the type's limit) brings it into this
   machine's replays. Pressed again only 3 s later; nothing on a server (sub_522C50 asks only as a client). 1 asked. */
static double g_replay_press = -10.0;

int net_request_replay(void) {
    double now = now_s();
    if (g_role != NET_ROLE_CLIENT || now - g_replay_press < 3.0) return 0;
    g_replay_press = now;
    return netdl_client_ask_replay();
}

/* A setup from a client (the server): its own slot's only, one whole every 3 s at most (the button's own wait). */
static void host_svm(Peer *pe, const uint8_t *p, int n) {
    NetSvm m;
    char why[96];
    int r, len;
    if (!net_read_svm(p, n, &m) || m.what != NET_SVM_SENT || pe->slot < 0 || m.from != pe->slot || pe->spectator) {
        refused(__func__);
        return;
    }
    if (!pe->svm) {
        pe->svm = xmalloc(sizeof(NetSvmRx));
        memset(pe->svm, 0, sizeof(NetSvmRx));
    }
    r = netsvm_rx_add(pe->svm, &m);
    if (r == -2) say("net: setup: %s's setup refused: its SHA-256 is not its parts' (changed on the way)", pe->name);
    else if (r < 0) refused(__func__);
    if (r != 1) return;
    if (now_s() - pe->svm_t < 3.0) {
        say("net: setup: %s's setup dropped (another within 3 s)", pe->name);
        return;
    }
    pe->svm_t = now_s();
    len = netsvm_check(pe->svm->text, pe->svm->total, g_svm_out, (int)sizeof(g_svm_out), 0, why, sizeof(why));
    if (!len) {
        say("net: setup: %s's setup refused: %s", pe->name, why);
        return;
    }
    svm_relay(pe, m.from, m.to, g_svm_out, len);
    /* The server keeps it too when it has a car of its own and is the target or everybody is. */
    if (m.to == 255 || m.to == svm_own()) svm_keep(m.from, g_svm_out);
}

/* A setup from the server (a client): another player's, or the server's fixed setup. */
static void client_svm(const uint8_t *p, int n) {
    NetSvm m;
    char why[96];
    int r, len;
    if (!net_read_svm(p, n, &m) || (m.what == NET_SVM_SENT && (m.from >= NET_SLOTS || m.from == g_own_slot)) ||
        (m.what == NET_SVM_FIXED && m.from != 255)) {
        refused(__func__);
        return;
    }
    r = netsvm_rx_add(&g_svm_crx, &m);
    if (r == -2) say("net: setup: a setup from the server refused: its SHA-256 is not its parts' (changed on the way)");
    else if (r < 0) refused(__func__);
    if (r != 1) return;
    len = netsvm_check(g_svm_crx.text, g_svm_crx.total, g_svm_out, (int)sizeof(g_svm_out), 0, why, sizeof(why));
    if (!len) {
        say("net: setup: a setup from the server refused: %s", why);
        return;
    }
    if (m.what == NET_SVM_SENT) {
        svm_keep(m.from, g_svm_out);
    } else {
        /* the server's fixed setup: kept for the session, loaded into the garage now and at each arrival, the garage held
           to the FreeSettings (class 5 subtype 39 kept, sub_5BC880) */
        int loaded = garage_fixed_hold(g_svm_out);
        say("net: fixed setup: the server's taken (%d bytes)%s; the garage holds it, only the FreeSettings change", len,
            loaded ? ", loaded into the garage (the car takes it when it next leaves the garage)" : ", loaded when the car arrives");
    }
}

/* The server with Fixed Setups (sub_5A71A0 -> sub_526AE0): when it loads a client's car, the setup the .gal of its own
   profile assigns to the track and to that car's class (sub_5BC880 for another player's car, sub_5BBAD0) is sent to the
   car's node (class 5 subtype 39), unless the last one sent there was the same; "Failed to send fixed setup to" when it
   cannot go. A car without one gets none (its garage stays free). Looked for again at each session. */
static void host_fixed(Peer *pe) {
    char path[PATH_CAP], cls[160], file[PATH_CAP], why[96], *text;
    uint8_t *data = 0;
    size_t size = 0;
    int len;
    if (g_role != NET_ROLE_HOST || settings_value("Fixed Setups", 0) <= 0.5f || !pe->on || !pe->ready || pe->slot < 0 || pe->spectator ||
        !g_slot[pe->slot].used || !g_slot[pe->slot].veh[0])
        return;
    pe->fixed_serial = race_active() ? (int)race_session_serial(0) : -1;
    if (!apps_net_vehicle_path(g_slot[pe->slot].veh, path, sizeof(path))) return;
    ai_veh_classes(path, cls, sizeof(cls));
    if (!garage_fixed_setup(cls, file, sizeof(file))) {
        if (pe->fixed_sent[0] != '-') say("net: fixed setup: none for %s's car (class \"%s\") in this server's FavoriteAndFixedSetups.gal", pe->name, cls);
        str_copy(pe->fixed_sent, sizeof(pe->fixed_sent), "-");
        return;
    }
    if (strcasecmp(pe->fixed_sent, file) == 0) return;
    if (!read_file(file, &data, &size) || !data || size > NET_SVM_MAX) {
        free(data);
        say("net: fixed setup: %s cannot be read or is larger than a setup file", file);
        return;
    }
    text = xmalloc(size + 1);
    memcpy(text, data, size);
    text[size] = 0;
    free(data);
    len = netsvm_check(text, (int)size, g_svm_out, (int)sizeof(g_svm_out), 1, why, sizeof(why));
    free(text);
    if (!len) {
        say("net: fixed setup: %s not sent: %s", file, why);
        return;
    }
    if (!svm_send(pe, NET_SVM_FIXED, 255, pe->slot, g_svm_out, len)) {
        char line[160];
        snprintf(line, sizeof(line), "Failed to send fixed setup to %s", pe->name);
        say("net: %s", line);
        return;
    }
    str_copy(pe->fixed_sent, sizeof(pe->fixed_sent), file);
    say("net: fixed setup: %s sent to %s (class \"%s\", %d bytes)", file, pe->name, cls, len);
}

/* Each frame on the server: its own garage held with Fixed Setups (sub_5BC880), each client's car's fixed setup looked for
   once per session (its car loaded again there) and once its record is in. */
static void host_fixed_watch(void) {
    int k, serial = race_active() ? (int)race_session_serial(0) : -1;
    garage_net_fixed(g_role == NET_ROLE_HOST && settings_value("Fixed Setups", 0) > 0.5f);
    if (g_role != NET_ROLE_HOST || settings_value("Fixed Setups", 0) <= 0.5f) return;
    for (k = 0; g_peer && k < NET_PEERS; k++) {
        if (g_peer[k].on && g_peer[k].ready && g_peer[k].slot >= 0 && g_peer[k].fixed_serial != serial) host_fixed(&g_peer[k]);
    }
}

/* ---- the session's changes (spec_multijoueur 8.1: class 3 subtype 0, "Next session") ---- */

static void forget_states(void) {
    int s;
    for (s = 0; s < NET_SLOTS; s++) {
        g_slot[s].rc.has = 0;
        g_slot[s].rc.shown_ok = 0;
        g_slot[s].xq_n = 0;
        g_slot[s].status = 0;
        if (!g_slot[s].local) g_slot[s].has = 0;
    }
}

/* ---- the cheating checks (port choice ~MP Cheat Checks; netcheat.h; docs/MULTIPLAYER.md, "Cheating") ----

   The game checks none of a received car's values (spec_multijoueur 12.1, 12.2). The port's server watches each car a
   client drives: each state it sends of its own car and each line it crosses go to netcheat.c with the track's answers
   (the places the game puts a car, the ground, the lap's course and length) and the car's top speed by its gearing; a
   report is written in the server's log, shown on its host's screen and told to its administrators with its numbers,
   and with ~MP Cheat Kick the driver is kicked after that many reports. Nothing of the simulation is read or written:
   the states as received, the track's and the AIW's questions that write nothing. */

/* A car's watch: its checks, the driver it watches (his connection's token: another one, a swap's co-driver or a driver
   come back, starts it afresh), the ground probe's triangle of last time, his reports in the session. */
typedef struct NcSlot {
    NetCheatCar car;
    uint32_t token;
    int tri, reports;
} NcSlot;
static NcSlot *g_nc;     /* NET_SLOTS, while a server watches */
static double g_nc_quiet; /* a new session's first 2 s (the wall clock): the session before's last states still on their way */
static float g_nc_lap;
static int g_nc_lap_ok;
static unsigned g_nc_reports;

static float nc_dist(const float a[3], const float b[3]) {
    float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
    return sqrtf(x * x + y * y + z * z);
}

/* The places the game puts a car (30 m around them): the garages (Escape, a tow), the grid, the AIW's teleport places,
   the pit lanes and their stalls (an AIW branch other than the lap's). */
static int nc_place(void *ctx, const float p[3]) {
    float q[3], yaw;
    int i, k, wp;
    TrackPoint tp;
    (void)ctx;
    for (i = 0; i < track_pit_count(); i++) {
        for (k = 0; k < 3; k++) {
            if (track_garage(i, k, q, &yaw) && nc_dist(p, q) < 30.0f) return 1;
        }
    }
    for (i = 0; i < track_grid_count(); i++) {
        if (track_grid(i, q, &yaw) && nc_dist(p, q) < 30.0f) return 1;
    }
    for (i = 0; i < 64 && track_teleport(i, q, &yaw); i++) {
        if (nc_dist(p, q) < 30.0f) return 1;
    }
    wp = track_nearest_wp(p, -1, 0);
    if (wp >= 0 && track_line(wp, &tp) && tp.branch != 0) {
        q[0] = tp.x, q[1] = tp.y, q[2] = tp.z;
        if (nc_dist(p, q) < 30.0f) return 1;
    }
    return 0;
}

/* The height of p over the ground under it (the probe the AI's wheels ask, writing nothing). */
static int nc_ground(void *ctx, const float p[3], float *h) {
    NcSlot *n = ctx;
    float y;
    if (!track_ground_mt(p[0], p[1], p[2], 2.0f, &n->tri, &y, 0, 0)) return 0;
    *h = p[1] - y;
    return 1;
}

/* p's distance into the lap: its nearest waypoint's (the game's search, sub_41AEE0), on the lap's own course only. */
static int nc_along(void *ctx, const float p[3], int *hint, float *along) {
    TrackPoint tp;
    int wp = track_nearest_wp(p, *hint, 0);
    (void)ctx;
    if (wp < 0 || !track_line(wp, &tp)) return 0;
    *hint = wp;
    if (tp.branch != 0) return 0;
    *along = tp.along;
    return 1;
}

/* The lap's length: the AIW's, or its dry line's own length on the lap when shorter (an AIW whose key says more than its
   line); once a session. */
static float nc_lap(void) {
    if (!g_nc_lap_ok) {
        int i, n = track_line_count();
        double sum = 0;
        for (i = 0; i < n; i++) {
            TrackPoint a, b;
            float pa[3], pb[3];
            if (!track_line(i, &a) || a.branch != 0 || a.next < 0 || !track_line(a.next, &b) || b.branch != 0) continue;
            pa[0] = a.x, pa[1] = a.y, pa[2] = a.z;
            pb[0] = b.x, pb[1] = b.y, pb[2] = b.z;
            sum += nc_dist(pa, pb);
        }
        g_nc_lap = track_lap_length();
        if (sum > 100.0 && (!(g_nc_lap > 0) || sum < g_nc_lap)) g_nc_lap = (float)sum;
        g_nc_lap_ok = 1;
        say("net: cheat: the lap's length for the checks %.0f m (the AIW's %.0f m, its dry line's %.0f m)", (double)g_nc_lap,
            (double)track_lap_length(), sum);
    }
    return g_nc_lap;
}

/* A watch ended (the driver gone, another one, a new session): its margins logged (the largest share of each bound a
   measure reached: an honest car stays under 1), then forgotten. */
static void nc_forget(int s, const char *why) {
    NcSlot *n;
    char line[512];
    size_t k;
    int i;
    if (!g_nc || s < 0 || s >= NET_SLOTS) return;
    n = &g_nc[s];
    if (n->car.on) {
        k = (size_t)snprintf(line, sizeof(line), "net: cheat: margins of %s (slot %d, %s):", g_slot[s].name, s, why);
        for (i = 1; i <= NETCHEAT_BAD && k < sizeof(line); i++)
            k += (size_t)snprintf(line + k, sizeof(line) - k, " %s %.2f", netcheat_kind_name(i), (double)n->car.worst[i]);
        if (k < sizeof(line))
            snprintf(line + k, sizeof(line) - k, "; %u move(s) to a place of the game; %d report(s)", n->car.moves, n->reports);
        say("%s", line);
    }
    memset(n, 0, sizeof(*n));
}

static void nc_peer_gone(const Peer *pe, const char *why) {
    if (g_nc && pe->slot >= 0 && pe->slot < NET_SLOTS && g_nc[pe->slot].token == pe->token) nc_forget(pe->slot, why);
}

/* A new session (host_session_watch) or the server closed: every watch ended. */
static void nc_session(const char *why, int close) {
    int s;
    for (s = 0; g_nc && s < NET_SLOTS; s++) nc_forget(s, why);
    /* the re-simulation's watches too (each one's line) */
    netreplay_judge_reset(-1);
    if (close) {
        char line[320];
        netreplay_judge_totals(line, sizeof(line));
        if (port_on(PORT_MP_CHEAT_CHECKS)) say("net: resim: %s", line);
        if (g_nc_reports || g_nc) say("net: cheat: %u report(s) in all", g_nc_reports);
        free(g_nc);
        g_nc = 0;
        g_nc_reports = 0;
    }
    g_nc_quiet = now_s() + 2.0;
    g_nc_lap_ok = 0;
}

/* A report: the server's log (English), its host's screen and its administrators' chat (the port's texts in the host's
   language, as its other messages), the kick with ~MP Cheat Kick. */
static void nc_report(int s, Peer *pe, const NetCheatReport *r) {
    char ev[200], line[NET_CHAT_MAX + 1], why[64];
    int kick = (int)port_value(PORT_MP_CHEAT_KICK), k;
    NcSlot *n = &g_nc[s];
    n->reports++;
    g_nc_reports++;
    netcheat_text(r, 0, ev, sizeof(ev));
    say("net: cheat: %s (slot %d) reported: %s: %s at %.2f s (report %d)", pe->name, s, netcheat_kind_name(r->kind), ev, r->t, n->reports);
    netcheat_text(r, port_tr, ev, sizeof(ev));
    snprintf(line, sizeof(line), port_tr("Check: %s: %s [%d]"), pe->name, ev, n->reports);
    for (k = 0; g_peer && k < NET_PEERS; k++) {
        if (g_peer[k].on && g_peer[k].admin && &g_peer[k] != pe) reply(&g_peer[k], line);
    }
    if (!g_ded) reply(0, line);
    if (kick > 0 && n->reports >= kick && g_slot[s].ai >= 0) {
        say("net: cheat: %s kicked after %d reports (~MP Cheat Kick %d)", pe->name, n->reports, kick);
        snprintf(why, sizeof(why), "its car reported %d times by the checks", n->reports);
        net_boot_ai(g_slot[s].ai, why);
    }
}

/* A state of a car a client drives (host_cars_in): its checks. */
static void nc_state(Peer *pe, const NetCar *c) {
    NcSlot *n;
    NetCheatWorld w;
    NetCheatReport r[4];
    ReplayCar rc;
    float acc[3];
    double wall = now_s();
    int s = pe->slot, i, k, moved = 0;
    unsigned past;
    if (!port_on(PORT_MP_CHEAT_CHECKS) || !race_active() || s < 0 || s >= NET_SC_SLOT || g_slot[s].held) return;
    if (!g_nc) {
        g_nc = calloc(NET_SLOTS, sizeof(NcSlot));
        if (!g_nc) return;
        say("net: cheat: the server checks the cars its clients drive (~MP Cheat Checks; ~MP Cheat Kick %d)", (int)port_value(PORT_MP_CHEAT_KICK));
    }
    n = &g_nc[s];
    if (n->token != pe->token) {
        nc_forget(s, "another driver");
        n->token = pe->token;
    }
    if (wall < g_nc_quiet) return;
    replay_car_unpack(c->data, &rc, acc);
    memset(&w, 0, sizeof(w));
    w.ctx = n;
    w.place = nc_place;
    w.ground = nc_ground;
    w.along = nc_along;
    w.top = g_slot[s].ai >= 0 ? ai_top_speed(g_slot[s].ai) : 0;
    w.lap = nc_lap();
    w.rtt = pe->ping > 0 ? pe->ping : 0.5f;
    past = n->car.w_past;
    k = netcheat_state(&n->car, &w, wall, race_clock(), c->stamp_ms / 1000.0, rc.pos, rc.vel,
                       rc.in_pits ? NETCHEAT_F_PITS : 0u, r, 4, &moved);
    if (n->car.w_past != past)
        say("net: cheat: %s (slot %d): a window's positions %.1f m off its speeds at %.2f s, at most %.1f m (%.1f m/s%s)", pe->name, s,
            (double)n->car.w_past_res, n->car.w_past_t, (double)n->car.w_past_tol,
            (double)sqrtf(rc.vel[0] * rc.vel[0] + rc.vel[1] * rc.vel[1] + rc.vel[2] * rc.vel[2]), rc.in_pits ? ", in the pits" : "");
    if (moved) say("net: cheat: %s (slot %d) put in a place of the game at %.2f s: its watch again", pe->name, s, c->stamp_ms / 1000.0);
    for (i = 0; i < k; i++) nc_report(s, pe, &r[i]);
}

/* A line its car crossed (its machine's word): judged once its states around it have come. */
static void nc_cross(Peer *pe, const NetEvent *e) {
    NetCrossing x;
    int s = pe->slot;
    if (!g_nc || s < 0 || s >= NET_SC_SLOT || g_nc[s].token != pe->token || !net_read_crossing(e, &x)) return;
    netcheat_cross(&g_nc[s].car, x.line, x.crossing);
}

/* ---- the re-simulation (netreplay.h; docs/MULTIPLAYER.md, "Cheating: the re-simulation") ----

   The server, with ~MP Cheat Checks, asks each client now and then for a span of its driving already past (2 to 3 s,
   ending 0.3 to 2.5 s before its newest state), every 15 to 30 s; the client answers with its window, deflated, in
   parts paced at 4 KiB/s beside its car's states (the pace of the modern network's first trials, ~MP Net Rate; less in
   the share the line took from its car's own stream, g_own_rate), or with a refusal. The server replays the window in
   slices of its frames
   (1.5 ms of each at most) and judges it against the states the client sent. Nothing of the simulation is changed: the
   recorder reads the player's car through accessors that write nothing, and the server's copy of a client's car is a
   physics of its own (physrp.h). */

#define RESIM_BUDGET_MS 1.5f
#define RESIM_NEAR 15.0f /* m: another car near enough for a contact the client may not tell */
#define RESIM_OBJ_NEAR 3.0f /* m beyond an object's radius: near enough for the car to touch it */

static uint32_t g_rs_token[NET_SLOTS]; /* the driver each judge watches (his connection's token) */
static double g_rs_credit;             /* the client's bytes of window it may send now */
static double g_rs_last;
static uint16_t g_rs_serial;
static int g_rs_parts;

/* The car a client drives as the server has it (its VEH, its record's code, its own model's body, its ballast). */
static int resim_car(int s, NetReplayCar *out) {
    const Slot *sl;
    if (s < 0 || s >= NET_SC_SLOT || !g_slot[s].used || g_slot[s].ai < 0) return 0;
    sl = &g_slot[s];
    memset(out, 0, sizeof(*out));
    if (!apps_net_vehicle_path(sl->veh, out->veh, sizeof(out->veh))) return 0;
    memcpy(out->code, sl->upgrade, 8);
    out->body = ai_own_body(sl->ai);
    out->ballast = (float)sl->ballast;
    return 1;
}

/* Another car within RESIM_NEAR of p (their latest states here), or one of the track's objects within reach. */
static int resim_near(int s, const float p[3]) {
    int k;
    for (k = 0; k < NET_SLOTS; k++) {
        const Slot *o = &g_slot[k];
        if (k == s || !o->used || !o->has) continue;
        if (k == NET_SC_SLOT && !(ai_sc_bits() & NET_SC_SHOWN)) continue;
        if (nc_dist(p, o->pos) < RESIM_NEAR) return 1;
    }
    /* one of the track's objects (a cone, a sign, a piece lost by a car): its motion is not the copy's */
    for (k = 0; k < objects_count(); k++) {
        float q[3], rot[9];
        if (objects_pose(k, q, rot) && nc_dist(p, q) < objects_radius(k) + RESIM_OBJ_NEAR) return 1;
    }
    return 0;
}

/* A state a client sent of its car (host_cars_in): kept for the judge. */
static void resim_state(Peer *pe, const NetCar *c) {
    ReplayCar rc;
    float acc[3];
    int s = pe->slot;
    if (!port_on(PORT_MP_CHEAT_CHECKS) || !race_active() || s < 0 || s >= NET_SC_SLOT || g_slot[s].held) return;
    if (g_rs_token[s] != pe->token) {
        netreplay_judge_reset(s);
        g_rs_token[s] = pe->token;
    }
    replay_car_unpack(c->data, &rc, acc);
    netreplay_judge_state(s, c->stamp_ms / 1000.0, rc.pos, rc.vel, rc.in_pits, resim_near(s, rc.pos));
}

/* The server's own track wet now (a client's refusal for the wet confirmed). */
static int resim_wet(void) {
    return water_any() || (water_surface_present() && !water_surface_dry());
}

static void resim_verdict(const NetReplayVerdict *v) {
    Peer *pe = peer_by_slot(v->slot);
    const char *who = v->slot >= 0 && v->slot < NET_SLOTS ? g_slot[v->slot].name : "?";
    switch (v->kind) {
    case NETREPLAY_V_EQUAL:
    case NETREPLAY_V_APART:
        say("net: resim: %.1f s: %s (slot %d): %s, %.3f .. %.3f s, %d calls (%d steps), %d states compared, the largest gap %.4f m, %.3f m/s "
            "(%d past %.2f m), the state at the end %s%s; %d B (%d raw), load %.1f ms, replay %.1f ms%s",
            race_clock(), who, v->slot, v->kind == NETREPLAY_V_EQUAL ? "equal" : "APART", v->t0, v->t1, v->calls, v->steps, v->states, (double)v->gap,
            (double)v->vgap, v->far, 0.05, v->hash_equal ? "equal" : "apart", v->broken ? ", the car broken" : "", v->bytes, v->raw, (double)v->load_ms, (double)v->run_ms,
            v->kind == NETREPLAY_V_APART ? (v->reason ? " (a window that does not read)" : "") : "");
        if (v->timing)
            say("net: resim: %d of its %d states stamped at no call's end, the first at %.4f s (a call's end %+.4f s from it)", v->timing,
                v->inside, v->untimed, v->untimed_d);
        break;
    case NETREPLAY_V_SKIP:
        say("net: resim: %.1f s: %s (slot %d): not judged (%s), %.3f .. %.3f s, %d calls, %d B, load %.1f ms, replay %.1f ms", race_clock(), who, v->slot,
            netreplay_skip_name(v->reason), v->t0, v->t1, v->calls, v->bytes, (double)v->load_ms, (double)v->run_ms);
        break;
    case NETREPLAY_V_REFUSED:
        say("net: resim: %.1f s: %s (slot %d) refused %.3f .. %.3f s: %s (%s; %d refusals in a row unconfirmed)", race_clock(), who, v->slot, v->t0, v->t1,
            netreplay_reason_name(v->reason), v->confirmed ? "confirmed by its states" : "not confirmed", v->refusal_streak);
        break;
    case NETREPLAY_V_TIMEOUT:
        say("net: resim: %.1f s: %s (slot %d) did not answer for %.3f .. %.3f s (%d refusals in a row unconfirmed)", race_clock(), who, v->slot, v->t0, v->t1,
            v->refusal_streak);
        break;
    default: break;
    }
    if (v->report && pe && v->slot >= 0 && v->slot < NET_SC_SLOT) {
        NetCheatReport r;
        memset(&r, 0, sizeof(r));
        r.t = v->t1;
        if (v->kind == NETREPLAY_V_APART) {
            r.kind = NETCHEAT_RESIM;
            r.value = v->far >= 2 ? v->gap : -1.0f;
            r.limit = 0.05f;
            r.span = (float)(v->t1 - v->t0);
        } else {
            r.kind = NETCHEAT_UNCHECKED;
            r.value = 6;
        }
        if (!g_nc) {
            g_nc = calloc(NET_SLOTS, sizeof(NcSlot));
            if (!g_nc) return;
        }
        nc_report(v->slot, pe, &r);
    }
}

/* The server's frame: the asks due, the windows' replays. */
static void resim_host_frame(double now) {
    NetReplayVerdict v;
    int k, guard;
    if (!port_on(PORT_MP_CHEAT_CHECKS) || !race_active()) return;
    /* a watch whose driver no longer drives the car (the host took his car back, the AI holds it, he left): ended, its
       ask with it */
    for (k = 0; k < NET_SC_SLOT; k++) {
        int i, still = 0;
        if (!g_rs_token[k]) continue;
        for (i = 0; g_peer && i < NET_PEERS && !still; i++)
            still = g_peer[i].on && g_peer[i].slot == k && g_peer[i].token == g_rs_token[k];
        if (still && !g_slot[k].held) continue;
        netreplay_judge_reset(k);
        g_rs_token[k] = 0;
    }
    for (k = 0; g_peer && k < NET_PEERS; k++) {
        Peer *pe = &g_peer[k];
        NetRpAsk a;
        uint8_t pl[NET_PAYLOAD];
        double t0, t1;
        int s = pe->slot;
        if (!pe->on || pe->closing || pe->spectator || s < 0 || s >= NET_SC_SLOT || g_slot[s].held || !g_slot[s].has ||
            g_rs_token[s] != pe->token)
            continue;
        if (!netreplay_judge_due(s, g_slot[s].stamp, now, &a.serial, &t0, &t1)) continue;
        a.t0_ms = stamp_ms(t0);
        a.t1_ms = stamp_ms(t1);
        send_rel(pe, NET_RPASK, pl, net_write_rpask(pl, NET_PAYLOAD, &a));
    }
    for (guard = 0; guard < 4 && netreplay_judge_work(now, RESIM_BUDGET_MS, resim_car, resim_wet(), &v); guard++) resim_verdict(&v);
}

/* A part of a client's window, or its refusal. */
static void host_rpwin(Peer *pe, const uint8_t *p, int n) {
    NetRpWin m;
    if (!net_read_rpwin(p, n, &m) || pe->slot < 0 || pe->slot >= NET_SC_SLOT) {
        refused(__func__);
        return;
    }
    if (g_rs_token[pe->slot] != pe->token) return;
    netreplay_judge_part(pe->slot, m.serial, m.status, m.part, m.parts, (int)m.total, m.data, m.len, now_s());
}

/* The server's ask: the window made (its parts go at the client's pace) or the refusal sent now. */
static void client_rpask(const uint8_t *p, int n) {
    NetRpAsk a;
    int status = 0;
    if (!net_read_rpask(p, n, &a)) {
        refused(__func__);
        return;
    }
    if (!netreplay_answer(a.serial, a.t0_ms / 1000.0, a.t1_ms / 1000.0, &status)) {
        NetRpWin m;
        uint8_t pl[NET_PAYLOAD];
        memset(&m, 0, sizeof(m));
        m.serial = a.serial;
        m.status = (uint8_t)status;
        send_rel(&g_srv, NET_RPWIN, pl, net_write_rpwin(pl, NET_PAYLOAD, &m));
        say("net: resim: ask %u (%.3f .. %.3f s) refused: %s", a.serial, a.t0_ms / 1000.0, a.t1_ms / 1000.0, netreplay_reason_name(status));
        return;
    }
    g_rs_parts = 0;
}

/* The client's frame: the recorder on while it drives its own car; the window's parts at 4 KiB/s, less on a line that
   took its car's stream below its top. */
static void resim_client_frame(double now) {
    NetRpWin m;
    uint8_t pl[NET_PAYLOAD];
    float bps = 4096.0f;
    int part, parts, total, len, budget;
    netreplay_record(race_active() && race_driving() && g_own_slot >= 0);
    if (g_own_rate.top > 0 && g_own_rate.bps < g_own_rate.top) bps *= (float)(g_own_rate.bps / g_own_rate.top);
    if (g_rs_last > 0 && now > g_rs_last) g_rs_credit += bps * (now - g_rs_last);
    g_rs_last = now;
    if (g_rs_credit > 4.0 * NET_RP_PART) g_rs_credit = 4.0 * NET_RP_PART;
    budget = (int)g_rs_credit;
    g_rs_credit -= budget;
    while (netrel_pending(&g_srv.conn) < 16 && netreplay_answer_part(budget, &m.serial, &part, &parts, &total, m.data, &len)) {
        m.status = 0;
        m.part = (uint16_t)part;
        m.parts = (uint16_t)parts;
        m.total = (uint32_t)total;
        m.len = (uint16_t)len;
        send_rel(&g_srv, NET_RPWIN, pl, net_write_rpwin(pl, NET_PAYLOAD, &m));
        budget = 0;
        g_rs_serial = m.serial;
        if (++g_rs_parts == parts) say("net: resim: window %u sent (%d parts, %d bytes)", m.serial, parts, total);
    }
}

/* The bounds of the rules a client takes (k_rule_key's order): each held within its setting's range. */
static const float k_rule_lo[NET_RULES] = {0, 0, 0, 0, 0, 30, 30, 0, 0, 0, 0, 0, 0, 0, -1, -3, 0, 0, 0, 0, 0, 0, -1, 0};
static const float k_rule_hi[NET_RULES] = {4, 15, 2, 1, 12, 900, 900, 1, 7, 3, 200, 7, 7, 3, 60, 1439, 10, 1, 3, 10, 1, 2, 15, 1};

/* ---- the server's race control (spec_multijoueur 8.4, 8.5, 8.9) ---- */

static void send_event(Peer *only, NetEvent *e) {
    uint8_t pl[NET_PAYLOAD];
    int n = net_write_event(pl, NET_PAYLOAD, e);
    if (g_role == NET_ROLE_HOST) {
        if (only) send_rel(only, NET_EVENT, pl, n);
        else broadcast_rel(NET_EVENT, pl, n, 0);
    } else {
        send_rel(&g_srv, NET_EVENT, pl, n);
    }
}

/* The steward's state to the clients: at once when the phase, the start's times, the caution, the laps or the safety
   car's state change; the local yellows every YELLOWS_GAP at most (they move with every slow car). only: one client
   (its join), sent whatever. */
static void host_control(double now, Peer *only) {
    NetControl c;
    NetEvent e;
    size_t core = offsetof(NetControl, zones);
    if (!race_active()) return;
    race_net_control_get(&c);
    if (!only && g_ctl_ok && memcmp(&c, &g_ctl_sent, core) == 0 && c.sc == g_ctl_sent.sc) {
        int same = c.zones == g_ctl_sent.zones && memcmp(c.zone_dist, g_ctl_sent.zone_dist, sizeof(float) * c.zones) == 0 &&
                   memcmp(c.zone_until, g_ctl_sent.zone_until, sizeof(float) * c.zones) == 0;
        if (same || now - g_ctl_t < YELLOWS_GAP) return;
    }
    memset(&e, 0, sizeof(e));
    e.slot = 255;
    e.stamp_ms = stamp_ms(race_clock());
    net_make_control(&e, &c);
    send_event(only, &e);
    if (only) return;
    if (!g_ctl_ok || c.phase != g_ctl_sent.phase || c.yellow != g_ctl_sent.yellow || c.lights_t0 != g_ctl_sent.lights_t0 || c.green != g_ctl_sent.green ||
        c.sc != g_ctl_sent.sc)
        say("net: race control: session %d phase %d%s, yellow %d, lights %.2f, green at %.2f%s, %d local yellow(s), safety car %d at %.2f s", c.session,
            c.phase, c.started ? " (started)" : "", c.yellow, (double)c.lights_t0, (double)c.green_at, c.green ? " (green)" : "", c.zones, c.sc,
            race_clock());
    g_ctl_sent = c;
    g_ctl_ok = 1;
    g_ctl_t = now;
}

/* The race's grid (spec_multijoueur 8.4, "Set slot %d to place %d"): the slots in their places, sent while it can still
   change (the race before its start: the qualifying's order, Edit Grid, /editgrid) and to a joiner. */
static void host_grid(Peer *only) {
    int id[NET_SLOTS + 1], n, k;
    NetStandings g;
    NetEvent e;
    if (!race_active() || !race_session_is_race()) return;
    n = race_grid_order(id, NET_SLOTS);
    memset(&g, 0, sizeof(g));
    for (k = 0; k < n; k++) {
        int sl = id[k] < 0 ? 0 : slot_of_ai(id[k]), j, dup = 0;
        if (sl < 0 || sl >= NET_SLOTS || !g_slot[sl].used) continue;
        for (j = 0; j < g.count; j++) dup |= g.slot[j] == sl;
        if (!dup) g.slot[g.count++] = (uint8_t)sl;
    }
    if (!only && g.count == g_grid_sent.count && memcmp(g.slot, g_grid_sent.slot, g.count) == 0) return;
    memset(&e, 0, sizeof(e));
    e.slot = 255;
    e.stamp_ms = stamp_ms(race_clock());
    net_make_grid(&e, &g);
    send_event(only, &e);
    if (only) return;
    g_grid_sent = g;
    {
        char line[400];
        size_t at = (size_t)snprintf(line, sizeof(line), "net: the race's grid sent:");
        for (k = 0; k < g.count && at < sizeof(line); k++) at += (size_t)snprintf(line + at, sizeof(line) - at, " %d", g.slot[k]);
        say("%s", line);
    }
}

/* The standings (spec_multijoueur 8.5, 9.1: class 3 subtype 5 at each change of order; spec_replay 10.5): the server's
   order of the slots, sent when it changes, every STANDINGS_GAP at most; each client shows it (race_net_order). */
/* only: a joiner, sent the order as it stands (the others got it at its last change). */
static void host_standings(double now, Peer *only) {
    RaceStanding st[race_field_n() > 0 ? race_field_n() : 1];
    NetStandings o;
    NetEvent e;
    int n, k;
    if (!race_active() || (!only && now - g_stand_t < STANDINGS_GAP)) return;
    n = race_standings(st, race_field_n());
    memset(&o, 0, sizeof(o));
    for (k = 0; k < n && o.count < NET_SLOTS; k++) {
        int sl = st[k].ai < 0 ? 0 : slot_of_ai(st[k].ai), j, dup = 0;
        if (sl < 0 || sl >= NET_SLOTS || !g_slot[sl].used) continue;
        for (j = 0; j < o.count; j++) dup |= o.slot[j] == sl;
        if (!dup) o.slot[o.count++] = (uint8_t)sl;
    }
    if (!only && o.count == g_stand_sent.count && memcmp(o.slot, g_stand_sent.slot, o.count) == 0) return;
    memset(&e, 0, sizeof(e));
    e.slot = 255;
    e.stamp_ms = stamp_ms(race_clock());
    net_make_standings(&e, &o);
    send_event(only, &e);
    if (only) return;
    g_stand_sent = o;
    g_stand_t = now;
}

static void standings_in(const NetEvent *e) {
    NetStandings o;
    int id[NET_SLOTS], m = 0, k;
    if (!net_read_standings(e, &o)) return;
    if (g_gap) say("mpgap standings in: %d cars, the first slot %d", o.count, o.count ? o.slot[0] : -1);
    for (k = 0; k < o.count; k++) {
        int sl = o.slot[k];
        if (sl == g_own_slot) id[m++] = -1;
        else if (g_slot[sl].used && g_slot[sl].ai >= 0) id[m++] = g_slot[sl].ai;
    }
    race_net_order(id, m);
}

/* A car's finish status from the machine that drives it (spec_multijoueur 12): the player's on every machine, the
   server's AI cars on the server; a change goes to the server, which applies and relays it. */
static void send_status(int sl, int st, int why, float t, int laps) {
    NetEvent e;
    NetStatus ns;
    memset(&e, 0, sizeof(e));
    ns.status = (uint8_t)(st < 0 ? 0 : st > 3 ? 3 : st);
    ns.why = (uint8_t)(why < 0 ? 0 : why > 15 ? 15 : why);
    ns.laps = (uint16_t)(laps < 0 ? 0 : laps > 9999 ? 9999 : laps);
    ns.finish_t = t > 0 && t < 1.0e7f ? t : 0;
    e.slot = (uint8_t)sl;
    e.stamp_ms = stamp_ms(race_clock());
    net_make_status(&e, &ns);
    send_event(0, &e);
    say("net: slot %d's finish status %d (reason %d, %d laps, %.3f s)", sl, ns.status, ns.why, ns.laps, (double)ns.finish_t);
}

static void status_watch(void) {
    int sl, st, why = 0, laps = 0;
    float t = 0, best = 0;
    if (!race_active()) return;
    sl = own_slot();
    if (sl >= 0 && g_slot[sl].used) {
        st = race_player_status(&why, &t);
        if (st != g_slot[sl].status) {
            g_slot[sl].status = st;
            send_status(sl, st, why, t, race_lap());
        }
    }
    if (g_role != NET_ROLE_HOST) return;
    for (sl = 1; sl < NET_SLOTS; sl++) {
        Slot *s2 = &g_slot[sl];
        if (!s2->used || !s2->local || s2->ai < 0) continue;
        st = ai_finish_status(s2->ai);
        if (st == s2->status) continue;
        s2->status = st;
        ai_result(s2->ai, &t, &why);
        ai_timing(s2->ai, &laps, &best, 0, 0);
        send_status(sl, st, why, t, laps);
    }
}

static void status_in(const NetEvent *e) {
    NetStatus ns;
    Slot *sl;
    if (!net_read_status(e, &ns) || e->slot >= NET_SLOTS) return;
    sl = &g_slot[e->slot];
    if (!sl->used || sl->local || e->slot == g_own_slot) return;
    sl->status = ns.status;
    if (sl->ai >= 0) ai_remote_status(sl->ai, ns.status, ns.why, ns.finish_t);
}

/* The server's administrator's penalty or laps for a car (spec_multijoueur 4.3): applied by the machine that drives it
   (the penalty) or by every machine (the laps). */
static void admin_in(const NetEvent *e) {
    if (e->kind == NET_EV_PENALTY) {
        NetPenalty pn;
        if (net_read_penalty(e, &pn) && e->slot == g_own_slot) race_net_penalty(pn.add, pn.type, pn.secs);
    } else if (e->kind == NET_EV_LAPS) {
        int d;
        if (!net_read_laps(e, &d) || e->slot >= NET_SLOTS) return;
        if (e->slot == g_own_slot) race_net_laps(d);
        else if (g_slot[e->slot].used && g_slot[e->slot].ai >= 0) ai_change_laps(g_slot[e->slot].ai, d);
    } else if (e->kind == NET_EV_MASS) {
        int kg;
        if (!net_read_mass(e, &kg) || e->slot >= NET_SLOTS || !g_slot[e->slot].used) return;
        mass_apply(e->slot, kg);
    }
}

/* A client's race control and grid from the server. */
static void control_in(const NetEvent *e) {
    if (e->kind == NET_EV_CONTROL) {
        NetControl c;
        if (!net_read_control(e, &c)) return;
        if (!g_ctl_in_ok || c.sc != g_ctl_in.sc)
            say("net: the server's safety car %d (shown %d, leading %d, waiting %d, going in %d, parked %d) at %.2f s", c.sc, c.sc & 1, (c.sc >> 1) & 1,
                (c.sc >> 2) & 1, (c.sc >> 3) & 1, (c.sc >> 4) & 1, race_active() ? race_clock() : -1.0);
        g_ctl_in = c;
        g_ctl_in_ok = 1;
        if ((int)c.serial == g_follow_serial) race_net_control_set(&c);
    } else if (e->kind == NET_EV_GRID) {
        NetStandings g;
        int k;
        if (!net_read_grid(e, &g)) return;
        for (k = 0; k < g.count; k++) {
            if (g.slot[k] != g_own_slot) continue;
            say("net: Set slot %d to place %d (the server's grid)", g_own_slot, k + 1);
            race_net_grid_place(k);
        }
    }
}

static void send_session_ev(Peer *only) {
    NetEvent e;
    NetSessionEv se;
    uint8_t pl[NET_PAYLOAD];
    int how = 0;
    memset(&e, 0, sizeof(e));
    memset(&se, 0, sizeof(se));
    se.serial = (uint16_t)race_session_serial(&how);
    se.how = (uint8_t)(how >= 0 && how <= 2 ? how : 0);
    se.session = (uint8_t)race_session_kind();
    se.clock = race_clock();
    e.slot = 255;
    e.stamp_ms = (uint32_t)(se.clock > 0 ? se.clock * 1000.0 : 0);
    net_make_session_ev(&e, &se);
    if (only) send_rel(only, NET_EVENT, pl, net_write_event(pl, NET_PAYLOAD, &e));
    else broadcast_rel(NET_EVENT, pl, net_write_event(pl, NET_PAYLOAD, &e), 0);
}

/* A new session on the server (the next one, Restart Race, Restart Weekend, its automatic advance, /restartwarmup): every
   client follows it (spec_multijoueur 8.1: class 3 subtypes 0 and 44, sub_529880), its race control and grid start
   again, its edited grid forgotten. */
static void host_session_watch(void) {
    int how = 0, serial = race_active() ? (int)(race_session_serial(&how) & 0xFFFFu) : -1;
    if (serial < 0 || serial == g_host_serial) return;
    if (g_host_serial >= 0) {
        send_session_ev(0);
        say("net: the session changes to %d (%s, %.1f s): the clients follow", race_session_kind(),
            how == 1 ? "the race again" : how == 2 ? "the weekend again" : "the next one", race_clock());
        forget_states();
        nc_session("a new session", 0);
    }
    g_host_serial = serial;
    g_si.session = (uint8_t)race_session_kind();
    if (race_session_is_race() && net_option("Allow Spectators", 1) < 0.5f) {
        /* "Spectators Disallowed In Race" (sub_523EC0): the spectators go when the race begins. */
        int k;
        for (k = 0; g_peer && k < NET_PEERS; k++) {
            Peer *pe = &g_peer[k];
            NetBye b = {1, "Spectators Disallowed In Race"};
            uint8_t pl[NET_PAYLOAD];
            if (!pe->on || !pe->spectator || pe->closing) continue;
            send_rel(pe, NET_BYE, pl, net_write_bye(pl, NET_PAYLOAD, &b));
            pe->closing = 1;
            pe->close_at = now_s() + 2.0;
        }
    }
    g_ctl_ok = 0;
    g_grid_edited = 0;
    g_grid_sent.count = 0;
    g_stand_sent.count = 0;
}

/* The host's automatic advance (spec_multijoueur 8.6): Server Session End Timeout seconds after its session ended, the next
   session (none after the race). */
static void host_auto_advance(double now) {
    static double over_since = -1;
    static int over_kind = -1;
    float timeout = net_option("Server Session End Timeout", 300);
    if (!race_active() || !race_session_over()) {
        over_since = -1;
        return;
    }
    if (over_since < 0 || over_kind != race_session_kind()) {
        over_since = now;
        over_kind = race_session_kind();
        return;
    }
    if (now - over_since < timeout) return;
    over_since = -1;
    if (race_next_session()) say("net: Server Session End Timeout (%.0f s): the next session", (double)timeout);
}

/* A client's session follows the server's (spec_multijoueur 8.1): its kind begun (race_goto_session: the weekend's
   session of that kind from its start, as the game's client copies the server's session state), a restart begun again;
   at the first session after the track's load only when the kind differs. A client without a slot ("Not Ready In Time
   For Race", spec_multijoueur 8.3) asks again for one at the next session. */
static void client_session_follow(void) {
    int first = g_follow_serial < 0;
    if (g_srv_serial < 0 || g_srv_serial == g_follow_serial || !race_active()) return;
    if (!(first && race_session_kind() == g_srv_kind)) race_goto_session(g_srv_kind);
    say("net: Next session: %d (the server's, serial %d%s), now %d", g_srv_kind, g_srv_serial,
        g_srv_how == 1 ? ", the race again" : g_srv_how == 2 ? ", the weekend again" : "", race_session_kind());
    g_si.session = (uint8_t)g_srv_kind;
    g_follow_serial = g_srv_serial;
    /* step 5: this machine's session numbered as the server's (a backup that takes the server over goes on with them) */
    race_net_serial((unsigned)g_follow_serial);
    if (!first) g_synced = 0;
    forget_states();
    race_net_control_set(0);
    race_net_order(0, 0);
    if (g_ctl_in_ok && g_ctl_in.serial == (uint16_t)g_follow_serial) race_net_control_set(&g_ctl_in);
    if (g_ready_sent && g_own_slot < 0 && net_option("Spectator Mode", 0) < 0.5f) {
        g_ready_sent = 0;
        net_client_ready();
    }
}

/* ---- step 5: a server without a car of its own (docs/MULTIPLAYER.md, "Step 5: the dedicated server and its votes";
   the game's rule, read in rFactor Dedicated.exe: spec_multijoueur 5.2.1, 7.1, 8.6) ----

   The dedicated server is dedicated.exe, a closed program of Open-rFactor's releases built of the engine (dedicated.h):
   its circuit list, its pause, its automatic advance and its votes are its own files. The engine keeps what a server
   without a car of its own is (g_ded: g_host_own -1, race.c's session without a player, the dedicated bit of its
   information, no migration) and what such a program reads and does through it: its clients as they are proved by
   their connection (their token, their car's slot, their player key), never by their name, its cars, a line to one of
   them or to all, its room, its two ways of closing. */

void net_ded_set(int on) {
    g_ded = on != 0;
}

int net_dedicated(void) {
    return g_ded;
}

void net_room_set(int max_clients) {
    g_room_max = max_clients > 0 ? max_clients : 0;
    if (g_room_max > 0) opt_set("Max MP Players", (float)g_room_max);
}

void net_close_all(const char *why) {
    /* the server closed for everyone, as the game's dedicated program's quit, never passed to a backup (~Host Migration) */
    if (g_role == NET_ROLE_NONE) return;
    g_close_all = 1;
    net_close(why);
}

void net_close_next(const char *why) {
    /* the server closes for its clients with BYE 7 and the text (the next circuit's name): they join it again once it is
       open there (net_rejoin_take) */
    if (g_role != NET_ROLE_HOST) return;
    g_bye_next = 1;
    net_close(why);
}

int net_peer_view(int k, NetPeerView *out) {
    const Peer *pe;
    if (k < 0 || k >= NET_PEERS || !g_peer || g_role != NET_ROLE_HOST) return -1;
    pe = &g_peer[k];
    if (!pe->on) return 0;
    if (out) {
        memset(out, 0, sizeof(*out));
        out->slot = pe->slot;
        out->closing = pe->closing;
        out->active = pe->ready && !pe->closing && pe->slot >= 0 && pe->slot < NET_SC_SLOT && !pe->spectator && pe->ride < 0;
        out->admin = pe->admin;
        out->token = pe->token;
        memcpy(out->key, pe->pkey, sizeof(out->key));
        out->uid = (int)(int16_t)pe->uid;
        str_copy(out->name, sizeof(out->name), pe->name);
        na_host_text(&pe->addr, out->addr, sizeof(out->addr));
    }
    return 1;
}

void net_peer_tell(int k, const char *line) {
    if (k < 0 || k >= NET_PEERS || !g_peer || g_role != NET_ROLE_HOST || !g_peer[k].on || !line) return;
    reply(&g_peer[k], line);
}

void net_system_message(const char *text) {
    if (text && text[0]) system_message(text);
}

int net_slot_view(int s, NetSlotView *out) {
    const Peer *pe;
    if (s < 0 || s >= NET_SLOTS || !g_slot[s].used) return 0;
    if (out) {
        memset(out, 0, sizeof(*out));
        out->local = g_slot[s].local;
        out->role = g_slot[s].role;
        out->ai = g_slot[s].ai;
        pe = g_role == NET_ROLE_HOST ? peer_by_slot(s) : 0;
        out->peer = pe ? (int)(pe - g_peer) : -1;
        str_copy(out->name, sizeof(out->name), g_slot[s].name);
    }
    return 1;
}

int net_admins_possible(void) {
    return g_admin_password[0] || g_super_password[0] || g_akey_n > 0;
}

void net_flow_rates(double *out, double *in) {
    if (out) *out = g_rate_out;
    if (in) *in = g_rate_in;
}

const char *net_build(void) {
    if (!g_build[0]) identity_make();
    return g_build;
}

void net_vote_button(const char *kind, int ai_pick) {
    char line[NET_CHAT_MAX + 1];
    const char *k = kind + (strncmp(kind, "APP_BUTTON_MULTIPLAYER_CALL_VOTE_", 33) == 0 ? 33 : 0);
    int s;
    if (g_role == NET_ROLE_NONE) return;
    if (strcmp(kind, "APP_BUTTON_MULTIPLAYER_VOTE_YES") == 0) str_copy(line, sizeof(line), "/vote yes");
    else if (strcmp(kind, "APP_BUTTON_MULTIPLAYER_VOTE_NO") == 0) str_copy(line, sizeof(line), "/vote no");
    else if (strcmp(k, "ADDAI") == 0) str_copy(line, sizeof(line), "/callvote addai");
    else if (strcmp(k, "ADD5AI") == 0) str_copy(line, sizeof(line), "/callvote add5ai");
    else if (strcmp(k, "SESSION") == 0) str_copy(line, sizeof(line), "/callvote nextsession");
    else if (strcmp(k, "EVENT") == 0) str_copy(line, sizeof(line), "/callvote nextrace");
    else if (strcmp(k, "RESTART_EVENT") == 0) str_copy(line, sizeof(line), "/callvote restartweekend");
    else if (strcmp(k, "RESTART_RACE") == 0) str_copy(line, sizeof(line), "/callvote restartrace");
    else if (strcmp(k, "KICK") == 0 || strcmp(k, "BAN") == 0) {
        /* the driver picked in the grid (none picked: nothing, as the game's tooltip says) */
        s = ai_pick == -1 ? own_slot() : ai_pick >= 0 ? slot_of_ai(ai_pick) : -1;
        if (s < 0 || s >= NET_SLOTS || !g_slot[s].used) return;
        snprintf(line, sizeof(line), "/callvote %s %s", k[0] == 'K' ? "kick" : "ban", g_slot[s].name);
    } else
        return;
    say("net: vote button %s: %s", kind, line);
    net_chat_send(line);
}

/* ---- car states ---- */

static uint32_t stamp_ms(double t) {
    return t <= 0 ? 0 : t >= 4.0e6 ? 4000000000u : (uint32_t)(t * 1000.0 + 0.5);
}

static void decode_car(const NetCar *c, NetCarState *st) {
    ReplayCar rc;
    float acc[3];
    replay_car_unpack(c->data, &rc, acc);
    memset(st, 0, sizeof(*st));
    st->stamp = c->stamp_ms / 1000.0;
    st->session = g_si.session;
    memcpy(st->pos, rc.pos, sizeof(st->pos));
    memcpy(st->rot, rc.rot, sizeof(st->rot));
    memcpy(st->vel, rc.vel, sizeof(st->vel));
    memcpy(st->spin, rc.spin, sizeof(st->spin));
    memcpy(st->acc, acc, sizeof(st->acc));
    memcpy(st->susp, rc.susp, sizeof(st->susp));
    memcpy(st->wheel, rc.wheel, sizeof(st->wheel));
    st->engine = rc.engine;
    st->throttle = rc.throttle;
    st->brake = rc.brake;
    st->steer = rc.steer;
    st->gear = c->gear;
    st->headlights = rc.headlights;
    st->in_pits = rc.in_pits;
    st->driver = rc.driver;
    st->parts = rc.parts;
}

/* A slot's latest state packed (the server's pool and a client's own car): the recorder's sample of the car, its
   acceleration from the velocity of its sample before. */
static int sample_slot(int s, int car) {
    ReplayCar rc;
    int gear = 0, k;
    float acc[3] = {0, 0, 0};
    Slot *sl = &g_slot[s];
    double t = race_clock();
    if (!race_net_car(car, &rc, &gear)) return 0;
    if (sl->prev_t > 0 && t - sl->prev_t > 1.0e-3 && t - sl->prev_t < 1.0) {
        for (k = 0; k < 3; k++) acc[k] = (rc.vel[k] - sl->prev_vel[k]) / (float)(t - sl->prev_t);
    }
    if (t != sl->prev_t) {
        memcpy(sl->prev_vel, rc.vel, sizeof(sl->prev_vel));
        sl->prev_t = t;
    }
    replay_car_pack(&rc, acc, sl->data);
    sl->gear = (int8_t)(gear < -1 ? -1 : gear > 40 ? 40 : gear);
    sl->stamp = t;
    memcpy(sl->pos, rc.pos, sizeof(sl->pos));
    memcpy(sl->vel, rc.vel, sizeof(sl->vel));
    sl->has = 1;
    if (g_gap && t != sl->gap_t) {
        sl->gap_t = t;
        say("mpgap own s=%d t=%.4f p=%.3f,%.3f,%.3f v=%.2f", s, t, (double)rc.pos[0], (double)rc.pos[1], (double)rc.pos[2],
            (double)sqrtf(rc.vel[0] * rc.vel[0] + rc.vel[1] * rc.vel[1] + rc.vel[2] * rc.vel[2]));
    }
    return 1;
}

static void store_car(int s, const NetCar *c) {
    Slot *sl = &g_slot[s];
    NetCarState st;
    if (c->short_form) {
        /* The short form (a far car): its position, orientation and velocity over the state kept. */
        float v[3];
        int k;
        if (!sl->rc.has) return;
        st = sl->rc.s;
        for (k = 0; k < 3; k++) {
            uint32_t u = (uint32_t)c->data[4 * k] | (uint32_t)c->data[4 * k + 1] << 8 | (uint32_t)c->data[4 * k + 2] << 16 |
                         (uint32_t)c->data[4 * k + 3] << 24;
            memcpy(&st.pos[k], &u, 4);
        }
        replay_quat_unpack((unsigned)c->data[12] | (unsigned)c->data[13] << 8 | (unsigned)c->data[14] << 16 | (unsigned)c->data[15] << 24, st.rot);
        {
            float speed = (float)(int16_t)(uint16_t)(c->data[16] | c->data[17] << 8) / 32.0f;
            for (k = 0; k < 3; k++) v[k] = -st.rot[6 + k] * speed;
        }
        memcpy(st.vel, v, sizeof(st.vel));
        memset(st.acc, 0, sizeof(st.acc));
        memset(st.spin, 0, sizeof(st.spin));
        st.stamp = c->stamp_ms / 1000.0;
    } else {
        decode_car(c, &st);
        memcpy(sl->data, c->data, NET_CAR_BYTES);
        sl->gear = c->gear;
        memcpy(sl->pos, st.pos, sizeof(sl->pos));
        memcpy(sl->vel, st.vel, sizeof(sl->vel));
        sl->stamp = st.stamp;
        sl->has = 1;
    }
    if (netcar_take(&sl->rc, &st)) g_cars_recv++;
    {
        /* The floor of the shown car (netcar_floor): the latest state's height over its ground. */
        float gy;
        int tri = 0;
        if (track_ground_mt(st.pos[0], st.pos[1] + 1.0f, st.pos[2], 0.5f, &tri, &gy, 0, 0)) sl->ride = st.pos[1] - gy;
        else sl->ride = -1.0e9f;
    }
}

/* The short form's bytes: the position (3 floats), the replay's packed quaternion, the velocity at 1/32 m/s. */
static void short_of(const Slot *sl, uint8_t *d) {
    ReplayCar rc;
    float acc[3];
    unsigned q;
    int k;
    replay_car_unpack(sl->data, &rc, acc);
    for (k = 0; k < 3; k++) {
        uint32_t u;
        memcpy(&u, &rc.pos[k], 4);
        d[4 * k] = (uint8_t)u, d[4 * k + 1] = (uint8_t)(u >> 8), d[4 * k + 2] = (uint8_t)(u >> 16), d[4 * k + 3] = (uint8_t)(u >> 24);
    }
    q = replay_quat_pack(rc.rot);
    d[12] = (uint8_t)q, d[13] = (uint8_t)(q >> 8), d[14] = (uint8_t)(q >> 16), d[15] = (uint8_t)(q >> 24);
    {
        /* The speed along the car's heading (its -z axis), 1/32 m/s. */
        float sp = -(rc.vel[0] * rc.rot[6] + rc.vel[1] * rc.rot[7] + rc.vel[2] * rc.rot[8]) * 32.0f;
        int q16 = sp > 32767 ? 32767 : sp < -32767 ? -32767 : (int)lrintf(sp);
        d[16] = (uint8_t)q16, d[17] = (uint8_t)((unsigned)q16 >> 8);
    }
}

static void host_cars_in(Peer *pe, const uint8_t *p, int n) {
    NetCars cs;
    if (!net_read_cars(p, n, &cs)) {
        refused(__func__);
        return;
    }
    /* A client sends only its own car (docs/MULTIPLAYER.md, "Security for this step"). */
    if (cs.count != 1 || pe->slot < 0 || cs.car[0].slot != pe->slot || cs.car[0].short_form) {
        refused(__func__);
        return;
    }
    pe->last_car = now_s();
    pe->cars_in++;
    store_car(pe->slot, &cs.car[0]);
    nc_state(pe, &cs.car[0]);
    resim_state(pe, &cs.car[0]);
}

static void client_cars_in(const uint8_t *p, int n) {
    NetCars cs;
    int k;
    if (!net_read_cars(p, n, &cs)) {
        refused(__func__);
        return;
    }
    for (k = 0; k < cs.count; k++) {
        int s = cs.car[k].slot;
        if (s == g_own_slot || (!g_slot[s].used && s != NET_SC_SLOT)) continue;
        store_car(s, &cs.car[k]);
    }
}

/* ---- the cars' effects (protocol 15; spec_multijoueur 9.1: class 1, the effects of a car, go out through the same
   queue as the car states, the server's relay sending the waiting ones first, 10.4) ----

   The records the recorder takes (vfx.h VfxRecord: a car's compact state at most every 0.125 s and only when it changed,
   or every 4 s; a backfire; a wall skid) of this machine's own cars go into a ring: a client sends its own at each frame
   to the server; the server keeps its own cars' and the clients' there, and its relay gives each client those of the
   other cars first in its budget, 6 bytes and their size each. A receiver keeps each remote car's compact state for its
   40 Hz passes on the car's pose there (race.c fx_remote_pass, as the game decodes a distant car's: spec_effets 3.3).
   Unreliable as the car states are: a state lost is sent again within 4 s, a backfire or a skid lost is a picture
   missed. */
#define FX_RING 512
static struct {
    NetFxRec r;
    double t;
} g_fx_ring[FX_RING];
static uint32_t g_fx_head, g_fx_sent; /* records put in the ring, ever; a client's sent to its server */

static void fx_put(int s, int kind, double t, const uint8_t *state, int n, const float *wall) {
    NetFxRec *x = &g_fx_ring[g_fx_head % FX_RING].r;
    memset(x, 0, sizeof(*x));
    x->slot = (uint8_t)s;
    x->kind = (uint8_t)kind;
    if (kind == 0) {
        x->n = (uint8_t)(n == 6 ? 6 : 16);
        memcpy(x->state, state, x->n);
    } else if (kind == 2) {
        memcpy(x->wall, wall, sizeof(x->wall));
    }
    g_fx_ring[g_fx_head % FX_RING].t = t;
    g_fx_head++;
}

void net_fx_local(int car, int kind, double t, const uint8_t *state, int n, const float *wall) {
    int s;
    if (g_role == NET_ROLE_NONE || !race_active() || kind < 0 || kind > 2 || (kind == 0 && (!state || (n != 6 && n != 16))) || (kind == 2 && !wall))
        return;
    s = car == 0 ? own_slot() : g_role == NET_ROLE_HOST ? slot_of_ai(car - 1) : -1;
    if (s < 0 || s >= NET_SLOTS || !g_slot[s].used || (car && !g_slot[s].local)) return;
    if (g_gap) say("mpgap fx out s=%d kind=%d t=%.3f%s", s, kind, t, kind == 0 && n == 6 ? " short" : "");
    fx_put(s, kind, t, state, n, wall);
}

/* The effects' records received (a client's own car's on the server: each must be its slot's; the server's on a client):
   each remote car's given to race.c; on the server into the ring for the other clients. */
static void fx_in(const NetEvent *e, const Peer *from) {
    NetFx f;
    int k;
    if (!net_read_fx(e, &f)) {
        refused(__func__);
        return;
    }
    for (k = 0; k < f.count; k++) {
        const NetFxRec *x = &f.rec[k];
        const Slot *sl = &g_slot[x->slot];
        double t = e->stamp_ms / 1000.0 + x->dt_ms / 1000.0;
        if (from && x->slot != from->slot) {
            refused(__func__);
            return;
        }
        if (!sl->used || sl->local || x->slot == own_slot()) continue;
        if (g_gap) say("mpgap fx in s=%d kind=%d t=%.3f at %.3f", x->slot, x->kind, t, race_clock());
        if (sl->ai >= 0 && ai_remote(sl->ai)) race_fx_remote(sl->ai, x->kind, t, x->state, x->n, x->wall);
        if (from) fx_put(x->slot, x->kind, t, x->state, x->n, x->wall);
    }
}

/* Records [*next, g_fx_head) of the ring to one connection (the server's: not that client's own car's; within *bytes,
   6 + its size each), up to NET_FX_MAX in an event, its stamp the first one's time. */
static int fx_size(const NetFxRec *x) {
    return 4 + (x->kind == 0 ? 1 + x->n : x->kind == 2 ? 16 : 0);
}

static void fx_send(Peer *to, uint32_t *next, int skip_slot, float *bytes) {
    NetFx f;
    double t0 = 0;
    memset(&f, 0, sizeof(f));
    if (g_fx_head - *next > FX_RING) *next = g_fx_head - FX_RING;
    while (*next != g_fx_head) {
        const NetFxRec *x = &g_fx_ring[*next % FX_RING].r;
        double t = g_fx_ring[*next % FX_RING].t;
        int cost = 6 + fx_size(x);
        if (x->slot == skip_slot) {
            (*next)++;
            continue;
        }
        if (bytes && *bytes < (float)cost) break;
        if (f.count && (f.count == NET_FX_MAX || fabs(t - t0) > 9.0)) {
            NetEvent ev;
            uint8_t pl[NET_PAYLOAD];
            memset(&ev, 0, sizeof(ev));
            ev.slot = to == &g_srv ? (uint8_t)own_slot() : 255;
            ev.stamp_ms = stamp_ms(t0);
            net_make_fx(&ev, &f);
            send_msg(to, NET_EVENT, pl, net_write_event(pl, NET_PAYLOAD, &ev));
            f.count = 0;
        }
        if (!f.count) t0 = t > 0 ? t : 0;
        f.rec[f.count] = *x;
        f.rec[f.count].dt_ms = (int16_t)((t - t0) * 1000.0 + (t >= t0 ? 0.5 : -0.5));
        f.count++;
        if (bytes) *bytes -= (float)cost;
        (*next)++;
    }
    if (f.count) {
        NetEvent ev;
        uint8_t pl[NET_PAYLOAD];
        memset(&ev, 0, sizeof(ev));
        ev.slot = to == &g_srv ? (uint8_t)own_slot() : 255;
        ev.stamp_ms = stamp_ms(t0);
        net_make_fx(&ev, &f);
        send_msg(to, NET_EVENT, pl, net_write_event(pl, NET_PAYLOAD, &ev));
    }
}

/* A client's own car's effects to its server, each frame. */
static void fx_flush(void) {
    if (g_own_slot < 0) {
        g_fx_sent = g_fx_head;
        return;
    }
    fx_send(&g_srv, &g_fx_sent, -1, 0);
}

/* The server's relay to one client (spec_multijoueur 10.4 with the modern network, ~MP Net Rate): the bytes its line
   carries (its NetFlowRate, within the server's Max Data Per Client, 10.3), every other car at the rate that fits them
   all in full, from the lower of the two machines' rates down to the game's slowest (6 Hz); below that, the game's order:
   the other cars nearest first, the first half of what fits in full, the rest in the short form. */
static void relay(Peer *pe, double now) {
    float maxd = net_option("Max Data Per Client", 9999), budget, interval, dt, bytes, rate, top_hz = hz_with(pe->hz), one;
    int order[NET_SLOTS], cnt = 0, k, j, full_left, rot = 0, fitn = 0, idx = 0, n_cars = 0;
    float d2[NET_SLOTS];
    /* The cars ranked by their distance to the client's car or to the car it views (sub_534600): a passenger's, the car it
       rides (first, at no distance: its passenger sees it from its cockpit). */
    const Slot *me = pe->slot >= 0 ? &g_slot[pe->slot] : pe->ride >= 0 && pe->ride < NET_SLOTS && g_slot[pe->ride].used ? &g_slot[pe->ride] : 0;
    NetCars out;
    /* The bytes one relay of every other car in full takes (and the room beside them), its stream's bounds: the lower
       rate of the two machines at the top, the game's slowest class at the bottom (28k, 10.4: below it the cars no longer
       fit in full and the game's order chooses). */
    for (k = 0; k < NET_SLOTS; k++) n_cars += (g_slot[k].used || k == NET_SC_SLOT) && g_slot[k].has && k != pe->slot;
    one = relay_bytes(n_cars > 0 ? n_cars : 1) * RATE_ROOM;
    if (pe->rate.top <= 0) netflow_rate_init(&pe->rate, one * top_hz, usable_peer(14), now);
    else if (fabs(pe->rate.top - one * top_hz) > 0.5) netflow_rate_bounds(&pe->rate, one * top_hz, usable_peer(14));
    budget = (float)netflow_rate_frame(&pe->rate, rate_rtt(netrel_take_rtt(&pe->conn), &pe->clk_rtt), pe->conn.dg_got, pe->conn.dg_lost,
                                       now);
    /* the server's own bound of each client (10.3); an unthrottled one gets it whatever its line */
    if (pe->unthrottled) budget = usable_peer(maxd);
    else if (usable_peer(maxd) < budget) budget = usable_peer(maxd);
    rate = budget / one;
    if (rate > top_hz) rate = top_hz;
    if (rate < HZ_RELAY_LEAST) rate = HZ_RELAY_LEAST;
    pe->rate_hz = rate;
    interval = 1.0f / rate;
    if (now < pe->relay_t) return;
    pe->relays_n++;
    /* the time since its last relay (on its due time, ~MP Smooth Cars, the last due is not the last send) */
    dt = (float)(now - (pe->relay_at > 0 && port_on(PORT_MP_SMOOTH_CARS) ? pe->relay_at : pe->relay_t - interval));
    if (dt > 0.25f) dt = 0.25f;
    pe->relay_at = now;
    pe->relay_t = due_next(pe->relay_t, interval, now);
    bytes = budget * dt + pe->carry;
    /* the waiting effects not of that client's own car first (protocol 15; 10.4: 6 bytes and their size each) */
    if (!pe->fx_on) pe->fx_on = 1, pe->fx_next = g_fx_head;
    fx_send(pe, &pe->fx_next, pe->slot, &bytes);
    for (k = 0; k < NET_SLOTS; k++) {
        const Slot *sl = &g_slot[k];
        float dx = 0, dz = 0, dy = 0;
        if ((!sl->used && k != NET_SC_SLOT) || !sl->has || k == pe->slot) continue;
        pe->credit[k] += rate * dt;
        if (pe->credit[k] > 2.0f) pe->credit[k] = 2.0f;
        if (me && me->has) {
            dx = sl->pos[0] - me->pos[0], dy = sl->pos[1] - me->pos[1], dz = sl->pos[2] - me->pos[2];
            d2[k] = dx * dx + dy * dy + dz * dz;
        } else {
            /* No car to measure from (a spectator riding none; the game ranks by the car it views, which the port's
               server is not told): the car waiting longest first, so that every car comes in turn (before, the slots'
               order: the last ones never fitted a narrow budget). */
            d2[k] = -pe->credit[k];
        }
        /* The safety car first while it leads (the game's start order on, sub_534600). */
        if (k == NET_SC_SLOT && (ai_sc_bits() & NET_SC_ON)) d2[k] = -1.0f;
        order[cnt++] = k;
    }
    for (k = 1; k < cnt; k++) {
        int v = order[k];
        for (j = k; j > 0 && d2[order[j - 1]] > d2[v]; j--) order[j] = order[j - 1];
        order[j] = v;
    }
    /* What fits in full (with a message's header each NET_CARS_MAX cars): every car due when all of them fit (the modern
       network's room), else the game's first half of it in full. */
    {
        int fit = 0, due = 0;
        float b = bytes;
        for (k = 0; k < cnt; k++) due += pe->credit[order[k]] >= 1.0f;
        for (k = 0; k < cnt; k++) {
            int head = fit % NET_CARS_MAX == 0 ? NET_HEADER + 1 : 0;
            if (pe->credit[order[k]] < 1.0f) continue;
            if (b < 7 + NET_CAR_BYTES + head) break;
            b -= 7 + NET_CAR_BYTES + head;
            fit++;
        }
        full_left = fit == due ? fit : (fit + 1) / 2;
        /* (step 5) Without a car to measure from, the half in full taken in turn: with equal waits the order is the
           slots', its first half always went in full and the last never, and a short form needs a full one before it (a
           driver back for his held car, a spectator until then, never had a car of the field's second half). */
        if (!(me && me->has) && fit > 0 && fit < due) rot = (int)(pe->turn++ % (unsigned)fit), fitn = fit;
    }
    memset(&out, 0, sizeof(out));
    for (k = 0; k < cnt; k++) {
        const Slot *sl = &g_slot[order[k]];
        int full, cost;
        NetCar *c;
        if (pe->credit[order[k]] < 1.0f) continue;
        full = fitn ? idx < fitn && (idx + fitn - rot) % fitn < (fitn + 1) / 2 : full_left > 0;
        cost = full ? 7 + NET_CAR_BYTES : 7 + NET_CAR_SHORT;
        idx++;
        if (bytes < cost + (out.count == 0 ? NET_HEADER + 1 : 0)) break;
        if (out.count == 0) bytes -= NET_HEADER + 1;
        bytes -= (float)cost;
        pe->credit[order[k]] -= 1.0f;
        c = &out.car[out.count++];
        c->slot = (uint8_t)order[k];
        c->gear = sl->gear;
        c->stamp_ms = stamp_ms(sl->stamp);
        if (full) {
            c->short_form = 0;
            memcpy(c->data, sl->data, NET_CAR_BYTES);
            full_left--;
        } else {
            c->short_form = 1;
            short_of(sl, c->data);
        }
        if (out.count == NET_CARS_MAX) {
            uint8_t pl[NET_PAYLOAD];
            send_msg(pe, NET_CARS, pl, net_write_cars(pl, NET_PAYLOAD, &out));
            g_cars_sent += out.count;
            pe->cars_n += out.count;
            out.count = 0;
        }
    }
    if (out.count > 0) {
        uint8_t pl[NET_PAYLOAD];
        send_msg(pe, NET_CARS, pl, net_write_cars(pl, NET_PAYLOAD, &out));
        g_cars_sent += out.count;
        pe->cars_n += out.count;
    }
    /* The carry: at most a quarter of a second's budget either way. */
    if (bytes > budget * 0.25f) bytes = budget * 0.25f;
    if (bytes < -budget * 0.25f) bytes = -budget * 0.25f;
    pe->carry = bytes;
}

/* "mpcheat=KIND,T" (test): the state a client sends of its own car falsified from its session clock T, its simulation
   untouched (the server's checks see what a cheat would send). */
static void test_cheat_car(NetCar *c) {
    static const char *const names[] = {"", "jump", "speed", "clock", "line", "power", "grip", "mass", "cmd"};
    ReplayCar rc;
    float acc[3];
    double t = race_clock();
    int k, repack = 0;
    replay_car_unpack(c->data, &rc, acc);
    if (!g_test_cheat_on) {
        float h[3] = {-rc.rot[6], 0, -rc.rot[8]}, l = sqrtf(h[0] * h[0] + h[2] * h[2]);
        g_test_cheat_on = 1;
        for (k = 0; k < 3; k++) g_test_cheat_off[k] = l > 0.1f ? 300.0f * h[k] / l : 0;
        g_test_cheat_line = t;
        say("net: test: mpcheat %s from %.2f s (the car at %.1f, %.1f, %.1f, %.1f m/s)", names[g_test_cheat], t, (double)rc.pos[0],
            (double)rc.pos[1], (double)rc.pos[2], (double)sqrtf(rc.vel[0] * rc.vel[0] + rc.vel[1] * rc.vel[1] + rc.vel[2] * rc.vel[2]));
        /* the re-simulation's: the car's own simulation changed here, once */
        if (g_test_cheat == TC_POWER || g_test_cheat == TC_GRIP || g_test_cheat == TC_MASS) {
            int kind = g_test_cheat == TC_POWER ? PHYS_CHEAT_POWER : g_test_cheat == TC_GRIP ? PHYS_CHEAT_GRIP : PHYS_CHEAT_MASS;
            float f = g_test_cheat == TC_POWER ? 1.2f : g_test_cheat == TC_GRIP ? 1.5f : 0.8f;
            say("net: test: mpcheat %s: the car's %s times %.1f on this machine (%s)", names[g_test_cheat],
                g_test_cheat == TC_POWER ? "engine torque" : g_test_cheat == TC_GRIP ? "tyre forces" : "mass", (double)f,
                phys_test_cheat(kind, f) ? "done" : "NOT DONE");
        }
        if (g_test_cheat == TC_CMD) netreplay_fake_commands(1);
    }
    switch (g_test_cheat) {
    case TC_JUMP:
        for (k = 0; k < 3; k++) rc.pos[k] += g_test_cheat_off[k];
        repack = 1;
        break;
    case TC_SPEED:
        for (k = 0; k < 3; k++) rc.vel[k] *= 1.5f;
        repack = 1;
        break;
    case TC_CLOCK: {
        double st = c->stamp_ms / 1000.0;
        if (st > g_test_cheat_t) c->stamp_ms = stamp_ms(g_test_cheat_t + (st - g_test_cheat_t) * 1.25);
        break;
    }
    case TC_LINE:
        if (t - g_test_cheat_line >= 30.0) {
            g_test_cheat_line = t;
            net_cross(0, 1, t - 0.5, -1.0f, 0, 0);
            net_cross(0, 0, t, -1.0f, 0, 0);
            say("net: test: mpcheat line: sector 1 and the lap's line sent at %.2f s, the car at %.1f, %.1f, %.1f", t, (double)rc.pos[0],
                (double)rc.pos[1], (double)rc.pos[2]);
        }
        break;
    default: break;
    }
    if (repack) replay_car_pack(&rc, acc, c->data);
}

/* A client's own car (spec_multijoueur 10.2 with the modern network, ~MP Net Rate): at the lower of the two machines'
   rates while its line to the server carries it (its NetFlowRate), down to the game's slowest (4 Hz). Every state at
   that rate: the game held one back half an interval while the others' extrapolation of the last stayed within 0.15 m
   and 0.5 m/s (sub_480780), a saving of the declared lines that left the server's picture of the car up to 0.15 m off. */
static void client_send_car(double now) {
    Slot *sl;
    float r, one = relay_bytes(1) * RATE_ROOM, top_hz = hz_with(g_si.hz);
    if (g_own_slot < 0 || !race_active()) return;
    sl = &g_slot[g_own_slot];
    if (!sample_slot(g_own_slot, 0)) return;
    /* "mpsilent=T0,T1" (test): no state of the car between those session clocks (a car silent for Extrapolation Time
       disappears on the other machines, spec_multijoueur 11.4, and comes back with its next state). */
    if (g_test_silent0 >= 0 && race_clock() >= g_test_silent0 && race_clock() < g_test_silent1) {
        static int said;
        if (!said) say("net: test: mpsilent: no state sent from %.1f s to %.1f s", (double)g_test_silent0, (double)g_test_silent1);
        said = 1;
        return;
    }
    /* its stream's bounds: the lower rate of the two machines at the top, the game's slowest at the bottom */
    if (g_own_rate.top <= 0) netflow_rate_init(&g_own_rate, one * top_hz, one * HZ_CLIENT_LEAST, now);
    else if (fabs(g_own_rate.top - one * top_hz) > 0.5) netflow_rate_bounds(&g_own_rate, one * top_hz, one * HZ_CLIENT_LEAST);
    r = (float)netflow_rate_frame(&g_own_rate, rate_rtt(netrel_take_rtt(&g_srv.conn), &g_clk_rtt), g_srv.conn.dg_got, g_srv.conn.dg_lost,
                                  now) / one;
    if (r > top_hz) r = top_hz;
    if (r < HZ_CLIENT_LEAST) r = HZ_CLIENT_LEAST;
    g_own_hz = r;
    if (now < g_send_t) return;
    {
        NetCars cs;
        uint8_t pl[NET_PAYLOAD];
        memset(&cs, 0, sizeof(cs));
        cs.count = 1;
        cs.car[0].slot = (uint8_t)g_own_slot;
        cs.car[0].gear = sl->gear;
        cs.car[0].stamp_ms = stamp_ms(sl->stamp);
        memcpy(cs.car[0].data, sl->data, NET_CAR_BYTES);
        if (g_test_cheat && g_test_cheat_t >= 0 && race_clock() >= g_test_cheat_t) test_cheat_car(&cs.car[0]);
        send_msg(&g_srv, NET_CARS, pl, net_write_cars(pl, NET_PAYLOAD, &cs));
        g_cars_sent++;
        g_own_sent_n++;
    }
    g_send_t = due_next(g_send_t, 1.0 / r, now);
}

/* ---- the remote cars for the steps (ai.c's remote source) ---- */

/* Within Remote Vehicle Collision (200 m) of this machine's own car (spec_multijoueur 11.5), or no own car known. */
static int near_own(const float p[3]) {
    int s = own_slot();
    float lim = net_option("Remote Vehicle Collision", 200), d2 = 0;
    int k;
    if (s < 0 || !g_slot[s].has) return 1;
    for (k = 0; k < 3; k++) d2 += (p[k] - g_slot[s].pos[k]) * (p[k] - g_slot[s].pos[k]);
    return d2 <= lim * lim;
}

/* A contact's share given to a remote car (ai.c, spec_contact 8 point 4): 75 % of it to the shown state. by: this
   machine's car whose pass found the contact (-1 its player's car, else its AI index), which took its own impulse in its
   pass (spec_multijoueur 12: each machine judges the contacts of its own cars). The contacts of one pair in a row are
   logged as one line when they end (contact_watch). */
static void remote_kick(int index, int by, const float dv[3], const float dw[3], const float dp[3]) {
    int s = slot_of_ai(index), b = by == -2 ? NET_SC_SLOT : by < 0 ? own_slot() : slot_of_ai(by);
    double t = race_clock();
    float m = sqrtf(dv[0] * dv[0] + dv[1] * dv[1] + dv[2] * dv[2]);
    Slot *sl;
    if (s < 0) return;
    sl = &g_slot[s];
    netcar_kick(&sl->rc, dv, dw);
    netcar_move(&sl->rc, dp);
    if (g_gap)
        say("mpgap kick s=%d by=%d t=%.4f dv=%.3f,%.3f,%.3f dp=%.3f,%.3f,%.3f", s, b, t, (double)dv[0], (double)dv[1], (double)dv[2],
            (double)(dp ? dp[0] : 0), (double)(dp ? dp[1] : 0), (double)(dp ? dp[2] : 0));
    if (sl->kick_n > 0 && (sl->kick_by != b || t - sl->kick_t1 > 0.5)) {
        /* Another car's, or a new contact: the run before is said now. */
        say("net: contact: %s(%d) of this machine with %s(%d) shown here, %.2f s to %.2f s: %d pass(es), the shown car's largest share %.2f m/s",
            sl->kick_by >= 0 && sl->kick_by < NET_SLOTS ? slot_name(sl->kick_by) : "?", sl->kick_by, sl->name, s, sl->kick_t0, sl->kick_t1, sl->kick_n,
            (double)(sl->kick_max * 0.75f));
        sl->kick_n = 0;
    }
    if (sl->kick_n == 0) {
        sl->kick_by = b;
        sl->kick_t0 = t;
        sl->kick_max = 0;
    }
    sl->kick_n++;
    sl->kick_t1 = t;
    if (m > sl->kick_max) sl->kick_max = m;
}

/* The runs of contacts that ended (none for 0.5 s of the session's clock). */
static void contact_watch(void) {
    int s;
    double t = race_active() ? race_clock() : 0;
    for (s = 0; s < NET_SLOTS; s++) {
        Slot *sl = &g_slot[s];
        if (sl->kick_n <= 0 || (race_active() && t - sl->kick_t1 <= 0.5 && t >= sl->kick_t1)) continue;
        say("net: contact: %s(%d) of this machine with %s(%d) shown here, %.2f s to %.2f s: %d pass(es), the shown car's largest share %.2f m/s",
            sl->kick_by >= 0 && sl->kick_by < NET_SLOTS ? slot_name(sl->kick_by) : "?", sl->kick_by, sl->name, s, sl->kick_t0, sl->kick_t1, sl->kick_n,
            (double)(sl->kick_max * 0.75f));
        sl->kick_n = 0;
    }
}

static int remote_pose(int index, double clock, AiRemote *o) {
    int s = index == -2 ? NET_SC_SLOT : slot_of_ai(index), collide = 0, k;
    Slot *sl;
    if (s < 0) return 0;
    sl = &g_slot[s];
    memset(o, 0, sizeof(*o));
    g_params.path_ctx = sl;
    o->shown = netcar_shown(&sl->rc, clock, sl->rc.s.session, sl->latency, &g_params, o->pos, o->rot, o->vel, o->w, &collide);
    if (!o->shown) return 1;
    /* A contact's impulse with it fades with its state's age (spec_contact 6.2). */
    o->fade = collide ? netcar_fade(clock, sl->rc.s.stamp, g_params.fade) : 0;
    /* The shown car on the track: kept at its latest state's height over the ground (the game's remote cars collide with
       the track within Remote Vehicle Collision of the machine's own car, sub_5A7BD0; the port has no pass for them). */
    if (sl->ride > -1.0e8f && near_own(o->pos)) {
        float gy;
        int tri = 0;
        if (track_ground_mt(o->pos[0], o->pos[1] + 1.0f, o->pos[2], 0.5f, &tri, &gy, 0, 0)) {
            netcar_floor(&sl->rc, gy + sl->ride);
            o->pos[1] = sl->rc.pos[1];
        }
    }
    o->collide = collide;
    /* the drawing's carry between ticks: the target's velocities (the game's, sub_5BF780), the shown car's own with ~MP
       Smooth Cars (the springs' next sub-step moves it by them: no saw-tooth) */
    memcpy(o->cvel, port_on(PORT_MP_SMOOTH_CARS) ? sl->rc.vel : o->vel, sizeof(o->cvel));
    memcpy(o->cw, port_on(PORT_MP_SMOOTH_CARS) ? sl->rc.w : o->w, sizeof(o->cw));
    for (k = 0; k < 4; k++) {
        o->susp[k] = sl->rc.s.susp[k];
        o->wheel[k] = sl->rc.s.wheel[k];
    }
    o->steer = sl->rc.s.steer;
    o->throttle = sl->rc.s.throttle;
    o->brake = sl->rc.s.brake;
    o->rpm = sl->rc.s.engine * 9.5492966f;
    o->gear = sl->rc.s.gear;
    o->headlights = sl->rc.s.headlights;
    o->in_pits = sl->rc.s.in_pits;
    o->parts = sl->rc.s.parts;
    return 1;
}

/* ---- step 5: the server that moves (port choice ~Host Migration; docs/MULTIPLAYER.md, "Step 5"; manual "Multiplayer:
   the server that moves and the driver who comes back") ----

   The game's server closes with its host (spec_multijoueur 8.8.1: sub_4BDA30 -> sub_522940, "Connection lost" on the
   clients, the main menu 5 s later). The port's: the server names a backup among its clients that passed its checks
   (a driver of the session for 10 s, a PC first, then the shortest round trip), which makes its own Ed25519 key for the
   epoch and gives the server its public half; the server names it to every client, signed with the session's key
   (NAME), and sends it each second what it owns that a client does not follow (STATE: its other clients' connections,
   its field cars' inner state, the drivers who left, its options and passwords), sealed under their channel's key. The
   backup asks the other clients each 2 s (ASK, TELL: its reach, given back to the server). When the server goes quiet
   for a second (its program ended, its line cut) the backup asks every client whether it hears the server: none does
   (or none answers within 2 s) and it takes the server over, announcing itself to each client with its key of the epoch
   (ANNOUNCE); a client checks that key against the NAME the session's key signed, and follows. A host who leaves on
   purpose passes the server (GO) instead of closing it. */

#define MG_SILENCE 1.0  /* the server's silence at its backup before it asks the clients, s */
#define MG_SURE 10.0    /* the silence that alone makes the backup take over when no other client can say (two machines:
                           its own line cut and the server gone look alike; a cut shorter than this heals with no second
                           server), s */
#define MG_STALE 5.0    /* a state record older than this is not taken, s (at the take-over: older than this before the
                           server's last word, the time the backup's state stopped: a lone backup takes the server 10 s
                           after it, MG_SURE) */

/* The server: its backup (a peer, -1 none), the epoch named last, the backup's key and reach, when it was asked, its
   state last sent, since when it hears too few clients, the last choice; "/close" closes for everyone. */
static int g_mg_peer = -1, g_mg_keyed, g_mg_reach;
static uint16_t g_mg_epoch;
static uint8_t g_mg_key[32];
static double g_mg_t, g_mg_state_t, g_mg_low_t, g_mg_pick_t, g_mg_took_t;
/* A client: the backup named by the session's key (its epoch, slot and key); the server gone on purpose (BYE 6) at. */
static int g_mc_named, g_mc_slot = -1;
static uint16_t g_mc_epoch;
static uint8_t g_mc_key[32];
static double g_srv_gone_t;
/* The backup: its epoch and key pair, the GO received, its key and questions last sent, since when it suspects the
   server; the server's state as its records came (each with its time, and the client's answers to the questions). */
static int g_mb_on, g_mb_suspect, g_mb_reach0;
static uint16_t g_mb_epoch;
static uint8_t g_mb_sk[64], g_mb_pk[32];
static double g_mb_go, g_mb_bkey_t, g_mb_ask_t, g_mb_suspect_t;
static double g_mb_fed_t; /* when it was named or last received the server's state (a backup given up gets none) */
typedef struct BsRec {
    NetMRec r;
    double t, heard, told;
    int dead;
} BsRec;
#define BS_MAX (NET_PEERS + 2 * NET_SLOTS + GONE_MAX + AKEY_MAX + 4)
static BsRec *g_bs;
static int g_bs_n;

static void mg_announce(Peer *pe);

/* A record of the server's state too old to be taken over: older than MG_STALE before the server's last word (until 3
   December 2026 before the take-over's time, which left a lone backup, 10 s after that word, with none of the server's
   state: no options, no passwords, its field cars from no inner state). */
static int mg_stale(const BsRec *b) {
    return b->t < g_srv.conn.last_recv - MG_STALE;
}

/* Only a server a player opened from the game moves (the author's rule of 3 December 2026: "the migration is useful
   only for the servers made from the game, not from the dedicated one"): a server of the dedicated program names no
   backup and never moves, and its clients never take it over; when it stops or dies its clients read "Connection
   lost" and go back to the menu, as the game's (spec_multijoueur 8.8.1). */
static int mg_on(void) {
    if (g_ded) return 0;
    if (g_role == NET_ROLE_CLIENT && (g_si.bits & NET_SI_DEDICATED)) return 0;
    return port_on(PORT_HOST_MIGRATION);
}

static void mg_reset(void) {
    g_mg_peer = -1;
    g_mg_keyed = g_mg_reach = g_close_all = 0;
    g_mg_epoch = 0;
    g_mg_t = g_mg_state_t = g_mg_low_t = g_mg_pick_t = g_mg_took_t = 0;
    g_mc_named = 0;
    g_mc_slot = -1;
    g_srv_gone_t = 0;
    g_mb_on = g_mb_suspect = 0;
    g_mb_go = g_mb_bkey_t = g_mb_ask_t = g_mb_suspect_t = 0;
    netauth_wipe(g_mb_sk, sizeof(g_mb_sk));
    netauth_wipe(g_sess_sk, sizeof(g_sess_sk));
    netauth_wipe(g_chan, sizeof(g_chan));
    g_chan_ok = 0;
    g_seal_n = 0;
    if (g_bs) netauth_wipe(g_bs, sizeof(BsRec) * BS_MAX);
    free(g_bs);
    g_bs = 0;
    g_bs_n = 0;
    /* (the two machines' return: its questions with the server; BYE 8's address and the first server's password key
       stay for the join again) */
    memset(&g_ret, 0, sizeof(g_ret));
    memset(g_named, 0, sizeof(g_named));
    g_named_n = 0;
    g_home_t = 0;
}

static int mg_key_proved(const NetJoin *j) {
    uint8_t m[128];
    int n, k, any = 0;
    for (k = 0; k < 32; k++) any |= j->key[k];
    if (!any) return 0;
    n = net_join_signed(j, 0, m);
    return n > 0 && netauth_check(j->key, m, (size_t)n, j->ksig);
}

/* A join that comes back for a held car (step 5): the slot and the proof of its secret for this join's bytes. */
static void mg_join_retake(NetJoin *j) {
    if (g_test_retake >= 0) {
        /* "mpretake=S": a claim with a wrong secret (the test of a stolen claim) */
        j->rslot = (uint8_t)g_test_retake;
        plat_random(j->rproof, sizeof(j->rproof));
        memset(j->key, 0, sizeof(j->key)); /* nor this machine's player key: another machine's claim */
        say("net: test: mpretake: slot %d claimed with a wrong secret", g_test_retake);
        return;
    }
    if (!g_back.on || g_back.slot < 0 || g_back.slot >= NET_SC_SLOT) return;
    j->rslot = (uint8_t)g_back.slot;
    back_proof(g_back.secret, j, j->rproof);
}

/* A datagram on a client's connection outside its reliable layer (the backup's question and a client's answer, the
   announcement): its header carries the connection's token, which only the server and its backup know. */
static void send_tok(const PlatAddr *to, uint32_t token, const NetMigrate *m) {
    uint8_t dg[NET_MTU], pl[NET_PAYLOAD];
    NetHeader h;
    int len = net_write_migrate(pl, NET_PAYLOAD, m);
    if (len <= 0) return;
    memset(&h, 0, sizeof(h));
    h.version = NET_PROTOCOL;
    h.type = NET_MIGRATE;
    h.token = token;
    h.len = (uint16_t)len;
    net_header_write(dg, &h);
    memcpy(dg + NET_HEADER, pl, (size_t)len);
    send_raw(g_sock, to, dg, NET_HEADER + len);
}

static Peer *mg_peer_by_token(uint32_t token) {
    int k;
    for (k = 0; g_peer && token && k < NET_PEERS; k++) {
        if (g_peer[k].on && g_peer[k].token == token) return &g_peer[k];
    }
    return 0;
}

static void mg_inner_pack(const PhysInner *in, uint8_t out[NET_INNER_BYTES]) {
    NetInner ni;
    int k, j;
    memset(&ni, 0, sizeof(ni));
    for (k = 0; k < 4; k++) {
        ni.off[k] = ni.corner[k] = (uint8_t)(in->off[k] != 0);
        ni.flat[k] = (uint8_t)(in->flat[k] != 0);
        ni.bend[k] = in->bend[k];
        for (j = 0; j < 3; j++) ni.tread[k][j] = in->tread[k][j];
        ni.carcass[k] = in->carcass[k];
        ni.wear[k] = in->wear[k];
        ni.brake_temp[k] = in->brake_temp[k];
        ni.disc[k] = in->disc[k];
        ni.disc_fail[k] = in->disc_fail[k];
    }
    ni.fuel = in->fuel;
    for (k = 0; k < 7; k++) ni.aero[k] = in->aero[k];
    ni.life = (float)(in->life > 3.4028235e38 ? 3.4028235e38 : in->life);
    net_inner_pack(&ni, out);
}

static int mg_inner_unpack(const uint8_t *d, PhysInner *in) {
    NetInner ni;
    int k, j;
    memset(in, 0, sizeof(*in));
    if (!net_inner_unpack(d, &ni)) return 0;
    for (k = 0; k < 4; k++) {
        in->off[k] = ni.off[k];
        in->flat[k] = ni.flat[k];
        in->bend[k] = ni.bend[k];
        for (j = 0; j < 3; j++) in->tread[k][j] = ni.tread[k][j];
        in->carcass[k] = ni.carcass[k];
        in->wear[k] = ni.wear[k];
        in->brake_temp[k] = ni.brake_temp[k];
        in->disc[k] = ni.disc[k];
        in->disc_fail[k] = ni.disc_fail[k];
    }
    in->fuel = ni.fuel;
    for (k = 0; k < 7; k++) in->aero[k] = ni.aero[k];
    in->life = ni.life;
    return 1;
}

/* ---- the server's side ---- */

/* A client that may be the backup: a driver with a car in the session for 10 s (its files checked: a mismatch boots it),
   not leaving, not one that failed lately; a PC first, then the shortest round trip. */
static int mg_pick(double now) {
    int k, best = -1;
    for (k = 0; k < NET_PEERS; k++) {
        const Peer *pe = &g_peer[k], *b;
        if (!pe->on || !pe->ready || pe->closing || pe->slot < 0 || pe->spectator || now - pe->joined < 10.0 || now < pe->bk_bad_until) continue;
        if (best < 0) {
            best = k;
            continue;
        }
        b = &g_peer[best];
        if ((pe->platform == 1) != (b->platform == 1)) {
            if (pe->platform == 1) best = k;
            continue;
        }
        if (pe->ping_best > 0 && (b->ping_best <= 0 || pe->ping_best < b->ping_best)) best = k;
    }
    return best;
}

static void mg_name_send(Peer *only) {
    NetMigrate m;
    uint8_t pl[NET_PAYLOAD], sb[96];
    int n;
    if (g_role != NET_ROLE_HOST || !g_mg_keyed || g_mg_peer < 0) return;
    memset(&m, 0, sizeof(m));
    m.kind = NET_MG_NAME;
    m.epoch = g_mg_epoch;
    m.slot = (uint8_t)g_peer[g_mg_peer].slot;
    memcpy(m.sid, g_sid, 8);
    memcpy(m.key, g_mg_key, 32);
    n = net_mg_signed(&m, sb);
    if (!n) return;
    netauth_sign(g_sess_sk, sb, (size_t)n, m.sig);
    n = net_write_migrate(pl, NET_PAYLOAD, &m);
    if (only) send_rel(only, NET_MIGRATE, pl, n);
    else broadcast_rel(NET_MIGRATE, pl, n, 0);
}

static void mg_state_ad(uint16_t epoch, uint32_t token, uint8_t ad[8]) {
    ad[0] = 'O', ad[1] = 'S';
    ad[2] = (uint8_t)(epoch >> 8), ad[3] = (uint8_t)epoch;
    ad[4] = (uint8_t)(token >> 24), ad[5] = (uint8_t)(token >> 16), ad[6] = (uint8_t)(token >> 8), ad[7] = (uint8_t)token;
}

/* The records sealed under the backup's channel key, one STATE. */
static void mg_seal_send(Peer *to, const uint8_t *plain, int n) {
    NetMigrate m;
    uint8_t pl[NET_PAYLOAD], ad[8];
    if (n <= 0 || n > NET_MG_SEALED) return;
    memset(&m, 0, sizeof(m));
    m.kind = NET_MG_STATE;
    m.epoch = g_mg_epoch;
    m.size = (uint16_t)n;
    plat_random(m.nonce, sizeof(m.nonce));
    mg_state_ad(m.epoch, to->token, ad);
    netauth_lock(to->chan, m.nonce, ad, sizeof(ad), plain, (size_t)n, m.mac, m.data);
    send_msg(to, NET_MIGRATE, pl, net_write_migrate(pl, NET_PAYLOAD, &m));
}

static void mg_put(Peer *to, uint8_t *buf, int *at, const NetMRec *r) {
    int w = net_write_mrec(buf + *at, NET_MG_SEALED - *at, r);
    if (!w) {
        mg_seal_send(to, buf, *at);
        *at = 0;
        w = net_write_mrec(buf, NET_MG_SEALED, r);
    }
    *at += w;
}

/* A client's channel key with the server of an epoch: a keyed BLAKE2b of its channel with the server before (the
   client and that server make it alike; the backup gets it in the client's PEER record, never the channel before). */
static void mg_chan_next(const uint8_t chan[NETAUTH_KEY], uint16_t epoch, uint8_t out[NETAUTH_KEY]) {
    uint8_t m[22];
    memcpy(m, "Open-rFactor mg chan", 20);
    m[20] = (uint8_t)(epoch >> 8);
    m[21] = (uint8_t)epoch;
    netauth_derive(chan, m, sizeof(m), out);
}

static void mg_peer_rec(const Peer *pe, NetMRec *r) {
    memset(r, 0, sizeof(*r));
    r->type = NET_MR_PEER;
    r->slot = (uint8_t)(pe->slot >= 0 && pe->slot < NET_SC_SLOT ? pe->slot : 255);
    r->token = pe->token;
    r->node = (uint8_t)pe->node;
    r->v6 = pe->addr.v6;
    memcpy(r->ip, pe->addr.ip, 16);
    r->port = pe->addr.port;
    str_copy(r->name, sizeof(r->name), pe->name);
    r->uid = pe->uid;
    r->hz = pe->hz;
    r->nation = pe->nation;
    r->platform = pe->platform;
    r->spectator = pe->spectator;
    r->admin = (uint8_t)(pe->admin >= 0 && pe->admin <= 2 ? pe->admin : 0);
    r->ride = (uint8_t)(pe->ride >= 0 && pe->ride < NET_SLOTS ? pe->ride : 255);
    memcpy(r->pkey, pe->pkey, 32);
    memcpy(r->secret, pe->secret, 16);
    mg_chan_next(pe->chan, g_mg_epoch, r->chan);
}

/* A car's scoring in a CAR record. */
static void mg_score_rec(const AiNetScore *sc, NetMRec *r) {
    r->laps = (uint16_t)(sc->laps < 0 ? 0 : sc->laps > 9999 ? 9999 : sc->laps);
    r->lap_open = (uint8_t)(sc->lap_open != 0);
    r->s1 = (uint8_t)(sc->s1 & 3);
    r->lap_start = sc->lap_open && sc->lap_start >= 0 && sc->lap_start <= 1.0e7f ? sc->lap_start : -1.0f;
    r->split[0] = sc->split[0] > 0 && sc->split[0] < 1.0e6f ? sc->split[0] : 0;
    r->split[1] = sc->split[1] > 0 && sc->split[1] < 1.0e6f ? sc->split[1] : 0;
    r->best = sc->best > 0 && sc->best < 1.0e6f ? sc->best : 0;
    r->last = sc->last > 0 && sc->last < 1.0e6f ? sc->last : 0;
}

/* A car this server's AI drives: its inner state (fuel, wear, damage, engine life), gear and scoring. */
static int mg_car_rec(int s, NetMRec *r) {
    PhysInner in;
    AiNetScore sc;
    int ai = g_slot[s].ai;
    memset(r, 0, sizeof(*r));
    if (ai < 0 || !ai_net_inner_get(ai, &in)) return 0;
    r->type = NET_MR_CAR;
    r->slot = (uint8_t)s;
    mg_inner_pack(&in, r->inner);
    r->gear = (int8_t)(ai_net_gear(ai) < -1 ? -1 : ai_net_gear(ai) > 40 ? 40 : ai_net_gear(ai));
    ai_net_score_get(ai, &sc);
    mg_score_rec(&sc, r);
    return 1;
}

/* The host's own car (his player's): its inner state, gear and scoring, for the hold of his car when he leaves. */
static int mg_own_car_rec(NetMRec *r) {
    PhysInner in;
    AiNetScore sc;
    int g = phys_gear();
    memset(r, 0, sizeof(*r));
    if (!race_active() || !phys_inner_get(&in)) return 0;
    r->type = NET_MR_CAR;
    r->slot = (uint8_t)g_host_own;
    mg_inner_pack(&in, r->inner);
    r->gear = (int8_t)(g < -1 ? -1 : g > 40 ? 40 : g);
    memset(&sc, 0, sizeof(sc));
    race_net_score_get(&sc);
    mg_score_rec(&sc, r);
    return 1;
}

/* The server's state for its backup: its options first, its passwords, its other clients, its field cars, the drivers
   who left. */
static void mg_send_state(Peer *to) {
    uint8_t buf[NET_MG_SEALED];
    NetMRec r;
    int at = 0, k;
    memset(&r, 0, sizeof(r));
    r.type = NET_MR_OPTS;
    r.count = (uint8_t)(OPTS < NET_MR_OPTS_MAX ? OPTS : NET_MR_OPTS_MAX);
    for (k = 0; k < r.count; k++) r.opt[k] = g_opt[k].v;
    mg_put(to, buf, &at, &r);
    memset(&r, 0, sizeof(r));
    r.type = NET_MR_SERVER;
    r.pw_on = (uint8_t)(g_pw_on != 0);
    memcpy(r.pw_salt, g_pw_salt, 16);
    memcpy(r.pw_key, g_pw_key, 32);
    str_copy(r.admin_pw, sizeof(r.admin_pw), g_admin_password);
    str_copy(r.super_pw, sizeof(r.super_pw), g_super_password);
    r.hold = (uint16_t)(g_hold_s <= 0 ? 0 : g_hold_s >= 3600 ? 3600 : (int)(g_hold_s + 0.5f));
    mg_put(to, buf, &at, &r);
    if (g_host_own >= 0 && g_slot[g_host_own].used) {
        /* the host's own car and his way back to it (his slot's secret, his player key) */
        const uint8_t *pk = netfind_player_key();
        if (mg_own_car_rec(&r)) mg_put(to, buf, &at, &r);
        memset(&r, 0, sizeof(r));
        r.type = NET_MR_SLOT;
        r.slot = (uint8_t)g_host_own;
        memcpy(r.secret, g_own_secret, 16);
        if (pk) memcpy(r.pkey, pk, 32);
        mg_put(to, buf, &at, &r);
    }
    for (k = 0; k < NET_SC_SLOT; k++) {
        /* the cars the AI holds for their drivers: their secrets and keys, the hold left */
        double left;
        if (!g_slot[k].used || !g_slot[k].held) continue;
        left = g_slot[k].held_until - now_s();
        memset(&r, 0, sizeof(r));
        r.type = NET_MR_SLOT;
        r.slot = (uint8_t)k;
        memcpy(r.secret, g_slot[k].secret, 16);
        memcpy(r.pkey, g_slot[k].pkey, 32);
        r.held = (float)(left < 1.0 ? 1.0 : left > 86400.0 ? 86400.0 : left);
        mg_put(to, buf, &at, &r);
    }
    for (k = 0; k < NET_PEERS; k++) {
        const Peer *pe = &g_peer[k];
        if (!pe->on || pe->closing || pe == to) continue;
        mg_peer_rec(pe, &r);
        mg_put(to, buf, &at, &r);
    }
    for (k = 0; k < NET_SC_SLOT; k++) {
        if (!g_slot[k].used || !g_slot[k].local || k == g_host_own) continue;
        if (mg_car_rec(k, &r)) mg_put(to, buf, &at, &r);
    }
    for (k = 0; k < g_akey_n; k++) {
        /* the administrators by a key: the same rights at the backup */
        memset(&r, 0, sizeof(r));
        r.type = NET_MR_ADMKEY;
        r.admin = g_akey[k].level;
        memcpy(r.pkey, g_akey[k].key, 32);
        str_copy(r.name, sizeof(r.name), g_akey[k].name);
        mg_put(to, buf, &at, &r);
    }
    for (k = 0; k < g_gone_n; k++) {
        memset(&r, 0, sizeof(r));
        r.type = NET_MR_GONE;
        str_copy(r.name, sizeof(r.name), g_gone[k].name);
        str_copy(r.veh, sizeof(r.veh), g_gone[k].veh);
        r.uid = g_gone[k].uid;
        memcpy(r.upgrade, g_gone[k].upgrade, 8);
        r.laps = (uint16_t)(g_gone[k].laps < 0 ? 0 : g_gone[k].laps > 9999 ? 9999 : g_gone[k].laps);
        if (r.name[0]) mg_put(to, buf, &at, &r);
    }
    netauth_wipe(&r, sizeof(r));
    if (at) mg_seal_send(to, buf, at);
    netauth_wipe(buf, sizeof(buf));
}

/* The host leaves on purpose: its last state and GO to the backup (three times: the program closes its socket next);
   0 when the server closes instead (no backup keyed, the choice off, "/close"). */
static int mg_handover(void) {
    NetMigrate m;
    uint8_t pl[NET_PAYLOAD];
    char line[160];
    Peer *to;
    int k, n;
    if (!mg_on() || g_close_all || !g_peer || g_mg_peer < 0 || !g_mg_keyed) return 0;
    to = &g_peer[g_mg_peer];
    if (!to->on || to->closing) return 0;
    mg_send_state(to);
    memset(&m, 0, sizeof(m));
    m.kind = NET_MG_GO;
    m.epoch = g_mg_epoch;
    n = net_write_migrate(pl, NET_PAYLOAD, &m);
    for (k = 0; k < 3; k++) send_msg(to, NET_MIGRATE, pl, n);
    /* his way back to his car, which the new server's AI holds (~MP Car Hold); a dedicated server has none */
    g_back.on = g_host_own >= 0;
    g_back.slot = g_host_own;
    memcpy(g_back.secret, g_own_secret, 16);
    snprintf(line, sizeof(line), port_tr("The server moves to %s."), to->name);
    show(line);
    say("net: migration: the host leaves, the server passed to %s (slot %d, epoch %u)", to->name, to->slot, (unsigned)g_mg_epoch);
    return 1;
}

static void mg_host_frame(double now) {
    NetMigrate m;
    uint8_t pl[NET_PAYLOAD];
    int others = 0, k;
    if (!mg_on() || !g_peer) return;
    for (k = 0; k < NET_PEERS; k++) others += g_peer[k].on && !g_peer[k].closing;
    /* a server just taken over: its announcement again to each client not heard from yet (its first seconds) */
    if (g_mg_took_t > 0 && now - g_mg_took_t < 5.0) {
        static double last;
        if (now - last >= 0.25) {
            last = now;
            for (k = 0; k < NET_PEERS; k++) {
                Peer *pe = &g_peer[k];
                if (!pe->on || pe->conn.pkts_in > 0) continue;
                mg_announce(pe);
            }
        }
    }
    if (g_mg_peer >= 0) {
        Peer *pe = &g_peer[g_mg_peer];
        int bad = !pe->on || pe->closing || pe->slot < 0;
        /* named 10 s ago and never keyed, or deaf to the other clients for 20 s: another one */
        if (!bad && !g_mg_keyed && now - g_mg_t > 10.0) bad = 2;
        if (!bad && g_mg_keyed && g_mg_reach + 1 < others) {
            if (g_mg_low_t <= 0) g_mg_low_t = now;
            else if (now - g_mg_low_t > 20.0) bad = 3;
        } else {
            g_mg_low_t = 0;
        }
        if (bad) {
            if (pe->on) pe->bk_bad_until = now + 120.0;
            say("net: migration: the backup %s is given up (%s)", pe->name,
                bad == 1 ? "gone" : bad == 2 ? "it never gave its key" : "it does not reach the other clients");
            g_mg_peer = -1;
            g_mg_keyed = 0;
        }
    }
    if (g_mg_peer < 0) {
        if (now - g_mg_pick_t < 2.0) return;
        g_mg_pick_t = now;
        k = mg_pick(now);
        if (k < 0) return;
        g_mg_peer = k;
        g_mg_epoch = (uint16_t)(g_mg_epoch >= 65535 ? 1 : g_mg_epoch + 1);
        g_mg_keyed = 0;
        g_mg_low_t = 0;
        g_mg_t = now;
        memset(&m, 0, sizeof(m));
        m.kind = NET_MG_BACKUP;
        m.epoch = g_mg_epoch;
        send_rel(&g_peer[k], NET_MIGRATE, pl, net_write_migrate(pl, NET_PAYLOAD, &m));
        /* (its address kept with the epoch: the only one a question of the two machines' return is answered from) */
        memmove(&g_named[1], &g_named[0], sizeof(g_named[0]) * (sizeof(g_named) / sizeof(g_named[0]) - 1));
        g_named[0].epoch = g_mg_epoch;
        g_named[0].addr = g_peer[k].addr;
        if (g_named_n < (int)(sizeof(g_named) / sizeof(g_named[0]))) g_named_n++;
        say("net: migration: %s (slot %d, %s, %.0f ms) asked to be the backup, epoch %u", g_peer[k].name, g_peer[k].slot,
            g_peer[k].platform == 1 ? "PC" : "other", (double)g_peer[k].ping_best * 1000.0, (unsigned)g_mg_epoch);
        return;
    }
    if (g_mg_keyed && now - g_mg_state_t >= 1.0) {
        g_mg_state_t = now;
        mg_send_state(&g_peer[g_mg_peer]);
    }
}

static void mg_host_in(Peer *pe, const uint8_t *p, int n) {
    NetMigrate m;
    if (!net_read_migrate(p, n, &m)) {
        refused(__func__);
        return;
    }
    if (m.kind == NET_MG_BKEY && g_mg_peer >= 0 && pe == &g_peer[g_mg_peer] && m.epoch == g_mg_epoch) {
        int fresh = !g_mg_keyed || memcmp(g_mg_key, m.key, 32) != 0;
        memcpy(g_mg_key, m.key, 32);
        g_mg_keyed = 1;
        if (fresh || m.reach != g_mg_reach) say("net: migration: the backup %s keyed for epoch %u, it reaches %d client(s)", pe->name, (unsigned)m.epoch, m.reach);
        g_mg_reach = m.reach;
        if (fresh) {
            mg_name_send(0);
            g_mg_state_t = 0;
        }
        return;
    }
    /* a client that follows this server (it took it over) */
    if (m.kind == NET_MG_HERE) return;
    refused(__func__);
}

/* ---- the clients' side ---- */

static void bs_store(const NetMRec *r, double now) {
    int k;
    for (k = 0; k < g_bs_n; k++) {
        const NetMRec *o = &g_bs[k].r;
        if (o->type != r->type) continue;
        if ((r->type == NET_MR_OPTS || r->type == NET_MR_SERVER) || (r->type == NET_MR_PEER && o->token == r->token) ||
            ((r->type == NET_MR_CAR || r->type == NET_MR_SLOT) && o->slot == r->slot) ||
            (r->type == NET_MR_ADMKEY && memcmp(o->pkey, r->pkey, 32) == 0) ||
            (r->type == NET_MR_GONE && o->uid == r->uid && strcmp(o->name, r->name) == 0 && strcasecmp(o->veh, r->veh) == 0))
            break;
    }
    if (k == g_bs_n) {
        if (g_bs_n >= BS_MAX) return;
        memset(&g_bs[k], 0, sizeof(g_bs[k]));
        g_bs_n++;
    }
    g_bs[k].r = *r;
    g_bs[k].t = now;
}

static void mg_state_in(const NetMigrate *m, double now) {
    uint8_t plain[NET_MG_SEALED], ad[8];
    NetMRec r;
    int at, nrec = 0, ok = 1;
    mg_state_ad(m->epoch, g_srv.token, ad);
    if (!g_chan_ok || !netauth_unlock(g_chan, m->nonce, ad, sizeof(ad), m->mac, m->data, m->size, plain)) {
        refused(__func__);
        return;
    }
    /* every record valid, or none taken */
    for (at = 0; ok && at < m->size;) {
        int next = net_read_mrec(plain, m->size, at, &r);
        if (next <= at) ok = 0;
        else at = next, nrec++;
    }
    if (!ok) {
        refused(__func__);
        netauth_wipe(plain, sizeof(plain));
        return;
    }
    if (!g_bs) {
        g_bs = xmalloc(sizeof(BsRec) * BS_MAX);
        memset(g_bs, 0, sizeof(BsRec) * BS_MAX);
    }
    for (at = 0; at < m->size;) {
        at = net_read_mrec(plain, m->size, at, &r);
        bs_store(&r, now);
    }
    g_mb_fed_t = now;
    netauth_wipe(plain, sizeof(plain));
    netauth_wipe(&r, sizeof(r));
}

/* From the server (its connection): be the backup, the backup named, its state, its GO. */
static void mg_client_in(const uint8_t *p, int n) {
    NetMigrate m;
    double now = now_s();
    if (!net_read_migrate(p, n, &m)) {
        refused(__func__);
        return;
    }
    switch (m.kind) {
    case NET_MG_BACKUP: {
        uint8_t seed[32];
        if (g_own_slot < 0 || !mg_on()) {
            refused(__func__);
            return;
        }
        if (g_mb_on && g_mb_epoch == m.epoch) return;
        plat_random(seed, sizeof(seed));
        netauth_sign_keypair(seed, g_mb_sk, g_mb_pk);
        netauth_wipe(seed, sizeof(seed));
        g_mb_on = 1;
        g_mb_epoch = m.epoch;
        g_mb_fed_t = now;
        g_mb_bkey_t = g_mb_ask_t = 0;
        g_mb_go = 0;
        g_mb_suspect = 0;
        g_bs_n = 0;
        say("net: migration: this machine is the server's backup, epoch %u", (unsigned)m.epoch);
        return;
    }
    case NET_MG_NAME: {
        uint8_t sb[96];
        int sn = net_mg_signed(&m, sb), k, any = 0;
        for (k = 0; k < 32; k++) any |= g_sess_c_pk[k];
        if (!any || !sn || memcmp(m.sid, g_si.sid, 8) != 0 || !netauth_check(g_sess_c_pk, sb, (size_t)sn, m.sig)) {
            say("net: migration: a backup's name not signed by the session's key: refused");
            refused(__func__);
            return;
        }
        g_mc_named = 1;
        g_mc_epoch = m.epoch;
        g_mc_slot = m.slot;
        memcpy(g_mc_key, m.key, 32);
        if (g_mb_on && (m.epoch != g_mb_epoch || m.slot != g_own_slot || memcmp(m.key, g_mb_pk, 32) != 0)) g_mb_on = 0;
        say("net: migration: the server's backup is %s (slot %d), epoch %u%s", slot_name(m.slot), m.slot, (unsigned)m.epoch, g_mb_on ? " (this machine)" : "");
        return;
    }
    case NET_MG_STATE:
        if (g_mb_on && m.epoch == g_mb_epoch) mg_state_in(&m, now);
        return;
    case NET_MG_GO:
        if (g_mb_on && m.epoch == g_mb_epoch && g_mb_go <= 0) {
            g_mb_go = now;
            say("net: migration: the host leaves and passes the server to this machine");
        }
        return;
    default: refused(__func__); return;
    }
}

/* The server left on purpose (BYE 6): its backup takes it over; 1 waited for (the announcement follows). */
static int mg_server_moves(void) {
    char line[160];
    if (!mg_on() || !g_mc_named) return 0;
    if (g_srv_gone_t <= 0) {
        g_srv_gone_t = now_s();
        snprintf(line, sizeof(line), port_tr("The server moves to %s."), slot_name(g_mc_slot));
        show(line);
        say("net: migration: the host leaves; this machine waits for the backup (slot %d)", g_mc_slot);
    }
    return 1;
}

/* How long the server has been silent here, ms (65535: it left). */
static unsigned mg_silent_ms(double now) {
    double s = g_srv_gone_t > 0 ? 1.0e9 : (now - g_srv.conn.last_recv) * 1000.0;
    return s >= 65535.0 ? 65535u : s < 0 ? 0u : (unsigned)s;
}

static void mg_take_over(double now, const char *why);
static void mg_ret_arm(double now);

/* From another address than the server's: the backup's question, a client's answer, the new server's announcement.
   1 taken. */
static int mg_stranger(const PlatAddr *from, const uint8_t *d, int n) {
    NetHeader h;
    NetMigrate m;
    double now = now_s();
    int off = net_header_read(d, n, &h), k;
    if (off < 0 || h.type != NET_MIGRATE || h.flags || !net_read_migrate(d + off, h.len, &m)) return 0;
    if (m.kind == NET_MG_ASK) {
        NetMigrate t;
        if (h.token != g_srv.token || !g_mc_named || m.epoch != g_mc_epoch) return 0;
        memset(&t, 0, sizeof(t));
        t.kind = NET_MG_TELL;
        t.epoch = m.epoch;
        t.silent_ms = (uint16_t)mg_silent_ms(now);
        send_tok(from, g_srv.token, &t);
        return 1;
    }
    if (m.kind == NET_MG_TELL) {
        if (!g_mb_on || m.epoch != g_mb_epoch || !g_bs) return 0;
        for (k = 0; k < g_bs_n; k++) {
            BsRec *b = &g_bs[k];
            if (b->r.type != NET_MR_PEER || b->r.token != h.token) continue;
            b->heard = now;
            if (g_mb_suspect) {
                b->told = now;
                b->dead = m.silent_ms >= 500;
            }
            return 1;
        }
        return 0;
    }
    if (m.kind == NET_MG_ANNOUNCE) {
        uint8_t sb[96];
        char line[160], a[64];
        int sn = net_mg_signed(&m, sb);
        double silent = now - g_srv.conn.last_recv;
        if (h.token != g_srv.token || !g_mc_named || m.epoch != g_mc_epoch || m.slot != g_mc_slot || memcmp(m.sid, g_si.sid, 8) != 0) return 0;
        if (!sn || !netauth_check(g_mc_key, sb, (size_t)sn, m.sig)) {
            say("net: migration: an announcement not signed by the backup's key: refused");
            refused(__func__);
            return 1;
        }
        /* a client that still hears its server keeps it (the backup alone lost it) */
        if (g_srv_gone_t <= 0 && silent < 0.5) {
            say("net: migration: %s announces itself, but the server is heard here (%.0f ms ago): kept", slot_name(m.slot), silent * 1000.0);
            return 1;
        }
        addr_text(from, a, sizeof(a));
        say("net: migration: the server is %s at %s now, epoch %u; the old one silent here for %.0f ms%s", slot_name(m.slot), a, (unsigned)m.epoch,
            silent * 1000.0, g_srv_gone_t > 0 ? " (it left on purpose)" : "");
        g_srv.addr = *from;
        netrel_init(&g_srv.conn, now);
        g_srv.conn.last_recv = now;
        memcpy(g_sess_c_pk, g_mc_key, 32);
        /* the channel with the new server: the one before, derived for the epoch (the old server gave the backup the same) */
        if (g_chan_ok) mg_chan_next(g_chan, m.epoch, g_chan);
        g_mc_named = 0;
        g_srv_gone_t = 0;
        g_mb_on = 0;
        snprintf(line, sizeof(line), port_tr("%s takes the server over: the session goes on."), slot_name(m.slot));
        show(line);
        {
            NetMigrate here;
            uint8_t pl[NET_PAYLOAD];
            memset(&here, 0, sizeof(here));
            here.kind = NET_MG_HERE;
            here.epoch = m.epoch;
            send_msg(&g_srv, NET_MIGRATE, pl, net_write_migrate(pl, NET_PAYLOAD, &here));
        }
        return 1;
    }
    return 0;
}

/* The backup's frame: its key and reach to the server, its questions to the clients, the take-over when the server is
   gone. 1 when it took the server over (the frame ends). */
static int mg_backup_frame(double now) {
    NetMigrate m;
    uint8_t pl[NET_PAYLOAD];
    double silent;
    int k, reach = 0, dead = 0, alive = 0, asking;
    if (!g_mb_on || !mg_on()) return 0;
    if (!race_active()) return 0;
    silent = now - g_srv.conn.last_recv;
    if (silent < 1.0 && g_srv_gone_t <= 0 && now - g_mb_fed_t > 8.0) {
        /* the server heard but its state no longer sent here: it gave this backup up (another named, or none fit) */
        say("net: migration: this machine is no longer the server's backup (no state from it for %.0f s)", now - g_mb_fed_t);
        g_mb_on = g_mb_suspect = 0;
        return 0;
    }
    for (k = 0; g_bs && k < g_bs_n; k++) {
        const BsRec *b = &g_bs[k];
        if (b->r.type != NET_MR_PEER || now - b->t > MG_STALE) continue;
        if (now - b->heard < 6.0) reach++;
        if (g_mb_suspect && b->told >= g_mb_suspect_t) {
            if (b->dead) dead++;
            else alive++;
        }
    }
    if (now - g_mb_bkey_t >= 2.0 && silent < MG_SILENCE && g_srv_gone_t <= 0) {
        g_mb_bkey_t = now;
        memset(&m, 0, sizeof(m));
        m.kind = NET_MG_BKEY;
        m.epoch = g_mb_epoch;
        memcpy(m.key, g_mb_pk, 32);
        m.reach = (uint8_t)(reach > 104 ? 104 : reach);
        send_msg(&g_srv, NET_MIGRATE, pl, net_write_migrate(pl, NET_PAYLOAD, &m));
    }
    asking = silent >= MG_SILENCE || g_srv_gone_t > 0;
    if (asking && !g_mb_suspect) {
        g_mb_suspect = 1;
        g_mb_suspect_t = now;
        g_mb_ask_t = 0;
        g_mb_reach0 = reach;
        say("net: migration: the server silent for %.0f ms%s: the clients asked", silent * 1000.0, g_srv_gone_t > 0 ? " (it left)" : "");
    } else if (!asking && g_mb_suspect) {
        g_mb_suspect = 0;
        say("net: migration: the server heard again after %.0f ms", (now - g_mb_suspect_t + MG_SILENCE) * 1000.0);
    }
    if (now - g_mb_ask_t >= (g_mb_suspect ? 0.2 : 2.0) && g_bs) {
        g_mb_ask_t = now;
        memset(&m, 0, sizeof(m));
        m.kind = NET_MG_ASK;
        m.epoch = g_mb_epoch;
        for (k = 0; k < g_bs_n; k++) {
            const BsRec *b = &g_bs[k];
            PlatAddr a;
            if (b->r.type != NET_MR_PEER || now - b->t > MG_STALE) continue;
            memset(&a, 0, sizeof(a));
            a.v6 = b->r.v6;
            memcpy(a.ip, b->r.ip, 16);
            a.port = b->r.port;
            send_tok(&a, b->r.token, &m);
        }
    }
    if (g_mb_go > 0) {
        mg_take_over(now, "the host passed it");
        return 1;
    }
    /* (no answer at all: the server is taken over only when no client could be asked before, as when this machine is its
       only client; a backup whose own line is cut, the others heard until then, waits for its line or its timeout) */
    if (g_mb_suspect && ((dead > 0 && dead >= alive) || g_srv_gone_t > 0 || (alive == 0 && dead == 0 && g_mb_reach0 == 0 && silent >= MG_SURE))) {
        char why[96];
        int lone = !(dead > 0 && dead >= alive) && g_srv_gone_t <= 0;
        snprintf(why, sizeof(why), "%d client(s) do not hear it, %d do", dead, alive);
        if (lone) mg_ret_arm(now);
        mg_take_over(now, why);
        return 1;
    }
    return 0;
}

/* The new server's announcement to one client, signed with its key of the epoch (the NAME the session key signed). */
static void mg_announce(Peer *pe) {
    NetMigrate m;
    uint8_t sb[96];
    int sn;
    memset(&m, 0, sizeof(m));
    m.kind = NET_MG_ANNOUNCE;
    m.epoch = g_mg_epoch;
    m.slot = (uint8_t)g_host_own;
    memcpy(m.sid, g_sid, 8);
    m.clock = race_active() ? race_clock() : -1.0;
    if (m.clock < -1.0) m.clock = -1.0;
    sn = net_mg_signed(&m, sb);
    if (!sn) return;
    netauth_sign(g_sess_sk, sb, (size_t)sn, m.sig);
    send_tok(&pe->addr, pe->token, &m);
}

/* What a client that joins receives, again for every client of a server taken over. */
static void mg_resync(Peer *pe, double now) {
    NetVehicle vh;
    uint8_t pl[NET_PAYLOAD];
    int k;
    for (k = 0; k < NET_SLOTS; k++) {
        vehicle_of(k, &vh);
        if (!g_slot[k].used && k != NET_SC_SLOT) continue;
        send_rel(pe, NET_VEHICLE, pl, net_write_vehicle(pl, NET_PAYLOAD, &vh));
    }
    send_session_ev(pe);
    host_control(now, pe);
    host_grid(pe);
    host_standings(now, pe);
    host_weather(pe);
}

/* The backup takes the server over: the server's state as its records gave it (its options, passwords, clients, the
   drivers who left), its field cars driven here from where they are shown (their inner state as the server sent it),
   the session going on with its numbers; then the announcement to every client and the DHT. */
static void mg_take_over(double now, const char *why) {
    char line[160];
    int k, s, n = 0, qport = (int)net_option("Query Port Start", 34297), cars = 0, gone_host = -1, hold_msg = 0;
    say("net: migration: this machine takes the server over (%s; the server silent for %.0f ms), epoch %u", why,
        (now - g_srv.conn.last_recv) * 1000.0, (unsigned)g_mb_epoch);
    g_peer = xmalloc(sizeof(Peer) * NET_PEERS);
    memset(g_peer, 0, sizeof(Peer) * NET_PEERS);
    g_next_node = 1;
    g_gone_n = 0;
    g_akey_n = g_akey_file = 0;
    for (k = 0; g_bs && k < g_bs_n; k++) {
        const NetMRec *r = &g_bs[k].r;
        if (mg_stale(&g_bs[k])) continue;
        if (r->type == NET_MR_OPTS && r->count == (OPTS < NET_MR_OPTS_MAX ? OPTS : NET_MR_OPTS_MAX)) {
            int i;
            for (i = 0; i < r->count; i++) g_opt[i].v = fminf(g_opt[i].hi, fmaxf(g_opt[i].lo, r->opt[i]));
        } else if (r->type == NET_MR_SERVER) {
            g_pw_on = r->pw_on;
            memcpy(g_pw_salt, r->pw_salt, 16);
            memcpy(g_pw_key, r->pw_key, 32);
            str_copy(g_admin_password, sizeof(g_admin_password), r->admin_pw);
            str_copy(g_super_password, sizeof(g_super_password), r->super_pw);
            g_hold_s = r->hold;
        } else if (r->type == NET_MR_GONE && g_gone_n < GONE_MAX) {
            str_copy(g_gone[g_gone_n].name, sizeof(g_gone[0].name), r->name);
            str_copy(g_gone[g_gone_n].veh, sizeof(g_gone[0].veh), r->veh);
            g_gone[g_gone_n].uid = r->uid;
            memcpy(g_gone[g_gone_n].upgrade, r->upgrade, 8);
            g_gone[g_gone_n].laps = r->laps;
            g_gone_n++;
        } else if (r->type == NET_MR_ADMKEY && g_akey_n < AKEY_MAX) {
            /* the server's administrators by a key: the same rights here, for the session */
            memset(&g_akey[g_akey_n], 0, sizeof(g_akey[0]));
            g_akey[g_akey_n].level = r->admin;
            memcpy(g_akey[g_akey_n].key, r->pkey, 32);
            str_copy(g_akey[g_akey_n].name, sizeof(g_akey[0].name), r->name);
            g_akey_n++;
        } else if (r->type == NET_MR_PEER && r->token != g_srv.token && n < NET_PEERS) {
            Peer *pe = &g_peer[n++];
            pe->on = 1;
            pe->token = r->token;
            pe->addr.v6 = r->v6;
            memcpy(pe->addr.ip, r->ip, 16);
            pe->addr.port = r->port;
            netrel_init(&pe->conn, now);
            pe->conn.last_recv = now;
            pe->node = r->node;
            str_copy(pe->name, sizeof(pe->name), r->name);
            pe->nation = r->nation;
            pe->platform = r->platform;
            pe->spectator = r->spectator;
            pe->uid = r->uid;
            pe->hz = r->hz;
            pe->slot = r->slot == 255 ? -1 : r->slot;
            pe->admin = r->admin;
            pe->ride = r->ride == 255 ? -1 : r->ride;
            pe->ready = 1;
            pe->joined = pe->last_car = pe->relay_t = pe->ask_t = now;
            pe->fixed_serial = -2;
            memcpy(pe->pkey, r->pkey, 32);
            memcpy(pe->secret, r->secret, 16);
            memcpy(pe->chan, r->chan, 32);
            if (pe->node >= g_next_node) g_next_node = pe->node + 1;
        }
    }
    if (g_next_node > 104) g_next_node = 1;
    g_role = NET_ROLE_HOST;
    g_host_own = g_own_slot;
    /* this machine's own way back to its car is its join's secret (its record at the old server's other clients) */
    if (g_back.on && g_back.slot == g_host_own) memcpy(g_own_secret, g_back.secret, 16);
    else plat_random(g_own_secret, sizeof(g_own_secret));
    memcpy(g_sid, g_si.sid, 8);
    plat_random(g_secret, sizeof(g_secret));
    plat_random(g_kx_key, sizeof(g_kx_key));
    memset(g_pwfail, 0, sizeof(g_pwfail));
    memcpy(g_sess_sk, g_mb_sk, 64);
    memcpy(g_sess_pk, g_mb_pk, 32);
    g_mg_epoch = g_mb_epoch;
    g_mg_peer = -1;
    g_mg_keyed = 0;
    g_mg_pick_t = now;
    g_mg_took_t = now;
    g_mb_on = g_mb_suspect = 0;
    g_mc_named = 0;
    g_srv_gone_t = 0;
    /* the cars: this machine's own as the server's; the old server's field cars driven here from where they are shown;
       the old host's own car out as the game's leaving drops it (spec_multijoueur 8.8: its laps kept for his return) */
    for (s = 0; s < NET_SC_SLOT; s++) {
        Slot *sl = &g_slot[s];
        if (!sl->used) continue;
        if (s == g_host_own) {
            sl->local = 1;
            sl->role |= NET_VR_HOST;
        } else if ((sl->role & NET_VR_HOST) && mg_hold_take(s, now)) {
            /* the old host's car held for his return (~MP Car Hold), driven here from where it is shown */
            gone_host = s;
            cars++;
            hold_msg = 1;
        } else if (sl->role & NET_VR_HOST) {
            int laps = 0, kk = g_gone_n < GONE_MAX ? g_gone_n++ : GONE_MAX - 1;
            float best = 0;
            gone_host = s;
            if (sl->ai >= 0) ai_timing(sl->ai, &laps, &best, 0, 0);
            str_copy(g_gone[kk].name, sizeof(g_gone[kk].name), sl->name);
            str_copy(g_gone[kk].veh, sizeof(g_gone[kk].veh), sl->veh);
            g_gone[kk].uid = sl->uid;
            memcpy(g_gone[kk].upgrade, sl->upgrade, 8);
            g_gone[kk].laps = laps;
            if (sl->ai >= 0) race_boot(sl->ai);
            slot_clear(s);
        } else if (sl->role & NET_VR_AI) {
            PhysInner in, *pin = 0;
            for (k = 0; g_bs && k < g_bs_n; k++) {
                if (g_bs[k].r.type == NET_MR_CAR && g_bs[k].r.slot == s && !mg_stale(&g_bs[k]) && mg_inner_unpack(g_bs[k].r.inner, &in)) pin = &in;
            }
            if (sl->ai >= 0 && ai_take_remote(sl->ai, pin)) cars++;
            sl->local = 1;
            /* a car the old server held for its driver: held here as long as it had left */
            for (k = 0; g_bs && k < g_bs_n; k++) {
                const NetMRec *r = &g_bs[k].r;
                if (r->type != NET_MR_SLOT || r->slot != s || r->held <= 0 || mg_stale(&g_bs[k]) || !hold_session()) continue;
                memcpy(sl->secret, r->secret, 16);
                memcpy(sl->pkey, r->pkey, 32);
                sl->held = 1;
                sl->held_until = now + r->held;
                if (sl->ai >= 0) {
                    float best = 0;
                    ai_timing(sl->ai, &sl->ctl_laps, &best, 0, 0);
                }
                sl->ctl_cur = 1;
            }
        } else {
            Peer *pe = 0;
            sl->local = 0;
            for (k = 0; k < NET_PEERS && !pe; k++) {
                if (g_peer[k].on && g_peer[k].slot == s) pe = &g_peer[k];
            }
            if (pe) {
                memcpy(sl->secret, pe->secret, 16);
                memcpy(sl->pkey, pe->pkey, 32);
            }
        }
    }
    race_net_mode(1);
    results_network(g_si.name, g_motd);
    g_host_serial = (int)(race_session_serial(0) & 0xFFFFu);
    g_wx_serial = g_host_serial;
    g_ctl_ok = 0;
    g_grid_sent.count = g_stand_sent.count = 0;
    {
        /* its session's port is its client socket's: the list's rows and the joins go there */
        PlatAddr me;
        if (g_sock >= 0 && plat_udp_local(g_sock, &me) == 0 && me.port) g_game_port = me.port;
    }
    for (k = 0; k < 10 && g_qsock < 0; k++) {
        g_qsock = open_sock(qport + k, 0);
        if (g_qsock >= 0) qport += k;
    }
    netdl_host_open(apps_root(), net_downloads_served(), dl_send, dl_room, dl_raw, dl_log);
    host_slots();
    build_si();
    g_si.session = (uint8_t)race_session_kind();
    dl_items_update();
    for (k = 0; k < NET_PEERS; k++) {
        if (!g_peer[k].on) continue;
        mg_announce(&g_peer[k]);
        mg_resync(&g_peer[k], now);
    }
    if (gone_host >= 0) send_vehicle_all(gone_host, 0);
    if (hold_msg) {
        snprintf(line, sizeof(line), port_tr("%s left: the AI holds his car for %d s."), g_slot[gone_host].name, (int)(g_hold_s + 0.5f));
        system_message(line);
    }
    if (g_qsock >= 0 && port_on(PORT_INTERNET_LIST)) {
        /* as a server's opening: announced, then the router asked for its two ports (or the hosting test alone) */
        internet_start();
        netfind_announce(1, qport, 1, 0, now);
        g_gate_asked = g_gate_done = 0;
        if (port_on(PORT_ROUTER_PORT) && g_game_port) {
            unsigned short ports[2] = {g_game_port, (unsigned short)qport};
            netgate_open(ports, g_test_gateway, v6_on(), g_test_gateway6, gate_log, now);
            g_gate_asked = 1;
        } else {
            reach_start(0);
        }
    }
    if (g_bs) netauth_wipe(g_bs, sizeof(BsRec) * BS_MAX);
    g_bs_n = 0;
    snprintf(line, sizeof(line), port_tr("%s takes the server over: the session goes on."), slot_name(g_host_own));
    system_message(line);
    say("net: migration: the server is this machine's now: %d client(s), %d field car(s) driven here, session %d at %.3f s", n, cars,
        race_session_kind(), race_active() ? race_clock() : -1.0);
}

/* ---- step 5's rest: the two machines' return (docs/MULTIPLAYER.md, "Step 5: the two machines' return") ----

   Two machines, a host and its only client (its backup): the client's own line cut for more than MG_SURE, it cannot
   tell that from the server gone and takes the server over while the host still runs; each then holds the other's car.
   The rule: the first server goes on. The server a lone backup took over asks the first server's address each 2 s for
   10 minutes whether the session is still open there (PROBE); the first server, still its host, answers with the
   question's nonce signed by its session key (HOME); this one then closes its server, its own clients told to follow
   (BYE 8: a driver who joined it meanwhile goes to the first server too), and joins the first one again with its
   car's secret (the first server's AI holds the car meanwhile, ~MP Car Hold). */

/* A lone backup about to take the server over: the first server's address, session and key kept for the questions. */
static void mg_ret_arm(double now) {
    memset(&g_ret, 0, sizeof(g_ret));
    if (!g_srv.token) return;
    g_ret.on = 1;
    g_ret.addr = g_srv.addr;
    g_ret.token = g_srv.token;
    memcpy(g_ret.sid, g_si.sid, 8);
    memcpy(g_ret.pk, g_sess_c_pk, 32);
    g_ret.epoch = g_mb_epoch;
    g_ret.next = now + 2.0;
    g_ret.until = now + 600.0;
}

/* The server a lone backup took over: its question to the first server, each 2 s. */
static void mg_ret_frame(double now) {
    NetMigrate m;
    char a[64];
    if (!g_ret.on || g_role != NET_ROLE_HOST || now < g_ret.next) return;
    addr_text(&g_ret.addr, a, sizeof(a));
    if (now > g_ret.until) {
        g_ret.on = 0;
        say("net: migration: the first server at %s did not answer in 10 minutes: this server goes on", a);
        return;
    }
    g_ret.next = now + 2.0;
    memset(&m, 0, sizeof(m));
    m.kind = NET_MG_PROBE;
    m.epoch = g_ret.epoch;
    memcpy(m.sid, g_ret.sid, 8);
    plat_random(g_ret.nonce, sizeof(g_ret.nonce));
    memcpy(m.nonce, g_ret.nonce, 24);
    send_tok(&g_ret.addr, g_ret.token, &m);
    if (!g_ret.said++) say("net: migration: taken over alone (two machines): the first server at %s asked each 2 s whether the session is open there", a);
}

/* The first server: a server one of its backups took over alone asks whether the session is still open here. It is: the
   nonce signed with the session's key, to the address of a backup it named for that epoch only, twice a second at most
   (the answer is no bigger than the question). */
static void mg_probe_in(const PlatAddr *from, uint32_t token, const NetMigrate *m) {
    NetMigrate h;
    uint8_t sb[96];
    char a[64];
    double now = now_s();
    int sn, k, named = 0;
    if (g_role != NET_ROLE_HOST || !mg_on() || memcmp(m->sid, g_sid, 8) != 0) return;
    for (k = 0; k < g_named_n; k++) {
        if (g_named[k].epoch == m->epoch && g_named[k].addr.v6 == from->v6 && memcmp(g_named[k].addr.ip, from->ip, 16) == 0) named = 1;
    }
    if (!named || now - g_home_t < 0.5) return;
    g_home_t = now;
    memset(&h, 0, sizeof(h));
    h.kind = NET_MG_HOME;
    h.epoch = m->epoch;
    memcpy(h.sid, g_sid, 8);
    memcpy(h.nonce, m->nonce, 24);
    sn = net_mg_signed(&h, sb);
    if (!sn) return;
    netauth_sign(g_sess_sk, sb, (size_t)sn, h.sig);
    send_tok(from, token, &h);
    addr_text(from, a, sizeof(a));
    say("net: migration: %s took this server over alone (epoch %u) and asks whether the session is open here: it is (the first server goes on)", a,
        (unsigned)m->epoch);
}

/* The server a lone backup took over: the first server's answer, its session key's signature on this machine's last
   nonce. This server closes (BYE 8) and the session is left for the main menu, which joins the first server again
   (main.c, net_rejoin_take), proved by the car's secret (and the first server's password key, when it has one). */
static void mg_home_in(const PlatAddr *from, const NetMigrate *m) {
    uint8_t sb[96];
    char a[64];
    int sn;
    if (!g_ret.on || g_role != NET_ROLE_HOST || !addr_eq(from, &g_ret.addr) || m->epoch != g_ret.epoch ||
        memcmp(m->sid, g_ret.sid, 8) != 0 || memcmp(m->nonce, g_ret.nonce, 24) != 0)
        return;
    sn = net_mg_signed(m, sb);
    if (!sn || !netauth_check(g_ret.pk, sb, (size_t)sn, m->sig)) {
        say("net: migration: an answer of the first server not signed by its session key: refused");
        refused(__func__);
        return;
    }
    addr_text(from, a, sizeof(a));
    say("net: migration: the first server at %s answers: the session is open there; this server closes and this machine joins it again", a);
    g_ret.on = 0;
    if (g_pw_on) {
        g_ret_pw.on = 1;
        g_ret_pw.until = now_s() + 150.0;
        memcpy(g_ret_pw.salt, g_pw_salt, NETAUTH_SALT);
        memcpy(g_ret_pw.key, g_pw_key, NETAUTH_KEY);
    }
    g_ret_bye = 1;
    g_ret_to = *from;
    rejoin_to(from);
    show(port_tr("The first server is back: this machine joins it again."));
    g_lost_t = now_s() - 5.0;
}

/* PROBE and HOME reach a server from addresses that are no connection's: 1 taken. */
static int mg_probe_home(const PlatAddr *from, const NetHeader *h, const uint8_t *p) {
    NetMigrate m;
    if (h->type != NET_MIGRATE || h->flags || !net_read_migrate(p, h->len, &m)) return 0;
    if (m.kind == NET_MG_PROBE) mg_probe_in(from, h->token, &m);
    else if (m.kind == NET_MG_HOME) mg_home_in(from, &m);
    else return 0;
    return 1;
}

/* The old host's car on the machine that took the server over: held for him (its inner state from the server's last
   STATE, his secret and key from its SLOT record); 0 not held (the hold off, his car not on the track here). */
static int mg_hold_take(int s, double now) {
    PhysInner in, *pin = 0;
    Slot *sl = &g_slot[s];
    int k;
    for (k = 0; g_bs && k < g_bs_n; k++) {
        const NetMRec *r = &g_bs[k].r;
        if (r->slot != s || mg_stale(&g_bs[k])) continue;
        if (r->type == NET_MR_CAR && mg_inner_unpack(r->inner, &in)) pin = &in;
        if (r->type == NET_MR_SLOT) {
            memcpy(sl->secret, r->secret, 16);
            memcpy(sl->pkey, r->pkey, 32);
        }
    }
    if (!car_hold(s, pin)) return 0;
    sl->role &= ~NET_VR_HOST;
    say("net: migration: the old host %s's car (slot %d) held by the AI for %.0f s", sl->name, s, (double)g_hold_s);
    return 1;
}

/* ---- step 5: the driver who comes back (port choice ~MP Car Hold; docs/MULTIPLAYER.md, "Step 5"; manual "Multiplayer:
   the server that moves and the driver who comes back") ----

   The game's server unloads a departed driver's car at once (spec_multijoueur 8.8: sub_52A480 keeps his name, Unique
   ID, VEH, upgrade code and laps, and the same four at a later join outside a race get his laps back, sub_530820; in a
   race "Not Ready In Time For Race"). The port's, in a race only (the author's rule of 3 December 2026: in practice,
   qualifying, the warm-up and a test day the lost connection is closed and the car goes as the game's): for ~MP Car Hold
   seconds (the host's /carhold) the server's AI drives the car of a driver who left or whose line went silent, from
   where it is shown. His machine kept the 128-bit secret
   the server sealed to it at his join under the join's channel key; his next join proves it (a keyed BLAKE2b of that
   join's cookie, nonce, key and the slot: nothing to replay) or proves his player key (Ed25519, the one he proved at his
   first join), never his name alone. The server then hands him the car as a hot swap hands it to a co-driver (its
   state and its laps, sub_52D580's way), and the laps of each are marked in the results (ControlAndAids: AIControl,
   MixedControl for the laps of the changes). The hold over, the car goes as the game's. */

static int zero_bytes(const uint8_t *p, int n) {
    int k, any = 0;
    for (k = 0; k < n; k++) any |= p[k];
    return !any;
}

static void back_proof(const uint8_t secret[16], const NetJoin *j, uint8_t out[32]) {
    uint8_t key[NETAUTH_KEY], m[128];
    int n = net_join_signed(j, 1, m);
    memcpy(key, secret, 16);
    memcpy(key + 16, "Open-rFactor bk1", 16);
    netauth_derive(key, m, (size_t)(n > 0 ? n : 0), out);
    netauth_wipe(key, sizeof(key));
}

/* The held car a join comes back for: the slot it names with its secret's proof, or the one held for its player key
   (proved by this join, and proved at the driver's own join); -1 none (a wrong proof: the join goes on as any other). */
static int back_slot(const NetJoin *j) {
    int s;
    if (g_role != NET_ROLE_HOST) return -1;
    if (j->rslot < NET_SC_SLOT) {
        Slot *sl = &g_slot[j->rslot];
        uint8_t want[32];
        int dropped = 0;
        if (sl->used && !sl->held && !zero_bytes(sl->secret, 16) && peer_by_slot(j->rslot)) {
            /* he joins again before this server saw his old connection end (his line cut, his program started again):
               the old connection goes at once, his car held (in a race) or gone as the game's (his laps kept for his
               join); his place is the secret's, never the old connection's (until 3 December 2026: only after 3 s
               of its silence) */
            Peer *old = peer_by_slot(j->rslot);
            back_proof(sl->secret, j, want);
            if (netauth_equal(want, j->rproof)) {
                drop_peer(old, "its driver back on a new connection", 1);
                dropped = 1;
            }
        }
        if (sl->used && sl->held && !zero_bytes(sl->secret, 16)) {
            back_proof(sl->secret, j, want);
            if (netauth_equal(want, j->rproof)) {
                netauth_wipe(want, sizeof(want));
                say("net: %s comes back for the car of slot %d (its secret proved)", j->name, j->rslot);
                return j->rslot;
            }
        }
        netauth_wipe(want, sizeof(want));
        if (dropped)
            say("net: %s back on a new connection: his car gone as the game's (not a race), his laps kept for this join", j->name);
        else
            say("net: %s claims the car of slot %d: refused (%s)", j->name, j->rslot, sl->used && sl->held ? "not its secret" : "no car held there");
    }
    if (mg_key_proved(j)) {
        for (s = 0; s < NET_SC_SLOT; s++) {
            /* (the same with his player key proved: his old connection goes at once) */
            if (g_slot[s].used && !g_slot[s].held && !zero_bytes(g_slot[s].pkey, 32) && memcmp(g_slot[s].pkey, j->key, 32) == 0 && peer_by_slot(s))
                drop_peer(peer_by_slot(s), "its driver back on a new connection (his player key)", 1);
            if (g_slot[s].used && g_slot[s].held && !zero_bytes(g_slot[s].pkey, 32) && memcmp(g_slot[s].pkey, j->key, 32) == 0) {
                say("net: %s comes back for the car of slot %d (his player key proved)", j->name, s);
                return s;
            }
        }
    }
    return -1;
}

/* A car is held for its departed driver only in a race (session type 7): in the other sessions the game's rule at once
   (spec_multijoueur 8.8, sub_52A480: the car unloaded, its laps kept for a join with the same name, Unique ID, VEH and
   upgrade code, sub_530820). The author's rule of 3 December 2026 (the AI had taken a car over in practice). */
static int hold_session(void) {
    return race_active() && race_session_kind() == 7;
}

/* The server's AI takes a departed driver's car from where this machine shows it (its inner state when known: the old
   host's from his server's last state); 1 held, 0 the game's rule (outside a race, the hold off). */
static int car_hold(int s, const PhysInner *in) {
    Slot *sl = &g_slot[s];
    int laps = 0;
    float best = 0;
    if (g_hold_s <= 0 || !hold_session() || sl->ai < 0 || !ai_present(sl->ai) || !ai_remote(sl->ai)) return 0;
    if (!ai_take_remote(sl->ai, in)) return 0;
    ai_timing(sl->ai, &laps, &best, 0, 0);
    if (!sl->ctl_cur) {
        /* the laps so far its driver's, the lap under way both's */
        results_lap_control_fill(ai_slot(sl->ai), 2u);
        sl->ctl_laps = laps;
    }
    sl->ctl_cur |= 1u;
    sl->held = 1;
    sl->held_until = now_s() + g_hold_s;
    sl->local = 1;
    sl->has = 0;
    sl->role |= NET_VR_AI;
    return 1;
}

/* The driver back is ready (his track loaded): every car as a spectator gets them, then his car's time to him (a hot
   swap's SWAPAT: "You Gain Control In:" on his machine, his car loaded there); 0 when his car is no longer held. */
static int back_ready(Peer *pe) {
    int s = pe->back - 1, k;
    NetVerify v;
    NetVehicle vh;
    NetEvent e;
    NetSwap w;
    uint8_t pl[NET_PAYLOAD];
    if (s < 0 || s >= NET_SC_SLOT || !g_slot[s].used || !g_slot[s].held || !race_active()) {
        say("net: %s: his car is no longer held: he joins as any other", pe->name);
        pe->back = 0;
        return 0;
    }
    memset(&v, 0, sizeof(v));
    v.slot = 255;
    v.clock = race_clock();
    send_rel(pe, NET_VERIFY, pl, net_write_verify(pl, NET_PAYLOAD, &v));
    for (k = 0; k < NET_SLOTS; k++) {
        if (!g_slot[k].used) continue;
        vehicle_of(k, &vh);
        send_rel(pe, NET_VEHICLE, pl, net_write_vehicle(pl, NET_PAYLOAD, &vh));
    }
    send_session_ev(pe);
    host_control(now_s(), pe);
    host_grid(pe);
    host_standings(now_s(), pe);
    host_weather(pe);
    mg_name_send(pe);
    memset(&w, 0, sizeof(w));
    w.slot = (uint8_t)s;
    w.at = (float)(race_clock() + 2.0);
    str_copy(w.name, sizeof(w.name), pe->name);
    memset(&e, 0, sizeof(e));
    e.slot = (uint8_t)s;
    e.stamp_ms = stamp_ms(race_clock());
    net_make_swap(&e, &w);
    send_rel(pe, NET_EVENT, pl, net_write_event(pl, NET_PAYLOAD, &e));
    pe->back_at = w.at;
    say("net: %s is back: the car of slot %d is his at %.2f s", pe->name, s, (double)w.at);
    return 1;
}

/* His car at its time: its state and laps to his machine (a hot swap's SWAP), shown here from the network again from
   its last state as the AI left it, its slot his. */
static void back_go(Peer *pe) {
    int s = pe->back - 1;
    Slot *sl = &g_slot[s];
    NetEvent e;
    NetSwap w;
    NetCar c;
    NetCarState st;
    PhysInner in;
    AiNetScore sc;
    NetMRec r;
    uint8_t pl[NET_PAYLOAD];
    char line[160];
    pe->back = 0;
    pe->back_at = 0;
    if (s < 0 || s >= NET_SC_SLOT || !sl->used || !sl->held || sl->ai < 0 || !race_active() || !ai_net_inner_get(sl->ai, &in)) {
        say("net: %s: his car is no longer held", pe->name);
        return;
    }
    memset(&w, 0, sizeof(w));
    w.slot = (uint8_t)s;
    w.at = (float)race_clock();
    str_copy(w.name, sizeof(w.name), pe->name);
    w.has_state = 1;
    mg_inner_pack(&in, w.inner);
    ai_net_score_get(sl->ai, &sc);
    memset(&r, 0, sizeof(r));
    mg_score_rec(&sc, &r);
    w.laps = r.laps;
    w.lap_open = r.lap_open;
    w.s1 = r.s1;
    w.lap_start = r.lap_start;
    w.split[0] = r.split[0];
    w.split[1] = r.split[1];
    w.best = r.best;
    w.last = r.last;
    memset(&e, 0, sizeof(e));
    e.slot = (uint8_t)s;
    e.stamp_ms = stamp_ms(race_clock());
    net_make_swap(&e, &w);
    send_rel(pe, NET_EVENT, pl, net_write_event(pl, NET_PAYLOAD, &e));
    if (sample_slot(s, 1 + sl->ai)) {
        memset(&c, 0, sizeof(c));
        c.slot = (uint8_t)s;
        c.gear = sl->gear;
        c.stamp_ms = stamp_ms(sl->stamp);
        memcpy(c.data, sl->data, NET_CAR_BYTES);
        memset(&sl->rc, 0, sizeof(sl->rc));
        decode_car(&c, &st);
        st.stamp = sl->stamp;
        netcar_take(&sl->rc, &st);
    }
    ai_set_remote(sl->ai, 1);
    sl->held = 0;
    sl->local = 0;
    sl->has = 0;
    sl->role &= ~(NET_VR_AI | NET_VR_HOST);
    sl->node = pe->node;
    str_copy(sl->name, sizeof(sl->name), pe->name);
    sl->uid = pe->uid;
    sl->nation = pe->nation;
    memcpy(sl->secret, pe->secret, 16);
    memcpy(sl->pkey, pe->pkey, 32);
    sl->ctl_cur |= 2u;
    pe->slot = s;
    pe->spectator = 0;
    pe->ready = 1;
    pe->last_car = now_s();
    send_vehicle_all(s, 0);
    snprintf(line, sizeof(line), port_tr("%s takes his car back."), pe->name);
    system_message(line);
    admin_by_key(pe);
    say("net: %s takes his car back (slot %d, %d laps) at %.3f s", pe->name, s, (int)w.laps, race_clock());
}

/* Each frame on the server: the drivers back given their cars, the holds over, the held cars' laps' control. */
static void hold_frame(double now) {
    int s, k;
    for (k = 0; g_peer && k < NET_PEERS; k++) {
        Peer *pe = &g_peer[k];
        if (pe->on && pe->back && pe->back_at > 0 && race_active() && race_clock() >= pe->back_at) back_go(pe);
    }
    for (s = 0; s < NET_SC_SLOT; s++) {
        Slot *sl = &g_slot[s];
        int laps = 0, waits = 0;
        float best = 0;
        if (!sl->used || sl->ai < 0) continue;
        if (sl->ctl_cur) {
            ai_timing(sl->ai, &laps, &best, 0, 0);
            if (laps > sl->ctl_laps) {
                results_lap_control(ai_slot(sl->ai), sl->ctl_cur);
                sl->ctl_laps = laps;
                sl->ctl_cur = sl->held ? 1u : 2u;
            }
        }
        if (!sl->held) continue;
        if (hold_session()) {
            if (now < sl->held_until) continue;
            for (k = 0; g_peer && k < NET_PEERS; k++) waits |= g_peer[k].on && g_peer[k].back == s + 1;
            if (waits) continue;
        }
        {
            /* the hold over: the car goes as the game's leaving drops it, his laps kept for a return (sub_52A480) */
            char line[160];
            int kk = g_gone_n < GONE_MAX ? g_gone_n++ : GONE_MAX - 1;
            ai_timing(sl->ai, &laps, &best, 0, 0);
            str_copy(g_gone[kk].name, sizeof(g_gone[kk].name), sl->name);
            str_copy(g_gone[kk].veh, sizeof(g_gone[kk].veh), sl->veh);
            g_gone[kk].uid = sl->uid;
            memcpy(g_gone[kk].upgrade, sl->upgrade, 8);
            g_gone[kk].laps = laps;
            /* (the session no longer the race: the weekend begun again; the game's rule at once) */
            say("net: %s's car (slot %d) leaves the session: %s (%d laps kept for his return)", sl->name, s,
                hold_session() ? "its hold is over" : "the session is no longer the race", laps);
            for (k = 0; g_peer && k < NET_PEERS; k++) {
                if (g_peer[k].on && g_peer[k].back == s + 1) g_peer[k].back = 0;
            }
            snprintf(line, sizeof(line), "%s left the game.", sl->name);
            race_boot(sl->ai);
            slot_clear(s);
            send_vehicle_all(s, 0);
            system_message(line);
        }
    }
}

/* ---- opening and closing ---- */

static void common_open(void) {
    int i;
    g_game_port = 0;
    identity_make();
    for (i = 0; i < NET_SLOTS; i++) slot_clear(i);
    g_own_slot = -1;
    memset(&g_bind, 0, sizeof(g_bind));
    if (g_loop_only) na_set_loopback(&g_bind, 0);
    g_params.extrapolation_time = net_option("Extrapolation Time", 2);
    g_params.position_spring = net_option("Position Spring", 16);
    g_params.position_max = 512;
    g_params.orientation_spring = net_option("Orientation Spring", 28);
    g_params.orientation_max = 512;
    g_params.damping = net_option("Damping Multiplier", 1);
    g_params.fade = net_option("Collision Fade Thresh", 0.7f);
    g_params.path_prediction = net_option("Path Prediction", 1);
    g_params.path = slot_path;
    g_params.path_ctx = 0;
    ai_set_remote_source(remote_pose, net_take_cross);
    ai_set_remote_kick(remote_kick);
    ai_set_sc_cross_hook(sc_cross);
    g_cars_sent = g_cars_recv = g_dropped = g_refused_pk = 0;
    g_stats_t = now_s();
    g_xout_n = 0;
    g_chat_n = 0;
}

int net_host_start(void) {
    int port = (int)net_option("Port Start", 34397), qport = (int)net_option("Query Port Start", 34297), k;
    if (!plat_net_available()) {
        say("net: no network on this machine");
        return 0;
    }
    net_close(0);
    g_lost_t = 0;
    common_open();
    for (k = 0; k < 10 && g_sock < 0; k++) {
        g_sock = open_sock(port + k, 0);
        if (g_sock >= 0) port += k;
    }
    for (k = 0; k < 10 && g_qsock < 0; k++) {
        g_qsock = open_sock(qport + k, 0);
        if (g_qsock >= 0) qport += k;
    }
    if (g_sock < 0) {
        say("net: the server's port %d (and the 9 after it) cannot be opened", (int)net_option("Port Start", 34397));
        net_close(0);
        return 0;
    }
    opt_set("Port Start", (float)port);
    g_peer = xmalloc(sizeof(Peer) * NET_PEERS);
    memset(g_peer, 0, sizeof(Peer) * NET_PEERS);
    plat_random(g_secret, sizeof(g_secret));
    plat_random(g_kx_key, sizeof(g_kx_key));
    do plat_random(g_sid, sizeof(g_sid));
    while (!sid_set(g_sid));
    memset(g_pwfail, 0, sizeof(g_pwfail));
    g_pw_on = 0;
    if (g_join_password[0]) {
        /* The join password's Argon2id key with a salt of this opening; the clear password is not kept (netauth.h). */
        uint64_t t0 = thread_now_us();
        plat_random(g_pw_salt, sizeof(g_pw_salt));
        if (!netauth_password_key(g_join_password, g_pw_salt, g_pw_key)) {
            say("net: the join password's key could not be made (no memory): the server is not opened");
            net_close(0);
            return 0;
        }
        g_pw_on = 1;
        say("net: the join password's key made (Argon2id, %d KiB, %d passes, %.0f ms); the password itself is not kept", NETAUTH_ARGON_KIB,
            NETAUTH_ARGON_PASSES, (double)(thread_now_us() - t0) / 1000.0);
    }
    netauth_wipe(g_join_password, sizeof(g_join_password));
    g_next_node = 1;
    g_role = NET_ROLE_HOST;
    g_host_own = g_ded ? -1 : 0;
    /* step 5: the hold of a departed driver's car (~MP Car Hold, /carhold) and the host's own way back to his car */
    g_hold_s = port_value(PORT_MP_CAR_HOLD);
    if (!(g_hold_s >= 0)) g_hold_s = 0;
    if (g_hold_s > 3600) g_hold_s = 3600;
    akeys_load();
    plat_random(g_own_secret, sizeof(g_own_secret));
    {
        /* step 5: the session's key (names the backup; its private half stays here) */
        uint8_t seed[32];
        plat_random(seed, sizeof(seed));
        netauth_sign_keypair(seed, g_sess_sk, g_sess_pk);
        netauth_wipe(seed, sizeof(seed));
    }
    race_net_mode(1);
    /* The results' network fields (spec_menus_seance_options 3): the server's name and message of the day. */
    results_network(g_game_name, g_motd);
    host_slots();
    build_si();
    g_si.session = (uint8_t)race_session_kind();
    /* The session's files for its joiners (netdl.h; Enable Autodownloads or ~Mod Downloads, sent in the server's
       information). */
    netdl_host_open(apps_root(), net_downloads_served(), dl_send, dl_room, dl_raw, dl_log);
    dl_items_update();
    /* The host applies its own information as a client does (sub_527D50 -> sub_5259A0): its aids capped by its allowed
       levels, its Must Be Stopped and Forced Driving View (spec_multijoueur 8.7). */
    cap_aids();
    race_net_rules((g_si.bits & NET_SI_MUST_STOP) != 0, g_si.forced_view);
    g_host_serial = (int)(race_session_serial(0) & 0xFFFFu);
    g_ctl_ok = 0;
    g_grid_edited = 0;
    g_grid_sent.count = g_stand_sent.count = 0;
    /* The Internet list (step 4, ~Internet List): the query port announced in the DHT under this version's key, from the
       query socket (the port the others see it from: BEP 5's implied port); then the router asked to forward the two
       ports (~Router Port, the creation page's box) and the hosting test, whose outcome announces again (reachable: the
       router's ports, as an introducer) or keeps in touch with introducers (net.c "the Internet's ways in"). */
    if (g_qsock >= 0 && port_on(PORT_INTERNET_LIST)) {
        internet_start();
        netfind_announce(1, qport, 1, 0, now_s());
        g_gate_asked = g_gate_done = 0;
        if (port_on(PORT_ROUTER_PORT)) {
            unsigned short ports[2] = {(unsigned short)port, (unsigned short)qport};
            netgate_open(ports, g_test_gateway, v6_on(), g_test_gateway6, gate_log, now_s());
            g_gate_asked = 1;
        } else {
            say("router: not asked (the creation page's box, ~Router Port, is off): forward UDP %d and %d to this machine by hand", port, qport);
            reach_start(0);
        }
    }
    say("net: server \"%s\" open on %s:%d (query %d), %s, identity %02x%02x%02x%02x..., track %s, series %s, %d car(s) of its own", g_game_name,
        g_loop_only ? "127.0.0.1" : "0.0.0.0", port, g_qsock >= 0 ? qport : -1, g_build, g_identity[0], g_identity[1], g_identity[2], g_identity[3],
        g_si.track, g_si.rfm, (g_ded ? 0 : 1) + ai_count());
    return 1;
}

/* A name or an address (the join's, a favourite's, one typed in Add server) made an address: a test run resolves no name
   (no request to a name server leaves the machine) and takes the loopback's addresses only. */
static int resolve_host(const char *host, PlatAddr *a) {
    if (g_loop_only) {
        memset(a, 0, sizeof(*a));
        if (!na_host_parse(host, a) || !na_loopback(a)) {
            say("net: a test run: \"%s\" not resolved (the loopback's addresses only, no name server asked)", host);
            return 0;
        }
        return 1;
    }
    memset(a, 0, sizeof(*a));
    if (na_host_parse(host, a)) return 1;
    return plat_net_resolve(host, a);
}

/* "host", "host:port", "[IPv6]" or "[IPv6]:port", or an IPv6 address alone (more than one ':'): the host into host, the
   port (0 none). */
static int split_host(const char *address, char *host, size_t cap, int *port) {
    const char *s = address ? address : "", *c;
    *port = 0;
    if (s[0] == '[') {
        c = strchr(s, ']');
        if (!c || (size_t)(c - s - 1) >= cap) return 0;
        memcpy(host, s + 1, (size_t)(c - s - 1));
        host[c - s - 1] = 0;
        if (c[1] == ':') *port = atoi(c + 2);
        return 1;
    }
    str_copy(host, cap, s);
    c = strchr(host, ':');
    if (c && strchr(c + 1, ':')) return 1; /* an IPv6 address alone */
    if (c) {
        *port = atoi(c + 1);
        host[c - host] = 0;
    }
    return 1;
}

int net_join_start(const char *address) {
    char host[96];
    int port = 0;
    if (!plat_net_available()) {
        str_copy(g_join_why, sizeof(g_join_why), "No network on this machine.");
        g_join_state = NET_JOIN_FAILED;
        return 0;
    }
    net_close(0);
    g_lost_t = 0;
    g_join_n++;
    common_open();
    split_host(address, host, sizeof(host), &port);
    if (port <= 0) port = (int)net_option("Port Start", 34397);
    memset(&g_srv, 0, sizeof(g_srv));
    if (!resolve_host(host, &g_srv.addr)) {
        snprintf(g_join_why, sizeof(g_join_why), port_tr("Cannot find \"%.60s\"."), host);
        g_join_state = NET_JOIN_FAILED;
        return 0;
    }
    g_srv.addr.port = (unsigned short)port;
    g_sock = open_sock(0, 0);
    /* A server of the list reached through an introduction (step 4): its introducer asked again from this session's
       socket, so that the server opens its router's way towards it too (net.c "the Internet's ways in"). */
    g_join_click_t = now_s();
    g_join_way = LW_DIRECT;
    {
        int k;
        g_join_intro = 0;
        for (k = 0; k < g_list_n; k++) {
            if (!addr_eq(&g_list[k].addr, &g_srv.addr)) continue;
            g_join_way = g_list[k].way;
            /* a server the rendezvous through the DHT reached: its join's own rendezvous (the session's sockets) */
            if (g_sock >= 0) rdv_join_begin(k);
            break;
        }
        for (k = 0; k < g_list_n; k++) {
            if (addr_eq(&g_list[k].addr, &g_srv.addr) && g_list[k].via.port) {
                g_join_intro = 1;
                g_join_intro_n = 0;
                g_join_intro_t = 0;
                g_join_via = g_list[k].via;
                g_join_target = g_list[k].qaddr;
                say("net: the join goes through the introducer that opened the way to the list");
                break;
            }
        }
    }
    if (g_sock < 0) {
        str_copy(g_join_why, sizeof(g_join_why), "The network cannot be opened.");
        g_join_state = NET_JOIN_FAILED;
        return 0;
    }
    plat_random(g_nonce, sizeof(g_nonce));
    plat_random(g_c_secret, sizeof(g_c_secret));
    netauth_keypair(g_c_secret, g_c_pub);
    memset(g_cookie, 0, sizeof(g_cookie));
    g_box_made = 0;
    g_join_state = NET_JOIN_TRYING;
    g_join_why[0] = 0;
    g_join_t0 = now_s();
    g_hello_t = 0;
    g_joined_sent = g_ready_sent = 0;
    g_synced = 0;
    g_pending_shift = 0;
    g_rtt = g_rtt_best = 0;
    g_clk_rtt = 0;
    memset(&g_own_rate, 0, sizeof(g_own_rate));
    g_role = NET_ROLE_CLIENT;
    netrel_init(&g_srv.conn, now_s());
    {
        char a[64];
        addr_text(&g_srv.addr, a, sizeof(a));
        say("net: Sending Join Request to \"%s\"", a);
    }
    return 1;
}

void net_join_password(const char *password) {
    str_copy(g_password, sizeof(g_password), password ? password : "");
}

int net_join_state(char *why, size_t cap) {
    if (why && cap) str_copy(why, cap, g_join_why);
    return g_join_state;
}

void net_join_why(const char *why) {
    str_copy(g_join_why, sizeof(g_join_why), why ? why : "");
}

void net_close(const char *why) {
    int k, was = g_role;
    uint8_t pl[NET_PAYLOAD];
    NetBye b;
    memset(&b, 0, sizeof(b));
    if (why) str_copy(b.text, sizeof(b.text), why);
    if (g_role == NET_ROLE_HOST && g_peer) {
        /* step 5: a host who leaves on purpose passes the server to its backup (~Host Migration), its other clients told
           to wait for it (BYE 6); "/close" or the choice off: the game's, the server closed for everyone */
        int back = g_ret_bye, next = g_bye_next, moves = why && !next && !back && mg_handover();
        b.reason = back ? 8 : next ? 7 : moves ? 6 : 2;
        if (back) {
            /* step 5's rest: the first server goes on; this server's clients follow this machine there */
            b.v6 = g_ret_to.v6;
            memcpy(b.ip, g_ret_to.ip, 16);
            b.port = g_ret_to.port;
        }
        g_bye_next = g_ret_bye = 0;
        for (k = 0; k < NET_PEERS; k++) {
            if (!g_peer[k].on || (moves && k == g_mg_peer)) continue;
            send_msg(&g_peer[k], NET_BYE, pl, net_write_bye(pl, NET_PAYLOAD, &b));
        }
    } else if (g_role == NET_ROLE_CLIENT && g_srv.token) {
        b.reason = 0;
        send_msg(&g_srv, NET_BYE, pl, net_write_bye(pl, NET_PAYLOAD, &b));
    }
    if (g_role != NET_ROLE_NONE && why) say("net: session closed: %s", why);
    if (g_role == NET_ROLE_HOST) {
        nc_session("the server closed", 1);
        /* the DHT forgets the server within its half hour; its router's ports given back now */
        netfind_announce(0, 0, 0, 0, now_s());
        netgate_close(now_s());
    }
    {
        int k;
        for (k = 0; k < 2; k++) {
            if (g_tsock[k] >= 0) plat_udp_close(g_tsock[k]);
            g_tsock[k] = -1;
        }
        if (g_rsock >= 0) plat_udp_close(g_rsock);
        g_rsock = -1;
        g_reach = g_registered = g_my_intro_n = g_reg_n = g_symmetric = 0;
        g_gate_asked = g_gate_done = 0;
        g_seen_game_port = g_public_port = g_public_port6 = 0;
        g_reach6 = 0;
        g_join_intro = 0;
        rdv_reset();
    }
    netdl_host_close();
    netdl_client_stop();
    if (g_sock >= 0) plat_udp_close(g_sock);
    if (g_qsock >= 0) plat_udp_close(g_qsock);
    g_sock = g_qsock = -1;
    for (k = 0; g_peer && k < NET_PEERS; k++) free(g_peer[k].svm);
    free(g_peer);
    g_peer = 0;
    g_svm_crx.on = 0;
    /* the server's fixed setup and the garage's hold go with the session (sub_52C3D0 forgets the message) */
    garage_fixed_hold(0);
    garage_net_fixed(0);
    /* Keep Received Setups 1 ("until the next track"): the received setups go with the session (sub_529D70). */
    if (g_role != NET_ROLE_NONE && (int)settings_value("Keep Received Setups", 1) == 1) {
        int gone = garage_received_clear();
        if (gone) say("net: setup: %d received setup(s) removed (Keep Received Setups 1)", gone);
    }
    if (g_role != NET_ROLE_NONE) {
        ai_set_remote_source(0, 0);
        ai_set_remote_kick(0);
        ai_set_sc_cross_hook(0);
    }
    g_role = NET_ROLE_NONE;
    g_own_slot = -1;
    g_host_own = 0;
    /* (a ride and a swap under way end with the session; the host's own player who rode his car is his again) */
    g_ride = -1;
    g_swap_mode = 0;
    memset(&g_hp, 0, sizeof(g_hp));
    mg_reset();
    apps_net_field(0);
    race_net_mode(0);
    results_network(0, 0);
    race_net_control_set(0);
    race_net_order(0, 0);
    race_net_sessions(0, 0, 0, 0);
    keep_restore();
    g_srv_kind = g_srv_serial = g_follow_serial = g_host_serial = -1;
    g_ctl_in_ok = g_ctl_ok = 0;
    g_wx_serial = g_wx_applied = -1;
    g_wx_in_ok = g_wx_in_state_ok = 0;
    /* protocol 19: the cars in use go with the session (a list the Join page asked stays for its join) */
    if (was != NET_ROLE_NONE) used_forget();
    memset(&g_usrv, 0, sizeof(g_usrv));
    netauth_wipe(&g_upw, sizeof(g_upw));
}

/* The program ends (main.c's leave, a test's end): the session closed as when it is left, the router's ports given back
   and their exchange waited for (UPnP's DeletePortMapping takes a few round trips: 1.5 s at most; PCP's and NAT-PMP's
   are one datagram), the DHT's caches written. Without it a server that quits leaves its router's mappings until their
   hour ends. */
void net_shutdown(void) {
    double t0 = now_s();
    if (g_role != NET_ROLE_NONE) net_close("quit");
    while (netgate_busy() && now_s() - t0 < 1.5) {
        netgate_frame(now_s());
        thread_sleep_us(10000);
    }
    netfind_save();
}

/* The client's track loaded (main.c, after the join): its session follows the server's, then its ready message. */
void net_client_loaded(void) {
    if (g_role != NET_ROLE_CLIENT) return;
    client_session_follow();
    net_client_ready();
}

/* ---- the client ---- */

void net_client_ready(void) {
    NetReady r;
    uint8_t pl[NET_PAYLOAD];
    if (g_role != NET_ROLE_CLIENT || g_join_state != NET_JOIN_ACCEPTED || g_ready_sent) return;
    memset(&r, 0, sizeof(r));
    str_copy(r.veh, sizeof(r.veh), apps_net_vehicle_file());
    {
        /* The ready message's code (sub_52C6E0): the owned car's installed levels or, with the server's Fixed Upgrades,
           the levels of the class package they score (sub_585940); this machine's own car was loaded with the same
           levels (apps_upgrade_levels), as the game loads it from its slot's record. */
        char pkg[48];
        int k = apps_net_ready_code(r.upgrade, pkg, sizeof(pkg));
        memcpy(g_ready_code, r.upgrade, 8);
        r.spectator = net_option("Spectator Mode", 0) > 0.5f;
        send_rel(&g_srv, NET_READY, pl, net_write_ready(pl, NET_PAYLOAD, &r));
        g_ready_sent = 1;
        say("net: in the session %.1f s after JOIN (the track loaded, the ready message sent)", now_s() - g_join_click_t);
        say("net: ready: vehicle %s, upgrade code %02x%02x%02x%02x %02x%02x%02x%02x (%s%s)", r.veh, r.upgrade[0], r.upgrade[1], r.upgrade[2],
            r.upgrade[3], r.upgrade[4], r.upgrade[5], r.upgrade[6], r.upgrade[7],
            k == 2 ? "Fixed Upgrades: the class package " : k == 1 ? "the installed levels" : "a car not owned", k == 2 ? pkg : "");
    }
}

/* The server's aids cap the client's (spec_multijoueur 8.7, sub_5259A0): each of the player file's aids at most the
   server's level, for the session. */
static void cap_aids(void) {
    int k;
    char line[300];
    size_t at = (size_t)snprintf(line, sizeof(line), "net: the aids capped by the server's allowed levels:");
    for (k = 0; k < NET_AIDS; k++) {
        float v = settings_value(k_aid_plr[k], 0);
        if (v > g_si.aids[k]) {
            keep_set(k_aid_plr[k], (float)g_si.aids[k]);
            if (at < sizeof(line)) at += (size_t)snprintf(line + at, sizeof(line) - at, " %s %g->%d", k_aid_plr[k], (double)v, g_si.aids[k]);
        }
    }
    say("%s (forced view %d)", line, g_si.forced_view);
}

static void co_take(Slot *sl, const NetVehicle *v) {
    int k;
    sl->co_n = v->co_n < 3 ? v->co_n : 3;
    for (k = 0; k < sl->co_n; k++) {
        str_copy(sl->co_name[k], sizeof(sl->co_name[0]), v->co_name[k]);
        sl->co_uid[k] = v->co_uid[k];
    }
}

/* The host's own car's drivers (step 5's rest: the pit menu's DRIVER line and its results), he and the passengers riding
   it, as a client's own car's are its record's, once a passenger has ridden it (before, the vehicle's own). */
static void host_own_drivers(int s) {
    static int net;
    char names[4][64];
    const Slot *sl = &g_slot[s];
    int n = 0, k;
    if (sl->co_n <= 0 && !net) return;
    net = 1;
    str_copy(names[n++], sizeof(names[0]), sl->name);
    for (k = 0; k < sl->co_n && n < 4; k++) str_copy(names[n++], sizeof(names[0]), sl->co_name[k]);
    race_net_drivers((const char (*)[64])names, n);
}

static void client_vehicle(const NetVehicle *v) {
    Slot *sl = &g_slot[v->slot];
    int e, ai;
    if (sl->used && v->slot != g_own_slot && (v->role & NET_VR_PRESENT) && strcasecmp(sl->veh, v->veh) == 0 &&
        memcmp(sl->upgrade, v->upgrade, 8) == 0 && strcasecmp(sl->skin, v->skin) == 0 && strcmp(sl->name, v->name) != 0) {
        /* Another participant in the same car: a co-driver riding it took it over (a hot swap; sub_530820 keeps a vehicle
           whose VEH is the record's, sub_532CE0 makes its drivers again and sub_47F770 its current one): the car stays,
           shown as before, under its new driver. */
        int k, rode = 0;
        for (k = 0; k < sl->co_n && !rode; k++) rode = strcmp(sl->co_name[k], v->name) == 0;
        if (rode) {
            say("net: slot %d: %s drives %s's car now (a driver swap)", v->slot, v->name, sl->name);
            str_copy(sl->name, sizeof(sl->name), v->name);
            sl->uid = v->unique_id;
            sl->nation = v->nation;
            if (sl->ai >= 0) ai_net_driver(sl->ai, v->name);
        }
    }
    co_take(sl, v);
    if (v->slot == g_own_slot) {
        /* Its own record: its garage as the server searched it (spec_multijoueur 8.10), taken by client_garages; the car's
           drivers, its participant then the passengers riding it (sub_532CE0, sub_5278B0), for the pit menu's DRIVER
           line. */
        char names[4][64];
        int k, n = 0;
        sl->gpit = v->pit;
        sl->gspot = v->spot;
        sl->gknown = 1;
        /* step 5: the car as the server records it (the record a backup sends when it takes the server over: the others
           keep the car they show) */
        str_copy(sl->veh, sizeof(sl->veh), v->veh);
        str_copy(sl->skin, sizeof(sl->skin), v->skin);
        memcpy(sl->upgrade, v->upgrade, 8);
        sl->nation = v->nation;
        sl->uid = v->unique_id;
        /* (its role too: an administrator's monitor buttons, net_admin_button) */
        sl->role = v->role;
        /* (Its participant is this machine's player: after a swap the co-driver's name, the record's.) */
        str_copy(sl->name, sizeof(sl->name), v->name);
        str_copy(names[n++], sizeof(names[0]), sl->name);
        for (k = 0; k < sl->co_n && n < 4; k++) str_copy(names[n++], sizeof(names[0]), sl->co_name[k]);
        race_net_drivers((const char (*)[64])names, n);
        return;
    }
    if (!(v->role & NET_VR_PRESENT)) {
        if (sl->used && sl->ai >= 0) race_boot(sl->ai);
        if (sl->used) say("net: slot %d (%s) left", v->slot, sl->name);
        slot_clear(v->slot);
        return;
    }
    if (sl->used && strcasecmp(sl->veh, v->veh) == 0 && strcmp(sl->name, v->name) == 0 && memcmp(sl->upgrade, v->upgrade, 8) == 0 &&
        sl->nation == v->nation && strcasecmp(sl->skin, v->skin) == 0) {
        /* The same car's record again: its garage (the server's search moved it) and its role. Another code, name,
           nationality, VEH or second name unloads the slot and loads it again (sub_530560). */
        sl->gpit = v->pit;
        sl->gspot = v->spot;
        sl->gknown = 1;
        sl->role = v->role & ~NET_VR_PRESENT;
        return;
    }
    if (sl->used && sl->ai >= 0) race_boot(sl->ai);
    slot_clear(v->slot);
    sl->used = 1;
    sl->role = v->role & ~NET_VR_PRESENT;
    sl->node = -1;
    str_copy(sl->name, sizeof(sl->name), v->name);
    str_copy(sl->veh, sizeof(sl->veh), v->veh);
    str_copy(sl->skin, sizeof(sl->skin), v->skin);
    memcpy(sl->upgrade, v->upgrade, 8);
    sl->nation = v->nation;
    sl->uid = v->unique_id;
    sl->gpit = v->pit;
    sl->gspot = v->spot;
    sl->gknown = 1;
    if (v->role & NET_VR_SPECTATOR) return;
    e = apps_net_entry_add(v->veh, v->name, v->upgrade);
    ai = e >= 0 && race_active() ? race_add_ai() : -1;
    if (ai >= 0) ai_set_remote(ai, 1);
    if (ai >= 0 && (v->laps > 0 || v->time_ms > 0)) {
        /* The record's laps and best lap (the vehicle message's laps and time, sub_530560): a car loaded during the
           session has the server's count, not 0. */
        AiNetScore sc;
        ai_net_score_get(ai, &sc);
        sc.laps = v->laps;
        if (v->time_ms > 0) sc.best = (float)v->time_ms / 1000.0f;
        ai_net_score_set(ai, &sc);
    }
    if (ai >= 0 && race_net_delay_graphics() && race_net_temp_body() > 0) {
        /* Delay Vehicle Graphics (sub_480B90): shown with the temporary vehicle until the monitor or the next session. */
        ai_net_temp_body(ai, race_net_temp_body());
        say("net: slot %d (%s) shown with the temporary vehicle meanwhile (Delay Vehicle Graphics)", v->slot, v->name);
    }
    sl->ai = ai;
    sl->vslot = ai >= 0 ? ai_slot(ai) : -1;
    co_take(sl, v);
    if (g_ride == v->slot && ai >= 0) race_net_ride(ai);
    say("net: *** LOADING Human Slot %d: %s, %s, upgrade code %02x%02x%02x%02x %02x%02x%02x%02x%s", v->slot, v->name, v->veh, v->upgrade[0], v->upgrade[1],
        v->upgrade[2], v->upgrade[3], v->upgrade[4], v->upgrade[5], v->upgrade[6], v->upgrade[7], ai < 0 ? " (Vehicle File Missing)" : "");
}

/* A client's garages are the server's (spec_multijoueur 8.10): every car's as its record gave it, its own included (the
   car placed there again while it is at the monitor: race_net_garage); taken again whenever this machine's own search
   (a session's start, a new field) differs. */
static void client_garages(void) {
    int s;
    for (s = 0; s < NET_SLOTS; s++) {
        Slot *sl = &g_slot[s];
        int pit, spot;
        if (!sl->used || !sl->gknown) continue;
        if (s != g_own_slot && sl->ai < 0) continue;
        slot_garage(s, &pit, &spot);
        if (pit == sl->gpit && spot == sl->gspot) continue;
        if (s == g_own_slot) race_net_garage(sl->gpit, sl->gspot);
        else ai_set_garage(sl->ai, sl->gpit, sl->gspot);
        say("net: slot %d (%s): the server's garage %d/%d (this machine's %d/%d)", s, s == g_own_slot ? "own" : sl->name, sl->gpit, sl->gspot,
            pit, spot);
    }
}

static void client_session(const uint8_t *p, int n) {
    NetSession s;
    if (!net_read_session(p, n, &s)) {
        refused(__func__);
        return;
    }
    if (g_join_state == NET_JOIN_ACCEPTED) return;
    /* The typed password is not kept once the join is accepted (netauth.h); nor the first server's key of a join again. */
    netauth_wipe(g_password, sizeof(g_password));
    if (g_ret_pw.on) netauth_wipe(&g_ret_pw, sizeof(g_ret_pw));
    g_si = s.si;
    /* protocol 19: the cars in use the Join page asked are this server's only; its own come with the session */
    if (memcmp(g_ucl.sid, s.si.sid, 8) != 0) used_forget();
    memcpy(g_sess_c_pk, s.skey, 32);
    {
        /* step 5: this join's reconnection secret, opened with the channel's key (sealed by the server for this join) */
        uint8_t ad[32], plain[32];
        memcpy(ad, g_cookie, 16);
        memcpy(ad + 16, g_nonce, 16);
        g_jsecret_ok = g_chan_ok && !zero_bytes(s.box_mac, 16) &&
                       netauth_unlock(g_chan, s.box_nonce, ad, sizeof(ad), s.box_mac, s.box, sizeof(plain), plain) && zero_bytes(plain + 16, 16);
        if (g_jsecret_ok) memcpy(g_jsecret, plain, 16);
        netauth_wipe(plain, sizeof(plain));
        g_hold_c = s.hold;
    }
    {
        /* The server's files this machine lacks (netdl.h): asked only once the join is accepted, its password checked. */
        char a[64];
        addr_text(&g_srv.addr, a, sizeof(a));
        netdl_set_known(dl_known);
        netdl_client_start(apps_root(), plat_own_root(apps_root()), s.si.name, a, (s.si.bits & NET_SI_AUTODOWNLOADS) != 0,
                           downloads_asked(), dl_send, dl_raw, dl_log);
    }
    g_srv.token = s.token;
    g_join_state = NET_JOIN_ACCEPTED;
    {
        /* protocol 12: the host remembered (netfind.h) at its query addresses (the list's, and the other family's) */
        PlatAddr qa[2];
        int qn = 0;
        if (g_join_q.port) qa[qn++] = g_join_q;
        if (g_join_alt_q.port && qn < 2 && !addr_eq(&g_join_alt_q, &g_join_q)) qa[qn++] = g_join_alt_q;
        netfind_met(s.si.key, s.si.name, 1, qa, qn);
    }
    g_params.fade = s.si.fade_ms / 1000.0f;
    apps_net_field(1);
    cap_aids();
    race_net_mode(2);
    race_net_rules((s.si.bits & NET_SI_MUST_STOP) != 0, s.si.forced_view);
    results_network(s.si.name, "");
    {
        /* The server's weekend (its sessions, lengths and lap limits) for the track this client loads, and its rules as
           this client's current values (spec_multijoueur 9.3, 8.1). */
        int kind[NET_SESSIONS], laps[NET_SESSIONS], k;
        float secs[NET_SESSIONS];
        for (k = 0; k < s.si.ses_n; k++) {
            kind[k] = s.si.ses_kind[k];
            secs[k] = (float)s.si.ses_ms[k] / 1000.0f;
            laps[k] = s.si.ses_laps[k];
        }
        race_net_sessions(kind, secs, laps, s.si.ses_n);
        for (k = 0; k < s.si.rule_n && k < NET_RULES; k++) keep_set(k_rule_key[k], fminf(k_rule_hi[k], fmaxf(k_rule_lo[k], s.si.rule[k])));
    }
    g_srv_kind = s.si.session;
    g_srv_serial = s.si.serial;
    g_srv_how = 0;
    g_follow_serial = -1;
    say("net: accepted by \"%s\" (%s): node %d, series %s, track %s, session %d, %d/%d players, its rate %u Hz (this machine's %.0f: "
        "its car at %.0f Hz at most), fade %u ms", s.si.name, s.si.build, s.node, s.si.rfm, s.si.track, s.si.session, s.si.players,
        s.si.max_players, s.si.hz, (double)own_hz(), (double)hz_with(s.si.hz), s.si.fade_ms);
    say("net: joined %.0f ms after JOIN, the server reached %s", (now_s() - g_join_click_t) * 1000.0, way_text(g_join_way, s.si.way));
}

static void client_verify(const uint8_t *p, int n) {
    NetVerify v;
    NetCheck c;
    uint8_t pl[NET_PAYLOAD];
    if (!net_read_verify(p, n, &v)) {
        refused(__func__);
        return;
    }
    if (v.slot == 255) {
        say("net: no slot%s", v.why ? ": Not Ready In Time For Race" : " (spectator)");
        if (v.why) show("Not Ready In Time For Race");
        return;
    }
    g_own_slot = v.slot;
    if (g_jsecret_ok) {
        /* step 5: its way back to this car */
        g_back.on = 1;
        g_back.slot = v.slot;
        memcpy(g_back.secret, g_jsecret, 16);
    }
    slot_clear(v.slot);
    g_slot[v.slot].used = 1;
    g_slot[v.slot].local = 1;
    g_slot[v.slot].vslot = 0;
    {
        char name[64], team[8], cls[8];
        apps_driver(name, sizeof(name), team, sizeof(team), cls, sizeof(cls));
        str_copy(g_slot[v.slot].name, sizeof(g_slot[v.slot].name), g_test_name[0] ? g_test_name : name);
    }
    str_copy(g_slot[v.slot].veh, sizeof(g_slot[v.slot].veh), apps_net_vehicle_file());
    memcpy(g_slot[v.slot].upgrade, g_ready_code, 8);
    say("net: Setting self as slot %d (the server's clock %.2f s, %d cars)", v.slot, v.clock, v.count);
    file_sums(&c, apps_net_vehicle_file());
    send_rel(&g_srv, NET_CHECK, pl, net_write_check(pl, NET_PAYLOAD, &c));
}

/* ~MP Smooth Cars: the clock's last answers (the server's clock less this machine's when each came, kept true as the
   corrections apply, and its round trip); what is left to correct (g_pending_shift), spread by clock_frame. 8 s of
   answers: 32 at CLOCK_ASK_GAP (8 at the game's one a second before the modern network; 8 answers of 2 s took a
   noisier least round trip: 304 corrections in a race instead of 57, the client's car seen jumping on the server). */
#define CLK_KEEP 32
static struct {
    double off;
    float rtt;
} g_clk[CLK_KEEP];
static int g_clk_n, g_clk_at;
static double g_clk_frame_t;

/* The gap from the answer of the shortest round trip among the last CLK_KEEP (its two ways nearest the line's own
   delay: the least of the jitter in it), the latest taken instead when the two cannot both be true (each answer puts
   the server's clock within half its round trip of its gap: the server's clock moved). */
static void clock_smooth(double gap, double rtt) {
    int k, b = 0;
    g_clk[g_clk_at].off = gap;
    g_clk[g_clk_at].rtt = (float)rtt;
    g_clk_at = (g_clk_at + 1) % CLK_KEEP;
    if (g_clk_n < CLK_KEEP) g_clk_n++;
    for (k = 1; k < g_clk_n; k++)
        if (g_clk[k].rtt < g_clk[b].rtt) b = k;
    if (fabs(gap - g_clk[b].off) > (rtt + g_clk[b].rtt) * 0.5) {
        g_clk[0].off = gap;
        g_clk[0].rtt = (float)rtt;
        g_clk_n = 1;
        g_clk_at = 1;
        b = 0;
    }
    g_pending_shift = g_clk[b].off;
    if (fabs(g_pending_shift) > 0.002) say("net: Synchronizing game (%.0f ms, spread)", g_pending_shift * 1000.0);
}

/* Each frame of a client's session: the clock's correction at 2 % of the time (20 ms a second: the remote cars seen 2 %
   faster or slower meanwhile, rather than jumping by their speed times the gap); 10 % while more than 100 ms is left (the
   join's first seconds, the cars in their garages: 0.3 s left after the join's steps took 18 s at 2 %). */
static void clock_frame(double now) {
    double dt = now - g_clk_frame_t, d;
    int k;
    g_clk_frame_t = now;
    if (g_role != NET_ROLE_CLIENT || !race_active() || g_pending_shift == 0 || dt <= 0) return;
    if (dt > 0.25) dt = 0.25;
    d = (fabs(g_pending_shift) > 0.1 ? 0.1 : 0.02) * dt;
    if (d > fabs(g_pending_shift)) d = fabs(g_pending_shift);
    if (g_pending_shift < 0) d = -d;
    race_clock_shift(d);
    g_pending_shift -= d;
    for (k = 0; k < g_clk_n; k++) g_clk[k].off -= d;
}

/* The clock (spec_multijoueur 11.1, sub_52A1C0): the server's clock with half the round trip; a gap of at most 1 s closed
   by a share 0.25 + 0.75 x best / current round trip, held within half a round trip and 0.5 s; a larger one jumped.
   ~MP Smooth Cars: the smaller gaps by clock_smooth. */
static void client_clock(const NetClock *c) {
    double now = now_s(), rtt = now - c->t_client, server_now, gap;
    if (rtt < 0 || rtt > 10) return;
    g_rtt = (float)rtt;
    g_clk_rtt = rtt > 1.0e-5 ? (float)rtt : 1.0e-5f;
    if (g_rtt_best <= 0 || g_rtt < g_rtt_best) g_rtt_best = g_rtt;
    if (c->t_server < 0) return;
    server_now = c->t_server + rtt * 0.5;
    if (!race_active()) return;
    gap = server_now - race_clock();
    if (fabs(gap) > 1.0 || !g_synced) {
        race_clock_shift(gap);
        g_synced = 1;
        g_clk_n = g_clk_at = 0;
        g_pending_shift = 0;
        say("net: Synchronizing game (%.0f ms)", gap * 1000.0);
    } else if (port_on(PORT_MP_SMOOTH_CARS)) {
        clock_smooth(gap, rtt);
    } else {
        double share = 0.25 + 0.75 * (g_rtt_best / (g_rtt > 1.0e-4f ? g_rtt : 1.0e-4f)), d = gap * share, cap = rtt * 0.5;
        if (d > cap) d = cap;
        if (d < -cap) d = -cap;
        if (d > 0.5) d = 0.5;
        if (d < -0.5) d = -0.5;
        race_clock_shift(d);
        if (fabs(d) > 0.002) say("net: Synchronizing game (%.0f ms)", d * 1000.0);
    }
}

/* ---- receiving ---- */

static void host_datagram(const PlatAddr *from, const uint8_t *d, int n) {
    NetHeader h;
    int off = net_header_read(d, n, &h), type, len, r;
    Peer *pe;
    uint8_t buf[NET_PAYLOAD];
    if (off == -2) {
        refuse(from, NET_REFUSE_VERSION, "Incompatible game versions.");
        return;
    }
    if (off < 0) {
        refused(__func__);
        return;
    }
    /* step 5's rest: the two machines' return's question and answer, whatever the address */
    if (mg_probe_home(from, &h, d + off)) return;
    pe = peer_by_addr(from);
    if (!pe) {
        /* Nothing is kept for an address before it answered the cookie (docs/MULTIPLAYER.md, "The security model"). */
        if (h.type == NET_HELLO) host_hello(from, d + off, h.len);
        else if (h.type == NET_JOIN) host_join(from, d + off, h.len);
        /* step 5: a client of the server this machine took over, from another address than the old server knew */
        else if (h.type == NET_MIGRATE && !h.flags && (pe = mg_peer_by_token(h.token)) != 0) {
            char a[64];
            pe->addr = *from;
            addr_text(from, a, sizeof(a));
            say("net: migration: %s follows from %s", pe->name, a);
            mg_host_in(pe, d + off, h.len);
        } else refused(__func__);
        return;
    }
    if (h.type == NET_JOIN) {
        host_join(from, d + off, h.len);
        return;
    }
    if (h.type == NET_HELLO) {
        host_hello(from, d + off, h.len);
        return;
    }
    if (h.token != pe->token) {
        refused(__func__);
        return;
    }
    if (h.type == NET_FACK) {
        /* The downloads' flow's acknowledgement (netflow.h): bare, outside the reliable layer; it shows the peer alive. */
        NetFack a;
        if (h.flags || !net_read_fack(d + off, h.len, &a)) {
            refused(__func__);
            return;
        }
        pe->conn.last_recv = now_s();
        g_fl_in++;
        g_fl_bytes_in += n;
        netdl_host_ack((int)(pe - g_peer), &a);
        return;
    }
    if (h.type == NET_FDATA) {
        refused(__func__);
        return;
    }
    r = netrel_receive(&pe->conn, &h, d + off, now_s());
    if (r == 1) {
        if (h.type == NET_CARS) host_cars_in(pe, d + off, h.len);
        else if (h.type == NET_CLOCK) {
            NetClock c;
            uint8_t pl[NET_PAYLOAD];
            if (net_read_clock(d + off, h.len, &c) && !c.answer) {
                c.answer = 1;
                c.t_server = race_active() ? race_clock() : -1.0;
                send_msg(pe, NET_CLOCK, pl, net_write_clock(pl, NET_PAYLOAD, &c));
            } else if (c.answer) {
                /* Its answer to the server's own question: the round trip to it (the latency of its car's springs). */
                double rt = now_s() - c.t_client;
                if (rt >= 0 && rt < 10) {
                    pe->ping = (float)rt;
                    pe->clk_rtt = rt > 1.0e-5 ? (float)rt : 1.0e-5f;
                    if (pe->ping_best <= 0 || pe->ping < pe->ping_best) pe->ping_best = pe->ping;
                }
            }
        } else if (h.type == NET_BYE) {
            drop_peer(pe, pe->closing ? "booted" : "left", !pe->closing);
        } else if (h.type == NET_MIGRATE) {
            mg_host_in(pe, d + off, h.len);
        } else if (h.type == NET_EVENT) {
            /* outside the reliable order: the effects alone (protocol 15), its own car's */
            NetEvent e;
            if (net_read_event(d + off, h.len, &e) && e.kind == NET_EV_FX && e.slot == pe->slot) fx_in(&e, pe);
            else refused(__func__);
        }
    }
    while (pe->on && netrel_take(&pe->conn, &type, buf, &len)) {
        switch (type) {
        case NET_READY: host_ready(pe, buf, len); break;
        case NET_CHECK: host_check(pe, buf, len); break;
        case NET_FILES: {
            NetFiles f;
            if (net_read_files(buf, len, &f)) netdl_host_in((int)(pe - g_peer), &f);
            else refused(__func__);
            break;
        }
        case NET_CHAT: host_chat(pe, buf, len); break;
        case NET_SEAL: host_seal(pe, buf, len); break;
        case NET_SVM: host_svm(pe, buf, len); break;
        case NET_RPWIN: host_rpwin(pe, buf, len); break;
        case NET_EVENT: {
            NetEvent e;
            if (net_read_event(buf, len, &e) && e.kind == NET_EV_RIDE && e.slot == 255) {
                host_ride(pe, &e);
                break;
            }
            if (!net_read_event(buf, len, &e) || e.slot != pe->slot) {
                refused(__func__);
                break;
            }
            if (e.kind == NET_EV_SWAPAT || e.kind == NET_EV_SWAP || e.kind == NET_EV_SETUP) {
                host_swap(pe, &e);
            } else if (e.kind == NET_EV_CROSSING) {
                cross_in(&e);
                nc_cross(pe, &e);
                broadcast_rel(NET_EVENT, buf, len, pe);
            } else if (e.kind == NET_EV_STATUS) {
                status_in(&e);
                broadcast_rel(NET_EVENT, buf, len, pe);
            } else if (e.kind == NET_EV_STOP) {
                stop_in(&e, buf, len, pe);
            } else if (e.kind == NET_EV_DAMAGE) {
                damage_in(&e, buf, len, pe);
            } else {
                refused(__func__);
            }
            break;
        }
        case NET_BYE: drop_peer(pe, pe->closing ? "booted" : "left", !pe->closing); break;
        case NET_MIGRATE: mg_host_in(pe, buf, len); break;
        default: refused(__func__); break;
        }
    }
}

static void client_datagram(const PlatAddr *from, const uint8_t *d, int n) {
    NetHeader h;
    int off = net_header_read(d, n, &h), type, len, r;
    uint8_t buf[NET_PAYLOAD];
    if (!addr_eq(from, &g_srv.addr)) {
        /* step 5: the backup's question, a client's answer to it, the new server's announcement */
        if (g_srv.token && mg_stranger(from, d, n)) return;
        refused(__func__);
        return;
    }
    if (off < 0) {
        if (off == -2 && g_join_state == NET_JOIN_TRYING) {
            str_copy(g_join_why, sizeof(g_join_why), "Incompatible game versions.");
            g_join_state = NET_JOIN_FAILED;
        }
        refused(__func__);
        return;
    }
    if (h.type == NET_CHALLENGE && g_join_state == NET_JOIN_TRYING) {
        NetChallenge c;
        if (net_read_challenge(d + off, h.len, &c) && memcmp(c.nonce, g_nonce, 16) == 0 && memcmp(c.cookie, g_cookie, 16) != 0) {
            memcpy(g_cookie, c.cookie, 16);
            memcpy(g_s_pub, c.pub, NETAUTH_KEY);
            g_s_password = (c.flags & NET_CH_PASSWORD) != 0;
            client_proof(&c);
            /* step 5: the channel's key kept for the connection */
            g_chan_ok = netauth_channel(g_c_secret, c.pub, g_c_pub, c.pub, g_nonce, c.cookie, g_chan);
            g_joined_sent = 0;
        }
        return;
    }
    if (h.type == NET_REFUSE && g_join_state == NET_JOIN_TRYING) {
        NetRefuse rf;
        if (net_read_refuse(d + off, h.len, &rf)) {
            str_copy(g_join_why, sizeof(g_join_why), rf.text[0] ? rf.text : "Refused.");
            g_join_state = NET_JOIN_FAILED;
            say("net: join refused: %s", g_join_why);
        }
        return;
    }
    if (h.type == NET_SESSION && g_join_state == NET_JOIN_TRYING && h.token != 0 && !g_srv.token) {
        /* The acceptance is the first message of the connection (reliable 0): its token now known. */
        g_srv.token = h.token;
    }
    if (h.token != g_srv.token || !g_srv.token) {
        refused(__func__);
        return;
    }
    if (h.type == NET_FDATA) {
        /* A segment of the downloads' flow (netflow.h): bare, outside the reliable layer; it shows the server alive. */
        static NetFdata fd;
        if (h.flags || !net_read_fdata(d + off, h.len, &fd)) {
            refused(__func__);
            return;
        }
        g_srv.conn.last_recv = now_s();
        g_fl_in++;
        g_fl_bytes_in += n;
        netdl_client_data(&fd);
        return;
    }
    if (h.type == NET_FACK) {
        refused(__func__);
        return;
    }
    r = netrel_receive(&g_srv.conn, &h, d + off, now_s());
    if (r == 1) {
        if (h.type == NET_CARS) client_cars_in(d + off, h.len);
        else if (h.type == NET_CLOCK) {
            NetClock c;
            uint8_t pl[NET_PAYLOAD];
            if (net_read_clock(d + off, h.len, &c)) {
                if (c.answer) {
                    client_clock(&c);
                } else {
                    c.answer = 1;
                    c.t_server = race_active() ? race_clock() : -1.0;
                    send_msg(&g_srv, NET_CLOCK, pl, net_write_clock(pl, NET_PAYLOAD, &c));
                }
            }
        } else if (h.type == NET_BYE) {
            NetBye b;
            int ok = net_read_bye(d + off, h.len, &b);
            if (ok && b.reason == 6 && mg_server_moves()) return;
            if (ok && b.reason == 7) rejoin_note();
            if (ok && b.reason == 8) {
                /* step 5's rest: the server goes back to the first server (the two machines' return): followed there */
                PlatAddr to;
                memset(&to, 0, sizeof(to));
                to.v6 = b.v6;
                memcpy(to.ip, b.ip, 16);
                to.port = b.port;
                rejoin_to(&to);
            }
            if (ok) {
                /* The server closed (its host left the session or the game): the game's clients only see their
                   transport's session gone, "Connection lost" (sub_533310). */
                const char *why = b.reason == 2   ? "Connection lost"
                                  : b.reason == 8 ? port_tr("The server goes back to the first server: this machine joins it.")
                                                  : b.text;
                server_gone(why);
                g_join_state = NET_JOIN_FAILED;
                str_copy(g_join_why, sizeof(g_join_why), why);
                g_srv.token = 0;
                net_close(0);
                return;
            }
        } else if (h.type == NET_MIGRATE) {
            mg_client_in(d + off, h.len);
        } else if (h.type == NET_EVENT) {
            /* outside the reliable order: the effects alone (protocol 15) */
            NetEvent e;
            if (net_read_event(d + off, h.len, &e) && e.kind == NET_EV_FX) fx_in(&e, 0);
            else refused(__func__);
        }
    }
    while (g_role == NET_ROLE_CLIENT && netrel_take(&g_srv.conn, &type, buf, &len)) {
        switch (type) {
        case NET_SESSION: client_session(buf, len); break;
        case NET_MIGRATE: mg_client_in(buf, len); break;
        case NET_VERIFY: client_verify(buf, len); break;
        case NET_FILES: {
            NetFiles f;
            if (net_read_files(buf, len, &f)) netdl_client_in(&f);
            else refused(__func__);
            break;
        }
        case NET_VEHICLE: {
            NetVehicle v;
            if (net_read_vehicle(buf, len, &v)) client_vehicle(&v);
            else refused(__func__);
            break;
        }
        case NET_SVM: client_svm(buf, len); break;
        case NET_RPASK: client_rpask(buf, len); break;
        case NET_USED: {
            /* protocol 19: the joined server's cars in use (its acceptance, each change) */
            NetUsed u;
            if (!net_read_used(buf, len, &u) || u.nonce) {
                refused(__func__);
                break;
            }
            /* (read and checked whatever the choice; with ~MP Used Cars 0 not kept: the game's, nothing marked) */
            if (memcmp(u.sid, g_si.sid, 8) != 0 || !port_on(PORT_MP_USED_CARS)) break;
            if (memcmp(g_ucl.sid, g_si.sid, 8) != 0) {
                used_forget();
                memcpy(g_ucl.sid, g_si.sid, 8);
            }
            g_ucl.nonce = 0;
            used_in(&u);
            break;
        }
        case NET_EVENT: {
            NetEvent e;
            NetSessionEv se;
            if (!net_read_event(buf, len, &e)) {
                refused(__func__);
                break;
            }
            if (e.kind == NET_EV_CROSSING) {
                cross_in(&e);
            } else if (e.kind == NET_EV_SESSION && net_read_session_ev(&e, &se)) {
                g_srv_kind = se.session;
                g_srv_how = se.how;
                g_srv_serial = se.serial;
            } else if (e.kind == NET_EV_CONTROL || e.kind == NET_EV_GRID) {
                control_in(&e);
            } else if (e.kind == NET_EV_STATUS) {
                status_in(&e);
            } else if (e.kind == NET_EV_STANDINGS) {
                standings_in(&e);
            } else if (e.kind == NET_EV_PENALTY || e.kind == NET_EV_LAPS || e.kind == NET_EV_MASS) {
                admin_in(&e);
            } else if (e.kind == NET_EV_WEATHER) {
                weather_in(&e);
            } else if (e.kind == NET_EV_SWAPAT || e.kind == NET_EV_SWAP || e.kind == NET_EV_SETUP) {
                client_swap_in(&e);
            } else if (e.kind == NET_EV_STOP) {
                stop_in(&e, buf, len, 0);
            } else if (e.kind == NET_EV_DAMAGE) {
                damage_in(&e, buf, len, 0);
            }
            break;
        }
        case NET_CHAT: {
            NetChat c;
            if (net_read_chat(buf, len, &c)) {
                show(c.text);
                /* The server refused this machine's hot swap: the countdown stops, the car stays its own. */
                if (g_swap_mode && c.from == 255 && strcmp(c.text, "HotSwapping Disallowed") == 0) {
                    g_swap_mode = 0;
                    race_net_countdown(lang_tr("You Lose Control In:"), "");
                    race_net_countdown(lang_tr("You Gain Control In:"), "");
                }
            }
            break;
        }
        case NET_BYE: {
            NetBye b;
            if (net_read_bye(buf, len, &b)) {
                int pick = b.reason == 5 && strcmp(b.text, "Unique Vehicle Check") == 0 && port_on(PORT_MP_USED_CARS) &&
                           g_join_state == NET_JOIN_ACCEPTED;
                if (b.reason == 7) rejoin_note();
                if (pick) {
                    /* protocol 19: another driver took this car first (the server's check, the game's): the session left
                       at once, joined again for CLIENT TEAM SELECT, the car to choose again (main.c); a password server's
                       join proved with the key kept */
                    g_rejoin.on = g_rejoin.pick = 1;
                    addr_text(&g_srv.addr, g_rejoin.addr, sizeof(g_rejoin.addr));
                    if (g_upw.on) {
                        g_ret_pw.on = 1;
                        g_ret_pw.until = now_s() + 150.0;
                        memcpy(g_ret_pw.salt, g_upw.salt, NETAUTH_SALT);
                        memcpy(g_ret_pw.key, g_upw.key, NETAUTH_KEY);
                    }
                    say("net: the server refuses this car (Unique Vehicle Check: another driver took it first): joining %s again "
                        "to choose another", g_rejoin.addr);
                }
                server_gone(b.text[0] ? b.text : "You have been booted");
                /* (the menus at once, not 5 s later: nothing to read on the track) */
                if (pick && g_lost_t > 0) g_lost_t = now_s() - 4.0;
                g_join_state = NET_JOIN_FAILED;
                str_copy(g_join_why, sizeof(g_join_why), b.text);
                g_srv.token = 0;
                net_close(0);
                return;
            }
            break;
        }
        default: refused(__func__); break;
        }
    }
}

/* A server of another protocol's version answered the list (spec_multijoueur 3.2: the game lists every server whose
   game is rFactor, whatever its version, sub_537590, by its name alone, and refuses the join, "Incompatible game
   versions."). Its answer's payload has another layout past its head (net_read_info_head: the name, the series, the
   circuit, the players, the session's port, the same in every version): listed by its own name, without any mark (its
   version said in the log only); a head that does not read lists it as "rFactor", the session's port taken as the query
   port's + 100 (Port Start's default against Query Port Start's), so that LOAD GAME gets the server's own refusal. Once
   per address, and only within 5 s of the list's last query. */
static int lq_take(const PlatAddr *from, int *source, double *sent, int *way, double *t0);
static int g_list_rdv_n, g_list_intro_n, g_unproven_n;
static void list_shown(int k);
static void nat_in(int sock, int which, const PlatAddr *from, const uint8_t *p, int n);
static void introducer_add(const PlatAddr *q);
static int introduced_of(const PlatAddr *q, PlatAddr *via, PlatAddr *game);

static void list_other_version(const PlatAddr *from, int version, const uint8_t *p, int n) {
    int k, source = LQ_LAN, head;
    double sent = g_list_sent;
    char a[64];
    NetInfo in;
    if (now_s() - g_list_sent > 5.0) return;
    head = net_read_info_head(p, n, &in);
    if (!head || !in.si.name[0]) {
        memset(&in, 0, sizeof(in));
        str_copy(in.si.name, sizeof(in.si.name), "rFactor");
        in.si.max_players = 2;
        in.si.game_port = (uint16_t)(from->port + 100);
    }
    lq_take(from, &source, &sent, 0, 0);
    addr_text(from, a, sizeof(a));
    for (k = 0; k < g_list_n && !(na_host_eq(&g_list[k].addr, from) && g_list[k].version == version &&
                                  g_list[k].si.game_port == in.si.game_port); k++) {
    }
    if (k == g_list_n) {
        if (g_list_n >= LIST_MAX) return;
        g_list_n++;
        say("net: list: \"%s\" at %s answers with protocol %d (this one %d, build \"%s\"): listed by its name, its join will be refused "
            "(Incompatible game versions.)", in.si.name, a, version, NET_PROTOCOL, head ? in.si.build : "?");
    }
    memset(&g_list[k].si, 0, sizeof(g_list[k].si));
    str_copy(g_list[k].si.name, sizeof(g_list[k].si.name), in.si.name);
    str_copy(g_list[k].si.rfm, sizeof(g_list[k].si.rfm), in.si.rfm);
    str_copy(g_list[k].si.track, sizeof(g_list[k].si.track), in.si.track);
    g_list[k].si.players = in.si.players;
    g_list[k].si.max_players = in.si.max_players;
    /* (the test words' mark: main.c's joins pass over such a row; never shown) */
    str_copy(g_list[k].si.build, sizeof(g_list[k].si.build), "another version");
    g_list[k].si.game_port = in.si.game_port;
    g_list[k].addr = *from;
    g_list[k].addr.port = g_list[k].si.game_port;
    g_list[k].version = version;
    g_list[k].qaddr = *from;
    g_list[k].source = source;
    g_list[k].ping = (int)((now_s() - sent) * 1000.0 + 0.5);
    netfind_seen(from, now_s());
    list_shown(k);
}

/* The list's answers (a client's query socket) and the server's query port. */
static void query_in(int sock, const PlatAddr *from, const uint8_t *d, int n) {
    NetHeader h;
    int off;
    uint8_t pl[NET_PAYLOAD];
    /* The DHT's datagrams share the socket (a bencoded dictionary begins with 'd', the port's with its magic). */
    if (n > 0 && d[0] == 'd') {
        netfind_input(from, d, n, now_s());
        return;
    }
    off = net_header_read(d, n, &h);
    if (off >= 0 && h.type == NET_NAT) {
        nat_in(sock, 0, from, d + off, h.len);
        return;
    }
    if (off == -2) {
        /* Another protocol's version: only the header was read (its version and type, at the same places in every
           version). A list's answer is listed under its version; a list's query from it gets this server's information
           (nonce 0: its payload is not read), which a list of another version can show the same way. Both logged once
           a second at most. */
        static double said_t;
        char a[64];
        if (h.type == NET_INFO && sock == g_lsock) {
            list_other_version(from, h.version, d + NET_HEADER, h.len);
        } else if (h.type == NET_QUERY && g_role == NET_ROLE_HOST && sock == g_qsock) {
            static double bucket_t;
            static int bucket_n;
            NetInfo in;
            if (now_s() - bucket_t >= 1.0) bucket_t = now_s(), bucket_n = 0;
            if (++bucket_n > 20) return;
            if (now_s() - said_t >= 1.0) {
                said_t = now_s();
                addr_text(from, a, sizeof(a));
                say("net: list: a query of protocol %d (this one %d) from %s: answered with this server's information", h.version, NET_PROTOCOL, a);
            }
            build_si();
            in.nonce = 0;
            in.si = g_si;
            send_bare(sock, from, NET_INFO, pl, net_write_info(pl, NET_PAYLOAD, &in));
        }
        return;
    }
    if (off < 0) return;
    if (h.type == NET_QUERY && g_role == NET_ROLE_HOST) {
        static double bucket_t;
        static int bucket_n;
        NetQuery q;
        NetInfo in;
        if (!net_read_query(d + off, h.len, &q)) return;
        rdv_reached(from, 0);
        /* At most 20 answers a second in all: a query with a forged sender reflects little. */
        if (now_s() - bucket_t >= 1.0) bucket_t = now_s(), bucket_n = 0;
        if (++bucket_n > 20) return;
        build_si();
        in.nonce = q.nonce;
        in.si = g_si;
        send_bare(sock, from, NET_INFO, pl, net_write_info(pl, NET_PAYLOAD, &in));
        if ((q.ask & NET_ASK_USED) && used_on() && sock == g_qsock) {
            /* protocol 19: its cars in use after its information, each part counted in the same 20 a second */
            static NetUsedCar car[NET_USED_MAX];
            int n = used_build(car), parts = n > 0 ? (n + NET_USED_PART - 1) / NET_USED_PART : 1;
            if (bucket_n + parts > 20) return;
            bucket_n += parts;
            used_parts(car, n, q.nonce, 0, sock, from);
        }
    } else if (h.type == NET_USED && sock == g_lsock) {
        /* protocol 19: the cars in use of the row the Join page asked (its query's nonce, its server's address) */
        NetUsed u;
        if (!net_read_used(d + off, h.len, &u)) return;
        if (g_role != NET_ROLE_NONE || !g_ucl.nonce || u.nonce != g_ucl.nonce || !addr_eq(from, &g_ucl.from)) return;
        used_in(&u);
    } else if (h.type == NET_INFO) {
        NetInfo in;
        int k, source = LQ_LAN, fresh, way = LW_DIRECT, queued;
        double sent = g_list_sent, t0 = 0;
        if (!net_read_info(d + off, h.len, &in) || in.nonce != g_list_nonce) return;
        queued = lq_take(from, &source, &sent, &way, &t0);
        /* the list's filter of the platforms (~Accept Platforms of the server): this machine is a PC */
        if (!(in.si.bits & NET_SI_ACCEPT_PC)) {
            say("net: list: \"%s\" not shown: it does not take the PC", in.si.name);
            return;
        }
        if (own_server(in.si.sid, in.si.key)) {
            /* this machine's own server, the one it runs (its identifier) or another under its key: never offered (nor
               remembered among the servers seen). The game never shows a host his own server (spec_multijoueur 8.8.1:
               his JOIN tab opens the monitor), and it cannot be joined. */
            static double said;
            if (now_s() - said > 10.0) {
                char a[64];
                addr_text(from, a, sizeof(a));
                say("net: list: \"%s\" at %s is %s: not shown", in.si.name, a,
                    own_server(in.si.sid, in.si.key) == 1 ? "this machine's own server (its identifier)" : "another server of this machine (its host key)");
                said = now_s();
            }
            return;
        }
        for (k = 0; k < g_list_n && !(na_host_eq(&g_list[k].qaddr, from) && g_list[k].si.game_port == in.si.game_port) &&
                    !(sid_set(in.si.sid) && memcmp(g_list[k].si.sid, in.si.sid, 8) == 0);
             k++) {
        }
        /* the same server in the other family (its identifier): kept as the row's other way; IPv6 first when both
           answered (docs/MULTIPLAYER.md, "Step 4: IPv6") */
        if (k < g_list_n && g_list[k].qaddr.v6 != from->v6 && sid_set(in.si.sid) && memcmp(g_list[k].si.sid, in.si.sid, 8) == 0) {
            if (!from->v6) {
                /* an IPv4 answer of a row IPv6 already has: its IPv4 way kept for a join that IPv6 does not take */
                int said = g_list[k].alt.port != 0;
                g_list[k].alt = *from;
                g_list[k].alt.port = in.si.public_port ? in.si.public_port : in.si.game_port;
                g_list[k].alt_q = *from;
                if (queued) g_list[k].alt_way = way;
                if (way == LW_RDV) netfind_rdv_stop(from);
                netfind_seen(from, now_s());
                if (!said) say("net: ipv6: \"%s\" answers in IPv4 too (%s), shown once: IPv6 first", in.si.name, way_text(way, in.si.way));
                return;
            }
            /* an IPv6 answer of a row IPv4 had: the row becomes IPv6's, IPv4's kept as the other way */
            g_list[k].alt = g_list[k].addr;
            g_list[k].alt_q = g_list[k].qaddr;
            g_list[k].alt_way = g_list[k].way;
            g_list[k].way = way;
            say("net: ipv6: \"%s\" answers in IPv6 too, shown once: IPv6 first, IPv4 kept", in.si.name);
        }
        fresh = k == g_list_n;
        if (k == g_list_n) {
            if (g_list_n >= LIST_MAX) return;
            g_list_n++;
            g_list[k].source = source;
            g_list[k].way = way;
            g_list[k].kept = now_s();
            memset(&g_list[k].alt, 0, sizeof(g_list[k].alt));
        } else if (!queued) {
            /* a punched entry's keepalive, or a late answer: the entry keeps where it came from and how */
            source = g_list[k].source;
            way = g_list[k].way;
            g_list[k].kept = now_s();
        } else if (way > g_list[k].way) {
            g_list[k].way = way;
        }
        /* the rendezvous asked for it is over: it answered */
        if (way == LW_RDV) netfind_rdv_stop(from);
        if (!fresh && g_list[k].pend_t > 0) {
            char a[64];
            addr_text(from, a, sizeof(a));
            say("net: list: \"%s\" at %s answers now, %.1f s after its signed record showed it (%s)", in.si.name, a, now_s() - g_list[k].pend_t,
                way_text(way, in.si.way));
            if (way == LW_RDV) g_list_rdv_n++;
        }
        g_list[k].pend_t = 0;
        g_list[k].si = in.si;
        g_list[k].addr = *from;
        g_list[k].addr.port = in.si.game_port;
        g_list[k].qaddr = *from;
        g_list[k].version = NET_PROTOCOL;
        if (queued || fresh) g_list[k].ping = (int)((now_s() - sent) * 1000.0 + 0.5);
        memset(&g_list[k].via, 0, sizeof(g_list[k].via));
        {
            /* found through the Internet: joined at its session port as the Internet sees it; an introduced server at the
               address its introducer saw, through the same introducer; a server answering directly helps the hosting
               tests of others */
            PlatAddr via, game;
            int internet = source == LQ_DHT || source == LQ_ANY || source == LQ_SEEN || source == LQ_TYPED || source == LQ_BOOKMARK ||
                           source == LQ_MET;
            if (introduced_of(from, &via, &game)) {
                g_list[k].via = via;
                if (game.port) g_list[k].addr = game;
            } else {
                /* (the session's public port is its family's: IPv4's router or NAT, IPv6's firewall on a test's loopback) */
                uint16_t pub = from->v6 ? in.si.public_port6 : in.si.public_port;
                if (internet && pub) g_list[k].addr.port = pub;
                /* (a server behind a router that lets nobody in introduces nobody) */
                if (internet && way == LW_DIRECT && in.si.way != NET_WAY_CLOSED) introducer_add(from);
            }
        }
        netfind_seen(from, now_s());
        if (fresh) {
            char a[64];
            addr_text(&g_list[k].addr, a, sizeof(a));
            say("net: list: \"%s\" at %s, %s, %s, %d/%d players, ping %d ms, from %s%s; reached %s, %.1f s after the list opened", in.si.name, a,
                in.si.track, in.si.rfm, in.si.players, in.si.max_players, g_list[k].ping, k_lq_name[g_list[k].source],
                memcmp(in.si.identity, g_identity, 32) == 0 ? "" : " (another version)", way_text(way, in.si.way),
                g_list_t0 > 0 ? now_s() - g_list_t0 : 0.0);
            if (way == LW_RDV && t0 > 0)
                say("net: punch: \"%s\" reached by the rendezvous through the DHT %.1f s after it was first asked (no introducer, no relay)", in.si.name,
                    now_s() - t0);
            if (way == LW_RDV) g_list_rdv_n++;
            else if (way == LW_INTRO) g_list_intro_n++;
        }
        list_shown(k);
    }
}

/* ---- the Internet list (docs/MULTIPLAYER.md, step 4; netfind.h) ---- */

/* The socket the DHT's node uses: a server's query socket, else the list's. */
static void list_socket(void);
static int dht_socket(void) {
    if (g_role == NET_ROLE_HOST && g_qsock >= 0) return g_qsock;
    list_socket();
    return g_lsock;
}

static void find_send(const PlatAddr *to, const uint8_t *d, int n) {
    /* a test run: nothing outside the loopback, whatever asks */
    if (g_loop_only && !na_loopback(to)) return;
    send_raw(dht_socket(), to, d, n);
}

static void list_query(const PlatAddr *q, int source);

static void find_server(const PlatAddr *q, int source) {
    list_query(q, source == NETFIND_CACHE ? LQ_SEEN : source == NETFIND_ANY ? LQ_ANY : source == NETFIND_MET ? LQ_MET : LQ_DHT);
}

/* A server: a datagram towards a player met (netfind.h), from its query socket (the one that player's list asks). */
static void nat_send(int sock, const PlatAddr *to, const NetNat *m);
static void find_punch(const PlatAddr *to) {
    NetNat p;
    if (g_role != NET_ROLE_HOST || g_qsock < 0 || !addr_usable(to)) return;
    memset(&p, 0, sizeof(p));
    p.kind = NET_NAT_PUNCH;
    nat_send(g_qsock, to, &p);
}

static void find_log(const char *line) {
    say("%s", line);
}

static void find_introducer(const PlatAddr *q);
static void find_record(const PlatAddr *q, const NetFindRec *r);

/* The DHT's node started, once, when the multiplayer is first used (the list, a server): the port choice ~Internet
   List; a test run: on the loopback only, its stand-ins for the public nodes ("mpdhtboot="). */
static void internet_start(void) {
    NetFindIo io;
    if (netfind_running() || !port_on(PORT_INTERNET_LIST) || !plat_net_available()) return;
    identity_make();
    memset(&io, 0, sizeof(io));
    io.send = find_send;
    io.server = find_server;
    io.introducer = find_introducer;
    io.log = find_log;
    io.rendezvous = rdv_found;
    io.punch = find_punch;
    io.record = find_record;
    if (g_loop_only) na_set_loopback(&g_bind, 0);
    if (dht_socket() < 0) return;
    {
        /* the IPv6 node only where the machine has a global IPv6 address (a test run: the loopback's) */
        int fam = plat_udp_families(dht_socket());
        PlatAddr g6, l6;
        if ((fam & 2) && !g_loop_only && !plat_net_gateway6(&g6, &l6)) {
            fam &= 1;
            say("net: ipv6: this machine has no global IPv6 address: the DHT in IPv4 alone");
        }
        netfind_start(&io, g_identity, NET_PROTOCOL, g_loop_only, g_test_boot, fam, now_s());
    }
}

/* The first server shown after the list opened: the time it took and where its address came from (the measure of
   docs/MULTIPLAYER.md's "Filling the list"). */
static void list_shown(int k) {
    if (g_list_first || g_list_t0 <= 0) return;
    g_list_first = 1;
    say("net: list: the first server shown %.0f ms after the list opened (its address from %s)", (now_s() - g_list_t0) * 1000.0,
        k_lq_name[g_list[k].source]);
}

/* An answer's address taken off the queue: where it came from and when it was asked. */
static int lq_take(const PlatAddr *from, int *source, double *sent, int *way, double *t0) {
    int k;
    for (k = 0; k < g_lq_n; k++) {
        if (!addr_eq(&g_lq[k].a, from)) continue;
        *source = g_lq[k].source;
        if (g_lq[k].sent > 0) *sent = g_lq[k].sent;
        if (way) *way = g_lq[k].way;
        if (t0) *t0 = g_lq[k].t0;
        g_lq[k] = g_lq[--g_lq_n];
        return 1;
    }
    return 0;
}

static void list_query(const PlatAddr *q, int source) {
    int k;
    if (g_loop_only && !na_loopback(q)) return;
    for (k = 0; k < g_list_n; k++) {
        if (addr_eq(&g_list[k].qaddr, q)) return;
    }
    for (k = 0; k < g_lq_n; k++) {
        if (addr_eq(&g_lq[k].a, q)) return;
    }
    if (g_lq_n >= LQ_MAX) return;
    g_lq[g_lq_n].a = *q;
    g_lq[g_lq_n].source = source;
    g_lq[g_lq_n].intro = 0;
    g_lq[g_lq_n].tries = 0;
    g_lq[g_lq_n].sent = 0;
    g_lq[g_lq_n].way = LW_DIRECT;
    g_lq[g_lq_n].t0 = 0;
    g_lq[g_lq_n].rdv_t0 = 0;
    g_lq[g_lq_n].rec_ok = 0;
    g_lq_n++;
    /* An address of the Internet: its signed record looked up at once (shown as soon as it is tied to it, whether it
       answers directly or not), and its rendezvous begun at once beside its direct queries (the user's request of 2
       December 2026: the list within 10 s; the way open before the click): this machine's address stored under its key
       now (an address of the DHT once proven), nothing sent to it but its direct queries until it is proven. */
    if (source != LQ_LAN && netfind_running() && addr_usable(q)) {
        netfind_server_probe(q, now_s());
        if (port_on(PORT_DHT_RENDEZVOUS)) {
            PlatAddr me;
            int lport = g_lsock >= 0 && plat_udp_local(g_lsock, &me) == 0 ? me.port : 0;
            netfind_rdv_ask(q, lport, source == LQ_DHT || source == LQ_ANY, now_s());
        }
    }
}

/* A server's signed record found and tied to its address (netfind.h): shown at once with its information, reached by a
   rendezvous meanwhile ("rendezvous, connecting"); its queries go on (it is proven). */
static void find_record(const PlatAddr *q, const NetFindRec *r) {
    int k, j;
    char a[64];
    for (k = 0; k < g_lq_n; k++) {
        if (addr_eq(&g_lq[k].a, q)) g_lq[k].rec_ok = 1;
    }
    if (port_on(PORT_DHT_RENDEZVOUS)) {
        /* its rendezvous, proven by its record (begun now when no place was free at the list's opening) */
        PlatAddr me;
        int lport = g_lsock >= 0 && plat_udp_local(g_lsock, &me) == 0 ? me.port : 0;
        netfind_rdv_ask(q, lport, 0, now_s());
    }
    for (k = 0; k < g_list_n; k++) {
        if (addr_eq(&g_list[k].qaddr, q) || (sid_set(r->sid) && memcmp(g_list[k].si.sid, r->sid, 8) == 0)) return;
    }
    if (g_list_n >= LIST_MAX || r->protocol <= 0) return;
    if (own_server(r->sid, r->key)) {
        /* this machine's own server's record (the one it runs answers by itself; an old one is never offered) */
        addr_text(q, a, sizeof(a));
        say("net: list: the signed record at %s is this machine's own server's: not shown from it", a);
        return;
    }
    k = g_list_n++;
    memset(&g_list[k], 0, sizeof(g_list[k]));
    str_copy(g_list[k].si.name, sizeof(g_list[k].si.name), r->name);
    str_copy(g_list[k].si.track, sizeof(g_list[k].si.track), r->track);
    str_copy(g_list[k].si.rfm, sizeof(g_list[k].si.rfm), r->rfm);
    g_list[k].si.max_players = (uint8_t)r->max;
    g_list[k].si.players = (uint8_t)r->players;
    g_list[k].si.game_port = (uint16_t)(r->gport > 1024 ? r->gport : 1025);
    g_list[k].si.way = (uint8_t)r->way;
    g_list[k].si.bits = NET_SI_ACCEPT_PC;
    g_list[k].si.ses_n = 1;
    memcpy(g_list[k].si.sid, r->sid, 8);
    memcpy(g_list[k].si.key, r->key, 32);
    /* (its record is under this network identity's key: another identity's server has another record) */
    if (r->protocol == NET_PROTOCOL) memcpy(g_list[k].si.identity, g_identity, 32);
    g_list[k].version = r->protocol;
    g_list[k].addr = *q;
    g_list[k].addr.port = (unsigned short)(r->gport ? r->gport : q->port + 100);
    g_list[k].qaddr = *q;
    g_list[k].way = LW_RDV;
    g_list[k].kept = now_s();
    g_list[k].pend_t = now_s();
    g_list[k].source = LQ_DHT;
    for (j = 0; j < g_lq_n; j++) {
        if (addr_eq(&g_lq[j].a, q)) g_list[k].source = g_lq[j].source;
    }
    addr_text(q, a, sizeof(a));
    say("net: list: \"%s\" at %s, %s, %s, %d/%d players, from its signed record (BEP 44, tied to its address) %.1f s after the list "
        "opened; reached by a rendezvous (connecting)",
        r->name, a, r->track, r->rfm, r->players, r->max, g_list_t0 > 0 ? now_s() - g_list_t0 : 0.0);
    list_shown(k);
}

/* An address of the Internet (the DHT, the servers seen, one typed, a favourite) that a rendezvous through the DHT can
   reach: the node runs, ~DHT Rendezvous. */
static int rdv_can(int k) {
    return port_on(PORT_DHT_RENDEZVOUS) && netfind_running() && g_lq[k].source != LQ_LAN && addr_usable(&g_lq[k].a);
}

/* The reason an address of the list was not reached by any way (log and list): this machine's router, as the DHT's nodes
   see it, keeps one port for every address or not. */
static void lq_failed(int k, double now) {
    char a[64];
    addr_text(&g_lq[k].a, a, sizeof(a));
    if (g_lq[k].way == LW_DIRECT) {
        say("net: list: %s (from %s) did not answer", a, k_lq_name[g_lq[k].source]);
    } else {
        say("net: list: %s (from %s) did not answer: not directly (3 tries), %s%s; %s", a, k_lq_name[g_lq[k].source],
            g_lq[k].rdv_t0 > 0 ? "not by the rendezvous through the DHT (150 s)" : "no rendezvous through the DHT",
            g_lq[k].way == LW_INTRO ? ", not through the introducers" : "",
            netfind_ports_vary() ? "this machine's router gives another port to each address it sends to (a symmetric NAT): no hole punching "
                                   "gets through it; a server whose router opened its ports (or forwarded by hand) can still be joined"
                                 : "this machine's router keeps its port (as the DHT's nodes see it): the server's router changes its ports or "
                                   "lets nothing in, or the server is gone");
    }
    (void)now;
    if (g_lq[k].source >= LQ_DHT) g_unreach_n++;
    netfind_rdv_stop(&g_lq[k].a);
    g_lq[k] = g_lq[--g_lq_n];
}

/* The queue's queries: at most Concurrent Server Updates in flight (the game's larger of it and three times the declared
   download, sub_538AC0: no declared connection, ~MP Net Rate), 65535 at most; each asked again after a second, given up
   after three. */
static void list_queue_frame(double now) {
    int k, flying = 0, limit;
    float csu = net_option("Concurrent Server Updates", 400);
    NetQuery q = {0, 0};
    uint8_t pl[NET_PAYLOAD];
    int n;
    if (!g_lq_n && !g_list_n) return;
    limit = (int)csu;
    if (limit > 65535) limit = 65535;
    for (k = 0; k < g_lq_n; k++) flying += g_lq[k].sent > 0 && now - g_lq[k].sent < 1.0;
    if (!g_list_nonce) plat_random(&g_list_nonce, sizeof(g_list_nonce));
    q.nonce = g_list_nonce;
    n = net_write_query(pl, NET_PAYLOAD, &q);
    list_socket();
    for (k = 0; k < g_lq_n;) {
        char a[64];
        if (g_lq[k].way == LW_RDV) {
            /* the rendezvous through the DHT: the query sent again every half second while the server reads its key and
               opens its router's way towards this machine (its punches and these queries cross); RDV_LIST_TIME at
               most, then the introducers, the last way. An address of the DHT never answered: nothing sent to it until
               it is proven a server of the port, RDV_PROOF_TIME at most (a stranger, or an address a lying node gave,
               gets no datagram from the list beyond its three direct queries) */
            int proven = g_lq[k].rec_ok ? 1 : netfind_rdv_proven(&g_lq[k].a);
            if (proven == 0 && now - g_lq[k].rdv_t0 > RDV_PROOF_TIME) {
                addr_text(&g_lq[k].a, a, sizeof(a));
                say("net: list: %s (from %s) left out: not proven a server of the port (its own address not under its rendezvous key in "
                    "the DHT within %.0f s): a stranger, an address a node made up, or a server gone",
                    a, k_lq_name[g_lq[k].source], RDV_PROOF_TIME);
                g_unproven_n++;
                netfind_rdv_stop(&g_lq[k].a);
                g_lq[k] = g_lq[--g_lq_n];
                continue;
            }
            if (proven == 0) {
                /* (its three direct queries still sent meanwhile, a second apart: a server that lost the first one) */
                if (g_lq[k].tries < 3 && now - g_lq[k].sent >= 1.0) {
                    send_bare(g_lsock, &g_lq[k].a, NET_QUERY, pl, n);
                    g_lq[k].sent = now;
                    g_lq[k].tries++;
                    g_list_sent = now;
                }
                k++;
                continue;
            }
            if (now - g_lq[k].rdv_t0 > RDV_LIST_TIME) {
                netfind_rdv_stop(&g_lq[k].a);
                addr_text(&g_lq[k].a, a, sizeof(a));
                if (g_lq[k].source >= LQ_SEEN && intro_ask(g_lsock, 0, &g_lq[k].a)) {
                    say("net: list: %s (from %s) did not answer the rendezvous through the DHT either: asked through %d introducer(s)", a,
                        k_lq_name[g_lq[k].source], g_introducer_n < 4 ? g_introducer_n : 4);
                    g_lq[k].way = LW_INTRO;
                    g_lq[k].intro = 1;
                    g_lq[k].tries = 0;
                    g_lq[k].sent = now;
                    k++;
                    continue;
                }
                lq_failed(k, now);
                continue;
            }
            if (now - g_lq[k].sent >= 0.5) {
                send_bare(g_lsock, &g_lq[k].a, NET_QUERY, pl, n);
                g_lq[k].sent = now;
                g_list_sent = now;
            }
            k++;
            continue;
        }
        /* an address from the Internet that did not answer its first query within a second: a rendezvous through the
           DHT at once (its queries go on within it, every half second), then the introducers (hole punching, step 4);
           an address that a rendezvous cannot take: three direct queries first */
        if (g_lq[k].sent > 0 && now - g_lq[k].sent >= 1.0 && (g_lq[k].tries >= 3 || (g_lq[k].way == LW_DIRECT && rdv_can(k)))) {
            addr_text(&g_lq[k].a, a, sizeof(a));
            if (g_lq[k].way == LW_DIRECT && rdv_can(k)) {
                PlatAddr me;
                int lport = plat_udp_local(g_lsock, &me) == 0 ? me.port : 0;
                /* (an address of the DHT needs its proof first; the servers already seen, the favourites, the addresses
                   typed, the players met are the player's own) */
                int need = g_lq[k].source == LQ_DHT || g_lq[k].source == LQ_ANY;
                if (netfind_rdv_ask(&g_lq[k].a, lport, need, now)) {
                    say("net: punch: %s (from %s) did not answer directly: a rendezvous through the DHT (%sthis machine's address announced "
                        "under the server's key, again every 10 s; 150 s at most)",
                        a, k_lq_name[g_lq[k].source], need ? "its proof looked for under its key first, then " : "");
                    g_lq[k].way = LW_RDV;
                    g_lq[k].rdv_t0 = now;
                    k++;
                    continue;
                }
            }
            if (g_lq[k].tries < 3) {
                /* (no rendezvous free yet: its three direct queries first, the rendezvous asked again after each) */
                goto direct;
            }
            if (!g_lq[k].intro && g_lq[k].source >= LQ_SEEN && intro_ask(g_lsock, 0, &g_lq[k].a)) {
                say("net: list: %s (from %s) did not answer: asked through %d introducer(s)", a, k_lq_name[g_lq[k].source],
                    g_introducer_n < 4 ? g_introducer_n : 4);
                g_lq[k].way = LW_INTRO;
                g_lq[k].intro = 1;
                g_lq[k].tries = 0;
                g_lq[k].sent = now;
                k++;
                continue;
            }
            lq_failed(k, now);
            continue;
        }
    direct:
        if (flying < limit && (g_lq[k].sent <= 0 || now - g_lq[k].sent >= 1.0)) {
            send_bare(g_lsock, &g_lq[k].a, NET_QUERY, pl, n);
            if (g_lq[k].t0 <= 0) g_lq[k].t0 = now;
            g_lq[k].sent = now;
            g_lq[k].tries++;
            g_list_sent = now;
            flying++;
        }
        k++;
    }
    /* The list's punched ways kept open while the player looks at the list (~NAT Keepalive): their query ports asked
       again (their answers refresh the rows). */
    if (g_role == NET_ROLE_NONE) {
        double every = port_value(PORT_NAT_KEEPALIVE);
        if (every < 5.0) every = 5.0;
        for (k = 0; k < g_list_n; k++) {
            if ((g_list[k].way == LW_DIRECT && (!g_list[k].alt.port || g_list[k].alt_way == LW_DIRECT)) || now - g_list[k].kept < every) continue;
            g_list[k].kept = now;
            if (g_list[k].way != LW_DIRECT) send_bare(g_lsock, &g_list[k].qaddr, NET_QUERY, pl, n);
            /* (the same server's other family, punched too) */
            if (g_list[k].alt.port && g_list[k].alt_way != LW_DIRECT) send_bare(g_lsock, &g_list[k].alt_q, NET_QUERY, pl, n);
        }
    }
}

/* The server list refreshed (the JOIN tab, Refresh; spec_multijoueur 3.2): the game starts its Internet update
   (Multiplayer Enum Type 1) or its LAN update (0), sub_535950. The port's Internet update is the DHT's (~Internet List):
   the servers already seen asked at once, every shard and the key of every version looked up, the LAN and the
   favourites asked at the same time. */
#define BOOK_MAX 64
static NetBookmark g_book[BOOK_MAX];
static int g_book_n;

/* ---- the Internet's ways in (docs/MULTIPLAYER.md, step 4, "Home routers"): the router, the hosting test, the
   introductions of hole punching ---- */

/* A test run's simulated routers (tools/natsim.py, on the loopback): "mpnat=127.0.0.1:P" puts every datagram of this
   machine through the simulated NAT at P (its destination in a 6-byte prefix) and takes only what comes from it (the
   true sender in the prefix): the machine is behind it as behind a home router; "mpgateway=127.0.0.1:P" is the default
   gateway netgate.h asks (SSDP at P, PCP / NAT-PMP at P + 1). */
static PlatAddr g_nat;
static int g_nat_on;
static char g_test_gateway[40], g_test_gateway6[64];
static int g_test_router = -1, g_test_reach;

/* Every datagram of the session, the list, the DHT and the hosting test goes out here: a test run sends nothing outside
   the loopback, whatever asks (1 December 2026: the router's client, netgate.c, has its own guard, netgate_loopback_only). */
static int nat_wrap_send(int sock, const PlatAddr *to, const uint8_t *d, int n) {
    uint8_t w[1500];
    int l = na_len(to);
    PlatAddr ctl = g_nat;
    if (g_loop_only && !na_loopback(to)) {
        static int said;
        char a[64];
        na_text(to, a, sizeof(a));
        if (said++ < 5) say("net: a test run: a datagram to %s not sent (the loopback only)", a);
        return -1;
    }
    if (!g_nat_on || n > (int)sizeof(w) - 19) return plat_udp_send(sock, to, d, n);
    /* [4 or 6][the address][the port, big-endian] then the datagram, to the NAT's control port of the destination's
       family (tools/natsim.py) */
    w[0] = (uint8_t)(to->v6 ? 6 : 4);
    memcpy(w + 1, to->ip, (size_t)l);
    w[1 + l] = (uint8_t)(to->port >> 8);
    w[2 + l] = (uint8_t)to->port;
    memcpy(w + 3 + l, d, (size_t)n);
    na_set_loopback(&ctl, to->v6);
    ctl.port = g_nat.port;
    return plat_udp_send(sock, &ctl, w, n + 3 + l);
}

/* A datagram of a socket: behind the simulated NAT, only what it forwards (its true sender put back). */
static int net_recv(int sock, PlatAddr *from, uint8_t *d, int cap) {
    int n, guard;
    for (guard = 0; guard < 64; guard++) {
        int l;
        n = plat_udp_recv(sock, from, d, cap);
        if (n <= 0 || !g_nat_on) return n;
        /* a datagram that did not come through the router (its control port, either family): dropped */
        if (!na_loopback(from) || from->port != g_nat.port || n < 7 || (d[0] != 4 && d[0] != 6)) continue;
        l = d[0] == 6 ? 16 : 4;
        if (n < 3 + l) continue;
        memset(from, 0, sizeof(*from));
        from->v6 = (unsigned char)(d[0] == 6);
        memcpy(from->ip, d + 1, (size_t)l);
        from->port = (unsigned short)((d[1 + l] << 8) | d[2 + l]);
        memmove(d, d + 3 + l, (size_t)(n - 3 - l));
        return n - 3 - l;
    }
    return 0;
}

/* The hosting test (the game's Hosting Test, sub_529A30: its matchmaker connected back to the host's ports; the port: a
   reachable port node is asked to send to them). States: 0 none, 1 asking, 2 reachable, 3 not reachable, 4 unknown. */
static int g_rsock = -1, g_reach, g_reach_page, g_reach_acks, g_reach_got[2], g_reach_helpers;
/* IPv6's (docs/MULTIPLAYER.md, "Step 4: IPv6"): the probes that came over IPv6, the IPv6 nodes that answered, how many
   were asked; its outcome g_reach6 (2 reachable, 3 not, 4 unknown). */
static int g_reach_got6[2], g_reach_acks6, g_reach_helpers6;
static uint32_t g_reach_nonce;
static double g_reach_t0, g_reach_t, g_reach_first_ack;
static PlatAddr g_reach_helper[4];
static unsigned short g_reach_port[2];
/* The router's mapping of this server (netgate.h): asked once at its opening when ~Router Port is on. */
static int g_gate_asked, g_gate_done;
/* An introducer's registrations (a server that cannot be reached keeps one with it), and their limits. */
#define REG_MAX 64
static struct {
    uint32_t id;
    PlatAddr q, g;
    double t;
} g_reg[REG_MAX];
static int g_reg_n;
/* A server that cannot be reached: its introducers and its registration. */
static PlatAddr g_my_intro[3];
static int g_my_intro_n, g_registered;
static uint32_t g_reg_id;
static double g_reg_t;
static unsigned short g_seen_game_port; /* its session port as an introducer saw it */
/* The introducers known (the DHT's introducers' key, reachable servers) and the list's introductions. */
#define INTRO_KNOWN 16
static PlatAddr g_introducer[INTRO_KNOWN];
static int g_introducer_n;
static double g_intro_rate_t;
static int g_intro_rate_n;
/* A join through an introduction: the introducer, the server's query address; asked again each second. */
static PlatAddr g_join_via, g_join_target;
static int g_join_intro, g_join_intro_n;
static double g_join_intro_t;
/* The list's introductions answered: the server's query address, its introducer, its session address as seen. */
static struct {
    PlatAddr q, via, game;
} g_introduced[16];
static int g_introduced_n;
/* The Hosting Test of the network settings without a server: the two ports opened for the test only. */
static int g_tsock[2] = {-1, -1};

static int introduced_of(const PlatAddr *q, PlatAddr *via, PlatAddr *game) {
    int k;
    for (k = 0; k < g_introduced_n; k++) {
        if (addr_eq(&g_introduced[k].q, q)) {
            *via = g_introduced[k].via;
            *game = g_introduced[k].game;
            return 1;
        }
    }
    return 0;
}

static void nat_send(int sock, const PlatAddr *to, const NetNat *m) {
    uint8_t pl[NET_PAYLOAD];
    int n = net_write_nat(pl, NET_PAYLOAD, m);
    if (n > 0) send_bare(sock, to, NET_NAT, pl, n);
}

/* A NAT message's address a (b 0) or b (b 1), with its family (protocol 10). */
static void nat_put(NetNat *m, int b, const PlatAddr *a) {
    memcpy(b ? m->b_ip : m->a_ip, a->ip, 16);
    if (b) m->b_v6 = a->v6, m->b_port = a->port;
    else m->a_v6 = a->v6, m->a_port = a->port;
}

static void nat_get(const NetNat *m, int b, PlatAddr *a) {
    memset(a, 0, sizeof(*a));
    a->v6 = b ? m->b_v6 : m->a_v6;
    memcpy(a->ip, b ? m->b_ip : m->a_ip, (size_t)(a->v6 ? 16 : 4));
    a->port = b ? m->b_port : m->a_port;
}

static int addr_usable(const PlatAddr *a) {
    if (!a->port || na_zero(a)) return 0;
    return g_loop_only ? na_loopback(a) : na_public(a);
}

/* A port node that can be reached (it answered directly): kept as an introducer and a helper of the hosting test. */
static void introducer_add(const PlatAddr *q) {
    int k;
    if (!addr_usable(q)) return;
    for (k = 0; k < g_introducer_n; k++) {
        if (addr_eq(&g_introducer[k], q)) return;
    }
    if (g_introducer_n < INTRO_KNOWN) g_introducer[g_introducer_n++] = *q;
}

static void find_introducer(const PlatAddr *q) {
    introducer_add(q);
}

static int my_query_port(void) {
    PlatAddr a;
    int s = g_qsock >= 0 ? g_qsock : g_tsock[1];
    return s >= 0 && plat_udp_local(s, &a) == 0 ? a.port : 0;
}

static int my_game_port(void) {
    PlatAddr a;
    int s = g_role == NET_ROLE_HOST ? g_sock : g_tsock[0];
    return s >= 0 && plat_udp_local(s, &a) == 0 ? a.port : 0;
}

void net_host_ports(int *game, int *query) {
    int host = g_role == NET_ROLE_HOST;
    if (game) *game = host ? my_game_port() : 0;
    if (query) *query = host ? my_query_port() : 0;
}

/* The network settings' Hosting Test (APP_BUTTON_TESTFIREWALL, spec_multijoueur 3.3): as a server would be, the two ports
   opened (the router asked with ~Router Port), then reached from another port node; the game's three texts. */
void net_hosting_test(void) {
    int k, port = (int)net_option("Port Start", 34397), qport = (int)net_option("Query Port Start", 34297);
    if (g_reach == 1 || !plat_net_available()) return;
    if (g_role == NET_ROLE_HOST) {
        reach_start(1);
        return;
    }
    if (g_role != NET_ROLE_NONE) return;
    internet_start();
    for (k = 0; k < 2; k++) {
        PlatAddr at = g_bind;
        if (g_tsock[k] >= 0) plat_udp_close(g_tsock[k]);
        at.port = (unsigned short)(k ? qport : port);
        g_tsock[k] = plat_udp_open(&at, 0);
    }
    if (g_tsock[0] < 0 || g_tsock[1] < 0) {
        apps_set_message("Could not determine the status of your connection");
        say("net: hosting test: the ports %d and %d cannot be opened here (a server or another program has them)", port, qport);
        return;
    }
    if (port_on(PORT_ROUTER_PORT)) {
        unsigned short ports[2] = {(unsigned short)port, (unsigned short)qport};
        netgate_open(ports, g_test_gateway, v6_on(), g_test_gateway6, gate_log, now_s());
        g_gate_asked = 1;
        g_gate_done = 0;
        g_reach_page = 1;
        return;
    }
    reach_start(1);
}

/* The hosting test begun: the two ports as the Internet should reach them (the router's mapping, else the same numbers:
   a forward made by hand), asked of up to three port nodes from a socket of its own (so that the probes find no way the
   test itself opened). */
static void reach_start(int from_page) {
    PlatAddr any;
    NetGateResult gr;
    int k;
    memset(&any, 0, sizeof(any));
    if (g_loop_only) na_set_loopback(&any, 0);
    if (g_rsock < 0) g_rsock = plat_udp_open(&any, v6_on() ? PLAT_UDP_BOTH : 0);
    netgate_result(&gr);
    g_reach_port[0] = (unsigned short)(gr.state == NETGATE_OPEN ? gr.ext_port[0] : my_game_port());
    g_reach_port[1] = (unsigned short)(gr.state == NETGATE_OPEN ? gr.ext_port[1] : my_query_port());
    plat_random(&g_reach_nonce, sizeof(g_reach_nonce));
    g_reach = 1;
    g_reach_page = from_page;
    g_reach_acks = g_reach_got[0] = g_reach_got[1] = 0;
    g_reach_acks6 = g_reach_got6[0] = g_reach_got6[1] = g_reach_helpers6 = 0;
    g_reach6 = 1;
    g_reach_t0 = now_s();
    g_reach_t = 0;
    g_reach_first_ack = 0;
    g_reach_helpers = 0;
    for (k = 0; k < g_introducer_n && g_reach_helpers < 4; k++) g_reach_helper[g_reach_helpers++] = g_introducer[k];
    if (!g_reach_helpers) netfind_find_introducers(now_s());
    say("net: hosting test: UDP %u and %u to be reached from another Open-rFactor node (%d known)", g_reach_port[0], g_reach_port[1],
        g_reach_helpers);
}

/* Its outcome: the game's texts (sub_529A30). */
static const char *reach_text(int st) {
    return st == 2 ? "Your connection should work with rFactor"
           : st == 3 ? "Please verify that your firewall is setup correctly"
                     : "Could not determine the status of your connection";
}

static void register_frame(double now);

static void reach_done(int st) {
    NetGateResult gr;
    int k, st6, best;
    g_reach = st;
    netgate_result(&gr);
    say("net: hosting test: %s (game port %s, query port %s; %d node(s) answered)%s", reach_text(st), g_reach_got[0] ? "reached" : "not reached",
        g_reach_got[1] ? "reached" : "not reached", g_reach_acks,
        st == 4 ? ": no other Open-rFactor node could be asked" : "");
    /* IPv6's (its own ports: no NAT), from the IPv6 nodes asked; a firewall whose pinholes the router opened is taken at
       its word when no IPv6 node could be asked */
    st6 = g_reach_got6[0] && g_reach_got6[1] ? 2 : g_reach_acks6 ? 3 : 4;
    if (st6 == 4 && gr.state6 == NETGATE_OPEN) st6 = 2;
    g_reach6 = netfind_has_v6() ? st6 : 0;
    if (netfind_has_v6())
        say("net: ipv6: hosting test: %s (game port %s, query port %s; %d IPv6 node(s) answered)%s", reach_text(st6),
            g_reach_got6[0] ? "reached" : "not reached", g_reach_got6[1] ? "reached" : "not reached", g_reach_acks6,
            st6 == 2 && !g_reach_got6[0] ? ": the router opened its IPv6 firewall" : st6 == 4 ? ": no IPv6 node could be asked" : "");
    /* the page: the better of the two families (a client of either reaches the server directly then) */
    best = st == 2 || g_reach6 == 2 ? 2 : st == 3 || g_reach6 == 3 ? 3 : 4;
    if (g_reach_page) apps_set_message(reach_text(best));
    if (g_role != NET_ROLE_HOST) {
        /* the settings' test: its ports and its router's mapping given back */
        for (k = 0; k < 2; k++) {
            if (g_tsock[k] >= 0) plat_udp_close(g_tsock[k]);
            g_tsock[k] = -1;
        }
        netgate_close(now_s());
        return;
    }
    /* A server that can be reached announces its router's ports (or its own, forwarded by hand) and introduces others; one
       that cannot keeps in touch with introducers, its query port announced as the DHT's nodes see it. With no other
       node to ask (the first server around), a router that opened the ports and is not itself behind another NAT is
       taken at its word. */
    if (st == 4 && gr.state == NETGATE_OPEN && !gr.double_nat) {
        say("net: hosting test: no other node to confirm it; the router opened the ports: this server taken as reachable");
        st = g_reach = 2;
    }
    if (st == 2) {
        netfind_announce(1, g_reach_port[1], gr.state == NETGATE_OPEN ? 0 : 1, 1, now_s());
        if (gr.state == NETGATE_OPEN && gr.ext_port[0] != my_game_port()) g_public_port = gr.ext_port[0];
    } else {
        g_registered = 1;
        g_reg_t = 0;
        plat_random(&g_reg_id, sizeof(g_reg_id));
        netfind_find_introducers(now_s());
    }
}

static void reach_frame(double now) {
    int k;
    if (g_reach != 1) return;
    if (!g_reach_helpers) {
        for (k = 0; k < g_introducer_n && g_reach_helpers < 4; k++) g_reach_helper[g_reach_helpers++] = g_introducer[k];
        if (!g_reach_helpers) {
            if (now - g_reach_t0 > 15.0) reach_done(4);
            return;
        }
    }
    if (g_reach_got[0] && g_reach_got[1] && (!g_reach_helpers6 || (g_reach_got6[0] && g_reach_got6[1]))) {
        reach_done(2);
        return;
    }
    if (g_reach_first_ack > 0 && now - g_reach_first_ack > 2.5) {
        reach_done(3);
        return;
    }
    if (now - g_reach_t0 > 15.0) {
        reach_done(g_reach_acks ? 3 : 4);
        return;
    }
    if (now - g_reach_t > 1.0) {
        NetNat m;
        g_reach_t = now;
        memset(&m, 0, sizeof(m));
        m.kind = NET_NAT_REACH_ASK;
        m.nonce = g_reach_nonce;
        g_reach_helpers6 = 0;
        for (k = 0; k < g_reach_helpers; k++) {
            /* an IPv6 node probes this machine's own ports (no NAT in IPv6), an IPv4 one the router's */
            int v6 = g_reach_helper[k].v6;
            m.port[0] = v6 ? (unsigned short)my_game_port() : g_reach_port[0];
            m.port[1] = v6 ? (unsigned short)my_query_port() : g_reach_port[1];
            g_reach_helpers6 += v6;
            if (m.port[0] >= 1025 && m.port[1] >= 1025) nat_send(g_rsock, &g_reach_helper[k], &m);
        }
    }
}

/* A server that cannot be reached: registered with up to three introducers from both its sockets every 20 s (a home
   router keeps a UDP way open about 30 s), so that they can tell it who asks for it. */
static void register_frame(double now) {
    NetNat m;
    int k;
    if (!g_registered || g_role != NET_ROLE_HOST) return;
    if (g_my_intro_n < 3) {
        for (k = 0; k < g_introducer_n && g_my_intro_n < 3; k++) {
            int j;
            for (j = 0; j < g_my_intro_n && !addr_eq(&g_my_intro[j], &g_introducer[k]); j++) {
            }
            if (j == g_my_intro_n) g_my_intro[g_my_intro_n++] = g_introducer[k];
        }
    }
    if (!g_my_intro_n || now - g_reg_t < 20.0) return;
    g_reg_t = now;
    memset(&m, 0, sizeof(m));
    m.kind = NET_NAT_REGISTER;
    m.id = g_reg_id;
    for (k = 0; k < g_my_intro_n; k++) {
        m.which = 0;
        nat_send(g_qsock, &g_my_intro[k], &m);
        m.which = 1;
        nat_send(g_sock, &g_my_intro[k], &m);
    }
}

/* The list's address that did not answer: asked through the introducers known (they tell the server, which opens its
   router's way towards this machine; then the query is sent again). 1 asked. */
static int intro_ask(int sock, int which, const PlatAddr *target) {
    NetNat m;
    int k;
    if (!g_introducer_n) return 0;
    memset(&m, 0, sizeof(m));
    m.kind = NET_NAT_INTRO_ASK;
    m.which = (uint8_t)which;
    plat_random(&m.nonce, sizeof(m.nonce));
    nat_put(&m, 0, target);
    for (k = 0; k < g_introducer_n && k < 4; k++) nat_send(sock, &g_introducer[k], &m);
    return 1;
}

/* A NET_NAT message on one of this machine's sockets (which: 0 the query or list socket, 1 the session's). */
static void nat_in(int sock, int which, const PlatAddr *from, const uint8_t *p, int n) {
    NetNat m, r;
    double now = now_s();
    int k;
    if (!net_read_nat(p, n, &m)) {
        refused(__func__);
        return;
    }
    memset(&r, 0, sizeof(r));
    r.nonce = m.nonce;
    switch (m.kind) {
    case NET_NAT_REACH_ASK: {
        /* a helper: the probes go to the asker's own address only (never another), one test per address every 5 s */
        static struct {
            PlatAddr host;
            double t;
        } last[32];
        static int at;
        PlatAddr to = *from;
        char a[64];
        for (k = 0; k < 32; k++) {
            if (na_host_eq(&last[k].host, from) && now - last[k].t < 5.0) return;
        }
        last[at].host = *from;
        last[at].t = now;
        at = (at + 1) % 32;
        r.kind = NET_NAT_REACH_ACK;
        nat_send(sock, from, &r);
        r.kind = NET_NAT_PROBE;
        for (k = 0; k < 2; k++) {
            to.port = m.port[k];
            nat_send(sock, &to, &r);
        }
        na_host_text(from, a, sizeof(a));
        say("net: hosting test of another node: %s's UDP %u and %u probed", a, m.port[0], m.port[1]);
        return;
    }
    case NET_NAT_REACH_ACK:
        if (g_reach == 1 && m.nonce == g_reach_nonce && sock == g_rsock) {
            if (from->v6) g_reach_acks6++;
            else g_reach_acks++;
            if (g_reach_first_ack <= 0) g_reach_first_ack = now;
        }
        return;
    case NET_NAT_PROBE:
        if (g_reach == 1 && m.nonce == g_reach_nonce) {
            int *got = from->v6 ? g_reach_got6 : g_reach_got;
            if (sock == g_sock || (sock >= 0 && sock == g_tsock[0])) got[0] = 1;
            if (sock == g_qsock || (sock >= 0 && sock == g_tsock[1])) got[1] = 1;
        }
        return;
    case NET_NAT_REGISTER: {
        /* an introducer (a server that can be reached): the registrations kept 60 s, 64 at most */
        int free_k = -1;
        if (g_role != NET_ROLE_HOST || g_reach != 2) return;
        for (k = 0; k < g_reg_n; k++) {
            if (g_reg[k].id == m.id && na_host_eq(&g_reg[k].q, from)) break;
            if (free_k < 0 && now - g_reg[k].t > 60.0) free_k = k;
        }
        if (k == g_reg_n) {
            if (free_k >= 0) k = free_k;
            else if (g_reg_n < REG_MAX) k = g_reg_n++;
            else return;
            memset(&g_reg[k], 0, sizeof(g_reg[k]));
            g_reg[k].id = m.id;
            {
                char a[64];
                na_host_text(from, a, sizeof(a));
                say("net: introducer: a server registered from %s", a);
            }
        }
        if (m.which == 0) g_reg[k].q = *from;
        else g_reg[k].g = *from;
        g_reg[k].t = now;
        r.kind = NET_NAT_REGISTER_ACK;
        r.which = m.which;
        nat_put(&r, 0, from);
        nat_send(sock, from, &r);
        return;
    }
    case NET_NAT_REGISTER_ACK:
        /* the session port as the introducer saw it: the one an introduced client joins */
        if (g_role == NET_ROLE_HOST && m.which == 1 && sock == g_sock && m.a_port && m.a_port != g_seen_game_port) {
            static PlatAddr last_host;
            static unsigned short last_port;
            char a[64];
            /* two introducers that see the same socket under two ports: a NAT that gives a new port to each address
               (symmetric): no introduction can reach this server; said once, and it is no more announced */
            if (g_seen_game_port && !g_symmetric && (!na_host_eq(&last_host, from) || last_port != from->port)) {
                g_symmetric = 1;
                netfind_announce(0, 0, 0, 0, now_s());
                say("net: this server's router gives another port to each address it sends to (a symmetric NAT): it cannot be reached from "
                    "the Internet, even introduced; forward its ports by hand, or let another player host (players on the LAN still can)");
                apps_set_message("Your router changes the port for each address: this server cannot be reached from the Internet");
            }
            last_host = *from;
            last_port = from->port;
            g_seen_game_port = m.a_port;
            if (g_reach != 2) g_public_port = (unsigned short)(m.a_port != my_game_port() ? m.a_port : 0);
            if (!g_symmetric)
                na_host_text(from, a, sizeof(a)), say("net: introducer %s: this server's session port seen as %u", a, m.a_port);
        }
        return;
    case NET_NAT_INTRO_ASK: {
        PlatAddr target;
        if (g_role != NET_ROLE_HOST || g_reach != 2) return;
        if (now - g_intro_rate_t >= 1.0) g_intro_rate_t = now, g_intro_rate_n = 0;
        if (++g_intro_rate_n > 50) return;
        nat_get(&m, 0, &target);
        for (k = 0; k < g_reg_n; k++) {
            if (now - g_reg[k].t <= 60.0 && addr_eq(&g_reg[k].q, &target)) break;
        }
        if (k == g_reg_n || (m.which == 1 && !g_reg[k].g.port)) {
            r.kind = NET_NAT_INTRO_NO;
            nat_send(sock, from, &r);
            return;
        }
        /* the server told where to open its way; the asker told where the server is: addresses only, never traffic.
           Sent from the query socket, which the server's two registrations reached (its router lets only that address
           back in towards either of its sockets). */
        r.kind = NET_NAT_INTRO_PEER;
        r.which = m.which;
        nat_put(&r, 0, from);
        nat_send(g_qsock, m.which ? &g_reg[k].g : &g_reg[k].q, &r);
        r.kind = NET_NAT_INTRO_OK;
        nat_put(&r, 0, &g_reg[k].q);
        nat_put(&r, 1, &g_reg[k].g);
        nat_send(sock, from, &r);
        {
            char a[64], b[64];
            na_host_text(from, a, sizeof(a));
            na_text(&target, b, sizeof(b));
            say("net: introducer: %s introduced to the server at %s (%s)", a, b, m.which ? "its session" : "its list");
        }
        return;
    }
    case NET_NAT_INTRO_PEER: {
        /* this server's introducer: three empty datagrams towards the client, from the socket it asked for */
        PlatAddr to;
        int known = 0;
        for (k = 0; k < g_my_intro_n; k++) known |= na_host_eq(&g_my_intro[k], from);
        if (!known || g_role != NET_ROLE_HOST) return;
        nat_get(&m, 0, &to);
        if (!addr_usable(&to)) return;
        r.kind = NET_NAT_PUNCH;
        for (k = 0; k < 3; k++) nat_send(m.which ? g_sock : g_qsock, &to, &r);
        {
            char a[64];
            na_text(&to, a, sizeof(a));
            say("net: introduced: the way opened towards %s (%s)", a, m.which ? "a join" : "a list");
        }
        return;
    }
    case NET_NAT_INTRO_OK: {
        PlatAddr q, g;
        nat_get(&m, 0, &q);
        nat_get(&m, 1, &g);
        if (!addr_usable(&q)) return;
        if (which == 0) {
            /* the list: the server's query port asked again at once, its introducer kept for the join */
            for (k = 0; k < g_introduced_n && !addr_eq(&g_introduced[k].q, &q); k++) {
            }
            if (k == g_introduced_n && g_introduced_n < 16) g_introduced_n++;
            if (k < 16) {
                g_introduced[k].q = q;
                g_introduced[k].via = *from;
                g_introduced[k].game = g;
            }
            for (k = 0; k < g_lq_n; k++) {
                if (addr_eq(&g_lq[k].a, &q)) {
                    g_lq[k].sent = 0;
                    g_lq[k].tries = 0;
                }
            }
            {
                char a[64], b[64];
                na_text(&q, a, sizeof(a));
                na_host_text(from, b, sizeof(b));
                say("net: list: introduced to %s by %s", a, b);
            }
        }
        return;
    }
    case NET_NAT_RDV_JOIN:
    case NET_NAT_RDV_OK:
        rdv_nat_in(sock, from, &m);
        return;
    case NET_NAT_INTRO_NO:
    case NET_NAT_PUNCH:
    default:
        return;
    }
}

/* The router asked at a server's opening (~Router Port, the creation page's box), then the hosting test. */
static void gate_log(const char *line) {
    say("%s", line);
}

static void ways_frame(double now) {
    int s;
    for (s = 0; s < 3; s++) {
        int sock = s == 0 ? g_rsock : g_tsock[s - 1];
        uint8_t d[1500];
        PlatAddr from;
        int n, guard;
        for (guard = 0; sock >= 0 && guard < 16 && (n = net_recv(sock, &from, d, sizeof(d))) > 0; guard++) {
            NetHeader h;
            int off = net_header_read(d, n, &h);
            if (off >= 0 && h.type == NET_NAT) nat_in(sock, 2, &from, d + off, h.len);
        }
    }
    netgate_frame(now);
    if ((g_role == NET_ROLE_HOST || g_tsock[0] >= 0) && g_gate_asked && !g_gate_done) {
        NetGateResult gr;
        netgate_result(&gr);
        if (gr.state != NETGATE_WORKING) {
            g_gate_done = 1;
            if (gr.state == NETGATE_OPEN && gr.double_nat) say("net: the router opened the ports, but it is behind another NAT: the hosting test decides");
            reach_start(g_role != NET_ROLE_HOST);
        }
    }
    reach_frame(now);
    register_frame(now);
    /* a join through an introduction: asked again each second while the join waits, five times */
    if (g_join_intro && g_join_state == NET_JOIN_TRYING && g_join_intro_n < 5 && now - g_join_intro_t > 1.0) {
        NetNat m;
        g_join_intro_t = now;
        g_join_intro_n++;
        memset(&m, 0, sizeof(m));
        m.kind = NET_NAT_INTRO_ASK;
        m.which = 1;
        nat_put(&m, 0, &g_join_target);
        nat_send(g_sock, &g_join_via, &m);
    }
    rdv_frame(now);
}

/* ---- the rendezvous through the DHT (docs/MULTIPLAYER.md, "Step 4: the rendezvous"; port choice ~DHT Rendezvous) ----
   The author's request of 1 December 2026: play with a friend, each at home, without setting anything (no port to
   forward, no address to type), his box refusing UPnP; the DHT alone, no rendezvous service, no relay, no third player.
   - The list: an address of the Internet list that does not answer directly is a server behind a router that lets
     nobody in (or one that is gone). The client announces its list socket's address (as the DHT's nodes see it: BEP 5's
     implied port) under the server's rendezvous key (netfind.h: the port's name, the network identity, the server's
     query address) and asks the server's query port every half second; the server reads its keys every few seconds
     and, for each address it finds, sends from its query socket towards it (a punch every quarter of a second for 10 s):
     each side's router lets the other's datagrams in once it has sent towards them (UDP hole punching, both at once);
     the client's query passes, the server's answer comes back. 150 s at most (RDV_LIST_TIME), then the introducers.
   - The join: the session's sockets are others (their routers' ways are others). The client's session socket learns its
     address as the Internet sees it from the DHT's nodes (a read-only ping, their BEP 42 "ip": the reflection), tells it
     to the server through the list's way just opened (NAT RDV_JOIN), the server answers with its own session socket's
     address (reflected the same way, again every ~NAT Keepalive seconds, which keeps its router's way) and sends
     towards the client's; the client sends towards the server's and joins there.
   Only addresses pass, never traffic; a server sends only to addresses read under its own key or to the asker's own
   address (RDV_JOIN's address must be the asker's), each series bounded, a few new ones every 10 s at most. A router
   that gives another port to each address it sends to (a symmetric NAT) defeats it: its owner is told so (the DHT's
   nodes see that port change), and the list says the server could not be reached and why. */
#define RDV_TARGETS 32
#define RDV_PUNCH_FOR 10.0
#define RDV_PUNCH_GAP 0.25
static struct {
    PlatAddr a;
    int sock_kind; /* 0 the query socket (a list's way), 1 the session socket (a join's) */
    double t0, until, next;
} g_rdv_tg[RDV_TARGETS];
static int g_rdv_tg_n, g_rdv_new_n, g_rdv_said, g_rdv_sym;
static double g_rdv_new_t;
/* The session socket's address as the Internet sees it, per family (the reflection by the DHT's nodes; [1] IPv6's: its
   own address and port with a firewall and no NAT, another port on a test's loopback): a server's, kept fresh; a
   client's at a join through the rendezvous. */
#define REFL_BATCH 3
#define REFL_ROUNDS 4
#define REFL_TIME 3.0
static struct {
    int state; /* 0 none, 1 asking, 2 known, 3 not known (no node answered) */
    uint32_t tid;
    PlatAddr to[REFL_BATCH * REFL_ROUNDS], seen[3];
    int to_n, got, varies, said_varies, said, sock, rounds, base;
    double t, ask_t;
    PlatAddr result;
} g_refl[2];
/* A client's join through the rendezvous: 0 none, 1 the server asked over the list's way (its session socket's address
   being learnt meanwhile), 2 answered (asked again while the join waits), 3 over (the server answered the join, or the
   rendezvous given up: the join goes on as it is). */
static int g_join_rdv;
static PlatAddr g_join_rdv_q, g_join_rdv_to;
static double g_join_rdv_t, g_join_rdv_ask_t;
static uint32_t g_join_rdv_nonce;
/* A join's other way (the same server in IPv4 when IPv6 was tried first; port 0 none), its query address and how the list
   reached it: tried once the first one did not answer (docs/MULTIPLAYER.md, "Step 4: IPv6"). */
static PlatAddr g_join_alt, g_join_alt_q;
static int g_join_alt_way, g_join_alt_tried;

static void rdv_reset(void) {
    g_rdv_tg_n = 0;
    g_rdv_sym = 0;
    memset(g_refl, 0, sizeof(g_refl));
    g_join_rdv = 0;
    memset(&g_join_alt, 0, sizeof(g_join_alt));
    g_join_alt_tried = 0;
    netfind_rdv_serve(0, 0, now_s());
}

static const char *way_text(int way, int si_way) {
    if (way == LW_RDV) return "by a rendezvous through the DHT (hole punching)";
    if (way == LW_INTRO) return "through an introducer (hole punching)";
    return si_way == NET_WAY_ROUTER ? "directly, at the port its router opened" : si_way == NET_WAY_CLOSED ? "directly (its router lets this machine in)" : "directly";
}

/* A series of punches towards an address, from the query or the session socket: one per address and socket at a time,
   again only a minute after the last began (an address stays under the key half an hour), none once it reached this
   server (rdv_reached); 8 new series every 10 s at most (a flood of false addresses under the key costs little). 1
   begun. */
static int rdv_target(const PlatAddr *a, int sock_kind, double now) {
    int k, free_k = -1;
    if (!addr_usable(a)) return 0;
    for (k = 0; k < g_rdv_tg_n; k++) {
        if (addr_eq(&g_rdv_tg[k].a, a) && g_rdv_tg[k].sock_kind == sock_kind) {
            if (now < g_rdv_tg[k].until || now - g_rdv_tg[k].t0 < 60.0) return 0;
            free_k = k;
            break;
        }
        if (free_k < 0 && now > g_rdv_tg[k].until && now - g_rdv_tg[k].t0 >= 60.0) free_k = k;
    }
    if (now - g_rdv_new_t > 10.0) g_rdv_new_t = now, g_rdv_new_n = 0;
    if (g_rdv_new_n >= 8) return 0;
    if (free_k < 0) {
        if (g_rdv_tg_n >= RDV_TARGETS) return 0;
        free_k = g_rdv_tg_n++;
    }
    g_rdv_new_n++;
    g_rdv_tg[free_k].a = *a;
    g_rdv_tg[free_k].sock_kind = sock_kind;
    g_rdv_tg[free_k].t0 = now;
    g_rdv_tg[free_k].until = now + RDV_PUNCH_FOR;
    g_rdv_tg[free_k].next = now;
    return 1;
}

/* An address of a join's rendezvous that belongs to the asker: on its list socket's host, or on a host this server found
   it under (its list socket's addresses under this server's rendezvous key, punched within the last two minutes: a
   router of two public addresses shows it at both), or, from a client whose list socket this server's rendezvous
   reached (punched within the last two minutes: a partner of a hole punched both ways), any host: a router of two
   public addresses sends the session's datagrams through the other one when the server's session port is another
   destination (2 December 2026's trials). Such a series is bounded as the others (10 s, a minute apart, 8 new ones every
   10 s): what a client could aim at another machine is a few empty datagrams. */
static int rdv_own_host(const PlatAddr *to, const PlatAddr *from) {
    int k;
    if (na_host_eq(to, from)) return 1;
    for (k = 0; k < g_rdv_tg_n; k++) {
        if (g_rdv_tg[k].sock_kind != 0 || now_s() - g_rdv_tg[k].t0 >= 120.0) continue;
        if (g_rdv_tg[k].a.port == from->port && na_host_eq(&g_rdv_tg[k].a, to)) return 1;
        if (addr_eq(&g_rdv_tg[k].a, from)) return 1;
    }
    return 0;
}

/* A datagram of a punched address came (its query, its join): its punches stop, the way is open. */
static void rdv_reached(const PlatAddr *from, int sock_kind) {
    int k;
    for (k = 0; k < g_rdv_tg_n; k++) {
        if (g_rdv_tg[k].sock_kind == sock_kind && addr_eq(&g_rdv_tg[k].a, from) && now_s() < g_rdv_tg[k].until) g_rdv_tg[k].until = now_s();
    }
}

/* A client's address found under one of this server's rendezvous keys (netfind.h): its query socket sends towards it. */
static void rdv_found(const PlatAddr *peer) {
    char a[64];
    if (g_role != NET_ROLE_HOST || !rdv_target(peer, 0, now_s())) return;
    addr_text(peer, a, sizeof(a));
    if (g_rdv_said++ < 40) say("net: punch: %s found under this server's rendezvous key: its query socket sends towards it for %.0f s", a, RDV_PUNCH_FOR);
}

/* The session socket's reflection in a family: a read-only ping from it to three good nodes of the DHT (the freshest),
   three others every 0.7 s while none answers, four batches within REFL_TIME; a reflection asked again after none
   answered begins past the nodes the last one asked. A node may stay silent towards a new socket: the author's trial of
   3 December 2026, where the three nodes asked did not answer a driver's return within 2 s (the DHT then answered
   badly: its announces taken by no node), and his join went on without its rendezvous ("Join timed out."). */
static void refl_ask(int v6, double now) {
    uint8_t q[128];
    int len = 0, n = 0, k, at = g_refl[v6].to_n, sock = g_refl[v6].sock;
    if (at + REFL_BATCH <= REFL_BATCH * REFL_ROUNDS && sock >= 0 && (plat_udp_families(sock) & (v6 ? 2 : 1)))
        n = netfind_reflect_query(g_refl[v6].tid, v6, g_refl[v6].base + at, g_refl[v6].to + at, REFL_BATCH, q, sizeof(q), &len);
    g_refl[v6].ask_t = now;
    g_refl[v6].rounds++;
    for (k = 0; k < n; k++) send_raw(sock, &g_refl[v6].to[at + k], q, len);
    g_refl[v6].to_n += n;
}

static void refl_start(int sock, int v6, double now) {
    int said = g_refl[v6].said, said_varies = g_refl[v6].said_varies;
    int base = g_refl[v6].state == 3 ? g_refl[v6].base + g_refl[v6].to_n : 0;
    memset(&g_refl[v6], 0, sizeof(g_refl[v6]));
    g_refl[v6].said = said;
    g_refl[v6].said_varies = said_varies;
    g_refl[v6].sock = sock;
    g_refl[v6].t = now;
    g_refl[v6].base = base <= 24 ? base : 0;
    plat_random(&g_refl[v6].tid, sizeof(g_refl[v6].tid));
    refl_ask(v6, now);
    if (!g_refl[v6].to_n && g_refl[v6].base) {
        /* (past the table's good nodes: from the freshest again) */
        g_refl[v6].base = 0;
        g_refl[v6].rounds = 0;
        refl_ask(v6, now);
    }
    g_refl[v6].state = g_refl[v6].to_n ? 1 : 3;
}

/* A bencoded datagram on the session socket: the reflection's answer (1), else nothing of the session's. */
static int rdv_reflect_in(const PlatAddr *from, const uint8_t *d, int n) {
    uint32_t tid;
    PlatAddr seen;
    int k, j, f = from->v6 ? 1 : 0;
    if (n <= 0 || d[0] != 'd') return 0;
    /* (a join's: the first answer is enough, the later ones kept for its other address) */
    if (!(g_refl[f].state == 1 || (g_refl[f].state == 2 && g_join_rdv == 1)) || !dht_reflect_answer(d, n, &tid, &seen) || tid != g_refl[f].tid ||
        seen.v6 != from->v6)
        return 1;
    for (k = 0; k < g_refl[f].to_n && !addr_eq(&g_refl[f].to[k], from); k++) {
    }
    if (k == g_refl[f].to_n || g_refl[f].got >= 3 || (g_join_n > 1 && g_refl[f].base + k < g_test_refl_mute)) return 1;
    g_refl[f].seen[g_refl[f].got++] = seen;
    /* a router that maps each destination apart: no two answers agree on the port (one node's odd answer among agreeing
       ones changes nothing; a router of two public addresses keeping the port on both is no such router) */
    {
        int agree = 0;
        for (k = 0; k < g_refl[f].got && !agree; k++) {
            for (j = k + 1; j < g_refl[f].got; j++) agree |= g_refl[f].seen[k].port == g_refl[f].seen[j].port;
        }
        g_refl[f].varies = g_refl[f].got >= 2 && !agree;
    }
    if (g_refl[f].state == 2) return 1;
    /* two answers (one on the loopback of a test with one node, one for a join: it waits for nothing): the address known */
    if (g_refl[f].got >= 2 || (g_loop_only && g_refl[f].to_n == 1) || g_join_rdv == 1) {
        char a[64];
        int i2, j2;
        g_refl[f].state = 2;
        g_refl[f].result = g_refl[f].seen[0];
        for (i2 = 0; i2 < g_refl[f].got; i2++) {
            for (j2 = i2 + 1; j2 < g_refl[f].got; j2++) {
                if (addr_eq(&g_refl[f].seen[i2], &g_refl[f].seen[j2])) g_refl[f].result = g_refl[f].seen[i2];
            }
        }
        addr_text(&g_refl[f].result, a, sizeof(a));
        if (g_refl[f].varies && !g_refl[f].said_varies++)
            say("net: punch: the DHT's nodes see this machine's session socket under two ports: its router gives another port to each address "
                "(a symmetric NAT): no hole punching gets through it");
        else if (!g_refl[f].varies && (g_role == NET_ROLE_CLIENT || g_refl[f].said++ < 3))
            say("net: punch: this machine's session socket is %s as the Internet sees it (%d DHT node(s) told)", a, g_refl[f].got);
    }
    return 1;
}

static void refl_frame(double now) {
    int f;
    for (f = 0; f < 2; f++) {
        if (g_refl[f].state == 1 && !g_refl[f].got && g_refl[f].rounds < REFL_ROUNDS && now - g_refl[f].ask_t > 0.7) refl_ask(f, now);
        if (g_refl[f].state == 1 && now - g_refl[f].t > REFL_TIME) {
            if (g_refl[f].got) {
                g_refl[f].state = 2;
                g_refl[f].result = g_refl[f].seen[0];
            } else {
                g_refl[f].state = 3;
            }
        }
    }
}

/* The join's rendezvous begun towards the server whose query port answers at q (the list's way, open): this machine's
   session socket asks the DHT's nodes its address, the server asked as soon as it is known (rdv_join_steps). */
static void rdv_join_go(const PlatAddr *q, const char *why) {
    g_join_rdv = 1;
    g_join_rdv_q = *q;
    g_join_rdv_t = now_s();
    g_join_rdv_ask_t = 0;
    memset(&g_join_rdv_to, 0, sizeof(g_join_rdv_to));
    plat_random(&g_join_rdv_nonce, sizeof(g_join_rdv_nonce));
    refl_start(g_sock, q->v6, now_s());
    say("net: punch: %s%s: this machine's session socket asks the DHT's nodes its address, the server asked over the list's way meanwhile",
        why, q->v6 ? " (IPv6)" : "");
}

/* A join of a list entry (net_join_start): its other family's way kept, its query port and how the server is reached
   kept for the join's own rendezvous; when the rendezvous reached the list, the join's begins at once. */
static PlatAddr g_join_q;
static int g_join_si_way, g_join_si_way4, g_join_rdv_tried, g_join_pend;
static void rdv_join_begin(int k) {
    g_join_rdv = 0;
    g_join_rdv_tried = 0;
    memset(&g_join_alt, 0, sizeof(g_join_alt));
    memset(&g_join_q, 0, sizeof(g_join_q));
    g_join_alt_tried = 0;
    if (k < 0 || k >= g_list_n) return;
    if (g_list[k].alt.port) {
        g_join_alt = g_list[k].alt;
        g_join_alt_q = g_list[k].alt_q;
        g_join_alt_way = g_list[k].alt_way;
    }
    g_join_q = g_list[k].qaddr;
    g_join_pend = g_list[k].pend_t > 0;
    g_join_si_way = g_list[k].qaddr.v6 ? g_list[k].si.way6 : g_list[k].si.way;
    g_join_si_way4 = g_list[k].si.way;
    if (!port_on(PORT_DHT_RENDEZVOUS)) return;
    if (g_list[k].way != LW_RDV) {
        /* a server reached directly by its list whose session port is not known open (its router's way, or a public
           address): the list's way may be one opened before (a driver back: his list socket still had it) while the
           session's is new; the join's rendezvous at once, its HELLO going meanwhile, the first of the two answers taken
           (until 3 December 2026, 3 s later: rdv_join_late) */
        if (g_join_si_way == NET_WAY_OPEN || g_join_si_way == NET_WAY_ROUTER) return;
        g_join_rdv_tried = 1;
        rdv_join_go(&g_list[k].qaddr, "the server's session port is not known open: the join's rendezvous over the way its list answered, at once");
        return;
    }
    g_join_rdv_tried = 1;
    rdv_join_go(&g_list[k].qaddr, "the join goes through the rendezvous that reached the list");
}

/* The session's port silent while the server's query port answered (the list's way is open, the session's is another:
   a server behind a router that lets nobody in, reached directly by its list only because their DHT nodes had talked):
   the join's rendezvous over the list's way, once (client_join_steps, 3 s without the server's answer). 1 begun. */
static int rdv_join_late(double now) {
    if (g_join_rdv || g_join_rdv_tried || !g_join_q.port || !port_on(PORT_DHT_RENDEZVOUS) || now - g_join_t0 < 3.0) return 0;
    if (g_join_si_way == NET_WAY_OPEN || g_join_si_way == NET_WAY_ROUTER) return 0;
    g_join_rdv_tried = 1;
    rdv_join_go(&g_join_q, "the server's session port does not answer directly: a rendezvous over the way its list answered");
    return 1;
}

/* The join's other family (IPv4 after IPv6): the session's address changed, its rendezvous begun again when the list
   reached it so. 1 taken. */
static int join_try_alt(double now) {
    char a[64];
    if (g_join_alt_tried || !g_join_alt.port || g_srv.token) return 0;
    g_join_alt_tried = 1;
    g_srv.addr = g_join_alt;
    memset(g_cookie, 0, sizeof(g_cookie));
    g_join_t0 = now;
    g_hello_t = 0;
    g_join_rdv = 0;
    addr_text(&g_srv.addr, a, sizeof(a));
    say("net: ipv6: the server did not answer over IPv6: the join tried over IPv4 at %s", a);
    g_join_q = g_join_alt_q;
    g_join_si_way = g_join_si_way4;
    g_join_rdv_tried = 0;
    if (g_join_alt_way == LW_RDV && port_on(PORT_DHT_RENDEZVOUS)) {
        g_join_rdv_tried = 1;
        rdv_join_go(&g_join_alt_q, "the IPv4 join goes through the rendezvous that reached its list");
    }
    return 1;
}

/* The join's rendezvous (client_join_steps), until the server answers the join itself (its cookie): every half second
   the server is asked over the list's way (NAT RDV_JOIN) to send towards this machine's session socket at its best
   known address: the one the DHT's nodes told (the reflection, asked again of other nodes while none answers), else,
   from 1 s, a guess: the host the nodes see the list's socket under, at the session socket's own port (a router that
   keeps the inside port, most home boxes do). The join's HELLO goes meanwhile (each one opens this machine's router
   towards the server's session port). 6 s without the server's answer (30 s for a row still connecting), then the
   join goes on as it is (its own 8 s); answered, the server is asked again every second while the join waits (a punch
   lost, this machine's address learnt after the guess). Before 3 December 2026 the join waited for the reflection of
   three nodes, 2 s, then went on without its rendezvous: the author's driver back failed so the first time. 0: the
   join's own steps go on. */
static int rdv_join_steps(double now) {
    int f = g_join_rdv_q.v6 ? 1 : 0, have = 0;
    PlatAddr to, local;
    char a[64];
    if (g_join_rdv != 1 && g_join_rdv != 2) return 0;
    if (g_cookie[0] || g_cookie[1] || g_cookie[2] || g_cookie[3]) {
        g_join_rdv = 3;
        return 0;
    }
    refl_frame(now);
    if (g_join_rdv == 1) {
        /* (a row shown from its record and still connecting: its list's way is still being opened, 30 s) */
        double wait = g_join_pend ? 30.0 : 6.0;
        if (now - g_join_rdv_t > wait) {
            say("net: punch: the server did not answer the join's rendezvous within %.0f s: the join tried as it is", wait);
            g_join_rdv = 3;
            g_join_t0 = now;
            return 0;
        }
        /* (the join's own 8 s from the rendezvous's answer) */
        g_join_t0 = now;
        /* no node answered: asked again, of others (none known yet: again 3 s later) */
        if (g_refl[f].state == 3 && now - g_refl[f].t > REFL_TIME) {
            say("net: punch: no DHT node told this machine its session socket's address within %.0f s: asked again of others", REFL_TIME);
            refl_start(g_sock, f, now);
        }
    }
    if (now - g_join_rdv_ask_t < (g_join_rdv == 1 ? 0.5 : 1.0)) return 0;
    memset(&to, 0, sizeof(to));
    if (g_refl[f].state == 2) {
        to = g_refl[f].result;
        have = 1;
    } else if (now - g_join_rdv_t >= 1.0 && netfind_public_family(f, &to) && to.v6 == f && plat_udp_local(g_sock, &local) && local.port) {
        to.port = local.port;
        have = 2;
    }
    if (!have) return 0;
    if (!addr_eq(&to, &g_join_rdv_to)) {
        addr_text(&to, a, sizeof(a));
        if (have == 2)
            say("net: punch: no DHT node told this machine its session socket's address yet: the server asked towards %s (the list's host at the "
                "session socket's own port, a guess)",
                a);
        else if (g_join_rdv_to.port)
            say("net: punch: the server asked again towards %s (this machine's session socket as the DHT's nodes see it)", a);
        g_join_rdv_to = to;
    }
    {
        NetNat m;
        memset(&m, 0, sizeof(m));
        m.kind = NET_NAT_RDV_JOIN;
        m.which = 1;
        m.nonce = g_join_rdv_nonce;
        nat_put(&m, 0, &to);
        if (have == 1) {
            /* a router of two public addresses (the nodes saw the session socket at two: the friend's line of 2
               December 2026): the other one too, the server sends towards both */
            int k2, put = 0;
            for (k2 = 0; k2 < g_refl[f].got; k2++) {
                if (!addr_eq(&g_refl[f].seen[k2], &g_refl[f].result)) {
                    nat_put(&m, 1, &g_refl[f].seen[k2]);
                    put = 1;
                    break;
                }
            }
            if (!put) {
                /* (the session socket's few answers all through one of them: the other public address the DHT's
                   nodes see the list's socket under, at the session's port: such a router keeps the port on both) */
                PlatAddr seen[4];
                int n2 = netfind_seen_addrs(f, seen, 4);
                for (k2 = 0; k2 < n2; k2++) {
                    if (!na_host_eq(&seen[k2], &g_refl[f].result)) {
                        seen[k2].port = g_refl[f].result.port;
                        nat_put(&m, 1, &seen[k2]);
                        break;
                    }
                }
            }
        }
        g_join_rdv_ask_t = now;
        list_socket();
        nat_send(g_lsock, &g_join_rdv_q, &m);
    }
    return 0;
}

/* NET_NAT's rendezvous of a join (nat_in): the server's side (RDV_JOIN on its query socket) and the client's (RDV_OK on
   its list socket). */
static void rdv_nat_in(int sock, const PlatAddr *from, const NetNat *m) {
    double now = now_s();
    char a[64], b[64];
    if (m->kind == NET_NAT_RDV_JOIN) {
        static double rate_t;
        static int rate_n;
        NetNat r;
        PlatAddr to;
        int f = from->v6 ? 1 : 0;
        if (g_role != NET_ROLE_HOST || sock != g_qsock || !port_on(PORT_DHT_RENDEZVOUS)) return;
        if (now - rate_t >= 1.0) rate_t = now, rate_n = 0;
        if (++rate_n > 20) return;
        nat_get(m, 0, &to);
        /* the asker's own address only (never another machine's): its list socket's host, or a host this server saw it
           under (its addresses under this server's key: a router of two public addresses) */
        if (!rdv_own_host(&to, from) || !addr_usable(&to)) {
            refused("rendezvous of another address");
            return;
        }
        if (rdv_target(&to, 1, now)) {
            addr_text(&to, a, sizeof(a));
            addr_text(from, b, sizeof(b));
            say("net: punch: a join's rendezvous from %s: the session socket sends towards %s for %.0f s", b, a, RDV_PUNCH_FOR);
        }
        if (m->b_port) {
            PlatAddr to2;
            nat_get(m, 1, &to2);
            if (to2.v6 == to.v6 && rdv_own_host(&to2, from) && addr_usable(&to2) && rdv_target(&to2, 1, now)) {
                addr_text(&to2, a, sizeof(a));
                say("net: punch: the join's other address (a router of two public addresses): the session socket sends towards %s too", a);
            }
        }
        memset(&r, 0, sizeof(r));
        r.kind = NET_NAT_RDV_OK;
        r.which = 1;
        r.nonce = m->nonce;
        if (g_refl[f].state == 2 && !g_refl[f].varies) nat_put(&r, 0, &g_refl[f].result);
        nat_send(g_qsock, from, &r);
        return;
    }
    if (m->kind == NET_NAT_RDV_OK) {
        PlatAddr srv;
        NetNat p;
        int k;
        if (g_role != NET_ROLE_CLIENT || g_join_rdv != 1 || m->nonce != g_join_rdv_nonce || !addr_eq(from, &g_join_rdv_q)) return;
        nat_get(m, 0, &srv);
        if (srv.port && addr_usable(&srv) && na_host_eq(&srv, from)) g_srv.addr = srv;
        memset(&p, 0, sizeof(p));
        p.kind = NET_NAT_PUNCH;
        for (k = 0; k < 3; k++) nat_send(g_sock, &g_srv.addr, &p);
        addr_text(&g_srv.addr, a, sizeof(a));
        say("net: punch: the server answered the join's rendezvous %.1f s after JOIN: its session socket %s (%s), this machine's sends towards it",
            now - g_join_click_t, a, srv.port ? "as the Internet sees it" : "its own port");
        g_join_rdv = 2;
        g_join_way = LW_RDV;
        g_join_t0 = now;
        g_hello_t = 0;
    }
}


/* Each frame: a server's keys read and its punches sent, its session socket's addresses kept fresh (~NAT Keepalive);
   the reflection's time limit. */
static void rdv_frame(double now) {
    int k, f;
    double keep = port_value(PORT_NAT_KEEPALIVE);
    if (keep < 5.0) keep = 5.0;
    refl_frame(now);
    if (g_role == NET_ROLE_HOST && g_qsock >= 0 && port_on(PORT_DHT_RENDEZVOUS) && port_on(PORT_INTERNET_LIST) && netfind_running() &&
        (g_reach != 2 || (netfind_has_v6() && g_reach6 != 2))) {
        PlatAddr own[4];
        int n = 0;
        NetGateResult gr;
        netgate_result(&gr);
        /* IPv4's keys: the query socket as the DHT's nodes see it, and the router's opened port; none behind a router that
           gives another port to each address it sends to (a symmetric NAT: the DHT's nodes see this server's sockets under
           several ports), whose ways no rendezvous opens: said once, and the list's clients say why they cannot reach it */
        int sym = netfind_ports_vary() || (g_refl[0].state == 2 && g_refl[0].varies);
        if (sym && !g_rdv_sym) {
            g_rdv_sym = 1;
            say("net: punch: this server's router gives another port to each address it sends to (a symmetric NAT, as the DHT's nodes see "
                "it): no rendezvous through the DHT can reach it in IPv4; forward its ports by hand, or let another player host%s",
                netfind_has_v6() ? " (IPv6 still can)" : "");
            apps_set_message("Your router changes the port for each address: this server cannot be reached from the Internet");
        }
        if (g_reach != 2 && !sym) {
            if (netfind_public_family(0, &own[n])) n++;
            if (gr.state == NETGATE_OPEN && gr.external_known) {
                PlatAddr r;
                memset(&r, 0, sizeof(r));
                memcpy(r.ip, gr.external, 4);
                r.port = gr.ext_port[1];
                if (!n || !addr_eq(&r, &own[0])) own[n++] = r;
            }
        }
        /* IPv6's: its own address and port, as the IPv6 DHT's nodes see them */
        if (netfind_has_v6() && g_reach6 != 2 && netfind_public_family(1, &own[n])) n++;
        netfind_rdv_serve(own, n, now);
        /* the session socket's addresses, again every ~NAT Keepalive seconds (its router's way kept open by the same
           datagrams), every 2 s while no node told them */
        for (f = 0; f < (netfind_has_v6() ? 2 : 1); f++) {
            if (g_sock >= 0 && g_refl[f].state != 1 && now - g_refl[f].t > (g_refl[f].state == 2 ? keep : 2.0)) refl_start(g_sock, f, now);
        }
        if (g_refl[0].state == 2 && !g_refl[0].varies && g_refl[0].result.port && g_refl[0].result.port != my_game_port() &&
            g_public_port != g_refl[0].result.port && g_reach != 2) {
            g_public_port = g_refl[0].result.port;
            say("net: punch: this server's session port as the Internet sees it: %u (its information says so)", g_public_port);
        }
        if (g_refl[1].state == 2 && g_refl[1].result.port && g_refl[1].result.port != my_game_port() && g_public_port6 != g_refl[1].result.port) {
            g_public_port6 = g_refl[1].result.port;
            say("net: ipv6: this server's session port as the IPv6 Internet sees it: %u (its information says so)", g_public_port6);
        }
    } else if (g_role == NET_ROLE_HOST) {
        netfind_rdv_serve(0, 0, now);
    }
    for (k = 0; k < g_rdv_tg_n; k++) {
        NetNat p;
        int sock;
        if (now >= g_rdv_tg[k].until || now < g_rdv_tg[k].next) continue;
        sock = g_rdv_tg[k].sock_kind ? g_sock : g_qsock;
        if (sock < 0 || g_role != NET_ROLE_HOST) continue;
        g_rdv_tg[k].next = now + RDV_PUNCH_GAP;
        memset(&p, 0, sizeof(p));
        p.kind = NET_NAT_PUNCH;
        nat_send(sock, &g_rdv_tg[k].a, &p);
    }
}

/* The list's note (MPLOBBY's last line): how the Internet list found its way in, and the servers it could not reach. */
int net_list_note(char *out, size_t cap) {
    int cached = 0, good = 0, kind = netfind_start_kind(&cached, &good);
    if (!kind || !out || !cap) return 0;
    if (g_unreach_n)
        snprintf(out, cap,
                 port_tr("%d server(s) found on the Internet could not be reached, not even by a rendezvous in the DHT: a router lets nobody in "
                         "(see log.txt)"),
                 g_unreach_n);
    else if (g_list_rdv_n + g_list_intro_n)
        snprintf(out, cap, port_tr("%d server(s) behind a router reached by hole punching: a rendezvous in the DHT, without any service or relay"),
                 g_list_rdv_n + g_list_intro_n);
    else if (kind == 2)
        snprintf(out, cap, port_tr("First start: the BitTorrent programs' public DHT nodes were asked this once; from now on, this PC's own cache (%d nodes)"),
                 good);
    else if (kind == 1)
        snprintf(out, cap, port_tr("Internet list: BitTorrent's DHT from this PC's own cache of nodes (%d answering); no Open-rFactor service, no account"),
                 good);
    else
        snprintf(out, cap, port_tr("Internet list: a test's local DHT (%d nodes answering)"), good);
    return 1;
}

void net_list_refresh(void) {
    int k;
    net_lan_search();
    g_list_t0 = now_s();
    g_list_first = 0;
    g_unreach_n = 0;
    g_list_rdv_n = g_list_intro_n = g_unproven_n = 0;
    /* the favourites asked with the rest (their query port: the session's less 100, as the game's defaults) */
    for (k = 0; k < g_book_n; k++) {
        PlatAddr a;
        if (!resolve_host(g_book[k].ip, &a)) continue;
        a.port = (unsigned short)(g_book[k].port > 100 ? g_book[k].port - 100 : g_book[k].port);
        list_query(&a, LQ_BOOKMARK);
    }
    if (net_option("Multiplayer Enum Type", 1) > 0.5f && port_on(PORT_INTERNET_LIST)) {
        internet_start();
        netfind_lookup(now_s());
    }
}

/* The list's socket (and the DHT's node when this machine does not host). Outside a test it keeps its port from one run
   to the next (list_port.txt in the port's folder; another one when that port is taken): a router that keeps a socket's
   port outside (most do when they can) then shows this machine at the same address again, the one the DHT's nodes and
   the players met know (docs/MULTIPLAYER.md, "The DHT made reliable"). */
static void list_socket(void) {
    char path[PATH_CAP];
    uint8_t *d = 0;
    size_t n = 0;
    int port = 0;
    PlatAddr me;
    if (g_lsock >= 0) return;
    if (g_loop_only && !na_loopback(&g_bind)) na_set_loopback(&g_bind, 0);
    snprintf(path, sizeof(path), "%s/list_port.txt", plat_port_dir());
    if (!g_loop_only && read_file(path, &d, &n) && d && n > 0 && n < 16) {
        char t[16];
        memcpy(t, d, n);
        t[n] = 0;
        port = atoi(t);
        if (port < 1025 || port > 65535) port = 0;
    }
    free(d);
    if (port) g_lsock = open_sock(port, !g_loop_only);
    if (g_lsock < 0) g_lsock = open_sock(0, !g_loop_only);
    if (g_lsock >= 0 && !g_loop_only && plat_udp_local(g_lsock, &me) == 0 && me.port != port) {
        char t[16];
        int m = snprintf(t, sizeof(t), "%u\n", me.port);
        write_file(path, t, (size_t)m);
    }
}

void net_lan_search(void) {
    NetQuery q = {0, 0};
    uint8_t pl[NET_PAYLOAD];
    PlatAddr to;
    int k, n, qport = (int)net_option("Query Port Start", 34297);
    if (!plat_net_available()) return;
    identity_make();
    list_socket();
    if (g_lsock < 0) return;
    g_list_n = 0;
    plat_random(&g_list_nonce, sizeof(g_list_nonce));
    q.nonce = g_list_nonce;
    n = net_write_query(pl, NET_PAYLOAD, &q);
    /* "Starting LAN update on ports %d - %d" (sub_535950): the query ports of the servers of a machine. On the loopback
       only in a test run: no broadcast leaves the machine. */
    memset(&to, 0, sizeof(to));
    if (g_loop_only) na_set_loopback(&to, 0);
    else memset(to.ip, 255, 4);
    say("net: Starting LAN update on ports %d - %d%s", qport, qport + 9, g_loop_only ? " (loopback)" : "");
    for (k = 0; k < 10; k++) {
        to.port = (unsigned short)(qport + k);
        send_bare(g_lsock, &to, NET_QUERY, pl, n);
    }
    g_list_sent = now_s();
}

void net_add_server(const char *address) {
    NetQuery q = {0, 0};
    uint8_t pl[NET_PAYLOAD];
    PlatAddr to;
    char host[96];
    int port = (int)net_option("Query Port Start", 34297), typed;
    if (!plat_net_available() || !address) return;
    identity_make();
    split_host(address, host, sizeof(host), &typed);
    if (!resolve_host(host, &to)) return;
    list_socket();
    if (g_lsock < 0) return;
    if (!g_list_nonce) plat_random(&g_list_nonce, sizeof(g_list_nonce));
    q.nonce = g_list_nonce;
    to.port = (unsigned short)port;
    say("net: MatcherAddServer(): Adding \"%s\" @ port %d", host, port);
    send_bare(g_lsock, &to, NET_QUERY, pl, net_write_query(pl, NET_PAYLOAD, &q));
    g_list_sent = now_s();
    /* asked again as the list's other addresses (three tries, then the rendezvous through the DHT and the introducers:
       a server typed by its address may be behind a router that lets nobody in) */
    list_query(&to, LQ_TYPED);
    {
        int k;
        for (k = 0; k < g_lq_n; k++) {
            if (addr_eq(&g_lq[k].a, &to) && g_lq[k].sent <= 0) g_lq[k].sent = now_s(), g_lq[k].t0 = now_s(), g_lq[k].tries = 1;
        }
    }
    /* a port node met: a contact of the DHT's node too (it runs one on its query port) */
    netfind_contact(&to, now_s());
}

/* The list's sorts (spec_multijoueur 3.2: GAME NAME, PING, CIRCUIT, PLAYERS, RACE SERIES; Game List Sort Method 0 to 4,
   sub_535BD0): a click on a column sorts the list by it and keeps it in Multiplayer.ini; a click on the column already
   sorted turns its order round, a click on another sorts it in its first order (the game's toggle; which order the
   matchmaker's plugin took first is not in the executable: the port's first is names, circuits and series from A to Z,
   the lowest ping and the most players first). The game sorts the list again when its update is complete; so does the
   port, when its queries and its lookups are over. */
static int g_sort_rev;

static int list_cmp(const void *a, const void *b) {
    const NetServerInfo *x = &((const __typeof__(g_list[0]) *)a)->si, *y = &((const __typeof__(g_list[0]) *)b)->si;
    int m = (int)net_option("Game List Sort Method", 1), r = 0;
    switch (m) {
    case 0: r = strcasecmp(x->name, y->name); break;
    case 1: r = ((const __typeof__(g_list[0]) *)a)->ping - ((const __typeof__(g_list[0]) *)b)->ping; break;
    case 2: r = strcasecmp(x->track, y->track); break;
    case 3: r = (int)y->players - (int)x->players; break;
    default: r = strcasecmp(x->rfm, y->rfm); break;
    }
    if (!r) r = strcasecmp(x->name, y->name);
    return g_sort_rev ? -r : r;
}

static int g_list_gen;

static void list_sort_now(void) {
    if (g_list_n > 1) qsort(g_list, (size_t)g_list_n, sizeof(g_list[0]), list_cmp);
    g_list_gen++;
}

int net_list_generation(void) {
    return g_list_gen;
}

void net_list_sort(int method, int click) {
    if (method < 0 || method > 4) return;
    if (click) {
        g_sort_rev = method == (int)net_option("Game List Sort Method", 1) ? !g_sort_rev : 0;
        net_option_set("Game List Sort Method", (float)method);
    }
    list_sort_now();
}

/* The list's update under way (its queries, its lookups): the status line's "Searching..." (sub_4DDBE0). */
int net_list_busy(void) {
    return g_lq_n > 0 || (g_list_t0 > 0 && now_s() - g_list_t0 < 3.0) || netfind_looking();
}

/* Stop (REFRESHGAMELISTSTOP, sub_4DE470): the update ends where it is. */
void net_list_stop(void) {
    g_lq_n = 0;
    netfind_stop_lookups();
    list_sort_now();
}

/* A row shown from its signed record that did not answer within LIST_PEND_MAX: a server gone (its record not yet out
   of date), or one whose way is still closed: taken off the list (it comes back when it answers). */
#define LIST_PEND_MAX 20.0
static void list_pend_watch(double now) {
    int k;
    for (k = 0; k < g_list_n;) {
        if (g_list[k].pend_t > 0 && now - g_list[k].pend_t > LIST_PEND_MAX) {
            char a[64];
            addr_text(&g_list[k].qaddr, a, sizeof(a));
            say("net: list: \"%s\" at %s taken off the list: its signed record showed it, it did not answer within %.0f s (a server gone, "
                "or its way still closed: it comes back when it answers)",
                g_list[k].si.name, a, LIST_PEND_MAX);
            g_list[k] = g_list[--g_list_n];
            g_list_gen++;
            continue;
        }
        k++;
    }
}

static void list_done_watch(void) {
    static int was;
    int busy = net_list_busy();
    list_pend_watch(now_s());
    if (was && !busy) {
        list_sort_now();
        say("net: list: the update is complete, %d server(s), sorted by method %d", g_list_n, (int)net_option("Game List Sort Method", 1));
    }
    was = busy;
}

int net_list_count(void) {
    return g_list_n;
}

/* A row of another version (another protocol, listed by its answer's header; or another network identity): its join
   will be refused ("Incompatible game versions."); 1 with the words that say so. */
int net_list_other(int i, char *what, size_t cap) {
    if (i < 0 || i >= g_list_n || !what || !cap) return 0;
    if (g_list[i].version != NET_PROTOCOL) {
        snprintf(what, cap, "protocol %d", g_list[i].version);
        return 1;
    }
    if (memcmp(g_list[i].si.identity, g_identity, 32) != 0) {
        snprintf(what, cap, "%s", g_list[i].si.build[0] ? g_list[i].si.build : "another build");
        return 1;
    }
    return 0;
}

int net_list_pending(int i) {
    return i >= 0 && i < g_list_n && g_list[i].pend_t > 0;
}

int net_list_way(int i, char *what, size_t cap) {
    if (i < 0 || i >= g_list_n || !what || !cap) return 0;
    if (g_list[i].source == LQ_LAN) return 0;
    if (g_list[i].way == LW_DIRECT) snprintf(what, cap, "direct");
    else if (g_list[i].pend_t > 0) snprintf(what, cap, "rendezvous, connecting %d s", (int)(now_s() - g_list[i].pend_t));
    else snprintf(what, cap, "rendezvous");
    return 1;
}

int net_list_entry(int i, NetServerInfo *si, char *address, size_t acap, int *ping_ms) {
    if (i < 0 || i >= g_list_n) return 0;
    if (si) *si = g_list[i].si;
    if (address) addr_text(&g_list[i].addr, address, acap);
    if (ping_ms) *ping_ms = g_list[i].ping;
    return 1;
}

/* ---- the frame ---- */

static void client_join_steps(double now) {
    uint8_t pl[NET_PAYLOAD];
    if (g_join_state != NET_JOIN_TRYING) return;
    /* a join through the rendezvous: the session's way opened first (bounded, below); the same once the session's port
       stays silent while the list's answered */
    if (!g_cookie[0] && !g_cookie[1] && !g_cookie[2] && !g_cookie[3]) rdv_join_late(now);
    rdv_join_steps(now);
    /* The join page's 8 s (sub_4C1CD0): "Join timed out." The same server's other family first (IPv4 after IPv6: 4 s
       without its answer). */
    if (now - g_join_t0 > 4.0 && !g_cookie[0] && !g_cookie[1] && !g_cookie[2] && !g_cookie[3] && join_try_alt(now)) return;
    if (now - g_join_t0 > 8.0) {
        str_copy(g_join_why, sizeof(g_join_why), "Join timed out.");
        g_join_state = NET_JOIN_FAILED;
        say("net: Join timed out.");
        return;
    }
    if (now - g_hello_t < 0.5) return;
    g_hello_t = now;
    if (!g_cookie[0] && !g_cookie[1] && !g_cookie[2] && !g_cookie[3]) {
        NetHello h;
        memset(&h, 0, sizeof(h));
        memcpy(h.identity, g_identity, 32);
        h.platform = 1;
        h.spectator = net_option("Spectator Mode", 0) > 0.5f;
        memcpy(h.nonce, g_nonce, 16);
        memcpy(h.pub, g_c_pub, NETAUTH_KEY);
        send_bare(g_sock, &g_srv.addr, NET_HELLO, pl, net_write_hello(pl, NET_PAYLOAD, &h));
    } else {
        NetJoin j;
        char name[64], team[8], cls[8];
        char v[16];
        memset(&j, 0, sizeof(j));
        memcpy(j.nonce, g_nonce, 16);
        memcpy(j.cookie, g_cookie, 16);
        memcpy(j.pub, g_c_pub, NETAUTH_KEY);
        if (g_box_made) {
            memcpy(j.box_nonce, g_box_nonce, NETAUTH_NONCE);
            memcpy(j.box_mac, g_box_mac, NETAUTH_MAC);
            memcpy(j.box, g_box, NETAUTH_PROOF);
        }
        apps_driver(name, sizeof(name), team, sizeof(team), cls, sizeof(cls));
        str_copy(j.name, sizeof(j.name), g_test_name[0] ? g_test_name : name);
        if (!j.name[0]) str_copy(j.name, sizeof(j.name), "Player");
        v[0] = 0;
        profile_get("Unique ID", v, sizeof(v));
        j.unique_id = (uint16_t)(int16_t)atoi(v);
        /* The nationality's index in the game's list (spec_multijoueur 9.4), held to it. */
        {
            int nat = apps_nation_index();
            j.nation = (uint8_t)(nat >= 0 && nat < NET_NATIONS ? nat : 0);
        }
        j.hz = (uint16_t)(own_hz() + 0.5f);
        j.spectator = net_option("Spectator Mode", 0) > 0.5f;
        j.platform = 1;
        {
            /* protocol 12: this player's key and its list socket as the DHT's nodes see it (the server remembers it) */
            const uint8_t *key = netfind_player_key();
            PlatAddr me;
            if (key) memcpy(j.key, key, 32);
            if (netfind_public_family(0, &me) && !me.v6) {
                memcpy(j.list4, me.ip, 4);
                j.list4[4] = (uint8_t)(me.port >> 8), j.list4[5] = (uint8_t)me.port;
            }
            if (netfind_public_family(1, &me) && me.v6) {
                memcpy(j.list6, me.ip, 16);
                j.list6[16] = (uint8_t)(me.port >> 8), j.list6[17] = (uint8_t)me.port;
            }
            /* protocol 13: the key proved by its signature of this join (its private half stays here) */
            j.rslot = 255;
            mg_join_retake(&j);
            if (key && g_test_retake < 0) {
                uint8_t m[128];
                int mn = net_join_signed(&j, 0, m);
                if (mn) netfind_player_sign(m, (size_t)mn, j.ksig);
            }
        }
        send_bare(g_sock, &g_srv.addr, NET_JOIN, pl, net_write_join(pl, NET_PAYLOAD, &j));
    }
}

static void test_words(double now) {
    double t = race_active() ? race_clock() : -1;
    if (t < 0) return;
    /* "mpdrive": in the car at each new session (once the car may be driven: a slot, the session not over), as a player
       takes his car again after the server's change of session (sub_529880 sends him to the monitor); a car already
       driven in this session counts ("tomonitor=" then leaves it at the monitor). */
    if (g_test_drive && race_driving()) g_drive_serial = (int)race_session_serial(0);
    if (g_test_drive && t >= 1.0 && !race_driving() && race_can_drive() && g_drive_serial != (int)race_session_serial(0)) {
        g_drive_serial = (int)race_session_serial(0);
        say("net: test: mpdrive: in the car at %.1f s of session %d", t, race_session_kind());
        race_start_drive();
    }
    if (g_test_chat_at >= 0 && !g_test_chat_done && t >= g_test_chat_at && (g_role == NET_ROLE_HOST || g_own_slot >= 0)) {
        g_test_chat_done = 1;
        net_chat_send(g_test_chat);
    }
    {
        int k;
        for (k = 0; k < g_test_say_n; k++) {
            if (g_test_say[k].done || race_session_kind() != g_test_say[k].kind || t < g_test_say[k].t) continue;
            if (g_role != NET_ROLE_HOST && g_own_slot < 0) continue;
            g_test_say[k].done = 1;
            say("net: test: mpsay at %.1f s of session %d: %s", t, g_test_say[k].kind, g_test_say[k].text);
            /* "#press:KIND": that button of the pages pressed (apps.c: the vote page's Setup, Request Replay, the monitor's
               Next Session...) */
            if (strncmp(g_test_say[k].text, "#press:", 7) == 0) {
                char kind[NET_CHAT_MAX + 1], *c;
                str_copy(kind, sizeof(kind), g_test_say[k].text + 7);
                for (c = kind; *c; c++) *c = *c == ' ' ? '_' : *c; /* (mpsay's '_' were made spaces) */
                apps_button(kind);
            } else if (strcmp(g_test_say[k].text, "#next") == 0) {
                /* "#next": the host monitor's Next Session (APP_BUTTON_NEXTSESSION, a click of apps.c's) */
                race_next_session();
            } else {
                net_chat_send(g_test_say[k].text);
            }
        }
    }
    if (g_role == NET_ROLE_HOST && g_test_kick >= 0 && !g_test_kick_done && t >= g_test_kick) {
        int k;
        for (k = 0; g_peer && k < NET_PEERS; k++) {
            if (g_peer[k].on && g_peer[k].slot >= 0 && g_slot[g_peer[k].slot].ai >= 0 &&
                (!g_test_kick_name[0] || strcmp(g_peer[k].name, g_test_kick_name) == 0)) {
                g_test_kick_done = 1;
                say("net: test: Boot of %s at %.1f s", g_peer[k].name, t);
                net_boot_ai(g_slot[g_peer[k].slot].ai, "test");
                break;
            }
        }
    }
    if (g_role == NET_ROLE_CLIENT && g_test_ride >= 0 && t >= g_test_ride && g_own_slot < 0 && g_ride < 0) {
        /* "mpride=T" (test): a spectator's Passenger Select at the session's clock T on the first client's car (from T, once
           that car is shown here); "mpride=T,host" on the host's own car. */
        int s;
        for (s = 0; s < NET_SLOTS; s++) {
            int host = (g_slot[s].role & NET_VR_HOST) != 0;
            if (g_slot[s].used && (g_test_ride_host ? host : !(g_slot[s].role & (NET_VR_AI | NET_VR_SPECTATOR | NET_VR_HOST))) && g_slot[s].ai >= 0 &&
                slot_of_ai(g_slot[s].ai) == s)
                break;
        }
        if (s < NET_SLOTS) {
            g_test_ride = -1;
            say("net: test: mpride at %.1f s: Passenger Select on %s", t, slot_name(s));
            net_passenger_select(g_slot[s].ai);
        }
    }
    if (g_role != NET_ROLE_NONE && g_test_swap >= 0 && t >= g_test_swap && own_slot() >= 0 && g_slot[own_slot()].co_n > 0 &&
        (g_test_swap_v <= 0 || (race_driving() && phys_speed() * 3.6f >= g_test_swap_v))) {
        /* "mpswap=T[,V]" (test): the driver's Driver Hot Swap at the session's clock T, once a co-driver rides the car (with
           V, from then on the first moment the car goes faster than V km/h); on the host too (its own car). */
        g_test_swap = -1;
        say("net: test: mpswap at %.2f s (%.1f km/h): Driver Hot Swap", t, (double)(phys_speed() * 3.6f));
        net_hotswap();
    }
    if (g_role == NET_ROLE_CLIENT && g_test_leave >= 0 && !g_test_leave_done && t >= g_test_leave) {
        g_test_leave_done = 1;
        say("net: test: leaving at %.1f s", t);
        net_close("left");
    }
    (void)now;
}

/* The cars shown that disappear (no state younger than Extrapolation Time, spec_multijoueur 11.4) or come back. */
static void hidden_watch(void) {
    int sl;
    if (!race_active()) return;
    for (sl = 0; sl < NET_SLOTS; sl++) {
        Slot *s2 = &g_slot[sl];
        int h;
        if (!s2->used || s2->local || s2->ai < 0 || !ai_remote(s2->ai)) continue;
        h = ai_remote_hidden(s2->ai);
        if (h == s2->hidden) continue;
        s2->hidden = h;
        if (s2->rc.has || !h)
            say("net: slot %d (%s) %s at %.2f s (its latest state %.2f s old)", sl, s2->name, h ? "hidden" : "shown again", race_clock(),
                s2->rc.has ? race_clock() - s2->rc.s.stamp : -1.0);
    }
}

static void gap_lines(void) {
    int s;
    if (!g_gap) return;
    if (race_active()) {
        /* The weather this machine has (the server's on a client), every 5 s of the session's clock. */
        static double wx_t = -1.0;
        double t = race_clock();
        if (t < wx_t || t - wx_t >= 5.0) {
            WeatherState w;
            weather_state(&w);
            wx_t = t;
            say("mpgap weather t=%.2f seed=0x%08X cond=%.4f clouds=%.4f rain=%.4f won=%.4f woff=%.4f air=%.2f track=%.2f", t, weather_seed(),
                (double)weather_cond_now(), (double)w.clouds, (double)w.rain, (double)w.wet_on, (double)w.wet_off, (double)w.air, (double)w.track);
        }
    }
    if (race_active()) {
        /* The particles alive here every second of the session's clock (protocol 15: the remote cars' effects shown). */
        static double pt_t = -1.0;
        double t = race_clock();
        if (t < pt_t || t - pt_t >= 1.0) {
            pt_t = t;
            say("mpgap particles t=%.2f live=%d", t, particles_live());
        }
    }
    if (race_active()) {
        /* Every car's garage as this machine has it, once a session 10 s after its start (the same on every machine). */
        static int said_serial = -1;
        if ((int)race_session_serial(0) != said_serial && race_clock() >= 10.0) {
            char line[1200];
            size_t at = 0;
            int pit, spot;
            said_serial = (int)race_session_serial(0);
            at += (size_t)snprintf(line, sizeof(line), "mpgap garages t=%.2f", race_clock());
            for (s = 0; s < NET_SLOTS && at < sizeof(line); s++) {
                if (!g_slot[s].used || (g_slot[s].role & NET_VR_SPECTATOR)) continue;
                slot_garage(s, &pit, &spot);
                at += (size_t)snprintf(line + at, sizeof(line) - at, " %d:%s=%d/%d", s, g_slot[s].name, pit, spot);
            }
            say("%s", line);
        }
    }
    if (race_active()) {
        /* Every car's upgrade code once a session 30 s after its start: its record's (the ready message's) and its car's
           as this machine loaded it (its levels after the track's configuration: the results' UpgradeCode), the same on
           every machine. */
        static int up_serial = -1;
        if ((int)race_session_serial(0) != up_serial && race_clock() >= 30.0) {
            up_serial = (int)race_session_serial(0);
            for (s = 0; s < NET_SLOTS; s++) {
                unsigned char c[8] = {0};
                const unsigned char *r = g_slot[s].upgrade;
                int got;
                if (!g_slot[s].used || (g_slot[s].role & NET_VR_SPECTATOR)) continue;
                if ((g_role == NET_ROLE_HOST && s == g_host_own) || s == g_own_slot) got = phys_def_upgrade_code(0, c);
                else got = g_slot[s].ai >= 0 && ai_upgrade_code(g_slot[s].ai, c);
                say("mpgap upgrades t=%.2f s=%d %s: record %02x%02x%02x%02x %02x%02x%02x%02x, loaded %s%02x%02x%02x%02x %02x%02x%02x%02x", race_clock(), s,
                    g_slot[s].name, r[0], r[1], r[2], r[3], r[4], r[5], r[6], r[7], got ? "" : "(none) ", c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7]);
            }
        }
    }
    if (race_active() && (ai_sc_bits() & NET_SC_ON)) {
        /* While the safety car leads, every second: where it is, this machine's own car and its place in the queue. */
        static double sc_t = -1.0;
        double t = race_clock();
        if (t < sc_t || t - sc_t >= 1.0) {
            AiYellowInfo yi;
            float sp[3] = {0, 0, 0}, sr[9], rl, st, d = -1.0f;
            int body, own = own_slot(), k;
            char dir[8], liv[8];
            sc_t = t;
            ai_yellow_info_peek(&yi);
            if (ai_safety_car(sp, sr, &rl, &st, &body, dir, sizeof(dir), liv, sizeof(liv)) && own >= 0 && g_slot[own].has) {
                for (d = 0, k = 0; k < 3; k++) d += (sp[k] - g_slot[own].pos[k]) * (sp[k] - g_slot[own].pos[k]);
                d = sqrtf(d);
            }
            {
                /* The safety car as the vehicle labels and the contacts take it (ai_sc_rival: shown, its car loaded,
                   Safety Car Collidable). */
                PhysRival rv;
                say("mpgap sclabel t=%.2f rival %d collidable %g", t, ai_sc_rival(&rv), (double)settings_value("Safety Car Collidable", 1.0f));
            }
            say("mpgap caution t=%.2f sc=%d sc_laps=%d queued=%d own: in %d follows %d rank %d file %d status %d, %.1f m from the safety car, %.1f m/s",
                t, ai_sc_bits(), yi.sc_laps, yi.queued, yi.player_in, yi.player_follow, yi.player_rank, yi.player_file, yi.player_status, (double)d,
                own >= 0 ? (double)sqrtf(g_slot[own].vel[0] * g_slot[own].vel[0] + g_slot[own].vel[1] * g_slot[own].vel[1] + g_slot[own].vel[2] * g_slot[own].vel[2]) : 0.0);
        }
    }
    for (s = 0; s < NET_SLOTS; s++) {
        Slot *sl = &g_slot[s];
        if (!sl->used || sl->local || !sl->rc.shown_ok || sl->rc.shown_t == sl->gap_t) continue;
        sl->gap_t = sl->rc.shown_t;
        say("mpgap shown s=%d t=%.4f p=%.3f,%.3f,%.3f age=%.3f lat=%.3f", s, sl->rc.shown_t, (double)sl->rc.pos[0], (double)sl->rc.pos[1],
            (double)sl->rc.pos[2], sl->rc.shown_t - sl->rc.used_stamp, (double)sl->latency);
    }
}

void net_gap_drawn(double t) {
    int s;
    if (!g_gap || g_role == NET_ROLE_NONE || !race_active()) return;
    for (s = 0; s < NET_SLOTS; s++) {
        Slot *sl = &g_slot[s];
        float p[3], r[9];
        if (!sl->used || sl->local || sl->ai < 0 || !sl->rc.shown_ok || !ai_present(sl->ai)) continue;
        ai_pose_shown(sl->ai, p, r);
        say("mpgap drawn s=%d t=%.4f p=%.3f,%.3f,%.3f", s, t, (double)p[0], (double)p[1], (double)p[2]);
    }
}

/* Somebody races in the session (the downloads stay discreet then, netflow.h): this machine's player drives, or a
   client's car moved on the track within the last second (its latest state faster than 1 m/s). */
static int racing_here(double now) {
    int k;
    if (race_active() && race_driving()) return 1;
    for (k = 0; g_peer && k < NET_PEERS; k++) {
        const Peer *pe = &g_peer[k];
        const Slot *sl;
        if (!pe->on || pe->slot < 0 || pe->slot >= NET_SLOTS || now - pe->last_car > 1.0) continue;
        sl = &g_slot[pe->slot];
        if (sl->has && sl->vel[0] * sl->vel[0] + sl->vel[1] * sl->vel[1] + sl->vel[2] * sl->vel[2] > 1.0f) return 1;
    }
    return 0;
}

/* The modern network's line for each stream (~MP Net Rate), with the counts' line every 5 s: its rate now and at most,
   what it sent, what its line was found to carry (and the least since the line before), the round trip, the queue, the
   datagrams lost, the reductions. */
static void rate_line(const char *who, float hz, float top_hz, double per_s, const char *what, double out_bps, NetFlowRate *r, const NetConn *c,
                      double dt) {
    unsigned lost = r->losses;
    double share = c->dg_got + c->dg_lost > 0 ? 100.0 * c->dg_lost / (double)(c->dg_got + c->dg_lost) : 0.0;
    say("net: rate: %s: %.1f Hz now (at most %.0f), %.1f %s/s; out %.0f B/s, its line carries %.0f B/s (least %.0f, top %.0f); "
        "rtt %.0f ms, queue %.0f ms; lost %u datagram(s) in %.0f s (%.2f %% in all), %u reduction(s)", who, (double)hz, (double)top_hz,
        per_s, what, out_bps, r->bps, r->least, r->top, (double)r->m.srtt * 1000.0, (double)r->queue * 1000.0, lost, dt, share, r->cuts);
    r->losses = r->cuts = 0;
    r->least = r->bps;
}

static void rate_lines(double dt) {
    int k;
    if (dt <= 0) return;
    if (g_role == NET_ROLE_HOST) {
        for (k = 0; g_peer && k < NET_PEERS; k++) {
            Peer *pe = &g_peer[k];
            char who[64];
            int n = 0, s;
            if (!pe->on || !pe->ready || pe->rate.top <= 0) continue;
            for (s = 0; s < NET_SLOTS; s++) n += (g_slot[s].used || s == NET_SC_SLOT) && g_slot[s].has && s != pe->slot;
            snprintf(who, sizeof(who), "to %s (%d other car(s), each at %.1f Hz)", pe->name, n, n > 0 ? pe->cars_n / dt / n : 0.0);
            rate_line(who, pe->rate_hz, hz_with(pe->hz), pe->relays_n / dt, "relays", pe->conn.bytes_out / dt, &pe->rate, &pe->conn, dt);
            pe->relays_n = pe->cars_n = 0;
        }
    } else if (g_role == NET_ROLE_CLIENT && g_own_rate.top > 0) {
        rate_line("this machine's car to the server", g_own_hz, hz_with(g_si.hz), g_own_sent_n / dt, "states", g_srv.conn.bytes_out / dt, &g_own_rate,
                  &g_srv.conn, dt);
        g_own_sent_n = 0;
    }
}

void net_frame(void) {
    /* (the DHT's datagrams are larger than the port's: 1,400 bytes read, plat.h's largest) */
    uint8_t d[1500];
    PlatAddr from;
    double now = now_s();
    int n, k, guard;
    if (g_test_cut >= 0 && g_role == NET_ROLE_CLIENT && race_active() && race_clock() >= g_test_cut) {
        /* "mpcut=T,D": the line cut now */
        g_test_cut = -1;
        g_cut_t0 = now;
        say("net: test: mpcut: the line cut at %.2f s for %.0f s", race_clock(), (double)g_test_cut_len);
    }
    if (g_cut_t0 > 0 && now - g_cut_t0 >= g_test_cut_len) {
        g_cut_t0 = 0;
        say("net: test: mpcut: the line back");
    }
    g_cut_on = g_cut_t0 > 0;
    /* "mpvanish=S": the run ends S s after its session began, nothing sent (the process ends as a crash's would). */
    if (g_test_vanish > 0 && race_active()) {
        if (g_quit_t0 <= 0) g_quit_t0 = now;
        if (now - g_quit_t0 > g_test_vanish) {
            say("net: test: mpvanish, %.0f s of session at its clock %.3f s, the machine gone without a word", now - g_quit_t0, race_clock());
            netfind_save();
            plat_exit();
        }
    }
    if (g_test_pit >= 0 && race_active() && race_clock() >= g_test_pit) {
        int s2;
        if (g_test_pit_serial != (int)race_session_serial(0)) {
            g_test_pit_serial = (int)race_session_serial(0);
            memset(g_test_pit_asked, 0, sizeof(g_test_pit_asked));
        }
        for (s2 = 0; s2 < NET_SLOTS; s2++) {
            int ai = s2 == own_slot() ? -1 : g_role == NET_ROLE_HOST && g_slot[s2].used && g_slot[s2].local ? g_slot[s2].ai : -2;
            if (g_test_pit_asked[s2] || ai < -1) continue;
            if (ai_test_pit_car(ai)) {
                g_test_pit_asked[s2] = 1;
                say("net: test: mppit: slot %d (%s) asks for a stop at %.1f s", s2, g_slot[s2].name, race_clock());
            }
        }
    }
    /* "mpquit=S": the run ends S s (real time) after its session began. */
    if (g_test_quit > 0 && race_active()) {
        if (g_quit_t0 <= 0) g_quit_t0 = now;
        if (now - g_quit_t0 > g_test_quit) {
            char line[512];
            if (g_role != NET_ROLE_NONE && net_stats_line(line, sizeof(line))) say("%s", line);
            say("net: test: mpquit, %.0f s of session, the run ends", now - g_quit_t0);
            net_shutdown();
            plat_exit();
        }
    }
    {
        /* ~DHT At Start: the Internet list's node started in the background at the main menu (the first frames), so that
           its table is full when the list opens; a test run only with its local DHT ("mpdhtboot=") */
        static int tried;
        if (!tried && g_role == NET_ROLE_NONE) {
            tried = 1;
            if (port_on(PORT_DHT_AT_START) && port_on(PORT_INTERNET_LIST) && (!g_test_run || g_test_boot[0]) && plat_net_available() &&
                net_option("Multiplayer Enum Type", 1) > 0.5f) {
                g_dht_start_t = now;
                internet_start();
                if (netfind_running()) say("net: the Internet list's DHT node started in the background at the main menu (~DHT At Start)");
            }
        }
    }
    if (g_lsock >= 0) {
        for (guard = 0; guard < 256 && (n = net_recv(g_lsock, &from, d, sizeof(d))) > 0; guard++) query_in(g_lsock, &from, d, n);
    }
    /* the Internet list's node and the list's queries, whatever the role; the router, the hosting test, the
       introductions. The node's socket (a server's query socket, else the list's) changed: the nodes see it under
       another address, its lookups begin again from there (its tokens are the old address's). */
    {
        static int last_sock = -1;
        int ds = g_role == NET_ROLE_HOST && g_qsock >= 0 ? g_qsock : g_lsock;
        if (netfind_running() && ds >= 0 && ds != last_sock) {
            if (last_sock >= 0) netfind_moved(now);
            last_sock = ds;
        }
    }
    netfind_frame(now);
    list_queue_frame(now);
    list_done_watch();
    ways_frame(now);
    {
        /* "mpreach" (test): the network settings' Hosting Test 3 s after the first frame, the run ended 2 s after its outcome */
        static double t0, end_t;
        if (g_test_reach && t0 <= 0) t0 = now;
        if (g_test_reach == 1 && now - t0 > 3.0) {
            g_test_reach = 2;
            net_hosting_test();
        }
        if (g_test_reach == 2 && g_reach >= 2) {
            g_test_reach = 3;
            end_t = now;
        }
        if (g_test_reach == 3 && now - end_t > 2.0) {
            say("net: test: mpreach over, the run ends");
            net_shutdown();
            plat_exit();
        }
    }
    if (g_role == NET_ROLE_NONE) return;
    /* Datagrams in (a bounded number a frame: a flood costs a frame its share, never more). */
    /* (16384 a frame: the downloads' segments of a frame's time at 300 MB/s and more) */
    for (guard = 0; guard < 16384 && g_sock >= 0 && (n = net_recv(g_sock, &from, d, sizeof(d))) != 0; guard++) {
        NetHeader nh;
        int noff;
        if (n < 0 || g_cut_on) continue;
        /* the DHT's nodes answering the session socket's reflection (the rendezvous through the DHT) */
        if (rdv_reflect_in(&from, d, n)) continue;
        /* the Internet's ways in, outside any connection (a probe, an introduction, a punch) */
        noff = net_header_read(d, n, &nh);
        if (noff >= 0 && nh.type == NET_NAT) {
            nat_in(g_sock, 1, &from, d + noff, nh.len);
            continue;
        }
        if (g_role == NET_ROLE_HOST) rdv_reached(&from, 1), host_datagram(&from, d, n);
        else if (g_role == NET_ROLE_CLIENT) client_datagram(&from, d, n);
        if (g_role == NET_ROLE_NONE) return;
    }
    if (g_qsock >= 0) {
        for (guard = 0; guard < 64 && (n = net_recv(g_qsock, &from, d, sizeof(d))) > 0; guard++) query_in(g_qsock, &from, d, n);
    }
    test_words(now);
    if (g_role == NET_ROLE_NONE) return;
    if (race_active()) map_build();
    if (g_role == NET_ROLE_HOST) {
        static double rec_t;
        if (now - rec_t >= 1.0 && netfind_running()) {
            /* its signed record's information (netfind_server_info: what a list shows before it answers) */
            NetFindRec r;
            rec_t = now;
            build_si();
            memset(&r, 0, sizeof(r));
            str_copy(r.name, sizeof(r.name), g_si.name);
            str_copy(r.track, sizeof(r.track), g_si.track);
            str_copy(r.rfm, sizeof(r.rfm), g_si.rfm);
            r.players = g_si.players;
            r.max = g_si.max_players;
            r.gport = g_si.public_port ? g_si.public_port : g_si.game_port;
            r.protocol = NET_PROTOCOL;
            r.way = g_si.way;
            memcpy(r.sid, g_si.sid, 8);
            memcpy(r.key, g_si.key, 32);
            /* (once its session's port as the Internet sees it is known, or it is reached as it is: a list joins there) */
            netfind_server_info(port_on(PORT_DHT_RENDEZVOUS) && (g_si.public_port || g_reach == 2) ? &r : 0, now);
        }
        /* the dedicated server advances by its own rule (Server Session End Timeout is a player host's): the dedicated
           program's (dedicated.h) */
        if (g_ded) ded_net_frame(now);
        else host_auto_advance(now);
        host_session_watch();
        host_slots();
        host_garage_watch();
        host_weather_watch(now);
        host_fixed_watch();
        /* the file the server gives for REPLAYFILE: its session's replay written last */
        netdl_host_replay(replay_last_file());
        /* The server's own cars sampled into its pool (sub_52B900: every 0.01 s; the port at each frame with a step). */
        if (race_active()) {
            static double last;
            double t = race_clock();
            if (t != last) {
                last = t;
                for (k = 0; k < NET_SLOTS; k++) {
                    if (!g_slot[k].used || !g_slot[k].local) continue;
                    sample_slot(k, k == g_host_own ? 0 : 1 + g_slot[k].ai);
                }
                /* Its safety car while it is in the session (slot 104, spec_multijoueur 8.9). */
                if (!(ai_sc_bits() & NET_SC_SHOWN) || !sample_slot(NET_SC_SLOT, -1)) g_slot[NET_SC_SLOT].has = 0;
            }
        }
        host_control(now, 0);
        host_grid(0);
        host_standings(now, 0);
        mg_host_frame(now);
        mg_ret_frame(now);
        hold_frame(now);
        /* The crossings before the statuses: the last lap's crossing reaches every machine before the flag. */
        send_crossings();
        status_watch();
        stops_frame(now);
        damage_frame();
        resim_host_frame(now);
        used_frame(now);
        for (k = 0; k < NET_PEERS; k++) {
            Peer *pe = &g_peer[k];
            if (!pe->on) continue;
            if (pe->closing && (now > pe->close_at || netrel_pending(&pe->conn) == 0)) {
                if (now > pe->close_at || netrel_pending(&pe->conn) == 0) {
                    flush_conn(pe, now);
                    drop_peer(pe, "booted", 0);
                    continue;
                }
            }
            /* The transport's 25 s of silence (sub_61AC30); the server's 300 s without a car state (sub_523CB0). */
            if (now - pe->conn.last_recv > 25.0) {
                drop_peer(pe, "timed out", 1);
                continue;
            }
            if (pe->slot >= 0 && now - pe->last_car > 300.0) {
                NetBye b = {4, "Server is not receiving updates from client"};
                uint8_t pl[NET_PAYLOAD];
                send_rel(pe, NET_BYE, pl, net_write_bye(pl, NET_PAYLOAD, &b));
                pe->closing = 1;
                pe->close_at = now + 2.0;
            }
            if (now - pe->ask_t >= CLOCK_ASK_GAP) {
                NetClock c;
                uint8_t pl[NET_PAYLOAD];
                pe->ask_t = now;
                memset(&c, 0, sizeof(c));
                c.seq = ++g_clock_seq;
                c.t_client = now;
                send_msg(pe, NET_CLOCK, pl, net_write_clock(pl, NET_PAYLOAD, &c));
            }
            if (pe->slot >= 0) g_slot[pe->slot].latency = pe->ping * 0.5f;
            /* A spectator watches every car too (spec_multijoueur 6.1). */
            if (pe->ready) relay(pe, now);
        }
        for (k = 0; k < NET_PEERS; k++) {
            if (g_peer[k].on) flush_conn(&g_peer[k], now);
        }
        /* The files once every peer's session messages are out (docs/MULTIPLAYER.md, "The downloads' speed"): the offer
           and the manifests on the reliable layer, the files' bytes in the downloads' own flow, outside the budget the
           game gives a client (spec_multijoueur 10.3: the race's); quiet while somebody races. */
        {
            int quiet = racing_here(now);
            netdl_host_tick(now, quiet);
            for (k = 0; k < NET_PEERS; k++) {
                if (g_peer[k].on && !g_peer[k].closing) netdl_host_frame(k, now, quiet);
            }
        }
    } else {
        client_join_steps(now);
        netdl_client_frame(now, race_active() && race_driving());
        if (g_join_state == NET_JOIN_FAILED && g_role == NET_ROLE_CLIENT && !g_srv.token) {
            net_close(0);
            return;
        }
        if (g_srv.token && g_role == NET_ROLE_CLIENT && mg_backup_frame(now)) return;
        if (g_srv.token) {
            if (now - g_srv.conn.last_recv > 25.0 || (g_srv_gone_t > 0 && now - g_srv_gone_t > 10.0)) {
                server_gone("Connection lost");
                str_copy(g_join_why, sizeof(g_join_why), "Connection lost");
                g_join_state = NET_JOIN_FAILED;
                net_close(0);
                return;
            }
            if (now - g_clock_ask_t >= CLOCK_ASK_GAP) {
                NetClock c;
                uint8_t pl[NET_PAYLOAD];
                g_clock_ask_t = now;
                memset(&c, 0, sizeof(c));
                c.seq = ++g_clock_seq;
                c.t_client = now;
                send_msg(&g_srv, NET_CLOCK, pl, net_write_clock(pl, NET_PAYLOAD, &c));
            }
            for (k = 0; k < NET_SLOTS; k++) g_slot[k].latency = g_rtt * 0.5f;
            clock_frame(now);
            client_session_follow();
            if (race_active()) client_garages();
            client_weather_apply();
            send_crossings();
            status_watch();
            stops_frame(now);
            damage_frame();
            client_send_car(now);
            resim_client_frame(now);
            fx_flush();
            flush_conn(&g_srv, now);
        }
    }
    gap_lines();
    hidden_watch();
    contact_watch();
    mass_watch();
    results_names_watch();
    if (g_role == NET_ROLE_CLIENT || (g_role == NET_ROLE_HOST && !g_ded)) {
        pit_swap_watch();
        swap_frame();
    }
    if (now - g_stats_t >= 5.0) {
        char line[512];
        rate_lines(now - g_stats_t);
        if (net_stats_line(line, sizeof(line))) say("%s", line);
    }
}

int net_stats_line(char *out, size_t cap) {
    double now = now_s(), dt = now - g_stats_t;
    unsigned po = 0, pi = 0, bo = 0, bi = 0, rs = 0, du = 0, rf = 0;
    float rtt = 0, best = 0;
    int k, peers = 0;
    double fl_out, fl_out_b, fl_in_b;
    if (g_role == NET_ROLE_NONE || dt <= 0) return 0;
    fl_out = (double)__atomic_exchange_n(&g_fl_out, 0, __ATOMIC_RELAXED);
    fl_out_b = (double)__atomic_exchange_n(&g_fl_bytes_out, 0, __ATOMIC_RELAXED);
    fl_in_b = (double)g_fl_bytes_in;
    if (g_role == NET_ROLE_HOST) {
        for (k = 0; g_peer && k < NET_PEERS; k++) {
            NetConn *c = &g_peer[k].conn;
            if (!g_peer[k].on) continue;
            peers++;
            po += c->pkts_out, pi += c->pkts_in, bo += c->bytes_out, bi += c->bytes_in, rs += c->resent, du += c->dups, rf += c->refused;
            if (g_peer[k].ping > rtt) rtt = g_peer[k].ping;
            if (best <= 0 || (g_peer[k].ping_best > 0 && g_peer[k].ping_best < best)) best = g_peer[k].ping_best;
            c->pkts_out = c->pkts_in = c->bytes_out = c->bytes_in = c->resent = c->dups = c->refused = 0;
        }
    } else {
        NetConn *c = &g_srv.conn;
        peers = g_srv.token != 0;
        po = c->pkts_out, pi = c->pkts_in, bo = c->bytes_out, bi = c->bytes_in, rs = c->resent, du = c->dups, rf = c->refused;
        rtt = g_rtt;
        best = g_rtt_best;
        c->pkts_out = c->pkts_in = c->bytes_out = c->bytes_in = c->resent = c->dups = c->refused = 0;
    }
    snprintf(out, cap,
             "net: %s, %d %s; out %.1f datagrams/s %.0f B/s, in %.1f/s %.0f B/s; reliable sent again %u, duplicates %u, refused %u + %u; "
             "rtt %.0f ms (best %.0f); car states out %.1f/s, in %.1f/s; own slot %d; files' flow out %.1f datagrams/s %.0f B/s, in %.1f/s %.0f B/s; "
             "damage out %.2f events/s %.1f B/s, in %.2f/s",
             g_role == NET_ROLE_HOST ? "server" : "client", peers, g_role == NET_ROLE_HOST ? "client(s)" : "server", po / dt, bo / dt, pi / dt,
             bi / dt, rs, du, rf, g_refused_pk, (double)rtt * 1000.0, (double)best * 1000.0, g_cars_sent / dt, g_cars_recv / dt,
             own_slot(), fl_out / dt, fl_out_b / dt, (double)g_fl_in / dt, fl_in_b / dt, g_dmg_ev_out / dt, g_dmg_b_out / dt, g_dmg_ev_in / dt);
    g_dmg_ev_out = g_dmg_b_out = g_dmg_ev_in = 0;
    g_fl_in = g_fl_bytes_in = 0;
    g_cars_sent = g_cars_recv = 0;
    g_refused_pk = 0;
    g_stats_t = now;
    g_rate_out = (bo + fl_out_b) / dt;
    g_rate_in = (bi + fl_in_b) / dt;
    return 1;
}

/* ---- the favourites (bookmarks.xml, spec_multijoueur 1.3, 3.2; sub_535520 reads, sub_536A20 writes) ---- */

/* (The favourites' table: above, with the list that asks them.) The profile's bookmarks.xml read again (netproto.c's
   reader: at most 64 KiB and 64 favourites). Its password is not
   kept (the port never keeps a password: the game's file has one; the join page asks for it). */
int net_bookmarks_load(const char *profile_dir) {
    char path[PATH_CAP], *text;
    int fd, n;
    g_book_n = 0;
    if (!profile_dir || !profile_dir[0]) return 0;
    snprintf(path, sizeof(path), "%s/bookmarks.xml", profile_dir);
    fd = plat_open(path, PLAT_O_READ);
    if (fd < 0) return 0;
    text = xmalloc(65536);
    n = plat_read(fd, text, 65536);
    plat_close(fd);
    g_book_n = net_read_bookmarks(text, n, g_book, BOOK_MAX);
    free(text);
    return g_book_n;
}

int net_bookmark_count(void) {
    return g_book_n;
}

const char *net_bookmark_name(int i) {
    return i >= 0 && i < g_book_n ? g_book[i].name : "";
}

/* A favourite asked for its information: it comes into the server list (MatcherAddServer, its query port: the game
   port less 100, the port's rule for a server's two ports). */
void net_bookmark_query(int i) {
    char a[96];
    if (i < 0 || i >= g_book_n) return;
    snprintf(a, sizeof(a), strchr(g_book[i].ip, ':') ? "[%s]:%d" : "%s:%d", g_book[i].ip, g_book[i].port > 100 ? g_book[i].port - 100 : g_book[i].port);
    net_add_server(a);
}

static void book_text(char *out, size_t cap, const char *s) {
    size_t n = 0;
    for (; s && *s && n + 7 < cap; s++) {
        const char *ent = *s == '&' ? "&amp;" : *s == '<' ? "&lt;" : *s == '>' ? "&gt;" : 0;
        if (ent) {
            memcpy(out + n, ent, strlen(ent));
            n += strlen(ent);
        } else if ((unsigned char)*s >= 32) {
            out[n++] = *s;
        }
    }
    out[n] = 0;
}

/* The vote page's Bookmark (APP_BUTTON_MULTIPLAYER_BOOKMARK): the server this client joined added to the profile's
   bookmarks.xml (written whole, the game's lines), once. 1 written. */
int net_bookmark_add(void) {
    char path[PATH_CAP], ip[64], *out, name[2 * (NET_GAME_MAX + 1) * 3], comment[300];
    size_t cap = 2048 + (size_t)BOOK_MAX * 512, n = 0;
    int k, fd, ok;
    if (g_role != NET_ROLE_CLIENT || !g_profile_dir[0]) return 0;
    net_bookmarks_load(g_profile_dir);
    na_host_text(&g_srv.addr, ip, sizeof(ip));
    for (k = 0; k < g_book_n; k++) {
        if (strcmp(g_book[k].ip, ip) == 0 && g_book[k].port == g_srv.addr.port) return 0;
    }
    if (g_book_n >= BOOK_MAX) return 0;
    str_copy(g_book[g_book_n].name, sizeof(g_book[0].name), g_si.name);
    str_copy(g_book[g_book_n].ip, sizeof(g_book[0].ip), ip);
    g_book[g_book_n].port = g_srv.addr.port;
    g_book[g_book_n].comment[0] = 0;
    g_book_n++;
    out = xmalloc(cap);
    n += (size_t)snprintf(out + n, cap - n, "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<bookmarklist>\n");
    for (k = 0; k < g_book_n && n < cap; k++) {
        book_text(name, sizeof(name), g_book[k].name);
        book_text(comment, sizeof(comment), g_book[k].comment);
        n += (size_t)snprintf(out + n, cap - n,
                              "  <bookmark>\n    <name>%s</name>\n    <ip>%s</ip>\n    <port>%i</port>\n    <password></password>\n"
                              "    <comment>%s</comment>\n  </bookmark>\n",
                              name, g_book[k].ip, g_book[k].port, comment);
    }
    if (n < cap) n += (size_t)snprintf(out + n, cap - n, "</bookmarklist>\n");
    snprintf(path, sizeof(path), "%s/bookmarks.xml", g_profile_dir);
    fd = plat_open(path, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC);
    ok = fd >= 0 && n < cap && plat_write(fd, out, n) == (int)n;
    if (fd >= 0) plat_close(fd);
    free(out);
    say("net: bookmark \"%s\" %s:%u %s", g_si.name, ip, g_srv.addr.port, ok ? "added to bookmarks.xml" : "NOT written");
    return ok;
}
