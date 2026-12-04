#include "game/pedmove_internal.h"

#include "backend/math.h"
#include "game/trig.h"

namespace pedmove {

// PlayerControlZelda stick response and turn limits, shared by both runtimes.
static constexpr float STICK_TO_BLEND = 1.0f / 60.0f;
static constexpr float BLEND_RATE = 0.07f;
static constexpr float BLEND_MAX = 2.0f;
static constexpr float TURN_RATE = 10.5f;
static constexpr float TURN_RATE_AIM = 12.0f;

static float wrap(float a) {
	while (a > 3.14159265f) a -= 6.2831853f;
	while (a < -3.14159265f) a += 6.2831853f;
	return a;
}

void reset(State& s) {
	s = {};
	s.w[W_IDLE] = 1.0f;
}

bool control(State& s, const Input& in, float timestep, float& aimHeading) {
	s.prevBlend = s.moveBlend;
	float target = in.allowed && (in.walkLR != 0.0f || in.walkUD != 0.0f)
	                   ? math_backend::squareRoot(in.walkLR * in.walkLR + in.walkUD * in.walkUD) *
	                     STICK_TO_BLEND : 0.0f;
	if (in.pedWalk && target > 1.0f) target = 1.0f;
	if (target <= 0.0f) {
		s.moveBlend = 0.0f;
		s.moveState = PEDMOVE_NONE;
		return false;
	}
	if (target > BLEND_MAX) target = BLEND_MAX;
	const float ix = in.walkLR / 128.0f, iy = in.walkUD / 128.0f;
	float sy, cy;
	trig::sincos(in.camYaw, sy, cy);
	const float dx = -sy * iy + cy * ix;
	const float dy = cy * iy + sy * ix;
	aimHeading = trig::atan2(-dx, dy);
	approach(s.moveBlend, target, BLEND_RATE * timestep);
	s.moveState = s.moveBlend > 1.0f ? PEDMOVE_RUN : PEDMOVE_WALK;
	return true;
}

void turn(float& heading, float target, float dt, bool aiming) {
	float d = wrap(target - heading);
	const float maxTurn = (aiming ? TURN_RATE_AIM : TURN_RATE) * dt;
	if (d > maxTurn) d = maxTurn;
	if (d < -maxTurn) d = -maxTurn;
	heading = wrap(heading + d);
}

void suspend(State& s) {
	s.phase = PH_IDLE;
	for (float& w : s.w) w = 0.0f;
}

void resume(State& s, bool moving) {
	for (float& w : s.w) w = 0.0f;
	s.phase = moving && s.moveBlend > 0.0f ? PH_MOVE : PH_IDLE;
}

float cycleWeight(const State& s, Cycle c) { return s.w[W_WALK + c]; }

Cycle dominantCycle(const State& s) {
	Cycle best = CYCLE_WALK;
	for (int c = CYCLE_RUN; c <= CYCLE_SPRINT; c++)
		if (s.w[W_WALK + c] > s.w[W_WALK + best]) best = (Cycle)c;
	return best;
}

const char* phaseName(const State& s) {
	static const char* const k[] = { "idle", "start", "move", "stop" };
	return s.phase < 4 ? k[s.phase] : "?";
}

bool isRunning(const State& s) {
	return s.phase == PH_MOVE && s.w[W_RUN] > s.w[W_SPRINT] && s.w[W_RUN] > 0.4f;
}

bool isSprinting(const State& s) { return s.w[W_SPRINT] > 0.5f; }

}
