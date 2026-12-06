/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include "common.h"

typedef struct Image {
    int width;
    int height;
    uint8_t *rgba;
} Image;

/* BMP / TGA (JPEG, PNG) as RGBA. Bright magenta texels are made transparent (the UI, the HUD and the gauges rely on it).
   Every kind the game's D3DX reads is read as it reads it, every other one refused (spec_materiaux_textures 12): a TGA
   of types 1, 2, 3, 9, 10, 11 (15, 16, 24, 32 bits; 8-bit grey; 8-bit indices into a colour map), a BMP of 1, 4, 8
   (RLE too), 16, 24, 32 bits or bit fields, a JPEG of 1 or 3 components, any PNG; its alpha only when Direct3D reads the
   file with one (image_file_alpha: a 32-bit BMP read X8R8G8B8 is opaque; spec_modeles_voiture 5.2 for the PNG). */
int image_decode(const char *name, const uint8_t *data, size_t size, Image *out);
/* Same, without any colour key. */
int image_decode_plain(const char *name, const uint8_t *data, size_t size, Image *out);
/* The game's colour keys of a material stage's picture (a BMP, TGA or JPEG; a DDS is never keyed), spec_materiaux_textures
   9: the picture loses its opaque magenta texels; a stage keyed by the game (flag 0x80, image_stage_key) loses instead
   its magenta texels (or, when the stage key word's alpha byte is not 0, the black texels of that alpha) and its
   opaque black ones. A key compares the alpha only in a file with an alpha channel (a 32-bit TGA); a file without
   one is read opaque. The texels lost become transparent black. The key word: */
#define IMAGE_KEY_STAGE 0x80u  /* the stage is keyed; its key word's alpha byte in bits 24..31 */
#define IMAGE_KEY_OPAQUE 0x1u  /* the texture keeps no alpha channel (no Compressed Textures): a file without one ends
                                  opaque, its lost texels black */
#define IMAGE_KEY_NONE 0x2u    /* no key at all: the source map of a render target (a dial, stage flag 0x2), whose
                                  target's format the gauges' rules own (spec_aiguilles) */
/* The key word of a stage (its flags, type and key word "w120" of the GMT): 0 for a stage the game does not key. */
uint32_t image_stage_key(uint32_t stage_flags, int stage_type, uint32_t key_word);
/* 1 when Direct3D reads the picture file with an alpha channel (spec_materiaux_textures 12: a TGA of 32 or 16 bits or
   of a colour map of 32 or 16-bit entries; a PNG of RGBA or grey with alpha, a palette PNG with tRNS: then the bytes up to
   the image data; a BMP of bit fields with an alpha mask; a 32-bit BMP read A8R8G8B8: BI_RGB with a texel whose fourth
   byte is not 0, spec_materiaux_textures 9.3). Only the file's first bytes are read, except for a 32-bit BMP, whose
   texels are (with only its first bytes: 0). */
int image_file_alpha(const char *name, const uint8_t *data, size_t size);
/* 1 when the texture the game makes of a picture in the file's own format (without Compressed Textures) has an alpha
   channel (spec_materiaux_textures 9.4, 13): a file read with one (file_alpha: image_file_alpha), or any format but
   X8R8G8B8 and R5G6B5 (R8G8B8, P8 and the formats the engine has no number for, L8 among them, are made A8R8G8B8;
   X1R5G5B5 A1R5G5B5); not a colour JPEG, a 32-bit BMP read X8R8G8B8, a 565 BMP or an RGB PNG. Only the file's first
   bytes are read. */
int image_format_alpha(const char *name, const uint8_t *data, size_t size, int file_alpha);
/* The keys of `key` on a picture decoded with image_decode_plain (file_alpha: image_file_alpha of its file). */
void image_stage_keys(Image *image, uint32_t key, int file_alpha);
/* Every texel made opaque (a texture of a format without alpha). */
void image_opaque(Image *image);
void image_free(Image *image);
/* BMP / TGA decoded straight at a smaller level (port, newlib heap: PORTING "The newlib heap, decoding and raising
   the textures"). The same texels as image_decode (plain 0) or, for a material stage's map (plain 1), as
   image_decode_plain with the stage's keys image_stage_keys(key), then image_skip(skip), then halved on while a side is
   above max_side (0: no limit) and both are above 16: the order model textures are made in. The picture is read by
   bands of 2^k rows, each reduced as it is read, so the
   full-size RGBA picture never exists (a 2048 x 2048 TGA took 16 MiB of heap to end as a 256 x 256 map). A picture
   that is not reduced, a JPEG or one whose sides are not multiples of 2^k is decoded whole, as before. 0 when the
   file is not understood or when the heap has no room: image_no_room() then tells which. */
int image_decode_level(const char *name, const uint8_t *data, size_t size, int plain, uint32_t key, int skip, int max_side, Image *out);
/* 1 when the last decode of this file (any function here) failed for want of heap, not because of the file. */
int image_no_room(void);
/* What kind of texture file a file is, in a few words for the log and the surveys ("TGA of type 3, 16 bits...", "DDS of
   FourCC ATI2", "an empty file"), from its first `got` bytes (full: its whole size). 1 when the kind is one Direct3D
   and the port read (its data may still be cut short), 0 when both refuse it. */
int image_describe(const char *name, const uint8_t *head, size_t got, size_t full, char *out, size_t cap);
/* The sides a BMP / TGA will have after image_decode_level's halvings (0 when the header is not understood). */
int image_level_size(const char *name, const uint8_t *data, size_t size, int skip, int max_side, int *w, int *h);

/* DDS pixel formats the port reads (any DDS Direct3D 9 reads in the installed files). */
enum { DDS_NONE, DDS_DXT1, DDS_DXT2, DDS_DXT3, DDS_DXT4, DDS_DXT5, DDS_RAW };
/* The format of a DDS, DDS_NONE when it is not one the port reads. DXT2 / DXT4 are DXT3 / DXT5 data (premultiplied
   by the art); DDS_RAW is uncompressed (RGB, RGBA, luminance, alpha or bump masks of 8 to 32 bits). */
int image_dds_format(const uint8_t *data, size_t size);
/* Compressed DDS (DXT1 to DXT5) only: size, stored levels and block bytes. */
int image_dds_info(const uint8_t *data, size_t size, int *w, int *h, int *mips, int *block);
/* The first level's sides of a DDS of any image_dds_format; 0 when it is not one. */
int image_dds_size(const uint8_t *data, size_t size, int *w, int *h);
/* The level reached by skipping mips the game's way (spec_cameras 5.2.4): up to skip times while width > 16,
   height > 16 and another mip is stored, then on while the level is wider or taller than max_side (0: no limit).
   Any format of image_dds_format. Returns a DDS that starts at that level, with the stored levels below it
   (malloc'd, *out_size set), or 0 when the level is the file's first one. */
uint8_t *image_dds_level(const uint8_t *data, size_t size, int skip, int max_side, size_t *out_size);
/* Same DDS made in the malloc'd buffer *data itself (load peak: no copy): header rewritten, the kept levels moved to
   byte 128, the buffer shrunk to them (*data and *size updated). 0, buffer untouched, when there is nothing to cut. */
int image_dds_cut(uint8_t **data, size_t *size, int skip, int max_side);
/* What image_dds_cut would do, from the file's first 128 bytes and its whole size alone (port, texture cache: the
   levels kept are read without the ones cut). Returns the number of levels cut (0: nothing to cut) and gives the
   offset of the first byte kept, and the sides and the level count of the DDS that results. image_dds_cut_head
   writes those into a header: the three fields image_dds_cut rewrites. */
int image_dds_cut_plan(const uint8_t *head, size_t file_size, int skip, int max_side, size_t *off, int *w, int *h, int *mips);
void image_dds_cut_head(uint8_t *head, int w, int h, int mips);
/* The halvings image_decode_level(skip 0, max_side cap) makes of a BMP / TGA, and the sides it then has (w, h may be
   0); 0 too when the header is not understood. Only the file's header is read (data may hold just its first bytes,
   size being the whole file's). */
int image_cap_levels(const char *name, const uint8_t *data, size_t size, int cap, int *w, int *h);
/* A decoded picture taken on to a smaller level: image_skip(skip), then halved on while a side is above max_side (0:
   no limit) and both are above 16; what image_decode_level does after its decoding. 0 (picture freed) when the heap
   had no room. */
int image_reduce(Image *image, int skip, int max_side);
/* The first level of a DDS of any image_dds_format as RGBA. opaque forces alpha to 255. DXT3/DXT5 colour blocks are
   always four-colour, whatever the order of their two end points. An uncompressed one is read as the game's texture
   holds it (spec_materiaux_textures 12): its rows copied as they are into a texture of the file's format (A8R8G8B8,
   X8R8G8B8, R5G6B5, A1R5G5B5, A4R4G4B4; R8G8B8 made X8R8G8B8, any other format A8R8G8B8), its texels then those
   bytes in the texture's format. */
int image_dds_decode(const uint8_t *data, size_t size, int opaque, Image *out);
/* Level `level` of a DDS (0 the first) as RGBA, like image_dds_decode; 0 when the file has no such level. */
int image_dds_decode_level(const uint8_t *data, size_t size, int level, int opaque, Image *out);
/* The texels an RGBA picture keeps once made a compressed texture (Low Detail UI, display.h): DXT5 when a texel is not
   opaque, DXT1 otherwise; the picture is encoded as d3dx9_30 encodes it (d3dxdxt.c, bit for bit), then read back with
   the port's own DXT reader, in place. */
void image_dxt_roundtrip(uint8_t *rgba, int w, int h);
/* Compressed Textures (spec_materiaux_textures 6, 13): the DXT format the game's Direct3D makes of a picture file, from
   the format Direct3D reads it in: DDS_DXT5 for A8R8G8B8, X8R8G8B8 and A4R4G4B4 (a TGA or BMP of 32 bits, a colour
   JPEG, an RGB(A) PNG, a 4444 BMP), DDS_DXT1 for every other one (24 and 16 bits, palettes, grey, A8B8G8R8); DDS_NONE
   for a DDS (the game copies its levels as they are, compressed or not) or a file Direct3D does not read. Only the
   file's first bytes are read. */
int image_auto_dxt_format(const char *name, const uint8_t *data, size_t size);
/* The depth of each channel (red, green, blue, alpha) of the texture a picture file is first loaded into (its own
   format, sub_5CD150), which Compressed Textures copies into the DXT one: 5 5 5 1 for a 16-bit file (A1R5G5B5), 5 6 5
   for R5G6B5, 4 4 4 4 for A4R4G4B4 (what the decoders widened by copying bits), 8 for everything else. */
void image_dxt_source_bits(const uint8_t *data, size_t size, int bits[4]);
/* A picture's levels made a DDS of format DDS_DXT1 or DDS_DXT5 in memory, as the game's Direct3D makes it
   (sub_5F2B70): `levels` levels (0: the whole chain down to 1 x 1) of src[0]'s size, level k from the source's level
   min(k, nsrc - 1) (a picture has one, a DDS its stored levels) with D3DX's triangle filter (a level of the same size is
   read as it is), every texel read as D3DX reads the file (bits: image_dxt_source_bits, 0 for 8 bits), then encoded as
   d3dx9_30 encodes (d3dxdxt.c, both bit for bit; DXT1 takes its three colours and transparent black where a texel's alpha
   is under 0.5, a colour key's holes). malloc'd (0 without room), its size in *out_size. */
uint8_t *image_dxt_dds(const Image *src, int nsrc, const int *bits, int format, int levels, size_t *out_size);
/* The worker pool image_dxt_dds splits a level's blocks over (jobs.h; 0: the calling thread alone). The bands of block
   rows are independent and each block lands where the one thread put it: the same bytes whatever the pool. */
struct Jobs;
void image_dxt_jobs(struct Jobs *jobs);
/* The same for a texture of 4 bits a channel (A4R4G4B4): each channel to the nearest of 16 levels, widened back to 8
   bits (x 17), in place. */
void image_rgba4444(uint8_t *rgba, int w, int h);
/* Halves an RGBA image (2x2 box) up to skip times while width > 16 and height > 16: the game's mip skip for a
   texture that is not a DDS. */
void image_skip(Image *image, int skip);
