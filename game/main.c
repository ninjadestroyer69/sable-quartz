/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "ai.h"
#include "apps.h"
#include "audio.h"
#include "content.h"
#include "cockpit.h"
#include "controls.h"
#include "crew.h"
#include "dedicated.h"
#include "display.h"
#include "drone.h"
#include "ffb.h"
#include "steering.h"
#include "inputtest.h"
#include "intro.h"
#include "loadbar.h"
#include "vidstats.h"
#include "fsutil.h"
#include "lang.h"
#include "gamerand.h"
#include "garage.h"
#include "glview.h"
#include "hud.h"
#include "mas.h"
#include "modfs.h"
#include "menu.h"
#include "menumouse.h"
#include "movie.h"
#include "nav.h"
#include "net.h"
#include "netdl.h"
#include "netgate.h"
#include "occl.h"
#include "objects.h"
#include "physics.h"
#include "prof.h"
#include "profile.h"
#include "project.h"
#include "race.h"
#include "replay.h"
#include "rfm.h"
#include "settings.h"
#include "simthread.h"
#include "sound.h"
#include "spotter.h"
#include "srvcopy.h"
#include "lights.h"
#include "shadows.h"
#include "particles.h"
#include "vfx.h"
#include "shot.h"
#include "sky.h"
#include "spin.h"
#include "shaders.h"
#include "stepin.h"
#include "studio.h"
#include "texcache.h"
#include "textinput.h"
#include "theme.h"
#include "trace.h"
#include "track.h"
#include "ui.h"
#include "uikeys.h"
#include "weather_fx.h"
#include "cartool.h"
#include "wipertool.h"
#include "camera.h"
#include "kiosk.h"
#include "pylon.h"

#include "plat.h"
#include "port.h"
#include "porttext.h"

#include <ctype.h>
#include <stdio.h>
#include <math.h>
#include <strings.h>

/* The screen the frames are drawn at (display.h: the surface's real size; 960 x 544 on the Vita, a window that may
   change size on a PC): the 3D views take all of it, the HUD and the menus their zone. */
#define SCREEN_W display_screen_w()
#define SCREEN_H display_screen_h()

static int g_log = -1;
static const Menu *g_menu;

/* Each line opens, appends and closes the file, so the log survives a crash
   and is readable while the game runs (Vita3K only flushes on close). */
/* Port tool: the lines of the 5 s block of measures ("perf:", "prof ...") are kept (log_hold) and written together by
   one open and one close (log_release), beside the steps of the next driving frame. Measured on the console (13 November
   2026): each line opened, appended and closed the file, and the ten lines of a block cost 0.4 to 0.5 s in one frame
   every 5 s ("longest frame"), that the simulation then caught up. Any other line is written at once, after the lines
   kept. */
static char *g_log_kept;
static size_t g_log_kept_len, g_log_kept_cap;
static int g_log_holding;
static void log_release(void);

/* A file of the port's folder (plat_port_dir: ux0:data/rfvita on the Vita). */
static void port_path(char *out, size_t cap, const char *name) {
    snprintf(out, cap, "%s/%s", plat_port_dir(), name);
}

/* Export diagnostic logs to public Download for easy retrieval (Android, no root/PC). */
static void log_export_public_file(const char *name, const char *dst_name) {
    char src[PATH_CAP];
    char dst[PATH_CAP];
    FILE *in, *out;
    char buf[4096];
    size_t n;
    port_path(src, sizeof(src), name);
    in = fopen(src, "rb");
    if (!in) return;
    snprintf(dst, sizeof(dst), "/storage/emulated/0/Download/%s", dst_name);
    out = fopen(dst, "wb");
    if (!out) { fclose(in); return; }
    while ((n = fread(buf, 1, sizeof(buf), in)) > 0) fwrite(buf, 1, n, out);
    fclose(out);
    fclose(in);
}

static void log_export_public(void) {
    static uint64_t last_us;
    uint64_t now = thread_now_us();
    if (last_us && now - last_us < 5000000ull) return;
    last_us = now;
    log_export_public_file("log.txt", "MFactor-log.txt");
    log_export_public_file("log_1.txt", "MFactor-log_1.txt");
    log_export_public_file("log_2.txt", "MFactor-log_2.txt");
    log_export_public_file("log_3.txt", "MFactor-log_3.txt");
}

static void log_line(const char *text) {
    char path[PATH_CAP];
    int fd;
    int flags = PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_APPEND;
    plat_log_echo(text);
    if (g_log_holding) {
        size_t n = strlen(text);
        if (g_log_kept_len + n + 2 > g_log_kept_cap) {
            size_t cap = (g_log_kept_cap ? g_log_kept_cap * 2 : 16384) + n + 2;
            char *p = realloc(g_log_kept, cap);
            if (p) {
                g_log_kept = p;
                g_log_kept_cap = cap;
            }
        }
        if (g_log_kept_len + n + 2 <= g_log_kept_cap) {
            memcpy(g_log_kept + g_log_kept_len, text, n);
            g_log_kept_len += n;
            g_log_kept[g_log_kept_len++] = '\n';
            return;
        }
    }
    if (g_log_kept_len) log_release();
    if (g_log < 0) {
        plat_port_dir_make();
        /* Port tool: the logs of the three runs before this one stay (log_1.txt the last, log_3.txt the oldest), and
           the shaders' log with them, under the same numbers: a run that went wrong is still there after the next. */
        port_path(path, sizeof(path), "log.txt");
        fs_rotate(path, 3);
        port_path(path, sizeof(path), "shaders.txt");
        fs_rotate(path, 3);
        flags = PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_TRUNC;
        g_log = 1;
    }
    port_path(path, sizeof(path), "log.txt");
    fd = plat_open(path, flags);
    if (fd >= 0) {
        plat_write(fd, text, strlen(text));
        plat_write(fd, "\n", 1);
        plat_close(fd);
    }
    log_export_public();
}

static void log_hold(void) {
    g_log_holding = 1;
}

static void log_release(void) {
    char path[PATH_CAP];
    int fd;
    g_log_holding = 0;
    if (!g_log_kept_len) return;
    if (g_log < 0) {
        g_log_kept_len = 0;
        return;
    }
    port_path(path, sizeof(path), "log.txt");
    fd = plat_open(path, PLAT_O_WRITE | PLAT_O_CREATE | PLAT_O_APPEND);
    if (fd >= 0) {
        plat_write(fd, g_log_kept, g_log_kept_len);
        plat_close(fd);
    }
    g_log_kept_len = 0;
    log_export_public();
}

static void log_pair(const char *fmt, int a, int b) {
    char buf[128];
    snprintf(buf, sizeof(buf), fmt, a, b);
    log_line(buf);
}

static int inside(int x, int y, int bx, int by, int bw, int bh) {
    return bw > 0 && bh > 0 && x >= bx && y >= by && x < bx + bw && y < by + bh;
}

/* The game's test of a widget's rectangle (sub_4FD060, and the navbar's tabs, sub_501C10): bounds included, the right
   and bottom edges too (spec_interface_restante 7). */
static int inside_widget(int x, int y, int bx, int by, int bw, int bh) {
    return bw > 0 && bh > 0 && x >= bx && y >= by && x <= bx + bw && y <= by + bh;
}

static void gizmo_box(const Gizmo *gizmo, int *w, int *h) {
    const Attribute *attr = menu_gizmo_attribute(g_menu, gizmo);
    *w = gizmo->w;
    *h = gizmo->h;
    if (*w <= 0 && attr) {
        *w = attr->w ? attr->w : (attr->frame_count ? attr->frames[0].w : 0);
    }
    if (*h <= 0 && attr) {
        *h = attr->h ? attr->h : (attr->frame_count ? attr->frames[0].h : 0);
    }
}

/* A text or button gizmo shows its Caption1, unless it names a picture or a scene (the picture gizmos' file). No
   button image of UIbttn.mas carries its text (b_accept, b_race, b_exit, b_export, b_sort_ping are blank): the
   captions are always drawn. */
static int wants_caption(const Gizmo *gizmo) {
    size_t len;
    if (!gizmo->caption[0]) {
        return 0;
    }
    len = strlen(gizmo->caption);
    if (len > 4) {
        const char *ext = gizmo->caption + len - 4;
        if (strcasecmp(ext, ".tga") == 0 || strcasecmp(ext, ".bmp") == 0 || strcasecmp(ext, ".bik") == 0 || strcasecmp(ext, ".scn") == 0) {
            return 0;
        }
    }
    return strstr(gizmo->kind, "TEXT") || strstr(gizmo->kind, "BUTTON");
}

/* Not drawn nor pressed: the tooltip line (drawn by the main loop), the demo picture, and the widgets hidden this frame
   (nav_widget_state: network gizmos, the handlers' rules). The Bink widgets are movie.c's (movie_widget_draw). */
static int spinner_gizmo(const char *kind);
static int skip_gizmo(const Gizmo *gizmo) {
    if (str_eq(gizmo->kind, "GENERIC_TOOLTIPGIZMO")
        || strcasecmp(gizmo->kind, "APP_Picture_DemoMode") == 0) {
        return 1;
    }
    /* The showrooms hide while the player file's Display Driver Stats is 1 (sub_4D6980: hidden and inactive, neither
       drawn nor found by a press; spec_interface_restante 2.3). */
    if (spinner_gizmo(gizmo->kind) && settings_value("Display Driver Stats", 0.0f) != 0.0f) return 1;
    return nav_widget_state(gizmo) == WIDGET_HIDDEN;
}

/* A text box (TEXTINPUT_*) that no page handler draws itself: its text lives in textinput.c. */
static int text_box(const Gizmo *gizmo) {
    /* Save As's name box of the replay studio is one too (sub_50CB10). */
    return (strncmp(gizmo->kind, "TEXTINPUT_", 10) == 0 || str_eq(gizmo->kind, "APP_RF_SAVEAS_TEXT")) && !apps_owns(gizmo->kind);
}

/* The OSC's Actions or the navbar branch: the gizmo does something when pressed. */
static int has_actions(const Gizmo *g) {
    return g->action_count > 0 || g->branch;
}

static int caption_align(const Gizmo *gizmo) {
    if (gizmo->align == 'l' || gizmo->align == 'r' || gizmo->align == 'c') return gizmo->align;
    if (strstr(gizmo->kind, "ALIGN_CENTER")) return 'c';
    if (strstr(gizmo->kind, "ALIGN_RIGHT")) return 'r';
    return strstr(gizmo->kind, "BUTTON") ? 'c' : 'l';
}

/* A widget's caption where its class puts it (spec_pages_osc 1.4): a button's (Generic_Button_Normal and the classes
   built on it, sub_4FD4C0) at its attribute's first Offset_Pair, else centred on it, Caption2 playing no part; a text's
   (Generic_Text_Align_Left / Center / Right: justification 1, 2, 3 given by the factory, sub_508B10) with the class's
   justification unless Caption2 starts with C, L or R (sub_4FDED0), in the widget's rectangle grown around a longer
   text. Real game, 21 November 2026 (player, vehicle and garage pages): "Créer", "Supprimer", the tabs INFORMATION,
   PEINTURES, BASE, RÉGLAGES... centred on their buttons. */
static void widget_caption(const Gizmo *gizmo, const Attribute *attr, const char *font, int w, int h, const char *label) {
    if (strstr(gizmo->kind, "BUTTON")) ui_caption_button(attr, font, gizmo->x, gizmo->y, w, h, 0, label);
    else ui_caption_text(attr, font, gizmo->x, gizmo->y, w, h, caption_align(gizmo), 0, label);
}

/* Smart (navbar) buttons: frame 0 idle, 7 rollover, 2 unfold animation, 1 unfolded, 8 fold animation. */
static int g_tick;
static int g_anim_branch;
static int g_anim_open;
static int g_anim_start;
#define NAV_SLIDE_US 250000u /* the navbar's slide: 0.25 s of time (sub_508530), at any frame rate */
static int g_slide_from;
static uint64_t g_slide_start; /* its start, thread_now_us; 0 never */
static int g_nav_child = -1;

static int anim_sub(void) {
    return (g_tick - g_anim_start) * 24 / 60;
}

static void set_branch(int *branch, int next) {
    if (*branch == next) {
        return;
    }
    g_slide_from = *branch;
    g_slide_start = thread_now_us();
    g_nav_child = -1;
    if (next) {
        g_anim_branch = next;
        g_anim_open = 1;
    } else {
        g_anim_branch = *branch;
        g_anim_open = 0;
    }
    g_anim_start = g_tick;
    *branch = next;
}

static int draw_smart(const Gizmo *gizmo, const Attribute *attr, int hover, int selected) {
    int sub = anim_sub();
    if (!gizmo->branch || !attr || attr->frame_count < 9) {
        return 0;
    }
    if (g_anim_branch == gizmo->branch && sub < 8) {
        ui_attr_frame_sub(attr, g_anim_open ? 2 : 8, sub, gizmo->x, gizmo->y);
    } else if (selected) {
        ui_attr_frame(attr, 1, gizmo->x, gizmo->y);
    } else {
        ui_attr_frame(attr, hover ? 7 : 0, gizmo->x, gizmo->y);
    }
    return 1;
}

/* Garage MONITOR buttons go to the monitor whenever a session is loaded, skipping their OSC actions. */
static int monitor_button(const char *kind) {
    return str_eq(kind, "APP_BUTTON_BASICCONTROLNAV") || str_eq(kind, "APP_BUTTON_GARAGE_NAVIGATETOMONITOR");
}

static int spinner_gizmo(const char *kind) {
    return str_eq(kind, "APP_PICTURE_VEHICLEDISPLAY") || str_eq(kind, "APP_PICTURE_MAINPAGEVEHICLEDISPLAY");
}

/* Whether the gizmo's class takes a press. A static picture never does, even with Actions (UI.OSC copies the
   "SETTINGS" tab art with a Do_Page to SELECTCIRCUITPAGE on many pages; spec_menus_seance_options 5.4, M). */
/* A widget the press finds (sub_4FD060, spec_pages_osc 5 T1): every widget of the button family (Generic_Button_Normal
   and the classes built on it, APP_TOGGLE* included) is found by its rectangle whether or not the OSC gives it an action
   (its class's action then runs at the release: the replay studio's play buttons, "Viewing:"); a static picture never
   acts. */
static int button_family(const Gizmo *g) {
    return strstr(g->kind, "BUTTON") != 0 || strncmp(g->kind, "APP_TOGGLE", 10) == 0;
}

/* The APP_PICTURE_* classes built on Generic_Static_Picture (the factories' tables, spec_pages_osc 1.1): every one but
   the showrooms (Generic_3DObjectGizmo), the Bink pictures, the demo's button and the select icons. Like the generic
   static picture, the press never finds them (no hit byte, neutral entry methods). */
static int static_picture(const char *kind) {
    if (strncmp(kind, "APP_PICTURE_", 12) != 0) return 0;
    return !spinner_gizmo(kind) && !strstr(kind, "BINK") && strcasecmp(kind, "APP_PICTURE_DEMOMODE") != 0 && !strstr(kind, "SELECTICONDISPLAY");
}

static int pressable(const Gizmo *g) {
    if (str_eq(g->kind, "GENERIC_STATIC_PICTURE") || static_picture(g->kind)) return 0;
    return has_actions(g) || apps_owns(g->kind) || monitor_button(g->kind) || text_box(g) || button_family(g);
}

/* Monitor camera buttons, the port's only addition to the page: one per camera command of the controller file
   (Driving, Onboard, Swingman, Spectator, Tracking Cameras), in a row along the top of the monitor picture, under
   its video bar, drawn over the OSC page with the art, font and sounds of the "Buttons_Side" set (the picture's
   own "Viewing:" button). A press runs that command: a second press on the same button steps through its group. */
static const char *const k_cam_labels[RACE_CAM_GROUPS] = {"DRIVING", "ONBOARD", "SWINGMAN", "SPECTATOR", "TRACKING"};
static const char *const k_cam_tips[RACE_CAM_GROUPS] = {"Driving Cameras", "Onboard Cameras", "Swingman Camera", "Spectator Cameras",
                                                        "Tracking Cameras"};
static Gizmo g_cam_gizmo[RACE_CAM_GROUPS];
static int g_cam_x = -1, g_cam_y, g_cam_step; /* the row drawn this frame; -1 without a monitor picture */
#define CAM_BAR_H 21                           /* height of the picture's video bar (static_video-bar) */

static const Attribute *cam_attr(void) {
    return g_menu ? menu_attribute(g_menu, "Buttons_Side") : 0;
}

static void cam_buttons_place(const Gizmo *picture, int w) {
    const Attribute *attr = cam_attr();
    int i;
    if (!attr) return;
    g_cam_step = w / RACE_CAM_GROUPS;
    g_cam_x = picture->x;
    g_cam_y = picture->y + CAM_BAR_H;
    for (i = 0; i < RACE_CAM_GROUPS; i++) {
        Gizmo *g = &g_cam_gizmo[i];
        if (!g->kind[0]) {
            str_copy(g->kind, sizeof(g->kind), "RFVITA_MONITOR_CAMERA");
            str_copy(g->attribute, sizeof(g->attribute), "Buttons_Side");
            str_copy(g->caption, sizeof(g->caption), k_cam_labels[i]);
            str_copy(g->tooltip, sizeof(g->tooltip), k_cam_tips[i]);
            memcpy(g->sounds, attr->sounds, sizeof(g->sounds));
        }
        g->x = g_cam_x + i * g_cam_step;
        g->y = g_cam_y;
        g->w = attr->w;
        g->h = attr->h;
    }
}

static int cam_button_at(int x, int y) {
    int i;
    if (g_cam_x < 0 || !race_monitor_visible()) return -1;
    for (i = 0; i < RACE_CAM_GROUPS; i++) {
        const Gizmo *g = &g_cam_gizmo[i];
        if (race_camera_group_ok(i) && inside(x, y, g->x, g->y, g->w, g->h)) return i;
    }
    return -1;
}

static void draw_cam_buttons(int cursor_x, int cursor_y) {
    const Attribute *attr = cam_attr();
    int i, current = race_camera_group();
    if (g_cam_x < 0 || !attr) return;
    for (i = 0; i < RACE_CAM_GROUPS; i++) {
        const Gizmo *g = &g_cam_gizmo[i];
        int ok = race_camera_group_ok(i);
        int hover = ok && inside(cursor_x, cursor_y, g->x, g->y, g->w, g->h);
        int frame = i == current ? 2 : hover ? 1 : 0;
        if (frame >= attr->frame_count) frame = attr->frame_count - 1;
        if (frame >= 0) ui_attr_frame(attr, frame, g->x, g->y);
        ui_text_box(ui_attr_font(attr, hover ? 1 : 0), g->x, g->y, g->w, g->h, 'c', ok ? 0 : RGBA8(120, 120, 120, 255), g->caption);
    }
}

/* A text box: its attribute's frame, then its text in the rectangle of the first two Offset_Pairs (corners), with a
   caret while the keyboard types into it. */
static void draw_text_box(const Gizmo *gizmo, const Attribute *attr, int w, int h) {
    int x0 = 0, y0 = 0, x1 = w, y1 = h;
    char text[TEXTINPUT_LEN + 2];
    if (attr && attr->frame_count) ui_attr_frame(attr, 0, gizmo->x, gizmo->y);
    if (attr && attr->offset_count >= 2) {
        x0 = attr->offsets[0][0];
        y0 = attr->offsets[0][1];
        x1 = attr->offsets[1][0];
        y1 = attr->offsets[1][1];
    }
    snprintf(text, sizeof(text), "%s%s", textinput_text(gizmo->kind),
             textinput_active() && str_eq(textinput_kind(), gizmo->kind) ? "_" : "");
    {
        /* Too wide for the box: its first characters go one by one, the end of the text shows (sub_507A30). */
        const char *t = text, *font = ui_attr_font(attr, 0);
        while (*t && ui_text_width(font, t) > (float)(x1 - x0)) t++;
        ui_clip(gizmo->x + x0, gizmo->y + y0, x1 - x0, y1 - y0);
        ui_text_box(font, gizmo->x + x0, gizmo->y + y0, x1 - x0, y1 - y0, 'l', 0, t);
    }
    ui_unclip();
}

/* A greyed button (WIDGET_DISABLED): the attribute's fifth frame, the darker "...0400" image of UIbttn.mas
   (b_accept, b_side_buttons; empty for b_tab), else its first, and the caption in its fourth font. */
static void draw_disabled(const Gizmo *gizmo, const Attribute *attr, int w, int h) {
    char label[96];
    if (attr && attr->frame_count) ui_attr_frame(attr, attr->frame_count > 4 ? 4 : 0, gizmo->x, gizmo->y);
    str_copy(label, sizeof(label), gizmo->caption);
    str_trim(label);
    if (label[0] && wants_caption(gizmo)) {
        widget_caption(gizmo, attr, ui_attr_font(attr, 3), w, h, label);
    }
}

/* The game's images of a button under the game's mouse (~Touch Gestures off; spec_pc_video 9.8.2, sub_4FD7C0,
   sub_4FD2C0, sub_506D70 as landmarks): the button's state picks its frame of the AttributeSet: 0 at rest, 2 under the
   pointer, 1 chosen (a branch open), 3 chosen under the pointer, and the left button held on it counts as chosen (the
   pressed image: 3, the pointer staying on it while the button is held); a frame the set lacks draws no image. A frame
   with SubAnimFrames plays them, one every AnimDelta seconds from the state's change, once (AnimRule 0, the last kept) or
   looped (1). Its caption takes Font1 at rest, Font2 chosen or under the pointer, Font3 in state 3. The finger (the
   Vita) keeps the port's images: frame 1 under the cursor, 2 chosen. */
static struct {
    int on;               /* the game's mouse this frame */
    const Gizmo *hover;   /* the widget it is over (kept while a button is held) */
    const Gizmo *pressed; /* the button its left button holds */
    float dt;             /* the frame's time: the sub-frames' clock */
    const Gizmo *anim;    /* the button whose frame plays: its state, sub-frame and clock */
    int state, sub;
    float t;
    int x, y;             /* the pointer in the menus' space */
    int drag;             /* the left button drags the showroom */
    int drag_right;       /* the right button is held on the showroom */
} g_img;
static int g_room_right; /* the showroom took the right button's press, until a release (sub_4BFD70, sub_4BFD80) */
/* The floating tooltips' font (tooltip_draw; test word "tooltipfont=NAME"). */
static char g_tip_font[48] = "FTIM14BLKOUTLINED";

static void game_button(const Gizmo *gizmo, const Attribute *attr, int w, int h, int selected) {
    int st = selected || gizmo == g_img.pressed ? 1 : 0;
    if (gizmo == g_img.hover) st += 2;
    if (attr && st < attr->frame_count) {
        const FrameInfo *f = &attr->frames[st];
        int sub = 0;
        if (f->sub_count > 0 && (gizmo == g_img.hover || gizmo == g_img.pressed)) {
            if (g_img.anim != gizmo) {
                g_img.anim = gizmo;
                g_img.sub = 0;
                g_img.t = 0.0f;
                g_img.state = st;
            } else if (g_img.state != st) {
                g_img.state = st;
                g_img.t = 0.0f;
            }
            g_img.t += g_img.dt;
            if (g_img.t > (f->anim_delta > 0.0f ? f->anim_delta : 0.1f)) {
                g_img.t = 0.0f;
                if (f->anim_rule == 1) g_img.sub = (g_img.sub + 1) % f->sub_count;
                else if (g_img.sub < f->sub_count) g_img.sub++;
            }
            sub = g_img.sub;
        } else if (gizmo == g_img.anim) {
            g_img.sub = 0;
            g_img.state = st;
        }
        ui_attr_frame_sub(attr, st, sub, gizmo->x, gizmo->y);
    }
    if (wants_caption(gizmo)) {
        char label[96];
        str_copy(label, sizeof(label), gizmo->caption);
        str_trim(label);
        if (label[0]) widget_caption(gizmo, attr, ui_attr_font(attr, st == 3 ? 2 : st > 0 ? 1 : 0), w, h, label);
    }
}

static void draw_gizmo(const Gizmo *gizmo, int cursor_x, int cursor_y, int selected) {
    const Attribute *attr;
    int w, h;
    int index = 0;
    int hover;
    int state;
    if (skip_gizmo(gizmo)) {
        return;
    }
    state = nav_widget_state(gizmo);
    gizmo_box(gizmo, &w, &h);
    hover = state == WIDGET_SHOWN && inside(cursor_x, cursor_y, gizmo->x, gizmo->y, w, h);
    if (state == WIDGET_DISABLED && strstr(gizmo->kind, "BUTTON")) {
        draw_disabled(gizmo, menu_gizmo_attribute(g_menu, gizmo), w, h);
        return;
    }
    if (text_box(gizmo)) {
        draw_text_box(gizmo, menu_gizmo_attribute(g_menu, gizmo), w, h);
        return;
    }
    if (spinner_gizmo(gizmo->kind)) {
        /* The showroom's rectangle of the OSC in the menus' space: its own proportions, the car never stretched
           (spec_pc_video 3.1). */
        float sx, sy, sw, sh;
        ui_rect_to_screen(gizmo->x, gizmo->y, w, h, &sx, &sy, &sw, &sh);
        /* The game's mouse turns the showroom its way (a left drag, spin_showroom_turn); the finger leaves the port's. */
        if (g_img.on)
            spin_showroom_turn(g_img.drag, g_img.drag_right, settings_value("Miscellaneous", 0.0f) != 0.0f, g_img.x, g_img.y, g_img.dt);
        if (!spin_draw(sx, sy, sw, sh) && spin_status()[0]) {
            glview_text(sx + 8.0f, sy + 12.0f, RGBA8(255, 180, 40, 255), spin_status());
        }
        return;
    }
    if (str_eq(gizmo->kind, "APP_PICTURE_REPLAYDISPLAY") || str_eq(gizmo->kind, "APP_PICTURE_RF_REPLAYDISPLAY_LOWQUALITY") ||
        str_eq(gizmo->kind, "APP_RF_FULLDISPLAY")) {
        if (race_active()) {
            float sx, sy;
            Gizmo whole;
            if (str_eq(gizmo->kind, "APP_RF_FULLDISPLAY")) {
                /* The studio's maximized page: the replay over the whole page, under its bars. */
                whole = *gizmo;
                whole.x = 0;
                whole.y = 0;
                w = 800;
                h = 600;
                gizmo = &whole;
            }
            {
                float sw, sh;
                ui_rect_to_screen(gizmo->x, gizmo->y, w, h, &sx, &sy, &sw, &sh);
                race_draw(sx, sy, sw, sh, 1);
                {
                    /* The camera manager's black bars over the picture (the kiosk's session, spec_petits_systemes 9). */
                    float bar = race_monitor_letterbox() * 0.1f * sh;
                    if (bar > 0) {
                        glview_rect(sx, sy, sw, bar, RGBA8(0, 0, 0, 255));
                        glview_rect(sx, sy + sh - bar, sw, bar, RGBA8(0, 0, 0, 255));
                    }
                }
                drone_draw();
            }
            /* The port's camera buttons on the monitor's window only: not over the picture of REPLAY_FULLSCREEN (its
               caption "MAX", Enter's full screen), where the game shows the picture alone (the user, 30 November 2026) */
            if (!str_eq(gizmo->caption, "MAX")) cam_buttons_place(gizmo, w);
        }
        return;
    }
    /* A Bink widget: its video over its box (movie.h), nothing without its file. */
    if (movie_widget_draw(gizmo, w, h)) {
        return;
    }
    if (apps_owns(gizmo->kind)) {
        apps_draw(gizmo, w, h, hover ? cursor_y : -1);
        return;
    }
    attr = menu_gizmo_attribute(g_menu, gizmo);
    if (draw_smart(gizmo, attr, hover, selected)) {
        return;
    }
    if (g_img.on && strstr(gizmo->kind, "BUTTON") && pressable(gizmo)) {
        game_button(gizmo, attr, w, h, selected);
        return;
    }
    if (attr && attr->frame_count) {
        if (selected && attr->frame_count > 2) index = 2;
        else if (hover && attr->frame_count > 1 && pressable(gizmo)) index = 1;
        ui_attr_frame(attr, index, gizmo->x, gizmo->y);
    }
    if (wants_caption(gizmo)) {
        char label[96];
        str_copy(label, sizeof(label), gizmo->caption);
        str_trim(label);
        if (label[0]) {
            widget_caption(gizmo, attr, ui_attr_font(attr, hover && pressable(gizmo) ? 1 : 0), w, h, label);
        }
    }
}

/* Vertical navbar: top-level tabs stack TabHeight+TabSpaceVertical apart; the open one pushes the tabs
   below it down by its children, which hang under it TabHeight apart. Moves slide linearly over 0.25 s. */
static int navbar_sliding(void) {
    return g_slide_start && thread_now_us() - g_slide_start < NAV_SLIDE_US;
}

static int navbar_rest_y(const Navbar *nb, int top, int open) {
    int y = nb->y;
    int i;
    if (open < 1 || open > 3) {
        open = 0;
    }
    for (i = 1; i <= top; i++) {
        if (open && i == open + 1) {
            y += nb->tab_gap + nb->tab_h * (nb->branch_count[open] + 1);
        } else {
            y += nb->tab_h + nb->tab_gap;
        }
    }
    return y;
}

static int navbar_top_y(const Layer *layer, int top, int branch) {
    const Navbar *nb = &layer->navbar;
    int to = navbar_rest_y(nb, top, branch);
    int from;
    if (!navbar_sliding()) {
        return to;
    }
    from = navbar_rest_y(nb, top, g_slide_from);
    return from + (int)((float)(to - from) * (float)(thread_now_us() - g_slide_start) / (float)NAV_SLIDE_US);
}

/* Each top-level tab is shown by its Friend gizmo, kept at the tab position plus FriendPos. */
static void navbar_place(Layer *layer, int branch) {
    int top, i;
    if (!layer->has_navbar) {
        return;
    }
    for (top = 1; top <= 3; top++) {
        const Navbar *nb = &layer->navbar;
        for (i = 0; i < layer->gizmo_count; i++) {
            Gizmo *g = &layer->gizmos[i];
            if (nb->friend_name[top][0] ? str_eq(g->name, nb->friend_name[top]) : g->branch == top) {
                g->x = nb->x + nb->friend_dx[top];
                g->y = navbar_top_y(layer, top, branch) + nb->friend_dy[top];
                break;
            }
        }
    }
}

static int tab_at(const Layer *layer, int branch, int index, int *x, int *y, int *w, int *h) {
    if (!layer->has_navbar || branch < 1 || branch > 3 || index < 0 || index >= layer->navbar.branch_count[branch]) {
        return 0;
    }
    *x = layer->navbar.x;
    *y = navbar_top_y(layer, branch, branch) + layer->navbar.tab_h * (index + 1);
    *w = layer->navbar.tab_w;
    *h = layer->navbar.tab_h;
    return 1;
}

/* A channel-wise blend of two RGBA8 colours, t from 0 (a) to 1 (b). */
static unsigned color_lerp(unsigned a, unsigned b, float t) {
    unsigned out = 0;
    int k;
    for (k = 0; k < 32; k += 8) {
        float ca = (float)((a >> k) & 255u), cb = (float)((b >> k) & 255u);
        out |= (unsigned)(ca + (cb - ca) * t + 0.5f) << k;
    }
    return out;
}

/* A tab's name (sub_504850): the first font of the navbar's AttributeSet (r_font16 in UI.OSC) at TabFontScale (which
   takes the place of the font's own Scale), in TabFontColorSelected on the page shown and TabFontColorNotSelected
   otherwise; under the pointer the colour pulses from NotSelected to Selected and back over RolloverPulseTime (the
   vertical navbar's mode, +0x128 = 1). Placed as the real game shows it (21 November 2026 capture: " JOUEUR",
   " REGLAGES", " VOITURE" start at the same x, one unit right of the tab's edge, leading space drawn), vertically
   centred on the tab by the game's measured height (the cell less 2). M: the exe's call reads centred at half the
   tab's width (justification 8), which the capture contradicts. */
static void navbar_tab_text(const Navbar *nb, int x, int y, int h, int selected, int hover, const char *label) {
    const char *name = ui_attr_font(g_menu ? menu_attribute(g_menu, nb->attribute) : 0, 0);
    const FontDef *def = g_menu ? menu_font(g_menu, name) : 0;
    const char *file = def ? (def->file[0] ? def->file : def->name) : name;
    float s = nb->tab_font_scale > 0.0f ? nb->tab_font_scale : 1.0f;
    unsigned color = selected ? nb->tab_font_color[1] : nb->tab_font_color[0];
    if (hover) {
        float period = nb->pulse_time > 0.0f ? nb->pulse_time : 0.75f, half = period * 0.5f;
        float t = fmodf((float)((double)thread_now_us() * 1e-6), period);
        color = t < half ? color_lerp(nb->tab_font_color[0], nb->tab_font_color[1], t / half)
                         : color_lerp(nb->tab_font_color[1], nb->tab_font_color[0], (t - half) / half);
    }
    if (!ui_sheet_has(file)) return;
    ui_sheet_text(file, (float)x + 1.0f, (float)y + ((float)h - (ui_sheet_height(file) - 2.0f) * s) * 0.5f, s, s, color, label);
}

static void draw_tabs(const Layer *layer, int branch, int cursor_x, int cursor_y) {
    int i;
    for (i = 0; i < layer->navbar.branch_count[branch]; i++) {
        int x, y, w, h;
        const Tab *tab = &layer->navbar.branches[branch][i];
        int lit;
        char label[64];
        if (!tab_at(layer, branch, i, &x, &y, &w, &h)) {
            continue;
        }
        lit = inside(cursor_x, cursor_y, x, y, w, h);
        ui_surface(layer->navbar.texture, x, y, w, h);
        /* Each tab's name through the dictionary at its draw, as written in the OSC with its leading spaces
           ("  PLAYER" -> " JOUEUR"; sub_504850). */
        str_copy(label, sizeof(label), lang_tr(tab->label));
        navbar_tab_text(&layer->navbar, x, y, h, i == g_nav_child, lit, label);
    }
}

/* The pressable area of a gizmo. GENERIC_BOUNCER is the whole page whatever its Position ("click anywhere", the
   796x595 zones of NO_OPPONENTS, UNSUPPORTED_FEATURE and DEMO_PAGE are placed inconsistently; spec_menus_avant_piste 1.1,
   M). */
static int hit_box(const Gizmo *g, int x, int y, int *w, int *h) {
    if (!pressable(g)) return 0;
    if (str_eq(g->kind, "GENERIC_BOUNCER")) {
        *w = 800;
        *h = 600;
        return inside(x, y, 0, 0, 800, 600);
    }
    gizmo_box(g, w, h);
    return inside_widget(x, y, g->x, g->y, *w, *h);
}

/* Topmost gizmo under the point, as the game finds the widget of a press (sub_512CD0, spec_pc_video 9.8.17): the
   layer's widgets first, the last that holds the point (the game draws the page, then the layer's widgets over it:
   sub_513E70), and only when none of them does, the page's, the last that holds it. skip_index: the next ones under
   it, in that order. */
static const Gizmo *hit_gizmo(const Layer *layer, const Page *page, int x, int y, int *w, int *h, int skip_index) {
    int i;
    int seen = 0;
    for (i = layer->gizmo_count - 1; i >= 0; i--) {
        if (skip_gizmo(&layer->gizmos[i])) continue;
        if (hit_box(&layer->gizmos[i], x, y, w, h) && seen++ >= skip_index) {
            return &layer->gizmos[i];
        }
    }
    if (page) {
        for (i = page->gizmo_count - 1; i >= 0; i--) {
            if (skip_gizmo(&page->gizmos[i])) continue;
            if (hit_box(&page->gizmos[i], x, y, w, h) && seen++ >= skip_index) {
                return &page->gizmos[i];
            }
        }
    }
    return 0;
}

/* The layer's navbar holds the point: its own rectangle (Position, Width_Height), a widget of the layer as any other
   (the base hit test: spec_pc_video 9.8.17, M for the navbar's class). */
static int navbar_at(const Layer *layer, int x, int y) {
    const Navbar *nb = &layer->navbar;
    return layer->has_navbar && nb->w > 0 && nb->h > 0 && inside_widget(x, y, nb->x, nb->y, nb->w, nb->h);
}

/* A widget of the layer that takes a press holds the point (it would take the press before the page's). */
static int layer_gizmo_at(const Layer *layer, int x, int y) {
    int i, w, h;
    for (i = layer->gizmo_count - 1; i >= 0; i--) {
        if (!skip_gizmo(&layer->gizmos[i]) && hit_box(&layer->gizmos[i], x, y, &w, &h)) return 1;
    }
    return 0;
}

/* Topmost actionable gizmo under the cursor that has the given UI.OSC sound. */
static const Gizmo *sounding_gizmo(const Layer *layer, const Page *page, int x, int y, int sound) {
    int depth;
    for (depth = 0; depth < 4; depth++) {
        int w, h;
        const Gizmo *g = hit_gizmo(layer, page, x, y, &w, &h, depth);
        if (!g) break;
        if (g->sounds[sound][0]) return g;
    }
    return 0;
}

static const Gizmo *list_near(const Layer *layer, const Page *page, int x, int y, int *h) {
    int i, w;
    const Gizmo *first = 0;
    int first_h = 0;
    for (i = 0; page && i < page->gizmo_count; i++) {
        const Gizmo *g = &page->gizmos[i];
        if (!apps_is_list(g->kind)) {
            continue;
        }
        gizmo_box(g, &w, h);
        if (inside(x, y, g->x, g->y, w, *h)) {
            return g;
        }
        if (!first) {
            first = g;
            first_h = *h;
        }
    }
    (void)layer;
    *h = first_h;
    return first;
}

/* The widget under the pointer (the manager's widget under the mouse, sub_510A30), 0 without. */
static const Gizmo *hover_widget(const Layer *layer, const Page *page, int x, int y) {
    int w, h, cb = cam_button_at(x, y);
    return cb >= 0 ? &g_cam_gizmo[cb] : hit_gizmo(layer, page, x, y, &w, &h, 0);
}

static const char *hover_tooltip(const Layer *layer, const Page *page, int x, int y) {
    const Gizmo *g = hover_widget(layer, page, x, y);
    return g && g->tooltip[0] ? g->tooltip : "";
}

/* The game's help line (~Help Band 0): each GENERIC_TOOLTIPGIZMO of the layer and of the page (sub_509370; sub_500400,
   sub_500430 as landmarks) takes at each frame the TOOLTIP (line 1) of the widget under the pointer as its text and
   draws it in its rectangle, its AttributeSet's font and Caption2's justification, without a band; nothing when no
   widget is under the pointer (its Caption1 is only the value it starts with, never seen). */
static void draw_help_gizmos(const Layer *layer, const Page *page, const Gizmo *hovered) {
    int pass, i;
    if (!hovered) return;
    for (pass = 0; pass < 2; pass++) {
        const Gizmo *list = pass ? (page ? page->gizmos : 0) : layer->gizmos;
        int n = pass ? (page ? page->gizmo_count : 0) : layer->gizmo_count;
        for (i = 0; i < n; i++) {
            const Gizmo *g = &list[i];
            int w, h;
            if (strcasecmp(g->kind, "GENERIC_TOOLTIPGIZMO") != 0 || nav_widget_state(g) == WIDGET_HIDDEN || !hovered->tooltip[0]) continue;
            gizmo_box(g, &w, &h);
            ui_text_box(ui_attr_font(menu_gizmo_attribute(g_menu, g), 0), g->x, g->y, w, h, caption_align(g), 0, hovered->tooltip);
        }
    }
}

/* The tab under the point (sub_4EBBF0, sub_501C10): the first whose drawn rectangle holds it, bounds included. */
static const Tab *hit_tab(const Layer *layer, int branch, int x, int y) {
    int i;
    for (i = 0; i < layer->navbar.branch_count[branch]; i++) {
        int tx, ty, tw, th;
        if (tab_at(layer, branch, i, &tx, &ty, &tw, &th) && inside_widget(x, y, tx, ty, tw, th)) {
            return &layer->navbar.branches[branch][i];
        }
    }
    return 0;
}

static void show_message(const char *line1, const char *line2) {
    PlatPad pad;
    memset(&pad, 0, sizeof(pad));
    while (1) {
        plat_pad_read(&pad);
        glview_begin();
        glview_text(40, 180, RGBA8(255, 220, 160, 255), line1);
        glview_text(40, 230, RGBA8(255, 255, 255, 255), line2);
        glview_text(40, 300, RGBA8(180, 180, 180, 255), "START to quit");
        /* Every picture through Max Framerate, as the game presents all of them (display.h). */
        display_limit_screen();
        glview_swap();
        if (pad.buttons & PLAT_BTN_START) {
            return;
        }
    }
}

/* The frames of the port during a race load (vitaGL gives memory back some swaps later: port choice ~Load Pauses): the
   game's loading screen presented again as it stands. The game's own pictures are loadbar.c's (spec_affichage_restes
   1: the scene's picture, its frame and its bar, no text). */
static void load_progress(void *ctx, float fraction, const char *what) {
    (void)ctx;
    (void)fraction;
    (void)what;
    loadbar_port_frame();
}

/* A race load with the game's loading screen (loadbar.h), and its line in log.txt. */
static int race_load_screen(const char *gdb, const char *veh, const RaceWeekend *weekend) {
    char line[300];
    int ok;
    loadbar_begin();
    ok = race_load(gdb, veh, weekend, load_progress, 0);
    loadbar_report(line, sizeof(line));
    loadbar_end();
    log_line(line);
    /* The mod archives' members unpacked into the cache during the load (modfs.h). */
    modfs_flush(log_line);
    return ok;
}

/* "Saving Replay" / "Saving Hotlap" (spec_replay 4.1): one frame with the message while replay.c writes the file. */
static void replay_notice(const char *text) {
    glview_begin();
    ui_rect(0, 0, 800, 600, RGBA8(0, 0, 0, 255));
    ui_text_box("r_font_header", 150, 270, 500, 30, 'c', RGBA8(255, 255, 255, 255), text);
    display_limit_screen();
    glview_swap();
    log_line(text);
}

/* The d-pad's Pit Menu Dec / Inc (port addition, spec_hud 6): released within 0.5 s it is the pit menu key; held
   0.5 s it turns the MFD page once (Dec back, Inc forward). The PC game has no long press. */
typedef struct HoldKey {
    float t;  /* seconds held, < 0 when up */
    int fired;
} HoldKey;

static void hold_key(HoldKey *k, float value, float dt, int *tap, int *page_step, int dir) {
    if (value > 0.5f) {
        if (k->t < 0) {
            k->t = 0;
            k->fired = 0;
        }
        k->t += dt;
        if (!k->fired && k->t >= 0.5f) {
            k->fired = 1;
            *page_step = dir;
        }
    } else {
        if (k->t >= 0 && !k->fired) *tap = 1;
        k->t = -1.0f;
    }
}

/* The camera shows the HUD (spec_hud 3): nosecam, TV cockpit and swingman always, the cockpit with "Allow HUD in
   cockpit", the onboard and trackside cameras with "Any Camera HUD". */
static int hud_camera_ok(void) {
    switch (race_camera_kind()) {
    case 0: return settings_value("Allow HUD in cockpit", 1) > 0.5f;
    case 1:
    case 2:
    case 4: return 1;
    default: return settings_value("Any Camera HUD", 1) > 0.5f;
    }
}

/* Emulator test word "hudtest" (autotest.txt): once in the car, the MFD page moves on every 6 s (the long press of
   Pit Menu Inc), on the pit page Down and Inc are pressed and a stop is requested; the page and the pit lines go to the
   log. Without the word nothing changes. */
static int g_hudtest;
static int g_pittest_page; /* "pittest": 1 = show the vehicle status page once */

/* Test word "fxdrive" (autotest.txt): the player's car driven by a script once the race is green, so that the effects
   show without a hand on the pad: 6 s of full throttle with upshifts, 3 s of full braking with a downshift every 0.5 s
   (backfires), then 4 s of full throttle on full lock (a slide: tyre smoke and skids), 2 s braking; again. */
static int g_fxdrive;

static void fxdrive_step(RaceInput *in) {
    static int frame;
    int t, ph;
    if (!g_fxdrive || !race_driving() || !race_green()) return;
    t = frame++;
    ph = t % (15 * 60);
    /* The swingman camera at the start: the car seen from outside (its BACKFIRE, its smoke and skids behind it). */
    if (t == 0) in->swingman_camera = 1;
    in->forced = 1;
    in->steer = 0;
    in->throttle = 0;
    in->brake = 0;
    in->handbrake = 0;
    /* 0-3 s full throttle (second gear at 1.2 s), 3-4 s braking with a downshift at once (high revs: a backfire), 4-8 s
       full throttle on full lock (a slide: tyre smoke and skids), 8-10 s braking, 10-15 s half throttle. */
    if (ph < 180) {
        in->throttle = 1.0f;
        if (ph == 2 && phys_gear() < 1) in->select_gear = 1;
        if (ph == 72 && phys_gear() < 2) in->select_gear = 2;
    } else if (ph < 240) {
        in->brake = 1.0f;
        if (ph == 182 && phys_gear() >= 2) {
            char line[120];
            in->select_gear = phys_gear() - 1;
            snprintf(line, sizeof(line), "fxdrive: downshift at %.0f rpm (limiter %.0f), gear %d", phys_rpm(), phys_rev_limit(), phys_gear());
            log_line(line);
        }
    } else if (ph < 480) {
        in->throttle = 1.0f;
        in->steer = 1.0f;
    } else if (ph < 600) {
        in->brake = 1.0f;
    } else {
        in->throttle = 0.5f;
    }
    if (t % 300 == 0) {
        char line[96];
        snprintf(line, sizeof(line), "fxdrive: frame %d phase %d", t, ph / 60);
        log_line(line);
    }
}

/* Test word "limitdrive=G[,S]" (port tool; PORTING "Commands: the pit speed limiter, available or not (the game's
   rule)"): once the session is green, the player's car driven straight at full throttle with its pit limiter switched
   on (the command pressed once, at the third frame: on a car that has one, ignition on, Autopit 0) and the throttle
   control aid at 3 for the run, through the gears up to gear G (each change past 97 % of the rev limit, or 2 s after
   the one before), and every quarter of a second a line: the session's time, the gear, the revs, the speed (km/h), the
   limiter's switch and the pedal. With S, 3 s after getting in the car is first put standing on grid slot S (from 1): a
   practice starts it in its garage and keeps the lane's NormalPitKPH. The speed the limiter holds, gear by gear,
   against the real game's. */
static int g_limitdrive, g_limitdrive_slot;

/* Test word "putwp=K[,T]" (port tool, the open tracks' proofs, PORTING "Open tracks and rally stages"): at T s of the
   session's clock (2 without), once, the player's car put standing on point K of the AI's path, heading to the point
   after it (race_test_put); "cmd=" with "Toggle AI Control" then has the AI drive it on from there, and "carlog" logs
   where it goes. */
static int g_putwp = -1;
static float g_putwp_t = 2.0f;

static void putwp_step(void) {
    static int done;
    TrackPoint a, b;
    char line[200];
    if (g_putwp < 0 || done || !race_driving() || race_clock() < (double)g_putwp_t) return;
    done = 1;
    if (!track_line(g_putwp, &a) || !track_line(a.next >= 0 ? a.next : g_putwp + 1, &b)) {
        log_line("putwp: no such point of the AI's path");
        return;
    }
    {
        float pos[3] = {a.x, a.y, a.z}, yaw = atan2f(-(b.x - a.x), -(b.z - a.z));
        race_test_put(pos, yaw);
        snprintf(line, sizeof(line), "putwp: t %.2f the player's car put on the path's point %d (%.1f %.2f %.1f), heading %.3f", race_clock(), g_putwp,
                 pos[0], pos[1], pos[2], yaw);
        log_line(line);
    }
}

static void limitdrive_step(RaceInput *in) {
    static int frame, placed;
    static float next_line = -1.0f, shifted = -10.0f;
    int t;
    /* In a race, once green; on a grid slot, as soon as the player drives (a practice has no green to wait for). */
    if (g_limitdrive <= 0 || !race_driving() || (!race_green() && g_limitdrive_slot <= 0)) return;
    if (g_limitdrive_slot > 0 && !placed) {
        if (++frame < 180) return;
        race_test_grid_put(g_limitdrive_slot - 1);
        log_line("limitdrive: the car put on its grid slot");
        placed = 1;
        frame = 0;
        return;
    }
    t = frame++;
    in->forced = 1;
    in->steer = 0;
    in->brake = 0;
    in->handbrake = 0;
    in->throttle = 1.0f;
    if (t == 2) in->speed_limiter = 1;
    if (phys_gear() < 1) {
        in->select_gear = 1;
        shifted = race_clock();
    } else if (phys_gear() < g_limitdrive && ((phys_rpm() > 0.97f * phys_rev_limit() && race_clock() > shifted + 1.0f) || race_clock() > shifted + 2.0f)) {
        in->select_gear = phys_gear() + 1;
        shifted = race_clock();
    }
    if (race_clock() >= next_line) {
        char line[160];
        next_line = race_clock() + 0.25f;
        snprintf(line, sizeof(line), "limitdrive: t %.2f gear %d rpm %.0f speed %.2f km/h limiter %d pedal %.2f", race_clock(), phys_gear(),
                 phys_rpm(), phys_speed() * 3.6f, race_limiter(), phys_throttle_input());
        log_line(line);
    }
}

/* Test word "gearlog" (autotest.txt; PORTING "Commands of a frame without a step"): in the car, every press of
   Shift Up and Shift Down as the frame read it (its value past 0.5, counted at its first frame) and every change of the
   player's gear at the start of a frame (the state the frame before left), with the real time since getting in and the
   steps of the frame before; the counts at each line. A press and the gear it passed can be compared over a run. Each AI
   car's gear changes too, as its dashboard reads them ("gear: ai N t ... gear a -> b"). */
static int g_gearlog, g_gearlog_steps;
/* Test word "mirroradj": the keyboard's left Shift held for the seat commands (the mirror's adjustment; the Vita has no
   keyboard, spec_commandes 20.5). */
static int g_mirroradj;

static void gearlog_frame(const ControlState *cs, int steps_before) {
    static int was_up, was_down, gear = -100, n_up, n_down, n_changes;
    static uint64_t t0;
    int up = cs->value[CTL_SHIFT_UP] > 0.5f, down = cs->value[CTL_SHIFT_DOWN] > 0.5f, g = phys_gear();
    char line[200];
    float t;
    if (!g_gearlog) return;
    if (!t0) t0 = thread_now_us();
    t = (float)(thread_now_us() - t0) * 1e-6f;
    if (gear != -100 && g != gear) {
        n_changes++;
        snprintf(line, sizeof(line), "gear: t %.3f gear %d -> %d (steps of the frame before %d); presses up %d down %d, changes %d", t, gear, g,
                 steps_before, n_up, n_down, n_changes);
        log_line(line);
    }
    gear = g;
    if (up && !was_up) n_up++;
    if (down && !was_down) n_down++;
    if ((up && !was_up) || (down && !was_down)) {
        snprintf(line, sizeof(line), "gear: t %.3f press %s; presses up %d down %d, changes %d", t, up && !was_up ? "Shift Up" : "Shift Down", n_up,
                 n_down, n_changes);
        log_line(line);
    }
    was_up = up;
    was_down = down;
    {
        static int ai_gear[GAME_SLOTS], ai_known[GAME_SLOTS];
        int i;
        for (i = 0; i < ai_count() && i < GAME_SLOTS; i++) {
            AiDash d;
            if (!ai_present(i) || !ai_dash(i, &d)) continue;
            if (ai_known[i] && d.gear != ai_gear[i]) {
                snprintf(line, sizeof(line), "gear: ai %d t %.3f gear %d -> %d at %.1f km/h, %.0f rpm", i, t, ai_gear[i], d.gear, d.speed * 3.6f, d.rpm);
                log_line(line);
            }
            ai_gear[i] = d.gear;
            ai_known[i] = 1;
        }
    }
}

/* Test word "walldrive" (autotest.txt; PORTING "Generated feelers"): once the race is green, the player's car goes
   straight ahead at full throttle, a gear up every 2.5 s from the first (auto clutch; on the frame count alone, so that
   "serial" and "parallel" get the same commands), until it meets whatever lies ahead; its speed and place go to the
   log every half second. */
static int g_walldrive;
/* Test word "wallthrottle=F" (with walldrive, the soft pieces' tests): the throttle held at F instead of 1 (a car that
   spins its wheels away at full throttle, as the F1 2000 in first gear). */
static float g_wallthrottle = 1.0f;
/* Test word "soundrec=S": seconds of the sound's output to record from the first frame in the car (0 none, or started). */
static float g_soundrec_s;

/* Test word "rec=NAME,T0,T1" (port tool, the trailer's pictures): the 3D view of every frame whose session clock is in
   [T0, T1] s, read before the HUD is drawn, written as raw RGBA8 rows (the bottom row first) to <port dir>/rec in pieces
   of "recchunk=N" frames (300 by default): NAME_0001.rgba.part, renamed NAME_0001.rgba once full, so that another
   program can compress each piece and take it away while the run goes on. "recstep=N": one frame in N kept (previews).
   "recquit": the program ends once T1 is passed. With "steps=1" every frame is one 1/60 s step of the game, so the
   pieces play at 60 frames a second whatever the machine's own frame rate. */
static char g_rec_name[64];
static float g_rec_t0, g_rec_t1;
static FILE *g_rec_f;
static uint8_t *g_rec_px;
static int g_rec_w, g_rec_h, g_rec_done, g_rec_quit, g_rec_chunk = 300, g_rec_step = 1;
static unsigned g_rec_frames, g_rec_seen, g_rec_piece;
/* "skyfrom=T" with "skytest=" (the trailer's storm): skytest's lightning held back until the session's clock T. */
static float g_sky_from, g_sky_args[4];
/* "testpriv" with "testday" (the trailer's empty track at dawn): the private Test Day. */
static int g_testpriv;

/* The open piece closed and renamed to its final name. */
static void rec_close_piece(void) {
    char a[PATH_CAP], b[PATH_CAP];
    if (!g_rec_f) return;
    fclose(g_rec_f);
    g_rec_f = 0;
    snprintf(b, sizeof(b), "%s/rec/%s_%04u.rgba", plat_port_dir(), g_rec_name, g_rec_piece);
    snprintf(a, sizeof(a), "%s.part", b);
    remove(b);
    rename(a, b);
}

static void rec_frame(void) {
    char path[PATH_CAP], line[PATH_CAP + 96];
    int w = (int)SCREEN_W, h = (int)SCREEN_H;
    float t;
    if (g_sky_from > 0 && race_clock() >= g_sky_from) {
        sky_test(g_sky_args[0], g_sky_args[1], g_sky_args[2], g_sky_args[3]);
        g_sky_from = 0;
        log_line("skyfrom: the lightning of skytest begins");
    }
    if (!g_rec_name[0] || g_rec_done) return;
    t = race_clock();
    if (t <= 0 || t < g_rec_t0) return;
    if (t > g_rec_t1 || (g_rec_w && (w != g_rec_w || h != g_rec_h))) {
        rec_close_piece();
        free(g_rec_px);
        g_rec_px = 0;
        g_rec_done = 1;
        snprintf(line, sizeof(line), "rec: %s ended at %.3f s, %u frames of %dx%d in %u pieces", g_rec_name, (double)t, g_rec_frames, g_rec_w, g_rec_h,
                 g_rec_piece);
        log_line(line);
        if (g_rec_quit) plat_exit();
        return;
    }
    if (g_rec_seen++ % (unsigned)g_rec_step != 0) return;
    if (!g_rec_px) {
        if (w <= 0 || h <= 0) return;
        snprintf(path, sizeof(path), "%s/rec", plat_port_dir());
        plat_mkdir(path);
        g_rec_px = malloc((size_t)w * (size_t)h * 4);
        if (!g_rec_px) {
            g_rec_done = 1;
            log_line("rec: the recording could not start");
            return;
        }
        g_rec_w = w;
        g_rec_h = h;
        snprintf(line, sizeof(line), "rec: %s started at %.3f s, %dx%d, one frame in %d, pieces of %d frames", g_rec_name, (double)t, w, h, g_rec_step,
                 g_rec_chunk);
        log_line(line);
    }
    if (!g_rec_f) {
        g_rec_piece++;
        snprintf(path, sizeof(path), "%s/rec/%s_%04u.rgba.part", plat_port_dir(), g_rec_name, g_rec_piece);
        g_rec_f = fopen(path, "wb");
        if (!g_rec_f) {
            g_rec_done = 1;
            log_line("rec: a piece could not be opened");
            return;
        }
    }
    gfx_finish();
    if (gfx_read_pixels(0, 0, w, h, g_rec_px)) {
        fwrite(g_rec_px, 4, (size_t)w * (size_t)h, g_rec_f);
        g_rec_frames++;
        if (g_rec_frames % (unsigned)g_rec_chunk == 0) rec_close_piece();
    }
}

/* Test word "conehit" (with walldrive; PORTING "Detached parts and objects (the game's rule)"): 4 s after the green,
   the track's first cone is set down 25 m ahead of the player's car on its way; then its state and the player's hits go
   to the log every quarter of a second for 8 s. */
static int g_conehit;

static void conehit_step(int t) {
    static int id = -1;
    char line[200];
    if (!g_conehit) return;
    if (t == 240) {
        float pos[3], rot[9], vel[3];
        phys_body(pos, rot, vel);
        id = objects_test_drop(OBJ_CONE, pos[0] - rot[6] * 25.0f, pos[2] - rot[8] * 25.0f);
        snprintf(line, sizeof(line), "conehit: object %d set down 25 m ahead at %.1f km/h", id, 3.6f * sqrtf(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]));
        log_line(line);
    }
    if (id >= 0 && t > 240 && t <= 720 && t % 15 == 0) {
        float p[3], up[3], v, j = 0, age, pt[3];
        int awake;
        if (!objects_test_state(id, p, up, &v, &awake)) return;
        phys_last_impact(&age, &j, pt);
        snprintf(line, sizeof(line), "conehit: t %.2f s object (%.2f %.2f %.2f) up (%.2f %.2f %.2f) %.2f m/s awake %d; player last impact %.0f N s %.2f s ago",
                 t / 60.0f, p[0], p[1], p[2], up[0], up[1], up[2], v, awake, j, age);
        log_line(line);
    }
}

/* Test word "partlog" (with walldrive; PORTING "Detached parts and objects (the game's rule)"): the pieces knocked off
   the cars, as the drawing has their objects, every quarter of a second: car key, type, place, origin, up axis, own
   shadow. */
static int g_partlog;

static void partlog_step(int t) {
    char line[220];
    float pos[3], rot[9];
    int id, n, car, type, index, shadow;
    if (!g_partlog || t % 15 != 0) return;
    n = objects_drawn_count();
    for (id = 0; id < n; id++) {
        if (!objects_drawn_piece(id, &car, &type, &index, &shadow, pos, rot)) continue;
        snprintf(line, sizeof(line), "partlog: t %.2f s object %d car %d type %d index %d at (%.2f %.2f %.2f) up (%.2f %.2f %.2f) shadow %d",
                 t / 60.0f, id, car, type, index, pos[0], pos[1], pos[2], rot[3], rot[4], rot[5], shadow);
        log_line(line);
    }
    /* Every awake object (the track's too), with its speed: a flight or a state that is not a number shows here. */
    n = objects_count();
    for (id = 0; id < n; id++) {
        float p[3], up[3], v;
        int awake;
        if (!objects_test_state(id, p, up, &v, &awake) || !awake) continue;
        snprintf(line, sizeof(line), "partlog: t %.2f s awake %d type %d at (%.2f %.2f %.2f) up (%.2f %.2f %.2f) %.2f m/s", t / 60.0f, id,
                 objects_type(id), p[0], p[1], p[2], up[0], up[1], up[2], v);
        log_line(line);
    }
}

/* Test word "hublog" (~Hub Damage, port.h): the player's car and AI car 0, as drawn, every quarter of a second of the
   driving frames after the green (race_test_hub_line), and our car's in a replay (replaytest). */
static int g_hublog;
/* Test word "camfix=N" (port tool): once the race is green, the player's own camera N (0 cockpit, 1 TV cockpit, 2 nose,
   3 swingman, 4 trackside), held: the pictures of a run at one view. */
static int g_camfix = -1;
/* "camfixnow" (port tool, the trailer's pictures): camfix's camera set as soon as the player is in the car, on the grid
   too (an outside camera draws every car whole, the followed one included). */
static int g_camfix_now;

static void camfix_step(void) {
    static const char *const k_name[3] = {"Cockpit", "TV Cockpit", "Nose"};
    static int done;
    int k;
    if (g_camfix < 0 || done || !race_active() || (!race_green() && !g_camfix_now) || !race_driving()) return;
    done = 1;
    if (g_camfix == 3) race_camera_press(RACE_CAMS_SWINGMAN);
    else if (g_camfix == 4) race_camera_press(RACE_CAMS_TRACKING);
    else
        for (k = 0; k < 4 && strcmp(race_camera_name(), k_name[g_camfix]) != 0; k++) race_camera_press(RACE_CAMS_DRIVING);
}

/* Test word "camseq=T:V,T:V,..." (port tool, the measures of perf/sun-shadows: the same views at the same moments of
   every run): at the session's clock T (s) the camera V (camfix's numbers), once each: the player's in the car, the
   monitor's at the monitor (with "tomonitor=T": a tester's case, the car in its garage). */
#define CAMSEQ_MAX 16
static struct {
    int n, done;
    float t[CAMSEQ_MAX];
    int v[CAMSEQ_MAX];
} g_camseq;

static void camseq_step(void) {
    static const char *const k_name[3] = {"Cockpit", "TV Cockpit", "Nose"};
    char line[96];
    int k, v;
    if (g_camseq.done >= g_camseq.n || !race_active() || race_clock() < (double)g_camseq.t[g_camseq.done]) return;
    v = g_camseq.v[g_camseq.done++];
    if (v == 3) race_camera_press(RACE_CAMS_SWINGMAN);
    else if (v == 4) race_camera_press(RACE_CAMS_TRACKING);
    else if (v >= 0 && v < 3)
        for (k = 0; k < 4 && strcmp(race_camera_name(), k_name[v]) != 0; k++) race_camera_press(RACE_CAMS_DRIVING);
    snprintf(line, sizeof(line), "camseq: view %s at %.2f s", race_camera_name(), race_clock());
    log_line(line);
}

/* Test word "hubwatch" (port tool; ~Hub Damage): every 2 s of the session's clock, each AI car whose hub is moved
   (race_test_hub_watch), at the monitor, in the car and on a dedicated server alike; with it the queue behind that car
   (the AI cars running within 150 m behind it on the lap) and the AI cars that passed it since its hub moved (each
   crossing of its place from behind to ahead within half a lap). */
static int g_hubwatch;

static void hubwatch_step(void) {
    static double next;
    static float *gap;
    static int *passed, cap;
    char line[1300];
    float L = track_lap_length(), at[GAME_SLOTS];
    int i, j, n = ai_count();
    if (!g_hubwatch || !race_active()) return;
    if (race_clock() < next - 10.0) next = 0;
    if (race_clock() < next) return;
    next = race_clock() + 2.0;
    if (n > cap) {
        free(gap);
        free(passed);
        gap = xmalloc((size_t)n * (size_t)n * sizeof(*gap));
        passed = xmalloc((size_t)n * sizeof(*passed));
        memset(gap, 0, (size_t)n * (size_t)n * sizeof(*gap));
        memset(passed, 0, (size_t)n * sizeof(*passed));
        cap = n;
    }
    for (i = 0; i < n && i < GAME_SLOTS; i++) {
        int laps = 0;
        float d = 0;
        ai_timing(i, &laps, 0, &d, 0);
        at[i] = (float)laps * L + d;
    }
    for (i = 0; i < n && i < GAME_SLOTS; i++) {
        int behind = 0;
        size_t k;
        if (!race_test_hub_watch(i, line, sizeof(line) - 60)) continue;
        for (j = 0; j < n && j < GAME_SLOTS; j++) {
            float g = at[j] - at[i], was = gap[(size_t)i * (size_t)n + (size_t)j];
            if (j == i) continue;
            if (g < 0 && g > -150.0f) behind++;
            if (was < 0 && was > -0.5f * L && g > 0 && g < 0.5f * L) passed[i]++;
            gap[(size_t)i * (size_t)n + (size_t)j] = g;
        }
        k = strlen(line);
        snprintf(line + k, sizeof(line) - k, " | queue %d within 150 m behind, passed by %d", behind, passed[i]);
        log_line(line);
    }
}

static void hublog_step(void) {
    static int t;
    char line[700];
    camfix_step();
    camseq_step();
    hubwatch_step();
    if (!g_hublog || !race_active() || !race_green() || !race_driving() || t++ % 15 != 0) return;
    if (race_test_hub_line(0, line, sizeof(line))) log_line(line);
    if (race_test_hub_line(1, line, sizeof(line))) log_line(line);
}

static void walldrive_step(RaceInput *in) {
    static int frame;
    int t;
    if (!g_walldrive || !race_driving() || !race_green()) return;
    t = frame++;
    conehit_step(t);
    partlog_step(t);
    in->forced = 1;
    in->steer = 0;
    in->throttle = g_wallthrottle;
    in->brake = 0;
    in->handbrake = 0;
    if (t % 150 == 2 && t / 150 < 6) in->select_gear = 1 + t / 150;
    if (t % 30 == 0) {
        char line[160];
        float pos[3], rot[9], vel[3];
        phys_body(pos, rot, vel);
        snprintf(line, sizeof(line), "walldrive: t %.1f s gear %d %.1f km/h at (%.2f %.2f %.2f) heading (%.2f %.2f)", t / 60.0f, phys_gear(),
                 3.6f * sqrtf(vel[0] * vel[0] + vel[1] * vel[1] + vel[2] * vel[2]), pos[0], pos[1], pos[2], -rot[6], -rot[8]);
        log_line(line);
    }
}

/* Test word "geardrive" (port tool; manual "More than seven forward gears (an extension of the engine)"): once the race
   is green, the player's car goes straight ahead at full throttle from first gear (the auto clutch and the throttle
   control aid at 3, as limitdrive) and shifts up as a player at the paddle does (the sequential request, as Shift Up)
   each time its revs pass 95 % of its rev limit, at most every 0.3 s, up to its last forward gear; every quarter of a
   second a line: the session's time, the gear engaged, the gears, the revs, the speed. */
static int g_geardrive;
/* "mppilot=V[,S]" (port tool, race.c race_test_pilot): the player's car driven along the line at V km/h at most (from
   grid slot S outside a race). */
static float g_mppilot;
static int g_mppilot_slot;
/* "veh=FILE.veh" for a client of "mpjoin": its car in the server's series (CLIENT TEAM SELECT's choice). */
static char g_mpjoin_veh[64];

static void geardrive_step(RaceInput *in) {
    static int frame, last = -1000;
    int t;
    if (!g_geardrive || !race_driving() || !race_green()) return;
    t = frame++;
    if (t == 0) {
        /* The car's gearbox ratios, gear by gear. */
        char line[600];
        size_t n;
        int g;
        snprintf(line, sizeof(line), "geardrive: %d forward gears, ratios", phys_gear_count());
        for (g = 1; g <= phys_gear_count(); g++) {
            n = strlen(line);
            snprintf(line + n, sizeof(line) - n, " %.3f", phys_gear_ratio(g));
        }
        log_line(line);
    }
    in->forced = 1;
    in->steer = 0;
    in->throttle = 1.0f;
    in->brake = 0;
    in->handbrake = 0;
    if (phys_gear() < 1) {
        if (t - last > 18) {
            in->select_gear = 1;
            last = t;
        }
    } else if (phys_gear() < phys_gear_count() && phys_rpm() > 0.95f * phys_rev_limit() && t - last > 18) {
        in->shift = 1;
        last = t;
    }
    if (t % 15 == 0) {
        char line[160];
        snprintf(line, sizeof(line), "geardrive: t %.2f gear %d of %d rpm %.0f speed %.1f km/h", race_clock(), phys_gear_shown(), phys_gear_count(),
                 phys_rpm(), phys_speed() * 3.6f);
        log_line(line);
    }
}

/* Test word "ffbdrive=NAME" (port tool; PORTING "Force feedback: the port's model"): once the race is green, the
   player's car driven by a script for the force feedback's curves (with "ffblog"), on the frame count alone:
   "park": 8 s at rest, the brakes held, the wheel swept from lock to lock every 4 s; then 12 s rolling in first at a
   fifth of the throttle, swept likewise; then full throttle, the wheel let go. "corner": up to 60 km/h on a straight
   (the speed held), then the steering from 0 to 0.8 in 6 s, held 2 s, let go over 0.5 s. A line every half second. */
static int g_ffbdrive; /* 1 park, 2 corner */

static void ffbdrive_step(RaceInput *in) {
    static int frame;
    int t;
    float v;
    if (!g_ffbdrive || !race_driving() || !race_green()) return;
    t = frame++;
    v = phys_speed();
    in->forced = 1;
    in->steer = 0;
    in->throttle = 0;
    in->brake = 0;
    in->handbrake = 0;
    if (t == 2) in->select_gear = 1;
    if (g_ffbdrive == 1) {
        if (t < 8 * 60) {
            in->brake = 1.0f;
            in->steer = sinf(6.2831853f * (float)t / 240.0f);
        } else if (t < 20 * 60) {
            in->throttle = 0.2f;
            in->steer = sinf(6.2831853f * (float)(t - 8 * 60) / 240.0f);
        } else {
            in->throttle = 1.0f;
        }
    } else {
        /* the speed held by the pedals (a frame's proportional step), the steering from the frame count */
        float e = 60.0f / 3.6f - v;
        in->throttle = e > 0 ? (e > 3.0f ? 1.0f : 0.3f + 0.23f * e) : 0.0f;
        in->brake = e < -1.0f ? 0.3f : 0.0f;
        if (t > 2 && t < 600 && t % 150 == 2) in->select_gear = 1 + t / 150;
        if (t >= 600 && t < 600 + 360) in->steer = 0.8f * (float)(t - 600) / 360.0f;
        else if (t >= 960 && t < 1080) in->steer = 0.8f;
        else if (t >= 1080 && t < 1110) in->steer = 0.8f * (1.0f - (float)(t - 1080) / 30.0f);
    }
    if (t % 30 == 0) {
        char line[160];
        snprintf(line, sizeof(line), "ffbdrive: t %.1f s gear %d %.1f km/h steer %.3f throttle %.2f brake %.2f", t / 60.0f, phys_gear(), 3.6f * v, in->steer,
                 in->throttle, in->brake);
        log_line(line);
    }
}

/* Test word "pitdrive=B,S,G" (port tool): 3 s after the green the stop is asked and the player's car is put in the pit
   lane B metres before its stall's mark and S metres to the stall's right (race_test_pit_place), standing in first
   gear; then it is driven in like a driver: steered onto the stall's axis, at most 7 m/s, slowing (1.5 m/s2) to stop
   its point R G metres along the stall's axis from the mark (G < 0: short of it, G > 0: past it), held on the brake once
   stopped. Every quarter of a second within 40 m: what the service's start reads (pit_update), and when the stop's state
   changes. With "pitstopgo" (port tool, the animated crew's stop/go: "A stop that ends early"), a stop/go penalty of
   10 s is given with the request (race_test_pit_request), so that the stop serves it alone. */
static float g_pitdrive_back = -1.0f, g_pitdrive_side, g_pitdrive_goal;
static int g_pitdrive_stopgo;
/* Test word "mppitswap=T" (port tool, the multiplayer's swap at a stop): at the session's clock T, the player driving,
   the pit menu's DRIVER line on the car's second driver (a co-driver riding it), then the stop as "pitdrive=30,0,0" drives
   it, in any session (the script of the pitdrive word, the test pilot "mppilot" stopped meanwhile). */
static float g_mppitswap_t = -1.0f;
static int g_mppitswap_on;
/* Test word "fuelat=T,L" (port tool): at the session's clock T, the player driving, the tank set to L litres (a stop for
   fuel soon after, the AI driving the car too: the minimum stop's tests, crew.h); once a session (a restarted race
   sets it again: its clock goes back). */
static float g_fuelat_t = -1.0f, g_fuelat_l, g_fuelat_seen;
static int g_fuelat_done;

static void fuelat_step(void) {
    char line[96];
    if (g_fuelat_t < 0) return;
    if (race_clock() < g_fuelat_seen) g_fuelat_done = 0;
    g_fuelat_seen = race_clock();
    if (g_fuelat_done || !race_driving() || race_clock() < g_fuelat_t) return;
    phys_set_fuel(g_fuelat_l);
    snprintf(line, sizeof(line), "fuelat: t %.2f the tank set to %.1f L", race_clock(), g_fuelat_l);
    log_line(line);
    g_fuelat_done = 1;
}

static void pitdrive_step(RaceInput *in) {
    static int frame, placed, last_state = -1;
    RacePitProbe p;
    float d, vt, steer;
    char line[400];
    if (g_mppitswap_t >= 0 && !g_mppitswap_on && race_driving() && race_clock() >= g_mppitswap_t) {
        g_mppitswap_on = 1;
        g_pitdrive_back = 30.0f, g_pitdrive_side = 0, g_pitdrive_goal = 0;
        race_test_pit_driver(1);
        frame = 179;
        log_line("mppitswap: the DRIVER line on the second driver, the stop asked");
    }
    if (g_pitdrive_back < 0 || !race_driving() || (!race_green() && !g_mppitswap_on)) return;
    frame++;
    if (frame < 180) return;
    if (!placed) {
        placed = 1;
        if (g_pitdrive_stopgo) race_test_pit_request(1);
        race_test_pit_place(g_pitdrive_back, g_pitdrive_side);
        log_line(g_pitdrive_stopgo ? "pitdrive: a stop/go given, the stop asked, the car put in the lane before its stall"
                                   : "pitdrive: the stop asked, the car put in the lane before its stall");
    }
    if (!race_test_pit_probe(&p)) return;
    /* the distance left to the point where R is to stop */
    d = g_pitdrive_goal - p.along;
    in->forced = 1;
    in->handbrake = 0;
    if (frame < 240) in->select_gear = 1;
    /* onto the stall's axis: the side error and the heading (the nose to the right: turn > 0) */
    steer = 0.35f * p.side + 1.8f * p.turn;
    in->steer = steer < -1.0f ? -1.0f : steer > 1.0f ? 1.0f : steer;
    vt = d > 0.15f ? sqrtf(2.0f * 1.5f * d) : 0.0f;
    if (vt > 7.0f) vt = 7.0f;
    if (vt <= 0.0f) {
        in->throttle = 0;
        in->brake = 1.0f;
    } else if (p.speed < vt) {
        in->throttle = 0.25f * (vt - p.speed) > 0.5f ? 0.5f : 0.25f * (vt - p.speed);
        in->brake = 0;
    } else {
        in->throttle = 0;
        in->brake = 0.4f * (p.speed - vt) > 1.0f ? 1.0f : 0.4f * (p.speed - vt);
    }
    if ((d < 40.0f && frame % 15 == 0) || p.state != last_state) {
        snprintf(line, sizeof(line), "pitdrive: t %.2f state %d arrived %d in_pits %d: R %.2f m to go, %.2f across (side %+.2f), dist3 %.2f, dot %.3f, "
                 "%.2f m/s, front_z %.2f, outline %.2f, R along %.2f | steer %.2f throttle %.2f brake %.2f",
                 race_clock(), p.state, p.arrived, p.in_pits, d, p.across, p.side, p.dist3, p.dot, p.speed, p.front_z, p.outline_len, p.along,
                 in->steer, in->throttle, in->brake);
        log_line(line);
        last_state = p.state;
    }
}

/* Test word "lanefollow=B,G[,E]" (port tool; manual "AI: the human player in the pit lane"): the user's case, the human
   player slowing down in the lane to turn into his stall with an AI car behind him. 3 s after the green his car is put
   standing at its garage's spot (out of the way); when an AI car going to a stall past his comes G metres behind the
   lane point B metres before his stall's lane point (along the pit branch, or along the lap while it is on the track;
   no other car driving on the lane from it to 40 m past the point: ai_test_lane_trigger), his car is put standing on
   the lane's line there, its stop asked and its engine running (E = 1: a point of the pit branch before the XPITIN
   line, the car out of the pits until it crosses it), and driven like a driver: along the lane's line at the lane's
   limit less 0.5 m/s (throttle with an integral, 0.6 at most under 8 m/s, gears by the revs), then braking hard (target speed sqrt(3^2 + 2 x 9 x d), d the lane
   distance left to three times the stall's offset from the lane's line, 8 m at least, before his stall's lane point)
   down to 3 m/s, then onto his stall (steered at its mark, the heading against the stall's axis; 3 m/s at most, 1.5
   m/s2 down to its mark), held on the brake there. The AI cars behind him on the lane log every
   tick ("lanefollow:" lines, ai.c lf_journal), the script every 1/6 s ("lanefollow: human ..."). */
static float g_lf_back = -1.0f, g_lf_gap, g_lf_entry;

static void lanefollow_step(RaceInput *in) {
    static int frame, phase, t_place, last_shift;
    static float thr_i;
    float pos[3], rot[9], vel[3], v, vlim, vt, d, hx, hz, ax, az, cross, dot, steer;
    AiLaneProbe lp;
    char line[320];
    if (g_lf_back < 0 || !race_driving() || !race_green()) return;
    frame++;
    if (frame < 180) return;
    in->forced = 1;
    in->handbrake = 0;
    in->steer = 0;
    in->throttle = 0;
    in->brake = 1.0f;
    if (phase == 0) {
        race_test_lane_put(0, 0, 0);
        log_line("lanefollow: the player's car parked at its garage's spot");
        phase = 1;
        return;
    }
    if (phase == 1) {
        float at[3], yaw;
        int who;
        if (!ai_test_lane_trigger(g_lf_back, g_lf_gap, at, &yaw, &who)) return;
        race_test_lane_put(at, yaw, g_lf_entry > 0 ? 2 : 1);
        ai_test_lane_watch(1);
        snprintf(line, sizeof(line), "lanefollow: t %.2f the player's car put on the lane %.0f m before its stall, ai%d %.0f m behind", race_clock(),
                 g_lf_back, who, g_lf_gap);
        log_line(line);
        phase = 2;
        t_place = frame;
        return;
    }
    phys_body(pos, rot, vel);
    v = sqrtf(vel[0] * vel[0] + vel[2] * vel[2]);
    if (frame - t_place < 30) in->select_gear = 1;
    if (phase == 2) {
        if (!ai_test_lane_probe(pos, 6.0f + 0.5f * v, &lp) || lp.wp < 0) return;
        vlim = race_pit_vp() - 0.5f;
        /* The turn in starts 3 x the stall's offset from the lane's line before its lane point (8 m at least). */
        d = lp.to_stall - (3.0f * fabsf(lp.stall_lat) > 8.0f ? 3.0f * fabsf(lp.stall_lat) : 8.0f);
        vt = sqrtf(9.0f + 18.0f * (d > 0 ? d : 0));
        if (vt > vlim) vt = vlim;
        hx = -rot[6];
        hz = -rot[8];
        ax = lp.aim[0] - pos[0];
        az = lp.aim[2] - pos[2];
        /* the aim's side along (-hz, hx), the side pitdrive's law steers away from (steer > 0 the other way) */
        cross = hx * az - hz * ax;
        dot = hx * ax + hz * az;
        steer = 1.2f * atan2f(-cross, dot);
        in->steer = steer < -1.0f ? -1.0f : steer > 1.0f ? 1.0f : steer;
        in->brake = 0;
        /* Throttle: proportional with an integral (the speed held at the target, as a limiter would). */
        if (v < vt) {
            thr_i += 0.5f * (vt - v) / 60.0f;
            if (thr_i > 0.6f) thr_i = 0.6f;
            in->throttle = 0.3f * (vt - v) + thr_i;
            if (in->throttle > 1.0f) in->throttle = 1.0f;
        } else if (v - vt < 0.7f) {
            thr_i -= 0.5f * (v - vt) / 60.0f;
            if (thr_i < 0) thr_i = 0;
            in->throttle = thr_i - 0.3f * (v - vt) > 0 ? thr_i - 0.3f * (v - vt) : 0;
        } else {
            in->brake = 1.5f * (v - vt) > 1.0f ? 1.0f : 1.5f * (v - vt);
        }
        /* No wheelspin off the line (the throttle 0.6 under 8 m/s). */
        if (v < 8.0f && in->throttle > 0.6f) in->throttle = 0.6f;
        if (frame - last_shift > 30 && phys_gear() >= 1) {
            if (phys_rpm() > 0.9f * phys_rev_limit() && phys_gear() < phys_gear_count() && in->brake == 0 && v > 4.0f * (float)phys_gear()) {
                in->shift = 1;
                last_shift = frame;
            } else if (phys_rpm() < 0.45f * phys_rev_limit() && phys_gear() > 1) {
                in->shift = -1;
                last_shift = frame;
            }
        }
        if (d <= 0) phase = 3;
        if (frame % 10 == 0) {
            snprintf(line, sizeof(line), "lanefollow: human t %.3f phase 2 to_stall %.2f v %.2f vt %.2f thr %.2f brk %.2f gear %d steer %.2f stall_lat %.2f", race_clock(),
                     lp.to_stall, v, vt, in->throttle, in->brake, phys_gear(), in->steer, lp.stall_lat);
            log_line(line);
        }
        return;
    }
    {
        RacePitProbe p;
        if (!race_test_pit_probe(&p)) return;
        d = -p.along;
        /* Toward the mark (its side over the distance left), the heading against the stall's axis. */
        steer = 1.5f * (asinf(p.turn < -1.0f ? -1.0f : p.turn > 1.0f ? 1.0f : p.turn) + atan2f(p.side, d > 1.5f ? d : 1.5f));
        in->steer = steer < -1.0f ? -1.0f : steer > 1.0f ? 1.0f : steer;
        vt = d > 0.15f ? sqrtf(3.0f * d) : 0.0f;
        if (vt > 3.0f) vt = 3.0f;
        in->brake = 0;
        if (vt <= 0) in->brake = 1.0f;
        else if (p.speed < vt) in->throttle = 0.25f * (vt - p.speed) > 0.5f ? 0.5f : 0.25f * (vt - p.speed);
        else in->brake = 0.4f * (p.speed - vt) > 1.0f ? 1.0f : 0.4f * (p.speed - vt);
        if (frame - last_shift > 20 && phys_gear() > 1) {
            in->shift = -1;
            last_shift = frame;
        }
        if (frame % 10 == 0) {
            snprintf(line, sizeof(line), "lanefollow: human t %.3f phase 3 mark %.2f across %.2f v %.2f state %d arrived %d", race_clock(), d, p.across,
                     p.speed, p.state, p.arrived);
            log_line(line);
        }
        if (frame - t_place > 60 * 60) ai_test_lane_watch(0);
    }
}

static void hudtest_step(HudInput *hi, RaceInput *in) {
    static int frame;
    int t = frame++, phase = t % 360;
    char line[200];
    if (!g_hudtest) return;
    if (phase == 0 && t > 0) {
        hi->page_step = 1;
        snprintf(line, sizeof(line), "hudtest page %d", (hud_page() + 1) % 7);
        log_line(line);
    }
    if (hud_page() == 2) {
        if (phase == 120) hi->menu_down = 1;
        if (phase == 180) hi->menu_inc = 1;
        if (phase == 240) in->pit_request = 1;
        if (phase == 300) {
            RacePitLine pl[28];
            int sel, n = race_pit_lines(pl, 28, &sel), k;
            for (k = 0; k < n; k++) {
                snprintf(line, sizeof(line), "hudtest pit %s%.23s %.47s", k == sel ? "> " : "", pl[k].label, pl[k].value);
                log_line(line);
            }
        }
    }
}

static void lcdtest_drive(HudInput *hi); /* the "lcdtest" word, below */

/* The replay's command from the keys outside the studio (spec_replay 6.3, sub_44AEC0), in the game's order: Up stops
   (pause); Left rewinds (x4 with a Ctrl held, else x1/8 with Down held); Down is slow motion (x1/8); Right
   fast-forwards (x4); no key plays. */
static int replay_key_command(int up, int left, int right, int down, int ctrl) {
    if (up) return REPLAY_PAUSE;
    if (left) return ctrl ? REPLAY_FAST_REWIND : down ? REPLAY_SLOW_REWIND : REPLAY_REWIND;
    if (down) return REPLAY_SLOW;
    if (right) return REPLAY_FAST_FORWARD;
    return REPLAY_PLAY;
}

/* The instant replay's keys from the car: the game's are the keyboard's arrows and Ctrl, fixed keys whatever the
   controller file (sub_44AEC0; a gamepad's d-pad does nothing there). The Vita has no keyboard (~Vita Pad Bindings):
   its d-pad, L or R standing for the Ctrl. */
static void replay_keys(unsigned b) {
    if (port_on(PORT_VITA_PAD_BINDINGS))
        replay_command(replay_key_command(!!(b & PLAT_BTN_UP), !!(b & PLAT_BTN_LEFT), !!(b & PLAT_BTN_RIGHT),
                                          !!(b & PLAT_BTN_DOWN), !!(b & (PLAT_BTN_LTRIGGER | PLAT_BTN_RTRIGGER))));
    else
        replay_command(replay_key_command(controls_key_held(200), controls_key_held(203), controls_key_held(205),
                                          controls_key_held(208), controls_key_held(29) || controls_key_held(157)));
}

/* The studio's keys while a file plays (spec_replay 9.8; the game's keyboard, sub_546330 and sub_540010): Up pauses;
   Left plays backward (x4 with a Ctrl, x1/8 with Down), Right x4, Down x1/8; once none of them is held after one was,
   play. Space plays or pauses; Ctrl+Z / Ctrl+Y undo / redo once a press. The keys are the keyboard's (the PC): the
   Vita's d-pad moves the menus' cursor there, the studio's buttons do the same. */
static void studio_keys(void) {
    static int used, undo_held;
    static int space_was;
    int up = controls_key_held(200), left = controls_key_held(203), right = controls_key_held(205), down = controls_key_held(208);
    int ctrl = controls_key_held(29) || controls_key_held(157), space = controls_key_held(57);
    if (race_instant_active() && !race_driving()) {
        /* The instant replay at the monitor (Auto Monitor Replay): the keys outside the studio (sub_44AEC0). */
        replay_command(replay_key_command(up, left, right, down, ctrl));
        return;
    }
    if (!replay_file_active()) {
        used = 0;
        return;
    }
    if (up) {
        studio_set_speed(STUDIO_PAUSE);
        used = 1;
    } else if (left) {
        studio_set_speed(ctrl ? STUDIO_RR4 : down ? STUDIO_SLOW_BACK : STUDIO_BACK);
        used = 1;
    } else if (right) {
        studio_set_speed(STUDIO_FF4);
        used = 1;
    } else if (down) {
        studio_set_speed(STUDIO_SLOW_FWD);
        used = 1;
    } else if (used) {
        used = 0;
        studio_set_speed(STUDIO_PLAY);
    }
    if (space && !space_was) studio_set_speed(studio_speed() == STUDIO_PAUSE ? STUDIO_PLAY : STUDIO_PAUSE);
    space_was = space;
    if (ctrl && controls_key_held(44)) {
        if (!undo_held) studio_undo();
        undo_held = 1;
    } else if (ctrl && controls_key_held(21)) {
        if (!undo_held) studio_redo();
        undo_held = 1;
    } else {
        undo_held = 0;
    }
}

/* Emulator test word "replaytest" (autotest.txt), with "race drive": 40 s after getting in, an instant replay (the
   speeds in turn: play, rewind, fast forward, slow motion, pause, play to the end); 30 s later a second one ended by the
   command; at 150 s the car is left and the session closed (the .Vcr is written), the REPLAY page opened, its first file
   played in the studio page (play, x4, change of car and of camera), the replay time and the followed car logged every
   second. */
static int g_replaytest, g_replaycost; /* "replaycost": only the recorder's line every 5 s */
static int g_piecelog; /* "piecelog" (the soft pieces' tests, below): the halves torn off in the replays too */
/* "studiotest" (with a .Vcr in ReplayDir): replaytest's studio half without the drive before it (PORTING "Replay
   Studio"): the replay's track is the run's first load. */
static int g_studiotest;
static uint64_t g_rt_t0;
static void replaytest_log(const char *what) {
    char line[320];
    float speed = 0, rpm = 0;
    int gear = 0;
    char driver[48] = "";
    race_replay_car(driver, sizeof(driver), &speed, &rpm, &gear);
    /* The weather the playback shows (a file's: its recorded states, spec_replay 10.6): rain, wetness on and off the path. */
    snprintf(line, sizeof(line), "replaytest %s: t %.2f cmd %d lb %.2f state %d car %s %.1f km/h %.0f rpm gear %d wx %.3f %.3f %.3f", what,
             replay_time(), replay_current_command(), replay_letterbox(), replay_instant_state(), driver, speed * 3.6f, rpm, gear,
             weather_rain(), weather_wet_on(), weather_wet_off());
    log_line(line);
    if (g_hublog) {
        /* ~Hub Damage: our car's hubs as the replay draws them. */
        char hl[700];
        if (race_test_hub_line(0, hl, sizeof(hl))) log_line(hl);
    }
    if (g_piecelog) {
        /* ~Part Torn Off By The Air: the halves torn off as the replay has their objects. */
        int id, n = objects_drawn_count(), car, type, index, shadow;
        float pos[3], rot[9];
        for (id = 0; id < n; id++) {
            if (!objects_drawn_piece(id, &car, &type, &index, &shadow, pos, rot) || index < PHYS_CHUNK) continue;
            snprintf(line, sizeof(line), "replaytest %s: car %d's half %d of piece type %d index %d at (%.2f %.2f %.2f) up (%.2f %.2f %.2f)", what, car,
                     index / PHYS_CHUNK, type, index % PHYS_CHUNK, pos[0], pos[1], pos[2], rot[3], rot[4], rot[5]);
            log_line(line);
        }
    }
    if (replay_file_active()) {
        /* The studio's timeline and the followed car's timing texts (spec_replay 9, 10.3). */
        char st[600];
        int sec, lap;
        float a, b, c, d;
        replay_lap_info(race_replay_slot(), &sec, &lap, &a, &b, &c, &d);
        snprintf(line, sizeof(line), "replaytest timing: slot %d place %d sector %d lap %d sector %.3f / %.3f lap %.3f / %.3f",
                 race_replay_slot(), replay_place(race_replay_slot()), sec, lap, a, b, c, d);
        log_line(line);
        studio_debug_line(st, sizeof(st));
        log_line(st);
    } else if (race_instant_active() && !race_driving()) {
        snprintf(line, sizeof(line), "replaytest monitor: tape delay %d s", race_tape_delay());
        log_line(line);
    }
}

static void replaytest_step(void) {
    static const int cmds[] = {REPLAY_PLAY, REPLAY_PLAY, REPLAY_REWIND, REPLAY_REWIND, REPLAY_FAST_FORWARD, REPLAY_SLOW, REPLAY_SLOW,
                               REPLAY_PAUSE, REPLAY_PLAY};
    static int last_sec = -1;
    uint64_t now = thread_now_us();
    int sec;
    if (!g_replaytest && !g_replaycost) return;
    if (!g_rt_t0) g_rt_t0 = now;
    sec = (int)((now - g_rt_t0) / 1000000ull);
    if (sec == last_sec) return;
    last_sec = sec;
    if (g_replaytest && (sec == 40 || sec == 75)) {
        int ok = race_instant_replay();
        log_line(ok ? "replaytest: instant replay on" : "replaytest: instant replay refused");
    }
    if (race_instant_active()) {
        if (sec >= 40 && sec < 75 && sec - 40 < (int)(sizeof(cmds) / sizeof(cmds[0]))) replay_command(cmds[sec - 40]);
        if (sec == 80) {
            race_instant_replay();
            log_line("replaytest: instant replay command again (end)");
        }
        replaytest_log("instant");
    }
    if (sec % 5 == 0) {
        char line[256];
        if (replay_debug_line(line, sizeof(line))) log_line(line);
    }
}

/* Test word "softreplay=A,B,N" (the soft pieces' tests): A s after the green (the session's clock) an instant replay
   starts, goes back to the session's time B and plays; N pictures (<port dir>/replay_NN.tga) every 0.15 s of its time
   from B, each with the replay's state in the log (replaytest_log, with "hublog" and "piecelog" its pieces); the program
   ends 30 frames after the last. "softreplay=A,B,N,S,K" (the spray's tests): the replay's command S held while it plays
   instead of the keys' (replay.h REPLAY_*: 4 slow motion, x1/8; 5 play; 6 fast forward, x4), and after the N pictures
   the replay paused and K pictures more (replay_pNN.tga) 20 frames apart: a paused replay's picture does not change.
   "softrate=X": the instant replay's play at X times the real time (speeds the game does not have: x0.5, x2). */
static float g_srp_at = -1.0f, g_srp_from, g_srp_green = -1.0f;
static int g_srp_n, g_srp_stage, g_srp_done, g_srp_cmd = -1, g_srp_pause_n, g_srp_wait;

static void softreplay_frame(void) {
    char path[PATH_CAP], line[PATH_CAP + 64];
    if (g_srp_at < 0.0f) return;
    if (g_srp_stage == 0) {
        float t;
        if (!race_active() || !race_green() || !race_driving()) return;
        t = race_clock();
        if (g_srp_green < 0.0f || t < g_srp_green) g_srp_green = t;
        if (t - g_srp_green < g_srp_at) return;
        if (!race_instant_replay()) {
            log_line("softreplay: the instant replay refused");
            g_srp_at = -1.0f;
            return;
        }
        replay_seek(g_srp_from);
        replay_command(g_srp_cmd >= 0 ? g_srp_cmd : REPLAY_PLAY);
        g_srp_stage = 1;
        snprintf(line, sizeof(line), "softreplay: instant replay at %.2f s after the green, from %.2f s of the session", t - g_srp_green, g_srp_from);
        log_line(line);
        return;
    }
    if (g_srp_stage == 1 && race_instant_active() && g_srp_done < g_srp_n && replay_time() >= g_srp_from + 0.15 * g_srp_done) {
        snprintf(path, sizeof(path), "%s/replay_%02d.tga", plat_port_dir(), g_srp_done);
        glview_shot(path);
        replaytest_log("soft");
        g_srp_done++;
        if (g_srp_done >= g_srp_n) {
            g_srp_stage = 2;
            if (g_srp_pause_n > 0) {
                replay_command(REPLAY_PAUSE);
                g_srp_stage = -1;
                g_srp_done = 0;
            }
        }
        return;
    }
    if (g_srp_stage == -1 && race_instant_active() && ++g_srp_wait >= 20) {
        g_srp_wait = 0;
        snprintf(path, sizeof(path), "%s/replay_p%02d.tga", plat_port_dir(), g_srp_done);
        glview_shot(path);
        replaytest_log("soft pause");
        if (++g_srp_done >= g_srp_pause_n) g_srp_stage = 2;
        return;
    }
    if (g_srp_stage >= 2 && ++g_srp_stage == 32) {
        log_line("softreplay: the last picture taken, the test ends");
        plat_exit();
    }
}

/* Set while the menu of Escape holds the session, and at a session's first frame: the next frame starts the game's clock
   again (no catch-up; frame_clock). */
static int g_drive_paused;
/* Set by every frame that is not a driving frame (the menus, the monitor, the menu of Escape): the "perf:" and "cmd
   timeacc:" block of the driving frames then leaves that time out (port tool). Until 18 November 2026 a block went on
   across the monitor and the menus: its real time took them in, its game time did not ("real 50.05 s, game 0.37 s
   (x0.01)", the longest frame the whole time away), which read as a frozen session. */
static int g_off_drive;

/* The steps beside the drawing (simthread.h): on unless the test word "serial" (autotest.txt) or the port key
   ~Simulation Threads="0" (rfvita_options.ini, a way back to one core on the console). g_par_drawn: the last frame drew
   the race (a driving frame or the menu of Escape), so the views' preparation reads the state it read. */
static int g_par_mode = 1;
static int g_par_drawn;
/* The time one step of 1/60 s takes on this machine, smoothed (us; 0 unknown), and the frames whose catch-up was
   limited since the last "perf:" line (see drive_frame). "nocatchlimit" in autotest.txt (tests) turns the limit off. */
static float g_step_cost_us;
static int g_catch_limited, g_catch_off, g_slow_frames;
/* The time the last frame left unstepped: what its state is short of its game clock (race_set_display_lead). */
static float g_shown_lead_prev;

/* The player's tyres on the steps' workers (physics.h, phys_set_tyre_lanes; ~Player Tyre Threads), set while no step
   runs. */
static void tyre_push(int seq, void (*fn)(void *arg, int item, int lane), void *arg, int item) {
    sim_work_push(seq, fn, arg, item);
}

static void tyre_lanes_set(void) {
    static const PhysTyreLanes lanes = {sim_workers, sim_work_open, tyre_push, sim_work_wait, sim_work_drain, sim_work_spin, track_ground_mt,
                                        track_ground_any_mt};
    phys_set_tyre_lanes(&lanes, (int)port_value(PORT_PLAYER_TYRE_THREADS));
}
/* Test word "simslow=N" (autotest.txt, the emulator): every step of 1/60 s costs N microseconds more, to see the
   catch-up limit at work on a machine that runs the simulation faster than the console. */
static int g_sim_slow_us;
/* Test words "drawslow=N" and "swapslow=N" (autotest.txt, the emulator): the main thread sleeps N microseconds before
   each swap (a drawing as long as the console's) and after it (the console's wait for its GPU). */
static int g_draw_slow_us, g_swap_slow_us;
/* Test word "oldswap" (autotest.txt): the steps are waited for before the swap (the order before 14 November 2026). */
static int g_swap_serial;
/* The time the last block of measures took to make its lines (the next "perf:" line gives it). */
static uint64_t g_block_us;

/* ---- The performance lines of log.txt (port tool, written without any test word: PC manual "The performance lines
   of the journal") ----
   "perf drive:" with each block of measures of the driving frames (every 5 s in the car), "perf monitor:" every 5 s at
   the monitor, "perf menu:" every 5 s in the menus. At each frame's end, what was summed since the frame before goes
   to the totals of the place that frame was in (perf_take), so that a line counts its own frames only: the graphics
   card's time, by zone on a sample of the frames (gfx_gpu_take: the backend's timestamps, read once the frame's slot
   comes back, never waited for), the player's physics and the AI (prof_take), the car draws, the track's batches and the draw calls
   (glview_draws_take), the loop's sleep (Active and Inactive Sleep Time, display_sleep_take). All of it was measured
   before but the zones' timestamps and the sleep's length; nothing here allocates. */
enum { PERF_DRIVE, PERF_MONITOR, PERF_MENU, PERF_PLACES };
typedef struct PerfTotals {
    GfxGpuTimes gpu;
    uint64_t player_us, ai_us, sleep_us;
    double car_draws, batches, draws;
    unsigned unfocused; /* frames the loop slept without the focus */
} PerfTotals;
static PerfTotals g_perf[PERF_PLACES];
static int g_perf_last = -1; /* the place of the last frame taken */

/* The zones of the card's time a frame as the lines give them: the sun's shadows (its cascades, then the cars' cover
   maps), the main view, the sky, the rear view, the reflections, the tone curve's pass (~Tone Mapping), the air's pass
   (~Sky Haze), the exposure's measure (~Auto Exposure), the rest (the frames of the zones' sample scaled to
   the card's whole time). */
static size_t perf_zones_text(char *out, size_t cap, const GfxGpuTimes *g, double f) {
    double z, sum = 0.0, sun = 0.0;
    int n, k;
    size_t at;
    /* (the probe of the reading is given apart: one frame in some hundreds has it) */
    for (k = 0; k < GFX_ZONES; k++)
        if (k != GFX_ZONE_SUN_READ) sum += (double)g->zone_ns[k];
    z = sum > 0.0 ? (double)g->ns * f / sum : 0.0;
    for (k = 0; k < GFX_SUN_CASCADES; k++) sun += (double)g->zone_ns[GFX_ZONE_CASCADE0 + k];
    sun += (double)g->zone_ns[GFX_ZONE_COVER];
    n = snprintf(out, cap, "sun shadows %.2f (cascades", sun * z);
    at = n < 0 ? 0 : (size_t)n < cap ? (size_t)n : cap - 1;
    for (k = 0; k < GFX_SUN_CASCADES && at < cap; k++) {
        n = snprintf(out + at, cap - at, " %.2f", (double)g->zone_ns[GFX_ZONE_CASCADE0 + k] * z);
        at += n < 0 ? 0 : (size_t)n < cap - at ? (size_t)n : cap - at - 1;
    }
    if (at < cap) {
        n = snprintf(out + at, cap - at,
                     ", the cars' cover maps %.2f), the main view %.2f (its depth prepass %.2f, its ambient occlusion %.2f; the shadows' "
                     "reading in it %.2f, its probe's %u pass(es)), sky and clouds %.2f, rear view %.2f, reflections %.2f, the tone curve %.2f, "
                     "the rain's maps %.2f, the air %.2f, the exposure's measure %.2f, the bloom and glare %.2f, the rest %.2f",
                     (double)g->zone_ns[GFX_ZONE_COVER] * z,
                     (double)(g->zone_ns[GFX_ZONE_VIEW] + g->zone_ns[GFX_ZONE_PREPASS] + g->zone_ns[GFX_ZONE_AO]) * z,
                     (double)g->zone_ns[GFX_ZONE_PREPASS] * z, (double)g->zone_ns[GFX_ZONE_AO] * z,
                     g->reads ? (double)g->read_ns * 1e-6 / (double)g->reads : 0.0, g->reads,
                     (double)g->zone_ns[GFX_ZONE_SKY] * z, (double)g->zone_ns[GFX_ZONE_MIRROR] * z, (double)g->zone_ns[GFX_ZONE_REFLECTIONS] * z,
                     (double)g->zone_ns[GFX_ZONE_TONE] * z, (double)g->zone_ns[GFX_ZONE_RAIN] * z, (double)g->zone_ns[GFX_ZONE_AIR] * z,
                     (double)g->zone_ns[GFX_ZONE_EXPOSURE] * z, (double)g->zone_ns[GFX_ZONE_BLOOM] * z, (double)g->zone_ns[GFX_ZONE_OTHER] * z);
        at += n < 0 ? 0 : (size_t)n < cap - at ? (size_t)n : cap - at - 1;
    }
    return at;
}

/* Test word "perfspan=T0,T1,..." (port tool, the measures of perf/sun-shadows; PC manual "The performance lines of the
   journal"): the driving and monitor frames whose session clock is in [T0, T1), then [T1, T2)..., summed, and a
   "perf span:" line at each span's end: its frames, their mean time end to end, the processor's wait for the card,
   the card's time by zone (every frame of the span in the zones' sample with rfpc's test option ZoneEveryFrame=1);
   with "perfquit" the program ends after the last. With "steps=1" a span holds the same frames in every run. */
#define PSPAN_MAX 16
static struct {
    int n, at, quit;
    float t[PSPAN_MAX];
    GfxGpuTimes gpu;
    unsigned frames;
    uint64_t last_us, sum_us;
} g_pspan;

static void perf_span_take(int place, const GfxGpuTimes *g) {
    uint64_t now = thread_now_us();
    double clock;
    int k;
    if (g_pspan.at >= g_pspan.n - 1 || (place != PERF_DRIVE && place != PERF_MONITOR) || !race_active()) {
        g_pspan.last_us = 0;
        return;
    }
    clock = race_clock();
    if (clock < (double)g_pspan.t[g_pspan.at]) {
        g_pspan.last_us = now;
        return;
    }
    if (clock >= (double)g_pspan.t[g_pspan.at + 1]) {
        char line[1000];
        double f = g_pspan.gpu.frames ? 1e-6 / (double)g_pspan.gpu.frames : 0.0;
        size_t n = (size_t)snprintf(line, sizeof(line),
                                    "perf span %.2f-%.2f s: %u frames, a frame %.3f ms; the processor's wait for the card %.3f ms; the graphics card %.3f ms (%u "
                                    "frames, %u by zone): ",
                                    (double)g_pspan.t[g_pspan.at], (double)g_pspan.t[g_pspan.at + 1], g_pspan.frames,
                                    g_pspan.frames ? (double)g_pspan.sum_us * 1e-3 / g_pspan.frames : 0.0,
                                    g_pspan.frames ? (double)g_pspan.gpu.wait_us * 1e-3 / g_pspan.frames : 0.0, (double)g_pspan.gpu.ns * f,
                                    g_pspan.gpu.frames, g_pspan.gpu.zone_frames);
        if (n < sizeof(line)) perf_zones_text(line + n, sizeof(line) - n, &g_pspan.gpu, f);
        log_line(line);
        memset(&g_pspan.gpu, 0, sizeof(g_pspan.gpu));
        g_pspan.frames = 0;
        g_pspan.sum_us = 0;
        g_pspan.at++;
        if (g_pspan.at >= g_pspan.n - 1 && g_pspan.quit) {
            log_line("perf span: the last span ended (perfquit)");
            plat_exit();
        }
        g_pspan.last_us = now;
        return;
    }
    g_pspan.gpu.frames += g->frames;
    g_pspan.gpu.zone_frames += g->zone_frames;
    g_pspan.gpu.ns += g->ns;
    g_pspan.gpu.wait_us += g->wait_us;
    g_pspan.gpu.read_ns += g->read_ns;
    g_pspan.gpu.reads += g->reads;
    for (k = 0; k < GFX_ZONES; k++) g_pspan.gpu.zone_ns[k] += g->zone_ns[k];
    if (g_pspan.last_us) {
        g_pspan.sum_us += now - g_pspan.last_us;
        g_pspan.frames++;
    }
    g_pspan.last_us = now;
}

/* place < 0: what was summed is let go of (a frame no line counts: the menu of Escape). */
static void perf_take(int place) {
    GfxGpuTimes g;
    uint64_t us[PROF_SECTIONS];
    long n[PROFC_COUNTERS];
    unsigned long draws = glview_draws_take();
    unsigned unfocused;
    uint64_t sleep_us = display_sleep_take(&unfocused);
    PerfTotals *t;
    int k;
    gfx_gpu_take(&g);
    prof_take(us, n);
    perf_span_take(place, &g);
    g_perf_last = place;
    if (place < 0 || place >= PERF_PLACES) return;
    t = &g_perf[place];
    t->gpu.frames += g.frames;
    t->gpu.zone_frames += g.zone_frames;
    t->gpu.ns += g.ns;
    t->gpu.wait_us += g.wait_us;
    t->gpu.read_ns += g.read_ns;
    t->gpu.reads += g.reads;
    if (g.ns_max > t->gpu.ns_max) t->gpu.ns_max = g.ns_max;
    for (k = 0; k < GFX_ZONES; k++) t->gpu.zone_ns[k] += g.zone_ns[k];
    t->player_us += us[PROF_PLAYER];
    t->ai_us += us[PROF_AI];
    t->car_draws += (double)n[PROFC_CARS];
    t->batches += (double)n[PROFC_TRACK_DRAWS];
    t->draws += (double)draws;
    t->sleep_us += sleep_us;
    t->unfocused += unfocused;
}

/* The loop's sleep a frame, and the share of the frames it slept without the focus (Inactive Sleep Time). */
static size_t perf_sleep_text(char *out, size_t cap, const PerfTotals *t, int frames) {
    int n = snprintf(out, cap, "the loop's sleep %.2f ms (%d%% of the frames without the focus)",
                     frames > 0 ? (double)t->sleep_us * 1e-3 / frames : 0.0, frames > 0 ? (int)(100.0 * t->unfocused / frames + 0.5) : 0);
    return n < 0 ? 0 : (size_t)n < cap ? (size_t)n : cap - 1;
}

/* The graphics card's part of a line: its time a frame and the longest frame's, then (zones) that time shared among
   the zones as the frames of their sample share theirs (the zones add up to it; a sample of four frames a second
   alone would follow a few odd frames, a load's). */
static size_t perf_gpu_text(char *out, size_t cap, const GfxGpuTimes *g, int zones) {
    double f;
    int n;
    if (!g->frames) {
        n = snprintf(out, cap, "the graphics card not timed");
    } else {
        f = 1e-6 / (double)g->frames;
        n = snprintf(out, cap, zones ? "the graphics card %.2f ms (longest %.1f): " : "the graphics card %.2f ms (longest %.1f)", (double)g->ns * f,
                     (double)g->ns_max * 1e-6);
        if (zones && n >= 0 && (size_t)n < cap) return (size_t)n + perf_zones_text(out + n, cap - (size_t)n, g, f);
    }
    return n < 0 ? 0 : (size_t)n < cap ? (size_t)n : cap - 1;
}

/* "perf drive:" and "perf monitor:": frames over real_us, the longest frame, the steps' time, the processor's own
   drawing (draw_label), the swap; the place's totals, then started again. */
static void perf_place_line(char *out, size_t cap, int place, int frames, uint64_t real_us, uint64_t worst_us, uint64_t steps_us,
                            const char *draw_label, uint64_t draw_us, uint64_t swap_us) {
    PerfTotals *t = &g_perf[place];
    double f = frames > 0 ? 1.0 / (double)frames : 0.0;
    size_t n;
    if (frames <= 0 || !real_us) {
        out[0] = 0;
        return;
    }
    n = (size_t)snprintf(out, cap,
                         "perf %s: %.1f fps, a frame %.2f ms (longest %.1f); the steps %.2f ms (player %.2f, AI %.2f, %d AI cars); %s %.2f ms on "
                         "the processor (of which its wait for the graphics card %.2f), the swap %.2f ms, ",
                         place == PERF_DRIVE ? "drive" : "monitor", (double)frames * 1e6 / (double)real_us, (double)real_us * 1e-3 * f,
                         (double)worst_us * 1e-3, (double)steps_us * 1e-3 * f, (double)t->player_us * 1e-3 * f, (double)t->ai_us * 1e-3 * f,
                         ai_count(), draw_label, (double)draw_us * 1e-3 * f, (double)t->gpu.wait_us * 1e-3 * f, (double)swap_us * 1e-3 * f);
    if (n < cap) n += perf_sleep_text(out + n, cap - n, t, frames);
    if (n < cap) n += (size_t)snprintf(out + n, cap - n, "; ");
    if (n < cap) n += perf_gpu_text(out + n, cap - n, &t->gpu, 1);
    if (n < cap)
        snprintf(out + n, cap - n, "; drawn a frame: %.1f cars, %.0f track batches, %.0f draw calls", t->car_draws * f, t->batches * f, t->draws * f);
    memset(t, 0, sizeof(*t));
}

/* The frame counter in the corner (port choice ~FPS Text: the console cannot press the game's Ctrl+F), drawn straight
   after the HUD; then the game's own counter and gauge (vidstats.h). */
static void fps_text(void) {
    static uint64_t t0;
    static int frames;
    static char fps[16];
    uint64_t t = thread_now_us();
    vidstats_frame();
    /* ~FFB Clipping Shown: the port's force feedback asked more than the wheel's range (ffb.h). */
    if (port_on(PORT_FFB_CLIP_TEXT) && ffb_clip_shown()) ui_text_box("12fonttest", 560, 6, 110, 18, 'r', RGBA8(255, 64, 48, 255), "FFB CLIP");
    {
        /* the force feedback's recorder took a mark (ffb.h) */
        int mark;
        char t[24];
        if (ffb_mark_shown(&mark)) {
            snprintf(t, sizeof(t), "FFB MARK %d", mark);
            ui_text_box("12fonttest", 560, 26, 110, 18, 'r', RGBA8(255, 200, 40, 255), t);
        }
    }
    if (!port_on(PORT_FPS_TEXT)) return;
    frames++;
    if (t - t0 >= 1000000) {
        snprintf(fps, sizeof(fps), "%d FPS", (int)(frames * 1000000ull / (t - t0)));
        frames = 0;
        t0 = t;
    }
    ui_text_box("12fonttest", 680, 6, 110, 18, 'r', RGBA8(255, 255, 0, 255), fps);
}

/* Test words "steps=N" (N steps of 1/60 s every driving frame, whatever its time: two runs then step alike) and "nopad"
   (no pad while driving: nobody steers a test run by hand in the emulator; the pad below reads as untouched, its sticks
   at 128, and the game's devices, the three slots and the keyboard of the game's path, read as absent, whatever is
   plugged in). */
static int g_fixed_steps;
static int g_nopad;
/* Test word "porttexts": the port's texts measured in their places in the eight languages at the first menu frame
   (porttext.h port_texts_check), logged. */
static int g_porttexts;

/* Test word "clocktest" (port tool): the session's clock against the real one, at the monitor and in the car. Every 5 s
   of real time a "clock:" line (the real time, the session clock, what each moved since the line before, the frames and
   the steps of 1/60 s between); at each lap of the first four AI cars a "clock lap:" line (the lap on the session clock
   and in real time). A session that follows real time moves its clock 5 s in 5 s and shows each lap alike on both. */
static int g_clocktest;
static int g_clock_steps;

static void clocktest_frame(void) {
    static uint64_t t0, last_us;
    static double last_clock;
    static int frames, last_steps, laps[4];
    static float lap_clock[4];
    static uint64_t lap_us[4];
    uint64_t now;
    int k;
    if (!g_clocktest || !race_active()) return;
    now = thread_now_us();
    frames++;
    if (!t0) {
        t0 = last_us = now;
        last_clock = race_clock();
        last_steps = g_clock_steps;
        for (k = 0; k < 4; k++) laps[k] = -1;
    }
    for (k = 0; k < 4 && k < ai_count(); k++) {
        int n = 0;
        float best, prog, spd;
        ai_timing(k, &n, &best, &prog, &spd);
        if (laps[k] >= 0 && n > laps[k]) {
            char line[200];
            snprintf(line, sizeof(line), "clock lap: AI %d lap %d: session %.3f s, real %.3f s", k, n, (double)(race_clock() - lap_clock[k]),
                     (double)(now - lap_us[k]) / 1e6);
            log_line(line);
        }
        if (n != laps[k]) {
            laps[k] = n;
            lap_clock[k] = race_clock();
            lap_us[k] = now;
        }
    }
    if (now - last_us >= 5000000u) {
        char line[240];
        double real = (double)(now - last_us) / 1e6, clock = race_clock();
        snprintf(line, sizeof(line), "clock: real %.2f s, session %.3f s; +%.3f s session in +%.3f s real (x%.3f), %d frames (%.0f fps), %d steps, %s",
                 (double)(now - t0) / 1e6, clock, clock - last_clock, real, (clock - last_clock) / real, frames, frames / real,
                 g_clock_steps - last_steps, race_driving() ? "in the car" : "at the monitor");
        log_line(line);
        last_us = now;
        last_clock = clock;
        last_steps = g_clock_steps;
        frames = 0;
    }
}

/* The game's clock of a frame, one for the whole loop: in the car and at the monitor alike (sub_463F90 runs the
   simulation, sub_4625A0, in every frame whatever is shown: the driving views, the monitor or the other pages of a
   session). The time step is the real time between two frames times the game's time scale, up to 0.5 s per frame
   (sub_48F620, spec_perf 2.2, spec_commandes 11.3): a slow frame is caught up in full; past that the game slows down;
   at any frame rate, with or without the vertical sync, game time follows real time. Time Acceleration (x30) runs 30
   steps of 1/60 s in a frame of 1/60 s, the same steps as at x1, more of them; a paused session runs none
   (race_frame_scale). Returns the frame's steps of 1/60 s; real_now: the frame's clock (us), frame_s: its real time,
   game_s: its game time (s), left: the game time not yet stepped. Until 18 November 2026 only the car followed this
   clock: the monitor ran one step a frame, so a PC drawing the monitor at 600 frames a second ran the session ten
   times too fast (and a console that drew it at 30, half as fast). */
static struct {
    uint64_t prev;
    float acc;
} g_clock_state;

static int frame_clock(float scale, uint64_t *real_now, float *frame_s, float *game_s, float *left) {
    uint64_t now = thread_now_us();
    float frame, game;
    int steps = 0;
    if (g_drive_paused) {
        g_clock_state.prev = 0;
        g_drive_paused = 0;
    }
    frame = g_clock_state.prev ? (float)(now - g_clock_state.prev) / 1e6f : 1.0f / 60.0f;
    g_clock_state.prev = now;
    game = frame * scale;
    if (game > 0.5f) game = 0.5f;
    g_clock_state.acc += game;
    while (g_clock_state.acc >= 1.0f / 60.0f) {
        steps++;
        g_clock_state.acc -= 1.0f / 60.0f;
    }
    /* Port choice, only when the console cannot run the simulation in real time: a step that costs more than 80 % of
       the 1/60 s it simulates (measured: the GT ONE's integrator trying its steps again shorter, 16 ms a step on the
       console). The game's rule above then catches up half a second of steps in every frame, which takes half a
       second: 2 images a second for the same game speed. The frame instead runs what fits in 4/60 s (4 steps at most, 1
       at least) and the rest of the delay is dropped: the game slows down, as the game's own rule already makes it past
       0.5 s, and the picture stays fluid. Never with a simulation faster than that: the steps of the four frames before
       must all have cost that much (one long step, a model loaded inside it, is caught up as the game does). The test is
       the cost of one step against the 1/60 s it simulates, whatever the time scale: Time Acceleration makes more steps,
       not dearer ones, and cannot set the limit off by itself; only a console that cannot hold even x1 meets it, and
       then x30 is held to the same few steps as x1. The cost is measured in the car and at the monitor (step_cost). */
    if (!g_catch_off && g_slow_frames >= 4 && port_on(PORT_CATCHUP_LIMIT)) {
        int most = (int)(4.0f * 1e6f / 60.0f / g_step_cost_us);
        if (most < 1) most = 1;
        if (most > 4) most = 4;
        if (steps > most) {
            steps = most;
            g_clock_state.acc = 0;
            g_catch_limited++;
        }
    }
    if (g_fixed_steps > 0) {
        /* "steps=N": N steps a frame at x1, N x 30 with Time Acceleration (30 at most beyond N: the 0.5 s of the game's
           rule), none while paused; two runs still step alike, in the car and at the monitor. */
        int most = g_fixed_steps > 30 ? g_fixed_steps : 30;
        steps = (int)((float)g_fixed_steps * scale + 0.5f);
        if (scale > 1.0f && steps > most) steps = most;
        g_clock_state.acc = 0;
    }
    if (real_now) *real_now = now;
    if (frame_s) *frame_s = frame;
    if (game_s) *game_s = game;
    if (left) *left = g_clock_state.acc;
    return steps;
}

/* The cost of a frame's steps (us, on whichever core) for the port's catch-up limit (frame_clock): the frames in a row
   whose steps cost more than 80 % of the time they simulate, and their smoothed cost (a sample counts for 4/60 s at
   most). */
static void step_cost(uint64_t us, int steps) {
    float cost;
    if (steps <= 0) return;
    cost = (float)us / (float)steps;
    g_slow_frames = cost > 0.8f * 1e6f / 60.0f ? g_slow_frames + 1 : 0;
    if (cost > 4.0f * 1e6f / 60.0f) cost = 4.0f * 1e6f / 60.0f;
    g_step_cost_us = g_step_cost_us > 0 ? g_step_cost_us * 0.8f + cost * 0.2f : cost;
}

/* The "cmd timeacc:" line of every block of measures (5 s): steps run, paused frames, the most steps in a frame, and the
   time the 133 commands took to read. */
static int g_cmd_steps, g_cmd_paused_frames, g_cmd_most_steps;
static uint64_t g_cmd_read_us;

/* The main loop's own commands (sub_48F620, spec_commandes 1.4): Pause (11.2) and Time Acceleration (11.3), at every
   frame, in the car and in the menus, never under the menu of Escape (this is not called there). Ctrl+T and Ctrl+G, the
   PC's fixed keys for x30 and x0.12, have no Vita key. */
static const char *g_shot_root = "";
/* "mprules" and "mpeditgrid=T" (the multiplayer's rules page and Edit Grid: mp_rules, main_commands). */
static int g_mp_rules;
static float g_mp_editgrid = -1.0f;

/* Test word "shotevery=S" (port tool): the Screenshot command every S seconds of real time while a session is loaded,
   in the car and at the monitor (the pictures of a test, UserData/ScreenShots of the run's folder). */
static float g_shot_every;

static void main_commands(const ControlState *cs) {
    char line[PATH_CAP + 64];
    int playback = race_active() && (race_instant_active() || race_replay_mode_on());
    /* Screenshot (spec_commandes 12.3): read at every frame, the menus too (shot.c). */
    if (cs->pressed[CTL_SCREENSHOT]) shot_request(g_shot_root);
    if (g_shot_every > 0 && race_active()) {
        static uint64_t last;
        uint64_t now = thread_now_us();
        if (!last) last = now;
        if (now - last >= (uint64_t)(g_shot_every * 1e6f)) {
            char clock[32];
            last = now;
            shot_request(g_shot_root);
            race_session_clock(clock, sizeof(clock));
            snprintf(line, sizeof(line), "shotevery: picture asked at %.2f s (%s), view %s", (double)race_clock(), clock, race_camera_name());
            log_line(line);
        }
    }
    if (g_mp_editgrid >= 0 && race_active() && race_session_kind() == 6 && race_clock() >= g_mp_editgrid && net_role() == NET_ROLE_HOST) {
        /* "mpeditgrid=T": the host's Edit Grid in the warm-up (MP HOST MODIFY QUALIFICATION ORDER): the page opened, every
           car double-clicked from the left pane's end to the right one (the order reversed), a picture, Accept, a picture. */
        char text[600];
        int r;
        g_mp_editgrid = -1.0f;
        r = apps_test_editgrid(text, sizeof(text), 0);
        log_line(text);
        shot_request(g_shot_root);
        r = r && apps_test_editgrid(text, sizeof(text), 1);
        log_line(text);
    }
    if (g_clocktest && race_active()) {
        /* "clocktest" also follows the start (spec_mods_seuls 5): each change of view or of the lights, with the clock. */
        static char last_view[32];
        static int last_lit = -1, last_mode = -1;
        int count = 0, lit = 0, mode = race_start_lights(&count, &lit);
        if (strcmp(last_view, race_camera_name()) != 0 || lit != last_lit || mode != last_mode) {
            str_copy(last_view, sizeof(last_view), race_camera_name());
            last_lit = lit;
            last_mode = mode;
            snprintf(line, sizeof(line), "start: %.2f s, view %s, lights mode %d lit %d of %d, %s", (double)race_clock(), last_view, mode, lit,
                     count, race_driving() ? "in the car" : "at the monitor");
            log_line(line);
        }
    }
    {
        const char *done = shot_poll();
        if (done[0]) {
            snprintf(line, sizeof(line), "cmd: Screenshot written: %s", done);
            log_line(line);
        }
    }
    if (cs->pressed[CTL_PAUSE] && race_active()) {
        /* At the monitor a race past its green is not paused (sub_48F620). */
        if (race_pause_command_ok()) {
            race_pause_command();
            snprintf(line, sizeof(line), "cmd: Pause, the session %s", race_paused() ? "is paused" : "goes on");
        } else {
            snprintf(line, sizeof(line), "cmd: Pause, refused at the monitor: a race past its green");
        }
        log_line(line);
    }
    {
        /* The main loop's fixed keys (sub_48F620, the keyboard of the PC): left Ctrl held with T (Time Acceleration's
           1 <-> 30) or G (1 <-> 0.12), at the key's press; neither they nor Time Acceleration are read in the playback
           mode (an instant replay, a file played back: the scale stays 1 there, race_frame_scale). */
        static unsigned char was_t, was_g;
        int ctrl = controls_key_held(29), t = controls_key_held(20), g = controls_key_held(34);
        if (playback) t = g = 0;
        if (ctrl && t && !was_t) {
            race_time_acc_command();
            snprintf(line, sizeof(line), "cmd: Ctrl+T, time scale %g", race_time_acc());
            log_line(line);
        }
        if (ctrl && g && !was_g) {
            race_time_slow_command();
            snprintf(line, sizeof(line), "cmd: Ctrl+G, time scale %g", race_time_acc());
            log_line(line);
        }
        was_t = (unsigned char)t;
        was_g = (unsigned char)g;
    }
    if (cs->pressed[CTL_TIME_ACCELERATION] && !playback) {
        race_time_acc_command();
        snprintf(line, sizeof(line), "cmd: Time Acceleration, time scale %g", race_time_acc());
        log_line(line);
    }
}

/* At the monitor (the session loaded, the player out of the car), once a frame: what the game's session loop reads
   there too (spec_commandes 1.4): Instant Replay (sub_4527B0: the monitor's replay, the tape delay) and the camera
   manager's commands and Toggle use of hardware plugins (race_monitor_commands). Port choice ~Monitor Pad Menus (the
   Vita): the pad and the touch screen are the monitor page's there, so none of this is read at the monitor. */
static void monitor_commands(const ControlState *cs) {
    static const int looks[6] = {CTL_LOOK_LEFT, CTL_LOOK_RIGHT, CTL_LOOK_UP, CTL_LOOK_DOWN, CTL_LOOK_ROLL_LEFT, CTL_LOOK_ROLL_RIGHT};
    static uint64_t prev;
    uint64_t now = thread_now_us();
    float dt = prev ? (float)(now - prev) / 1e6f : 1.0f / 60.0f;
    RaceInput in;
    int c, game = controls_game_pairs();
    prev = now;
    if (!race_active() || race_driving() || port_on(PORT_MONITOR_PAD_MENUS)) return;
    if (dt > 0.1f) dt = 0.1f;
    if (cs->pressed[CTL_INSTANT_REPLAY]) race_instant_replay();
    memset(&in, 0, sizeof(in));
    for (c = 0; c < CTL_COUNT && c < RACE_COMMANDS; c++) {
        in.cmd_value[c] = cs->value[c];
        in.cmd_on[c] = cs->pressed[c];
    }
    for (c = 0; c < 6; c++) in.look[c] = game ? cs->value[looks[c]] : cs->value[looks[c]] > 0.5f ? 1.0f : 0.0f;
    in.driving_cameras = cs->pressed[CTL_DRIVING_CAMERAS];
    in.onboard_cameras = cs->pressed[CTL_ONBOARD_CAMERAS];
    in.swingman_camera = cs->pressed[CTL_SWINGMAN_CAMERA];
    in.spectator_cameras = cs->pressed[CTL_SPECTATOR_CAMERAS];
    in.tracking_cameras = cs->pressed[CTL_TRACKING_CAMERAS];
    in.select_gear = PHYS_NO_GEAR;
    race_monitor_commands(&in, dt);
}

/* The menus' space on the screen for this frame (display.h: the interface's zone, or the Vita's 4:3 box, port choice
   ~Menus 4:3), handed to ui.c. */
static MenuMap g_menu_map;
static void menu_view(void) {
    display_menu_map(&g_menu_map);
    ui_set_view(g_menu_map.ox, g_menu_map.oy, g_menu_map.sx, g_menu_map.sy, g_menu_map.zone);
}

/* The mouse (plat_mouse, a PC): a move puts the menus' cursor where it points in the zone's 800 x 600 (display.h,
   spec_pc_video 4.6); the left button pressed on the zone is held as a finger (it presses there, drags the sliders), a
   press in the bands is nothing (nothing there can be clicked); the wheel gives one event a frame, +1 forward, -1
   backward, however many messages came (9.4). The right and middle buttons do nothing by default (9.4). Returns 1 while
   the left button is held from a press on the zone (a finger, port choice ~Touch Gestures); held_now gives the buttons
   held now (PLAT_MOUSE_*: the game's mouse, spec_pc_video 9.8). */
static int mouse_frame(int *cursor_x, int *cursor_y, int *wheel, unsigned *held_now) {
    static int px = -1, py = -1, held;
    static unsigned buttons;
    PlatMouse m;
    int x, y, on_zone;
    *wheel = 0;
    *held_now = 0;
    plat_mouse(&m);
    if (!m.present) return 0;
    *held_now = m.buttons;
    on_zone = display_mouse_to_menu(m.x, m.y, &x, &y) && m.inside;
    if (m.x != px || m.y != py) {
        *cursor_x = x;
        *cursor_y = y;
        px = m.x;
        py = m.y;
    }
    if (!(m.buttons & PLAT_MOUSE_LEFT)) held = 0;
    else if (!(buttons & PLAT_MOUSE_LEFT)) held = on_zone;
    buttons = m.buttons;
    *wheel = m.wheel > 0 ? 1 : m.wheel < 0 ? -1 : 0;
    /* The wheel over the drone camera's picture is its own (drone.h). */
    if (drone_wheel_owned(m.x, m.y)) *wheel = 0;
    return held;
}

/* The focus (spec_pc_video 2.3, 9.6; plat_focus): losing it with a session loaded, out of a replay and not paused
   already, pauses the session and its sounds (race_pause_command); getting it back resumes it when the loss paused it.
   The menus do nothing more. Returns the focus (the loop's sleep follows it, display_loop_sleep). The Vita always has
   the focus: nothing happens there. The PC's option NoFocusPause (plat_focus_pause 0) leaves out the pause alone. */
static int focus_frame(void) {
    static int had = 1, paused_by_loss;
    int focus = plat_focus();
    if (focus != had) {
        had = focus;
        /* Never in a multiplayer session: it cannot be paused (spec_multijoueur 8.7). */
        if (!focus && plat_focus_pause() && race_active() && !race_replay_mode_on() && !race_paused() && !net_active()) {
            race_pause_command();
            paused_by_loss = race_paused();
            display_note_focus_pause(paused_by_loss);
            if (paused_by_loss) log_line("display: the focus is lost, the session is paused");
        } else if (focus && paused_by_loss) {
            paused_by_loss = 0;
            if (race_paused()) {
                race_pause_command();
                log_line("display: the focus is back, the session goes on");
            }
        }
    }
    return focus;
}

/* Test word "cmd=NAME[@T][+D][,NAME...]" (autotest.txt, repeatable; PORTING "Commands: the game's 133 commands"): the
   command NAME (its key in the controller file, '_' for a space, or the name the controls page shows, or "#n" its number
   in the file) is held D seconds (one frame without) T seconds after getting in the car (without: 1 s after the item
   before, the first at 5 s), through the same reading as the pad (controls_test_hold: mode, front, axis). With "steps=N"
   the seconds count frames (60 a second), so that two runs press at the same frame. Shorthands: "pausetest" (Pause at 20
   and 25 s), "timeacc" (Time Acceleration at 20 and 40 s), "cmdtest" (every command bound to nothing once, in the file's
   order, every 0.5 s from 10 s; Pause and Time Acceleration pressed again 0.25 s later). The log gets each change of a
   command's reading ("cmd: t ... value ... pressed ..."), every message, and a state line every second around the
   presses. */
#define CMDT_MAX 200
static struct {
    short cmd;
    unsigned char state; /* 0 waiting, 1 held, 2 done */
    float t, d, t_on;
} g_cmdt[CMDT_MAX];
static int g_cmdt_n, g_cmdtest;
/* Test word "bindwatch" (port tool): every change of a command's "pressed" byte as the frame read it from the real
   devices (a key of the PC's keyboard included), in the car and at the monitor, with what it did that one can see: the
   race's message, the camera, the pause, the instant replay, the time scale (bindwatch_log). */
static int g_bindwatch;
static int g_cmdt_frames = -1; /* driving frames since the first getting in, -1 before */
static uint64_t g_cmdt_t0;
static float g_cmdt_now;
static unsigned char g_cmdt_used[CTL_COUNT], g_cmdt_prev_on[CTL_COUNT];
static float g_cmdt_prev_v[CTL_COUNT];

static void cmdt_add(int cmd, float t, float d) {
    if (cmd < 0 || g_cmdt_n >= CMDT_MAX) return;
    g_cmdt[g_cmdt_n].cmd = (short)cmd;
    g_cmdt[g_cmdt_n].t = t;
    g_cmdt[g_cmdt_n].d = d;
    g_cmdt[g_cmdt_n].state = 0;
    g_cmdt_used[cmd] = 1;
    g_cmdt_n++;
}

/* The items of one "cmd=" word, up to the first blank. */
static void cmdt_parse(const char *p) {
    float t = g_cmdt_n ? g_cmdt[g_cmdt_n - 1].t + 1.0f : 5.0f;
    while (*p > ' ') {
        char name[64], line[120];
        float d = 0;
        int k = 0, cmd;
        while (*p > ' ' && *p != ',' && *p != '@' && *p != '+' && k < (int)sizeof(name) - 1) name[k++] = *p++;
        name[k] = 0;
        if (*p == '@') t = (float)strtod(p + 1, (char **)&p);
        if (*p == '+') d = (float)strtod(p + 1, (char **)&p);
        while (*p > ' ' && *p != ',') p++;
        if (*p == ',') p++;
        cmd = controls_find(name);
        snprintf(line, sizeof(line), "cmd: test item \"%s\" = %s at %.2f s, held %.2f s", name, cmd >= 0 ? controls_name(cmd) : "UNKNOWN", t, d);
        log_line(line);
        cmdt_add(cmd, t, d);
        t += 1.0f;
    }
}

/* Test word "shots=t1,t2,..." (port tool): the screen written to <port dir>/shot_NN.tga at those times of the test (in
   seconds, counted as the cmd= presses are), for the pictures of a run (the headlights' at night). */
static float g_shot_t[16];
static int g_shot_n, g_shot_done;
/* Test word "menushots=f1,f2,..." (port tool, the showroom's pictures): with "page=", the screen written to
   <port dir>/menu_NN.tga at those frames of the menus held by the test (the pages open at frame 40); "veh=" then picks
   the series' car first (frame 30), so that the showroom shows it. */
static int g_menushot_f[16];
static int g_menushot_n, g_menushot_done;
/* Test word "vehs=A+B+C" (port tool, the showroom as a player goes through it): with "page=", the series' cars A, B, C
   picked in turn from frame 30, one every "vehstep=N" frames (120 without), so that the showroom loads each after the
   one before; menushots= takes the pictures. */
static char g_vehs[256];
static int g_vehstep = 120;
/* "skin=NAME" (port tool, with page= and veh=): that skin of the car picked at frame 30, chosen at frame 35. */
static char g_test_skin[64];

static void vehs_frame(int frame) {
    char name[64];
    const char *p = g_vehs;
    int i, k, at;
    if (!g_vehs[0] || frame < 30 || (frame - 30) % g_vehstep) return;
    at = (frame - 30) / g_vehstep;
    for (i = 0; i < at && p; i++) {
        p = strchr(p, '+');
        if (p) p++;
    }
    if (!p || !*p) return;
    for (k = 0; p[k] && p[k] != '+' && k + 1 < (int)sizeof(name); k++) name[k] = p[k];
    name[k] = 0;
    {
        char line[128];
        snprintf(line, sizeof(line), "vehs: car %d %s at frame %d: %s", at, name, frame, apps_test_vehicle(name) ? "picked" : "not found in the series");
        log_line(line);
    }
}

static void menushots_frame(int frame) {
    while (g_menushot_done < g_menushot_n && frame >= g_menushot_f[g_menushot_done]) {
        char path[PATH_CAP], line[PATH_CAP + 64];
        snprintf(path, sizeof(path), "%s/menu_%02d.tga", plat_port_dir(), g_menushot_done);
        glview_shot(path);
        snprintf(line, sizeof(line), "menushot %d at frame %d: %s", g_menushot_done, frame, path);
        log_line(line);
        g_menushot_done++;
    }
}
/* Test word "crewpics=a,b,..." (port tool, the animated crew, crew.h): the screen written to <port dir>/crew_NN.tga a
   seconds after the crew's service started (a plain number), after its release ("r" then the number), after the crew
   went away ("g" then the number) or after it was called ("c" then the number), on the session's clock as the crew saw it: the pittest stop starts on the wall clock,
   so its moments are not known in advance. With "crewpicsquit", the program ends 30 frames after the last one. */
static float g_crewpic_t[16];
static char g_crewpic_ref[16];
static int g_crewpic_n, g_crewpic_done, g_crewpic_quit;

/* Test word "raceshots=T0,DT,N" (port tool, the soft pieces' sequences): N pictures of the screen (<port dir>/race_NN.tga)
   from T0 seconds of the session's clock after the green, one every DT seconds of that clock (a run at any frame rate
   takes them at the same moments of the race). */
static float g_rshot_t0 = -1.0f, g_rshot_dt, g_rshot_green = -1.0f;
/* Test word "shotlogonly" (port tool): "raceshots", "shots" and "seqmenu" log their moments without reading the
   screen back (the pictures taken outside: Vita3K's window, where its read back without surface sync is black and the
   emulator sometimes stops after it). */
static int g_shot_log_only;
static int g_rshot_n, g_rshot_done;

static void raceshots_frame(void) {
    static int after;
    float t;
    /* The program ends 30 frames after the last picture. */
    if (g_rshot_t0 >= 0.0f && g_rshot_done >= g_rshot_n && ++after == 30) {
        log_line("raceshots: the last picture taken, the test ends");
        plat_exit();
    }
    if (g_rshot_t0 < 0.0f || g_rshot_done >= g_rshot_n || !race_active() || !race_green()) return;
    t = race_clock();
    if (g_rshot_green < 0.0f || t < g_rshot_green) g_rshot_green = t;
    if (t - g_rshot_green >= g_rshot_t0 + g_rshot_dt * (float)g_rshot_done) {
        char path[PATH_CAP], line[PATH_CAP + 64];
        snprintf(path, sizeof(path), "%s/race_%02d.tga", plat_port_dir(), g_rshot_done);
        if (!g_shot_log_only) glview_shot(path);
        snprintf(line, sizeof(line), "raceshot %d at %.2f s after the green: %s, view %s", g_rshot_done, t - g_rshot_green, path, race_camera_name());
        log_line(line);
        g_rshot_done++;
    }
}

static void cmdt_read(const char *text) {
    const char *t;
    g_shot_log_only = strstr(text, "shotlogonly") != 0;
    t = strstr(text, "raceshots=");
    if (t) {
        float a = -1.0f, b = 0.1f;
        int n = 0;
        if (sscanf(t + 10, "%f,%f,%d", &a, &b, &n) == 3 && a >= 0.0f && n > 0) {
            g_rshot_t0 = a;
            g_rshot_dt = b;
            g_rshot_n = n > 99 ? 99 : n;
        }
    }
    for (t = strstr(text, "cmd="); t; t = strstr(t + 4, "cmd=")) {
        if (t == text || t[-1] <= ' ') cmdt_parse(t + 4);
    }
    t = strstr(text, "shots=");
    /* (Not the end of "raceshots=".) */
    while (t && t != text && t[-1] > ' ') t = strstr(t + 6, "shots=");
    if (t) {
        const char *p = t + 6;
        while (*p > ' ' && g_shot_n < (int)(sizeof(g_shot_t) / sizeof(g_shot_t[0]))) {
            char *end;
            float v = (float)strtod(p, &end);
            if (end == p) break;
            g_shot_t[g_shot_n++] = v;
            p = *end == ',' ? end + 1 : end;
        }
    }
    t = strstr(text, "spinyaw=");
    if (t) spin_test_yaw((float)atof(t + 8));
    t = strstr(text, "wtscript=");
    if (t) {
        char name[96];
        int k = 0;
        for (t += 9; *t > ' ' && k + 1 < (int)sizeof(name); t++) name[k++] = *t;
        name[k] = 0;
        cartool_script(name);
    }
    t = strstr(text, "menushots=");
    if (t) {
        const char *p = t + 10;
        while (*p > ' ' && g_menushot_n < (int)(sizeof(g_menushot_f) / sizeof(g_menushot_f[0]))) {
            char *end;
            long v = strtol(p, &end, 10);
            if (end == p) break;
            g_menushot_f[g_menushot_n++] = (int)v;
            p = *end == ',' ? end + 1 : end;
        }
    }
    t = strstr(text, "crewpics=");
    if (t) {
        const char *p = t + 9;
        while (*p > ' ' && g_crewpic_n < (int)(sizeof(g_crewpic_t) / sizeof(g_crewpic_t[0]))) {
            char *end;
            char ref = *p == 'r' || *p == 'g' || *p == 'c' ? *p++ : 't';
            float v = (float)strtod(p, &end);
            if (end == p) break;
            g_crewpic_ref[g_crewpic_n] = ref;
            g_crewpic_t[g_crewpic_n++] = v;
            p = *end == ',' ? end + 1 : end;
        }
        g_crewpic_quit = strstr(text, "crewpicsquit") ? 1 : 0;
    }
    if (strstr(text, "pausetest")) {
        cmdt_add(CTL_PAUSE, 20.0f, 0);
        cmdt_add(CTL_PAUSE, 25.0f, 0);
    }
    if (strstr(text, "timeacc")) {
        cmdt_add(CTL_TIME_ACCELERATION, 20.0f, 0);
        cmdt_add(CTL_TIME_ACCELERATION, 40.0f, 0);
    }
    g_cmdtest = strstr(text, "cmdtest") != 0;
    g_bindwatch = strstr(text, "bindwatch") != 0;
}

/* "cmdtest", at the first getting in (the bindings are read): every command bound to nothing, in the file's order. */
static void cmdt_all_unbound(void) {
    int c;
    float t = 10.0f;
    char line[96];
    for (c = 0; c < CTL_COUNT; c++) {
        if (controls_assigned(c)) continue;
        cmdt_add(c, t, 0);
        if (c == CTL_PAUSE || c == CTL_TIME_ACCELERATION) cmdt_add(c, t + 0.25f, 0);
        t += 0.5f;
    }
    snprintf(line, sizeof(line), "cmd: cmdtest, %d presses from 10 s to %.1f s", g_cmdt_n, t);
    log_line(line);
}

/* "crewpics=": the picture due now, in the car (cmdtest_frame) or at the monitor (the frame's loop: a stop left by
   Escape, "A stop that ends early"). */
static void crewpics_frame(void) {
    if (g_crewpic_done < g_crewpic_n) {
        float ct[5], at;
        int have = crew_test_clock(0, ct);
        char ref = g_crewpic_ref[g_crewpic_done];
        int base = ref == 'r' ? 2 : ref == 'g' ? 3 : ref == 'c' ? 4 : 1;
        at = ((have >> base) & 1) ? ct[base] + g_crewpic_t[g_crewpic_done] : -1.0f;
        if (at >= 0.0f && (have & 1) && ct[0] >= at) {
            char path[PATH_CAP], line[PATH_CAP + 96];
            snprintf(path, sizeof(path), "%s/crew_%02d.tga", plat_port_dir(), g_crewpic_done);
            glview_shot(path);
            snprintf(line, sizeof(line), "crewpic %d at %.2f s (%c%+.2f): %s, view %s", g_crewpic_done, ct[0], ref, g_crewpic_t[g_crewpic_done], path,
                     race_camera_name());
            log_line(line);
            g_crewpic_done++;
        }
    } else if (g_crewpic_quit && g_crewpic_n && ++g_crewpic_quit > 30) {
        log_line("crewpics: the last picture taken, the test ends (crewpicsquit)");
        plat_exit();
    }
}

/* Before the frame's reading: the time of the test, and each command held or let go. */
static void cmdtest_frame(void) {
    float held[CTL_COUNT];
    int i, c;
    crewpics_frame();
    if (!g_cmdt_n && !g_cmdtest && !g_shot_n) return;
    if (g_cmdt_frames < 0) {
        g_cmdt_frames = 0;
        g_cmdt_t0 = thread_now_us();
        if (g_cmdtest) cmdt_all_unbound();
    }
    g_cmdt_now = g_fixed_steps > 0 ? (float)g_cmdt_frames / 60.0f : (float)(thread_now_us() - g_cmdt_t0) / 1e6f;
    g_cmdt_frames++;
    while (g_shot_done < g_shot_n && g_cmdt_now >= g_shot_t[g_shot_done]) {
        char path[PATH_CAP], line[PATH_CAP + 64];
        snprintf(path, sizeof(path), "%s/shot_%02d.tga", plat_port_dir(), g_shot_done);
        if (!g_shot_log_only) glview_shot(path);
        snprintf(line, sizeof(line), "shot %d at %.2f s: %s, view %s", g_shot_done, g_cmdt_now, path, race_camera_name());
        log_line(line);
        g_shot_done++;
    }
    memset(held, 0, sizeof(held));
    for (i = 0; i < g_cmdt_n; i++) {
        if (g_cmdt[i].state == 0 && g_cmdt_now >= g_cmdt[i].t) {
            g_cmdt[i].state = 1;
            g_cmdt[i].t_on = g_cmdt_now;
        } else if (g_cmdt[i].state == 1 && (g_cmdt[i].d <= 0 || g_cmdt_now >= g_cmdt[i].t_on + g_cmdt[i].d)) {
            g_cmdt[i].state = 2;
        }
        if (g_cmdt[i].state == 1) held[g_cmdt[i].cmd] = 1.0f;
    }
    for (c = 0; c < CTL_COUNT; c++) {
        if (g_cmdt_used[c]) controls_test_hold(c, held[c]);
    }
}

/* After the reading: every change of a tested command's value or "pressed" byte. */
static void cmdtest_log(const ControlState *cs) {
    int c;
    if (!g_cmdt_n) return;
    for (c = 0; c < CTL_COUNT; c++) {
        char line[200];
        if (!g_cmdt_used[c] || (cs->value[c] == g_cmdt_prev_v[c] && cs->pressed[c] == g_cmdt_prev_on[c])) continue;
        snprintf(line, sizeof(line), "cmd: t %.2f %s (file %d, internal %d, mode %d) value %.2f pressed %d", g_cmdt_now, controls_name(c), c,
                 controls_internal(c), controls_mode(c), cs->value[c], cs->pressed[c]);
        log_line(line);
        g_cmdt_prev_v[c] = cs->value[c];
        g_cmdt_prev_on[c] = cs->pressed[c];
    }
}

/* "bindwatch": after a frame's reading (in the car, at the monitor), each change of a "pressed" byte, then each change
   of what the commands show: the message, the camera, the pause, the instant replay, the time scale. */
static void bindwatch_log(const ControlState *cs, const char *where) {
    static unsigned char prev[CTL_COUNT];
    static char said[160], view[48], watch[64];
    static int paused = -1, instant = -1, driving = -1;
    static float scale = -1.0f;
    static uint64_t t0;
    char line[600], note[240], *cut;
    float t;
    int c;
    if (!g_bindwatch) return;
    if (!t0) t0 = thread_now_us();
    t = (float)(thread_now_us() - t0) / 1e6f;
    for (c = 0; c < CTL_COUNT; c++) {
        if (cs->pressed[c] == prev[c]) continue;
        prev[c] = cs->pressed[c];
        snprintf(line, sizeof(line), "bindwatch: %.2f %s %s (file %d, mode %d) pressed %d value %.2f", (double)t, where, controls_name(c), c,
                 controls_mode(c), cs->pressed[c], (double)cs->value[c]);
        log_line(line);
    }
    if (!race_active()) return;
    /* The watched car and the free view's switch (the note's head, before the free view's angles). */
    race_camera_note(note, sizeof(note));
    cut = strstr(note, " (pitch");
    if (cut) *cut = 0;
    if (race_driving() != driving || race_paused() != paused || race_instant_active() != instant || race_time_acc() != scale ||
        strcmp(view, race_camera_name()) != 0 || strcmp(watch, note) != 0) {
        driving = race_driving();
        paused = race_paused();
        instant = race_instant_active();
        scale = race_time_acc();
        str_copy(view, sizeof(view), race_camera_name());
        str_copy(watch, sizeof(watch), note);
        snprintf(line, sizeof(line), "bindwatch: %.2f state %s, camera %s, paused %d, instant replay %d, time scale %g, session clock %.2f, %s", (double)t,
                 driving ? "in the car" : "at the monitor", view, paused, instant, (double)scale, (double)race_clock(), watch);
        log_line(line);
    }
    if (strcmp(race_message(), said) != 0) {
        str_copy(said, sizeof(said), race_message());
        if (said[0]) {
            snprintf(line, sizeof(line), "bindwatch: %.2f message \"%s\"", (double)t, said);
            log_line(line);
        }
    }
}

/* Around the presses: every message the race says, and every second the session's clock, the pause, the scale and the
   steps of the frame. */
static void cmdtest_state(float scale, int steps) {
    static char said[160];
    static int last_sec = -1000;
    float first = 1e9f, last = -1e9f;
    int i, sec;
    char line[600], clock[32];
    if (!g_cmdt_n) return;
    if (strcmp(race_message(), said) != 0) {
        str_copy(said, sizeof(said), race_message());
        if (said[0]) {
            snprintf(line, sizeof(line), "cmd: t %.2f message \"%s\"", g_cmdt_now, said);
            log_line(line);
        }
    }
    for (i = 0; i < g_cmdt_n; i++) {
        if (g_cmdt[i].t < first) first = g_cmdt[i].t;
        if (g_cmdt[i].t + g_cmdt[i].d > last) last = g_cmdt[i].t + g_cmdt[i].d;
    }
    sec = (int)floorf(g_cmdt_now);
    if (sec == last_sec || g_cmdt_now < first - 3.0f || g_cmdt_now > last + 10.0f) return;
    last_sec = sec;
    race_session_clock(clock, sizeof(clock));
    {
        char cam[240];
        const char *box[4];
        int box_sel = 0;
        race_camera_note(cam, sizeof(cam));
        snprintf(line, sizeof(line),
                 "cmd state: t %.2f, game clock %.3f s, monitor \"%s\", paused %d, PAUSED shown %d, time scale %g, frame scale %g, steps %d, "
                 "camera %s, %.1f km/h, headlights %d, limiter %d, in the lane %d, menu of Escape %d; %s",
                 g_cmdt_now, race_clock(), clock, race_paused(), hud_message_find("PAUSED"), race_time_acc(), scale, steps, race_camera_name(),
                 race_speed_kph(), race_headlights_shown(), race_limiter(), race_in_pits(), race_exit_menu(box, 4, &box_sel) > 0, cam);
    }
    log_line(line);
}

/* The once-a-frame commands against the frame's steps (spec_commandes 1.3, 1.4; PORTING "Commands of a frame without a
   step"). The game runs its world loop at every frame: the commands read once a frame (modes 0 and 1: cameras,
   headlights, Speed Limiter, Pit Request, Ignition, Starter, Restart Race, the aids...) act at every frame (sub_461870
   at the head of the world loop); the port's act on the frame's first step. A frame that runs no step keeps them for
   the next frame that runs one: the simulation has not moved meanwhile, so they act on the same state, a step later at
   most. A paused frame gives those frames' cameras to race_paused_input and drops the rest. The commands the player's
   step reads (pedals, steering, paddles, Neutral, the direct gears, TC Override, Launch Control) are the input layer's,
   step by step (stepin.h): a frame without a step gives them to the passes its game time holds. */
static struct {
    int any;        /* pend holds commands */
    RaceInput pend; /* the once-a-frame commands of the frames without a step */
} g_stepcmd;

static void step_commands(RaceInput *in, int steps, float scale) {
    int c;
    if (steps > 0 || scale <= 0) {
        RaceInput *p = &g_stepcmd.pend;
        if (!g_stepcmd.any) return;
        in->driving_cameras |= p->driving_cameras;
        in->onboard_cameras |= p->onboard_cameras;
        in->swingman_camera |= p->swingman_camera;
        in->tracking_cameras |= p->tracking_cameras;
        in->spectator_cameras |= p->spectator_cameras;
        in->headlights |= p->headlights;
        in->speed_limiter |= p->speed_limiter;
        in->reset |= p->reset;
        in->pit_request |= p->pit_request;
        in->starter |= p->starter;
        in->ignition |= p->ignition;
        if (in->select_gear == PHYS_NO_GEAR) in->select_gear = p->select_gear;
        if (!in->shift) in->shift = p->shift;
        for (c = 0; c < RACE_COMMANDS; c++) {
            if (controls_mode(c) != CTL_MODE_HOLD && !race_frame_command(c)) in->cmd_on[c] |= p->cmd_on[c];
        }
        g_stepcmd.any = 0;
        return;
    }
    {
        RaceInput *p = &g_stepcmd.pend;
        if (!g_stepcmd.any) {
            memset(p, 0, sizeof(*p));
            p->select_gear = PHYS_NO_GEAR;
        }
        p->driving_cameras |= in->driving_cameras;
        p->onboard_cameras |= in->onboard_cameras;
        p->swingman_camera |= in->swingman_camera;
        p->tracking_cameras |= in->tracking_cameras;
        p->spectator_cameras |= in->spectator_cameras;
        p->headlights |= in->headlights;
        p->speed_limiter |= in->speed_limiter;
        p->reset |= in->reset;
        p->pit_request |= in->pit_request;
        p->starter |= in->starter;
        p->ignition |= in->ignition;
        if (in->select_gear != PHYS_NO_GEAR) p->select_gear = in->select_gear;
        if (in->shift) p->shift = in->shift;
        for (c = 0; c < RACE_COMMANDS; c++) {
            /* Not those race_commands_frame took at this frame already (the aids, the camera manager's presses). */
            if (controls_mode(c) != CTL_MODE_HOLD && !race_frame_command(c)) p->cmd_on[c] |= in->cmd_on[c];
        }
        g_stepcmd.any = 1;
    }
}

/* Out of the car: nothing kept for the next one (the game's player object, made again with its car), the input layer
   at rest. */
static void step_commands_reset(void) {
    memset(&g_stepcmd, 0, sizeof(g_stepcmd));
    stepin_reset();
}

/* The game time the player's steps have reached (s): every step of 1/60 s adds to it (stepin.h). */
static double g_phys_time;

/* The pad's steering column (port choice ~Pad FFB Steering, padsteer.h; PORTING "The pad's steering by the force
   feedback"): on when the choice is, the controller file's force feedback is the game's rumble pad (FFB Device Type 3,
   "Game Pad", the force feedback page's choice for a pad) and the steering is one axis of a controller; never
   otherwise (a wheel: FFB Device Type 1). Said in the log when that changes. Test word "padlog" (or "padlog=N"): the
   column's state every 30 (N) frames while it drives. */
static int g_padlog, g_pad_was = -1;

static int pad_steering(void) {
    int on = stepin_pad_gate();
    if (on != g_pad_was) {
        char line[200];
        snprintf(line, sizeof(line), "padsteer: the pad's steering column %s (~Pad FFB Steering %d, FFB Device Type %d, the steering %s)", on ? "on" : "off",
                 port_on(PORT_PAD_FFB_STEERING), (int)settings_value("FFB Device Type", 0.0f),
                 controls_steer_one_axis() ? "one axis of a controller" : "not one axis of a controller");
        log_line(line);
        g_pad_was = on;
    }
    return on;
}

static void pad_log_frame(void) {
    static int n;
    PadSteer p;
    char line[260];
    if (!g_padlog || ++n % g_padlog != 0 || !stepin_pad(&p)) return;
    snprintf(line, sizeof(line),
             "padsteer: t %.2f u %.4f rate %.3f car %.4f stiffness %.3f hands %.4f yaw %.4f cut %.3f use %.3f room %.4f limit %.4f R %.2f power "
             "steering %.3f",
             race_clock(), p.u, p.v, p.q, p.k, p.hands, p.gyro, p.cut, p.use, p.room, p.limit, p.ref, p.ps);
    log_line(line);
}

/* The frame's reading for the player's steps (stepin.h): the 19 commands of the step, the analog values through the
   game's Analog Control Filter (one update a frame), a test word's forced commands, the controller file's keys the step
   reads; the game clock at the end of the frame's time and the real time it was set at. */
static void stepin_record(const ControlState *cs, const RaceInput *in, double clock, uint64_t real_us, float dt) {
    StepInFrame f;
    float flt[CTL_FILTERS];
    int i;
    memset(&f, 0, sizeof(f));
    f.clock = clock;
    f.real = (double)real_us * 1e-6;
    f.dt = dt;
    for (i = 0; i < SI_COUNT; i++) {
        int c = stepin_command(i);
        f.value[i] = cs->value[c];
        f.pressed[i] = cs->pressed[c];
        f.axis[i] = (unsigned char)controls_is_axis(c);
    }
    flt[CTL_FILTER_THROTTLE] = cs->value[CTL_ACCELERATE];
    flt[CTL_FILTER_BRAKE] = cs->value[CTL_BRAKE];
    flt[CTL_FILTER_HANDBRAKE] = cs->value[CTL_HANDBRAKE];
    flt[CTL_FILTER_STEER] = cs->value[CTL_STEER_RIGHT] - cs->value[CTL_STEER_LEFT];
    flt[CTL_FILTER_CLUTCH] = cs->value[CTL_CLUTCH];
    controls_analog_filter(flt);
    f.analog[SI_A_STEER] = flt[CTL_FILTER_STEER];
    f.analog[SI_A_THROTTLE] = flt[CTL_FILTER_THROTTLE];
    f.analog[SI_A_BRAKE] = flt[CTL_FILTER_BRAKE];
    f.analog[SI_A_HANDBRAKE] = flt[CTL_FILTER_HANDBRAKE];
    f.analog[SI_A_CLUTCH] = flt[CTL_FILTER_CLUTCH];
    if (in->forced) {
        f.forced = 1;
        f.forced_v[0] = in->steer;
        f.forced_v[1] = in->throttle;
        f.forced_v[2] = in->brake;
        f.forced_v[3] = in->handbrake;
    }
    f.weighted = settings_value("Keyboard Weighted", 0) > 0.5f;
    f.damping = settings_value("Keyboard Damping", 1.6f);
    f.k_steer = settings_value("Keyboard Steering", 0.2f);
    f.k_throttle = settings_value("Keyboard Throttle", 0.5f);
    f.k_brake = settings_value("Keyboard Brake", 0.5f);
    f.k_clutch = settings_value("Keyboard Clutch", 0.2f);
    f.gear_hold = settings_value("Gear Select Button Hold", 1.0f) > 0.5f;
    f.gears_bound = (unsigned char)controls_gears_assigned();
    f.neutral_bound = (unsigned char)controls_assigned(CTL_NEUTRAL);
    f.alt_neutral = settings_value("Alternate Neutral Activation", 0.0f) > 0.5f;
    f.fixed_rate = settings_value("Fixed Rate Inputs", 1.0f) > 0.5f && !port_on(PORT_FRAME_INPUTS);
    f.filter_mask = (int)settings_value("Analog Control Filter", 0.0f);
    f.filter_n = (int)settings_value("Filter Samples", 3.0f);
    f.pad = (unsigned char)pad_steering();
    if (f.pad) {
        float k = port_value(PORT_PAD_STICK_FORCE), b = port_value(PORT_PAD_FEEDBACK);
        f.pad_set.force = k < 0.5f ? 0.5f : k > 2.0f ? 2.0f : k;
        f.pad_set.feedback = b < 0.25f ? 0.25f : b > 2.0f ? 2.0f : b;
        f.pad_set.damper = settings_value("FFB steer damper coefficient", 0.1f);
        {
            float g = port_value(PORT_PAD_GRIP_LIMIT);
            f.pad_set.grip = g < 0 ? 0.0f : g > 1.0f ? 1.0f : g;
        }
        /* the car's rotation (no wheel bounds it: steering.h) and its power steering, as a wheel's force feedback takes it */
        f.pad_rotation = steering_drawn_rotation();
        steering_power(&f.pad_ps_assist, &f.pad_ps_speed);
    }
    stepin_frame(&f);
    pad_log_frame();
    /* The thread of Fixed Rate Inputs runs while the frame asks for it, on the game's path, where the platform can read
       its controllers off the main thread. */
    stepin_thread_update(f.fixed_rate && controls_game_pairs() && plat_joy_can_sample());
}

/* The frame's commands for the car (RaceInput) from the controls' reading: the 133 commands' values and presses,
   the looks, the cameras and the car's once-a-frame commands. A driving frame (drive_frame) and a frame of the box of
   Escape (exit_menu_frame: the session paused under it, the game's world loop still running) read them alike. */
static void car_input(const PlatPad *pad, const ControlState *cs, RaceInput *in) {
    float rx = ((int)pad->rx - 128) / 127.0f;
    float ry = ((int)pad->ry - 128) / 127.0f;
    int c;
    memset(in, 0, sizeof(*in));
    for (c = 0; c < CTL_COUNT; c++) {
        in->cmd_value[c] = cs->value[c];
        in->cmd_on[c] = cs->pressed[c];
    }
    if (rx > -0.15f && rx < 0.15f) rx = 0;
    if (ry > -0.15f && ry < 0.15f) ry = 0;
    /* The pedals, the steering, the paddles, Neutral, the direct gears and the clutch reach the player's steps through
       the input layer (stepin.h, stepin_record below); a test word that drives the car sets them here (forced). */
    in->look_x = rx;
    in->look_y = -ry;
    /* The keyboard's left Shift (DIK 42), a fixed key of the game: the seat commands move the mirror. */
    in->lshift = (unsigned char)(controls_key_held(42) || g_mirroradj);
    {
        /* The keyboard's Space (DIK 57), a fixed key of the game: "Press SPACE To Skip Formation Lap" (sub_48B200), at
           its press; the Vita, without a keyboard: the rear touch pad (port choice ~Skip Formation Pad). */
        static unsigned char was;
        int now = controls_key_held(57) || (port_on(PORT_SKIP_FORMATION_PAD) && (pad->buttons & PLAT_BTN_REAR_TOUCH));
        in->space = (unsigned char)(now && !was);
        was = (unsigned char)now;
    }
    {
        /* The mouse's move since the frame before (the free view's; nothing on the Vita). */
        static int mx, my, have;
        PlatMouse m;
        plat_mouse(&m);
        if (m.present && have) {
            in->mouse_dx = m.x - mx;
            in->mouse_dy = m.y - my;
        }
        mx = m.x;
        my = m.y;
        have = m.present;
    }
    /* Rear Look and the glances (Look Left / Right / Up / Down / Roll Left / Right, spec_reglages C.2): by default
       Rear Look and Look Left / Right are the right stick pushed past half way, whose smaller pushes are the free
       look; a look held replaces the free one. A stick look counts as pressed past half way. With Alternate Rearlook
       Activation (controller file, 1 by default), Look Left and Look Right held together are Rear Look (spec_commandes
       9); the port's default sticks cannot hold both. */
    if (cs->value[CTL_REAR_LOOK] > 0.5f ||
        (settings_value("Alternate Rearlook Activation", 1.0f) > 0.5f && cs->value[CTL_LOOK_LEFT] > 0.5f && cs->value[CTL_LOOK_RIGHT] > 0.5f))
        in->look_yaw = 3.14159f;
    {
        static const int looks[6] = {CTL_LOOK_LEFT, CTL_LOOK_RIGHT, CTL_LOOK_UP, CTL_LOOK_DOWN, CTL_LOOK_ROLL_LEFT, CTL_LOOK_ROLL_RIGHT};
        int k, any = 0;
        /* The game's glances take the commands' values (sub_4390B0): a look on an axis turns the head in proportion. On
           the Vita's path the right stick's smaller pushes are the port's free look: a look counts there past half way. */
        int game = controls_game_pairs();
        for (k = 0; k < 6; k++) {
            in->look[k] = game ? cs->value[looks[k]] : cs->value[looks[k]] > 0.5f ? 1.0f : 0.0f;
            any |= in->look[k] > 0.5f;
        }
        if (in->look_yaw != 0.0f || any || cs->value[CTL_SWINGMAN_CAMERA] > 0.5f) in->look_x = in->look_y = 0;
    }
    in->driving_cameras = cs->pressed[CTL_DRIVING_CAMERAS];
    in->swingman_camera = cs->pressed[CTL_SWINGMAN_CAMERA];
    in->onboard_cameras = cs->pressed[CTL_ONBOARD_CAMERAS];
    in->tracking_cameras = cs->pressed[CTL_TRACKING_CAMERAS];
    in->spectator_cameras = cs->pressed[CTL_SPECTATOR_CAMERAS];
    in->headlights = cs->pressed[CTL_HEADLIGHTS];
    in->speed_limiter = cs->pressed[CTL_SPEED_LIMITER];
    in->reset = cs->pressed[CTL_RESTART_RACE];
    /* Shift Up / Down, Neutral and the direct gears: held commands whose step makes its own requests (stepin.h); shift and
       select_gear carry the port's test words' requests only. */
    in->shift = 0;
    in->select_gear = PHYS_NO_GEAR;
    in->pit_request = cs->pressed[CTL_PIT_REQUEST];
    in->starter = cs->pressed[CTL_STARTER];
    in->ignition = cs->pressed[CTL_IGNITION];
}

/* The menu of Escape over a multiplayer session that goes on (sub_4BD440 pauses only off the network; the game's session
   loop runs the world and the vehicles with the box open): drawn over the frame drive_frame drew. */
static void exit_box_over(void) {
    const char *labels[4];
    int sel = 0, n = race_exit_menu(labels, 4, &sel);
    if (n <= 0) return;
    if (!port_on(PORT_EXIT_BOX_KEYS)) {
        PlatMouse m;
        plat_mouse(&m);
        sel = m.present && m.inside ? hud_exit_menu_line(labels, n, SCREEN_W, SCREEN_H, (float)m.x, (float)m.y) : -1;
    }
    hud_exit_menu(labels, n, sel, SCREEN_W, SCREEN_H);
}

static void drive_frame(const PlatPad *pad) {
    static HoldKey dec = {-1.0f, 0}, inc = {-1.0f, 0};
    static uint64_t prev_hud;
    uint64_t frame_real = 0;
    float frame_game = 0, acc_left = 0;
    RaceInput in;
    ControlState cs;
    HudInput hi;
    float hud_dt, scale;
    /* The steps' workers (stage E, simthread.h), set while no step runs; the player's tyres on them (physics.h). */
    sim_workers_set((int)port_value(PORT_SIMULATION_WORKERS));
    tyre_lanes_set();
    /* The test word "cmd=" holds its commands for this frame, then every command is read as the game reads it. */
    cmdtest_frame();
    raceshots_frame();
    controls_read(pad, &cs);
    g_cmd_read_us += controls_read_us();
    cmdtest_log(&cs);
    bindwatch_log(&cs, "car");
    gearlog_frame(&cs, g_gearlog_steps);
    /* The main loop's commands, Pause and Time Acceleration, then the frame's time scale. */
    main_commands(&cs);
    scale = race_frame_scale();
    car_input(pad, &cs, &in);
    {
        /* HUD commands of the controller file; the pit menu keys reach the race through the MFD's pit page. */
        static const int page_ctl[7] = {CTL_STANDARD_DISPLAY, CTL_STANDINGS_DISPLAY, CTL_PIT_DISPLAY, CTL_DRIVING_AIDS,
                                        CTL_VEHICLE_STATUS, CTL_EXTRA_INFO, CTL_RACE_INFO};
        uint64_t now = thread_now_us();
        int k;
        hud_dt = prev_hud ? (float)(now - prev_hud) / 1e6f : 1.0f / 60.0f;
        if (hud_dt > 0.1f) hud_dt = 0.1f;
        prev_hud = now;
        memset(&hi, 0, sizeof(hi));
        hi.page_key = -1;
        hi.display_mode = cs.pressed[CTL_DISPLAY_MODE];
        hi.toggle_stats = cs.pressed[CTL_TOGGLE_STATS];
        hi.toggle_tach = cs.pressed[CTL_TOGGLE_TACH];
        hi.toggle_mfd = cs.pressed[CTL_CYCLE_MFD];
        hi.toggle_labels = cs.pressed[CTL_VEHICLE_LABELS];
        hi.toggle_overlays = cs.pressed[CTL_TOGGLE_OVERLAYS];
        /* "Vehicle Status" opens the aids page and "Driving Aids" the status page, as in the game (spec_hud 6). */
        for (k = 0; k < 7 && hi.page_key < 0; k++) {
            if (cs.pressed[page_ctl[k]]) hi.page_key = k;
        }
        hi.menu_up = cs.pressed[CTL_PIT_MENU_UP];
        hi.menu_down = cs.pressed[CTL_PIT_MENU_DOWN];
        hold_key(&dec, cs.value[CTL_PIT_MENU_DEC], hud_dt, &hi.menu_dec, &hi.page_step, -1);
        hold_key(&inc, cs.value[CTL_PIT_MENU_INC], hud_dt, &hi.menu_inc, &hi.page_step, 1);
        hudtest_step(&hi, &in);
        fxdrive_step(&in);
        limitdrive_step(&in);
        walldrive_step(&in);
        cartool_input(&in);
        geardrive_step(&in);
        if (g_mppilot > 0 && !g_mppitswap_on) race_test_pilot(g_mppilot, g_mppilot_slot, &in);
        ffbdrive_step(&in);
        pitdrive_step(&in);
        lanefollow_step(&in);
        putwp_step();
        fuelat_step();
        {
            /* test word "padline": its driver's gear changes (inputtest.h) */
            int gs = inputtest_shift();
            if (gs) in.shift = gs;
        }
        if (g_soundrec_s > 0 && race_driving()) {
            char rec[PATH_CAP];
            snprintf(rec, sizeof(rec), "%s/soundrec.wav", plat_port_dir());
            audio_test_record(rec, g_soundrec_s);
            g_soundrec_s = 0;
        }
        lcdtest_drive(&hi);
        if (g_pittest_page == 1) {
            settings_put("HUD MFD", 1);
            hi.page_key = 3;
            g_pittest_page = 2;
        }
    }
    /* Instant Replay (spec_replay 5.1): the command starts it, again ends it; meanwhile the replay keys drive it. */
    if (cs.pressed[CTL_INSTANT_REPLAY]) race_instant_replay();
    replaytest_step();
    softreplay_frame();
    if (race_instant_active() && !g_replaytest && g_srp_cmd < 0) replay_keys(pad->buttons);
    uint64_t perf_t0 = thread_now_us(), perf_t1, perf_t2, perf_t3;
    uint64_t perf_main_steps = 0, perf_sim = 0, perf_wait = 0, perf_log = 0, perf_wait_early = 0;
    int perf_steps = 0, par;
    {
        /* The frame's steps by the game's clock (frame_clock, the monitor's too); button presses act on the first step
           only. */
        float frame;
        perf_steps = frame_clock(scale, &frame_real, &frame, &frame_game, &acc_left);
        track_detail_frame(frame);
    }
    {
        /* The steps' gear requests from the held bytes, and the once-a-frame commands of frames without a step (their
           cost counted with the commands' reading: "cmd timeacc: ... commands read in"). */
        uint64_t t0 = thread_now_us();
        g_phys_time += (double)perf_steps / 60.0;
        g_clock_steps += perf_steps;
        stepin_record(&cs, &in, g_phys_time + acc_left, frame_real, frame_game);
        stepin_steps(g_phys_time, perf_steps);
        step_commands(&in, perf_steps, scale);
        g_cmd_read_us += thread_now_us() - t0;
    }
    /* A paused session (spec_commandes 11.2): "PAUSED" stays shown; no step runs, the camera commands and the looks of
       the frame are taken on this thread before the views are prepared. */
    {
        /* (Out of the steps' measure: a serial frame times them from perf_t0.) */
        uint64_t t0 = thread_now_us();
        race_pause_frame();
        /* The cameras' manager runs on the frame's real time (with "steps=N", a test, the frames' own 1/60 s each). */
        race_commands_frame(&in, g_fixed_steps > 0 ? (float)g_fixed_steps / 60.0f : hud_dt);
        if (scale <= 0) race_paused_input(&in);
        g_cmd_steps += perf_steps;
        g_gearlog_steps = perf_steps;
        if (perf_steps > g_cmd_most_steps) g_cmd_most_steps = perf_steps;
        if (scale <= 0) g_cmd_paused_frames++;
        cmdtest_state(scale, perf_steps);
        perf_t0 += thread_now_us() - t0;
    }
    /* The frame's steps beside its drawing ("Simulation on several cores" in PORTING.md): while no step runs, the
       views are prepared from the state the last frame left and the HUD reads that same state, its 2D drawing only
       noted (glview_record_2d); the steps then run on core 1 while core 0 draws the views, draws the HUD noted over
       them and swaps (the wait for the GPU and the screen included). A frame that cannot (a replay, the Restart Race
       command, the first driving frame) runs as before: the steps, then the drawing. */
    par = g_par_mode && g_par_drawn && port_on(PORT_SIMULATION_THREADS) && race_parallel_ok(&in);
    if (par) {
        uint64_t t0 = thread_now_us(), t1, t2, t2h, t3, t4, t5;
        /* The game draws every vehicle carried to its frame's game clock (sub_5A6500): the views read the state the last
           frame's steps left, short of that frame's clock by what it left unstepped. */
        race_set_display_lead(g_shown_lead_prev);
        race_offscreen_prepare();
        t1 = thread_now_us();
        race_draw_prepare(0, 0, SCREEN_W, SCREEN_H, 0);
        t2 = thread_now_us();
        glview_record_2d(1);
        /* the wiper tool shows the car alone: no HUD, no message */
        if (!cartool_on()) hud_frame(&hi, hud_dt, hud_camera_ok() && !(track_gpu_test() & 16), SCREEN_W, SCREEN_H);
        glview_record_2d(0);
        t2h = thread_now_us();
        prof_add(PROF_HUD, t2h - t2);
        /* The steps' own readers of the drawn poses (effects, cameras): this frame's clock. */
        race_set_display_lead(acc_left);
        sim_batch_start(&in, perf_steps);
        race_offscreen_execute();
        t3 = thread_now_us();
        prof_add(PROF_OFFSCREEN, t1 - t0 + t3 - t2h);
        glview_begin();
        t4 = thread_now_us();
        race_draw_execute();
        race_virtual_mirrors();
        rec_frame();
        race_test_carlog_frame();
        t5 = thread_now_us();
        prof_add(PROF_DRAW, t2 - t1 + t5 - t4);
        if (g_draw_slow_us > 0) {
            thread_sleep_us((unsigned)g_draw_slow_us);
            t5 = thread_now_us();
        }
        if (g_swap_serial) {
            /* Test word "oldswap": the wait for the steps before the HUD's drawing and the swap, as before. */
            sim_window_done();
            sim_stats_add_window(t5 - t2h);
            perf_sim = sim_batch_wait();
            perf_wait_early = thread_now_us() - t5;
            t5 += perf_wait_early;
        }
        glview_replay_2d();
        prof_add(PROF_HUD, thread_now_us() - t5);
        drone_draw();
        cartool_frame();
        fps_text();
        perf_t2 = thread_now_us();
        trace_stage('c');
        /* Max Framerate before the frame is presented (display.h; nothing on the Vita), counted with the swap. */
        display_limit();
        glview_swap();
        trace_stage('d');
        if (g_swap_slow_us > 0) thread_sleep_us((unsigned)g_swap_slow_us);
        perf_t3 = thread_now_us();
        /* The lines of the last block of measures, written while the steps run. */
        log_release();
        perf_log = thread_now_us() - perf_t3;
        if (!g_swap_serial) {
            sim_window_done();
            sim_stats_add_window(perf_t3 + perf_log - t2h);
            perf_wait = thread_now_us();
            perf_sim = sim_batch_wait();
            perf_wait = thread_now_us() - perf_wait;
        }
        perf_t1 = t0;
        race_simlog_take(log_line);
        sound_test_take(log_line);
        if (audio_test_record_done()) log_line("soundrec: the recording is written (soundrec.wav)");
    } else {
        race_set_display_lead(acc_left);
        race_run_steps(&in, perf_steps);
        sim_stats_add_serial();
        perf_t1 = thread_now_us();
        perf_main_steps = perf_t1 - perf_t0;
        race_offscreen();
        prof_add(PROF_OFFSCREEN, thread_now_us() - perf_t1);
        glview_begin();
        {
            uint64_t t0 = thread_now_us();
            race_draw(0, 0, SCREEN_W, SCREEN_H, 0);
            race_virtual_mirrors();
            prof_add(PROF_DRAW, thread_now_us() - t0);
        }
        rec_frame();
        race_test_carlog_frame();
        /* The steps' test lines ("simlog"), the sounds' ("soundlog"); the recording of "soundrec" once full. */
        race_simlog_take(log_line);
        sound_test_take(log_line);
        if (audio_test_record_done()) log_line("soundrec: the recording is written (soundrec.wav)");
        /* The game's HUD from rFHUD.mas (hud.c). */
        {
            uint64_t t0 = thread_now_us();
            if (!cartool_on()) hud_frame(&hi, hud_dt, hud_camera_ok() && !(track_gpu_test() & 16), SCREEN_W, SCREEN_H);
            prof_add(PROF_HUD, thread_now_us() - t0);
        }
        if (net_active()) exit_box_over();
        drone_draw();
        cartool_frame();
        fps_text();
        if (g_draw_slow_us > 0) thread_sleep_us((unsigned)g_draw_slow_us);
        perf_t2 = thread_now_us();
        trace_stage('c');
        display_limit();
        glview_swap();
        trace_stage('d');
        if (g_swap_slow_us > 0) thread_sleep_us((unsigned)g_swap_slow_us);
        perf_t3 = thread_now_us();
        log_release();
        perf_log = thread_now_us() - perf_t3;
    }
    g_par_drawn = 1;
    g_shown_lead_prev = acc_left;
    /* Force feedback (ffb.c): once a frame, on this thread, after the frame's steps. */
    ffb_frame();
    glview_heap_watch("in a driving frame");
    {
        /* Every 5 s in log.txt (console and emulator): frame rate, 60 Hz steps per frame, time in the steps
           (physics and AI), in the drawing, in the swap (waiting for the GPU and the vsync), and the worst step
           time, with the AI count. */
        static uint64_t p0, upd, draw, swap, worst, frame_worst, last_t3, main_steps, wait, logged;
        static int frames, steps, worst_steps, par_frames, cam_frames[RACE_VIEW_KINDS];
        /* u: the steps' time, on whichever core; draw: the main thread's own time from the steps' end (serial) or the
           views' preparation (parallel) to the swap, its wait for the steps left out. */
        uint64_t u = par ? perf_sim : perf_main_steps;
        /* the "perf drive:" line's totals of this frame (its steps are over) */
        perf_take(PERF_DRIVE);
        cam_frames[race_view_kind()]++;
        logged += perf_log;
        step_cost(u, perf_steps);
        frames++;
        par_frames += par;
        steps += perf_steps;
        upd += u;
        main_steps += perf_main_steps;
        wait += perf_wait + perf_wait_early;
        /* In a parallel frame the wait for the steps comes after the swap; in a serial one there is none. */
        draw += perf_t2 - perf_t1 - perf_wait_early;
        swap += perf_t3 - perf_t2;
        if (u > worst) {
            worst = u;
            worst_steps = perf_steps;
        }
        /* Back from frames that were not driving ones: the block leaves out the time since the last driving frame. */
        if (g_off_drive) {
            g_off_drive = 0;
            if (p0 && last_t3 && perf_t0 > last_t3) p0 += perf_t0 - last_t3;
            last_t3 = 0;
        }
        /* The longest frame end to end (the time outside update, draw and swap included: input, sound, the log). */
        if (last_t3 && perf_t3 - last_t3 > frame_worst) frame_worst = perf_t3 - last_t3;
        last_t3 = perf_t3;
        if (!p0) p0 = perf_t3;
        if (perf_t3 - p0 >= 5000000ull && frames > 0) {
            char line[1200], cmd_line[320];
            float sec = (float)(perf_t3 - p0) / 1e6f,
                  other = sec * 1000.0f - (float)(main_steps + draw + wait + swap + logged) / 1000.0f;
            uint64_t perf_block_t0 = thread_now_us();
            /* Kept, and written by the next frame beside its steps (log_release). */
            log_hold();
            /* The line of the normal log (without any test word): where the frames go (PC manual "The performance
               lines of the journal"). */
            perf_place_line(line, sizeof(line), PERF_DRIVE, frames, perf_t3 - p0, frame_worst, upd, "the drawing", draw, swap);
            if (line[0]) log_line(line);
            /* rest: the update without the player's physics, the AI and the weather (the race's own work: timing,
               flags, replay, sounds, objects...); other: the frame's time outside update, draw and swap (input, HUD
               inputs, the log), both per frame. */
            float rest = (float)upd / 1000.0f - prof_total_ms(PROF_PLAYER) - prof_total_ms(PROF_AI) - prof_total_ms(PROF_WEATHER);
            snprintf(line, sizeof(line),
                     "perf: %.1f fps, %.2f steps/frame, update %.1f ms (rest %.1f; worst %.1f, %d steps), draw %.1f ms, swap %.1f ms, "
                     "other %.1f ms (longest frame %.1f), ai %d; steps beside the drawing in %d%% of frames, main wait %.1f ms; a step "
                     "%.2f ms, catch-up limited in %d frames; the block before: lines made in %.1f ms, written in %.1f ms (beside "
                     "the steps); views:",
                     (float)frames / sec, (float)steps / (float)frames, (float)upd / 1000.0f / (float)frames, rest / (float)frames,
                     (float)worst / 1000.0f, worst_steps, (float)draw / 1000.0f / (float)frames, (float)swap / 1000.0f / (float)frames,
                     other / (float)frames, (float)frame_worst / 1000.0f, ai_count(), 100 * par_frames / frames,
                     (float)wait / 1000.0f / (float)frames, g_step_cost_us / 1000.0f, g_catch_limited, (float)g_block_us / 1000.0f,
                     (float)logged / 1000.0f);
            /* The commands (spec_commandes 20.6, the "cmd timeacc:" line): the game's time scale, the game time the block
               ran against its real time, the paused frames, the steps a frame and the most in one, the frames the
               catch-up limit cut, the reading of the 133 commands. */
            snprintf(cmd_line, sizeof(cmd_line),
                     "cmd timeacc: scale %g; real %.2f s, game %.2f s (x%.2f); paused %d frames; %.2f steps/frame, at most %d; "
                     "catch-up limited in %d frames; commands read in %.1f us/frame",
                     race_time_acc(), sec, (float)g_cmd_steps / 60.0f, (float)g_cmd_steps / 60.0f / sec, g_cmd_paused_frames,
                     (float)g_cmd_steps / (float)frames, g_cmd_most_steps, g_catch_limited, (float)g_cmd_read_us / (float)frames);
            g_cmd_steps = g_cmd_paused_frames = g_cmd_most_steps = 0;
            g_cmd_read_us = 0;
            g_catch_limited = 0;
            {
                /* The frames of the block by camera, the rear view's share with them. */
                int k;
                for (k = 0; k < RACE_VIEW_KINDS; k++) {
                    size_t n = strlen(line);
                    if (cam_frames[k]) snprintf(line + n, sizeof(line) - n, " %s %d", race_view_kind_name(k), cam_frames[k]);
                    cam_frames[k] = 0;
                }
            }
            log_line(line);
            log_line(cmd_line);
            {
                /* The player's steps' commands (stepin.h): passes read, those that took an older frame (a frame
                   without a step before them), those read from the input thread's samples, its samples, the frames kept
                   at most, the lead of the aimed instants. */
                int sp, so, ss, sn, sk;
                stepin_stats(&sp, &so, &ss, &sn, &sk);
                snprintf(cmd_line, sizeof(cmd_line),
                         "cmd steps: %d passes, %d of an older frame, %d from the input thread (Fixed Rate Inputs %s), %d samples "
                         "(%.1f a second), %d frames kept at most, lead %.2f ms",
                         sp, so, ss, stepin_thread_running() ? "on" : "off", sn, (float)sn / sec, sk, stepin_lead() * 1000.0);
                log_line(cmd_line);
            }
            {
                /* The threads (simthread.h): the steps' time on core 1 and core 0, core 1 waiting for work, core 0 drawing
                   beside the steps and waiting for their end, the steps' exclusive requests. */
                SimStats st;
                float f = 1.0f / (float)frames;
                sim_stats_take(&st);
                snprintf(line, sizeof(line),
                         "prof thr: %d frames with the steps on core 1, %d on core 0; steps %.2f ms on core 1, %.2f on core 0; core 1 idle "
                         "%.2f, core 0 drawing and swapping beside the steps %.2f, waiting for them %.2f ms/frame; exclusive %d (wait %.2f ms%s%s)",
                         st.batches, st.serial_frames, (float)st.sim_us / 1000.0f * f, (float)main_steps / 1000.0f * f,
                         (float)st.sim_idle_us / 1000.0f * f, (float)st.window_us / 1000.0f * f, (float)st.main_wait_us / 1000.0f * f,
                         st.exclusive, (float)st.excl_wait_us / 1000.0f, st.last_why[0] ? ", last " : "", st.last_why);
                log_line(line);
                {
                    /* Stage E (simthread.h): the work split inside the steps, its time end to end and each lane's busy
                       time (lane 0 the steps' own thread). */
                    size_t n;
                    int k;
                    uint64_t busy = 0;
                    for (k = 0; k < SIM_LANES_MAX; k++) busy += st.lane_us[k];
                    snprintf(line, sizeof(line),
                             "prof work: %d workers; steps %.3f ms/frame; pipeline %.2f cycles, %.1f pieces each, wait at its end "
                             "%.3f ms/frame; work %.3f ms/frame, by thread (0 the steps')",
                             st.workers, (float)(st.sim_us + main_steps) / 1000.0f * f, (float)st.drains * f,
                             st.drains ? (float)st.pushed / (float)st.drains : 0.0f, (float)st.drain_wait_us / 1000.0f * f,
                             (float)busy / 1000.0f * f);
                    for (k = 0; k < st.work_lanes && k < SIM_LANES_MAX; k++) {
                        n = strlen(line);
                        snprintf(line + n, sizeof(line) - n, " %.3f", (float)st.lane_us[k] / 1000.0f * f);
                    }
                    log_line(line);
                }
            }
            prof_line(line, sizeof(line), frames);
            log_line(line);
            /* The player's physics, the AI tick and the track's queries part by part (port tool, spec in PORTING.md). */
            phys_prof_line(line, sizeof(line), frames);
            log_line(line);
            ai_prof_line(line, sizeof(line), frames);
            log_line(line);
            track_prof_line(line, sizeof(line), frames);
            log_line(line);
            /* The effects (spec_effets; PORTING "Special effects"): live particles, marks, draws, triangles, CPU,
               pixels. */
            particles_prof_line(line, sizeof(line), frames);
            log_line(line);
            /* The headlights' beams (lights.c, PORTING "Headlights (the game's rule)"): beams, receivers, triangles,
               the pass. */
            lights_prof_line(line, sizeof(line), frames);
            log_line(line);
            /* The player's pit crew and lane worker (track.c, PORTING "Pits: crew…"): their draws and time. */
            track_actor_prof_line(line, sizeof(line), frames);
            log_line(line);
            /* The pre-race presentation (race.c, PORTING "Pre-race presentation…"): phase 2's script and walk. */
            race_cinema_prof_line(line, sizeof(line), frames);
            log_line(line);
            /* The animated maps, the steward's lamps, the number pylon and the director (PORTING
               "Animated objects"). */
            track_anim_note(line, sizeof(line));
            log_line(line);
            snprintf(line, sizeof(line), "suspension: %u parts pulled in %d frames", spin_susp_pulls(), frames);
            log_line(line);
            /* The cars' draws on the processor (spin.c, PORTING "Cost of the cars' drawing on the console"). */
            spin_prof_line(line, sizeof(line), frames);
            log_line(line);
            pylon_report(line, sizeof(line));
            log_line(line);
            camera_director_note(line, sizeof(line));
            log_line(line);
            /* The shadows (shadows.c, PORTING "Shadows (the game's rule)"): maps made, shadows projected, receivers,
               times. */
            shadows_prof_line(line, sizeof(line), frames);
            log_line(line);
            /* Force feedback (ffb.c): the frames it updated and their cost (nothing to do on the Vita). */
            ffb_prof_line(line, sizeof(line), frames);
            log_line(line);
            /* The sound's mixer (audio.c): its blocks, their time, the voices they held. */
            audio_prof_line(line, sizeof(line));
            log_line(line);
            /* The player's engine as the sound took it (sound.c, PORTING "Engine sound on the console"). */
            sound_prof_line(line, sizeof(line));
            log_line(line);
            /* The replay's recorder and playback (replay.c, PORTING "Replay Studio"): passes, writes, memory held. */
            replay_prof_line(line, sizeof(line), frames);
            log_line(line);
            /* The display (display.h): its work a frame, the zone, the limiter, the cursor, the focus pauses. */
            display_prof_line(line, sizeof(line), frames);
            log_line(line);
            /* Draw calls, triangles, state changes and the drawing's parts (glview.c, "Optimisation du rendu"). */
            glview_stats_line(line, sizeof(line), frames);
            log_line(line);
            /* What the port's occlusion left out and what it cost (occl.h, "Occlusion culling"). */
            occl_stats_line(line, sizeof(line), frames);
            log_line(line);
            /* What the GPU heaps and the newlib heap have left (port tool, PORTING "Memory: sharing, safeguards and
               heavy mods"). */
            glview_mem_line(line, sizeof(line), "drive");
            log_line(line);
            g_block_us = thread_now_us() - perf_block_t0;
            p0 = perf_t3;
            frames = steps = par_frames = 0;
            upd = draw = swap = worst = frame_worst = main_steps = wait = logged = 0;
        }
    }
}

/* The menu of Escape (spec_menus_seance_options 2.9): the session held (no physics, clock or field in single player), the
   race view and the HUD as they stood, the menu over them. */
static void exit_menu_frame(const PlatPad *pad) {
    const char *labels[4];
    int sel = 0, n;
    HudInput hi;
    if (!port_on(PORT_EXIT_BOX_KEYS)) {
        /* The game's session loop runs its world loop and the vehicles' pass at every frame with the box open
           (sub_463F90: sub_4BD440, then sub_4420A0 and sub_4625A0), the session paused under it: the car's commands of
           sub_461870 (the aids, Pit Request, the limiter...), Headlights (sub_5A6500) and the camera manager act as in
           the pause; the box itself reads only the mouse. The real game changes the aids and switches the headlights
           there (the user's check of 27 November 2026). Until then the port read no command under the box. With
           ~Exit Box Keys (the Vita) the pad is the box's: its frames read none, as before. */
        static uint64_t prev;
        uint64_t now = thread_now_us();
        float dt = prev ? (float)(now - prev) / 1e6f : 1.0f / 60.0f;
        ControlState cs;
        RaceInput in;
        prev = now;
        if (dt > 0.1f) dt = 0.1f;
        cmdtest_frame();
        controls_read(pad, &cs);
        cmdtest_log(&cs);
        bindwatch_log(&cs, "car");
        car_input(pad, &cs, &in);
        race_commands_frame(&in, g_fixed_steps > 0 ? (float)g_fixed_steps / 60.0f : dt);
        race_paused_input(&in);
        cmdtest_state(0, 0);
    }
    n = race_exit_menu(labels, 4, &sel);
    memset(&hi, 0, sizeof(hi));
    hi.page_key = -1;
    g_drive_paused = 1;
    g_off_drive = 1;
    g_par_drawn = 1;
    race_offscreen();
    glview_begin();
    race_draw(0, 0, SCREEN_W, SCREEN_H, 0);
    hud_frame(&hi, 0, hud_camera_ok(), SCREEN_W, SCREEN_H);
    if (!port_on(PORT_EXIT_BOX_KEYS)) {
        /* The game lights only the line under the pointer (sub_4BB770). */
        PlatMouse m;
        plat_mouse(&m);
        sel = m.present && m.inside ? hud_exit_menu_line(labels, n, SCREEN_W, SCREEN_H, (float)m.x, (float)m.y) : -1;
    }
    hud_exit_menu(labels, n, sel, SCREEN_W, SCREEN_H);
    vidstats_frame();
    display_limit();
    glview_swap();
    /* no "perf" line counts these frames */
    perf_take(-1);
}

/* What the menu's codes and buttons change besides the page (nav.c holds the pages and the game mode). */
typedef struct Nav {
    int *branch;
    int *running;
    char *status;
    size_t cap;
} Nav;

/* Pages the exe opens by name in its codes and buttons (sub_4BE390, sub_4DDB30, spec_menus_avant_piste 1.3). */
#define PAGE_MAIN "MAIN MENU"
#define PAGE_CIRCUITS "SELECTCIRCUITPAGE"
#define PAGE_MONITOR "MONITORPAGE"
#define PAGE_CONFIRM "CHAMPIONSHIP START NEW SEASON WANING"
#define PAGE_EXIT "EXIT GAME"

/* The multiplayer (net.h): the current profile's folder (its Multiplayer.ini). */
static void net_profile_dir(char *out, size_t cap) {
    /* the player file's own path: the dedicated server's DedicatedServer is in no profile list */
    const char *p = profile_current_path();
    char *slash;
    str_copy(out, cap, p ? p : "");
    slash = strrchr(out, '/');
    if (!slash) slash = strrchr(out, '\\');
    if (slash) *slash = 0;
    else out[0] = 0;
}

/* The server's files this machine lacks (netdl.h): 1 while they are being offered, asked or downloaded (the join waits:
   the series and the track are looked for once they are here); once over, the archives added are mounted and the lists
   read again (the game reloads its track and vehicle lists after a transfer, spec_multijoueur 14). */
static int dl_settle(void) {
    int st = netdl_client_state();
    if (st == NETDL_WAIT || st == NETDL_ASK || st == NETDL_GET) return 1;
    if (netdl_client_added()) apps_net_lists_reload();
    return 0;
}

/* The join's files (netdl.h): 1 while they are offered, asked or downloaded (the join waits). */
static int dl_pending(void) {
    int st = netdl_client_state();
    return st == NETDL_WAIT || st == NETDL_ASK || st == NETDL_GET;
}

/* Protocol 21 (docs/MULTIPLAYER.md, "Same name, other content"): the join's files settled, this machine cannot load the
   server's track and files exactly (netdl_client_refusal: an archive of the server's name here that differs and that
   the server cannot send whole, a file it cannot send, the download refused or not made): the session closed, the
   reason kept for JOIN FAILURE PAGE (why). 1 refused. */
static int dl_refused(char *why, size_t cap) {
    if (!netdl_client_refusal(why, cap)) return 0;
    apps_mp_join_pending(1);
    net_close("this machine cannot load the server's files");
    net_join_why(why);
    return 1;
}

/* The session's archives (protocol 21): the server's, read first while the session lasts, with the archives a download
   added (mounted, the lists read again once). */
/* The servers' copies (srvcopy.h; docs/MULTIPLAYER.md, "The servers' copies cleaned"): cleaned at the start and once
   back at the menus after an online session (g_srvcopy_due: a session was on since the last cleaning). */
static int g_srvcopy_due;

static void srvcopy_menus(const char *root) {
    srvcopy_clean(root, port_value(PORT_MP_SERVER_COPIES_DAYS), port_value(PORT_MP_SERVER_COPIES_MAX), log_line);
}

static void dl_session(void) {
    static char paths[MODFS_SESSION_MAX][MODFS_SESSION_PATH];
    static ModfsView views[MODFS_VIEWS];
    int nviews = 0, n = netdl_client_session(paths[0], sizeof(paths[0]), MODFS_SESSION_MAX, views, MODFS_VIEWS, &nviews),
        added = netdl_client_added();
    if (n || apps_net_session_on()) apps_net_session(paths[0], sizeof(paths[0]), n, views, nviews, added);
    else if (added) apps_net_lists_reload();
}

/* The download box (netdl.h): one per join, over the page, everything listed; Download or Refuse (the mouse, or Start /
   Circle). Never a download without it (docs/MULTIPLAYER.md, "Consent"). The port's own texts. */
static double g_dlbox_t;
static int g_dlbox_shot;
static const int k_dlb_x = 90, k_dlb_y = 120, k_dlb_w = 620, k_dlb_h = 360;

static void dlbox_button(int x, int y, const char *text, int hot) {
    ui_rect(x, y, 170, 30, hot ? RGBA8(255, 170, 40, 255) : RGBA8(70, 70, 80, 255));
    ui_text_box("12fonttest", x, y, 170, 30, 'c', hot ? RGBA8(0, 0, 0, 255) : RGBA8(255, 255, 255, 255), text);
}

static void dlbox_draw(int cx, int cy) {
    NetDlBox b;
    char line[320];
    int k, y, replay_only;
    char file[96];
    float share = 0;
    if (netdl_client_progress(file, sizeof(file), &share)) {
        double bps, left;
        /* "Downloading: %s ... %02.2f%c" (the game's text, sub_4B7510). */
        snprintf(line, sizeof(line), "%s %s ... %02.2f%c", lang_tr("Downloading:"), file, (double)(share * 100.0f), '%');
        ui_rect(0, 577, 800, 23, RGBA8(0, 0, 0, 200));
        ui_text_box("12fonttest", 8, 577, 784, 23, 'l', RGBA8(255, 170, 40, 255), line);
        /* The port's: the speed and the time left at it (docs/MULTIPLAYER.md, "The downloads' speed"), at the band's
           right end. */
        if (netdl_client_speed(&bps, &left)) {
            char t[32];
            unsigned s = left < 359999.0 ? (unsigned)(left + 0.5) : 359999u;
            if (s >= 3600) snprintf(t, sizeof(t), "%u:%02u:%02u", s / 3600, s / 60 % 60, s % 60);
            else snprintf(t, sizeof(t), "%u:%02u", s / 60, s % 60);
            snprintf(line, sizeof(line), port_tr("%.1f MiB/s, %s left"), bps / 1048576.0, t);
        } else {
            str_copy(line, sizeof(line), port_tr("measuring the speed..."));
        }
        ui_text_box("12fonttest", 8, 577, 784, 23, 'r', RGBA8(255, 220, 120, 255), line);
        {
            /* a test's picture of the band once its speed is known (mpdl=, with a window) */
            static int shot;
            if (net_test_download() >= 0 && !shot && netdl_client_speed(0, 0)) {
                char path[PATH_CAP];
                shot = 1;
                snprintf(path, sizeof(path), "%s/netdl_band.tga", plat_port_dir());
                glview_shot(path);
            }
        }
        return;
    }
    if (netdl_client_replay_got()) apps_set_message("The server's replay is in your replays");
    if (!netdl_client_box(&b)) return;
    for (k = 0, replay_only = b.items > 0; k < b.items; k++) replay_only &= b.kind[k] == NET_DL_REPLAY;
    ui_rect(k_dlb_x - 2, k_dlb_y - 2, k_dlb_w + 4, k_dlb_h + 4, RGBA8(255, 170, 40, 255));
    ui_rect(k_dlb_x, k_dlb_y, k_dlb_w, k_dlb_h, RGBA8(16, 18, 24, 245));
    ui_text_box("r_font_header", k_dlb_x, k_dlb_y + 8, k_dlb_w, 28, 'c', RGBA8(255, 255, 255, 255), port_tr("Files to download"));
    if (replay_only) snprintf(line, sizeof(line), port_tr("The server %s sends its replay:"), b.server);
    else snprintf(line, sizeof(line), port_tr("The server %s runs files this machine does not have:"), b.server);
    ui_text_box("12fonttest", k_dlb_x + 16, k_dlb_y + 44, k_dlb_w - 32, 20, 'l', 0, line);
    y = k_dlb_y + 70;
    for (k = 0; k < b.items && y < k_dlb_y + 250; k++) {
        int arc = b.kind[k] == NET_DL_ARCHIVE || b.kind[k] == NET_DL_UPDATE;
        snprintf(line, sizeof(line), port_tr("%s %s: %d files, %.1f MiB"),
                 port_tr(b.kind[k] == NET_DL_RFM ? "Series" : b.kind[k] == NET_DL_TRACK ? "Track" : b.kind[k] == NET_DL_VEHICLE ? "Car"
                         : b.kind[k] == NET_DL_ARCHIVE ? "Archive" : b.kind[k] == NET_DL_UPDATE ? "Server's copy"
                         : b.kind[k] == NET_DL_DIFF ? "Differences in" : "Replay"),
                 b.name[k], b.files[k], (double)(arc ? b.whole[k] : b.bytes[k]) / 1048576.0);
        ui_text_box("12fonttest", k_dlb_x + 16, y, k_dlb_w - 32, 18, 'l', RGBA8(255, 220, 120, 255), line);
        y += 18;
        if (arc)
            /* an archive sent whole, the same as the server's at the end (its real size above): what comes, what is here */
            snprintf(line, sizeof(line), port_tr("   %.1f MiB to receive, %.1f MiB already here (the same archive as the server's at the end)"),
                     (double)b.bytes[k] / 1048576.0, (double)(b.whole[k] - b.bytes[k]) / 1048576.0);
        else if (b.kind[k] == NET_DL_DIFF)
            /* protocol 22: the server's archive of a name this machine has otherwise: only what differs, kept apart */
            str_copy(line, sizeof(line), port_tr("   only the files that differ from yours, kept apart (yours untouched)"));
        else
            snprintf(line, sizeof(line), port_tr("   by: %s%s%s"), b.authors[k][0] ? b.authors[k] : port_tr("(not given in the mod's files)"),
                     b.source[k][0] ? "  -  " : "", b.source[k]);
        ui_text_box("12fonttest", k_dlb_x + 16, y, k_dlb_w - 32, 18, 'l', 0, line);
        y += 20;
    }
    for (k = 0; k < b.notes && y < k_dlb_y + 250; k++) {
        /* an archive not sent whole (a program in it, its layout): its items' files one by one */
        snprintf(line, sizeof(line), port_tr("Sent file by file, not whole: %s"), b.note[k]);
        ui_text_box("12fonttest", k_dlb_x + 16, y, k_dlb_w - 32, 18, 'l', RGBA8(255, 150, 90, 255), line);
        y += 20;
    }
    if (replay_only)
        snprintf(line, sizeof(line), port_tr("In all %.1f MiB, kept in your replays; free space %.1f GiB."), (double)b.total / 1048576.0,
                 (double)b.free_space / 1073741824.0);
    else
        snprintf(line, sizeof(line), port_tr("In all %.1f MiB, kept as archives in the Mods folder; free space %.1f GiB."), (double)b.total / 1048576.0,
                 (double)b.free_space / 1073741824.0);
    ui_text_box("12fonttest", k_dlb_x + 16, k_dlb_y + 262, k_dlb_w - 32, 20, 'l', 0, line);
    if (b.kept > 0 && !b.not_own && !b.no_room) {
        /* what this machine has already (a download that stopped, an older archive's pieces) is not asked again */
        snprintf(line, sizeof(line), port_tr("%.1f MiB of them already on this machine: not received again."), (double)b.kept / 1048576.0);
        ui_text_box("12fonttest", k_dlb_x + 16, k_dlb_y + 284, k_dlb_w - 32, 20, 'l', RGBA8(120, 220, 120, 255), line);
    }
    if (b.not_own || b.no_room) {
        ui_text_box("12fonttest", k_dlb_x + 16, k_dlb_y + 284, k_dlb_w - 32, 20, 'l', RGBA8(255, 90, 70, 255),
                    port_tr(b.not_own ? "Downloads go only to Open-rFactor's own copy of the game, never to your installation."
                                      : "Not enough free space for these files."));
        dlbox_button(k_dlb_x + k_dlb_w / 2 - 85, k_dlb_y + k_dlb_h - 46, port_tr("Close"), cx >= k_dlb_x + k_dlb_w / 2 - 85 && cx < k_dlb_x + k_dlb_w / 2 + 85 && cy >= k_dlb_y + k_dlb_h - 46 && cy < k_dlb_y + k_dlb_h - 16);
        return;
    }
    dlbox_button(k_dlb_x + 110, k_dlb_y + k_dlb_h - 46, port_tr("Download"),
                 cx >= k_dlb_x + 110 && cx < k_dlb_x + 280 && cy >= k_dlb_y + k_dlb_h - 46 && cy < k_dlb_y + k_dlb_h - 16);
    dlbox_button(k_dlb_x + k_dlb_w - 280, k_dlb_y + k_dlb_h - 46, port_tr("Refuse"),
                 cx >= k_dlb_x + k_dlb_w - 280 && cx < k_dlb_x + k_dlb_w - 110 && cy >= k_dlb_y + k_dlb_h - 46 && cy < k_dlb_y + k_dlb_h - 16);
}

/* The box's answer: a click on a button, Start (download) or Circle (refuse) (with ~MP Box Keys: Enter, Escape, the pad's
   Cross at the pointer too); a test's mpdl= 2 s after it opened (its lines logged, a picture of it with a window). */
static void dlbox_input(unsigned pressed, int click, int cx, int cy) {
    NetDlBox b;
    int by = k_dlb_y + k_dlb_h - 46, in_y = cy >= by && cy < by + 30;
    double now = (double)thread_now_us() * 1.0e-6;
    if (!netdl_client_box(&b)) return;
    if (g_dlbox_t <= 0) {
        int k;
        char line[400];
        g_dlbox_t = now;
        g_dlbox_shot = 0;
        snprintf(line, sizeof(line), "netdl: the box shown: server %s, %d item(s), %.1f MiB in all (%.1f of them already on this machine), free %.1f GiB%s%s",
                 b.server, b.items, (double)b.total / 1048576.0, (double)b.kept / 1048576.0, (double)b.free_space / 1073741824.0,
                 b.no_room ? ", no room" : "", b.not_own ? ", not the port's folder" : "");
        log_line(line);
        for (k = 0; k < b.items; k++) {
            snprintf(line, sizeof(line), "netdl: the box: %s %s, %d files, %.1f MiB to receive (of %.1f), by \"%s\", source \"%s\"",
                     b.kind[k] == NET_DL_RFM ? "series" : b.kind[k] == NET_DL_TRACK ? "track" : b.kind[k] == NET_DL_REPLAY ? "replay"
                     : b.kind[k] == NET_DL_ARCHIVE ? "archive" : b.kind[k] == NET_DL_UPDATE ? "server's copy"
                     : b.kind[k] == NET_DL_DIFF ? "differences in the archive" : "car",
                     b.name[k], b.files[k], (double)b.bytes[k] / 1048576.0, (double)(b.whole[k] ? b.whole[k] : b.bytes[k]) / 1048576.0,
                     b.authors[k], b.source[k]);
            log_line(line);
        }
        for (k = 0; k < b.notes; k++) {
            snprintf(line, sizeof(line), "netdl: the box: not sent whole, file by file: %s", b.note[k]);
            log_line(line);
        }
    }
    if (net_test_download() >= 0) {
        if (now - g_dlbox_t > 1.0 && !g_dlbox_shot) {
            char path[PATH_CAP];
            g_dlbox_shot = 1;
            snprintf(path, sizeof(path), "%s/netdl_box.tga", plat_port_dir());
            glview_shot(path);
        }
        if (now - g_dlbox_t > 2.0) {
            log_line(net_test_download() ? "netdl: test: mpdl=accept" : "netdl: test: mpdl=refuse");
            netdl_client_answer(net_test_download());
            g_dlbox_t = 0;
        }
        return;
    }
    if (b.not_own || b.no_room) {
        if ((pressed & (PLAT_BTN_START | PLAT_BTN_CIRCLE)) ||
            (click && in_y && cx >= k_dlb_x + k_dlb_w / 2 - 85 && cx < k_dlb_x + k_dlb_w / 2 + 85)) {
            netdl_client_answer(0);
            g_dlbox_t = 0;
        }
        return;
    }
    if ((pressed & PLAT_BTN_START) || (click && in_y && cx >= k_dlb_x + 110 && cx < k_dlb_x + 280)) {
        netdl_client_answer(1);
        g_dlbox_t = 0;
    } else if ((pressed & PLAT_BTN_CIRCLE) || (click && in_y && cx >= k_dlb_x + k_dlb_w - 280 && cx < k_dlb_x + k_dlb_w - 110)) {
        netdl_client_answer(0);
        g_dlbox_t = 0;
    }
}

/* The creation page's boxes (the port's, step 4: MULTIPLAYER_CREATEGAME has none of its own): "open this server's ports on
   my router" (~Router Port, ticked by default, kept in the profile's rfvita_options.ini) and the platforms the server
   accepts (~Accept Platforms: PC, PS Vita, Android, all ticked by default), with a line on what they mean; the cheating
   checks and their kick (~MP Cheat Checks, ~MP Cheat Kick; 3 December 2026). Drawn under the page's three fields; a
   click on a box turns it. */
static const int k_cb_x = 225, k_cb_y = 484;
static int g_cb_click;

static void cb_box(int x, int y, int on, const char *text, int hot) {
    ui_rect(x, y + 3, 13, 13, hot ? RGBA8(255, 170, 40, 255) : RGBA8(150, 150, 160, 255));
    ui_rect(x + 2, y + 5, 9, 9, on ? RGBA8(255, 170, 40, 255) : RGBA8(20, 20, 26, 255));
    ui_text_box("12fonttest", x + 18, y, 400, 18, 'l', RGBA8(235, 235, 235, 255), text);
}

static int mpcreate_page(void) {
    return nav_page() && str_eq(nav_page()->name, "MULTIPLAYER_CREATEGAME");
}

static void mpcreate_boxes(int click, int cx, int cy) {
    static const char *const plats[3] = {"PC", "PS Vita", "Android"};
    int router = port_on(PORT_ROUTER_PORT), accept = (int)port_value(PORT_ACCEPT_PLATFORMS), k, x;
    char line[200];
    int hot = cx >= k_cb_x && cx < k_cb_x + 420 && cy >= k_cb_y && cy < k_cb_y + 18;
    if (!mpcreate_page()) return;
    if (click && hot) {
        router = !router;
        settings_put("~Router Port", (float)router);
        settings_save();
    }
    cb_box(k_cb_x, k_cb_y, router, port_tr("Open this server's ports on my router (UPnP, NAT-PMP or PCP)"), hot);
    ui_text_box("12fonttest", k_cb_x, k_cb_y + 22, 130, 18, 'l', RGBA8(235, 235, 235, 255), port_tr("Players accepted:"));
    for (k = 0, x = k_cb_x + 135; k < 3; k++, x += 110) {
        int bit = 1 << k, h = cx >= x && cx < x + 100 && cy >= k_cb_y + 22 && cy < k_cb_y + 40;
        if (click && h && (accept & ~bit)) {
            /* (at least one platform stays ticked) */
            accept ^= bit;
            settings_put("~Accept Platforms", (float)accept);
            settings_save();
        }
        cb_box(x, k_cb_y + 22, (accept & bit) != 0, plats[k], h);
    }
    if (router)
        snprintf(line, sizeof(line), port_tr("The router is asked to forward UDP %d and %d to this PC, then given them back when the server ends."),
                 (int)net_option("Port Start", 34397), (int)net_option("Query Port Start", 34297));
    else
        snprintf(line, sizeof(line), port_tr("Forward UDP %d and %d to this PC on your router by hand to be reached from the Internet."),
                 (int)net_option("Port Start", 34397), (int)net_option("Query Port Start", 34297));
    ui_text_box("12fonttest", k_cb_x, k_cb_y + 44, 560, 18, 'l', RGBA8(200, 200, 200, 255), line);
    {
        /* the cheating checks (~MP Cheat Checks) and the kick at their reports (~MP Cheat Kick: 3 when ticked here, a
           number written in the options' file kept) */
        int chk = port_on(PORT_MP_CHEAT_CHECKS), kick = (int)port_value(PORT_MP_CHEAT_KICK), y = k_cb_y + 66;
        int h1 = cx >= k_cb_x && cx < k_cb_x + 300 && cy >= y && cy < y + 18;
        int h2 = chk && cx >= k_cb_x + 310 && cx < k_cb_x + 560 && cy >= y && cy < y + 18;
        if (click && h1) {
            chk = !chk;
            settings_put("~MP Cheat Checks", (float)chk);
            settings_save();
        }
        if (click && h2) {
            kick = kick > 0 ? 0 : 3;
            settings_put("~MP Cheat Kick", (float)kick);
            settings_save();
        }
        cb_box(k_cb_x, y, chk, port_tr("Check the cars for cheating"), h1);
        if (chk) {
            snprintf(line, sizeof(line), port_tr("Kick a driver at %d reports"), kick > 0 ? kick : 3);
            cb_box(k_cb_x + 310, y, kick > 0, line, h2);
        }
    }
}

/* The vote page's Request Replay (~Replay Request Button): the game's APP_Button_Multiplayer_Request_Replay (sub_4C2540
   code 166), which the game's VOTE_REMOTE_SERVER does not place, drawn below the page's left column as the page's own
   buttons are (its BOOT, SESSION... in the same column: a button, then its line), on a client, when the page has no such
   gizmo; a click presses it (apps.c: the server's replay asked, the download box then). */
static void vote_replay_button(int click, int cx, int cy) {
    Page *pg = nav_page();
    int i, x, y, hot;
    if (!pg || !str_eq(pg->name, "VOTE_REMOTE_SERVER") || !port_on(PORT_REPLAY_REQUEST_BUTTON) || net_role() != NET_ROLE_CLIENT) return;
    for (i = 0; i < pg->gizmo_count; i++) {
        if (str_eq(pg->gizmos[i].kind, "APP_BUTTON_MULTIPLAYER_REQUEST_REPLAY")) return;
    }
    x = pg->x + 30;
    y = pg->y + 95;
    hot = cx >= x && cx < x + 82 && cy >= y && cy < y + 20;
    if (click && hot) apps_button("APP_BUTTON_MULTIPLAYER_REQUEST_REPLAY");
    ui_rect(x, y, 82, 20, hot ? RGBA8(255, 170, 40, 255) : RGBA8(70, 70, 80, 255));
    /* (the game's own words: its dictionary has "REPLAY" and "Request Replay") */
    ui_text_box("12fonttest", x, y, 82, 20, 'c', hot ? RGBA8(0, 0, 0, 255) : RGBA8(255, 255, 255, 255), lang_tr("REPLAY"));
    ui_text_box("12fonttest", x + 89, y + 2, 140, 18, 'l', RGBA8(255, 170, 40, 255), lang_tr("Request Replay"));
}

/* The list's line on the Internet list (the honest one of the author's decision of 1 December 2026: the public
   bootstrap nodes asked at a first start only), under the list's status. */
static void mplobby_line(void) {
    char line[200];
    if (!nav_page() || strncmp(nav_page()->name, "MPLOBBY", 7) != 0 || !net_list_note(line, sizeof(line))) return;
    ui_rect(0, 577, 800, 23, RGBA8(0, 0, 0, 170));
    ui_text_box("12fonttest", 8, 577, 784, 23, 'l', RGBA8(200, 200, 200, 255), line);
}

/* Test words "mpjoin=ADDR" / "mpjoin=lan" (with "mplan"): the join from the menus, as LOAD GAME on the list
   (spec_multijoueur 3.5): the request, then the server's series, track and session for the run, the track loaded with
   the car of the profile (or "veh="); stage 10 waits for the answer. 1 when the track is to load, -1 failed, 0 waiting. */
static int g_mp_t0;
static uint64_t g_mp_list_t0;
/* "mpleavetrack=T" (test, the user's trial of 2 December 2026): the player leaves the session at its clock T as the
   main menu's button does; with "mpthenlist" the JOIN tab follows, LOAD GAME on the first row of the list
   (k_mpselfjoin). */
static float g_mpleavetrack = -1.0f, g_mpownlist = -1.0f;
static int g_mpthenlist, g_mpthenlist_on; /* (on: the session lost, the list's join is this run's from now) */
/* "mpusedtest" (test, protocol 19's cars in use, ~MP Used Cars): the client's way through the pages (mpused_frame), with
   "mpusedveh=FILE.veh" (a car in use to try), "mpusedfree=FILE.veh" (the free car then), "mpusedhold=S" (CLIENT TEAM
   SELECT kept S s before the free car's LOAD CIRCUIT, its picture at the end), "mpusedskip" (LOAD CIRCUIT not refused
   for a car in use: the server's own refusal). */
static struct {
    int on, started, visits, in_team, step, joined, menu_shot;
    float hold;
    uint64_t t0;
    char veh[64], free[64];
} g_mpu;
/* "mpreturns=N,G" (test, a driver's returns in a row, 3 December 2026; it arms mpleavetrack and mpthenlist itself): G s
   after each arrival in the session he leaves it, opens the JOIN tab, waits for the server's row (a player reads it:
   1 s), and presses LOAD GAME, CLIENT TEAM SELECT's LOAD CIRCUIT then; a join that failed (JOIN FAILURE PAGE) tried
   again from the main menu, as the author did; N leaves in all. g_mpret_st: 0 none, 1 the JOIN tab to open, 2 the row
   awaited, 3 joining. */
static int g_mpreturns, g_mpreturn_n, g_mpreturn_in, g_mpret_st;
static float g_mpleave_gap;
static uint64_t g_mpret_t0, g_mpret_seen;
/* "mpboxtest" (with "page=MPLOBBY,JOIN+FAILURE+PAGE"): each page change logged; JOIN FAILURE PAGE opened again 2 s after
   the list shows, so that a window.txt closes it by each way in turn (~MP Box Keys). */
static int g_mpboxtest;
static int mpjoin_frame(int frame) {
    char why[128];
    const char *addr = net_test_join();
    int st;
    if (frame == 0) {
        char dir[PATH_CAP];
        net_profile_dir(dir, sizeof(dir));
        net_options_load(dir);
        if (net_test_lan()) net_lan_search();
        if (net_test_list()) {
            net_bookmarks_load(dir);
            net_list_refresh();
        }
        g_mp_t0 = 0;
        g_mp_list_t0 = thread_now_us();
    }
    g_mp_t0++;
    if (net_role() == NET_ROLE_NONE && net_join_state(0, 0) == NET_JOIN_IDLE) {
        if (strncmp(addr, "list", 4) == 0 && (addr[4] == 0 || addr[4] == ':')) {
            /* "mpjoin=list" (with "mplist"): the first server of this version the list shows, within 90 s; "mpjoin=list:NAME"
               the one of that name ('_' for a space) */
            int i;
            for (i = 0; i < net_list_count(); i++) {
                NetServerInfo si;
                char a[64];
                if (!net_list_entry(i, &si, a, sizeof(a), 0) || strcmp(si.build, "another version") == 0) continue;
                /* (a row still connecting is not clicked: a player clicks the server he sees answer) */
                if (net_list_pending(i)) continue;
                if (addr[4] == ':' && strcmp(si.name, addr + 5) != 0) continue;
                {
                    /* "mpjoinwait=S": the click S s after the list showed the server (a player's own time to read it) */
                    static uint64_t seen_us;
                    if (!seen_us) seen_us = thread_now_us();
                    if ((double)(thread_now_us() - seen_us) * 1e-6 < net_test_join_wait()) return 0;
                }
                {
                    char line[160];
                    snprintf(line, sizeof(line), "mpjoin: the list shows \"%s\" at %s (%.1f s after it opened), joining it", si.name, a,
                             (double)(thread_now_us() - g_mp_list_t0) * 1e-6);
                    log_line(line);
                }
                net_join_start(a);
                return 0;
            }
            if (thread_now_us() - g_mp_list_t0 > 90000000ull) {
                log_line("mpjoin: the list showed no server in 90 s");
                return -1;
            }
            return 0;
        }
        if (strcmp(addr, "lan") == 0) {
            char a[64];
            if (net_list_count() > 0 && net_list_entry(0, 0, a, sizeof(a), 0)) {
                char line[128];
                snprintf(line, sizeof(line), "mpjoin: the LAN search found %s, joining it", a);
                log_line(line);
                net_join_start(a);
            } else if (g_mp_t0 > 600) {
                log_line("mpjoin: the LAN search found no server");
                return -1;
            }
            return 0;
        }
        net_join_start(addr);
        return 0;
    }
    st = net_join_state(why, sizeof(why));
    if (st == NET_JOIN_FAILED) {
        char line[160];
        snprintf(line, sizeof(line), "mpjoin: JOIN FAILURE PAGE: %s", why);
        log_line(line);
        return -1;
    }
    if (st == NET_JOIN_ACCEPTED && net_server() && dl_pending()) return 0;
    if (st == NET_JOIN_ACCEPTED && net_server() && dl_refused(why, sizeof(why))) {
        char line[200];
        snprintf(line, sizeof(line), "mpjoin: JOIN FAILURE PAGE: %s", why);
        log_line(line);
        return -1;
    }
    if (st == NET_JOIN_ACCEPTED && net_server()) {
        const NetServerInfo *si = net_server();
        char line[200];
        int ok_s, ok_t;
        dl_session();
        ok_s = apps_test_series(si->rfm);
        apps_test_game_mode(GAME_MODE_GRANDPRIX);
        ok_t = apps_net_pick_track(si->track);
        snprintf(line, sizeof(line), "mpjoin: the server's series %s %s, track %s %s, session %d", si->rfm, ok_s ? "opened" : "NOT FOUND",
                 si->track, ok_t ? "picked" : "NOT FOUND", si->session);
        log_line(line);
        if (g_mpjoin_veh[0]) {
            /* "veh=": this client's choice in the server's series (CLIENT TEAM SELECT). */
            snprintf(line, sizeof(line), "mpjoin: the car %s %s", g_mpjoin_veh, apps_test_vehicle(g_mpjoin_veh) ? "picked" : "not found in the series");
            log_line(line);
            {
                /* (where the session reads it: a server's copy when this machine's archive of its name differs) */
                char src[PATH_CAP + 160], l2[PATH_CAP + 200];
                if (apps_test_vehicle_source(g_mpjoin_veh, src, sizeof(src))) {
                    snprintf(l2, sizeof(l2), "mpjoin: the car's VEH read from %s", src);
                    log_line(l2);
                }
            }
        }
        if (!ok_t) {
            /* "Cannot find the current track (or rFm mismatch)" (spec_multijoueur 3.5): the client leaves. */
            net_close("Cannot find the current track (or rFm mismatch)");
            return -1;
        }
        return 1;
    }
    return 0;
}

/* Test mode for the PC emulator. ux0:data/rfvita/autotest.txt, a file that exists only in the emulator's
   copy of the data, loads the selected track at boot, can move on to the race and put the player in the
   car, and logs the AI every second ("fine": the first four every 0.1 s). Words: "race", "drive", "log",
   "fine", "form1" / "form2" (formation then standing start / rolling start), "yellow" (one full-course caution
   forced 120 s after the green), "cautions" (the steward calls them; without either the test has none), "laps=N"
   (race length in place of the player file's, to see the AI stop for fuel), "camtest" (30 s after getting in, leave
   the car for the monitor and press its camera buttons in turn, 8 s each, logging the view; "camhold": watch the
   leader from its cockpit and log its steering every second), "hudtest" (the MFD pages in turn, see hudtest_step),
   "pittest" (20 s after the green the player's car, 5 L of fuel and tyres worn to 0.9 / 0.75 / 0.6 / 0.45, is put on
   its pit box with its stop requested, as if it came down the lane; the stop is logged every second for 120 s; with
   "pitcall" the stop is asked at 12 s and the car waits on its box out of the lane until 20 s, so that the port's
   animated crew, crew.h, has come out when the car stops (and the cameras that follow the car show it come out);
   "pitstopgo" the same with a stop/go penalty of 10 s given first; "crewmirror" the animated crew mirrored),
   "seasontest" (at boot: logs the championship options read from the career file, sets FUEL USAGE X3 and TIRE WEAR
   X2 on the championship page and creates the first season of the rFm: the career file gets its season block),
   "aiwear" / "aihit" (20 s after the green, worn AI tyres / a hit on AI car 0: see autotest_ai), "replaytest" (instant
   replays, then the session's .Vcr played in the studio page: see replaytest_step), "replaycost" (the recorder's line
   every 5 s only), "weather=N" (the sessions' Weather option, 0 Sunny .. 3 Monsoon, 4 the random file, 5 the GDB's block, in
   place of the player file's; 9, test only, a frozen drying track: no rain, w_on 0.05, w_off 0.40), "veh=FILE.veh" (the
   player's car for the run, among the series' cars; the profile and the career keep their own); with "camhold":
   "camwait=S" (seconds in the car before the monitor, 30 without; the race only starts while the player sits in it),
   "camrow=K" (the standings' row watched), "camview=cockpit|tv|nose|swing|track", "camcycle=S" (those views in turn);
   "camdrive=S" (the player stays in the car, its own cameras in turn: the views at the screen's size); "camfix=tv|nose|
   swing|track" (that camera of the player's once in the car, kept: pictures; with "slowtime" the game's time at 0.12, as
   Ctrl+G); "occl=N" (the
   port's occlusion culling, occl.h: 0 off, else on with the tests of sum N).
   Without the file nothing changes. */
static int g_navtest; /* the script of k_scripts run, 0 none: see navtest_frame */
static char g_proftest_name[48]; /* "proftest=NAME" */
static char g_champ_season[64];  /* "champtest season=NAME" */
static int g_sessiontest; /* "sessiontest": see sessiontest_frame */
/* "uizone": the zone, the menus' scales and the mouse's mapping for a list of sizes, compared to the spec (display.h);
   "zonemenus": the menus laid out as the game lays them, in the zone (port choice ~Menus 4:3 off for the run). */
static int g_uizone;
static int g_feeltest;    /* "feeltest": the collision feelers of every accepted car (apps_feeler_test), before the menu */
static char g_feeltest_only[48]; /* "feeltest=PART": only the VEH whose path holds PART */
/* "matsurvey" (port tool, apps_material_survey): every car of the series loaded as the showroom loads it, one a frame of
   the menus held by the test, what became of its materials in <port dir>/matsurvey.txt, then the run ends;
   "matsurvey=PART" only the VEH whose path holds PART; with "matrace" each car's race model too (its meshes' poses, its
   steering wheel in the cockpit's view); with "matrain" its race model's rain on the cars too (spin.c spin_rain_report:
   how each material takes the rain, the parts its exposure leaves dry, the cabin's glass and the windscreen's water);
   "matrainonly" that alone (the showroom's model not loaded). */
static int g_matsurvey;
static char g_matsurvey_only[64];
/* "partsurvey" ("partsurvey=PART"; apps_part_survey): each distinct GEN of the series' cars loaded as the showroom loads
   it, what became of its meshes in <port dir>/partsurvey.txt, one a frame of the menus held by the test, then the run
   ends. */
static int g_partsurvey;
static char g_partsurvey_only[64];
static int g_parttest;    /* "parttest" ("parttest=PART"): feeltest with a line on each piece the car can lose */
static int g_carsurvey;   /* "carsurvey" ("carsurvey=PART"): every accepted car's files, lamps, sounds (apps_car_survey) */
static int g_soundsurvey; /* "soundsurvey" ("soundsurvey=PART"; "soundall": the current series' cars): their sounds (apps_sound_survey) */
static char g_soundsurvey_only[48];
static int g_upsurvey;    /* "upsurvey" ("upsurvey=PART"): every accepted car's HDV merged with its upgrade levels (apps_upgrade_survey) */
static char g_upsurvey_only[48];
static int g_tracksurvey; /* "tracksurvey" ("tracksurvey=PART+PART2+-PART3"): every track of the catalogue loaded and surveyed (apps_track_survey) */
static char g_tracksurvey_only[256];
static char g_upbuy_veh[96], g_upbuy_type[3][64]; /* "upbuytest": its car and its three levels (k_upbuytest) */
static int g_upbuy_level[3];
static int g_modcheck;    /* "modcheck": the names both the archives and the game's folder have, read now (modfs_check) */
static char g_carsurvey_only[48];
static int g_st_tap;      /* its press, given to the menu's frame */
static int g_st_laps;     /* "leadlap=N" (not "laps=", another word): the race leader has N laps before the player leaves the car */
static struct {
    int on, stage, race, drive, log, fine, frame, laps, grid, camtest, cam_step, cam_hold, to_monitor, pittest, seasontest, to_replay, cchsave, gaintest;
    int pitcall; /* "pitcall" (with "pittest"): the stop asked 8 s before the car is put on its box; 2 "pitstopgo" */
    int tyrelist; /* "tyrelist" (port tool): 3 s after the green, the player's compounds as the garage and the pit menu write them */
    int cam_row, cam_view, cam_wait, cam_cycle, cam_drive; /* "camrow=K", "camview=NAME", "camwait=S", "camcycle=S" of camhold; "camdrive=S" */
    int cam_fix, cam_fixed; /* "camfix=tv|nose|swing|track": the player's camera set once in the car and kept (pictures) */
    int slow_time;          /* "slowtime" with camfix: the game's time at 0.12 (Ctrl+G) once in the car (pictures of motion) */
    int aiwear, aihit, aipart, aipit, ai_done;
    float ai_at;
    /* "aipart=X,Y,Z,J[,DX,DY,DZ]": the hit's car-space point and impulse (default the nose, 20 000 N s) and the push
       (default backward); "plpart=X,Y,Z,J,T[,DX,DY,DZ]": the player's car takes such a hit T seconds after the green (its
       damage only, no push), N times at once with a ninth value N. */
    float aipart_at[7], plpart_at[9];
    int aipart_given, aipart_dir, plpart, plpart_t0, plpart_dir;
    /* "plpart2=X,Y,Z,J,T" (the soft pieces' tests): a second hit of the player's car, pushed backward, T s after the
       green; "piecelog": each piece's state (hanging, torn off, its mounts' and crease's strength taken) every half
       second of the driving frames after the green. */
    float plpart2_at[5];
    int plpart2, plpart2_t0, piecelog;
    int catalog; /* "catalog": every rFm's cars in the log */
    char page[160]; /* "page=A,B": show these menu pages instead of loading a track (see autotest_open_pages) */
    char rfm[64];  /* "rfm=FILE.rfm": this series for the run, the profile's choice left as it is */
    char veh[64];  /* "veh=FILE.veh": the player's car for the run, among the series' cars, the profile's choice left as it is */
    uint64_t cam_t0, pit_t0, ai_t0;
    char track[48]; /* "track=NAME": the circuit to load */
    int opponents;  /* "opponents=N": the AI cars of the race weekend (stage E tests); -1 the profile's */
    int session;    /* "session=N" (without "race"): the weekend's N-th session after the first (the monitor's Next Session) */
    /* Autocalibrate AI Mode and the kiosk (spec_petits_systemes 2, 9): "testday" a test day with opponents (Private
       Test Day 0, Testing mode), "autocal" the key at 1, "chat=TEXT@T" TEXT typed in the chat at the session clock T
       ("_" for a space, "~" for an underscore: the game's ISI_ words), "kiosk" the run stays in the menus (the main menu's idle counter), "kioskkey=T" a key T s into
       the kiosk's session. All for the run only, never saved. */
    int testday, autocal, kiosk, chat_sent;
    /* "tomonitor=T": the player leaves the car for the monitor at the session clock T (the monitor's page, as Escape),
       nothing else pressed. "redrive=T": at the monitor, the monitor's DRIVE pressed at the session clock T (the car
       prepared from the garage's setup, then the player in it, apps_test_drive), as the player does after Escape.
       "redrivereal=S": the same DRIVE S seconds of real time after "tomonitor" left the car (the session's clock waits
       while the monitor's instant replay plays: Auto Monitor Replay). */
    float to_monitor_at, redrive_at, redrive_real;
    uint64_t redrive_real_us;
    /* "crewescape=S" (port tool, the animated crew): Escape S seconds after the crew's release (the pittest stop starts on
       the wall clock; S < 0: before it, during the service); "crewdrive=S": the monitor's DRIVE S seconds after that
       Escape; "crewnext=S": the weekend's next session S seconds after it (as the monitor's NEXT SESSION). "nextat=T"
       (port tool): at the monitor, the weekend's next session at the session's clock T (next_at: when it is due) */
    float crew_escape, crew_drive, crew_next, next_at;
    /* "moncam=G" (port tool): at the monitor, 3 s after "tomonitor" or "crewescape" left the car, the monitor's camera
       button of group G pressed (0 driving, 1 onboard, 2 swingman, 3 spectator, 4 tracking: race_camera_press) */
    int mon_cam;
    float mon_cam_at;
    /* "escmenu=T,S[,C]" (port tool): the menu of Escape opened at the session clock T in the car, closed S seconds later
       (the wall clock's: the menu pauses the session) by its choice C (0 Cancel, 1 Exit To Monitor, 2 Restart Race);
       esc_state 0 waiting, 1 open, 2 done */
    float esc_at, esc_hold;
    int esc_choice, esc_state, esc_frames;
    uint64_t esc_t0;
    float kiosk_key, chat_at;
    char chat[96];
    uint64_t kiosk_t0;
} g_auto;

/* Test word "seq=ITEM,ITEM,..." (autotest.txt, with track=NAME; PORTING "The newlib heap, decoding and raising
   the textures"): several race loads in one run, back to the main menu between two, as a player does in one session. An
   item with '=' is an option for the loads that follow, in use for the run only and never saved (Texture_Detail=1:
   the key's spaces written '_'; "filter=CLASS|CLASS" is the opponents' class filter, in place of the career's;
   "series=FILE.rfm" changes the series as the series list does, without writing the profile's choice); any other item
   is a car of the series (FILE.veh), loaded on the track, kept
   "seqsecs=N" seconds (25) once the session is up, then left by the main menu's way out (leave_session). The menu
   then runs 3 s (the showroom loads its car, vitaGL gives the session's memory back) before the next item.
   "seqmenu=F" (PORTING "Return to the menu after a session on the console"): the menus are held F frames before the
   first load and after each session (180 without), and their screen is written to <port dir>/seqmenu_NN.tga at the
   last of them, before the next load (NN 00 the menu before the first session). With "seqmenu=F", a "series=" item
   holds the menus F frames again after the change, with their picture, before the next item (PORTING "Change of
   series (port choice)": the new series' showroom, and as many frames of its menus before the load as a start on it
   gives). */
static struct {
    char items[16][48];
    int n, at, menu_frames;
    int secs;
    int hold; /* "seqmenu=F": the menus' frames before each load, a picture at the last; 0 the default (30 / 180, none) */
    int shots;
    int quit; /* "seqquit": the program ends after the last item's menu (the emulator's runs end by themselves) */
    uint64_t t0;
    char *status; /* the menus' help band's start line (main's status), cap bytes */
    size_t status_cap;
    /* "seedload" (port tool, PORTING "Change of series (port choice)"): the game's generator seeded again just before
       each load, with seed=N's value (1 without): two runs whose menus drew a different count before the load (a start
       on a series, a change to it) load the same field and drive the same session */
    int seed_load;
    unsigned seed;
} g_seq;

/* "seqmenu=F": the menu's screen before the next load (seqmenu_NN.tga). */
static void seq_menu_shot(void) {
    char path[PATH_CAP], line[PATH_CAP + 64];
    snprintf(path, sizeof(path), "%s/seqmenu_%02d.tga", plat_port_dir(), g_seq.shots);
    if (!g_shot_log_only) glview_shot(path);
    snprintf(line, sizeof(line), "seqmenu: the menu's picture %d: %s", g_seq.shots, path);
    log_line(line);
    g_seq.shots++;
}

/* The options before the next car, then the car: 1 when a load is to be asked for, 2 when the menus are held again
   first (a change of series with "seqmenu="), 0 at the end of the list. */
static int seq_next(void) {
    char line[160];
    while (g_seq.at < g_seq.n) {
        char *item = g_seq.items[g_seq.at++];
        char *eq = strchr(item, '=');
        if (eq) {
            char key[48];
            int k;
            *eq = 0;
            if (strcmp(item, "series") == 0) {
                snprintf(line, sizeof(line), "seq: series %s: %s", eq + 1, apps_test_series(eq + 1) ? apps_status() : "not found");
                log_line(line);
                *eq = '=';
                /* The help band's line of the start, the new series' as a start on it shows it. */
                if (g_seq.status) str_copy(g_seq.status, g_seq.status_cap, apps_status());
                if (g_seq.hold) return 2;
                continue;
            }
            if (strcmp(item, "track") == 0) {
                /* "track=NAME": the circuit of the loads that follow, picked as track= picks the first one. */
                snprintf(line, sizeof(line), "seq: track %s for the loads that follow: %s", eq + 1, apps_pick_track(eq + 1) ? "picked" : "not found");
                log_line(line);
                *eq = '=';
                continue;
            }
            if (strcmp(item, "filter") == 0) {
                apps_test_filter(eq + 1);
                snprintf(line, sizeof(line), "seq: opponents' filter %s for the loads that follow (this run only)", eq + 1);
                log_line(line);
                *eq = '=';
                continue;
            }
            str_copy(key, sizeof(key), item);
            for (k = 0; key[k]; k++) {
                if (key[k] == '_') key[k] = ' ';
            }
            settings_test_value(key, (float)atof(eq + 1));
            snprintf(line, sizeof(line), "seq: %s = %s for the loads that follow (this run only)", key, eq + 1);
            log_line(line);
            *eq = '=';
            continue;
        }
        snprintf(line, sizeof(line), "seq: item %d of the run, %s%s", g_seq.at, item, apps_test_vehicle(item) ? "" : " (not found in the series)");
        log_line(line);
        return 1;
    }
    log_line("seq: done");
    return 0;
}

/* Emulator test word "lcdtest" (autotest.txt), with "drive" and a car with a LCD (rfm=OWChallenge06.rfm: the rTrainer).
   In the car, each MFD page is shown 8 s in turn, changed by Display Mode as in the game (the HUD's MFD hidden from the
   fifth page on); 6 s into each, "lcdtest shot <name>" goes to the log with the LCD's texts and their pixels, and the
   LCD's picture to ux0:data/rfvita/lcd_<name>.tga (CPU faces only). Then an instant replay (the LCD stays empty), then
   the car is left for the monitor, an AI car watched from its cockpit and its seven pages taken the same way ("... N/A"
   for pages 2 to 5); "lcdtest done" at the end. Without the word nothing changes. */
static int g_lcdtest;
static int g_lcd_step, g_lcd_sub, g_lcd_n, g_lcd_shots, g_lcd_seen_page = -1, g_lcd_pressed;
static uint64_t g_lcd_next;

/* Every change of page and of view in the log, with the test's own press (another one comes from the controller). */
static void lcdtest_watch(void) {
    static char view[32];
    char line[160];
    if (hud_page() != g_lcd_seen_page) {
        snprintf(line, sizeof(line), "lcdtest page %d -> %d (%s)", g_lcd_seen_page, hud_page(), g_lcd_pressed ? "test" : "other");
        log_line(line);
        g_lcd_seen_page = hud_page();
    }
    g_lcd_pressed = 0;
    if (strcmp(view, race_camera_name()) != 0) {
        str_copy(view, sizeof(view), race_camera_name());
        snprintf(line, sizeof(line), "lcdtest view %s", view);
        log_line(line);
    }
}

static void lcdtest_shot(const char *what) {
    char line[1800], name[24], path[PATH_CAP];
    snprintf(name, sizeof(name), "%02d_%s%d", g_lcd_shots++, what, hud_page());
    snprintf(path, sizeof(path), "%s/lcd_%s.tga", plat_port_dir(), name);
    snprintf(line, sizeof(line), "lcdtest shot %s page %d view %s watched %d ignition %d picture %d", name, hud_page(), race_camera_name(),
             race_watched_ai(), phys_ignition(), cockpit_lcd_dump(path));
    log_line(line);
    if (cockpit_lcd_trace(line, sizeof(line))) log_line(line);
}

/* In the car (drive_frame, which hands the HUD's commands). */
static void lcdtest_drive(HudInput *hi) {
    uint64_t now = thread_now_us();
    char line[1200];
    if (!g_lcdtest || g_lcd_step >= 10) return;
    lcdtest_watch();
    if (!g_lcd_next) {
        cockpit_report(line, sizeof(line));
        log_line(line);
        cockpit_lcd_trace(line, 4); /* from now on the LCD keeps its texts for the log */
        g_lcd_next = now + 6000000ull;
        return;
    }
    if (now < g_lcd_next) return;
    if (g_lcd_step < 7) {
        if (g_lcd_sub == 0) {
            lcdtest_shot("car");
            g_lcd_sub = 1;
            g_lcd_next = now + 2000000ull;
        } else {
            if (g_lcd_step == 4) hi->toggle_mfd = 1;
            hi->display_mode = 1;
            g_lcd_pressed = 1;
            g_lcd_step++;
            g_lcd_sub = 0;
            g_lcd_next = now + 6000000ull;
        }
    } else if (g_lcd_step == 7) {
        log_line(race_instant_replay() ? "lcdtest replay" : "lcdtest replay refused");
        g_lcd_step = 8;
        g_lcd_next = now + 5000000ull;
    } else if (g_lcd_step == 8) {
        lcdtest_shot("replay");
        if (race_instant_active()) race_instant_replay_stop();
        g_lcd_step = 9;
        g_lcd_next = now + 3000000ull;
    } else {
        race_stop_drive();
        g_auto.to_monitor = 1;
        g_lcd_step = 10;
        log_line("lcdtest: monitor");
    }
}

/* At the monitor (autotest_log): an AI car in its cockpit, its pages in turn. */
static void lcdtest_monitor(void) {
    uint64_t now = thread_now_us();
    if (!g_lcdtest || g_lcd_step < 10 || g_lcd_step >= 12 || !race_active() || race_driving()) return;
    lcdtest_watch();
    if (g_lcd_step == 10) {
        RaceStanding st[race_field_n()];
        int n = race_standings(st, race_field_n()), r, k;
        for (r = 0; r < n && st[r].ai < 0; r++) {
        }
        race_watch_row(r < n ? r : 0);
        for (k = 0; k < 4 && strcmp(race_camera_name(), "Cockpit") != 0; k++) race_camera_press(RACE_CAMS_DRIVING);
        g_lcd_step = 11;
        g_lcd_sub = 0;
        g_lcd_n = 0;
        g_lcd_next = now + 6000000ull;
        return;
    }
    if (now < g_lcd_next) return;
    if (g_lcd_sub == 0) {
        lcdtest_shot("ai");
        g_lcd_sub = 1;
        g_lcd_next = now + 2000000ull;
    } else {
        hud_display_mode();
        g_lcd_pressed = 1;
        lcdtest_watch();
        g_lcd_sub = 0;
        g_lcd_next = now + 6000000ull;
        if (++g_lcd_n >= 7) {
            log_line("lcdtest done");
            g_lcd_step = 12;
        }
    }
}

/* camtest: the monitor's camera buttons in turn. -1 watches the first row (an AI once we retired), -2 the second,
   -3 the player's row (the last). */
static void autotest_cams(void) {
    static const int seq[] = {-1, RACE_CAMS_DRIVING, RACE_CAMS_DRIVING, RACE_CAMS_DRIVING, RACE_CAMS_ONBOARD, RACE_CAMS_ONBOARD,
                              RACE_CAMS_ONBOARD, RACE_CAMS_ONBOARD, RACE_CAMS_SWINGMAN, RACE_CAMS_TRACKING, RACE_CAMS_TRACKING,
                              RACE_CAMS_SPECTATOR, RACE_CAMS_SPECTATOR, RACE_CAMS_SPECTATOR, RACE_CAMS_TRACKING, -2,
                              RACE_CAMS_DRIVING, -3, RACE_CAMS_TRACKING};
    uint64_t now = thread_now_us();
    char line[160];
    if (!g_auto.on || !g_auto.camtest || g_auto.stage != 2 || !race_active()) return;
    if (!g_auto.cam_t0) g_auto.cam_t0 = now;
    if (race_driving() && g_auto.cam_fix > 0) {
        /* "camfix=NAME" (port tool, pictures): that camera once, then kept. */
        static const char *const k_fix[3] = {"Cockpit", "TV Cockpit", "Nose"};
        int k;
        if (g_auto.cam_fixed) return;
        g_auto.cam_fixed = 1;
        if (g_auto.cam_fix == 3) race_camera_press(RACE_CAMS_SWINGMAN);
        else if (g_auto.cam_fix == 4) race_camera_press(RACE_CAMS_TRACKING);
        else
            for (k = 0; k < 4 && strcmp(race_camera_name(), k_fix[g_auto.cam_fix]) != 0; k++) race_camera_press(RACE_CAMS_DRIVING);
        if (g_auto.slow_time) race_time_slow_command();
        snprintf(line, sizeof(line), "camtest view %s (camfix)", race_camera_name());
        log_line(line);
        return;
    }
    if (race_driving() && g_auto.cam_drive > 0) {
        /* "camdrive=S": the player stays in the car and its own cameras change every S seconds: cockpit, TV cockpit,
           nosecam, swingman, a trackside camera (the views at the screen's size, which the monitor's window does not
           give). */
        static const char *const k_name[3] = {"Cockpit", "TV Cockpit", "Nose"};
        static const int k_next[5] = {1, 2, 3, 4, 0};
        if (now - g_auto.cam_t0 > (uint64_t)g_auto.cam_drive * 1000000ull) {
            int k, v = g_auto.cam_view = k_next[g_auto.cam_view];
            g_auto.cam_t0 = now;
            if (v == 3) race_camera_press(RACE_CAMS_SWINGMAN);
            else if (v == 4) race_camera_press(RACE_CAMS_TRACKING);
            else
                for (k = 0; k < 4 && strcmp(race_camera_name(), k_name[v]) != 0; k++) race_camera_press(RACE_CAMS_DRIVING);
            snprintf(line, sizeof(line), "camtest view %s (driving)", race_camera_name());
            log_line(line);
        }
        return;
    }
    if (race_driving()) {
        if (now - g_auto.cam_t0 > (uint64_t)g_auto.cam_wait * 1000000ull) {
            race_stop_drive();
            g_auto.cam_t0 = now;
            g_auto.cam_step = 0;
            g_auto.to_monitor = 1;
            log_line("camtest: monitor");
        }
        return;
    }
    {
        /* Each change of view (a trackside switch included) with the session clock. */
        static char last[32];
        if (strcmp(last, race_camera_name()) != 0) {
            char clock[32];
            str_copy(last, sizeof(last), race_camera_name());
            race_session_clock(clock, sizeof(clock));
            snprintf(line, sizeof(line), "camtest view %s at %s", last, clock);
            log_line(line);
        }
    }
    if (g_auto.cam_hold) {
        static uint64_t last;
        if (g_auto.cam_step == 0) {
            /* "camrow=K": the car of row K of the standings (0, the leader, without it); "camview=cockpit|tv|nose|swing|
               track": its camera (the cockpit without it). */
            static const char *const k_name[3] = {"Cockpit", "TV Cockpit", "Nose"};
            int k, v = g_auto.cam_view;
            race_watch_row(g_auto.cam_row);
            if (v == 3) race_camera_press(RACE_CAMS_SWINGMAN);
            else if (v == 4) race_camera_press(RACE_CAMS_TRACKING);
            else
                for (k = 0; k < 4 && strcmp(race_camera_name(), k_name[v]) != 0; k++) race_camera_press(RACE_CAMS_DRIVING);
            g_auto.cam_step = 1;
            g_auto.cam_t0 = now;
        }
        if (g_auto.cam_cycle > 0 && now - g_auto.cam_t0 > (uint64_t)g_auto.cam_cycle * 1000000ull) {
            /* "camcycle=S": every S seconds the next of cockpit, TV cockpit, swingman, trackside. */
            static const int k_next[5] = {1, 3, 0, 4, 0};
            g_auto.cam_view = k_next[g_auto.cam_view];
            g_auto.cam_step = 0;
        }
        if (now - last >= 500000ull) {
            last = now;
            snprintf(line, sizeof(line), "camhold %s ai %d steer %.3f", race_camera_name(), race_watched_ai(), ai_steer_input(race_watched_ai()));
            log_line(line);
        }
        {
            /* The drawing's counts every 5 s, as while driving ("prof gpu:"): the watched car's views along its lap. */
            static uint64_t last5;
            static int frames;
            frames++;
            if (!last5) last5 = now;
            if (now - last5 >= 5000000ull) {
                char big[1200];
                glview_stats_line(big, sizeof(big), frames);
                log_line(big);
                occl_stats_line(big, sizeof(big), frames);
                log_line(big);
                last5 = now;
                frames = 0;
            }
        }
        return;
    }
    if (g_auto.cam_step >= (int)(sizeof(seq) / sizeof(seq[0])) || now - g_auto.cam_t0 < 8000000ull) return;
    g_auto.cam_t0 = now;
    {
        int code = seq[g_auto.cam_step++];
        if (code == -1) race_watch_row(0);
        else if (code == -2) race_watch_row(1);
        else if (code == -3) {
            RaceStanding st[race_field_n()];
            race_watch_row(race_standings(st, race_field_n()) - 1);
        } else {
            race_camera_press(code);
        }
        snprintf(line, sizeof(line), "camtest %d: code %d -> group %d view %s watched %d", g_auto.cam_step, code, race_camera_group(),
                 race_camera_name(), race_watched_ai());
        log_line(line);
    }
}

/* "tyrelist": once, 3 s after the green, the compounds of the player's car as the garage's spinner and the pit menu's
   tyre line write them (a car's TBC from a mod archive, the launcher's rain tyres: the names the player sees). */
static void autotest_tyrelist(void) {
    static uint64_t t0;
    static int done;
    char a[600], b[600], line[1300];
    if (!g_auto.on || !g_auto.tyrelist || done || g_auto.stage != 2 || !race_active() || !race_green()) return;
    if (!t0) t0 = thread_now_us();
    if (thread_now_us() - t0 < 3000000ull) return;
    done = 1;
    if (!garage_test_compounds(a, sizeof(a))) snprintf(a, sizeof(a), "none");
    if (!race_test_pit_tyres(b, sizeof(b))) snprintf(b, sizeof(b), "none");
    snprintf(line, sizeof(line), "tyrelist: the player's compounds: garage (front) %s; pit menu (tyres) %s", a, b);
    log_line(line);
}

/* Called every frame once the session is up, in the menus and while driving. */
static void autotest_pit(void) {
    uint64_t now = thread_now_us();
    char line[400];
    if (!g_auto.on || !g_auto.pittest || g_auto.stage != 2 || !race_active() || !race_green()) return;
    static const float wear[4] = {0.9f, 0.75f, 0.6f, 0.45f};
    if (!g_auto.pit_t0) g_auto.pit_t0 = now;
    if (g_auto.pittest == 1 && !g_pittest_page && now - g_auto.pit_t0 > 12000000ull) {
        /* The worn tyres first, on the vehicle status page of the MFD for 8 s. */
        int k;
        phys_set_fuel(5.0f);
        for (k = 0; k < 4; k++) phys_set_tyre_wear(k, wear[k]);
        g_pittest_page = 1;
        log_line("pittest: tyres worn, vehicle status page");
        /* "pitcall": the stop asked now, 8 s before the car is on its box (the crew comes out first, crew.h). */
        if (g_auto.pitcall) {
            race_test_pit_request(g_auto.pitcall == 2);
            log_line(g_auto.pitcall == 2 ? "pittest: stop/go given, stop asked (pitstopgo)" : "pittest: stop asked (pitcall)");
        }
    }
    if (g_auto.pittest == 1 && now - g_auto.pit_t0 > 20000000ull) {
        race_test_pitstop(5.0f, wear);
        g_auto.pittest = 2;
        g_auto.pit_t0 = now;
        log_line("pittest: on the pit box");
    }
    if (g_auto.pittest >= 2 && g_auto.pittest < 122 && now - g_auto.pit_t0 > (uint64_t)(g_auto.pittest - 2) * 1000000ull) {
        g_auto.pittest++;
        if (race_test_pit_line(line, sizeof(line))) log_line(line);
    }
}

/* "aiwear": 20 s after the green every AI car's tyres are worn to tread 0.15 (the AE86's rear wear grip, 0.79, is then
   under its AIPitThreshold of 0.85: the cars pit for tyres at their next line); "aihit": AI car 0 takes an
   aerodynamic hit of 0.8 at the same moment (drag excess 0.18 > 0.15: it pits for repairs). */
static void autotest_ai(void) {
    if (!g_auto.on || (!g_auto.aiwear && !g_auto.aihit && !g_auto.aipart && !g_auto.aipit) || g_auto.ai_done ||
        (g_auto.stage != 2 && !net_dedicated()) || !race_active() || !race_green())
        return;
    /* 1 200 frames after the green (20 s at 60 frames a second): counted in frames, so that a headless run (no frame wait)
       and runs with any number of simulation workers meet the same moment. "aiat=S" (a dedicated server too, whose loop
       turns at its own rate): at S s of the session's clock, AI car 0 running on the track (out of its garage and the
       lane). */
    if (g_auto.ai_at > 0) {
        if (race_clock() < g_auto.ai_at || ai_in_garage(0) || ai_in_lane(0)) return;
    } else if (++g_auto.ai_t0 < 1200)
        return;
    g_auto.ai_done = 1;
    if (g_auto.aiwear) {
        ai_test_tyres(0.15f);
        log_line("aiwear: AI tyres worn to tread 0.15");
    }
    if (g_auto.aihit) {
        ai_test_hit(0, 0.8f);
        log_line("aihit: AI 0 hit (aero 0.8)");
    }
    if (g_auto.aipit) {
        /* "aipit" (port tool, the animated crews, crew.h): every AI car on the track asks for a stop */
        ai_test_pit();
        log_line("aipit: every AI car asks for a stop");
    }
    if (g_auto.aipart) {
        /* "aipart" (PORTING "Detached parts and objects (the game's rule)"): AI car 0 takes the damage of a 20 000 N s
           hit at its nose (its front wing, and what else lies within the radius, may come off and become objects);
           "aipart=X,Y,Z,J" at that car-space point with that impulse. */
        char line[160];
        ai_test_part(0, g_auto.aipart_given ? g_auto.aipart_at[3] : 20000.0f, g_auto.aipart_given ? g_auto.aipart_at : 0,
                     g_auto.aipart_dir ? g_auto.aipart_at + 4 : 0);
        if (g_auto.aipart_given)
            snprintf(line, sizeof(line), "aipart: AI 0 hit at (%.2f %.2f %.2f) (%.0f N s)", g_auto.aipart_at[0], g_auto.aipart_at[1],
                     g_auto.aipart_at[2], g_auto.aipart_at[3]);
        else
            snprintf(line, sizeof(line), "aipart: AI 0 hit at its nose (20000 N s)");
        log_line(line);
    }
}

/* "plpart=X,Y,Z,J,T" (PORTING "Detached parts: what can come off, and the pieces' centring (the game's rule)"): T
   seconds after the green (in frames), the player's car takes the damage of a hit of J N s at the car-space point (X, Y,
   Z), without its push; its bent wheels go to the log then. */
static void autotest_plpart(void) {
    char line[1400];
    float toe[4], camber[4];
    if (g_auto.on && g_auto.piecelog && race_active() && race_green() && race_driving()) {
        static int frame;
        if (frame++ % 30 == 0) {
            size_t n = (size_t)snprintf(line, sizeof(line), "piecelog: t %.2f", (double)race_clock());
            int i;
            for (i = 0; i < PHYS_PARTS && n < sizeof(line); i++) {
                float hurt[3], air[4];
                int semi, cut, off;
                if (!phys_test_piece(i, hurt, &semi, &cut, &off, air) || (!semi && !cut && !off && hurt[0] == 0 && hurt[1] == 0 && hurt[2] == 0)) continue;
                n += (size_t)snprintf(line + n, sizeof(line) - n, "; piece %d hanging %d cut %d off %d hurt %.2f %.2f %.2f", i, semi, cut, off, hurt[0], hurt[1], hurt[2]);
                if (semi && n < sizeof(line))
                    n += (size_t)snprintf(line + n, sizeof(line) - n, " (half %.3f m2, crease %.0f N, mounts %.0f N, pull %.0f N)", air[0], air[1], air[2], air[3]);
            }
            log_line(line);
        }
    }
    if (g_auto.on && g_auto.plpart2 > 0 && race_active() && race_green() && race_driving() &&
        ++g_auto.plpart2_t0 >= (int)(g_auto.plpart2_at[4] * 60.0f + 0.5f)) {
        g_auto.plpart2 = -1;
        phys_test_damage(g_auto.plpart2_at[3], g_auto.plpart2_at, (const float[3]){0.0f, 0.0f, 1.0f});
        snprintf(line, sizeof(line), "plpart2: player hit at (%.2f %.2f %.2f) (%.0f N s); parts gone %#x", g_auto.plpart2_at[0], g_auto.plpart2_at[1],
                 g_auto.plpart2_at[2], g_auto.plpart2_at[3], phys_parts_gone());
        log_line(line);
    }
    if (!g_auto.on || !g_auto.plpart || g_auto.plpart < 0 || !race_active() || !race_green() || !race_driving()) return;
    if (++g_auto.plpart_t0 < (int)(g_auto.plpart_at[4] * 60.0f + 0.5f)) return;
    g_auto.plpart = -1;
    {
        int n = g_auto.plpart_dir > 1 ? g_auto.plpart_dir : 1, k;
        for (k = 0; k < n; k++)
            phys_test_damage(g_auto.plpart_at[3], g_auto.plpart_at, g_auto.plpart_dir ? g_auto.plpart_at + 5 : (const float[3]){0.0f, 0.0f, 1.0f});
    }
    phys_test_bends(toe, camber);
    snprintf(line, sizeof(line),
             "plpart: player hit at (%.2f %.2f %.2f) (%.0f N s); bends toe %.4f %.4f %.4f %.4f camber %.4f %.4f %.4f %.4f rad; parts gone %#x",
             g_auto.plpart_at[0], g_auto.plpart_at[1], g_auto.plpart_at[2], g_auto.plpart_at[3], toe[0], toe[1], toe[2], toe[3], camber[0],
             camber[1], camber[2], camber[3], phys_parts_gone());
    log_line(line);
    {
        /* ~Hub Damage: the hubs the hit moved (the loaded car's, before the steps hand them to the drawing). */
        PhysHub hb;
        float drag[4];
        int w;
        size_t n;
        phys_test_hubs(&hb, drag);
        n = (size_t)snprintf(line, sizeof(line), "plpart: hubs");
        for (w = 0; w < 4 && n < sizeof(line); w++)
            n += (size_t)snprintf(line + n, sizeof(line) - n, " %d: shift (%+.3f %+.3f) toe %+.2f camber %+.2f deg set %.2f rub %.0f N m;", w, hb.shift[w][0],
                                  hb.shift[w][2], hb.turn[w][0] * 57.29578f, hb.turn[w][1] * 57.29578f, hb.set[w], drag[w]);
        log_line(line);
    }
}

/* "replayscan" (with "replaytest", port tool; PORTING "AI: rain tyres at a stop (the port's choice ~AI Weather Tyre
   Stops)"): at each second of the session's clock, then of the file's playback (played at x4 from its start instead of
   the studio's buttons), the weather (rain, wetness on and off the path) and the slots of the cars in the pits (the
   player's 0, AI car i at i + 1, as the recording numbers them): the two lists say whether the replay shows the
   session's weather and stops. */
static int g_replayscan;

static void replayscan_line(const char *what, int t, int replayed) {
    char line[700];
    size_t n;
    int i;
    n = (size_t)snprintf(line, sizeof(line), "%s: t=%d wx %.3f %.3f %.3f pits", what, t, weather_rain(), weather_wet_on(), weather_wet_off());
    for (i = 0; i < ai_count() && n + 8 < sizeof(line); i++) {
        int in = 0;
        if (replayed) {
            ReplayView v;
            in = replay_view(i + 1, &v) && v.in_pits;
        } else {
            AiIncident inc;
            in = ai_incident(i, &inc) && inc.where == 2;
        }
        if (in) n += (size_t)snprintf(line + n, sizeof(line) - n, " %d", i + 1);
    }
    log_line(line);
}

static void replayscan_session(void) {
    static int last = -1;
    int t;
    if (!g_replayscan || g_auto.stage != 2 || !race_active() || race_replay_mode_on()) return;
    t = (int)floorf(race_clock());
    if (t == last) return;
    last = t;
    replayscan_line("scan", t, 0);
}

/* replaytest, after the drive: the session closed (the .Vcr written), the REPLAY page, its first file played in the
   studio page, then left (the file written again with its timeline). */
static void autotest_replay(void) {
    static int stage, mark = -1;
    uint64_t now = thread_now_us();
    int sec;
    char line[300];
    if (!g_replaytest || !g_rt_t0 || g_auto.stage != 2) return;
    sec = (int)((now - g_rt_t0) / 1000000ull);
    if (stage == 0 && sec >= 150) {
        if (race_driving()) race_stop_drive();
        if (race_active()) race_unload();
        if (replay_debug_line(line, sizeof(line))) log_line(line);
        g_auto.to_replay = 1;
        stage = 1;
        mark = sec;
    } else if (stage == 1 && sec >= mark + 3) {
        int n = apps_replay_pick(0);
        snprintf(line, sizeof(line), "replaytest: %d replay files", n);
        log_line(line);
        if (apps_replay_describe(line, sizeof(line))) log_line(line);
        apps_button("APP_BUTTON_PLAYREPLAY");
        stage = 2;
        mark = sec;
    } else if (stage == 2 && race_replay_mode_on()) {
        replay_command(g_replayscan ? REPLAY_FAST_FORWARD : REPLAY_PLAY);
        log_line("replaytest: file loaded, play");
        stage = 3;
        mark = sec;
    } else if (stage == 2 && sec > mark + 60) {
        log_line("replaytest: file not loaded");
        stage = 9;
    } else if (stage == 3 && g_replayscan) {
        /* replayscan: the file at x4 to its end, a line at each second of its time. */
        static int last_t = -1;
        double t0 = 0, t1 = 0;
        int t = (int)floor(replay_time());
        replay_range(&t0, &t1);
        if (t != last_t) {
            last_t = t;
            replayscan_line("replayscan", t, 1);
        }
        if (replay_time() >= t1 - 0.5 || sec > mark + 900) {
            log_line("replaytest done");
            stage = 9;
        }
    } else if (stage == 3) {
        static int last = -1;
        int now_k = sec - mark, k;
        if (now_k == last) return;
        /* The studio's buttons as the page presses them (spec_replay 9.7): the next car (its camera into the clip), Split,
           Copy, a bookmark, Move Right, undo, Save As, then near the end; a second skipped by a long frame still has its
           step, in order. */
        for (k = last + 1; k <= now_k && stage == 3; k++) {
            if (k == 10) apps_button("APP_BUTTON_RF_FF");
            if (k == 14) apps_button("APP_BUTTON_RF_PLAY");
            if (k == 16) apps_button("APP_BUTTON_REPLAYCHANGEVEHICLE");
            if (k == 18) apps_button("APP_BUTTON_RF_CUT");
            if (k == 20) apps_button("APP_BUTTON_RF_COPY");
            if (k == 22) {
                race_camera_press(RACE_CAMS_TRACKING);
                apps_button("APP_BUTTON_RF_ADDBOOKMARK");
            }
            if (k == 24) apps_button("APP_BUTTON_RF_MOVEFORWARD");
            if (k == 26) studio_undo();
            if (k == 28) race_camera_press(RACE_CAMS_DRIVING);
            if (k == 30) {
                textinput_set("APP_RF_SAVEAS_TEXT", "replaytest_saved");
                apps_button("APP_RF_SAVEAS_BUTTON");
            }
            if (k == 34) apps_button("APP_BUTTON_RF_PAUSE");
            if (k == 37) {
                apps_button("APP_BUTTON_RF_TOEND");
                apps_button("APP_BUTTON_RF_PREV");
                apps_button("APP_BUTTON_RF_PLAY");
            }
            if (k == 41) {
                /* The replay left: its file written again with its timeline (sub_4513A0). */
                race_unload();
                log_line("replaytest: replay left");
            }
            if (k == 45) {
                log_line("replaytest done");
                stage = 9;
            }
        }
        last = now_k;
        replaytest_log("file");
        if (now_k % 10 == 0) {
            /* The playback's memory in the studio (the drive's block of measures does not run here). */
            replay_prof_line(line, sizeof(line), 1);
            log_line(line);
        }
    }
}

/* Test word "wingshots=T1,T2,..." (port tool, PORTING "Soft pieces in the replays and at the monitor (port choice)"): a
   picture of the screen at each moment Ti of the time drawn (the session's clock live, the replay's time in a replay:
   the same moment of the race), up to 32 moments, in each place the run passes through: in the car
   (<port dir>/ws_live_II.tga), at the monitor (ws_mon_II), in an instant replay in the car (ws_inst_II), in the
   monitor's instant replay (ws_monrp_II), in a file played in the studio (ws_file_II); each place takes each moment
   once, at the first frame drawn at or past it (less than 0.5 s past: a moment jumped over is left), its time in the
   log. With "viewat=" the pictures of every place are taken from the same place in the watched car's space (with
   "camfix=swing camfixnow" in the car; at the monitor its swingman camera on the player's car; the studio's clip is
   given the swingman camera). "softrerun": the replays run
   the soft pieces again instead of drawing their records (as before 25 November 2026: the comparison's "before"). The run
   records (Record Replays for the run). "wingstudio=S": at the session's clock S (in the car or at the monitor) the
   session is left (its .Vcr written), the REPLAY page opened and its first file played in the studio from 1 s before
   the first moment; the program ends 30 frames after the studio's last picture (without "wingstudio": 30 frames after
   the last picture of the monitor). */
#define WSHOT_MAX 32
#define WSHOT_PLACES 5
static const Page *g_bare_page; /* (below: the studio page shown bare) */
static float g_wshot_t[WSHOT_MAX];
static int g_wshot_n, g_wshot_done[WSHOT_PLACES], g_wshot_end, g_wshot_full, g_wshot_mon_frames;
static float g_wstudio_at = -1.0f;
static int g_wstudio_stage;
static uint64_t g_wstudio_us;

static void wingshots_frame(void) {
    static const char *const place[WSHOT_PLACES] = {"live", "mon", "inst", "monrp", "file"};
    char path[PATH_CAP], line[PATH_CAP + 128];
    double t;
    int p, shot = -1;
    if (!g_wshot_n) return;
    if (g_wshot_end && ++g_wshot_end > 30) {
        log_line("wingshots: the last picture taken, the test ends");
        plat_exit();
        return;
    }
    if (g_wstudio_at >= 0.0f) {
        /* The session left for the studio, its first file played from before the first moment. */
        if (g_wstudio_stage == 0 && race_active() && !race_replay_mode_on() && race_clock() >= g_wstudio_at) {
            snprintf(line, sizeof(line), "wingstudio: the session left at %.2f s", (double)race_clock());
            log_line(line);
            if (race_driving()) race_stop_drive();
            race_unload();
            if (replay_debug_line(line, sizeof(line))) log_line(line);
            g_auto.to_replay = 1;
            g_wstudio_stage = 1;
            g_wstudio_us = thread_now_us();
            return;
        }
        if (g_wstudio_stage == 1 && thread_now_us() - g_wstudio_us > 3000000u) {
            snprintf(line, sizeof(line), "wingstudio: %d replay files", apps_replay_pick(0));
            log_line(line);
            apps_button("APP_BUTTON_PLAYREPLAY");
            g_wstudio_stage = 2;
            return;
        }
        if (g_wstudio_stage == 2 && race_replay_mode_on() && replay_file_active()) {
            /* The studio's maximized page, shown bare (as Enter shows it): the replay over the whole screen. */
            nav_open("REPLAY STUDIO MAXIMIZED");
            g_wstudio_stage = 3;
            return;
        }
        if (g_wstudio_stage == 3) {
            g_bare_page = nav_page();
            /* An outside camera for the clip (the car drawn whole, as with "camfix=swing" in the car): the studio shows its
               clip's camera at each frame (REPLAYCHANGEVEHICLE's way to give it the active one). */
            race_camera_press(RACE_CAMS_SWINGMAN);
            race_studio_camera_to_clip();
            replay_seek(g_wshot_t[0] - 1.0f);
            replay_command(REPLAY_PLAY);
            snprintf(line, sizeof(line), "wingstudio: the file played from %.2f s", (double)g_wshot_t[0] - 1.0);
            log_line(line);
            g_wstudio_stage = 4;
            return;
        }
    }
    if (!race_active()) return;
    if (race_replay_mode_on()) {
        if (g_wstudio_stage < 4 || !replay_file_active()) return;
        p = 4;
        t = replay_time();
    } else if (race_instant_active()) {
        p = race_driving() ? 2 : 3;
        t = replay_time();
    } else {
        p = race_driving() ? 0 : 1;
        t = race_clock();
    }
    if ((p == 1 || p == 3) && !g_wshot_full && ++g_wshot_mon_frames >= 5) {
        /* At the monitor (its page open), its picture over the whole screen (the monitor's picture's MIN:
           REPLAY_FULLSCREEN). */
        g_wshot_full = nav_open("REPLAY_FULLSCREEN") ? 1 : -1;
        race_camera_press(RACE_CAMS_SWINGMAN);
        log_line(g_wshot_full > 0 ? "wingshots: the monitor's picture over the screen" : "wingshots: no REPLAY_FULLSCREEN page");
    }
    while (g_wshot_done[p] < g_wshot_n && t >= g_wshot_t[g_wshot_done[p]]) {
        if (t < g_wshot_t[g_wshot_done[p]] + 0.5f) shot = g_wshot_done[p];
        g_wshot_done[p]++;
    }
    /* At the monitor the player's car watched (whatever row the monitor's list has). */
    if ((p == 1 || p == 3) && g_wshot_full) race_watch_row(-1);
    if (shot >= 0) {
        snprintf(path, sizeof(path), "%s/ws_%s_%02d.tga", plat_port_dir(), place[p], shot);
        glview_shot(path);
        snprintf(line, sizeof(line), "wingshots: %s %d at %.3f s (moment %.3f s): %s, view %s", place[p], shot, t, (double)g_wshot_t[shot], path,
                 race_camera_name());
        log_line(line);
        if (g_hublog) {
            char hl[700];
            if (race_test_hub_line(0, hl, sizeof(hl))) log_line(hl);
        }
        {
            /* The player's soft pieces as drawn (a replay's against the live drawing's at the same moment). */
            char sd[1400], full[1500];
            spin_use_body(0);
            spin_soft_digest(0, sd, sizeof(sd));
            snprintf(full, sizeof(full), "wingshots: %s %d soft: %s", place[p], shot, sd);
            log_line(full);
        }
    }
    /* The end: the studio's last moment, or without the studio the monitor's. */
    if (!g_wshot_end && g_wshot_done[g_wstudio_at >= 0.0f ? 4 : 1] >= g_wshot_n) g_wshot_end = 1;
}

static void autotest_log(void) {
    autotest_replay();
    wingshots_frame();
    replayscan_session();
    autotest_cams();
    lcdtest_monitor();
    autotest_pit();
    autotest_tyrelist();
    autotest_ai();
    autotest_plpart();
    hublog_step();
    char clock[32], line[768];
    int k, n, lights_n = 0, lights_lit = 0, lights;
    if (!g_auto.on || g_auto.stage != 2 || !g_auto.log || !race_active()) return;
    if (++g_auto.frame % (g_auto.fine ? 6 : 60)) return;
    race_session_clock(clock, sizeof(clock));
    lights = race_start_lights(&lights_n, &lights_lit);
    snprintf(line, sizeof(line), "t %s lights %d lit %d", clock, lights, lights_lit);
    log_line(line);
    if (race_flag_debug(line, sizeof(line))) log_line(line);
    n = ai_count();
    if (g_auto.fine && n > 4) n = 4;
    for (k = 0; k < n; k++) {
        if (ai_debug_line(k, line, sizeof(line))) log_line(line);
    }
    /* At the second line and every 30, the weather outside the physics (spec_meteo): the fog of the frame, the track's
       weather keys and effects, the AI's wet line and compounds, storms, sounds, the monitor's conditions. */
    if (g_auto.grid % 30 == 1) {
        static char big[1400];
        float fog[3];
        char a[32] = "", b[32] = "", c[32] = "", d[32] = "";
        track_fog_planes(fog);
        wfx_monitor_text("APP_TEXTVALUE_WEATHERAMBIENTTEMP", 0, a, sizeof(a));
        wfx_monitor_text("APP_TEXTVALUE_WEATHERTRACKTEMP", 0, b, sizeof(b));
        wfx_monitor_text("APP_TEXTVALUE_WEATHERCURRENT", 0, c, sizeof(c));
        wfx_monitor_text("APP_TEXTVALUE_WEATHERPROJECTED", 0, d, sizeof(d));
        snprintf(big, sizeof(big), "weather: mode %d conditions %.3f at %.2f h, fog %.1f/%.1f/%.4f, brightness %.3f, rain %.2f w %.2f/%.2f smoothed clouds %.3f, particles %d; monitor air \"%s\" track \"%s\" current %s projected %s; %s",
                 weather_mode(), weather_cond_now(), weather_day_hours(), fog[0], fog[1], fog[2], track_brightness(), weather_rain(), weather_wet_on(),
                 weather_wet_off(), weather_clouds_smooth(), particles_live(), a, b, c, d, wfx_status());
        log_line(big);
        {
            /* The player's wheels as drawn on the full physics (sub_588E20): each axle's tilt (the camber seen) and its
               carrier's up in x. */
            float ax[4][3], up[4][3];
            if (phys_wheel_axes(ax, up)) {
                snprintf(line, sizeof(line), "wheels drawn: axle tilt %.2f %.2f %.2f %.2f deg, carrier up x %.4f %.4f %.4f %.4f",
                         asinf(fmaxf(-1.0f, fminf(1.0f, ax[0][1]))) * 57.29578f, asinf(fmaxf(-1.0f, fminf(1.0f, ax[1][1]))) * 57.29578f,
                         asinf(fmaxf(-1.0f, fminf(1.0f, ax[2][1]))) * 57.29578f, asinf(fmaxf(-1.0f, fminf(1.0f, ax[3][1]))) * 57.29578f,
                         up[0][0], up[1][0], up[2][0], up[3][0]);
                log_line(line);
            }
        }
        if (track_weather_summary(big, sizeof(big))) log_line(big);
        if (ai_weather_line(line, sizeof(line))) log_line(line);
    }
    /* Every 30 lines, the monitor's grid as it is shown, and the vehicles of the field. */
    if (++g_auto.grid % 30 == 0) {
        for (k = 0; k < PHYS_DEF_MAX; k++) {
            if (ai_vehicle_line(k, line, sizeof(line))) log_line(line);
        }
        for (k = 0; k < race_field_n(); k++) {
            char row[200];
            if (!apps_monitor_line(k, row, sizeof(row))) break;
            snprintf(line, sizeof(line), "grid %s", row);
            log_line(line);
        }
    }
}

/* The newlib heap's refusals in log.txt (common.c mem_set_log): a request its caller handles (the first 48 only), the
   emergency reserve given back, a request that stops the program. The reserve's size is the port's choice
   PORT_HEAP_RESERVE (port.h). */
#define MEM_RESERVE ((size_t)port_fixed(PORT_HEAP_RESERVE))
static void mem_note(const char *what, size_t bytes, int kind) {
    static unsigned said;
    char line[260];
    PlatHeap mi;
    PlatLarge lg;
    if (kind == 0 && ++said > 48) return;
    plat_heap_info(&mi);
    plat_large_info(&lg);
    snprintf(line, sizeof(line), "heap: %s %u KiB, %s; heap in use %u KiB of %u (large blocks %u of %u KiB), top %u KiB",
             kind == 2 ? "OUT OF MEMORY, the game stops: no room for" : kind == 1 ? "the emergency reserve goes back to the heap for" : "no room for",
             (unsigned)((bytes + 1023u) / 1024u), what ? what : "?", (unsigned)(mem_heap_used() / 1024u), (unsigned)(mi.size / 1024u),
             (unsigned)(lg.used / 1024u), (unsigned)(lg.size / 1024u), (unsigned)(mi.top / 1024));
    log_line(line);
}

/* ---- the texture cache's start-up screen (texcache.h) ----
   Test words of autotest.txt: "texmax=N" and "texcache=N" set ~Texture Max Size and ~Texture Cache for the run,
   "texstop=N" stops the conversion after N textures as the player's key does, "texkill=N" quits the program there
   (the game closed in the middle), "texfree=N" takes the card to have N MiB free, "texverify" (or "texverify=N": one entry in N) compares the entries with the
   whole files, "updig" writes a line for every texture handed to vitaGL. */
static int g_tc_stop, g_tc_kill, g_tc_verify;

static void texcache_kill(void) {
    log_line("texture cache: texkill, the program quits in the middle of the conversion");
    plat_exit();
}

static void tc_mib(char *out, size_t cap, uint64_t bytes) {
    if (bytes >= (1024ull << 20)) snprintf(out, cap, "%u.%u GiB", (unsigned)(bytes >> 30), (unsigned)((bytes >> 20) % 1024u * 10u / 1024u));
    else snprintf(out, cap, "%u MiB", (unsigned)(bytes >> 20));
}

/* One frame of the screen; 1 when the player presses Triangle (go on to the game; in the "no room" message: read). */
static int texcache_frame(void *ctx, const TexcacheProgress *p) {
    static unsigned prev = ~0u;
    PlatPad pad;
    char line[160], a[32], b[32];
    unsigned pressed;
    const unsigned white = RGBA8(255, 255, 255, 255), grey = RGBA8(180, 180, 180, 255), amber = RGBA8(255, 200, 120, 255);
    int bar = p->total > 0 ? (int)(800.0f * (float)p->done / (float)p->total) : 0;
    (void)ctx;
    memset(&pad, 0, sizeof(pad));
    plat_pad_read(&pad);
    /* A key held when the screen comes up does not count. */
    pressed = pad.buttons & ~prev;
    prev = pad.buttons;
    glview_begin();
    glview_rect(0, 0, SCREEN_W, SCREEN_H, RGBA8(0, 0, 0, 255));
    glview_text(80, 120, amber, "Preparing the car textures (once: they are kept on the memory card)");
    if (p->phase == 2) {
        tc_mib(a, sizeof(a), p->need_bytes);
        tc_mib(b, sizeof(b), p->free_bytes);
        glview_text(80, 190, white, "Not enough room on the memory card for the texture cache.");
        snprintf(line, sizeof(line), "%d textures to convert: %s needed, %s free.", p->total, a, b);
        glview_text(80, 225, white, line);
        glview_text(80, 260, grey, "Nothing is converted: the game works, the cars load as before.");
        glview_text(80, 295, grey, "Free some room, or set ~Texture Cache=\"0\" in rfvita_options.ini.");
        glview_text(80, 380, white, "TRIANGLE: go on to the game");
    } else {
        if (p->phase == 0) snprintf(line, sizeof(line), "Looking for the large textures: %d of %d new or changed files", p->done, p->total);
        else if (p->phase == 3) snprintf(line, sizeof(line), "Checking the entries (test): %d of %d", p->done, p->total);
        else snprintf(line, sizeof(line), "Textures converted: %d of %d%s", p->done, p->total, p->failed ? " (some left to the load)" : "");
        glview_text(80, 190, white, line);
        glview_rect(80, 225, 800, 14, RGBA8(60, 60, 60, 255));
        glview_rect(80, 225, (float)bar, 14, RGBA8(255, 170, 40, 255));
        if (p->phase == 1) {
            tc_mib(a, sizeof(a), p->read_bytes);
            tc_mib(b, sizeof(b), p->written_bytes);
            snprintf(line, sizeof(line), "%s read, %s written; %u min %02u s so far", a, b, p->elapsed_s / 60u, p->elapsed_s % 60u);
            glview_text(80, 260, grey, line);
            if (p->left_s >= 0) snprintf(line, sizeof(line), "About %d min %02d s left", p->left_s / 60, p->left_s % 60);
            else snprintf(line, sizeof(line), "Time left: measuring...");
            glview_text(80, 295, white, line);
        }
        if (p->phase != 3) {
            glview_text(80, 380, white, "TRIANGLE: play now (the rest is done at the next start)");
            glview_text(80, 415, grey, "The game's files are not changed. Quitting is safe: it goes on from here.");
        }
    }
    display_limit_screen();
    glview_swap();
    /* A test run has nobody to read the "no room" message. */
    if (p->phase == 2 && g_auto.on) return 1;
    return (pressed & PLAT_BTN_TRIANGLE) != 0;
}

/* A test run (autotest.txt) seeds the game's generator alike every time it loads a mod, before the menus load the
   profile's (apps.c open_mod; the clock otherwise, as the game): 1, the run-time's first word, or "seed=N". */
static void autotest_seed(void) {
    char text[2048];
    const char *t;
    int fd, n;
    port_path(text, sizeof(text), "autotest.txt");
    fd = plat_open(text, PLAT_O_READ);
    if (fd < 0) return;
    n = plat_read(fd, text, sizeof(text) - 1);
    plat_close(fd);
    text[n > 0 ? n : 0] = 0;
    t = strstr(text, "seed=");
    apps_test_seed(t ? (unsigned)strtoul(t + 5, 0, 10) : 1u);
}

static int cartool_words(char *text, size_t cap, int n);

/* A file named by a test word (rfm=, veh=, track=): '?' a space of the name (cartool_words). */
static void test_word_name(char *s) {
    for (; *s; s++) {
        if (*s == '?') *s = ' ';
    }
}

static void autotest_read(void) {
    char text[2048];
    int fd, n = 0;
    port_path(text, sizeof(text), "autotest.txt");
    fd = plat_open(text, PLAT_O_READ);
    if (fd >= 0) {
        n = plat_read(fd, text, sizeof(text) - 1);
        plat_close(fd);
        if (n < 0) n = 0;
    }
    /* +cartool, +wipertool: their words before the file's (the first of a word is the one read) */
    n = cartool_words(text, sizeof(text), n);
    if (fd < 0 && !n) return;
    text[n] = 0;
    g_auto.on = 1;
    g_auto.race = strstr(text, "race") != 0;
    g_auto.drive = strstr(text, "drive") != 0;
    g_auto.log = strstr(text, "log") != 0;
    g_auto.fine = strstr(text, "fine") != 0;
    g_auto.camtest = strstr(text, "camtest") != 0 || strstr(text, "camhold") != 0;
    g_auto.cam_hold = strstr(text, "camhold") != 0;
    {
        const char *t = strstr(text, "camrow=");
        g_auto.cam_row = t ? atoi(t + 7) : 0;
        t = strstr(text, "camcycle=");
        g_auto.cam_cycle = t ? atoi(t + 9) : 0;
        t = strstr(text, "camdrive=");
        g_auto.cam_drive = t ? atoi(t + 9) : 0;
        if (g_auto.cam_drive > 0) g_auto.camtest = 1;
        t = strstr(text, "camfix=");
        g_auto.cam_fix = !t ? 0 : !strncmp(t + 7, "tv", 2) ? 1 : !strncmp(t + 7, "nose", 4) ? 2 : !strncmp(t + 7, "swing", 5) ? 3 :
                         !strncmp(t + 7, "track", 5) ? 4 : 0;
        if (g_auto.cam_fix > 0) g_auto.camtest = 1;
        g_auto.slow_time = strstr(text, "slowtime") != 0;
        t = strstr(text, "camwait=");
        g_auto.cam_wait = t ? atoi(t + 8) : 30;
        t = strstr(text, "camview=");
        g_auto.cam_view = !t ? 0 : !strncmp(t + 8, "tv", 2) ? 1 : !strncmp(t + 8, "nose", 4) ? 2 : !strncmp(t + 8, "swing", 5) ? 3 :
                          !strncmp(t + 8, "track", 5) ? 4 : 0;
        /* "occl=0": the port's occlusion culling off for the run (~Occlusion Culling, occl.h); "occl=N": on (it is off
           by default in the emulator), with the tests whose values add up to N (~Occlusion Parts: 1 the view, 2 backs,
           4 no pixel centre; 7 all). */
        t = strstr(text, "occl=");
        if (t && atoi(t + 5) == 0) settings_test_value("~Occlusion Culling", 0);
        else if (t) {
            settings_test_value("~Occlusion Culling", 1);
            settings_test_value("~Occlusion Parts", (float)atoi(t + 5));
        }
    }
    g_auto.pittest = strstr(text, "pittest") != 0;
    g_auto.tyrelist = strstr(text, "tyrelist") != 0;
    g_auto.pitcall = strstr(text, "pitstopgo") ? 2 : strstr(text, "pitcall") != 0;
    /* "crewmirror": the port's animated crew mirrored whatever the garage's side (crew.h, a test of the mirrored
       crew on a track whose garages are on the car's right). */
    crew_test_mirror(strstr(text, "crewmirror") != 0);
    crew_test_journal(strstr(text, "crewlogall") != 0);
    {
        /* "actorlivery=NAME,SLOT" (port tool): the game's crew's or lane worker's material NAME taken as the generic one of
           SLOT (pitbody, pithelmet, lollipop, refueler...): no installed STARTBOX.GMT has a generic material, so that the
           car's livery on the game's crew can be seen (spec_modeles_voiture 6.7). */
        const char *t = strstr(text, "actorlivery=");
        char mat[48] = "", slot[24] = "";
        if (t) sscanf(t + 12, "%47[^, \r\n],%23[^ \r\n]", mat, slot);
        track_test_actor_livery(mat, slot);
    }
    g_auto.seasontest = strstr(text, "seasontest") != 0;
    g_auto.cchsave = strstr(text, "cchsave") != 0;
    g_auto.gaintest = strstr(text, "gaintest") != 0;
    g_auto.aiwear = strstr(text, "aiwear") != 0;
    g_auto.aipit = strstr(text, "aipit") != 0;
    g_auto.aihit = strstr(text, "aihit") != 0;
    g_auto.aipart = strstr(text, "aipart") != 0;
    {
        const char *t = strstr(text, "aiat=");
        g_auto.ai_at = t ? (float)atof(t + 5) : 0.0f;
    }
    {
        const char *t = strstr(text, "aipart=");
        int n = t ? sscanf(t + 7, "%f,%f,%f,%f,%f,%f,%f", &g_auto.aipart_at[0], &g_auto.aipart_at[1], &g_auto.aipart_at[2], &g_auto.aipart_at[3],
                           &g_auto.aipart_at[4], &g_auto.aipart_at[5], &g_auto.aipart_at[6]) : 0;
        g_auto.aipart_given = n >= 4;
        g_auto.aipart_dir = n == 7;
        t = strstr(text, "plpart=");
        n = t ? sscanf(t + 7, "%f,%f,%f,%f,%f,%f,%f,%f,%f", &g_auto.plpart_at[0], &g_auto.plpart_at[1], &g_auto.plpart_at[2], &g_auto.plpart_at[3],
                       &g_auto.plpart_at[4], &g_auto.plpart_at[5], &g_auto.plpart_at[6], &g_auto.plpart_at[7], &g_auto.plpart_at[8]) : 0;
        g_auto.plpart = n >= 5;
        t = strstr(text, "plpart2=");
        g_auto.plpart2 = t && sscanf(t + 8, "%f,%f,%f,%f,%f", &g_auto.plpart2_at[0], &g_auto.plpart2_at[1], &g_auto.plpart2_at[2], &g_auto.plpart2_at[3],
                                     &g_auto.plpart2_at[4]) == 5;
        g_auto.piecelog = strstr(text, "piecelog") != 0;
        g_piecelog = g_auto.piecelog;
        spin_soft_measure(g_piecelog);
        t = strstr(text, "softreplay=");
        if (t) {
            int got = sscanf(t + 11, "%f,%f,%d,%d,%d", &g_srp_at, &g_srp_from, &g_srp_n, &g_srp_cmd, &g_srp_pause_n);
            if (got < 3) g_srp_at = -1.0f;
            if (got < 4 || g_srp_cmd < REPLAY_FAST_REWIND || g_srp_cmd > REPLAY_FAST_FORWARD) g_srp_cmd = -1;
            if (got < 5) g_srp_pause_n = 0;
        }
        t = strstr(text, "softrate=");
        if (t) replay_test_rate((float)atof(t + 9));
        t = strstr(text, "wingshots=");
        if (t) {
            const char *p = t + 10;
            while (*p > ' ' && g_wshot_n < WSHOT_MAX) {
                char *end;
                float v = (float)strtod(p, &end);
                if (end == p) break;
                g_wshot_t[g_wshot_n++] = v;
                p = *end == ',' ? end + 1 : end;
            }
        }
        t = strstr(text, "wingstudio=");
        if (t && sscanf(t + 11, "%f", &g_wstudio_at) != 1) g_wstudio_at = -1.0f;
        race_test_soft_rerun(strstr(text, "softrerun") != 0);
        /* plpart_dir: 0 the push backward, 1 the given one, N > 1 the given one N times */
        g_auto.plpart_dir = n == 9 && g_auto.plpart_at[8] >= 2.0f ? (int)g_auto.plpart_at[8] : n >= 8;
    }
    g_auto.catalog = strstr(text, "catalog") != 0;
    g_navtest = strstr(text, "navtest") ? 1 : strstr(text, "ctltest") ? 2 : strstr(text, "gartest") ? 3 : strstr(text, "rptest") ? 4 : 0;
    {
        /* "proftest=NAME": the profile pages' creation, list and deletion on a test profile (k_proftest). */
        const char *t = strstr(text, "proftest=");
        if (t) {
            int k = 0;
            t += 9;
            while (*t > ' ' && k < (int)sizeof(g_proftest_name) - 1) g_proftest_name[k++] = *t++;
            g_proftest_name[k] = 0;
            if (g_proftest_name[0]) g_navtest = 5;
        }
    }
    if (strstr(text, "careertest")) g_navtest = 6;
    if (strstr(text, "basictest")) g_navtest = 8;
    if (strstr(text, "mpcreatetest")) g_navtest = 10;
    /* "mprules" (with "mpcreatetest"): the rules page's server options stepped (mp_rules); "mpeditgrid=T": the host's
       Edit Grid page in the warm-up at its clock T (mp_editgrid_frame). */
    if (strstr(text, "mprules")) g_mp_rules = 1;
    {
        const char *t = strstr(text, "mpeditgrid=");
        if (t) g_mp_editgrid = (float)atof(t + 11);
    }
    if (strstr(text, "mpjointest")) g_navtest = 11;
    {
        /* "mpleavetrack=T" and "mpthenlist" (mpleavetrack_frame) */
        const char *t = strstr(text, "mpleavetrack=");
        g_mpleavetrack = t ? (float)atof(t + 13) : -1.0f;
        g_mpleave_gap = g_mpleavetrack;
        g_mpthenlist = strstr(text, "mpthenlist") != 0;
        t = strstr(text, "mpreturns=");
        g_mpreturns = t ? atoi(t + 10) : 0;
        if (t && strchr(t, ',') && strchr(t, ',') < t + 14) g_mpleave_gap = (float)atof(strchr(t, ',') + 1);
        if (g_mpreturns) g_mpleavetrack = -1.0f, g_mpthenlist = 1; /* (each leave G s after an arrival, the first too) */
        t = strstr(text, "mpownlist=");
        g_mpownlist = t ? (float)atof(t + 10) : -1.0f;
        g_mpu.on = strstr(text, "mpusedtest") != 0;
        {
            static const char *const word[2] = {"mpusedveh=", "mpusedfree="};
            int w;
            for (w = 0; w < 2; w++) {
                char *dst = w ? g_mpu.free : g_mpu.veh;
                size_t k = 0;
                const char *v = strstr(text, word[w]);
                if (v) {
                    for (v += strlen(word[w]); *v > ' ' && k + 1 < sizeof(g_mpu.veh); v++) dst[k++] = *v;
                }
                dst[k] = 0;
                test_word_name(dst);
            }
        }
        t = strstr(text, "mpusedhold=");
        g_mpu.hold = t ? (float)atof(t + 11) : 0.0f;
        if (strstr(text, "mpusedskip")) apps_mp_used_skip(1);
        g_mpboxtest = strstr(text, "mpboxtest") != 0;
    }
    if (strstr(text, "upbuytest")) {
        static const char *const word[4] = {"upbuyveh=", "upbuy=", "upbuy2=", "upbuy3="};
        int w;
        g_navtest = 9;
        for (w = 0; w < 4; w++) {
            const char *t = strstr(text, word[w]);
            char *dst = w ? g_upbuy_type[w - 1] : g_upbuy_veh;
            size_t cap = w ? sizeof(g_upbuy_type[0]) : sizeof(g_upbuy_veh), k = 0;
            dst[0] = 0;
            if (!t) continue;
            t += strlen(word[w]);
            while (*t > ' ' && (w == 0 || *t != ':') && k + 1 < cap) dst[k++] = *t++;
            dst[k] = 0;
            if (w && *t == ':') g_upbuy_level[w - 1] = atoi(t + 1);
        }
    }
    if (strstr(text, "champtest")) {
        const char *t = strstr(text, "season=");
        int k = 0;
        g_navtest = 7;
        if (t) {
            t += 7;
            while (*t > ' ' && k < (int)sizeof(g_champ_season) - 1) {
                g_champ_season[k++] = *t == '_' ? ' ' : *t;
                t++;
            }
        }
        g_champ_season[k] = 0;
    }
    g_sessiontest = strstr(text, "sessiontest") != 0;
    g_uizone = strstr(text, "uizone") != 0;
    intro_test(strstr(text, "introshots") != 0);
    loadbar_test(strstr(text, "loadshots") != 0);
    {
        /* "coreasmod" or "coreasmod=WORD" (only the core shaders whose name has WORD). */
        const char *c = strstr(text, "coreasmod");
        char word[48];
        size_t n = 0;
        if (c && c[9] == '=') {
            for (c += 10; *c && *c != ' ' && *c != '\r' && *c != '\n' && n + 1 < sizeof(word); c++) word[n++] = *c;
        }
        word[n] = 0;
        shaders_test_core_as_mod(c ? word : 0);
    }
    if (strstr(text, "presettest")) settings_display_preset_test(log_line);
    movie_test_words(text);
    lang_test_words(text, apps_root(), log_line);
    theme_test_words(text);
    if (strstr(text, "zonemenus")) settings_test_value("~Menus 4:3", 0.0f);
    g_parttest = strstr(text, "parttest") != 0;
    g_modcheck = strstr(text, "modcheck") != 0;
    {
        const char *t = strstr(text, "carsurvey");
        int k = 0;
        g_carsurvey = t != 0;
        if (t && t[9] == '=') {
            t += 10;
            while (*t > ' ' && k < (int)sizeof(g_carsurvey_only) - 1) g_carsurvey_only[k++] = *t++;
        }
        g_carsurvey_only[k] = 0;
    }
    {
        const char *t = strstr(text, "soundsurvey");
        int k = 0;
        g_soundsurvey = t != 0 ? 1 + (strstr(text, "soundall") != 0) : 0;
        if (t && t[11] == '=') {
            t += 12;
            while (*t > ' ' && k < (int)sizeof(g_soundsurvey_only) - 1) g_soundsurvey_only[k++] = *t++;
        }
        g_soundsurvey_only[k] = 0;
    }
    {
        const char *t = strstr(text, "tracksurvey");
        int k = 0;
        g_tracksurvey = t != 0;
        if (t && t[11] == '=') {
            t += 12;
            while (*t > ' ' && k < (int)sizeof(g_tracksurvey_only) - 1) g_tracksurvey_only[k++] = *t++;
        }
        g_tracksurvey_only[k] = 0;
    }
    {
        const char *t = strstr(text, "upsurvey");
        int k = 0;
        g_upsurvey = t != 0;
        if (t && t[8] == '=') {
            t += 9;
            while (*t > ' ' && k < (int)sizeof(g_upsurvey_only) - 1) g_upsurvey_only[k++] = *t++;
        }
        g_upsurvey_only[k] = 0;
    }
    /* "denttest": parttest with a line per model on what the deformation does with each instance (spin.c). */
    if (strstr(text, "denttest")) {
        g_parttest = 1;
        spin_dent_census(1);
    }
    g_feeltest = strstr(text, "feeltest") != 0 || g_parttest;
    {
        const char *t = strstr(text, "feeltest=");
        int k = 0;
        if (!t) t = strstr(text, "parttest=");
        if (t) {
            t += 9;
            while (*t > ' ' && k < (int)sizeof(g_feeltest_only) - 1) g_feeltest_only[k++] = *t++;
        }
        g_feeltest_only[k] = 0;
    }
    g_matsurvey = strstr(text, "matsurvey") != 0;
    g_partsurvey = strstr(text, "partsurvey") != 0;
    {
        const char *t = strstr(text, "partsurvey=");
        int k = 0;
        if (t) {
            t += 11;
            while (*t > ' ' && k < (int)sizeof(g_partsurvey_only) - 1) g_partsurvey_only[k++] = *t++;
        }
        g_partsurvey_only[k] = 0;
    }
    apps_material_survey_race(strstr(text, "matrace") != 0 || strstr(text, "matrain") != 0);
    apps_material_survey_rain(strstr(text, "matrainonly") ? 2 : strstr(text, "matrain") != 0);
    {
        const char *t = strstr(text, "matfrom=");
        apps_material_survey_from(t ? atoi(t + 8) : 0);
    }
    {
        const char *t = strstr(text, "matsurvey=");
        int k = 0;
        if (t) {
            t += 10;
            while (*t > ' ' && k < (int)sizeof(g_matsurvey_only) - 1) g_matsurvey_only[k++] = *t++;
        }
        g_matsurvey_only[k] = 0;
    }
    g_walldrive = strstr(text, "walldrive") != 0;
    g_geardrive = strstr(text, "geardrive") != 0;
    {
        const char *t = strstr(text, "mppilot=");
        g_mppilot = t ? (float)atof(t + 8) : 0;
        g_mppitswap_t = strstr(text, "mppitswap=") ? (float)atof(strstr(text, "mppitswap=") + 10) : -1.0f;
        g_mppitswap_on = 0;
        g_mppilot_slot = 0;
        if (t && strchr(t, ',') && strchr(t, ',') < t + 16) g_mppilot_slot = atoi(strchr(t, ',') + 1);
    }
    {
        const char *t = strstr(text, "ffbdrive=");
        g_ffbdrive = t ? (strncmp(t + 9, "park", 4) == 0 ? 1 : strncmp(t + 9, "corner", 6) == 0 ? 2 : 0) : 0;
    }
    {
        const char *t = strstr(text, "wallthrottle=");
        if (t) g_wallthrottle = (float)atof(t + 13);
    }
    {
        const char *t = strstr(text, "pitdrive=");
        if (t) sscanf(t + 9, "%f,%f,%f", &g_pitdrive_back, &g_pitdrive_side, &g_pitdrive_goal);
        g_pitdrive_stopgo = t && strstr(text, "pitstopgo");
        t = strstr(text, "fuelat=");
        if (t) sscanf(t + 7, "%f,%f", &g_fuelat_t, &g_fuelat_l);
        t = strstr(text, "lanefollow=");
        if (t) sscanf(t + 11, "%f,%f,%f", &g_lf_back, &g_lf_gap, &g_lf_entry);
        t = strstr(text, "putwp=");
        if (t) sscanf(t + 6, "%d,%f", &g_putwp, &g_putwp_t);
    }
    g_conehit = strstr(text, "conehit") != 0;
    g_partlog = strstr(text, "partlog") != 0;
    g_hublog = strstr(text, "hublog") != 0;
    g_hubwatch = strstr(text, "hubwatch") != 0;
    {
        const char *t = strstr(text, "camfix=");
        g_camfix = t ? atoi(t + 7) : -1;
        g_camfix_now = strstr(text, "camfixnow") != 0;
        t = strstr(text, "camseq=");
        g_camseq.n = g_camseq.done = 0;
        if (t) {
            float at;
            int v, used;
            t += 7;
            while (g_camseq.n < CAMSEQ_MAX && sscanf(t, "%f:%d%n", &at, &v, &used) == 2) {
                g_camseq.t[g_camseq.n] = at;
                g_camseq.v[g_camseq.n++] = v;
                t += used;
                if (*t != ',') break;
                t++;
            }
        }
        /* "perfspan=T0,T1,..." (perf_span_take) and "perfquit" (the program ends at the last span's end); "sunread=0"
           (track.h track_test_sun_read). */
        t = strstr(text, "perfspan=");
        g_pspan.n = 0;
        if (t) {
            float at;
            int used;
            t += 9;
            while (g_pspan.n < PSPAN_MAX && sscanf(t, "%f%n", &at, &used) == 1) {
                g_pspan.t[g_pspan.n++] = at;
                t += used;
                if (*t != ',') break;
                t++;
            }
            g_pspan.quit = strstr(text, "perfquit") != 0;
        }
        track_test_sun_read(strstr(text, "sunread=0") == 0);
    }
    g_gearlog = strstr(text, "gearlog") != 0;
    g_mirroradj = strstr(text, "mirroradj") != 0;
    {
        const char *t = strstr(text, "leadlap=");
        g_st_laps = t ? atoi(t + 8) : 0;
    }
    if (strstr(text, "noime")) textinput_port_keyboard(1);
    {
        const char *tf = strstr(text, "tooltipfont=");
        if (tf) sscanf(tf + 12, "%47s", g_tip_font);
    }
    g_hudtest = strstr(text, "hudtest") != 0;
    g_lcdtest = strstr(text, "lcdtest") != 0;
    g_replaytest = strstr(text, "replaytest") != 0;
    g_replayscan = strstr(text, "replayscan") != 0;
    g_replaycost = strstr(text, "replaycost") != 0;
    g_studiotest = strstr(text, "studiotest") != 0;
    /* The steps beside the drawing or not (simthread.h), their test lines, a fixed step count, no pad. */
    if (strstr(text, "serial")) g_par_mode = 0;
    if (strstr(text, "parallel")) g_par_mode = 1;
    {
        /* "workers=N": the steps' workers for the run (~Simulation Workers, stage E): 0 none, "workers=max" all the
           useful cores. */
        const char *t = strstr(text, "workers=");
        if (t) settings_test_value("~Simulation Workers", !strncmp(t + 8, "max", 3) ? -1.0f : (float)atoi(t + 8));
        /* "tyres=N": the player's tyres on the steps' workers (~Player Tyre Threads): 0 one thread, 1 two, -1 the faster
           as measured. */
        t = strstr(text, "tyres=");
        if (t) settings_test_value("~Player Tyre Threads", (float)atoi(t + 6));
        /* "texenc=N": the threads of Compressed Textures' encoding (~Texture Encode Workers): 0 the loading thread
           alone (with "updig", each encoded map's bytes are written to the log: the same whatever N). */
        t = strstr(text, "texenc=");
        if (t) settings_test_value("~Texture Encode Workers", (float)atoi(t + 7));
        /* "walks=N": the AI's braking walks ahead on the workers (~AI Walk Ahead): 0 none. */
        t = strstr(text, "walks=");
        if (t) settings_test_value("~AI Walk Ahead", (float)atoi(t + 6));
        /* "opponents=N": the AI cars of the run's race weekend (QUICK Opponents, set before the track loads), held to the
           series' Max Opponents and the field's capacity (ai_opponents_max: the game's 103, the console's ~Max
           Opponents) as the menus' count is. */
        t = strstr(text, "opponents=");
        g_auto.opponents = t ? atoi(t + 10) : -1;
        /* "session=N": the run starts N sessions into the weekend (1 the second: the qualifying with Practice 2 to 4 off),
           as the monitor's Next Session would take it there. */
        t = strstr(text, "session=");
        g_auto.session = t ? atoi(t + 8) : 0;
    }
    {
        const char *t;
        g_auto.testday = strstr(text, "testday") != 0;
        g_testpriv = strstr(text, "testpriv") != 0;
        g_auto.autocal = strstr(text, "autocal") != 0;
        g_auto.kiosk = strstr(text, "kiosk") != 0;
        t = strstr(text, "kioskkey=");
        g_auto.kiosk_key = t ? (float)atof(t + 9) : 0;
        t = strstr(text, "chat=");
        g_auto.chat[0] = 0;
        g_auto.chat_at = 0;
        if (t) {
            size_t k = 0;
            for (t += 5; *t && *t != '@' && *t != ' ' && *t != '\r' && *t != '\n' && k + 1 < sizeof(g_auto.chat); t++)
                g_auto.chat[k++] = *t == '_' ? ' ' : *t == '~' ? '_' : *t;
            g_auto.chat[k] = 0;
            if (*t == '@') g_auto.chat_at = (float)atof(t + 1);
        }
    }
    {
        const char *t = strstr(text, "simlog");
        if (t) race_simlog(t[6] == '=' ? atoi(t + 7) : 60);
        t = strstr(text, "steps=");
        if (t) g_fixed_steps = atoi(t + 6);
        /* The cameras' real frame time with it: the frames' own N/60 s, as the cameras' manager takes them in the car. */
        race_test_camera_frame(g_fixed_steps > 0 ? (float)g_fixed_steps / 60.0f : 0.0f);
    }
    {
        /* "soundlog[=N]": the sounds of the car heard, a line every N updates (sound.c). */
        const char *t = strstr(text, "soundlog");
        if (t) sound_test_log(t[8] == '=' ? atoi(t + 9) : 30);
        /* "spotlog": a line for each phrase the spotter asks and each event it plays (spotter.c). */
        spotter_test_log(strstr(text, "spotlog") != 0);
        /* "soundrec=S": S seconds of the sound's output, from the first frame in the car, to soundrec.wav in the port's
           folder (the output itself stays at the test's volume). */
        t = strstr(text, "soundrec=");
        g_soundrec_s = t ? (float)atof(t + 9) : 0.0f;
        /* "rec=NAME,T0,T1" and "recquit" (port tool, the trailer's pictures; rec_frame). "campath=FILE" (the trailer's
           moving cameras, race_test_campath): the keys of FILE in the port's folder. "wsteps=C0,T:C,..." (the
           trailer's weather): the sessions' weather a block of steps (race_test_weather_steps). */
        t = strstr(text, "rec=");
        while (t && t != text && t[-1] > ' ') t = strstr(t + 4, "rec=");
        if (t) {
            const char *c = t + 4;
            size_t n = 0;
            while (c[n] > ' ' && c[n] != ',' && n + 1 < sizeof(g_rec_name)) n++;
            memcpy(g_rec_name, c, n);
            g_rec_name[n] = 0;
            g_rec_t0 = 0;
            g_rec_t1 = 1e9f;
            if (c[n] == ',') sscanf(c + n + 1, "%f,%f", &g_rec_t0, &g_rec_t1);
        }
        g_rec_quit = strstr(text, "recquit") != 0;
        t = strstr(text, "recchunk=");
        g_rec_chunk = t && atoi(t + 9) > 0 ? atoi(t + 9) : 300;
        t = strstr(text, "recstep=");
        g_rec_step = t && atoi(t + 8) > 0 ? atoi(t + 8) : 1;
        t = strstr(text, "campath=");
        if (t) {
            char name[96], path[PATH_CAP], line[PATH_CAP + 64];
            size_t n = 0;
            while (t[8 + n] > ' ' && n + 1 < sizeof(name)) {
                name[n] = t[8 + n];
                n++;
            }
            name[n] = 0;
            snprintf(path, sizeof(path), "%s/%s", plat_port_dir(), name);
            snprintf(line, sizeof(line), "campath: %d keys from %s", race_test_campath(path), path);
            log_line(line);
        }
        t = strstr(text, "wsteps=");
        if (t) race_test_weather_steps(t + 7);
        t = strstr(text, "watchcar=");
        race_test_watch(!t ? -1 : !strncmp(t + 9, "hub", 3) ? -2 : atoi(t + 9));
        race_test_carlog(strstr(text, "carlog") != 0);
    }
    g_nopad = strstr(text, "nopad") != 0;
    g_porttexts = strstr(text, "porttexts") != 0;
    drone_test(strstr(text, "dronefly") != 0, strstr(text, "dronelog") != 0);
    /* The multiplayer's test words (net.h): every socket of a test run on the loopback only. */
    net_test_read(text);
    net_loopback_only(1);
    netgate_loopback_only(1);
    {
        const char *t = strstr(text, "padlog");
        g_padlog = t ? (t[6] == '=' ? atoi(t + 7) : 30) : 0;
        if (t && g_padlog < 1) g_padlog = 1;
    }
    g_clocktest = strstr(text, "clocktest") != 0;
    {
        const char *t = strstr(text, "tomonitor=");
        g_auto.to_monitor_at = t ? (float)atof(t + 10) : 0;
        t = strstr(text, "redrive=");
        g_auto.redrive_at = t ? (float)atof(t + 8) : 0;
        t = strstr(text, "redrivereal=");
        g_auto.redrive_real = t ? (float)atof(t + 12) : 0;
        t = strstr(text, "crewescape=");
        g_auto.crew_escape = t ? (float)atof(t + 11) : 0;
        t = strstr(text, "crewdrive=");
        g_auto.crew_drive = t ? (float)atof(t + 10) : 0;
        t = strstr(text, "crewnext=");
        g_auto.crew_next = t ? (float)atof(t + 9) : 0;
        t = strstr(text, "nextat=");
        g_auto.next_at = t ? (float)atof(t + 7) : 0;
        t = strstr(text, "moncam=");
        g_auto.mon_cam = t ? atoi(t + 7) : -1;
        t = strstr(text, "escmenu=");
        g_auto.esc_at = 0;
        g_auto.esc_hold = 3.0f;
        g_auto.esc_choice = 0;
        if (t) sscanf(t + 8, "%f,%f,%d", &g_auto.esc_at, &g_auto.esc_hold, &g_auto.esc_choice);
        g_auto.mon_cam_at = 0;
    }
    {
        const char *t = strstr(text, "shotevery=");
        g_shot_every = t ? (float)atof(t + 10) : 0;
    }
    /* "rmapshow": the reflection mappers' maps over the HUD (track_rmap_show). */
    track_rmap_show(strstr(text, "rmapshow") != 0);
    /* "rmaptest": a test reflection mapper on a scene without one (track_rmap_test). */
    track_rmap_test(strstr(text, "rmaptest") != 0);
    /* "nopad": the force feedback reaches no device either (a wheel plugged in feels nothing of the test). */
    ffb_test_mute(g_nopad);
    /* The commands pressed by the test ("cmd=", "pausetest", "timeacc", "cmdtest"). */
    cmdt_read(text);
    /* The game's input codes, the controls page's wait and the force feedback ("padcodes", "capturetest", "ffblog"). */
    inputtest_words(text, log_line);
    {
        const char *t = strstr(text, "texmax=");
        if (t) settings_test_value("~Texture Max Size", (float)atoi(t + 7));
        t = strstr(text, "texcache=");
        if (t) settings_test_value("~Texture Cache", (float)atoi(t + 9));
        t = strstr(text, "texstop=");
        g_tc_stop = t ? atoi(t + 8) : 0;
        t = strstr(text, "texkill=");
        g_tc_kill = t ? atoi(t + 8) : 0;
        t = strstr(text, "texfree=");
        if (t) texcache_test_free((uint64_t)atoi(t + 8) << 20);
        t = strstr(text, "texverify");
        g_tc_verify = !t ? 0 : t[9] == '=' ? atoi(t + 10) : 1;
        if (strstr(text, "updig")) glview_upload_digest(1);
    }
    {
        /* "gputest=N": ~GPU Test for the run (track.c). */
        const char *t = strstr(text, "gputest=");
        if (t) settings_test_value("~GPU Test", (float)atoi(t + 8));
    }
    {
        /* "heaphog=N": N KiB of the newlib heap taken at start and kept, to see a load meet a full heap (the refusals
           of PORTING "The newlib heap, decoding and raising the textures"). */
        const char *t = strstr(text, "heaphog=");
        int kib = t ? atoi(t + 8) : 0;
        while (kib > 0) {
            int part = kib > 4096 ? 4096 : kib;
            void *hog = malloc((size_t)part * 1024u);
            if (!hog) break;
            memset(hog, 1, 64);
            kib -= part;
        }
        if (t) glview_mem_log("heaphog");
    }
    g_catch_off = strstr(text, "nocatchlimit") != 0;
    /* "statecheck": every car state the AI's tick uses in place is checked (physics.h, phys_state_use; the "prof ai:"
       line). */
    phys_state_check(strstr(text, "statecheck") != 0);
    race_test_showlog(strstr(text, "showlog") != 0);
    race_test_camlog(strstr(text, "camlog") != 0);
    ai_test_walkcheck(strstr(text, "walkcheck") != 0);
    ai_test_telem(strstr(text, "telem") != 0);
    /* "lanelog": the pit lane's entry of the AI cars and their contacts in the lane ("lane:" lines, ai.h). */
    ai_test_lanelog(strstr(text, "lanelog") != 0);
    /* "exitpush=D": a car waiting in its garage leaves it when a car coming down the lane is D m behind (ai.h). */
    {
        const char *t = strstr(text, "exitpush=");
        ai_test_exitpush(t ? (float)atof(t + 9) : 0.0f);
    }
    /* "drylog" (~Dry Line): the wetness each wheel of the first AI cars reads, once a second ("dry:" lines, ai.h). */
    ai_test_drylog(strstr(text, "drylog") != 0);
    race_test_drylog(strstr(text, "drylog") != 0);
    /* "aifuelat=T,L[,mates]": the AI cars' tanks set at T (ai.h; two cars of one stall). */
    ai_test_fuel_at(text);
    /* "mechlog": each change of an AI car's mechanical state with its cause ("mech:" lines, ai.h). */
    ai_test_mechlog(strstr(text, "mechlog") != 0);
    /* "nopieces" (tests, any machine): the track's batches drawn whole, as with the word of vita3k.txt (the captures of
       a run with and without the pieces, PORTING "Cockpit view, mirror, GPU…", point 5). */
    if (strstr(text, "nopieces")) glview_compat_add("nopieces");
    /* "glcheck" (the Vita's vitaGL backend): the GL error of each entry, charged to the entry before ("glcheck:" lines,
       PORTING "Triangle explosion in Vita3K", GL error 0x500). */
    if (strstr(text, "glcheck")) glview_compat_add("glcheck");
    /* "rtprobe" (emulator): a render target asked after each frame, to see when the emulator's renderer has an OpenGL
       error waiting (gfx_vitagl.c rt_probe; PORTING "Second loading of a track in Vita3K"). */
    if (strstr(text, "rtprobe")) glview_compat_add("rtprobe");
    {
        const char *slow = strstr(text, "simslow=");
        g_sim_slow_us = slow ? atoi(slow + 8) : 0;
        race_test_slow(g_sim_slow_us);
        slow = strstr(text, "drawslow=");
        g_draw_slow_us = slow ? atoi(slow + 9) : 0;
        slow = strstr(text, "swapslow=");
        g_swap_slow_us = slow ? atoi(slow + 9) : 0;
        g_swap_serial = strstr(text, "oldswap") != 0;
    }
    /* No full-course caution in a test unless "yellow" (one, forced 120 s in) or "cautions" (the steward calls
       them, as in a real race). */
    race_test_yellow(strstr(text, "cautions") ? 2 : strstr(text, "yellow") ? 1 : 0);
    /* "ruletest": the steward's rules run on the player's car in a race (race.c, "rules:" lines). */
    race_test_rules(strstr(text, "ruletest") != 0);
    {
        /* "sesmins=N": the practices, the qualifying and the warm-up last N minutes (a session's end within a short run). */
        const char *t = strstr(text, "sesmins=");
        race_test_session_minutes(t ? (float)atof(t + 8) : 0);
    }
    if (strstr(text, "form1")) race_test_start(1);
    {
        const char *t = strstr(text, "track=");
        if (t) {
            int k = 0;
            t += 6;
            while (*t > ' ' && k < (int)sizeof(g_auto.track) - 1) g_auto.track[k++] = *t++;
            g_auto.track[k] = 0;
            test_word_name(g_auto.track);
        }
    }
    if (strstr(text, "form2")) race_test_start(2);
    if (strstr(text, "form4")) race_test_start(4);
    /* "skipform": the formation's Space pressed 2 s into it (spec_formation 3.8), "skipform=S" S s into it; "recon": the
       race with reconnaissance laps, their pit exit open 30 s and closed 30 s (spec_formation 3.2); "recon=S": open S s
       and closed S s. */
    {
        const char *t = strstr(text, "skipform");
        race_test_skip_formation(!t ? -1.0f : t[8] == '=' ? (float)atof(t + 9) : 2.0f);
    }
    race_test_director(strstr(text, "director") != 0);
    if (strstr(text, "recon")) {
        const char *t = strstr(text, "recon=");
        float s = t ? (float)atof(t + 6) : 30.0f;
        if (!(s >= 30.0f)) s = 30.0f;
        settings_test_value("QUICK Reconnaissance", 1);
        settings_test_value("Recon Pit Open", s);
        settings_test_value("Recon Pit Closed", s);
    }
    {
        const char *t = strstr(text, "rfm=");
        if (t) {
            int k = 0;
            t += 4;
            while (*t > ' ' && k < (int)sizeof(g_auto.rfm) - 1) g_auto.rfm[k++] = *t++;
            g_auto.rfm[k] = 0;
            test_word_name(g_auto.rfm);
        }
    }
    {
        /* "pitstrat=" and "pitwindow=": the season plan's test lines (ai_test_season_plan). */
        const char *t = strstr(text, "pitstrat="), *w = strstr(text, "pitwindow=");
        char strat[256] = "";
        int k = 0;
        if (t) {
            t += 9;
            while (*t > ' ' && k < (int)sizeof(strat) - 1) strat[k++] = *t++;
            strat[k] = 0;
        }
        if (t || w) ai_test_season_plan(strat, w ? atoi(w + 10) : 0);
    }
    {
        const char *t = strstr(text, "veh=");
        if (t) {
            int k = 0;
            t += 4;
            while (*t > ' ' && k < (int)sizeof(g_auto.veh) - 1) g_auto.veh[k++] = *t++;
            g_auto.veh[k] = 0;
            test_word_name(g_auto.veh);
            str_copy(g_mpjoin_veh, sizeof(g_mpjoin_veh), g_auto.veh);
        }
        t = strstr(text, "vehs=");
        if (t) {
            int k = 0;
            t += 5;
            while (*t > ' ' && k < (int)sizeof(g_vehs) - 1) g_vehs[k++] = *t++;
            g_vehs[k] = 0;
        }
        t = strstr(text, "skin=");
        if (t) {
            int k = 0;
            t += 5;
            while (*t > ' ' && k < (int)sizeof(g_test_skin) - 1) g_test_skin[k++] = *t++;
            g_test_skin[k] = 0;
        }
        t = strstr(text, "vehstep=");
        if (t && atoi(t + 8) > 0) g_vehstep = atoi(t + 8);
    }
    {
        const char *t = strstr(text, "seq=");
        g_seq.n = 0;
        if (t && (t == text || t[-1] <= ' ')) {
            t += 4;
            while (*t > ' ' && g_seq.n < (int)(sizeof(g_seq.items) / sizeof(g_seq.items[0]))) {
                int k = 0;
                while (*t > ' ' && *t != ',' && k < (int)sizeof(g_seq.items[0]) - 1) g_seq.items[g_seq.n][k++] = *t++;
                g_seq.items[g_seq.n][k] = 0;
                while (*t > ' ' && *t != ',') t++;
                if (*t == ',') t++;
                if (k) g_seq.n++;
            }
        }
        t = strstr(text, "seqsecs=");
        g_seq.secs = t ? atoi(t + 8) : 25;
        t = strstr(text, "seqmenu=");
        g_seq.hold = t ? atoi(t + 8) : 0;
        if (g_seq.hold < 0) g_seq.hold = 0;
        g_seq.quit = strstr(text, "seqquit") != 0;
        g_seq.seed_load = strstr(text, "seedload") != 0;
        t = strstr(text, "seed=");
        g_seq.seed = t ? (unsigned)strtoul(t + 5, 0, 10) : 1u;
    }
    {
        const char *t = strstr(text, "page=");
        if (t) {
            int k = 0;
            t += 5;
            while (*t > ' ' && k < (int)sizeof(g_auto.page) - 1) g_auto.page[k++] = *t++;
            g_auto.page[k] = 0;
        }
    }
    {
        const char *t = strstr(text, "weather=");
        if (t) race_test_weather(atoi(t + 8));
        /* "wseed=N" (port tool): the sessions' weather seed fixed (the same Variable weather and sky at each run); N
           decimal or 0x hexadecimal. "timescale=N": RaceTimeScale N (the weather's and the sun's time N times faster in
           a race, TimeScaledWeather). "wcond=C": the conditions of the weathers 0..3 (a rain's strength, pictures). */
        t = strstr(text, "wseed=");
        if (t) race_test_weather_seed((unsigned)strtoul(t + 6, 0, 0));
        t = strstr(text, "wcond=");
        if (t) race_test_weather_cond((float)atof(t + 6));
        /* "watermap=H[,X,Z,R]" (port tool, ~Standing Water): the water map's picture at the track's load, the runoff of
           the rain h, the whole map or the square of half side R m about (X, Z) (track.h track_test_watermap). */
        t = strstr(text, "watermap=");
        if (t) {
            float v[4] = {0.8f, 0, 0, 0};
            int got = sscanf(t + 9, "%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3]);
            if (got < 4) v[3] = 0;
            track_test_watermap(v[0], v[1], v[2], v[3]);
        }
        /* "drymap=T1,T2,...[@X,Z,R]" (port tool, ~Dry Line): the surface's wetness from above at those times of the
           session's clock, the whole map or the square of half side R m about (X, Z) (race.h race_test_drymap_times). */
        t = strstr(text, "drymap=");
        if (t) {
            const char *at = strchr(t, '@');
            float v[3] = {0, 0, 0};
            if (at && sscanf(at + 1, "%f,%f,%f", &v[0], &v[1], &v[2]) == 3) track_test_drymap(v[0], v[1], v[2]);
            race_test_drymap_times(t + 7);
        }
        t = strstr(text, "timescale=");
        if (t) settings_test_value("RaceTimeScale", (float)atof(t + 10));
        /* "raintyre" (port tool, PORTING "AI: rain tyres at a stop (the port's choice ~AI Weather Tyre Stops)"): every
           TBC without the game's Wet Compound gets one (phys_test_rain_tyre), so that a series of the installation can
           show the AI's rain tyres. */
        if (strstr(text, "raintyre")) phys_test_rain_tyre(1);
        /* "skylayers=M" (port tool, the dynamic sky's pictures layer by layer, sky.h sky_test_layers): bit 1 SKYBOXI's
           own meshes left out, 2 the middle layer, 4 the high layer, 8 the low layer (the volume). */
        t = strstr(text, "skylayers=");
        if (t) {
            int m = atoi(t + 10);
            sky_test_layers(m);
            track_test_sky_layers(m);
        }
        /* "skylayer=MC,MK,HC,HS" (port tool): the middle layer's coverage and kind, the high layer's coverage and
           streaks forced (-1: the regime's; sky.h sky_test_layer_values). */
        t = strstr(text, "skylayer=");
        if (t) {
            float v[4] = {-1.0f, -1.0f, -1.0f, -1.0f};
            if (sscanf(t + 9, "%f,%f,%f,%f", &v[0], &v[1], &v[2], &v[3]) >= 1) sky_test_layer_values(v);
        }
        /* "skytest=C,K,S,A" (port tool, the dynamic sky, sky.h): the clouds' coverage C and kind K forced (-1: the
           weather's), a lightning every S seconds (0 none; < 0 a bolt held on, -S s of thunder away toward azimuth A). */
        t = strstr(text, "skytest=");
        if (t) {
            float c = -1.0f, k = -1.0f, s = 0, az = 0;
            const char *f = strstr(text, "skyfrom=");
            if (sscanf(t + 8, "%f,%f,%f,%f", &c, &k, &s, &az) >= 1) {
                /* "skyfrom=T" (the trailer's storm): the lightning of skytest only from the session's clock T on. */
                g_sky_from = f ? (float)atof(f + 8) : 0;
                g_sky_args[0] = c, g_sky_args[1] = k, g_sky_args[2] = s, g_sky_args[3] = az;
                sky_test(c, k, g_sky_from > 0 ? 0 : s, az);
            }
        }
        /* "look=P,H" (port tool): every view raised by P degrees and turned by H (the sky's pictures). */
        t = strstr(text, "look=");
        if (t && (t == text || t[-1] <= ' ')) {
            float pl = 0, hl = 0;
            if (sscanf(t + 5, "%f,%f", &pl, &hl) >= 1) race_test_look(pl, hl);
        }
        /* "viewat=EX,EY,EZ,TX,TY,TZ" (port tool, the soft pieces' pictures): the view's eye and target in the watched car's
           space, held. */
        /* "viewworld=EX,EY,EZ,TX,TY,TZ" (port tool, ~Standing Water's and ~Rain Shelter's pictures): the view's eye and
           target in the world, held. */
        t = strstr(text, "viewworld=");
        if (t) {
            float v[6];
            if (sscanf(t + 10, "%f,%f,%f,%f,%f,%f", v, v + 1, v + 2, v + 3, v + 4, v + 5) == 6) race_test_view_world(v);
        }
        t = strstr(text, "viewat=");
        if (t) {
            float v[6];
            if (sscanf(t + 7, "%f,%f,%f,%f,%f,%f", v, v + 1, v + 2, v + 3, v + 4, v + 5) == 6) race_test_view(v);
        }
        /* "carsolo" (port tool, the site's pictures of a car, race_test_car_solo): the watched car drawn alone over black
           and white in turn; with campath= (a car's key, a long lens) and rec= the pictures, tools/matte_pair.py their
           cut-out. */
        if (strstr(text, "carsolo")) {
            race_test_car_solo(1);
            log_line("carsolo: the main view draws the cars alone, over black and white in turn (a test)");
        }
        /* "starttime=M" (port tool, PORTING "Headlights (the game's rule)"): every session starts at M minutes after
           midnight, as the PLR's <Session>StartingTime keys would say (night tests of the headlights). */
        t = strstr(text, "starttime=");
        if (t) {
            static const char *const keys[4] = {"Practice1StartingTime", "QualifyingStartingTime", "WarmupStartingTime",
                                                "RaceStartingTime"};
            int k;
            for (k = 0; k < 4; k++) settings_test_value(keys[k], (float)atoi(t + 10));
        }
    }
    {
        const char *t = strstr(text, "laps=");
        g_auto.laps = t ? atoi(t + 5) : 0;
    }
    {
        /* detail=F: Auto Detail Framerate's factor held at F (a short view distance, to check the sky stays whole). */
        const char *t = strstr(text, "detail=");
        if (t) track_test_detail((float)atof(t + 7));
    }
    track_test_hat_dump(strstr(text, "hatdump") != 0);
    {
        /* "opt=Name_Of_Choice=V" (port tool, repeatable): the port's choice ~Name Of Choice at V for this run ('_' for a
           space), without writing rfvita_options.ini or rfpc.ini: the console's trials of a choice in the emulator (the
           beams as light, the lit instruments, the light sky). */
        const char *t;
        for (t = strstr(text, "opt="); t; t = strstr(t + 4, "opt=")) {
            char key[64], line[128];
            const char *p = t + 4, *eq;
            int k = 0;
            if (t != text && t[-1] > ' ') continue;
            eq = p;
            while (*eq > ' ' && *eq != '=') eq++;
            if (*eq != '=' || eq == p) continue;
            if (*p != '~') key[k++] = '~';
            while (p < eq && k < (int)sizeof(key) - 1) {
                key[k++] = *p == '_' ? ' ' : *p;
                p++;
            }
            key[k] = 0;
            settings_test_value(key, (float)atof(eq + 1));
            snprintf(line, sizeof(line), "opt: %s = %g for this run", key, atof(eq + 1));
            log_line(line);
        }
    }
    {
        /* groundplanes=N: ~Ground Planes for this run (1: the scene's triangles as planes, to compare with the game's
           ground; PORTING "Curved ground (the game's rule)"), without writing the options. */
        const char *t = strstr(text, "groundplanes=");
        if (t) settings_test_value("~Ground Planes", (float)atoi(t + 13));
    }
    {
        /* The shadows (PORTING "Shadows (the game's rule)"): "shadows=N", "shadowblur=N", "shadowcache=N" play with the
           PLR's Shadows, Shadow Blur and Shadow Cache N, "shadowdebug=N" with ~Shadow Debug N, "maxshadows=N",
           "shadowmapmax=N", "noshadowcars=N" and "shadowpool=N" with the port's choices ~Max Shadows, ~Shadow Map Max
           Size, ~No Shadows On Cars and ~Shadow Maps Each Frame N, without writing the profile or the options. */
        static const char *const words[8] = {"shadows=", "shadowblur=", "shadowcache=", "shadowdebug=", "maxshadows=", "shadowmapmax=",
                                             "noshadowcars=", "shadowpool="};
        static const char *const keys[8] = {"Shadows", "Shadow Blur", "Shadow Cache", "~Shadow Debug", "~Max Shadows", "~Shadow Map Max Size",
                                            "~No Shadows On Cars", "~Shadow Maps Each Frame"};
        int k;
        for (k = 0; k < 8; k++) {
            const char *t;
            /* A whole word ("shadows=" is also the end of "maxshadows="). */
            for (t = strstr(text, words[k]); t && !(t == text || t[-1] == ' ' || t[-1] == '\n'); t = strstr(t + 1, words[k])) {
            }
            if (t) settings_test_value(keys[k], (float)atoi(t + strlen(words[k])));
        }
    }
    {
        /* The effects (PORTING "Special effects"): "fx=N" plays with Special FX N without writing the profile;
           "fxlazy=0" probes every wheel at every frame for its skids (the game's way); "fxdrive" drives the player's car
           by a script (launch, braking with a downshift at high revs, a slide) to show backfires, skids and smoke. */
        const char *t = strstr(text, "fx=");
        if (t && (t == text || t[-1] == ' ' || t[-1] == '\n')) settings_test_value("Special FX", (float)atoi(t + 3));
        if (strstr(text, "fxlazy=0")) settings_test_value("~FX Lazy Skid Probe", 0);
        g_fxdrive = strstr(text, "fxdrive") != 0;
        {
            const char *ld = strstr(text, "limitdrive=");
            g_limitdrive = ld ? atoi(ld + 11) : 0;
            g_limitdrive_slot = ld && strchr(ld, ',') && strchr(ld, ',') < ld + 16 ? atoi(strchr(ld, ',') + 1) : 0;
        }
        /* The script has no clutch pedal: the auto clutch for this run (the profile keeps its own). */
        if (g_fxdrive || g_walldrive || g_geardrive || g_ffbdrive || g_pitdrive_back >= 0 || g_lf_back >= 0 || g_limitdrive > 0 || g_mppilot > 0)
            settings_test_value("Auto Clutch", 1);
        /* limitdrive: the throttle control aid at its highest for the run (no wheelspin at the launch on cold tyres; it lets
           go once the wheels grip, before the limiter's speed). */
        if (g_limitdrive > 0 || g_geardrive || g_mppilot > 0) settings_test_value("Throttle Control", 3);
        /* The replay's test needs a recording: Record Replays for this run (the profile keeps its own); "recreplays"
           (port tool, the animated crew's stop with the monitor's instant replay between: "A stop that ends early") the
           same. */
        if (g_replaytest || g_srp_at >= 0.0f || g_wshot_n || strstr(text, "recreplays")) settings_test_value("Record Replays", 1);
    }
}
static char g_delayed[MENU_NAME];

/* The kiosk's state (kiosk_launch below). */
static int g_kiosk_saved_mode = -1;
static int g_kiosk_quick;       /* the launched QuickRace's weekend: race only, Race Length 0.05 */
static int g_kiosk_req;         /* the load asked for by the launch, taken with the menus' requests */
static int g_kiosk_music_held;  /* sub_54A440: the music stopped by the way back, until a session is left again */
static int g_kiosk_music;       /* the launched session has the menus' music (sub_5BCD10) */

/* Practice is a test day; race weekends run the sessions ticked in the player file with the rFm's lengths. The race
   options are the current mode's (spec_reglages E.0): the championship's season values, the QUICK values otherwise. */
static void build_weekend(RaceWeekend *w) {
    static const char *const run_keys[6] = {"Run Practice1", "Run Practice2", "Run Practice3", "Run Practice4", "Run Qualify", "Run Warmup"};
    const Rfm *rfm = apps_rfm();
    int i, field;
    memset(w, 0, sizeof(*w));
    settings_champ(nav_game_mode() == GAME_MODE_CHAMPIONSHIP);
    settings_multi(nav_game_mode() == GAME_MODE_MULTIPLAYER);
    /* Quick Race (2) has no button in UI.OSC: it runs as a race weekend. */
    w->test_day = nav_game_mode() == GAME_MODE_PRACTICE || nav_game_mode() == GAME_MODE_NONE;
    for (i = 0; i < 6; i++) {
        /* Quick Race goes to the race at once (sub_48BD00: mode 2 -> session 7). */
        w->run[i] = nav_game_mode() != GAME_MODE_QUICKRACE && settings_value(run_keys[i], i == 0 || i >= 4) > 0;
        w->minutes[i] = rfm ? rfm->session_minutes[i] : 0;
    }
    if (nav_game_mode() == GAME_MODE_MULTIPLAYER && net_role() != NET_ROLE_CLIENT) {
        /* A multiplayer server: Multiplayer.ini's lengths in place of the GDB's (spec_seances 3.1; 0 the GDB's). */
        w->mp_minutes[0] = net_option("Practice 1 Time", 20);
        w->mp_minutes[4] = net_option("Qualifying Time", 10);
        w->mp_minutes[5] = net_option("Warmup Time", 5);
        w->mp_qual_laps = (int)net_option("Qualifying Laps", 255);
    }
    /* Race length (computed against the track in race_load): Race Finish Criteria 0 % of the track's distance and
       time (Race Length), 1 laps, 2 time, 3 laps and time. */
    w->finish_criteria = (int)settings_value("Race Finish Criteria", 1);
    w->race_length = settings_value("Race Length", 0.1f);
    /* The kiosk's QuickRace sets CURNT Race Length to 0.05 (sub_5BCC50, sub_436110: in the option's bounds). */
    if (g_kiosk_quick) w->race_length = 0.05f;
    w->race_laps = (int)settings_value("Race Laps", 5);
    w->race_minutes = settings_value("Race Time", 120);
    if (g_auto.on && g_auto.laps > 0) {
        w->finish_criteria = 1;
        w->race_laps = g_auto.laps;
    }
    if (net_role() == NET_ROLE_CLIENT && net_server()) {
        /* A multiplayer client: the server's race laps and minutes (its sessions come with them, race_net_sessions). */
        w->finish_criteria = 3;
        w->race_laps = net_server()->race_laps;
        w->race_minutes = net_server()->race_minutes;
    }
    w->pit_kph[0] = rfm ? rfm->normal_pit_kph : 0;
    w->pit_kph[1] = rfm ? rfm->race_pit_kph : 0;
    /* Starting Pos (spec_reglages E.1) places the player when the weekend has no qualifying: n, or at random in
       1..N with 0 ("Random"), N the field with the player. With a qualifying session (or in a championship, where the
       player starts last) the race grid comes from qualifying. */
    field = 1 + (apps_ai_count() < ai_opponents_max() ? apps_ai_count() : ai_opponents_max());
    w->first_kind = apps_champ_first_session();
    if (w->first_kind > 0) {
        /* A championship: the season's grid (CurrentGridPosition + 1, sub_46D930), the player last at its first
           weekend (spec_championnat 2.4). */
        static int grid[GAME_SLOTS];
        w->grid_n = apps_champ_grid(grid, GAME_SLOTS);
        w->grid_of_slot = grid;
        w->grid_slot = w->grid_n > 0 ? grid[0] : field - 1;
    } else if (nav_game_mode() == GAME_MODE_CHAMPIONSHIP || (!w->test_day && w->run[4])) {
        w->grid_slot = field - 1;
    } else {
        int p = (int)settings_value("Starting Pos", 0);
        if (p >= 105) {
            /* 105, "Selected Season": the whole grid from the GDB's Qualifying list (sub_470B20). */
            static int grid[GAME_SLOTS];
            w->grid_n = apps_season_grid(grid, GAME_SLOTS);
            w->grid_of_slot = grid;
            w->grid_slot = w->grid_n > 0 ? grid[0] : 0;
        } else {
            if (p <= 0) p = game_rand() % field + 1;
            if (p > field) p = field;
            w->grid_slot = p - 1;
        }
    }
    w->rfm = rfm;
}

/* Leaving the session (code 15, the delayed actions, LEAVE TRACK): a replay's mode goes back to 1 (spec_menus_seance_options
   5.4). The main loop makes the next page the root of the history. */
/* Port tool (log.txt, PORTING "Return to the menu after a session on the console"): the memory right after a session is
   left and again 180 menu frames later (vitaGL gives a texture's memory back a few frames after its last use), and
   while in the menus a "perf menu:" line every 5 s; at the monitor of a session, a "perf monitor:" line every 5 s (PC
   manual "The performance lines of the journal"). g_menu_steps_us, g_menu_swap_us: the monitor's steps and every menu
   frame's swap (Max Framerate, the vertical sync, the graphics card), summed by the menus' loop. */
static int g_leave_mem_frames = -1;
static struct {
    uint64_t last, t0, sum, worst, work;
    unsigned frames;
    int place;
} g_menu_perf;
static uint64_t g_menu_steps_us, g_menu_swap_us;

static void menu_perf_frame(uint64_t work_us) {
    uint64_t now = thread_now_us();
    int place = race_active() ? PERF_MONITOR : PERF_MENU;
    if (g_leave_mem_frames > 0 && --g_leave_mem_frames == 0) glview_mem_log("180 menu frames after leaving the session");
    if (place != g_menu_perf.place || g_perf_last != place) {
        /* From the menus to the monitor or back, or back from the car or its menu of Escape: the line starts again. */
        memset(&g_menu_perf, 0, sizeof(g_menu_perf));
        g_menu_perf.place = place;
        perf_take(-1);
        memset(&g_perf[place], 0, sizeof(g_perf[place]));
        g_menu_steps_us = g_menu_swap_us = 0;
    }
    perf_take(place);
    if (g_menu_perf.last) {
        uint64_t d = now - g_menu_perf.last;
        g_menu_perf.sum += d;
        if (d > g_menu_perf.worst) g_menu_perf.worst = d;
        g_menu_perf.work += work_us;
        g_menu_perf.frames++;
    } else {
        g_menu_perf.t0 = now;
        g_menu_steps_us = g_menu_swap_us = 0;
    }
    g_menu_perf.last = now;
    if (g_menu_perf.frames && now - g_menu_perf.t0 >= 5000000u) {
        char line[1000];
        float n = (float)g_menu_perf.frames;
        if (place == PERF_MONITOR) {
            /* the frame's time on the processor besides its steps and its swap: the menus, the monitor's view, the inputs */
            uint64_t rest = g_menu_perf.sum > g_menu_steps_us + g_menu_swap_us ? g_menu_perf.sum - g_menu_steps_us - g_menu_swap_us : 0;
            perf_place_line(line, sizeof(line), PERF_MONITOR, (int)g_menu_perf.frames, g_menu_perf.sum, g_menu_perf.worst, g_menu_steps_us,
                            "the menus and the drawing", rest, g_menu_swap_us);
        } else {
            size_t k = (size_t)snprintf(line, sizeof(line),
                                        "perf menu: %.1f fps, a frame %.1f ms (longest %.1f), the menus' frame (apps_frame) %.1f ms; ",
                                        n * 1.0e6f / (float)g_menu_perf.sum, (float)g_menu_perf.sum / 1000.0f / n,
                                        (float)g_menu_perf.worst / 1000.0f, (float)g_menu_perf.work / 1000.0f / n);
            if (k < sizeof(line)) k += perf_sleep_text(line + k, sizeof(line) - k, &g_perf[PERF_MENU], (int)g_menu_perf.frames);
            if (k < sizeof(line)) k += (size_t)snprintf(line + k, sizeof(line) - k, "; ");
            if (k < sizeof(line)) perf_gpu_text(line + k, sizeof(line) - k, &g_perf[PERF_MENU].gpu, 0);
            memset(&g_perf[PERF_MENU], 0, sizeof(g_perf[PERF_MENU]));
        }
        if (line[0]) log_line(line);
        g_menu_perf.t0 = now;
        g_menu_perf.sum = g_menu_perf.worst = g_menu_perf.work = 0;
        g_menu_perf.frames = 0;
        g_menu_steps_us = g_menu_swap_us = 0;
    }
}

static void leave_session(void) {
    /* In multiplayer the session's leave closes the network (sub_4BDA30 -> sub_522940, spec_multijoueur 8.8.1): a host's
       server closes with it (his clients see "Connection lost"), a client leaves its server. Until 2 December 2026 the
       port kept the network: a host's server ran on at the menus, his own server showed in his list. */
    if (net_role() != NET_ROLE_NONE) net_close("left");
    /* A championship's session left: the race carried to the season, the files saved (sub_4BDA30), once. */
    apps_champ_leave();
    race_unload();
    glview_mem_log("after leaving the session");
    g_leave_mem_frames = 180;
    if (nav_game_mode() == GAME_MODE_REPLAY) nav_set_game_mode(GAME_MODE_PRACTICE);
}

/* ---------- The kiosk of Config.ini's [AUTOLAUNCH] (spec_petits_systemes 9, kiosk.h) ----------
   The launch (sub_5BCC50): QuickRace keeps the game mode and the "no local player" switch, sets Quick Race and a session
   without the player's car, arms the director (1 to 15 s), the race at 5 % of the track's length (CURNT Race Length
   0.05) and loads the selected track (the monitor); Movie opens DEMO_PAGE; the other modes only mark the launch. The way
   back (sub_5BCF50): the session left, the main menu, what was kept put back, the director disarmed, the music stopped. */

static void kiosk_log(const char *what) {
    char line[400], note[300];
    kiosk_note(note, sizeof(note));
    snprintf(line, sizeof(line), "%s (%s)", what, note);
    log_line(line);
}

static void kiosk_log_field(const char *when);

static void kiosk_launch(void) {
    int mode = kiosk_mode();
    if (kiosk_vcr_file()[0]) {
        /* VCRFile: sub_45F240 puts the name in the game's setup and counts the field again; no replay is opened. */
        char line[PATH_CAP + 80];
        snprintf(line, sizeof(line), "kiosk: VCRFile \"%s\" kept (no replay opened, as the game)", kiosk_vcr_file());
        log_line(line);
    }
    if (mode == KIOSK_QUICKRACE) {
        g_kiosk_saved_mode = nav_game_mode();
        race_set_no_player(1);
        apps_set_no_player(1);
        nav_set_game_mode(GAME_MODE_QUICKRACE);
        apps_set_game_mode(GAME_MODE_QUICKRACE);
        camera_director_arm(1, 15);
        g_kiosk_quick = 1;
        g_kiosk_req = APPS_REQ_LOAD_TRACK;
    } else if (mode == KIOSK_MOVIE) {
        nav_open("DEMO_PAGE");
    }
    kiosk_set_launched(1);
    kiosk_log("kiosk: launched");
}

/* The launched session's first frame (sub_5BCD10): the director armed again, the TV channel's module 1, the bars
   closing over 3 s, the music coming in over 3 s while its volume is above 0. */
static void kiosk_session_first(void) {
    if (kiosk_mode() != KIOSK_QUICKRACE) return;
    camera_director_arm(1, 15);
    race_kiosk_begin();
    if (settings_value("Music Volume", 0.35f) > 0) {
        sound_music_fade_in(3.0f);
        g_kiosk_music = 1;
    }
    kiosk_log("kiosk: in the session");
    kiosk_log_field("first frame");
}

/* (test log) The launched session's field: the order, the watched car, the session. */
static void kiosk_log_field(const char *when) {
    int cap = race_field_n(), n, i;
    RaceStanding *st = malloc((size_t)(cap > 0 ? cap : 1) * sizeof(RaceStanding));
    char line[1200];
    size_t len;
    if (!st) return;
    n = race_standings(st, cap);
    len = (size_t)snprintf(line, sizeof(line), "kiosk: %s, %s, no player %d, %d cars, watched AI %d, director %d:", when, race_session_name(),
                           race_no_player(), n, race_follow_ai(), camera_director_armed());
    for (i = 0; i < n && len < sizeof(line); i++)
        len += (size_t)snprintf(line + len, sizeof(line) - len, " %d.%s%s(%d laps)", i + 1, st[i].player ? "PLAYER " : "", st[i].name, st[i].laps);
    log_line(line);
    free(st);
}

/* ---------- Step 5: the dedicated server (spec_multijoueur 7; docs/MULTIPLAYER.md, "Step 5: the dedicated server and
   its votes") ----------
   The dedicated server is dedicated.exe, a closed program of Open-rFactor's releases (dedicated.h): its start, its
   pace, its circuits, its window and its stop are its own files; rfpc.exe links dedicated_public.c, where +dedicated
   only says where the server is. Here the main loop asks it (ded_turn, ded_request, ded_track_loaded) and leaves out,
   while it runs (ded_on), what a server without a player has not: no video, no sound, no menus drawn or read, no
   input, no HUD, nothing drawn. */

/* The test words of the AI's damage on a dedicated server, whose autotest never drives ("aipart" with "aiat=",
   "hubwatch"): the dedicated program's turn runs them (DedHost test_step). */
static void ded_test_step(void) {
    if (g_auto.on && race_active()) {
        autotest_ai();
        hubwatch_step();
    }
}

/* The multiplayer's mode, where the folders of Mods are not read (modfs.h modfs_set_folders; the user's decision of 4
   December 2026: the multiplayer reads the archives of Mods only): its pages (game mode 5), a server or a client, the
   dedicated server, the test words' server and join. */
static int mods_online(void) {
    return ded_on() || nav_game_mode() == GAME_MODE_MULTIPLAYER || net_role() != NET_ROLE_NONE || net_test_host() || net_test_join()[0];
}

/* A client of a dedicated server that loads its next circuit, or a machine that goes back to the first server (the two
   machines' return, step 5's rest) (net_rejoin_take): joined again from the menus, every 5 s for 2 minutes while the
   server reloads, CLIENT TEAM SELECT's LOAD CIRCUIT pressed with the car kept. */
static struct {
    int on, loading; /* loading: its LOAD CIRCUIT pressed, the ready message due once the track is loaded */
    int pick;        /* protocol 19: the server refused the car (Unique Vehicle Check): CLIENT TEAM SELECT, nothing pressed */
    char addr[80];
    uint64_t next_us, until_us;
} g_rejoin;

/* A word of the command line ("+cartool", "+wipertool"), standing alone. */
static int cmd_word(const char *w) {
    const char *c = plat_command_line(), *p = c;
    size_t n = strlen(w);
    while (c && (p = strstr(p, w)) != 0) {
        if ((p == c || p[-1] == ' ' || p[-1] == '"') && (p[n] == 0 || p[n] == ' ' || p[n] == '"')) return 1;
        p += n;
    }
    return 0;
}

/* Car Tool (cartool.h): +cartool, the launcher's Tools page, opens its home; +wipertool "<rFm>" "<VEH>" ["<track>"] opens
   it on that series' car, its wipers (the module of wipertool.h). The series and the car of its studio (cartool_studio_frame,
   no session), and the session of its "Try in a race" (the test words opponents=0 weather=3 and the track; main.c adds
   race and drive when it is asked), written before the n bytes of autotest.txt in text (its words after them still
   read); the new count. A space of a name is written '?', which test_word_name turns back. Car Tool is cartool.exe's
   (a closed program of the releases): in rfpc.exe cartool_start says it is absent and the words are not added, so that
   the game goes on as without them. */
static int cartool_words(char *text, size_t cap, int n) {
    const char *c = plat_command_line(), *p = c ? strstr(c, "+wipertool") : 0;
    char arg[3][64], words[256];
    int k, w;
    if (cmd_word("+cartool")) {
        static const char k_words[] = "opponents=0 weather=3\n";
        w = (int)strlen(k_words);
        if ((size_t)w + (size_t)n + 1 > cap || !cartool_start("", "", "", 0)) return n;
        memmove(text + w, text, (size_t)n);
        memcpy(text, k_words, (size_t)w);
        return n + w;
    }
    if (!p || !cmd_word("+wipertool")) return n;
    p += 10;
    for (k = 0; k < 3; k++) {
        size_t m = 0;
        arg[k][0] = 0;
        while (*p == ' ') p++;
        if (*p == '"') {
            for (p++; *p && *p != '"'; p++) {
                /* a space as '?' (no Windows file name has one): the test words end at a space (test_word_name) */
                if (m + 1 < sizeof(arg[k])) arg[k][m++] = *p == ' ' ? '?' : *p;
            }
            if (*p == '"') p++;
        } else if (*p && *p != '+' && *p != '-') {
            /* a name without quotes (a shell that quotes only what has a space): up to the next space */
            for (; *p && *p != ' '; p++) {
                if (m + 1 < sizeof(arg[k])) arg[k][m++] = *p;
            }
        }
        arg[k][m] = 0;
    }
    w = snprintf(words, sizeof(words), "opponents=0 weather=3%s%s%s%s%s%s\n", arg[0][0] ? " rfm=" : "", arg[0], arg[1][0] ? " veh=" : "", arg[1],
                 arg[2][0] ? " track=" : "", arg[2]);
    if (w <= 0 || (size_t)w + (size_t)n + 1 > cap) return n;
    test_word_name(arg[0]);
    test_word_name(arg[1]);
    test_word_name(arg[2]);
    if (!cartool_start(arg[0], arg[1], arg[2], &g_wiper_module)) return n;
    memmove(text + w, text, (size_t)n);
    memcpy(text, words, (size_t)w);
    return n + w;
}

/* Leaving the launched session (sub_5BCF50). 1 when the main menu was opened. */
static int kiosk_leave(void) {
    int mode = kiosk_mode(), menu = 0;
    if (race_active()) kiosk_log_field("leaving");
    if (race_active()) leave_session();
    if (mode == KIOSK_QUICKRACE || mode == KIOSK_REPLAY) menu = nav_open(PAGE_MAIN);
    if (kiosk_launched() && mode == KIOSK_QUICKRACE) {
        race_set_no_player(0);
        apps_set_no_player(0);
        if (g_kiosk_saved_mode >= 0) {
            nav_set_game_mode(g_kiosk_saved_mode);
            apps_set_game_mode(g_kiosk_saved_mode);
        }
        camera_director_disarm();
        race_kiosk_end();
        if (settings_value("Music Volume", 0.35f) > 0) g_kiosk_music_held = 1;
    }
    g_kiosk_saved_mode = -1;
    g_kiosk_quick = 0;
    g_kiosk_music = 0;
    kiosk_set_launched(0);
    kiosk_idle_reset();
    kiosk_log("kiosk: back to the main menu");
    return menu;
}

/* A loaded session asks for confirmation first (the delayed action is then "Run delayed Action"); in the same mode the
   monitor is shown again. */
static void goto_mode(const char *code, int mode, const char *page) {
    if (race_active()) {
        if (nav_game_mode() == mode) {
            nav_open(PAGE_MONITOR);
            return;
        }
        str_copy(g_delayed, sizeof(g_delayed), code);
        nav_open(PAGE_CONFIRM);
        return;
    }
    nav_set_game_mode(mode);
    nav_open(page);
}

/* Run_Code (the exe's table, spec_menus_avant_piste 1.2). Codes the port does not run are logged once. */
static int run_code(Nav *nav, const char *code) {
    if (!code || !code[0]) {
        return 0;
    }
    if (str_eq(code, "Reset Main Nav Menu")) {
        set_branch(nav->branch, 0);
    } else if (str_eq(code, "Check, then goto Main")) {
        /* sub_4BE390 (15): with a session loaded and the replay studio's edited flag up (byte_AEDFD4), the confirmation
           first; else the session is left. */
        if (race_active() && race_replay_mode_on() && studio_edited()) {
            str_copy(g_delayed, sizeof(g_delayed), code);
            nav_open(PAGE_CONFIRM);
            return 1;
        }
        if (race_active()) {
            leave_session();
        }
        nav_open(PAGE_MAIN);
    } else if (str_eq(code, "Check, then goto practice")) {
        goto_mode(code, GAME_MODE_PRACTICE, PAGE_CIRCUITS);
    } else if (str_eq(code, "Check, then goto quickrace")) {
        goto_mode(code, GAME_MODE_QUICKRACE, PAGE_CIRCUITS);
    } else if (str_eq(code, "Check, then goto grandprix")) {
        goto_mode(code, GAME_MODE_GRANDPRIX, PAGE_CIRCUITS);
    } else if (str_eq(code, "Check, then goto championship")) {
        /* sub_4BE390 (9): nothing while a session is loaded; else the current season's page when the career has one. */
        if (!race_active()) {
            nav_set_game_mode(GAME_MODE_CHAMPIONSHIP);
            nav_open(apps_season_current() ? "CAREER_PAGE_ONE" : "CAREER_SEASON_SELECT");
        }
    } else if (str_eq(code, "Check, then goto replay")) {
        /* sub_4BE390 (13): game mode 6 and the replay files, the studio once a replay is loaded; a session of another
           mode is left first (confirmation). */
        if (race_active() && race_replay_mode_on()) {
            nav_open("REPLAY STUDIO PAGE");
        } else if (race_active()) {
            str_copy(g_delayed, sizeof(g_delayed), code);
            nav_open(PAGE_CONFIRM);
        } else {
            nav_set_game_mode(GAME_MODE_REPLAY);
            nav_open("REPLAY MINIMIZED");
        }
    } else if (str_eq(code, "Check, then exit game")) {
        /* sub_4BE390 (14): the EXIT GAME page (credits), after a confirmation when a session is loaded. */
        if (race_active()) {
            str_copy(g_delayed, sizeof(g_delayed), code);
            nav_open(PAGE_CONFIRM);
        } else {
            nav_open(PAGE_EXIT);
        }
    } else if (str_eq(code, "Run delayed Action")) {
        char code_copy[MENU_NAME];
        str_copy(code_copy, sizeof(code_copy), g_delayed);
        g_delayed[0] = 0;
        if (race_active()) {
            leave_session();
        }
        if (code_copy[0]) {
            run_code(nav, code_copy);
        }
    } else if (str_eq(code, "Toggle Credits")) {
        nav_toggle_credits();
    } else if (str_eq(code, "Multi Filter add all")) {
        apps_ai_filter(1);
    } else if (str_eq(code, "Multi Filter remove all")) {
        apps_ai_filter(0);
    } else if (str_eq(code, "Multi Filter invert all")) {
        apps_ai_filter(2);
    } else if (strncmp(code, "Check, then goto multiplayer", 28) == 0 || str_eq(code, "Initiate multiplayer Join")) {
        /* The Connect tabs (spec_multijoueur 3.1): game mode 5 and the server list (JOIN, its LAN search at once with
           Gamelist AutoRefresh (LAN)), the creation page (CREATE), the network settings (SETTINGS); a loaded session of
           another mode is left first. Without the network (the Vita for now, plat_net_available) the message. */
        if (!plat_net_available()) {
            str_copy(nav->status, nav->cap, "Multiplayer is not available in this port");
        } else if (str_eq(code, "Initiate multiplayer Join")) {
            /* The password page's Enter: LOAD GAME with the password typed. */
            apps_button("APP_BUTTON_MULTIPLAYER_JOIN");
        } else {
            char dir[PATH_CAP];
            int join = strstr(code, "join") != 0, create = strstr(code, "create") != 0;
            net_profile_dir(dir, sizeof(dir));
            net_options_load(dir);
            if (create) {
                /* The creation page's three fields show Multiplayer.ini's values (spec_multijoueur 2, 3.4). */
                textinput_set("TEXTINPUT_MULTIGAMENAME", net_server_text(0));
                textinput_set("TEXTINPUT_MULTIGAMEPASSWORD", net_server_text(1));
                textinput_set("TEXTINPUT_SERVERMOTD", net_server_text(2));
                /* What opening a server means (docs/MULTIPLAYER.md, step 3): its players may download what it runs. */
                apps_set_message(net_downloads_served()
                                     ? "Opening a server lets its players download what it runs (series, track, cars)"
                                     : "Its players cannot download its files: Mod downloads is off (the launcher)");
            }
            goto_mode(code, GAME_MODE_MULTIPLAYER, join ? "MPLOBBY" : create ? "MULTIPLAYER_CREATEGAME" : "MPSETTINGS");
            /* The favourites (MPLOBBY_FR_AND_BK's list, bookmarks.xml), asked with the list. */
            if (join) net_bookmarks_load(dir);
            /* The list at the page's activation (sub_4DE380): the game refreshes it when its type is the LAN and Gamelist
               AutoRefresh (LAN) is on; the port's Internet list fills by itself (~Internet List, the author's wish). */
            if (join && !race_active() &&
                ((net_option("Multiplayer Enum Type", 1) > 0.5f && port_on(PORT_INTERNET_LIST)) || net_option("Gamelist AutoRefresh (LAN)", 1) > 0.5f))
                net_list_refresh();
        }
    } else {
        static char last[MENU_NAME];
        if (!str_eq(last, code)) {
            char line[160];
            str_copy(last, sizeof(last), code);
            snprintf(line, sizeof(line), "nav: code not run \"%s\"", code);
            log_line(line);
        }
        return 0;
    }
    return 1;
}

static void press_gizmo(Nav *nav, const Gizmo *g, int depth);

/* The PC's Enter on the session's pictures (spec_menus_seance_options 2.4, 5.4, 5.5), Select on the Vita: on a
   picture of caption "MIN" (CHAT_EXPANDED) it opens REPLAY_FULLSCREEN, on "MAX" (that page) it goes back; on the
   studio's maximized page ("Press Enter For Fullscreen") it hides the studio, the replay alone over the screen, and
   shows it again. */
static const Page *g_bare_page; /* the studio page shown bare, 0 when none */

static const Gizmo *page_gizmo(const Page *page, const char *kind) {
    int i;
    for (i = 0; page && i < page->gizmo_count; i++) {
        if (str_eq(page->gizmos[i].kind, kind)) return &page->gizmos[i];
    }
    return 0;
}

static void enter_on_picture(const Page *page) {
    const Gizmo *pic = page_gizmo(page, "APP_PICTURE_REPLAYDISPLAY");
    if (!race_active() || !page || page->modal) return;
    if (pic && str_eq(pic->caption, "MIN")) {
        nav_open("REPLAY_FULLSCREEN");
    } else if (pic && str_eq(pic->caption, "MAX")) {
        nav_back(1);
    } else if (page_gizmo(page, "APP_RF_FULLDISPLAY")) {
        g_bare_page = g_bare_page == page ? 0 : page;
    }
}

/* The full display of the bare studio page, else 0 (a page left is never bare again). */
static const Gizmo *bare_display(const Page *page) {
    if (g_bare_page && g_bare_page != page) g_bare_page = 0;
    return g_bare_page ? page_gizmo(page, "APP_RF_FULLDISPLAY") : 0;
}

/* The drone camera's XInput pad (drone.h drone_pad_allow), once a frame after the pad is read: the drone's only where
   its picture is the whole screen and no menu is there to navigate: in the car (not under the box of Escape), on the
   monitor's picture over the screen (REPLAY_FULLSCREEN, its picture "MAX" alone: Enter, or Back on the pad) and on the
   studio shown bare; never under a dialog or the download's question. The monitor's window and the studio's page keep
   the whole pad for the menus' navigation (its cursor, lists, tabs and pages): the drone flies there with the keyboard
   and the mouse. While the pad is the drone's, its sticks, triggers, LB, RB and the cross pad's up and down are taken
   from the menus' pad too (the pad's pointer, the free look in the car), and one held then stays taken until it is let
   go, as on the menus' capture; Start, A, B, X, Y, Back and the cross pad's left and right stay the menus'. */
static void drone_pad_frame(PlatPad *pad) {
    static unsigned held;
    static int sticks;
    const unsigned mine = PLAT_BTN_L1 | PLAT_BTN_R1 | PLAT_BTN_LTRIGGER | PLAT_BTN_RTRIGGER | PLAT_BTN_UP | PLAT_BTN_DOWN;
    const Page *page = nav_page();
    const Gizmo *pic;
    const char *labels[4];
    int sel = 0, place = 0, owned;
    if (race_driving()) {
        place = !race_exit_menu(labels, 4, &sel);
    } else if (race_active() && page && !page->modal && netdl_client_state() != NETDL_ASK) {
        pic = page_gizmo(page, "APP_PICTURE_REPLAYDISPLAY");
        place = bare_display(page) || (pic && str_eq(pic->caption, "MAX"));
    }
    drone_pad_allow(place);
    owned = drone_pad_owned();
    if (owned) {
        held |= pad->buttons & mine;
        sticks = 1;
    }
    held &= pad->buttons;
    pad->buttons &= ~held;
    if (sticks) {
        int rest = abs((int)pad->lx - 128) <= 40 && abs((int)pad->ly - 128) <= 40 && abs((int)pad->rx - 128) <= 40 && abs((int)pad->ry - 128) <= 40;
        if (rest && !owned) sticks = 0;
        else pad->lx = pad->ly = pad->rx = pad->ry = 128;
    }
}

/* The page handlers hear of a new current page once (apps_page_shown: lists refilled, proposed names...): at the end of
   the frame, or before a SimulateClick presses a gizmo of the page just opened. */
static void page_shown_check(void) {
    static const Page *shown;
    if (nav_page() != shown) {
        /* A box of the page left gives the game's keyboard back (its text kept). */
        if (shown) textinput_blur();
        shown = nav_page();
        apps_page_shown(shown);
    }
}

/* The OSC's Actions in their order (spec_menus_seance_options 1.2, 1.6). SimulateClick presses the gizmo of that Name
   on the page just opened (a text box: the keyboard opens). on: only the blocks of that trigger (GIZMO_ON_CLICK at the
   game mouse's press, GIZMO_ON_RELEASE at its release, spec_pc_video 9.8.2), -1 the blocks of both (a press of the
   finger, the pad, a target of the keyboard, SimulateClick). The game keeps the Focus and LostFocus blocks and never
   runs them, nor a block of another name (spec_pc_video 9.8.12). */
static void run_actions_on(Nav *nav, const Gizmo *g, int depth, int on) {
    int i;
    for (i = 0; i < g->action_count; i++) {
        const GizmoAction *a = &g->actions[i];
        if (on >= 0 && a->trigger != on) continue;
        if (a->trigger != GIZMO_ON_CLICK && a->trigger != GIZMO_ON_RELEASE) continue;
        if (a->type == GIZMO_DO_PAGE) {
            nav_open(a->value);
        } else if (a->type == GIZMO_RUN_CODE) {
            run_code(nav, a->value);
        } else if (a->type == GIZMO_LAST_PAGE) {
            nav_back(1);
        } else if (a->type == GIZMO_SIMULATE_CLICK && depth < 2) {
            const Gizmo *target;
            page_shown_check();
            target = menu_named_gizmo(nav_page(), a->value);
            if (target && nav_widget_state(target) == WIDGET_SHOWN) press_gizmo(nav, target, depth + 1);
        }
    }
}

static void run_actions(Nav *nav, const Gizmo *g, int depth) {
    run_actions_on(nav, g, depth, -1);
}

/* The class's own action, before the OSC's (spec_menus_seance_options 1.2): 0 lets them run, -1 skips them. */
static int class_click(Nav *nav, const Gizmo *g) {
    if (str_eq(g->kind, "APP_BUTTON_EXITGAME")) {
        /* EXIT (sub_4DDB30, id 0x73): it opens its page, and on that page it quits the game. */
        const GizmoAction *to = gizmo_action(g, GIZMO_DO_PAGE);
        if (to && nav_is(to->value)) {
            *nav->running = 0;
            return -1;
        }
        return 0;
    }
    if (monitor_button(g->kind) && race_active()) {
        /* BasicControlNav (sub_4D8540): with a session, the monitor instead of the OSC page. */
        nav_open(PAGE_MONITOR);
        return -1;
    }
    if (str_eq(g->kind, "APP_BUTTON_BACKTOMAIN") && race_active()) {
        int champ = nav_game_mode() == GAME_MODE_CHAMPIONSHIP;
        leave_session();
        if (champ) {
            /* LEAVE TRACK in a championship (sub_4DDB30 type 116): CAREER_PAGE_ONE and "Reset Main Nav Menu"; the
               button answers -1, the OSC's Do_Page MAIN MENU does not happen. */
            run_code(nav, "Reset Main Nav Menu");
            nav_open("CAREER_PAGE_ONE");
            return -1;
        }
    }
    if (text_box(g)) {
        textinput_box_font(ui_attr_font(menu_gizmo_attribute(g_menu, g), 0));
        textinput_open(g->kind);
        return 0;
    }
    return apps_button(g->kind);
}

/* A press on a gizmo outside of the cursor (SimulateClick, the page's EnterTarget): as a press at its centre. */
static void press_gizmo(Nav *nav, const Gizmo *g, int depth) {
    if (apps_owns(g->kind)) {
        int w, h;
        gizmo_box(g, &w, &h);
        if (apps_click(g, w, h, g->x + w / 2, g->y + h / 2) <= 0) return;
    } else if (class_click(nav, g) < 0) {
        return;
    }
    run_actions(nav, g, depth);
}

/* The page's EnterTarget, pressed when the keyboard is closed with Enter (the PC's Enter key in a text box), or its
   EscTarget (the game's keys, below): a press and a release of the gizmo, all its actions (spec_pc_video 9.8.8). */
static void press_target(Nav *nav, int esc) {
    const Page *page = nav_page();
    const Gizmo *target = page ? menu_named_gizmo(page, esc ? page->esc_target : page->enter_target) : 0;
    if (target && nav_widget_state(target) == WIDGET_SHOWN) press_gizmo(nav, target, 0);
}

static void press_enter_target(Nav *nav) {
    press_target(nav, 0);
}

/* A navbar tab chosen: the panel stays open with it highlighted, then its page or its code. */
static void press_tab(Nav *nav, const Layer *layer, int branch, const Tab *tab) {
    Tab picked = *tab;
    g_nav_child = (int)(tab - layer->navbar.branches[branch]);
    if (!(picked.do_page[0] && nav_open(picked.do_page)) && picked.run_code[0]) {
        run_code(nav, picked.run_code);
    }
}

/* A press of the navbar's opening buttons: open its branch on MAIN MENU, or fold it. */
static void press_branch(const Gizmo *g, int *branch) {
    int opening = *branch != g->branch;
    set_branch(branch, opening ? g->branch : 0);
    if (opening) nav_open(PAGE_MAIN);
}

/* The game's mouse in the menus (port choice ~Touch Gestures off: the PC's mouse, and the touch screen as its left
   button; spec_pc_video 9.8, PORTING "Menu mouse (PC) and touch screen (Vita)"): one event a frame
   (menumouse.h), the widget pressed keeping the button until the release, wherever the cursor goes. A button runs its
   Click actions at the press, its class's action and its Release actions at a release over it (a navbar branch the
   same, by the block that names it); a text box takes the keyboard at the press; lists, spinners, sliders and check
   boxes act at the press and follow the button held (apps_pointer); the navbar's tabs and the monitor's camera buttons
   act at a release over them; the wheel moves the list under the cursor one line; a left drag on the showroom turns
   the car (spin_showroom_turn); the right and middle buttons do nothing (the showroom's right button only drags in a
   mode of the game the port has not: spec_pc_video 9.8.10). A left press first takes the keyboard back from the box
   that has it (textinput_blur, its text kept). Returns the gizmo the held button keeps (no other hover meanwhile). */
enum { PTR_NONE, PTR_BUTTON, PTR_CLASS_BUTTON, PTR_WIDGET, PTR_TAB, PTR_CAM, PTR_SHOWROOM, PTR_GEARBAR };

/* The keyboard on the gear list of a car of more than seven gears (apps.h): the queue gives the arrows at every frame
   they are held (their mode, uikeys.c); the list moves at the press, then after 0.3 s every 0.04 s (the queue's repeat
   at Key Repeat Rate 1): Up / Down a gear, Page Up / Down seven, Home / End the first and the last. bits: the keys
   queued this frame with the pointer over the list (1 up, 2 down, 4 page up, 8 page down, 16 home, 32 end). */
static void gear_list_keys(unsigned bits) {
    static const int step[6] = {-1, 1, -7, 7, -PHYS_GEARS_MAX, PHYS_GEARS_MAX};
    static uint64_t next[6];
    static unsigned held;
    uint64_t now = thread_now_us();
    int k;
    for (k = 0; k < 6; k++) {
        unsigned b = 1u << k;
        if (!(bits & b)) {
            held &= ~b;
        } else if (!(held & b)) {
            held |= b;
            next[k] = now + 300000;
            garage_gear_scroll(step[k]);
        } else if (now >= next[k]) {
            next[k] += 40000;
            garage_gear_scroll(step[k]);
        }
    }
}
static struct {
    MenuMouse m;
    int on;          /* run at the frame before (else it starts again from the buttons as they are) */
    uint64_t t;      /* that frame's time */
    int what;        /* PTR_* of the press */
    const Gizmo *g;  /* the gizmo pressed, its box */
    int w, h;
    const Tab *tab;
    int cam;
} g_gm;

/* Not run this frame (the car, a text typed, a control captured, the finger's choice): no event is kept. */
static void game_pointer_off(void) {
    g_gm.on = 0;
    g_gm.what = PTR_NONE;
    g_img.on = 0;
    g_img.hover = 0;
    g_img.pressed = 0;
}

/* The showroom a left press goes to (sub_4BFD60), else 0. The press goes to one widget, as any press (sub_512CD0): the
   layer's first (its buttons, the navbar: its tabs and its own rectangle), then the page's, the last that holds the
   point. The showroom (a widget of the page, its picture's rectangle: on MAIN MENU almost the whole screen, under the
   layer's navbar) takes it only when it is that widget: never over a tab, a button of the layer, nor a widget of the
   page placed after it. */
static const Tab *tab_under(const Layer *layer, int branch, int x, int y);
static const Gizmo *showroom_pressed(const Layer *layer, const Page *page, int branch, int x, int y) {
    int i;
    if (tab_under(layer, branch, x, y) || navbar_at(layer, x, y) || layer_gizmo_at(layer, x, y)) return 0;
    for (i = page ? page->gizmo_count - 1 : -1; i >= 0; i--) {
        const Gizmo *g = &page->gizmos[i];
        int w, h;
        if (skip_gizmo(g)) continue;
        if (spinner_gizmo(g->kind)) {
            gizmo_box(g, &w, &h);
            if (inside(x, y, g->x, g->y, w, h)) return g;
        } else if (hit_box(g, x, y, &w, &h)) {
            return 0;
        }
    }
    return 0;
}

/* The gizmo g is among those under the point (its press would reach it). */
static int gizmo_under(const Layer *layer, const Page *page, const Gizmo *g, int x, int y) {
    int depth;
    for (depth = 0; depth < 4; depth++) {
        int w, h;
        const Gizmo *at = hit_gizmo(layer, page, x, y, &w, &h, depth);
        if (!at) return 0;
        if (at == g) return 1;
    }
    return 0;
}

/* The port's pad (L1 / R1: a PC's LB / RB; port tool, the game has no pad navigation): the page's tabs, the gizmos of a
   "tab" AttributeSet on the row of its tab buttons (those that open a page), left to right; the page's own tab is the
   picture among them without an action (or a button opening the page itself). The tab button before or after it. */
static const Gizmo *page_tab(const Page *page, int dir) {
    const Gizmo *tabs[24];
    int n = 0, i, j, k, cur = -1, row = -1000;
    unsigned opens = 0; /* bit i: tabs[i] opens a page */
    if (!page || page->modal) return 0;
    for (k = 0; k < 2; k++) {
        /* The buttons first (their row), then the pictures on that row. */
        for (i = 0; i < page->gizmo_count && n < 24; i++) {
            const Gizmo *g = &page->gizmos[i];
            const char *a = g->attribute;
            int tab = 0, page_action = 0;
            for (; *a && !tab; a++) {
                tab = (a == g->attribute || a[-1] == '_' || a[-1] == ' ') && (a[0] | 32) == 't' && (a[1] | 32) == 'a' && (a[2] | 32) == 'b' &&
                      (a[3] == 0 || a[3] == '_' || a[3] == ' ');
            }
            for (j = 0; j < g->action_count; j++) page_action |= g->actions[j].type == GIZMO_DO_PAGE;
            if (!tab || nav_widget_state(g) != WIDGET_SHOWN || (k == 0) != page_action) continue;
            if (k == 0 && row == -1000) row = g->y;
            if (g->y < row - 8 || g->y > row + 8) continue;
            for (j = n; j > 0 && tabs[j - 1]->x > g->x; j--) tabs[j] = tabs[j - 1];
            opens = (opens & ((1u << j) - 1u)) | ((opens >> j) << (j + 1)) | ((unsigned)page_action << j);
            tabs[j] = g;
            n++;
        }
    }
    for (i = 0; i < n && cur < 0; i++) {
        if (!((opens >> i) & 1u)) cur = i;
        for (j = 0; j < tabs[i]->action_count; j++) {
            if (tabs[i]->actions[j].type == GIZMO_DO_PAGE && str_eq(tabs[i]->actions[j].value, page->name)) cur = i;
        }
    }
    if (n < 2 || cur < 0) return 0;
    for (i = 1; i < n; i++) {
        k = ((cur + dir * i) % n + n) % n;
        if ((opens >> k) & 1u) return tabs[k];
    }
    return 0;
}

static const Tab *tab_under(const Layer *layer, int branch, int x, int y) {
    return branch && layer->has_navbar && !navbar_sliding() ? hit_tab(layer, branch, x, y) : 0;
}

static const Gizmo *game_pointer(Nav *nav, const Layer *layer, const Page *page, int *branch, int x, int y, unsigned buttons, int wheel) {
    MenuMouseEvent ev;
    uint64_t now = thread_now_us();
    float dt = g_gm.on ? (float)(now - g_gm.t) * 1e-6f : 0.0f;
    if (!g_gm.on) {
        menumouse_reset(&g_gm.m, buttons);
        g_gm.on = 1;
        g_gm.what = PTR_NONE;
    }
    g_gm.t = now;
    ev = menumouse_event(&g_gm.m, buttons, wheel, dt);
    /* A left press takes the keyboard back from a text box first (sub_510FE0 at the press, not at a double-click). */
    if (ev == MM_PRESS && textinput_keys_mode()) textinput_blur();
    if (ev == MM_PRESS || ev == MM_DOUBLE) {
        const Tab *tab = tab_under(layer, *branch, x, y);
        int cb = cam_button_at(x, y), depth;
        g_gm.what = PTR_NONE;
        g_gm.g = 0;
        nav->status[0] = 0;
        sound_ui(cb >= 0 ? &g_cam_gizmo[cb] : sounding_gizmo(layer, page, x, y, GIZMO_SOUND_CLICK), SOUND_UI_CLICK);
        if (cb >= 0) {
            g_gm.what = PTR_CAM;
            g_gm.cam = cb;
        } else if (tab || (navbar_at(layer, x, y) && !layer_gizmo_at(layer, x, y))) {
            /* The navbar, a widget of the layer: nothing at the press, the tab under the pointer at the release
               (sub_509CB0, spec_pc_video 9.8.7); it takes the press before the page's widgets (the showroom). */
            g_gm.what = PTR_TAB;
            g_gm.tab = tab;
        } else if (showroom_pressed(layer, page, *branch, x, y)) {
            /* The showroom's left press (sub_4BFD60): the drag, until the release. */
            g_gm.what = PTR_SHOWROOM;
        } else if (apps_gear_bar_pointer(page, x, y, APPS_POINTER_PRESS, 0.0f)) {
            /* The bar of the GENERAL page's gear list (a car of more than seven gears, apps.h): a select box's bar until
               the release. */
            g_gm.what = PTR_GEARBAR;
        } else {
            for (depth = 0; depth < 4; depth++) {
                int w, h, r;
                const Gizmo *g = hit_gizmo(layer, page, x, y, &w, &h, depth);
                /* A greyed button takes the press and does nothing. */
                if (!g || nav_widget_state(g) == WIDGET_DISABLED) break;
                g_gm.g = g;
                g_gm.w = w;
                g_gm.h = h;
                if (apps_owns(g->kind)) {
                    r = apps_pointer(g, w, h, x, y, APPS_POINTER_PRESS, 0.0f, dt);
                    if (!r) continue;
                    g_gm.what = r == APPS_POINTER_BUTTON ? PTR_CLASS_BUTTON : PTR_WIDGET;
                    if (r > 0) run_actions_on(nav, g, 0, GIZMO_ON_CLICK);
                    break;
                }
                g_gm.what = PTR_BUTTON;
                if (g->branch) {
                    if (g->branch_trigger == GIZMO_ON_CLICK) press_branch(g, branch);
                    break;
                }
                if (text_box(g) && class_click(nav, g) < 0) break;
                run_actions_on(nav, g, 0, GIZMO_ON_CLICK);
                break;
            }
        }
    } else if (ev == MM_HELD) {
        if (g_gm.what == PTR_WIDGET) apps_pointer(g_gm.g, g_gm.w, g_gm.h, x, y, APPS_POINTER_HELD, g_gm.m.held, dt);
        else if (g_gm.what == PTR_GEARBAR) apps_gear_bar_pointer(page, x, y, APPS_POINTER_HELD, g_gm.m.held);
    } else if (ev == MM_RELEASE) {
        int what = g_gm.what;
        const Gizmo *g = g_gm.g;
        g_gm.what = PTR_NONE;
        if (what == PTR_GEARBAR) apps_gear_bar_pointer(page, x, y, APPS_POINTER_RELEASE, g_gm.m.held);
        if (apps_drag_active()) {
            /* A setup dragged: the widget under the pointer takes it (spec_pages_osc T8). */
            int dw, dh;
            const Gizmo *under = hit_gizmo(layer, page, x, y, &dw, &dh, 0);
            apps_drop(under, dw, dh, x, y);
        }
        if (what == PTR_WIDGET) {
            apps_pointer(g, g_gm.w, g_gm.h, x, y, APPS_POINTER_RELEASE, g_gm.m.held, dt);
            sound_ui(g, SOUND_UI_RELEASE);
            run_actions_on(nav, g, 0, GIZMO_ON_RELEASE);
        } else if (what == PTR_CAM) {
            if (cam_button_at(x, y) == g_gm.cam) {
                sound_ui(&g_cam_gizmo[g_gm.cam], SOUND_UI_RELEASE);
                race_camera_press(g_gm.cam);
            }
        } else if (what == PTR_TAB) {
            /* The tab under the pointer at the release (the navbar kept the button since the press). */
            const Tab *t = tab_under(layer, *branch, x, y);
            if (t) press_tab(nav, layer, *branch, t);
        } else if ((what == PTR_BUTTON || what == PTR_CLASS_BUTTON) && nav_widget_state(g) == WIDGET_SHOWN &&
                   gizmo_under(layer, page, g, x, y)) {
            /* Released over the button: its class's action, then its Release actions (9.8.2). */
            int r = 1;
            sound_ui(g, SOUND_UI_RELEASE);
            if (what == PTR_CLASS_BUTTON) r = apps_click(g, g_gm.w, g_gm.h, x, y);
            else if (g->branch) r = 0;
            else if (!text_box(g) && class_click(nav, g) < 0) r = -1;
            if (g->branch && g->branch_trigger == GIZMO_ON_RELEASE) press_branch(g, branch);
            if (r > 0) run_actions_on(nav, g, 0, GIZMO_ON_RELEASE);
        }
    } else if (ev == MM_RIGHT_PRESS) {
        /* The right button: the classes that answer it (the session's grid: a driver's laps, apps_right_press). */
        int w, h;
        const Gizmo *g = hit_gizmo(layer, page, x, y, &w, &h, 0);
        /* A class that answers it plays the widget's click sound (sub_514260: its method +0x4C returns 0). The showroom
           keeps its right button until a release (sub_4BFD70, sub_4BFD80: the camera's distance and the car's move with
           Miscellaneous, spin_showroom_turn). */
        int rp = g && apps_owns(g->kind) ? apps_right_press(g, w, h, x, y) : 0;
        /* 2: the class answered without its sound (the replay studio's timeline, sub_50B380). */
        if (rp == 1) sound_ui(g, SOUND_UI_CLICK);
        else if (!rp && showroom_pressed(layer, page, *branch, x, y)) g_room_right = 1;
    } else if (ev == MM_RIGHT_RELEASE) {
        /* A release lets the showroom's two buttons go (sub_4BFD80). */
        g_room_right = 0;
        if (g_gm.what == PTR_SHOWROOM) g_gm.what = PTR_NONE;
    } else if (ev == MM_WHEEL_UP || ev == MM_WHEEL_DOWN) {
        /* The widget under the cursor, when it is a list: one line, forward up (9.4); a tree of vehicles (a scroll box)
           32 units (apps_wheel). */
        int w, h;
        const Gizmo *g = hit_gizmo(layer, page, x, y, &w, &h, 0);
        /* Over the gear list of a car of more than seven gears (its spinners or its bar): a gear. */
        if (apps_gear_list_at(page, x, y)) garage_gear_scroll(ev == MM_WHEEL_UP ? -1 : 1);
        else if (g && apps_is_list(g->kind)) apps_wheel(g, h, ev == MM_WHEEL_UP ? -1 : 1);
    }
    /* The buttons' images (g_img, draw_gizmo): the widget under the pointer, kept while a button holds one; the button
       the left button holds. The showroom: its drag. */
    {
        int w, h, held = ev == MM_HELD || ev == MM_RIGHT_HELD || ev == MM_MIDDLE_HELD;
        g_img.on = 1;
        g_img.dt = dt;
        if (!(held || ev == MM_RELEASE || ev == MM_RIGHT_RELEASE || ev == MM_MIDDLE_RELEASE)) {
            g_img.hover = hit_gizmo(layer, page, x, y, &w, &h, 0);
        }
        g_img.pressed = (g_gm.what == PTR_BUTTON || g_gm.what == PTR_CLASS_BUTTON) && (ev == MM_HELD || ev == MM_PRESS || ev == MM_DOUBLE) ? g_gm.g : 0;
        g_img.x = x;
        g_img.y = y;
        /* The showroom's buttons: the left one from its press there to a release (the right button's events, which
           replace the left one's in a frame, do not let it go), the right one likewise (g_room_right). */
        g_img.drag = g_gm.what == PTR_SHOWROOM && ev != MM_RELEASE;
        if (ev == MM_RELEASE) {
            if (g_gm.what == PTR_SHOWROOM) g_gm.what = PTR_NONE;
            g_room_right = 0;
        }
        g_img.drag_right = g_room_right;
    }
    return ev == MM_HELD && g_gm.what != PTR_NONE ? g_gm.g : 0;
}

/* The game's keys (spec_pc_video 9.8.8, 9.3), from its keyboard (plat_keys, DIK position codes; none on the Vita): the
   interface's queue of the frame (uikeys.h), made once a frame. In the menus it goes to the box that has the game's
   keyboard (textinput_keys), else to the page: Enter presses its EnterTarget (and the session's pictures,
   spec_menus_seance_options 2.4), Escape its EscTarget, Ctrl+F shows or hides the menus' frame counter; nothing else
   moves in the menus. In the car Escape is the exit key (the Vita's Start), as queued (no modifier); in the port's box of
   Escape the arrows and Enter also choose (the box is the port's: their presses, GK_* bits). */
static UiKeys g_ui_keys;
static void ui_keys_frame(void) {
    static uint64_t t0;
    uint64_t now = thread_now_us();
    float dt = t0 ? (float)(now - t0) * 1e-6f : 0.0f;
    t0 = now;
    /* Car Tool's boxes type as the game's text boxes (cartool_typing): until 4 December 2026 they had the menus' page
       modes, and a keypad digit held a moment typed it every frame. */
    uikeys_frame(&g_ui_keys, dt, textinput_keys_mode() || cartool_typing());
}

enum { GK_ESCAPE = 1, GK_ENTER = 2, GK_UP = 4, GK_DOWN = 8 };
static unsigned game_keys(void) {
    static const unsigned char dik[4] = {1, 28, 200, 208};
    static unsigned char was[256];
    unsigned char down[256];
    unsigned keys = 0;
    int i;
    plat_keys(down);
    for (i = 1; i < 4; i++) {
        if (down[dik[i]] && !was[dik[i]]) keys |= 1u << i;
    }
    memcpy(was, down, sizeof(was));
    if (uikeys_has(&g_ui_keys, 1)) keys |= GK_ESCAPE;
    return keys;
}

/* The menus' frame counter (Ctrl+F, sub_5124E0 as a landmark): the frames counted over at least 0.5 s, their number a
   second rounded to the nearest, written with the OSC's SystemFont at its own measured width and height from the top
   left corner of the menus' space; Ctrl+F again hides it and starts the count again. */
static struct {
    int on, frames, fps;
    float t;
    uint64_t last;
} g_mfps;

static void menu_fps_toggle(void) {
    g_mfps.on = !g_mfps.on;
    if (!g_mfps.on) {
        g_mfps.fps = 0;
        g_mfps.frames = 0;
        g_mfps.t = 0.0f;
    }
}

static void menu_fps_frame(void) {
    uint64_t now = thread_now_us();
    float dt = g_mfps.last ? (float)(now - g_mfps.last) * 1e-6f : 0.0f;
    g_mfps.last = now;
    if (!g_mfps.on) return;
    g_mfps.frames++;
    g_mfps.t += dt;
    if (g_mfps.t > 0.5f) {
        g_mfps.fps = (int)((float)g_mfps.frames / g_mfps.t + 0.5f);
        g_mfps.t = 0.0f;
        g_mfps.frames = 0;
    }
}

/* The floating tooltip of the game's mouse (sub_5125B0, sub_513ED0 as landmarks; spec_pc_video 9.8.13). The game makes
   it only when the menus' UIfont.MAS holds the font FTIM14BLKOUTLINED (.TGA or .BMP): not in rFactor's files, so it never
   shows there; a mod giving that font has it. Over the same widget 0.75 s (the time counted again whenever the widget
   under the pointer changes, kept while a button is held), with the player file's HUD not 0: the widget's tooltip in a
   box under it (3 units below; above it, 3 units over, when it would not fit), centred on the pointer's x of that moment
   kept within the widget's sides, pushed back into the menus' space; the box grows over 0.25 s (its size times the
   square of the time past the delay over 0.25), its width the text's at scale 1 plus a quarter of the line's height on
   each side, its height the line's; ToolTip_bg_01.tga of uibttn.mas stretched over it (none there: the box black), the
   text white at 1.2 times the menus' scale, from the box's left plus that quarter. Test word "tooltipfont=NAME" takes
   another sheet (port tool: the base game has no FTIM14BLKOUTLINED). */
static struct {
    const Gizmo *g, *shown;
    float t, cx;
} g_tip;

/* A justification code's shift of a w x h box anchored at a point (sub_5BD950: 0 left, 1 right, 2 centred; 3 to 5 the
   same at the bottom; 6 to 8 centred vertically). */
static void just_shift(int just, float w, float h, float *dx, float *dy) {
    int col = just >= 0 && just <= 8 ? just % 3 : 0, row = just >= 0 && just <= 8 ? just / 3 : 0;
    *dx = col == 1 ? -w : col == 2 ? -0.5f * w : 0.0f;
    *dy = row == 1 ? -h : row == 2 ? -0.5f * h : 0.0f;
}

static void tooltip_draw(void) {
    const Gizmo *g = g_img.on ? g_img.hover : 0;
    const TipStyle *st;
    const char *lines[3];
    int w, h, n = 0, k;
    float s, t, W = 0, H = 0, bw, bh, cx, x0, y0, dx, dy, cell;
    if (g != g_tip.g) {
        g_tip.g = g;
        g_tip.t = 0.0f;
        g_tip.shown = 0;
    } else if (g_tip.t < 1.0f) {
        g_tip.t += g_img.dt;
    }
    if (!g) return;
    st = menu_tip(g_menu, g->tip);
    lines[0] = g->tooltip;
    lines[1] = st->line2;
    lines[2] = st->line3;
    /* The lines: as many as the last that is not empty (a TOOLTIP3 alone gives three, the first two empty). */
    for (k = 0; k < 3; k++) {
        if (lines[k][0]) n = k + 1;
    }
    /* Message Center Detail of the player file not 0 (sub_5125B0; not HUD, spec_interface_restante 4.2). */
    if (g_tip.t < 0.75f || !n || settings_value("Message Center Detail", 3.0f) == 0.0f || !ui_sheet_has(g_tip_font)) return;
    if (g_tip.shown != g) {
        g_tip.shown = g;
        g_tip.cx = (float)g_img.x;
    }
    /* Measured at the widget's ToolTipFontScale (the box holds its text): the widest line, truncated once; the tallest,
       the font's height less 2 at that scale, truncated; then as fractions of 800 and 600. */
    cell = ui_sheet_height(g_tip_font);
    for (k = 0; k < n; k++) {
        float lw, lh;
        if (!lines[k][0]) continue;
        lw = floorf(ui_sheet_width(g_tip_font, lines[k]) * st->scale[0]) / 800.0f;
        lh = floorf((cell - 2.0f) * st->scale[1]) / 600.0f;
        if (lw > W) W = lw;
        if (lh > H) H = lh;
    }
    t = g_tip.t - 0.75f;
    s = t < 0.25f ? (t / 0.25f) * (t / 0.25f) : 1.0f;
    /* The box, in fractions of the zone as the game computes it: its width the text's plus a quarter of the line's
       height on each side (a fraction of 600 added to one of 800, read literally), its height n lines; centred on the
       pointer's x of its first frame kept within the widget's sides; 3 units under the widget, or over it when n lines
       would pass the bottom; kept in the zone. */
    gizmo_box(g, &w, &h);
    bw = (0.25f * H + 0.25f * H + W) * s;
    bh = (float)n * H * s;
    cx = g_tip.cx / 800.0f;
    if (cx > (float)(g->x + w) / 800.0f) cx = (float)(g->x + w) / 800.0f;
    if (cx < (float)g->x / 800.0f) cx = (float)g->x / 800.0f;
    x0 = cx - 0.5f * bw;
    y0 = (float)(g->y + h + 3) / 600.0f;
    if (y0 > 1.0f - (float)n * H) y0 = (float)(g->y - 3) / 600.0f - bh;
    if (x0 < 0.0f) x0 = 0.0f;
    if (x0 > 1.0f - bw) x0 = 1.0f - bw;
    if (y0 < 0.0f) y0 = 0.0f;
    if (y0 > 1.0f - bh) y0 = 1.0f - bh;
    /* The background: ToolTipBGMap of uibttn.mas under ToolTipBGColorARGB (the colour alone without the picture),
       placed by ToolTipTextJustification as the text is (M). */
    just_shift(st->just, bw * 800.0f, bh * 600.0f, &dx, &dy);
    {
        float bx = x0 * 800.0f + dx, by = y0 * 600.0f + dy;
        if (!ui_surface_tint(st->bg_map, bx, by, bw * 800.0f, bh * 600.0f, st->bg)) ui_rectf(bx, by, bw * 800.0f, bh * 600.0f, st->bg);
        /* Line k at (a quarter of the line's height, k / n) of the box, in the key's colour and justification, at
           ToolTipFontScale times the growth. */
        for (k = 0; k < n; k++) {
            float ax = bx + 0.25f * H * s * 800.0f, ay = by + (float)k / (float)n * bh * 600.0f, tx, ty;
            if (!lines[k][0]) continue;
            just_shift(st->just, ui_sheet_width(g_tip_font, lines[k]) * st->scale[0] * s, cell * st->scale[1] * s, &tx, &ty);
            ui_sheet_text(g_tip_font, ax + tx, ay + ty, st->scale[0] * s, st->scale[1] * s, st->color, lines[k]);
        }
    }
}

static void menu_fps_draw(void) {
    char text[16];
    const char *font = g_menu && g_menu->system_font[0] ? g_menu->system_font : "12fonttest";
    float w, h;
    if (!g_mfps.on || g_mfps.fps < 0) return;
    snprintf(text, sizeof(text), "%d", g_mfps.fps);
    /* The game's measure: the width once truncated, the height that of the font less 2 (spec_pc_video 9.1). */
    w = floorf(ui_text_width(font, text));
    h = floorf(ui_font_height(font) - 2.0f);
    if (w > 0.0f && h > 0.0f) ui_text(font, w, h, 0, text);
}

/* Tab in a box that has the game's keyboard (sub_502C10): the keyboard goes to the next text box of the page after it,
   else the first from the page's start before it; none, it stays. The game asks only whether the box takes the
   keyboard; the port also passes over the boxes it hides (network). */
static void next_text_box(const Page *page) {
    int i, at = -1, n = page ? page->gizmo_count : 0;
    for (i = 0; i < n && at < 0; i++) {
        if (text_box(&page->gizmos[i]) && str_eq(page->gizmos[i].kind, textinput_kind())) at = i;
    }
    for (i = 1; at >= 0 && i < n; i++) {
        const Gizmo *g = &page->gizmos[(at + i) % n];
        if (text_box(g) && nav_widget_state(g) != WIDGET_HIDDEN && !g->port_hidden) {
            textinput_blur();
            textinput_box_font(ui_attr_font(menu_gizmo_attribute(g_menu, g), 0));
        textinput_open(g->kind);
            return;
        }
    }
}

/* The box of Escape in the car under the game's mouse (sub_4BB8D0, sub_4BB770 as landmarks; spec_pc_video 9.3): the line
   under the pointer is the one lit; the left button let go (wherever it went down) picks the line under the pointer, and
   none leaves the box open. The box and its lines are the port's (hud_exit_menu). */
static void exit_menu_mouse(const char **labels) {
    static unsigned was;
    PlatMouse m;
    int n, sel = 0, line;
    plat_mouse(&m);
    n = race_exit_menu(labels, 4, &sel);
    line = m.present && m.inside ? hud_exit_menu_line(labels, n, SCREEN_W, SCREEN_H, (float)m.x, (float)m.y) : -1;
    if (line >= 0) race_exit_select(line);
    if (!(m.buttons & PLAT_MOUSE_LEFT) && (was & PLAT_MOUSE_LEFT) && line >= 0) race_exit_key(0, 0, 1, 0);
    was = m.buttons;
}

/* The menus' right stick (the port's pad): pushed past a third, the rows it scrolls this frame, its push times the port's
   steps (display_menu_ticks) counted in a row every 600; + down. */
static int stick_rows(int stick, int ticks, int *accum) {
    int ry = stick - 128, rows = 0;
    if (ry > 40 || ry < -40) {
        *accum += ry * ticks;
        while (*accum > 600) {
            rows++;
            *accum -= 600;
        }
        while (*accum < -600) {
            rows--;
            *accum += 600;
        }
    } else {
        *accum = 0;
    }
    return rows;
}

/* Draws a page as the main loop shows it: its Surface at its origin, its gizmos, its layer's gizmos and the navbar. */
static void draw_page(Layer *layer, const Page *page, int cursor_x, int cursor_y, int branch) {
    int i;
    if (page && page->surface[0]) {
        ui_surface(page->surface, page->x, page->y, page->w, page->h);
    }
    for (i = 0; page && i < page->gizmo_count; i++) {
        draw_gizmo(&page->gizmos[i], cursor_x, cursor_y, 0);
    }
    for (i = 0; i < layer->gizmo_count; i++) {
        draw_gizmo(&layer->gizmos[i], cursor_x, cursor_y, layer->gizmos[i].branch && layer->gizmos[i].branch == branch);
    }
    if (branch && layer->has_navbar && !navbar_sliding()) {
        draw_tabs(layer, branch, cursor_x, cursor_y);
    }
}

/* ---- the menu themes' host (theme.h; port choice ~Menu Theme, docs/MODDING_THEMES.md) ----
   A theme draws the page its own way; what it reads of a widget and what it does with one go through this loop's own
   functions (the drawing of a widget, captured; a press as the pad's cross gives it), never a copy of them. */
static Nav *g_th_nav;

static int th_widget(const Gizmo *g, int *type, int *w, int *h, int *state) {
    if (g->port_hidden || skip_gizmo(g)) return 0;
    gizmo_box(g, w, h);
    *state = nav_widget_state(g);
    if (text_box(g)) {
        *type = THEME_W_TEXTBOX;
    } else if (spinner_gizmo(g->kind)) {
        *type = THEME_W_SHOWROOM;
    } else if (str_eq(g->kind, "APP_PICTURE_REPLAYDISPLAY") || str_eq(g->kind, "APP_PICTURE_RF_REPLAYDISPLAY_LOWQUALITY") ||
               str_eq(g->kind, "APP_RF_FULLDISPLAY")) {
        *type = THEME_W_VIEW;
    } else if (strstr(g->kind, "BINK") && !apps_owns(g->kind)) {
        *type = THEME_W_VIDEO;
    } else if (apps_owns(g->kind)) {
        switch (apps_widget_class(g->kind)) {
        case APPS_W_LIST: *type = THEME_W_LIST; break;
        case APPS_W_SPINNER: *type = THEME_W_SPINNER; break;
        case APPS_W_SLIDER: *type = THEME_W_SLIDER; break;
        case APPS_W_CHECK: *type = THEME_W_CHECK; break;
        case APPS_W_TIMELINE: *type = THEME_W_TIMELINE; break;
        default:
            *type = strncmp(g->kind, "APP_TOGGLE", 10) == 0 ? THEME_W_TOGGLE
                    : strstr(g->kind, "BUTTON")               ? THEME_W_BUTTON
                    : strncmp(g->kind, "APP_PICTURE_", 12) == 0 ? THEME_W_PICTURE
                                                                : THEME_W_TEXT;
        }
    } else if (g->branch || (pressable(g) && !str_eq(g->kind, "GENERIC_STATIC_PICTURE") && !static_picture(g->kind))) {
        *type = THEME_W_BUTTON;
    } else if (str_eq(g->kind, "GENERIC_STATIC_PICTURE") || strstr(g->kind, "PICTURE")) {
        *type = THEME_W_PICTURE;
    } else {
        *type = THEME_W_TEXT;
    }
    return 1;
}

static void th_capture(const Gizmo *g) {
    draw_gizmo(g, -1000, -1000, g->branch && g->branch == *g_th_nav->branch);
}

static int th_press(const Gizmo *g, int x, int y) {
    Nav *nav = g_th_nav;
    int w, h, r;
    if (!g || nav_widget_state(g) != WIDGET_SHOWN) return 0;
    gizmo_box(g, &w, &h);
    if (x < 0) {
        x = g->x + w / 2;
        y = g->y + h / 2;
    }
    nav->status[0] = 0;
    if (textinput_keys_mode()) textinput_blur();
    sound_ui(g, SOUND_UI_CLICK);
    if (apps_owns(g->kind)) {
        apps_input_source("theme");
        r = apps_click(g, w, h, x, y);
        if (r > 0) run_actions(nav, g, 0);
        return r != 0;
    }
    if (g->branch) press_branch(g, nav->branch);
    else press_gizmo(nav, g, 0);
    return 1;
}

static int th_list_select(const Gizmo *g, int row) {
    int w, h, r;
    if (!g || nav_widget_state(g) != WIDGET_SHOWN) return 0;
    gizmo_box(g, &w, &h);
    g_th_nav->status[0] = 0;
    sound_ui(g, SOUND_UI_CLICK);
    apps_input_source("theme");
    r = apps_list_activate(g, w, h, row);
    if (r > 0) run_actions(g_th_nav, g, 0);
    return r;
}

static int th_branch(void) {
    return *g_th_nav->branch;
}

static void th_tab(int b, int index) {
    Layer *layer = nav_layer();
    if (!layer || !layer->has_navbar) return;
    g_th_nav->status[0] = 0;
    press_tab(g_th_nav, layer, b, &layer->navbar.branches[b][index]);
}

static void th_back(void) {
    g_th_nav->status[0] = 0;
    if (!nav_back(1) && *g_th_nav->branch) set_branch(g_th_nav->branch, 0);
}

static void th_code(const char *code) {
    g_th_nav->status[0] = 0;
    run_code(g_th_nav, code);
}

static int th_open(const char *page) {
    return nav_open(page);
}

static void th_exit(void) {
    g_th_nav->status[0] = 0;
    if (nav_is(PAGE_EXIT)) *g_th_nav->running = 0;
    else run_code(g_th_nav, "Check, then exit game");
}

static int th_key_target(int esc) {
    const Page *page = nav_page();
    const Gizmo *t = page ? menu_named_gizmo(page, esc ? page->esc_target : page->enter_target) : 0;
    if (!esc) enter_on_picture(page);
    if (!t || nav_widget_state(t) != WIDGET_SHOWN) return 0;
    press_target(g_th_nav, esc);
    return 1;
}

static const char *th_status(void) {
    return g_th_nav->status;
}

static void th_clear_status(void) {
    g_th_nav->status[0] = 0;
}

typedef struct ThCap {
    char *text;
    size_t cap, n;
} ThCap;

static void th_cap_line(void *ctx, int kind, const char *name, float x, float y, float w, float h, const char *text) {
    ThCap *c = (ThCap *)ctx;
    (void)name, (void)x, (void)y, (void)w, (void)h;
    if (kind != UI_CAP_TEXT || !text[0] || str_eq(text, "Download") || str_eq(text, "Refuse") || str_eq(text, "Close")) return;
    if (c->n + strlen(text) + 2 < c->cap) c->n += (size_t)snprintf(c->text + c->n, c->cap - c->n, "%s%s", c->n ? "\n" : "", text);
}

/* The download box's texts as dlbox_draw writes them (captured), its answers' captions. */
static int th_download(char *text, size_t cap, char *yes, char *no, size_t bcap) {
    NetDlBox b;
    char file[96];
    float share = 0;
    ThCap c;
    int busy = netdl_client_progress(file, sizeof(file), &share);
    if (!busy && !netdl_client_box(&b)) return 0;
    c.text = text;
    c.cap = cap;
    c.n = 0;
    text[0] = 0;
    ui_capture(th_cap_line, &c);
    dlbox_draw(-1000, -1000);
    ui_capture(0, 0);
    str_copy(yes, bcap, busy || b.not_own || b.no_room ? "" : "Download");
    str_copy(no, bcap, busy ? "" : b.not_own || b.no_room ? "Close" : "Refuse");
    return 1;
}

static void th_download_answer(int yes) {
    NetDlBox b;
    if (!netdl_client_box(&b)) return;
    netdl_client_answer(yes && !b.not_own && !b.no_room);
    g_dlbox_t = 0;
}

static void th_camera(int group) {
    race_camera_press(group);
}

static void th_car_turn(int held, int x, int y) {
    static uint64_t last;
    uint64_t now = thread_now_us();
    float dt = last && now > last ? (float)((double)(now - last) * 1e-6) : 0.0f;
    last = now;
    spin_showroom_turn(held, 0, settings_value("Miscellaneous", 0.0f) != 0.0f, x, y, dt);
}

static void th_sound(const Gizmo *g, int click) {
    if (click) sound_ui(g, SOUND_UI_CLICK);
    else sound_ui_hover(g);
}

/* L1 / R1 the theme leaves: the page's tab before or after, as the menus' pad presses it. */
static int th_page_tab(int dir) {
    const Gizmo *t = page_tab(nav_page(), dir);
    if (!t) return 0;
    sound_ui(t, SOUND_UI_CLICK);
    g_th_nav->status[0] = 0;
    press_gizmo(g_th_nav, t, 0);
    return 1;
}

static const ThemeHost k_theme_host = {th_widget, th_capture,  th_press,  th_list_select, th_branch,   th_tab,
                                       th_back,   th_code,     th_open,   th_exit,        th_key_target, th_status,
                                       th_clear_status, th_download, th_download_answer, th_camera, th_car_turn, th_sound,
                                       th_page_tab};

/* Emulator test words that stay in the menus (autotest.txt): "page=A,B" opens these pages in turn 40 frames in ('+'
   stands for a space: "page=REPLAY+MINIMIZED,DELETE+REPLAY" shows the dialog over its page); "navtest" walks the
   navigation core, a step every 1.5 s, logging the page, the history depth and the text boxes after each step (Start,
   Circle, Do_Last_Page, the modal pages over their page, the bouncer, SimulateClick and the keyboard, EnterTarget, the
   game modes). Nothing is written: Rename and Delete are cancelled, the profile pages only change page. Add "noime" to
   type with the port's keyboard (the system dialog cannot be driven by the test). */
static void autotest_open_pages(const char *list) {
    char name[MENU_NAME];
    int k = 0;
    for (;; list++) {
        if (*list == ',' || !*list) {
            name[k] = 0;
            if (k) {
                char line[160];
                snprintf(line, sizeof(line), "autotest: page %s %s", name, nav_open(name) ? "open" : "not found");
                log_line(line);
            }
            k = 0;
            if (!*list) break;
        } else if (k < MENU_NAME - 1) {
            name[k++] = *list == '+' ? ' ' : *list;
        }
    }
}

/* NT_NAME puts a name in the new profile's box (navtest: the current profile's, in capitals; proftest: the test
   profile's). */
enum { NT_LOG, NT_KEY, NT_CODE, NT_OPEN, NT_PRESS, NT_TAP, NT_ADJUST, NT_FN, NT_NAME };
typedef struct NavStep {
    int type;
    const char *arg;
    unsigned key;
    int x, y; /* NT_TAP: the point; NT_ADJUST: x is the arrow (-1, 1) on the spinner named by arg */
    void (*fn)(void); /* NT_FN */
} NavStep;
static const NavStep k_navtest[] = {
    {NT_LOG, "start", 0, 0, 0},
    {NT_KEY, "Start: EXIT GAME", PLAT_BTN_START, 0, 0},
    {NT_KEY, "Circle: back", PLAT_BTN_CIRCLE, 0, 0},
    {NT_CODE, "Check, then goto practice", 0, 0, 0},
    {NT_OPEN, "NO_OPPONENTS", 0, 0, 0},
    {NT_TAP, "bouncer", 0, 400, 150},
    {NT_OPEN, "CHAMPIONSHIP START NEW SEASON WANING", 0, 0, 0},
    {NT_TAP, "Cancel (Do_Last_Page)", 0, 325, 356},
    {NT_CODE, "Check, then goto Main", 0, 0, 0},
    {NT_CODE, "Check, then goto replay", 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_TODELETEREPLAY", 0, 0, 0},
    {NT_KEY, "Circle: back", PLAT_BTN_CIRCLE, 0, 0},
    {NT_PRESS, "APP_BUTTON_REPLAYRENAMESELECT", 0, 0, 0},
    {NT_KEY, "Circle: keyboard cancelled", PLAT_BTN_CIRCLE, 0, 0},
    {NT_KEY, "Circle: back", PLAT_BTN_CIRCLE, 0, 0},
    {NT_CODE, "Check, then goto Main", 0, 0, 0},
    {NT_OPEN, "BASICPROFILEPAGE", 0, 0, 0},
    {NT_OPEN, "PROFILE ADD", 0, 0, 0},
    {NT_PRESS, "TEXTINPUT_NEWPROFILENAME", 0, 0, 0},
    {NT_KEY, "Cross: A", PLAT_BTN_CROSS, 0, 0},
    {NT_KEY, "Right", PLAT_BTN_RIGHT, 0, 0},
    {NT_KEY, "Cross: B", PLAT_BTN_CROSS, 0, 0},
    {NT_KEY, "Circle: keyboard cancelled", PLAT_BTN_CIRCLE, 0, 0},
    /* The profile's own name in capitals: a name taken (compared without case), nothing is created. */
    {NT_NAME, "box: the profile's name", 0, 0, 0},
    {NT_PRESS, "TEXTINPUT_NEWPROFILENAME", 0, 0, 0},
    {NT_KEY, "Start: Enter (EnterTarget)", PLAT_BTN_START, 0, 0},
    {NT_KEY, "Circle: back", PLAT_BTN_CIRCLE, 0, 0},
    {NT_KEY, "Circle: back", PLAT_BTN_CIRCLE, 0, 0},
    {NT_KEY, "Circle: back", PLAT_BTN_CIRCLE, 0, 0},
    {NT_CODE, "Check, then goto championship", 0, 0, 0},
    {NT_KEY, "Circle: back", PLAT_BTN_CIRCLE, 0, 0},
    {NT_LOG, "done", 0, 0, 0},
};

/* "proftest=NAME" (autotest.txt): a test profile NAME is created through PROFILE ADD's Accept, the list goes to the
   next profile and back, then R_FACTOR_DELETE_PROFILE's Accept deletes it (writes and deletes UserData\NAME only). */
static const NavStep k_proftest[] = {
    {NT_LOG, "start", 0, 0, 0},
    {NT_OPEN, "BASICPROFILEPAGE", 0, 0, 0},
    {NT_OPEN, "PROFILE ADD", 0, 0, 0},
    {NT_NAME, "box: the test profile's name", 0, 0, 0},
    {NT_PRESS, "APP_UNIQUE_BUTTON_ADDPROFILE", 0, 0, 0},
    {NT_OPEN, "MAIN MENU", 0, 0, 0},
    {NT_OPEN, "BASICPROFILEPAGE", 0, 0, 0},
    {NT_ADJUST, "APP_DROPDOWNSPINBOX_PLAYERPROFILE", 0, 1, 0},
    {NT_ADJUST, "APP_DROPDOWNSPINBOX_PLAYERPROFILE", 0, -1, 0},
    {NT_OPEN, "R_FACTOR_DELETE_PROFILE", 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_DELETEPROFILE", 0, 0, 0},
    {NT_LOG, "done", 0, 0, 0},
};

/* navtest's and proftest's state line: the profile, the profiles on the card, the message line. */
static void profile_line(char *out, size_t cap) {
    snprintf(out, cap, " | profile \"%s\" of %d msg \"%s\"", profile_current(), profile_count(), apps_message());
}

static void ct_pick_unowned(void) {
    apps_test_pick(0);
}

static void ct_pick_owned(void) {
    apps_test_pick(1);
}

/* "careertest" (with "noime"): LOAD CIRCUIT with a car the rFm does not let the player drive (refused), the
   opponents' classes unticked (NO_OPPONENTS) then all ticked, the season list (first season the player may pick),
   Create and CONTINUE, without creating the season. It writes the career's SinglePlayerFilter and the PLR: back up
   UserData first. */
static const NavStep k_careertest[] = {
    {NT_LOG, "start", 0, 0, 0, 0},
    {NT_FN, "a car not owned", 0, 0, 0, ct_pick_unowned},
    {NT_CODE, "Check, then goto practice", 0, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_CIRCUITSELECT", 0, 0, 0, 0},
    {NT_FN, "an owned car", 0, 0, 0, ct_pick_owned},
    {NT_OPEN, "OPPONENT INFORMATION", 0, 0, 0, 0},
    {NT_CODE, "Multi Filter remove all", 0, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_CIRCUITSELECT", 0, 0, 0, 0},
    {NT_KEY, "Circle: back", PLAT_BTN_CIRCLE, 0, 0, 0},
    {NT_CODE, "Multi Filter add all", 0, 0, 0, 0},
    {NT_CODE, "Check, then goto Main", 0, 0, 0, 0},
    {NT_CODE, "Check, then goto championship", 0, 0, 0, 0},
    {NT_KEY, "Down: first season picked", PLAT_BTN_DOWN, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_CH_SELECTSEASONCREATE", 0, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_CH_SELECTVEHICLE", 0, 0, 0, 0},
    {NT_LOG, "done", 0, 0, 0, 0},
};

static void careertest_line(char *out, size_t cap) {
    size_t n = (size_t)snprintf(out, cap, " | msg \"%s\"", apps_message());
    if (n < cap) apps_test_line(out + n, cap - n);
}

/* "champtest" (with "noime" and "season=NAME", '_' for a space): a season created (CREATE SEASON) with the first owned
   vehicle it takes, then each race: NEXT RACE, LOAD CIRCUIT, Next Session to the race, LEAVE TRACK; the first weekend
   is left in the qualifying first and taken again there. Each line: the season (apps_champ_test_line). It writes the
   career and the PLR: run it on a copy of UserData. */


static void ct_champ_pick(void) {
    if (!apps_test_season(g_champ_season)) log_line("champtest: season not found or not pickable");
}

#define CT_RACE                                                                                                                  \
    {NT_PRESS, "APP_BUTTON_CH_RESUMESEASON", 0, 0, 0, 0}, {NT_PRESS, "APP_BUTTON_CIRCUITSELECT", 0, 0, 0, 0},                   \
        {NT_PRESS, "APP_BUTTON_NEXTSESSION", 0, 0, 0, 0}, {NT_PRESS, "APP_BUTTON_NEXTSESSION", 0, 0, 0, 0},                     \
        {NT_PRESS, "APP_BUTTON_NEXTSESSION", 0, 0, 0, 0}, {NT_PRESS, "APP_BUTTON_BACKTOMAIN", 0, 0, 0, 0}
static const NavStep k_champtest[] = {
    {NT_LOG, "start", 0, 0, 0, 0},
    {NT_CODE, "Check, then goto championship", 0, 0, 0, 0},
    {NT_FN, "season picked", 0, 0, 0, ct_champ_pick},
    {NT_OPEN, "CAREER_OPTIONS_SELECT", 0, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_CH_NEWSEASON", 0, 0, 0, 0},
    /* The first weekend left in the qualifying, then taken again there. */
    {NT_PRESS, "APP_BUTTON_CH_RESUMESEASON", 0, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_CIRCUITSELECT", 0, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_NEXTSESSION", 0, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_BACKTOMAIN", 0, 0, 0, 0},
    CT_RACE,
    CT_RACE,
    CT_RACE,
    CT_RACE,
    CT_RACE,
    CT_RACE,
    {NT_LOG, "done", 0, 0, 0, 0},
};

static void champtest_line(char *out, size_t cap) {
    size_t n = (size_t)snprintf(out, cap, " | session %d \"%s\"", race_active(), race_active() ? race_session_name() : "");
    if (n < cap) apps_champ_test_line(out + n, cap - n);
}

/* "ctltest" (with "noime"): the controls list and its popup (in use, wait again, confirmed, reserved key, Escape), a
   preset saved as "A" then refused, Basic Controls = PS Vita, Load, the Difficulty and Rules presets and their return to
   Custom. It writes the bindings, a preset A.ini and the options: back up UserData first. */
static const NavStep k_ctltest[] = {
    {NT_LOG, "start", 0, 0, 0},
    {NT_OPEN, "ADVANCED CONTROLS MAPPING AND KEYBOARD", 0, 0, 0},
    {NT_PRESS, "APP_UNIQUE_SELBOX_CONTROLCONFIGLIST", 0, 0, 0},
    {NT_KEY, "Cross: in use", PLAT_BTN_CROSS, 0, 0},
    {NT_KEY, "Triangle: wait again", PLAT_BTN_TRIANGLE, 0, 0},
    {NT_KEY, "Cross: in use", PLAT_BTN_CROSS, 0, 0},
    {NT_KEY, "Cross: confirmed", PLAT_BTN_CROSS, 0, 0},
    {NT_PRESS, "APP_UNIQUE_SELBOX_CONTROLCONFIGLIST", 0, 0, 0},
    {NT_KEY, "Volume up: reserved", PLAT_BTN_VOLUP, 0, 0},
    {NT_KEY, "Start: skip", PLAT_BTN_START, 0, 0},
    {NT_OPEN, "NAME CONTROLLER", 0, 0, 0},
    {NT_PRESS, "TEXTINPUT_NEWCONTROLLERNAME", 0, 0, 0},
    {NT_KEY, "Cross: A", PLAT_BTN_CROSS, 0, 0},
    {NT_KEY, "Start: Enter", PLAT_BTN_START, 0, 0},
    {NT_PRESS, "APP_BUTTON_ADDCONTROLLER", 0, 0, 0},
    {NT_OPEN, "NAME CONTROLLER", 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_ADDCONTROLLER", 0, 0, 0},
    {NT_KEY, "Circle: back", PLAT_BTN_CIRCLE, 0, 0},
    {NT_ADJUST, "APP_SPINBOX_GAMEOPT_BASICCONTROLS", 0, 1, 0},
    {NT_PRESS, "APP_BUTTON_LOADCONTROLLER", 0, 0, 0},
    {NT_ADJUST, "APP_SPINBOX_GAMEOPT_DIFFICULTY", 0, 1, 0},
    {NT_ADJUST, "APP_SPINBOX_GAMEOPT_DIFFICULTY", 0, -1, 0},
    {NT_ADJUST, "APP_SPINBOX_GAMEOPT_DIFFICULTY", 0, 1, 0},
    {NT_OPEN, "ADVANCED DIFFICULTY", 0, 0, 0},
    {NT_ADJUST, "APP_SPINBOX_DRIVINGAID_STEERINGHELP", 0, -1, 0},
    {NT_ADJUST, "APP_SPINBOX_GAMEOPT_BASICRULES", 0, -1, 0},
    {NT_ADJUST, "APP_SPINBOX_GAMEOPT_BASICRULES", 0, 1, 0},
    {NT_OPEN, "ADVANCEDRULESPAGE", 0, 0, 0},
    {NT_ADJUST, "APP_SPINBOX_GAMEOPT_OPPONENTS", 0, 1, 0},
    {NT_ADJUST, "APP_SPINBOX_GAMEOPT_OPPONENTS", 0, -1, 0},
    {NT_OPEN, "ADVDISPLAYWORLDPAGE", 0, 0, 0},
    {NT_ADJUST, "APP_SPINBOX_GAMEOPT_BASICDISPLAY", 0, 1, 0},
    {NT_ADJUST, "APP_SPINBOX_GRAPHOPT_VISIBLEVEHICLES", 0, 1, 0},
    {NT_LOG, "done", 0, 0, 0},
};

/* ctltest's state line: the popup, the command it waited for and its binding, the presets and some of their options. */
static void ctltest_line(char *out, size_t cap) {
    static char cmd[64];
    char q1[128], q2[128], row[128] = "", *dash;
    int i;
    controls_query_text(0, q1, sizeof(q1));
    controls_query_text(1, q2, sizeof(q2));
    dash = strstr(q1, ") - ");
    if (dash) str_copy(cmd, sizeof(cmd), dash + 4);
    for (i = 0; cmd[0] && i < controls_rows(); i++) {
        controls_row_text(i, row, sizeof(row));
        if (strncmp(row, cmd, strlen(cmd)) == 0 && row[strlen(cmd)] == '\t') break;
        row[0] = 0;
    }
    snprintf(out, cap, "| q1 \"%s\" q2 \"%s\" row \"%s\" | basic controls %g difficulty %g rules %g display %g | steer help %g "
             "damage %g realism %g fuel %g length %g opponents %g visible %g | preset \"%s\" msg \"%s\"", q1, q2, row,
             settings_value("Basic Controls", -1), settings_value("Difficulty", -1), settings_value("Basic Rules", -1),
             settings_value("Basic Display", -1), settings_value("Steering Help", -1), settings_value("QUICK Damage Multiplier", -1),
             settings_value("AI Realism", -1), settings_value("QUICK Fuel Consumption Multiplier", -1),
             settings_value("QUICK Race Length", -1), settings_value("QUICK Opponents", -1), settings_value("Max Visible Vehicles", -1),
             controls_preset_name(), apps_message());
}

static void gt_pick_track(void) {
    if (g_auto.track[0] && !apps_pick_track(g_auto.track)) log_line("autotest: track not found");
}

static void gt_pick_setup(void) {
    garage_pick_file(0);
}

static const Gizmo *shown_gizmo(const char *kind);

/* The mouse's drag of a setup (spec_pages_osc T8): setup 0 held on the setups' list, let go over a shown row of the
   folders' list other than the current folder (a copy there), or over Delete (removed without the question). */
static void gt_drag(int to_delete) {
    const Gizmo *files, *to;
    char line[320];
    int w, h, tw, th, x = 0, y = 0, i, at = -1;
    garage_pick_file(0);
    files = shown_gizmo("APP_UNIQUE_SELBOX_GARAGESETTINGSFOLDERCONTENTDISPLAY");
    to = shown_gizmo(to_delete ? "APP_BUTTON_GARAGE_TODELETESETUP" : "APP_UNIQUE_SELBOX_GARAGESETTINGSFOLDERLIST");
    if (!files || !to || garage_file_picked() < 0) {
        log_line("gartest drag: no setup, list or button");
        return;
    }
    gizmo_box(files, &w, &h);
    gizmo_box(to, &tw, &th);
    apps_pointer(files, w, h, files->x + w / 4, files->y + h / 4, APPS_POINTER_HELD, 0.0f, 0.0f);
    if (to_delete) {
        x = to->x + tw / 2;
        y = to->y + th / 2;
    } else {
        for (i = 0; i < garage_folder_count() && at < 0; i++) {
            if (i != garage_folder_picked() && apps_list_row_point(to, tw, th, i, &x, &y)) at = i;
        }
    }
    snprintf(line, sizeof(line), "gartest drag: \"%s\" dragged %d, let go on %s at %d,%d (folder \"%s\")", garage_file_row(0),
             apps_drag_active(), to->kind, x, y, at >= 0 ? garage_folder_name(at) : "");
    log_line(line);
    apps_drop(to, tw, th, x, y);
}

static void gt_drag_folder(void) {
    gt_drag(0);
}

static void gt_drag_delete(void) {
    gt_drag(1);
}

/* "gartest track=Brianza_JR noime": a session loaded from the menus, Select on CHAT_EXPANDED's picture
   (REPLAY_FULLSCREEN and back), the garage's Save (new file, then the overwrite question and Accept), Assign of the
   first setup (FavoriteAndFixedSetups.gal, "Default:"), Delete (hidden without a setup picked), the mouse's drag of the
   first setup to another folder (a copy there) and, after Delete, to Delete, the menu's controller tabs with a session,
   the session's controls page. It writes and deletes setups in the track's folder, copies one to another folder and
   writes the .gal: back up UserData first. */
static const NavStep k_gartest[] = {
    {NT_LOG, "start", 0, 0, 0, 0},
    {NT_FN, "pick track", 0, 0, 0, gt_pick_track},
    {NT_CODE, "Check, then goto practice", 0, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_CIRCUITSELECT", 0, 0, 0, 0},
    {NT_LOG, "session", 0, 0, 0, 0},
    {NT_OPEN, "CHAT_EXPANDED", 0, 0, 0, 0},
    {NT_KEY, "Select: full screen", PLAT_BTN_SELECT, 0, 0, 0},
    {NT_KEY, "Select: back", PLAT_BTN_SELECT, 0, 0, 0},
    {NT_OPEN, "BASIC GARAGE SETUPS", 0, 0, 0, 0},
    {NT_OPEN, "GARAGE_SAVE_FILE_TEXT_INPUT", 0, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_GARAGE_SAVESETUP", 0, 0, 0, 0},
    {NT_OPEN, "GARAGE_SAVE_FILE_TEXT_INPUT", 0, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_GARAGE_SAVESETUP", 0, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_GARAGE_SAVESETUPCONFIRMATION", 0, 0, 0, 0},
    {NT_FN, "pick setup 0", 0, 0, 0, gt_pick_setup},
    {NT_FN, "drag setup 0 to a folder", 0, 0, 0, gt_drag_folder},
    {NT_PRESS, "APP_BUTTON_GARAGE_SETSETUPASDEFAULT", 0, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_GARAGE_TODELETESETUP", 0, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_GARAGE_DELETESETUP", 0, 0, 0, 0},
    {NT_OPEN, "GARAGE_SAVE_FILE_TEXT_INPUT", 0, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_GARAGE_SAVESETUP", 0, 0, 0, 0},
    {NT_FN, "drag setup 0 to Delete", 0, 0, 0, gt_drag_delete},
    {NT_OPEN, "ADVANCED CONTROL 1", 0, 0, 0, 0},
    {NT_OPEN, "CONTROLS_MAPPING", 0, 0, 0, 0},
    {NT_LOG, "done", 0, 0, 0, 0},
};

/* "rptest noime" (with replay files A.Vcr, B.Vcr and a third in ReplayDir): Rename A to the existing B (REPLAY OVERWRITE
   CONFIRM, Yes), Delete of the picked file, PLAY REPLAY of the next one, the studio's maximized page shown bare by Select
   and back. It renames and deletes replay files: back up UserData first. */
static const NavStep k_rptest[] = {
    {NT_LOG, "start", 0, 0, 0, 0},
    {NT_CODE, "Check, then goto replay", 0, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_REPLAYRENAMESELECT", 0, 0, 0, 0},
    {NT_KEY, "Right", PLAT_BTN_RIGHT, 0, 0, 0},
    {NT_KEY, "Cross: B", PLAT_BTN_CROSS, 0, 0, 0},
    {NT_KEY, "Start: Enter (EnterTarget)", PLAT_BTN_START, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_REPLAYRENAMECONFIRM", 0, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_TODELETEREPLAY", 0, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_DELETEREPLAY", 0, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_PLAYREPLAY", 0, 0, 0, 0},
    {NT_LOG, "studio", 0, 0, 0, 0},
    {NT_OPEN, "REPLAY STUDIO MAXIMIZED", 0, 0, 0, 0},
    {NT_KEY, "Select: bare", PLAT_BTN_SELECT, 0, 0, 0},
    {NT_KEY, "Select: studio", PLAT_BTN_SELECT, 0, 0, 0},
    {NT_LOG, "done", 0, 0, 0, 0},
};

static const Gizmo *shown_gizmo(const char *kind);

static void gartest_line(char *out, size_t cap) {
    char cur[160] = "", def[160] = "";
    if (race_active()) {
        garage_text("APP_TEXTVALUE_CURRENTVEHICLESETUP", cur, sizeof(cur));
        garage_text("APP_TEXTVALUE_FAVORITEGARAGESETUP", def, sizeof(def));
    }
    snprintf(out, cap, "| setups %d pick %d first \"%s\" delete shown %d save \"%s\" | \"%s\" \"%s\" | controller tabs shown %d | "
             "controls rows %d | session %d msg \"%s\"", garage_file_count(), garage_file_picked(), garage_file_row(0),
             garage_visible("APP_BUTTON_GARAGE_TODELETESETUP"), textinput_text("TEXTINPUT_GARAGE_SAVEFILE"), cur, def,
             shown_gizmo("APP_BUTTON_ONLYSETUPPHASE") != 0, controls_rows(), race_active(), apps_message());
}

/* "basictest track=Brianza_JR" (port tool; PORTING "The sliders, the text boxes, the widgets' own Offset keys and the
   select boxes' lines (the game's rule)"): a session loaded from the menus, the garage's BASIC page shown, then the
   gearing slider pressed at the middle of its track, held at its right end and let go; at each step a line (each row's
   "Custom" or its value, the estimates) and a picture (<port dir>/basic_NN.tga). The real game's page of 27 November
   2026 to compare with. */
static const char *const k_bt_rows[4] = {"APP_SLIDER_GARAGE_BASICDOWNFORCE", "APP_SLIDER_GARAGE_BASICGEARING", "APP_SLIDER_GARAGE_BASICBALANCE",
                                         "APP_SLIDER_GARAGE_BASICRIDE"};
static int g_bt_shot;

static void bt_state(const char *what) {
    char line[512], est[3][48], txt[32], path[PATH_CAP];
    size_t n;
    int k;
    garage_text("APP_TEXTVALUE_GARAGETOPSPEED", est[0], sizeof(est[0]));
    garage_text("APP_TEXTVALUE_GARAGECORNERING", est[1], sizeof(est[1]));
    garage_text("APP_TEXTVALUE_GARAGEACCELERATION", est[2], sizeof(est[2]));
    n = (size_t)snprintf(line, sizeof(line), "basictest: %s:", what);
    for (k = 0; k < 4 && n < sizeof(line); k++) {
        int custom = garage_slider_text(k_bt_rows[k], txt, sizeof(txt));
        n += (size_t)snprintf(line + n, sizeof(line) - n, " %s %s", k_bt_rows[k] + 23, custom ? txt : "");
        if (!custom && n < sizeof(line)) n += (size_t)snprintf(line + n, sizeof(line) - n, "%.4f", (double)garage_slider_get(k_bt_rows[k]));
    }
    if (n < sizeof(line)) snprintf(line + n, sizeof(line) - n, " | %s | %s | %s", est[0], est[1], est[2]);
    log_line(line);
    snprintf(path, sizeof(path), "%s/basic_%02d.tga", plat_port_dir(), g_bt_shot++);
    glview_shot(path);
}

static const Gizmo *bt_gearing(int *x, int *y, int *right, int *w, int *h) {
    const Gizmo *g = shown_gizmo("APP_SLIDER_GARAGE_BASICGEARING");
    int l, t, r, b;
    if (!g) return 0;
    apps_slider_track(g, &l, &t, &r, &b);
    gizmo_box(g, w, h);
    *x = (l + r) / 2;
    *y = (t + b) / 2;
    *right = r + 6;
    return g;
}

static void bt_shown(void) {
    bt_state("the page shown");
}

static void bt_press(void) {
    int x, y, r, w, h;
    const Gizmo *g = bt_gearing(&x, &y, &r, &w, &h);
    if (!g) {
        log_line("basictest: no gearing slider");
        return;
    }
    apps_pointer(g, w, h, x, y, APPS_POINTER_PRESS, 0.0f, 0.0f);
    apps_pointer(g, w, h, r, y, APPS_POINTER_HELD, 0.1f, 0.0f);
    bt_state("the gearing pressed at its middle, held at its right end");
}

static void bt_release(void) {
    int x, y, r, w, h;
    const Gizmo *g = bt_gearing(&x, &y, &r, &w, &h);
    if (!g) return;
    apps_pointer(g, w, h, r, y, APPS_POINTER_RELEASE, 0.0f, 0.0f);
    bt_state("let go");
}

static void bt_after(void) {
    bt_state("a step after");
}

static const NavStep k_basictest[] = {
    {NT_LOG, "start", 0, 0, 0, 0},
    {NT_FN, "pick track", 0, 0, 0, gt_pick_track},
    {NT_CODE, "Check, then goto practice", 0, 0, 0, 0},
    {NT_PRESS, "APP_BUTTON_CIRCUITSELECT", 0, 0, 0, 0},
    {NT_LOG, "session", 0, 0, 0, 0},
    {NT_OPEN, "ADVANCED PAGE 7 GARAGE", 0, 0, 0, 0},
    {NT_FN, "the page shown", 0, 0, 0, bt_shown},
    {NT_FN, "press and drag", 0, 0, 0, bt_press},
    {NT_FN, "release", 0, 0, 0, bt_release},
    {NT_FN, "after", 0, 0, 0, bt_after},
    {NT_LOG, "done", 0, 0, 0, 0},
};

/* "upbuytest" (port tool, the upgrades' purchase; spec_physique_inventaire 3.4), with "upbuyveh=FILE.veh" (an owned car of
   the series' career), "upbuy=TYPE:LEVEL" and "upbuy2=TYPE:LEVEL" ('_' for a space in a type's name): that car's
   upgrades page (VEHICLE_PAGE_PARTS), the first level picked and its tests logged, a picture (<port dir>/upbuy_0.tga),
   Buy Upgrade pressed (a greyed button takes no press), the state logged, the career file read again from the disk, a
   picture (upbuy_1.tga); then the second level the same way (upbuy_2.tga, upbuy_3.tga); then, with "upbuy3=TYPE:LEVEL",
   a third with Install pressed (upbuy_4.tga, upbuy_5.tga). "CLASS_PACKAGES:N" picks the class package N (0 the first).
   It writes the career: run it on a copy of UserData. */
static void ub_log(const char *what) {
    char line[1600];
    size_t n = (size_t)snprintf(line, sizeof(line), "upbuytest: %s", what);
    apps_test_upgrade_line(line + n, sizeof(line) - n);
    log_line(line);
}

static void ub_shot(int k) {
    char path[PATH_CAP], line[PATH_CAP + 32];
    snprintf(path, sizeof(path), "%s/upbuy_%d.tga", plat_port_dir(), k);
    glview_shot(path);
    snprintf(line, sizeof(line), "upbuytest: picture %s", path);
    log_line(line);
}

static void ub_pick(int k) {
    char line[200];
    snprintf(line, sizeof(line), "upbuytest: level %d of \"%s\" picked: %s", g_upbuy_level[k], g_upbuy_type[k],
             apps_test_upgrade_pick(g_upbuy_type[k], g_upbuy_level[k]) ? "yes" : "not in the upgrade file");
    log_line(line);
    ub_log("before the press");
}

static void ub_after(void) {
    char line[2400];
    size_t n;
    ub_log("after the press");
    n = (size_t)snprintf(line, sizeof(line), "upbuytest: the career file read again: ");
    if (!apps_test_career_reread(line + n, sizeof(line) - n)) snprintf(line + n, sizeof(line) - n, "not read");
    log_line(line);
}

static void ub_car(void) {
    char line[160];
    snprintf(line, sizeof(line), "upbuytest: car %s %s", g_upbuy_veh, apps_test_vehicle(g_upbuy_veh) ? "picked" : "not found in the series");
    log_line(line);
}

static void ub_pick0(void) {
    ub_pick(0);
}

static void ub_pick1(void) {
    ub_pick(1);
}

static void ub_pick2(void) {
    ub_pick(2);
}

static void ub_shot4(void) {
    ub_shot(4);
}

static void ub_shot5(void) {
    ub_shot(5);
}

static void ub_shot0(void) {
    ub_shot(0);
}

static void ub_shot1(void) {
    ub_shot(1);
}

static void ub_shot2(void) {
    ub_shot(2);
}

static void ub_shot3(void) {
    ub_shot(3);
}

/* "mpcreatetest" and "mpjointest" (the multiplayer's pages, spec_multijoueur 3.4, 3.5; with "page" pictures in a
   window): CREATE, the circuit page (the track of "track="), its LOAD CIRCUIT to the rules page, the rules page's LOAD
   CIRCUIT (the track loaded, the server opened on it); JOIN (the LAN search on the loopback), the list's first server,
   LOAD GAME (the join), CLIENT TEAM SELECT and its LOAD CIRCUIT (the server's track loaded). A picture of each page:
   <port dir>/mppage_N.tga. */
static int g_mp_shot;
static void mp_shot(void) {
    char path[PATH_CAP], line[PATH_CAP + 64];
    snprintf(path, sizeof(path), "%s/mppage_%d.tga", plat_port_dir(), g_mp_shot++);
    glview_shot(path);
    snprintf(line, sizeof(line), "mppages: picture %s of page %s", path, nav_page() ? nav_page()->name : "?");
    log_line(line);
}

static void mp_track(void) {
    char line[160];
    snprintf(line, sizeof(line), "mppages: track %s %s", g_auto.track, apps_pick_track(g_auto.track) ? "picked" : "not found");
    log_line(line);
}

static void mp_first_server(void) {
    char line[160];
    snprintf(line, sizeof(line), "mppages: %d server(s) listed; the first one picked: %s", net_list_count(), apps_mp_pick(0) ? "yes" : "no");
    log_line(line);
}

/* "mprules" with "mpcreatetest": on the rules page, each of the server's options (the allowed aids and Forced Driving
   View, Multiplayer.ini's) stepped down once as a press on its left arrow does, its text before and after and the value
   Multiplayer.ini then holds logged; a second picture of the page. */
static void mp_rules(void) {
    static const char *const kind[12] = {
        "APP_SPINBOX_MULTIALLOWEDAID_THROTTLE", "APP_SPINBOX_MULTIALLOWEDAID_ANTILOCK", "APP_SPINBOX_MULTIALLOWEDAID_STABILITY",
        "APP_SPINBOX_MULTIALLOWEDAID_AUTOSHIFT", "APP_SPINBOX_MULTIALLOWEDAID_AUTOCLUTCH", "APP_SPINBOX_MULTIALLOWEDAID_INVULNERABLE",
        "APP_SPINBOX_MULTIALLOWEDAID_OPPOSITE", "APP_SPINBOX_MULTIALLOWEDAID_STEERING", "APP_SPINBOX_MULTIALLOWEDAID_BRAKING",
        "APP_SPINBOX_MULTIALLOWEDAID_SPINRECOVERY", "APP_SPINBOX_MULTIALLOWEDAID_AUTOPIT", "APP_SPINBOX_MULTIFORCEDRIVINGVIEW"};
    int k;
    if (!g_mp_rules) return;
    for (k = 0; k < 12; k++) {
        const SettingDef *def = settings_find(kind[k]);
        char before[64], after[64], line[300];
        if (!def) {
            snprintf(line, sizeof(line), "mprules: %s: no setting", kind[k]);
            log_line(line);
            continue;
        }
        settings_text(def, before, sizeof(before));
        settings_step(def, k == 11 ? 2 : -1);
        settings_text(def, after, sizeof(after));
        snprintf(line, sizeof(line), "mprules: %s (%s): \"%s\" -> \"%s\", Multiplayer.ini's value %g", kind[k], def->key, before, after,
                 (double)net_option(def->key, -1));
        log_line(line);
    }
    mp_shot();
}

static const NavStep k_mpcreatetest[] = {
    {NT_LOG, "start", 0, 0, 0, 0},
    {NT_CODE, "Check, then goto multiplayer create", 0, 0, 0, 0},
    {NT_FN, "the creation page", 0, 0, 0, mp_shot},
    {NT_OPEN, "SELECTCIRCUITPAGE", 0, 0, 0, 0},
    {NT_FN, "the track", 0, 0, 0, mp_track},
    {NT_PRESS, "APP_BUTTON_CIRCUITSELECT", 0, 0, 0, 0},
    {NT_FN, "the rules page", 0, 0, 0, mp_shot},
    {NT_FN, "the rules page's server options", 0, 0, 0, mp_rules},
    {NT_PRESS, "APP_BUTTON_MULTIPLAYER_SETTINGSOKBUTTON", 0, 0, 0, 0},
    {NT_LOG, "the track loads", 0, 0, 0, 0},
};

static const NavStep k_mpjointest[] = {
    {NT_LOG, "start", 0, 0, 0, 0},
    {NT_CODE, "Check, then goto multiplayer join", 0, 0, 0, 0},
    {NT_FN, "the server list", 0, 0, 0, mp_first_server},
    {NT_FN, "the server list", 0, 0, 0, mp_shot},
    {NT_PRESS, "APP_BUTTON_MULTIPLAYER_JOIN", 0, 0, 0, 0},
    {NT_LOG, "joining", 0, 0, 0, 0},
    {NT_FN, "CLIENT TEAM SELECT", 0, 0, 0, mp_shot},
    {NT_PRESS, "APP_BUTTON_TEAMDRIVER", 0, 0, 0, 0},
    {NT_LOG, "the track loads", 0, 0, 0, 0},
};

/* The rows the server list shows (k_mpselfjoin), the first one that answered picked as a press on it; how each is
   reached and another version's mark written here only (the list shows the name alone). */
static void mp_list_rows(void) {
    char line[256];
    int i, n = net_list_count(), picked = -1;
    snprintf(line, sizeof(line), "mpselfjoin: %d server(s) listed, this machine's network role %d", n, net_role());
    log_line(line);
    for (i = 0; i < n; i++) {
        NetServerInfo si;
        char a[64];
        if (!net_list_entry(i, &si, a, sizeof(a), 0)) continue;
        char way[64] = "", other[48] = "";
        if (!net_list_way(i, way, sizeof(way))) way[0] = 0;
        if (!net_list_other(i, other, sizeof(other))) other[0] = 0;
        snprintf(line, sizeof(line), "mpselfjoin: row %d \"%s\" at %s%s%s%s%s%s%s", i, si.name, a, way[0] ? " [" : "", way, way[0] ? "]" : "",
                 other[0] ? " [" : "", other, other[0] ? "]" : "");
        log_line(line);
        if (picked < 0 && !net_list_pending(i)) picked = i;
    }
    if (picked >= 0) apps_mp_pick(picked);
}

static const NavStep k_mpselfjoin[] = {
    {NT_LOG, "start", 0, 0, 0, 0},
    {NT_CODE, "Check, then goto multiplayer join", 0, 0, 0, 0},
    {NT_FN, "the server list", 0, 0, 0, mp_list_rows},
    {NT_FN, "the server list", 0, 0, 0, mp_list_rows},
    {NT_FN, "the server list", 0, 0, 0, mp_shot},
    {NT_PRESS, "APP_BUTTON_MULTIPLAYER_JOIN", 0, 0, 0, 0},
    {NT_LOG, "joining", 0, 0, 0, 0},
};

/* "mpownlist=T" (test): the host at the monitor opens the server list as its page (the JOIN tab itself opens the
   monitor while a session is loaded), the list refreshed (his own server not in it: "mpselfjoin: N server(s) listed"),
   LOAD GAME: back to the monitor, the server kept. */
static void mp_list_refresh(void) {
    net_list_refresh();
}

static const NavStep k_mpownlist[] = {
    {NT_LOG, "start", 0, 0, 0, 0},
    {NT_OPEN, "MPLOBBY", 0, 0, 0, 0},
    {NT_FN, "the list refreshed", 0, 0, 0, mp_list_refresh},
    {NT_FN, "the server list", 0, 0, 0, mp_list_rows},
    {NT_FN, "the server list", 0, 0, 0, mp_shot},
    {NT_PRESS, "APP_BUTTON_MULTIPLAYER_JOIN", 0, 0, 0, 0},
    {NT_LOG, "after LOAD GAME", 0, 0, 0, 0},
};

static const NavStep k_upbuytest[] = {
    {NT_LOG, "start", 0, 0, 0, 0},
    {NT_FN, "the car", 0, 0, 0, ub_car},
    {NT_OPEN, "VEHICLE_PAGE_PARTS", 0, 0, 0, 0},
    {NT_FN, "the first level", 0, 0, 0, ub_pick0},
    {NT_FN, "picture before", 0, 0, 0, ub_shot0},
    {NT_PRESS, "APP_BUTTON_CAREER_BUYUPGRADE", 0, 0, 0, 0},
    {NT_FN, "after", 0, 0, 0, ub_after},
    {NT_FN, "picture after", 0, 0, 0, ub_shot1},
    {NT_FN, "the second level", 0, 0, 0, ub_pick1},
    {NT_FN, "picture before", 0, 0, 0, ub_shot2},
    {NT_PRESS, "APP_BUTTON_CAREER_BUYUPGRADE", 0, 0, 0, 0},
    {NT_FN, "after", 0, 0, 0, ub_after},
    {NT_FN, "picture after", 0, 0, 0, ub_shot3},
    {NT_FN, "the third level", 0, 0, 0, ub_pick2},
    {NT_FN, "picture before", 0, 0, 0, ub_shot4},
    {NT_PRESS, "APP_BUTTON_CAREER_INSTALLUPGRADE", 0, 0, 0, 0},
    {NT_FN, "after", 0, 0, 0, ub_after},
    {NT_FN, "picture after", 0, 0, 0, ub_shot5},
    {NT_LOG, "done", 0, 0, 0, 0},
};

static void upbuy_line(char *out, size_t cap) {
    apps_test_upgrade_line(out, cap);
}

static void rptest_line(char *out, size_t cap) {
    char *names = 0;
    const char *p;
    int n = replay_list(apps_root(), &names), i;
    size_t used = (size_t)snprintf(out, cap, "| %d replays:", n);
    for (i = 0, p = names; i < n && p && used < cap; i++, p += strlen(p) + 1) {
        used += (size_t)snprintf(out + used, cap - used, " \"%s\"", p);
    }
    free(names);
    if (used < cap) snprintf(out + used, cap - used, " | box \"%s\" replay mode %d bare %d msg \"%s\"", textinput_text("TEXTINPUT_RENAMEREPLAY"),
                             race_replay_mode_on(), g_bare_page != 0, apps_message());
}

/* The test scripts: word of autotest.txt (g_navtest is its index + 1), steps, extra state for the log line. */
static const struct {
    const NavStep *steps;
    int count;
    void (*line)(char *out, size_t cap);
} k_scripts[] = {
    {k_navtest, (int)(sizeof(k_navtest) / sizeof(k_navtest[0])), profile_line},
    {k_ctltest, (int)(sizeof(k_ctltest) / sizeof(k_ctltest[0])), ctltest_line},
    {k_gartest, (int)(sizeof(k_gartest) / sizeof(k_gartest[0])), gartest_line},
    {k_rptest, (int)(sizeof(k_rptest) / sizeof(k_rptest[0])), rptest_line},
    {k_proftest, (int)(sizeof(k_proftest) / sizeof(k_proftest[0])), profile_line},
    {k_careertest, (int)(sizeof(k_careertest) / sizeof(k_careertest[0])), careertest_line},
    {k_champtest, (int)(sizeof(k_champtest) / sizeof(k_champtest[0])), champtest_line},
    {k_basictest, (int)(sizeof(k_basictest) / sizeof(k_basictest[0])), gartest_line},
    {k_upbuytest, (int)(sizeof(k_upbuytest) / sizeof(k_upbuytest[0])), upbuy_line},
    {k_mpcreatetest, (int)(sizeof(k_mpcreatetest) / sizeof(k_mpcreatetest[0])), 0},
    {k_mpjointest, (int)(sizeof(k_mpjointest) / sizeof(k_mpjointest[0])), 0},
    {k_mpselfjoin, (int)(sizeof(k_mpselfjoin) / sizeof(k_mpselfjoin[0])), 0},
    {k_mpownlist, (int)(sizeof(k_mpownlist) / sizeof(k_mpownlist[0])), 0},
};

/* The gizmo of that kind on the current page or its layer, 0 when absent or hidden. */
static const Gizmo *shown_gizmo(const char *kind) {
    Layer *layer = nav_layer();
    Page *page = nav_page();
    int i;
    for (i = 0; page && i < page->gizmo_count; i++) {
        if (str_eq(page->gizmos[i].kind, kind) && !skip_gizmo(&page->gizmos[i])) return &page->gizmos[i];
    }
    for (i = 0; layer && i < layer->gizmo_count; i++) {
        if (str_eq(layer->gizmos[i].kind, kind) && !skip_gizmo(&layer->gizmos[i])) return &layer->gizmos[i];
    }
    return 0;
}

/* "mpreturns=N,G" (g_mpreturns): each frame, in the session the leave armed G s after the arrival; in the menus the
   JOIN tab, the server's row, LOAD GAME, a failed join tried again. */
static void mpreturns_frame(Nav *nav) {
    char line[200];
    uint64_t now = thread_now_us();
    if (race_active()) {
        g_mpret_st = 0;
        /* in the session (back; the server's clock taken): he leaves G s later */
        if (!g_mpreturn_in && g_mpleavetrack < 0 && g_mpreturn_n < g_mpreturns && net_role() == NET_ROLE_CLIENT && net_own_slot() >= 0 &&
            race_clock() > 2.0) {
            g_mpreturn_in = 1;
            g_mpleavetrack = (float)race_clock() + g_mpleave_gap;
            snprintf(line, sizeof(line), "mpreturns: in the session (return %d of %d) at %.1f s, leaves at %.1f s", g_mpreturn_n, g_mpreturns,
                     race_clock(), (double)g_mpleavetrack);
            log_line(line);
        }
        return;
    }
    g_mpreturn_in = 0;
    if (g_mpret_st == 3 && nav_page() && str_eq(nav_page()->name, "JOIN FAILURE PAGE")) {
        snprintf(line, sizeof(line), "mpreturns: the join of return %d failed: tried again from the list", g_mpreturn_n);
        log_line(line);
        run_code(nav, "Reset Main Nav Menu");
        nav_open(PAGE_MAIN);
        g_mpret_st = 1;
    }
    if (g_mpret_st == 1) {
        run_code(nav, "Check, then goto multiplayer join");
        g_mpret_st = 2;
        g_mpret_t0 = now;
        g_mpret_seen = 0;
    } else if (g_mpret_st == 2) {
        int i;
        for (i = 0; i < net_list_count(); i++) {
            NetServerInfo si;
            char a[64];
            if (!net_list_entry(i, &si, a, sizeof(a), 0) || strcmp(si.build, "another version") == 0 || net_list_pending(i)) continue;
            if (!g_mpret_seen) g_mpret_seen = now;
            if (now - g_mpret_seen < 1000000u) break;
            snprintf(line, sizeof(line), "mpreturns: the list shows \"%s\" at %s (%.1f s after it opened): LOAD GAME", si.name, a,
                     (double)(now - g_mpret_t0) * 1e-6);
            log_line(line);
            apps_mp_pick(i);
            apps_button("APP_BUTTON_MULTIPLAYER_JOIN");
            g_mpret_st = 3;
            break;
        }
        if (g_mpret_st == 2 && now - g_mpret_t0 > 90000000u) {
            log_line("mpreturns: the list showed no server in 90 s");
            g_mpret_st = 0;
        }
    }
}

/* "mpleavetrack=T": the session left at its clock T ("Check, then goto Main", then the button's "Reset Main Nav Menu",
   as LEAVE TRACK's Do_Page MAIN MENU); 1 when it was left. */
static int mpleavetrack_frame(Nav *nav) {
    char line[128];
    if (g_mpreturns) mpreturns_frame(nav);
    if (g_mpleavetrack < 0 || !race_active() || race_clock() < g_mpleavetrack) return 0;
    snprintf(line, sizeof(line), "mpleavetrack: the session left at %.1f s, network role %d", (double)race_clock(), net_role());
    log_line(line);
    g_mpleavetrack = -1.0f;
    run_code(nav, "Check, then goto Main");
    run_code(nav, "Reset Main Nav Menu");
    if (g_mpreturns) {
        g_mpreturn_n++;
        g_mpret_st = 1;
        g_mpthenlist_on = 1;
    } else if (g_mpthenlist && !g_mpu.on)
        g_navtest = 12;
    snprintf(line, sizeof(line), "mpleavetrack: in the menus (page %s), network role %d", nav_page() ? nav_page()->name : "?", net_role());
    log_line(line);
    return 1;
}

/* ~MP Box Keys (port.h): the multiplayer's boxes the game's menus give no key (JOIN FAILURE PAGE, NO_PLAYER_CARS_PAGE,
   MULTI CLIENT PASSWORD ENTRY: no EnterTarget, no EscTarget; the game closes them with the mouse only): Enter or the
   pad's Cross presses the message's button (the failure's Back, the bouncer), Escape or Circle goes back to the server
   list (MPLOBBY; the password's page has no other way back). The password's Enter stays its box's ("Initiate
   multiplayer Join"). 1 when the key acted. */
static int mp_box_key(Nav *nav, int esc) {
    static const char *const boxes[3] = {"JOIN FAILURE PAGE", "NO_PLAYER_CARS_PAGE", "MULTI CLIENT PASSWORD ENTRY"};
    static const char *const accept[2] = {"GENERIC_BUTTON_NORMAL", "GENERIC_BOUNCER"};
    const Page *page = nav_page();
    char line[160];
    int b, k;
    if (!port_on(PORT_MP_BOX_KEYS) || !page) return 0;
    for (b = 0; b < 3 && !str_eq(page->name, boxes[b]); b++) {
    }
    if (b == 3 || (esc ? page->esc_target[0] : page->enter_target[0])) return 0;
    if (esc) {
        snprintf(line, sizeof(line), "mp: %s closed by %s: the server list", page->name, "Escape / Circle");
        log_line(line);
        return nav_open("MPLOBBY");
    }
    if (b == 2) return 0;
    for (k = 0; k < 2; k++) {
        const Gizmo *g = shown_gizmo(accept[k]);
        if (!g) continue;
        snprintf(line, sizeof(line), "mp: %s closed by %s: its button", page->name, "Enter / Cross");
        log_line(line);
        press_gizmo(nav, g, 0);
        return 1;
    }
    return 0;
}

/* JOIN FAILURE PAGE opened (LOAD GAME's join refused, timed out or lost): its reason and whether its button shows. */
static void join_failure_log(void) {
    char why[128], line[240];
    const Gizmo *g = shown_gizmo("GENERIC_BUTTON_NORMAL");
    net_join_state(why, sizeof(why));
    snprintf(line, sizeof(line), "mp: JOIN FAILURE PAGE: \"%s\"; its button %s", why, g ? "shown" : "hidden");
    log_line(line);
}

/* "mpusedtest" (g_mpu): the client's steps, each on the page it needs, timed from the page's opening. The main menu: the
   JOIN tab (at the start; with "mpthenlist" again once the session is left). The JOIN tab: the list's first row of this
   version that answered clicked 1 s after it shows (its cars in use asked), the page's picture 2 s later, then LOAD GAME.
   CLIENT TEAM SELECT, at each visit: its picture as it opens; at the first, with "mpusedveh=", a click on that car (the
   tree's team then its line), a picture, the car taken as the profile's and LOAD CIRCUIT pressed, a picture; then
   "mpusedfree=" clicked (at a later visit only when the car chosen is in use), a picture, at the first "mpusedhold="
   waited (a picture at its end), LOAD CIRCUIT. Pictures: <port dir>/mpused_N.tga, each logged with the cars in use known. */
static int g_mpu_clicked; /* (a click of mpused_frame this frame) */

static void mpu_shot(const char *what) {
    static int n;
    char path[PATH_CAP], used[400], line[PATH_CAP + 640];
    snprintf(path, sizeof(path), "%s/mpused_%d.tga", plat_port_dir(), n++);
    glview_shot(path);
    net_used_line(used, sizeof(used));
    snprintf(line, sizeof(line), "mpusedtest: picture %s (%s) of page %s; the cars in use: %s; the message \"%s\"", path, what,
             nav_page() ? nav_page()->name : "?", used, apps_message());
    log_line(line);
}

static void mpu_press(Nav *nav, const char *kind) {
    const Gizmo *g = shown_gizmo(kind);
    char line[160];
    snprintf(line, sizeof(line), "mpusedtest: %s %s", kind, g ? "pressed" : "hidden or absent");
    log_line(line);
    if (g) press_gizmo(nav, g, 0);
    g_mpu_clicked = 1;
}

static void mpu_click(const char *veh) {
    char line[400];
    int r = apps_test_vehicle_click(veh);
    g_mpu_clicked = 1;
    snprintf(line, sizeof(line), "mpusedtest: %s clicked: %s; the message \"%s\"", veh, r ? "chosen" : "not chosen", apps_message());
    log_line(line);
}

static void mpused_team(Nav *nav, double t) {
    int first = g_mpu.visits == 1, tried = first && g_mpu.veh[0];
    double b = tried ? 6.5 : 1.5, end = first && g_mpu.hold > b + 3.5 ? g_mpu.hold : b + 3.5;
    char line[200];
    switch (g_mpu.step) {
    case 0:
        if (t < 1.5) break;
        mpu_shot(first ? "CLIENT TEAM SELECT as it opens" : "CLIENT TEAM SELECT again");
        g_mpu.step = tried ? 1 : 5;
        break;
    case 1:
        if (t < 2.5) break;
        mpu_click(g_mpu.veh);
        g_mpu.step = 2;
        break;
    case 2:
        if (t < 4.0) break;
        mpu_shot("the car in use clicked");
        g_mpu.step = 3;
        break;
    case 3:
        if (t < 5.0) break;
        snprintf(line, sizeof(line), "mpusedtest: %s taken as the profile's car: %s", g_mpu.veh, apps_test_vehicle(g_mpu.veh) ? "yes" : "no");
        log_line(line);
        mpu_press(nav, "APP_BUTTON_TEAMDRIVER");
        g_mpu.step = 4;
        break;
    case 4:
        if (t < 6.5) break;
        mpu_shot("LOAD CIRCUIT pressed with the car in use");
        g_mpu.step = 5;
        break;
    case 5:
        if (t < b + 1.0) break;
        if (g_mpu.free[0] && (first || apps_mp_used_chosen())) mpu_click(g_mpu.free);
        g_mpu.step = 6;
        break;
    case 6:
        if (t < b + 2.5) break;
        mpu_shot("before LOAD CIRCUIT");
        g_mpu.step = 7;
        break;
    case 7:
        if (t < end) break;
        if (first && g_mpu.hold > 0) mpu_shot("after the wait");
        mpu_press(nav, "APP_BUTTON_TEAMDRIVER");
        g_mpu.step = 8;
        break;
    case 8:
        if (t < end + 2.0) break;
        mpu_shot("LOAD CIRCUIT refused");
        g_mpu.step = 9;
        break;
    default:
        break;
    }
}

static int mpused_frame(Nav *nav) {
    static const Page *last;
    static uint64_t t0, seen;
    static int row = -1, picked;
    const Page *page = nav_page();
    double t;
    char line[200];
    g_mpu_clicked = 0;
    if (!g_mpu.on || !page) return 0;
    if (page != last || !t0) last = page, t0 = thread_now_us(), seen = 0, picked = 0;
    t = (double)(thread_now_us() - t0) * 1e-6;
    if (str_eq(page->name, "CLIENT TEAM SELECT")) {
        if (!g_mpu.in_team) {
            g_mpu.in_team = 1;
            g_mpu.visits++;
            g_mpu.step = 0;
        }
        mpused_team(nav, t);
        return g_mpu_clicked;
    }
    g_mpu.in_team = 0;
    if (net_role() != NET_ROLE_NONE || apps_mp_join_pending(0) || g_rejoin.on || race_active()) {
        t0 = 0;
        return g_mpu_clicked;
    }
    if (str_eq(page->name, PAGE_MAIN)) {
        if (t >= 2.0 && (!g_mpu.started || (g_mpthenlist && g_mpu.joined))) {
            g_mpu.started = 1;
            g_mpu.joined = 0;
            log_line("mpusedtest: the JOIN tab");
            run_code(nav, "Check, then goto multiplayer join");
        } else if (g_mpu.started && g_mpu.joined && !g_mpthenlist && !g_mpu.menu_shot && t >= 3.0) {
            g_mpu.menu_shot = 1;
            mpu_shot("the main menu after the session");
        } else if (g_mpu.menu_shot && t >= 6.0) {
            log_line("mpusedtest: done, the run ends");
            net_shutdown();
            plat_exit();
        }
        return g_mpu_clicked;
    }
    if (!str_eq(page->name, "MPLOBBY") || g_mpu.joined) return g_mpu_clicked;
    if (!seen) {
        int i;
        for (i = 0; i < net_list_count(); i++) {
            NetServerInfo si;
            char a[64];
            if (!net_list_entry(i, &si, a, sizeof(a), 0) || net_list_pending(i) || strcmp(si.build, "another version") == 0) continue;
            row = i;
            seen = thread_now_us();
            break;
        }
        return g_mpu_clicked;
    }
    t = (double)(thread_now_us() - seen) * 1e-6;
    if (!picked && t >= 1.0) {
        picked = 1;
        snprintf(line, sizeof(line), "mpusedtest: the list's row %d clicked: %s", row, apps_mp_pick(row) ? "yes" : "no");
        log_line(line);
        g_mpu_clicked = 1;
    } else if (picked == 1 && t >= 3.0) {
        picked = 2;
        mpu_shot("the server list, the row clicked");
    } else if (picked == 2 && t >= 4.0) {
        picked = 3;
        g_mpu.joined = 1;
        mpu_press(nav, "APP_BUTTON_MULTIPLAYER_JOIN");
    }
    return g_mpu_clicked;
}

/* Called once per frame in the menus: the keys of the step due now, and the cursor moved for a tap or a press. */
static unsigned navtest_frame(Nav *nav, int *cursor_x, int *cursor_y, int *tap) {
    static int frame, step;
    char line[768];
    unsigned keys = 0;
    const NavStep *steps;
    int n;
    if (!g_navtest) return 0;
    {
        /* (a script set later in the run, "mpownlist" then "mpthenlist": its steps from the first) */
        static int which;
        if (which != g_navtest) which = g_navtest, frame = step = 0;
    }
    steps = k_scripts[g_navtest - 1].steps;
    n = k_scripts[g_navtest - 1].count;
    if (step > n) return 0;
    ++frame;
    if (frame % 90 == 45 && step > 0) {
        /* Half way between two steps: the state the step left. */
        const Page *page = nav_page();
        Layer *ul = 0;
        const Page *under = nav_under(&ul);
        snprintf(line, sizeof(line), "navtest %d (%s): page \"%s\" depth %d modal %d under \"%s\" mode %d box \"%s\" keyboard %d", step,
                 steps[step - 1].arg, page ? page->name : "", nav_depth(), page ? page->modal : 0, under ? under->name : "",
                 nav_game_mode(), textinput_text("TEXTINPUT_NEWPROFILENAME"), textinput_active());
        if (k_scripts[g_navtest - 1].line) {
            size_t used = strlen(line);
            k_scripts[g_navtest - 1].line(line + used, sizeof(line) - used);
        }
        log_line(line);
        if (step == n) step++;
    }
    if (frame % 90 || step >= n) return 0;
    switch (steps[step].type) {
    case NT_KEY:
        keys = steps[step].key;
        break;
    case NT_CODE:
        run_code(nav, steps[step].arg);
        break;
    case NT_OPEN:
        nav_open(steps[step].arg);
        break;
    case NT_TAP:
        *cursor_x = steps[step].x;
        *cursor_y = steps[step].y;
        *tap = 1;
        break;
    case NT_NAME: {
        char name[48], *c;
        str_copy(name, sizeof(name), g_navtest == 5 ? g_proftest_name : profile_current());
        if (g_navtest != 5) {
            for (c = name; *c; c++) *c = (char)toupper((unsigned char)*c);
        }
        textinput_set("TEXTINPUT_NEWPROFILENAME", name);
        break;
    }
    case NT_FN:
        steps[step].fn();
        break;
    case NT_ADJUST: {
        const Gizmo *g = shown_gizmo(steps[step].arg);
        if (g) apps_adjust(g, steps[step].x);
        else {
            snprintf(line, sizeof(line), "navtest: %s hidden or absent", steps[step].arg);
            log_line(line);
        }
        break;
    }
    case NT_PRESS: {
        const Gizmo *g = shown_gizmo(steps[step].arg);
        if (g) {
            int w, h;
            gizmo_box(g, &w, &h);
            *cursor_x = g->x + w / 2;
            *cursor_y = g->y + h / 2;
            *tap = 1;
        } else {
            snprintf(line, sizeof(line), "navtest: %s hidden or absent", steps[step].arg);
            log_line(line);
        }
        break;
    }
    default:
        break;
    }
    step++;
    return keys;
}

/* "sessiontest" (autotest.txt, with track=...): the monitor's session buttons of a Grand Prix weekend and the menu of
   Escape, one step every 150 frames once the track is loaded, a line "sessiontest N (...)" after each (spec_menus_seance_
   options 10.7: Add AI, Boot, the lap list, Finish Session, Next Session to the qualifying, its simulation and the
   race grid, Escape before the green (the race again), after it (retired), Finish Session in the race, LEAVE TRACK and
   the results files). */
enum { SES_T_LOG, SES_T_PRESS, SES_T_ROW, SES_T_KEY, SES_T_GREEN };
static const struct {
    int type;
    const char *arg;
    unsigned key;
} k_sestest[] = {
    {SES_T_LOG, "practice 1", 0},
    {SES_T_ROW, "row 2", 1},
    {SES_T_PRESS, "APP_BUTTON_MULTIPLAYER_KICK", 0},
    {SES_T_LOG, "after Boot", 0},
    {SES_T_PRESS, "APP_BUTTON_MULTIPLAYER_ADDAI", 0},
    {SES_T_LOG, "after Add AI", 0},
    {SES_T_ROW, "row 1", 0},
    {SES_T_ROW, "row 1 again: lap list", 0},
    {SES_T_LOG, "lap list", 0},
    {SES_T_ROW, "back to the standings", 0},
    {SES_T_PRESS, "APP_BUTTON_FINISHSESSION", 0},
    {SES_T_LOG, "after Finish Session", 0},
    {SES_T_PRESS, "APP_BUTTON_NEXTSESSION", 0},
    {SES_T_LOG, "qualifying", 0},
    {SES_T_PRESS, "APP_BUTTON_NEXTSESSION", 0},
    {SES_T_LOG, "warm-up, grid from the qualifying", 0},
    {SES_T_PRESS, "APP_BUTTON_NEXTSESSION", 0},
    {SES_T_LOG, "race", 0},
    {SES_T_PRESS, "APP_BUTTON_TOREALTIME", 0},
    {SES_T_KEY, "Start in the car", PLAT_BTN_START},
    {SES_T_LOG, "menu of Escape", 0},
    {SES_T_KEY, "Cross: Exit To Monitor before the green", PLAT_BTN_CROSS},
    {SES_T_LOG, "race again", 0},
    {SES_T_PRESS, "APP_BUTTON_TOREALTIME", 0},
    {SES_T_GREEN, "green + 10 s", 0},
    {SES_T_KEY, "Start in the car", PLAT_BTN_START},
    {SES_T_LOG, "menu of Escape after the green", 0},
    {SES_T_KEY, "Cross: Exit To Monitor (retired)", PLAT_BTN_CROSS},
    {SES_T_LOG, "retired", 0},
    {SES_T_PRESS, "APP_BUTTON_FINISHSESSION", 0},
    {SES_T_LOG, "race simulated", 0},
    {SES_T_PRESS, "APP_BUTTON_BACKTOMAIN", 0},
    {SES_T_LOG, "track left", 0},
};

static const char *sestest_state(const char *kind) {
    Layer *layer = nav_layer();
    Page *page = nav_page();
    int i;
    for (i = 0; page && i < page->gizmo_count; i++) {
        if (str_eq(page->gizmos[i].kind, kind)) return nav_widget_state(&page->gizmos[i]) == WIDGET_HIDDEN ? "hidden" : "shown";
    }
    for (i = 0; layer && i < layer->gizmo_count; i++) {
        if (str_eq(layer->gizmos[i].kind, kind)) return nav_widget_state(&layer->gizmos[i]) == WIDGET_HIDDEN ? "hidden" : "shown";
    }
    return "absent";
}

static void sestest_log(int step, const char *what) {
    static const char *const buttons[7] = {"APP_BUTTON_TOREALTIME", "APP_BUTTON_FINISHSESSION", "APP_BUTTON_NEXTSESSION",
                                          "APP_BUTTON_MULTIPLAYER_KICK", "APP_BUTTON_MULTIPLAYER_ADDAI",
                                          "APP_BUTTON_MULTIPLAYER_RESTART_RACE", "APP_BUTTON_MULTIPLAYER_RESTART_EVENT"};
    char line[512], clock[48] = "";
    const char *labels[4];
    const Page *page = nav_page();
    int k, sel = 0, n, rows;
    if (race_active()) race_session_clock(clock, sizeof(clock));
    n = snprintf(line, sizeof(line), "sessiontest %d (%s): page \"%s\" session \"%s\" time \"%s\" driving %d green %d ai %d", step, what,
                 page ? page->name : "", race_active() ? race_session_name() : "", clock, race_driving(), race_green(), ai_count());
    for (k = 0; k < 7 && n < (int)sizeof(line); k++) n += snprintf(line + n, sizeof(line) - n, " %s=%s", buttons[k] + 11, sestest_state(buttons[k]));
    log_line(line);
    k = race_exit_menu(labels, 4, &sel);
    if (k > 0) {
        int i;
        n = snprintf(line, sizeof(line), "sessiontest menu:");
        for (i = 0; i < k && n < (int)sizeof(line); i++) n += snprintf(line + n, sizeof(line) - n, " %s\"%s\"", i == sel ? "*" : "", labels[i]);
        log_line(line);
    }
    for (rows = 0; rows < race_field_n(); rows++) {
        char row[200];
        if (!apps_grid_line(rows, row, sizeof(row))) break;
        snprintf(line, sizeof(line), "sessiontest grid %s", row);
        log_line(line);
    }
    snprintf(line, sizeof(line), "sessiontest results \"%s\" restart \"%s\"", race_results_file(), race_restart_note());
    log_line(line);
    {
        /* The garages (spec_nombre_adversaires 3.3): kept from session to session, Add AI searches, Boot frees. */
        char gar[200 + 48 * ai_count()];
        if (ai_garage_line(gar, sizeof(gar))) log_line(gar);
    }
}

/* Once per frame: the step due now (a press moves the cursor and taps; a key is given to the frame). */
static unsigned sessiontest_frame(int *cursor_x, int *cursor_y, int *tap) {
    static int frame, step, green_wait;
    int n = (int)(sizeof(k_sestest) / sizeof(k_sestest[0]));
    unsigned keys = 0;
    if (!g_sessiontest || step >= n || g_auto.stage < 2) return 0;
    if (++frame % 150) return 0;
    switch (k_sestest[step].type) {
    case SES_T_LOG:
        sestest_log(step, k_sestest[step].arg);
        break;
    case SES_T_PRESS: {
        const Gizmo *g = shown_gizmo(k_sestest[step].arg);
        if (g && !race_driving()) {
            int w, h;
            gizmo_box(g, &w, &h);
            *cursor_x = g->x + w / 2;
            *cursor_y = g->y + h / 2;
            *tap = 1;
        } else {
            char line[160];
            snprintf(line, sizeof(line), "sessiontest %d: %s hidden or absent", step, k_sestest[step].arg);
            log_line(line);
        }
        break;
    }
    case SES_T_ROW:
        if (!race_driving()) apps_grid_press((int)k_sestest[step].key);
        break;
    case SES_T_KEY:
        keys = k_sestest[step].key;
        break;
    case SES_T_GREEN:
        /* Held until the green, then 10 s more; given up when the car is not driven any more. */
        if (!race_driving()) {
            sestest_log(step, "not driving while waiting for the green");
            break;
        }
        if (!race_green()) return 0;
        if (++green_wait < 4) return 0;
        if (g_st_laps > 0) {
            /* The AI's own laps first (to set against the simulated ones). */
            RaceStanding st[race_field_n()];
            if (race_standings(st, race_field_n()) < 1 || st[0].laps < g_st_laps) return 0;
        }
        break;
    default:
        break;
    }
    step++;
    if (step >= n) log_line("sessiontest done");
    return keys;
}

int main(void) {
    Menu menu;
    MasLibrary library;
    char root[PATH_CAP] = "";
    char osc_path[PATH_CAP];
    uint8_t *osc_data = 0;
    size_t osc_size = 0;
    int branch = 0;
    int cursor_x = 120;
    int cursor_y = 240;
    unsigned prev_buttons = 0;
    /* After a wait of the controls page: the pad's buttons and sticks it saw stay out of the menus until let go (the
       port's pad navigation never acts on what the game's capture takes). */
    unsigned capture_hold = 0;
    int capture_sticks = 0;
    int prev_touch = 0;
    unsigned prev_ptr = 0; /* the game mouse's buttons at the frame before (~Touch Gestures off) */
    int repeat = 0;
    int scroll_accum = 0;
    unsigned gear_keys = 0; /* the keys over the gear list this frame (gear_list_keys) */
    int pad_points = 0, pad_led = 0, ticks, tick;
    const Gizmo *drag = 0;
    int drag_w = 0, drag_h = 0;
    char status[96] = "";
    char spin_logged[96] = "";
    int i;
    int running = 1;
    int session_was = 0;
    Nav nav;

    memset(&library, 0, sizeof(library));
    memset(&menu, 0, sizeof(menu));
    g_menu = &menu;
    nav.branch = &branch;
    nav.running = &running;
    nav.status = status;
    nav.cap = sizeof(status);
    g_seq.status = status;
    g_seq.status_cap = sizeof(status);

    /* The system's settings first (plat.h: on the Vita the large-block space, the heap's trimming off, the clocks, the
       pad and the touch screen). */
    plat_start();
    log_line("rfvita start");
    /* The project's mention (game/project.h; NOTICE, section 7(b) and (c)), and a modified version's own name first. */
    {
        char mention[384];
        snprintf(mention, sizeof(mention), "%s%s%s, %s (%s)", PROJECT_MODIFIED, PROJECT_MODIFIED[0] ? ", modified from " : "",
                 PROJECT_MENTION, PROJECT_URL, PROJECT_LICENCE);
        log_line(mention);
    }
    /* Step 5: the dedicated server (dedicated.h), started first as rFactor Dedicated.exe reads its words at its start:
       dedicated.exe is a server from its first line (spec_multijoueur 7.4), on its own profile; rfpc.exe given +dedicated
       says that the dedicated server is dedicated.exe, and ends. */
    {
        static const DedHost k_ded_host = {log_line, leave_session, ded_test_step, net_profile_dir};
        if (ded_start(&k_ded_host) < 0) plat_exit();
    }
    mem_set_log(mem_note);
    mem_reserve(MEM_RESERVE);
    /* The game folder, then its display keys (Config.ini, read once as the game reads them when it opens the video):
       the renderer may take them when it opens (display.h). */
    for (i = 0; plat_game_root(i) && !root[0]; i++) {
        char test[PATH_CAP];
        snprintf(test, sizeof(test), "%s/UIData", plat_game_root(i));
        if (find_ci(test, "UI.OSC", osc_path, sizeof(osc_path))) {
            str_copy(root, sizeof(root), plat_game_root(i));
        }
    }
    /* The mod archives of the game's Mods folder (port choice ~Mod Archives, modfs.h), mounted before any file of the
       game is read: read at the start, the machine's value or rfpc.ini's line (no profile is loaded yet). Before them,
       ~Mods Folder Only: the mods installed loose outside Mods left out (the game's own content stays). */
    if (root[0]) modfs_only_mods(root, port_on(PORT_MODS_FOLDER_ONLY), log_line);
    /* The folders of Mods read as mods offline only (~Mod Folders, modfs.h modfs_set_folders): the dedicated server
       reads the archives alone, the player's game takes them away in the multiplayer (mods_online). */
    modfs_set_folders(!port_on(PORT_MOD_FOLDERS) ? -1 : ded_on() ? 0 : 1);
    /* The showrooms' folder, Mods/Showrooms (modfs.h modfs_showroom), made where the port writes in the game's folder:
       an Open-rFactor copy, the Vita's folder (plat_own_root is the game's folder itself); never in the player's own
       installation. */
    if (root[0] && strcmp(plat_own_root(root), root) == 0) {
        char dir[PATH_CAP], line[PATH_CAP + 120];
        PlatStat st;
        snprintf(dir, sizeof(dir), "%s/Mods/Showrooms", root);
        if (plat_stat(dir, &st) != 0) {
            int ok;
            snprintf(dir, sizeof(dir), "%s/Mods", root);
            plat_mkdir(dir);
            snprintf(dir, sizeof(dir), "%s/Mods/Showrooms", root);
            ok = plat_mkdir(dir) == 0;
            snprintf(line, sizeof(line), "mods: %s %s (the showrooms' folder: a pack there is a showroom, ~Showroom picks it)", dir,
                     ok ? "made" : "could not be made");
            log_line(line);
        }
    }
    /* The servers' copies no longer needed deleted before the archives are mounted (the game's, never the dedicated
       server's: it downloads none). */
    if (root[0] && !ded_on()) srvcopy_menus(root);
    if (root[0]) modfs_mount(root, (int)port_value(PORT_MOD_ARCHIVES), plat_mods_disabled(), log_line);
    modfs_set_menus(port_on(PORT_MOD_MENUS));
    if (root[0] && modfs_count() > 0) {
        /* The archive of the profile's series read first (modfs.h modfs_select), before the menus, the shaders and the
           catalogue read their files; the game's open_mod chooses again at each series. */
        char rfm[PATH_CAP];
        apps_start_series(root, rfm, sizeof(rfm));
        modfs_select(rfm, log_line, 0);
    }
    display_load(root[0] ? root : 0, log_line);
    /* The game's trace (trace.h): its words read once the game folder and its Config.ini are known, as WinMain reads
       them after Config.ini. */
    trace_init(root[0] ? root : plat_game_root(0), plat_command_line());
    if (trace_level() > 0) log_pair("trace: level %d, <LogDir>trace.txt (tracedyn.txt from 3; %d)", trace_level(), trace_level() >= 3);
    TRACE(2, "Entered main()");
    glview_set_log(log_line);
    TRACE(2, "Entered glview_init()");
    if (!glview_init()) {
        log_line("vitaGL init failed");
        TRACE(1, "the display could not be opened");
        plat_exit();
        return 0;
    }
    /* The game's frame counter and its gauge of texture memory: the memory the GPU gives at the start (vidstats.h). */
    vidstats_init();
    log_line(glview_target_report());
    glview_mem_log("start");

    /* The language dictionary before the interface reads its OSC (sub_4636A0 before sub_4EF050; spec_langue 1.2). */
    TRACE(2, "Entered lang_load()");
    if (root[0]) lang_load(root, log_line);
    TRACE(2, "Entered menu_load()");
    if (!root[0] || !read_file(osc_path, &osc_data, &osc_size) || !menu_load(&menu, (char *)osc_data)) {
        log_line("UI.OSC not found");
        TRACE(1, "UIData/UI.OSC not found");
        char where[128];
        snprintf(where, sizeof(where), "Copy UIData to %s/UIData", plat_game_root(0));
        show_message("rFactor's UIData not found", where);
        glview_shutdown();
        plat_exit();
        return 0;
    }
    free(osc_data);
    log_pair("layers %d attrs %d", menu.layer_count, menu.attribute_count);
    log_pair("fonts %d", menu.font_count, 0);
    /* (the dedicated program draws no menu: their archives of pictures and fonts are not read) */
    for (i = 0; !ded_on() && i < menu.source_count; i++) {
        char dir[PATH_CAP];
        char path[PATH_CAP];
        uint8_t *data = 0;
        size_t size = 0;
        snprintf(dir, sizeof(dir), "%s/UIData", root);
        if (!find_ci(dir, menu.source_mas[i], path, sizeof(path)) || !read_file(path, &data, &size) || !mas_load(&library, data, size)) {
            log_line(menu.source_mas[i]);
            free(data);
        }
    }
    log_pair("archives %d files %d", library.archives, library.count);
    movie_set_library(&library);
    ui_init(&menu, &library);
    menu_view();
    if (!ded_on()) {
        /* The cursor's four shapes of OptionsDir (UIData), hidden until the menus show (spec_pc_video 9.2, 9.3). */
        char ui_dir[PATH_CAP];
        snprintf(ui_dir, sizeof(ui_dir), "%s/UIData", root);
        display_cursor_files(ui_dir);
        display_cursor_show(0);
    }
    nav_set_log(log_line);
    nav_init(&menu, menu.start_page);
    {
        char ui_dir[PATH_CAP];
        snprintf(ui_dir, sizeof(ui_dir), "%s/UIData", root);
        autotest_seed();
        apps_set_log(log_line);
        TRACE(2, "Entered apps_init()");
        log_pair("vehicles %d", apps_init(root, ui_dir, &menu), 0);
        modfs_flush(log_line);
        net_set_log(log_line);
        /* The rules page's server options are Multiplayer.ini's (spec_multijoueur 2). */
        settings_on_mp_file(net_option, net_option_set);
        autotest_read();
        /* The first reading of the menus' file: the game's pictures of the start, faded from black (intro.h). The
           dedicated program reads no menus' file (its Options::Setup returns at once) and plays no video: none. */
        if (ded_on()) {
            movie_init(root, log_line);
            movie_none();
        } else {
            intro_start(root, log_line);
        }
        /* The cars' large textures at the port's cap, kept on the card (port; PORTING "Car texture cache"): ~Texture Max
           Size="1024" unless rfvita_options.ini says otherwise (0: the game's sizes), ~Texture Cache="0" caps them
           without the cache. What is new or changed is converted here, before the menu. */
        {
            /* The port's choices as this run reads them (port.h: the machine's column, rfvita_options.ini, test
               words). The table's line passed 1 024 characters: the line holds them all. */
            char line[4096];
            port_report(line, sizeof(line));
            log_line(line);
            /* The display keys, the zone and the menus' space (display.h). */
            display_plr_keys();
            display_report(line, sizeof(line));
            log_line(line);
            if (g_uizone) display_test(log_line);
        }
        texcache_setup(root, (int)port_value(PORT_TEXTURE_MAX_SIZE), port_value(PORT_TEXTURE_CACHE) > 0.5f);
        texcache_startup(texcache_frame, 0, log_line, g_tc_stop, g_tc_kill, texcache_kill);
        if (g_tc_verify) texcache_verify(g_tc_verify, texcache_frame, 0, log_line);
        if (g_auto.rfm[0]) {
            if (apps_test_series(g_auto.rfm)) log_line(apps_status());
            else log_line("autotest: rfm not found");
        }
        /* Test word "cchsave": the series' career written again at once (its round trip through the port). */
        if (g_auto.on && g_auto.cchsave) apps_test_career_save();
        /* Test word "gaintest": the career's gains computed on spec_carriere 2.12's examples. */
        if (g_auto.on && g_auto.gaintest) apps_test_gains(log_line);
        /* Test word "movies=": full-screen videos of the test's series (movie.h). */
        movie_test_run();
        if (g_feeltest) apps_feeler_test(log_line, g_feeltest_only, g_parttest);
        if (g_carsurvey) apps_car_survey(log_line, g_carsurvey_only);
        if (g_soundsurvey) apps_sound_survey(log_line, g_soundsurvey_only, g_soundsurvey == 2);
        if (g_upsurvey) apps_upgrade_survey(log_line, g_upsurvey_only);
        if (g_tracksurvey) apps_track_survey(log_line, g_tracksurvey_only);
        if (g_modcheck) modfs_check(log_line);
        if (g_auto.catalog) {
            apps_catalog_report(log_line);
        } else {
            char line[512];
            content_scan_report(line, sizeof(line));
            log_line(line);
        }
        {
            /* The current rFm's scan: VEH and scenes accepted and left out (spec_shared 1.1.6, spec_petits_systemes 5). */
            char line[640];
            const char *notes = rfm_scan_notes(), *p;
            content_filter_report(line, sizeof(line));
            log_line(line);
            /* The rFm scan's traces (additional seasons, the network's name limits), one line each. */
            for (p = notes; p && *p;) {
                const char *e = strchr(p, '\n');
                size_t n = e ? (size_t)(e - p) : strlen(p);
                snprintf(line, sizeof(line), "rFm: %.*s", (int)(n < 600 ? n : 600), p);
                log_line(line);
                p = e ? e + 1 : p + n;
            }
        }
        controls_set_log(log_line);
        ffb_set_log(log_line);
        steering_set_log(log_line);
        controls_load(root);
        if (!ded_on()) {
            /* Config.ini's [AUTOLAUNCH] (the kiosk, spec_petits_systemes 9). */
            char line[400];
            kiosk_read(root);
            kiosk_note(line, sizeof(line));
            log_line(line);
        }
        replay_clean_temp(root);
        replay_on_notice(replay_notice);
        /* The dedicated program's Sound::Setup makes no sound system: no device opened, no sound read or played. */
        if (ded_on()) log_line("dedicated: no sound (rFactor Dedicated.exe opens no sound output)");
        else log_pair("sound %d", sound_init(root), 0);
        str_copy(status, sizeof(status), apps_status());
        log_line(status);
        {
            char line[256];
            apps_init_timing(line, sizeof(line));
            log_line(line);
        }
        /* No profile yet (sub_4EA230): the first start's pages, the name box taking the keyboard (sub_4EF050). */
        if (apps_first_start() && nav_open("FIRST_PROFILE_PAGE")) {
            nav_root();
            apps_page_shown(nav_page());
            if (!g_auto.on) textinput_open("TEXTINPUT_NEWPROFILENAME");
        }
    }
    /* A menu theme (port choice ~Menu Theme, theme.h): none by default, the game's menus. */
    g_th_nav = &nav;
    if (!ded_on()) theme_start(root, &k_theme_host, log_line);

    while (running) {
        PlatPad pad;
        /* The dedicated server's loop at its rate, its circuits, the steps' damage it does not draw, its end (dedicated.h). */
        if (ded_turn()) {
            running = 0;
            continue;
        }
        /* The multiplayer's datagrams in and out (net.h): between the frames' steps (none runs here). */
        net_frame();
        if (net_session_lost()) {
            /* The client's server gone 5 s ago (net.h): the session left for the main menu, as the game's network frame
               does (sub_533310: sub_4BDA30, "Reset Main Nav Menu", MAIN MENU). */
            log_line("net: the session left for the main menu (the server is gone)");
            if (race_active()) leave_session();
            int rj = net_rejoin_take(g_rejoin.addr, sizeof(g_rejoin.addr));
            if (rj) {
                char line[200];
                g_rejoin.on = 1;
                /* (a car the server refused: its driver back at once to choose another, ~MP Used Cars) */
                g_rejoin.pick = rj == 2;
                g_rejoin.next_us = thread_now_us() + (g_rejoin.pick ? 1000000u : 3000000u);
                g_rejoin.until_us = thread_now_us() + 120000000u;
                snprintf(line, sizeof(line), "net: %s joined again in %d s (%s)", g_rejoin.addr, g_rejoin.pick ? 1 : 3,
                         g_rejoin.pick ? "the server refused the car: its choice again" : "the dedicated server's next circuit, or the first server");
                log_line(line);
            }
            run_code(&nav, "Reset Main Nav Menu");
            nav_open(PAGE_MAIN);
            branch = 0;
            /* "mpthenlist" (test, step 5): the JOIN tab then, LOAD GAME on the list's first row (a driver back); with
               "mpusedtest" its own steps (mpused_frame) */
            if (g_mpthenlist && !g_mpu.on) {
                g_navtest = 12;
                g_mpthenlist_on = 1;
            }
        }
        Layer *layer = nav_layer();
        Page *page = nav_page();
        unsigned pressed;
        int touching;
        int cross;
        int nt_tap = 0;
        int typing;
        int wheel = 0;
        int gestures = 1, capturing = 0, themed = 0;
        unsigned keys, ptr_buttons = 0;
        const Gizmo *ptr_held = 0;
        float sx, sy;
        memset(&pad, 0, sizeof(pad));
        if (ded_on()) {
            /* The dedicated program: no input and no menus' frame; its turn is the circuit's load when one is due and
               the session (its pace is its own: ded_turn). */
            layer = nav_layer();
            page = nav_page();
            pressed = 0;
            touching = 0;
            cross = 0;
            typing = 0;
            keys = 0;
            log_release();
            step_commands_reset();
            goto menus_input_done;
        }
        /* The frame's stages into tracedyn.txt from trace level 3 (trace.h): a the start, b the inputs read, then the
           drive's (drive_frame) or the menus' c drawn, d presented. */
        trace_frame();
        trace_stage('a');
        navbar_place(layer, branch);
        apps_set_game_mode(nav_game_mode());
        plat_pad_read(&pad);
        trace_stage('b');
        drone_pad_frame(&pad);
        /* A PC's gamepad in the menus: the pointer while it is used, the mouse's again when it moves (display.h). */
        pad_led = pad_points; /* the pad already pointed at the frame before */
        pad_points = display_pad_pointer(pad.buttons, pad.lx, pad.ly, pad.rx, pad.ry);
        /* "nopad" while driving: none of the game's devices either (controls.c: the three slots, the keyboard). */
        controls_test_no_devices(g_nopad && race_driving());
        inputtest_frame(root);
        g_shot_root = root;
        {
            /* The display (display.h): the zone against the screen's size, the menus' space for this frame, the focus,
               a scene's frame counted (their cost for "prof disp:"), then the loop's sleep. */
            uint64_t t0 = thread_now_us();
            int focus;
            display_frame();
            menu_view();
            focus = focus_frame();
            if (race_active()) display_scene_frame();
            display_note_cost(thread_now_us() - t0);
            display_loop_sleep(focus);
        }
        if (g_nopad && race_driving()) {
            memset(&pad, 0, sizeof(pad));
            pad.lx = pad.ly = pad.rx = pad.ry = 128;
        }
        /* Not driving: the next driving frame is a serial one (simthread.h). */
        if (!race_driving()) {
            g_par_drawn = 0;
            log_release();
            step_commands_reset();
            /* The input thread of Fixed Rate Inputs samples only while driving (stepin.h). */
            stepin_thread_update(0);
        }
        /* The front screen as a bindable pad bit (default key of Instant Replay). */
        if (pad.touches > 0) pad.buttons |= CTL_FRONT_TOUCH_BIT;
        if (!controls_capturing()) {
            capture_hold &= pad.buttons;
            pad.buttons &= ~capture_hold;
            if (capture_sticks) {
                int at_rest = abs((int)pad.lx - 128) <= 40 && abs((int)pad.ly - 128) <= 40 && abs((int)pad.rx - 128) <= 40 &&
                              abs((int)pad.ry - 128) <= 40;
                if (at_rest) capture_sticks = 0;
                else pad.lx = pad.ly = pad.rx = pad.ry = 128;
            }
        }
        pressed = pad.buttons & ~prev_buttons;
        /* The menus' music; the kiosk's session has it too (sub_5BCD10), its way back stops it until a session is left
           again (sub_54A440). */
        if (race_active()) g_kiosk_music_held = 0;
        sound_menu_music(((!race_active() && !g_kiosk_music_held) || (race_active() && g_kiosk_music)) && !cartool_studio());
        sound_update(1.0f / 60.0f);
        /* The menus' Bink backgrounds not drawn the frame before closed (movie.h). */
        movie_widgets_frame();
        {
            int st_tap = 0;
            pressed |= sessiontest_frame(&cursor_x, &cursor_y, &st_tap);
            if (st_tap) g_st_tap = 1;
        }
        /* The game's keys this frame (the queue, ui_keys_frame, and game_keys: none on the Vita, none for "nopad" in the
           car). */
        ui_keys_frame();
        if (g_nopad && race_driving()) g_ui_keys.n = 0;
        keys = game_keys();
        if (g_nopad && race_driving()) keys = 0;
        if (!race_active() && cartool_studio()) {
            /* Car Tool (cartool.h): its own frame instead of the menus', the system's cursor shown. */
            int r;
            display_cursor_show(1);
            glview_begin();
            r = cartool_studio_frame(&g_ui_keys);
            display_limit();
            glview_swap();
            if (r == 1) {
                log_line("cartool: Car Tool closed");
                running = 0;
            } else if (r == 2) {
                /* "Try in a race": the session of the words (opponents=0 weather=3, the track) with the car of Car Tool,
                   driven */
                char rfm[64];
                cartool_race_car(rfm, sizeof(rfm), g_auto.veh, sizeof(g_auto.veh));
                g_auto.race = 1;
                g_auto.drive = 1;
                g_auto.stage = 0;
            }
            prev_buttons = pad.buttons;
            continue;
        }
        if (race_driving()) {
            const char *labels[4];
            int sel = 0;
            game_pointer_off();
            /* The game's Escape in the car is the Vita's Start (spec_pc_video 9.3). */
            if (keys & GK_ESCAPE) pressed |= PLAT_BTN_START;
            if (race_exit_menu(labels, 4, &sel) && !port_on(PORT_TOUCH_GESTURES)) exit_menu_mouse(labels);
            if (race_exit_menu(labels, 4, &sel)) {
                /* The menu of Escape: the game reads no key while it is open, only its mouse (sub_4BD440); the port's
                   choice ~Exit Box Keys (the Vita, without a mouse): the cross pad moves, Cross picks, Start (Escape)
                   or Circle cancels, and the arrows and Enter of a keyboard. */
                if (port_on(PORT_EXIT_BOX_KEYS))
                    race_exit_key((pressed & PLAT_BTN_UP) || (keys & GK_UP), (pressed & PLAT_BTN_DOWN) || (keys & GK_DOWN),
                                  (pressed & PLAT_BTN_CROSS) || (keys & GK_ENTER), (pressed & (PLAT_BTN_START | PLAT_BTN_CIRCLE)) != 0);
                if (race_driving() && race_exit_menu(labels, 4, &sel)) {
                    if (net_active()) {
                        /* Online the session goes on under the box (race_exit_request): its frame as in the car, the
                           box drawn over it (exit_box_over). With ~Exit Box Keys (the Vita) the pad is the box's: the
                           car gets none of it. */
                        PlatPad still = pad;
                        if (port_on(PORT_EXIT_BOX_KEYS)) memset(&still, 0, sizeof(still));
                        apps_frame();
                        drive_frame(&still);
                    } else {
                        exit_menu_frame(&pad);
                    }
                }
            } else if (pressed & PLAT_BTN_START) {
                /* Escape during an instant replay only ends it; otherwise the menu (Exit Confirmation) or the monitor. */
                if (race_instant_active()) race_instant_replay_stop();
                else race_exit_request();
            } else if (race_auto_monitor()) {
                /* No AI Control 0: 5 s after the finish, back to the monitor (sub_4BCE50). */
                race_stop_drive();
            } else {
                apps_frame();
                drive_frame(&pad);
                clocktest_frame();
                theme_trace_frame();
                theme_drive_frame();
            }
            if (g_auto.on && g_auto.crew_escape != 0 && race_driving()) {
                float ct[5];
                int have = crew_test_clock(0, ct);
                if ((have & 5) == 5 && ct[0] >= ct[2] + g_auto.crew_escape) {
                    g_auto.to_monitor_at = race_clock();
                    if (g_auto.crew_drive > 0) g_auto.redrive_at = race_clock() + g_auto.crew_drive;
                    if (g_auto.crew_next > 0) g_auto.next_at = race_clock() + g_auto.crew_next;
                    g_auto.crew_escape = 0;
                }
            }
            if (g_auto.on && g_auto.to_monitor_at > 0 && race_driving() && race_clock() >= g_auto.to_monitor_at) {
                char line[96];
                g_auto.to_monitor_at = 0;
                snprintf(line, sizeof(line), "tomonitor: the car left for the monitor at %.2f s", (double)race_clock());
                log_line(line);
                race_stop_drive();
                g_auto.to_monitor = 1;
                if (g_auto.mon_cam >= 0) g_auto.mon_cam_at = race_clock() + 3.0f;
                if (g_auto.redrive_real > 0) g_auto.redrive_real_us = thread_now_us() + (uint64_t)(g_auto.redrive_real * 1.0e6f);
            }
            if (g_auto.on && g_auto.esc_at > 0 && g_auto.esc_state < 2 && race_driving()) {
                /* "escmenu": the menu of Escape opened, then closed by its choice (the session's pause and its sounds,
                   race.c exit_menu_close) */
                char line[128];
                if (g_auto.esc_state == 0 && race_clock() >= g_auto.esc_at && race_exit_request()) {
                    g_auto.esc_state = 1;
                    g_auto.esc_frames = 0;
                    g_auto.esc_t0 = thread_now_us();
                    snprintf(line, sizeof(line), "escmenu: the menu of Escape opened at %.2f s, the session %s", (double)race_clock(),
                             race_paused() ? "paused" : "going on");
                    log_line(line);
                } else if (g_auto.esc_state == 1 && ++g_auto.esc_frames &&
                           thread_now_us() - g_auto.esc_t0 >= (uint64_t)(g_auto.esc_hold * 1e6f)) {
                    static const char *const names[3] = {"Cancel", "Exit To Monitor", "Restart Race"};
                    int c = g_auto.esc_choice >= 0 && g_auto.esc_choice < 3 ? g_auto.esc_choice : 0;
                    g_auto.esc_state = 2;
                    snprintf(line, sizeof(line), "escmenu: %s chosen at %.2f s after %d frames", names[c], (double)race_clock(), g_auto.esc_frames);
                    log_line(line);
                    if (c == 0) race_exit_key(0, 0, 0, 1);
                    else {
                        race_exit_select(c == 1 ? 0 : 1);
                        race_exit_key(0, 0, 1, 0);
                    }
                    snprintf(line, sizeof(line), "escmenu: closed, the session %s", race_paused() ? "paused" : "going on");
                    log_line(line);
                }
            }
            autotest_log();
            if (g_auto.on && (g_auto.stage == 2 || g_mpu.on || (g_mpreturns && g_auto.stage == 4)) && mpleavetrack_frame(&nav)) {
                branch = 0;
                g_auto.stage = 4;
            }
            if (g_auto.on && g_auto.stage == 2 && g_seq.n && thread_now_us() - g_seq.t0 > (uint64_t)g_seq.secs * 1000000u) {
                /* "seq": the session is left from the car, as the main menu's button leaves it from the monitor. */
                glview_mem_log("seq, before leaving the track");
                log_line("seq: leaving the track");
                run_code(&nav, "Check, then goto Main");
                branch = 0;
                g_seq.menu_frames = 0;
                g_auto.stage = 3;
            }
            /* The system's cursor: hidden in the car, shown while its Escape box is open (spec_pc_video 9.3). */
            {
                int box = race_driving() && race_exit_menu(labels, 4, &sel);
                /* the wiper tool draws its own pointer over the car */
                display_cursor_show(box && !cartool_on());
            }
            prev_buttons = pad.buttons;
            continue;
        }
        /* The menus and the monitor show the system's cursor. */
        display_cursor_show(1);
        pressed |= navtest_frame(&nav, &cursor_x, &cursor_y, &nt_tap);
        /* (its clicks clear the band's status line, as a player's click does) */
        if (mpused_frame(&nav)) status[0] = 0;
        if (g_st_tap) {
            nt_tap = 1;
            g_st_tap = 0;
        }
        /* The system dialog or the port's keyboard take the pad; the game's keyboard (a PC) leaves the menus going. */
        typing = textinput_modal();
        capturing = controls_capturing();
        if (capturing) {
            /* The wait takes every device as the game's does (spec_pc_entrees 2.8): the menus get nothing from the pad,
               neither now nor, for what is held, after the wait. */
            controls_feed_capture(&pad, pressed);
            pressed = 0;
            pad.touches = 0;
            capture_hold = pad.buttons;
            capture_sticks = 1;
            pad.lx = pad.ly = pad.rx = pad.ry = 128;
        } else {
            /* The menus read the commands too (the options' test bars), and the main loop's own: Pause and Time
               Acceleration act at the monitor as in the car (spec_commandes 11.2, 11.3). */
            ControlState cs;
            controls_read(&pad, &cs);
            bindwatch_log(&cs, race_active() ? "monitor" : "menus");
            main_commands(&cs);
            monitor_commands(&cs);
        }
        {
            /* The pointer of the menus: the touch screen (the Vita) and the mouse (a PC). As a finger (port choice
               ~Touch Gestures, the Vita): touching, its press acts at once, a list follows it; else the game's mouse
               (game_pointer, the PC), the touch screen as its left button. */
            unsigned mb;
            int mouse_down = mouse_frame(&cursor_x, &cursor_y, &wheel, &mb);
            gestures = port_on(PORT_TOUCH_GESTURES);
            touching = gestures && (pad.touches > 0 || mouse_down);
            ptr_buttons = gestures ? 0u : mb | (pad.touches > 0 ? (unsigned)PLAT_MOUSE_LEFT : 0u);
        }
        /* The port's steps: one a frame on the Vita, sixtieths of a second on a PC (display.h). */
        ticks = display_menu_ticks();
        if (!capturing && (pad.buttons & (PLAT_BTN_UP | PLAT_BTN_DOWN | PLAT_BTN_LEFT | PLAT_BTN_RIGHT))) {
            for (tick = 0; tick < ticks; tick++) {
                if (++repeat > 24 && repeat % 5 == 0) pressed |= pad.buttons & (PLAT_BTN_UP | PLAT_BTN_DOWN | PLAT_BTN_LEFT | PLAT_BTN_RIGHT);
            }
        } else {
            repeat = 0;
        }
        if (pad.touches > 0) {
            /* The front touch screen: the finger's point of the screen through the menus' space. */
            display_menu_from_screen(&g_menu_map, pad.touch_u * SCREEN_W, pad.touch_v * SCREEN_H, &cursor_x, &cursor_y);
        } else if (touching) {
            /* The mouse's button held: the cursor is where the mouse put it. */
        } else if (!typing) {
            float dx = ((int)pad.lx - 128) / 18.0f;
            float dy = ((int)pad.ly - 128) / 18.0f;
            if (dx > -1.2f && dx < 1.2f) dx = 0;
            if (dy > -1.2f && dy < 1.2f) dy = 0;
            cursor_x += (int)dx * ticks;
            cursor_y += (int)dy * ticks;
        }
        if (cursor_x < 0) cursor_x = 0;
        if (cursor_y < 0) cursor_y = 0;
        if (cursor_x > 799) cursor_x = 799;
        if (cursor_y > 599) cursor_y = 599;
        cross = ((pressed & PLAT_BTN_CROSS) != 0) || (touching && !prev_touch) || nt_tap;

        if (mpcreate_page() && !typing && netdl_client_state() != NETDL_ASK) {
            /* the creation page's boxes (step 4): a click on one is theirs */
            int click = ((touching && !prev_touch) || nt_tap || ((ptr_buttons & ~prev_ptr) & PLAT_MOUSE_LEFT)) && cursor_y >= k_cb_y &&
                        cursor_y < k_cb_y + 40 && cursor_x >= k_cb_x && cursor_x < k_cb_x + 560;
            g_cb_click = click;
            if (click) cross = 0;
        }
        if (netdl_client_state() == NETDL_ASK) {
            /* The download box has the input; the page under it stays drawn (a menu theme draws it and answers it). */
            unsigned dk = 0;
            if (port_on(PORT_MP_BOX_KEYS) && !theme_active() && !typing) {
                /* ~MP Box Keys: Enter is Start (Download, or Close), Escape is Circle (Refuse, or Close); the pad's Cross
                   presses the button under the pointer, as the mouse's click. */
                int k;
                for (k = 0; k < g_ui_keys.n; k++) {
                    if (g_ui_keys.code[k] == 28) dk |= PLAT_BTN_START;
                    else if (g_ui_keys.code[k] == 1) dk |= PLAT_BTN_CIRCLE;
                }
                if (dk) g_ui_keys.n = 0;
            }
            if (theme_active()) dlbox_input(0, 0, -1000, -1000);
            else
                dlbox_input(pressed | dk,
                            (touching && !prev_touch) || nt_tap || ((ptr_buttons & ~prev_ptr) & PLAT_MOUSE_LEFT) ||
                                (port_on(PORT_MP_BOX_KEYS) && (pressed & PLAT_BTN_CROSS)),
                            cursor_x, cursor_y);
            if (!theme_active()) pressed = 0;
            cross = 0;
            drag = 0;
        }
        if (typing) {
            /* The keyboard has the pad; the page under it stays drawn. Closed with Enter, it presses the page's
               EnterTarget. */
            textinput_frame(pressed, (touching && !prev_touch) || nt_tap || ((ptr_buttons & ~prev_ptr) & PLAT_MOUSE_LEFT), cursor_x, cursor_y);
            if (textinput_take_done() == TEXTINPUT_DONE_ENTER) press_enter_target(&nav);
            pressed = 0;
            cross = 0;
            drag = 0;
        }

        {
            /* The kiosk of Config.ini's [AUTOLAUNCH] (spec_petits_systemes 9): the main menu's idle counter, nothing of
               the mouse (its place, its buttons, its wheel), the keys, the pad or the screens moved since the frame
               before (sub_5BCE00); in the launched session the first key, the pad's first button or a touch bring the
               main menu back (sub_4BD440 -> sub_5BCF50), as does the field's first car finished with No AI Control 0
               (sub_4BCF20 -> sub_4BCE50). */
            static unsigned last_snap[6];
            static uint64_t last_us;
            /* At the monitor too, the session's test lines ("msg:" and the others of race_simlog_take) reach log.txt. */
            if (g_auto.on && race_active()) {
                race_simlog_take(log_line);
                /* And the sounds' test lines ("soundlog": what the monitor hears). */
                sound_test_take(log_line);
            }
            /* Test word "chat=TEXT@T": typed in the chat's box at the session clock T. */
            if (g_auto.on && g_auto.chat[0] && !g_auto.chat_sent && race_active() && race_clock() >= g_auto.chat_at) {
                char line[160];
                g_auto.chat_sent = 1;
                /* Typed in the monitor's chat box and entered there (its own action, sub_4C3BB0), as the player does. */
                int learning = ai_learning();
                textinput_set("TEXTINPUT_MULTI_CHATINPUT", g_auto.chat);
                snprintf(line, sizeof(line), "chat: \"%s\" typed in the chat box at %.2f s, %s; box \"%s\" after", g_auto.chat, (double)race_clock(),
                         textinput_press_enter("TEXTINPUT_MULTI_CHATINPUT") ? (learning ? "sent" : "not sent (no learning)") : "not taken",
                         textinput_text("TEXTINPUT_MULTI_CHATINPUT"));
                log_line(line);
            }
            unsigned snap[6] = {(unsigned)cursor_x, (unsigned)cursor_y, pad.buttons, ptr_buttons, (unsigned)pad.touches, (unsigned)wheel};
            uint64_t now_us = thread_now_us();
            float kdt = last_us && now_us > last_us ? (float)((double)(now_us - last_us) * 1e-6) : 0;
            int unchanged = memcmp(snap, last_snap, sizeof(snap)) == 0 && g_ui_keys.n == 0 && keys == 0;
            memcpy(last_snap, snap, sizeof(snap));
            last_us = now_us;
            if (!race_active()) {
                if (kiosk_idle(!page || nav_is(PAGE_MAIN), unchanged && !typing && !capturing, kdt)) {
                    kiosk_launch();
                    layer = nav_layer();
                    page = nav_page();
                }
            } else if (kiosk_launched()) {
                /* Test word "kioskkey=T": a key T s into the session. */
                int test_key = 0;
                if (kiosk_first_frame()) {
                    kiosk_session_first();
                    g_auto.kiosk_t0 = now_us;
                }
                if (g_auto.on && g_auto.kiosk_key > 0 && g_auto.kiosk_t0 && now_us - g_auto.kiosk_t0 > (uint64_t)(g_auto.kiosk_key * 1e6f)) {
                    test_key = 1;
                    g_auto.kiosk_key = 0;
                    log_line("kiosk: test key");
                }
                /* The way back (sub_4BD440 -> sub_5BCF50): Escape in the keyboard's queue (code 1, the key that opens the
                   box of Escape in a session; nothing else of the queue, no mouse, no game controller), or the automatic
                   return of No AI Control 0 (sub_4BCF20). On the console (~Kiosk Pad Return) any button or touch. */
                int pad_back = port_on(PORT_KIOSK_PAD_RETURN) && (pressed != 0 || (touching && !prev_touch));
                if (test_key || uikeys_has(&g_ui_keys, 1) || pad_back || race_kiosk_field_done()) {
                    if (kiosk_leave()) branch = 0;
                    layer = nav_layer();
                    page = nav_page();
                    pressed = 0;
                    cross = 0;
                    ptr_buttons = 0;
                    g_ui_keys.n = 0;
                }
            }
        }
        if (race_monitor_visible()) {
            /* The rear look of the cameras watched on the monitor (sub_4390B0 runs with the camera manager whatever the
               page: Rear Look, or Look Left and Right together with Alternate Rearlook Activation; spec_cameras 1.4). */
            ControlState mcs;
            controls_read(&pad, &mcs);
            race_monitor_look(mcs.value[CTL_REAR_LOOK] > 0.5f ||
                              (settings_value("Alternate Rearlook Activation", 1.0f) > 0.5f && mcs.value[CTL_LOOK_LEFT] > 0.5f &&
                               mcs.value[CTL_LOOK_RIGHT] > 0.5f));
        }
        if (port_on(PORT_MP_BOX_KEYS) && page && !typing && !capturing && !textinput_keys_mode()) {
            /* ~MP Box Keys: the multiplayer's boxes the game gives no key close with Enter / Cross and Escape / Circle,
               in the game's menus and under a theme alike (mp_box_key). */
            int k, acted = 0;
            for (k = 0; k < g_ui_keys.n && !acted; k++) {
                if (g_ui_keys.code[k] == 28) acted = mp_box_key(&nav, 0);
                else if (g_ui_keys.code[k] == 1) acted = mp_box_key(&nav, 1);
            }
            if (!acted && (pressed & PLAT_BTN_CROSS)) acted = mp_box_key(&nav, 0);
            if (!acted && (pressed & PLAT_BTN_CIRCLE)) acted = mp_box_key(&nav, 1);
            if (acted) {
                pressed = 0;
                cross = 0;
                ptr_buttons = 0;
                g_ui_keys.n = 0;
                layer = nav_layer();
                page = nav_page();
            }
        }
        if (theme_active() && !bare_display(page)) {
            /* A menu theme (theme.h): the frame's input is the theme's (its own layout); the game's keyboard still types
               into the box that has it. */
            ThemeInput ti;
            PlatMouse m;
            memset(&ti, 0, sizeof(ti));
            plat_mouse(&m);
            ti.mouse = 1;
            if (m.present) {
                /* (a PC's gamepad pointing moves the system's pointer to the menus' cursor: display_pad_cursor) */
                ti.mx = m.x;
                ti.my = m.y;
                ti.buttons = m.buttons;
            } else {
                /* No mouse (the Vita): the menus' cursor. */
                ui_to_screen((float)cursor_x, (float)cursor_y, &sx, &sy);
                ti.mx = (int)sx;
                ti.my = (int)sy;
            }
            /* The pad's cross is the left button at the pointer (theme_input), on the PC as on the Vita. */
            ti.wheel = wheel;
            ti.pad_pressed = typing || capturing ? 0u : pressed;
            ti.pad_held = typing ? pad.buttons & ~(unsigned)PLAT_BTN_CROSS : pad.buttons;
            ti.stick_rows = typing ? 0 : stick_rows(pad.ry, ticks, &scroll_accum);
            ti.lx = pad.lx, ti.ly = pad.ly, ti.rx = pad.rx, ti.ry = pad.ry;
            ti.keys = g_ui_keys.code;
            ti.key_n = g_ui_keys.n;
            ti.typing = typing || capturing || textinput_keys_mode();
            ti.touch = pad.touches > 0 && !typing;
            ti.tx = (int)(pad.touch_u * SCREEN_W);
            ti.ty = (int)(pad.touch_v * SCREEN_H);
            game_pointer_off();
            if (!typing && !capturing && textinput_keys_mode() && textinput_keys(&g_ui_keys) == TEXTINPUT_TAB) next_text_box(page);
            if (!capturing) theme_input(&ti);
            menu_fps_frame();
            layer = nav_layer();
            page = nav_page();
            goto menus_input_done;
        }
        /* Start is the EXIT button (sub_4DDB30): the EXIT GAME page, through "Check, then exit game" (a confirmation
           with a session), and on that page it quits. */
        if (pressed & PLAT_BTN_START) {
            status[0] = 0;
            if (nav_is(PAGE_EXIT)) running = 0;
            else run_code(&nav, "Check, then exit game");
            pressed = 0;
            cross = 0;
        }
        /* Monitor: Triangle presses the next camera group's button (not under a dialog). */
        if ((pressed & PLAT_BTN_TRIANGLE) && race_monitor_visible() && page && !page->modal) race_monitor_camera();
        /* The Replay Studio's Ctrl+Z / Ctrl+Y on the console (~Studio Pad Undo): Square undoes, R held with Square redoes. */
        if ((pressed & PLAT_BTN_SQUARE) && !typing && port_on(PORT_STUDIO_PAD_UNDO) && replay_file_active() && page && !page->modal) {
            if (pad.buttons & PLAT_BTN_RTRIGGER) studio_redo();
            else studio_undo();
        }
        /* Select is the PC's Enter on the session's pictures (full screen, the studio shown bare). */
        if (pressed & PLAT_BTN_SELECT) {
            enter_on_picture(page);
            layer = nav_layer();
            page = nav_page();
        }
        /* The bare studio takes no press: only its replay is on the screen. */
        if (bare_display(page)) cross = 0;

        /* The game's mouse (~Touch Gestures off; spec_pc_video 9.8) and its keys: Enter presses the page's EnterTarget
           and the session's pictures, Escape its EscTarget (9.8.8). */
        if (!gestures && !typing && !capturing && !bare_display(page)) {
            apps_input_source("mouse");
            ptr_held = game_pointer(&nav, layer, page, &branch, cursor_x, cursor_y, ptr_buttons, wheel);
            layer = nav_layer();
            page = nav_page();
        } else {
            game_pointer_off();
        }
        if (!typing && !capturing && textinput_keys_mode()) {
            /* The box that has the game's keyboard takes the queue; Tab gives the keyboard to the page's next box. */
            if (textinput_keys(&g_ui_keys) == TEXTINPUT_TAB) next_text_box(page);
        } else if (!typing && !capturing && g_ui_keys.n) {
            /* The page: Enter its EnterTarget, Escape its EscTarget (sub_512C00), each as queued; Ctrl+F the counter. */
            int k, ctrl_f = 0;
            static const unsigned char gear_dik[6] = {0xC8, 0xD0, 0xC9, 0xD1, 0xC7, 0xCF};
            for (k = 0; k < g_ui_keys.n; k++) {
                unsigned key = UIKEY_CODE(g_ui_keys.code[k]);
                if (g_ui_keys.code[k] == 28) {
                    press_target(&nav, 0);
                    enter_on_picture(nav_page());
                } else if (g_ui_keys.code[k] == 1) {
                    press_target(&nav, 1);
                } else if (g_ui_keys.code[k] == (UIKEY_CTRL | 0x21)) {
                    ctrl_f = 1;
                } else if (apps_gear_list_at(nav_page(), cursor_x, cursor_y)) {
                    /* The arrows, Page Up / Down, Home and End over the gear list of a car of more than seven gears
                       (apps.h; gear_list_keys). */
                    int j;
                    for (j = 0; j < 6; j++) {
                        if (key == gear_dik[j]) gear_keys |= 1u << j;
                    }
                }
            }
            if (ctrl_f) menu_fps_toggle();
            layer = nav_layer();
            page = nav_page();
        }
        gear_list_keys(gear_keys);
        gear_keys = 0;
        menu_fps_frame();

        /* Right stick and L/R scroll the list under the cursor without moving its selection. */
        if (!typing) {
            int rows = stick_rows(pad.ry, ticks, &scroll_accum);
            if (pressed & PLAT_BTN_LTRIGGER) rows -= 6;
            if (pressed & PLAT_BTN_RTRIGGER) rows += 6;
            /* The mouse's wheel as a finger's: one line a frame, forward goes up, the list near the cursor (the game's
               mouse moves the list under the cursor itself, game_pointer). */
            if (gestures) rows -= wheel;
            if (rows && page) {
                int lh = 0;
                const Gizmo *list = apps_gear_list_at(page, cursor_x, cursor_y) ? 0 : list_near(layer, page, cursor_x, cursor_y, &lh);
                if (list) {
                    apps_scroll(list, lh, rows);
                } else if (apps_gear_list_at(page, cursor_x, cursor_y)) {
                    /* The gear list of a car of more than seven gears under the cursor (apps.h). */
                    garage_gear_scroll(rows);
                }
            }
        }

        if (!typing) {
            int cb = cam_button_at(cursor_x, cursor_y);
            const Gizmo *hovered = cb >= 0 ? &g_cam_gizmo[cb] : sounding_gizmo(layer, page, cursor_x, cursor_y, GIZMO_SOUND_FOCUS);
            /* The game's mouse: no other hover while its button holds a gizmo. */
            if (ptr_held) hovered = ptr_held;
            sound_ui_hover(hovered);
            if ((prev_buttons & PLAT_BTN_CROSS && !(pad.buttons & PLAT_BTN_CROSS)) || (prev_touch && !touching)) {
                sound_ui(cb >= 0 ? &g_cam_gizmo[cb] : sounding_gizmo(layer, page, cursor_x, cursor_y, GIZMO_SOUND_RELEASE), SOUND_UI_RELEASE);
            }
            if (cross) {
                sound_ui(cb >= 0 ? &g_cam_gizmo[cb] : sounding_gizmo(layer, page, cursor_x, cursor_y, GIZMO_SOUND_CLICK), SOUND_UI_CLICK);
            }
        }
        if (touching && prev_touch && drag) {
            apps_drag(drag, drag_w, drag_h, cursor_x, cursor_y, 0);
        } else if (!touching) {
            drag = 0;
        }
        if (page && (pressed & (PLAT_BTN_UP | PLAT_BTN_DOWN)) && apps_gear_list_at(page, cursor_x, cursor_y)) {
            /* Up / down over the gear list of a car of more than seven gears: a gear (apps.h). */
            garage_gear_scroll((pressed & PLAT_BTN_UP) ? -1 : 1);
        } else if (page && (pressed & PLAT_BTN_UP)) {
            apps_move(page, cursor_x, cursor_y, -1);
        } else if (page && (pressed & PLAT_BTN_DOWN)) {
            apps_move(page, cursor_x, cursor_y, 1);
        } else if (pressed & (PLAT_BTN_LEFT | PLAT_BTN_RIGHT)) {
            int w, h;
            const Gizmo *g = hit_gizmo(layer, page, cursor_x, cursor_y, &w, &h, 0);
            /* A BASIC PAGE preset (Basic Controls, Difficulty...) rewrites many settings at once: only a press of the cross
               itself changes it, never the cross held down (its repeat), and on a PC only while the pad already points
               (its cross drawn where it acts; the press that takes the pointer from the mouse changes nothing). */
            int fresh = (pad.buttons & ~prev_buttons & (PLAT_BTN_LEFT | PLAT_BTN_RIGHT)) != 0;
            int pad_sees = port_on(PORT_DRAWN_CURSOR) || pad_led;
            if (g && nav_widget_state(g) == WIDGET_SHOWN && (!apps_spinner_heavy(g) || (fresh && pad_sees))) {
                apps_input_source("pad cross left/right");
                apps_adjust(g, (pressed & PLAT_BTN_LEFT) ? -1 : 1);
            }
        } else if (page && (pressed & (PLAT_BTN_L1 | PLAT_BTN_R1))) {
            /* L1 / R1 (a PC's LB / RB): the page's tab before or after. */
            const Gizmo *t = page_tab(page, (pressed & PLAT_BTN_L1) ? -1 : 1);
            if (t) {
                sound_ui(t, SOUND_UI_CLICK);
                status[0] = 0;
                press_gizmo(&nav, t, 0);
            }
        } else if (pressed & PLAT_BTN_CIRCLE) {
            /* Circle is the interface's Escape on the Vita: back one page (Do_Last_Page), never out of the session;
               on the first page it folds the navbar. */
            status[0] = 0;
            if (!nav_back(1) && branch) set_branch(&branch, 0);
        } else if (cross) {
            const Tab *tab = branch && layer->has_navbar && !navbar_sliding() ? hit_tab(layer, branch, cursor_x, cursor_y) : 0;
            /* A press of the pad takes the keyboard back from a box too (as the game's left press). */
            if (textinput_keys_mode()) textinput_blur();
            int cb = cam_button_at(cursor_x, cursor_y);
            status[0] = 0;
            if (cb >= 0) {
                race_camera_press(cb);
            } else if (tab) {
                press_tab(&nav, layer, branch, tab);
            } else if (apps_gear_bar_pointer(page, cursor_x, cursor_y, APPS_POINTER_PRESS, 0.0f)) {
                /* The pad's cross or a finger on the bar of the gear list (a car of more than seven gears, apps.h). */
                apps_gear_bar_pointer(page, cursor_x, cursor_y, APPS_POINTER_RELEASE, 0.0f);
            } else {
                int depth;
                for (depth = 0; depth < 4; depth++) {
                    int w, h;
                    const Gizmo *g = hit_gizmo(layer, page, cursor_x, cursor_y, &w, &h, depth);
                    if (!g || nav_widget_state(g) == WIDGET_DISABLED) {
                        /* A greyed button takes the press and does nothing. */
                        break;
                    }
                    if (apps_owns(g->kind)) {
                        int r;
                        apps_input_source(touching ? "touch" : "pad A");
                        r = apps_click(g, w, h, cursor_x, cursor_y);
                        if (!r) continue;
                        if (touching) {
                            drag = g;
                            drag_w = w;
                            drag_h = h;
                            apps_drag(g, w, h, cursor_x, cursor_y, 1);
                        }
                        if (r > 0) run_actions(&nav, g, 0);
                        break;
                    }
                    if (g->branch) {
                        press_branch(g, &branch);
                    } else {
                        press_gizmo(&nav, g, 0);
                    }
                    break;
                }
            }
        }
    menus_input_done:
        prev_buttons = pad.buttons;
        prev_touch = touching;
        prev_ptr = ptr_buttons;
        {
            int req = apps_take_request();
            /* The folders of Mods offline only (apps_mods_online): taken away in the multiplayer's mode, brought back
               out of it, at the menus while nothing loads; the help band's start line (the series of before) gives way
               to the message. */
            if (!req && !race_active() && apps_mods_online(mods_online())) status[0] = 0;
            /* An archive a download kept before its connection was lost (netdl.h): mounted, the lists read again, before
               the next join looks for the server's files. */
            if (!apps_mp_join_pending(0)) dl_settle();
            /* The session's archives (protocol 21) end with the session: the player's own rules again at the menus. */
            if (apps_net_session_on() && net_role() == NET_ROLE_NONE && !race_active() && !apps_mp_join_pending(0))
                apps_net_session(0, 0, 0, 0, 0, 0);
            /* The servers' copies cleaned once back at the menus after an online session: never during a session, a join,
               a join again or a download (srvcopy.h) */
            if (net_role() != NET_ROLE_NONE) g_srvcopy_due = !ded_on();
            else if (g_srvcopy_due && !race_active() && !apps_mp_join_pending(0) && !apps_net_session_on() && !g_rejoin.on && !dl_pending()) {
                g_srvcopy_due = 0;
                srvcopy_menus(root);
            }
            if (g_rejoin.on && !race_active() && net_role() == NET_ROLE_NONE && !apps_mp_join_pending(0) && thread_now_us() >= g_rejoin.next_us) {
                if (thread_now_us() > g_rejoin.until_us) {
                    g_rejoin.on = g_rejoin.pick = 0;
                    log_line("net: the server to join again did not come back in 2 minutes");
                } else if (net_join_start(g_rejoin.addr)) {
                    apps_mp_join_begin();
                    g_rejoin.next_us = thread_now_us() + 5000000u;
                    log_line("net: joining the server again");
                }
            }
            /* LOAD GAME's join (spec_multijoueur 3.5): accepted, the server's series and track for the session (the
               profile's own choices kept, as the game restores them after a multiplayer session, spec_multijoueur 1.3);
               refused or timed out, JOIN FAILURE PAGE with the reason. */
            if (!req && apps_mp_join_pending(0)) {
                int st = net_join_state(0, 0);
                char refusal[128];
                if (st == NET_JOIN_ACCEPTED && net_server() && dl_pending()) {
                    /* The server's files first (netdl.h): the box, then the download. */
                } else if (st == NET_JOIN_ACCEPTED && net_server() && dl_refused(refusal, sizeof(refusal))) {
                    /* protocol 21: this machine cannot load the server's files exactly: the reason on JOIN FAILURE PAGE (no
                       join again: its files would not change) */
                    g_rejoin.on = g_rejoin.pick = 0;
                    nav_open("JOIN FAILURE PAGE");
                    join_failure_log();
                } else if (st == NET_JOIN_ACCEPTED && net_server()) {
                    const NetServerInfo *si = net_server();
                    apps_mp_join_pending(1);
                    /* the server's archives read first for the session (protocol 21), then its series and its very track */
                    dl_session();
                    apps_test_series(si->rfm);
                    if (apps_net_pick_track(si->track)) {
                        /* CLIENT TEAM SELECT first: its LOAD CIRCUIT loads the track (apps.c). */
                        if (!apps_mp_team_select()) net_close("No player cars");
                        else if (g_rejoin.on && g_rejoin.pick) {
                            /* ~MP Used Cars: the server refused the car (another driver took it first): CLIENT TEAM SELECT
                               with its refusal, the driver chooses again */
                            g_rejoin.on = g_rejoin.pick = 0;
                            apps_mp_used_refused();
                            log_line("net: joined again: CLIENT TEAM SELECT, the car refused by the server to choose again");
                        } else if (g_rejoin.on) {
                            /* back on the dedicated server's next circuit with the car kept */
                            g_rejoin.on = 0;
                            g_rejoin.loading = 1;
                            log_line("net: joined again: CLIENT TEAM SELECT's LOAD CIRCUIT pressed");
                            apps_button("APP_BUTTON_TEAMDRIVER");
                        } else if (g_mpthenlist && !g_mpu.on) {
                            /* "mpthenlist" (test, step 5): its LOAD CIRCUIT pressed at once (a driver back to his car) */
                            log_line("mpthenlist: CLIENT TEAM SELECT's LOAD CIRCUIT pressed");
                            apps_button("APP_BUTTON_TEAMDRIVER");
                        }
                    } else {
                        net_close("Cannot find the current track (or rFm mismatch)");
                        nav_open("JOIN FAILURE PAGE");
                        join_failure_log();
                    }
                } else if (st == NET_JOIN_FAILED && g_rejoin.on && thread_now_us() < g_rejoin.until_us) {
                    /* the dedicated server still loading its circuit: tried again 5 s later, no failure page */
                    apps_mp_join_pending(1);
                    net_close(0);
                    g_rejoin.next_us = thread_now_us() + 5000000u;
                } else if (st == NET_JOIN_FAILED) {
                    apps_mp_join_pending(1);
                    g_rejoin.on = g_rejoin.pick = 0;
                    nav_open("JOIN FAILURE PAGE");
                    join_failure_log();
                }
            }
            /* The kiosk's launch asks for the track's load like the menus' button. */
            if (!req && g_kiosk_req) {
                req = g_kiosk_req;
                g_kiosk_req = 0;
            }
            /* The dedicated server's circuit (ded_request) likewise. */
            if (!req) req = ded_request();
            /* Test mode: load the selected track half a second in, then the race and the car. */
            if (g_auto.on) {
                if (g_auto.stage < 2) g_auto.frame++;
                /* (stage 4 too with "mpreturns": the session joined again from the menus; any with "mpusedtest": its
                   joins are the pages') */
                if ((g_auto.stage == 2 || g_mpu.on || (g_mpreturns && g_auto.stage == 4)) && mpleavetrack_frame(&nav)) {
                    branch = 0;
                    g_auto.stage = 4;
                }
                if (g_auto.stage == 2 && g_mpownlist >= 0 && race_active() && !race_driving() && race_clock() >= g_mpownlist) {
                    /* "mpownlist=T": the server list from the monitor (k_mpownlist) */
                    log_line("mpownlist: the server list opened from the monitor");
                    g_mpownlist = -1.0f;
                    g_navtest = 13;
                }
                if (g_auto.stage == 0 && g_auto.frame == 20 && g_auto.seasontest) {
                    char line[192];
                    const SettingDef *od = settings_find("APP_SPINBOX_CH_NUMOPPONENTS");
                    /* (the spinner's opponents: in Min Championship Opponents .. Max Opponents, spec_nombre_adversaires 2.3) */
                    snprintf(line, sizeof(line), "seasontest: read fuel_mult=%g tire_mult=%g opponents=%g (spinner %g) race_length=%g timescale=%g",
                             settings_season_value(22), settings_season_value(23), settings_season_value(21), od ? settings_get(od) : -1.0f,
                             settings_season_value(20), settings_season_value(11));
                    log_line(line);
                    settings_set(settings_find("APP_SPINBOX_GAMEOPT_CH_FUELUSAGE"), 3);
                    settings_set(settings_find("APP_SPINBOX_GAMEOPT_CH_TIREWEAR"), 2);
                    apps_button("APP_BUTTON_CH_NEWSEASON");
                    settings_champ(1);
                    snprintf(line, sizeof(line), "seasontest: season created; championship reads fuel %g tyres %g flags %g, QUICK fuel %g",
                             settings_value("Fuel Consumption Multiplier", -1), settings_value("Tire Wear Multiplier", -1),
                             settings_value("Flag Rules", -1), settings_value("QUICK Fuel Consumption Multiplier", -1));
                    settings_champ(0);
                    log_line(line);
                }
                if (g_auto.page[0] || g_navtest || g_mpu.on || g_auto.kiosk || g_matsurvey || g_partsurvey || theme_testing()) {
                    /* Hold the menus: no track is loaded. */
                    if (g_auto.frame > 40) theme_test_frame();
                    if (g_matsurvey && g_auto.frame >= 40 && !apps_material_survey(log_line, g_matsurvey_only)) {
                        log_line("matsurvey: the survey is done, the test ends");
                        plat_exit();
                    }
                    if (g_partsurvey && g_auto.frame >= 40 && !apps_part_survey(log_line, g_partsurvey_only)) {
                        log_line("partsurvey: the survey is done, the test ends");
                        plat_exit();
                    }
                    if (g_auto.frame == 30 && g_auto.page[0] && g_menushot_n && g_auto.veh[0] && !apps_test_vehicle(g_auto.veh))
                        log_line("autotest: veh not found in the series");
                    if (g_auto.frame == 35 && g_auto.page[0] && net_test_lan()) {
                        /* "mplan" with "page=MPLOBBY": the server list's LAN search, as the JOIN tab starts it. */
                        char dir[PATH_CAP];
                        net_profile_dir(dir, sizeof(dir));
                        net_options_load(dir);
                        net_lan_search();
                    }
                    if (g_auto.frame == 40 && g_auto.page[0]) autotest_open_pages(g_auto.page);
                    if (g_mpboxtest && g_auto.frame > 40) {
                        static char was[MENU_NAME];
                        static int since;
                        const char *name = nav_page() ? nav_page()->name : "";
                        if (!str_eq(was, name)) {
                            char line[160];
                            snprintf(line, sizeof(line), "mpboxtest: page %s (was %s)", name, was[0] ? was : "-");
                            log_line(line);
                            str_copy(was, sizeof(was), name);
                            since = g_auto.frame;
                            if (str_eq(name, "JOIN FAILURE PAGE")) join_failure_log();
                        }
                        if (str_eq(name, "MPLOBBY") && g_auto.frame - since == 120) nav_open("JOIN FAILURE PAGE");
                    }
                    if (g_auto.page[0]) vehs_frame(g_auto.frame);
                    if (g_auto.page[0] && g_auto.frame == 35 && g_test_skin[0]) {
                        char line[128];
                        snprintf(line, sizeof(line), "autotest: skin %s: %s", g_test_skin, apps_test_skin(g_test_skin) ? "picked" : "not found");
                        log_line(line);
                    }
                    if (g_auto.page[0]) menushots_frame(g_auto.frame);
                    if (g_auto.frame == 120 && g_auto.page[0]) {
                        char line[512];
                        apps_skin_line(line, sizeof(line));
                        log_line(line);
                    }
                } else if (g_auto.stage == 0 && g_auto.frame > 30 && g_studiotest) {
                    /* "studiotest": no drive; replaytest's second half at once (the REPLAY page, its first file in the
                       studio, the studio's buttons, the replay left), the file's track being the run's first load. */
                    g_replaytest = 1;
                    g_rt_t0 = thread_now_us() - 150000000ull;
                    g_auto.stage = 2;
                    log_line("studiotest: the first file of ReplayDir in the studio");
                } else if (g_auto.stage == 0 && g_seq.n && g_seq.hold && g_auto.frame < g_seq.hold) {
                    /* "seqmenu=F": the first menu held, its picture at the last frame. */
                    if (g_auto.frame == g_seq.hold - 1) {
                        glview_mem_log("seq, the menu before the first session");
                        seq_menu_shot();
                    }
                } else if (g_auto.stage == 0 && g_auto.frame > 30 && net_test_join()[0]) {
                    /* "mpjoin=": the join first, the server's track then (stage 10). */
                    mpjoin_frame(0);
                    g_auto.stage = 10;
                } else if (g_auto.stage == 10) {
                    int r = mpjoin_frame(1);
                    if (r > 0) {
                        req = APPS_REQ_LOAD_TRACK;
                        g_auto.stage = 1;
                    } else if (r < 0) {
                        g_auto.stage = 4;
                    }
                } else if (g_auto.stage == 0 && g_auto.frame > 30 && net_test_host() && apps_mp_folder_series()[0]) {
                    /* "mphost" with the profile's series only in a folder of Mods: no server (apps_mods_online) */
                    char line[300];
                    snprintf(line, sizeof(line), "mphost: no server: the series %s is a folder of Mods: %s", apps_mp_folder_series(), apps_message());
                    log_line(line);
                    g_auto.stage = 4;
                } else if (g_auto.stage == 0 && g_auto.frame > 30) {
                    /* A race needs a race weekend, not the test day of the practice mode. The weekend's field is
                       drawn below in this frame, in apps.c's mode: before 16 November (night) only the menus' mode was
                       set here, apps.c took it at the next frame, and a profile left in Testing (Settings Type 1, with
                       Private Test Day 1) drew the test day's empty field for the race ("ai 0" on Vita3K), then wrote
                       Settings Type 3 into the profile. Without "race" the run keeps the profile's mode: Testing with
                       Private Test Day 1 is the player alone, the game's rule (sub_472580, spec_seances 6.1). */
                    if (g_auto.race || g_sessiontest || net_test_host()) apps_test_game_mode(GAME_MODE_GRANDPRIX);
                    if (g_auto.testday) {
                        apps_test_game_mode(GAME_MODE_PRACTICE);
                        /* "testpriv" (port tool, the trailer's empty track): the private Test Day, the player alone. */
                        settings_test_value("Private Test Day", g_testpriv ? 1.0f : 0.0f);
                    }
                    if (g_auto.autocal) settings_test_value("Autocalibrate AI Mode", 1.0f);
                    if (g_auto.track[0] && !apps_pick_track(g_auto.track)) log_line("autotest: track not found");
                    if (g_auto.veh[0] && !apps_test_vehicle(g_auto.veh)) log_line("autotest: veh not found in the series");
                    if (g_auto.opponents >= 0) settings_test_value("QUICK Opponents", (float)g_auto.opponents);
                    int next = g_seq.n ? seq_next() : 1;
                    if (next == 2) {
                        /* a change of series: its menus held again before the load */
                        g_seq.menu_frames = 0;
                        g_auto.stage = 3;
                    } else if (next) {
                        req = APPS_REQ_LOAD_TRACK;
                        g_auto.stage = 1;
                    } else {
                        g_auto.stage = 4;
                    }
                } else if (g_auto.stage == 1 && race_active()) {
                    if (net_role() == NET_ROLE_CLIENT && net_server()) {
                        /* A client: the server's session (spec_multijoueur 8.1: the clients' session follows the
                           server's), then its ready message. */
                        net_client_loaded();
                    } else if (g_auto.race) {
                        int guard = 0;
                        while (!race_session_is_race() && guard++ < 10 && race_next_session()) {
                        }
                    } else {
                        int k;
                        for (k = 0; k < g_auto.session && !race_session_is_race() && race_next_session(); k++) {
                        }
                    }
                    if (net_test_host()) {
                        /* "mphost": the server opens on the session loaded (spec_multijoueur 3.4). */
                        char dir[PATH_CAP];
                        net_profile_dir(dir, sizeof(dir));
                        net_options_load(dir);
                        net_host_start();
                    }
                    if (g_auto.drive) race_start_drive();
                    log_line(race_session_name());
                    {
                        char line[512];
                        apps_skin_line(line, sizeof(line));
                        log_line(line);
                        if (race_pitbox_note()[0]) log_line(race_pitbox_note());
                        {
                            /* Each AI car's pit (PitGroup, spec_placement 3.9) as its PITBOXnn. */
                            char pits[700 + 40 * ai_count()];
                            size_t pn = (size_t)snprintf(pits, sizeof(pits), "pits:");
                            int k;
                            for (k = 0; k < ai_count() && pn < sizeof(pits); k++) {
                                AiDash d;
                                int pit = -1, place = 0;
                                const char *stem;
                                if (!ai_dash(k, &d) || !ai_pit_info(k, &pit, &place)) continue;
                                stem = strrchr(d.veh_file, '/');
                                pn += (size_t)snprintf(pits + pn, sizeof(pits) - pn, " %s->PITBOX%02d", stem ? stem + 1 : d.veh_file, pit + 1);
                            }
                            log_line(pits);
                        }
                        {
                            /* The garage of the player and of each car (spec_nombre_adversaires 3.3). */
                            char gar[200 + 48 * ai_count()];
                            if (ai_garage_line(gar, sizeof(gar))) log_line(gar);
                        }
                    }
                    g_auto.stage = 2;
                    g_seq.t0 = thread_now_us();
                } else if (g_auto.stage == 2 && g_seq.n && thread_now_us() - g_seq.t0 > (uint64_t)g_seq.secs * 1000000u) {
                    /* The session is left as the main menu's button leaves it. */
                    glview_mem_log("seq, before leaving the track");
                    log_line("seq: leaving the track");
                    run_code(&nav, "Check, then goto Main");
                    branch = 0;
                    g_seq.menu_frames = 0;
                    g_auto.stage = 3;
                } else if (g_auto.stage == 3) {
                    ++g_seq.menu_frames;
                    if (g_seq.hold && g_seq.menu_frames == g_seq.hold - 1) seq_menu_shot();
                    if (g_seq.menu_frames == (g_seq.hold ? g_seq.hold : 180)) {
                        int next;
                        glview_mem_log("seq, in the menu");
                        next = seq_next();
                        if (next == 2) {
                            g_seq.menu_frames = 0;
                        } else if (next) {
                            req = APPS_REQ_LOAD_TRACK;
                            g_auto.stage = 1;
                        } else {
                            g_auto.stage = 4;
                            if (g_seq.quit) {
                                log_line("seqquit: the last item's menu seen, the test ends");
                                plat_exit();
                            }
                        }
                    }
                } else if (g_auto.stage == 2) {
                    autotest_log();
                }
            }
        if (g_auto.to_monitor) {
            g_auto.to_monitor = 0;
            if (nav_open(PAGE_MONITOR)) branch = 0;
        }
        if (g_auto.on && g_auto.mon_cam_at > 0 && race_active() && !race_driving() && race_clock() >= g_auto.mon_cam_at) {
            char line[96];
            g_auto.mon_cam_at = 0;
            race_camera_press(g_auto.mon_cam);
            snprintf(line, sizeof(line), "moncam: the monitor's camera group %d pressed at %.2f s, view %s", g_auto.mon_cam, (double)race_clock(),
                     race_camera_name());
            log_line(line);
        }
        if (g_auto.on && g_auto.redrive_real_us && race_active() && !race_driving() && thread_now_us() >= g_auto.redrive_real_us) {
            char line[128];
            g_auto.redrive_real_us = 0;
            snprintf(line, sizeof(line), "redrive: the monitor's DRIVE pressed at %.2f s, the monitor's instant replay %s",
                     (double)race_clock(), race_instant_active() ? "playing" : "off");
            log_line(line);
            apps_test_drive();
        }
        if (g_auto.on && race_active() && !race_driving()) crewpics_frame();
        if (g_auto.on && g_auto.redrive_at > 0 && race_active() && !race_driving() && race_clock() >= g_auto.redrive_at) {
            char line[96];
            g_auto.redrive_at = 0;
            snprintf(line, sizeof(line), "redrive: the monitor's DRIVE pressed at %.2f s", (double)race_clock());
            log_line(line);
            apps_test_drive();
        }
        if (g_auto.on && g_auto.next_at > 0 && race_active() && !race_driving() && race_clock() >= g_auto.next_at) {
            /* "nextat", "crewnext": the monitor's NEXT SESSION (apps.c, race_next_session) */
            char line[128];
            float at = race_clock();
            int ok;
            g_auto.next_at = 0;
            ok = race_next_session();
            snprintf(line, sizeof(line), "nextat: the weekend's next session at %.2f s: %s", (double)at, ok ? "started" : "no more sessions");
            log_line(line);
        }
        if (g_auto.to_replay) {
            g_auto.to_replay = 0;
            run_code(&nav, "Check, then goto replay");
        }
        switch (req) {
        case APPS_REQ_LOAD_TRACK: {
            RaceWeekend weekend;
            if (g_auto.on && g_seq.seed_load) {
                char line[96];
                game_srand(g_seq.seed);
                snprintf(line, sizeof(line), "seedload: the game's generator seeded with %u before the load", g_seq.seed);
                log_line(line);
            }
            /* A folder of Mods (a mod being edited): its files as they are now, a MAS's directory checked again
               (modfs.h modfs_folders_fresh). */
            modfs_folders_fresh();
            apps_frame();
            /* The weekend's opponents first (DynMan::Init: the draw, or the season's entries). */
            apps_weekend_field();
            build_weekend(&weekend);
            /* The essentials first (GPU memory budget, glview.h): the HUD (read at each entry into a session, spec_hud
               1; before, it was read after the track and the cars, and a heavy mod left it no GPU memory: no HUD)
               and the rear view's target. A heavy track or car never leaves them without room. */
            char track_dir[PATH_CAP];
            int hud_ok, cat;
            /* The menu's pictures go first: the session's own pages (monitor, garage) load theirs back. */
            ui_release_pictures();
            /* The loading screen has no cursor (spec_pc_video 9.3); the monitor shows it again. */
            display_cursor_show(0);
            cat = glview_mem_category(GLM_ESSENTIAL);
            parent_of(apps_track_path(), track_dir, sizeof(track_dir));
            /* (the dedicated program shows no HUD) */
            hud_ok = ded_on() ? 1 : hud_load(root, track_dir, &library);
            cockpit_reserve_mirror();
            glview_mem_category(cat);
            if (race_load_screen(apps_track_path(), apps_vehicle_path(), &weekend)) {
                /* A scene's frames counted from here (Sky Update Frames, Shadow Updates; display.h); the game's counter made
                   again, hidden (vidstats.h). */
                display_scene_start();
                vidstats_scene_start();
                log_line(race_status());
                if (phys_load_notes()[0]) {
                    char notes[700];
                    snprintf(notes, sizeof(notes), "physics, reading notes: %s", phys_load_notes());
                    log_line(notes);
                }
                {
                    /* The player's collision feelers: read from the HDV or generated from the race model. */
                    char line[300];
                    const char *veh = apps_vehicle_path(), *slash = strrchr(veh, '/');
                    snprintf(line, sizeof(line), "physics, player %s: %s", slash ? slash + 1 : veh, phys_def_feelers_note(0));
                    log_line(line);
                }
                {
                    char line[2100];
                    snprintf(line, sizeof(line), "physics, player's upgrades: %s", phys_upgrade_note());
                    log_line(line);
                }
                glview_mem_log("after the track and its first session");
                if (!hud_ok) log_line("hud: rFHUD.mas or its font not found");
                if (nav_open(PAGE_MONITOR)) {
                    branch = 0;
                    status[0] = 0;
                }
                apps_set_message("");
                /* The multiplayer from its pages (spec_multijoueur 3.4, 3.5): the server opens on the track the rules
                   page's LOAD CIRCUIT loaded ("Starting Session..."); a client takes the server's session and says it
                   is ready. (The test words do the same in their own steps.) The dedicated server opens on the circuit
                   it loaded (dedicated.h ded_track_loaded: 1 opened, -1 its end). */
                int ded = ded_track_loaded(1);
                if (ded < 0) {
                    running = 0;
                } else if (!ded && apps_mp_take_host()) {
                    char dir[PATH_CAP];
                    net_profile_dir(dir, sizeof(dir));
                    net_options_load(dir);
                    /* The creation page's name, password and message of the day become Multiplayer.ini's (the game
                       edits those keys themselves): the server opens with them, keeping its password's key only. */
                    net_server_texts_set(textinput_text("TEXTINPUT_MULTIGAMENAME"), textinput_text("TEXTINPUT_MULTIGAMEPASSWORD"),
                                         textinput_text("TEXTINPUT_SERVERMOTD"));
                    textinput_set("TEXTINPUT_MULTIGAMEPASSWORD", "");
                    if (!net_host_start()) apps_set_message("The server cannot be opened");
                }
                /* (a test's join sends it from its own steps, except a join again: a driver back from the list, or on the
                   dedicated server's next circuit) */
                if (net_role() == NET_ROLE_CLIENT && net_server() && (!net_test_join()[0] || g_mpthenlist_on || g_rejoin.loading)) net_client_loaded();
                g_rejoin.loading = 0;
            } else {
                hud_unload();
                log_line(track_status());
                apps_set_message(track_status());
                /* The kiosk's launch without a track: what it set is put back. */
                if (g_kiosk_quick) kiosk_leave();
                if (ded_track_loaded(0) < 0) running = 0;
            }
            break;
        }
        case APPS_REQ_DRIVE:
            if (race_active()) {
                /* The menus leaving for a race of the championship: Championship.bik first (sub_4BC3B0, movie.h). */
                if (nav_game_mode() == GAME_MODE_CHAMPIONSHIP && race_session_is_race()) movie_championship_start();
                race_start_drive();
            }
            break;
        case APPS_REQ_PLAY_REPLAY: {
            /* PLAY REPLAY (sub_452240): the file's track and cars are loaded as a frozen session, then the frames. */
            char gdb[320], veh[320];
            int slots[REPLAY_SLOTS], n = 0, pslot = 0, ok = 0;
            if (apps_replay_prepare(gdb, sizeof(gdb), veh, sizeof(veh), &pslot, slots, REPLAY_SLOTS, &n)) {
                if (race_active()) race_unload();
                race_replay_mode(1);
                /* Each replayed vehicle with the levels its entry's upgrade code gives (sub_480A90). */
                apps_replay_upgrade_codes(log_line);
                apps_frame();
                ui_release_pictures();
                display_cursor_show(0);
                {
                    int cat = glview_mem_category(GLM_ESSENTIAL);
                    cockpit_reserve_mirror();
                    glview_mem_category(cat);
                }
                if (race_load_screen(gdb, veh, 0)) {
                    display_scene_start();
                    vidstats_scene_start();
                    ok = replay_file_open(root, apps_replay_path());
                    if (ok) race_replay_map(pslot, slots, n);
                    {
                        char line[2100];
                        int i;
                        snprintf(line, sizeof(line), "physics, player's upgrades: %s", phys_upgrade_note());
                        log_line(line);
                        /* Each replayed AI car's levels as its physics took them (its definition's code), and its entry's. */
                        for (i = 0; ok && i < ai_count(); i++) {
                            unsigned char c[8], e[8];
                            AiDash d;
                            int has = ai_replay_upgrade_code(i, e);
                            if (!ai_dash(i, &d) || !ai_upgrade_code(i, c)) continue;
                            snprintf(line, sizeof(line), "replay: AI %d %s: its physics' levels %02x%02x%02x%02x %02x%02x%02x%02x, its entry's %s%02x%02x%02x%02x %02x%02x%02x%02x", i,
                                     d.veh_file, c[0], c[1], c[2], c[3], c[4], c[5], c[6], c[7], has ? "" : "(none) ", has ? e[0] : 0, has ? e[1] : 0,
                                     has ? e[2] : 0, has ? e[3] : 0, has ? e[4] : 0, has ? e[5] : 0, has ? e[6] : 0, has ? e[7] : 0);
                            log_line(line);
                        }
                    }
                }
                if (!ok) {
                    race_unload();
                    race_replay_mode(0);
                }
            }
            {
                char line[400];
                snprintf(line, sizeof(line), "replay: %s %s (%s, %s)", ok ? "playing" : "cannot play", apps_replay_path(), gdb, veh);
                log_line(line);
            }
            if (ok) {
                nav_set_game_mode(GAME_MODE_REPLAY);
                if (nav_open("REPLAY STUDIO PAGE")) branch = 0;
                apps_set_message("");
            } else {
                apps_set_message("Replay could not be loaded");
            }
            break;
        }
        default:
            break;
        }
        }
        /* Entering or leaving a session: the page shown becomes the first of the history (Circle never crosses it). */
        if (!!race_active() != session_was) {
            session_was = !!race_active();
            /* The emergency reserve of the heap is taken again when a load had to give it back. */
            mem_reserve(MEM_RESERVE);
            nav_root();
            /* Back in the menus: a vehicle the player may not drive gives way ("Reverted to ..."). */
            if (!session_was) apps_menus_entered();
            /* Back in the menus' loop the kiosk's launch and its counter start again (sub_5BCB70). */
            if (!session_was) {
                kiosk_set_launched(0);
                kiosk_idle_reset();
            }
        }
        layer = nav_layer();
        page = nav_page();
        navbar_place(layer, branch);
        apps_set_game_mode(nav_game_mode());
        page_shown_check();

        {
            uint64_t t0 = thread_now_us();
            apps_frame();
            menu_perf_frame(thread_now_us() - t0);
        }
        {
            /* The session at the monitor: the steps of 1/60 s of the game's clock, as in the car (frame_clock: the real
               time times the time scale, 0.5 s a frame at most), none while paused. A session's first frame starts the
               clock (no catch-up of its load). */
            static int was_active;
            float scale = race_frame_scale();
            int steps = 0;
            g_off_drive = 1;
            sim_workers_set((int)port_value(PORT_SIMULATION_WORKERS));
            tyre_lanes_set();
            if (!textinput_active()) studio_keys();
            if (race_active() && !was_active) g_drive_paused = 1;
            was_active = race_active();
            if (race_active() && !race_driving()) {
                uint64_t t0;
                float left = 0;
                steps = frame_clock(scale, 0, 0, 0, &left);
                /* The vehicles drawn at the frame's game clock (sub_5A6500), at the monitor as in the car: the time the
                   frame leaves unstepped. Until 18 November 2026 the monitor kept the lead of the last driving frame. */
                race_set_display_lead(left);
                t0 = thread_now_us();
                race_idle(steps, scale > 0);
                step_cost(thread_now_us() - t0, steps);
                g_menu_steps_us += thread_now_us() - t0;
                g_clock_steps += steps;
            } else {
                race_idle(0, scale > 0);
            }
            clocktest_frame();
            /* The session's notes made at the monitor (the AI's switches and the reloads, the start's phases, the
               relocations, the messages), written now: until 18 November 2026 they waited for the next driving frame,
               the next session's if the player left from the monitor, and a log read them in the wrong session. */
            if (race_active() && !race_driving()) race_simlog_take(log_line);
        }
        /* The watched car's cockpit gauges and mirror render before the frame (none in the dedicated program). */
        if (race_monitor_visible() && !ded_on()) race_offscreen();
        /* The studio's clip pictures asked for by the last frame's timeline, before the frame's views (sub_543690). */
        race_studio_thumbs_exec();
        /* A menu theme's pictures at other sizes (test word "themesizes"). */
        theme_offscreen();
        g_tick++;
        {
            /* The texture cache's line on the car loads just made (written once they are over). */
            char line[400];
            if (texcache_take_line(line, sizeof(line))) log_line(line);
        }
        if (!str_eq(spin_logged, spin_status())) {
            str_copy(spin_logged, sizeof(spin_logged), spin_status());
            if (spin_logged[0]) {
                log_line(spin_logged);
            }
        }
        /* The dedicated program draws nothing. */
        if (ded_on()) continue;
        glview_begin();
        /* The whole surface cleared under menus narrower than it (the game's zone in a band or a third). */
        display_menu_frame();
        g_cam_x = -1;
        /* A menu theme draws the page, the monitor and its boxes (theme.h); stopped, the game's menus draw again. */
        themed = theme_active() && !bare_display(page) && theme_draw();
        if (!themed) {
            /* A dialog (Layer="Modal") is drawn over the page it was opened from, which neither lights up nor takes
               presses meanwhile. */
            Layer *under_layer = 0;
            const Page *under = nav_under(&under_layer);
            const Gizmo *bare = bare_display(page);
            if (bare) {
                draw_gizmo(bare, -1000, -1000, 0);
                vidstats_frame();
                display_limit();
                glview_swap();
                continue;
            }
            if (under) {
                navbar_place(under_layer, branch);
                draw_page(under_layer, under, -1000, -1000, branch);
                if (race_monitor_visible()) draw_cam_buttons(-1000, -1000);
                g_cam_x = -1;
            }
            draw_page(layer, page, cursor_x, cursor_y, branch);
            if (!under && race_monitor_visible()) draw_cam_buttons(cursor_x, cursor_y);
            apps_drag_draw(cursor_x, cursor_y);
        }
        if (!themed) {
            /* The help line: the port's band (~Help Band), else the game's GENERIC_TOOLTIPGIZMO widgets; the port's own
               messages keep the band. */
            int band = port_on(PORT_HELP_BAND);
            /* (the port's own messages and status in the game's language, porttext.h; the game's through its dictionary) */
            const char *line = status[0] ? port_ui_tr(status) : apps_message()[0] ? port_ui_tr(apps_message()) : band ? hover_tooltip(layer, page, cursor_x, cursor_y) : "";
            int shown = 0;
            if (!band && !line[0]) draw_help_gizmos(layer, page, hover_widget(layer, page, cursor_x, cursor_y));
            for (i = 0; i < layer->gizmo_count && !status[0]; i++) {
                shown |= str_eq(layer->gizmos[i].kind, "APP_TEXTVALUE_GAMEMESSAGE") && apps_message()[0];
            }
            if (line[0] && !shown) {
                ui_rect(0, 577, 800, 23, RGBA8(0, 0, 0, 170));
                ui_text_box("12fonttest", 8, 577, 784, 23, 'l', status[0] || apps_message()[0] ? RGBA8(255, 170, 40, 255) : 0, line);
            }
        }
        if (!themed) tooltip_draw();
        textinput_draw();
        if (!themed) dlbox_draw(cursor_x, cursor_y);
        /* The port's own controls of steps 3 and 4 (the creation page's boxes, the vote page's REPLAY) are not in the themes'
           page model yet: drawn over a theme too, so that a themed page keeps every function. */
        mpcreate_boxes(g_cb_click, cursor_x, cursor_y);
        vote_replay_button(g_cb_click, cursor_x, cursor_y);
        if (g_porttexts == 1) {
            g_porttexts = 2;
            port_texts_check(ui_text_width, log_line);
        }
        g_cb_click = 0;
        mplobby_line();
        menu_fps_draw();
        ui_to_screen((float)cursor_x, (float)cursor_y, &sx, &sy);
        /* A PC's gamepad pointing: the game's own cursor taken to the menus' cursor (display.h); the port's cross only
           where the system's pointer cannot be moved (no focus, a test's mouse). */
        if (themed && !port_on(PORT_DRAWN_CURSOR) && !pad_points) {
            /* the system's pointer (a theme may hide it, sys.cursor) */
        } else if (port_on(PORT_DRAWN_CURSOR) || (pad_points && !display_pad_cursor((int)(sx + 0.5f), (int)(sy + 0.5f)))) {
            /* The port's cross at the menus' cursor (the console has no system pointer; port choice ~Drawn Cursor). */
            glview_rect(sx - 6, sy - 1, 12, 2, RGBA8(255, 180, 40, 255));
            glview_rect(sx - 1, sy - 6, 2, 12, RGBA8(255, 180, 40, 255));
        }
        /* The game's frame counter and gauge (Ctrl+F, vidstats.h), then Max Framerate, just before the frame is presented
           (display.h). */
        vidstats_frame();
        trace_stage('c');
        {
            uint64_t t0 = thread_now_us();
            display_limit();
            glview_swap();
            g_menu_swap_us += thread_now_us() - t0;
        }
        trace_stage('d');
        glview_heap_watch("in a menu frame");
    }

    TRACE(2, "Entered leave()");
    theme_shutdown();
    /* A session still loaded is left as the game leaves it when it closes (DynMan::Post: the weekend's gains). */
    if (race_active()) leave_session();
    /* the multiplayer's session closed and the router's ports given back before the program ends */
    net_shutdown();
    apps_exit_save();
    race_unload();
    sound_shutdown();
    ui_shutdown();
    movie_set_library(0);
    mas_free(&library);
    menu_free(&menu);
    spin_shutdown();
    glview_shutdown();
    plat_exit();
    return 0;
}
