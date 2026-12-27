/* cp-app host test: crypto primitives, MFi signature verification and SRP-6a.
 * SPDX-License-Identifier: GPL-3.0-only
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "core/Compat.h"
#include "crypto/Crypto.h"
#include "mbedtls/bignum.h"
#include "mbedtls/rsa.h"
#include "mbedtls/sha512.h"

static int g_failed, g_checks;
static void check(int ok, const char *what) {
    ++g_checks;
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) g_failed = 1;
}

static void test_hash_and_aead(void) {
    unsigned char h1[20], h256[32], h512[64];
    sha1_of(h1, (const unsigned char *)"abc", 3, 0, 0);
    {
        static const unsigned char want[20] = {
            0xa9, 0x99, 0x3e, 0x36, 0x47, 0x06, 0x81, 0x6a, 0xba, 0x3e,
            0x25, 0x71, 0x78, 0x50, 0xc2, 0x6c, 0x9c, 0xd0, 0xd8, 0x9d};
        check(!memcmp(h1, want, 20), "SHA-1 known vector");
    }
    sha256_of(h256, (const unsigned char *)"abc", 3, 0, 0);
    {
        static const unsigned char want[32] = {
            0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea, 0x41, 0x41, 0x40,
            0xde, 0x5d, 0xae, 0x22, 0x23, 0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17,
            0x7a, 0x9c, 0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad};
        check(!memcmp(h256, want, 32), "SHA-256 known vector");
    }
    sha512_of(h512, (const unsigned char *)"abc", 3, 0, 0);
    {
        static const unsigned char want[64] = {
            0xdd, 0xaf, 0x35, 0xa1, 0x93, 0x61, 0x7a, 0xba, 0xcc, 0x41, 0x73,
            0x49, 0xae, 0x20, 0x41, 0x31, 0x12, 0xe6, 0xfa, 0x4e, 0x89, 0xa9,
            0x7e, 0xa2, 0x0a, 0x9e, 0xee, 0xe6, 0x4b, 0x55, 0xd3, 0x9a, 0x21,
            0x92, 0x99, 0x2a, 0x27, 0x4f, 0xc1, 0xa8, 0x36, 0xba, 0x3c, 0x23,
            0xa3, 0xfe, 0xeb, 0xbd, 0x45, 0x4d, 0x44, 0x23, 0x64, 0x3c, 0xe8,
            0x0e, 0x2a, 0x9a, 0xc9, 0x4f, 0xa5, 0x4c, 0xa4, 0x9f};
        check(!memcmp(h512, want, 64), "SHA-512 known vector");
    }

    unsigned char key[32], nonce[12], aad[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    unsigned char in[100], sealed[116], opened[100];
    unsigned i;
    for (i = 0; i < 32; ++i) key[i] = (unsigned char)(i * 7 + 1);
    for (i = 0; i < 100; ++i) in[i] = (unsigned char)(i * 3 + 9);
    nonce_label(nonce, "PS-Msg05");
    check(!memcmp(nonce, "\0\0\0\0PS-Msg05", 12), "nonce_label");
    nonce_counter(nonce, 0x0102030405060708ULL);
    check(nonce[4] == 8 && nonce[11] == 1 && nonce[0] == 0, "nonce_counter LE");
    nonce_counter(nonce, 42);
    check(aead_seal(key, nonce, aad, 8, in, 100, sealed) == 0,
          "AEAD seal");
    check(aead_open(key, nonce, aad, 8, sealed, 116, opened) == 0 &&
              !memcmp(in, opened, 100),
          "AEAD open round-trip");
    sealed[5] ^= 1;
    check(aead_open(key, nonce, aad, 8, sealed, 116, opened) != 0,
          "AEAD tamper rejected");
    sealed[5] ^= 1;
    aad[0] ^= 1;
    check(aead_open(key, nonce, aad, 8, sealed, 116, opened) != 0,
          "AEAD AAD mismatch rejected");

    unsigned char ikm[22], okm[64];
    memset(ikm, 0x0b, sizeof(ikm));
    hkdf512(ikm, sizeof(ikm), "salt", "info", okm, 64);
    {
        unsigned char okm2[64];
        hkdf512(ikm, sizeof(ikm), "salt", "info", okm2, 64);
        check(!memcmp(okm, okm2, 64), "HKDF-SHA512 deterministic");
    }
}

static void test_identity_and_aead_crypto(void) {
    unsigned char seed[32], secret[64], pub[32], sig[64];
    cp_random(seed, sizeof(seed));
    ed25519_keys(seed, secret, pub);
    ed25519_sign(sig, secret, (const unsigned char *)"hello CarPlay", 13);
    check(ed25519_verify(sig, pub, (const unsigned char *)"hello CarPlay", 13) == 0,
          "Ed25519 sign/verify");
    sig[0] ^= 1;
    check(ed25519_verify(sig, pub, (const unsigned char *)"hello CarPlay", 13) != 0,
          "Ed25519 bad signature rejected");

    unsigned char s1[32], p1[32], s2[32], p2[32], a[32], b[32];
    x25519_keys(s1, p1);
    x25519_keys(s2, p2);
    x25519_shared(a, s1, p2);
    x25519_shared(b, s2, p1);
    check(!memcmp(a, b, 32), "X25519 shared secret symmetric");
}

static void test_acp_signature(void) {
    mbedtls_rsa_context rsa;
    mbedtls_mpi N, E, D, m, s;
    unsigned char cert[256], modulus[128], em[128], digest[20], sig[128];
    unsigned char challenge[20];
    int i, r;
    memset(cert, 0, sizeof(cert));
    memset(challenge, 0x5a, sizeof(challenge));
    for (i = 0; i < 20; ++i) digest[i] = challenge[i];
    mbedtls_rsa_init(&rsa, MBEDTLS_RSA_PKCS_V15, 0);
    mbedtls_mpi_init(&N);
    mbedtls_mpi_init(&E);
    mbedtls_mpi_init(&D);
    mbedtls_mpi_init(&m);
    mbedtls_mpi_init(&s);
    r = mbedtls_rsa_gen_key(&rsa, cp_rng, 0, 1024, 65537);
    check(r == 0, "RSA-1024 test key generated");
    if (r == 0) {
        static const unsigned char prefix[9] = {0x30, 0x81, 0x89, 0x02, 0x81,
                                                0x81, 0x00, 0, 0};
        unsigned p = 0;
        mbedtls_rsa_export_raw(&rsa, modulus, 128, 0, 0, 0, 0, 0, 0, 0, 0);
        memcpy(cert, prefix, 7);
        p = 7;
        memcpy(cert + p, modulus, 128);
        p += 128;
        cert[p++] = 0x02;
        cert[p++] = 0x03;
        cert[p++] = 0x01;
        cert[p++] = 0x00;
        cert[p++] = 0x01;
        /* EM = 00 01 FF...FF 00 DigestInfo(SHA1) || challenge */
        memset(em, 0xff, sizeof(em));
        em[0] = 0;
        em[1] = 1;
        {
            static const unsigned char di[15] = {
                0x30, 0x21, 0x30, 0x09, 0x06, 0x05, 0x2b, 0x0e,
                0x03, 0x02, 0x1a, 0x05, 0x00, 0x04, 0x14};
            unsigned off = 128 - 15 - 20;
            em[off - 1] = 0;
            memcpy(em + off, di, 15);
            memcpy(em + off + 15, challenge, 20);
            mbedtls_mpi_read_binary(&m, em, sizeof(em));
            mbedtls_mpi_read_binary(&N, modulus, 128);
            mbedtls_mpi_lset(&E, 65537);
            mbedtls_mpi_exp_mod(&s, &m, &rsa.D, &N, 0);
            mbedtls_mpi_write_binary(&s, sig, 128);
            check(acp_signature_fits(cert, (unsigned)p, challenge, 20, sig,
                                     128) == 1,
                  "MFi RSA/SHA-1 signature fits certificate");
            challenge[0] ^= 1;
            check(acp_signature_fits(cert, (unsigned)p, challenge, 20, sig,
                                     128) == 0,
                  "MFi wrong challenge rejected");
            sig[0] ^= 1;
            check(acp_signature_fits(cert, (unsigned)p, challenge, 20, sig,
                                     128) != 1,
                  "MFi bad signature rejected");
        }
    }
    mbedtls_mpi_free(&N);
    mbedtls_mpi_free(&E);
    mbedtls_mpi_free(&D);
    mbedtls_mpi_free(&m);
    mbedtls_mpi_free(&s);
    mbedtls_rsa_free(&rsa);
}

/* ---- SRP-6a client against the server implementation ---- */

static const char N_HEX[] =
    "FFFFFFFFFFFFFFFFC90FDAA22168C234C4C6628B80DC1CD129024E088A67CC74020BBEA63B139B22514A08798E3404DDEF9519B3CD3A431B"
    "302B0A6DF25F14374FE1356D6D51C245E485B576625E7EC6F44C42E9A637ED6B0BFF5CB6F406B7EDEE386BFB5A899FA5AE9F24117C4B1FE6"
    "49286651ECE45B3DC2007CB8A163BF0598DA48361C55D39A69163FA8FD24CF5F83655D23DCA3AD961C62F356208552BB9ED529077096966D"
    "670C354E4ABC9804F1746C08CA18217C32905E462E36CE3BE39E772C180E86039B2783A2EC07A28FB5C55DF06F4C52C9DE2BCBF695581718"
    "3995497CEA956AE515D2261898FA051015728E5A8AAAC42DAD33170D04507A33A85521ABDF1CBA64ECFB850458DBEF0A8AEA71575D060C7D"
    "B3970F85A6E1E4C7ABF5AE8CDB0933D71E8C94E04A25619DCEE3D2261AD2EE6BF12FFA06D98A0864D87602733EC86A64521F2B18177B200C"
    "BBE117577A615D6C770988C0BAD946E208E24FA074E5AB3143DB5BFCE0FD108E4B82D120A93AD2CAFFFFFFFFFFFFFFFF";
#define SB 384

static void sha512_2(unsigned char out[64], const unsigned char *a, unsigned an,
                     const unsigned char *b, unsigned bn) {
    sha512_of(out, a, an, b, bn);
}

static void test_srp(void) {
    struct srp srv;
    mbedtls_mpi N, g, a, A, B, v, x, k, u, S, t, kb;
    unsigned char salt_h[64], h[64], xh[64], K[64], Kc[64], M1[64], M2[64], M2c[64];
    unsigned char ab[SB], bb[SB], nb[SB], gb[SB], sb[SB], hN[64], hg[64], hu[64], five = 5;
    unsigned sn = 0;
    unsigned char pa[SB], pb[SB];
    int r = 0, i;
    check(cp_random_init() == 0, "random init");
    check(srp_next(&srv) == 0, "SRP server starts");
    mbedtls_mpi_init(&N);
    mbedtls_mpi_init(&g);
    mbedtls_mpi_init(&a);
    mbedtls_mpi_init(&A);
    mbedtls_mpi_init(&B);
    mbedtls_mpi_init(&v);
    mbedtls_mpi_init(&x);
    mbedtls_mpi_init(&k);
    mbedtls_mpi_init(&u);
    mbedtls_mpi_init(&S);
    mbedtls_mpi_init(&t);
    mbedtls_mpi_init(&kb);
    r |= mbedtls_mpi_read_string(&N, 16, N_HEX);
    r |= mbedtls_mpi_lset(&g, 5);
    cp_random(ab, 32);
    /* client a */
    r |= mbedtls_mpi_read_binary(&a, ab, 32);
    r |= mbedtls_mpi_exp_mod(&A, &g, &a, &N, 0);
    memset(pa, 0, sizeof(pa));
    r |= mbedtls_mpi_write_binary(&A, pa, SB);
    /* x = H(salt | H(user:pass)) */
    sha512_2(salt_h, (const unsigned char *)"Pair-Setup:3939", 15, 0, 0);
    sha512_2(xh, srv.salt, sizeof(srv.salt), salt_h, 64);
    r |= mbedtls_mpi_read_binary(&x, xh, 64);
    r |= mbedtls_mpi_exp_mod(&v, &g, &x, &N, 0);
    /* k = H(N | pad(g)) */
    r |= mbedtls_mpi_write_binary(&N, nb, SB);
    r |= mbedtls_mpi_write_binary(&g, gb, SB);
    sha512_2(h, nb, SB, gb, SB);
    r |= mbedtls_mpi_read_binary(&k, h, 64);
    /* B from server */
    r |= mbedtls_mpi_read_binary(&B, srv.B, SB);
    /* u = H(pad(A) | pad(B)) */
    sha512_2(h, pa, SB, srv.B, SB);
    r |= mbedtls_mpi_read_binary(&u, h, 64);
    /* S = (B - k*v)^(a + u*x) mod N */
    r |= mbedtls_mpi_mul_mpi(&t, &k, &v);
    r |= mbedtls_mpi_sub_mpi(&t, &B, &t);
    r |= mbedtls_mpi_mod_mpi(&t, &t, &N);
    r |= mbedtls_mpi_mul_mpi(&kb, &u, &x);
    r |= mbedtls_mpi_add_mpi(&kb, &kb, &a);
    r |= mbedtls_mpi_exp_mod(&S, &t, &kb, &N, 0);
    sn = (unsigned)mbedtls_mpi_size(&S);
    r |= mbedtls_mpi_write_binary(&S, sb, sn);
    check(r == 0, "SRP client arithmetic");
    sha512_of(Kc, sb, sn, 0, 0);
    /* M1: strip leading zeros from A and B as the server does */
    {
        const unsigned char *ua = pa, *ub = srv.B;
        unsigned uan = SB, ubn = SB;
        while (uan > 1 && !*ua) { ++ua; --uan; }
        while (ubn > 1 && !*ub) { ++ub; --ubn; }
        sha512_2(hN, nb, SB, 0, 0);
        sha512_of(hg, &five, 1, 0, 0);
        for (i = 0; i < 64; ++i) hN[i] ^= hg[i];
        sha512_of(hu, (const unsigned char *)"Pair-Setup", 10, 0, 0);
        sha512_of(M1, hN, 64, hu, 64);
        // recompute M1 exactly as server: H(hN|hu|salt|ua|ub|K)
        {
            mbedtls_sha512_context c;
            mbedtls_sha512_init(&c);
            mbedtls_sha512_starts(&c, 0);
            mbedtls_sha512_update(&c, hN, 64);
            mbedtls_sha512_update(&c, hu, 64);
            mbedtls_sha512_update(&c, srv.salt, 16);
            mbedtls_sha512_update(&c, ua, uan);
            mbedtls_sha512_update(&c, ub, ubn);
            mbedtls_sha512_update(&c, Kc, 64);
            mbedtls_sha512_finish(&c, M1);
            mbedtls_sha512_free(&c);
        }
        {
            mbedtls_sha512_context c;
            mbedtls_sha512_init(&c);
            mbedtls_sha512_starts(&c, 0);
            mbedtls_sha512_update(&c, ua, uan);
            mbedtls_sha512_update(&c, M1, 64);
            mbedtls_sha512_update(&c, Kc, 64);
            mbedtls_sha512_finish(&c, M2c);
            mbedtls_sha512_free(&c);
        }
    }
    r = srp_verify(&srv, pa, SB, M1, 64, K, M2);
    check(r == 0, "SRP server verifies client proof");
    check(!memcmp(K, Kc, 64), "SRP session key matches");
    check(!memcmp(M2, M2c, 64), "SRP server proof M2 matches");
    M1[0] ^= 1;
    check(srp_verify(&srv, pa, SB, M1, 64, K, M2) != 0,
          "SRP wrong proof rejected");
    mbedtls_mpi_free(&N);
    mbedtls_mpi_free(&g);
    mbedtls_mpi_free(&a);
    mbedtls_mpi_free(&A);
    mbedtls_mpi_free(&B);
    mbedtls_mpi_free(&v);
    mbedtls_mpi_free(&x);
    mbedtls_mpi_free(&k);
    mbedtls_mpi_free(&u);
    mbedtls_mpi_free(&S);
    mbedtls_mpi_free(&t);
    mbedtls_mpi_free(&kb);
}

int main(void) {
    cpCompatInit();
    test_hash_and_aead();
    test_identity_and_aead_crypto();
    test_acp_signature();
    test_srp();
    printf("%s (%d checks)\n", g_failed ? "test_crypto: FAILED" : "test_crypto: OK",
           g_checks);
    return g_failed;
}
