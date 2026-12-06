/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

/* The rear view's geometry and the cockpit's moving parts, as the game computes them (spec_retros_cockpit.md):
   the mirror's plane at the car's load and the reflected eye of Moving Rearview (1.4, 1.5), the virtual mirrors' quads
   (2), the cockpit's vibration (6) and the wipers (5). Pure functions, the car's frame (+x left, +y up, +z back). */

/* The colour the game fills the rear view's map with when the view is made or switched off: the address 0x00686B75
   passed where Direct3D's Clear takes an ARGB colour (spec_retros_cockpit 1.1). */
#define RV_CLEAR_R (0x68 / 255.0f)
#define RV_CLEAR_G (0x6B / 255.0f)
#define RV_CLEAR_B (0x75 / 255.0f)

/* The mirror at the car's load (sub_58E8D0): the plane halfway between the default eye E and MirrorPos M, its normal
   towards the eye, its centre at M's x and y, and its edges seen from E under Rearview Width and Rearview Height. valid 0
   when E = M or the normal has no z: the rear view then keeps its base pose. */
typedef struct RvMirror {
    int valid;
    float n[3], c[3];
    float left[3], right[3], top[3], bottom[3];
} RvMirror;
void rv_mirror_shape(const float eye[3], const float mirror_pos[3], float width_deg, float height_deg, RvMirror *m);

/* Moving Rearview (sub_58E350), the cockpit view only: eye the current eye (car frame); bits the key (1 position,
   2 aim and vertical field). pos gets the reflected eye with bit 1 (else left alone), fwd and up the aim from it to the
   mirror's centre with the car's up, and vfov (radians) the angle the mirror's top and bottom make there, with bit 2
   (returns 2 when the aim was set). */
int rv_moving(const RvMirror *m, const float eye[3], int bits, float pos[3], float fwd[3], float up[3], float *vfov);

/* The virtual mirrors (sub_438100, sub_4380A0): centre, left and right, in pixels of the interface's zone (x right,
   y down); frame 1 gives the black frame 2 px larger. Rearview 1: the three, 2: the centre, 3: the sides. Returns the
   count written to out (corners top-left, bottom-left, bottom-right, top-right, with their u, v). */
typedef struct RvQuad {
    float xy[8], uv[8];
} RvQuad;
int rv_virtual_quads(float zx, float zy, float zw, float zh, int rearview, int frame, RvQuad out[3]);

/* The cockpit's vibration (sub_49FC90, sub_58E190): six phases moved once a frame by the two rates (no 2 pi), then the
   offset Mult1 g (sin p0, sin p1, sin p2) and the rotation vector Mult2 g (sin p3, sin p4, sin p5), g = magnitude x |q|^2. */
typedef struct RvVibration {
    float phase[6];
} RvVibration;
void rv_vibration_step(RvVibration *v, float dt, float freq1, float freq2);
void rv_vibration(const RvVibration *v, float g, float mult1, float mult2, float pos[3], float rot[3]);

/* A wiper (sub_58D890): it beats between its two angles at the second of its rates (its state, which would choose the
   first, is never set), turning about its own y axis; cur radians. */
typedef struct RvWiper {
    float rate[2], angle[2];
    float cur;
    int back;
} RvWiper;
void rv_wiper_step(RvWiper *w, float dt);
