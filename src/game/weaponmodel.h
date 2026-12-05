#pragma once

#include <stdint.h>

// 3D held weapon model (attached to CJ's BONE_R_HAND = 24), visible bullet
// tracers & muzzle flashes, physical projectiles (grenade, molotov, RPG rocket
// with explosions & fire pools), spray/flame cone puffs, lock-on 3D reticle,
// and 3D parachute canopy.
namespace weaponmodel {

enum ProjKind : uint8_t { PROJ_GRENADE = 1, PROJ_MOLOTOV = 2, PROJ_ROCKET = 3 };

void init();
void shutdown();
void setWeapon(int weaponType);
void drawInHand();
void drawNpcGun(); // lightweight shared 3D pistol/SMG for armed NPCs/cops/gangs
void setLight(uint8_t r, uint8_t g, uint8_t b);

// Combat visuals, ground contact shadows, blood/splash FX & physical projectiles
void addTracer(const float a[3], const float b[3], bool hit, bool muzzleFlash = true);
void spawnProjectile(ProjKind kind, const float pos[3], const float vel[3]);
void spawnExplosion(float x, float y, float z, float radius = 8.5f, float damage = 140.0f);
void addSpray(const float pos[3], const float dir[3], bool isFlame);
void addBlood(float x, float y, float z);
void addSplash(float x, float y, float z);
void drawShadow(float x, float y, float z, float halfW, float halfL, float headingRad);
void setLockTarget(bool active, float x, float y, float z, float hpRatio);
void drawParachute(float x, float y, float z, float heading);

void update();
void drawEffects(float originX, float originY, float originZ, float yaw, float pitch);

int loadedWeapon();
int activeTracers();
int activeProjectiles();
int activeExplosions();

} // namespace weaponmodel
