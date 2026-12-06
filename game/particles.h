/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "track.h"

/* The track's effects (spec_effets 2, spec_meteo 4): every Reaction= of its TDF becomes a reserve of quads, made at the
   track's load (Max x the Special FX factor, except the groove, the wet band and the wall skids), and drawn in the
   order they were made, in one pass of the transparent bucket. The emitters (vfx.c, the rules) give them particles;
   this module keeps the reserves, ages them, writes their vertices and draws them.

   Data-driven: every number of an effect is a field of its PartReaction (the TDF's line, the game's defaults without a
   key), so an emitter can be given a reaction from another source (particles_add). Nothing here names a track.

   Memory (port, PORTING "Special effects"): the vertices are in blocks of the GPU's heaps, held by the port under
   GLM_EFFECTS and read in place by the GPU (no copy into vitaGL's pool): the ground marks (skids, groove, wall skids)
   are written once when they are laid, the moving ones (smoke, dust, flames, sparks, spray, drops) once per frame for
   both views into one of four blocks in turn. */

/* Particle= words. */
enum { PART_PLANE = 1, PART_BOX = 2, PART_CROSS = 4, PART_GMTFILE = 8, PART_STAMPS = 16, PART_BILLBOARDS = 32, PART_DEFORMABLE = 64,
       PART_SINGLESIDED = 128 };

/* A Reaction= of the TDF (reader sub_49BD00, defaults sub_4982F0 and sub_49B110 as landmarks; spec_effets 2.1). */
typedef struct PartReaction {
    int type;              /* TERRAIN_FX_* */
    int block;             /* its first [FEEDBACK] block (terrain index), -1 for [LOOSE] */
    char tex[48];          /* Tex, ".bmp" added when it has no extension */
    int max;               /* Max; -1 for NumWaypoints */
    float scale[3];        /* Scale, 1 1 1 */
    float growth[3];       /* Growth, 0 (metres per second) */
    float growth_vel[3];   /* GrowthVel, 0 */
    float power;           /* Power, 0.25 */
    float ramp_speed;      /* RampSpeed, 16 (at least 1) */
    float offset_vel;      /* OffsetVel, 0 */
    float duration;        /* Duration, 10 s; A + S + D when ASDEnvelope is given */
    float asd[3];          /* ASDEnvelope: attack, sustain, decay (s), 3 3 3 */
    float distrib[2];      /* Distrib, 0 1, held to [0, 1] */
    unsigned particle;     /* PART_* of Particle=, Plane+Stamps+SingleSided without */
    int src, dst;          /* SrcBlend / DestBlend as D3DBLEND numbers (SrcAlpha 5 / InvSrcAlpha 6 without) */
    unsigned color;        /* Color (r g b a in bytes), white without */
    int noshade;           /* Shader with NoShade: unlit; else lit by the scene's ambient and sun (port's reading) */
    int alpha;             /* Shader with AlphaChannel (the default Shader is AlphaChannel alone): blended */
    int keep_detail;       /* Pixel=NoReduceDetail */
} PartReaction;

/* Draws the game's two shared random tables (u and nu, 256 each) with the game's generator and puts their counter
   back to 0: when a mod loads, after the seed (apps.c open_mod). */
void particles_random_tables(void);
/* Reads the first Reaction= of text and the keys after it (up to the next Reaction=). 1 when read. */
int particles_parse(const char *text, PartReaction *out);
/* The TDF's reactions: a [LOOSE] line (block -1) or a [FEEDBACK] block (its terrain index). Two lines whose values
   are all equal are one reaction (sub_49AE90), between blocks and [LOOSE] too. */
void particles_declare(const char *text, int block);
/* A loose reaction the port adds (~Rain On Every Track; not the game's): read as a TDF line, but every draw of its
   reserve and of its emission is taken from a sequence of the port's own, never from the shared tables nor the game's
   rand() (which the AI reads too): the simulation is the same with it or without it. */
void particles_declare_own(const char *text);
/* A reaction from any source; its reserve is made at the next particles_track_ready. Returns its index (the one
   already kept when an equal reaction exists), -1 when full. */
int particles_add(const PartReaction *rx);
/* The reactions of a [FEEDBACK] block (indices), in the TDF's order; the count. */
int particles_block(int block, int *ids, int cap);
/* The global reaction of a type (spec_effets 2.3: the last of the list): spark, rain, whitesmoke, blacksmoke, flames,
   wallskid; -1 without. */
int particles_global(int type);
const PartReaction *particles_reaction(int id);
/* The pool of a reaction has places (0: Special FX 0 or Max 0, nothing is emitted). */
int particles_ready(int id);

/* Track load: particles_reset at the start; particles_plan once the TDF is read, before the scene's maps are loaded
   (GLM_EFFECTS held at the size of the reserves at Special FX 4 and of the maps, tex_kib giving a map's KiB from its
   file); particles_load_textures after the scene's maps (tex loads a map through the track's window, keep for a
   reaction whose Pixel line holds NoReduceDetail: never reduced);
   particles_track_ready once the AIW is read: the reserves, the drops' tables, the groove and the wet band. */
typedef struct ParticlesTrack {
    float groove_width;      /* GrooveWidth of the AIW */
    float groove_height;     /* GrooveHeightOffset */
    float groove_wet_width;  /* GrooveWidthWet */
} ParticlesTrack;
void particles_reset(void);
void particles_plan(unsigned (*tex_kib)(const char *name));
void particles_load_textures(unsigned (*tex)(const char *name, int keep));
void particles_track_ready(const ParticlesTrack *t);
/* Session start: every reserve emptied but the groove and the wet band. */
void particles_session(void);

/* The game's random tables (spec_effets 2.6): u uniform on [0, 1], nu uniform on [-1, 1], one shared counter; the
   factors g of the table of 32 and of the flames' table of 4, each walked by the caller's counter. */
float particles_u(void);
float particles_nu(void);
/* The two tables and their counter, for the simulation's draws (phys_set_shared_tables). */
void particles_shared_tables(const float **u, const float **nu, unsigned char **count);
float particles_g(unsigned char *counter);
float particles_flame_g(unsigned char *counter);
/* The Special FX level and factor F the reserves were made with, and the PLR's level now (the emission's spacing). */
int particles_level(void);
float particles_factor(void);
/* The PLR's Overlay Height (m). */
float particles_overlay_height(void);

/* Emission (vfx.c; spec_effets_restants 7.2). The flow tag of a particle (spec_effets_restants 5): a car's number (0 the
   player, 1 + i the AI car i), PART_FLOW_NONE, or PART_FLOW_ALL (no car: every car). A smoke of type 0..5 (spec_effets
   4.2, 6.2): born at t, from p (a wheel's point or the engine's, already offset by the caller), velocity v (already a
   tenth of the emitter's, plus 0.25 m/s up for the engine), intensity, time factor g; engine 1: the engine's mode (the
   floor rule). Nothing (no table read) when the reserve is empty. */
enum { PART_FLOW_NONE = -1, PART_FLOW_ALL = -2 };
void particles_smoke(int id, double t, const float p[3], const float v[3], float intensity, float g, int engine, int tag);
/* A spray (spec_meteo 4.3): p the car's centre already offset by the caller, its velocity, wetness W, time factor, the
   emitting car (its flow tag). */
void particles_spray(int id, double t, const float p[3], const float vel[3], float wet, float g, int tag);
/* A spray of sparks (spec_effets 10.2): count before the factor, spread, the frame's duration. */
void particles_sparks(int id, double t, float frame_dt, const float p[3], const float v[3], int count, int spread);
/* A skid segment (spec_effets 8.1): from the kept edge (centre c0, half width h0, alpha a0 0..255) to the new one. */
void particles_mark(int id, double t, const float c0[3], const float h0[3], int a0, const float c1[3], const float h1[3], int a1);
/* A wall skid (spec_effets 9): the contact point, the wall's normal, the intensity 0..1. */
void particles_wallskid(int id, double t, const float p[3], const float n[3], float amount);
/* Replay (spec_effets 2.2, 15.2): the time went back to t: every mark laid after it goes. */
void particles_rewind(double t);

/* The car's wetness (spec_meteo 4.3): w_on when both wetnesses are equal, else the lateral table at the distance from
   pos to the wet line of the nearest waypoint (searched near the last one found for that car). car: 0 the player,
   1.. the AI. */
float particles_car_wetness(int car, const float pos[3]);

/* Once per frame, after the frame's steps (spec_effets 5, 8.3, 10.3; spec_meteo 4.1, 4.4): the session time t, the
   camera of the main view (its eye and its forward, right and up axes, those of its view matrix; eye 0: none). Drops
   emitted around the camera, every particle aged, the moving ones' vertices written once for both views; the wet
   skids fade; the wet band's alpha. */
void particles_frame(float dt, double t, const float eye[3], const float fwd[3], const float right[3], const float up[3]);
/* Before a drawing, while the steps do not run: the vertices of the last particles_frame become the drawn ones. */
void particles_publish(void);
/* Inside track_draw (spec_effets_restants 6): pass 0 the systems without AlphaChannel, at the start of bucket 4; pass 1
   the blended ones, at the end of the view (after bucket 7); each in the order made; mirror 1: the rear view, drawn
   only with Rearview Particles (every system, marks included). */
void particles_draw(int mirror, int pass);
/* The cars the flow goes round (spec_effets_restants 5), once per frame before particles_frame: per car its number
   (vfx's), its flow centre in the world (FlowCenter put on its pose), its origin and rotation (as PhysFx's) and its box
   (car space); current: the car of the view (-1 none). */
typedef struct PartFlowCar {
    int id;
    float center[3];
    float pos[3], rot[9];
    float lo[3], hi[3];
} PartFlowCar;
void particles_flow_cars(const PartFlowCar *cars, int n, int current);

/* For the log: reserves, live particles. particles_prof_line: the "prof fx:" line, means per frame since the last call
   (live particles, marks, draws, triangles, CPU ms of the emitters and the frame, estimated pixels of the moving
   ones); particles_prof_add: the emitters' time (us). */
const char *particles_status(void);
int particles_live(void);
void particles_prof_add(unsigned us);
/* Counted for the line: 0 a backfire, 1 a wall skid, 2 a spray of sparks. */
void particles_prof_event(int kind);
void particles_prof_line(char *out, size_t cap, int frames);
