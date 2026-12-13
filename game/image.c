/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "image.h"

#include "d3dxdxt.h"
#include "jobs.h"
#include "plat.h"
#include "jpeg.h"
#include "png.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

static uint32_t rd16(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8);
}

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* image_decode's magenta key; image_decode_plain turns it off for one call. */
static int g_magenta = 1;
/* The last decode failed for want of heap (image_no_room). */
static int g_no_room;

static void *pixels_alloc(size_t bytes) {
    void *p = malloc(bytes ? bytes : 1);
    if (!p) g_no_room = 1;
    return p;
}

int image_no_room(void) {
    return g_no_room;
}

/* Whether Direct3D reads a BMP of 32 bits with an alpha channel (d3dx9_30, D3DXGetImageInfoFromFileInMemory and
   D3DXLoadSurfaceFromFileInMemory measured as a black box on 30 November 2026; spec_materiaux_textures 9.3): A8R8G8B8,
   each texel's fourth byte its alpha as stored, when the file is BI_RGB and any texel's fourth byte is not 0 (one is
   enough, whatever the header's size), or BI_BITFIELDS with a header that has an alpha mask (BITMAPV3INFOHEADER and
   later) that is not 0; X8R8G8B8, read opaque, when every fourth byte is 0 or the bit fields have no alpha mask. The
   game makes its texture of that format (sub_5EF800, sub_5CD150). The texels must be in `size` (the whole file): with
   only its first bytes, 0. */
static int bmp32_alpha(const uint8_t *data, size_t size) {
    uint32_t off, header, compression;
    int w, h;
    size_t n, i, end;
    if (size < 54 || data[0] != 'B' || data[1] != 'M' || rd16(data + 28) != 32) return 0;
    off = rd32(data + 10);
    header = rd32(data + 14);
    compression = rd32(data + 30);
    if (compression == 3) return header >= 56 && size >= 70 && rd32(data + 66) != 0;
    if (compression != 0) return 0;
    w = (int)rd32(data + 18);
    h = (int)rd32(data + 22);
    if (h < 0) h = -h;
    if (w <= 0 || h <= 0) return 0;
    n = (size_t)w * (size_t)h;
    end = (size_t)off + n * 4u;
    if (end > size || end < off) return 0;
    for (i = 0; i < n; i++) {
        if (data[off + i * 4u + 3u]) return 1;
    }
    return 0;
}

/* ---- BMP / TGA: every kind Direct3D reads (spec_materiaux_textures 12) ----
   The game reads a picture through D3DX (sub_5CCC70, sub_5CD150): what d3dx9_30's D3DXGetImageInfoFromFileInMemory and
   D3DXLoadSurfaceFromFileInMemory do with each kind was measured as a black box on 5 December 2026, on files made for
   the purpose and on the installed mods' own. A kind it refuses is refused here (the material's map is then not
   loaded, sub_5D1B20); every kind it reads is read as it reads it: the format it reads the file in, and its texels. */

/* The engine's texture formats (sub_603030) of the formats Direct3D reads a file in. 255: a format the engine has no
   number for (L8, A8L8, A8B8G8R8, X4R4G4B4...), whose texture Direct3D makes A8R8G8B8 (sub_603330, D3DXCreateTexture). */
enum { EF_A4R4G4B4 = 3, EF_P8 = 4, EF_A1R5G5B5 = 5, EF_R5G6B5 = 6, EF_R8G8B8 = 7, EF_A8R8G8B8 = 8, EF_X8R8G8B8 = 14, EF_A2R10G10B10 = 15, EF_OTHER = 255 };

/* How a stored texel becomes RGBA: BGR(A) bytes, 16-bit X1R5G5B5 / A1R5G5B5, grey, a palette's index, bit masks. */
enum { PX_BGR, PX_BGRA, PX_BGRX, PX_X555, PX_A555, PX_GREY, PX_INDEX, PX_MASK };

static uint8_t widen(uint32_t v, int bits);
static int mask_shift(uint32_t m);
static int mask_bits(uint32_t m);

static int is_jpeg(const uint8_t *data, size_t size) {
    return size >= 2 && data[0] == 0xFF && data[1] == 0xD8;
}

/* A BMP or TGA being read; its rows come in the file's own order (`flip`: the first one is the picture's bottom row). */
typedef struct Pic {
    const uint8_t *data;
    size_t size, at, stride;
    int bmp, w, h, flip, top, rtl;
    int px, step, ibits;   /* texel kind; bytes of a stored texel; bits of a BMP's index (1, 4 or 8; 0 for a TGA) */
    int rle;               /* 1: TGA run-length; 4, 8: BMP RLE4, RLE8 */
    int fmt, falpha;       /* the engine's format Direct3D reads it in; read with an alpha channel */
    size_t pal_at;         /* the palette: where, its entries, the index of its first (TGA), an entry's bits */
    int pal_n, pal_first, pal_bits;
    uint32_t mask[4];
    int shift[4], mbits[4];
    int run, repeat;       /* TGA run-length: texels left in the packet, 1 when it repeats rpx */
    uint8_t rpx[4];
    uint8_t (*lut)[4];     /* the palette as RGBA, 256 entries */
    uint8_t *idx;          /* BMP run-length: every index of the picture, in the file's row order */
    int row;
} Pic;

static void pic_end(Pic *p) {
    free(p->lut);
    free(p->idx);
    p->lut = 0;
    p->idx = 0;
}

/* A TGA (d3dx9_30 measured): types 2 and 10 of 15 bits (X1R5G5B5), 16 bits (A1R5G5B5: the top bit is the alpha whatever
   the attribute bits), 24 (R8G8B8) and 32 (A8R8G8B8: the fourth byte is the alpha whatever the attribute bits); types 3
   and 11 of 8 bits (L8); types 1 and 9, 8-bit indices into a colour map of 15, 16, 24 or 32-bit entries (P8: the entry
   (index - first index), the 16-bit ones' top bit and the 32-bit ones' fourth byte their alpha). Every other type and
   depth is refused (an 8-bit type 2, a 16-bit type 3, a palette without its map or of 16-bit indices). The ID field and a
   colour map before true-colour texels are skipped; bit 5 of the descriptor puts the top row first, bit 4 the right
   column first. */
static int tga_head(Pic *p) {
    const uint8_t *d = p->data;
    int type = d[2], base = type & ~8, cmap = d[1], ebits = d[7], bpp = d[16];
    if (base < 1 || base > 3 || cmap > 1) return 0;
    p->w = (int)rd16(d + 12);
    p->h = (int)rd16(d + 14);
    if (p->w <= 0 || p->h <= 0 || p->w > 4096 || p->h > 4096) return 0;
    p->at = 18 + (size_t)d[0] + (cmap ? (size_t)rd16(d + 5) * (size_t)((ebits + 7) / 8) : 0);
    p->rle = (type & 8) ? 1 : 0;
    p->top = (d[17] & 0x20) != 0;
    p->flip = !p->top;
    p->rtl = (d[17] & 0x10) != 0;
    if (base == 1) {
        if (!cmap || bpp != 8 || (ebits != 15 && ebits != 16 && ebits != 24 && ebits != 32)) return 0;
        p->px = PX_INDEX;
        p->step = 1;
        p->fmt = EF_P8;
        p->falpha = ebits == 16 || ebits == 32;
        p->pal_at = 18 + (size_t)d[0];
        p->pal_n = (int)rd16(d + 5);
        p->pal_first = (int)rd16(d + 3);
        p->pal_bits = ebits;
    } else if (base == 2) {
        if (bpp == 15 || bpp == 16) {
            p->px = bpp == 16 ? PX_A555 : PX_X555;
            p->step = 2;
            p->fmt = EF_A1R5G5B5;
            p->falpha = bpp == 16;
        } else if (bpp == 24) {
            p->px = PX_BGR;
            p->step = 3;
            p->fmt = EF_R8G8B8;
        } else if (bpp == 32) {
            p->px = PX_BGRA;
            p->step = 4;
            p->fmt = EF_A8R8G8B8;
            p->falpha = 1;
        } else {
            return 0;
        }
    } else {
        if (bpp != 8) return 0;
        p->px = PX_GREY;
        p->step = 1;
        p->fmt = EF_OTHER; /* L8 */
    }
    p->stride = (size_t)p->w * (size_t)p->step;
    return 1;
}

/* A BMP (d3dx9_30 measured): the core header (12 bytes) or an info header (40 bytes and more); 1, 4 and 8-bit indices
   into its palette (P8: the palette's entries as many as biClrUsed says, opaque), RLE8 and RLE4 too; 16 bits BI_RGB
   (X1R5G5B5), 24 (R8G8B8), 32 BI_RGB (A8R8G8B8 when a texel's fourth byte is not 0, else X8R8G8B8: bmp32_alpha); bit
   fields of 16 or 32 bits only in a header that holds the four masks (56 bytes and more: a 40-byte header followed by
   masks is refused), read as their masks say (565 R5G6B5, 555 X1R5G5B5, 1555 A1R5G5B5, 4444 A4R4G4B4, BGRA A8R8G8B8 or
   X8R8G8B8 without an alpha mask, RGBA A8B8G8R8). 2 and 64 bits are refused; a negative height puts the top row first. */
static int bmp_head(Pic *p) {
    const uint8_t *d = p->data;
    uint32_t hs, comp = 0, used = 0;
    int bpp, hr;
    if (p->size < 26 || d[0] != 'B' || d[1] != 'M') return 0;
    hs = rd32(d + 14);
    if (hs == 12) {
        p->w = (int)rd16(d + 18);
        hr = (int)rd16(d + 20);
        bpp = (int)rd16(d + 24);
        p->pal_bits = 24;
    } else if (hs >= 40 && p->size >= 54) {
        p->w = (int)rd32(d + 18);
        hr = (int)rd32(d + 22);
        bpp = (int)rd16(d + 28);
        comp = rd32(d + 30);
        used = rd32(d + 46);
        p->pal_bits = 32;
    } else {
        return 0;
    }
    /* (The header's most negative height has no positive: such a file is refused, as any height past 4096; found by
       tools/filefuzz.) */
    if (hr < -4096) return 0;
    p->flip = hr >= 0;
    p->top = !p->flip;
    p->h = hr < 0 ? -hr : hr;
    if (p->w <= 0 || p->w > 4096 || p->h <= 0 || p->h > 4096) return 0;
    p->at = rd32(d + 10);
    p->stride = ((size_t)p->w * (size_t)bpp + 31) / 32 * 4;
    if (bpp == 1 || bpp == 4 || bpp == 8) {
        if (comp == 1 && bpp == 8) p->rle = 8;
        else if (comp == 2 && bpp == 4) p->rle = 4;
        else if (comp != 0) return 0;
        if (p->rle && p->top) return 0; /* a run-length BMP is stored bottom row first */
        p->px = PX_INDEX;
        p->ibits = bpp;
        p->fmt = EF_P8;
        p->pal_at = 14 + (size_t)hs;
        p->pal_n = used && used < (1u << bpp) ? (int)used : 1 << bpp;
        return 1;
    }
    if (comp == 0) {
        if (bpp == 16) {
            p->px = PX_X555;
            p->fmt = EF_A1R5G5B5;
        } else if (bpp == 24) {
            p->px = PX_BGR;
            p->fmt = EF_R8G8B8;
        } else if (bpp == 32) {
            p->px = PX_BGRX; /* A8R8G8B8 when a texel's fourth byte is not 0: pic_begin */
            p->fmt = EF_X8R8G8B8;
        } else {
            return 0;
        }
        p->step = bpp / 8;
        return 1;
    }
    if (comp != 3 || hs < 56 || p->size < 70 || (bpp != 16 && bpp != 32)) return 0;
    {
        int k;
        uint32_t r, g, b, a;
        for (k = 0; k < 4; k++) {
            p->mask[k] = rd32(d + 54 + k * 4);
            p->shift[k] = mask_shift(p->mask[k]);
            p->mbits[k] = mask_bits(p->mask[k]);
        }
        r = p->mask[0], g = p->mask[1], b = p->mask[2], a = p->mask[3];
        p->px = PX_MASK;
        p->step = bpp / 8;
        p->falpha = a != 0;
        p->fmt = EF_OTHER;
        if (bpp == 16 && r == 0xF800u && g == 0x7E0u && b == 0x1Fu && !a) p->fmt = EF_R5G6B5;
        else if (bpp == 16 && r == 0x7C00u && g == 0x3E0u && b == 0x1Fu && (!a || a == 0x8000u)) p->fmt = EF_A1R5G5B5;
        else if (bpp == 16 && r == 0xF00u && g == 0xF0u && b == 0xFu && a == 0xF000u) p->fmt = EF_A4R4G4B4;
        else if (bpp == 32 && r == 0xFF0000u && g == 0xFF00u && b == 0xFFu && (!a || a == 0xFF000000u)) p->fmt = a ? EF_A8R8G8B8 : EF_X8R8G8B8;
    }
    return 1;
}

/* The header of a BMP or TGA (the same choice of reader as decode_any: a BMP by its magic or its name, else a TGA),
   from its first 70 bytes at most: data may hold only those, size being then the bytes given. 0: a kind Direct3D
   refuses (or the port's limit of 4096 texels a side). */
static int pic_head(const char *name, const uint8_t *data, size_t size, Pic *p) {
    size_t len = name ? strlen(name) : 0;
    memset(p, 0, sizeof(*p));
    if (!data || size < 18 || is_jpeg(data, size) || png_is(data, size)) return 0;
    p->data = data;
    p->size = size;
    p->bmp = (data[0] == 'B' && data[1] == 'M') || (len >= 4 && strcasecmp(name + len - 4, ".bmp") == 0);
    return p->bmp ? bmp_head(p) : tga_head(p);
}

/* A BMP's run-length indices (RLE8, RLE4), every one of the picture decoded at once: runs, then escapes (0: the row's
   end, 1: the picture's end, 2: a move right and up, 3 and more: so many indices as they are, to a 16-bit boundary).
   The texels no run reaches keep index 0; the data may end without its last escape. */
static int bmp_rle(Pic *p) {
    const uint8_t *d = p->data;
    size_t at = p->at, n = p->size;
    int x = 0, y = 0;
    if (at > n) return 0;
    p->idx = pixels_alloc((size_t)p->w * (size_t)p->h);
    if (!p->idx) return 0;
    memset(p->idx, 0, (size_t)p->w * (size_t)p->h);
    while (at + 2 <= n && y < p->h) {
        int c = d[at], v = d[at + 1], k;
        uint8_t *row = p->idx + (size_t)y * (size_t)p->w;
        at += 2;
        if (c) {
            for (k = 0; k < c && x < p->w; k++, x++) row[x] = (uint8_t)(p->rle == 8 ? v : (k & 1) ? (v & 15) : (v >> 4));
        } else if (v == 0) {
            x = 0;
            y++;
        } else if (v == 1) {
            break;
        } else if (v == 2) {
            if (at + 2 > n) break;
            x += d[at];
            y += d[at + 1];
            if (x > p->w) x = p->w;
            at += 2;
        } else {
            size_t bytes = p->rle == 8 ? (size_t)v : ((size_t)v + 1) / 2;
            if (at + bytes > n) break;
            for (k = 0; k < v && x < p->w; k++, x++) {
                row[x] = p->rle == 8 ? d[at + (size_t)k] : (k & 1) ? (uint8_t)(d[at + (size_t)k / 2] & 15) : (uint8_t)(d[at + (size_t)k / 2] >> 4);
            }
            at += (bytes + 1) & ~(size_t)1;
        }
    }
    return 1;
}

/* Ready to give the rows: the whole file is in data / size now. The palette made RGBA (an index past the palette's
   entries: black, transparent in a palette with alpha), a 32-bit BMP's alpha read from its texels, a run-length BMP's
   indices decoded, and the texels of an uncompressed picture all there (a file cut short is refused, as Direct3D
   refuses it). 0: refused, or no heap (image_no_room). */
static int pic_begin(Pic *p) {
    if (p->px == PX_INDEX) {
        size_t es = p->bmp ? (size_t)(p->pal_bits / 8) : (size_t)((p->pal_bits + 7) / 8);
        int i;
        if (p->pal_at + (size_t)p->pal_n * es > p->size) return 0;
        p->lut = pixels_alloc(256 * 4);
        if (!p->lut) return 0;
        for (i = 0; i < 256; i++) {
            int e = p->bmp ? i : i - p->pal_first;
            uint8_t *o = p->lut[i];
            const uint8_t *s;
            if (e < 0 || e >= p->pal_n) {
                o[0] = o[1] = o[2] = 0;
                o[3] = p->falpha ? 0 : 255;
                continue;
            }
            s = p->data + p->pal_at + (size_t)e * es;
            if (es >= 3) {
                o[0] = s[2];
                o[1] = s[1];
                o[2] = s[0];
                o[3] = !p->bmp && es == 4 ? s[3] : 255;
            } else {
                uint32_t v = rd16(s);
                o[0] = widen((v >> 10) & 31u, 5);
                o[1] = widen((v >> 5) & 31u, 5);
                o[2] = widen(v & 31u, 5);
                o[3] = p->pal_bits == 16 && !(v & 0x8000u) ? 0 : 255;
            }
        }
    }
    if (p->bmp && p->px == PX_BGRX && bmp32_alpha(p->data, p->size)) {
        p->px = PX_BGRA;
        p->fmt = EF_A8R8G8B8;
        p->falpha = 1;
    }
    if (p->rle == 4 || p->rle == 8) return bmp_rle(p);
    if (p->at > p->size) return 0;
    if (!p->rle && p->at + p->stride * (size_t)p->h > p->size) return 0;
    return 1;
}

/* One stored texel as RGBA (no key). */
static void pic_texel(const Pic *p, const uint8_t *s, uint8_t *o) {
    uint32_t v;
    int c;
    switch (p->px) {
    case PX_BGR:
    case PX_BGRX:
        o[0] = s[2], o[1] = s[1], o[2] = s[0], o[3] = 255;
        break;
    case PX_BGRA:
        o[0] = s[2], o[1] = s[1], o[2] = s[0], o[3] = s[3];
        break;
    case PX_X555:
    case PX_A555:
        v = rd16(s);
        o[0] = widen((v >> 10) & 31u, 5);
        o[1] = widen((v >> 5) & 31u, 5);
        o[2] = widen(v & 31u, 5);
        /* 16-bit TGA RGB555/ARGB1555: keep opaque (alpha bit is often unset/undefined in mod TGAs) */
        o[3] = 255;
        break;
    case PX_GREY:
        o[0] = o[1] = o[2] = s[0], o[3] = 255;
        break;
    case PX_INDEX:
        memcpy(o, p->lut[s[0]], 4);
        break;
    default:
        v = p->step == 4 ? rd32(s) : rd16(s);
        for (c = 0; c < 4; c++) o[c] = widen((v & p->mask[c]) >> p->shift[c], p->mbits[c]);
        if (!p->mask[3]) o[3] = 255;
        break;
    }
}

/* The next stored row as RGBA, with image_decode's magenta key when it is on. 0: the file ends early, or a run-length
   packet of a picture stored top row first runs on into the next row (Direct3D refuses such a file; stored bottom row
   first, it reads on). */
static int pic_row(Pic *p, uint8_t *rgba) {
    int x, w = p->w;
    if (p->idx) {
        const uint8_t *s = p->idx + (size_t)p->row * (size_t)w;
        for (x = 0; x < w; x++) memcpy(rgba + (size_t)x * 4, p->lut[s[x]], 4);
    } else if (p->rle == 1) {
        for (x = 0; x < w; x++) {
            const uint8_t *s;
            if (p->run == 0) {
                int header;
                if (p->at >= p->size) return 0;
                header = p->data[p->at++];
                p->run = (header & 0x7F) + 1;
                p->repeat = (header & 0x80) != 0;
                if (p->repeat) {
                    if (p->at + (size_t)p->step > p->size) return 0;
                    memcpy(p->rpx, p->data + p->at, (size_t)p->step);
                    p->at += (size_t)p->step;
                }
            }
            if (p->repeat) {
                s = p->rpx;
            } else {
                if (p->at + (size_t)p->step > p->size) return 0;
                s = p->data + p->at;
                p->at += (size_t)p->step;
            }
            p->run--;
            pic_texel(p, s, rgba + (size_t)x * 4);
        }
        if (p->top && p->run) return 0;
    } else {
        const uint8_t *s = p->data + p->at;
        if (p->at + p->stride > p->size) return 0;
        if (p->ibits && p->ibits < 8) {
            int per = 8 / p->ibits, mask = (1 << p->ibits) - 1;
            for (x = 0; x < w; x++) {
                int i = (s[x / per] >> (8 - p->ibits * (x % per + 1))) & mask;
                memcpy(rgba + (size_t)x * 4, p->lut[i], 4);
            }
        } else if (p->px == PX_BGR) {
            for (x = 0; x < w; x++, s += 3) {
                uint8_t *o = rgba + (size_t)x * 4;
                o[0] = s[2], o[1] = s[1], o[2] = s[0], o[3] = 255;
            }
        } else if (p->px == PX_BGRA) {
            for (x = 0; x < w; x++, s += 4) {
                uint8_t *o = rgba + (size_t)x * 4;
                o[0] = s[2], o[1] = s[1], o[2] = s[0], o[3] = s[3];
            }
        } else {
            for (x = 0; x < w; x++) pic_texel(p, s + (size_t)x * (size_t)p->step, rgba + (size_t)x * 4);
        }
        p->at += p->stride;
    }
    p->row++;
    if (p->rtl) {
        for (x = 0; x < w / 2; x++) {
            uint8_t t[4], *a = rgba + (size_t)x * 4, *b = rgba + (size_t)(w - 1 - x) * 4;
            memcpy(t, a, 4);
            memcpy(a, b, 4);
            memcpy(b, t, 4);
        }
    }
    if (g_magenta) {
        for (x = 0; x < w; x++) {
            uint8_t *o = rgba + (size_t)x * 4;
            if (o[0] > 250 && o[1] < 8 && o[2] > 250) o[3] = 0;
        }
    }
    return 1;
}

/* A BMP or TGA decoded whole (decode_any). */
static int decode_pic(const char *name, const uint8_t *data, size_t size, Image *out) {
    Pic p;
    uint8_t *px = 0;
    int y, ok = pic_head(name, data, size, &p) && pic_begin(&p);
    if (ok) {
        px = pixels_alloc((size_t)p.w * (size_t)p.h * 4);
        ok = px != 0;
    }
    for (y = 0; ok && y < p.h; y++) ok = pic_row(&p, px + (size_t)(p.flip ? p.h - 1 - y : y) * (size_t)p.w * 4);
    /* A run that goes past the picture's last texel: refused. */
    if (ok && p.rle == 1 && p.run) ok = 0;
    pic_end(&p);
    if (!ok) {
        free(px);
        return 0;
    }
    out->width = p.w;
    out->height = p.h;
    out->rgba = px;
    return 1;
}

/* A PNG as Direct3D's D3DX reads it (d3dx9_30, D3DXGetImageInfoFromFileInMemory measured on 28 November 2026: an RGB
   file is X8R8G8B8, RGBA A8R8G8B8, grey L8, grey with alpha A8L8, a palette P8 with or without tRNS, 16-bit grey L16):
   its colour type (IHDR byte 25), bit depth (byte 24), and whether a tRNS chunk comes before the image data within the
   bytes given. -1: not a PNG. */
static int png_kind(const uint8_t *data, size_t size, int *depth, int *trns) {
    size_t at = 8;
    if (depth) *depth = 0;
    if (trns) *trns = 0;
    if (!png_is(data, size) || size < 33 || memcmp(data + 12, "IHDR", 4) != 0) return -1;
    if (depth) *depth = data[24];
    while (trns && at + 8 <= size) {
        uint32_t n = (uint32_t)data[at] << 24 | (uint32_t)data[at + 1] << 16 | (uint32_t)data[at + 2] << 8 | data[at + 3];
        if (memcmp(data + at + 4, "tRNS", 4) == 0) *trns = 1;
        if (memcmp(data + at + 4, "IDAT", 4) == 0 || n > size) break;
        at += 12 + (size_t)n;
    }
    return data[25];
}

/* The PNG's alpha as Direct3D keeps it: only A8R8G8B8 (RGBA), A8L8 (grey with alpha) and a palette's transparency
   (P8 with tRNS: its entries' alpha, not measured) have one; the tRNS key of a grey or RGB file (L8, X8R8G8B8) is not
   read. */
static int png_alpha(const uint8_t *data, size_t size) {
    int trns, kind = png_kind(data, size, 0, &trns);
    return kind == 4 || kind == 6 || (kind == 3 && trns);
}

/* png.c's RGBA, opaque when Direct3D reads the file without alpha, with image_decode's magenta key when it is on. */
static int decode_png(const uint8_t *data, size_t size, Image *out) {
    size_t i, n;
    int alpha = png_alpha(data, size);
    if (!png_decode(data, size, out)) return 0;
    n = (size_t)out->width * (size_t)out->height;
    for (i = 0; i < n; i++) {
        uint8_t *p = out->rgba + i * 4;
        if (!alpha) p[3] = 255;
        if (g_magenta && p[0] > 250 && p[1] < 8 && p[2] > 250) p[3] = 0;
    }
    return 1;
}

static int decode_any(const char *name, const uint8_t *data, size_t size, Image *out) {
    memset(out, 0, sizeof(*out));
    g_no_room = 0;
    if (!data || size < 18) {
        return 0;
    }
    if (is_jpeg(data, size)) {
        /* The flags of OptionsFlags, the credits' pictures of uilogo.mas. */
        return jpeg_decode(data, size, out);
    }
    /* A PNG: D3DX reads it (D3DXIFF_PNG) whatever the file's name says (SSTR's BMW M4 F82: TEXTURE_BMW_M4_F82_*.PNG). */
    if (png_is(data, size)) return decode_png(data, size, out);
    /* A BMP (by its magic or its name), else a TGA. */
    return decode_pic(name, data, size, out);
}

int image_decode(const char *name, const uint8_t *data, size_t size, Image *out) {
    g_magenta = 1;
    return decode_any(name, data, size, out);
}

int image_decode_plain(const char *name, const uint8_t *data, size_t size, Image *out) {
    int ok;
    g_magenta = 0;
    ok = decode_any(name, data, size, out);
    g_magenta = 1;
    return ok;
}

uint32_t image_stage_key(uint32_t stage_flags, int stage_type, uint32_t key_word) {
    /* A render target's source map (the dials, flag 0x2) is copied into a target of the game's own format
       (sub_6036E0), which the gauges' rules own (spec_aiguilles, cockpit.c): left without keys here. */
    if (stage_flags & 0x2u) return IMAGE_KEY_NONE;
    /* The stage types 4, 10, 11 and 14 never pass the flag on to their texture (sub_5D1B20). */
    if (!(stage_flags & 0x80u) || stage_type == 4 || stage_type == 10 || stage_type == 11 || stage_type == 14) return 0;
    return IMAGE_KEY_STAGE | (key_word & 0xFF000000u);
}

static int is_jpeg(const uint8_t *data, size_t size);

/* The components of a JPEG's frame (its SOF marker): 1, grey, which Direct3D reads as L8; 3, colour (X8R8G8B8); 0 when
   the frame is not within the bytes given. */
static int jpeg_components(const uint8_t *data, size_t size) {
    size_t at = 2;
    while (at + 4 <= size) {
        int m;
        if (data[at] != 0xFF) return 0;
        m = data[at + 1];
        if (m == 0xFF) {
            at++;
            continue;
        }
        if (m == 0x01 || (m >= 0xD0 && m <= 0xD8)) {
            at += 2;
            continue;
        }
        if (m >= 0xC0 && m <= 0xCF && m != 0xC4 && m != 0xC8 && m != 0xCC) return at + 9 < size ? data[at + 9] : 0;
        if (m == 0xDA || m == 0xD9) return 0;
        at += 2 + ((size_t)data[at + 2] << 8 | data[at + 3]);
    }
    return 0;
}

/* The engine's format of what Direct3D reads a picture file as (sub_603030: the format the game makes its texture of,
   sub_5CD150), and whether it reads it with an alpha channel, from the file's first bytes; 0 for a DDS (image_dds_*) and
   a file Direct3D refuses. A JPEG is X8R8G8B8, grey L8 (255); a PNG X8R8G8B8 (RGB), A8R8G8B8 (RGBA), P8 (a palette, its
   alpha with tRNS), 255 for the others (grey L8, grey with alpha A8L8, 16-bit); a BMP or a TGA pic_head's (a 32-bit
   BMP: X8R8G8B8 here, its texels unread; image_file_alpha reads them). */
static int pic_format(const char *name, const uint8_t *data, size_t size, int *fmt, int *falpha) {
    Pic p;
    *fmt = EF_OTHER;
    *falpha = 0;
    if (!data || size < 4 || memcmp(data, "DDS ", 4) == 0) return 0;
    if (is_jpeg(data, size)) {
        *fmt = jpeg_components(data, size) == 1 ? EF_OTHER : EF_X8R8G8B8;
        return 1;
    }
    if (png_is(data, size)) {
        int depth, trns, kind = png_kind(data, size, &depth, &trns);
        if (kind < 0) return 0;
        *falpha = kind == 4 || kind == 6 || (kind == 3 && trns);
        *fmt = kind == 2 && depth == 8 ? EF_X8R8G8B8 : kind == 6 && depth == 8 ? EF_A8R8G8B8 : kind == 3 ? EF_P8 : EF_OTHER;
        return 1;
    }
    if (!pic_head(name, data, size, &p)) return 0;
    *fmt = p.fmt;
    *falpha = p.falpha;
    return 1;
}

int image_file_alpha(const char *name, const uint8_t *data, size_t size) {
    int fmt, falpha;
    /* Direct3D reads a file with an alpha channel (spec_materiaux_textures 12): a 32-bit TGA, a 16-bit one, a palette's of
       16 or 32-bit entries; a BMP of 16-bit bit fields 1555 or 4444, of 32 bits whose texels have one (bmp32_alpha) or
       bit fields with an alpha mask; a PNG of RGBA, grey with alpha, a palette with tRNS. */
    if (!data || size < 18) return 0;
    if (data[0] == 'B' && data[1] == 'M' && size >= 34 && rd16(data + 28) == 32 && rd32(data + 30) == 0) return bmp32_alpha(data, size);
    return pic_format(name, data, size, &fmt, &falpha) && falpha;
}

int image_format_alpha(const char *name, const uint8_t *data, size_t size, int file_alpha) {
    int fmt, falpha;
    if (file_alpha) return 1;
    /* The texture of the file's own format (sub_5CCB60, sub_603330): A8R8G8B8 for R8G8B8 (a 24-bit BMP or TGA), P8, and
       the formats the engine has no number for (255: L8, A8L8, A8B8G8R8... D3DXCreateTexture's own choice); A1R5G5B5
       (a 16-bit file, X1R5G5B5 too) and A4R4G4B4 keep theirs; only X8R8G8B8 and R5G6B5 have no alpha channel. */
    if (!pic_format(name, data, size, &fmt, &falpha)) return 0;
    return falpha || (fmt != EF_X8R8G8B8 && fmt != EF_R5G6B5);
}

/* One texel through the game's two loads (spec_materiaux_textures 9): read as Direct3D reads the file (no alpha
   channel: opaque), the stage's key at the picture's load, the copy's key, then the texture's own format. A key
   compares the alpha only when the file has an alpha channel (d3dx9_30, measured). */
static void key_texel(uint8_t *p, uint32_t key, int falpha) {
    uint32_t k;
    if (key & IMAGE_KEY_NONE) return;
    if (!falpha) p[3] = 255;
    if (key & IMAGE_KEY_STAGE) {
        /* The load's key: magenta, or black of the stage key word's alpha when that byte is not 0. Its texels become
           transparent black, which a file without alpha keeps as opaque black. */
        k = (key & 0xFF000000u) ? (key & 0xFF000000u) : 0xFFFF00FFu;
        if (p[0] == (uint8_t)(k >> 16) && p[1] == (uint8_t)(k >> 8) && p[2] == (uint8_t)k && (!falpha || p[3] == (uint8_t)(k >> 24))) {
            p[0] = p[1] = p[2] = 0;
            p[3] = falpha ? 0 : 255;
        }
    }
    /* The copy's key: opaque black for a keyed stage, opaque magenta for any other. */
    k = (key & IMAGE_KEY_STAGE) ? 0xFF000000u : 0xFFFF00FFu;
    if (p[0] == (uint8_t)(k >> 16) && p[1] == (uint8_t)(k >> 8) && p[2] == (uint8_t)k && (!falpha || p[3] == 255)) {
        p[0] = p[1] = p[2] = p[3] = 0;
    }
    if ((key & IMAGE_KEY_OPAQUE) && !falpha) p[3] = 255;
}

static void key_row(uint8_t *row, int w, uint32_t key, int falpha) {
    int x;
    for (x = 0; x < w; x++) key_texel(row + (size_t)x * 4, key, falpha);
}

void image_stage_keys(Image *image, uint32_t key, int file_alpha) {
    if (!image || !image->rgba) return;
    key_row(image->rgba, image->width * image->height, key, file_alpha);
}

void image_opaque(Image *image) {
    size_t i, n;
    if (!image || !image->rgba) return;
    n = (size_t)image->width * (size_t)image->height;
    for (i = 0; i < n; i++) image->rgba[i * 4 + 3] = 255;
}

void image_free(Image *image) {
    free(image->rgba);
    image->rgba = 0;
}

/* The halvings image_skip(skip) and the size cap make of a w x h picture. */
static int level_halvings(int *w, int *h, int skip, int max_side) {
    int k = 0, n;
    for (n = 0; n < skip && *w > 16 && *h > 16; n++, k++) {
        *w /= 2;
        *h /= 2;
    }
    while (max_side > 0 && (*w > max_side || *h > max_side) && *w > 16 && *h > 16) {
        *w /= 2;
        *h /= 2;
        k++;
    }
    return k;
}

/* A PNG's sides from its IHDR (decode_any reads it whole). */
static int png_sides(const uint8_t *data, size_t size, int *w, int *h) {
    if (png_kind(data, size, 0, 0) < 0) return 0;
    *w = (int)((uint32_t)data[16] << 24 | (uint32_t)data[17] << 16 | (uint32_t)data[18] << 8 | data[19]);
    *h = (int)((uint32_t)data[20] << 24 | (uint32_t)data[21] << 16 | (uint32_t)data[22] << 8 | data[23]);
    return *w > 0 && *h > 0;
}

int image_level_size(const char *name, const uint8_t *data, size_t size, int skip, int max_side, int *w, int *h) {
    Pic r;
    if (!pic_head(name, data, size, &r)) {
        if (!png_sides(data, size, w, h)) return 0;
        level_halvings(w, h, skip, max_side);
        return 1;
    }
    *w = r.w;
    *h = r.h;
    level_halvings(w, h, skip, max_side);
    return 1;
}

/* image_skip's 2x2 box on a band of `rows` rows of `w` texels, in place: rows / 2 rows of w / 2 texels at its start. */
static void halve_band(uint8_t *band, int w, int rows) {
    int hw = w / 2, y, x, c;
    for (y = 0; y < rows / 2; y++) {
        const uint8_t *r0 = band + (size_t)(y * 2) * (size_t)w * 4;
        const uint8_t *r1 = r0 + (size_t)w * 4;
        uint8_t *o = band + (size_t)y * (size_t)hw * 4;
        for (x = 0; x < hw; x++) {
            for (c = 0; c < 4; c++) {
                o[x * 4 + c] = (uint8_t)((r0[x * 8 + c] + r0[x * 8 + 4 + c] + r1[x * 8 + c] + r1[x * 8 + 4 + c] + 2) / 4);
            }
        }
    }
}

static int skip_checked(Image *image, int skip);

int image_decode_level(const char *name, const uint8_t *data, size_t size, int plain, uint32_t key, int skip, int max_side, Image *out) {
    Pic r;
    int w, h, k, band_rows, bands, b, ok = 1, falpha = plain && image_file_alpha(name, data, size);
    uint8_t *band, *px;
    memset(out, 0, sizeof(*out));
    g_no_room = 0;
    g_magenta = !plain;
    if (pic_head(name, data, size, &r)) {
        w = r.w;
        h = r.h;
        k = level_halvings(&w, &h, skip, max_side);
    } else {
        k = 0;
    }
    if (k == 0 || (r.w & ((1 << k) - 1)) || (r.h & ((1 << k) - 1))) {
        /* Whole, then reduced: no reduction asked, a JPEG, or sides the bands cannot follow (an odd side drops its
           last row or column at each halving). */
        ok = decode_any(name, data, size, out);
        g_magenta = 1;
        if (!ok) return 0;
        if (plain) image_stage_keys(out, key, falpha);
        if (!skip_checked(out, skip)) return 0;
        while (max_side > 0 && (out->width > max_side || out->height > max_side) && out->width > 16 && out->height > 16) {
            if (!skip_checked(out, 1)) return 0;
        }
        return 1;
    }
    if (!pic_begin(&r)) {
        pic_end(&r);
        g_magenta = 1;
        return 0;
    }
    band_rows = 1 << k;
    bands = r.h / band_rows;
    band = pixels_alloc((size_t)r.w * (size_t)band_rows * 4);
    px = band ? pixels_alloc((size_t)w * (size_t)h * 4) : 0;
    if (!px) {
        free(band);
        pic_end(&r);
        g_magenta = 1;
        return 0;
    }
    for (b = 0; b < bands && ok; b++) {
        int y, n, bw = r.w, rows = band_rows;
        for (y = 0; y < band_rows && ok; y++) {
            uint8_t *row = band + (size_t)y * (size_t)r.w * 4;
            ok = pic_row(&r, row);
            if (ok && plain) key_row(row, r.w, key, falpha);
        }
        if (!ok) break;
        /* Each halving pairs the rows 2i and 2i + 1 of the picture: with a side that is a multiple of 2^k the same
           pairs whether the rows come top or bottom first, and the box's sum does not depend on their order. */
        for (n = 0; n < k; n++) {
            halve_band(band, bw, rows);
            bw /= 2;
            rows /= 2;
        }
        memcpy(px + (size_t)(r.flip ? bands - 1 - b : b) * (size_t)w * 4, band, (size_t)w * 4);
    }
    free(band);
    pic_end(&r);
    g_magenta = 1;
    /* A run that goes past the picture's last texel: refused, as the whole decode refuses it. */
    if (ok && r.rle == 1 && r.run != 0) ok = 0;
    if (!ok) {
        free(px);
        return 0;
    }
    out->width = w;
    out->height = h;
    out->rgba = px;
    return 1;
}

/* ---- DDS levels and decoding ----
 * Header (after "DDS "): height at 12, width at 16, mip count at 28; pixel format at 76: flags at 80 (0x1 alpha
 * pixels, 0x2 alpha only, 0x4 FourCC, 0x40 RGB, 0x20000 luminance), FourCC at 84, bit count at 88, then the red,
 * green, blue and alpha masks at 92..104. Levels follow from byte 128, largest first, without row padding. */

#define DDPF_ALPHAPIXELS 0x1u
#define DDPF_ALPHA 0x2u
#define DDPF_FOURCC 0x4u
#define DDPF_RGB 0x40u
#define DDPF_LUMINANCE 0x20000u
#define DDPF_BUMPDUDV 0x80000u

typedef struct DdsHead {
    int format;
    int w, h, mips;
    int block; /* bytes per 4x4 block (DXT), or per texel (DDS_RAW) */
    uint32_t flags;
    uint32_t mask[4];
} DdsHead;

static int dds_head(const uint8_t *data, size_t size, DdsHead *d) {
    memset(d, 0, sizeof(*d));
    if (!data || size < 128 || memcmp(data, "DDS ", 4) != 0) {
        return 0;
    }
    d->h = (int)rd32(data + 12);
    d->w = (int)rd32(data + 16);
    d->mips = (int)rd32(data + 28);
    if (d->mips < 1) {
        d->mips = 1;
    }
    d->flags = rd32(data + 80);
    if (d->w <= 0 || d->h <= 0 || d->w > 8192 || d->h > 8192) {
        return 0;
    }
    if (d->flags & DDPF_FOURCC) {
        static const char k_four[5][5] = {"DXT1", "DXT2", "DXT3", "DXT4", "DXT5"};
        int i;
        for (i = 0; i < 5; i++) {
            if (memcmp(data + 84, k_four[i], 4) == 0) {
                d->format = DDS_DXT1 + i;
                d->block = i == 0 ? 8 : 16;
                return 1;
            }
        }
        return 0;
    }
    if (d->flags & (DDPF_RGB | DDPF_LUMINANCE | DDPF_ALPHA | DDPF_BUMPDUDV)) {
        uint32_t bits = rd32(data + 88);
        int k;
        if (bits != 8 && bits != 16 && bits != 24 && bits != 32) {
            return 0;
        }
        for (k = 0; k < 4; k++) {
            d->mask[k] = rd32(data + 92 + k * 4);
        }
        d->format = DDS_RAW;
        d->block = (int)bits / 8;
        return 1;
    }
    return 0;
}

static size_t level_bytes(const DdsHead *d, int w, int h) {
    if (d->format == DDS_RAW) {
        return (size_t)w * (size_t)h * (size_t)d->block;
    }
    {
        int bw = (w + 3) / 4;
        int bh = (h + 3) / 4;
        return (size_t)(bw < 1 ? 1 : bw) * (size_t)(bh < 1 ? 1 : bh) * (size_t)d->block;
    }
}

int image_dds_format(const uint8_t *data, size_t size) {
    DdsHead d;
    return dds_head(data, size, &d) ? d.format : DDS_NONE;
}

int image_dds_size(const uint8_t *data, size_t size, int *w, int *h) {
    DdsHead d;
    if (!dds_head(data, size, &d)) {
        return 0;
    }
    *w = d.w;
    *h = d.h;
    return 1;
}

int image_dds_info(const uint8_t *data, size_t size, int *w, int *h, int *mips, int *block) {
    DdsHead d;
    if (!dds_head(data, size, &d) || d.format == DDS_RAW) {
        return 0;
    }
    *w = d.w;
    *h = d.h;
    *mips = d.mips;
    *block = d.block;
    return 1;
}

static void put32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

/* The stored level a detail skip and a size cap start from: its number (0 = nothing to cut), side and offset. */
static int dds_cut_level(const uint8_t *data, size_t size, int skip, int max_side, DdsHead *d, int *w, int *h, size_t *off) {
    int level = 0, k;
    if (!dds_head(data, size, d)) {
        return 0;
    }
    *off = 128;
    *w = d->w;
    *h = d->h;
    for (k = 0; k < skip && *w > 16 && *h > 16 && level + 1 < d->mips; k++) {
        *off += level_bytes(d, *w, *h);
        *w = *w > 1 ? *w / 2 : 1;
        *h = *h > 1 ? *h / 2 : 1;
        level++;
    }
    while (max_side > 0 && (*w > max_side || *h > max_side) && level + 1 < d->mips) {
        *off += level_bytes(d, *w, *h);
        *w = *w > 1 ? *w / 2 : 1;
        *h = *h > 1 ? *h / 2 : 1;
        level++;
    }
    if (level == 0 || *off + level_bytes(d, *w, *h) > size) {
        return 0;
    }
    return level;
}

uint8_t *image_dds_level(const uint8_t *data, size_t size, int skip, int max_side, size_t *out_size) {
    DdsHead d;
    int w, h, level;
    size_t off, bytes;
    uint8_t *out;
    level = dds_cut_level(data, size, skip, max_side, &d, &w, &h, &off);
    if (level == 0) {
        return 0;
    }
    /* The levels below it come along (a mipped upload keeps the file's chain from there). */
    bytes = size - off;
    out = malloc(128 + bytes);
    if (!out) {
        return 0;
    }
    memcpy(out, data, 128);
    put32(out + 12, (uint32_t)h);
    put32(out + 16, (uint32_t)w);
    put32(out + 28, (uint32_t)(d.mips - level));
    memcpy(out + 128, data + off, bytes);
    *out_size = 128 + bytes;
    return out;
}

int image_dds_cut(uint8_t **data, size_t *size, int skip, int max_side) {
    DdsHead d;
    int w, h, level;
    size_t off, bytes;
    uint8_t *p = *data, *tight;
    level = dds_cut_level(p, *size, skip, max_side, &d, &w, &h, &off);
    if (level == 0) {
        return 0;
    }
    bytes = *size - off;
    image_dds_cut_head(p, w, h, d.mips - level);
    memmove(p + 128, p + off, bytes);
    *size = 128 + bytes;
    /* The levels skipped go back to the heap at once. */
    tight = realloc(p, *size);
    if (tight) *data = tight;
    return 1;
}

int image_dds_cut_plan(const uint8_t *head, size_t file_size, int skip, int max_side, size_t *off, int *w, int *h, int *mips) {
    DdsHead d;
    int level = dds_cut_level(head, file_size, skip, max_side, &d, w, h, off);
    if (level) *mips = d.mips - level;
    return level;
}

void image_dds_cut_head(uint8_t *head, int w, int h, int mips) {
    put32(head + 12, (uint32_t)h);
    put32(head + 16, (uint32_t)w);
    put32(head + 28, (uint32_t)mips);
}

int image_cap_levels(const char *name, const uint8_t *data, size_t size, int cap, int *w, int *h) {
    Pic r;
    int cw, ch, k;
    if (pic_head(name, data, size, &r)) {
        cw = r.w;
        ch = r.h;
    } else if (!png_sides(data, size, &cw, &ch)) {
        return 0;
    }
    k = level_halvings(&cw, &ch, 0, cap);
    if (w) *w = cw;
    if (h) *h = ch;
    return k;
}

int image_reduce(Image *image, int skip, int max_side) {
    if (!skip_checked(image, skip)) return 0;
    while (max_side > 0 && (image->width > max_side || image->height > max_side) && image->width > 16 && image->height > 16) {
        if (!skip_checked(image, 1)) return 0;
    }
    return 1;
}

static void rgb565(unsigned c, int *r, int *g, int *b) {
    *r = (int)(((c >> 11) & 31) * 255 / 31);
    *g = (int)(((c >> 5) & 63) * 255 / 63);
    *b = (int)((c & 31) * 255 / 31);
}

/* A channel of `bits` bits widened to 8 by repeating its bits, as the GPU reads 5- and 6-bit channels. */
static uint8_t widen(uint32_t v, int bits) {
    uint32_t out = 0;
    int filled = 0;
    if (bits <= 0) {
        return 0;
    }
    if (bits >= 8) {
        return (uint8_t)(v >> (bits - 8));
    }
    while (filled < 8) {
        out = (out << bits) | v;
        filled += bits;
    }
    return (uint8_t)(out >> (filled - 8));
}

static int mask_shift(uint32_t m) {
    int s = 0;
    if (!m) {
        return 0;
    }
    while (!(m & 1u)) {
        m >>= 1;
        s++;
    }
    return s;
}

static int mask_bits(uint32_t m) {
    int n = 0;
    while (m) {
        n += (int)(m & 1u);
        m >>= 1;
    }
    return n;
}

/* The texture the game makes of an uncompressed DDS (sub_5CD150: the file's own format, read by D3DX, sub_603030):
   A8R8G8B8 and X8R8G8B8 (the masks of 32 bits in that order, X without an alpha mask or the flag that it has one),
   R8G8B8 made X8R8G8B8, R5G6B5, X1R5G5B5 and A1R5G5B5 both made A1R5G5B5, A4R4G4B4; every other format (L8, A8, A8L8,
   L16, A8B8G8R8, X8B8G8R8, G16R16, A2R10G10B10, X4R4G4B4, R3G3B2, V8U8...) is one the engine has no number for, whose
   texture D3DXCreateTexture makes A8R8G8B8 (sub_603330). */
static int dds_raw_texture(const DdsHead *d) {
    uint32_t r = d->mask[0], g = d->mask[1], b = d->mask[2], a = (d->flags & DDPF_ALPHAPIXELS) ? d->mask[3] : 0;
    if (!(d->flags & DDPF_RGB) || (d->flags & (DDPF_LUMINANCE | DDPF_ALPHA | DDPF_BUMPDUDV))) return EF_A8R8G8B8;
    if (d->block == 3) return EF_X8R8G8B8;
    if (d->block == 4 && r == 0xFF0000u && g == 0xFF00u && b == 0xFFu) return a ? EF_A8R8G8B8 : EF_X8R8G8B8;
    if (d->block == 2 && r == 0xF800u && g == 0x7E0u && b == 0x1Fu && !a) return EF_R5G6B5;
    if (d->block == 2 && r == 0x7C00u && g == 0x3E0u && b == 0x1Fu && (!a || a == 0x8000u)) return EF_A1R5G5B5;
    if (d->block == 2 && r == 0xF00u && g == 0xF0u && b == 0xFu && a == 0xF000u) return EF_A4R4G4B4;
    /* D3DX names the masks red 0x3FF, blue 0x3FF00000 A2R10G10B10 (engine 15, kept), the other order A2B10G10R10 (255). */
    if (d->block == 4 && r == 0x3FFu && g == 0xFFC00u && b == 0x3FF00000u && a == 0xC0000000u) return EF_A2R10G10B10;
    return EF_A8R8G8B8;
}

/* An uncompressed level as the game's texture holds it (sub_5F2CF0, spec_materiaux_textures 12): each row of the file
   (its width times the file's bytes a texel) copied as it is to the start of the texture's row, the rest of the row
   left as Direct3D made it (zero, measured), and the texture's texels read in the texture's own format. A file of the
   texture's format (A8R8G8B8, X8R8G8B8, R5G6B5, A1R5G5B5, A4R4G4B4, A2R10G10B10) is read exactly; an X1R5G5B5 file takes its unused
   bit as its alpha; any other one ends shifted and coloured as its bytes fall (R8G8B8: three bytes a texel read four
   at a time, the row's last quarter black; L8 or A8: four texels a texel; A8B8G8R8: red and blue swapped). */
static void decode_raw(const DdsHead *d, const uint8_t *src, int opaque, uint8_t *px) {
    int tf = dds_raw_texture(d), tb = tf == EF_A8R8G8B8 || tf == EF_X8R8G8B8 || tf == EF_A2R10G10B10 ? 4 : 2, x, y, k;
    size_t fr = (size_t)d->w * (size_t)d->block;
    for (y = 0; y < d->h; y++) {
        const uint8_t *row = src + (size_t)y * fr;
        uint8_t *o = px + (size_t)y * (size_t)d->w * 4;
        for (x = 0; x < d->w; x++, o += 4) {
            size_t at = (size_t)x * (size_t)tb;
            uint8_t t[4] = {0, 0, 0, 0};
            uint32_t v;
            for (k = 0; k < tb && at + (size_t)k < fr; k++) t[k] = row[at + (size_t)k];
            v = (uint32_t)t[0] | (uint32_t)t[1] << 8;
            switch (tf) {
            case EF_A8R8G8B8:
            case EF_X8R8G8B8:
                o[0] = t[2], o[1] = t[1], o[2] = t[0], o[3] = tf == EF_A8R8G8B8 ? t[3] : 255;
                break;
            case EF_A2R10G10B10:
                /* The texture's own order: red in the high bits, so the file's red and blue are swapped. */
                v = (uint32_t)t[0] | (uint32_t)t[1] << 8 | (uint32_t)t[2] << 16 | (uint32_t)t[3] << 24;
                o[0] = (uint8_t)((((v >> 20) & 1023u) * 255u + 511u) / 1023u), o[1] = (uint8_t)((((v >> 10) & 1023u) * 255u + 511u) / 1023u);
                o[2] = (uint8_t)(((v & 1023u) * 255u + 511u) / 1023u), o[3] = (uint8_t)((v >> 30) * 85u);
                break;
            case EF_R5G6B5:
                o[0] = widen(v >> 11, 5), o[1] = widen((v >> 5) & 63u, 6), o[2] = widen(v & 31u, 5), o[3] = 255;
                break;
            case EF_A1R5G5B5:
                o[0] = widen((v >> 10) & 31u, 5), o[1] = widen((v >> 5) & 31u, 5), o[2] = widen(v & 31u, 5), o[3] = (v & 0x8000u) ? 255 : 0;
                break;
            default:
                o[0] = widen((v >> 8) & 15u, 4), o[1] = widen((v >> 4) & 15u, 4), o[2] = widen(v & 15u, 4), o[3] = widen(v >> 12, 4);
                break;
            }
            if (opaque) o[3] = 255;
        }
    }
}

static void decode_dxt(const DdsHead *d, const uint8_t *src, int opaque, uint8_t *px) {
    int w = d->w, h = d->h, block = d->block;
    int bw = (w + 3) / 4, bh = (h + 3) / 4, bx, by;
    int explicit_alpha = d->format == DDS_DXT2 || d->format == DDS_DXT3;
    int interp_alpha = d->format == DDS_DXT4 || d->format == DDS_DXT5;
    for (by = 0; by < bh; by++) {
        for (bx = 0; bx < bw; bx++) {
            const uint8_t *bl = src + ((size_t)by * (size_t)bw + (size_t)bx) * (size_t)block;
            const uint8_t *col = block == 16 ? bl + 8 : bl;
            int cr[4], cg[4], cb[4], ca[4], alpha[16], i;
            unsigned c0 = (unsigned)(col[0] | (col[1] << 8));
            unsigned c1 = (unsigned)(col[2] | (col[3] << 8));
            uint32_t bits = rd32(col + 4);
            rgb565(c0, &cr[0], &cg[0], &cb[0]);
            rgb565(c1, &cr[1], &cg[1], &cb[1]);
            ca[0] = ca[1] = ca[2] = ca[3] = 255;
            /* Only DXT1 has the three-colour mode with transparent black. */
            if (block == 16 || c0 > c1) {
                cr[2] = (2 * cr[0] + cr[1]) / 3; cg[2] = (2 * cg[0] + cg[1]) / 3; cb[2] = (2 * cb[0] + cb[1]) / 3;
                cr[3] = (cr[0] + 2 * cr[1]) / 3; cg[3] = (cg[0] + 2 * cg[1]) / 3; cb[3] = (cb[0] + 2 * cb[1]) / 3;
            } else {
                cr[2] = (cr[0] + cr[1]) / 2; cg[2] = (cg[0] + cg[1]) / 2; cb[2] = (cb[0] + cb[1]) / 2;
                cr[3] = cg[3] = cb[3] = 0;
                ca[3] = 0;
            }
            for (i = 0; i < 16; i++) {
                alpha[i] = ca[(bits >> (2 * i)) & 3];
            }
            if (explicit_alpha) {
                for (i = 0; i < 16; i++) {
                    int nib = (bl[i >> 1] >> ((i & 1) * 4)) & 15;
                    alpha[i] = nib * 17;
                }
            } else if (interp_alpha) {
                int a[8], k;
                unsigned long long abits = 0;
                a[0] = bl[0];
                a[1] = bl[1];
                if (a[0] > a[1]) {
                    for (k = 0; k < 6; k++) a[k + 2] = ((6 - k) * a[0] + (k + 1) * a[1]) / 7;
                } else {
                    for (k = 0; k < 4; k++) a[k + 2] = ((4 - k) * a[0] + (k + 1) * a[1]) / 5;
                    a[6] = 0;
                    a[7] = 255;
                }
                for (k = 0; k < 6; k++) abits |= (unsigned long long)bl[2 + k] << (8 * k);
                for (i = 0; i < 16; i++) {
                    alpha[i] = a[(abits >> (3 * i)) & 7];
                }
            }
            for (i = 0; i < 16; i++) {
                int x = bx * 4 + (i & 3);
                int y = by * 4 + (i >> 2);
                int ci = (int)((bits >> (2 * i)) & 3);
                uint8_t *o;
                if (x >= w || y >= h) {
                    continue;
                }
                o = px + ((size_t)y * (size_t)w + (size_t)x) * 4;
                o[0] = (uint8_t)cr[ci];
                o[1] = (uint8_t)cg[ci];
                o[2] = (uint8_t)cb[ci];
                o[3] = opaque ? 255 : (uint8_t)alpha[i];
            }
        }
    }
}

int image_dds_decode(const uint8_t *data, size_t size, int opaque, Image *out) {
    DdsHead d;
    uint8_t *px;
    memset(out, 0, sizeof(*out));
    if (!dds_head(data, size, &d) || 128 + level_bytes(&d, d.w, d.h) > size) {
        return 0;
    }
    g_no_room = 0;
    px = pixels_alloc((size_t)d.w * (size_t)d.h * 4);
    if (!px) {
        return 0;
    }
    if (d.format == DDS_RAW) {
        decode_raw(&d, data + 128, opaque, px);
    } else {
        decode_dxt(&d, data + 128, opaque, px);
    }
    out->width = d.w;
    out->height = d.h;
    out->rgba = px;
    return 1;
}

int image_dds_decode_level(const uint8_t *data, size_t size, int level, int opaque, Image *out) {
    DdsHead d;
    size_t off = 128;
    int k, w, h;
    uint8_t *px;
    memset(out, 0, sizeof(*out));
    if (!dds_head(data, size, &d) || level < 0 || level >= (d.mips > 0 ? d.mips : 1)) return 0;
    w = d.w, h = d.h;
    for (k = 0; k < level; k++) {
        off += level_bytes(&d, w, h);
        w = w > 1 ? w / 2 : 1;
        h = h > 1 ? h / 2 : 1;
    }
    if (off + level_bytes(&d, w, h) > size) return 0;
    g_no_room = 0;
    px = pixels_alloc((size_t)w * (size_t)h * 4);
    if (!px) return 0;
    d.w = w, d.h = h;
    if (d.format == DDS_RAW) decode_raw(&d, data + off, opaque, px);
    else decode_dxt(&d, data + off, opaque, px);
    out->width = w;
    out->height = h;
    out->rgba = px;
    return 1;
}
/* ---- the texels a compressed or 16-bit texture keeps (Low Detail UI, display.h) ---- */

/* Block (bx, by) of a w x h level as D3DX reads it, a texel at a time (a level under 4 texels a side repeats across its
   block); tx / ty: the taps of the triangle filter from the source picture (sw wide), or 0 when the level is the picture
   itself; conv: what D3DX reads for each byte of each channel. */
static void dxt_texels(const uint8_t *src, int sw, const D3dxTaps *tx, const D3dxTaps *ty, const float conv[4][256], int w, int h, int bx,
                       int by, float b[16][4]) {
    int k, c;
    for (k = 0; k < 16; k++) {
        int x = (bx * 4 + (k & 3)) % w, y = (by * 4 + (k >> 2)) % h;
        if (tx) {
            d3dx_triangle_texel(src, sw, tx, ty, conv, x, y, b[k]);
        } else {
            const uint8_t *p = src + ((size_t)y * (size_t)sw + (size_t)x) * 4;
            for (c = 0; c < 4; c++) b[k][c] = conv[c][p[c]];
        }
    }
}

static void dxt_conv(const int *bits, float conv[4][256]) {
    int c;
    for (c = 0; c < 4; c++) d3dx_unorm_table(bits ? bits[c] : 8, conv[c]);
}

void image_dxt_roundtrip(uint8_t *rgba, int w, int h) {
    int bw = (w + 3) / 4, bh = (h + 3) / 4, bx, by, alpha = 0;
    size_t i, n = (size_t)w * (size_t)h;
    DdsHead d;
    uint8_t *blocks;
    float conv[4][256];
    if (!rgba || w <= 0 || h <= 0) return;
    for (i = 0; i < n && !alpha; i++) alpha = rgba[i * 4 + 3] != 255;
    memset(&d, 0, sizeof(d));
    d.format = alpha ? DDS_DXT5 : DDS_DXT1;
    d.w = w, d.h = h, d.mips = 1, d.block = alpha ? 16 : 8;
    dxt_conv(0, conv);
    blocks = xmalloc((size_t)bw * (size_t)bh * (size_t)d.block);
    for (by = 0; by < bh; by++) {
        for (bx = 0; bx < bw; bx++) {
            float b[16][4];
            dxt_texels(rgba, w, 0, 0, (const float (*)[256])conv, w, h, bx, by, b);
            d3dx_dxt_block((const float (*)[4])b, alpha, blocks + ((size_t)by * (size_t)bw + (size_t)bx) * (size_t)d.block);
        }
    }
    /* The texels as the port's DXT reader gives them back (decode_dxt), over the picture. */
    decode_dxt(&d, blocks, 0, rgba);
    free(blocks);
}

int image_describe(const char *name, const uint8_t *head, size_t got, size_t full, char *out, size_t cap) {
    Pic p;
    DdsHead d;
    int fmt, falpha, read = 0;
    if (!cap) return 0;
    out[0] = 0;
    if (!head || full == 0 || got == 0) {
        snprintf(out, cap, "an empty file");
        return 0;
    }
    if (got >= 4 && memcmp(head, "DDS ", 4) == 0) {
        if (dds_head(head, got < full ? got : full, &d)) {
            if (d.format == DDS_RAW)
                snprintf(out, cap, "DDS of %d bits, masks %X %X %X %X, flags 0x%X", d.block * 8, (unsigned)d.mask[0], (unsigned)d.mask[1],
                         (unsigned)d.mask[2], (unsigned)d.mask[3], (unsigned)d.flags);
            else
                snprintf(out, cap, "DDS DXT%d", d.format - DDS_DXT1 + 1);
            return 1;
        }
        if (got >= 92 && (rd32(head + 80) & DDPF_FOURCC))
            snprintf(out, cap, "DDS of FourCC %c%c%c%c", head[84] >= 32 ? head[84] : '?', head[85] >= 32 ? head[85] : '?', head[86] >= 32 ? head[86] : '?',
                     head[87] >= 32 ? head[87] : '?');
        else if (got >= 92)
            snprintf(out, cap, "DDS of %u bits, flags 0x%X", (unsigned)rd32(head + 88), (unsigned)rd32(head + 80));
        else
            snprintf(out, cap, "DDS cut short (%u bytes)", (unsigned)full);
        return 0;
    }
    read = pic_format(name, head, got, &fmt, &falpha);
    if (is_jpeg(head, got)) {
        int n = jpeg_components(head, got);
        if (n) snprintf(out, cap, "JPEG of %d components", n);
        else snprintf(out, cap, "JPEG");
        return n == 1 || n == 3 || n == 0;
    }
    if (png_is(head, got)) {
        int depth, kind = png_kind(head, got, &depth, 0);
        snprintf(out, cap, "PNG of colour type %d, %d bits", kind, depth);
        return read;
    }
    pic_head(name, head, got, &p);
    if (p.bmp) {
        if (head[0] == 'B' && head[1] == 'M' && got >= 34)
            snprintf(out, cap, "BMP of %u bits, compression %u, header %u bytes", (unsigned)rd16(head + (rd32(head + 14) == 12 ? 24 : 28)),
                     rd32(head + 14) == 12 ? 0u : (unsigned)rd32(head + 30), (unsigned)rd32(head + 14));
        else
            snprintf(out, cap, "a BMP by its name, not by its bytes");
        return read;
    }
    if (got >= 18)
        snprintf(out, cap, "TGA of type %d, %d bits, colour map %d of %d bits, %u x %u", head[2], head[16], head[1], head[7], (unsigned)rd16(head + 12),
                 (unsigned)rd16(head + 14));
    else
        snprintf(out, cap, "a file of %u bytes", (unsigned)full);
    return read;
}

int image_auto_dxt_format(const char *name, const uint8_t *data, size_t size) {
    int fmt, falpha;
    /* A DDS keeps the format it is stored in, compressed or not: its levels are copied as they are (sub_5CD150,
       sub_5F2CF0). A picture: DXT5 for A8R8G8B8, X8R8G8B8 and A4R4G4B4, DXT1 for every other format (sub_5D0FD0). */
    if (!pic_format(name, data, size, &fmt, &falpha)) return DDS_NONE;
    return fmt == EF_A8R8G8B8 || fmt == EF_X8R8G8B8 || fmt == EF_A4R4G4B4 ? DDS_DXT5 : DDS_DXT1;
}

void image_dxt_source_bits(const uint8_t *data, size_t size, int bits[4]) {
    int fmt, falpha, c;
    static const int k_bits[3][4] = {{5, 5, 5, 1}, {5, 6, 5, 8}, {4, 4, 4, 4}};
    for (c = 0; c < 4; c++) bits[c] = 8;
    /* The texture the picture is first loaded into, of the file's own format (sub_5CD150), copied into the DXT one:
       A1R5G5B5 (a 16-bit file), R5G6B5, A4R4G4B4; the others hold 8 bits a channel (P8 and 255 made A8R8G8B8). */
    if (!pic_format(0, data, size, &fmt, &falpha)) return;
    for (c = 0; c < 4; c++) {
        if (fmt == EF_A1R5G5B5) bits[c] = k_bits[0][c];
        else if (fmt == EF_R5G6B5) bits[c] = k_bits[1][c];
        else if (fmt == EF_A4R4G4B4) bits[c] = k_bits[2][c];
    }
}

static Jobs *g_dxt_jobs;

void image_dxt_jobs(Jobs *jobs) {
    g_dxt_jobs = jobs;
}

/* A piece of a level (image_dxt_dds): `rows` block rows by `cols` block columns, read and encoded as the single thread
   does, each block at its place. */
typedef struct DxtBand {
    const Image *s;
    const D3dxTaps *tx, *ty;
    const float (*conv)[256];
    int lw, lh, bw, bh, dxt5, block, rows, cols, across, pieces;
    uint8_t *out;
} DxtBand;

static void dxt_band(void *arg, int item) {
    const DxtBand *d = arg;
    int by = (item / d->across) * d->rows, end = by + d->rows, x0 = (item % d->across) * d->cols, x1 = x0 + d->cols, bx;
    if (end > d->bh) end = d->bh;
    if (x1 > d->bw) x1 = d->bw;
    for (; by < end; by++) {
        for (bx = x0; bx < x1; bx++) {
            float b[16][4];
            dxt_texels(d->s->rgba, d->s->width, d->tx, d->ty, d->conv, d->lw, d->lh, bx, by, b);
            d3dx_dxt_block((const float (*)[4])b, d->dxt5, d->out + ((size_t)by * (size_t)d->bw + (size_t)bx) * (size_t)d->block);
        }
    }
}

/* The levels of one encoding (a chain of an int-sized picture has 32 at most), their filters' taps and where each
   level's pieces start in the list (the smallest level's first). */
typedef struct DxtLevels {
    DxtBand lv[32];
    D3dxTaps tx[32], ty[32];
    int first[32];
    int n, count;
} DxtLevels;

static void dxt_levels_free(DxtLevels *l, int upto) {
    int k;
    for (k = 0; k < upto; k++) {
        if (l->lv[k].tx) d3dx_taps_free(&l->tx[k]);
        if (l->lv[k].ty) d3dx_taps_free(&l->ty[k]);
    }
}

static void dxt_piece(void *arg, int item) {
    DxtLevels *l = arg;
    int k = l->n - 1;
    while (k > 0 && item >= l->first[k - 1]) k--;
    dxt_band(&l->lv[k], item - l->first[k]);
}

uint8_t *image_dxt_dds(const Image *src, int nsrc, const int *bits, int format, int levels, size_t *out_size) {
    int dxt5 = format == DDS_DXT5, block = dxt5 ? 16 : 8, n = 0, w, h, lw, lh, k;
    size_t total = 128, at;
    uint8_t *out;
    float conv[4][256];
    if (out_size) *out_size = 0;
    if (!src || nsrc <= 0 || !src[0].rgba || src[0].width <= 0 || src[0].height <= 0 || (format != DDS_DXT1 && format != DDS_DXT5)) return 0;
    w = src[0].width, h = src[0].height;
    /* The levels: the whole chain (0), or `levels` at most. */
    lw = w, lh = h;
    for (;;) {
        total += (size_t)((lw + 3) / 4) * (size_t)((lh + 3) / 4) * (size_t)block;
        n++;
        if ((levels > 0 && n >= levels) || (lw == 1 && lh == 1)) break;
        lw = lw > 1 ? lw / 2 : 1;
        lh = lh > 1 ? lh / 2 : 1;
    }
    out = pixels_alloc(total);
    if (!out) return 0;
    d3dx_dxt_machine(); /* its check once, on this thread, before any band */
    dxt_conv(bits, conv);
    memset(out, 0, 128);
    memcpy(out, "DDS ", 4);
    put32(out + 4, 124);
    put32(out + 8, 0x1007u | (n > 1 ? 0x20000u : 0u) | 0x80000u); /* caps, height, width, pixel format, (levels), size */
    put32(out + 12, (uint32_t)h);
    put32(out + 16, (uint32_t)w);
    put32(out + 20, (uint32_t)(((w + 3) / 4) * ((h + 3) / 4) * block));
    put32(out + 28, (uint32_t)n);
    put32(out + 76, 32);
    put32(out + 80, DDPF_FOURCC);
    memcpy(out + 84, dxt5 ? "DXT5" : "DXT1", 4);
    put32(out + 108, 0x1000u | (n > 1 ? 0x400008u : 0u));
    /* Every level at once: level k is read from the source's level min(k, its levels - 1) (sub_5F2B70; a picture has
       one) with D3DX's triangle filter, a source level of the same size as it is, never from the level above; each level
       is cut in about 128 pieces (bands of block rows, cut across too when it has few rows), and the pieces of all the
       levels, the small levels first (a filtered level reads the whole source however small: one block of the 1 x 1
       level costs as much as a band of the base), go to the pool's threads as they come. */
    {
        DxtLevels lv;
        memset(&lv, 0, sizeof(lv));
        lv.n = n;
        at = 128;
        lw = w, lh = h;
        for (k = 0; k < n; k++) {
            const Image *s = &src[k < nsrc ? k : nsrc - 1];
            DxtBand *d = &lv.lv[k];
            int bw = (lw + 3) / 4, bh = (lh + 3) / 4, same = lw == s->width && lh == s->height;
            d->s = s;
            d->conv = (const float (*)[256])conv;
            d->lw = lw, d->lh = lh, d->bw = bw, d->bh = bh, d->dxt5 = dxt5, d->block = block;
            if (bh >= 128) {
                d->rows = bh / 128, d->cols = bw, d->across = 1;
            } else {
                int split = (128 + bh - 1) / bh;
                d->rows = 1, d->cols = (bw + split - 1) / split, d->across = (bw + d->cols - 1) / d->cols;
            }
            d->pieces = ((bh + d->rows - 1) / d->rows) * d->across;
            d->out = out + at;
            if (!same) {
                if (!d3dx_taps(&lv.tx[k], s->width, lw) || !d3dx_taps(&lv.ty[k], s->height, lh)) {
                    dxt_levels_free(&lv, k + 1);
                    free(out);
                    return 0;
                }
                d->tx = &lv.tx[k];
                d->ty = &lv.ty[k];
            }
            at += (size_t)bw * (size_t)bh * (size_t)block;
            lw = lw > 1 ? lw / 2 : 1;
            lh = lh > 1 ? lh / 2 : 1;
        }
        for (k = n - 1; k >= 0; k--) {
            lv.first[k] = lv.count;
            lv.count += lv.lv[k].pieces;
        }
        if (g_dxt_jobs && lv.count > 1) {
            jobs_run(g_dxt_jobs, dxt_piece, &lv, lv.count);
        } else {
            for (k = 0; k < lv.count; k++) dxt_piece(&lv, k);
        }
        dxt_levels_free(&lv, n);
    }
    if (out_size) *out_size = total;
    return out;
}

void image_rgba4444(uint8_t *rgba, int w, int h) {
    /* Each channel to the nearest of 16 levels, read back as the GPU widens 4 bits (x 17). */
    size_t i, n = (size_t)w * (size_t)h * 4;
    if (!rgba || w <= 0 || h <= 0) return;
    for (i = 0; i < n; i++) rgba[i] = (uint8_t)(((unsigned)rgba[i] * 15u + 127u) / 255u * 17u);
}

/* image_skip that says when the heap had no room for a level: the picture is then freed (0 returned). */
static int skip_checked(Image *image, int skip) {
    int w = image->width, h = image->height, k, want = 0;
    for (k = 0; k < skip && w > 16 && h > 16; k++, want++) {
        w /= 2;
        h /= 2;
    }
    image_skip(image, skip);
    if (want && (image->width != w || image->height != h)) {
        image_free(image);
        g_no_room = 1;
        return 0;
    }
    return 1;
}

void image_skip(Image *image, int skip) {
    int k;
    for (k = 0; k < skip && image->rgba && image->width > 16 && image->height > 16; k++) {
        int w = image->width / 2, h = image->height / 2, x, y, c;
        /* Halved in place: every texel written lies before the four it is made of (port, newlib heap: the level was
           taken beside the picture). The buffer is then shrunk to the level. */
        uint8_t *half = image->rgba, *tight;
        int in_w = image->width;
        for (y = 0; y < h; y++) {
            const uint8_t *r0 = image->rgba + (size_t)(y * 2) * (size_t)in_w * 4;
            const uint8_t *r1 = r0 + (size_t)in_w * 4;
            uint8_t *o = half + (size_t)y * (size_t)w * 4;
            for (x = 0; x < w; x++) {
                for (c = 0; c < 4; c++) {
                    o[x * 4 + c] = (uint8_t)((r0[x * 8 + c] + r0[x * 8 + 4 + c] + r1[x * 8 + c] + r1[x * 8 + 4 + c] + 2) / 4);
                }
            }
        }
        tight = realloc(half, (size_t)w * (size_t)h * 4);
        if (tight) image->rgba = tight;
        image->width = w;
        image->height = h;
    }
}
