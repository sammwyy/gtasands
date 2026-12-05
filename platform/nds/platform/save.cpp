#include "platform/save.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace save {

static constexpr uint32_t MAGIC = 0x53494d47; // 'GMIS'
static constexpr uint16_t VERSION_V2 = 2;
static constexpr uint16_t VERSION_V3 = 3;

// Legacy v2 wire layout (16 bytes, backwards-compatible read)
struct RecordV2 {
	uint32_t magic;
	uint16_t version;
	uint8_t passed, reserved;
	int32_t money;
	uint32_t check;
};
static_assert(sizeof(RecordV2) == 16);

// v3 wire layout (64 bytes, CRC32 checksum over bytes 0..59)
struct RecordV3 {
	uint32_t magic;
	uint16_t version;
	uint8_t passed, flags; // flags bit 0 = hasState
	int32_t money;
	float x, y, z, heading;
	uint8_t area, clockH, clockM, clockDay;
	uint8_t clockMonth, pad[3];
	uint16_t health, armour;
	int16_t weaponType, weaponAmmo;
	uint32_t reserved[4];
	uint32_t crc;
};
static_assert(sizeof(RecordV3) == 64);

static uint32_t checksumV2(const RecordV2& r) {
	return r.magic ^ ((uint32_t)r.version << 16 | (uint32_t)r.passed << 8 | r.reserved) ^
	       (uint32_t)r.money ^ 0xa62b317du;
}

static uint32_t crc32(const void* data, size_t len) {
	const uint8_t* p = (const uint8_t*)data;
	uint32_t c = 0xFFFFFFFFu;
	for (size_t i = 0; i < len; i++) {
		c ^= p[i];
		for (int b = 0; b < 8; b++) c = (c >> 1) ^ (0xEDB88320u & -(c & 1u));
	}
	return ~c;
}

static FILE* open(const char* mode) {
	FILE* file = fopen("sd:/gtasads_missions.dat", mode);
	if (!file) file = fopen("fat:/gtasads_missions.dat", mode);
	return file;
}

ReadStatus read(Progress& out) {
	FILE* file = open("rb");
	if (!file) return ReadStatus::MISSING;
	uint8_t buf[sizeof(RecordV3) + 1];
	const size_t n = fread(buf, 1, sizeof buf, file);
	fclose(file);
	out = {};

	if (n == sizeof(RecordV2)) {
		RecordV2 r{};
		memcpy(&r, buf, sizeof r);
		if (r.magic != MAGIC || r.version != VERSION_V2 || r.passed > 2 ||
		    r.reserved != 0 || r.money < 0 || r.money > 99999999 || r.check != checksumV2(r))
			return ReadStatus::INVALID;
		out.missionsPassed = r.passed;
		out.money = r.money;
		return ReadStatus::OK;
	}
	if (n == sizeof(RecordV3)) {
		RecordV3 r{};
		memcpy(&r, buf, sizeof r);
		if (r.magic != MAGIC || r.version != VERSION_V3 || r.passed > 2 ||
		    r.money < 0 || r.money > 99999999 || r.area > 18 ||
		    r.clockH >= 24 || r.clockM >= 60 ||
		    r.crc != crc32(&r, sizeof(RecordV3) - sizeof(uint32_t)))
			return ReadStatus::INVALID;
		out.missionsPassed = r.passed;
		out.money = r.money;
		out.hasState = (r.flags & 1u) != 0 && isfinite(r.x) && isfinite(r.y) &&
		               isfinite(r.z) && isfinite(r.heading) &&
		               fabsf(r.x) < 4000.0f && fabsf(r.y) < 4000.0f && fabsf(r.z) < 2000.0f;
		out.x = r.x; out.y = r.y; out.z = r.z; out.heading = r.heading;
		out.area = r.area;
		out.clockH = r.clockH; out.clockM = r.clockM;
		out.clockDay = r.clockDay ? r.clockDay : 1;
		out.clockMonth = r.clockMonth ? r.clockMonth : 1;
		out.health = r.health ? r.health : 100;
		out.armour = r.armour;
		out.weaponType = r.weaponType;
		out.weaponAmmo = r.weaponAmmo;
		return ReadStatus::OK;
	}
	return ReadStatus::INVALID;
}

bool write(const Progress& progress) {
	RecordV3 r{};
	r.magic = MAGIC;
	r.version = VERSION_V3;
	r.passed = progress.missionsPassed;
	r.flags = progress.hasState ? 1u : 0u;
	r.money = progress.money;
	r.x = progress.x; r.y = progress.y; r.z = progress.z; r.heading = progress.heading;
	r.area = progress.area;
	r.clockH = progress.clockH < 24 ? progress.clockH : 12;
	r.clockM = progress.clockM < 60 ? progress.clockM : 0;
	r.clockDay = progress.clockDay ? progress.clockDay : 1;
	r.clockMonth = progress.clockMonth ? progress.clockMonth : 1;
	r.health = progress.health;
	r.armour = progress.armour;
	r.weaponType = progress.weaponType;
	r.weaponAmmo = progress.weaponAmmo;
	r.crc = crc32(&r, sizeof(RecordV3) - sizeof(uint32_t));
	FILE* file = open("wb");
	if (!file) return false;
	const bool ok = fwrite(&r, sizeof r, 1, file) == 1 && fflush(file) == 0;
	fclose(file);
	return ok;
}

}
