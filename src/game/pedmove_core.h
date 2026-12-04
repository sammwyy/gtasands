#pragma once

#include <stdint.h>

namespace pedmove {

enum MoveState : uint8_t { PEDMOVE_NONE, PEDMOVE_WALK, PEDMOVE_RUN, PEDMOVE_SPRINT };

struct State {
	float moveBlend;
	float prevBlend;
	MoveState moveState;
	uint8_t phase;
	bool stopR, restartStart, restartStop;
	float w[7];
};

struct Input {
	float walkLR, walkUD;     // pad stick, -128..128
	bool pedWalk;
	bool allowed;
	float camYaw;
};

void reset(State& s);
bool control(State& s, const Input& in, float timestep, float& aimHeading);
void turn(float& heading, float target, float dt, bool aiming);
void suspend(State& s);
void resume(State& s, bool moving);

enum Cycle { CYCLE_WALK, CYCLE_RUN, CYCLE_SPRINT };
float cycleWeight(const State& s, Cycle c);
Cycle dominantCycle(const State& s);
const char* phaseName(const State& s);
bool isRunning(const State& s);
bool isSprinting(const State& s);

}
