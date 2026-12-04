#ifndef GTASADS_SHA256_H
#define GTASADS_SHA256_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t state[8];
    uint64_t length;
    unsigned char block[64];
    size_t used;
} sha256_state;

void sha256_init(sha256_state *state);
void sha256_update(sha256_state *state, const void *bytes, size_t length);
void sha256_final(sha256_state *state, unsigned char digest[32]);

#endif
