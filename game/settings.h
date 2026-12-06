/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>

#define SEASON_KEYS 26

typedef enum SettingType {
    SET_LIST,
    SET_RANGE,
    SET_SLIDER,
    SET_CHECK,
    SET_TIME,
} SettingType;

/* One option widget of the menus, stored under its player-file key (the PLR, the controller file named by
   "Current Control File", or a championship season key). min/max/step are the widget's range; def is the value
   the game registers for a missing key. fallback, when set, is read before def (a season key falls back on the
   QUICK value of the player file). */
typedef struct SettingDef {
    const char *kind;
    const char *key;
    SettingType type;
    const char *labels;
    float min, max, step;
    float def;
    const char *format;
    const char *fallback;
    /* A slider (SET_SLIDER): its class's range when it is not the key's (slider_min < slider_max), and its class's
       rules (SLIDER_*). */
    float slider_min, slider_max;
    int slider;
} SettingDef;

/* The slider classes' own rules (spec_pages_osc 1.5): SLIDER_INT an integer value (its arrows step it by one, the value
   of a pixel rounded); SLIDER_KEEP its pixel kept when the page is shown again (the class's refresh does not set it
   back to 0); the text "%d%%" of the value x 100 cut towards zero (SLIDER_CUT), of the share of the range x 100 cut
   towards zero (SLIDER_SHARE), of 5 x the notch on 41 notches over the range, the value held on its notch
   (SLIDER_NOTCH); otherwise "%d%%" of the value x 100 + 0.5 (an integer: of the value); SLIDER_NO_ARROWS: the class
   has no arrow keys (the port's pad moves it by one pixel). */
enum { SLIDER_INT = 1, SLIDER_KEEP = 2, SLIDER_CUT = 4, SLIDER_SHARE = 8, SLIDER_NOTCH = 16, SLIDER_NO_ARROWS = 32 };

/* Loads UserData/<player>/<player>.plr, the controller file it names, then rfvita_options.ini (the port's own
   saves, which win). Keys written by older builds under port-only names are renamed to the game's keys. */
void settings_load(const char *root, const char *player);
/* The rules page's server options (the allowed aids, Forced Driving View) are Multiplayer.ini's, not the player file's
   (spec_multijoueur 2): their spinners read get(key, default) and write set(key, value) (net.c: the profile's
   Multiplayer.ini, written at once as the game writes it with the profile). */
void settings_on_mp_file(float (*get)(const char *key, float fallback), void (*set)(const char *key, float value));
/* Writes rfvita_options.ini with the values changed in the menus or already in that file; the PLR is never
   rewritten. */
void settings_save(void);
/* Unknown sliders and checkboxes get a generic entry keyed by their gizmo name. */
const SettingDef *settings_find(const char *kind);
float settings_get(const SettingDef *def);
/* An option covered by a preset of BASIC PAGE (Difficulty, Basic Rules, Basic Display...) sets that preset back to
   Custom (0). */
void settings_set(const SettingDef *def, float value);
/* The arrows. On a preset spinner the value stays in 1..n (never Custom) and Difficulty / Basic Rules rewrite their
   options (spec_menus_seance_options 6.1). */
void settings_step(const SettingDef *def, int dir);
/* The DISPLAY preset (Basic Display) written again with its kept value, as the game does at every frame its spinner is
   drawn (sub_4DACA0 -> sub_458600, spec_affichage_restes 3): Basic .. Ultra their keys, Auto by its rule from
   Config.ini's ObjDetail and TexDetail. Saved only when a key changed. */
void settings_display_preset_frame(int obj_detail, int tex_detail);
/* Test word "presettest" (autotest.txt): the DISPLAY preset's keys for each level, Auto for several Config.ini pairs. */
void settings_display_preset_test(void (*log)(const char *line));
/* A profile just made (sub_4EB2B0 -> sub_459800): DISPLAY other than Custom becomes Ultra, then Difficulty, Basic
   Rules, DISPLAY and Basic Audio are written again with their kept values. */
void settings_new_profile_presets(int obj_detail, int tex_detail);
float settings_fraction(const SettingDef *def);
void settings_set_fraction(const SettingDef *def, float t);
void settings_text(const SettingDef *def, char *out, size_t cap);
/* A slider's range: its class's (slider_min, slider_max) when given, else the key's. */
void settings_slider_range(const SettingDef *def, float *lo, float *hi);
/* A slider's value put on its pixel by the widget itself (its first frame, spec_pages_osc 1.5): stored and saved as the
   game writes it, without the rules of a change by hand (a preset back to Custom, the axes' lock). */
void settings_slider_snap(const SettingDef *def, float value);
/* A missing key falls back on "QUICK <key>" (the single-player value of a per-mode option), then on fallback.
   A gizmo name (APP_SLIDER_...) returns that widget's value in percent, for callers written before the widget
   had its real key. */
float settings_value(const char *key, float fallback);
/* The PLR's Pitcrew Detail as the crews and the grid's hostesses read it: 2 with ~Pit Crew Full Detail (port.h), else
   the player's value (0..2). */
int settings_pitcrew_detail(void);
/* The levels Texture Detail skips in the maps a scene creates (spec_materiaux_textures 4): 3 - the level. The PLR
   takes 0..4 (the menu 0..3): at 4 the game's skip is -1, which its loop never counts down to 0, so each map is
   halved down to 16 pixels a side or one level: SETTINGS_SKIP_ALL, more halvings than any map has. */
#define SETTINGS_SKIP_ALL 32
int settings_texture_skip(void);
void settings_limit(const char *key, float max);
/* A lower bound of the game's for an option (the championship's Min Championship Opponents): settings_get gives at
   least it, before the upper bound (settings_limit) is applied. */
void settings_floor(const char *key, float min);
/* A player-file number the game changes while driving (HUD keys, Realtime Splits, Standings Func): kept in
   rfvita_options.ini like a menu change. */
void settings_put(const char *key, float value);
/* The same, kept in memory only: a number changed at every frame (the seat and mirror commands); settings_save writes
   the file once. */
void settings_store(const char *key, float value);
/* A port choice the port itself changes in play (port.h's key: "~Drone Speed", the drone camera's wheel), kept in the
   profile's rfvita_options.ini as a player's own line of it, written at once. Any other key: nothing. */
void settings_put_port(const char *key, float value);
/* The items of CONTROLS (Basic Controls), "Custom|Keyboard|<controller 1>|<controller 2>" on the game's path of
   controls.c; 0 the Vita's "Custom|PS Vita". */
void settings_basic_labels(const char *labels);
/* The drivers' spinners of the player's car (sub_4DBF60): its n drivers' names (4 at most). */
void settings_driver_labels(const char (*names)[64], int n);
/* Championship (spec_reglages E.3). The 26 per-mode options of the career file's season block (GAMEOPT_*, RACECOND_*,
   MECHFAIL_rate) are the championship's values: filled from the current season when the career is read (a key the
   season lacks, or no season, gives the game's value for a new season), changed by the championship option page,
   never written to rfvita_options.ini: the hook (career save) is called instead. With settings_champ(1) the race
   reads them for the bare option names (settings_value("Flag Rules") ...) instead of the QUICK values. */
void settings_champ(int on);
int settings_is_champ(void);
/* Multiplayer (game mode 5): the bare option names read the profile's MULTI values (the player file's "MULTI Flag Rules"
   ...), as the game's current values are copied from the mode's (spec_reglages E.1); off, the QUICK ones. */
void settings_multi(int on);
const char *settings_season_key(int index, int *real);
float settings_season_value(int index);
float settings_season_default(int index);
void settings_season_fill(const float *values, const unsigned char *have);
void settings_on_season_change(void (*fn)(void));
/* Quoted text values of the player file (Helmet, Nationality, ...). */
const char *settings_string(const char *key, const char *fallback);
void settings_set_string(const char *key, const char *value);
/* Port tool (test words): a value in use for this run only, never saved. */
void settings_test_value(const char *key, float value);
/* A key's own value as read or set (no mode's value in its place), NAN when it has none: what settings_test_value
   changed is put back with it (the multiplayer's server rules, net.c). */
float settings_raw(const char *key);
/* The force feedback strength slider (APP_SLIDER_FORCEFEEDBACKSTRENGTH, -1..1; spec_pc_entrees 18): its value, the
   page's own (never saved), under this key. _load at the page's entry: FFB Gain with the sign of FFB steer force input
   max. _apply each frame it is shown and when it moves: FFB Gain, the sign of input max and that of FFB rumble strip
   pull factor from it, the changed keys saved to the controller file. */
#define SETTINGS_FFB_STRENGTH "~FFB Strength Slider"
void settings_ffb_strength_load(void);
void settings_ffb_strength_apply(void);
/* The controller file's keys (Axis ..., Keyboard ..., FFB ..., Speed Sensitive Steering, Basic Controls...) set in the
   menus go to the path's controller file, as the game writes them there, not to rfvita_options.ini: settings_save hands
   them to this hook (controls.c), which writes that file and returns 1, or 0 when it cannot now (they then stay in
   rfvita_options.ini). The hook reads them with settings_controller_next (*it from 0: each key waiting and its value). */
void settings_on_controller_save(int (*fn)(const char *player));
int settings_controller_next(int *it, const char **key, float *value);
/* Keys waiting for the controller file (set before its path was known, or left in rfvita_options.ini by older builds):
   saved now. */
void settings_controller_flush(void);
