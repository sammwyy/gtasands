#pragma once

#include "engine/types.h"
#include "engine/input_bits.h"

namespace input {

// Logical actions; the NDS backend maps them to its hardware key mask.
enum Button : u32 {
	PRIMARY = SA_INPUT_PRIMARY, SECONDARY = SA_INPUT_SECONDARY,
	SCREEN = SA_INPUT_SCREEN, PAUSE = SA_INPUT_PAUSE,
	RIGHT = SA_INPUT_RIGHT, LEFT = SA_INPUT_LEFT,
	UP = SA_INPUT_UP, DOWN = SA_INPUT_DOWN,
	AIM = SA_INPUT_AIM, WALK = SA_INPUT_WALK,
	JUMP = SA_INPUT_JUMP, INTERACT = SA_INPUT_INTERACT,
	TOUCH = SA_INPUT_TOUCH
};

struct State {
	u32 held, down, up;
	bool touching;
	bool tapped;          // touch went down this frame (survives consumeEdges, for UI)
	int touchX, touchY;
};

void poll();
const State& get();
// Clears this frame's down/up edges (fixed-step loops: edges fire once).
void consumeEdges();
#ifdef GTASADS_DEBUG
// Headless tests: these keys read as held (edges included) until changed.
void debugHold(u32 keys);
#endif

}
