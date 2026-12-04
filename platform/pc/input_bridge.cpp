#include "platform/pc/input_bridge.h"

#include "game/pad.h"
#include "game/pedmove_core.h"
#include "game/trig.h"
#include "platform/pc/platform/input.h"

extern "C" void pc_actions_update(uint32_t held, uint32_t pressed, float camera_yaw,
                                   float dt, pc_actions *actions) {
	static pedmove::State motion;
	static float heading;
	static bool initialized;
	if (!initialized) {
		pedmove::reset(motion);
		initialized = true;
	}
	pc_input_submit(held, pressed);
	input::poll();
	pad::update(input::get());
	const pad::Pad& p = pad::get();
	if (dt > 0.1f) dt = 0.1f;
	float target = heading;
	const pedmove::Input movement = {(float)p.walkLR, (float)p.walkUD,
	                                 p.pedWalk, true, camera_yaw};
	const bool moving = pedmove::control(motion, movement, dt * 30.0f, target);
	if (moving) pedmove::turn(heading, target, dt, false);
	float sine, cosine;
	trig::sincos(heading, sine, cosine);
	const float blend = motion.moveBlend * 0.5f;
	actions->world_x = moving ? -sine * blend : 0.0f;
	actions->world_y = moving ? cosine * blend : 0.0f;
	actions->walk = p.pedWalk;
	actions->sprint = p.sprint;
	actions->jump = p.jumpJustDown;
	actions->attack = p.attack;
	actions->aim = p.target;
	actions->interact = p.enterExitJustDown;
	pad::consumeEdges();
}
