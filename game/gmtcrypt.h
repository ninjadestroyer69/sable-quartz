/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* The GMT's plain bytes (gmt.c reads them; the launcher's rain treads write a GMT, platforms/pc/shared/orf_tread.c).
   An encrypted GMT (gmt.c's head comment) is its plain file after a prefix of 16 bytes. */
#define GMT_VERSION_AT 0x1d4
#define GMT_CRYPT_PREFIX 16
#define GMT_CRYPT_START 20

/* 1 when the 13 bytes at p are the coded "GMOTOR_GMT_2." of a GMT's version (+0x1D4). */
int gmt_version_ok(const uint8_t *p);
/* The stream's key from the file's second 64-bit word (+8). */
uint64_t gmt_crypt_key(const uint8_t *seed);
/* The stream applied to n bytes, the first stop of them wanted (the stream is sequential). */
void gmt_crypt_apply_to(uint8_t *p, size_t n, uint64_t key, size_t stop);
/* A GMT's plain bytes, a malloc'd copy, whether the file is stored plain or encrypted; 0 when it is not a GMT. */
uint8_t *gmt_plain_copy(const uint8_t *data, size_t size, size_t *out_size);
