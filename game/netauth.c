/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "netauth.h"

#include "third_party/monocypher/monocypher-ed25519.h"
#include "third_party/monocypher/monocypher.h"

#include <stdlib.h>
#include <string.h>

/* The password's channel (netauth.h): Monocypher's primitives put together, nothing computed here. */

void netauth_keypair(const uint8_t secret[NETAUTH_KEY], uint8_t pub[NETAUTH_KEY]) {
    crypto_x25519_public_key(pub, secret);
}

int netauth_channel(const uint8_t secret[NETAUTH_KEY], const uint8_t peer_pub[NETAUTH_KEY], const uint8_t client_pub[NETAUTH_KEY],
                    const uint8_t server_pub[NETAUTH_KEY], const uint8_t client_nonce[16], const uint8_t cookie[16],
                    uint8_t key[NETAUTH_KEY]) {
    static const uint8_t zero[32];
    static const char tag[] = "Open-rFactor channel 6";
    uint8_t shared[32];
    crypto_blake2b_ctx h;
    int ok;
    crypto_x25519(shared, secret, peer_pub);
    /* A low-order point gives an all-zero secret: nothing of the other side's would be in the key. */
    ok = crypto_verify32(shared, zero) != 0;
    crypto_blake2b_init(&h, NETAUTH_KEY);
    crypto_blake2b_update(&h, (const uint8_t *)tag, sizeof(tag) - 1);
    crypto_blake2b_update(&h, shared, 32);
    crypto_blake2b_update(&h, client_pub, NETAUTH_KEY);
    crypto_blake2b_update(&h, server_pub, NETAUTH_KEY);
    crypto_blake2b_update(&h, client_nonce, 16);
    crypto_blake2b_update(&h, cookie, 16);
    crypto_blake2b_final(&h, key);
    crypto_wipe(shared, sizeof(shared));
    crypto_wipe(&h, sizeof(h));
    return ok;
}

int netauth_password_key(const char *password, const uint8_t salt[NETAUTH_SALT], uint8_t out[NETAUTH_KEY]) {
    crypto_argon2_config cfg;
    crypto_argon2_inputs in;
    size_t bytes = (size_t)NETAUTH_ARGON_KIB * 1024u;
    void *work = malloc(bytes);
    if (!work) return 0;
    cfg.algorithm = CRYPTO_ARGON2_ID;
    cfg.nb_blocks = NETAUTH_ARGON_KIB;
    cfg.nb_passes = NETAUTH_ARGON_PASSES;
    cfg.nb_lanes = 1;
    in.pass = (const uint8_t *)(password ? password : "");
    in.pass_size = (uint32_t)strlen((const char *)in.pass);
    in.salt = salt;
    in.salt_size = NETAUTH_SALT;
    crypto_argon2(out, NETAUTH_KEY, work, cfg, in, crypto_argon2_no_extras);
    crypto_wipe(work, bytes);
    free(work);
    return 1;
}

void netauth_proof(const uint8_t pkey[NETAUTH_KEY], const uint8_t cookie[16], const uint8_t client_nonce[16],
                   const uint8_t client_pub[NETAUTH_KEY], const uint8_t server_pub[NETAUTH_KEY], uint8_t out[NETAUTH_PROOF]) {
    static const char tag[] = "Open-rFactor join password 6";
    crypto_sha512_hmac_ctx h;
    uint8_t mac[64];
    crypto_sha512_hmac_init(&h, pkey, NETAUTH_KEY);
    crypto_sha512_hmac_update(&h, (const uint8_t *)tag, sizeof(tag) - 1);
    crypto_sha512_hmac_update(&h, cookie, 16);
    crypto_sha512_hmac_update(&h, client_nonce, 16);
    crypto_sha512_hmac_update(&h, client_pub, NETAUTH_KEY);
    crypto_sha512_hmac_update(&h, server_pub, NETAUTH_KEY);
    crypto_sha512_hmac_final(&h, mac);
    memcpy(out, mac, NETAUTH_PROOF);
    crypto_wipe(mac, sizeof(mac));
}

void netauth_seal(const uint8_t key[NETAUTH_KEY], const uint8_t nonce[NETAUTH_NONCE], const uint8_t ad[32], const uint8_t in[NETAUTH_PROOF],
                  uint8_t mac[NETAUTH_MAC], uint8_t out[NETAUTH_PROOF]) {
    crypto_aead_lock(out, mac, key, nonce, ad, 32, in, NETAUTH_PROOF);
}

int netauth_open(const uint8_t key[NETAUTH_KEY], const uint8_t nonce[NETAUTH_NONCE], const uint8_t ad[32], const uint8_t mac[NETAUTH_MAC],
                 const uint8_t in[NETAUTH_PROOF], uint8_t out[NETAUTH_PROOF]) {
    return crypto_aead_unlock(out, mac, key, nonce, ad, 32, in, NETAUTH_PROOF) == 0;
}

int netauth_equal(const uint8_t a[NETAUTH_PROOF], const uint8_t b[NETAUTH_PROOF]) {
    return crypto_verify32(a, b) == 0;
}

void netauth_wipe(void *p, size_t n) {
    crypto_wipe(p, n);
}

void netauth_derive(const uint8_t key[NETAUTH_KEY], const uint8_t *msg, size_t n, uint8_t out[NETAUTH_KEY]) {
    crypto_blake2b_keyed(out, NETAUTH_KEY, key, NETAUTH_KEY, msg, n);
}

void netauth_lock(const uint8_t key[NETAUTH_KEY], const uint8_t nonce[NETAUTH_NONCE], const uint8_t *ad, size_t ad_n, const uint8_t *in, size_t n,
                  uint8_t mac[NETAUTH_MAC], uint8_t *out) {
    crypto_aead_lock(out, mac, key, nonce, ad, ad_n, in, n);
}

int netauth_unlock(const uint8_t key[NETAUTH_KEY], const uint8_t nonce[NETAUTH_NONCE], const uint8_t *ad, size_t ad_n, const uint8_t mac[NETAUTH_MAC],
                   const uint8_t *in, size_t n, uint8_t *out) {
    return crypto_aead_unlock(out, mac, key, nonce, ad, ad_n, in, n) == 0;
}

void netauth_sign_keypair(const uint8_t seed[32], uint8_t sk[64], uint8_t pk[32]) {
    uint8_t s[32];
    memcpy(s, seed, 32);
    crypto_ed25519_key_pair(sk, pk, s);
    crypto_wipe(s, sizeof(s));
}

void netauth_sign(const uint8_t sk[64], const uint8_t *msg, size_t n, uint8_t sig[NETAUTH_SIG]) {
    crypto_ed25519_sign(sig, sk, msg, n);
}

int netauth_check(const uint8_t pk[32], const uint8_t *msg, size_t n, const uint8_t sig[NETAUTH_SIG]) {
    return crypto_ed25519_check(sig, pk, msg, n) == 0;
}
