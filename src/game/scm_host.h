#pragma once

#include <stdint.h>

#include "game/scm_vm.h"

// Nintendo DS runtime bridge for the GTA SA SCM bytecode VM (src/game/scm_vm.*).
// Connects main.scm + script.img opcodes to player, script peds, vehicles,
// objects, pickups, mission spheres, world, radar, weather, cutscene,
// entry-exit, stats and GXT subsystems within fixed memory pools.
namespace scm_host {

bool init();       // loading job: opens game:/data/script/main.scm + script.img
bool startCampaign(); // starts real MAIN thread from main.scm
void shutdown();
void update();     // once per in-game frame (VM + pickup collection + blip sync)
void drawWorldEffects(float originX, float originY, float originZ); // pickups + red mission spheres
bool ready();
scm::Vm& vm();
scm::Host& host();
const char* activeText();
void statsLine(char* buf, int n);

} // namespace scm_host
