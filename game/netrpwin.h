/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The re-simulation's window (multiplayer, the cheating step; docs/MULTIPLAYER.md, "Cheating: the re-simulation";
   manual, "Multiplayer: the re-simulation"): what a client sends of its car's steps when the server asks, for the
   server to run them again in its own copy of the physics (netreplay.c, physrp.h). Its form, its writer and its reader,
   which holds every number to its bounds: the server reads a window from a stranger. Pure bytes: no machine, no file,
   nothing of the game; the reader allocates (rpw_free) and fails whole.

   A window, little-endian: "RPW1"; the client's physics' signature (phys_rp_sig: its fields' kinds and sizes, its
   precision); the player file's keys the physics reads (their values, NaN for a key the file lacks: the physics then
   takes its own default) and the port's choices it reads (physrp_names.h's lists, in their order); the setup (each
   setting's option, the pit crew's where it set one); the car's state at the window's first call (phys_rp_take); the
   calls: for each, the session's clock after it, its time step, the requests of the port's test words (shift, gear),
   its environment (phys_rp_env_take; or "the same as the call before"), the wake its collision step's general pass gave
   the car when it changed, and the commands of each of its steps; then the hash of the state after the last call and
   the car's position then (the client's own word, for the log). */

#include <stddef.h>
#include <stdint.h>

#include "physics.h"

#define RPW_MAGIC 0x31575052u /* "RPW1" */
#define RPW_KEYS_MAX 64
#define RPW_PORTS_MAX 64
#define RPW_SETTINGS_MAX 256
#define RPW_STATE_MAX (512 * 1024)
#define RPW_CALLS_MIN 30
#define RPW_CALLS_MAX 600
#define RPW_PASSES_MAX 18   /* a call of 0.05 s, the most phys_step integrates, at 360 steps a second */
#define RPW_PASS_BYTES 30
#define RPW_ENV_BYTES 272 /* the weather 84, the aids' context 120, the rest 68 */
/* The largest window: its state, its calls each with a new environment and its steps. */
#define RPW_RAW_MAX (RPW_STATE_MAX + 4096 + RPW_CALLS_MAX * (24 + RPW_ENV_BYTES + 24 + RPW_PASSES_MAX * RPW_PASS_BYTES))

/* A step's commands (PhysInput's fields the input layer fills, stepin.c; race_pass_input). */
typedef struct RpwPass {
    float steer, throttle, brake, handbrake, clutch;
    uint8_t shift_up, shift_down, neutral, tc_override, launch, direct_on, neutral_bound, alt_neutral, pad_column;
    int8_t direct;
} RpwPass;

typedef struct RpwCall {
    double clock1;      /* the session's clock after the call (what the car's states sent then are stamped with) */
    float dt;
    int8_t shift, select_gear;
    uint8_t passes;     /* its steps: (int)(dt x 360 + 0.5), at least 1 */
    PhysRpEnv env;
    /* the wake the session's general pass gave the car inside the call (at its collision step: the field's tick, ai.c),
       when it is not the one the call began with */
    uint8_t wake_mid;
    float wake_end[2][3];
    RpwPass pass[RPW_PASSES_MAX];
} RpwCall;

typedef struct RpWindow {
    uint64_t sig;
    int nkeys, nports, nsettings;
    float keys[RPW_KEYS_MAX], ports[RPW_PORTS_MAX];
    uint16_t settings[RPW_SETTINGS_MAX];
    int state_bytes;
    uint8_t *state;
    int calls;
    RpwCall *call;
    uint64_t end_hash;
    float end_pos[3];
} RpWindow;

/* The window's bytes into out (at most cap); 0 when they do not fit. */
size_t rpw_write(const RpWindow *w, uint8_t *out, size_t cap);
/* A window read from n bytes: 1 with *w filled (its state and calls allocated: rpw_free), 0 refused (nothing kept). */
int rpw_read(const uint8_t *p, size_t n, RpWindow *w);
void rpw_free(RpWindow *w);
/* A step's commands from and into PhysInput (out's other fields left as they are). */
void rpw_pass_from(RpwPass *o, const PhysInput *in);
void rpw_pass_to(const RpwPass *r, PhysInput *out);
/* The environment's bounds (the reader's): 1 when every number of e is one a session gives. */
int rpw_env_ok(const PhysRpEnv *e);
