/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "image.h"

/* A JPEG as opaque RGBA, the kinds the game's D3DX reads (sequential or progressive DCT, Huffman, 8-bit; one or three
   components); 0 for the others (lossless, hierarchical, arithmetic coding), as D3DX refuses them. */
int jpeg_decode(const uint8_t *data, size_t size, Image *out);
