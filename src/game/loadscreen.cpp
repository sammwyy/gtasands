#include "game/loadscreen.h"

#include <nds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>

#include "assets/texture.h"
#include "assets/txdfile.h"
#include "audio/audioengine.h"
#include "game/animstore.h"
#include "game/cj.h"
#include "game/collision.h"
#include "game/cutscene.h"
#include "game/entryexits.h"
#include "game/hud/chud.h"
#include "game/hud/radar.h"
#include "game/menu/menu.h"
#include "game/missions.h"
#include "game/peds.h"
#include "game/player.h"
#include "game/scm_host.h"
#include "game/sfx.h"
#include "game/streaming.h"
#include "game/text/gxt.h"
#include "game/timecycle.h"
#include "game/vehicle.h"
#include "game/vehicledata.h"
#include "game/weather.h"
#include "game/world.h"
#include "game/zones.h"
#include "hud/hud.h"
#include "mem/mem.h"
#include "platform/input.h"
#include "platform/timing.h"
#include "render/sky.h"
#include "render/sprite2d.h"

namespace loadscreen {

// LoadSplashes on PC grabs loadscs.txd and shuffles the splash order; on DS each
// loadscN.txd is a single texture, so we just pick one at random. The boot
// title uses title_pc_US from loadscs.txd (eDisplayedSplash::COPYRIGHT).
static constexpr int NUM_SPLASHES = 15;      // loadsc0..14
static constexpr u32 MIN_VBLANKS = 90;       // minimum time on screen (~1.5s)
static constexpr u32 TITLE_VBLANKS = 120;    // title screen hold (~2s, skippable)
static constexpr u32 FADE_VBLANKS = 15;      // fade in/out (~0.25s)
// CPU time the init jobs may take per frame. The rest of the frame draws the
// splash + bar, so the loading screen keeps animating (and the music keeps
// streaming) instead of freezing while the game loads.
static constexpr u32 WORK_US = 10000;
static const sprite::RGBA BAR_COLOR{ 225, 225, 225, 255 }; // HUD_COLOUR_LIGHT_GRAY

enum class Phase : uint8_t { FADE_IN, LOADING, HOLD, FADE_OUT };
enum class Mode : uint8_t { TITLE, LOAD, PROLOGUE };

static tex::Texture* s_splash;
static float s_progress;
static u32 s_t0, s_fadeT0;
static int s_step;
static Phase s_phase;
static Mode s_mode;

static tex::Texture* loadSplash(const char* path, const char* name) {
	TxdFile txd;
	if (!txd.open(path)) return nullptr;
	mem::Scratch scratch;
	return tex::load(txd.load(name, scratch), tex::GROUP_FRONTEND);
}

// --- init jobs ----------------------------------------------------------------
// Each job does a bounded slice of work and returns true when it is finished;
// update() keeps calling jobs until the frame's WORK_US is spent. Order is
// what the in-game state needs: VRAM first (frontend out, splash in), music,
// the streaming packs, the resident anim set, the HUD, CJ, the radar window.

static bool jobFreeFrontend() {
	FrontEndMenuManager.unloadTextures();
	FrontEndMenuManager.m_bTexturesLoaded = false;
	return true;
}
static bool jobSplash() {
	char name[16], path[64];
	snprintf(name, sizeof name, "loadsc%d", rand() % NUM_SPLASHES);
	snprintf(path, sizeof path, "game:/models/txd/%s.txd", name);
	s_splash = loadSplash(path, name);
	hud::log("loadscreen: %s %s", name, s_splash ? "ok" : "FAILED");
	return true;
}
static bool jobTune() { return sfx::tuneStep(); }
static bool jobOpenModels() {
	const bool ok = streaming::g_models.open("game:/models/gta3.dspk");
	hud::log("gta3.dspk: %u entries", ok ? (unsigned)streaming::g_models.count() : 0u);
	return true;
}
static bool jobCacheModels() {
	if (streaming::g_models.isOpen() && !streaming::g_models.initLookupCache(16 * 1024))
		hud::log("gta3.dspk: seek cache unavailable");
	return true;
}
static bool jobOpenCutsceneModels() {
	streaming::g_cutscene.open("game:/models/cutscene.dspk");
	return true;
}
// gta3's TOC is 256 KB: only a sparse index is built, 16 KB per slice
static bool jobIndexModels() { return !streaming::g_models.isOpen() || streaming::g_models.indexStep(16); }
static bool jobOpenInteriors() {
	const bool ok = streaming::g_interiors.open("game:/models/gta_int.dspk");
	hud::log("gta_int.dspk: %u entries", ok ? (unsigned)streaming::g_interiors.count() : 0u);
	return true;
}
static bool jobCacheInteriors() {
	if (streaming::g_interiors.isOpen() && !streaming::g_interiors.initLookupCache(8 * 1024))
		hud::log("gta_int.dspk: seek cache unavailable");
	return true;
}
static bool jobIndexInteriors() { return !streaming::g_interiors.isOpen() || streaming::g_interiors.indexStep(16); }
static bool jobOpenPlayer() { streaming::g_player.open("game:/models/player.dspk"); return true; }
static bool jobOpenAnim() { streaming::g_anim.open("game:/anim/anim.dspk"); return true; }
static bool jobPedBlock() {
	if (animstore::findBlock("ped") == animstore::NO_BLOCK &&
	    animstore::openFile("game:/anim/ped.ifp") == animstore::NO_BLOCK)
		hud::log("\x1b[31mped.ifp MISSING\x1b[39m");
	return true;
}
static bool jobHud() { return chud::initStep(); }
static bool jobZones() { zones::preload(); return true; }
static bool jobEntryExits() {
	if (!entryexits::init()) hud::log("entry_exits.denx missing");
	return true;
}
static bool jobCj() { return cj::initStep(); }
static bool jobPlayer() { cutscene::reset(); world::setArea(0); col::resetScene(); player::init(); return true; }
static bool jobRadar() { radar::prefetch(); return true; }
static bool jobTimeCycle() { return timecycle::loadStep(); }   // one weather (8 lines) per slice
static bool jobSky() {
	sky::loadStep();
	timecycle::update(player::g.x, player::g.y, player::g.z);   // first in-game frame has colours
	return true;
}
static bool jobWeather() { weather::init(); return true; }
static bool jobWorld() { return world::initStep(); }   // open world.dwld + LoadScene around the player
static bool jobCol() {                                 // collision index + records around the player
	if (!col::initStep()) return false;
	if (!cutscene::originalReady()) player::placeOnGround();
	return true;
}
static bool jobMissions() { missions::init(); return true; }
static bool jobScm() { scm_host::init(); return true; }
static bool jobPrologueText() {
	if (missions::newGame() && !TheText.loadMission("game:/text/american.gxt", "INTRO1"))
		hud::log("cutscene: INTRO1 text unavailable");
	return true;
}
static bool jobCutscene() {
	if (missions::newGame()) {
		if (cutscene::preloadOriginal("prolog1")) {
			cutscene::queueNext("prolog3", 0);
			world::setArea(cutscene::sceneArea());
			cutscene::placeOriginal();
		} else if (cutscene::preloadOriginal("prolog3")) {
			cutscene::queueNext(nullptr, 0);
			world::setArea(cutscene::sceneArea());
			cutscene::placeOriginal();
		}
	}
	return true;
}
static bool jobVehicles() { veh::init(); return vehdata::initStep(); }   // vehicles.dveh tables
static bool jobPeds() { return peds::initStep(); }        // peds.dped, first ped models, start-of-game crowd
static bool jobCutsceneActors() { return cutscene::preloadActorsStep(); }
static bool jobCutsceneVehicles() { return cutscene::preloadVehiclesStep(); }
static bool jobAudio() { return audio::initGameStep(); }   // surfaces, audio zones, in-game sounds
static bool jobReport() {
	char buf[96];
	mem::summary(buf, sizeof buf);
	hud::log("%s", buf);
	return true;
}

static bool (*const s_jobs[])() = {
	jobFreeFrontend,
	jobSplash,
	jobTune,
	jobOpenModels,
	jobCacheModels,
	jobIndexModels,
	jobOpenCutsceneModels,
	jobOpenInteriors,
	jobCacheInteriors,
	jobIndexInteriors,
	jobOpenPlayer,
	jobOpenAnim,
	jobPedBlock,
	jobCj,
	jobPlayer,
	jobWeather,
	jobTimeCycle,
	jobSky,
	jobHud,
	jobZones,
	jobEntryExits,
	jobMissions,
	jobScm,
	jobPrologueText,
	jobCutscene,
	jobRadar,
	jobWorld,
	jobCol,
	jobVehicles,
	jobPeds,
	jobCutsceneActors,
	jobCutsceneVehicles,
	jobAudio,
	jobReport,
};
static constexpr int NUM_JOBS = sizeof(s_jobs) / sizeof(s_jobs[0]);
static bool jobNextScene() {
	const char* next = cutscene::nextQueuedName();
	const int area = cutscene::nextQueuedArea();
	cutscene::queueNext(nullptr, 0);
	world::setArea(area);
	col::resetScene();
	if (cutscene::preloadOriginal(next)) {
		world::setArea(cutscene::sceneArea());
		cutscene::placeOriginal();
	} else {
		hud::log("cutscene: %s unavailable; returning to gameplay", next);
	}
	return true;
}
static int s_transitionWait;
static bool jobNextWorld() {
	if (!cutscene::originalReady()) return true;
	return world::preloadAreaStep(player::g.x, player::g.y, player::g.z) || ++s_transitionWait > 180;
}
static bool jobNextCol() {
	if (!cutscene::originalReady()) return true;
	return col::preloadAreaStep(player::g.x, player::g.y, player::g.z) || ++s_transitionWait > 300;
}
static bool (*const s_prologueJobs[])() = {
	jobNextScene, jobNextWorld, jobNextCol, jobCutsceneActors, jobCutsceneVehicles
};
static constexpr int NUM_PROLOGUE_JOBS = sizeof(s_prologueJobs) / sizeof(s_prologueJobs[0]);

void beginTitle() {
	s_mode = Mode::TITLE;
	s_phase = Phase::FADE_IN;
	s_progress = 0.0f;
	s_t0 = timing::vblanks();
	s_splash = loadSplash("game:/models/txd/loadscs.txd", "title_pc_US");
	hud::log("title: %s", s_splash ? "ok" : "FAILED");
}

void begin() {
	srand(timing::vblanks() * 1103515245u + timing::frameUs());
	s_mode = Mode::LOAD;
	s_splash = nullptr;
	s_phase = Phase::FADE_IN;
	s_step = 0;
	s_progress = 0.0f;
	s_t0 = timing::vblanks();
}

void beginPrologueTransition() {
	s_mode = Mode::PROLOGUE;
	s_splash = nullptr;
	s_phase = Phase::FADE_IN;
	s_step = s_transitionWait = 0;
	s_progress = 0.0f;
	s_t0 = timing::vblanks();
}

bool update() {
	const u32 now = timing::vblanks();
	if (s_mode == Mode::TITLE) {
		if (s_phase == Phase::FADE_IN && now - s_t0 >= FADE_VBLANKS)
			s_phase = Phase::HOLD;
		if (s_phase == Phase::HOLD && (now - s_t0 >= TITLE_VBLANKS || input::get().down)) {
			s_phase = Phase::FADE_OUT;
			s_fadeT0 = now;
		}
		return s_phase == Phase::FADE_OUT && now - s_fadeT0 >= FADE_VBLANKS;
	}

	// run jobs until this frame's budget is spent (at least one slice/frame)
	const u32 start = timing::ticks();
	const bool prologue = s_mode == Mode::PROLOGUE;
	const int count = prologue ? NUM_PROLOGUE_JOBS : NUM_JOBS;
	while (s_step < count) {
		if ((prologue ? s_prologueJobs : s_jobs)[s_step]()) s_step++;
		if (timing::usSince(start) >= WORK_US) break;
	}
	if (s_phase == Phase::FADE_IN && now - s_t0 >= FADE_VBLANKS)
		s_phase = Phase::LOADING;

	// the bar follows whichever is slower: real jobs or the minimum on-screen
	// time (keeps the artwork up for a moment like a console load would)
	const float stepF = (float)s_step / count;
	const float timeF = std::min((float)(now - s_t0) / (prologue ? 20 : MIN_VBLANKS), 1.0f);
	s_progress = 100.0f * std::min(stepF, timeF);

	if (s_phase != Phase::FADE_OUT && s_step == count && s_progress >= 100.0f) {
		s_phase = Phase::FADE_OUT;
		s_fadeT0 = now;
	}
	return s_phase == Phase::FADE_OUT && now - s_fadeT0 >= FADE_VBLANKS;
}

// CSprite2d::DrawBarChart: filled part in `color`, rest in color/2, black border
static void drawBar(float pct) {
	const float x = 50.0f, y = 480.0f - 40.0f, w = 180.0f, h = 10.0f, b = 2.0f;
	const float currX = x + w * std::clamp(pct, 0.0f, 100.0f) / 100.0f;
	sprite::rect({ x, y, currX, y + h }, BAR_COLOR);
	sprite::rect({ currX, y, x + w, y + h }, { 112, 112, 112, 255 });
	sprite::rect({ x, y, x + w, y + b }, { 0, 0, 0, 255 });
	sprite::rect({ x, y + h - b, x + w, y + h }, { 0, 0, 0, 255 });
	sprite::rect({ x, y, x + b, y + h }, { 0, 0, 0, 255 });
	sprite::rect({ x + w - b, y, x + w, y + h }, { 0, 0, 0, 255 });
}

void draw() {
	const sprite::Rect full{ -5.0f, -5.0f, 645.0f, 485.0f };
	sprite::beginFrame();
	if (s_splash) sprite::draw(s_splash, full, { 255, 255, 255, 255 });
	else sprite::rect(full, { 0, 0, 0, 255 });
	if (s_mode != Mode::PROLOGUE && s_progress > 0.0f && s_progress < 100.0f)
		drawBar(s_progress);

	float a = 0.0f;
	if (s_phase == Phase::FADE_IN)
		a = 1.0f - (float)(timing::vblanks() - s_t0) / FADE_VBLANKS;
	else if (s_phase == Phase::FADE_OUT)
		a = (float)(timing::vblanks() - s_fadeT0) / FADE_VBLANKS;
	if (a > 0.0f) {
		sprite::alpha((u8)(31.0f * std::min(a, 1.0f)));
		sprite::rect(full, { 0, 0, 0, 255 });
		sprite::alpha(31);
	}
	sprite::endFrame();
}

void end() {
	tex::unload(s_splash);
	s_splash = nullptr;
	sfx::tuneStop();
}

}
