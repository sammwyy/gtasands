#include "game/pad.h"

namespace pad {

static Pad s_pad;
static const Pad* s_override;
static uint32_t s_lFrames;    // frames L has been held
static bool s_lMoved;         // a direction was used while L was held (walk, not a tap)

// L doubles as walk (held with a direction) and weapon switch (a tap): the
// switch fires on release, only if the press was short and nothing moved.
static constexpr uint32_t TAP_FRAMES = 15;

void update(const input::State& in, bool driving) {
	Pad& p = s_pad;
	const bool l = in.held & input::WALK;
	const int dx = (in.held & input::RIGHT ? 1 : 0) - (in.held & input::LEFT ? 1 : 0);
	const int dy = (in.held & input::UP ? 1 : 0) - (in.held & input::DOWN ? 1 : 0);
	p.walkLR = (int16_t)(dx * 128);
	p.walkUD = (int16_t)(dy * 128);

	p.nextWeaponJustDown = false;
	if (l) {
		s_lFrames++;
		if (!driving && (dx || dy)) s_lMoved = true;
	} else {
		if (s_lFrames && s_lFrames <= TAP_FRAMES && !s_lMoved) p.nextWeaponJustDown = true;
		s_lFrames = 0;
		s_lMoved = false;
	}
	p.pedWalk = l && (dx || dy);

	p.sprint = in.held & input::SECONDARY;
	p.sprintJustDown = in.down & input::SECONDARY;
	p.jumpJustDown = in.down & input::JUMP;
	p.attack = in.held & input::PRIMARY;
	p.attackJustDown = in.down & input::PRIMARY;
	p.target = in.held & input::AIM;
	p.enterExitJustDown = in.down & input::INTERACT;
}

const Pad& get() { return s_override ? *s_override : s_pad; }
const Pad& raw() { return s_pad; }
bool hornHeld() { return s_lFrames > TAP_FRAMES; }
void setOverride(const Pad* p) { s_override = p; }

void consumeEdges() {
	s_pad.sprintJustDown = s_pad.jumpJustDown = s_pad.attackJustDown = false;
	s_pad.enterExitJustDown = s_pad.nextWeaponJustDown = false;
}

}
