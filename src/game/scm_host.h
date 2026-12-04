#pragma once

#include <stdint.h>

#include "game/scm_vm.h"

// Nintendo DS runtime bridge for the GTA SA SCM bytecode VM (src/game/scm_vm.*).
// Connects SCM opcodes to player, vehicle, world, radar, weather, cutscene,
// entry-exit and GXT subsystems within fixed memory pools.
namespace scm_host {

bool init();       // loading job: opens game:/data/script/main.scm
void shutdown();
void update();     // once per in-game frame
bool ready();
scm::Vm& vm();
scm::Host& host();
const char* activeText();
void statsLine(char* buf, int n);

} // namespace scm_host
