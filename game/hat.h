/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* The game's ground (its "HAT", htree.cpp; PORTING "Curved ground (the game's rule)", spec_sol_hat): the triangles of
   the scene's HATTarget meshes are cut in four, their heights smoothed, the pieces put back together where they agree,
   and every triangle left carries a surface of the second degree through its corners and the middles of its sides,
   h(x, z) = a x^2 + b z^2 + c xz + d x + e z + f, lowered by its material's Sink. A query takes the triangle under
   (x, z) whose surface is nearest a height, none higher than a reach above it; the triangle found last time is tried
   first. Everything here is computed in double, in the game's order of operations (the build is checked against the
   files the game writes, UserData/LOG/HAT). Nothing of the machine: track.c gives the triangles and asks. */

/* The version of what hat_build makes and of HatTri: part of the key of the port's cache of a track's ground
   (track.c ground_key). Raise it with any change of the build's result or of the structures kept in the file. */
#define HAT_VERSION 2u

/* One triangle of a HATTarget mesh, as the scene gives them: instances in the scene's order, each mesh's triangles
   in the file's. */
typedef struct HatIn {
    float p[9];  /* x y z of the three vertices */
    uint8_t ter; /* its material's terrain block (255: none, the triangle is left out as in the game) */
    uint8_t pit; /* port: the pit object it belongs to (0 none), kept by the triangles made of it */
} HatIn;

/* A triangle of the ground. Its three sides are the game's (x, z) is inside when A x + B z >= C for each, A, B and C
   floats the side's two corners give (hat.c, tri_side); they are worked out again from the corners at each test rather
   than kept (port: 64 bytes a triangle instead of 88, the same values; PORTING "Cost of the simulation"). */
typedef struct HatTri {
    double c[6];   /* a b c d e f */
    int32_t v[3];  /* its corners in Hat.vxz */
    uint8_t ter, pit;
    uint8_t flag; /* the game's: it lies over or under another triangle (the AI's and the corners' probes then do not
                     keep it as "the triangle of last time") */
    uint8_t turn; /* bit k: side k (corners k, k + 1) is turned (A, B and C negated) */
} HatTri;

/* What the build made, for the checks against the game's files (the "hatdump" test word): the triangles' corners
   (x, height, z), the heights of the middles of their sides (0-1, 1-2, 2-0), before Sink. */
typedef struct HatCheck {
    float x[3], z[3];
    double h[3], m[3];
} HatCheck;

typedef struct Hat {
    HatTri *tri;
    int count;
    float *vxz;   /* the triangles' corners, x and z, each shared by the triangles that have it */
    int vcount;
    /* Port: the cells that find the triangles under a point (the game has a tree per cell of a 64 x 64 grid; a
       search structure only, the answers are the triangles' own). */
    float x0, z0, cell;
    int w, h;
    int *start, *items;
    uint16_t *kbox; /* per item: the triangle's widened box x0, x1, z0, z1 within its cell, in 1/65535 of the cell,
                       rounded outward (a point the box keeps is never left out) */
    /* Counts of the build (the load's log line). */
    int in_count, used, cut, kept4, kept2, kept1, removed, flagged, planes, failed;
    int planes_only; /* built as the scene's triangles, each its plane (hat_build's planes) */
    unsigned peak_kib;
} Hat;

/* Builds the ground from the n triangles of the scene. dry and sink: the terrain blocks' Dry and Sink (a triangle
   whose block has Dry 0 is left out, as in the game). planes: 0 the game's ground; 1 (port, when memory is short or
   for a comparison) the triangles the game keeps, as they are, each one carrying its plane (no smoothing, no cut:
   the flat ground the port had before), Sink and the flags as for the game's. check: when not 0, receives the array
   of the HatCheck of the triangles (hat_check_free). alloc: the caller's allocator (0: malloc; the blocks are freed
   with free). Returns 0 when memory runs short (nothing is left allocated). */
typedef void *(*HatAlloc)(size_t bytes);
int hat_build(Hat *hat, const HatIn *in, int n, const float *dry, const float *sink, int ter_count, int planes, HatCheck **check,
              HatAlloc alloc);
void hat_free(Hat *hat);
/* The bytes the ground keeps (triangles, corners, cells). */
size_t hat_bytes(const Hat *hat);
void hat_check_free(HatCheck *check);

/* The ground as bytes, for the port's cache of a track's ground (the game keeps its own, UserData/LOG/HAT): out and
   in take or give exactly that many bytes (1) or fail (0). hat_read checks the sizes and a sum of the bytes; 0 when
   the bytes are not a ground of this build of the program (nothing is left allocated). */
typedef int (*HatIo)(void *ctx, void *buf, size_t bytes);
int hat_write(const Hat *hat, HatIo out, void *ctx);
int hat_read(Hat *hat, HatIo in, void *ctx, HatAlloc alloc);

/* The game's query (sub_5533A0 over the triangles under the point): the triangle under (x, z) whose surface is nearest
   y, above or below, none higher than y + up; the first one met keeps a tie. hint (1 + a triangle, 0 none) is tried
   first and kept, without looking at any other, while (x, z) is inside it and its surface is not higher than y + up,
   unless keep_flagged is 0 and the triangle is flagged. pit_on: 0, or the table that tells whether a pit object is
   there (a triangle of a pit object that is not is passed over; port). Returns 1 + the triangle (0: none) and its
   surface's height; tests counts the triangles looked at. Reads the ground only. */
int hat_query(const Hat *hat, double x, double y, double z, double up, int hint, int keep_flagged, const unsigned char *pit_on, double *h,
              unsigned *tests);
/* The surface's normal at (x, z) in a triangle: (-dh/dx, 1, -dh/dz), normed (the game computes it with x and z
   rounded to float). */
void hat_normal(const HatTri *t, double x, double z, float n[3]);
