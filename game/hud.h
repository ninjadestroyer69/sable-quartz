/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "mas.h"

#include <stdint.h>

/* The driving HUD of rFactor (behaviour notes: docs/specs/spec_hud.md): stats bar, tachometer, the seven MFD
   pages, the flag icons, the message centre and the progress-bar "Automap", drawn from the player's rFHUD.mas and
   UIfont.mas over the race view. Positions are fractions of the HUD zone, which Config.ini WidescreenUI sets. */

/* At each entry into a session, as the game does (OnScreen::Init). root is the game folder, track_dir the folder of
   the GDB, ui_lib the menu's MAS library (UIfont.mas). Returns 1 when the HUD art was found. */
int hud_load(const char *root, const char *track_dir, const MasLibrary *ui_lib);
void hud_unload(void);
int hud_loaded(void);

/* Message centre (sub_4B5960): kept when level <= Message Center Detail; level 1 red, 2 yellow, otherwise white.
   5 s each, four lines shown. A message given a key replaces the one with the same key (the pit timer). */
void hud_message(const char *text, int level);
void hud_message_keyed(const char *key, const char *text, int level);
/* Removes a message by its text (Pitstop Requested / Unrequested take the other one out). */
void hud_message_remove(const char *text);
/* Removes the messages that contain this text (sub_4B4A30 with its search flag, spec_commandes 1.6: "Speed Limiter:",
   "Brake Bias (F:R)", "Engine Boost:", "Seat Position:", "Mirror Position:", ...). */
void hud_message_remove_containing(const char *part);
/* 1 while a message of exactly this text is in the centre (test lines). */
int hud_message_find(const char *text);
void hud_clear_messages(void);

/* One frame of HUD commands, from the controller file. page_key: -1, or the MFD page of a direct page command
   (Standard Display 0 ... Standings Display 1, see hud.c). page_step: the port's long press on Pit Menu Dec / Inc,
   -1 previous page, +1 next page. */
typedef struct HudInput {
    int display_mode;
    int toggle_stats, toggle_tach, toggle_mfd;
    int page_key;
    int page_step;
    int menu_up, menu_down, menu_inc, menu_dec;
    /* Display Vehicle Labels and Toggle Overlays (spec_commandes 12.1, 12.2): the player file's Display Vehicle Labels
       (single-player bit 1) and Broadcast Overlay turned over. */
    int toggle_labels, toggle_overlays;
} HudInput;

/* Each driving frame: commands, timers and drawing. visible is the camera's verdict (Allow HUD in cockpit, Any Camera
   HUD); icons, messages and the Automap are drawn whatever it says. screen_w/h are the frame's pixels. */
void hud_frame(const HudInput *in, float dt, int visible, float screen_w, float screen_h);

/* The menu of Escape in the car (spec_menus_seance_options 2.9): centred on the screen, one line per choice in the HUD's
   font, the line picked lit. Nothing without HUDTEXTURE.TGA, as the game (the pointer then picks nothing either). */
void hud_exit_menu(const char *const *labels, int n, int sel, float screen_w, float screen_h);
/* The line of that box under the point (pixels of the screen), -1 for none: the band its line picked lights. */
int hud_exit_menu_line(const char *const *labels, int n, float screen_w, float screen_h, float px, float py);

/* MFD page (0 standard, 1 standings, 2 pit, 3 vehicle status, 4 driving aids, 5 extra info, 6 race info). The cockpit's
   LCD shows the same page (spec_lcd_tableau 2.1): there is no page of its own. */
int hud_page(void);
/* The Display Mode command (sub_4B9B00): the next page that LCD Display Modes allows. Emulator tests at the monitor. */
void hud_display_mode(void);

/* ---------- Texts of the MFD pages, shared by the HUD and the cockpit's LCD (spec_lcd_tableau 4, spec_hud 7) ----------
   The same functions write the labels, values and formats for both displays; each one places them its own way. */
struct RaceHud;
typedef struct HudLine {
    char label[48];
    char value[48];
} HudLine;
typedef struct HudStandRow {
    char place[8];
    char name[48]; /* not cut, without its colon: each display cuts it to its own width */
    char value[24];
    int watched;   /* the watched car's row */
} HudStandRow;
typedef struct HudPageText {
    int page;
    /* Pages 0, 3, 5 and 6: label / value pairs. Page 0: CURRENT, line 2, line 3, line 4 (name in name); page 3: FUEL,
       PIT; page 5: RPM, WATER, OIL, BRAKES, front left | right, rear left | right; page 6: CLOCK, LEADER, LDR LAPS,
       the time. */
    int lines;
    HudLine line[6];
    char name[48];        /* page 0: the name of line 5 */
    int rows;             /* page 1: the standings window */
    HudStandRow row[5];
    char tyre[4][16];     /* page 3: tyre temperatures FL, FR, RL, RR */
    unsigned aid_tint[12]; /* page 4: ARGB tint of each icon, in the icons' order */
} HudPageText;
/* The texts of page `page` for the watched car: ai -1 the player, else that AI car; h is that car's RaceHud
   (race_hud_car). Page 2 is race_pit_lines. The standings window (Standings Func, scroll, auto-scroll) is the HUD's. */
void hud_page_text(int page, const struct RaceHud *h, int ai, HudPageText *out);

/* The damage picture of page 3 (HUDDAMAGEBKGD, spec_hud 7.4), composed as the game composes it (DAMAGE_13 with the tyres,
   then the part layers tinted by their state) from the car's RaceHud and the player's tyre zones (deg C): its texture
   (0 without the art), its RGBA pixels, its size and a serial that changes with the picture. */
unsigned hud_damage_picture(const struct RaceHud *hd, const float zone[4][3], const uint8_t **px, int *w, int *h, unsigned *serial);

/* The HUD's art for the cockpit's LCD: HUD_ART_ATLAS (HUDTEXTURE.TGA) or HUD_ART_DAMAGE + n (DAMAGE_n.TGA). Returns the
   GL texture (0 none) with its size; px, when given, receives its RGBA pixels, decoded at the first request and kept
   until hud_unload (the CPU path of the cockpit's faces). hud_art_serial changes at each hud_load. */
enum { HUD_ART_ATLAS = 0, HUD_ART_DAMAGE = 1, HUD_ART_COUNT = 15 };
/* hud_art(HUD_ART_PICTURE): the damage picture as last composed (hud_damage_picture). */
#define HUD_ART_PICTURE HUD_ART_COUNT
unsigned hud_art(int which, const uint8_t **px, int *w, int *h);
unsigned hud_art_serial(void);
/* The glyph of byte c in an ISI font sheet of `glyphs` glyphs (cell c - 32, no code page: the sheets are in the code
   page 850 order), -1 none. */
int hud_glyph(unsigned char c, int glyphs);
/* Origin of the HUD zone on the screen (spec_hud 2): the LCD's standings add it (spec_lcd_tableau 1.3). */
void hud_zone_origin(float *x, float *y);
/* Automatic Pit Menu (sub_519570): event 0 the car entered the pit lane, 1 it asked for a stop. */
void hud_pit_event(int request);
/* Leaving the pit lane: the MFD forced open by the automatic pit menu hides again (sub_5195F0). */
void hud_pit_exit(void);
