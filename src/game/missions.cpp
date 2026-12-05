#include "game/missions.h"

#include <math.h>
#include <string.h>

#include "audio/aestream.h"
#include "game/collision.h"
#include "game/cutscene.h"
#include "game/entryexits.h"
#include "game/hud/chud.h"
#include "game/hud/radar.h"
#include "game/player.h"
#include "game/scm_host.h"
#include "game/sfx.h"
#include "game/vehicle.h"
#include "game/vehicledata.h"
#include "game/world.h"
#include "hud/hud.h"
#include "platform/save.h"
#include "platform/scripts.h"
#include "platform/timing.h"
#include "render/sprite2d.h"

namespace missions {

static constexpr int BLIP = 15, BMX_MODEL = 481;
static constexpr float HOUSE_X = 2495.33f, HOUSE_Y = -1689.183f;

static uint8_t s_passed, s_objective;
static bool s_ready, s_warping, s_active, s_failed, s_newGame;
static int s_pendingLoadSlot = -1;
static int s_bike = -1;
static uint32_t s_retryAt, s_warpAt;
static const cutscene::Shot FUNERAL[] = {
	{ { 947.9119f, -1103.912f, 23.4476f }, { 946.9478f, -1103.822f, 23.6977f }, 90, "SWEET & KENDL" },
	{ { 952.0f, -1110.0f, 29.0f }, { 970.0f, -1108.0f, 23.0f }, 150, "GET BACK TO GROVE STREET" },
	{ { 967.0f, -1114.0f, 25.5f }, { 971.0f, -1108.0f, 23.0f }, 60, "GET ON THE BIKE" }
};

static bool saveToSlot(int slot) {
	save::Progress p{};
	p.missionsPassed = s_passed;
	p.money = player::g.money;
	p.hasState = true;
	p.x = player::g.x; p.y = player::g.y; p.z = player::g.z; p.heading = player::g.heading;
	p.area = (uint8_t)world::area();
	p.clockH = (uint8_t)player::g_clockH; p.clockM = (uint8_t)player::g_clockM;
	p.clockDay = (uint8_t)player::g_clockDay; p.clockMonth = (uint8_t)player::g_clockMonth;
	p.health = (uint16_t)(player::g.health > 0.0f ? player::g.health : 100.0f);
	p.armour = (uint16_t)(player::g.armour > 0.0f ? player::g.armour : 0.0f);
	p.wantedLevel = (uint8_t)player::g.wantedLevel;
	entryexits::exportSaveState(p.outsideEntry, p.entryOn, p.entryOff);
	player::exportWeapons(p.weaponType, p.weaponAmmo, p.equippedSlot);
	// Snapshot non-zero SCM globals (prioritize $ONMISSION 0x0664, then scan all globals)
	const scm::Vm& vm = scm_host::vm();
	if (vm.globalSpace() && vm.globalSpaceSize() >= 4) {
		const uint32_t maxOff = vm.globalSpaceSize() > 65532u ? 65532u : vm.globalSpaceSize();
		if (0x0664u + 4 <= maxOff && vm.globalInt(0x0664) != 0)
			p.globals[p.numGlobals++] = { 0x0664, vm.globalInt(0x0664) };
		for (uint32_t off = 0; off + 4 <= maxOff && p.numGlobals < save::MAX_SAVED_GLOBALS; off += 4) {
			if (off == 0x0664u) continue;
			const int32_t v = vm.globalInt(off);
			if (v != 0) p.globals[p.numGlobals++] = { (uint16_t)off, v };
		}
	}
	const bool ok = save::write(p, slot);
	if (!ok) hud::log("missions: save slot %d failed", slot);
	return ok;
}

static void applyLoaded(const save::Progress& progress, bool applyPos) {
	s_passed = progress.missionsPassed;
	player::g.money = progress.money;
	if (applyPos && progress.hasState) {
		world::setArea(progress.area);
		player::teleport(progress.x, progress.y, progress.z, progress.heading);
		player::setClock(progress.clockH, progress.clockM);
		player::g_clockDay = progress.clockDay;
		player::g_clockMonth = progress.clockMonth;
		player::g.health = (float)progress.health;
		player::g.armour = (float)progress.armour;
		player::setWantedLevel(progress.wantedLevel);
		entryexits::importSaveState(progress.outsideEntry, progress.entryOn, progress.entryOff);
		player::importWeapons(progress.weaponType, progress.weaponAmmo, progress.equippedSlot);
	}
	if (progress.numGlobals && scm_host::ready()) {
		scm::Vm& vm = scm_host::vm();
		for (uint16_t i = 0; i < progress.numGlobals; i++)
			vm.setGlobalInt(progress.globals[i].offset, progress.globals[i].value);
	}
}

static bool save() { return saveToSlot(0); }
static void target();
bool saveNow() { return saveToSlot(0); }
bool saveSlot(int slot) { return saveToSlot(slot); }
bool loadSlot(int slot) {
	save::Progress p{};
	if (save::read(p, slot) != save::ReadStatus::OK) return false;
	applyLoaded(p, true);
	s_newGame = false;
	s_active = s_warping = s_failed = false;
	target();
	hud::log("missions: loaded slot %d ($%ld)", slot, (long)p.money);
	return true;
}

void setPendingLoadSlot(int slot) { s_pendingLoadSlot = slot; }

static void celebratePassed(const char* sub, int cash, int respect) {
	if (cash > 0) player::g.money += cash;
	chud::showBanner(chud::BANNER_MISSION_PASSED, "MISSION PASSED!", sub, cash, respect, 300);
	// Play iconic Mission Passed jingle (aa.dsst track 1) or fallback SFX
	if (!aestream::play(1, 0.0f, false, false)) sfx::select_();
}

static void target() {
	if (!s_ready || s_failed || s_warping || s_passed == 2) {
		radar::clearBlip(BLIP);
#ifndef GTASADS_QUICKTEST
		if (s_ready && s_passed >= 2 && scm_host::ready() && scm_host::vm().stats().activeThreads == 0)
			scm_host::startCampaign();
#endif
		return;
	}
	if (!s_active) {
		radar::setBlip(BLIP, HOUSE_X, HOUSE_Y, "", 255, 220, 40);
		return;
	}
	static const float route[][2] = {
		{ 971.8f, -1108.0f }, { 1644.773f, -1051.334f },
		{ 1891.0f, -1347.78f }, { 2493.82f, -1669.91f }
	};
	radar::setBlip(BLIP, route[s_objective][0], route[s_objective][1], "", 255, 220, 40);
}

void init() {
	s_passed = s_objective = 0;
	s_bike = -1;
	s_warping = s_active = s_failed = false;
	s_newGame = false;
	s_ready = scripts::hasPrologue();
	if (!s_ready) {
		hud::log("missions: stock INTRO/INTRO1 SCM missing");
		radar::clearBlip(BLIP);
		return;
	}
	save::Progress progress{};
	const int loadIdx = s_pendingLoadSlot >= 1 && s_pendingLoadSlot <= save::MAX_SLOTS ? s_pendingLoadSlot : 0;
	s_pendingLoadSlot = -1;
	const save::ReadStatus status = save::read(progress, loadIdx);
	if (status == save::ReadStatus::OK) {
#ifdef GTASADS_QUICKTEST
		applyLoaded(progress, false);
#else
		applyLoaded(progress, true);
#endif
	} else {
		if (status == save::ReadStatus::INVALID)
			hud::log("missions: invalid save; starting prologue");
		s_newGame = true;
		player::g.money = 350;
#ifndef GTASADS_QUICKTEST
		player::teleport(2239.367f, -1261.939f, 23.9f, 4.76f);
		player::setClock(6, 30);
#endif
	}
#if defined(GTASADS_DEBUG) && (defined(GTASADS_CUTSKIPTEST) || defined(GTASADS_CUTTEST))
	s_newGame = true;
	player::teleport(2239.367f, -1261.939f, 23.9f, 4.76f);
#endif
	target();
	hud::log("SCM mission 2 INTRO, mission 11 INTRO1: %u passed", s_passed);
}

uint8_t completed() { return s_passed; }
bool newGame() { return s_newGame; }
uint8_t objective() { return s_objective; }
const char* title() {
	if (!s_ready) return "SCM NOT AVAILABLE";
	return s_passed == 0 ? "IN THE BEGINNING" : s_passed == 1 ? "BIG SMOKE" : "RYDER - NOT PORTED";
}
const char* instruction() {
	if (!s_ready) return "Check main.scm";
	if (s_failed) return "Mission failed - retrying";
	if (s_warping) return "Loading Jefferson";
	if (s_passed == 0) return "Get to Grove Street";
	if (s_passed == 2) return "Next SCM mission: INTRO2";
	if (!s_active) return "Visit CJ's house";
	static const char* const text[] = {
		"Get on the BMX (Y)", "Ride to East LS", "Follow the gang home", "Reach Grove Street"
	};
	return text[s_objective];
}

bool entryAllowed(const char* name, float, float) {
	return s_ready && s_passed >= 2 && !strncmp(name, "carls", 8);
}

bool pointAllowed(float x, float y) {
	if (s_passed < 2) return false;
	const float dx = x - HOUSE_X, dy = y - HOUSE_Y;
	return dx * dx + dy * dy < 20.0f * 20.0f;
}

static void clearBike() {
	if (s_bike >= 0) {
		if (player::vehicleId() == s_bike) player::leaveVehicleNow();
		veh::remove(s_bike);
		s_bike = -1;
	}
}

static void fail() {
	hud::log("mission failed: Big Smoke");
	s_failed = true;
	s_retryAt = timing::vblanks() + 180;
	target();
}

static void beginSmoke() {
	s_active = s_warping = true;
	s_objective = 0;
	s_warpAt = timing::vblanks();
	player::setClock(9, 0);
	player::teleport(970.0873f, -1107.776f, 23.9f, 4.44f);
	col::resetScene();
	hud::log("SCM mission 11 INTRO1: Big Smoke");
	target();
}

void update() {
	if (!s_ready || s_passed >= 2) return;
	if (s_failed) {
		if (player::g.health <= 0.0f || (int32_t)(timing::vblanks() - s_retryAt) < 0) return;
		clearBike();
		s_failed = s_warping = s_active = false;
		s_objective = 0;
		player::respawn();
		target();
		return;
	}
	if (player::g.health <= 0.0f) {
		if (s_active && !s_warping) fail();
		return;
	}
	if (s_warping) {
		const bool ready = world::preloadAreaStep(player::g.x, player::g.y, player::g.z) &&
		                   col::preloadAreaStep(player::g.x, player::g.y, player::g.z);
		if (!ready && timing::vblanks() - s_warpAt < 600) return;
		if (!ready) {
			hud::log("Big Smoke: Jefferson failed to stream");
			s_warping = false;
			fail();
			return;
		}
		player::placeOnGround();
		s_warping = false;
		cutscene::start(FUNERAL, sizeof FUNERAL / sizeof FUNERAL[0]);
		target();
		return;
	}
	if (world::area() != 0) return;
	const float dx = player::g.x - HOUSE_X, dy = player::g.y - HOUSE_Y;
	if (s_passed == 0) {
		if (dx * dx + dy * dy > 10.0f * 10.0f) {
			if (s_bike < 0 && vehdata::ready() && fabsf(player::g.x - 2246.508f) < 100.0f)
				s_bike = veh::spawn(vehdata::findModel(BMX_MODEL), 2246.508f, -1263.087f, 23.9f, 4.97f);
			return;
		}
		s_passed = 1;
		clearBike();
		celebratePassed("IN THE BEGINNING", 0, 1);
		save();
		hud::log("SCM INTRO completed; Big Smoke at CJ's house");
		target();
		return;
	}
	if (!s_active && dx * dx + dy * dy < 2.5f * 2.5f && !player::g.inVehicle) {
		beginSmoke();
		return;
	}
	if (!s_active) return;
	if (s_bike < 0 && vehdata::ready() && fabsf(player::g.x - 970.0873f) < 100.0f)
		s_bike = veh::spawn(vehdata::findModel(BMX_MODEL), 971.8f, -1108.0f, 23.9f, 2.44f);
	const veh::Vehicle* bike = veh::get(s_bike);
	if (bike && bike->status == veh::STATUS_WRECKED) {
		fail();
		return;
	}
	if (!bike) return;
	if (s_objective == 0) {
		if (!player::driving() || player::vehicleId() != s_bike) return;
		s_objective = 1;
	} else {
		static const float route[][2] = {
			{ 0, 0 }, { 1644.773f, -1051.334f },
			{ 1891.0f, -1347.78f }, { 2493.82f, -1669.91f }
		};
		if (!player::driving() || player::vehicleId() != s_bike) return;
		const float rx = player::g.x - route[s_objective][0];
		const float ry = player::g.y - route[s_objective][1];
		if (rx * rx + ry * ry > 25.0f * 25.0f) return;
		if (s_objective < 3) s_objective++;
		else {
			s_passed = 2;
			s_active = false;
			s_objective = 0;
			player::setWantedLevel(0);
			celebratePassed("BIG SMOKE", 250, 1);
			clearBike();
			save();
			hud::log("SCM INTRO1 passed: CJ's house unlocked");
		}
	}
	target();
}

bool busy() { return s_warping; }

void drawFade() {
	if (!s_warping) return;
	sprite::beginFrame();
	sprite::rect({ 0, 0, 640, 480 }, { 0, 0, 0 });
	sprite::endFrame();
}

}
