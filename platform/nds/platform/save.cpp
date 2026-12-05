#include "platform/save.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

namespace save {

static constexpr uint32_t MAGIC = 0x53494d47; // 'GMIS'
static constexpr uint16_t VERSION_V2 = 2;
static constexpr uint16_t VERSION_V3 = 3;
static constexpr uint16_t VERSION_V4 = 4;

struct RecordV2 {
	uint32_t magic;
	uint16_t version;
	uint8_t passed, reserved;
	int32_t money;
	uint32_t check;
};
static_assert(sizeof(RecordV2) == 16);

struct RecordV3 {
	uint32_t magic;
	uint16_t version;
	uint8_t passed, flags;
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

struct WireGlobal {
	uint16_t offset;
	uint16_t pad;
	int32_t value;
};
static_assert(sizeof(WireGlobal) == 8);

struct RecordV4 {
	uint32_t magic;
	uint16_t version;
	uint8_t passed, flags; // flags bit 0 = hasState
	int32_t money;
	float x, y, z, heading;
	uint8_t area, clockH, clockM, clockDay;
	uint8_t clockMonth, wantedLevel, equippedSlot, pad0;
	uint16_t health, armour;
	int16_t outsideEntry;
	uint16_t pad2;
	uint8_t entryOn[64];
	uint8_t entryOff[64];
	int16_t weaponType[NUM_WEAPON_SLOTS];
	int16_t weaponAmmo[NUM_WEAPON_SLOTS];
	uint16_t numGlobals;
	uint16_t pad1;
	WireGlobal globals[MAX_SAVED_GLOBALS];
	uint32_t crc;
};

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

static FILE* openSlot(int slot, const char* mode) {
	char p1[48], p2[48];
	if (slot <= 0) {
		snprintf(p1, sizeof p1, "sd:/gtasads_missions.dat");
		snprintf(p2, sizeof p2, "fat:/gtasads_missions.dat");
	} else {
		if (slot > MAX_SLOTS) return nullptr;
		snprintf(p1, sizeof p1, "sd:/gtasads_slot%d.dat", slot);
		snprintf(p2, sizeof p2, "fat:/gtasads_slot%d.dat", slot);
	}
	FILE* file = fopen(p1, mode);
	if (!file) file = fopen(p2, mode);
	return file;
}

ReadStatus read(Progress& out, int slot) {
	FILE* file = openSlot(slot, "rb");
	if (!file) return ReadStatus::MISSING;
	uint8_t buf[sizeof(RecordV4) + 1];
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
		if (r.weaponType > 0 && r.weaponAmmo > 0) {
			out.weaponType[2] = r.weaponType;
			out.weaponAmmo[2] = r.weaponAmmo;
			out.equippedSlot = 2;
		}
		return ReadStatus::OK;
	}
	if (n == sizeof(RecordV4)) {
		RecordV4 r{};
		memcpy(&r, buf, sizeof r);
		if (r.magic != MAGIC || r.version != VERSION_V4 || r.passed > 150 ||
		    r.money < 0 || r.money > 99999999 || r.area > 18 ||
		    r.clockH >= 24 || r.clockM >= 60 || r.numGlobals > MAX_SAVED_GLOBALS ||
		    r.crc != crc32(&r, sizeof(RecordV4) - sizeof(uint32_t)))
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
		out.wantedLevel = r.wantedLevel <= 6 ? r.wantedLevel : 0;
		out.equippedSlot = r.equippedSlot < NUM_WEAPON_SLOTS ? r.equippedSlot : 0;
		out.health = r.health ? r.health : 100;
		out.armour = r.armour;
		out.outsideEntry = r.outsideEntry;
		memcpy(out.entryOn, r.entryOn, 64);
		memcpy(out.entryOff, r.entryOff, 64);
		memcpy(out.weaponType, r.weaponType, sizeof out.weaponType);
		memcpy(out.weaponAmmo, r.weaponAmmo, sizeof out.weaponAmmo);
		out.numGlobals = r.numGlobals;
		for (uint16_t i = 0; i < r.numGlobals; i++) {
			out.globals[i].offset = r.globals[i].offset;
			out.globals[i].value = r.globals[i].value;
		}
		return ReadStatus::OK;
	}
	return ReadStatus::INVALID;
}

bool write(const Progress& progress, int slot) {
	RecordV4 r{};
	r.magic = MAGIC;
	r.version = VERSION_V4;
	r.passed = progress.missionsPassed;
	r.flags = progress.hasState ? 1u : 0u;
	r.money = progress.money;
	r.x = progress.x; r.y = progress.y; r.z = progress.z; r.heading = progress.heading;
	r.area = progress.area;
	r.clockH = progress.clockH < 24 ? progress.clockH : 12;
	r.clockM = progress.clockM < 60 ? progress.clockM : 0;
	r.clockDay = progress.clockDay ? progress.clockDay : 1;
	r.clockMonth = progress.clockMonth ? progress.clockMonth : 1;
	r.wantedLevel = progress.wantedLevel <= 6 ? progress.wantedLevel : 0;
	r.equippedSlot = progress.equippedSlot < NUM_WEAPON_SLOTS ? progress.equippedSlot : 0;
	r.health = progress.health;
	r.armour = progress.armour;
	r.outsideEntry = progress.outsideEntry;
	memcpy(r.entryOn, progress.entryOn, 64);
	memcpy(r.entryOff, progress.entryOff, 64);
	memcpy(r.weaponType, progress.weaponType, sizeof r.weaponType);
	memcpy(r.weaponAmmo, progress.weaponAmmo, sizeof r.weaponAmmo);
	const uint16_t ng = progress.numGlobals < MAX_SAVED_GLOBALS ? progress.numGlobals : (uint16_t)MAX_SAVED_GLOBALS;
	r.numGlobals = ng;
	for (uint16_t i = 0; i < ng; i++) {
		r.globals[i].offset = progress.globals[i].offset;
		r.globals[i].value = progress.globals[i].value;
	}
	r.crc = crc32(&r, sizeof(RecordV4) - sizeof(uint32_t));
	FILE* file = openSlot(slot, "wb");
	if (!file) return false;
	const bool ok = fwrite(&r, sizeof r, 1, file) == 1 && fflush(file) == 0;
	fclose(file);
	return ok;
}

bool removeSlot(int slot) {
	if (slot < 1 || slot > MAX_SLOTS) return false;
	char p1[48], p2[48];
	snprintf(p1, sizeof p1, "sd:/gtasads_slot%d.dat", slot);
	snprintf(p2, sizeof p2, "fat:/gtasads_slot%d.dat", slot);
	const bool r1 = remove(p1) == 0;
	const bool r2 = remove(p2) == 0;
	return r1 || r2;
}

bool slotFilled(int slot) {
	Progress p{};
	return read(p, slot) == ReadStatus::OK;
}

bool slotSummary(int slot, char* buf, int cap) {
	Progress p{};
	if (read(p, slot) != ReadStatus::OK) return false;
	snprintf(buf, (size_t)cap, "SLOT %d  $%ld  %02u:%02u",
	         slot, (long)p.money, (unsigned)p.clockH, (unsigned)p.clockM);
	return true;
}

}
