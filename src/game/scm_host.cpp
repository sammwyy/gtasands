#include "game/scm_host.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "audio/aestream.h"
#include "game/cutscene.h"
#include "game/entryexits.h"
#include "game/hud/chud.h"
#include "game/hud/radar.h"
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
static constexpr int MAX_SCRIPT_CARS = 8;
static constexpr int MAX_SCRIPT_BLIPS = 14; // radar slots 0..13 (slot 15 = missions.cpp)

struct BlipSlot {
	bool used;
	int carHandle; // 0 = fixed coord blip
	float x, y;
	uint8_t r, g, b;
};

static scm::Vm s_vm;
static int s_cars[MAX_SCRIPT_CARS]; // script handle (1-based) -> veh id (-1 = empty)
static BlipSlot s_blips[MAX_SCRIPT_BLIPS];
static char s_text[96];
static uint32_t s_textUntil;
static uint32_t s_lastVbl;
static bool s_controlOn = true;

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

	void setPlayerPos(float x, float y, float z) override {
		player::teleport(x, y, z, player::g.heading);
	}
	void getPlayerPos(float& x, float& y, float& z) override {
		x = player::g.x; y = player::g.y; z = player::g.z;
	}
	void setPlayerHeading(float deg) override {
		player::g.heading = deg * DEG_TO_RAD;
	}
	float getPlayerHeading() override {
		return player::g.heading * RAD_TO_DEG;
	}
	void setPlayerHealth(int hp) override {
		player::g.health = (float)hp;
	}
	int getPlayerHealth() override { return (int)player::g.health; }
	bool isPlayerDead() override { return player::g.health <= 0.0f; }
	void setPlayerControl(bool on) override { s_controlOn = on; }
	void addMoney(int delta) override { player::g.money += delta; }
	int getMoney() override { return player::g.money; }
	void setWanted(int level, bool noDrop) override {
		if (!noDrop || level > player::g.wantedLevel) player::setWantedLevel(level);
	}
	void giveWeapon(int weaponId, int ammo) override {
		player::giveWeapon(weaponId, ammo);
	}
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
	void warpPlayerIntoCar(int carHandle) override {
		if (carHandle < 1 || carHandle > MAX_SCRIPT_CARS) return;
		const int id = s_cars[carHandle - 1];
		if (id >= 0) player::enterVehicleNow(id);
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
		const int id = s_cars[handle - 1];
		if (id >= 0) veh::remove(id);
		s_cars[handle - 1] = -1;
	}
	void releaseCar(int handle) override {
		if (handle < 1 || handle > MAX_SCRIPT_CARS) return;
		s_cars[handle - 1] = -1;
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
	void explodeCar(int handle) override {
		if (handle < 1 || handle > MAX_SCRIPT_CARS) return;
		if (s_cars[handle - 1] >= 0) veh::blowUp(s_cars[handle - 1]);
	}

	void setTimeOfDay(int h, int m) override {
		player::setClock((unsigned)(h % 24), (unsigned)(m % 60));
	}
	void getTimeOfDay(int& h, int& m) override {
		h = (int)player::g_clockH;
		m = (int)player::g_clockM;
	}
	void forceWeather(int w, bool now) override {
		if (w < 0 || w > 22) return;
		if (now) weather::forceWeatherNow((weather::Type)w);
		else weather::forceWeather((weather::Type)w);
	}
	void releaseWeather() override { weather::releaseWeather(); }
	void setArea(int area) override { world::setArea(area); }
	int getArea() override { return world::area(); }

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
			s_blips[i] = { true, 0, x, y, 255, 220, 40 };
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
			s_blips[i] = { true, carHandle, x, y, 80, 180, 255 };
			radar::setBlip(i, x, y, "", 80, 180, 255);
			return i + 1;
		}
		return 0;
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
	memset(s_blips, 0, sizeof s_blips);
	s_text[0] = '\0';
	s_textUntil = 0;
	s_lastVbl = timing::vblanks();
	s_controlOn = true;
	s_vm.setHost(&s_host);
	const bool ok = s_vm.openFile("game:/data/script/main.scm");
	if (ok) {
		const scm::Header& h = s_vm.header();
		hud::log("scm: main.scm %u missions, %uK globals",
		         h.numMissions, (unsigned)(h.globalBytes >> 10));
	} else {
		hud::log("scm: main.scm unavailable");
	}
	return ok;
}

void shutdown() {
	for (int i = 0; i < MAX_SCRIPT_BLIPS; i++) {
		if (s_blips[i].used) radar::clearBlip(i);
		s_blips[i].used = false;
	}
	for (int& c : s_cars) c = -1;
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
	// Refresh car-attached blips
	for (int i = 0; i < MAX_SCRIPT_BLIPS; i++) {
		BlipSlot& b = s_blips[i];
		if (!b.used || !b.carHandle) continue;
		float x = 0, y = 0, z = 0;
		if (s_host.getCarPos(b.carHandle, x, y, z)) {
			b.x = x; b.y = y;
			radar::setBlip(i, x, y, "", b.r, b.g, b.b);
		}
	}
	s_vm.update(dtMs, 128);
}

bool ready() { return s_vm.ready(); }
scm::Vm& vm() { return s_vm; }
scm::Host& host() { return s_host; }
const char* activeText() { return s_text[0] ? s_text : nullptr; }

void statsLine(char* buf, int n) {
	const scm::Stats& st = s_vm.stats();
	const scm::Header& h = s_vm.header();
	snprintf(buf, (size_t)n, "scm: rdy=%d msn=%u thr=%u ops=%lu pg=%lu/%lu unk=%lu(0x%04X)",
	         s_vm.ready() ? 1 : 0, h.numMissions, st.activeThreads,
	         (unsigned long)st.commandsExecuted, (unsigned long)st.pageHits,
	         (unsigned long)st.pageMisses, (unsigned long)st.unknownOpcodes, st.lastUnknownOp);
}

} // namespace scm_host
