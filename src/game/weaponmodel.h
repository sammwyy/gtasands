#pragma once

#include <stdint.h>

// 3D held weapon model (attached to CJ's BONE_R_HAND = 24) plus visible
// bullet tracers, muzzle flashes and impact sparks.
namespace weaponmodel {

void init();
void shutdown();
// Loads (or frees for unarmed) the equipped weapon DFF+TXD from gta3.dspk.
void setWeapon(int weaponType);
// Called inside cj::drawPose with SLOT_BASE * world[BONE_R_HAND] active.
void drawInHand();
void setLight(uint8_t r, uint8_t g, uint8_t b);

// Registers a fired shot from muzzle `a` to endpoint `b` (SA world coords).
void addTracer(const float a[3], const float b[3], bool hit, bool muzzleFlash = true);
// Advances tracer/flash lifetimes once per frame and draws them in player-local GL space.
void update();
void drawEffects(float originX, float originY, float originZ, float yaw, float pitch);

int loadedWeapon();
int activeTracers();

} // namespace weaponmodel
