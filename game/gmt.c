/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "gmt.h"
#include "glview.h"
#include "gmtcrypt.h"
#include "port.h"
#include "shaders.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "simmath.h"

/*
 * GMT layout (GMOTOR_GMT 2.x, as stored in the vehicle MAS archives):
 *   +0x000 material library offset; all stored offsets are relative to file+4
 *   +0x004 mesh flags; +0x0E4 / +0x0E8 the mesh's own LODIn / LODOut
 *   +0x0F8 4x4 object matrix, row vectors, translation in the last row (all zero = identity)
 *   +0x174 primitive count, +0x178 primitive table offset; records are 0x84 bytes; +0x194 mesh name
 *   +0x17C triangle count, +0x180 triangle table offset: the mesh's own list of its triangles, records of 32 bytes
 *   (three u16 vertex numbers in the triangle's primitive, +8 the primitive's number in the table); the same triangles
 *   as the primitives' index lists, in another order. The game's ground and collision read the triangles from it.
 * Primitive record: tag, position buffer, 8-byte stream, texcoord buffer, 32-byte stream, bump vectors, vertex count,
 * -, index count, index buffer, ..., material. Tag bit 0x20000000 selects an indexed triangle list, otherwise the
 * indices form a strip; bit 0x4 has the bump vectors (24 bytes a vertex: tangent, binormal).
 * Position records are 32 bytes (xyz, normal, diffuse, specular); texcoord records hold four uv pairs.
 * +0x1D4 holds the 16-byte obfuscated version string ("GMOTOR_GMT_2.20").
 *
 * Encrypted GMTs (MAS entry flag 0x8000: the ISI cars, Panoz, rF3, BMW, some pit objects) prepend two 64-bit
 * words; the second seeds the key. Everything after the following u32 is XORed with a stream of key bytes, and
 * the key is re-mixed after each 64-byte block from bits of that block's ciphertext. Without the 16-byte prefix
 * the decrypted file is a plain GMT. The game also requires the two words to XOR to a registered key; files that
 * fail that check never load there, and here they fail the version check after decryption.
 */

#define REC_SIZE 0x84
#define STAGE_SIZE_MIN 0xac
#define VERSION_AT GMT_VERSION_AT
#define CRYPT_PREFIX GMT_CRYPT_PREFIX
#define CRYPT_START GMT_CRYPT_START

/* The version's test and the stream: gmtcrypt.c (shared with the launcher's rain treads). */
#define version_ok gmt_version_ok
#define crypt_key gmt_crypt_key
#define crypt_apply_to gmt_crypt_apply_to

static void crypt_apply(uint8_t *p, size_t n, uint64_t key) {
    crypt_apply_to(p, n, key, n);
}

/* An encrypted file decrypted in its own buffer (gmt_parse_full_owned): its first bytes are tried on a copy, up to the
   version string, and the whole file is decrypted only when they are a GMT; the plain bytes then start CRYPT_PREFIX in.
   0 when it is not one (the buffer is left as it was). */

/* Plausibility check for a uint32_t interpreted as a float: small values are always plausible,
   large values must be finite and in a reasonable range. */
static int ams1_plausible(uint32_t u)
{
    float f;
    if (u == 0 || u < 0x10000u) return 1;
    memcpy(&f, &u, 4);
    return isfinite(f) && fabsf(f) >= 1e-4f && fabsf(f) <= 64.0f;
}

/* Score how many 32-byte blocks have plausible float values after XOR with key k. */
static int ams1_score_key(const uint8_t *ct, size_t off, size_t n, uint8_t k)
{
    int s = 0;
    size_t i;
    for (i = (4 - (off & 3)) & 3; i + 4 <= n; i += 4) {
        uint32_t u = (uint32_t)(ct[i] ^ k)
                   | ((uint32_t)(ct[i + 1] ^ k) << 8)
                   | ((uint32_t)(ct[i + 2] ^ k) << 16)
                   | ((uint32_t)(ct[i + 3] ^ k) << 24);
        s += ams1_plausible(u);
    }
    return s;
}

/* Read 4 little-endian bytes. */
static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
/* Find the key byte (0..255) that gives the highest plausibility score; return margin difference. */
static uint8_t ams1_best_key(const uint8_t *ct, size_t off, size_t n, int *margin)
{
    int b = -1, b2 = -1, k;
    uint8_t bk = 0;
    for (k = 0; k < 256; k++) {
        int s = ams1_score_key(ct, off, n, (uint8_t)k);
        if (s > b) { b2 = b; b = s; bk = (uint8_t)k; }
        else if (s > b2) { b2 = s; }
    }
    *margin = b - b2;
    return bk;
}

static float rdf(const uint8_t *p) {
    uint32_t u = rd32(p);
    float f;
    memcpy(&f, &u, sizeof(f));
    return f;
}
static int ams1_dom_score(const uint8_t *blk, size_t len, uint8_t k) {
    int score = 0;
    size_t i;
    for (i = 0; i + 4 <= len; i += 4) {
        uint32_t u = rd32(blk + i) ^ ((uint32_t)k * 0x01010101u);
        if (u == 0u || u == 0xFFFFFFFFu) {
            score += 2; /* valid zero padding or -1 sentinel */
        } else if ((u & 0x7F800000u) == 0x7F800000u) {
            score -= 10; /* invalid NaN/Inf float */
        } else if ((u & 0x7FFFFFFFu) >= 0x34000000u && (u & 0x7FFFFFFFu) <= 0x41200000u) {
            score += 3; /* valid normalized/small float */
        }
    }
    for (i = 0; i < len; i++) {
        uint8_t c = (uint8_t)(blk[i] ^ k);
        if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.') {
            score += 1;
        }
    }
    return score;
}

static int g_gmt_ams1 = 0;
/* An encrypted file decrypted in its own buffer (gmt_parse_full_owned): its first bytes are tried on a copy, up to the
   version string, and the whole file is decrypted only when they are a GMT; the plain bytes then start CRYPT_PREFIX in.
   0 when it is not one (the buffer is left as it was). */
static int decrypt_in_place(uint8_t *data, size_t size) {
    /* The head (n % 64 bytes, at most 63) and the whole 64-byte blocks up to the end of the version string. */
    uint8_t probe[64 + ((VERSION_AT + 16 + 63) / 64 + 1) * 64];
    size_t n, want = VERSION_AT + 16 - (CRYPT_START - CRYPT_PREFIX);
    if (size < CRYPT_PREFIX + VERSION_AT + 16) {
        return 0;
    }
    n = size - CRYPT_START;
    {
        size_t copy = n % 64 + ((want + 63) / 64 + 1) * 64;
        if (copy > n) copy = n;
        if (copy > sizeof(probe)) return 0;
        memcpy(probe, data + CRYPT_START, copy);
        crypt_apply_to(probe, n, crypt_key(data + 8), want);
    }
    /* Keep the existing rFactor 1 path intact when version_ok succeeds. */
    if (version_ok(probe + (VERSION_AT - (CRYPT_START - CRYPT_PREFIX)))) {
        crypt_apply(data + CRYPT_START, n, crypt_key(data + 8));
        return 1;
    }
    /* AMS1 / Automobilista 1 .gmt format detection (only when rFactor 1 decryption fails). */
    if (size > 0x220) {
        uint32_t magic = rd32(data);
        uint32_t tail  = rd32(data + 0x10);
        uint32_t flag  = rd32(data + 0x14);
        if (magic == 0x960524e9u && flag == 0x04000020u && (size_t)tail + 0x20 < size) {
            typedef struct { uint32_t kind; size_t off; size_t len; uint32_t vc; } Ams1Region;
            g_gmt_ams1 = 1;
            size_t start;
            size_t p;
            size_t pass_a_end;
            int blocks;
            int weak_blocks;
            int struct_blocks;
            int struct_diff;
            uint8_t prev_k;
            int have_prev;
            uint32_t prim_count;
            uint32_t table;
            int header_known;
            int fallback_all;
            Ams1Region regions[1024];
            int region_n;
            start = 0x14 + ((size - 20) % 128);
            if (start >= size) return 0;
            blocks = 0;
            weak_blocks = 0;
            struct_blocks = 0;
            struct_diff = 0;
            prev_k = 0;
            have_prev = 0;
            prim_count = 0;
            table = 0;
            header_known = 0;
            fallback_all = 0;
            region_n = 0;
            pass_a_end = size; /* extended once header known */

            /* Pass A: decrypt until primitive table+records are covered. */
            for (p = start; p < size && p < pass_a_end; p += 128) {
                size_t blen = (size - p < 128) ? (size - p) : 128;
                uint8_t k;
                int freq[256];
                int i;
                int dom;
                int cnt;
                blocks++;
                memset(freq, 0, sizeof(freq));
                for (i = 0; i < (int)blen; i++) {
                    freq[data[p + i]]++;
                }
                dom = 0;
                cnt = 0;
                for (i = 0; i < 256; i++) {
                    if (freq[i] > cnt) {
                        cnt = freq[i];
                        dom = i;
                    }
                }
                if (p <= 0x1E4 && 0x1E4 < p + blen) {
                    k = (uint8_t)(data[0x1E4] ^ 0xC8);
                } else if (cnt >= 16) {
                    uint8_t a = (uint8_t)dom;
                    uint8_t b = (uint8_t)(dom ^ 0xFFu);
                    k = (ams1_dom_score(data + p, blen, b) > ams1_dom_score(data + p, blen, a)) ? b : a;
                } else {
                    int margin;
                    weak_blocks++;
                    k = ams1_best_key(data + p, p, blen, &margin);
                }
                prev_k = k;
                have_prev = 1;
                {
                    size_t t;
                    for (t = 0; t < blen; t++) {
                        data[p + t] ^= k;
                    }
                }
                /* Once block covering 0x190 is decrypted, read header. */
                if (!header_known && p <= 0x190 && 0x190 < p + blen) {
                    prim_count = rd32(data + 0x184);
                    table = rd32(data + 0x188) + 4;
                    header_known = 1;
                    if (prim_count == 0 || prim_count > 4096 || table >= size) {
                        /* fallback: decrypt whole file with Pass A dominance rule */
                        fallback_all = 1;
                        pass_a_end = size;
                    } else {
                        size_t need = (size_t)16 + (size_t)table + (size_t)prim_count * (size_t)REC_SIZE;
                        pass_a_end = need;
                        if (pass_a_end > size) pass_a_end = size;
                    }
                }
            }

            /* If header never became known (small file), treat as fallback. */
            if (!header_known) {
                fallback_all = 1;
            }

            if (!fallback_all && header_known) {
                uint32_t krec;
                /* Build regions from primitive records. */
                for (krec = 0; krec < prim_count && region_n < 1024; krec++) {
                    size_t rec_off = (size_t)16 + (size_t)table + (size_t)krec * (size_t)REC_SIZE;
                    const uint8_t *rec;
                    uint32_t tagv;
                    uint32_t vc;
                    uint32_t ic;
                    uint32_t posv;
                    uint32_t iov;
                    uint32_t uvv;
                    size_t pos;
                    size_t io;
                    size_t uv;
                    if (rec_off + (size_t)REC_SIZE > size) break;
                    rec = data + rec_off;
                    tagv = rd32(rec);
                    posv = rd32(rec + 4);
                    uvv = rd32(rec + 12);
                    vc = rd32(rec + 24);
                    ic = rd32(rec + 32);
                    iov = rd32(rec + 36);
                    if ((tagv & 0x4001u) != 0x4001u || vc == 0 || vc > 65535 || ic < 3) continue;
                    pos = (size_t)posv + 4;
                    io = (size_t)iov + 4;
                    /* vertices */
                    if (region_n < 1024 && (size_t)16 + pos + (size_t)vc * 32 <= size) {
                        regions[region_n].kind = 1; /* vertex */
                        regions[region_n].off = (size_t)16 + pos;
                        regions[region_n].len = (size_t)vc * 32;
                        regions[region_n].vc = vc;
                        region_n++;
                    }
                    /* indices */
                    if (region_n < 1024 && (size_t)16 + io + (size_t)ic * 2 <= size) {
                        regions[region_n].kind = 2; /* index */
                        regions[region_n].off = (size_t)16 + io;
                        regions[region_n].len = (size_t)ic * 2;
                        regions[region_n].vc = vc;
                        region_n++;
                    }
                    /* uvs */
                    if (uvv != 0 && region_n < 1024) {
                        uv = (size_t)uvv + 4;
                        if ((size_t)16 + uv + (size_t)vc * 32 <= size) {
                            regions[region_n].kind = 3; /* uv */
                            regions[region_n].off = (size_t)16 + uv;
                            regions[region_n].len = (size_t)vc * 32;
                            regions[region_n].vc = vc;
                            region_n++;
                        }
                    }
                }

                /* Pass B: remaining blocks (p continues from Pass A). */
                for (; p < size; p += 128) {
                    size_t blen = (size - p < 128) ? (size - p) : 128;
                    uint8_t k;
                    int freq[256];
                    int i;
                    int dom;
                    int cnt;
                    uint8_t dom_k;
                    int has_region;
                    int has_index_region;
                    blocks++;
                    memset(freq, 0, sizeof(freq));
                    for (i = 0; i < (int)blen; i++) {
                        freq[data[p + i]]++;
                    }
                    dom = 0;
                    cnt = 0;
                    for (i = 0; i < 256; i++) {
                        if (freq[i] > cnt) {
                            cnt = freq[i];
                            dom = i;
                        }
                    }
                    /* dominance-rule key */
                    if (p <= 0x1E4 && 0x1E4 < p + blen) {
                        dom_k = (uint8_t)(data[0x1E4] ^ 0xC8);
                    } else if (cnt >= 16) {
                        uint8_t a = (uint8_t)dom;
                        uint8_t b = (uint8_t)(dom ^ 0xFFu);
                        dom_k = (ams1_dom_score(data + p, blen, b) > ams1_dom_score(data + p, blen, a)) ? b : a;
                    } else {
                        int margin;
                        weak_blocks++;
                        dom_k = ams1_best_key(data + p, p, blen, &margin);
                    }
                    k = dom_k;

                    has_region = 0;
                    has_index_region = 0;
                    for (i = 0; i < region_n; i++) {
                        size_t ro = regions[i].off;
                        size_t rl = regions[i].len;
                        if (p < ro + rl && ro < p + blen) {
                            has_region = 1;
                            if (regions[i].kind == 2) has_index_region = 1;
                        }
                    }

                    if (has_region) {
                        struct_blocks++;
                        if (p <= 0x1E4 && 0x1E4 < p + blen) {
                            k = dom_k;
                        } else if (has_index_region && cnt >= 16) {
                            /* Index block: dom is exact key (cnt>=16), do not search/flip. */
                            k = (uint8_t)dom;
                            if (k != dom_k) struct_diff++;
                        } else if (has_index_region && cnt < 16) {
                            /* Index block with low dominance: search all 256 keys by index score. */
                            int best_score;
                            int best_k;
                            int cand;
                            best_score = -2147483647;
                            best_k = (int)dom_k;
                            for (cand = 0; cand < 256; cand++) {
                                int ck = cand;
                                int score = 0;
                                int ri;
                                for (ri = 0; ri < region_n; ri++) {
                                    size_t ro = regions[ri].off;
                                    size_t rl = regions[ri].len;
                                    size_t rstart;
                                    size_t rend;
                                    if (!(p < ro + rl && ro < p + blen)) continue;
                                    rstart = (p > ro) ? p : ro;
                                    rend = (p + blen < ro + rl) ? (p + blen) : (ro + rl);
                                    if (regions[ri].kind == 1) {
                                        /* vertex records: 32-byte records starting at region_start + 32*n */
                                        size_t off;
                                        for (off = ro; off + 32 <= ro + rl; off += 32) {
                                            if (off >= rstart && off + 32 <= rend) {
                                                uint8_t vb[32];
                                                int b;
                                                float x, y, z, nxv, nyv, nzv;
                                                float nn;
                                                int finite6;
                                                for (b = 0; b < 32; b++) vb[b] = (uint8_t)(data[off + b] ^ (uint8_t)ck);
                                                x = rdf(vb + 0); y = rdf(vb + 4); z = rdf(vb + 8);
                                                nxv = rdf(vb + 12); nyv = rdf(vb + 16); nzv = rdf(vb + 20);
                                                finite6 = isfinite(x) && isfinite(y) && isfinite(z) && isfinite(nxv) && isfinite(nyv) && isfinite(nzv);
                                                if (finite6) {
                                                    nn = nxv * nxv + nyv * nyv + nzv * nzv;
                                                    if (fabsf(nn - 1.0f) < 0.03f) score += 6;
                                                    if (fabsf(x) < 4.5f && fabsf(y) < 4.5f && fabsf(z) < 4.5f) score += 2;
                                                }
                                            }
                                        }
                                    } else if (regions[ri].kind == 2) {
                                        /* index: 2-byte aligned uint16 */
                                        size_t off = rstart;
                                        int prev_val;
                                        int have_prev_val;
                                        if (((off - ro) & 1u) != 0) off++;
                                        prev_val = 0;
                                        have_prev_val = 0;
                                        for (; off + 2 <= rend; off += 2) {
                                            uint16_t val = (uint16_t)((uint16_t)(data[off] ^ (uint8_t)ck) | ((uint16_t)(data[off + 1] ^ (uint8_t)ck) << 8));
                                            if ((uint32_t)val < regions[ri].vc) {
                                                score += 1;
                                                if (have_prev_val && (uint32_t)prev_val < regions[ri].vc) {
                                                    int d = (int)val - prev_val;
                                                    if (d < 0) d = -d;
                                                    if (d < 256) score += 4;
                                                    else if (d < 1024) score += 2;
                                                }
                                            } else {
                                                score -= 20;
                                            }
                                            prev_val = (int)val;
                                            have_prev_val = 1;
                                        }
                                    } else if (regions[ri].kind == 3) {
                                        /* uv: 4-byte aligned float */
                                        size_t off = rstart;
                                        while (((off - ro) & 3u) != 0 && off < rend) off++;
                                        for (; off + 4 <= rend; off += 4) {
                                            uint8_t fb[4];
                                            float fv;
                                            fb[0] = (uint8_t)(data[off] ^ (uint8_t)ck);
                                            fb[1] = (uint8_t)(data[off + 1] ^ (uint8_t)ck);
                                            fb[2] = (uint8_t)(data[off + 2] ^ (uint8_t)ck);
                                            fb[3] = (uint8_t)(data[off + 3] ^ (uint8_t)ck);
                                            fv = rdf(fb);
                                            if (isfinite(fv) && fabsf(fv) < 100.0f) score += 1;
                                        }
                                    }
                                }
                                if (score > best_score) {
                                    best_score = score;
                                    best_k = ck;
                                }
                            }
                            if (best_score > 0) {
                                k = (uint8_t)best_k;
                            } else {
                                k = dom_k;
                            }
                            if (k != dom_k) struct_diff++;
                        } else {
                            /* Non-index region overlap (vertex/uv): structure score. */
                            int best_score;
                            int best_k;
                            int cand;
                            int cand_count;
                            best_score = -2147483647;
                            best_k = (int)dom_k;
                            if (cnt >= 16) {
                                cand_count = 2;
                            } else {
                                cand_count = 256;
                            }
                            for (cand = 0; cand < cand_count; cand++) {
                                int ck;
                                int score;
                                int ri;
                                if (cand_count == 2) {
                                    ck = (cand == 0) ? (int)((uint8_t)dom) : (int)((uint8_t)(dom ^ 0xFFu));
                                } else {
                                    ck = cand;
                                }
                                score = 0;
                                for (ri = 0; ri < region_n; ri++) {
                                    size_t ro = regions[ri].off;
                                    size_t rl = regions[ri].len;
                                    size_t rstart;
                                    size_t rend;
                                    if (!(p < ro + rl && ro < p + blen)) continue;
                                    rstart = (p > ro) ? p : ro;
                                    rend = (p + blen < ro + rl) ? (p + blen) : (ro + rl);
                                    if (regions[ri].kind == 1) {
                                        /* vertex records: 32-byte records starting at region_start + 32*n */
                                        size_t off;
                                        for (off = ro; off + 32 <= ro + rl; off += 32) {
                                            if (off >= rstart && off + 32 <= rend) {
                                                uint8_t vb[32];
                                                int b;
                                                float x, y, z, nxv, nyv, nzv;
                                                float nn;
                                                int finite6;
                                                for (b = 0; b < 32; b++) vb[b] = (uint8_t)(data[off + b] ^ (uint8_t)ck);
                                                x = rdf(vb + 0); y = rdf(vb + 4); z = rdf(vb + 8);
                                                nxv = rdf(vb + 12); nyv = rdf(vb + 16); nzv = rdf(vb + 20);
                                                finite6 = isfinite(x) && isfinite(y) && isfinite(z) && isfinite(nxv) && isfinite(nyv) && isfinite(nzv);
                                                if (finite6) {
                                                    nn = nxv * nxv + nyv * nyv + nzv * nzv;
                                                    if (fabsf(nn - 1.0f) < 0.03f) score += 6;
                                                    if (fabsf(x) < 4.5f && fabsf(y) < 4.5f && fabsf(z) < 4.5f) score += 2;
                                                }
                                            }
                                        }
                                    } else if (regions[ri].kind == 2) {
                                        /* index: 2-byte aligned uint16 */
                                        size_t off = rstart;
                                        int prev_val;
                                        int have_prev_val;
                                        if (((off - ro) & 1u) != 0) off++;
                                        prev_val = 0;
                                        have_prev_val = 0;
                                        for (; off + 2 <= rend; off += 2) {
                                            uint16_t val = (uint16_t)((uint16_t)(data[off] ^ (uint8_t)ck) | ((uint16_t)(data[off + 1] ^ (uint8_t)ck) << 8));
                                            if ((uint32_t)val < regions[ri].vc) {
                                                score += 1;
                                                if (have_prev_val && (uint32_t)prev_val < regions[ri].vc) {
                                                    int d = (int)val - prev_val;
                                                    if (d < 0) d = -d;
                                                    if (d < 256) score += 4;
                                                    else if (d < 1024) score += 2;
                                                }
                                            } else {
                                                score -= 20;
                                            }
                                            prev_val = (int)val;
                                            have_prev_val = 1;
                                        }
                                    } else if (regions[ri].kind == 3) {
                                        /* uv: 4-byte aligned float */
                                        size_t off = rstart;
                                        while (((off - ro) & 3u) != 0 && off < rend) off++;
                                        for (; off + 4 <= rend; off += 4) {
                                            uint8_t fb[4];
                                            float fv;
                                            fb[0] = (uint8_t)(data[off] ^ (uint8_t)ck);
                                            fb[1] = (uint8_t)(data[off + 1] ^ (uint8_t)ck);
                                            fb[2] = (uint8_t)(data[off + 2] ^ (uint8_t)ck);
                                            fb[3] = (uint8_t)(data[off + 3] ^ (uint8_t)ck);
                                            fv = rdf(fb);
                                            if (isfinite(fv) && fabsf(fv) < 100.0f) score += 1;
                                        }
                                    }
                                }
                                if (score > best_score) {
                                    best_score = score;
                                    best_k = ck;
                                }
                            }
                            if (best_score > 0) {
                                k = (uint8_t)best_k;
                            } else {
                                k = dom_k;
                            }
                            if (k != dom_k) struct_diff++;
                        }
                    }

                    prev_k = k;
                    have_prev = 1;
                    {
                        size_t t;
                        for (t = 0; t < blen; t++) {
                            data[p + t] ^= k;
                        }
                    }
                }
            }
            /* Fallback cases (unknown/invalid header) were already fully decrypted by Pass A. */

            {
                char _ams1log[220];
                uint32_t pc = rd32(data + 0x184);
                uint32_t to = rd32(data + 0x188);
                uint32_t mat_offv = rd32(data);
                uint32_t mat_count = 0;
                if ((size_t)mat_offv + 4 + 4 <= size) mat_count = rd32(data + (size_t)mat_offv + 4);
                snprintf(_ams1log, sizeof(_ams1log),
                         "ams1-gmt: size=%zu tail=%u start=0x%zx blocks=%d weak=%d struct=%d diff=%d mats=%u pc=%u to=%u",
                         size, (unsigned)tail, start, blocks, weak_blocks, struct_blocks, struct_diff, (unsigned)mat_count, (unsigned)pc, (unsigned)to);
                glview_log(_ams1log);
            }
            if (rd32(data + 0x184) < 1 || rd32(data + 0x184) > 4096 || rd32(data + 0x188) >= size) {
                return 0;
            }
            return version_ok(data + 0x1E4) ? 1 : 0;
        }
    }
    /* Fall back to original rFactor 1 path: decryption failed. */
    return 0;
}

/* Plain GMT bytes of an encrypted file (caller frees), or 0 when it is not one. */
static uint8_t *decrypt_copy(const uint8_t *data, size_t size) {
    uint8_t *plain;
    if (size < CRYPT_PREFIX + VERSION_AT + 16) {
        return 0;
    }
    plain = malloc(size - CRYPT_PREFIX);
    if (!plain) {
        return 0;
    }
    memcpy(plain, data + CRYPT_PREFIX, size - CRYPT_PREFIX);
    crypt_apply(plain + (CRYPT_START - CRYPT_PREFIX), size - CRYPT_START, crypt_key(data + 8));
    if (!version_ok(plain + VERSION_AT)) {
        free(plain);
        return 0;
    }
    return plain;
}


static void read_cstr(const uint8_t *data, size_t size, size_t off, size_t cap_in_file, char *out, size_t cap) {
    size_t n = 0;
    out[0] = 0;
    while (off + n < size && n < cap_in_file && n + 1 < cap && data[off + n] >= 32 && data[off + n] < 127) {
        out[n] = (char)data[off + n];
        n++;
    }
    out[n] = 0;
}

/* A material's or a stage's texture name as the game keeps it: the file's 64 bytes up to the first NUL, whatever the
   bytes (sub_5D92A0 reads both blocks as they are; the material registry compares names with strcmp, sub_5D88D0; a
   texture's name is put in capitals by the C locale's _strupr, ASCII letters only, sub_5D0D80, sub_5D8930). 3ds Max's
   French names "MAT\xE9RIAU #N" of the rF3's cockpit are three materials, not three "MAT"; F1 2000's safety car's
   stage "L\xFCFTUNGSGITTER.DDS" is its MAS's member "l\xFCftungsgitter.dds", not "L" (spec_materiaux_textures 1.1). */
static void read_name(const uint8_t *data, size_t size, size_t off, size_t cap_in_file, char *out, size_t cap) {
    size_t n = 0;
    while (off + n < size && n < cap_in_file && n + 1 < cap && data[off + n] != 0) {
        out[n] = (char)data[off + n];
        n++;
    }
    out[n] = 0;
}

/* The C locale's _strupr and _stricmp, written out (whatever the machine's C library): the ASCII letters only, every
   other byte as it is (spec_shared 2.3). */
static void c_upper(char *s) {
    for (; *s; s++) {
        if (*s >= 'a' && *s <= 'z') *s = (char)(*s - 'a' + 'A');
    }
}

static int c_icmp(const char *a, const char *b) {
    for (;; a++, b++) {
        int x = (unsigned char)*a, y = (unsigned char)*b;
        if (x >= 'A' && x <= 'Z') x += 'a' - 'A';
        if (y >= 'A' && y <= 'Z') y += 'a' - 'A';
        if (x != y || x == 0) return x - y;
    }
}

void gmt_mesh_name(GmtMesh *mesh, const char *mesh_file) {
    char stem[512]; /* sub_5D4A10's copy of the name it loaded: 511 bytes at most (sub_5C9190) */
    char *dot;
    if (!mesh) return;
    str_copy(stem, sizeof(stem), mesh_file ? mesh_file : "");
    c_upper(stem);
    dot = strrchr(stem, '.');
    if (dot) *dot = 0;
    if (c_icmp(stem, mesh->name) != 0) str_copy(mesh->name, sizeof(mesh->name), stem);
}

static void read_rgba(const uint8_t *p, float out[4]) {
    int k;
    for (k = 0; k < 4; k++) out[k] = rdf(p + k * 4);
}

/* Material library (spec_modeles_voiture 4.3, 4.4): name, flags, ambient / diffuse / specular / emissive colours,
   blend source and destination, specular power, three shader levels (first stage, stage count, shader name, 8 x 24
   bytes), 32 bytes, then the stages of all levels in one list. A stage: texture name, flags, mip level count, frame
   count, the animation (order and two words when animated, the two words alone with flag 0x40000), then type,
   operation, factor, stage number, a zero word, colour key, alpha reference, mip bias, a float, and 60 unused bytes. */
static int read_materials(const uint8_t *data, size_t size, GmtMesh *mesh) {
    size_t cursor;
    uint32_t count;
    uint32_t index;
    char _log[160];
    if (size < 8) {
        snprintf(_log, sizeof(_log), "gmt: read_materials fail size<8 size=%zu", size);
        glview_log(_log);
        return 0;
    }
    cursor = (size_t)rd32(data) + 4;
    if (cursor + 4 > size) {
        snprintf(_log, sizeof(_log), "gmt: read_materials fail cursor+4>size cursor=%zu size=%zu", cursor, size);
        glview_log(_log);
        return 0;
    }
    count = rd32(data + cursor);
    cursor += 4;
    /* As many as the file has (a material takes 144 bytes at least: a count past that is not a library). */
    if (count > (size - cursor) / 144u) {
        snprintf(_log, sizeof(_log), "gmt: read_materials fail count=%u cursor=%zu size=%zu", (unsigned)count, cursor, size);
        glview_log(_log);
        return 0;
    }
    if (count == 0) return 1;
    mesh->materials = calloc(count, sizeof(GmtMaterial));
    for (index = 0; index < count; index++) {
        GmtMaterial *mat = mesh->materials ? &mesh->materials[index] : 0;
        uint32_t stages;
        uint32_t s;
        int level;
        if (cursor + 64 + 4 + 64 + 12 > size) {
            snprintf(_log, sizeof(_log), "gmt: read_materials fail mat_hdr cursor=%zu size=%zu idx=%u count=%u", cursor, size, (unsigned)index, (unsigned)count);
            glview_log(_log);
            return 0;
        }
        if (mat) {
            read_name(data, size, cursor, 64, mat->name, sizeof(mat->name));
            mat->flags = rd32(data + cursor + 64);
            read_rgba(data + cursor + 68, mat->ambient);
            read_rgba(data + cursor + 84, mat->diffuse);
            read_rgba(data + cursor + 100, mat->specular);
            read_rgba(data + cursor + 116, mat->emissive);
            mat->src_blend = (int)rd32(data + cursor + 132);
            mat->dst_blend = (int)rd32(data + cursor + 136);
            mat->power = rdf(data + cursor + 140);
            mat->texture[0] = 0;
            mat->uv_set = 0;
            mat->frame = -1;
            mat->frames = 1;
            mat->seq_count = 0;
            mat->base = -1;
        }
        cursor += 64 + 4 + 64 + 12;
        for (level = 0; level < 3; level++) {
            if (cursor + 8 + 64 + 8 * 24 > size) {
                snprintf(_log, sizeof(_log), "gmt: read_materials fail level cursor=%zu size=%zu idx=%u level=%d", cursor, size, (unsigned)index, level);
                glview_log(_log);
                return 0;
            }
            if (mat) {
                mat->levels[level].first = (int)rd32(data + cursor);
                mat->levels[level].count = (int)rd32(data + cursor + 4);
                read_cstr(data, size, cursor + 8, 64, mat->levels[level].shader, sizeof(mat->levels[level].shader));
            }
            cursor += 8 + 64 + 8 * 24;
        }
        cursor += 0x20;
        if (cursor + 4 > size) {
            snprintf(_log, sizeof(_log), "gmt: read_materials fail stages_count cursor=%zu size=%zu idx=%u", cursor, size, (unsigned)index);
            glview_log(_log);
            return 0;
        }
        stages = rd32(data + cursor);
        cursor += 4;
        if (stages > 64) {
            snprintf(_log, sizeof(_log), "gmt: read_materials fail stages>64 stages=%u cursor=%zu idx=%u", (unsigned)stages, cursor, (unsigned)index);
            glview_log(_log);
            return 0;
        }
        for (s = 0; s < stages; s++) {
            GmtStage *st = mat && s < GMT_MAX_STAGES ? &mat->stages[s] : 0;
            uint32_t stage_flags;
            uint32_t frames;
            size_t start = cursor;
            if (cursor + STAGE_SIZE_MIN > size) {
                snprintf(_log, sizeof(_log), "gmt: read_materials fail stage_min cursor=%zu size=%zu idx=%u stage=%u", cursor, size, (unsigned)index, (unsigned)s);
                glview_log(_log);
                return 0;
            }
            stage_flags = rd32(data + cursor + 64);
            frames = rd32(data + cursor + 72);
            if (st) {
                memset(st, 0, sizeof(*st));
                read_name(data, size, start, 64, st->texture, sizeof(st->texture));
                st->flags = stage_flags;
                st->mip_levels = (int)rd32(data + cursor + 68);
                st->frames = frames > 64 ? 64 : frames < 1 ? 1 : (int)frames;
                st->rest_frame = -1;
            }
            cursor += 76;
            if (frames > 1) {
                uint32_t n = rd32(data + cursor);
                if (n > 4096) {
                    snprintf(_log, sizeof(_log), "gmt: read_materials fail anim_n=%u cursor=%zu idx=%u stage=%u", (unsigned)n, cursor, (unsigned)index, (unsigned)s);
                    glview_log(_log);
                    return 0;
                }
                if (st && n > 0 && cursor + 4 + (size_t)n * 4 <= size) {
                    uint32_t i;
                    st->rest_frame = (int)rd32(data + cursor + 4);
                    for (i = 0; i < n && i < sizeof(st->seq); i++) {
                        st->seq[i] = (uint8_t)rd32(data + cursor + 4 + i * 4);
                    }
                    st->seq_count = (int)i;
                }
                if (st && cursor + 4 + (size_t)n * 4 + 8 <= size) {
                    st->anim_type = (int)rd32(data + cursor + 4 + (size_t)n * 4);
                    st->anim_rate = rdf(data + cursor + 8 + (size_t)n * 4);
                }
                cursor += 4 + (size_t)n * 4 + 8;
            } else if (stage_flags & GMT_STAGE_ANIM) {
                if (st && cursor + 8 <= size) {
                    st->anim_type = (int)rd32(data + cursor);
                    st->anim_rate = rdf(data + cursor + 4);
                }
                cursor += 8;
            }
            if (st && cursor + 36 <= size) {
                st->type = (int)rd32(data + cursor);
                st->op = (int)rd32(data + cursor + 4);
                st->factor = rdf(data + cursor + 8);
                st->index = (int)rd32(data + cursor + 12);
                st->key = rd32(data + cursor + 20);
                st->alpha_ref = (int)rd32(data + cursor + 24);
                st->mip_bias = rdf(data + cursor + 28);
                st->w140 = rdf(data + cursor + 32);
                if (st->w140 == 0.0f) st->w140 = 1.0f;
            }
            if (mat && s < GMT_MAX_STAGES) {
                mat->stage_count = (int)s + 1;
            }
            cursor += 9 * 4 + 0x3c;
        }
        if (mat) {
            /* The base stage of the level the material is drawn with keeps the summary fields (texture, uv pair, chroma,
               animation): at ShaderLevel 3, PROPRAILING of Brianza draws SAFEFENCE, not level 0's GSTANDFENCEA. */
            int first;
            mat->level = shader_level_pick(mat);
            first = mat->levels[mat->level].count > 0 ? mat->levels[mat->level].first : -1;
            if (first >= 0 && first < mat->stage_count) {
                const GmtStage *st = &mat->stages[first];
                mat->base = first;
                str_copy(mat->texture, sizeof(mat->texture), st->texture);
                mat->uv_set = st->index & 3;
                if (st->frames > 1 && st->seq_count > 0) {
                    mat->frame = st->rest_frame;
                    mat->frames = st->frames;
                    memcpy(mat->seq, st->seq, sizeof(mat->seq));
                    mat->seq_count = st->seq_count;
                }
                /* 0x80 is the stage's colour key (image_stage_key): its keyed texels end with alpha 0, which the
                   alpha test discards. */
                if (st->flags & GMT_STAGE_KEY) mat->chroma = 1;
            }
            mesh->material_count = (int)index + 1;
        }
    }
    return 1;
}

static void read_matrix(const uint8_t *data, size_t size, float m[16]) {
    int i;
    int zero = 1;
    memset(m, 0, sizeof(float) * 16);
    if (size >= 0xf8 + 64) {
        for (i = 0; i < 16; i++) {
            m[i] = rdf(data + 0xf8 + i * 4);
            if (!isfinite(m[i]) || fabsf(m[i]) > 1000.0f) {
                memset(m, 0, sizeof(float) * 16);
                m[0] = m[5] = m[10] = m[15] = 1.0f;
                return;
            }
            if (m[i] != 0.0f) {
                zero = 0;
            }
        }
    }
    if (zero) {
        memset(m, 0, sizeof(float) * 16);
        m[0] = m[5] = m[10] = m[15] = 1.0f;
    }
    /* Some exporters leave the rotation block empty and store only the pivot. */
    if (m[0] == 0.0f && m[1] == 0.0f && m[2] == 0.0f && m[4] == 0.0f && m[5] == 0.0f && m[6] == 0.0f &&
        m[8] == 0.0f && m[9] == 0.0f && m[10] == 0.0f) {
        m[0] = m[5] = m[10] = 1.0f;
    }
}

/* The arrays of a mesh (port, load peak of the newlib heap): from the caller's allocator when one is set (spin.c gives
   the block the track keeps for big files while an opponent model loads: its arrays are freed as soon as they are in
   the GPU's buffers), else from the heap. A block the allocator refuses comes from the heap; the release function
   set with it takes both kinds. */
static void *(*g_gmt_alloc)(size_t);
static void (*g_gmt_release)(void *);

void gmt_set_allocator(void *(*alloc)(size_t), void (*release)(void *)) {
    g_gmt_alloc = alloc;
    if (release) g_gmt_release = release;
}

/* 0 when the heap has no room (port, newlib heap): the primitive is then left out, not drawn, and the log says so
   (mem_fail), instead of the program stopping. */
static void *mesh_alloc(size_t bytes) {
    void *p = g_gmt_alloc && g_gmt_release ? g_gmt_alloc(bytes) : 0;
    return p ? p : mem_try(bytes, "the arrays of a mesh (a primitive is left out)");
}

/* Vertices and indices: the triangles. For game geometry (gmt_need_geometry) they are asked before anything drawn
   (mem_must). */
static int g_gmt_need;
static int g_gmt_diag_v2 = 0;

void gmt_need_geometry(int on) {
    g_gmt_need = on;
}

static void *geo_alloc(size_t bytes) {
    void *p;
    if (!g_gmt_need) return mesh_alloc(bytes);
    p = g_gmt_alloc && g_gmt_release ? g_gmt_alloc(bytes) : 0;
    return p ? p : mem_must(bytes, "the triangles of a game mesh (collision)");
}

/* The triangles strip_to_list and copy_list give for a primitive, counted in the file's bytes without taking a
   block: what the file holds, whatever the heap then has room for. */
static int strip_tris(const uint8_t *src, uint32_t count, uint32_t vc) {
    uint32_t i;
    int n = 0;
    for (i = 0; i + 2 < count; i++) {
        uint16_t a = (uint16_t)(src[i * 2] | (src[i * 2 + 1] << 8));
        uint16_t b = (uint16_t)(src[i * 2 + 2] | (src[i * 2 + 3] << 8));
        uint16_t c = (uint16_t)(src[i * 2 + 4] | (src[i * 2 + 5] << 8));
        if (a == b || b == c || a == c || a >= vc || b >= vc || c >= vc) continue;
        n++;
    }
    return n;
}

static int list_tris(const uint8_t *src, uint32_t count, uint32_t vc) {
    uint32_t i;
    for (i = 0; i < count; i++) {
        if ((uint16_t)(src[i * 2] | (src[i * 2 + 1] << 8)) >= vc) return 0;
    }
    return (int)(count / 3);
}

static void mesh_release(void *p) {
    if (g_gmt_release) g_gmt_release(p);
    else free(p);
}

static uint16_t *strip_to_list(const uint8_t *src, uint32_t count, uint32_t vc, int *out_count) {
    uint16_t *list;
    uint32_t i;
    int n = 0;
    if (count < 3) {
        *out_count = 0;
        return 0;
    }
    list = geo_alloc((size_t)(count - 2) * 3 * sizeof(uint16_t));
    if (!list) {
        *out_count = 0;
        return 0;
    }
    for (i = 0; i + 2 < count; i++) {
        uint16_t a = (uint16_t)(src[i * 2] | (src[i * 2 + 1] << 8));
        uint16_t b = (uint16_t)(src[i * 2 + 2] | (src[i * 2 + 3] << 8));
        uint16_t c = (uint16_t)(src[i * 2 + 4] | (src[i * 2 + 5] << 8));
        if (a == b || b == c || a == c || a >= vc || b >= vc || c >= vc) {
            continue;
        }
        if (i & 1) {
            list[n++] = b;
            list[n++] = a;
        } else {
            list[n++] = a;
            list[n++] = b;
        }
        list[n++] = c;
    }
    *out_count = n;
    return list;
}

static uint16_t *copy_list(const uint8_t *src, uint32_t count, uint32_t vc, int *out_count) {
    uint16_t *list = geo_alloc((size_t)count * sizeof(uint16_t));
    uint32_t i;
    if (!list) {
        *out_count = 0;
        return 0;
    }
    for (i = 0; i < count; i++) {
        list[i] = (uint16_t)(src[i * 2] | (src[i * 2 + 1] << 8));
        if (list[i] >= vc) {
            mesh_release(list);
            *out_count = 0;
            return 0;
        }
    }
    *out_count = (int)(count - count % 3);
    return list;
}

/* The rest of each vertex for the shaders (gmt_parse_full): the four uv sets, the diffuse and specular colours of
   the position record, and the bump vectors (+0x14, tag 0x4), turned like the normal. */
static int read_extra(const uint8_t *data, size_t size, const uint8_t *rec, uint32_t tag, size_t pos, size_t uv,
                      const float m[16], GmtPrim *prim) {
    size_t bump = (tag & 0x4u) && rd32(rec + 20) ? (size_t)rd32(rec + 20) + 4 : 0;
    size_t vc = (size_t)prim->vcount, i;
    int k;
    if (bump && bump + vc * 24 > size) {
        bump = 0;
    }
    prim->colors = mesh_alloc(vc * 2 * sizeof(uint32_t));
    if (!prim->colors) return 0;
    for (i = 0; i < vc; i++) {
        prim->colors[i * 2] = rd32(data + pos + i * 32 + 24);
        prim->colors[i * 2 + 1] = rd32(data + pos + i * 32 + 28);
    }
    if (uv) {
        prim->uv4 = mesh_alloc(vc * 8 * sizeof(float));
        if (!prim->uv4) return 0;
        for (i = 0; i < vc * 8; i++) {
            prim->uv4[i] = rdf(data + uv + i * 4);
        }
    }
    if (bump) {
        prim->bump = mesh_alloc(vc * 6 * sizeof(float));
        if (!prim->bump) return 0;
        for (i = 0; i < vc * 2; i++) {
            const uint8_t *src = data + bump + i * 12;
            float x = rdf(src), y = rdf(src + 4), z = rdf(src + 8);
            for (k = 0; k < 3; k++) {
                prim->bump[i * 3 + (size_t)k] = x * m[k] + y * m[4 + k] + z * m[8 + k];
            }
        }
    }
    return 1;
}

/* A primitive the heap had no room for: what it took goes back, and its place in the mesh is free again. */
static void prim_drop(GmtPrim *prim) {
    mesh_release(prim->verts);
    mesh_release(prim->indices);
    mesh_release(prim->uv4);
    mesh_release(prim->colors);
    mesh_release(prim->bump);
    memset(prim, 0, sizeof(*prim));
}

/* The mesh's own triangle list, for game geometry (GmtMesh.tris). at[k]: the place in prims[] of the file's
   primitive k (-1 left out). Kept only when every triangle names a primitive that was kept and vertices it has. */
static void read_tris(const uint8_t *data, size_t size, GmtMesh *mesh, const int *at, uint32_t prim_count) {
    uint32_t n = rd32(data + 0x17c), i;
    size_t table = (size_t)rd32(data + 0x180) + 4;
    GmtTri *t;
    if (n == 0 || n > 0x400000u || table > size || (size - table) / 32 < n) return;
    t = geo_alloc((size_t)n * sizeof(GmtTri));
    if (!t) return;
    for (i = 0; i < n; i++) {
        const uint8_t *r = data + table + (size_t)i * 32;
        uint32_t k = rd32(r + 8);
        int v;
        if (k >= prim_count || at[k] < 0) break;
        t[i].prim = at[k];
        for (v = 0; v < 3; v++) {
            t[i].v[v] = (uint16_t)(r[v * 2] | (r[v * 2 + 1] << 8));
            if ((int)t[i].v[v] >= mesh->prims[at[k]].vcount) break;
        }
        if (v < 3) break;
    }
    if (i < n) {
        mesh_release(t);
        return;
    }
    mesh->tris = t;
    mesh->tri_count = (int)n;
}

/* A primitive record as the parse reads it, and whether it is one the mesh takes: what the file holds is checked
   before any block is asked (want: its triangles, the ones the lists below are made of). */
typedef struct PrimInfo {
    uint32_t tag, vc, ic;
    size_t pos, uv, io;
    int want;
} PrimInfo;

static int prim_check(const uint8_t *data, size_t size, const uint8_t *rec, PrimInfo *pi) {
    pi->tag = rd32(rec);
    pi->pos = (size_t)rd32(rec + 4) + 4;
    pi->uv = rd32(rec + 12) ? (size_t)rd32(rec + 12) + 4 : 0;
    pi->vc = rd32(rec + 24);
    pi->ic = rd32(rec + 32);
    pi->io = (size_t)rd32(rec + 36) + 4;
    if ((pi->tag & 0x4001u) != 0x4001u || pi->vc == 0 || pi->vc > 65535 || pi->ic < 3) return 0;
    if (pi->pos + (size_t)pi->vc * 32 > size || pi->io + (size_t)pi->ic * 2 > size) return 0;
    if (pi->uv && pi->uv + (size_t)pi->vc * 32 > size) pi->uv = 0;
    pi->want = (pi->tag & 0x20000000u) ? list_tris(data + pi->io, pi->ic, pi->vc) : strip_tris(data + pi->io, pi->ic, pi->vc);
    return pi->want >= 1;
}

static void tri_long(const uint16_t *idx, uint32_t count, int mode, uint32_t vc, const float *verts, int *longn, int *total)
{
    uint32_t i;
    *longn = 0;
    *total = 0;
    if (!idx || !verts) return;
    if (mode == 0) {
        for (i = 0; i + 2 < count; i += 3) {
            uint32_t a = idx[i];
            uint32_t b = idx[i + 1];
            uint32_t c = idx[i + 2];
            const float *pa;
            const float *pb;
            const float *pc;
            float dx, dy, dz, e0, e1, e2, longest;
            if (a >= vc || b >= vc || c >= vc) continue;
            if (a == b || b == c || a == c) continue;
            pa = verts + (size_t)a * 8;
            pb = verts + (size_t)b * 8;
            pc = verts + (size_t)c * 8;
            dx = pa[0]-pb[0]; dy = pa[1]-pb[1]; dz = pa[2]-pb[2]; e0 = dx*dx+dy*dy+dz*dz;
            dx = pb[0]-pc[0]; dy = pb[1]-pc[1]; dz = pb[2]-pc[2]; e1 = dx*dx+dy*dy+dz*dz;
            dx = pc[0]-pa[0]; dy = pc[1]-pa[1]; dz = pc[2]-pa[2]; e2 = dx*dx+dy*dy+dz*dz;
            longest = e0; if (e1 > longest) longest = e1; if (e2 > longest) longest = e2;
            (*total)++;
            if (longest > 1.0f) (*longn)++;
        }
    } else {
        for (i = 0; i + 2 < count; i++) {
            uint32_t a = idx[i];
            uint32_t b = idx[i + 1];
            uint32_t c = idx[i + 2];
            const float *pa;
            const float *pb;
            const float *pc;
            float dx, dy, dz, e0, e1, e2, longest;
            uint32_t tmp;
            if (i & 1u) { tmp = a; a = b; b = tmp; }
            if (a >= vc || b >= vc || c >= vc) continue;
            if (a == b || b == c || a == c) continue;
            pa = verts + (size_t)a * 8;
            pb = verts + (size_t)b * 8;
            pc = verts + (size_t)c * 8;
            dx = pa[0]-pb[0]; dy = pa[1]-pb[1]; dz = pa[2]-pb[2]; e0 = dx*dx+dy*dy+dz*dz;
            dx = pb[0]-pc[0]; dy = pb[1]-pc[1]; dz = pb[2]-pc[2]; e1 = dx*dx+dy*dy+dz*dz;
            dx = pc[0]-pa[0]; dy = pc[1]-pa[1]; dz = pc[2]-pa[2]; e2 = dx*dx+dy*dy+dz*dz;
            longest = e0; if (e1 > longest) longest = e1; if (e2 > longest) longest = e2;
            (*total)++;
            if (longest > 1.0f) (*longn)++;
        }
    }
}

/* The primitive's arrays, asked and filled (m: the object matrix): 1 kept, 0 left out for want of room (counted). */
static int prim_read(const uint8_t *data, size_t size, const uint8_t *rec, const PrimInfo *pi, const float m[16], GmtMesh *mesh,
                     GmtPrim *prim, int full) {
    uint32_t i, vc = pi->vc;
    size_t pos = pi->pos, uv = pi->uv;
    int uv_set = 0;
    char _log[160];
    unsigned char *bad = 0;
    int bad_count = 0;
    uint16_t *raw_idx = 0;
    int cur_mode = 0;
    int alt_mode = 0;
    int long_cur = 0;
    int total_cur = 0;
    int long_alt = 0;
    int total_alt = 0;
    int switched = 0;
    memset(prim, 0, sizeof(*prim));
    prim->material = (int)rd32(rec + 56);
    prim->tag = pi->tag;
    if (mesh->material_count > 0) {
        if (prim->material < 0 || prim->material >= mesh->material_count) {
            prim->material = 0;
        }
    } else {
        prim->material = 0;
    }
    if (prim->material >= 0 && prim->material < mesh->material_count) {
        uv_set = mesh->materials[prim->material].uv_set;
    }
    if (pi->tag & 0x20000000u) {
        prim->indices = copy_list(data + pi->io, pi->ic, vc, &prim->icount);
    } else {
        prim->indices = strip_to_list(data + pi->io, pi->ic, vc, &prim->icount);
    }
    if (!prim->indices || prim->icount < 3) {
        /* No room (the file's triangles were counted). */
        snprintf(_log, sizeof(_log), "gmt: prim_read fail indices vc=%u ic=%u want=%d got=%d", (unsigned)vc, (unsigned)pi->ic, pi->want, prim->icount);
        glview_log(_log);
        mesh_release(prim->indices);
        prim->indices = 0;
        mesh->lost++;
        return 0;
    }
    prim->vcount = (int)vc;
    prim->verts = geo_alloc((size_t)vc * 8 * sizeof(float));
    bad = (unsigned char *)calloc(vc ? vc : 1, 1);
    if (!prim->verts || !bad) {
        snprintf(_log, sizeof(_log), "gmt: prim_read fail verts_alloc vc=%u", (unsigned)vc);
        glview_log(_log);
        free(bad);
        prim_drop(prim);
        mesh->lost++;
        return 0;
    }
    for (i = 0; i < vc; i++) {
        const uint8_t *src = data + pos + (size_t)i * 32;
        float *dst = prim->verts + (size_t)i * 8;
        float x = rdf(src), y = rdf(src + 4), z = rdf(src + 8);
        float nx = rdf(src + 12), ny = rdf(src + 16), nz = rdf(src + 20);
        float len;
        dst[0] = x * m[0] + y * m[4] + z * m[8] + m[12];
        dst[1] = x * m[1] + y * m[5] + z * m[9] + m[13];
        dst[2] = x * m[2] + y * m[6] + z * m[10] + m[14];
        dst[3] = nx * m[0] + ny * m[4] + nz * m[8];
        dst[4] = nx * m[1] + ny * m[5] + nz * m[9];
        dst[5] = nx * m[2] + ny * m[6] + nz * m[10];
        len = dst[3] * dst[3] + dst[4] * dst[4] + dst[5] * dst[5];
        if (!(len > 0.0000001f)) {
            dst[3] = 0;
            dst[4] = 1;
            dst[5] = 0;
        }
        if (uv) {
            dst[6] = rdf(data + uv + (size_t)i * 32 + (size_t)uv_set * 8);
            dst[7] = rdf(data + uv + (size_t)i * 32 + (size_t)uv_set * 8 + 4);
        } else {
            dst[6] = dst[7] = 0;
        }
        if (!isfinite(dst[0]) || !isfinite(dst[1]) || !isfinite(dst[2]) ||
            fabsf(dst[0]) > 4.5f || fabsf(dst[1]) > 4.5f || fabsf(dst[2]) > 4.5f) {
            dst[0] = 0.0f; dst[1] = 0.0f; dst[2] = 0.0f;
            bad[i] = 1;
            bad_count++;
        }
    }

    /* C/D: diagnose list-vs-strip on raw indices and auto-switch when clearly wrong. */
    raw_idx = (uint16_t *)malloc((size_t)pi->ic * sizeof(uint16_t));
    if (raw_idx) {
        uint32_t ii;
        for (ii = 0; ii < pi->ic; ii++) {
            const uint8_t *ip = data + pi->io + (size_t)ii * 2;
            raw_idx[ii] = (uint16_t)((uint16_t)ip[0] | ((uint16_t)ip[1] << 8));
        }
        cur_mode = (pi->tag & 0x20000000u) ? 0 : 1;
        alt_mode = 1 - cur_mode;
        tri_long(raw_idx, pi->ic, cur_mode, vc, prim->verts, &long_cur, &total_cur);
        tri_long(raw_idx, pi->ic, alt_mode, vc, prim->verts, &long_alt, &total_alt);
        switched = 0;
        if (total_cur >= 30 && total_alt >= 30 && long_cur * 20 > total_cur && long_alt * 2 < long_cur) {
            uint16_t *new_idx = 0;
            int new_ic = 0;
            if (alt_mode == 0) {
                new_idx = copy_list(data + pi->io, pi->ic, vc, &new_ic);
            } else {
                new_idx = strip_to_list(data + pi->io, pi->ic, vc, &new_ic);
            }
            if (new_idx && new_ic >= 3) {
                mesh_release(prim->indices);
                prim->indices = new_idx;
                prim->icount = new_ic;
                switched = 1;
            } else {
                if (new_idx) mesh_release(new_idx);
            }
        }
        free(raw_idx);
    } else {
        cur_mode = (pi->tag & 0x20000000u) ? 0 : 1;
        alt_mode = 1 - cur_mode;
        long_cur = 0; total_cur = 0; long_alt = 0; total_alt = 0; switched = 0;
    }
    {
        char _dlog[200];
        snprintf(_dlog, sizeof(_dlog),
                 "gmt: prim diag tag=0x%x vc=%u ic=%u cur=%d long_cur=%d/%d alt=%d long_alt=%d/%d switched=%d",
                 (unsigned)pi->tag, (unsigned)vc, (unsigned)pi->ic,
                 cur_mode, long_cur, total_cur, alt_mode, long_alt, total_alt, switched);
        glview_log(_dlog);
    }


    mesh->total_verts += (int)vc;
    mesh->bad_verts += bad_count;
    if (bad_count > 0 && prim->indices) {
        int out = 0;
        int j;
        for (j = 0; j + 2 < prim->icount; j += 3) {
            uint16_t a = prim->indices[j];
            uint16_t b = prim->indices[j + 1];
            uint16_t c = prim->indices[j + 2];
            if (a >= vc || b >= vc || c >= vc) continue;
            if (bad[a] || bad[b] || bad[c]) continue;
            prim->indices[out++] = a;
            prim->indices[out++] = b;
            prim->indices[out++] = c;
        }
        prim->icount = out;
    }
    free(bad);
    if (prim->icount < 3) {
        snprintf(_log, sizeof(_log), "gmt: prim_read fail all_indices_bad vc=%u bad=%d", (unsigned)vc, bad_count);
        glview_log(_log);
        prim_drop(prim);
        mesh->lost++;
        return 0;
    }
    if (full && !read_extra(data, size, rec, pi->tag, pos, uv, m, prim)) {
        if (!g_gmt_need) {
            snprintf(_log, sizeof(_log), "gmt: prim_read fail read_extra vc=%u ic=%u tag=0x%x", (unsigned)vc, (unsigned)pi->ic, (unsigned)pi->tag);
            glview_log(_log);
            prim_drop(prim);
            mesh->lost++;
            return 0;
        }
        /* Game geometry: the triangles stay, without what only the drawing reads. */
        mesh_release(prim->uv4);
        mesh_release(prim->colors);
        mesh_release(prim->bump);
        prim->uv4 = 0;
        prim->colors = 0;
        prim->bump = 0;
        prim->nodraw = 1;
        mesh->nodraw++;
    }
    return 1;
}

/* The bytes of the file a primitive reads (prim_read, read_extra), from its first to past its last. */
static void prim_span(const uint8_t *rec, const PrimInfo *pi, size_t size, int full, size_t *lo, size_t *hi) {
    size_t a = pi->pos, b = pi->pos + (size_t)pi->vc * 32;
    size_t bump = full && (pi->tag & 0x4u) && rd32(rec + 20) ? (size_t)rd32(rec + 20) + 4 : 0;
    if (pi->uv) {
        if (pi->uv < a) a = pi->uv;
        if (pi->uv + (size_t)pi->vc * 32 > b) b = pi->uv + (size_t)pi->vc * 32;
    }
    if (pi->io < a) a = pi->io;
    if (pi->io + (size_t)pi->ic * 2 > b) b = pi->io + (size_t)pi->ic * 2;
    if (bump && bump + (size_t)pi->vc * 24 <= size) {
        if (bump < a) a = bump;
        if (bump + (size_t)pi->vc * 24 > b) b = bump + (size_t)pi->vc * 24;
    }
    *lo = a;
    *hi = b;
}

/* ~Mesh File Shrink (port.h; PORTING "Second loading of a track in Vita3K: render targets; large-block space"): the
   primitives of a big file the caller owns as a heap block are read from the last to the first, and the block is cut
   (realloc) after each one to the bytes the primitives before it still read: the file and its meshes' arrays no longer
   stand whole side by side (RallyWorld's safety car, SAMUR.GMT: 25.6 MiB of file and 22.5 MiB of arrays at the start of
   a race). The mesh is the same one, its primitives in the file's order (prims and at[] as the usual way fills them).
   Returns -1 when this way is not taken. */
typedef struct ShrinkCtx {
    uint8_t **base; /* the caller's block, moved by realloc if it must */
    size_t prefix;  /* the plain file's offset in the block (an encrypted file's prefix) */
    size_t from;    /* bytes: the files this size and more */
} ShrinkCtx;

static int parse_reversed(const uint8_t *data, size_t size, GmtMesh *mesh, int full, const float m[16], uint32_t prim_count, size_t table,
                          int *at, const ShrinkCtx *sc) {
    struct Item {
        uint8_t rec[REC_SIZE];
        PrimInfo pi;
        uint32_t k;
        size_t lo, hi;
        int kept;
        GmtPrim prim;
    } *it;
    size_t keep_min = table + (size_t)prim_count * REC_SIZE, kept_len = size;
    int n = 0, j, slot;
    uint32_t k;
    if (!sc || !sc->base || !*sc->base || size < sc->from || prim_count == 0) return -1;
    /* First, what the file holds: the primitives the mesh takes, in its order (no block asked). */
    for (k = 0; k < prim_count; k++) {
        PrimInfo pi;
        if (prim_check(data, size, data + table + (size_t)k * REC_SIZE, &pi)) n++;
    }
    if (n == 0) return -1;
    it = malloc(sizeof(*it) * (size_t)n);
    if (!it) return -1;
    for (k = 0, j = 0; k < prim_count; k++) {
        const uint8_t *rec = data + table + (size_t)k * REC_SIZE;
        at[k] = -1;
        if (!prim_check(data, size, rec, &it[j].pi)) continue;
        memcpy(it[j].rec, rec, REC_SIZE);
        it[j].k = k;
        it[j].kept = 0;
        prim_span(rec, &it[j].pi, size, full, &it[j].lo, &it[j].hi);
        mesh->file_tris += it[j].pi.want;
        j++;
    }
    /* What every primitive's reading leaves: the header and the table, and the mesh's own triangle list (game geometry). */
    if (g_gmt_need) {
        uint32_t tn = rd32(data + 0x17c);
        size_t tt = (size_t)rd32(data + 0x180) + 4;
        if (tn && tn <= 0x400000u && tt <= size && (size - tt) / 32 >= tn && tt + (size_t)tn * 32 > keep_min) keep_min = tt + (size_t)tn * 32;
    }
    if (keep_min < 0x2e4) keep_min = 0x2e4;
    /* From the last primitive to the first; after each, the block is cut to what the ones before it still read. */
    for (j = n - 1; j >= 0; j--) {
        size_t need = keep_min;
        int i;
        it[j].kept = prim_read(data, size, it[j].rec, &it[j].pi, m, mesh, &it[j].prim, full);
        for (i = 0; i < j; i++) {
            if (it[i].hi > need) need = it[i].hi;
        }
        if (need + (1u << 20) <= kept_len) {
            uint8_t *cut = realloc(*sc->base, sc->prefix + need);
            if (cut) {
                *sc->base = cut;
                data = cut + sc->prefix;
                kept_len = need;
            }
        }
    }
    /* The mesh in the file's order: the primitives kept, packed as the usual way packs them. */
    for (j = 0, slot = 0; j < n; j++) {
        if (!it[j].kept) continue;
        mesh->prims[slot] = it[j].prim;
        at[it[j].k] = slot;
        slot++;
    }
    mesh->prim_count = slot;
    free(it);
    if (g_gmt_need && mesh->prim_count > 0) read_tris(data, size, mesh, at, prim_count);
    return mesh->prim_count > 0;
}

static int parse_plain_owned(const uint8_t *data, size_t size, GmtMesh *mesh, int full, const ShrinkCtx *sc) {
    uint32_t prim_count;
    size_t table;
    uint32_t k;
    float m[16];
    int *at;
    int ok;
    char _log[200];
    if (size < 0x2e4) {
        snprintf(_log, sizeof(_log), "gmt: parse_plain_owned fail size<0x2e4 size=%zu", size);
        glview_log(_log);
        return 0;
    }
    read_materials(data, size, mesh);
    read_matrix(data, size, m);
    mesh->origin[0] = m[12];
    mesh->origin[1] = m[13];
    mesh->origin[2] = m[14];
    for (k = 0; k < 3; k++) {
        mesh->basis[k] = m[k];
        mesh->basis[3 + k] = m[4 + k];
        mesh->basis[6 + k] = m[8 + k];
    }
    /* Header: mesh flags at 4, its own LODIn / LODOut at 0xE4 / 0xE8 (0 and 10 000 m in the installed cars),
       its name at 0x194 (spec_modeles_voiture 4.1). */
    mesh->flags = rd32(data + 4);
    {
        /* The mesh's sphere as the game keeps it (spec_eclairage 2.1: radius at 8, centre at 0xCC), the centre put where
           the vertices are (the object matrix, as below). */
        float cx = rdf(data + 0xcc), cy = rdf(data + 0xd0), cz = rdf(data + 0xd4);
        mesh->sphere[0] = cx * m[0] + cy * m[4] + cz * m[8] + m[12];
        mesh->sphere[1] = cx * m[1] + cy * m[5] + cz * m[9] + m[13];
        mesh->sphere[2] = cx * m[2] + cy * m[6] + cz * m[10] + m[14];
        mesh->sphere[3] = rdf(data + 8);
    }
    mesh->lod_in = rdf(data + 0xe4);
    mesh->lod_out = rdf(data + 0xe8);
    /* The mesh's name (spec_modeles_voiture 4.1): the field's 64 bytes up to the first NUL, whatever the bytes (the
       loader reads the file whole, sub_5D4A10), put in capitals by the C locale's _strupr when the mesh is set up
       (sub_5DB570). The MeshFile line that loads it renames it after its file (gmt_mesh_name). */
    read_name(data, size, 0x194, 64, mesh->name, sizeof(mesh->name));
    c_upper(mesh->name);
    prim_count = rd32(data + 0x174);
    table = (size_t)rd32(data + 0x178) + 4;
    /* The file's primitives, as many as it has (the records that fit in the file). */
    if (table >= size) {
        snprintf(_log, sizeof(_log), "gmt: parse_plain_owned fail table>=size table=%zu size=%zu prim_count=%u", table, size, (unsigned)prim_count);
        glview_log(_log);
        return 0;
    }
    if (prim_count > (size - table) / REC_SIZE) prim_count = (uint32_t)((size - table) / REC_SIZE);
    if (prim_count == 0) {
        snprintf(_log, sizeof(_log), "gmt: parse_plain_owned fail prim_count==0 table=%zu size=%zu", table, size);
        glview_log(_log);
        return 0;
    }
    mesh->prims = calloc(prim_count, sizeof(GmtPrim));
    at = malloc((size_t)prim_count * sizeof(int));
    if (!mesh->prims || !at) {
        snprintf(_log, sizeof(_log), "gmt: parse_plain_owned fail alloc prim_count=%u", (unsigned)prim_count);
        glview_log(_log);
        free(at);
        return 0;
    }
    {
        int r = parse_reversed(data, size, mesh, full, m, prim_count, table, at, sc);
        if (r >= 0) {
            if (r == 0) {
                snprintf(_log, sizeof(_log), "gmt: parse_plain_owned fail parse_reversed==0 prim_count=%u table=%zu size=%zu", (unsigned)prim_count, table, size);
                glview_log(_log);
            }
            free(at);
            return r;
        }
    }
    for (k = 0; k < prim_count; k++) {
        const uint8_t *rec = data + table + (size_t)k * REC_SIZE;
        PrimInfo pi;
        at[k] = -1;
        if (table + (size_t)(k + 1) * REC_SIZE > size) {
            break;
        }
        if (!prim_check(data, size, rec, &pi)) {
            continue;
        }
        mesh->file_tris += pi.want;
        if (!prim_read(data, size, rec, &pi, m, mesh, &mesh->prims[mesh->prim_count], full)) {
            continue;
        }
        at[k] = mesh->prim_count;
        mesh->prim_count++;
    }
    if (g_gmt_need && mesh->prim_count > 0) read_tris(data, size, mesh, at, prim_count);
    free(at);
    ok = mesh->prim_count > 0;
    {
        char _vlog[96];
        snprintf(_vlog, sizeof(_vlog), "gmt: verts total=%d bad=%d prims=%d", mesh->total_verts, mesh->bad_verts, mesh->prim_count);
        glview_log(_vlog);
    }
    if (!ok) {
        snprintf(_log, sizeof(_log), "gmt: parse_plain_owned fail prim_count==0 after read table=%zu size=%zu prims=%u", table, size, (unsigned)prim_count);
        glview_log(_log);
    }
    return ok;
}

static int parse_plain(const uint8_t *data, size_t size, GmtMesh *mesh, int full) {
    return parse_plain_owned(data, size, mesh, full, 0);
}

/* A mesh that did not parse: its tables go back (its counts stay, for the collision check). */
static int parsed(GmtMesh *mesh, int ok) {
    if (!ok) {
        int i;
        for (i = 0; i < mesh->prim_count; i++) prim_drop(&mesh->prims[i]);
        mesh->prim_count = 0;
        mesh_release(mesh->tris);
        mesh->tris = 0;
        mesh->tri_count = 0;
        free(mesh->prims);
        free(mesh->materials);
        mesh->prims = 0;
        mesh->materials = 0;
        mesh->material_count = 0;
    }
    return ok;
}

static int parse_any(const uint8_t *data, size_t size, GmtMesh *mesh, int full) {
    uint8_t *plain = 0;
    int ok;
    memset(mesh, 0, sizeof(*mesh));
    if (!data) {
        return 0;
    }
    if (size >= VERSION_AT + 16 && !version_ok(data + VERSION_AT) && (plain = decrypt_copy(data, size)) != 0) {
        data = plain;
        size -= CRYPT_PREFIX;
    }
    ok = parse_plain(data, size, mesh, full);
    free(plain);
    return parsed(mesh, ok);
}

int gmt_parse(const uint8_t *data, size_t size, GmtMesh *mesh) {
    if (!g_gmt_diag_v2) { glview_log("gmt: diag v2 active"); g_gmt_diag_v2 = 1; }
    g_gmt_ams1 = 0;
    return parse_any(data, size, mesh, 0);
}

int gmt_parse_full(const uint8_t *data, size_t size, GmtMesh *mesh) {
    if (!g_gmt_diag_v2) { glview_log("gmt: diag v2 active"); g_gmt_diag_v2 = 1; }
    g_gmt_ams1 = 0;
    return parse_any(data, size, mesh, 1);
}

int gmt_parse_full_owned(uint8_t *data, size_t size, GmtMesh *mesh) {
    if (!g_gmt_diag_v2) { glview_log("gmt: diag v2 active"); g_gmt_diag_v2 = 1; }
    g_gmt_ams1 = 0;
    memset(mesh, 0, sizeof(*mesh));
    if (!data) {
        return 0;
    }
    if (size >= VERSION_AT + 16 && !version_ok(data + VERSION_AT) && decrypt_in_place(data, size)) {
        return parsed(mesh, parse_plain(data + CRYPT_PREFIX, size - CRYPT_PREFIX, mesh, 1));
    }
    return parsed(mesh, parse_plain(data, size, mesh, 1));
}

int gmt_parse_full_heap(uint8_t **data, size_t size, GmtMesh *mesh) {
    if (!g_gmt_diag_v2) { glview_log("gmt: diag v2 active"); g_gmt_diag_v2 = 1; }
    g_gmt_ams1 = 0;
    ShrinkCtx sc;
    float kib = port_value(PORT_MESH_FILE_SHRINK);
    memset(mesh, 0, sizeof(*mesh));
    if (!data || !*data) {
        return 0;
    }
    sc.base = data;
    sc.prefix = 0;
    sc.from = (size_t)(kib > 0.0f ? kib : 0.0f) * 1024u;
    if (size >= VERSION_AT + 16 && !version_ok(*data + VERSION_AT) && decrypt_in_place(*data, size)) {
        sc.prefix = CRYPT_PREFIX;
        return parsed(mesh, parse_plain_owned(*data + CRYPT_PREFIX, size - CRYPT_PREFIX, mesh, 1, kib > 0.0f ? &sc : 0));
    }
    return parsed(mesh, parse_plain_owned(*data, size, mesh, 1, kib > 0.0f ? &sc : 0));
}

/* The game's yaw-pitch-roll turn (sub_5C7EC0, row vectors: v' = v Rz(z) Rx(x) Ry(y), the angles reduced modulo 2 pi)
   and the place: an instance's pose as sub_5D2F00 sets it (spec_scene_reflets 2). */
void gmt_pose_rows(const float pos[3], const float ori[3], float pose[12]) {
    float x = fmodf(ori[0], 6.283185482f), y = fmodf(ori[1], 6.283185482f), z = fmodf(ori[2], 6.283185482f);
    /* (simmath's functions: the pose may reach a car's collision hull, the same on both machines) */
    float sx = sim_sinf(x), cx = sim_cosf(x), sy = sim_sinf(y), cy = sim_cosf(y), sz = sim_sinf(z), cz = sim_cosf(z);
    if (x == 0.0f && y == 0.0f && z == 0.0f) {
        memset(pose, 0, 9 * sizeof(float));
        pose[0] = pose[4] = pose[8] = 1.0f;
    } else {
        pose[0] = cy * cz + sy * sx * sz;
        pose[1] = cx * sz;
        pose[2] = cy * sx * sz - sy * cz;
        pose[3] = sy * sx * cz - cy * sz;
        pose[4] = cx * cz;
        pose[5] = sy * sz + cy * sx * cz;
        pose[6] = sy * cx;
        pose[7] = -sx;
        pose[8] = cy * cx;
    }
    pose[9] = pos[0];
    pose[10] = pos[1];
    pose[11] = pos[2];
}

int gmt_head_pose(const uint8_t *head, size_t got, size_t full, float pose[12]) {
    const uint8_t *plain = 0;
    uint8_t probe[64 + ((VERSION_AT + 16 + 63) / 64 + 1) * 64];
    float pos[3], ori[3];
    int k;
    if (!head) return 0;
    if (got >= VERSION_AT + 16 && version_ok(head + VERSION_AT)) {
        plain = head;
    } else if (full >= CRYPT_PREFIX + VERSION_AT + 16 && got >= CRYPT_START) {
        /* An encrypted file: its head decrypted on a copy, as decrypt_in_place tries it (the stream is sequential and
           its first block's length depends on the whole size). probe[i] is the plain file's byte i + 4. */
        size_t n = full - CRYPT_START, want = VERSION_AT + 16 - (CRYPT_START - CRYPT_PREFIX);
        size_t copy = n % 64 + ((want + 63) / 64 + 1) * 64;
        if (copy > n) copy = n;
        if (copy > sizeof(probe) || CRYPT_START + copy > got) return 0;
        memcpy(probe, head + CRYPT_START, copy);
        crypt_apply_to(probe, n, crypt_key(head + 8), want);
        if (!version_ok(probe + (VERSION_AT - (CRYPT_START - CRYPT_PREFIX)))) return 0;
        for (k = 0; k < 3; k++) {
            pos[k] = rdf(probe + 0x13c - 4 + (size_t)k * 4);
            ori[k] = rdf(probe + 0x148 - 4 + (size_t)k * 4);
        }
        gmt_pose_rows(pos, ori, pose);
        return 1;
    }
    if (!plain) return 0;
    for (k = 0; k < 3; k++) {
        pos[k] = rdf(plain + 0x13c + (size_t)k * 4);
        ori[k] = rdf(plain + 0x148 + (size_t)k * 4);
    }
    gmt_pose_rows(pos, ori, pose);
    return 1;
}

float gmt_layout(const GmtMesh *mesh, const float pose[12], float lay[12]) {
    float most = 0.0f;
    int p, i, j, k;
    /* v_new = (v - origin) B^T R + Q: lay's turn A = B^T R, its place Q - origin A. */
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) lay[i * 3 + j] = mesh->basis[i] * pose[j] + mesh->basis[3 + i] * pose[3 + j] + mesh->basis[6 + i] * pose[6 + j];
    }
    for (j = 0; j < 3; j++)
        lay[9 + j] = pose[9 + j] - (mesh->origin[0] * lay[j] + mesh->origin[1] * lay[3 + j] + mesh->origin[2] * lay[6 + j]);
    for (p = 0; p < mesh->prim_count; p++) {
        const GmtPrim *pr = &mesh->prims[p];
        for (i = 0; pr->verts && i < pr->vcount; i++) {
            const float *v = pr->verts + (size_t)i * 8;
            float d = 0.0f;
            for (k = 0; k < 3; k++) {
                float w = v[0] * lay[k] + v[1] * lay[3 + k] + v[2] * lay[6 + k] + lay[9 + k] - v[k];
                d += w * w;
            }
            if (d > most) most = d;
        }
    }
    return sqrtf(most);
}

void gmt_free(GmtMesh *mesh) {
    int i;
    if (!mesh) {
        return;
    }
    for (i = 0; i < mesh->prim_count; i++) {
        mesh_release(mesh->prims[i].verts);
        mesh_release(mesh->prims[i].indices);
        mesh_release(mesh->prims[i].uv4);
        mesh_release(mesh->prims[i].colors);
        mesh_release(mesh->prims[i].bump);
    }
    mesh_release(mesh->tris);
    free(mesh->prims);
    free(mesh->materials);
    memset(mesh, 0, sizeof(*mesh));
}

/* ---- The wiper tool's export (gmt.h): a GMT's bytes edited in place ---- */

static void wr32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)v;
    p[1] = (uint8_t)(v >> 8);
    p[2] = (uint8_t)(v >> 16);
    p[3] = (uint8_t)(v >> 24);
}

static void wrf(uint8_t *p, float f) {
    uint32_t u;
    memcpy(&u, &f, 4);
    wr32(p, u);
}

/* The records of the primitives the parse keeps (prim_check), in their order: rank r is the file's record at[r]. */
static int kept_records(const uint8_t *data, size_t size, uint32_t **at) {
    uint32_t count, k;
    size_t table;
    int n = 0;
    *at = 0;
    if (size < 0x2e4) return 0;
    count = rd32(data + 0x174);
    table = (size_t)rd32(data + 0x178) + 4;
    if (table >= size) return 0;
    if (count > (size - table) / REC_SIZE) count = (uint32_t)((size - table) / REC_SIZE);
    *at = malloc(sizeof(uint32_t) * (count ? count : 1));
    if (!*at) return 0;
    for (k = 0; k < count; k++) {
        PrimInfo pi;
        if (prim_check(data, size, data + table + (size_t)k * REC_SIZE, &pi)) (*at)[n++] = k;
    }
    return n;
}

static int face_listed(const uint32_t *face, int n, uint32_t f) {
    int lo = 0, hi = n - 1;
    while (lo <= hi) {
        int m = (lo + hi) / 2;
        if (face[m] == f) return 1;
        if (face[m] < f) lo = m + 1;
        else hi = m - 1;
    }
    return 0;
}

int gmt_edit_faces(uint8_t *plain, size_t size, const uint32_t *face, int n, int keep_listed, int *slivers) {
    uint32_t *at;
    int kept = kept_records(plain, size, &at), r, gone = 0;
    size_t table = kept > 0 ? (size_t)rd32(plain + 0x178) + 4 : 0;
    if (slivers) *slivers = 0;
    for (r = 0; r < kept; r++) {
        uint8_t *rec = plain + table + (size_t)at[r] * REC_SIZE;
        PrimInfo pi;
        uint32_t i, t = 0;
        uint8_t *ix;
        prim_check(plain, size, rec, &pi);
        ix = plain + pi.io;
        if (pi.tag & 0x20000000u) {
            /* a list: each triangle taken out made of one vertex three times (its numbers stay those of the parse) */
            for (i = 0; i + 2 < pi.ic; i += 3, t++) {
                int listed = face_listed(face, n, ((uint32_t)r << 20) | t);
                if (listed == keep_listed) continue;
                ix[i * 2 + 2] = ix[i * 2 + 4] = ix[i * 2];
                ix[i * 2 + 3] = ix[i * 2 + 5] = ix[i * 2 + 1];
                gone++;
            }
        } else {
            /* a strip: its indices stay (they make the other triangles); the vertices only the triangles taken out use
               are put on one point, the first of them, so that those triangles have no area */
            uint8_t *use = calloc(pi.vc, 1);
            float px = 0, py = 0, pz = 0;
            int have = 0;
            if (!use) continue;
            for (i = 0; i + 2 < pi.ic; i++) {
                uint16_t a = (uint16_t)(ix[i * 2] | (ix[i * 2 + 1] << 8)), b = (uint16_t)(ix[i * 2 + 2] | (ix[i * 2 + 3] << 8));
                uint16_t c = (uint16_t)(ix[i * 2 + 4] | (ix[i * 2 + 5] << 8));
                int listed, bit;
                if (a == b || b == c || a == c || a >= pi.vc || b >= pi.vc || c >= pi.vc) continue;
                listed = face_listed(face, n, ((uint32_t)r << 20) | t);
                t++;
                bit = listed == keep_listed ? 1 : 2; /* 1 stays, 2 taken out */
                use[a] |= (uint8_t)bit;
                use[b] |= (uint8_t)bit;
                use[c] |= (uint8_t)bit;
            }
            for (i = 0; i < pi.vc; i++) {
                uint8_t *v = plain + pi.pos + (size_t)i * 32;
                if (use[i] != 2) continue;
                if (!have) {
                    px = rdf(v), py = rdf(v + 4), pz = rdf(v + 8);
                    have = 1;
                }
                wrf(v, px);
                wrf(v + 4, py);
                wrf(v + 8, pz);
            }
            /* the triangles taken out with two vertices or more that others keep keep an area */
            t = 0;
            for (i = 0; i + 2 < pi.ic; i++) {
                uint16_t a = (uint16_t)(ix[i * 2] | (ix[i * 2 + 1] << 8)), b = (uint16_t)(ix[i * 2 + 2] | (ix[i * 2 + 3] << 8));
                uint16_t c = (uint16_t)(ix[i * 2 + 4] | (ix[i * 2 + 5] << 8));
                int listed;
                if (a == b || b == c || a == c || a >= pi.vc || b >= pi.vc || c >= pi.vc) continue;
                listed = face_listed(face, n, ((uint32_t)r << 20) | t);
                t++;
                if (listed == keep_listed) continue;
                gone++;
                if (slivers && (use[a] & 1) + (use[b] & 1) + (use[c] & 1) >= 2) (*slivers)++;
            }
            free(use);
        }
    }
    free(at);
    return gone;
}

int gmt_edit_repivot(uint8_t *plain, size_t size, const float pivot[3], const float rows[9]) {
    return gmt_edit_repivot_placed(plain, size, pivot, rows, 0);
}

/* A point (w 1) or a way (w 0) of the car placed by pre (column-major), or as it is. */
static void pre_place(const float *pre, const float in[3], float w, float out[3]) {
    int k;
    if (!pre) {
        memcpy(out, in, 3 * sizeof(float));
        return;
    }
    for (k = 0; k < 3; k++) out[k] = pre[k] * in[0] + pre[4 + k] * in[1] + pre[8 + k] * in[2] + pre[12 + k] * w;
}

int gmt_edit_repivot_placed(uint8_t *plain, size_t size, const float pivot[3], const float rows[9], const float *pre) {
    float m[16], a[9], place[3], c[3], cw[3];
    uint32_t *at;
    int kept = kept_records(plain, size, &at), r, i, j, k;
    size_t table = kept > 0 ? (size_t)rd32(plain + 0x178) + 4 : 0;
    if (kept <= 0) {
        free(at);
        return 0;
    }
    read_matrix(plain, size, m);
    /* a vertex's place in the car: v M (its object matrix); in the new frame (w - pivot) rows^T, the turn A = M3 rows^T */
    for (i = 0; i < 3; i++) {
        for (j = 0; j < 3; j++) a[i * 3 + j] = m[i * 4] * rows[j * 3] + m[i * 4 + 1] * rows[j * 3 + 1] + m[i * 4 + 2] * rows[j * 3 + 2];
    }
    for (j = 0; j < 3; j++) place[j] = pivot[0] * rows[j * 3] + pivot[1] * rows[j * 3 + 1] + pivot[2] * rows[j * 3 + 2];
    for (r = 0; r < kept; r++) {
        uint8_t *rec = plain + table + (size_t)at[r] * REC_SIZE;
        PrimInfo pi;
        size_t bump;
        prim_check(plain, size, rec, &pi);
        bump = (pi.tag & 0x4u) && rd32(rec + 20) ? (size_t)rd32(rec + 20) + 4 : 0;
        if (bump && bump + (size_t)pi.vc * 24 > size) bump = 0;
        for (i = 0; i < (int)pi.vc; i++) {
            uint8_t *v = plain + pi.pos + (size_t)i * 32;
            float p[3] = {rdf(v), rdf(v + 4), rdf(v + 8)}, nv[3] = {rdf(v + 12), rdf(v + 16), rdf(v + 20)}, w[3], q[3];
            for (k = 0; k < 3; k++) q[k] = p[0] * m[k] + p[1] * m[4 + k] + p[2] * m[8 + k] + m[12 + k];
            pre_place(pre, q, 1.0f, w);
            for (k = 0; k < 3; k++) w[k] -= pivot[k];
            for (k = 0; k < 3; k++) wrf(v + k * 4, w[0] * rows[k * 3] + w[1] * rows[k * 3 + 1] + w[2] * rows[k * 3 + 2]);
            if (pre) {
                /* a way: into the car (M), placed (pre), into the new frame (rows) */
                for (k = 0; k < 3; k++) q[k] = nv[0] * m[k] + nv[1] * m[4 + k] + nv[2] * m[8 + k];
                pre_place(pre, q, 0.0f, w);
                for (k = 0; k < 3; k++) wrf(v + 12 + k * 4, w[0] * rows[k * 3] + w[1] * rows[k * 3 + 1] + w[2] * rows[k * 3 + 2]);
            } else {
                for (k = 0; k < 3; k++) wrf(v + 12 + k * 4, nv[0] * a[k] + nv[1] * a[3 + k] + nv[2] * a[6 + k]);
            }
            if (bump) {
                uint8_t *b = plain + bump + (size_t)i * 24;
                int h;
                for (h = 0; h < 2; h++) {
                    float t[3] = {rdf(b + h * 12), rdf(b + h * 12 + 4), rdf(b + h * 12 + 8)};
                    if (pre) {
                        for (k = 0; k < 3; k++) q[k] = t[0] * m[k] + t[1] * m[4 + k] + t[2] * m[8 + k];
                        pre_place(pre, q, 0.0f, w);
                        for (k = 0; k < 3; k++) wrf(b + h * 12 + k * 4, w[0] * rows[k * 3] + w[1] * rows[k * 3 + 1] + w[2] * rows[k * 3 + 2]);
                    } else {
                        for (k = 0; k < 3; k++) wrf(b + h * 12 + k * 4, t[0] * a[k] + t[1] * a[3 + k] + t[2] * a[6 + k]);
                    }
                }
            }
        }
    }
    free(at);
    /* its sphere's centre where its vertices are */
    for (k = 0; k < 3; k++) c[k] = rdf(plain + 0xcc + (size_t)k * 4);
    {
        float q[3];
        for (k = 0; k < 3; k++) q[k] = c[0] * m[k] + c[1] * m[4 + k] + c[2] * m[8 + k] + m[12 + k];
        pre_place(pre, q, 1.0f, cw);
        for (k = 0; k < 3; k++) cw[k] -= pivot[k];
    }
    for (k = 0; k < 3; k++) wrf(plain + 0xcc + (size_t)k * 4, cw[0] * rows[k * 3] + cw[1] * rows[k * 3 + 1] + cw[2] * rows[k * 3 + 2]);
    /* its pose: the place, no turn (the game's turn of the blade is its heading, spec_retros_cockpit 5) */
    for (i = 0; i < 16; i++) wrf(plain + 0xf8 + (size_t)i * 4, (i % 5) == 0 ? 1.0f : 0.0f);
    for (k = 0; k < 3; k++) {
        wrf(plain + 0xf8 + 48 + (size_t)k * 4, place[k]);
        wrf(plain + 0x13c + (size_t)k * 4, place[k]);
        wrf(plain + 0x148 + (size_t)k * 4, 0.0f);
    }
    return 1;
}
