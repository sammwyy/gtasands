#include "platform/save.h"

#include <stdio.h>

namespace save {

static constexpr uint32_t MAGIC = 0x53494d47;
static constexpr uint16_t VERSION = 2;

// SD save version 2; keep the wire layout here, not in gameplay.
struct Record {
	uint32_t magic;
	uint16_t version;
	uint8_t passed, reserved;
	int32_t money;
	uint32_t check;
};
static_assert(sizeof(Record) == 16);

static uint32_t checksum(const Record& r) {
	return r.magic ^ ((uint32_t)r.version << 16 | (uint32_t)r.passed << 8 | r.reserved) ^
	       (uint32_t)r.money ^ 0xa62b317du;
}

static FILE* open(const char* mode) {
	FILE* file = fopen("sd:/gtasads_missions.dat", mode);
	if (!file) file = fopen("fat:/gtasads_missions.dat", mode);
	return file;
}

ReadStatus read(Progress& out) {
	FILE* file = open("rb");
	if (!file) return ReadStatus::MISSING;
	Record r{};
	const bool valid = fread(&r, sizeof r, 1, file) == 1 && fgetc(file) == EOF &&
	                   r.magic == MAGIC && r.version == VERSION && r.passed <= 2 &&
	                   r.reserved == 0 && r.money >= 0 && r.money <= 99999999 &&
	                   r.check == checksum(r);
	fclose(file);
	if (!valid) return ReadStatus::INVALID;
	out = { r.passed, r.money };
	return ReadStatus::OK;
}

bool write(const Progress& progress) {
	Record r{ MAGIC, VERSION, progress.missionsPassed, 0, progress.money, 0 };
	r.check = checksum(r);
	FILE* file = open("wb");
	if (!file) return false;
	const bool ok = fwrite(&r, sizeof r, 1, file) == 1 && fflush(file) == 0;
	fclose(file);
	return ok;
}

}
