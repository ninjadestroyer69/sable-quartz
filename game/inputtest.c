/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "inputtest.h"

#include "ai.h"
#include "common.h"
#include "controls.h"
#include "ffb.h"
#include "fsutil.h"
#include "physics.h"
#include "plat.h"
#include "port.h"
#include "race.h"
#include "settings.h"
#include "stepin.h"
#include "track.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Test words of the game's inputs and force feedback (inputtest.h; spec_pc_entrees 7.6). Port tool: nothing here runs
   without autotest.txt. */

static void (*g_log)(const char *line);
static int g_padcodes, g_capturetest, g_ffblog, g_ffbslider, g_done;
static char g_ffbfile[64];
static float g_slider_end; /* "ffbslider=<v>": the slider left at v; NAN: the keys given back */
static float g_prev_joy[193], g_prev_key[256];
/* "padsim": the script's items (time, stick, throttle, brake) */
#define PADSIM_MAX 64
static float g_ps_t[PADSIM_MAX], g_ps_x[PADSIM_MAX], g_ps_thr[PADSIM_MAX], g_ps_brk[PADSIM_MAX];
static int g_ps_n, g_ps_on;
static double g_ps_t0 = -1.0;
/* "padline[=S[:T]]": the given pad driven round the lap by a simulated driver, S the share of the line's speeds (1), T 1
   for a thumb that pushes the stick fully over whenever the steering misses more than 0.05 of the command */
static int g_pl_on, g_pl_shift, g_pl_thumb;
static float g_pl_share = 1.0f;
/* The port's type 2 codes (PORT_ALL_CONTROLLERS): JOY4.. by the JOY1 code of the same element. */
static float g_prev_more[PLAT_JOY_SLOTS_MAX - PLAT_JOY_SLOTS][193];

void inputtest_words(const char *text, void (*log)(const char *line)) {
    const char *t;
    g_log = log;
    g_padcodes = strstr(text, "padcodes") != 0;
    g_capturetest = strstr(text, "capturetest") != 0;
    t = strstr(text, "ffbslider");
    g_ffbslider = t != 0;
    g_slider_end = t && t[9] == '=' ? (float)atof(t + 10) : NAN;
    t = strstr(text, "padline");
    g_pl_on = t != 0;
    g_pl_share = t && t[7] == '=' ? (float)atof(t + 8) : 1.0f;
    if (!(g_pl_share > 0.2f && g_pl_share < 1.5f)) g_pl_share = 1.0f;
    g_pl_thumb = 0;
    if (t && t[7] == '=') {
        const char *c = strchr(t + 8, ':');
        if (c && c < t + 16) g_pl_thumb = atoi(c + 1) != 0;
    }
    t = strstr(text, "padsim=");
    g_ps_n = 0;
    g_ps_on = t != 0 || g_pl_on;
    g_ps_t0 = -1.0;
    if (t) {
        float x = 0, thr = 0, brk = 0;
        t += 7;
        while (*t > ' ' && g_ps_n < PADSIM_MAX) {
            char *e;
            float v[4] = {0, x, thr, brk};
            int k = 0;
            for (;;) {
                v[k] = (float)strtod(t, &e);
                if (e == t) break;
                t = e;
                k++;
                if (*t != ':' || k == 4) break;
                t++;
            }
            if (k == 0) break;
            g_ps_t[g_ps_n] = v[0];
            g_ps_x[g_ps_n] = x = v[1];
            g_ps_thr[g_ps_n] = thr = v[2];
            g_ps_brk[g_ps_n] = brk = v[3];
            g_ps_n++;
            if (*t == ',') t++;
        }
    }
    t = strstr(text, "ffblog");
    g_ffblog = t != 0;
    g_ffbfile[0] = 0;
    if (t && t[6] == '=') {
        int k = 0;
        t += 7;
        while (*t > ' ' && k < (int)sizeof(g_ffbfile) - 1) g_ffbfile[k++] = *t++;
        g_ffbfile[k] = 0;
    }
}

static void say(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void say(const char *fmt, ...) {
    char line[400];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof(line), fmt, ap);
    va_end(ap);
    if (g_log) g_log(line);
}

/* ---- given devices ---- */

typedef struct TestDev {
    PlatJoyInfo ji[PLAT_JOY_SLOTS_MAX];
    PlatJoyState js[PLAT_JOY_SLOTS_MAX];
    int on[PLAT_JOY_SLOTS_MAX];
    unsigned char keys[256];
} TestDev;

static void dev_clear(TestDev *t) {
    int s, h;
    memset(t, 0, sizeof(*t));
    for (s = 0; s < PLAT_JOY_SLOTS_MAX; s++) {
        for (h = 0; h < PLAT_JOY_HATS; h++) t->js[s].hat[h] = PLAT_HAT_CENTRED;
    }
}

/* A wheel with the G27's axes in slot s: X the wheel (centred), Y and RZ the pedals at rest at their top, slider 1 the
   clutch at rest at its top, slider 0 at its bottom (raw 1: a raw 0 would read as a missing axis), Z, RX, RY missing;
   23 buttons, one hat, force feedback on X. */
static void dev_wheel(TestDev *t, int s) {
    PlatJoyInfo *ji = &t->ji[s];
    PlatJoyState *js = &t->js[s];
    int a;
    snprintf(ji->name, sizeof(ji->name), "Logitech G27 Racing Wheel USB");
    ji->buttons = 23;
    ji->hats = 1;
    ji->axes = (1u << PLAT_AXIS_X) | (1u << PLAT_AXIS_Y) | (1u << PLAT_AXIS_RZ) | (1u << PLAT_AXIS_S0) | (1u << PLAT_AXIS_S1);
    for (a = 0; a < PLAT_JOY_AXES; a++) ji->range_max[a] = 65535;
    ji->ffb = 1;
    ji->actuators = 1;
    ji->actuator[0] = PLAT_AXIS_X;
    js->axis[PLAT_AXIS_X] = 32768;
    js->axis[PLAT_AXIS_Y] = 65535;
    js->axis[PLAT_AXIS_RZ] = 65535;
    js->axis[PLAT_AXIS_S0] = 1;
    js->axis[PLAT_AXIS_S1] = 65535;
    t->on[s] = 1;
}

/* A separate shifter in slot s (a Fanatec ClubSport shifter seen through DirectInput: no axis, 10 buttons, no hat, no
   force feedback). */
static void dev_shifter(TestDev *t, int s) {
    PlatJoyInfo *ji = &t->ji[s];
    snprintf(ji->name, sizeof(ji->name), "FANATEC ClubSport USB Adapter (shifter mode)");
    ji->buttons = 10;
    t->on[s] = 1;
}

static void dev_apply(const TestDev *t) {
    controls_test_devices(t->ji, t->on, t->js, t->keys);
}

/* ---- padcodes ---- */

static int g_fails;

static void check_code(int type, int code, const char *want_name, float want, int check_value) {
    char name[32];
    float v = 0;
    int ok;
    controls_code_value(type, code, &v);
    controls_code_name(type, code, name, sizeof(name));
    ok = strcmp(name, want_name) == 0 && (!check_value || fabsf(v - want) < 0.01f);
    if (!ok) g_fails++;
    if (check_value)
        say("padcodes: (%d, %d) \"%s\" value %.3f (spec \"%s\" %.3f) %s", type, code, name, (double)v, want_name, (double)want, ok ? "ok" : "FAIL");
    else
        say("padcodes: (%d, %d) \"%s\" (spec \"%s\") %s", type, code, name, want_name, ok ? "ok" : "FAIL");
}

/* The G27's file read with the game's pairs: the commands of spec_pc_entrees 2.3 and their names. */
static void check_g27(const char *root) {
    static const struct { const char *cmd, *name; int code; } want[] = {
        {"Clutch In", "JOY1 S1-", 105}, {"Pit Display", "JOY1 B18", 58}, {"Handbrake", "JOY1 B19", 59}, {"Horn", "JOY1 B20", 60},
        {"Rear Look", "JOY1 B21", 61}, {"Push To change camera view", "JOY1 B23", 63}, {"Accelerate", "JOY1 Y-", 4},
        {"Brake", "JOY1 RZ-", 12}, {"Shift Up", "JOY1 B5", 17}, {"Shift Down", "JOY1 B6", 18}, {"Restart Race", "JOY1 B16", 28},
        {"Standings Display", "JOY1 B17", 29},
    };
    char dir[PATH_CAP], found[PATH_CAP];
    uint8_t *text = 0;
    size_t size = 0, i;
    snprintf(dir, sizeof(dir), "%s/UserData/Controller", plat_own_root(root));
    if (!find_ci(dir, "LogitechG27.ini", found, sizeof(found)) || !read_file(found, &text, &size)) {
        say("padcodes: LogitechG27.ini not found");
        return;
    }
    text = xrealloc(text, size + 1);
    text[size] = 0;
    for (i = 0; i < sizeof(want) / sizeof(want[0]); i++) {
        char key[96], name[32];
        const char *p;
        int type = -1, code = -1, ok;
        snprintf(key, sizeof(key), "Control - %s=\"(", want[i].cmd);
        p = strstr((const char *)text, key);
        if (p) sscanf(p + strlen(key), "%d, %d", &type, &code);
        controls_code_name(type, code, name, sizeof(name));
        ok = type == 1 && code == want[i].code && strcmp(name, want[i].name) == 0;
        if (!ok) g_fails++;
        say("padcodes: G27 %s = (%d, %d) \"%s\" (spec (1, %d) \"%s\") %s", want[i].cmd, type, code, name, want[i].code, want[i].name,
            ok ? "ok" : "FAIL");
    }
    free(text);
}

static void padcodes_selftest(const char *root) {
    TestDev t;
    controls_test_game(1);
    dev_clear(&t);
    dev_wheel(&t, 0);
    t.js[0].axis[PLAT_AXIS_S1] = 1;          /* the clutch pressed to its bottom */
    t.js[0].buttons = (1u << 17) | (1u << 22); /* button 18 down; 26 would be past the 23 buttons read */
    t.js[0].buttons |= 1u << 25;
    t.js[0].hat[0] = 4500;                    /* a diagonal: no direction */
    t.js[0].hat[1] = 0;                       /* a second hat the device does not declare */
    dev_wheel(&t, 2);                         /* slot 2 a device; slot 1 empty */
    dev_shifter(&t, 3);                       /* a fourth controller (~All Game Controllers) */
    t.js[3].buttons = 1u << 0;                /* its first button down (a gear) */
    t.keys[30] = 1;                           /* A */
    dev_apply(&t);
    controls_test_poll();
    g_fails = 0;
    check_code(1, 105, "JOY1 S1-", 1.0f, 1);
    check_code(1, 104, "JOY1 S1+", 0.0f, 1);
    check_code(1, 58, "JOY1 B18", 1.0f, 1);
    check_code(1, 59, "JOY1 B19", 0.0f, 1);
    check_code(1, 63, "JOY1 B23", 1.0f, 1);
    check_code(1, 66, "JOY1 B26", 0.0f, 1);
    check_code(1, 70, "JOY1 P0U", 0.0f, 1);
    check_code(1, 71, "JOY1 P0R", 0.0f, 1);
    check_code(1, 74, "JOY1 P1U", 0.0f, 1);
    check_code(1, 6, "JOY1 Z-", 1.0f, 1);
    check_code(1, 5, "JOY1 Z+", 0.0f, 1);
    check_code(1, 30, "JOY2 X+", 0.0f, 1);
    check_code(1, 31, "JOY2 X-", 0.0f, 1);
    check_code(1, 115, "JOY3 Z-", 1.0f, 1);
    check_code(1, 102, "JOY1 S0+", 0.0f, 0);
    check_code(1, 103, "JOY1 S0-", 0.0f, 0);
    check_code(0, 30, "A_KEY", 1.0f, 1);
    check_code(0, 31, "S_KEY", 0.0f, 1);
    t.js[0].hat[0] = 9000; /* the hat exactly right */
    dev_apply(&t);
    controls_test_poll();
    check_code(1, 71, "JOY1 P0R", 1.0f, 1);
    check_code(1, 70, "JOY1 P0U", 0.0f, 1);
    check_code(1, 182, "JOY2 B22", 0.0f, 0);
    check_code(1, 188, "JOY2 B28", 0.0f, 0);
    check_code(1, 183, "JOY3 B23", 0.0f, 0);
    check_code(1, 0, "-EMPTY-", 0.0f, 0);
    check_code(1, 193, "", 0.0f, 0);
    check_code(0, 89, "", 0.0f, 0);
    check_code(0, 28, "ENTER", 0.0f, 0);
    check_code(0, 197, "NUM_LK", 0.0f, 0);
    check_code(0, 156, "KP ENT", 0.0f, 0);
    /* The port's type 2 (~All Game Controllers): JOY4's elements by their JOY1 codes; the game's slots and codes outside
       the JOY1 table are not; off (the Vita), nothing. */
    if (port_on(PORT_ALL_CONTROLLERS)) {
        check_code(2, 4013, "JOY4 B1", 1.0f, 1);
        check_code(2, 4022, "JOY4 B10", 0.0f, 1);
        check_code(2, 4001, "JOY4 X+", 0.0f, 0);
        check_code(2, 4070, "JOY4 P0U", 0.0f, 1);
        check_code(2, 16013, "JOY16 B1", 0.0f, 1);
        check_code(2, 3013, "", 0.0f, 0);
        check_code(2, 4030, "", 0.0f, 0);
        check_code(2, 17013, "", 0.0f, 0);
        check_code(1, 13, "JOY1 B1", 0.0f, 1);
    } else {
        check_code(2, 4013, "", 0.0f, 1);
    }
    check_g27(root);
    say("padcodes: decoding %s (%d failed)", g_fails ? "FAILED" : "ok", g_fails);
    controls_test_devices(0, 0, 0, 0);
    controls_test_game(0);
}

/* Every change of a game code on the real devices. */
static void padcodes_frame(void) {
    int code;
    controls_test_poll();
    for (code = 1; code < 193; code++) {
        float v;
        if (!controls_code_value(1, code, &v) || fabsf(v - g_prev_joy[code]) < 0.01f) continue;
        {
            char name[32];
            controls_code_name(1, code, name, sizeof(name));
            say("pad: %d %s type 1 value %.3f", code, name, (double)v);
        }
        g_prev_joy[code] = v;
    }
    for (code = 1; code < 193 && port_on(PORT_ALL_CONTROLLERS); code++) {
        int n;
        for (n = PLAT_JOY_SLOTS + 1; n <= PLAT_JOY_SLOTS_MAX; n++) {
            float v, *prev = &g_prev_more[n - PLAT_JOY_SLOTS - 1][code];
            int c = n * 1000 + code;
            if (!controls_code_value(2, c, &v) || fabsf(v - *prev) < 0.01f) continue;
            {
                char name[32];
                controls_code_name(2, c, name, sizeof(name));
                say("pad: %d %s type 2 value %.3f", c, name, (double)v);
            }
            *prev = v;
        }
    }
    for (code = 1; code < 256; code++) {
        float v;
        if (!controls_code_value(0, code, &v) || v == g_prev_key[code]) continue;
        {
            char name[32];
            controls_code_name(0, code, name, sizeof(name));
            say("pad: %d %s type 0 value %.0f", code, name, (double)v);
        }
        g_prev_key[code] = v;
    }
}

/* ---- capturetest ---- */

static TestDev g_cap;

/* One frame of the wait with the given devices. */
static void cap_frame(void) {
    dev_apply(&g_cap);
    controls_feed_capture(0, 0);
}

/* The wait begins with the devices as given (their axes' positions taken then). */
static void cap_open(int cmd) {
    dev_apply(&g_cap);
    controls_capture_command(cmd);
}

static void cap_key(int dik) {
    g_cap.keys[dik] = 1;
    cap_frame();
    g_cap.keys[dik] = 0;
    cap_frame();
}

static float center_of(int s, int a) {
    char key[40];
    snprintf(key, sizeof(key), "Axis [%02d, %02d] Center", s, a);
    return settings_value(key, 0.5f);
}

static void cap_check(const char *what, int cmd, int type, int code, int cs, int ca, float center) {
    int t, c, ok;
    char name[32];
    float got = ca >= 0 ? center_of(cs, ca) : 0;
    controls_pair(cmd, &t, &c);
    controls_code_name(t, c, name, sizeof(name));
    ok = t == type && c == code && controls_capture_state() < 0 && (ca < 0 || fabsf(got - center) < 1e-4f);
    if (!ok) g_fails++;
    if (ca >= 0)
        say("capturetest: %s: %s = (%d, %d) \"%s\", Axis [%02d, %02d] Center %.2f (spec (%d, %d), %.2f) %s", what, controls_name(cmd), t, c, name,
            cs, ca, (double)got, type, code, (double)center, ok ? "ok" : "FAIL");
    else
        say("capturetest: %s: %s = (%d, %d) \"%s\" (spec (%d, %d)) %s", what, controls_name(cmd), t, c, name, type, code, ok ? "ok" : "FAIL");
}

static void capturetest(void) {
    static const int axes[4][2] = {{0, PLAT_AXIS_X}, {0, PLAT_AXIS_Y}, {0, PLAT_AXIS_RZ}, {0, PLAT_AXIS_S0}};
    float keep[4];
    int c, k, state;
    controls_test_game(1);
    for (k = 0; k < 4; k++) keep[k] = center_of(axes[k][0], axes[k][1]);
    /* A known layout: every command unbound but these. */
    for (c = 0; c < CTL_COUNT; c++) controls_test_bind(c, 0, 89);
    controls_test_bind(CTL_ACCELERATE, 0, 30);
    controls_test_bind(CTL_STEER_LEFT, 1, 2);
    controls_test_bind(CTL_STEER_RIGHT, 1, 1);
    controls_test_bind(CTL_BRAKE, 1, 12);
    controls_test_bind(CTL_SHIFT_UP, 1, 14);
    controls_test_bind(CTL_HORN, 0, 35);
    controls_test_bind(CTL_PAUSE, 0, 25);
    g_fails = 0;
    dev_clear(&g_cap);
    dev_wheel(&g_cap, 0);
    /* 1. A pedal at rest at its top (Y), pressed: Y-, Center 1 (point 3). */
    cap_open(CTL_ACCELERATE);
    cap_frame();
    g_cap.js[0].axis[PLAT_AXIS_Y] = 20000;
    cap_frame();
    cap_check("pedal at its top", CTL_ACCELERATE, 1, 4, 0, PLAT_AXIS_Y, 1.0f);
    g_cap.js[0].axis[PLAT_AXIS_Y] = 65535;
    /* 2. A pedal at rest at its bottom (slider 0), pressed: S0+, Center 0. */
    cap_open(CTL_HANDBRAKE);
    cap_frame();
    g_cap.js[0].axis[PLAT_AXIS_S0] = 60000;
    cap_frame();
    cap_check("pedal at its bottom", CTL_HANDBRAKE, 1, 102, 0, PLAT_AXIS_S0, 0.0f);
    g_cap.js[0].axis[PLAT_AXIS_S0] = 1;
    /* 3. The wheel's centred axis turned left: X-, Center 0.5 (Steer Right holds X+: combined). */
    cap_open(CTL_STEER_LEFT);
    cap_frame();
    g_cap.js[0].axis[PLAT_AXIS_X] = 1000;
    cap_frame();
    cap_check("centred axis", CTL_STEER_LEFT, 1, 2, 0, PLAT_AXIS_X, 0.5f);
    g_cap.js[0].axis[PLAT_AXIS_X] = 32768;
    /* 4. RZ at rest at its bottom taken on its + half while Brake holds RZ-: Center 0 by point 3, then 0.5 (a combined
       axis of the first controller, point 6). */
    g_cap.js[0].axis[PLAT_AXIS_RZ] = 1;
    cap_open(CTL_CLUTCH);
    cap_frame();
    g_cap.js[0].axis[PLAT_AXIS_RZ] = 50000;
    cap_frame();
    cap_check("combined axis", CTL_CLUTCH, 1, 11, 0, PLAT_AXIS_RZ, 0.5f);
    g_cap.js[0].axis[PLAT_AXIS_RZ] = 1;
    cap_frame();
    /* 5. Escape unbinds (point 4). */
    cap_open(CTL_HORN);
    cap_frame();
    cap_key(1);
    cap_check("Escape", CTL_HORN, 0, 89, 0, -1, 0);
    /* 6. A binding in use (point 5): "JOY1 B2 is currently used for Shift Up.", Enter overwrites, Shift Up unbound. */
    cap_open(CTL_BRAKE);
    cap_frame();
    g_cap.js[0].buttons = 1u << 1;
    cap_frame();
    state = controls_capture_state();
    {
        char q0[160], q1[160];
        controls_query_text(0, q0, sizeof(q0));
        controls_query_text(1, q1, sizeof(q1));
        say("capturetest: in use: state %d, \"%s\" / \"%s\" %s", state, q0, q1, state == 2 ? "ok" : "FAIL");
        if (state != 2) g_fails++;
    }
    cap_frame(); /* still held: no answer */
    cap_key(28);
    g_cap.js[0].buttons = 0;
    cap_frame();
    cap_check("overwritten", CTL_BRAKE, 1, 14, 0, -1, 0);
    cap_check("the other unbound", CTL_SHIFT_UP, 0, 89, 0, -1, 0);
    /* 7. At the question (the button let go), Escape waits again; then a key. */
    cap_open(CTL_LOOK_LEFT);
    cap_frame();
    g_cap.js[0].buttons = 1u << 1;
    cap_frame();
    g_cap.js[0].buttons = 0;
    cap_frame();
    cap_key(1);
    state = controls_capture_state();
    say("capturetest: Escape at the question: state %d %s", state, state == 0 ? "ok" : "FAIL");
    if (state != 0) g_fails++;
    cap_key(47);
    cap_check("retry, then V", CTL_LOOK_LEFT, 0, 47, 0, -1, 0);
    cap_check("Brake kept", CTL_BRAKE, 1, 14, 0, -1, 0);
    /* 8. A reserved key (Caps Lock), then P. */
    cap_open(CTL_PAUSE);
    cap_frame();
    cap_key(58);
    state = controls_capture_state();
    say("capturetest: Caps Lock: state %d %s", state, state == 1 ? "ok" : "FAIL");
    if (state != 1) g_fails++;
    cap_key(25);
    cap_check("reserved, then P", CTL_PAUSE, 0, 25, 0, -1, 0);
    /* 9. A separate shifter in the fourth slot (~All Game Controllers): its button 3 gives the port's pair (2, 4015);
       taken again for another gear, the first one is unbound. Off (the Vita): not seen, Escape. */
    dev_shifter(&g_cap, 3);
    cap_open(CTL_FIRST_GEAR);
    cap_frame();
    g_cap.js[3].buttons = 1u << 2;
    cap_frame();
    g_cap.js[3].buttons = 0;
    cap_frame();
    if (port_on(PORT_ALL_CONTROLLERS)) {
        cap_check("a fourth controller's button", CTL_FIRST_GEAR, 2, 4015, 0, -1, 0);
        cap_open(CTL_SECOND_GEAR);
        cap_frame();
        g_cap.js[3].buttons = 1u << 2;
        cap_frame();
        cap_key(28);
        g_cap.js[3].buttons = 0;
        cap_frame();
        cap_check("taken again", CTL_SECOND_GEAR, 2, 4015, 0, -1, 0);
        cap_check("the first gear unbound", CTL_FIRST_GEAR, 0, 89, 0, -1, 0);
    } else {
        cap_key(1);
        cap_check("a fourth controller unseen (choice off)", CTL_FIRST_GEAR, 0, 89, 0, -1, 0);
    }
    say("capturetest: %s (%d failed)", g_fails ? "FAILED" : "ok", g_fails);
    /* The Centers and the bindings given back. */
    for (k = 0; k < 4; k++) {
        char key[40];
        snprintf(key, sizeof(key), "Axis [%02d, %02d] Center", axes[k][0], axes[k][1]);
        settings_test_value(key, keep[k]);
    }
    controls_test_devices(0, 0, 0, 0);
    controls_test_game(0);
}

/* ---- ffblog: the spec's worked example (5.5) ---- */

static const char *g_ex_text;

static float ex_get(const char *key, float def) {
    return ffb_file_value(g_ex_text, key, def);
}

static void ffb_example(const char *root) {
    static const struct { float lat, g, want_m, want_f; } ex[3] = {{1000.0f, 1.0f, 1.0f, -0.531f}, {1000.0f, 0.8f, 0.896f, -0.436f}, {4000.0f, 1.0f, 1.0f, -1.61f}};
    char dir[PATH_CAP], name[96], found[PATH_CAP];
    uint8_t *text = 0;
    size_t size = 0;
    FfbParams p;
    int i, fails = 0;
    float k;
    snprintf(dir, sizeof(dir), "%s/UserData/Controller", plat_own_root(root));
    snprintf(name, sizeof(name), "%s.ini", g_ffbfile[0] ? g_ffbfile : "LogitechG27");
    if (!find_ci(dir, name, found, sizeof(found)) || !read_file(found, &text, &size)) {
        say("ffblog: %s not found", name);
        return;
    }
    text = xrealloc(text, size + 1);
    /* The zero bytes of a file made from the game's first presets read as blanks (spec 17.4). */
    for (i = 0; i < (int)size; i++) {
        if (!text[i]) text[i] = ' ';
    }
    text[size] = 0;
    g_ex_text = (const char *)text;
    ffb_params_read(&p, ex_get);
    say("ffblog: %s: level %d, exponent %.3f, input max %.0f, output max %.3f, grip function %.3f, weight %.3f, factor %.3f, front grip fract %.3f, "
        "neutral range %.3f",
        name, p.level, (double)p.exponent, (double)p.input_max, (double)p.output_max, (double)p.grip_function, (double)p.grip_weight,
        (double)p.grip_factor, (double)p.front_grip_fract, (double)p.neutral_range);
    for (i = 0; i < 3; i++) {
        FfbSteerIn in;
        FfbSteerState st = {0, 0};
        FfbSteerOut o;
        int ok;
        memset(&in, 0, sizeof(in));
        in.lat_mean = ex[i].lat;
        in.mult = 2.5f;
        in.g[0] = in.g[1] = ex[i].g;
        in.contact[0] = in.contact[1] = 1;
        in.road_front = 2;
        in.dt = 1.0f / 60.0f;
        ffb_steer_force(&p, &in, &st, &o);
        ok = fabsf(o.m - ex[i].want_m) < 0.0015f && fabsf(o.f - ex[i].want_f) < 0.0015f + 0.001f * fabsf(ex[i].want_f);
        if (!ok) fails++;
        say("ffblog: example F %.0f N, g %.2f, SteeringFFBMult 2.5: g^ %.4f m %.4f x %.4f f %.4f (spec m %.3f f %.3f) %s; a first frame through the prediction, "
            "the limit and the neutral zone at n 0: %.4f",
            (double)ex[i].lat, (double)ex[i].g, (double)o.gbar, (double)o.m, (double)o.x, (double)o.f, (double)ex[i].want_m, (double)ex[i].want_f,
            ok ? "ok" : "FAIL", (double)o.out);
    }
    k = ffb_neutral_factor(0.02f, p.neutral_range, p.neutral_function);
    if (fabsf(k - 0.413f) >= 0.0015f) fails++;
    say("ffblog: neutral zone n 0.020 in %.3f: factor %.4f (spec 0.413) %s", (double)p.neutral_range, (double)k, fabsf(k - 0.413f) < 0.0015f ? "ok" : "FAIL");
    say("ffblog: example %s (%d failed)", fails ? "FAILED" : "ok", fails);
    free(text);
}

/* ---- ffbslider: the force feedback strength slider (spec_pc_entrees 18) ---- */

static const char *const k_slider_keys[3] = {"FFB Gain", "FFB steer force input max", "FFB rumble strip pull factor"};

/* The three keys' lines as the profile's controller file holds them on the disk. */
static void slider_file(const char *when) {
    const char *path = controls_file();
    uint8_t *text = 0;
    size_t size = 0;
    int k;
    if (!path[0] || !read_file(path, &text, &size)) {
        say("ffbslider: %s: no controller file", when);
        return;
    }
    text = xrealloc(text, size + 1);
    text[size] = 0;
    for (k = 0; k < 3; k++) {
        /* Line by line over the whole size: a file made from the game's first presets holds zero bytes (17.4). */
        const char *p = (const char *)text, *end = p + size, *q = 0;
        size_t n = strlen(k_slider_keys[k]);
        while (p && !((size_t)(end - p) > n && strncmp(p, k_slider_keys[k], n) == 0 && p[n] == '=')) {
            p = memchr(p, '\n', (size_t)(end - p));
            if (p) p++;
        }
        if (p) {
            const char *c = strstr(p, " //");
            q = p + strcspn(p, "\r\n");
            if (c && c < q) q = c;
        }
        say("ffbslider: %s: file %.*s", when, p ? (int)(q - p) : 7, p ? p : "missing");
    }
    free(text);
}

/* The slider and its keys now; 1 when they are as the rule wants for the value want (NAN: not checked). */
static int slider_line(const char *what, float want, float in_before, float pull_before) {
    const SettingDef *def = settings_find("APP_SLIDER_FORCEFEEDBACKSTRENGTH");
    char text[32], expect[32];
    float v = settings_get(def), gain = settings_value(k_slider_keys[0], 1.0f), in = settings_value(k_slider_keys[1], 11500.0f),
          pull = settings_value(k_slider_keys[2], 1.5f);
    int ok = 1;
    settings_text(def, text, sizeof(text));
    if (!isnan(want)) {
        float in_want = (want < 0 && in_before > 0) || (want > 0 && in_before < 0) ? -in_before : in_before;
        snprintf(expect, sizeof(expect), "%d%%", (int)lroundf(want * 100.0f));
        ok = fabsf(v - want) < 1e-5f && fabsf(gain - fabsf(want)) < 1e-5f && in == in_want &&
             pull == (want < 0 ? -fabsf(pull_before) : fabsf(pull_before)) && strcmp(text, expect) == 0;
    }
    say("ffbslider: %s: slider %.5f \"%s\" | FFB Gain %.5f, input max %.5f, pull factor %.5f%s", what, (double)v, text, (double)gain,
        (double)in, (double)pull, isnan(want) ? "" : ok ? " ok" : " FAIL");
    return ok;
}

static void ffbslider(void) {
    static const float pos[] = {-1.0f, -0.7f, -0.35f, -0.01f, 0.0f, 0.01f, 0.35f, 0.7f, 1.0f};
    const SettingDef *def = settings_find("APP_SLIDER_FORCEFEEDBACKSTRENGTH");
    float keep[3], in, pull;
    int i, fails = 0;
    char what[48];
    if (!def) {
        say("ffbslider: no slider");
        return;
    }
    for (i = 0; i < 3; i++) keep[i] = settings_value(k_slider_keys[i], i == 0 ? 1.0f : i == 1 ? 11500.0f : 1.5f);
    say("ffbslider: APP_SLIDER_FORCEFEEDBACKSTRENGTH: value %s, range %g to %g, step %g; file %s", def->key, (double)def->min,
        (double)def->max, (double)def->step, controls_file());
    slider_file("before");
    settings_ffb_strength_load();
    slider_line("read at the page's entry", NAN, 0, 0);
    /* The bar: each position, the keys written, then the value read again from them as the page's next entry does. */
    for (i = 0; i < (int)(sizeof(pos) / sizeof(pos[0])); i++) {
        in = settings_value(k_slider_keys[1], 11500.0f);
        pull = settings_value(k_slider_keys[2], 1.5f);
        settings_set_fraction(def, (pos[i] + 1.0f) * 0.5f);
        snprintf(what, sizeof(what), "bar at %+.2f", (double)pos[i]);
        fails += !slider_line(what, pos[i], in, pull);
        settings_ffb_strength_load();
        snprintf(what, sizeof(what), "read back after %+.2f", (double)pos[i]);
        /* At 0 the gain is 0: the page reads 0 again whatever the sign. */
        fails += !slider_line(what, pos[i], settings_value(k_slider_keys[1], 11500.0f), settings_value(k_slider_keys[2], 1.5f));
    }
    slider_file("after the bar at +1.00");
    /* The arrows from +0.02 across 0. */
    settings_set(def, 0.02f);
    for (i = 0; i < 4; i++) {
        float before = settings_get(def);
        in = settings_value(k_slider_keys[1], 11500.0f);
        pull = settings_value(k_slider_keys[2], 1.5f);
        settings_step(def, -1);
        snprintf(what, sizeof(what), "left arrow from %+.2f", (double)before);
        fails += !slider_line(what, before - def->step, in, pull);
    }
    slider_file("after the arrows");
    if (!isnan(g_slider_end)) {
        settings_set(def, g_slider_end);
        slider_line("left at the word's value", NAN, 0, 0);
    } else {
        for (i = 0; i < 3; i++) settings_put(k_slider_keys[i], keep[i]);
        settings_ffb_strength_load();
        slider_line("keys given back, read again", NAN, 0, 0);
    }
    slider_file("at the end");
    say("ffbslider: %s (%d failed)", fails ? "FAILED" : "ok", fails);
}

/* "padline": a driver of the given pad round the lap (the pad's steering's tests, PORTING "The pad's steering by the
   force feedback (port choice)"): the steering it wants from the AI's dry line, pure pursuit of its point 0.7 s
   ahead (12 to 45 m): the wheels at atan(wheelbase 2 lat / L^2), over the lock the steering has (the front wheels'
   angle over the command); with the game's rule the stick is that steering; with the pad's column the stick pushes
   towards it, 3 of the stick per unit of the command missing and an integral of 2 a second held to the stick's travel
   (a corner that asks for more than the car gives ends with the stick fully over, as a driver's thumb; with T the
   stick fully over whenever the steering misses more than 0.05 of the command, as a pad's thumb often does); the triggers
   from the speed the game's Brake Help profile gives the waypoint ahead (ai_brake_help_speed, the car's own limit on
   the dry line) times S, the brake eased as the front tyres pass their peak (a threshold braking), the throttle as the
   rear tyres pass theirs; the gears at 95 % of the rev limit or the car's upshift point, down under 55 % of it on the
   brakes, 40 % off them (inputtest_shift). A line each lap (its time, the front tyres' largest slip and its mean, the
   largest distance off the line, the share of the lap with the stick fully over) and every half second. */
static void padline_drive(float *x, float *thr, float *brk) {
    static int hint = -1, frames, laps_seen, full_n, lap_n, last_shift = -100;
    static float xi, off_max, use_max, lock = 0.35f;
    static double use_sum;
    float pos[3], rot[9], left[3], fwd[3], v = phys_speed(), ld, acc = 0, lat, r, rs, e, vt, use4[4], use, off, lap_t, up;
    float st4[4], roll4[4], off4[4][3], wb, ucur = stepin_steer(), ustar;
    PhysProbe pr;
    PadSteer ps;
    TrackPoint tp, q, nq;
    int wp, i;
    frames++;
    phys_pose(pos, rot);
    phys_probe(&pr);
    r = pr.local_rot[1];
    for (i = 0; i < 3; i++) {
        left[i] = rot[i];
        fwd[i] = -rot[6 + i];
    }
    wp = track_nearest_wp(pos, hint, 0);
    if (wp < 0 || !track_line(wp, &tp)) {
        *x = 0;
        *thr = 0;
        *brk = 1.0f;
        return;
    }
    hint = wp;
    /* the aim: the dry line's point ld ahead */
    ld = 0.7f * v;
    ld = ld < 12.0f ? 12.0f : ld > 45.0f ? 45.0f : ld;
    q = tp;
    for (i = 0; i < 400 && acc < ld && q.next >= 0 && track_line(q.next, &nq); i++) {
        float dx = nq.x - q.x, dz = nq.z - q.z;
        acc += sqrtf(dx * dx + dz * dz);
        q = nq;
    }
    lat = (q.x - pos[0]) * left[0] + (q.y - pos[1]) * left[1] + (q.z - pos[2]) * left[2];
    phys_wheels(st4, roll4, off4);
    {
        /* the wheelbase: from the front wheels' middle to the rear's, on the ground */
        float wx[4], wz[4], wsp[4], wwd[4];
        wb = 0;
        if (phys_water_wheels(wx, wz, wsp, wwd)) {
            float dx = 0.5f * (wx[0] + wx[1] - wx[2] - wx[3]), dz = 0.5f * (wz[0] + wz[1] - wz[2] - wz[3]);
            wb = sqrtf(dx * dx + dz * dz);
        }
        if (!(wb > 1.0f && wb < 6.0f)) wb = 2.5f;
    }
    {
        float lon = (q.x - pos[0]) * fwd[0] + (q.y - pos[1]) * fwd[1] + (q.z - pos[2]) * fwd[2], d2 = lat * lat + lon * lon, kap = d2 > 1.0f ? 2.0f * lat / d2 : 0;
        float dw = 0.5f * (fabsf(st4[0]) + fabsf(st4[1]));
        /* the lock: the front wheels' angle over the command (kept while the command is small) */
        if (fabsf(ucur) > 0.05f && dw > 0.001f) lock = dw / fabsf(ucur);
        rs = v * kap;
        ustar = -atanf(wb * kap) / lock;
        ustar = ustar < -1.0f ? -1.0f : ustar > 1.0f ? 1.0f : ustar;
    }
    if (stepin_pad(&ps)) {
        e = ustar - ucur;
        *x = g_pl_thumb && fabsf(e) > 0.05f ? (e > 0 ? 1.0f : -1.0f) : xi + 3.0f * e;
        *x = *x < -1.0f ? -1.0f : *x > 1.0f ? 1.0f : *x;
        xi += 2.0f * e / 60.0f;
        xi = xi < -1.0f ? -1.0f : xi > 1.0f ? 1.0f : xi;
    } else {
        *x = ustar;
        xi = 0;
    }
    /* the speed: the profile at the next waypoint */
    vt = ai_brake_help_speed(tp.next >= 0 ? tp.next : wp);
    vt = vt > 0 ? g_pl_share * vt : 20.0f;
    e = vt - v;
    *thr = e > 0 ? (e > 2.0f ? 1.0f : 0.3f + 0.35f * e) : 0.0f;
    *brk = e < -0.5f ? (e < -3.0f ? 1.0f : -0.33f * e) : 0.0f;
    {
        /* a driver's threshold braking: the pedal eased as the front tyres pass their peak (their last frame's slip) */
        float u4[4], uf;
        phys_wheel_use(u4);
        uf = u4[0] > u4[1] ? u4[0] : u4[1];
        if (uf > 0.9f) *brk *= uf < 1.4f ? 1.0f - (uf - 0.9f) * 1.6f : 0.2f;
        /* and the throttle eased as the rear tyres pass theirs */
        uf = u4[2] > u4[3] ? u4[2] : u4[3];
        if (uf > 0.9f) *thr *= uf < 1.4f ? 1.0f - (uf - 0.9f) * 1.6f : 0.2f;
    }
    /* the gears */
    up = phys_upshift_rpm();
    if (!(up > 0) || up > 0.95f * phys_rev_limit()) up = 0.95f * phys_rev_limit();
    g_pl_shift = 0;
    if (frames - last_shift > 30) {
        if (phys_gear() < 1 || (phys_gear() < phys_gear_count() && phys_rpm() > up)) g_pl_shift = 1;
        else if (phys_gear() > 1 && phys_rpm() < (*brk > 0 ? 0.55f : 0.4f) * up) g_pl_shift = -1;
        if (g_pl_shift) last_shift = frames;
    }
    /* the measures */
    phys_wheel_use(use4);
    use = 0.5f * (use4[0] + use4[1]);
    {
        float dx = 0, dz = 0, ln, ox = pos[0] - tp.x, oz = pos[2] - tp.z;
        if (tp.next >= 0 && track_line(tp.next, &nq)) {
            dx = nq.x - tp.x;
            dz = nq.z - tp.z;
        }
        ln = sqrtf(dx * dx + dz * dz);
        off = ln > 0 ? fabsf(ox * dz - oz * dx) / ln : sqrtf(ox * ox + oz * oz);
    }
    if (use > use_max) use_max = use;
    if (off > off_max) off_max = off;
    use_sum += use;
    lap_n++;
    if (fabsf(*x) > 0.99f) full_n++;
    lap_t = race_last_lap();
    if (race_lap() != laps_seen) {
        laps_seen = race_lap();
        say("padline: lap %d time %.3f s; the front tyres' slip largest %.2f of their peak, mean %.2f; largest %.1f m off the line; the stick "
            "fully over %.1f %% of the lap",
            laps_seen, lap_t, use_max, lap_n ? use_sum / lap_n : 0, off_max, lap_n ? 100.0f * full_n / lap_n : 0);
        use_max = off_max = 0;
        use_sum = 0;
        full_n = lap_n = 0;
    }
    if (frames % 30 == 0)
        say("padline: t %.2f wp %d v %.1f km/h target %.1f stick %.3f steer %.4f wanted %.4f yaw %.3f asked %.3f front slip %.2f off %.1f m gear %d",
            race_clock(), wp, v * 3.6f, vt * 3.6f, *x, ucur, ustar, r, rs, use, off, phys_gear());
    if (frames == 1) {
        char line[1200];
        size_t n = 0;
        int k, cnt = track_line_count();
        for (k = 0; k < cnt && n + 12 < sizeof(line); k += 5) n += (size_t)snprintf(line + n, sizeof(line) - n, " %d:%.0f", k, 3.6f * ai_brake_help_speed(k));
        say("padline: %d waypoints, Brake Help's speeds (km/h) every fifth:%s", cnt, line);
    }
}

int inputtest_shift(void) {
    int s = g_pl_on ? g_pl_shift : 0;
    g_pl_shift = 0;
    return s;
}

/* "padsim": the given pad while driving, its stick and triggers from the script at the game time now. */
static void padsim_frame(void) {
    static TestDev t;
    static int given;
    PlatJoyInfo *ji = &t.ji[0];
    PlatJoyState *js = &t.js[0];
    float x = 0, thr = 0, brk = 0, now;
    int a, i;
    if (!race_driving()) {
        if (given) controls_test_devices(0, 0, 0, 0);
        given = 0;
        return;
    }
    if (g_ps_t0 < 0 && (race_green() || !race_session_is_race())) {
        g_ps_t0 = race_clock();
        say("padsim: the given pad in JOY1, its script from %.2f s of the session's clock, %d items", g_ps_t0, g_ps_n);
    }
    now = g_ps_t0 < 0 ? -1.0f : (float)(race_clock() - g_ps_t0);
    for (i = 0; i < g_ps_n && g_ps_t[i] <= now; i++) {
        x = g_ps_x[i];
        thr = g_ps_thr[i];
        brk = g_ps_brk[i];
    }
    if (g_pl_on && now >= 0) padline_drive(&x, &thr, &brk);
    dev_clear(&t);
    snprintf(ji->name, sizeof(ji->name), "Xbox Controller (XInput)");
    ji->buttons = 16;
    ji->hats = 1;
    ji->axes = (1u << PLAT_AXIS_X) | (1u << PLAT_AXIS_Y) | (1u << PLAT_AXIS_Z) | (1u << PLAT_AXIS_RX) | (1u << PLAT_AXIS_RY) | (1u << PLAT_AXIS_S0) |
               (1u << PLAT_AXIS_S1);
    for (a = 0; a < PLAT_JOY_AXES; a++) ji->range_max[a] = 65535;
    ji->ffb = 1;
    ji->actuators = 2;
    ji->actuator[0] = PLAT_AXIS_X;
    ji->actuator[1] = PLAT_AXIS_Y;
    x = x < -1.0f ? -1.0f : x > 1.0f ? 1.0f : x;
    thr = thr < 0 ? 0 : thr > 1.0f ? 1.0f : thr;
    brk = brk < 0 ? 0 : brk > 1.0f ? 1.0f : brk;
    js->axis[PLAT_AXIS_X] = (int)(32767.5f + 32767.5f * x);
    js->axis[PLAT_AXIS_Y] = 32768;
    js->axis[PLAT_AXIS_RX] = 32768;
    js->axis[PLAT_AXIS_RY] = 32768;
    /* (a raw 0 reads as an axis the device lacks: 1 at the ends, the game's rule, spec_pc_entrees 3.1) */
    js->axis[PLAT_AXIS_Z] = (int)(32767.0f - 32766.0f * thr + 32768.0f * brk);
    js->axis[PLAT_AXIS_S0] = 1 + (int)(65534.0f * brk);
    js->axis[PLAT_AXIS_S1] = 1 + (int)(65534.0f * thr);
    t.on[0] = 1;
    dev_apply(&t);
    given = 1;
}

void inputtest_frame(const char *root) {
    if (g_ps_on) padsim_frame();
    if (!g_padcodes && !g_capturetest && !g_ffblog && !g_ffbslider) return;
    if (!g_done) {
        g_done = 1;
        if (g_padcodes) padcodes_selftest(root);
        if (g_capturetest) capturetest();
        if (g_ffbslider) ffbslider();
        if (g_ffblog) {
            ffb_example(root);
            ffb_test_log(g_log, root, g_ffbfile[0] ? g_ffbfile : 0);
        }
    }
    if (g_padcodes) padcodes_frame();
}
