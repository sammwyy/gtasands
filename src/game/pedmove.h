#pragma once

#include "game/pedmove_core.h"
#include "game/cj.h"

// Ped locomotion: CTaskSimplePlayerOnFoot::PlayerControlZelda (stick ->
// move blend ratio + aiming rotation), the heading turn, and a
// CPlayerPed::SetRealMoveAnim-style blend of the motion group's
// idle / walk_start / walk / run / sprint / run_stop(R) / idle_tired.
// The state is per ped and the clips go through a PoseApi, so AI peds can
// reuse it with their own controller and model once they exist.
namespace pedmove {

// Where the pose goes (cj:: for the player).
struct PoseApi {
	void (*pose)(const cj::Clip* clips, int n);
	float (*phase)(const char* name);     // -1 when not playing
	bool (*ended)(const char* name);
};

// Blend weights + clip list for this step. `sprinting` = ControlButtonSprint
// result >= 1, `tired` = sprint energy spent (idle_tired instead of idle).
void setRealMoveAnim(State& s, const cj::Motion& mo, bool sprinting, bool tired, float dt, const PoseApi& api);

}
