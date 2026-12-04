#pragma once

#include <stdint.h>

namespace sa_hash {

inline uint32_t fnv1a(const char* s) {
	uint32_t h = 0x811C9DC5u;
	for (; *s; s++) {
		uint8_t c = (uint8_t)*s;
		if (c >= 'A' && c <= 'Z') c += 32;
		h = (h ^ c) * 0x01000193u;
	}
	return h;
}

}
