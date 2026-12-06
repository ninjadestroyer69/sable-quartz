/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "shot.h"

#include "common.h"
#include "fsutil.h"
#include "glview.h"
#include "hud.h"
#include "lang.h"
#include "plat.h"
#include "race.h"
#include "settings.h"
#include "sound.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

/* ---- the image writers (original code: the formats' own definitions) ---- */

typedef struct Out {
    uint8_t *p;
    size_t n, cap;
    int fail;
} Out;

static void out_bytes(Out *o, const void *b, size_t n) {
    if (o->fail) return;
    if (o->n + n > o->cap) {
        size_t cap = o->cap ? o->cap * 2 : 65536;
        uint8_t *q;
        while (cap < o->n + n) cap *= 2;
        q = (uint8_t *)realloc(o->p, cap);
        if (!q) {
            o->fail = 1;
            return;
        }
        o->p = q;
        o->cap = cap;
    }
    memcpy(o->p + o->n, b, n);
    o->n += n;
}

static void out_byte(Out *o, int b) {
    uint8_t c = (uint8_t)b;
    out_bytes(o, &c, 1);
}

static void out_le16(Out *o, unsigned v) {
    out_byte(o, (int)(v & 255));
    out_byte(o, (int)(v >> 8 & 255));
}

static void out_le32(Out *o, uint32_t v) {
    out_le16(o, v & 0xFFFFu);
    out_le16(o, v >> 16);
}

static void out_be16(Out *o, unsigned v) {
    out_byte(o, (int)(v >> 8 & 255));
    out_byte(o, (int)(v & 255));
}

static void out_be32(Out *o, uint32_t v) {
    out_be16(o, v >> 16);
    out_be16(o, v & 0xFFFFu);
}

/* rgba: w x h, top row first. */
static void write_bmp(Out *o, const uint8_t *rgba, int w, int h) {
    int row = (w * 3 + 3) & ~3, x, y;
    uint32_t size = 54u + (uint32_t)row * (uint32_t)h;
    out_byte(o, 'B');
    out_byte(o, 'M');
    out_le32(o, size);
    out_le32(o, 0);
    out_le32(o, 54);
    out_le32(o, 40);
    out_le32(o, (uint32_t)w);
    out_le32(o, (uint32_t)h);
    out_le16(o, 1);
    out_le16(o, 24);
    out_le32(o, 0);
    out_le32(o, (uint32_t)row * (uint32_t)h);
    out_le32(o, 2835);
    out_le32(o, 2835);
    out_le32(o, 0);
    out_le32(o, 0);
    for (y = h - 1; y >= 0; y--) {
        const uint8_t *s = rgba + (size_t)y * (size_t)w * 4;
        for (x = 0; x < w; x++) {
            out_byte(o, s[x * 4 + 2]);
            out_byte(o, s[x * 4 + 1]);
            out_byte(o, s[x * 4]);
        }
        for (x = w * 3; x < row; x++) out_byte(o, 0);
    }
}

/* DDS, uncompressed 32-bit A8R8G8B8. */
static void write_dds(Out *o, const uint8_t *rgba, int w, int h) {
    int i;
    out_bytes(o, "DDS ", 4);
    out_le32(o, 124);
    out_le32(o, 0x1u | 0x2u | 0x4u | 0x1000u | 0x8u);
    out_le32(o, (uint32_t)h);
    out_le32(o, (uint32_t)w);
    out_le32(o, (uint32_t)w * 4u);
    out_le32(o, 0);
    out_le32(o, 0);
    for (i = 0; i < 11; i++) out_le32(o, 0);
    out_le32(o, 32);
    out_le32(o, 0x41);
    out_le32(o, 0);
    out_le32(o, 32);
    out_le32(o, 0x00FF0000u);
    out_le32(o, 0x0000FF00u);
    out_le32(o, 0x000000FFu);
    out_le32(o, 0xFF000000u);
    out_le32(o, 0x1000);
    for (i = 0; i < 4; i++) out_le32(o, 0);
    for (i = 0; i < w * h; i++) {
        out_byte(o, rgba[i * 4 + 2]);
        out_byte(o, rgba[i * 4 + 1]);
        out_byte(o, rgba[i * 4]);
        out_byte(o, 255);
    }
}

static void png_chunk(Out *o, const char *type, const uint8_t *data, uint32_t n) {
    uLong crc = crc32(0L, (const Bytef *)type, 4);
    if (n) crc = crc32(crc, data, n);
    out_be32(o, n);
    out_bytes(o, type, 4);
    if (n) out_bytes(o, data, n);
    out_be32(o, (uint32_t)crc);
}

/* PNG, 8-bit RGB, rows unfiltered, deflated. */
static void write_png(Out *o, const uint8_t *rgba, int w, int h) {
    static const uint8_t sig[8] = {137, 'P', 'N', 'G', 13, 10, 26, 10};
    size_t raw_n = (size_t)h * ((size_t)w * 3 + 1);
    uint8_t *raw = (uint8_t *)malloc(raw_n), ihdr[13];
    uLongf zn = compressBound((uLong)raw_n);
    uint8_t *z = (uint8_t *)malloc(zn);
    int x, y;
    if (!raw || !z) {
        free(raw);
        free(z);
        o->fail = 1;
        return;
    }
    for (y = 0; y < h; y++) {
        uint8_t *d = raw + (size_t)y * ((size_t)w * 3 + 1);
        const uint8_t *s = rgba + (size_t)y * (size_t)w * 4;
        *d++ = 0;
        for (x = 0; x < w; x++) {
            *d++ = s[x * 4];
            *d++ = s[x * 4 + 1];
            *d++ = s[x * 4 + 2];
        }
    }
    if (compress2(z, &zn, raw, (uLong)raw_n, 6) != Z_OK) {
        o->fail = 1;
    } else {
        out_bytes(o, sig, 8);
        ihdr[0] = (uint8_t)(w >> 24);
        ihdr[1] = (uint8_t)(w >> 16);
        ihdr[2] = (uint8_t)(w >> 8);
        ihdr[3] = (uint8_t)w;
        ihdr[4] = (uint8_t)(h >> 24);
        ihdr[5] = (uint8_t)(h >> 16);
        ihdr[6] = (uint8_t)(h >> 8);
        ihdr[7] = (uint8_t)h;
        ihdr[8] = 8;
        ihdr[9] = 2;
        ihdr[10] = ihdr[11] = ihdr[12] = 0;
        png_chunk(o, "IHDR", ihdr, 13);
        png_chunk(o, "IDAT", z, (uint32_t)zn);
        png_chunk(o, "IEND", 0, 0);
    }
    free(raw);
    free(z);
}

/* ---- baseline JPEG (ITU T.81: 4:2:0, the annex K tables, quality 90) ---- */

static const uint8_t k_zz[64] = {0,  1,  8,  16, 9,  2,  3,  10, 17, 24, 32, 25, 18, 11, 4,  5,  12, 19, 26, 33, 40, 48,
                                 41, 34, 27, 20, 13, 6,  7,  14, 21, 28, 35, 42, 49, 56, 57, 50, 43, 36, 29, 22, 15, 23,
                                 30, 37, 44, 51, 58, 59, 52, 45, 38, 31, 39, 46, 53, 60, 61, 54, 47, 55, 62, 63};
static const uint8_t k_qy[64] = {16, 11, 10, 16, 24,  40,  51,  61,  12, 12, 14, 19, 26,  58,  60,  55,  14, 13, 16, 24, 40, 57,
                                 69, 56, 14, 17, 22,  29,  51,  87,  80, 62, 18, 22, 37,  56,  68,  109, 103, 77, 24, 35, 55, 64,
                                 81, 104, 113, 92, 49, 64, 78, 87, 103, 121, 120, 101, 72, 92, 95, 98, 112, 100, 103, 99};
static const uint8_t k_qc[64] = {17, 18, 24, 47, 99, 99, 99, 99, 18, 21, 26, 66, 99, 99, 99, 99, 24, 26, 56, 99, 99, 99,
                                 99, 99, 47, 66, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
                                 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99};
static const uint8_t k_dc_bits[16] = {0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0};
static const uint8_t k_dc_val[12] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11};
static const uint8_t k_dcc_bits[16] = {0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0};
static const uint8_t k_ac_bits[16] = {0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0, 0, 1, 0x7d};
static const uint8_t k_ac_val[162] = {
    0x01, 0x02, 0x03, 0x00, 0x04, 0x11, 0x05, 0x12, 0x21, 0x31, 0x41, 0x06, 0x13, 0x51, 0x61, 0x07, 0x22, 0x71, 0x14, 0x32, 0x81,
    0x91, 0xa1, 0x08, 0x23, 0x42, 0xb1, 0xc1, 0x15, 0x52, 0xd1, 0xf0, 0x24, 0x33, 0x62, 0x72, 0x82, 0x09, 0x0a, 0x16, 0x17, 0x18,
    0x19, 0x1a, 0x25, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x34, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47, 0x48,
    0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74, 0x75,
    0x76, 0x77, 0x78, 0x79, 0x7a, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x98, 0x99,
    0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba, 0xc2, 0xc3,
    0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe1, 0xe2, 0xe3, 0xe4, 0xe5,
    0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf1, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa};
static const uint8_t k_acc_bits[16] = {0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0, 1, 2, 0x77};
static const uint8_t k_acc_val[162] = {
    0x00, 0x01, 0x02, 0x03, 0x11, 0x04, 0x05, 0x21, 0x31, 0x06, 0x12, 0x41, 0x51, 0x07, 0x61, 0x71, 0x13, 0x22, 0x32, 0x81, 0x08,
    0x14, 0x42, 0x91, 0xa1, 0xb1, 0xc1, 0x09, 0x23, 0x33, 0x52, 0xf0, 0x15, 0x62, 0x72, 0xd1, 0x0a, 0x16, 0x24, 0x34, 0xe1, 0x25,
    0xf1, 0x17, 0x18, 0x19, 0x1a, 0x26, 0x27, 0x28, 0x29, 0x2a, 0x35, 0x36, 0x37, 0x38, 0x39, 0x3a, 0x43, 0x44, 0x45, 0x46, 0x47,
    0x48, 0x49, 0x4a, 0x53, 0x54, 0x55, 0x56, 0x57, 0x58, 0x59, 0x5a, 0x63, 0x64, 0x65, 0x66, 0x67, 0x68, 0x69, 0x6a, 0x73, 0x74,
    0x75, 0x76, 0x77, 0x78, 0x79, 0x7a, 0x82, 0x83, 0x84, 0x85, 0x86, 0x87, 0x88, 0x89, 0x8a, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97,
    0x98, 0x99, 0x9a, 0xa2, 0xa3, 0xa4, 0xa5, 0xa6, 0xa7, 0xa8, 0xa9, 0xaa, 0xb2, 0xb3, 0xb4, 0xb5, 0xb6, 0xb7, 0xb8, 0xb9, 0xba,
    0xc2, 0xc3, 0xc4, 0xc5, 0xc6, 0xc7, 0xc8, 0xc9, 0xca, 0xd2, 0xd3, 0xd4, 0xd5, 0xd6, 0xd7, 0xd8, 0xd9, 0xda, 0xe2, 0xe3, 0xe4,
    0xe5, 0xe6, 0xe7, 0xe8, 0xe9, 0xea, 0xf2, 0xf3, 0xf4, 0xf5, 0xf6, 0xf7, 0xf8, 0xf9, 0xfa};

typedef struct Huff {
    uint16_t code[256];
    uint8_t len[256];
} Huff;

static void huff_build(Huff *t, const uint8_t bits[16], const uint8_t *val) {
    int l, i, k = 0;
    unsigned code = 0;
    memset(t, 0, sizeof(*t));
    for (l = 1; l <= 16; l++) {
        for (i = 0; i < bits[l - 1]; i++) {
            t->code[val[k]] = (uint16_t)code++;
            t->len[val[k]] = (uint8_t)l;
            k++;
        }
        code <<= 1;
    }
}

typedef struct Bits {
    Out *o;
    uint32_t acc;
    int n;
} Bits;

static void bits_put(Bits *b, unsigned v, int n) {
    b->acc = (b->acc << n) | (v & ((1u << n) - 1u));
    b->n += n;
    while (b->n >= 8) {
        int c = (int)(b->acc >> (b->n - 8)) & 255;
        out_byte(b->o, c);
        if (c == 255) out_byte(b->o, 0);
        b->n -= 8;
    }
}

static void bits_flush(Bits *b) {
    if (b->n > 0) bits_put(b, 0x7F, 8 - b->n);
}

static int bit_size(int v) {
    int n = 0;
    if (v < 0) v = -v;
    while (v) {
        n++;
        v >>= 1;
    }
    return n;
}

static void put_value(Bits *b, int v, int n) {
    if (n) bits_put(b, (unsigned)(v < 0 ? v + (1 << n) - 1 : v), n);
}

/* One 8 x 8 block: forward DCT, quantised, its DC as a difference, the AC run lengths. */
static void jpeg_block(Bits *b, const float in[64], const float qinv[64], int *dc, const Huff *hd, const Huff *ha) {
    static float cs[8][8];
    static int ready;
    float tmp[64], co[64];
    int u, v, x, y, q[64], diff, n, run, k;
    if (!ready) {
        for (u = 0; u < 8; u++) {
            for (x = 0; x < 8; x++) cs[u][x] = (u == 0 ? 0.35355339f : 0.5f) * cosf((2.0f * (float)x + 1.0f) * (float)u * 3.14159265f / 16.0f);
        }
        ready = 1;
    }
    for (y = 0; y < 8; y++) {
        for (u = 0; u < 8; u++) {
            float s = 0;
            for (x = 0; x < 8; x++) s += cs[u][x] * in[y * 8 + x];
            tmp[y * 8 + u] = s;
        }
    }
    for (u = 0; u < 8; u++) {
        for (v = 0; v < 8; v++) {
            float s = 0;
            for (y = 0; y < 8; y++) s += cs[v][y] * tmp[y * 8 + u];
            co[v * 8 + u] = s;
        }
    }
    for (k = 0; k < 64; k++) {
        float f = co[k_zz[k]] * qinv[k_zz[k]];
        q[k] = (int)(f < 0 ? f - 0.5f : f + 0.5f);
    }
    diff = q[0] - *dc;
    *dc = q[0];
    n = bit_size(diff);
    bits_put(b, hd->code[n], hd->len[n]);
    put_value(b, diff, n);
    run = 0;
    for (k = 1; k < 64; k++) {
        if (q[k] == 0) {
            run++;
            continue;
        }
        while (run > 15) {
            bits_put(b, ha->code[0xF0], ha->len[0xF0]);
            run -= 16;
        }
        n = bit_size(q[k]);
        bits_put(b, ha->code[(run << 4) | n], ha->len[(run << 4) | n]);
        put_value(b, q[k], n);
        run = 0;
    }
    if (run) bits_put(b, ha->code[0], ha->len[0]);
}

static void write_jpg(Out *o, const uint8_t *rgba, int w, int h) {
    static const int quality = 90;
    Huff hdy, hay, hdc, hac;
    uint8_t qy[64], qc[64];
    float qiy[64], qic[64];
    int i, scale = quality < 50 ? 5000 / quality : 200 - quality * 2, mx, my, dcy = 0, dcb = 0, dcr = 0;
    Bits b = {o, 0, 0};
    for (i = 0; i < 64; i++) {
        int a = (k_qy[i] * scale + 50) / 100, c = (k_qc[i] * scale + 50) / 100;
        qy[i] = (uint8_t)(a < 1 ? 1 : a > 255 ? 255 : a);
        qc[i] = (uint8_t)(c < 1 ? 1 : c > 255 ? 255 : c);
        qiy[i] = 1.0f / (float)qy[i];
        qic[i] = 1.0f / (float)qc[i];
    }
    huff_build(&hdy, k_dc_bits, k_dc_val);
    huff_build(&hay, k_ac_bits, k_ac_val);
    huff_build(&hdc, k_dcc_bits, k_dc_val);
    huff_build(&hac, k_acc_bits, k_acc_val);
    out_be16(o, 0xFFD8);
    out_be16(o, 0xFFE0);
    out_be16(o, 16);
    out_bytes(o, "JFIF", 5);
    out_be16(o, 0x0101);
    out_byte(o, 0);
    out_be16(o, 1);
    out_be16(o, 1);
    out_be16(o, 0);
    out_be16(o, 0xFFDB);
    out_be16(o, 132);
    out_byte(o, 0);
    for (i = 0; i < 64; i++) out_byte(o, qy[k_zz[i]]);
    out_byte(o, 1);
    for (i = 0; i < 64; i++) out_byte(o, qc[k_zz[i]]);
    out_be16(o, 0xFFC0);
    out_be16(o, 17);
    out_byte(o, 8);
    out_be16(o, (unsigned)h);
    out_be16(o, (unsigned)w);
    out_byte(o, 3);
    out_byte(o, 1);
    out_byte(o, 0x22);
    out_byte(o, 0);
    out_byte(o, 2);
    out_byte(o, 0x11);
    out_byte(o, 1);
    out_byte(o, 3);
    out_byte(o, 0x11);
    out_byte(o, 1);
    {
        /* The four Huffman tables: DC and AC of luminance (class 0 / 1, id 0), of chrominance (id 1). */
        const uint8_t *bits[4] = {k_dc_bits, k_ac_bits, k_dcc_bits, k_acc_bits};
        const uint8_t *vals[4] = {k_dc_val, k_ac_val, k_dc_val, k_acc_val};
        const int id[4] = {0x00, 0x10, 0x01, 0x11};
        int t;
        for (t = 0; t < 4; t++) {
            int cnt = 0;
            for (i = 0; i < 16; i++) cnt += bits[t][i];
            out_be16(o, 0xFFC4);
            out_be16(o, (unsigned)(19 + cnt));
            out_byte(o, id[t]);
            out_bytes(o, bits[t], 16);
            out_bytes(o, vals[t], (size_t)cnt);
        }
    }
    out_be16(o, 0xFFDA);
    out_be16(o, 12);
    out_byte(o, 3);
    out_byte(o, 1);
    out_byte(o, 0x00);
    out_byte(o, 2);
    out_byte(o, 0x11);
    out_byte(o, 3);
    out_byte(o, 0x11);
    out_byte(o, 0);
    out_byte(o, 63);
    out_byte(o, 0);
    for (my = 0; my < h; my += 16) {
        for (mx = 0; mx < w; mx += 16) {
            float yb[4][64], cb[64], cr[64];
            int bx, by;
            memset(cb, 0, sizeof(cb));
            memset(cr, 0, sizeof(cr));
            for (by = 0; by < 16; by++) {
                for (bx = 0; bx < 16; bx++) {
                    int px = mx + bx < w ? mx + bx : w - 1, py = my + by < h ? my + by : h - 1;
                    const uint8_t *s = rgba + ((size_t)py * (size_t)w + (size_t)px) * 4;
                    float r = s[0], g = s[1], bl = s[2];
                    yb[(by >> 3) * 2 + (bx >> 3)][(by & 7) * 8 + (bx & 7)] = 0.299f * r + 0.587f * g + 0.114f * bl - 128.0f;
                    cb[(by >> 1) * 8 + (bx >> 1)] += 0.25f * (-0.168736f * r - 0.331264f * g + 0.5f * bl);
                    cr[(by >> 1) * 8 + (bx >> 1)] += 0.25f * (0.5f * r - 0.418688f * g - 0.081312f * bl);
                }
            }
            for (i = 0; i < 4; i++) jpeg_block(&b, yb[i], qiy, &dcy, &hdy, &hay);
            jpeg_block(&b, cb, qic, &dcb, &hdc, &hac);
            jpeg_block(&b, cr, qic, &dcr, &hdc, &hac);
        }
    }
    bits_flush(&b);
    out_be16(o, 0xFFD9);
}

/* ---- the command ---- */

static struct {
    int busy, done, ok, sound;
    Thread th;
    int threaded;
    uint8_t *px;
    int w, h, type;
    char path[PATH_CAP];
    char said[PATH_CAP];
} g_s;

static void shot_work(void *arg) {
    Out o;
    FILE *f;
    (void)arg;
    memset(&o, 0, sizeof(o));
    if (g_s.type == 1) write_bmp(&o, g_s.px, g_s.w, g_s.h);
    else if (g_s.type == 3) write_png(&o, g_s.px, g_s.w, g_s.h);
    else if (g_s.type == 4) write_dds(&o, g_s.px, g_s.w, g_s.h);
    else write_jpg(&o, g_s.px, g_s.w, g_s.h);
    g_s.ok = 0;
    if (!o.fail && (f = fopen(g_s.path, "wb")) != 0) {
        g_s.ok = fwrite(o.p, 1, o.n, f) == o.n;
        if (fclose(f) != 0) g_s.ok = 0;
    }
    free(o.p);
    free(g_s.px);
    g_s.px = 0;
    g_s.done = 1;
}

/* The picture of the swap (glview), bottom row first: turned top row first, then encoded on its thread. */
static void shot_pixels(uint8_t *rgba, int w, int h, void *ctx) {
    int y;
    size_t row = (size_t)w * 4;
    uint8_t *tmp = (uint8_t *)malloc(row);
    (void)ctx;
    if (!rgba) {
        g_s.ok = 0;
        g_s.done = 1;
        free(tmp);
        return;
    }
    for (y = 0; tmp && y < h / 2; y++) {
        memcpy(tmp, rgba + (size_t)y * row, row);
        memcpy(rgba + (size_t)y * row, rgba + (size_t)(h - 1 - y) * row, row);
        memcpy(rgba + (size_t)(h - 1 - y) * row, tmp, row);
    }
    free(tmp);
    g_s.px = rgba;
    g_s.w = w;
    g_s.h = h;
    g_s.threaded = thread_create(&g_s.th, "rfv_shot", shot_work, 0, THREAD_CORE_ANY, 64 * 1024) == 0;
    if (!g_s.threaded) shot_work(0);
}

void shot_request(const char *game_root) {
    static const char *const ext[5] = {"jpg", "bmp", "jpg", "png", "dds"};
    char dir[PATH_CAP];
    PlatStat st;
    int n, type = (int)settings_value("Screenshot File Type", 0);
    if (g_s.busy) return;
    if (type < 0 || type > 4) type = 0;
    snprintf(dir, sizeof(dir), "%s/UserData/ScreenShots", plat_own_root(game_root));
    plat_mkdir(dir);
    for (n = 0; n < 1000; n++) {
        snprintf(g_s.path, sizeof(g_s.path), "%s/GRAB_%03d.%s", dir, n, ext[type]);
        if (plat_stat(g_s.path, &st) < 0) break;
    }
    if (n >= 1000) return;
    g_s.type = type;
    g_s.busy = 1;
    g_s.done = 0;
    /* The sound when the session's sounds are loaded; else the message once written. */
    g_s.sound = sound_event_ready(SOUND_EV_SCREENSHOT);
    if (g_s.sound) sound_event(SOUND_EV_SCREENSHOT);
    glview_shot_take(shot_pixels, 0);
}

const char *shot_poll(void) {
    g_s.said[0] = 0;
    if (!g_s.busy || !g_s.done) return g_s.said;
    if (g_s.threaded) thread_join(&g_s.th);
    g_s.threaded = 0;
    g_s.busy = 0;
    if (g_s.ok) {
        if (!g_s.sound) hud_message(lang_tr("Screen Saved"), 3); /* sub_48EFD0 */
        str_copy(g_s.said, sizeof(g_s.said), g_s.path);
    }
    return g_s.said;
}
