/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* Occlusion (port, not in the game; "Occlusion culling" in PORTING.md). The game sends every mesh that passes its
   LOD and the planes of the view (spec_perf 3.2); the console's GPU pays for every triangle sent, seen or not. The
   port leaves out what cannot give a pixel, by object and by piece of 128 triangles, never a triangle alone, and only
   when a test that cannot be wrong says so: the picture stays the same. This file is plain C: the tests themselves
   and, for the emulator only, a reference picture drawn by the processor that says what really was hidden. What is
   built are the three tests below, which need nothing in front: what hides (the track, the other cars, the cockpit)
   is measured by the reference picture but not used (PORTING.md says why). */

/* A piece: this many indices of a mesh, in its own order (track.c's PIECE_IDX). */
#define OCCL_PIECE_IDX 384

/* ---- back faces by piece ----
   A piece of a single-sided material whose triangles all turn their back to the eye gives no pixel: the GPU would
   remove each of them after having worked its vertices. The cone is made once from the triangles: every back normal
   lies within its angle of the axis. With the piece's bounding sphere (centre c, radius r), all the triangles show
   their back to an eye e when (e - c).axis >= cut |e - c| + r, cut the sine of the cone's angle. The cone is taken 0.02
   wider in cosine than the normals need (measured from the axis as it is stored) and the sphere a hair larger: a
   triangle left out is at least a degree past edge-on, far from the GPU's own rounding. The game's meshes wind their
   front faces clockwise seen from the front (Direct3D), which the port's mirrored view turns into GL's
   counter-clockwise: the back normal is the right-hand normal of the stored order. */
typedef struct OcclCone {
    int8_t axis[3]; /* the mean of the back normals, 127 long or so */
    uint8_t cut;    /* the sine, in 254ths rounded up; 255: no test (double-sided, too open, a triangle without a sure normal) */
} OcclCone;
/* From the triangles idx[0..count) (positions lead each vertex of `stride` bytes). */
void occl_cone_make(OcclCone *out, const void *verts, int stride, const uint16_t *idx, int count);

/* ---- the tests of a view ----
   track.c opens a view for each scene it draws (the main view, the rear view) and closes it; in between the track's
   batches and pieces and the cars' parts and pieces ask whether they can give a pixel. A box (centre c, half extents e,
   in the space of a model-view) is left out when:
   - OCCL_BY_VIEW: it lies outside one side of the view volume (its clip-space extents, which hold its eight corners);
   - OCCL_BY_SMALL: the rectangle of its corners on the screen holds no pixel centre in one direction (the GPU colours
     a pixel only when its centre lies in a triangle; pixel centres are at half-integers, one sample a pixel), an eighth
     of a pixel kept around it for the GPU's own rounding.
   A piece of a single-sided material is also left out when all its triangles show their back (OCCL_BY_BACK).
   Port key ~Occlusion Culling="0" (rfvita_options.ini) turns all of it off (1 by default on the console, 0 in the
   emulator: see track_draw); ~Occlusion Parts is the sum of the tests kept (the values above; 7 by default), to find a
   faulty one. Only the cars' parts are tested (spin.c): the track keeps its own tests (track.c). */
typedef struct OcclPiece {
    float c[3], e[3];
    float rq;      /* the box's half diagonal (2 % and 1 cm more) times the length of the cone's stored axis */
    OcclCone cone;
} OcclPiece;
/* The box of the triangles idx[0..count), a hair larger, grown by `grow`; the cone when `cone` is set, else none. */
void occl_piece_make(OcclPiece *out, const void *verts, int stride, const uint16_t *idx, int count, float grow, int cone);

/* A model-view ready for the tests of the open view: clip matrix and the eye in the model's space. */
typedef struct OcclXf {
    float m[16];
    float eye[3];
} OcclXf;
void occl_view_begin(int mirror, int w, int h, const float proj[16], float near_plane, float far_plane, unsigned parts);
void occl_view_end(void);
/* 1 while a view is open with at least one test on. */
int occl_view_on(void);
void occl_xf(OcclXf *x, const float mv[16]);
/* An object (a batch of the track, a part of a car, a car). 0: send it; else the reason (OCCL_BY_*). tris: its
   triangles, for the counts. *inside (when given): 1 when the box lies wholly inside the view volume, so that its
   pieces need not be tested against it. */
int occl_test_box(const OcclXf *x, const float c[3], const float e[3], int tris, int *inside);
/* The tests that may leave out a piece of an object that passed (a sum of OCCL_BY_*; 0: none, its pieces need no
   look): the view's unless the object lies inside it (`inside`, from occl_test_box), the backs' when some piece has a
   cone (`cones`), the pixel centres' when a piece could fit in a pixel at the object's distance (emin: the smallest
   half extent of its pieces' boxes). */
unsigned occl_piece_tests(const OcclXf *x, const float c[3], const float e[3], float emin, int cones, int inside);
/* A piece, with the tests occl_piece_tests gave. */
int occl_test_piece(const OcclXf *x, const OcclPiece *piece, int tris, unsigned tests);
/* Triangles left out by a test the caller made itself (reason OCCL_BY_*), for the counts; and triangles of pieces
   left out that were sent after all (occl_count_sent: a short gap between two stretches of a car's part). */
void occl_count_out(int reason, int tris);
void occl_count_sent(int tris);
/* Draws the caller had to add because the pieces kept of a mesh do not follow each other. */
void occl_count_draws(int n);
/* The "prof cull:" line of log.txt: means per frame since the last call. */
void occl_stats_line(char *out, size_t cap, int frames);

/* ---- the reference picture (emulator tests: "occlref=N" in vita3k.txt) ----
   Every N frames the views' draws are also handed over here, by mesh, with what the port's culling decided for each
   piece; the processor draws them at the screen's size with a depth buffer and counts, by piece, the pixels that pass.
   It gives the share of the triangles sent that lies in pieces without one visible pixel (and which opaque surfaces hid
   them: the watched car's own, the track's, the other cars'), and it proves the culling: a piece left out must not
   have a pixel. */
enum { OCCL_TRACK, OCCL_OWN, OCCL_CAR, OCCL_KINDS };
enum { OCCL_OPAQUE, OCCL_TESTED, OCCL_BLENDED };
/* Why a piece was left out (bits). */
enum { OCCL_BY_VIEW = 1, OCCL_BY_BACK = 2, OCCL_BY_SMALL = 4 };

typedef struct OcclDraw {
    const void *verts;   /* positions lead each vertex */
    int stride;
    const uint16_t *idx;
    int count;           /* indices */
    const float *mv;     /* model-view, GL column-major */
    int kind, mode;
    int cull;            /* back faces removed */
    /* What the port decided: for the whole mesh, or (drop, one byte for each piece of OCCL_PIECE_IDX indices) by piece. */
    int drop_all;
    const uint8_t *drop;
} OcclDraw;

/* Test word: a reference picture every `every` frames (0 off). occl_ref_tick once a frame; occl_ref_on while this
   frame's views are recorded. */
void occl_ref_setup(int every, int dump);
/* Where its buffers come from (the emulator's GPU heaps: the newlib heap has no room left in a heavy session). */
void occl_ref_memory(void *(*alloc)(size_t bytes), void (*release)(void *block));
void occl_ref_tick(void);
int occl_ref_on(void);
/* A view's scene: view 0 the main view, 1 the rear view; proj GL column-major; front_ccw as glFrontFace. */
void occl_ref_begin(int view, int w, int h, const float proj[16], int front_ccw, float near_plane, float far_plane);
void occl_ref_draw(const OcclDraw *d);
/* Ends the scene: the pictures are drawn and its lines written through `log` ("occl ref ..."). */
void occl_ref_end(const char *what, void (*log)(const char *line));
/* The depth margin shared by the reference and the tests: a surface at 1/w = q hides one at q2 only when
   q2 < q - occl_q_margin(q, near_plane). */
float occl_q_margin(float q, float near_plane);
