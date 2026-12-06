/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* Multibody core of the player's car (spec_multicorps 2, 4, 5, 6): rigid bodies held together by ball joints, hinges and
   bars. Every stage the links are solved exactly at the acceleration level, by Lagrange multipliers, with a critically
   damped return of the position and velocity errors (Baumgarte, omega0 = 288 /s for the player); the system
   A lambda = b, A = J M^-1 J^T, is factorised as L D L^T over a sparse pattern fixed at load, in the order the game's
   local search gives the rows (spec 5.3, 5.4). No allocation: everything lives in MbSys.

   Bodies use the port's convention for their axes: r holds the body's x, y, z axes in world as rows, so a local point p
   is at x + p0 r[0..2] + p1 r[3..5] + p2 r[6..8].

   The real type is a build choice, the port's line PORT_MULTIBODY_FLOAT (port.h). The game keeps every multibody value in
   double and computes its simulation with the x87 at 53 bits of mantissa (spec_multicorps 19, 20): MB_DOUBLE builds it
   so, the PC's build (cmake/sources.cmake, RFV_DEFINITIONS_PC). Without it the type is float, the Vita's (NEON, the
   lighter: spec 12.5, a difference of rounding only); the harness builds either (tools/simtest, -DMB_DOUBLE). */

#ifdef MB_DOUBLE
typedef double mbreal;
#define MB_FLOAT 0
#else
typedef float mbreal;
#define MB_FLOAT 1
#endif

#define MB_BODIES 16
#define MB_CONS 48
#define MB_ROWS 96
#define MB_SLOTS (2 * MB_ROWS)
#define MB_NNZ 2048    /* off-diagonal entries of L, fill included (installed PMs: 212 and 290, no fill) */
#define MB_PROG 12288  /* factorisation and solve programs */
#define MB_PAIRS 2048  /* assembly pairs */
/* The vector form (port, see mb_solve): its largest system, dense cells, SoA cells per component, assembly segments. */
#define MB_VMAX 48
#define MB_VCELLS 4096
#define MB_VSOA 320
#define MB_VSEG 320
#define MB_VPT 128

enum { MB_BALL, MB_HINGE, MB_BAR };

typedef struct MbBody {
    mbreal x[3];         /* CG, world */
    mbreal r[9];         /* axes, world (rows) */
    mbreal v[3];         /* CG velocity */
    mbreal l[3];         /* angular momentum, world */
    mbreal w[3];         /* angular velocity, world: I_w^-1 l (derived) */
    mbreal iw[6];        /* world inverse inertia xx, xy, xz, yy, yz, zz (derived) */
    mbreal m, im;        /* mass and its inverse */
    mbreal in[3], ii[3]; /* principal inertias about the body axes and their inverses */
    mbreal f[3], t[3];   /* efforts about the CG (world): the evaluation's, then with the reactions */
    /* the trial's start (spec_integrateur 2.3, 3.3): state, the start evaluation's raw efforts, stage 1 totals */
    mbreal x0[3], r0[9], v0[3], l0[3], w0[3];
    mbreal fe[3], te[3];
    mbreal f1[3], t1[3];
    int on;              /* integrated (0: parked, a wheel or its carrier torn off) */
    int noturn;          /* its axes and angular momentum are set after each stage (a wheel put back on its carrier) */
} MbBody;

typedef struct MbCon {
    int type, p, n;      /* MB_BALL / MB_HINGE / MB_BAR, the positive and the negative body */
    int row;             /* first row, after the ordering */
    int off;             /* disabled: identity rows, no reaction (spec 4.4) */
    mbreal lp[3], ln[3]; /* ball, bar: the point on P and on N, local */
    mbreal hp[3], up[3]; /* hinge: P's axis and its perpendicular u (local) */
    mbreal hn[3];        /* hinge: N's axis (local) */
    mbreal len;          /* bar: length */
    mbreal lam[3];       /* the multipliers of the last solve (bar: lam[0], signed) */
} MbCon;

typedef struct MbSys MbSys;
struct MbSys {
    int nb, nc, n;
    MbBody b[MB_BODIES];
    MbCon c[MB_CONS];
    mbreal kp, kd;       /* Baumgarte: omega0^2 and 2 omega0 */
    /* rows: their constraint; per slot (2 per row: side P, side N) the body and J = (linear, angular) */
    unsigned char row_con[MB_ROWS];
    unsigned char slot_body[MB_SLOTS];
    mbreal j[MB_SLOTS][6], k[MB_SLOTS][6];
    mbreal rhs[MB_ROWS], lam[MB_ROWS];
    /* A: diagonal then off-diagonal (the latter becomes L D during the factorisation), L, 1/D */
    int nnz;
    mbreal a[MB_ROWS + MB_NNZ], lv[MB_NNZ], id[MB_ROWS];
    /* programs built at load (mb_build): the assembly pairs (slot, slot, target in a), the factorisation, the forward
       and the backward substitutions; then the rows to clear for a disabled constraint */
    int npair, napair;   /* pairs whose slots both have a linear part, then those where one has none (a hinge) */
    unsigned short pair[MB_PAIRS][3];
    int nfac, nfwd, nbwd;
    unsigned short fac[MB_PROG], fwd[MB_PROG / 2], bwd[MB_PROG / 2];
    int any_off;
    /* An unrolled solver for this pattern of rows (spec 5.4: the game has three for its PMs), else the programs:
       assembly, then factorisation and substitution. */
    void (*gen_a)(struct MbSys *s);
    void (*gen_f)(struct MbSys *s);
    int motif;           /* its index, -1 none */
    int compact;         /* 1: the programs even when an unrolled solver exists (the same operations, see mb_solve) */
    int fill;            /* fill-in entries created by the factorisation (0 for every installed PM) */
    int band;            /* half bandwidth of L */
    /* per-stage scratch: each body's free accelerations */
    mbreal acc[MB_BODIES][3], alp[MB_BODIES][3];
    /* The vector form (port, mb_solve_vec): the same operations as the programs, each value with its own chain in the same
       order, laid out for the Cortex-A9's NEON (4 lanes, each the operations of one value). It fits when the rows are
       small fully dense groups (a wheel with its carrier, an axle) each tied to a run of rows of a fully dense trailing
       block (the bars on the body): every installed PM. Columns in elimination order (the groups one after the other,
       each in its rows' order, then the trailing block), rows stored with gaps after each group so that a lane past a
       column's segment only meets zeros (see mb_build). */
    int vec;             /* the pattern fits */
    int vform;           /* 1: mb_solve takes the vector form */
    int vld, vD, vnst, ngrp, nseg, vds;   /* stored rows per column, first row of the trailing block, stored rows, groups,
                                             assembly segments, stored row of the block's first row */
    unsigned char vcol[MB_ROWS];          /* each row's column (elimination index) */
    unsigned char vst[MB_ROWS];           /* each column's stored row */
    unsigned char vgrp[MB_ROWS][6];       /* per group: first column, rows, first stored row, first bar column, bars,
                                             first stored bar row */
    int nbat;
    unsigned char vbat[MB_ROWS][5];       /* batches of groups of one shape, solved side by side: count (1, 2, 4), groups */
    unsigned short vsoa[MB_SLOTS];        /* each slot's SoA cell */
    unsigned short vbsoa[MB_BODIES][2];   /* each body's SoA cells */
    unsigned short vbs0[MB_BODIES + 1];   /* each body's slots in vbs, in slot order */
    unsigned char vbs[MB_SLOTS];
    unsigned short vseg[MB_VSEG][5];      /* assembly: K's cell, J's first cell, first cell of A, groups of 4, body */
    unsigned short vz[MB_ROWS][2];        /* per column: first cell and length of the stored rows to clear */
    unsigned char vbz[MB_ROWS][2];        /* per group column: first stored bar row and bars to clear */
    mbreal vm[MB_VCELLS] __attribute__((aligned(16)));   /* A, then L D (lower, by columns) */
    mbreal vl[MB_VCELLS] __attribute__((aligned(16)));   /* L */
    mbreal vy[MB_VMAX * 2 + 8] __attribute__((aligned(16)));   /* right-hand side, y, lambda (stored rows) */
    mbreal vid[MB_VMAX];                  /* 1 / D per column */
    mbreal vids[MB_VMAX * 2 + 8] __attribute__((aligned(16)));  /* the same by stored rows, 0 in the gaps */
    mbreal vj[6][MB_VSOA] __attribute__((aligned(16)));  /* J by component, SoA (runs of each body, zeros between) */
    mbreal vk[6][MB_VSOA] __attribute__((aligned(16)));  /* M^-1 J likewise */
    /* The rows (vec_rows): the links' points (bars' P side in row order, their N side from vpn, then the balls' P and N
       sides), worked out per run of one body four at a time; then the bars four at a time. */
    int npt, nprun, nbar, nball, vpn, vpb;            /* points, runs, bars, balls, first N point of a bar, of a ball */
    unsigned char vpcon[MB_VPT][2];                   /* each point's link and side (0: P, lp; 1: N, ln) */
    unsigned char vprun[MB_VPT][3];                   /* runs of one body: body, first point, points */
    unsigned char vbar[MB_CONS], vball[MB_CONS];      /* bars in row order, balls */
    unsigned char vbq[MB_CONS];                       /* per quad of bars: 1 J's P cells, 2 N cells, 4 rows consecutive */
    mbreal vpc[3][MB_VPT] __attribute__((aligned(16)));   /* local point */
    mbreal vpr[3][MB_VPT] __attribute__((aligned(16)));   /* arm in world */
    mbreal vpv[3][MB_VPT] __attribute__((aligned(16)));   /* velocity */
    mbreal vpq[3][MB_VPT] __attribute__((aligned(16)));   /* free acceleration */
    mbreal vpx[3][MB_VPT] __attribute__((aligned(16)));   /* the body's CG */
    mbreal vbl[MB_CONS + 4] __attribute__((aligned(16)));  /* bars' lengths */
};

/* Bodies and links are added with their data, then mb_build orders the rows and prepares the programs. */
void mb_reset(MbSys *s, mbreal omega0);
int mb_add_body(MbSys *s, mbreal mass, const mbreal inertia[3]);
void mb_body_mass(MbBody *b, mbreal mass, const mbreal inertia[3]);
int mb_add_ball(MbSys *s, int p, int n, const mbreal world_point[3]);
int mb_add_hinge(MbSys *s, int p, int n, const mbreal world_axis[3]);
int mb_add_bar(MbSys *s, int p, int n, const mbreal world_p[3], const mbreal world_n[3]);
/* The local data of a link from world points / axes on the bodies as they stand. */
void mb_ball_set(MbSys *s, int c, const mbreal world_point[3]);
void mb_hinge_set(MbSys *s, int c, const mbreal world_axis[3]);
void mb_bar_set(MbSys *s, int c, const mbreal world_p[3], const mbreal world_n[3]);
int mb_build(MbSys *s);

/* A body's derived quantities (world inverse inertia, angular velocity from l) after its axes or l changed. */
void mb_derive(MbBody *b);
/* Its angular momentum from an angular velocity (world). */
void mb_set_w(MbBody *b, const mbreal w[3]);

/* The links' reactions for the efforts in f, t of every body (added to them): geometry, free accelerations, right-hand
   side, assembly, factorisation, solve, reactions (spec 5.1, 5.5). */
void mb_solve(MbSys *s);
/* Port check: the older form (unrolled or programs, as s->compact says) and the vector form on the same efforts, their
   results compared to the bit; returns the values that differ, the older form's results kept. */
int mb_solve_check(MbSys *s);
/* Port tool (the "prof phys:" line): called, when set, at the end of each part of mb_solve. */
enum { MB_LAP_ROWS, MB_LAP_ASM, MB_LAP_FAC, MB_LAP_REACT };
extern void (*mb_lap)(int part);
/* Harness check: the right-hand side again with the efforts as they are (0 once solved); its largest value and row. */
mbreal mb_residual(MbSys *s, int *row);

/* Stages (spec 6.2, 6.3): stage 1 saves the start and moves over h/2 with the start's velocities and the efforts in
   f, t; stage 2 moves over h from the saved start with the middle's velocities and efforts. */
void mb_stage1(MbBody *b, mbreal h2);
void mb_stage2(MbBody *b, mbreal h);
void mb_restore(MbBody *b);
/* The game's check of a trial on a body (spec_integrateur 2.2): from the stage 1 totals (f1, t1) and those in f, t. */
mbreal mb_ratio(const MbBody *b);

#ifdef MB_GEN
#include <stdio.h>
/* Harness: the C of the unrolled solver of this system's pattern, as motif number id (see the end of mbody.c). */
void mb_emit(const MbSys *s, int id, FILE *f);
#endif

/* Small helpers. */
void mb_to_world(const mbreal r[9], const mbreal p[3], mbreal out[3]);
void mb_to_local(const mbreal r[9], const mbreal p[3], mbreal out[3]);
void mb_rotate(const mbreal r0[9], const mbreal th[3], mbreal r[9]);
void mb_rotate_local(mbreal r[9], const mbreal v[3]);
void mb_point_vel(const MbBody *b, const mbreal p[3], mbreal out[3]);
void mb_push(MbBody *b, const mbreal p[3], const mbreal f[3]);
