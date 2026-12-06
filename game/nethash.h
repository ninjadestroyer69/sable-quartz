/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* The multiplayer's hashes (port, docs/MULTIPLAYER.md): SHA-256 (FIPS 180-4) for the files a joining client and the
   server compare (spec_multijoueur 13.2, the port's choice in place of the game's salted 16-bit sums) and for the network
   identity, written for every machine (the PC's BCrypt has one, the Vita and Android none); SipHash-2-4 (Aumasson and
   Bernstein, 2012) for the handshake's cookie, which lets a server answer a HELLO without keeping anything for an
   address it has not heard back from. Both checked against their published vectors (tools/netfuzz, "selftest"). SHA-1
   (FIPS 180-4) for BEP 44's targets alone (the DHT's own, docs/MULTIPLAYER.md, "The DHT made reliable"): never a proof,
   only a place in the DHT. */

typedef struct NetSha256 {
    uint32_t h[8];
    uint64_t bytes;
    uint8_t block[64];
    unsigned fill;
} NetSha256;

void net_sha256_init(NetSha256 *s);
void net_sha256_add(NetSha256 *s, const void *data, size_t n);
void net_sha256_end(NetSha256 *s, uint8_t out[32]);
void net_sha256(const void *data, size_t n, uint8_t out[32]);

/* SHA-1 of n bytes (BEP 44's target of a signed item: SHA-1 of its public key and its salt). */
void net_sha1(const void *data, size_t n, uint8_t out[20]);

/* SipHash-2-4 of n bytes under a 16-byte key. */
uint64_t net_siphash(const uint8_t key[16], const void *data, size_t n);
