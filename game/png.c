/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "png.h"

#include <stdlib.h>
#include <string.h>
#include <zlib.h>

/* PNG (the W3C's PNG specification, ISO/IEC 15948): the critical chunks IHDR, PLTE, IDAT and IEND and the ancillary
   tRNS (transparency); every other chunk is skipped (the colour space chunks too: a glTF image is sRGB, read as it is
   stored). The image data (the IDAT chunks, one zlib stream) is inflated a row at a time, each row unfiltered against
   the row above (the five filters of filter method 0) and written as RGBA: only the picture and two rows are held. The
   chunks' CRC is not checked (the zlib stream's Adler-32 checks the image data). Written for the port. */

#define PNG_SIDE_MAX 16384

static const uint8_t k_sig[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};

int png_is(const uint8_t *data, size_t size) {
    return data && size >= 8 && memcmp(data, k_sig, 8) == 0;
}

static uint32_t be32(const uint8_t *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | (uint32_t)p[3];
}

typedef struct Png {
    const uint8_t *data;
    size_t size, at;        /* the next chunk's start */
    int w, h, depth, type, interlace;
    int channels;           /* samples a texel: 1 grey, 3 RGB, 1 palette index, 2 grey + alpha, 4 RGBA */
    int bpp;                /* bytes a texel for the filters (at least 1) */
    uint8_t pal[256][4];
    int npal;
    int trns;               /* a tRNS key for grey or RGB */
    uint16_t key[3];        /* that key's samples (grey; or red, green, blue) at the file's depth */
    z_stream z;
    int z_open;
} Png;

/* The next IDAT chunk's bytes given to the inflater; 0 when the data ends (no IDAT left before IEND). */
static int feed(Png *p) {
    while (p->at + 12 <= p->size) {
        uint32_t len = be32(p->data + p->at);
        const uint8_t *type = p->data + p->at + 4;
        size_t body = p->at + 8;
        if (len > p->size - body - 4) return 0;
        p->at = body + len + 4;
        if (memcmp(type, "IEND", 4) == 0) return 0;
        if (memcmp(type, "IDAT", 4) == 0 && len > 0) {
            p->z.next_in = (Bytef *)(p->data + body);
            p->z.avail_in = len;
            return 1;
        }
    }
    return 0;
}

/* n bytes of the image data (a row: its filter byte, then its bytes). */
static int inflate_row(Png *p, uint8_t *row, size_t n) {
    p->z.next_out = row;
    p->z.avail_out = (uInt)n;
    while (p->z.avail_out > 0) {
        int rc;
        if (p->z.avail_in == 0 && !feed(p)) return 0;
        rc = inflate(&p->z, Z_NO_FLUSH);
        if (rc == Z_STREAM_END) return p->z.avail_out == 0;
        if (rc != Z_OK && rc != Z_BUF_ERROR) return 0;
    }
    return 1;
}

static int paeth(int a, int b, int c) {
    int pp = a + b - c, pa = abs(pp - a), pb = abs(pp - b), pc = abs(pp - c);
    if (pa <= pb && pa <= pc) return a;
    return pb <= pc ? b : c;
}

/* The row's filter undone in place (cur: the row's n bytes after its filter byte; prev: the row above, zeros for a
   pass's first). */
static int unfilter(int filter, uint8_t *cur, const uint8_t *prev, size_t n, int bpp) {
    size_t i;
    switch (filter) {
    case 0:
        return 1;
    case 1:
        for (i = (size_t)bpp; i < n; i++) cur[i] = (uint8_t)(cur[i] + cur[i - (size_t)bpp]);
        return 1;
    case 2:
        for (i = 0; i < n; i++) cur[i] = (uint8_t)(cur[i] + prev[i]);
        return 1;
    case 3:
        for (i = 0; i < n; i++) {
            int a = i >= (size_t)bpp ? cur[i - (size_t)bpp] : 0;
            cur[i] = (uint8_t)(cur[i] + ((a + prev[i]) >> 1));
        }
        return 1;
    case 4:
        for (i = 0; i < n; i++) {
            int a = i >= (size_t)bpp ? cur[i - (size_t)bpp] : 0, c = i >= (size_t)bpp ? prev[i - (size_t)bpp] : 0;
            cur[i] = (uint8_t)(cur[i] + paeth(a, prev[i], c));
        }
        return 1;
    default:
        return 0;
    }
}

/* Sample k of a row at the file's depth (1, 2, 4, 8 or 16 bits). */
static unsigned sample(const Png *p, const uint8_t *row, size_t k) {
    switch (p->depth) {
    case 16:
        return (unsigned)row[k * 2] << 8 | row[k * 2 + 1];
    case 8:
        return row[k];
    default: {
        size_t bit = k * (size_t)p->depth;
        unsigned mask = (1u << p->depth) - 1u;
        return (unsigned)(row[bit >> 3] >> (8 - p->depth - (int)(bit & 7))) & mask;
    }
    }
}

/* A sample widened (below 8 bits: scaled to 0..255) or narrowed (16 bits: its high byte) to 8 bits. */
static uint8_t to8(const Png *p, unsigned v) {
    switch (p->depth) {
    case 16:
        return (uint8_t)(v >> 8);
    case 8:
        return (uint8_t)v;
    default:
        return (uint8_t)(v * 255u / ((1u << p->depth) - 1u));
    }
}

/* Texel x of a row as RGBA into px. */
static void texel(const Png *p, const uint8_t *row, int x, uint8_t *px) {
    size_t k = (size_t)x * (size_t)p->channels;
    unsigned s0, s1, s2;
    switch (p->type) {
    case 0:
        s0 = sample(p, row, k);
        px[0] = px[1] = px[2] = to8(p, s0);
        px[3] = p->trns && s0 == p->key[0] ? 0 : 255;
        return;
    case 2:
        s0 = sample(p, row, k);
        s1 = sample(p, row, k + 1);
        s2 = sample(p, row, k + 2);
        px[0] = to8(p, s0);
        px[1] = to8(p, s1);
        px[2] = to8(p, s2);
        px[3] = p->trns && s0 == p->key[0] && s1 == p->key[1] && s2 == p->key[2] ? 0 : 255;
        return;
    case 3:
        s0 = sample(p, row, k);
        if ((int)s0 < p->npal) {
            memcpy(px, p->pal[s0], 4);
        } else {
            /* an index past the palette: opaque black */
            px[0] = px[1] = px[2] = 0;
            px[3] = 255;
        }
        return;
    case 4:
        px[0] = px[1] = px[2] = to8(p, sample(p, row, k));
        px[3] = to8(p, sample(p, row, k + 1));
        return;
    default:
        px[0] = to8(p, sample(p, row, k));
        px[1] = to8(p, sample(p, row, k + 1));
        px[2] = to8(p, sample(p, row, k + 2));
        px[3] = to8(p, sample(p, row, k + 3));
        return;
    }
}

/* The chunks before the image data: IHDR (first), PLTE, tRNS. Leaves p->at on the first IDAT. */
static int header(Png *p) {
    static const int k_channels[7] = {1, 0, 3, 1, 2, 0, 4};
    const uint8_t *d = p->data;
    int ok_depth;
    if (!png_is(d, p->size) || p->size < 33 || be32(d + 8) != 13 || memcmp(d + 12, "IHDR", 4) != 0) return 0;
    p->w = (int)be32(d + 16) > 0 ? (int)be32(d + 16) : 0;
    p->h = (int)be32(d + 20) > 0 ? (int)be32(d + 20) : 0;
    p->depth = d[24];
    p->type = d[25];
    p->interlace = d[28];
    if (p->w <= 0 || p->h <= 0 || p->w > PNG_SIDE_MAX || p->h > PNG_SIDE_MAX) return 0;
    if (p->type > 6 || !k_channels[p->type] || d[26] != 0 || d[27] != 0 || p->interlace > 1) return 0;
    switch (p->type) {
    case 0: ok_depth = p->depth == 1 || p->depth == 2 || p->depth == 4 || p->depth == 8 || p->depth == 16; break;
    case 3: ok_depth = p->depth == 1 || p->depth == 2 || p->depth == 4 || p->depth == 8; break;
    default: ok_depth = p->depth == 8 || p->depth == 16; break;
    }
    if (!ok_depth) return 0;
    p->channels = k_channels[p->type];
    p->bpp = (p->channels * p->depth + 7) / 8;
    p->at = 33;
    while (p->at + 12 <= p->size) {
        uint32_t len = be32(d + p->at);
        const uint8_t *type = d + p->at + 4, *body = d + p->at + 8;
        if (len > p->size - p->at - 12) return 0;
        if (memcmp(type, "IDAT", 4) == 0) return p->type != 3 || p->npal > 0;
        if (memcmp(type, "IEND", 4) == 0) return 0;
        if (memcmp(type, "PLTE", 4) == 0 && len % 3 == 0 && len <= 768) {
            uint32_t i;
            p->npal = (int)(len / 3);
            for (i = 0; i < len / 3; i++) {
                p->pal[i][0] = body[i * 3];
                p->pal[i][1] = body[i * 3 + 1];
                p->pal[i][2] = body[i * 3 + 2];
                p->pal[i][3] = 255;
            }
        } else if (memcmp(type, "tRNS", 4) == 0) {
            uint32_t i;
            if (p->type == 3) {
                for (i = 0; i < len && i < 256; i++) p->pal[i][3] = body[i];
            } else if (p->type == 0 && len >= 2) {
                p->key[0] = (uint16_t)(body[0] << 8 | body[1]);
                p->trns = 1;
            } else if (p->type == 2 && len >= 6) {
                for (i = 0; i < 3; i++) p->key[i] = (uint16_t)(body[i * 2] << 8 | body[i * 2 + 1]);
                p->trns = 1;
            }
        }
        p->at += 12 + (size_t)len;
    }
    return 0;
}

int png_decode(const uint8_t *data, size_t size, Image *out) {
    /* Adam7's seven passes: first column and row, then the steps across and down; no interlace is one pass of all. */
    static const int k_x0[7] = {0, 4, 0, 2, 0, 1, 0}, k_y0[7] = {0, 0, 4, 0, 2, 0, 1};
    static const int k_dx[7] = {8, 8, 4, 4, 2, 2, 1}, k_dy[7] = {8, 8, 8, 4, 4, 2, 2};
    Png p;
    uint8_t *rows = 0, *rgba = 0;
    size_t full;
    int pass, passes, ok = 0;
    memset(out, 0, sizeof(*out));
    memset(&p, 0, sizeof(p));
    p.data = data;
    p.size = size;
    if (!header(&p)) return 0;
    /* two rows of the widest pass: the one being read (its filter byte first) and the one above */
    full = ((size_t)p.w * (size_t)p.channels * (size_t)p.depth + 7) / 8;
    rows = calloc(2, full + 1);
    rgba = malloc((size_t)p.w * (size_t)p.h * 4);
    if (!rows || !rgba || inflateInit(&p.z) != Z_OK) goto done;
    p.z_open = 1;
    passes = p.interlace ? 7 : 1;
    for (pass = 0; pass < passes; pass++) {
        int x0 = p.interlace ? k_x0[pass] : 0, y0 = p.interlace ? k_y0[pass] : 0;
        int dx = p.interlace ? k_dx[pass] : 1, dy = p.interlace ? k_dy[pass] : 1;
        int pw = p.w > x0 ? (p.w - x0 + dx - 1) / dx : 0, ph = p.h > y0 ? (p.h - y0 + dy - 1) / dy : 0, y, x;
        size_t n = ((size_t)pw * (size_t)p.channels * (size_t)p.depth + 7) / 8;
        uint8_t *cur = rows, *prev = rows + full + 1;
        if (!pw || !ph) continue; /* an empty pass has no rows at all */
        memset(prev, 0, full + 1);
        for (y = 0; y < ph; y++) {
            uint8_t *swap;
            if (!inflate_row(&p, cur, n + 1) || !unfilter(cur[0], cur + 1, prev + 1, n, p.bpp)) goto done;
            for (x = 0; x < pw; x++) texel(&p, cur + 1, x, rgba + ((size_t)(y0 + y * dy) * (size_t)p.w + (size_t)(x0 + x * dx)) * 4);
            swap = cur;
            cur = prev;
            prev = swap;
        }
    }
    ok = 1;
done:
    if (p.z_open) inflateEnd(&p.z);
    free(rows);
    if (!ok) {
        free(rgba);
        return 0;
    }
    out->width = p.w;
    out->height = p.h;
    out->rgba = rgba;
    return 1;
}
