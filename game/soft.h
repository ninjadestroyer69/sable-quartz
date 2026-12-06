/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The port's soft pieces (port tool, not in the game; port.h ~Soft Pieces; PORTING "Pieces half torn off and soft
   bodies (port choice)"). A piece's drawn mesh is cut into a few rigid panels (a grid of cells over the piece's box: 4
   columns along its length, 1 or 2 rows across its plate) joined by hinges along the cells' shared sides. A panel keeps
   its size and its shape: it only turns and moves as a whole; two panels only pivot about the side they share (folds,
   twists, flutter, never a stretch). Each hinge has a bending stiffness and a plastic set (a fold past its yield stays);
   a hinge breaks past a fold (where both panels stay held) or when the simulation tears the panels apart (a piece's half
   torn off by the air, physics.c). The panels are rigid bodies stepped by extended position based dynamics (positional
   and angular constraints with a compliance, solved once per short sub-step: Mueller, Macklin et al., "Detailed Rigid
   Body Simulation with Extended Position Based Dynamics", 2020): the hinges are two points held together, the mounts
   three points held to the frame, the bending an angle held to its set. Ideas of node-and-beam bodies and of panels on
   breaking mounts: Rigs of Rods and SLRR REV's notes (ideas only: no line of their code is taken). Drawing only:
   nothing of the simulation reads it. */

#define SOFT_COLS 4
#define SOFT_ROWS 2
#define SOFT_PANELS (SOFT_COLS * SOFT_ROWS)
#define SOFT_HINGES ((SOFT_COLS - 1) * SOFT_ROWS + SOFT_COLS * (SOFT_ROWS - 1))
/* The bodies a piece's state holds: its panels, then the groups of a panel's triangles that came off it alone (spin.c
   soft_settle: a group of triangles that nothing joins any more to what holds the piece falls as a body of its own). */
#define SOFT_BODIES 16

/* The port's values (port.h): a panel's swing about its hinge as a frequency (Hz) and its damping ratio, the fold past
   which a hinge keeps its set (rad), the fold from flat past which a hinge breaks (rad). */
typedef struct SoftRule {
    float freq, damp, yield, brk;
} SoftRule;

/* The panels of a piece: its box (the axes of its frame: the car's, or its object's), the box's axis a along which the
   columns run (the simulation's halves: x when the box is at least as long in x as in z, else z), its plate's normal
   c (the axis the faces of its meshes look along most, a excepted) and b the other one; nu columns, nv rows (2 when the
   plate is at least three times wider in b than thick in c, else 1). Panel p = column + nu row. Its hinges' axes run
   along their sides at hc[h] along c: the plate's middle, or the middle of the material that crosses the side (spin.c
   soft_group_geometry: a wing of two elements folds about one of them, not about the air between them); a hinge no
   material crosses is apart (its panels are not joined: what they hold rests on other hinges or on nothing), a panel
   whose cell holds no triangle is empty (never drawn, never stepped); blo, bhi: each panel's triangles' box at rest
   (its cell's, the plate's whole thickness, until the meshes are read), where its corners meet the ground. PORTING
   "Nothing hangs on nothing: pieces and panels without a support (port choice)". */
typedef struct SoftLayout {
    int a, b, c;
    int nu, nv;
    float lo[3], hi[3];
    float hc[SOFT_HINGES];
    unsigned apart, empty;
    float blo[SOFT_PANELS][3], bhi[SOFT_PANELS][3];
} SoftLayout;

/* The layout of the box lo..hi whose faces' normals summed (absolute, area-weighted) along x, y, z are area[]. */
void soft_layout(SoftLayout *L, const float lo[3], const float hi[3], const float area[3]);
/* The panel whose cell holds the point (outside the box: the nearest). */
int soft_panel_of(const SoftLayout *L, const float p[3]);
/* The hinges crossed going from panel p to panel q along the grid (columns first): a bit per hinge. */
unsigned soft_hinges_between(const SoftLayout *L, int p, int q);
/* A point's distance to the axes of the given hinges (a bit per hinge), the largest. */
float soft_side_distance(const SoftLayout *L, unsigned hinges, const float p[3]);
/* The panels of the half 1 (low along a) or 2 (high): a bit per panel. */
unsigned soft_half_panels(const SoftLayout *L, int half);
/* The hinges between the two halves. */
unsigned soft_half_hinges(const SoftLayout *L);

typedef struct SoftBody {
    SoftLayout L;
    int np, nh;                        /* np: its bodies (its ng panels, then the groups come off alone: soft_spare) */
    int ng;
    float c0[SOFT_BODIES][3];          /* each body's rest centre (its cell's middle, the plate's middle) */
    float in[SOFT_BODIES][3];          /* its inertia per unit mass, its own axes */
    float x[SOFT_BODIES][3], q[SOFT_BODIES][4], v[SOFT_BODIES][3], w[SOFT_BODIES][3];
    float hold[SOFT_BODIES];           /* 0 free; > 0 its mounts hold it to its rest by that share */
    float blo[SOFT_BODIES][3], bhi[SOFT_BODIES][3]; /* its triangles' box at rest: its corners on the ground */
    unsigned char ha[SOFT_HINGES], hb[SOFT_HINGES];
    float he[SOFT_HINGES][2][3];       /* each hinge's two ends at rest */
    float set[SOFT_HINGES];            /* its fold at rest now (rad, its plastic set) */
    float hk[SOFT_HINGES];             /* its bending stiffness's share (1; a hanging half's loose crease less) */
    float fold[SOFT_HINGES];           /* its fold at the end of the last step */
    unsigned broken;                   /* hinges broken: the drawing's (a fold past the break) and the simulation's */
    unsigned gone;                     /* panels not drawn (a half torn off, or the rest of a half's object) */
    /* Panels come off: held by no hinge to the panels the piece's mounts hold (on a car) or to its object's middle (a
       piece knocked off): no mount holds them, and their pose (x, q, v, w) is the world's, not the frame's (spin.c).
       PORTING "Nothing hangs on nothing: pieces and panels without a support (port choice)". */
    unsigned loose;
    /* The panels that rest on what holds the piece now (spin.c soft_geo_anchors: on its car, those its mounts hold whose
       triangles touch the body or a piece still on it, in its mode); 0: the panels its mounts hold. A hinge breaks only
       where every panel stays joined to one of them; what is joined to none comes off (spin.c soft_settle). */
    unsigned anchor;
    float damage;                      /* 0..0.9: the stiffness lost to the dents */
    int quiet;                         /* steps in a row without motion */
} SoftBody;

/* What the frame gives a piece, in its own axes (the car's, or a free piece's object's): g the specific force (gravity
   less the frame's acceleration, m/s^2), air the air's velocity past the frame (m/s), lift the downforce per (m/s)^2 along
   -y of a wing's panels lift_on (a bit per panel), ground_y the ground's height (-1e30 none), ground_v the ground's
   velocity past the frame, hold the factor of the mounts (1 a piece on its car), t the time (the flutter's phase);
   ground_p, when given, each panel's own ground height (the panels come off, in the world: the track under each one). */
typedef struct SoftEnv {
    float g[3], air[3], lift, ground_y, ground_v[3], hold, t;
    unsigned lift_on;
    const float *ground_p;
} SoftEnv;

/* A panel's corner on the ground at the end of a step: the deepest one's place and its slide speed. */
typedef struct SoftContact {
    int on;
    float p[3], slide;
} SoftContact;

/* The panels of the layout at rest, every one held, every hinge whole. */
void soft_build(SoftBody *s, const SoftLayout *L);
/* A body of its own for a group of panel p's triangles (their box at rest lo..hi), p's pose, velocities, centre and
   inertia: its index, -1 when every body is taken. The caller makes it loose (spin.c). */
int soft_spare(SoftBody *s, int p, const float lo[3], const float hi[3]);
/* A push: every panel whose centre is within reach of p takes dv by 1 - d / reach. */
void soft_kick(SoftBody *s, const float p[3], const float dv[3], float reach);
/* The panels of the mask only over dt (sub-steps of at most 1/480 s; a hinge between two of them, the others untouched):
   returns 1 when one of them moved by more than 0.1 mm. A hinge breaks past the rule's fold only where it leaves no
   panel the mounts reach held by nothing (soft_needed). */
int soft_step(SoftBody *s, const SoftRule *r, const SoftEnv *e, float dt, SoftContact *c, unsigned only);
/* The present panels that are not loose reached from the panels from through hinges that hold (neither broken nor with
   a panel gone or loose). */
unsigned soft_cluster(const SoftBody *s, unsigned from);
/* Panel p's pose now: a point x of the panel at rest goes to t + M (x - c0[p]), M[3 i + j] the row i, column j of its
   turn (a normal n goes to M n). */
void soft_pose(const SoftBody *s, int p, float m[9], float t[3]);
/* The hinges whose break would leave a panel the anchors (SoftBody.anchor; else the mounted ones) reach now held by none
   of them (all of them when none is: then the present panels must stay one piece). A panel they no longer reach (loose,
   or cut off by a change of the mounts) asks for none. */
unsigned soft_needed(const SoftBody *s);
/* Each hinge's fold (SoftBody.fold) from the panels' poses as they are (a state set from a record, spin.c). */
void soft_refold(SoftBody *s);
/* Port tool (the log's report): the widest gap between the two sides of a hinge that holds (m). */
float soft_hinge_gap(const SoftBody *s);
/* Whether any panel is away from its rest by more than 0.1 mm or 0.1 mrad. */
int soft_moved(const SoftBody *s);
