/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <stdint.h>

/*
 * The animated pit crew (a function of the port, not of the game: docs/PORTING.md "Animated pit crew").
 *
 * The game's own crew is one still instance of STARTBOX.GMT (spec_stands 8.2, 8.3; track.c actors_load, race.c
 * capture_crew). When a crew set is installed (a folder of the port's own, never the game's files: crew.ini and glTF 2.0
 * binary models, read with cgltf), the port's choice ~Animated Pit Crew (port.h) draws it in place of that instance:
 * for the same car (the local player's), at the same moments (shown from the stop's request or the lane's entry until
 * the stop's state is 0 again), placed on the stall and then on the car where the game re-poses its crew at the
 * service's start (sub_562CA0 -> sub_55C170), each man's clips timed on the service's own times (spec_stands 11). The
 * simulation is never read for anything but what race.c gives in CrewView, and nothing is written back: the service,
 * its durations and the jacks stay the game's, except with ~Pit Crew Sets The Minimum Stop (port.h, crew_min_stop
 * below): then the service waits for the men's gestures, the one place where the set's clips reach the simulation,
 * through the times race.c and ai.c give their stops. Without a set, or with the choice at 0, nothing changes.
 *
 * Content: the installed sets (the first by name, and the first of each car kind, crew.ini [Set] Kind: Open, Closed,
 * Stock), each loaded once at the track's load and shared by every instance (skeleton, meshes, materials, clips);
 * instances: one per car and stall, made when its crew is called, each with its own view, clock of steps, wheels and
 * set (its car's kind). Slot 0 is the local player's car (as the game); with ~AI Pit Crews (port.h) slot
 * CREW_SLOT_AI(i) is AI car i's own crew at its own stall.
 */

#define CREW_SLOT_AI(i) (1 + (i))
/* CrewView.ended's reasons. */
#define CREW_ENDED_HIDDEN 1
#define CREW_ENDED_SESSION 2
/* The pit crew's livery slots (crew.ini Livery=, CrewView.livery): pitbody, pithelmet, lollipop, refueler, the game's
   generic slots 8 to 11 (spec_modeles_voiture 6.1). */
#define CREW_LIVERY_SLOTS 4
#define CREW_LIVERY_FIRST 8
/* The garage's front along a stall (CrewView.front, race.c crew_front_fill): ray k at CREW_FRONT_FROM - k x
   CREW_FRONT_STEP m ahead of the stall's mark (behind it once negative), CREW_FRONT_HIGH m above the mark, looking
   across towards the stall's garage as far as CREW_FRONT_REACH m. The port's own measures: rays a quarter of a metre
   apart from 8 m ahead of the mark to 8 m behind it (a car and its crew, a lollipop man turned ahead of the nose), at a
   man's hips, farther than any set's post reaches. */
#define CREW_FRONT_N 65
#define CREW_FRONT_FROM 8.0f
#define CREW_FRONT_STEP 0.25f
#define CREW_FRONT_HIGH 1.0f
#define CREW_FRONT_REACH 10.0f

/* What the race gives an instance at each frame (race.c capture_crew), the session's clock and the stall's frame. */
typedef struct CrewView {
    int shown;          /* the game's crew is shown (the stop asked or the car in the lane for the stall, until state 0) */
    int drawn;          /* it is in this frame's views: every view draws the game's crew while it is shown (at the wheel,
                           at the monitor, in an instant replay; never in a file played back: spec_stands 15); the men
                           are posed and drawn only then; their call and its clock follow shown alone */
    int state;          /* the game's stop state 0..4 */
    int stopgo;         /* the stop serves a stop/go penalty only (no service): the lollipop man alone */
    int started;        /* the service has started: t0, release, the windows are known */
    float now;          /* the session's clock, s */
    float t0, release;  /* the service's start and end */
    float up[4], down[4]; /* each wheel's jacks up and down (LF RF LR RR); down <= up: its tyre is not changed */
    float fuel0, fuel1; /* the fuel's flow; fuel1 <= fuel0: none added */
    float stall[12];    /* the stall: turn rows (x left, y up, z back), then its place */
    float car[12];      /* the car at the service's start: its turn rows, then its reference point R (the stall's mark) */
    float wheel[4][3];  /* the car's wheel centres from R, car axes (LF RF LR RR) */
    int garage_left;    /* the stall's garage is on the car's left */
    float approach;     /* the car's R point from the stall's mark while it comes in the lane, m; < 0 unknown */
    float away;         /* the car's R point from the stall's mark now, m (the men go back once the car has left); < 0 unknown */
    float garage_dist;  /* the car's R from its garage spot, m (the car parked in the garage the men would walk into); < 0 unknown */
    int kind;           /* ~Pit Crew Car Kind: 1 an open-wheeler, 0 a closed car, 2 a stock car (~Pit Crew Stock Cars: a closed
                           car whose HDV applies the game's stock car rules), -1 unknown or the choice off */
    float eye[3];       /* the driver's eye (cockpit file Eyepoint) from the middle of the front wheels, car axes */
    float body_hw;      /* the chassis' half width behind the driver (open-wheeler, crew.c's fuel point), m; < 0 unknown */
    char body_profile[200]; /* port tool: that slice's half width, layer by layer (journal) */
    float hubw[4][16];  /* each wheel's centre on the car in the world (the car's frame there, column-major: the frame the
                           car draws its wheel in), FL FR RL RR; hubw_ok 0 unknown */
    int hubw_ok;
    float tank[3];      /* HDV FuelTankPos: the fuel tank from the middle of the rear axle, car axes (Anchor=Filler) */
    /* The car's own wheels (its model, LF RF LR RR): radius, half width, the nut where the gun meets it (from the centre,
       outwards); tyre_ok 0 unknown. */
    float tyre_r[4], tyre_hw[4], tyre_nut[4];
    int tyre_ok;
    /* The fuel filler point on the car's body in the world, [0] on its left, [1] on its right (~Pit Crew Car Kind:
       open-wheeler behind the driver, closed car over the rear wheel); filler_ok 0 unknown. */
    float filler_w[2][3];
    int filler_ok;
    int plan_mask, plan_ok; /* the tyres the stop will change, known from the request (bit per wheel, LF RF LR RR) */
    /* The car where it is now, as it is drawn (its model's placement in the world, column-major) and its model's box:
       the men never stand inside it (a car parked in its garage, where their garage idles are); box_ok 0 unknown. */
    float car_m[16], box_lo[3], box_hi[3];
    int box_ok;
    float filler_rel[3]; /* that point on the car: across (its half width there, > 0), up and back from the middle of its
                            front wheels (model axes); what places the fuel man along and across, also before the service */
    float call;         /* the crew's call on the session's clock as the simulation took it (crew_min_stop's); < 0: the
                           frame the instance first sees it shown */
    int ended;          /* the stop is over while its men are still out (crew_idle 0): CREW_ENDED_HIDDEN the game's crew
                           hidden (the stop's state 0: its request withdrawn or given up, the lane left),
                           CREW_ENDED_SESSION a new session (every car placed in its garage, the session's clock from
                           0); they walk back to the garage, and the view gives only the clock, the drawing and the
                           car's place (car_m, box, away, garage_dist, livery): the stop's own (stall, service, wheels)
                           stay the instance's. 0: the stop on */
    float app;          /* the car's approach (its R within 30 m of the stall's mark in the lane: the lollipop man's guide)
                           as the simulation took it; < 0: the frame's (state 2 and approach) */
    int near;           /* the stall within the game's crew's LOD distance of this frame's camera: the men are posed only
                           then (an AI car's crew; the player's always) */
    /* The car's livery maps of the pit crew's slots (the VEH's pitbody, pithelmet, lollipop and refueler: the game's
       generic materials wcpitbody, wcpithelmet, wclollipop, wcrefueler, spec_modeles_voiture 6.7), each 0 when the car
       has none: a set's material that crew.ini Livery= names for a slot wears it in place of its own map. */
    unsigned livery[CREW_LIVERY_SLOTS];
    /* The stall's garage front (the port's measure, made once a call): for each ray (CREW_FRONT_N), the distance from the
       stall's centre line across to the first face of the track's walls towards its garage (track_collide: the faces the
       cars collide with), < 0 none within CREW_FRONT_REACH; front_ok 0 not measured. A lollipop man's post inside it is
       turned about the stall's mark (crew.c front_turns). */
    float front[CREW_FRONT_N];
    int front_ok;
} CrewView;

/* ~Pit Crew Sets The Minimum Stop (port.h): the stop never shorter than the crew's gestures. The simulation gives the
   service as the game times it (its start, release, each wheel's lifted window, the fuel's flow) and the crew's call; the
   set of the car's kind gives the times its men's work needs at the speed the set plays it (an open-wheel set's: ~Pit
   Crew Open-Wheel Pace): each changed wheel's man from the service's start (or his arrival from the garage) through his
   close and his work, within his wheel's lifted window; the fuel man plugged before the flow and out after it; the
   lollipop up once the work is done. Out: each wheel's jacks held up until (never before the game's drop), the flow's
   start (never before the game's) and the release (never before the game's). Reads only the sets' clip lengths, fixed
   from the track's load: callable from the simulation's step. 0 when no set is loaded or the choice is off (the times
   left as they are). */
typedef struct CrewStop {
    int kind;             /* the car's kind (~Pit Crew Car Kind: 1 open, 0 closed, 2 a stock car, -1 unknown): its set */
    int stopgo;           /* a stop/go served alone (the lollipop man) */
    int garage_left;      /* the stall's garage on the car's left (the set mirrored: each wheel man takes the other side) */
    float call;           /* the crew's call (< 0 unknown: the men taken as ready) */
    float app;            /* the car's approach (CrewView.app), < 0 unknown */
    float t0, release;    /* the game's service */
    float up[4], down[4]; /* each wheel's lifted window (LF RF LR RR); down <= up: its tyre is not changed */
    float fuel0, fuel1;   /* the fuel's flow; fuel1 <= fuel0: none */
    /* out */
    float hold[4];        /* each wheel's jacks up until (its down when the game's window is enough; 0 not changed) */
    float fuel_t0;        /* the flow's start */
    float until;          /* the release */
    float pace;           /* the speed the set plays the gestures at */
    char set[64];         /* the set's name (journal) */
} CrewStop;
int crew_min_stop(CrewStop *s);
/* The instance of a slot has no man left out (never called, or each back in the garage and gone): race.c stops feeding an
   AI car's crew then, and gives a stop that is over (CrewView.ended) only while it is not. */
int crew_idle(int slot);

/* At a track's load (after the game's crew): the sets of the port's keys (~Pit Crew Set names one; else the first by name
   and the first of each car kind), when ~Animated Pit Crew is on and the game's crew could be made (start_box:
   STARTBOX.GMT was loaded, Pitcrew Detail 2). 1 when a set is loaded. */
int crew_load(int start_box);
void crew_unload(void);
/* A set is loaded: the game's STARTBOX instance of the player's car is not drawn. */
int crew_active(void);
/* The name of the set a car of this kind takes (CrewView.kind's values; the journal), "" with no set loaded. */
const char *crew_set_name(int kind);
/* An instance's view for this frame (slot 0: the local player's car; CREW_SLOT_AI(i): AI car i's): its steps and its
   pose are made now. A stop that ends before its men have walked back (docs/PORTING.md "Animated pit crew (a port
   feature)", "A stop that ends early"): the car taken off its stall before its release or before its service (the
   stop's state no longer 3, or 4 before the service), or the view's ended: each man still out goes back to the garage
   from there on foot, and brings home, one at a time, the car's wheels he had taken off or carried out ("The wheels
   brought home after a stop that ends early"). v 0, or v->shown 0: the instance gone at once (its men no longer drawn). */
void crew_set(int slot, const CrewView *v);
/* An instant replay (spec_stands 15.3: nothing moves the game's crew during a replay, which draws it as it stood when the
   replay began): the instance's last view given again, the session's clock still, so that its men stand as they were;
   posed from that view when a view of the frame sees its stall (near), else not drawn. Nothing when it is not out. */
void crew_hold(int slot, int near);
/* ~Pit Crew Team Colours (port.h): the colours of a slot's car (0 the local player's, CREW_SLOT_AI(i) AI car i's) from its
   livery's body map (the generic slot wccarbody's file, its name and bytes, as the car finds it), and the maps of its
   crew's set (its car's kind: CrewView.kind) coloured with them on the materials crew.ini TeamSuit= and TeamHelmet= name.
   Once per car at its load (the caller keeps what it gave); no colours (no map, the choice at 0, no set loaded, a set
   without those keys): the set's own maps. */
void crew_team_livery(int slot, int kind, const char *file, const uint8_t *data, size_t size);
/* The pit crew's livery slots the loaded sets' materials wear (crew.ini Livery=): bit k the slot CREW_LIVERY_FIRST + k.
   0: no set names one, and no car's map is looked for. */
unsigned crew_livery_slots(void);
/* The instances in a 3D view's opaque pass (track.c): view_mv the programs' view matrix, ffp_view the basic program's
   (the men's blob shadows), eye the view's eye; visible(c, r) a sphere of the world in the view, lod_ok(c) a point
   within the game's crew's LOD distances. mirror: the rear view. */
typedef struct CrewDrawCtx {
    const float *view_mv, *ffp_view, *eye;
    int (*visible)(const float c[3], float r);
    int (*lod_ok)(const float c[3]);
    int mirror;
} CrewDrawCtx;
void crew_draw(const CrewDrawCtx *ctx);
/* The car's own wheels in the crew's hands (crew.ini WheelNode, Carry, Appear): for the wheel corner (0..3, LF RF LR RR)
   of the car of an instance, *hidden 1 when no wheel is on its hub (the old one off, the new one not on yet), and the
   places (column-major, at most 2: the old wheel, the new one) of the wheel's centre frame in the world, as hubw gives
   it on the car: where the wheel is drawn this frame. 0 places: the wheel as the car draws it. ground[k]: the place's
   lift (the clips' wheel's lowest point above the stall's ground, m) and the weight (0..1) of the real ground under it:
   the caller sets the wheel's centre at that weight to the track's height there + the real wheel's own extent down
   (its radius and half width along its axle) + the lift; 1 for a wheel resting on the ground. */
int crew_wheel_carry(int slot, int corner, float places[2][16], float ground[2][2], int *hidden);
/* The tail of the "prof pitcrew:" line (port tool): instances and men drawn, bones, triangles, the time of the steps
   and poses and of the draws, per frame; resets the counts. */
void crew_prof_tail(char *out, size_t cap, int frames);
/* Test word "crewmirror" (autotest.txt): the crew mirrored whatever the garage's side (a test of the mirrored crew). */
void crew_test_mirror(int on);
/* Test word "crewlogall" (autotest.txt): the AI cars' crews' detailed journal too (their wheels, tools, props). */
void crew_test_journal(int all);
/* Port tool (test word "crewpics=", main.c): an instance's moments on the session's clock: t[0] the clock it last saw,
   t[1] its service's start, t[2] its release, t[3] when it went away (its men no longer shown), t[4] when it was called.
   Bit k of the result: t[k] is known. */
int crew_test_clock(int slot, float t[5]);
