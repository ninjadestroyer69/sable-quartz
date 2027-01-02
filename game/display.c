/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "display.h"

#include "common.h"
#include "fsutil.h"
#include "gfx.h"
#include "image.h"
#include "plat.h"
#include "port.h"
#include "rfm.h"
#include "settings.h"

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The display and the 2D interface as the game lays them out (display.h; spec_pc_video §1 to §4, §6, §9). Written from
   the spec's prose, nothing of the exe copied: the sub_ numbers below are landmarks only. */

static void (*g_log)(const char *line);
static DisplayKeys g_keys = {0, 1, 0, 0, 0, 0, 0, 0, 0, "", {800, 600}, {8000, 6000}, 0, 0, -1, 25, 150, 8, 34.0f, 0};
/* The game folder display_load was given (the cursors of its rFactor.exe). */
static char g_root[PATH_CAP];

static UiZone g_zone;
static int g_zone_ok;
static unsigned g_zone_changes;

/* What display_frame reads once a frame. */
static int g_surface_w, g_surface_h;
static unsigned g_surface_n;
static int g_no_limiter = 1;
static int g_map_zone;

/* The "prof disp:" line. */
static unsigned g_frames;
static uint64_t g_cost_us, g_limit_us;
static unsigned g_limited, g_focus_pauses, g_cursor_changes;
/* The pictures presented outside the main loop's frames (display_limit_screen) and those the limiter held. */
static unsigned g_screens, g_screens_held;
static uint64_t g_screens_held_us;
static int g_in_screen;

/* ---- the zone (§4.1, sub_48DFA0 as a landmark) ---- */

void display_zone_for(int w, int h, int widescreen_ui, UiZone *z) {
    float r = h > 0 ? (float)w / (float)h : 1.0f;
    memset(z, 0, sizeof(*z));
    z->screen_w = w;
    z->screen_h = h;
    z->h = h;
    z->y = 0;
    if (r + 0.05f >= 3.75f) {
        /* Triple screen: the central third whatever WidescreenUI. */
        z->w = (int)((float)w / 3.0f);
        z->x = z->w;
        z->third = 1;
    } else if (r > 1.34f && !widescreen_ui) {
        /* A 4:3 band: the float just under 4/3 (a pixel less than 4/3 exactly), truncated; centred, rounded down. */
        z->w = (int)((float)w * (1.3333332538f / r));
        z->x = (w - z->w) >> 1;
    } else {
        z->w = w;
        z->x = 0;
    }
    z->narrower = z->w < w;
}

const UiZone *display_zone(void) {
    int w = 0, h = 0;
    gfx_screen_size(&w, &h);
    /* A minimised window (0 x 0) keeps the zone it had. */
    if (w > 0 && h > 0 && (!g_zone_ok || w != g_zone.screen_w || h != g_zone.screen_h)) {
        display_zone_for(w, h, g_keys.widescreen_ui, &g_zone);
        g_zone_ok = 1;
        g_zone_changes++;
        if (g_log) {
            char line[200];
            snprintf(line, sizeof(line), "display: screen %dx%d, zone %dx%d at %d,%d (WidescreenUI %d%s)", w, h, g_zone.w, g_zone.h, g_zone.x,
                     g_zone.y, g_keys.widescreen_ui, g_zone.third ? ", central third" : g_zone.narrower ? ", 4:3 band" : "");
            g_log(line);
        }
    }
    if (!g_zone_ok) display_zone_for(960, 544, g_keys.widescreen_ui, &g_zone);
    return &g_zone;
}

float display_screen_w(void) {
    return (float)display_zone()->screen_w;
}

float display_screen_h(void) {
    return (float)display_zone()->screen_h;
}

/* ---- the keys (§1.2, §1.4) ---- */

static int config_int(const char *root, const char *key, int def, int *found) {
    char v[32];
    /* No rFm is current yet: Config.ini alone, as the game reads it when it opens the video (sub_495250). */
    if (root && rfm_config_value(root, key, 0, v, sizeof(v)) && v[0]) {
        *found = 1;
        return atoi(v);
    }
    return def;
}

/* A pair "(a, b)" of Config.ini (MinimumVidRes, MaximumVidRes): both or none. */
static void config_pair(const char *root, const char *key, int out[2], int *found) {
    char v[64];
    int a, b;
    if (root && rfm_config_value(root, key, 0, v, sizeof(v)) && sscanf(v, " ( %d , %d )", &a, &b) == 2) {
        out[0] = a;
        out[1] = b;
        *found = 1;
    }
}

static int plr_int(const char *key, int def, int lo, int hi) {
    float v = settings_value(key, (float)def);
    if (v < (float)lo) v = (float)lo;
    if (v > (float)hi) v = (float)hi;
    return (int)v;
}

void display_plr_keys(void) {
    float fov = settings_value("Vertical FOV Angle", 34.0f);
    g_keys.delay_video_swap = plr_int("Delay Video Swap", 0, 0, 1);
#ifdef __ANDROID__
    g_keys.max_framerate = plr_int("Max Framerate", 60, INT_MIN + 1, INT_MAX);
#else
    g_keys.max_framerate = plr_int("Max Framerate", 0, INT_MIN + 1, INT_MAX);
#endif
    g_keys.active_sleep = plr_int("Active Sleep Time", -1, -1, 25);
    g_keys.inactive_sleep = plr_int("Inactive Sleep Time", 25, -1, 250);
    g_keys.sky_update_frames = plr_int("Sky Update Frames", 150, 1, INT_MAX);
#ifdef __ANDROID__
    g_keys.shadow_updates = plr_int("Shadow Updates", 1, 0, INT_MAX);
#else
    g_keys.shadow_updates = plr_int("Shadow Updates", 8, 0, INT_MAX);
#endif
    g_keys.vertical_fov = display_vfov_rule(fov, fov);
    g_keys.low_detail_ui = plr_int("Low Detail UI", 0, 0, 1);
}

void display_load(const char *root, void (*log)(const char *line)) {
    int found = 0;
    g_log = log;
    str_copy(g_root, sizeof(g_root), root ? root : "");
    g_keys.widescreen_ui = config_int(root, "WidescreenUI", 1, &found);
    g_keys.fsaa = config_int(root, "FSAA", 0, &found);
    g_keys.vsync = config_int(root, "VSync", 0, &found);
    g_keys.sub_views = config_int(root, "SubViews", 0, &found);
    g_keys.shader_level = config_int(root, "ShaderLevel", 0, &found);
    g_keys.windowed = config_int(root, "WindowedMode", 0, &found);
    g_keys.video_driver = config_int(root, "VideoDriver", 0, &found);
    g_keys.video_mode = config_int(root, "VideoMode", 0, &found);
    if (root && rfm_config_value(root, "VideoGUID", 0, g_keys.video_guid, sizeof(g_keys.video_guid))) found = 1;
    config_pair(root, "MinimumVidRes", g_keys.min_res, &found);
    config_pair(root, "MaximumVidRes", g_keys.max_res, &found);
    g_keys.obj_detail = config_int(root, "ObjDetail", 1, &found);
    g_keys.tex_detail = config_int(root, "TexDetail", 1, &found);
    g_keys.config_read = found;
    display_plr_keys();
    g_zone_ok = 0;
}

const DisplayKeys *display_keys(void) {
    return &g_keys;
}

float display_vfov_rule(float plr, float camera_v) {
    /* Vertical FOV Angle (PLR, 34..100, read bounded): 34 keeps the camera's, any other value is the vertical angle of
       every camera on the car (spec_cameras 4.5; spec_pc_video 1.4, 3.1). */
    float lo = port_on(PORT_FOV_BELOW_34) ? 1.0f : 34.0f;
    if (plr < lo) plr = lo;
    if (plr > 100.0f) plr = 100.0f;
    return plr != 34.0f ? plr : camera_v;
}

float display_attached_vfov(float camera_v) {
    return display_vfov_rule(settings_value("Vertical FOV Angle", 34.0f), camera_v);
}

/* ---- the menus' space (§4.2, §4.3, §9.1) ---- */

void display_menu_map(MenuMap *m) {
    const UiZone *z = display_zone();
    if (port_on(PORT_MENUS_4_3)) {
        /* The Vita's choice: the screen's height for the 600 units, centred, one scale for both axes (960 x 544: 725.3
           x 544 at 117.3), whatever WidescreenUI. */
        float s = (float)z->screen_h / 600.0f;
        m->sx = m->sy = s;
        m->ox = ((float)z->screen_w - 800.0f * s) * 0.5f;
        m->oy = 0.0f;
        m->zone = 0;
    } else {
        /* The game's: 800 x 600 stretched over the zone (x Wz / 800 + Xz, y Hz / 600 + Yz). */
        m->sx = (float)z->w / 800.0f;
        m->sy = (float)z->h / 600.0f;
        m->ox = (float)z->x;
        m->oy = (float)z->y;
        m->zone = 1;
    }
    g_map_zone = m->zone;
}

void display_menu_from_screen(const MenuMap *m, float px, float py, int *x, int *y) {
    *x = (int)((px - m->ox) / m->sx);
    *y = (int)((py - m->oy) / m->sy);
}

int display_mouse_to_menu(int px, int py, int *x, int *y) {
    const UiZone *z = display_zone();
    int W = z->screen_w, H = z->screen_h;
    MenuMap m;
    float xn, yn, f, fx, fy;
    display_menu_map(&m);
    /* Borne to the surface (sub_4A7AE0 as a landmark). */
    if (px < 0) px = 0;
    if (py < 0) py = 0;
    if (px > W - 1) px = W - 1;
    if (py > H - 1) py = H - 1;
    if (!m.zone) {
        display_menu_from_screen(&m, (float)px, (float)py, x, y);
        return *x >= 0 && *x <= 800;
    }
    /* Made 0..2 across and down, then into the zone's 800 x 600 (sub_511250). */
    xn = W > 1 ? 2.0f * (float)px / (float)(W - 1) : 0.0f;
    yn = H > 1 ? 2.0f * (float)py / (float)(H - 1) : 0.0f;
    f = (float)z->w / (float)W;
    fx = (xn - (1.0f - f)) / f * 400.0f;
    fy = yn * 300.0f;
    *x = (int)fx;
    *y = (int)fy;
    return fx >= 0.0f && fx <= 800.0f;
}

/* ---- the cursor (§4.6, §9.2, §9.3; sub_4A7A40, sub_4A5C70, sub_4A5CB0 / sub_4A5CD0 as landmarks) ---- */

static int g_cur_visible = -1, g_cur_shape;
/* The port's pad in the menus (a PC's gamepad standing for the Vita's pad): while it points, the system's pointer is
   moved to the menus' cursor (plat_mouse_warp, display_pad_cursor), so that the game's own cursor shows where it points
   (the Vita draws the port's cross, ~Drawn Cursor). */
static int g_pad_points, g_pad_seen;
static PlatMouse g_pad_mouse;
static unsigned g_pad_buttons;

void display_cursor_files(const char *ui_dir) {
    char exe[PATH_CAP], line[400];
    const char *kept = plat_kept_cursors_dir();
    int k, have_exe = g_root[0] && find_ci(g_root, "rFactor.exe", exe, sizeof(exe));
    size_t n = (size_t)snprintf(line, sizeof(line), "display: cursor shapes:");
    for (k = 0; k < 4; k++) {
        char name[16], path[PATH_CAP];
        const char *from, *note = "";
        int res = 0;
        snprintf(name, sizeof(name), "cursor%d.cur", k);
        if (ui_dir && find_ci(ui_dir, name, path, sizeof(path))) {
            plat_cursor_load(k, path);
            from = name;
        } else if (have_exe && plat_cursor_load_exe(k, exe, 105 + k)) {
            /* The game's own: its exe's resources 105 to 108 (sub_4A7A40). */
            from = "rFactor.exe resource";
            res = 105 + k;
        } else if (kept && kept[0] && (snprintf(name, sizeof(name), "cursor%d.cur", 105 + k), find_ci(kept, name, path, sizeof(path)))) {
            /* A copy made by Open-rFactor holds no rFactor.exe: the same resource, which its installation read from the
               original's exe and kept as a cursor file. */
            plat_cursor_load(k, path);
            from = "rFactor.exe resource";
            res = 105 + k;
            note = " (kept in the copy)";
        } else {
            plat_cursor_load(k, 0);
            from = "the system's";
        }
        if (n < sizeof(line)) n += (size_t)snprintf(line + n, sizeof(line) - n, "%s %d %s", k ? "," : "", k, from);
        if (res && n < sizeof(line)) n += (size_t)snprintf(line + n, sizeof(line) - n, " %d%s", res, note);
    }
    /* A machine with the system's cursor (the Vita draws its own, ~Drawn Cursor). */
    if (g_log && !port_on(PORT_DRAWN_CURSOR)) g_log(line);
}

void display_cursor_show(int visible) {
    visible = visible != 0;
    if (visible == g_cur_visible) return;
    g_cur_visible = visible;
    g_cursor_changes++;
    plat_cursor_show(visible, g_cur_shape);
}

void display_cursor_wait(int on) {
    int shape = on ? 1 : 0;
    if (shape == g_cur_shape) return;
    g_cur_shape = shape;
    if (g_cur_visible >= 0) plat_cursor_show(g_cur_visible, shape);
}

/* The port's pad in the menus (not the game's: spec_pc_entrees 4.3). A button pressed or a stick pushed makes the pad
   the pointer; the mouse moved, a button of it pressed or its wheel turned makes it the mouse again. The cursor's
   visibility follows at the next display_cursor_show. */
int display_pad_pointer(unsigned buttons, int lx, int ly, int rx, int ry) {
    PlatMouse m;
    int mouse, pad;
    plat_mouse(&m);
    if (!m.present) return 0;
    pad = (buttons & ~g_pad_buttons) != 0 || lx < 88 || lx > 168 || ly < 88 || ly > 168 || rx < 88 || rx > 168 || ry < 88 || ry > 168;
    /* A pixel of slack: the pointer moved by display_pad_cursor comes back through the window's points. */
    mouse = g_pad_seen && (abs(m.x - g_pad_mouse.x) > 1 || abs(m.y - g_pad_mouse.y) > 1 || (m.buttons & ~g_pad_mouse.buttons) != 0 || m.wheel != 0);
    if (mouse) g_pad_points = 0;
    else if (pad) g_pad_points = 1;
    g_pad_mouse = m;
    g_pad_buttons = buttons;
    g_pad_seen = 1;
    return g_pad_points;
}

/* While the pad points, the system's pointer follows the menus' cursor (x, y in pixels of the surface): the game's cursor
   is the one seen; nothing when it is already there, nor on a machine that draws its own (~Drawn Cursor). */
int display_pad_cursor(int x, int y) {
    if (!g_pad_points || port_on(PORT_DRAWN_CURSOR)) return 0;
    if (abs(x - g_pad_mouse.x) <= 1 && abs(y - g_pad_mouse.y) <= 1) return 1;
    if (!plat_mouse_warp(x, y)) return 0;
    g_pad_mouse.x = x;
    g_pad_mouse.y = y;
    return 1;
}

/* The port's steps of the menus (the pad's cursor, the cross pad's repeat, the right stick's scroll) were made for a
   loop paced at 60 frames a second by the display (~No Frame Limiter, the Vita): one a frame there. Elsewhere (a PC: any
   refresh rate, Max Framerate) they are counted in sixtieths of a second of real time, four at most a frame. */
int display_menu_ticks(void) {
    static uint64_t prev;
    static double acc;
    uint64_t now;
    int n;
    if (g_no_limiter) return 1;
    now = thread_now_us();
    acc += prev ? (double)(now - prev) * 60e-6 : 0.0;
    prev = now;
    n = (int)acc;
    acc -= n;
    if (n > 4) n = 4;
    return n;
}

/* ---- once a frame ---- */

void display_frame(void) {
    /* The surface's change number (the frames are drawn at its size, taken by the renderer between two frames), then
       the zone checked against the screen's size. */
    g_surface_n = plat_surface_size(&g_surface_w, &g_surface_h);
    display_zone();
    g_no_limiter = port_on(PORT_NO_FRAME_LIMITER);
    g_frames++;
}

void display_note_cost(uint64_t us) {
    g_cost_us += us;
}

void display_menu_frame(void) {
    static const float black[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    if (!g_map_zone || !display_zone()->narrower) return;
    gfx_scissor(0, 0, 0, 0, 0);
    gfx_clear(GFX_CLEAR_COLOR, black);
}

static uint64_t g_sleep_us;
static unsigned g_sleep_unfocused;

void display_loop_sleep(int focus) {
    int ms;
    if (focus) {
        if (g_no_limiter) return;
        ms = plr_int("Active Sleep Time", -1, -1, 25);
    } else {
        ms = plr_int("Inactive Sleep Time", 25, -1, 250);
        g_sleep_unfocused++;
    }
    if (ms >= 0) {
        uint64_t t0 = thread_now_us();
        thread_sleep_us((unsigned)ms * 1000u);
        g_sleep_us += thread_now_us() - t0;
    }
}

uint64_t display_sleep_take(unsigned *unfocused) {
    uint64_t us = g_sleep_us;
    *unfocused = g_sleep_unfocused;
    g_sleep_us = 0;
    g_sleep_unfocused = 0;
    return us;
}

int display_limit_rule(int f, double elapsed) {
    double target;
    if (f == 0) return -1;
    target = 1.0 / fabs((double)f);
    if (target > 1.0) target = 1.0;
    if (elapsed >= target) return -1;
    /* F > 0: the rest in whole milliseconds, truncated (0: a sleep of 0); F < 0: waits, sleeps of 0 until then. */
    return (int)((target - elapsed) * 1000.0);
}

static int g_swap_drop;

int display_swap_may_drop(void) {
    return g_swap_drop;
}

static void limit_frame(void);

void display_limit(void) {
    /* The end of the main loop's frame passes Delay Video Swap to the presentation (sub_48F620 -> sub_48F070), the
       player file's value at that frame (only a PC's renderer reads it: nothing on the Vita). */
    if (g_no_limiter) {
        g_swap_drop = 0;
        return;
    }
    g_swap_drop = plr_int("Delay Video Swap", 0, 0, 1);
    limit_frame();
}

void display_limit_screen(void) {
    /* Every other picture is presented by the same limiter with no Delay Video Swap: it waits (§9.9). */
    g_swap_drop = 0;
    g_no_limiter = port_on(PORT_NO_FRAME_LIMITER);
    g_screens++;
    g_in_screen = 1;
    limit_frame();
    g_in_screen = 0;
}

static int g_dedicated;

void display_dedicated(int on) {
    g_dedicated = on != 0;
}

static void limit_frame(void) {
    static uint64_t last;
    uint64_t now;
    int f;
    if (g_no_limiter || g_dedicated) return;
    f = plr_int("Max Framerate", 0, INT_MIN + 1, INT_MAX);
    now = thread_now_us();
    if (f != 0 && last) {
        int ms = display_limit_rule(f, (double)(now - last) / 1e6);
        if (ms >= 0) {
            g_limited++;
            if (f > 0) {
                thread_sleep_us((unsigned)ms * 1000u);
            } else {
                double target = 1.0 / fabs((double)f);
                if (target > 1.0) target = 1.0;
                while ((double)(thread_now_us() - last) / 1e6 < target) thread_sleep_us(0);
            }
            g_limit_us += thread_now_us() - now;
            if (g_in_screen) {
                g_screens_held++;
                g_screens_held_us += thread_now_us() - now;
            }
        }
    }
    /* The limiter's own clock: its exit, just before the frame is presented (sub_48F070, §9.7). */
    last = thread_now_us();
}

/* ---- Low Detail UI (§1.4, §9.11) ---- */

int display_low_detail_ui(void) {
    /* The PC's option FullColorUI (port choice ~Full Color UI, off: the game's) leaves the interface at full colour. */
    return !port_on(PORT_FULL_COLOR_UI) && plr_int("Low Detail UI", 0, 0, 1);
}

int display_ui_image(uint8_t *rgba, int w, int h) {
    /* The menus' images (sub_516600): DXT5 for an image with alpha (the game: a source of format A8R8G8B8), DXT1
       otherwise, converted without dithering (D3DXLoadSurfaceFromSurface, D3DX_FILTER_NONE). */
    if (!rgba || w <= 0 || h <= 0 || !display_low_detail_ui()) return 0;
    image_dxt_roundtrip(rgba, w, h);
    return 1;
}

int display_ui_font(uint8_t *rgba, int w, int h) {
    /* A bitmap font (sub_5E39C0): A4R4G4B4 when the card's 16-bit format with alpha is that one, which the port's
       renderers always have. */
    if (!rgba || w <= 0 || h <= 0 || !display_low_detail_ui()) return 0;
    image_rgba4444(rgba, w, h);
    return 1;
}

/* ---- frames counted (§9.5) ---- */

#ifdef __ANDROID__
static int g_scene_frame, g_sky_count, g_sun_signal, g_shadow_budget = -1, g_sky_n = 150, g_shadow_n = 1;
#else
static int g_scene_frame, g_sky_count, g_sun_signal, g_shadow_budget = -1, g_sky_n = 150, g_shadow_n = 8;
#endif

void display_scene_start(void) {
    g_sky_n = plr_int("Sky Update Frames", 150, 1, INT_MAX);
#ifdef __ANDROID__
    g_shadow_n = plr_int("Shadow Updates", 1, 0, INT_MAX);
#else
    g_shadow_n = plr_int("Shadow Updates", 8, 0, INT_MAX);
#endif
    g_scene_frame = 0;
    g_sky_count = 0;
}

void display_scene_frame(void) {
    /* The sky's count goes down at every frame; at zero the sun's "direction changed" gets through and the count starts
       again from Sky Update Frames. Shadow Updates static maps a frame, all of them at the scene's first frame. */
    g_sun_signal = 0;
    if (--g_sky_count <= 0) {
        g_sun_signal = 1;
        g_sky_count = g_sky_n;
    }
    g_shadow_budget = g_scene_frame == 0 ? -1 : g_shadow_n;
    g_scene_frame++;
}

int display_sun_signal(void) {
    return g_sun_signal;
}

int display_static_shadow_budget(void) {
    return g_shadow_budget;
}

/* ---- side views, angles ---- */

int display_subviews(const UiZone *z, int sub_views, int rect[3][4]) {
    int W = z->screen_w, H = z->screen_h, t = W / 3;
    memset(rect, 0, sizeof(int) * 12);
    rect[0][2] = W;
    rect[0][3] = H;
    if (sub_views != 2 || !z->narrower) return 1;
    rect[0][0] = t, rect[0][2] = t;
    rect[1][2] = t, rect[1][3] = H;
    rect[2][0] = 2 * t, rect[2][2] = W - 2 * t, rect[2][3] = H;
    return 3;
}

float display_hfov(float v, float w, float h) {
    const float d = 3.14159265f / 180.0f;
    return 2.0f * atanf(tanf(v * 0.5f * d) * w / h) / d;
}

/* ---- the lines ---- */

void display_note_focus_pause(int paused) {
    if (paused) g_focus_pauses++;
}

void display_report(char *out, size_t cap) {
    const UiZone *z = display_zone();
    MenuMap m;
    display_menu_map(&m);
    snprintf(out, cap,
             "display: Config.ini %s: WidescreenUI %d, FSAA %d, VSync %d, SubViews %d, ShaderLevel %d, WindowedMode %d, VideoDriver %d, "
             "VideoMode %d, VideoGUID %s, MinimumVidRes (%d, %d), MaximumVidRes (%d, %d), ObjDetail %d, TexDetail %d; player file: Delay Video Swap %d, Max "
             "Framerate %d, Active Sleep Time %d, Inactive Sleep Time %d, Sky Update Frames %d, Shadow Updates %d, Vertical FOV Angle "
             "%g, Low Detail UI %d; screen %dx%d, zone %dx%d at %d,%d; menus %s %.4f x %.4f at %.2f,%.2f; limiter %s; cursor %s",
             g_keys.config_read ? "read" : "absent (the exe's defaults)", g_keys.widescreen_ui, g_keys.fsaa, g_keys.vsync, g_keys.sub_views,
             g_keys.shader_level, g_keys.windowed, g_keys.video_driver, g_keys.video_mode, g_keys.video_guid[0] ? g_keys.video_guid : "-",
             g_keys.min_res[0], g_keys.min_res[1], g_keys.max_res[0], g_keys.max_res[1], g_keys.obj_detail, g_keys.tex_detail,
             g_keys.delay_video_swap, g_keys.max_framerate,
             g_keys.active_sleep, g_keys.inactive_sleep, g_keys.sky_update_frames, g_keys.shadow_updates, (double)g_keys.vertical_fov,
             g_keys.low_detail_ui, z->screen_w, z->screen_h, z->w, z->h, z->x, z->y,
             m.zone ? "in the zone" : "in the 4:3 box (port, ~Menus 4:3)", (double)m.sx, (double)m.sy, (double)m.ox, (double)m.oy,
             port_on(PORT_NO_FRAME_LIMITER) ? "off (port, ~No Frame Limiter)" : "Max Framerate",
             port_on(PORT_DRAWN_CURSOR) ? "drawn by the port (~Drawn Cursor)" : "the system's");
}

void display_prof_line(char *out, size_t cap, int frames) {
    const UiZone *z = display_zone();
    float f = frames > 0 ? 1.0f / (float)frames : 0.0f;
    snprintf(out, cap,
             "prof disp: %u frames, %.2f us/frame; surface %dx%d (number %u), screen %dx%d (zone worked out %u times), zone %dx%d at "
             "%d,%d, menus %s; limiter %s, %u frames held %.2f ms/frame, pictures outside the loop %u (%u held, %.1f ms); focus pauses "
             "%u; cursor %s shape %d (changes %u); sky signal every %d frames (scene frame %d), static shadows %d a frame",
             g_frames, g_frames ? (float)g_cost_us / (float)g_frames : 0.0f, g_surface_w, g_surface_h, g_surface_n, z->screen_w,
             z->screen_h, g_zone_changes, z->w, z->h, z->x,
             z->y, g_map_zone ? "zone" : "4:3 box", g_no_limiter ? "off" : "on", g_limited, (float)g_limit_us / 1000.0f * f, g_screens,
             g_screens_held, (float)g_screens_held_us / 1000.0f, g_focus_pauses, g_cur_visible > 0 ? "shown" : g_cur_visible == 0 ? "hidden" : "unset", g_cur_shape, g_cursor_changes, g_sky_n,
             g_scene_frame, g_shadow_n);
    g_frames = 0;
    g_cost_us = g_limit_us = 0;
    g_limited = 0;
    g_screens = g_screens_held = 0;
    g_screens_held_us = 0;
}

/* ---- test word "uizone" ---- */

static int near_f(float a, float b, float tol) {
    return fabsf(a - b) <= tol;
}

void display_test(void (*log)(const char *line)) {
    /* The spec's table (§4.1): the screen, the zone with WidescreenUI 0 (Wz, Xz), the menus' scales with 1 and 0. */
    static const struct {
        int w, h, wz0, xz0;
        float s1x, s1y, s0x;
    } rows[] = {
        {800, 600, 800, 0, 1.0f, 1.0f, 1.0f},           {1024, 768, 1024, 0, 1.28f, 1.28f, 1.28f},
        {1280, 1024, 1280, 0, 1.6f, 1.707f, 1.6f},      {1680, 1050, 1399, 140, 2.1f, 1.75f, 1.749f},
        {1920, 1080, 1439, 240, 2.4f, 1.8f, 1.799f},    {2560, 1440, 1919, 320, 3.2f, 2.4f, 2.399f},
        {3840, 2160, 2879, 480, 4.8f, 3.6f, 3.599f},    {2560, 1080, 1439, 560, 3.2f, 1.8f, 1.799f},
        {3440, 1440, 1919, 760, 4.3f, 2.4f, 2.399f},    {3840, 1080, 1439, 1200, 4.8f, 1.8f, 1.799f},
        {5760, 1080, 1920, 1920, 2.4f, 1.8f, 2.4f},     {960, 544, 725, 117, 1.2f, 0.907f, 0.906f},
    };
    static const struct {
        int w, h;
        float hfov;
    } angles[] = {{1024, 768, 44.4f}, {1920, 1080, 57.1f}, {2560, 1080, 71.9f}, {3840, 1080, 94.8f}, {5760, 1080, 117.0f}};
    static const struct {
        int f;
        double e;
        int ms;
    } limits[] = {{0, 0.0, -1},   {60, 0.010, 6},  {60, 0.0165, 0},  {60, 0.020, -1},
                  {1, 0.0, 1000}, {-144, 0.002, 4}, {-144, 0.010, -1}, {-1, 0.5, 500}};
    char line[400];
    int fails = 0, i, ws;
    if (!log) return;
    /* The menus as the game lays them out (the zone), whatever this machine's choice: worked out here from the zone. */
    for (i = 0; i < (int)(sizeof(rows) / sizeof(rows[0])); i++) {
        for (ws = 0; ws <= 1; ws++) {
            UiZone z;
            int ok, k, n;
            float sx, sy, want_sx, want_sy = (float)rows[i].h / 600.0f;
            const char *what[5] = {"zone's left", "zone's centre", "zone's right", "band", "bottom right"};
            int px[5], py[5];
            size_t len;
            display_zone_for(rows[i].w, rows[i].h, ws, &z);
            sx = (float)z.w / 800.0f;
            sy = (float)z.h / 600.0f;
            if (ws) {
                int third = rows[i].w == 5760;
                ok = z.w == (third ? 1920 : rows[i].w) && z.x == (third ? 1920 : 0);
                want_sx = rows[i].s1x;
            } else {
                ok = z.w == rows[i].wz0 && z.x == rows[i].xz0;
                want_sx = rows[i].s0x;
            }
            if (rows[i].w != 1024) ok = ok && near_f(sx, want_sx, 0.0006f) && near_f(sy, ws ? rows[i].s1y : want_sy, 0.0006f);
            ok = ok && z.h == rows[i].h && z.y == 0 && z.narrower == (z.w < rows[i].w);
            len = (size_t)snprintf(line, sizeof(line), "uizone: %dx%d WidescreenUI %d: zone %dx%d at %d,%d%s, menus x %.4f y %.4f, fonts (sx %.4f, sy "
                                   "%.4f) x the OSC's, HUD fonts %.4f x %.4f; %s; mouse",
                                   rows[i].w, rows[i].h, ws, z.w, z.h, z.x, z.y, z.third ? " (central third)" : z.narrower ? " (4:3 band)" : "",
                                   (double)sx, (double)sy, (double)sx, (double)sy, (double)z.w / 1024.0, (double)z.h / 768.0,
                                   ok ? "ok" : "MISMATCH with the spec");
            fails += !ok;
            /* The mouse through this zone: the zone's first, middle and last columns, a point of a band, the corner. */
            px[0] = z.x, py[0] = rows[i].h / 2;
            px[1] = z.x + z.w / 2, py[1] = rows[i].h / 2;
            px[2] = z.x + z.w - 1, py[2] = 0;
            px[3] = z.narrower ? z.x / 2 : -1, py[3] = rows[i].h / 2;
            px[4] = rows[i].w - 1, py[4] = rows[i].h - 1;
            for (k = 0; k < 5; k++) {
                int mx, my, in;
                if (px[k] < 0) continue;
                /* The rule of display_mouse_to_menu with this zone (that function takes this machine's screen). */
                {
                    float xn = rows[i].w > 1 ? 2.0f * (float)px[k] / (float)(rows[i].w - 1) : 0.0f;
                    float yn = rows[i].h > 1 ? 2.0f * (float)py[k] / (float)(rows[i].h - 1) : 0.0f;
                    float f = (float)z.w / (float)rows[i].w, fx = (xn - (1.0f - f)) / f * 400.0f, fy = yn * 300.0f;
                    mx = (int)fx;
                    my = (int)fy;
                    in = fx >= 0.0f && fx <= 800.0f;
                    n = k == 0   ? fx > -1.0f && fx < 1.0f
                        : k == 1 ? fx > 399.0f && fx < 401.0f && in
                        : k == 2 ? fx > 799.0f && fx <= 800.0f && in
                        : k == 3 ? !in
                                 : my == 600 && (z.narrower ? !in : fx > 799.0f && in);
                }
                if (!n) fails++;
                len += (size_t)snprintf(line + len, len < sizeof(line) ? sizeof(line) - len : 0, " %s (%d,%d)->(%d,%d)%s%s", what[k], px[k], py[k], mx,
                                        my, in ? "" : " outside", n ? "" : " MISMATCH");
            }
            log(line);
        }
    }
    {
        /* The same mapping through display_mouse_to_menu on this machine's screen. */
        int mx, my, in = display_mouse_to_menu(display_zone()->screen_w / 2, display_zone()->screen_h / 2, &mx, &my);
        MenuMap m;
        display_menu_map(&m);
        snprintf(line, sizeof(line), "uizone: this screen %dx%d: menus %s (x %.4f y %.4f at %.2f,%.2f); its centre -> (%d,%d)%s",
                 display_zone()->screen_w, display_zone()->screen_h, m.zone ? "in the zone" : "in the 4:3 box (port)", (double)m.sx, (double)m.sy,
                 (double)m.ox, (double)m.oy, mx, my, in ? "" : " outside");
        log(line);
    }
    for (i = 0; i < (int)(sizeof(angles) / sizeof(angles[0])); i++) {
        float a = display_hfov(34.0f, (float)angles[i].w, (float)angles[i].h);
        int ok = near_f(a, angles[i].hfov, 0.06f);
        fails += !ok;
        snprintf(line, sizeof(line), "uizone: Hor+ %dx%d, vertical 34: horizontal %.2f deg (spec %.1f) %s", angles[i].w, angles[i].h, (double)a,
                 (double)angles[i].hfov, ok ? "ok" : "MISMATCH");
        log(line);
    }
    {
        UiZone z;
        int r[3][4], n;
        display_zone_for(1920, 1080, 0, &z);
        n = display_subviews(&z, 2, r);
        snprintf(line, sizeof(line), "uizone: SubViews 2 on 1920x1080 WidescreenUI 0: %d views, centre %d,%d %dx%d, left %d,%d %dx%d, right %d,%d %dx%d", n,
                 r[0][0], r[0][1], r[0][2], r[0][3], r[1][0], r[1][1], r[1][2], r[1][3], r[2][0], r[2][1], r[2][2], r[2][3]);
        fails += n != 3 || r[0][0] != 640 || r[0][2] != 640 || r[2][0] != 1280;
        log(line);
        display_zone_for(1920, 1080, 1, &z);
        n = display_subviews(&z, 2, r);
        fails += n != 1 || r[0][2] != 1920;
    }
    for (i = 0; i < (int)(sizeof(limits) / sizeof(limits[0])); i++) {
        int ms = display_limit_rule(limits[i].f, limits[i].e);
        int ok = ms == limits[i].ms;
        fails += !ok;
        snprintf(line, sizeof(line), "uizone: Max Framerate %d, %.4f s since the limiter's exit: %s %d ms %s", limits[i].f, limits[i].e,
                 ms < 0 ? "no wait" : limits[i].f > 0 ? "sleeps" : "waits", ms < 0 ? 0 : ms, ok ? "ok" : "MISMATCH");
        log(line);
    }
    {
        /* Frames counted: Sky Update Frames 3, Shadow Updates 8 on a scene of 7 frames. */
        int sky = g_sky_n, sh = g_shadow_n, k, first_budget = 0, later_budget = 0;
        char seq[32];
        display_scene_start();
        g_sky_n = 3;
        g_shadow_n = 8;
        for (k = 0; k < 7; k++) {
            display_scene_frame();
            seq[k] = display_sun_signal() ? 'S' : '.';
            if (k == 0) first_budget = display_static_shadow_budget();
            else later_budget = display_static_shadow_budget();
        }
        seq[7] = 0;
        fails += strcmp(seq, "S..S..S") != 0 || first_budget != -1 || later_budget != 8;
        snprintf(line, sizeof(line), "uizone: Sky Update Frames 3 over 7 frames: %s, static shadows %d then %d a frame %s", seq, first_budget,
                 later_budget, strcmp(seq, "S..S..S") == 0 && first_budget == -1 && later_budget == 8 ? "ok" : "MISMATCH");
        log(line);
        g_sky_n = sky;
        g_shadow_n = sh;
        display_scene_start();
    }
    {
        /* Vertical FOV Angle bounded 34..100 (34: the camera's); 1..100 with ~FOV Below 34. */
        static const float plr[5] = {20.0f, 34.0f, 60.0f, 100.0f, 130.0f};
        float want[5] = {52.0f, 52.0f, 60.0f, 100.0f, 100.0f};
        int ok = 1, below = port_on(PORT_FOV_BELOW_34);
        size_t len = (size_t)snprintf(line, sizeof(line), "uizone: Vertical FOV Angle with a camera of 52 deg%s:",
                                      below ? " (~FOV Below 34)" : "");
        if (below) want[0] = 20.0f;
        for (i = 0; i < 5; i++) {
            float v = display_vfov_rule(plr[i], 52.0f);
            ok = ok && v == want[i];
            len += (size_t)snprintf(line + len, len < sizeof(line) ? sizeof(line) - len : 0, " %g->%g", (double)plr[i], (double)v);
        }
        fails += !ok;
        snprintf(line + len, len < sizeof(line) ? sizeof(line) - len : 0, " %s", ok ? "ok" : "MISMATCH");
        log(line);
    }
    snprintf(line, sizeof(line), "uizone: %d mismatches with the spec", fails);
    log(line);
}
