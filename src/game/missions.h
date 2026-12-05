#pragma once

#include <stdint.h>

namespace missions {

void init();
void update();
uint8_t completed();
bool newGame();
uint8_t objective();
const char* title();
const char* instruction();
bool entryAllowed(const char* name, float x, float y);
bool pointAllowed(float x, float y);
bool busy();
void drawFade();
bool saveNow();
bool saveSlot(int slot);
bool loadSlot(int slot);
void setPendingLoadSlot(int slot);

}
