#pragma once

#include <stdint.h>

namespace save {

// Logical progress record; each backend owns its persistence format and path.
struct Progress {
	uint8_t missionsPassed;
	int32_t money;
};

enum class ReadStatus { MISSING, INVALID, OK };
ReadStatus read(Progress& out);
bool write(const Progress& progress);

}
