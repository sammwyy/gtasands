#pragma once

#include "game/pedmove_core.h"

namespace pedmove {

enum Phase : uint8_t { PH_IDLE, PH_START, PH_MOVE, PH_STOP };
enum Slot : uint8_t { W_IDLE, W_WALK, W_RUN, W_SPRINT, W_START, W_STOP, W_TIRED, W_COUNT };

inline void approach(float& v, float target, float step) {
	if (v < target) v = v + step < target ? v + step : target;
	else if (v > target) v = v - step > target ? v - step : target;
}

}
