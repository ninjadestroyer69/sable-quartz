/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "gmt.h"
#include "physics.h"

/* Free objects (spec_circuits 4; spec_collisions_joueur 12, 25; spec_contact 17): the track's moveable SCN instances
   named CONE..., POST..., SIGN..., WHEEL..., WING..., PART... (any case), and the cars' wheels, wings and DEBRIS pieces
   knocked off. Rigid bodies asleep until something hits them; awake ones are integrated at 40 Hz (two steps of 12.5 ms,
   each by the midpoint), with gravity, drag and spring-damper-friction contacts of their contact points with the ground
   (the road's surface within the AIW's collision widths, the track's collision triangles beyond), and fall asleep
   again when nearly still. Debris Removal seconds after it stopped (a car's part also at the end of Parts Duration), an
   object on the road (a car's part anywhere) is taken away; every new session puts the track's objects back. Their wakes
   and stops are replay events (class 0, type 0..5).
   The game's search grid (spec_collisions_joueur 25): the cars and the objects, in the order the collision passes meet
   them (cells of 8 x 8 over the scene, each cell's awake entries then its sleeping ones).
   Clock: the session's (s), given with each call that needs it. */

enum { OBJ_CONE, OBJ_POST, OBJ_SIGN, OBJ_WHEEL, OBJ_WING, OBJ_PART, OBJ_TYPES };

/* Object type of an instance name (its prefix, any case), -1 for none. */
int objects_type_of(const char *instance);
void objects_clear(void);
/* A free object met while loading the track: its GMT (vertices in the world), its type and number in that type (the
   order of the SCN's Instance= lines of that type, stable for the replay), whether the mesh is CollTarget (other
   objects' contact points meet its triangles). The mesh is recentred on the object's centre of gravity, written to cg:
   the caller draws the vertices less cg at objects_pose. Returns the object's id, -1 when full or empty. */
int objects_add(const char *name, int type, int number, const GmtMesh *mesh, int coll, float cg[3]);
/* After the load: the GDB's overrides (TYPE = (mass, Ix, Iy, Iz, spring, damper, friction), then the instance's name),
   each object's contact points, the snapshot buffer of the instant replay; the objects are put at their place. */
void objects_finish(void);
int objects_count(void);
int objects_of_type(int type);
/* The type (OBJ_*) of object id, -1 none. */
int objects_type(int id);
/* Its mass (kg, the type's or the GDB's), 0 for no object. */
float objects_mass(int id);
/* Pose of the object's origin (rot column-major, object axes in the world); 0 once taken away or not in use. */
int objects_pose(int id, float pos[3], float rot[9]);
/* The poses the drawing reads: as objects_publish found them, before the drawing, while the steps do not run (the
   steps may move the objects while the main thread draws, simthread.h). */
void objects_publish(void);
int objects_pose_drawn(int id, float pos[3], float rot[9]);
float objects_radius(int id);

/* The collision passes reach them through this (phys_set_objects). */
const PhysObjects *objects_phys(void);
/* The clock the cars' passes use for the objects they wake. */
void objects_set_clock(double now);
/* 1: wakes and stops are written to the replay (the live session); 0 while a replay plays them back. */
void objects_record(int on);

/* Session start (spec 4.7): every track object back to its pose, stopped and asleep; the cars' parts taken away. */
void objects_reset(void);

/* The cars in the search grid (sub_480B90, sub_481980 as landmarks): a car joins the awake list when its vehicle is
   loaded and leaves it when its vehicle goes. key: the caller's (PhysRival.grid). objects_car_place: where it is for the
   pass about to run (its CG, its grid radius: its farthest feeler + 0.1 m). */
void objects_car_enter(int key);
void objects_car_leave(int key);
void objects_cars_clear(void);
void objects_car_place(int key, const float cg[3], float radius);

/* The 40 Hz pass, in the game's order (sub_4625A0): the cars and objects advance (objects_advance: the awake list in
   its order, each object integrated, each car put back in the grid's cells where objects_car_place has it), each car's
   collision pass (physics.c, through objects_phys), objects_pass (awake objects against the others). objects_tick_due:
   the time of the next pass the session owes the objects when no car's pass ran them (no field and the player not
   driving), 0 when none is due by now. */
void objects_advance(double now);
void objects_pass(double now);
double objects_tick_due(double now);

/* The cars' pieces knocked off (spec_circuits 4.9; spec_contact 17): the damage (physics.c) launches them through
   PhysObjects.launch, the object of the piece (car key, type OBJ_WHEEL with the wheel 0..3, OBJ_WING 0 front 1 rear,
   OBJ_PART n for DEBRISn) is set up from the car's instance, which the session gives: */
typedef struct ObjPartMesh {
    const char *name;      /* the instance's name (the GDB's key) */
    const float *big;      /* the vertices of its largest mesh the contact points take (sub_558680's choice, in order) */
    int nbig;
    const float *first;    /* its first mesh's vertices (the cars' vertex test) */
    int nfirst;
    float lo[3], hi[3];    /* the box of its meshes (a wheel's cylinder) */
    float grid_r;          /* its farthest vertex from its origin (the grid's radius) */
    float pivot[3];        /* its pivot on the car (car space) */
    int slot;              /* its car's vehicle slot (the replay's numbers), -1 none */
    int shadow;            /* a shadow of its own once off (the session's rule) */
} ObjPartMesh;
/* The source: the piece of the car (grid key) as above, 0 when the car's model has no such instance; and the grid key of
   a vehicle slot (-1 none), for the replay. Vertices about the instance's pivot, in its own axes. */
typedef int (*ObjPartSource)(int car, int type, int index, ObjPartMesh *out);
typedef int (*ObjSlotCar)(int slot);
void objects_set_part_source(ObjPartSource src, ObjSlotCar car_of_slot);
/* The drawing's pieces (as objects_publish found them): ids 0 .. objects_drawn_count() - 1; a car's piece there gives its
   car key, type, index, whether it casts a shadow of its own, its pose. */
int objects_drawn_count(void);
int objects_drawn_piece(int id, int *car, int *type, int *index, int *shadow, float pos[3], float rot[9]);
/* A car's part's object (-1 none or gone). The drawing places the part there. */
int objects_part_of(int car, int type, int index);
/* A car's parts put back on it (repair, a new session): their objects leave. */
void objects_parts_drop(int car);

/* Instant replay: the live state kept, then given back. */
void objects_save(void);
void objects_restore(void);
/* A replay event of an object (kind REPLAY_EV_OBJECT + type): its recorded state. mode 0: playback (the object takes
   it and wakes); 1: the latest event of a scan wins; 2: the earliest wins (scans: objects_scan_begin first). */
void objects_scan_begin(int mode);
void objects_replay_event(int type, const void *data, int size, double now, int mode);
/* ~Part Torn Off By The Air (port.h): a piece's half the air tore off is a car's part of its piece's type with the index
   + PHYS_CHUNK x its half (physics.h); its events are the port's (REPLAY_EV_CHUNK), taken as objects_replay_event's. */
void objects_replay_chunk(const void *data, int size, double now, int mode);
/* Each frame of a recording (sub_441F00): the awake objects' events (all every 0.25 s, else those moved). */
void objects_replay_frame(double now);

/* Port test tools (test word "conehit"): the track's first object of the type set down at (x, z), still and asleep (its
   id, -1 none); an object's origin, up axis, speed and whether it is awake. */
int objects_test_drop(int type, float x, float z);
int objects_test_state(int id, float pos[3], float up[3], float *speed, int *awake);

/* Since the last call: objects awake now, wakes, objects taken away, time spent in the 40 Hz passes (us). */
void objects_stats(int *awake, int *hits, int *removed, unsigned *us);
/* Since the last call: objects whose state stopped being a number and were taken away (a port safety; race.c logs it). */
int objects_take_unfinite(void);
