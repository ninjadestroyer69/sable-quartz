/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once

#include <stddef.h>
#include <stdint.h>

/* The password's channel (docs/MULTIPLAYER.md, step 3; port choice: the game sends its join password in the clear,
   spec_multijoueur 3.5): the client and the server agree a key at the handshake (X25519, each side's key pair made for
   that join), and the client proves the password inside that channel: an HMAC-SHA-512 of the server's cookie (its
   nonce), the client's nonce and both public keys, keyed by a key the password gives through Argon2id with the server's
   salt, sealed with XChaCha20-Poly1305 under the agreed key. The server keeps only that Argon2id key, never the clear
   password. Every primitive is Monocypher's (game/third_party/monocypher, CC0-1.0 or BSD-2-Clause, audited in 2020):
   nothing of the cryptography is written here. */

#define NETAUTH_KEY 32
#define NETAUTH_SALT 16
#define NETAUTH_NONCE 24
#define NETAUTH_MAC 16
#define NETAUTH_PROOF 32
/* Argon2id's cost (the OWASP Password Storage Cheat Sheet's minimum for Argon2id: 12 MiB of memory, 3 passes, one lane);
   part of the protocol, the same on every machine. */
#define NETAUTH_ARGON_KIB 12288
#define NETAUTH_ARGON_PASSES 3

/* A key pair from 32 secret bytes (the secret kept as given; X25519 clamps it). */
void netauth_keypair(const uint8_t secret[NETAUTH_KEY], uint8_t pub[NETAUTH_KEY]);
/* The channel's key: X25519 of one side's secret and the other's public key, hashed (BLAKE2b) with both public keys and
   both nonces, so that it belongs to that one handshake. 0 when the other's key is a low-order point (all-zero shared
   secret): the join is refused. */
int netauth_channel(const uint8_t secret[NETAUTH_KEY], const uint8_t peer_pub[NETAUTH_KEY], const uint8_t client_pub[NETAUTH_KEY],
                    const uint8_t server_pub[NETAUTH_KEY], const uint8_t client_nonce[16], const uint8_t cookie[16],
                    uint8_t key[NETAUTH_KEY]);
/* The password's key: Argon2id(password, salt) at NETAUTH_ARGON_KIB and NETAUTH_ARGON_PASSES. Its work area is
   allocated and wiped here; 0 when it cannot be. */
int netauth_password_key(const char *password, const uint8_t salt[NETAUTH_SALT], uint8_t out[NETAUTH_KEY]);
/* The proof: HMAC-SHA-512 keyed by the password's key over a tag, the cookie, the client's nonce and both public keys,
   its first 32 bytes. */
void netauth_proof(const uint8_t pkey[NETAUTH_KEY], const uint8_t cookie[16], const uint8_t client_nonce[16],
                   const uint8_t client_pub[NETAUTH_KEY], const uint8_t server_pub[NETAUTH_KEY], uint8_t out[NETAUTH_PROOF]);
/* XChaCha20-Poly1305 of the proof under the channel's key (the additional data: the cookie and the client's nonce), and
   its opening: 1 when the box is authentic (out then holds the proof). */
void netauth_seal(const uint8_t key[NETAUTH_KEY], const uint8_t nonce[NETAUTH_NONCE], const uint8_t ad[32], const uint8_t in[NETAUTH_PROOF],
                  uint8_t mac[NETAUTH_MAC], uint8_t out[NETAUTH_PROOF]);
int netauth_open(const uint8_t key[NETAUTH_KEY], const uint8_t nonce[NETAUTH_NONCE], const uint8_t ad[32], const uint8_t mac[NETAUTH_MAC],
                 const uint8_t in[NETAUTH_PROOF], uint8_t out[NETAUTH_PROOF]);
/* A comparison in constant time (1 equal) and the wiping of a secret. */
int netauth_equal(const uint8_t a[NETAUTH_PROOF], const uint8_t b[NETAUTH_PROOF]);
void netauth_wipe(void *p, size_t n);
/* A keyed BLAKE2b-256 (the server's own secret derivations: its key pair for a join from the cookie). */
void netauth_derive(const uint8_t key[NETAUTH_KEY], const uint8_t *msg, size_t n, uint8_t out[NETAUTH_KEY]);

/* Step 5 (docs/MULTIPLAYER.md, "Multiplayer: the server that moves and the driver who comes back"): any length sealed
   (XChaCha20-Poly1305 under a channel's key, the additional data of any length: the server's state to its backup, a
   driver's reconnection secret), and Ed25519 (the session's key that names the backup and the backup's key that
   announces the move; a player's key that proves it at a join). netauth_unlock: 1 authentic (out holds the bytes). */
void netauth_lock(const uint8_t key[NETAUTH_KEY], const uint8_t nonce[NETAUTH_NONCE], const uint8_t *ad, size_t ad_n, const uint8_t *in, size_t n,
                  uint8_t mac[NETAUTH_MAC], uint8_t *out);
int netauth_unlock(const uint8_t key[NETAUTH_KEY], const uint8_t nonce[NETAUTH_NONCE], const uint8_t *ad, size_t ad_n, const uint8_t mac[NETAUTH_MAC],
                   const uint8_t *in, size_t n, uint8_t *out);
#define NETAUTH_SIG 64
/* An Ed25519 key pair from 32 random bytes (sk: 64 bytes, kept on its machine), a signature, its check (1 valid). */
void netauth_sign_keypair(const uint8_t seed[32], uint8_t sk[64], uint8_t pk[32]);
void netauth_sign(const uint8_t sk[64], const uint8_t *msg, size_t n, uint8_t sig[NETAUTH_SIG]);
int netauth_check(const uint8_t pk[32], const uint8_t *msg, size_t n, const uint8_t sig[NETAUTH_SIG]);
