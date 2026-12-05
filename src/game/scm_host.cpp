#include "game/scm_host.h"

#include <math.h>
#include <nds.h>
#include <stdio.h>
#include <string.h>

#include "audio/aestream.h"
#include "game/collision.h"
#include "game/cutscene.h"
#include "game/entryexits.h"
#include "game/hud/chud.h"
#include "game/hud/radar.h"
#include "game/peds.h"
#include "game/player.h"
#include "game/sfx.h"
#include "game/text/gxt.h"
#include "game/vehicle.h"
#include "game/vehicledata.h"
#include "game/weather.h"
#include "game/world.h"
#include "hud/hud.h"
#include "mem/mem.h"
#include "platform/input.h"
#include "platform/timing.h"

namespace scm_host {

static constexpr float RAD_TO_DEG = 180.0f / 3.14159265358979323846f;
static constexpr float DEG_TO_RAD = 3.14159265358979323846f / 180.0f;
static constexpr int MAX_SCRIPT_CARS = 12;
static constexpr int MAX_SCRIPT_PEDS = 16;
static constexpr int MAX_SCRIPT_OBJECTS = 16;
static constexpr int MAX_SCRIPT_PICKUPS = 16;
static constexpr int MAX_SCRIPT_SPHERES = 8;
static constexpr int MAX_SCRIPT_CARGENS = 64;
static constexpr int MAX_SCRIPT_BLIPS = 14; // radar slots 0..13 (slot 15 = missions.cpp)
static constexpr int MAX_STATS = 256;

struct BlipSlot {
	bool used;
	int carHandle;  // >0 = attached to car
	int charHandle; // >0 = attached to char
	float x, y;
	uint8_t r, g, b;
};

struct ScriptPed {
	bool used;
	int8_t worldPed; // real 3D ped index in peds.cpp (-1 if off-world/fallback)
	int pedType, modelId;
	float x, y, z, heading;
	int health;
	int weapon, ammo;
	bool hasGoal;
	float gx, gy, gz;
};

struct ScriptObj {
	bool used;
	int modelId;
	float x, y, z, heading;
};

struct ScriptCarGen {
	bool used;
	bool active;
	int16_t modelId;
	int8_t spawnedVeh;
	float x, y, z, heading;
};

struct ScriptPickup {
	bool used;
	bool collected;
	int modelId, type, ammo;
	float x, y, z;
};

struct ScriptSphere {
	bool used;
	float x, y, z, radius;
};

static scm::Vm s_vm;
static int s_cars[MAX_SCRIPT_CARS];
static ScriptPed s_peds[MAX_SCRIPT_PEDS];
static ScriptObj s_objs[MAX_SCRIPT_OBJECTS];
static ScriptPickup s_pickups[MAX_SCRIPT_PICKUPS];
static ScriptSphere s_spheres[MAX_SCRIPT_SPHERES];
static ScriptCarGen s_carGens[MAX_SCRIPT_CARGENS];
static BlipSlot s_blips[MAX_SCRIPT_BLIPS];
static int32_t s_intStats[MAX_STATS];
static float s_floatStats[MAX_STATS];
static char s_text[96];
static uint32_t s_textUntil;
static uint32_t s_lastVbl;
static bool s_controlOn = true;

static int pickupModelToWeapon(int modelId) {
	switch (modelId) {
	case 336: return player::WEAPON_BASEBALLBAT;
	case 346: return player::WEAPON_PISTOL;
	case 348: return player::WEAPON_DESERT_EAGLE;
	case 349: return player::WEAPON_SHOTGUN;
	case 351: return player::WEAPON_SPAS12;
	case 352: return player::WEAPON_MICRO_UZI;
	case 353: return player::WEAPON_MP5;
	case 355: return player::WEAPON_AK47;
	case 356: return player::WEAPON_M4;
	case 358: return player::WEAPON_SNIPERRIFLE;
	case 359: return player::WEAPON_RLAUNCHER;
	case 342: return player::WEAPON_GRENADE;
	case 344: return player::WEAPON_MOLOTOV;
	case 365: return player::WEAPON_SPRAYCAN;
	case 371: return player::WEAPON_PARACHUTE;
	default: return 0;
	}
}

class DsHost final : public scm::Host {
public:
	void* allocBytes(size_t bytes) override {
		if (!bytes) return nullptr;
		void* p = mem::alloc(bytes, mem::TAG_WORLD);
		if (!p && world::releaseRam((uint32_t)bytes)) p = mem::alloc(bytes, mem::TAG_WORLD);
		return p;
	}
	void freeBytes(void* p) override { mem::free(p); }
	void log(const char* msg) override { hud::log("scm: %s", msg); }
	void onUnknownOpcode(uint16_t op, uint32_t ip, const char* tn) override {
		hud::log("scm: unknown op 0x%04X @ %lu (%s)", op, (unsigned long)ip, tn ? tn : "?");
	}

	// Player
	void setPlayerPos(float x, float y, float z) override { player::teleport(x, y, z, player::g.heading); }
	void getPlayerPos(float& x, float& y, float& z) override { x = player::g.x; y = player::g.y; z = player::g.z; }
	void setPlayerHeading(float deg) override { player::g.heading = deg * DEG_TO_RAD; }
	float getPlayerHeading() override { return player::g.heading * RAD_TO_DEG; }
	void setPlayerHealth(int hp) override { player::g.health = (float)hp; }
	int getPlayerHealth() override { return (int)player::g.health; }
	bool isPlayerDead() override { return player::g.health <= 0.0f; }
	void setPlayerControl(bool on) override { s_controlOn = on; }
	void addMoney(int delta) override { player::g.money += delta; }
	int getMoney() override { return player::g.money; }
	void setWanted(int level, bool noDrop) override {
		if (!noDrop || level > player::g.wantedLevel) player::setWantedLevel(level);
	}
	void giveWeapon(int weaponId, int ammo) override { player::giveWeapon(weaponId, ammo); }
	bool isPlayerInAnyCar() override { return player::driving(); }
	bool isPlayerInCar(int carHandle) override {
		if (carHandle < 1 || carHandle > MAX_SCRIPT_CARS) return false;
		const int id = s_cars[carHandle - 1];
		return id >= 0 && player::driving() && player::vehicleId() == id;
	}
	bool isPlayerInModel(int modelId) override {
		const veh::Vehicle* v = player::driving() ? veh::get(player::vehicleId()) : nullptr;
		return v && v->modelId == modelId;
	}
	int getPlayerCarHandle() override {
		if (!player::driving()) return 0;
		const int vid = player::vehicleId();
		for (int i = 0; i < MAX_SCRIPT_CARS; i++)
			if (s_cars[i] == vid) return i + 1;
		return 0;
	}
	void warpPlayerIntoCar(int carHandle) override {
		if (carHandle < 1 || carHandle > MAX_SCRIPT_CARS) return;
		if (s_cars[carHandle - 1] >= 0) player::enterVehicleNow(s_cars[carHandle - 1]);
	}
	bool isButtonPressed(int pad, int buttonId) override {
		if (pad != 0) return false;
		const uint32_t held = input::get().held;
		switch (buttonId) {
		case 12: return (held & input::PAUSE) != 0;
		case 13: return (held & input::SCREEN) != 0;
		case 14: return (held & input::JUMP) != 0;
		case 15: return (held & input::INTERACT) != 0;
		case 16: return (held & input::PRIMARY) != 0;
		case 17: return (held & input::SECONDARY) != 0;
		default: return false;
		}
	}

	// Script Characters (player = 1, script NPCs = 100..115 -> real 3D peds in peds.cpp!)
	int createChar(int pedType, int modelId, float x, float y, float z) override {
		for (int i = 0; i < MAX_SCRIPT_PEDS; i++) {
			if (s_peds[i].used) continue;
			const int wp = world::area() == 0 ? peds::spawnScriptPed(modelId, x, y, z) : -1;
			s_peds[i] = { true, (int8_t)wp, pedType, modelId, x, y, z, 0.0f, 100, 0, 0, false, 0, 0, 0 };
			return 100 + i;
		}
		return 0;
	}
	void deleteChar(int handle) override {
		if (handle >= 100 && handle < 100 + MAX_SCRIPT_PEDS) {
			ScriptPed& p = s_peds[handle - 100];
			if (p.used && p.worldPed >= 0) peds::removeScriptPed(p.worldPed, false);
			p.used = false;
			p.worldPed = -1;
		}
	}
	void releaseChar(int handle) override {
		if (handle >= 100 && handle < 100 + MAX_SCRIPT_PEDS) {
			ScriptPed& p = s_peds[handle - 100];
			if (p.used && p.worldPed >= 0) peds::removeScriptPed(p.worldPed, true);
			p.used = false;
			p.worldPed = -1;
		}
	}
	bool doesCharExist(int handle) override {
		if (handle == 1) return true;
		return handle >= 100 && handle < 100 + MAX_SCRIPT_PEDS && s_peds[handle - 100].used;
	}
	bool isCharDead(int handle) override {
		if (handle == 1) return isPlayerDead();
		if (handle >= 100 && handle < 100 + MAX_SCRIPT_PEDS) {
			ScriptPed& p = s_peds[handle - 100];
			if (!p.used) return true;
			float wx, wy, wz, wh, whp;
			if (p.worldPed >= 0 && peds::getScriptPed(p.worldPed, wx, wy, wz, wh, whp)) {
				p.health = (int)whp;
				return whp <= 0.0f;
			}
			return p.health <= 0;
		}
		return true;
	}
	bool getCharPos(int handle, float& x, float& y, float& z) override {
		if (handle == 1) { getPlayerPos(x, y, z); return true; }
		if (handle >= 100 && handle < 100 + MAX_SCRIPT_PEDS && s_peds[handle - 100].used) {
			ScriptPed& p = s_peds[handle - 100];
			float wh, whp;
			if (p.worldPed >= 0 && peds::getScriptPed(p.worldPed, p.x, p.y, p.z, wh, whp)) {
				p.heading = wh * RAD_TO_DEG;
				p.health = (int)whp;
			}
			x = p.x; y = p.y; z = p.z;
			return true;
		}
		x = y = z = 0.0f;
		return false;
	}
	void setCharPos(int handle, float x, float y, float z) override {
		if (handle == 1) { setPlayerPos(x, y, z); return; }
		if (handle >= 100 && handle < 100 + MAX_SCRIPT_PEDS && s_peds[handle - 100].used) {
			ScriptPed& p = s_peds[handle - 100];
			p.x = x; p.y = y; p.z = z;
			if (p.worldPed >= 0) peds::setScriptPedPos(p.worldPed, x, y, z);
		}
	}
	float getCharHeading(int handle) override {
		if (handle == 1) return getPlayerHeading();
		if (handle >= 100 && handle < 100 + MAX_SCRIPT_PEDS && s_peds[handle - 100].used) {
			ScriptPed& p = s_peds[handle - 100];
			float wx, wy, wz, wh, whp;
			if (p.worldPed >= 0 && peds::getScriptPed(p.worldPed, wx, wy, wz, wh, whp))
				p.heading = wh * RAD_TO_DEG;
			return p.heading;
		}
		return 0.0f;
	}
	void setCharHeading(int handle, float deg) override {
		if (handle == 1) { setPlayerHeading(deg); return; }
		if (handle >= 100 && handle < 100 + MAX_SCRIPT_PEDS && s_peds[handle - 100].used) {
			ScriptPed& p = s_peds[handle - 100];
			p.heading = deg;
			if (p.worldPed >= 0) peds::setScriptPedHeading(p.worldPed, deg * DEG_TO_RAD);
		}
	}
	int getCharHealth(int handle) override {
		if (handle == 1) return getPlayerHealth();
		if (handle >= 100 && handle < 100 + MAX_SCRIPT_PEDS && s_peds[handle - 100].used) {
			ScriptPed& p = s_peds[handle - 100];
			float wx, wy, wz, wh, whp;
			if (p.worldPed >= 0 && peds::getScriptPed(p.worldPed, wx, wy, wz, wh, whp))
				p.health = (int)whp;
			return p.health;
		}
		return 0;
	}
	void setCharHealth(int handle, int hp) override {
		if (handle == 1) { setPlayerHealth(hp); return; }
		if (handle >= 100 && handle < 100 + MAX_SCRIPT_PEDS && s_peds[handle - 100].used) {
			ScriptPed& p = s_peds[handle - 100];
			p.health = hp;
			if (p.worldPed >= 0) peds::setScriptPedHealth(p.worldPed, (float)hp);
		}
	}
	void giveCharWeapon(int handle, int wep, int ammo) override {
		if (handle == 1) { giveWeapon(wep, ammo); return; }
		if (handle >= 100 && handle < 100 + MAX_SCRIPT_PEDS && s_peds[handle - 100].used) {
			ScriptPed& p = s_peds[handle - 100];
			p.weapon = wep; p.ammo = ammo;
			if (p.worldPed >= 0) peds::setScriptPedWeapon(p.worldPed, wep);
		}
	}
	int getCharWeapon(int handle) override {
		if (handle == 1) return player::g.weaponType;
		if (handle >= 100 && handle < 100 + MAX_SCRIPT_PEDS && s_peds[handle - 100].used)
			return s_peds[handle - 100].weapon;
		return 0;
	}
	int getCharWeaponAmmo(int handle, int wep) override {
		(void)wep;
		if (handle == 1) return player::g.weapon.total;
		if (handle >= 100 && handle < 100 + MAX_SCRIPT_PEDS && s_peds[handle - 100].used)
			return s_peds[handle - 100].ammo;
		return 0;
	}
	void taskGoToCoord(int handle, float x, float y, float z, int mode) override {
		(void)mode;
		if (handle >= 100 && handle < 100 + MAX_SCRIPT_PEDS && s_peds[handle - 100].used) {
			ScriptPed& p = s_peds[handle - 100];
			p.hasGoal = true;
			p.gx = x; p.gy = y; p.gz = z;
			if (p.worldPed >= 0) peds::setScriptPedGoal(p.worldPed, x, y);
		}
	}
	void taskKillChar(int handle, int targetHandle) override {
		if (handle >= 100 && handle < 100 + MAX_SCRIPT_PEDS && s_peds[handle - 100].used && targetHandle == 1) {
			if (s_peds[handle - 100].worldPed >= 0) peds::setScriptPedAttackPlayer(s_peds[handle - 100].worldPed);
		}
	}
	void taskClear(int handle) override {
		if (handle >= 100 && handle < 100 + MAX_SCRIPT_PEDS) {
			s_peds[handle - 100].hasGoal = false;
			if (s_peds[handle - 100].worldPed >= 0) peds::clearScriptPedTasks(s_peds[handle - 100].worldPed);
		}
	}

	// Vehicles
	int createCar(int modelId, float x, float y, float z) override {
		const int idx = vehdata::findModel(modelId);
		if (idx < 0) return 0;
		for (int i = 0; i < MAX_SCRIPT_CARS; i++) {
			if (s_cars[i] >= 0) continue;
			const int vid = veh::spawn(idx, x, y, z, 0.0f);
			if (vid < 0) return 0;
			s_cars[i] = vid;
			return i + 1;
		}
		return 0;
	}
	void deleteCar(int handle) override {
		if (handle < 1 || handle > MAX_SCRIPT_CARS) return;
		if (s_cars[handle - 1] >= 0) veh::remove(s_cars[handle - 1]);
		s_cars[handle - 1] = -1;
	}
	void releaseCar(int handle) override {
		if (handle < 1 || handle > MAX_SCRIPT_CARS) return;
		s_cars[handle - 1] = -1;
	}
	bool doesCarExist(int handle) override {
		if (handle < 1 || handle > MAX_SCRIPT_CARS) return false;
		const veh::Vehicle* v = veh::get(s_cars[handle - 1]);
		return v && v->status != veh::STATUS_FREE;
	}
	bool isCarDead(int handle) override {
		if (handle < 1 || handle > MAX_SCRIPT_CARS) return true;
		const veh::Vehicle* v = veh::get(s_cars[handle - 1]);
		return !v || v->status == veh::STATUS_FREE || v->status == veh::STATUS_WRECKED;
	}
	bool getCarPos(int handle, float& x, float& y, float& z) override {
		if (handle < 1 || handle > MAX_SCRIPT_CARS) return false;
		const veh::Vehicle* v = veh::get(s_cars[handle - 1]);
		if (!v) return false;
		x = v->pos[0]; y = v->pos[1]; z = v->pos[2];
		return true;
	}
	void setCarPos(int handle, float x, float y, float z) override {
		if (handle < 1 || handle > MAX_SCRIPT_CARS) return;
		veh::Vehicle* v = veh::get(s_cars[handle - 1]);
		if (v) { v->pos[0] = x; v->pos[1] = y; v->pos[2] = z; }
	}
	float getCarHeading(int handle) override {
		if (handle < 1 || handle > MAX_SCRIPT_CARS) return 0.0f;
		const veh::Vehicle* v = veh::get(s_cars[handle - 1]);
		return v ? veh::heading(*v) * RAD_TO_DEG : 0.0f;
	}
	void setCarHeading(int handle, float deg) override {
		if (handle < 1 || handle > MAX_SCRIPT_CARS) return;
		veh::Vehicle* v = veh::get(s_cars[handle - 1]);
		if (!v) return;
		const float rad = deg * DEG_TO_RAD;
		const float c = cosf(rad), s = sinf(rad);
		const float r[3] = { c, s, 0.0f }, f[3] = { -s, c, 0.0f }, u[3] = { 0.0f, 0.0f, 1.0f };
		veh::positionCutscene(s_cars[handle - 1], v->pos[0], v->pos[1], v->pos[2], r, f, u);
	}
	int getCarHealth(int handle) override {
		if (handle < 1 || handle > MAX_SCRIPT_CARS) return 0;
		const veh::Vehicle* v = veh::get(s_cars[handle - 1]);
		return v ? (int)v->health : 0;
	}
	void setCarHealth(int handle, int hp) override {
		if (handle < 1 || handle > MAX_SCRIPT_CARS) return;
		if (s_cars[handle - 1] >= 0) veh::setHealth(s_cars[handle - 1], (float)hp);
	}
	float getCarSpeed(int handle) override {
		if (handle < 1 || handle > MAX_SCRIPT_CARS) return 0.0f;
		const veh::Vehicle* v = veh::get(s_cars[handle - 1]);
		return v ? fabsf(v->speedFwd) * 50.0f : 0.0f;
	}
	bool isCarUpsideDown(int handle) override {
		if (handle < 1 || handle > MAX_SCRIPT_CARS) return false;
		const veh::Vehicle* v = veh::get(s_cars[handle - 1]);
		return v && v->up[2] < -0.5f;
	}
	void setCarEngineOn(int handle, bool on) override {
		if (handle < 1 || handle > MAX_SCRIPT_CARS) return;
		veh::Vehicle* v = veh::get(s_cars[handle - 1]);
		if (v) v->engineOn = on;
	}
	void explodeCar(int handle) override {
		if (handle < 1 || handle > MAX_SCRIPT_CARS) return;
		if (s_cars[handle - 1] >= 0) veh::blowUp(s_cars[handle - 1]);
	}

	// Objects, Pickups & Mission Spheres
	int createObject(int modelId, float x, float y, float z) override {
		for (int i = 0; i < MAX_SCRIPT_OBJECTS; i++) {
			if (s_objs[i].used) continue;
			s_objs[i] = { true, modelId, x, y, z, 0.0f };
			return i + 1;
		}
		return 0;
	}
	void deleteObject(int handle) override {
		if (handle >= 1 && handle <= MAX_SCRIPT_OBJECTS) s_objs[handle - 1].used = false;
	}
	bool doesObjectExist(int handle) override {
		return handle >= 1 && handle <= MAX_SCRIPT_OBJECTS && s_objs[handle - 1].used;
	}
	bool getObjectPos(int handle, float& x, float& y, float& z) override {
		if (!doesObjectExist(handle)) { x = y = z = 0.0f; return false; }
		x = s_objs[handle - 1].x; y = s_objs[handle - 1].y; z = s_objs[handle - 1].z;
		return true;
	}
	void setObjectPos(int handle, float x, float y, float z) override {
		if (doesObjectExist(handle)) {
			s_objs[handle - 1].x = x; s_objs[handle - 1].y = y; s_objs[handle - 1].z = z;
		}
	}
	float getObjectHeading(int handle) override {
		return doesObjectExist(handle) ? s_objs[handle - 1].heading : 0.0f;
	}
	void setObjectHeading(int handle, float deg) override {
		if (doesObjectExist(handle)) s_objs[handle - 1].heading = deg;
	}
	int createCarGenerator(float x, float y, float z, float heading, int modelId, int prim, int sec) override {
		(void)prim; (void)sec;
		for (int i = 0; i < MAX_SCRIPT_CARGENS; i++) {
			if (s_carGens[i].used) continue;
			s_carGens[i] = { true, false, (int16_t)modelId, -1, x, y, z, heading };
			return i + 1;
		}
		return 0;
	}
	void switchCarGenerator(int handle, int amount) override {
		if (handle >= 1 && handle <= MAX_SCRIPT_CARGENS && s_carGens[handle - 1].used)
			s_carGens[handle - 1].active = amount != 0;
	}
	void onMissionCleanup() override {
		for (int i = 0; i < MAX_SCRIPT_SPHERES; i++) s_spheres[i].used = false;
		for (int i = 0; i < MAX_SCRIPT_PEDS; i++) s_peds[i].used = false;
		for (int i = 0; i < MAX_SCRIPT_CARS; i++) {
			if (s_cars[i] >= 0) s_cars[i] = -1; // release script ownership (cars remain in world naturally)
		}
	}
	int createPickup(int modelId, int type, float x, float y, float z, int ammo) override {
		for (int i = 0; i < MAX_SCRIPT_PICKUPS; i++) {
			if (s_pickups[i].used) continue;
			s_pickups[i] = { true, false, modelId, type, ammo, x, y, z };
			return i + 1;
		}
		return 0;
	}
	bool hasPickupCollected(int handle) override {
		return handle >= 1 && handle <= MAX_SCRIPT_PICKUPS && s_pickups[handle - 1].collected;
	}
	void removePickup(int handle) override {
		if (handle >= 1 && handle <= MAX_SCRIPT_PICKUPS) s_pickups[handle - 1].used = false;
	}
	int addSphere(float x, float y, float z, float radius) override {
		for (int i = 0; i < MAX_SCRIPT_SPHERES; i++) {
			if (s_spheres[i].used) continue;
			s_spheres[i] = { true, x, y, z, radius > 0.3f ? radius : 1.5f };
			return i + 1;
		}
		return 0;
	}
	void removeSphere(int handle) override {
		if (handle >= 1 && handle <= MAX_SCRIPT_SPHERES) s_spheres[handle - 1].used = false;
	}

	// World, Time, Weather, Area, Ground-Z, Stats & Entry-Exits
	void setTimeOfDay(int h, int m) override { player::setClock((unsigned)(h % 24), (unsigned)(m % 60)); }
	void getTimeOfDay(int& h, int& m) override { h = (int)player::g_clockH; m = (int)player::g_clockM; }
	void forceWeather(int w, bool now) override {
		if (w < 0 || w > 22) return;
		if (now) weather::forceWeatherNow((weather::Type)w);
		else weather::forceWeather((weather::Type)w);
	}
	void releaseWeather() override { weather::releaseWeather(); }
	void setArea(int area) override { world::setArea(area); }
	int getArea() override { return world::area(); }
	float getGroundZ(float x, float y, float z) override {
		col::Hit h{};
		if (col::available() && col::groundAt(x, y, z + 5.0f, z - 80.0f, h)) return h.z;
		return z;
	}
	void switchEntryExit(const char* name, bool enable) override {
		entryexits::setScriptEnabled(name, enable);
	}
	void setIntStat(int statId, int value) override {
		if (statId >= 0 && statId < MAX_STATS) s_intStats[statId] = value;
	}
	int getIntStat(int statId) override {
		return statId >= 0 && statId < MAX_STATS ? s_intStats[statId] : 0;
	}
	void setFloatStat(int statId, float value) override {
		if (statId >= 0 && statId < MAX_STATS) s_floatStats[statId] = value;
	}
	float getFloatStat(int statId) override {
		return statId >= 0 && statId < MAX_STATS ? s_floatStats[statId] : 0.0f;
	}

	// Cutscenes, Text, Audio & Blips
	void loadCutscene(const char* name) override { cutscene::preloadOriginal(name); }
	bool hasCutsceneLoaded() override { return cutscene::originalReady(); }
	void startCutscene() override { cutscene::startOriginal(); }
	bool hasCutsceneFinished() override { return !cutscene::active(); }
	void clearCutscene() override { cutscene::stop(); }

	void loadMissionText(const char* table) override {
		TheText.loadMission("game:/text/american.gxt", table);
	}
	void printText(const char* key, int durationMs, int style) override {
		const char* txt = (const char*)TheText.get(key);
		const char* show = txt && txt[0] ? txt : key;
		if (style == 1 && (!strcmp(key, "M_PASS") || !strcmp(key, "M_PASSD") || !strcmp(key, "M_PASSR"))) {
			chud::showBanner(chud::BANNER_MISSION_PASSED, "MISSION PASSED!", nullptr, 0, 1,
			                 (uint32_t)(durationMs > 0 ? durationMs * 60 / 1000 : 240));
			return;
		}
		snprintf(s_text, sizeof s_text, "%s", show);
		s_textUntil = timing::vblanks() + (uint32_t)(durationMs > 0 ? durationMs * 60 / 1000 : 120);
	}
	void printBigNumber(const char* key, int number, int durationMs, int style) override {
		(void)style;
		const uint32_t frames = (uint32_t)(durationMs > 0 ? durationMs * 60 / 1000 : 240);
		if (!strcmp(key, "M_PASS") || !strcmp(key, "M_PASSD") || !strcmp(key, "M_PASSR")) {
			chud::showBanner(chud::BANNER_MISSION_PASSED, "MISSION PASSED!", nullptr, number, 1, frames);
		} else {
			chud::showBanner(chud::BANNER_MISSION_PASSED, key, nullptr, number, 0, frames);
		}
	}
	void playMissionPassedTune(int tuneId) override {
		const uint32_t track = tuneId == 2 ? 2u : 1u;
		if (!aestream::play(track, 0.0f, false, false)) sfx::select_();
	}
	void clearPrints() override { s_text[0] = '\0'; s_textUntil = 0; }

	int addBlipForCoord(float x, float y, float z, int sprite) override {
		(void)z; (void)sprite;
		for (int i = 0; i < MAX_SCRIPT_BLIPS; i++) {
			if (s_blips[i].used) continue;
			s_blips[i] = { true, 0, 0, x, y, 255, 220, 40 };
			radar::setBlip(i, x, y, "", 255, 220, 40);
			return i + 1;
		}
		return 0;
	}
	int addBlipForCar(int carHandle) override {
		float x = 0, y = 0, z = 0;
		if (!getCarPos(carHandle, x, y, z)) return 0;
		for (int i = 0; i < MAX_SCRIPT_BLIPS; i++) {
			if (s_blips[i].used) continue;
			s_blips[i] = { true, carHandle, 0, x, y, 80, 180, 255 };
			radar::setBlip(i, x, y, "", 80, 180, 255);
			return i + 1;
		}
		return 0;
	}
	int addBlipForChar(int charHandle) override {
		float x = 0, y = 0, z = 0;
		if (!getCharPos(charHandle, x, y, z)) return 0;
		for (int i = 0; i < MAX_SCRIPT_BLIPS; i++) {
			if (s_blips[i].used) continue;
			s_blips[i] = { true, 0, charHandle, x, y, 220, 50, 50 };
			radar::setBlip(i, x, y, "", 220, 50, 50);
			return i + 1;
		}
		return 0;
	}
	int addBlipForObject(int objHandle) override {
		float x = 0, y = 0, z = 0;
		if (!getObjectPos(objHandle, x, y, z)) return 0;
		return addBlipForCoord(x, y, z, 0);
	}
	bool doesBlipExist(int blipHandle) override {
		return blipHandle >= 1 && blipHandle <= MAX_SCRIPT_BLIPS && s_blips[blipHandle - 1].used;
	}
	void removeBlip(int blipHandle) override {
		if (blipHandle < 1 || blipHandle > MAX_SCRIPT_BLIPS) return;
		s_blips[blipHandle - 1].used = false;
		radar::clearBlip(blipHandle - 1);
	}
	void changeBlipColour(int blipHandle, int colour) override {
		if (blipHandle < 1 || blipHandle > MAX_SCRIPT_BLIPS) return;
		BlipSlot& b = s_blips[blipHandle - 1];
		if (!b.used) return;
		static const uint8_t k_rgb[6][3] = {
			{ 220, 40, 40 }, { 40, 200, 60 }, { 60, 140, 255 },
			{ 255, 255, 255 }, { 255, 220, 40 }, { 220, 80, 220 }
		};
		const int c = (colour >= 0 && colour < 6) ? colour : 4;
		b.r = k_rgb[c][0]; b.g = k_rgb[c][1]; b.b = k_rgb[c][2];
		radar::setBlip(blipHandle - 1, b.x, b.y, "", b.r, b.g, b.b);
	}
};

static DsHost s_host;

bool init() {
	shutdown();
	for (int& c : s_cars) c = -1;
	memset(s_peds, 0, sizeof s_peds);
	memset(s_objs, 0, sizeof s_objs);
	memset(s_pickups, 0, sizeof s_pickups);
	memset(s_spheres, 0, sizeof s_spheres);
	memset(s_carGens, 0, sizeof s_carGens);
	memset(s_blips, 0, sizeof s_blips);
	memset(s_intStats, 0, sizeof s_intStats);
	memset(s_floatStats, 0, sizeof s_floatStats);
	s_text[0] = '\0';
	s_textUntil = 0;
	s_lastVbl = timing::vblanks();
	s_controlOn = true;
	s_vm.setHost(&s_host);
	const bool ok = s_vm.openFile("game:/data/script/main.scm");
	if (ok) {
		s_vm.openScriptImg("game:/data/script/script.img");
		const scm::Header& h = s_vm.header();
		hud::log("scm: main.scm %u missions, %u streamed, %uK globals",
		         h.numMissions, h.scriptImgEntries, (unsigned)(h.globalBytes >> 10));
	} else {
		hud::log("scm: main.scm unavailable");
	}
	return ok;
}

bool startCampaign() {
	if (!s_vm.ready()) return false;
	s_vm.stopAllThreads();
	const int tid = s_vm.startThread(s_vm.header().mainEntry, 0, "main", false);
	if (tid >= 0) hud::log("scm: MAIN campaign started");
	return tid >= 0;
}

void shutdown() {
	for (int i = 0; i < MAX_SCRIPT_BLIPS; i++) {
		if (s_blips[i].used) radar::clearBlip(i);
		s_blips[i].used = false;
	}
	for (int& c : s_cars) c = -1;
	memset(s_peds, 0, sizeof s_peds);
	memset(s_objs, 0, sizeof s_objs);
	memset(s_pickups, 0, sizeof s_pickups);
	memset(s_spheres, 0, sizeof s_spheres);
	s_vm.shutdown();
}

void update() {
	if (!s_vm.ready()) return;
	const uint32_t vb = timing::vblanks();
	uint32_t dv = vb - s_lastVbl;
	if (dv > 6) dv = 6;
	s_lastVbl = vb;
	const uint32_t dtMs = dv * 1000 / 60;
	if (s_text[0] && (int32_t)(vb - s_textUntil) >= 0) s_text[0] = '\0';

	// Advance script NPC walk goals
	const float dtSec = (float)dv / 60.0f;
	for (ScriptPed& p : s_peds) {
		if (!p.used || !p.hasGoal || p.health <= 0) continue;
		const float dx = p.gx - p.x, dy = p.gy - p.y;
		const float d = sqrtf(dx * dx + dy * dy);
		if (d < 0.4f) { p.hasGoal = false; continue; }
		const float step = fminf(d, 3.0f * dtSec);
		p.x += dx / d * step;
		p.y += dy / d * step;
		p.heading = atan2f(-dx, dy) * RAD_TO_DEG;
	}

	// Script pickup collection (health, armour, cash, weapons)
	for (ScriptPickup& pk : s_pickups) {
		if (!pk.used || pk.collected) continue;
		const float dx = player::g.x - pk.x, dy = player::g.y - pk.y, dz = player::g.z - pk.z;
		if (dx * dx + dy * dy < 1.6f * 1.6f && fabsf(dz) < 2.2f) {
			pk.collected = true;
			sfx::select_();
			if (pk.modelId == 1240) player::g.health = player::g.maxHealth;
			else if (pk.modelId == 1242) player::g.armour = player::g.maxArmour;
			else if (pk.modelId == 1212) player::g.money += (pk.ammo > 0 ? pk.ammo : 100);
			else {
				const int wep = pickupModelToWeapon(pk.modelId);
				if (wep > 0) player::giveWeapon(wep, pk.ammo > 0 ? pk.ammo : 30);
			}
		}
	}

	// Spawn active parked cars from SCM car generators when CJ approaches within 38 m
	if (world::area() == 0 && (vb & 31) == 0 && veh::count() < veh::MAX - 2) {
		for (ScriptCarGen& cg : s_carGens) {
			if (!cg.used || !cg.active || cg.spawnedVeh >= 0) continue;
			const float dx = player::g.x - cg.x, dy = player::g.y - cg.y;
			if (dx * dx + dy * dy > 38.0f * 38.0f || dx * dx + dy * dy < 6.0f * 6.0f) continue;
			const int idx = cg.modelId > 0 ? vehdata::findModel(cg.modelId) : -1;
			if (idx >= 0) {
				const int vid = veh::spawn(idx, cg.x, cg.y, cg.z + 0.5f, cg.heading * DEG_TO_RAD);
				if (vid >= 0) { cg.spawnedVeh = (int8_t)vid; break; }
			}
		}
	}

	// Refresh car-attached and char-attached blips
	for (int i = 0; i < MAX_SCRIPT_BLIPS; i++) {
		BlipSlot& b = s_blips[i];
		if (!b.used) continue;
		float x = 0, y = 0, z = 0;
		if (b.carHandle && s_host.getCarPos(b.carHandle, x, y, z)) {
			b.x = x; b.y = y;
			radar::setBlip(i, x, y, "", b.r, b.g, b.b);
		} else if (b.charHandle && s_host.getCharPos(b.charHandle, x, y, z)) {
			b.x = x; b.y = y;
			radar::setBlip(i, x, y, "", b.r, b.g, b.b);
		}
	}
	s_vm.update(dtMs, 128);
}

static void drawRing(float cx, float cy, float cz, float r, float h, u16 col, int alpha, int id) {
	glPushMatrix();
	glTranslatef(cx, cy, cz);
	glDisable(GL_TEXTURE_2D);
	glPolyFmt(POLY_ALPHA(alpha) | POLY_CULL_NONE | POLY_ID(id & 63));
	glColor(col);
	static constexpr int SEGS = 8;
	glBegin(GL_QUADS);
	for (int i = 0; i < SEGS; i++) {
		const float a0 = (float)i * (6.2831853f / SEGS);
		const float a1 = (float)(i + 1) * (6.2831853f / SEGS);
		const float x0 = cosf(a0) * r, z0 = sinf(a0) * r;
		const float x1 = cosf(a1) * r, z1 = sinf(a1) * r;
		glVertex3v16(floattov16(x0), 0, floattov16(z0));
		glVertex3v16(floattov16(x1), 0, floattov16(z1));
		glVertex3v16(floattov16(x1), floattov16(h), floattov16(z1));
		glVertex3v16(floattov16(x0), floattov16(h), floattov16(z0));
	}
	glEnd();
	glEnable(GL_TEXTURE_2D);
	glPopMatrix(1);
}

void drawWorldEffects(float ox, float oy, float oz) {
	int id = 42;
	// Red glowing GTA SA mission spheres/cylinders
	for (const ScriptSphere& sp : s_spheres) {
		if (!sp.used) continue;
		const float dx = sp.x - ox, dy = sp.z - oz, dz = -(sp.y - oy);
		if (dx * dx + dz * dz > 60.0f * 60.0f) continue;
		const float r = sp.radius > 3.5f ? 3.5f : sp.radius;
		drawRing(dx, dy, dz, r, 1.6f, RGB15(31, 4, 4), 16, id++);
	}
	// Glowing pickup beacons (gold/green spinning diamond ring)
	for (const ScriptPickup& pk : s_pickups) {
		if (!pk.used || pk.collected) continue;
		const float dx = pk.x - ox, dy = pk.z - oz + 0.5f, dz = -(pk.y - oy);
		if (dx * dx + dz * dz > 45.0f * 45.0f) continue;
		const u16 col = pk.modelId == 1240 ? RGB15(31, 6, 6) :
		                pk.modelId == 1242 ? RGB15(8, 22, 31) : RGB15(10, 31, 10);
		drawRing(dx, dy, dz, 0.35f, 0.45f, col, 22, id++);
	}
	glPolyFmt(POLY_ALPHA(31) | POLY_CULL_BACK);
}

bool ready() { return s_vm.ready(); }
scm::Vm& vm() { return s_vm; }
scm::Host& host() { return s_host; }
const char* activeText() { return s_text[0] ? s_text : nullptr; }

void statsLine(char* buf, int n) {
	const scm::Stats& st = s_vm.stats();
	const scm::Header& h = s_vm.header();
	snprintf(buf, (size_t)n, "scm: rdy=%d msn=%u img=%u thr=%u ops=%lu stub=%lu pg=%lu/%lu unk=%lu(0x%04X)",
	         s_vm.ready() ? 1 : 0, h.numMissions, h.scriptImgEntries, st.activeThreads,
	         (unsigned long)st.commandsExecuted, (unsigned long)st.stubbedOpcodes,
	         (unsigned long)st.pageHits, (unsigned long)st.pageMisses,
	         (unsigned long)st.unknownOpcodes, st.lastUnknownOp);
}

} // namespace scm_host
