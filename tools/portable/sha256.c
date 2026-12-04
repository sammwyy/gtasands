#include "sha256.h"

#include <string.h>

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

static uint32_t rotate(uint32_t value, unsigned bits) {
    return value >> bits | value << (32 - bits);
}

static uint32_t load(const unsigned char *p) {
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 |
           (uint32_t)p[2] << 8 | p[3];
}

static void transform(sha256_state *state, const unsigned char *block) {
    uint32_t words[64];
    for (int i = 0; i < 16; i++) words[i] = load(block + i * 4);
    for (int i = 16; i < 64; i++) {
        uint32_t x = words[i - 15], y = words[i - 2];
        words[i] = words[i - 16] + (rotate(x, 7) ^ rotate(x, 18) ^ (x >> 3)) +
                   words[i - 7] + (rotate(y, 17) ^ rotate(y, 19) ^ (y >> 10));
    }
    uint32_t a = state->state[0], b = state->state[1];
    uint32_t c = state->state[2], d = state->state[3];
    uint32_t e = state->state[4], f = state->state[5];
    uint32_t g = state->state[6], h = state->state[7];
    for (int i = 0; i < 64; i++) {
        uint32_t sigma1 = rotate(e, 6) ^ rotate(e, 11) ^ rotate(e, 25);
        uint32_t choice = (e & f) ^ (~e & g);
        uint32_t temp1 = h + sigma1 + choice + constants[i] + words[i];
        uint32_t sigma0 = rotate(a, 2) ^ rotate(a, 13) ^ rotate(a, 22);
        uint32_t majority = (a & b) ^ (a & c) ^ (b & c);
        uint32_t temp2 = sigma0 + majority;
        h = g; g = f; f = e; e = d + temp1; d = c; c = b;
        b = a; a = temp1 + temp2;
    }
    state->state[0] += a; state->state[1] += b;
    state->state[2] += c; state->state[3] += d;
    state->state[4] += e; state->state[5] += f;
    state->state[6] += g; state->state[7] += h;
}

void sha256_init(sha256_state *state) {
    *state = (sha256_state){.state = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                      0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19}};
}

void sha256_update(sha256_state *state, const void *bytes, size_t length) {
    const unsigned char *p = bytes;
    state->length += length;
    while (length) {
        size_t amount = sizeof state->block - state->used;
        if (amount > length) amount = length;
        memcpy(state->block + state->used, p, amount);
        state->used += amount;
        p += amount;
        length -= amount;
        if (state->used == sizeof state->block) {
            transform(state, state->block);
            state->used = 0;
        }
    }
}

void sha256_final(sha256_state *state, unsigned char digest[32]) {
    uint64_t bit_count = state->length * 8;
    const unsigned char one = 0x80, zero = 0;
    sha256_update(state, &one, 1);
    while (state->used != 56) sha256_update(state, &zero, 1);
    unsigned char size[8];
    for (int i = 0; i < 8; i++) size[7 - i] = (unsigned char)(bit_count >> (i * 8));
    sha256_update(state, size, sizeof size);
    for (int i = 0; i < 8; i++)
        for (int j = 0; j < 4; j++)
            digest[i * 4 + j] = (unsigned char)(state->state[i] >> (24 - j * 8));
}
