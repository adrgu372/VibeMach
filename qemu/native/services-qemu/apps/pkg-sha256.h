#ifndef VIBE_PKG_SHA256_H
#define VIBE_PKG_SHA256_H

#include <stddef.h>
#include <stdint.h>
#include "vibe/libc.h"

/* SHA-256 compression and padding, FIPS 180-4 sections 4–6. */
struct pkg_sha256 {
    uint32_t state[8];
    uint64_t bytes;
    uint8_t block[64];
};

static inline uint32_t pkg_sha_rotr(uint32_t value, unsigned shift) {
    return (value >> shift) | (value << (32 - shift));
}

static void pkg_sha_block(struct pkg_sha256 *hash) {
    static const uint32_t constants[64] = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2
    };
    uint32_t words[64];
    for (unsigned i = 0; i < 16; i++) {
        const uint8_t *p = hash->block + 4 * i;
        words[i] = (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
    }
    for (unsigned i = 16; i < 64; i++) {
        uint32_t x = words[i - 15], y = words[i - 2];
        uint32_t sigma0 = pkg_sha_rotr(x, 7) ^ pkg_sha_rotr(x, 18) ^ (x >> 3);
        uint32_t sigma1 = pkg_sha_rotr(y, 17) ^ pkg_sha_rotr(y, 19) ^ (y >> 10);
        words[i] = words[i - 16] + sigma0 + words[i - 7] + sigma1;
    }
    uint32_t a = hash->state[0], b = hash->state[1], c = hash->state[2], d = hash->state[3];
    uint32_t e = hash->state[4], f = hash->state[5], g = hash->state[6], h = hash->state[7];
    for (unsigned i = 0; i < 64; i++) {
        uint32_t choose = (e & f) ^ (~e & g), majority = (a & b) ^ (a & c) ^ (b & c);
        uint32_t sigma0 = pkg_sha_rotr(a, 2) ^ pkg_sha_rotr(a, 13) ^ pkg_sha_rotr(a, 22);
        uint32_t sigma1 = pkg_sha_rotr(e, 6) ^ pkg_sha_rotr(e, 11) ^ pkg_sha_rotr(e, 25);
        uint32_t carry = h + sigma1 + choose + constants[i] + words[i];
        h = g; g = f; f = e; e = d + carry;
        d = c; c = b; b = a; a = carry + sigma0 + majority;
    }
    uint32_t end[8] = {a, b, c, d, e, f, g, h};
    for (unsigned i = 0; i < 8; i++) hash->state[i] += end[i];
}

static inline void pkg_sha_init(struct pkg_sha256 *hash) {
    *hash = (struct pkg_sha256){.state = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                          0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19}};
}

static inline void pkg_sha_add(struct pkg_sha256 *hash, const void *input, size_t count) {
    const uint8_t *data = input;
    while (count) {
        unsigned offset = (unsigned)(hash->bytes % 64);
        size_t span = 64 - offset;
        if (span > count) span = count;
        memcpy(hash->block + offset, data, span);
        hash->bytes += span;
        if (offset + span == 64) pkg_sha_block(hash);
        data += span;
        count -= span;
    }
}

static inline void pkg_sha_finish(struct pkg_sha256 *hash, uint8_t digest[32]) {
    uint64_t bits = hash->bytes * 8;
    uint8_t padding[64] = {0x80}, length[8];
    unsigned offset = (unsigned)(hash->bytes % 64);
    pkg_sha_add(hash, padding, offset < 56 ? 56 - offset : 120 - offset);
    for (unsigned i = 0; i < 8; i++) length[7 - i] = (uint8_t)(bits >> (i * 8));
    pkg_sha_add(hash, length, sizeof(length));
    for (unsigned i = 0; i < 8; i++)
        for (unsigned j = 0; j < 4; j++) digest[i * 4 + j] = (uint8_t)(hash->state[i] >> (24 - j * 8));
}

#endif
