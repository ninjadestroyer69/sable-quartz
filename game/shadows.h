/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "gfx.h"

#include <stddef.h>

/*
 * The game's shadows (spec_ombres.md; PORTING "Shadows (the game's rule)").
 *
 * Every mesh declared ShadowCaster or ShadowObject in a scene (SCN) or a car (GEN) has a shadow map of its own: its
 * silhouette (alpha 1, or the alpha of its texture) seen from the sun, 5 000 m away along the light, in a small
 * texture of the size its line gives. The map is then projected on the receivers (ShadowReceiver=True), drawn again
 * black with alpha = coverage x strength, blended SRC_ALPHA / INV_SRC_ALPHA, in the main view only, before the last
 * transparent bucket. A fixed instance gives a fixed shadow, made once and again when the sun has moved (one frame in
 * Sky Update Frames, Shadow Updates maps a frame); a Moveable instance (a car, a cone) a moving one, made at every
 * frame it is seen. The PLR's Shadows: 1 fixed, 2 moving, 3 both, 4 both and the fixed shadows written DYNAMIC also
 * fall on the moveable receivers (the cars). A car's parts draw into the map of its body's shadow mesh, and a fixed
 * blot (the 5th value) is added under it, alone at night.
 *
 * track.c and spin.c read the keys and hold the meshes; this module holds the shadows of the scene, their maps (cells
 * of render targets), the sun's camera, the Shadow Cache, the updates' budget and the pass. race.c gives the cars of
 * the frame.
 */

/* What a caster's line says (ShadowCaster / ShadowObject = (mode, kind, w, h[, blot])). */
typedef struct ShadowSpec {
    int w, h;         /* the map's size as written (0: 64) */
    int texture;      /* kind TEXTURE: the alpha of the mesh's base map */
    int dynamic_mode; /* the word DYNAMIC: a fixed shadow that also falls on the moveable receivers with Shadows 4 */
    unsigned blot;    /* the fixed blot's texture, 0 none */
    float lod_out;    /* its mesh's LODOut, metres (0 or less: none) */
} ShadowSpec;

/* A shadow as its receivers see it in the pass of the view being drawn. */
typedef struct ShadowProj {
    int owner_car;        /* the car that casts it (spin_set_draw_id), -1000 for a shadow of the track */
    int mobile;           /* the moveable receivers take it too */
    float plane[6][4];    /* its volume, world space: n.p + d >= 0 inside */
    int blot, blur;       /* the program's variants */
    unsigned map;         /* the texture of its map's cell, 0: none (the blot alone, at night) */
    unsigned blot_tex;
    GfxShadowParams sp;   /* eye space of the view; dir[3] and the facing tests are set by the receiver's kind */
} ShadowProj;

/* ---- the scene ---- */

/* A track is being loaded: the PLR's Shadows, Shadow Blur, Shadow Cache and Texture Detail are read (the game reads
   them at the scene's load), the shadows of the scene before are forgotten. */
void shadows_scene_begin(void);
/* The scene is unloaded: maps freed. */
void shadows_scene_end(void);
/* The scene's Shadows (0..4) and the categories it allows (spec_ombres 1.2, 2.1): fixed shadows (bit 0x10000), moving
   shadows (0x20000), the moveable receivers (0x40000: Shadows 4). */
int shadows_level(void);
/* Port tool: "~Shadow Debug" of rfvita_options.ini (0): 1 the fixed receivers' tests off, 2 the whole volume of each
   shadow covered, 4 full strength. */
int shadows_debug(void);
void shadows_debug_overlay(void);
int shadows_fixed_allowed(void);
int shadows_moving_allowed(void);
int shadows_mobile_receivers(void);
/* 1 when a caster of an instance (moveable or not) gets its shadow. */
int shadows_category(int moveable);
/* A shadow of the track: tc the caster's number in track.c (track_shadow_caster_draw, track_shadow_caster_pose);
   centre and radius of its mesh's sphere, world space (a moving one: as loaded, track.c gives its pose each frame).
   Returns its id, -1 when the table is full. */
int shadows_add_track(int tc, int moving, const ShadowSpec *spec, const float centre[3], float radius);
/* The SCN's MaxShadowRange (350 m without the key) and the GDB's ShadowMinSunAngle as a sine (0.325 without). */
void shadows_set_range(float max_range);

/* ---- a frame ---- */

/* The cars of the frame's main view (race.c): each car drawn, with the sphere of its body's shadow mesh (world) and
   its axes (rot: column-major, as spin_draw_car; the blot lies along them). id: its receiver id (0 the player, 1 + i
   the AI i, -2 the safety car); index: what the draw callback is given back. */
void shadows_cars_begin(void);
void shadows_car(int index, int id, const ShadowSpec *spec, const float centre[3], float radius, const float rot[9]);

/* The maps of the frame, before the main view is opened (no pass may be open): eye of the main view, its LOD bias
   (track_lod_bias: 1 / m^2). Fixed maps within the budget, the moving ones seen. draw_car draws a car's casters into
   the bound cell (spin_shadow_draw_car through race.c), with shadows_light_view() as the view. Returns the maps
   drawn. */
typedef void (*ShadowsCarDraw)(int index, void *ctx);
int shadows_update(const float eye[3], float lod_bias, ShadowsCarDraw draw_car, void *ctx);
/* The view matrix (GL column-major) of the map being drawn. */
const float *shadows_light_view(void);

/* The pass of the main view (track.c, before the last transparent bucket): eye and view matrix of the scene. Returns
   the shadows projected. */
int shadows_view_pass(const float eye[3], const float view[16], float lod_bias);
/* A box (centre c, half extents e) or a sphere wholly outside one plane of the shadow's volume. */
int shadows_box_out(const ShadowProj *p, const float c[3], const float e[3]);
int shadows_sphere_out(const ShadowProj *p, const float c[3], float r);

/* 1 when the frame may have shadows on the cars (spin.c then keeps the receiving parts it draws). */
int shadows_cars_receive(void);

/* The showroom's shadow (spec_ombres 2.4; spin.c): a scene of its own with every shadow and the blur, whatever the PLR.
   shadows_room_begin opens the car's map (no pass may be open) with the light's camera for a caster's sphere (centre,
   radius) and the light's direction, all in one space; the caller then draws the casters with the basic program
   (shadows_light_view() the view) and calls shadows_room_end. shadows_room_project fills the shadow as the receivers
   of the view see it (view: that space to the eye; the scene's ambient and light colours; rot: the car's axes for
   its blot) and sets the programs' frame; 0 when there is none. shadows_room_free: the map given back. */
int shadows_room_begin(const ShadowSpec *spec, const float centre[3], float radius, const float dir[3]);
void shadows_room_end(void);
int shadows_room_project(const ShadowSpec *spec, const float view[16], const float ambient[3], const float light[3], const float rot[9],
                         ShadowProj *p);
void shadows_room_free(void);

/* Port tool: the "prof shadows:" line (maps made, shadows projected, receivers, triangles, times) per frame since the
   last call. */
void shadows_prof_line(char *out, size_t cap, int frames);
/* Counted by the receivers' drawing (track.c, spin.c). */
void shadows_count(int track, unsigned draws, unsigned tris);
