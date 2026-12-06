/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "gfx.h"

/*
 * The scene's lights as the game keeps them (spec_eclairage.md, read in the exe): every Light= block of the SCN
 * (directional, omni, volume, spot), the omni lights that light the objects whose mesh asks for them (GMT flag
 * 0x4000000) per vertex, at most 6 an object, the night lamps (lights named NIGHTLIGHT...) switched on and off with the
 * sun, their glows (instances NIGHTLIGHT<suffix>GLOW), the directional light's Intensity.
 *
 * Common code: the track (track.c) gives the SCN's lights and asks for its meshes' lists; the cars (spin.c) ask for
 * their instances'; the programs read a list as GfxMatParams.op / oc / on (omni_params).
 */

#define OMNI_LIST GFX_OMNI_MAX

/* A list of lights for an object (indices into the scene's lights, in the order the game gives them). */
typedef struct OmniList {
    int n;
    short id[OMNI_LIST];
} OmniList;

/* Light types of the SCN (spec 1.1). */
enum { OMNI_DIRECTIONAL = 2, OMNI_OMNI = 3, OMNI_VOLUME = 4, OMNI_SPOT = 5 };

/* Forget the scene's lights (a track is unloaded or another loads). */
void omni_clear(void);
/* A Light= block as the SCN reader reads it (spec 1.1): name (upper case), type, position, colour 0..1, range (the
   second value of Range, 100 without), Intensity (1 without), Active, Moveable. Other types are not kept. */
void omni_scene_light(const char *name, int type, const float pos[3], const float color[3], float range, float intensity, int active,
                      int moveable);
/* A group's Light line (spec_scene_reflets 6, sub_5CF650, sub_5EE7C0): the scene's light of that name (upper case), the
   directional ones searched before the omni ones; an omni light found is taken out of the scene's list and lights
   nothing any more. 1 when one is taken. Before any list is made (the scene's load). */
int omni_take(const char *name);
/* The first directional light's Intensity (the materials' light block, spec 7): 1 without one. */
float omni_sun_intensity(void);
/* The scene's omni lights, and those on now (the game's count: nothing of spec 3 is done while it is 0). */
int omni_count(void);
int omni_live(void);
/* Changes whenever a light goes on or off (lists made from the state of before are made again). */
unsigned omni_epoch(void);

/* The game's list for a mesh's sphere (world space, spec 2.2): the lights on whose sphere (range) touches it, in the
   scene's order; more than 6: the 6 nearest its centre (a Moveable light 1e6 further, squared). */
void omni_list_for(const float c[3], float r, OmniList *out);
/* The lights whose sphere touches it whatever their state (a mesh that does not move): their indices, in the scene's
   order, up to cap; the count found (it may exceed cap). */
int omni_candidates(const float c[3], float r, short *ids, int cap);
/* The game's list of such a mesh for the lights on now: its candidates (all of them, in order) narrowed as
   omni_list_for does. */
void omni_list_from(const short *cand, int n, const float c[3], OmniList *out);

/* The view about to be drawn (GL column-major): the lights in its eye space, for omni_params. */
void omni_view(const float view[16]);
/* The omni part of a material's parameters for a list (0: none): positions in the current view's eye space. */
void omni_params(const OmniList *l, GfxMatParams *m);

/* A mod's shader's omni registers for a list: positions in world space with range^2, colours with 1 / range; the count. */
int omni_registers(const OmniList *list, float pos[][4], float col[][4]);

/* The night lamps (spec 5). A session starts: the lamps take the state the sun asks at the first step. */
void omni_session_start(float threshold);
/* A step of the time of day: t the session's clock (s), bright the sun's brightness of the step before (|directional
   colour|, 0..sqrt 3). */
void omni_night_step(double t, float bright);
/* The light an instance NIGHTLIGHT<suffix>GLOW shows (its lamp), -1 for any other name (without case). */
int omni_glow_lamp(const char *instance);
/* 1 while the light is on (a glow is shown with its lamp). */
int omni_on(int light);
/* Port tool (log): the lamps' figures. */
void omni_status(char *out, size_t cap);
