/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The deformation of the cars' bodies (vehgfx.cpp: sub_58F0A0 reads the damage file's [VERTEX] keys, sub_58A010 prepares
   each deformable instance, sub_58CF10 / sub_58CD40 put an operation in its list, sub_58A830 moves the vertices;
   spec_deformation.md). One rule for the collision hull of the physics (physics.c: the other cars' feelers meet the
   dented hull) and for the drawn meshes (spin.c), so that both move the same way:
   - the settings: DefaultLimit, RestrictionLimit / RestrictionSphere, ForceFieldSphere, kept squared as the game keeps
     them;
   - the list of a car's operations (20 at most, in time order), what a new one or a new time asks to be done again;
   - one operation on a set of vertices: a dent, the trim to 7.5 cm (the repair at a stop), the full repair (a car reset
     in its garage, the return to the monitor among them).
   Each vertex moves by its own place, its rest place and the operation only (never by its neighbours): two meshes, two
   seams or two copies of one place always move together. The port's own rules for the drawn meshes (DeformRule) keep
   that property. */

#include <stddef.h>

#define DEFORM_OPS 20

/* An operation's type (the game's numbers, sub_58A830): 1 brings every vertex within 7.5 cm of its rest place (sub_58CFC0:
   the repair at a stop, class 5), 2 puts every vertex back at its rest place (sub_58D010: the reset of a car with the
   first argument 0, class 1, sub-type 8). Until 28 November 2026 the port took 1 for the full repair and 2 for the trim
   (spec_deformation 3, "Corrections of 28 November 2026"). */
enum { DEFORM_DENT = 0, DEFORM_TRIM = 1, DEFORM_REPAIR = 2 };

/* An operation (sub_58CD40's 36 bytes): its type, the time it is ordered by, the point and the vector (car space; a dent
   only) and the vector's length. Two operations are the same when the nine values are (the game compares them). */
typedef struct DeformOp {
    int type;
    float time;
    float p[3];
    float v[3];
    float len;
} DeformOp;

/* A body's list (one per deformable instance in the game; the same operations go into every list of a car, so the port
   keeps one per car): the time the vertices are at, and the operations. */
typedef struct DeformList {
    float time;
    int n;
    DeformOp op[DEFORM_OPS];
} DeformList;

/* A RestrictionSphere (lim2: the RestrictionLimit before it, squared) or a ForceFieldSphere (lim2 unused). */
typedef struct DeformSphere {
    float c[3];
    float r2;
    float lim2;
} DeformSphere;

/* The damage file's vertex keys (sub_58F0A0 reads them on every line of the file, whatever its section; DefaultLimit and
   RestrictionLimit 1 when absent). */
typedef struct DeformSettings {
    float lim2;
    DeformSphere *restrict_s;
    int nrestrict;
    DeformSphere *field;
    int nfield;
    float lim_max; /* the largest limit a vertex can have (m): DefaultLimit (a sphere only lowers it) */
} DeformSettings;

/* The port's own rules for the drawn meshes (port.h: ~Dent Falloff, ~Dent Crush Along The Hit, ~Dent Folds, ~Dent Fold
   Length, ~Dent Yield Memory). All zero but crush 1: the game's dent. The physics' hull always takes the game's. */
typedef struct DeformRule {
    int bell;       /* the weight (1 - s^2)^2 of s = d / rho instead of the game's 1 - s */
    float crush;    /* > 1: a vertex further along the push than the point counts as crush times nearer */
    float folds;    /* the weight times 1 + folds cos(2 pi a / fold_len), a the vertex's place along the push */
    float fold_len; /* m */
    int yield;      /* a vertex goes along the push only as deep as this dent asks, less what it already is */
} DeformRule;

/* The settings from a damage file's text (0 text: the game's defaults, no sphere). Freed by deform_settings_free. */
void deform_settings_read(DeformSettings *s, const char *text);
void deform_settings_free(DeformSettings *s);
/* A vertex's limit, squared (sub_58A010): DefaultLimit, or the smallest RestrictionLimit of the spheres that hold its
   rest place when smaller. */
float deform_limit2(const DeformSettings *s, const float rest[3]);

/* The list of operations (sub_58CD40, sub_58A830). deform_list_put: the operation joins the list at its time (after the
   ones of the same time); one already there (the same nine values) is not added again; a repair of either kind joins
   only a list that holds an operation (sub_58CFC0, sub_58D010: an empty list is left as it is, its time too); a full
   list first loses a trim that follows a repair of either kind, or a full repair at its head or after another full
   repair, else its smallest dent. Then the list is brought to the operation's time: deform_list_to. deform_list_to: the vertices of the list brought to the time t. Both fill a plan: reset (the vertices
   go back to their rest places first) and the operations [from, n) of the list with a time up to t, to apply in order
   (from = n: nothing). from_hint: the index to start at when t does not go back (-1: the first after the list's time). */
typedef struct DeformPlan {
    int reset;
    int from;
    float t;
} DeformPlan;
void deform_list_put(DeformList *l, const DeformOp *op, DeformPlan *plan);
void deform_list_to(DeformList *l, float t, int from_hint, DeformPlan *plan);
/* Whether the plan has something to do. */
int deform_plan_any(const DeformList *l, const DeformPlan *plan);
/* The list emptied, its time 0 (sub_58FAF0: the restart of a session). */
void deform_list_clear(DeformList *l);

/* A set of vertices one operation moves: n places (stride floats apart) and their rest places (rest_stride), each one's
   limit squared; fields: for each ForceFieldSphere f of the settings, the vertices it can reach (field_v[field_at[f] ..
   field_at[f + 1]), sub_58A010: a rest place nearer the centre than the sphere's radius plus the vertex's limit). */
typedef struct DeformSet {
    int n;
    float *pos;
    int stride;
    const float *rest;
    int rest_stride;
    const float *lim2;
    const int *field_at;
    const int *field_v;
} DeformSet;

/* The vertices a set's ForceFieldSpheres can reach (deform_field_lists): field_at gets nfield + 1 entries, field_v the
   list (malloc'd, 0 when there is none); returns the list's length, -1 without memory. */
int deform_field_lists(const DeformSettings *s, const float *rest, int rest_stride, const float *lim2, int n, int **field_at, int **field_v);

/* One operation on a set (sub_58A830's cases): a dent (rule 0: the game's), the trim (type 1: every vertex within 7.5 cm
   of its rest place), the full repair (type 2: the rest places). Returns the vertices moved by it. reach: for a dent, the
   distance from the point within which a vertex can move (rho, with the rule's crush); a set whose every place is
   farther needs no call. */
int deform_apply(const DeformSettings *s, const DeformRule *rule, DeformSet *set, const DeformOp *op);
float deform_reach(const DeformRule *rule, const DeformOp *op);
/* The set back to its rest places. */
void deform_reset(DeformSet *set);
