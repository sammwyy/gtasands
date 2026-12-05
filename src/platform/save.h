#pragma once

#include <stdint.h>

namespace save {

// Logical progress + player state snapshot; each backend owns its wire codec and path.
struct Progress {
	uint8_t missionsPassed;
	int32_t money;
	bool hasState;
	float x, y, z, heading;
	uint8_t area;
	uint8_t clockH, clockM, clockDay, clockMonth;
	uint16_t health, armour;
	int16_t weaponType, weaponAmmo;
};

enum class ReadStatus { MISSING, INVALID, OK };
ReadStatus read(Progress& out);
bool write(const Progress& progress);

}
