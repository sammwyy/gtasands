#include "platform/pc/game_state_bridge.h"

#include "game/text/gxt.h"
#include "game/zones.h"

extern "C" void pc_game_load_text(void) {
	TheText.load("game:/text/american.gxt");
	zones::preload();
}

extern "C" const char* pc_game_zone(float x, float y) {
	return (const char*)zones::nameAt(x, y);
}
