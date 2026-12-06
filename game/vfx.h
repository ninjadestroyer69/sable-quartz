/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "physics.h"

#include <stddef.h>
#include <stdint.h>

/* The effects' rules (spec_effets 3, 4, 6, 7, 8, 9, 10): what each car produces and when, in standard C (particles.c
   keeps the reserves and draws them). Cars are numbered as the recorder numbers them: 0 the player, 1 + i the AI car
   i.

   Cadence (spec_effets 1): the intensities and the emission run at each car's 40 Hz pass (the step after its collision
   pass), covering the 25 ms elapsed in 4 sub-steps of 6.25 ms; the skid marks at every frame; the backfire is an event
   (the physics' trigger), its picture follows the clock. */

#define VFX_CARS 128

/* Track load and session start: every car's state emptied. */
void vfx_reset(void);

/* A car's 40 Hz pass from the physics (live): fx the car as its step left it, ev the events of its call (sparks, wall
   skids), t the session time, frame_dt the frame's duration (the sparks' spread along the path), throttle the AI's
   command (its sentinel's intensity). Emits its dust, dirt, tyre smoke, spray, engine smokes and flames, sparks, wall
   skids, and keeps its intensities for the skids and the replay. */
void vfx_pass(int car, const PhysFx *fx, const PhysFxEvents *ev, double t, float frame_dt, float throttle);

/* A car's 40 Hz pass in a replay (spec_effets 3.3; spec_effets_restants 2.3): the last compact state the replay gave it
   (VFX_STATE bytes, vfx_compact), its replayed pose (origin, rotation as PhysFx's) and velocity, the wheels' centres in
   the world and their radii (the model's), t the replay time, frame_dt the frame's duration. */
#define VFX_STATE 16
void vfx_pass_replay(int car, const uint8_t state[VFX_STATE], const float pos[3], const float rot[9], const float vel[3],
                     const float hub[4][3], const float radius[4], double t, float frame_dt);

/* The compact state of a car's last pass (spec_effets_restants 2.1, the game's 16 bytes): the wheels (B, A on 3 bits,
   the skid integer on 2), the disc glows (4 bits each), the engine (white 2 bits, black and flames 3), the sparks'
   count and spread, the mask of their 29 places and their velocity coded. 0 when everything is nil. */
int vfx_compact(int car, uint8_t out[VFX_STATE]);
/* A car's discs' glow (0..1 each wheel), for its next compact states (spec_objets_etat 7); and the glows a replayed
   compact state gives (4 bits each, /15). */
void vfx_set_glow(int car, const float glow[4]);
void vfx_state_glow(const uint8_t state[VFX_STATE], float glow[4]);

/* Every frame, each car on the track (spec_effets 8.1): the contact point of each wheel in the world (-1e30 in y when
   it has none), the half width of each tyre's mark (0.3675 x the tyre mesh's x extent), the session time. */
void vfx_skids(int car, const float contact[4][3], const float half[4], double t);

/* A backfire of the car at t (spec_effets 7.2): its animation starts; returns the sound to play, 1..3
   (VS_BACKFIRE_1..3, a third each). */
int vfx_backfire(int car, double t);
/* The image of the car's BACKFIRE instance at t for a material of `frames` images (spec_effets 7.2): k = round(dt S +
   0.5) during 32 / S s (S = Backfire Anim Speed), 0 outside; an image past the material's count is not set (the last one
   set stays). */
int vfx_backfire_frame(int car, double t, int frames);
/* A sound the car asks for since the last call: the backfire 1..3 (0 none). */
int vfx_take_backfire_sound(int car);
/* The flames' intensity of the car's last pass (VS_ON_FIRE at that volume, spec_effets 6.4). */
float vfx_fire(int car);

/* What the recorder takes (race.c gives it to replay.c): the events of the passes since the last call. kind 0 the
   compact state (state_n bytes: 16, or 6 when its engine byte and spark mask are nil; sent as the game sends it, at
   most every 0.125 s + nu / 32 and only when it changed, or every 4 s: spec_effets_restants 2.3), 1 a backfire, 2 a wall
   skid (pos 3 floats, normal 3 floats, amount). */
typedef struct VfxRecord {
    int car, kind;
    double t;
    uint8_t state[VFX_STATE];
    int state_n;
    float wall[7];
} VfxRecord;
/* The oldest events not taken yet, up to cap (those left are given at the next call). */
int vfx_take_records(VfxRecord *out, int cap);
/* A wall skid replayed (spec_effets 9, 15.2). */
void vfx_wallskid(double t, const float pos[3], const float n[3], float amount);
/* A car's fixed spark places, rims' radii and engine point (car space; phys_fx_places) for its replayed sparks when it
   had no live pass in the session (a replay file): kept unless a live pass gave them. */
void vfx_set_places(int car, const float places[25][3], const float rim_r[4], const float engine_at[3]);

/* Port choice (PORTING, "Special effects"), read at each vfx_reset: a wheel's ground probe for its skid is made only
   when a mark may be laid (an intensity or the kept edge's alpha is not nil); ~FX Lazy Skid Probe="0" in
   rfvita_options.ini probes every wheel at every frame as the game does. */
