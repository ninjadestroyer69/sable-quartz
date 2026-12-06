/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "gfx.h"

/*
 * The headlights' beams (spec_phares.md §6; PORTING "Headlights (the game's rule)").
 *
 * Each car's GEN declares a projector named HEADLIGHT (Projector=Headlight { Pos, Dir, Radius, Offset, LODOut, Blend,
 * Texmap, Dyn... }). When the car's headlights are shown and it is on the track, the engine projects that texture,
 * almost in parallel along Dir, onto the real geometry: the track's meshes, and, with Headlights On Cars and Dyn=True,
 * the moveable objects and the other cars, never its own car. The pass comes after the transparent buckets of a view,
 * as an additive "screen" (InvDstColor, One) of the projected map x sqrt(max(0, N.l)) x the receiver's own base map, no
 * fog, depth tested with the view's planes moved by +0.0008 / +0.01. Per view, at most Max Headlights beams, the nearest
 * to the camera first, the watched car's always kept; in the rear view only with the driving and onboard cameras.
 *
 * race.c gives the cars of the frame (lights_frame_begin, lights_car) while it prepares the views; track.c runs the
 * pass at the end of each 3D view (lights_view_pass), the receivers drawn by track_project (the track's lots and
 * moveable objects) and spin_project (the cars' parts drawn in that view).
 */

/* A beam as the receivers see it in the view being drawn. */
typedef struct LightsBeam {
    int car;              /* receiver id of the car that carries it (spin_set_draw_id): never lit by it */
    int dyn;              /* lights the moveable objects and the cars (Headlights On Cars and the projector's Dyn) */
    float plane[6][4];    /* its volume, world space: n.p + d >= 0 inside (n = plane[i][0..2], d = plane[i][3]) */
    int refresh;          /* its lists of receivers are made again in this pass: the game does when 0.1033 s have passed
                             since it last did (spec_phares 6.4), a clock per projector */
    unsigned epoch;       /* its refreshes so far: a list of another epoch is out of date */
    float rplane[6][4];   /* its volume when the lists were last made */
    GfxProjParams pp;     /* texture matrix and lamp direction, eye space of the view */
    unsigned tex;         /* the projected map */
    int src, dst;         /* its blend (D3DBLEND) */
    int light;            /* the beam as a light (~Beam Light): its receivers drawn by GfxProgFeat.proj 2, added */
} LightsBeam;

/* A car's projector, car space (the GEN's values; spin_body_projector). head and tail: each side's head lamp and tail
   lamp (the centre of the faces that light up of the meshes the game switches with the headlights, HLGLO_DS /
   HLGLO_PS, and with the brake lamps, BLGLO_DS / BLGLO_PS, split by the side of the body's centre plane; one side only:
   its lamp twice; without them, the body's nose 0.65 m above its floor for both, and the head lamps mirrored through the
   body's centre), for the port's lamps (~Beam Light, ~Wet Reflections, ~Headlights In Rain); head_mesh, tail_mesh: the
   triangles they were found from, 0 none. stencil: ~Beam Light's smooth copy of the projected picture (its brightness
   low-passed over a compression block and held to 1 from 0.3 up, with mips; PORTING "Headlight beams as light (port
   choice)"), 0 none. colour: the lamps' colour (~Beam Colour From The Mod: its projector picture's when the mod tinted
   it, else the warm white; spin.c beam_colour), 0 when not read. fixed: -1 the headlights switch it (the car has both
   head lamp instances, HLIGHTDS and HLIGHTPS); else its Active= for good, 1 on, 0 off (spec_phares 6.1). */
typedef struct LightsProjector {
    int valid;
    float pos[3], dir[3];
    float radius, offset, lod_out;
    int dyn;
    int fixed;
    int src, dst;
    unsigned tex;
    int tex_w, tex_h;
    float head[2][3], tail[2][3];
    int head_mesh, tail_mesh;
    unsigned stencil;
    float colour[3];
    float floor;          /* the body's floor (its lowest point, car space y): the ground's level under the lamps */
} LightsProjector;

/* The cars of this frame (race.c, while it prepares the views): every car drawn, with its headlights shown or not.
   id: its receiver id (spin_set_draw_id: 0 the player, 1 + i the AI i, -2 the safety car); watched: the car the camera
   follows (its beam is always kept). mirror_beams: the rear view draws beams (the driving and onboard cameras). */
void lights_frame_begin(int mirror_beams);
void lights_car(int id, const LightsProjector *proj, const float pos[3], const float rot[9], int on, int watched);

/* The pass of the view being drawn (track.c, after its transparent buckets): eye and view matrix (GL column-major) of
   the scene, in_mirror the rear view. Returns the beams drawn. */
int lights_view_pass(const float eye[3], const float view[16], int in_mirror);
/* Whether the view about to be drawn may light cars (spin.c then keeps the parts it draws as receivers). */
int lights_cars_lit(void);
/* A box (centre c, half extents e) or a sphere wholly outside one plane of the beam. */
int lights_box_out(const LightsBeam *b, const float c[3], const float e[3]);
int lights_sphere_out(const LightsBeam *b, const float c[3], float r);
/* The same sphere against the volume the beam had when its lists were last made. */
int lights_sphere_out_then(const LightsBeam *b, const float c[3], float r);

/* The port's lamps of the frame (~Wet Reflections, ~Headlights In Rain; not the game's: PORTING "Puddles, reflections,
   lamps in the rain and splashes (the port's own)"): of the cars whose headlights are shown (lights_car), the nearest
   to eye first, at most max. With ~Beam Light ("Headlight beams as light (port choice)"): each car's pair of head lamps
   (LightsProjector.head, in the world: pos and pos2, each side's; their beam along the car's forward, dipped to the hot
   spot's drop; the cosine of the beam's half width, the stencil's at its middle seen from the lamps) and its pair of
   tail lamps (LightsProjector.tail, toward the rear), each lamp share 0.5 of the light the entry stood for when it was
   one lamp at the pair's centre. Without it, as before the choice: the projector itself as a headlamp (its place and
   direction, 26 m ahead and plunging for most mods; the cosine of its opening, spec_phares 6.2: tan = 1.3 Radius /
   Offset) and a tail lamp (the projector's place mirrored to the car's rear across its origin along the projector's
   direction), one lamp each: pos2 = pos, share 1, pair 0. With heads 0 the head lamps are left out (~Beam Light draws
   their light and its glints itself). colour: a head lamp's colour, its car's with ~Beam Light (LightsProjector.colour:
   the mod's tint with ~Beam Colour From The Mod, else the warm white), the warm white without it; a tail lamp's 0 (the
   programs keep their red). Returns the count of entries. */
typedef struct LightsLamp {
    float pos[3], pos2[3], dir[3], cosine;
    float share; /* each lamp's share of the entry's light: 1 one lamp, 0.5 each of a pair */
    float colour[3];
    int head, pair;
    /* With ~Beam Light (phys 1): each lamp as a light (lights_drop_light): light, its intensity (a head lamp ~Beam
       Light's peak, a tail lamp 10 cd) times the eye's exposure of the frame (the picture of a white surface facing it 1 m
       away); fwd and up, the car's forward on its level and its up axis (a tail lamp's fwd toward the rear); hot and
       tan_w, a head lamp's hot spot's tangent under the horizontal and its beam's half width's (the beams' profiles). */
    int phys;
    float light, fwd[3], up[3], hot, tan_w;
} LightsLamp;
int lights_lamps(const float eye[3], LightsLamp *out, int max);
int lights_lamps_some(const float eye[3], LightsLamp *out, int max, int heads);
/* ~Headlights In Rain with ~Beam Light (PORTING "Headlight beams as light (port choice)", the rain's drops): the light a
   lamp of an entry (second: its pair's second lamp) gives water at p, seen from eye, as the picture shows it: its
   radiance toward the eye x pi x the exposure, on the scale of a white surface facing the lamp (the beams' own: k E):
   k I V H / d^2 x pi p(theta), V and H the beam's vertical and horizontal profiles (a tail lamp: its half space), p the
   drops' phase function (lights.c, the air's: 90 % Henyey-Greenstein g 0.8, 10 % g -0.3), theta the angle between the
   light's way and the way to the eye. A drop or a crown of water (its cross-section intercepts and diffracts twice its
   area: extinction efficiency 2) takes twice it, a mist's parcel (its optical depth holds that) once. The programs'
   function (lights_drop_text) is the same. */
float lights_drop_light(const LightsLamp *l, int second, const float p[3], const float eye[3]);
/* Its program text: float lk_drop(float3 lpos, float4 lp, float4 ld, float hot, float3 pw), pw the water's place and
   lpos the lamp's from the eye; lp.w the lamp's light (negative: a tail lamp), ld.xyz its forward (a tail lamp's toward
   the rear), ld.w the beam's half width's tangent, hot the hot spot's (sky.c part 0). */
size_t lights_drop_text(char *out, size_t cap);
/* The lamps' rows of the programs that light water by them (the rain's streaks, the splashes' veil; sky.c, splash.c):
   entry k's first lamp at row 1 + 2 k (its place from eye; w its light, negative for a tail lamp), row 2 + 2 k its
   direction (w the cone's cosine; with phys its forward and its beam's half width's tangent), its second at row 32 + k
   (w 1 for a pair), row 40 + k its colour (w: with phys a head lamp's hot spot's tangent, -1 a tail lamp; 0 the model
   before ~Beam Light, its colour x 6 and its reach, reach[k], in row 1 + 2 k's w). */
void lights_lamp_rows(GfxSkyParams *sp, const LightsLamp *l, int n, const float eye[3], const float *reach);

/* ---- ~Beam Light, ~Beam In Air (port choices; PORTING "Headlight beams as light (port choice)") ---- */
/* The beams are lights this frame (~Beam Light above 0 and a machine able to). */
int lights_beam_light(void);
/* The factor of a tail lamp's colour in the wet look's glints (track.c, ~Wet Reflections' lamps): with ~Beam Light its
   light as the beams' (the exposure x a pair of 10 cd tail lamps against the glints' own scale: 0.06 at night, nothing
   by day); without it, 0.5 as before. */
float lights_tail_glint(void);
/* A receiver's blend for a beam (track.c, spin.c): the game's (its projector's, or SRCALPHA / INVSRCALPHA on a blended
   receiver), or, as a light, added (ONE, ONE; SRCALPHA, ONE on a blended receiver). */
void lights_receiver_blend(const LightsBeam *lb, int blended);
/* The beams in the air over the main view just drawn (race.c, before its copies): its `views` pictures (one, or the
   three of SubViews, in the order drawn), rect[4 k..4 k + 3] the viewport of picture k (x, y, w, h, y from the screen's
   bottom), each with the camera its pass drew it with: nothing without ~Beam In Air, a beam of the main view, a
   depth's copy or enough light. */
void lights_air_draw(int views, const float *rect);
/* The program's text of the beams in the air (sky.c sky_program_text part 6, GfxProgFeat.sky 6). */
size_t lights_air_text(char *out, size_t cap);
/* The main view's picture k of `views` (the frame's last pictures, in the order drawn: race.c main_views): the eye, the
   view matrix and the projection its pass drew it with; 0 when the frame has not that many (sky.c sky_post_frame). */
int lights_view_camera(int views, int k, float eye[3], float view[16], float proj[16]);
/* The natural light the scene is lit by (lux: the hour's under the weather, as the beams' exposure finds it), *adapt
   the game's law's power (0 none); the clear day's (the GDB's full day). */
float lights_scene_lux(float *adapt);
float lights_day_lux(void);
/* The natural light of a clear sky with the sun at this height (its sine; lux): the law's table, no weather. */
float lights_clear_lux(float sun_sine);

/* Port tool: the "prof lights:" line, the pass's figures per frame since the last call (beams, receivers, triangles,
   time). */
void lights_prof_line(char *out, size_t cap, int frames);
