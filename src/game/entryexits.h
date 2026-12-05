#pragma once

#include <stdint.h>

namespace entryexits {

struct Entry {
	float entrance[3], entranceAngle, range[2], unused, exit[3], exitAngle;
	uint16_t flags;
	int16_t area;
	char name[8];
	uint8_t sky, peds, timeOn, timeOff;
	uint16_t sourceArea, link;
};

struct Marker { float x, y, z; };

bool init();
void reset();
bool unlockAll();
bool unlocked();
void setScriptEnabled(const char* name, bool enable);
void exportSaveState(int16_t& outsideIdx, uint8_t on[64], uint8_t off[64]);
void importSaveState(int16_t outsideIdx, const uint8_t on[64], const uint8_t off[64]);
int count();
int exteriorCount();
bool update();
bool busy();
bool marker(Marker& out);
int fadeAlpha();               // -1 if there is no fullscreen fade
void drawMarker(float originX, float originY, float originZ);
void drawFade();

}
