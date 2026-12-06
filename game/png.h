/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "image.h"

/* PNG pictures: the animated pit crew's maps (the format glTF exporters write by default; docs/PORTING.md "PNG images in
   a crew set's models"), and a mod's textures, which the game's D3DX reads like any picture (image.c decode_any;
   spec_modeles_voiture 5.2: SSTR's BMW M4 F82). No file of the stock game is a PNG. */

/* 1 when the bytes start with PNG's signature. */
int png_is(const uint8_t *data, size_t size);
/* A PNG as RGBA (row 0 the picture's top): every colour type (grey, RGB, palette, grey with alpha, RGBA) at every bit
   depth it allows (1 to 16 bits; a 16-bit sample keeps its high byte), interlaced (Adam7) or not, with its tRNS
   transparency; a picture without alpha is opaque. 0 when the file is not one or is cut short. */
int png_decode(const uint8_t *data, size_t size, Image *out);
