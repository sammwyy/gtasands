#pragma once

#include <stdint.h>

namespace save {

constexpr int MAX_SLOTS = 8;           // Pause-menu slots 1..8 (slot 0 = autosave)
constexpr int NUM_WEAPON_SLOTS = 13;
constexpr int MAX_SAVED_GLOBALS = 256; // Non-zero SCM global (byteOffset, value) deltas

struct ScmGlobalDelta {
	uint16_t offset;
	int32_t value;
};

// Logical progress + full player/inventory/SCM snapshot; backend owns wire codec & path.
struct Progress {
	uint8_t missionsPassed;
	int32_t money;
	bool hasState;
	float x, y, z, heading;
	uint8_t area;
	uint8_t clockH, clockM, clockDay, clockMonth;
	uint16_t health, armour;
	uint8_t wantedLevel;
	uint8_t equippedSlot;
	int16_t outsideEntry;
	uint8_t entryOn[64];
	uint8_t entryOff[64];
	int16_t weaponType[NUM_WEAPON_SLOTS];
	int16_t weaponAmmo[NUM_WEAPON_SLOTS];
	uint16_t numGlobals;
	ScmGlobalDelta globals[MAX_SAVED_GLOBALS];
};

enum class ReadStatus { MISSING, INVALID, OK };
ReadStatus read(Progress& out, int slot = 0);
bool write(const Progress& progress, int slot = 0);
bool removeSlot(int slot);
bool slotFilled(int slot);
bool slotSummary(int slot, char* buf, int cap);

}
