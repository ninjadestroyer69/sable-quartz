/* SPDX-License-Identifier: GPL-3.0-or-later */
/* The texels Direct3D's D3DX (d3dx9_30, the DLL rFactor loads) writes when it converts a picture to DXT1 / DXT5, and the
   triangle filter it scales a picture with. Measured on the system's d3dx9_30.dll as a black box: bit for bit on 400 000
   blocks of every kind (docs/PORTING.md, "DXT encoder and D3DX's filter"). */
#ifndef D3DXDXT_H
#define D3DXDXT_H

#include <stdint.h>

/* One 4 x 4 block: 16 texels as D3DX reads them (red, green, blue, alpha in 0..1, row by row). dxt5: 16 bytes (alpha
   block, then the colour block), else DXT1 (8 bytes, three colours and transparent black when a texel's alpha is under
   0.5). */
void d3dx_dxt_block(const float px[16][4], int dxt5, uint8_t *out);

/* 1 when the encoder runs with the machine's rounding mode (checked once against the software copy on 1200 blocks),
   0 when it rounds in software (same blocks, about five times slower). */
int d3dx_dxt_machine(void);
/* 1 when the machine rounds a division toward zero once asked (fesetround), whatever the encoder's check says. */
int d3dx_dxt_rounding_mode(void);
/* The check's line: the software copy's hash of its blocks against the PC's, how many blocks the machine's rounding
   changed, the first of them. */
const char *d3dx_dxt_mismatch(void);

/* A level of w x h float texels (RGBA, row by row) encoded block by block; a level under 4 texels a side repeats
   across its block (Direct3D's small levels). out: ((w + 3) / 4) * ((h + 3) / 4) blocks. */
void d3dx_dxt_level(const float *px, int w, int h, int dxt5, uint8_t *out);

/* A byte (0..255) as D3DX reads it (A8R8G8B8 and the other 8-bit channels). */
float d3dx_unorm8(unsigned v);

/* What D3DX reads for each byte of a channel of `bits` bits in its file, widened to 8 by copying its bits (image.c's
   DDS reader): the original v times 1 / (2^bits - 1) (measured on R5G6B5, A1R5G5B5, A4R4G4B4); 8 bits: d3dx_unorm8. */
void d3dx_unorm_table(int bits, float table[256]);

/* D3DX_FILTER_TRIANGLE along one side of n texels made m (n / m a power of two): for each destination texel, the source
   texels it reads in reading order and their weights. */
typedef struct {
    int n, m;
    int *start; /* m + 1 offsets into src / wt */
    int *src;
    float *wt;
} D3dxTaps;
int d3dx_taps(D3dxTaps *t, int n, int m); /* 0 without room */
void d3dx_taps_free(D3dxTaps *t);

/* One destination texel (x, y) of D3DX_FILTER_TRIANGLE from w-wide bytes (RGBA) read through conv (a table a channel,
   d3dx_unorm_table), the sides' taps given; the sums in the order D3DX adds them (each source texel in reading order). */
void d3dx_triangle_texel(const uint8_t *rgba, int w, const D3dxTaps *tx, const D3dxTaps *ty, const float conv[4][256], int x, int y, float out[4]);

/* D3DX_FILTER_TRIANGLE from w x h bytes (RGBA) to dw x dh floats (sides divided by powers of two, edges wrapping); the
   same sides: the texels as read. 0 without room. */
int d3dx_triangle(const uint8_t *rgba, int w, int h, int dw, int dh, const float conv[4][256], float *out);

#endif
