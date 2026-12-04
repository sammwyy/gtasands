#include "game/pedmove.h"
#include "game/pedmove_internal.h"

namespace pedmove {

// Clip weights chase their target at 8/s (~0.12 s crossfades).
static constexpr float WEIGHT_RATE = 8.0f;

static float phaseOr(const PoseApi& api, const char* name, float fallback) {
	const float p = api.phase(name);
	return p >= 0.0f ? p : fallback;
}

void setRealMoveAnim(State& s, const cj::Motion& mo, bool sprinting, bool tired, float dt, const PoseApi& api) {
	const bool moving = s.moveBlend > 0.0f;
	if (sprinting && moving) s.moveState = PEDMOVE_SPRINT;

	// phase machine: walk_start out of idle, run_stop(R) when a run is let go
	if (moving) {
		if (s.phase == PH_IDLE || s.phase == PH_STOP) {
			if (sprinting) s.phase = PH_MOVE;
			else { s.phase = PH_START; s.restartStart = true; }
		} else if (s.phase == PH_START && (sprinting || api.ended(mo.start) || api.phase(mo.start) < 0.0f)) {
			s.phase = PH_MOVE;
		}
	} else if (s.phase == PH_MOVE || s.phase == PH_START) {
		if (s.phase == PH_MOVE && s.prevBlend > 1.0f) {
			// which foot is down: the dominant cycle's phase picks run_stop
			// (left foot, < 0.5) or run_stopR, as SetRealMoveAnim does
			float ph = phaseOr(api, mo.run, -1.0f);
			if (s.w[W_SPRINT] >= s.w[W_RUN] && s.w[W_SPRINT] >= s.w[W_WALK]) ph = phaseOr(api, mo.sprint, ph);
			else if (s.w[W_WALK] >= s.w[W_RUN]) ph = phaseOr(api, mo.walk, ph);
			if (ph < 0.0f) ph = phaseOr(api, mo.start, 0.0f);
			s.stopR = ph >= 0.5f;
			s.phase = PH_STOP;
			s.restartStop = true;
		} else {
			s.phase = PH_IDLE;   // walks just settle into idle
		}
	} else if (s.phase == PH_STOP) {
		const char* sn = s.stopR ? mo.stopR : mo.stop;
		if (api.ended(sn) || api.phase(sn) < 0.0f) s.phase = PH_IDLE;
	}

	// targets: idle<->walk over blend 0..1, walk<->run over 1..2, sprint alone
	float t[W_COUNT] = {};
	switch (s.phase) {
	case PH_IDLE: t[tired ? W_TIRED : W_IDLE] = 1.0f; break;
	case PH_START: t[W_START] = 1.0f; break;
	case PH_MOVE:
		if (sprinting) t[W_SPRINT] = 1.0f;
		else if (s.moveBlend <= 1.0f) { t[W_WALK] = s.moveBlend; t[W_IDLE] = 1.0f - s.moveBlend; }
		else { t[W_WALK] = 2.0f - s.moveBlend; t[W_RUN] = s.moveBlend - 1.0f; }
		break;
	default: t[W_STOP] = 1.0f; break;
	}
	for (int i = 0; i < W_COUNT; i++) approach(s.w[i], t[i], WEIGHT_RATE * dt);

	// The three cycles share one foot phase: the heaviest leads and the
	// others are kept on its phase (CAnimBlendAssociation::SyncAnimation),
	// so walk->run->sprint crossfades never cross the legs.
	const char* cyc[3] = { mo.walk, mo.run, mo.sprint };
	int lead = 0;
	for (int i = 1; i < 3; i++)
		if (s.w[W_WALK + i] > s.w[W_WALK + lead]) lead = i;
	const float leadPh = s.w[W_WALK + lead] > 0.05f ? api.phase(cyc[lead]) : -1.0f;

	cj::Clip clips[W_COUNT];
	int n = 0;
	auto add = [&](const char* name, float w, bool loop, bool extract, bool sync, bool restart, float phase) {
		if (w <= 0.01f || n >= W_COUNT) return;
		clips[n++] = { name, w, loop, extract, sync, restart, phase };
	};
	add(mo.idle, s.w[W_IDLE], true, false, false, false, 0.0f);
	add(mo.tired, s.w[W_TIRED], true, false, false, false, 0.0f);
	add(mo.start, s.w[W_START], false, true, false, s.restartStart, 0.0f);
	for (int i = 0; i < 3; i++)
		add(cyc[i], s.w[W_WALK + i], true, true, i != lead && leadPh >= 0.0f, false, leadPh);
	add(s.stopR ? mo.stopR : mo.stop, s.w[W_STOP], false, true, false, s.restartStop, 0.0f);
	s.restartStart = s.restartStop = false;
	api.pose(clips, n);
}

}
