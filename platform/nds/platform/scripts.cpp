#include "platform/scripts.h"

#include <stdint.h>
#include <stdio.h>
#include <string.h>

namespace scripts {

static bool contains(FILE* file, uint32_t offset, const char* name) {
	uint8_t op[11];
	return fseek(file, offset, SEEK_SET) == 0 && fread(op, 1, sizeof op, file) == sizeof op &&
	       op[0] == 0xa4 && op[1] == 0x03 && op[2] == 9 &&
	       !strncmp((const char*)op + 3, name, 8);
}

bool hasPrologue() {
	FILE* file = fopen("game:/data/script/main.scm", "rb");
	if (!file) return false;
	uint8_t chunk[24];
	bool ok = fread(chunk, 1, 8, file) == 8 &&
	          chunk[0] == 2 && chunk[1] == 0 && chunk[2] == 1 && chunk[7] == 's';
	uint32_t pos = 0;
	for (int i = 0; ok && i < 2; i++) {
		pos = (uint32_t)chunk[3] | (uint32_t)chunk[4] << 8 |
		      (uint32_t)chunk[5] << 16 | (uint32_t)chunk[6] << 24;
		ok = fseek(file, pos, SEEK_SET) == 0 && fread(chunk, 1, 8, file) == 8 &&
		     chunk[0] == 2 && chunk[1] == 0 && chunk[2] == 1 && chunk[7] == i;
	}
	if (ok) {
		ok = fread(chunk + 8, 1, sizeof chunk - 8, file) == sizeof chunk - 8 &&
		     chunk[7] == 1 && chunk[16] >= 12;
	}
	uint32_t offsets[12];
	if (ok) ok = fread(offsets, sizeof offsets, 1, file) == 1 &&
	             contains(file, offsets[2], "INTRO") &&
	             contains(file, offsets[11], "INTRO1");
	fclose(file);
	return ok;
}

}
