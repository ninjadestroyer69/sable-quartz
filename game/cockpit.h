/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "glview.h"
#include "gmt.h"
#include "hud.h"
#include "race.h"

/* Cockpit instruments from the VEH's cockpitinfo file: analog gauges and digital readouts composited into
   their background texture, LED materials switched between their 00 (off) and 01 (on) frames, and the scene's
   texture MIRROR fed by the rear view. */

typedef struct CockpitValues {
    float speed;                /* m/s */
    float rpm;
    float rev_limit, rev_logic; /* rpm */
    float water_c, oil_c;       /* engine temperatures, deg C */
    float oil_kpa, fuel_kpa;
    float fuel_frac;            /* 0..1 of the tank */
    int powered;                /* electrics on (spec_lcd_tableau 3.1): the player's ignition, an AI car's engine running,
                                   rpm > 0 in a replay; off leaves the readouts on their background, every LED at frame 0 */
    int status_leds;            /* the status LEDs are run (the player, or an AI car on page 0, 1 or 6) */
    int place_laps;             /* the place and laps readouts are written (not in a replay) */
    int pit_lights;             /* pit request lit (pit state 1..3): LEDPSY; LEDPSR never lights (sub_5668A0) */
    /* The status LEDs' rules (sub_5668A0, spec_aiguilles 5.3): LEDSL blinks while the engine overheats (sub_4B8CC0), LEDLF
       while the fuel is low (sub_4B8D30), LEDFR blinks for a disqualified car (2) or is lit with a stop/go or
       drive-through owed (1), LEDFY as the yellow icon (sub_4B60D0, its blinking resolved), LEDFB the blue flag. */
    int overheat, fuel_low, led_fr, led_fy, flag_blue;
    /* The RPM LEDs chase (sub_4B80B0): the watched car is the player's and its launch control is not off. */
    int chaser;
    float clock;                /* seconds, for blinking */
    int gear;                   /* -1 reverse, 0 neutral */
    int place, vehicles;
    int lap, laps;              /* laps completed; total 0 when the session has no lap limit */
} CockpitValues;

/* Car archives for the cockpit's textures and fonts: a decoded texture with its size, or the raw file bytes. */
typedef struct CockpitIo {
    GlTex (*load)(const char *name, void *ctx);
    int (*read)(const char *name, uint8_t **data, size_t *size, void *ctx);
    void *ctx;
} CockpitIo;

void cockpit_reset(void);
void cockpit_parse(const char *text);
/* Sets of instruments, one per cockpit model (the game: each vehicle its own; spec_lcd_tableau 11): set 0 is the
   player's car's. cockpit_set_new makes an empty set current (an opponent model's cockpit info and materials then go
   into it; 0 when none is left: the caller keeps the player's); cockpit_set_use makes a set current (the watched car's,
   before cockpit_update / cockpit_lcd / cockpit_render; an unknown set is set 0); cockpit_set_free lets one go (its
   faces and pictures). The handles of cockpit_bind name their set: cockpit_texture, cockpit_frame, cockpit_needles work
   whatever set is current. The rear view and the eye point stay the player's. */
int cockpit_set_new(void);
void cockpit_set_use(int set);
int cockpit_set_current(void);
void cockpit_set_free(int set);

/* Called for each material of the car's meshes; non-zero is a handle for cockpit_texture / cockpit_frame. target is the
   render-target bit (0x2) of the material's first stage: the first material that loads a texture decides whether it is a
   target, and a readout's background must be one (spec_aiguilles 1.1, spec_lcd_tableau 1.2). */
int cockpit_bind(const char *material, const char *texture, int target, const CockpitIo *io);
/* The texture a bound material draws with now (tex when it has none of its own). Called when the material is drawn: a
   face is redrawn while it is seen (see cockpit_render). */
unsigned cockpit_texture(int handle, unsigned tex);
/* LED frame, 0 off or 1 on; -1 when the handle is not an LED. */
int cockpit_frame(int handle);
int cockpit_is_mirror(int handle);

void cockpit_update(const CockpitValues *v);
/* The cockpit's LCD this frame (spec_lcd_tableau 3, 4): empty (its background), the page, or the page's "N/A" text for a
   watched AI car. The page's texts come from hud.c, the pit menu's lines from race.c, the damage picture's quads from
   hud.c. */
enum { LCD_EMPTY, LCD_PAGE, LCD_NA };
typedef struct CockpitLcd {
    int mode;
    int page;
    HudPageText text;
    RacePitLine pit[28];
    int pit_n, pit_sel;
    /* Page 3: the damage picture's serial (hud_damage_picture), 0 without it. */
    unsigned dmg_serial;
} CockpitLcd;
/* 1 when a LCD is bound and will be redrawn this frame (inside: the cockpit camera; otherwise only when its mesh was
   drawn last frame): the caller builds CockpitLcd only then. */
int cockpit_lcd_wanted(int inside);
void cockpit_lcd(const CockpitLcd *lcd);
/* Redraws the faces whose picture changed, each frame outside any scene. inside: the cockpit camera, where every face is
   seen; in another camera a face is redrawn only if its mesh was drawn last frame (a port choice, the picture is the
   same as the game's, which redraws every frame for any camera). */
void cockpit_render(int inside);
/* Emulator tests: the LCD's picture as a 32-bit TGA (CPU faces only), and its texts with their pixels for the log. */
int cockpit_lcd_dump(const char *path);
int cockpit_lcd_trace(char *out, size_t cap);
/* One line for the log: the displays bound for this car (readouts, LCD, their font, scale and size). */
int cockpit_report(char *out, size_t cap);

/* A gauge handle (the dial material). The face texture stays the settled background. */
int cockpit_is_gauge(int handle);
/* ~Lit Instruments (spin.c lit_class): a handle of a face the port draws into (a gauge's dial, whatever the name that
   found it, a readout, the LCD); cockpit_names, a material the current set's cockpit info names as an instrument though
   it is not bound (a gauge's Background texture, given or the game's default and fallbacks, a readout's Background
   material: their file's picture). */
int cockpit_is_face(int handle);
int cockpit_names(const char *material, const char *texture);
/* Peak needle, then the value needle. uv[] is the dial texture coordinate of each corner
   (v down from the top), in the order (0,0), (1,0), (1,1), (0,1) of the needle bitmap. */
typedef struct CockpitNeedle {
    unsigned tex;
    float uv[4][2];
} CockpitNeedle;
int cockpit_needles(int handle, CockpitNeedle *out, int cap);

/* The rear view's texture (spec_retros_cockpit 1.8): not a material's name but the scene's one texture of base name
   MIRROR, made by the first drawn stage that names it in the load's order (the track, then the cars, the player's
   first). cockpit_mirror_scene: a scene's load starts (track.c), nothing made; cockpit_mirror_view: its SCN has the
   REARVIEW view; cockpit_mirror_note: a material of a GMT just read (its drawn level's stages), with the reader of its
   files; cockpit_mirror_stage: 1 when a stage takes that texture (a part drawing it binds cockpit_bind_mirror, whatever
   car it belongs to). cockpit_mirror_drawing: the rear view is being drawn into its map (track.c, each view);
   cockpit_mirror_shown: what a part drawing that texture shows instead of its file's picture tex. */
void cockpit_mirror_scene(void);
void cockpit_mirror_view(void);
void cockpit_mirror_note(const GmtMaterial *m, const CockpitIo *io);
int cockpit_mirror_stage(const GmtStage *g);
int cockpit_bind_mirror(void);
void cockpit_mirror_drawing(int on);
unsigned cockpit_mirror_shown(unsigned tex);
/* The rear view exists (the texture MIRROR.BMP a render target and the REARVIEW view, sub_43A380): 1, with the render
   target and the car-space mirror position of the player's cockpit info. */
int cockpit_mirror(GlTarget **target, float pos[3]);
/* The rear view exists; cockpit_mirror_clear: its picture cleared once (Rearview turned off, the game's rule: then no
   longer drawn). Main thread, at the drawing. */
int cockpit_has_mirror(void);
void cockpit_mirror_clear(void);
/* g7 (spec_retros_cockpit 1.1, 2): the rear view switched off asks for the game's fill of its map, drawn by
   cockpit_mirror_fill outside any scene (also due when the map is made); cockpit_mirror_tex is the map (0 without). */
void cockpit_mirror_off(void);
void cockpit_mirror_fill(void);
unsigned cockpit_mirror_tex(void);
/* Makes the rear view's target before a track and its cars are loaded (it is then never short of GPU memory). */
void cockpit_reserve_mirror(void);
void cockpit_eyepoint(float out[3]);
