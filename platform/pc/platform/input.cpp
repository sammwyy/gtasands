#include "platform/input.h"

#include "platform/pc/platform/input.h"

namespace input {

static State s;
static uint32_t pending, pressed;

void poll() {
	const uint32_t previous = s.held;
	s.held = pending;
	s.down = pressed;
	s.up = previous & ~pending;
	s.touching = (pending & TOUCH) != 0;
	s.tapped = (pressed & TOUCH) != 0;
	pressed = 0;
}

const State& get() { return s; }

void consumeEdges() {
	s.down = 0;
	s.up = 0;
}

}

extern "C" void pc_input_submit(uint32_t held, uint32_t down) {
	input::pending = held;
	input::pressed = down;
}
