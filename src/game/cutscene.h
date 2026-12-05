#pragma once

#include <stdint.h>

namespace cutscene {

struct Shot {
	float eye[3], target[3];
	uint16_t frames;
	const char* caption;
};

void reset();
bool start(const Shot* shots, uint8_t count);
void update(uint32_t keysDown);
void stop();
bool active();
bool isOriginal();
const char* caption();
bool view(float eye[3], float target[3], float* fovY = nullptr, float* rollDeg = nullptr);
void drawOverlay();
bool preloadOriginal(const char* name);
void queueNext(const char* name, int area = 0);
void triggerChain(const char* first, const char* second = nullptr);
const char* nextQueuedName();
int nextQueuedArea();
int sceneArea();
bool preloadActorsStep();
bool preloadVehiclesStep();
bool placeOriginal();
bool startOriginal();
bool takeNextOriginal();
bool originalReady();
void drawPlayer(float x, float y, float z);
void drawActors(float x, float y, float z);
#ifdef GTASADS_DEBUG
uint32_t elapsed();
uint32_t total();
uint8_t stage();
void debugSeek(uint32_t frame);
#endif

}
