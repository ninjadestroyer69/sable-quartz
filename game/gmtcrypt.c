/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "gmtcrypt.h"

#include <stdlib.h>
#include <string.h>

int gmt_version_ok(const uint8_t *p) {
    static const char want[] = "GMOTOR_GMT_2.";
    int i;
    for (i = 0; want[i]; i++) {
        int bias = i % 3 == 1 ? 131 - i : 129 + i;
        if ((uint8_t)(p[i] - bias) != (uint8_t)want[i]) {
            return 0;
        }
    }
    return 1;
}

uint64_t gmt_crypt_key(const uint8_t *seed) {
    uint8_t k[8];
    uint64_t key = 0;
    int i;
    k[0] = seed[0] ^ seed[7];
    k[1] = seed[1] ^ seed[6];
    k[2] = seed[2];
    k[3] = seed[3] ^ seed[4];
    k[4] = seed[4];
    k[5] = seed[5] ^ seed[2];
    k[6] = seed[6];
    k[7] = seed[0];
    for (i = 7; i >= 0; i--) key = (key << 8) | k[i];
    return key;
}

/* Byte n of the stream is key byte k_lane[n & 7]; feedback uses bit 0 in the leading n % 64 bytes, then bit
   (block & 7) of every byte of 64-byte block number block = 1, 2, ... */
void gmt_crypt_apply_to(uint8_t *p, size_t n, uint64_t key, size_t stop) {
    static const uint8_t k_lane[8] = {0, 5, 3, 1, 4, 7, 2, 6};
    size_t head = n % 64, pos = 0, block = 1;
    uint64_t mix = 0;
    for (; pos < head; pos++) {
        mix |= (uint64_t)(p[pos] & 1u) << pos;
        p[pos] ^= (uint8_t)(key >> (k_lane[pos & 7] * 8));
    }
    key ^= mix;
    for (; pos < n && pos < stop; block++) {
        unsigned bit = 1u << (block & 7);
        size_t t;
        mix = 0;
        for (t = 0; t < 64; t++, pos++) {
            mix |= (uint64_t)(p[pos] & bit) << t;
            p[pos] ^= (uint8_t)(key >> (k_lane[pos & 7] * 8));
        }
        key ^= mix;
    }
}

uint8_t *gmt_plain_copy(const uint8_t *data, size_t size, size_t *out_size) {
    uint8_t *plain;
    if (!data || size < GMT_VERSION_AT + 16) return 0;
    if (gmt_version_ok(data + GMT_VERSION_AT)) {
        plain = malloc(size);
        if (!plain) return 0;
        memcpy(plain, data, size);
        *out_size = size;
        return plain;
    }
    if (size < GMT_CRYPT_PREFIX + GMT_VERSION_AT + 16) return 0;
    plain = malloc(size - GMT_CRYPT_PREFIX);
    if (!plain) return 0;
    memcpy(plain, data + GMT_CRYPT_PREFIX, size - GMT_CRYPT_PREFIX);
    gmt_crypt_apply_to(plain + (GMT_CRYPT_START - GMT_CRYPT_PREFIX), size - GMT_CRYPT_START, gmt_crypt_key(data + 8), size - GMT_CRYPT_START);
    if (!gmt_version_ok(plain + GMT_VERSION_AT)) {
        free(plain);
        return 0;
    }
    *out_size = size - GMT_CRYPT_PREFIX;
    return plain;
}
