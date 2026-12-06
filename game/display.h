/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/*
 * The display and the 2D interface as the game lays them out (step D2 of the PC version, common part; spec_pc_video
 * §1 to §4, §6, §9; PORTING "Display and 2D interface (step D2), common part"). Common code: the machine gives the
 * surface (gfx_screen_size, plat_surface_size), the mouse and the focus (plat.h); everything the game decides from them
 * is here:
 *   - the interface's zone (Wz, Hz, Xz, Yz) on the surface's real size and WidescreenUI (§4.1), worked out again when the
 *     size changes;
 *   - the menus' 800 x 600 space on the screen (§4.2, §4.3, §9.1): stretched over the zone, or the Vita's 4:3 box (port
 *     choice ~Menus 4:3);
 *   - the mouse brought into the zone's 800 x 600 space (§4.6) and the cursor's rule (§9.2, §9.3);
 *   - the display keys of Config.ini and of the player file with the exe's defaults (§1.2, §1.4 to §1.6), readable by the
 *     platform (the PC's renderer takes FSAA, VSync and Delay Video Swap from them);
 *   - the limiter Max Framerate and the loop's sleeps (§2.3, §6.2, §9.6, §9.7), the frames counted by Sky Update Frames
 *     and Shadow Updates (§9.5);
 *   - the side views of SubViews (§3.2) as a layout.
 */

#include <stddef.h>
#include <stdint.h>

/* The interface's zone (§4.1) on a surface of screen_w x screen_h pixels. */
typedef struct UiZone {
    int screen_w, screen_h; /* the surface */
    int w, h, x, y;         /* Wz, Hz, Xz, Yz */
    int narrower;           /* narrower than the surface: the 4:3 band, or the central third */
    int third;              /* the central third (r + 0.05 >= 3.75) */
} UiZone;

/* §4.1 for a surface of w x h pixels: Hz = h and Yz = 0; r = w / h; r <= 1.34 the whole surface; past it the whole
   surface with WidescreenUI 1, else a 4:3 band of width trunc(w x (1.3333332538 / r)) at (w - Wz) / 2; r + 0.05 >= 3.75
   the central third whatever WidescreenUI. */
void display_zone_for(int w, int h, int widescreen_ui, UiZone *z);
/* The zone of the screen the frames are drawn at now (gfx_screen_size), with Config.ini's WidescreenUI. */
const UiZone *display_zone(void);
/* The screen's size as floats (the size the 3D views and the HUD take). */
float display_screen_w(void);
float display_screen_h(void);

/* The display keys (§1.2, §1.4): Config.ini [COMPONENTS], read once at start (the game reads them once, when it opens
   the video), the exe's defaults for those it lacks; and those of the player file, read again with display_plr_keys
   (bounded as the game bounds them). The platform may read them (the PC: FSAA for its multisampling, VSync and Delay
   Video Swap for its presentation, WidescreenUI and SubViews through the zone). */
typedef struct DisplayKeys {
    int config_read;      /* 1 when Config.ini was found */
    int widescreen_ui;    /* WidescreenUI, 1 */
    int fsaa;             /* FSAA, 0: 2, 3, 4, 6, 16 samples, 32..36 the driver's non-maskable qualities 0..4 (§1.5) */
    int vsync;            /* VSync, 0 (the game: full screen only, §1.6) */
    int sub_views;        /* SubViews, 0 (2: the side views, §3.2) */
    int shader_level;     /* ShaderLevel, 0 (shaders.c: 1 DX7, 2 DX8, 3 DX9; 0 and the rest: the card's own level) */
    int windowed;         /* WindowedMode, 0 (also: the gamma fades are not made in a window, intro.h) */
    /* The video mode the game opens (§2.1, §2.2; the PC's option UseConfigVideoMode, the PC's own window otherwise). */
    int video_driver;     /* VideoDriver, 0: the adapter's number in Direct3D's order */
    int video_mode;       /* VideoMode, 0: the index in the game's list of the adapter's modes */
    char video_guid[48];  /* VideoGUID, "": the adapter's identifier as rF Config.exe wrote it */
    int min_res[2];       /* MinimumVidRes, (800, 600) */
    int max_res[2];       /* MaximumVidRes, (8000, 6000) */
    int obj_detail;       /* ObjDetail, 1: the DISPLAY preset's Auto (settings_display_preset_frame) */
    int tex_detail;       /* TexDetail, 1: the same */
    /* The player file's (display_plr_keys). */
    int delay_video_swap; /* Delay Video Swap, 0 */
    int max_framerate;    /* Max Framerate, 0 (positive: sleep; negative: busy wait) */
    int active_sleep;     /* Active Sleep Time, -1 (-1..25 ms; -1 none) */
    int inactive_sleep;   /* Inactive Sleep Time, 25 (-1..250 ms) */
    int sky_update_frames;/* Sky Update Frames, 150 (1 and more) */
    int shadow_updates;   /* Shadow Updates, 8 (0 and more) */
    float vertical_fov;   /* Vertical FOV Angle, 34..100 (34: the cameras' own; 1..100 with ~FOV Below 34) */
    int low_detail_ui;    /* Low Detail UI, 0 (0..1): the interface's images and fonts made lighter (display_ui_*) */
} DisplayKeys;

/* Reads Config.ini under the game folder (0: the defaults) and the player file's keys as they are now. Called once at
   start, before the display opens. log: the line writer (0 none). */
void display_load(const char *root, void (*log)(const char *line));
const DisplayKeys *display_keys(void);
/* Reads the player file's keys again (a profile loaded, an option changed). */
void display_plr_keys(void);
/* One line for log.txt: the keys and the zone. */
void display_report(char *out, size_t cap);

/* The menus' 800 x 600 space on the screen: x_screen = ox + x * sx, y_screen = oy + y * sy, sizes w * sx, h * sy.
   zone: 1 when it is the game's (the zone stretched, the text placed with the game's roundings, §9.1), 0 for the Vita's
   4:3 box (port choice ~Menus 4:3: the screen's height for 600, centred, one scale for both axes). */
typedef struct MenuMap {
    float ox, oy, sx, sy;
    int zone;
} MenuMap;
void display_menu_map(MenuMap *m);
/* A point of the screen (pixels) in the menus' space through that map (the Vita's touch screen). */
void display_menu_from_screen(const MenuMap *m, float px, float py, int *x, int *y);
/* The mouse at (px, py), pixels of the surface, in the menus' space (§4.6): borne to the surface, made 0..2 across
   (divided by width - 1 and height - 1), then x = (xn - (1 - Wz / width)) / (Wz / width) x 400 and y = yn x 300 with the
   zone; with the Vita's 4:3 box, the box's inverse. Returns 1 when the point is on the zone (0 <= x < 800): outside, in
   the bands, nothing can be clicked. */
int display_mouse_to_menu(int px, int py, int *x, int *y);

/* The cursor (§4.6, §9.2, §9.3). display_cursor_files hands the platform the four shapes the game loads (sub_4A7A40):
   cursor0.cur .. cursor3.cur of OptionsDir (the interface's folder) where they exist, else the cursor resources 105 to
   108 of the player's rFactor.exe (in the game folder given to display_load: read where it lies when the program
   starts, never copied), else, in a copy made by Open-rFactor (which holds no rFactor.exe), the same resources its
   installation kept as cursor files (plat_kept_cursors_dir), else the system's own (the port: no exe, or a machine that
   cannot read it). display_cursor_show
   sets it shown or hidden (visible in the menus and at the monitor, and in the car's Escape box; hidden in the car, on
   the way to a session's load and during videos); display_cursor_wait gives shape 1 (waiting) during a blocking load
   (an rFm's) and shape 0 again after it. Only a change reaches the platform. */
void display_cursor_files(const char *ui_dir);
void display_cursor_show(int visible);
void display_cursor_wait(int on);
/* The port's pad in the menus (port tool: the game has no pad navigation; a PC's gamepad stands for the Vita's pad),
   once a frame with the pad read (its buttons, its sticks 0..255): a button pressed or a stick pushed makes the pad the
   pointer (the system's pointer moved to the menus' cursor by display_pad_cursor: the game's cursor shows it), the
   mouse moved, clicked or its wheel turned the mouse again. Returns 1 while the pad points; always 0 without a mouse
   (the Vita: its cursor is the port's cross anyway, ~Drawn Cursor). */
int display_pad_pointer(unsigned buttons, int lx, int ly, int rx, int ry);
/* The menus' cursor in pixels of the surface, once a menu frame: while the pad points, the system's pointer is put
   there (plat_mouse_warp); 1 when it is there, 0 when it could not be (no focus, a test's mouse). */
int display_pad_cursor(int x, int y);
/* The port's steps of the menus this frame (the pad's cursor, the cross pad's repeat, the right stick's scroll): 1 where
   the display paces the loop at 60 Hz (~No Frame Limiter, the Vita), else the sixtieths of a second gone by (0..4). */
int display_menu_ticks(void);

/* Once a frame, at the top of the main loop: the zone checked against the screen's size (a resizable window), the
   per-frame choices read, and the frame counted for the "prof disp:" line. */
void display_frame(void);
/* The menus' frame, after glview_begin: with the game's zone narrower than the surface, the whole surface cleared
   before the menus (the bands keep nothing of the 3D; the game clears and presents the whole screen at each passage
   between the track and the menus, §4.2, §7.4 point 5). Nothing with the Vita's 4:3 box (its frame begins cleared). */
void display_menu_frame(void);
/* The loop's sleep (§2.3, §9.6): Inactive Sleep Time while the program has not the focus; Active Sleep Time while it
   has it (not on the Vita: port choice ~No Frame Limiter). */
void display_loop_sleep(int focus);
/* The "perf" lines (main.c): the loop's sleeps since the last call (us) and the frames it slept without the focus. */
uint64_t display_sleep_take(unsigned *unfocused);
/* The limiter Max Framerate (§6.2, §9.7), just before the frame is presented: F > 0 sleeps (1/F - elapsed) in whole
   milliseconds (truncated, 1 s at most) when less than 1/F s went by since the limiter's last exit; F < 0 waits
   (sleeps of 0) until 1/|F| s after it, 1 s at most. Nothing on the Vita (port choice ~No Frame Limiter).
   display_limit before the main loop's frames (menus, driving, the Escape box): their presentation may drop the frame
   with Delay Video Swap; display_limit_screen before any other presentation (loading screens, "Saving Replay", the
   port's messages and its texture conversion, the start's still pictures): the same limiter on the same clock, the
   presentation waits (the game presents every picture through its limiter, sub_48F070, and passes Delay Video Swap only
   from the end of the main loop's frame, sub_48F620; spec 9.9). */
void display_limit(void);
void display_limit_screen(void);
/* Step 5: the dedicated server paces its own loop (Dedicated Target Rate, main.c; spec_multijoueur 7.1): Max Framerate
   then waits for nothing. */
void display_dedicated(int on);
/* 1 when the frame about to be presented may be dropped rather than wait for the display (Delay Video Swap, read by
   the PC's renderer at its presentation): the player file's key, for a main loop's frame only. */
int display_swap_may_drop(void);
/* Pure: -1 when the limiter does not wait (F 0, or 1/|F| s gone by since its last exit, 1 s at most); else the rest
   in whole milliseconds, truncated: F > 0 sleeps that long (0: a sleep of 0), F < 0 waits that long by sleeps of 0. */
int display_limit_rule(int f, double elapsed);

/* The vertical angle of a camera on the car (§3.1, spec_cameras 4.5): Vertical FOV Angle of the player file, bounded to
   34..100; 34 keeps the camera's own (camera_v). display_vfov_rule is the same rule on a given value. With the port
   choice ~FOV Below 34 (an option of the PC, off: the game's), the bounds are 1..100. */
float display_attached_vfov(float camera_v);
float display_vfov_rule(float plr, float camera_v);

/* Frames counted as the game counts them (§9.5): a scene's frames from its load. The sky and its light follow every
   frame (the port does so, track.c); Sky Update Frames only lets the sun's "direction changed" signal through once
   every N frames (it starts the static shadows' update), and Shadow Updates is how many static shadow maps a frame
   may make again, all of them at the scene's first frame. The port has no static shadows yet: these are the rule,
   ready for them, shown by the "prof disp:" line. */
void display_scene_start(void);
void display_scene_frame(void);
int display_sun_signal(void);
int display_static_shadow_budget(void);

/* SubViews = 2 (§3.2): while the zone is narrower than the surface, the main view takes the central third and two views
   LEFTVIEW and RIGHTVIEW the side thirds. rect[k] = x, y, w, h of view k (0 centre, 1 left, 2 right). Returns 3 then, 1
   otherwise (rect[0] the whole surface). The port draws the main view whole: the side views' projections the exe makes
   (sub_4379A0) are not what the spec supposed (§9.10: as written they show nothing, and the engine may put a centred
   projection in their place); what the game shows there is to be seen in the game itself before it is drawn. */
int display_subviews(const UiZone *z, int sub_views, int rect[3][4]);
/* Horizontal angle of a view of w x h pixels with vertical angle v (degrees): 2 atan(tan(v / 2) w / h) (§3.1). */
float display_hfov(float v, float w, float h);

/* Low Detail UI (§1.4, §9.11): the player file's key read now (bounded 0..1). With it, the game makes the menus' images
   compressed textures (DXT5 for an image with alpha, DXT1 otherwise, sub_516600) and its bitmap fonts (menus, tooltip,
   HUD, the cockpit's digital displays) 16-bit textures of 4 bits a channel (A4R4G4B4, sub_5E39C0). These change the
   texels as the GPU would read them from those formats (the same picture on every machine): display_ui_image on an
   image of the menus, display_ui_font on a font's sheet, each returning 1 when it changed the texels. The port choice
   ~Full Color UI (the PC's option FullColorUI, off) leaves them at full colour. */
int display_low_detail_ui(void);
int display_ui_image(uint8_t *rgba, int w, int h);
int display_ui_font(uint8_t *rgba, int w, int h);

/* The "prof disp:" line (frames, cost of the display's work per frame, zone, limiter, cursor, focus pauses).
   display_note_cost: the main loop's time in the display's work of a frame (display_frame, the menus' map, the focus,
   the frames counted; the sleeps and the limiter apart), microseconds. */
void display_prof_line(char *out, size_t cap, int frames);
void display_note_cost(uint64_t us);
/* Focus pauses (main.c): counted for the line. */
void display_note_focus_pause(int paused);

/* Test word "uizone" (autotest.txt): the zone, the menus' scales and the mouse's mapping for a list of sizes with
   WidescreenUI 0 and 1, compared to the spec's table; the horizontal angles of §3.2; the limiter's rule; the frame
   counters. Written once to the log. */
void display_test(void (*log)(const char *line));
