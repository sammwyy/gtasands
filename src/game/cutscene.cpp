#include "game/cutscene.h"

#include <nds.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "audio/audioengine.h"
#include "audio/aestream.h"
#include "game/anim.h"
#include "game/animstore.h"
#include "game/cj.h"
#include "game/collision.h"
#include "game/hud/chud.h"
#include "game/peds.h"
#include "game/pedmodel.h"
#include "game/player.h"
#include "game/text/gxt.h"
#include "game/vehicle.h"
#include "game/vehicledata.h"
#include "game/vehiclemodel.h"
#include "game/world.h"
#include "hud/hud.h"
#include "mem/mem.h"
#include "platform/input.h"
#include "platform/timing.h"
#include "render/sprite2d.h"

namespace cutscene {

static const Shot* s_shots;
static uint8_t s_count;
static uint32_t s_start, s_total;
static bool s_original, s_ready, s_placed, s_haveReturn, s_next;
static uint8_t s_stage;
static int s_cutArea;
static uint32_t s_audioTrack;
static char s_curName[20];
static char s_nextName[20];
static char s_chainAfter[20];
static int s_nextArea;
static int s_animBlock;
static float s_offset[3], s_root[3], s_return[4];
static uint32_t s_animTick;
static constexpr int MAX_CAM_KEYS = 128;
static constexpr int MAX_ACTORS = 12;
static constexpr int MAX_CARS = 4;
static constexpr float OBJ_Z_OFFSET = 1.0f; // CCutsceneMgr::SetupCutsceneToStart: ms_cutsceneOffset.z += 1.f

struct ScalarKey { uint16_t time; float val, incoming, outgoing; bool inValid, outValid; };
static ScalarKey s_scalar[2][MAX_CAM_KEYS];
static uint8_t s_scalarCount[2];
struct CamKey { uint16_t time; float xyz[3], incoming[3], outgoing[3]; bool inValid, outValid; };
static CamKey s_camera[2][MAX_CAM_KEYS];
static uint8_t s_camCount[2];
struct Subtitle { uint16_t from, to; char key[16]; };
static Subtitle s_subtitles[32];
static uint8_t s_subCount;
struct Actor {
	char model[24];
	char animation[24];
	bool cutsceneModel;
	int handle = -1;
	animstore::Clip* clip = nullptr;
	anim::Player player{};
	s32 world[anim::MAX_NODES * 12]{};
};
static Actor s_actors[MAX_ACTORS];
static uint8_t s_numActors;
static int s_actorStage;
static uint32_t s_actorWaitAt;
struct CarActor {
	char model[24];
	char animation[24];
	int vehModelId = 0;
	int id = -1;
	animstore::Clip* clip = nullptr;
	bool hasPrev = false;
	float prevPos[3] = {};
};
struct AttachBinding {
	int8_t propSlot;
	int8_t parentSlot;
	int16_t boneId;
};
static CarActor s_cars[MAX_CARS];
static uint8_t s_numCars;
static AttachBinding s_attach[8];
static uint8_t s_numAttach;
static int s_carStage;
static uint32_t s_carWaitAt;

static int resolveCutVehicleModelId(const char* name) {
	if (!strcasecmp(name, "cstaxi92") || !strcasecmp(name, "taxi")) return 420;
	if (!strcasecmp(name, "cscopcarla92") || !strcasecmp(name, "copcarla")) return 596;
	if (!strcasecmp(name, "csgreenwoo92") || !strcasecmp(name, "greenwoo")) return 492;
	if (!strcasecmp(name, "csglendale92") || !strcasecmp(name, "glendale")) return 466;
	if (!strcasecmp(name, "cspicador92") || !strcasecmp(name, "picador")) return 600;
	if (!strcasecmp(name, "csbmx92") || !strcasecmp(name, "bmx")) return 481;
	if (!strcasecmp(name, "csvoodoo92") || !strcasecmp(name, "voodoo")) return 412;
	return 0;
}

static bool resolveStockPedFallback(const char* csName, char* out, size_t cap) {
	struct Map { const char* cs; const char* ped; };
	static const Map k_map[] = {
		{ "cstenpenny", "tenpen" }, { "cshernandez", "hern" }, { "cspulaski", "pulaski" },
		{ "cssmoke", "smoke" }, { "cssweet", "sweet" }, { "csryder", "ryder" },
		{ "cskendl", "kendl" }, { "csogloc", "ogloc" }, { "csbdup", "bdup" },
		{ "cscesar", "cesar" }, { "cswoozie", "wuzimu" }, { "cstruth", "truth" },
	};
	for (const Map& m : k_map) {
		if (!strcasecmp(csName, m.cs)) {
			snprintf(out, cap, "%s", m.ped);
			return true;
		}
	}
	return false;
}

static uint32_t audioTrackForScene(const char* name) {
	if (!strcasecmp(name, "prolog1")) return 706;
	if (!strcasecmp(name, "prolog3")) return 708;
	if (!strcasecmp(name, "intro1a")) return 709;
	if (!strcasecmp(name, "intro1b")) return 710;
	return 0;
}

static int defaultAreaForScene(const char* name) {
	if (!strcasecmp(name, "prolog1")) return 14;
	if (!strcasecmp(name, "intro1a")) return 3;
	return 0;
}

static void positionCar(CarActor& car, uint32_t time) {
	if (car.id < 0 || !car.clip) return;
	s32 pos[3], quat[4];
	if (!anim::clipRootPose(animstore::entry(car.clip), time, pos, quat)) return;
	const float qlen = sqrtf((float)quat[0] * quat[0] + (float)quat[1] * quat[1] +
	                         (float)quat[2] * quat[2] + (float)quat[3] * quat[3]);
	if (qlen > 1.0f) {
		const float inv = 4096.0f / qlen;
		for (int k = 0; k < 4; k++) quat[k] = (s32)((float)quat[k] * inv);
	}
	s32 m[9];
	anim::quatToMat(quat, m);
	const float right[3] = { m[0] / 4096.0f, m[1] / 4096.0f, m[2] / 4096.0f };
	const float fwd[3] = { m[3] / 4096.0f, m[4] / 4096.0f, m[5] / 4096.0f };
	const float up[3] = { m[6] / 4096.0f, m[7] / 4096.0f, m[8] / 4096.0f };
	const float wx = s_offset[0] + pos[0] / 4096.0f;
	const float wy = s_offset[1] + pos[1] / 4096.0f;
	const float wz = s_offset[2] + OBJ_Z_OFFSET + pos[2] / 4096.0f;
	if (car.hasPrev) {
		const float ds = (wx - car.prevPos[0]) * fwd[0] + (wy - car.prevPos[1]) * fwd[1] + (wz - car.prevPos[2]) * fwd[2];
		veh::advanceCutsceneWheels(car.id, ds);
	}
	car.prevPos[0] = wx; car.prevPos[1] = wy; car.prevPos[2] = wz;
	car.hasPrev = true;
	veh::positionCutscene(car.id, wx, wy, wz, right, fwd, up);
}

static void releaseCars() {
	for (CarActor& car : s_cars) {
		if (car.id >= 0) veh::remove(car.id);
		animstore::release(car.clip);
		car.id = -1;
		car.clip = nullptr;
		car.hasPrev = false;
	}
	s_carStage = 0;
	s_numCars = 0;
	s_numAttach = 0;
}

static void releaseActors() {
	for (Actor& a : s_actors) {
		animstore::release(a.clip);
		pedmodel::release(a.handle);
		a.clip = nullptr;
		a.handle = -1;
	}
}

void reset() {
	releaseCars();
	releaseActors();
	s_shots = nullptr;
	s_count = 0;
	s_start = s_total = 0;
	s_original = s_ready = s_placed = false;
	s_haveReturn = s_next = false;
	s_stage = s_subCount = 0;
	s_numActors = 0;
	s_animBlock = animstore::NO_BLOCK;
	s_actorStage = 0;
}

static void begin(uint32_t total) {
	s_start = timing::vblanks();
	s_total = total;
	chud::invalidate();
	audio::setGameActive(false);
	if (s_original && s_audioTrack) aestream::play(s_audioTrack, 0.0f, false, false);
	hud::log("cutscene: start %s (%lu frames)", s_curName[0] ? s_curName : "shot", (unsigned long)total);
}

bool start(const Shot* shots, uint8_t count) {
	if (active() || !shots || !count || count > 16) return false;
	uint32_t total = 0;
	for (uint8_t i = 0; i < count; i++) {
		if (!shots[i].frames) return false;
		total += shots[i].frames;
	}
	if (total > 60 * 120) return false;
	s_shots = shots;
	s_count = count;
	begin(total);
	return true;
}

void stop() {
	if (active()) {
		const bool original = s_original;
		const bool follow = original && s_nextName[0] != '\0' && timing::vblanks() - s_start >= s_total;
		s_original = false;
		s_shots = nullptr;
		s_count = 0;
		s_total = 0;
		if (original) {
			aestream::stop();
			releaseCars();
			releaseActors();
			s_actorStage = 0;
			cj::setCutsceneBlock(animstore::NO_BLOCK);
			player::teleport(s_return[0], s_return[1], s_return[2], s_return[3]);
			if (!follow && world::area() != 0) world::setArea(0);
			if (!follow) s_nextName[0] = '\0';
			col::resetScene();
			s_ready = s_placed = false;
			s_next = follow;
		}
		chud::invalidate();
		audio::setGameActive(true);
		hud::log("cutscene: finished");
	}
}
bool active() { return s_shots || s_original; }
bool isOriginal() { return s_original; }
void queueNext(const char* name, int area) {
	if (name && name[0]) snprintf(s_nextName, sizeof s_nextName, "%s", name);
	else s_nextName[0] = '\0';
	s_nextArea = area;
}
void triggerChain(const char* first, const char* second) {
	if (!first || !first[0]) return;
	snprintf(s_nextName, sizeof s_nextName, "%s", first);
	s_nextArea = defaultAreaForScene(first);
	if (second && second[0]) snprintf(s_chainAfter, sizeof s_chainAfter, "%s", second);
	else s_chainAfter[0] = '\0';
	s_next = true;
}
const char* nextQueuedName() { return s_nextName[0] ? s_nextName : "prolog3"; }
int nextQueuedArea() { return s_nextArea; }
int sceneArea() { return s_cutArea; }
bool takeNextOriginal() {
	const bool next = s_next;
	s_next = false;
	return next;
}
bool originalReady() { return s_ready && s_placed; }

static void evalOriginalCam(uint32_t elapsed, float eye[3], float target[3], float* fovY, float* rollDeg);

static void syncAnchor(uint32_t elapsed) {
	float eye[3], target[3];
	evalOriginalCam(elapsed, eye, target, nullptr, nullptr);
	player::setCutsceneAnchor(target[0], target[1], target[2]);
}

void update(uint32_t keysDown) {
	if (!active()) return;
	const uint32_t elapsed = timing::vblanks() - s_start;
	if (s_original && elapsed < s_total) {
		const uint32_t dt = elapsed - s_animTick;
		if (dt) {
			cj::advance(dt);
			for (Actor& a : s_actors)
				if (a.clip) anim::advance(a.player, dt);
			for (int i = 0; i < s_numCars; i++) positionCar(s_cars[i], elapsed);
			syncAnchor(elapsed);
			s_animTick = elapsed;
		}
	}
	if (elapsed > 12 && (keysDown & (input::PAUSE | input::PRIMARY | input::SECONDARY))) {
		hud::log("cutscene: skipped");
		stop();
	} else if (elapsed >= s_total) stop();
}

static uint8_t shotAt(uint32_t& elapsed) {
	uint8_t i = 0;
	while (i + 1 < s_count && elapsed >= s_shots[i].frames) {
		elapsed -= s_shots[i].frames;
		i++;
	}
	return i;
}

const char* caption() {
	if (!active()) return nullptr;
	uint32_t elapsed = timing::vblanks() - s_start;
	if (s_original) {
		for (int i = 0; i < s_subCount; i++)
			if (elapsed >= s_subtitles[i].from && elapsed < s_subtitles[i].to)
				return (const char*)TheText.get(s_subtitles[i].key);
		return nullptr;
	}
	return s_shots[shotAt(elapsed)].caption;
}

static float evalScalarTrack(int track, uint32_t elapsed, float fallback) {
	const uint8_t count = s_scalarCount[track];
	if (!count) return fallback;
	const ScalarKey* keys = s_scalar[track];
	int k = 0;
	while (k + 1 < count && elapsed > keys[k + 1].time) k++;
	const int next = k + 1 < count ? k + 1 : k;
	const float t = next == k || keys[next].time == keys[k].time ? 0.0f :
		(float)(elapsed - keys[k].time) / (keys[next].time - keys[k].time);
	const bool spline = next != k && keys[k].outValid && keys[next].inValid;
	const float u = 1.0f - t;
	return spline ?
		u * u * u * keys[k].val + 3.0f * u * u * t * keys[k].outgoing +
		3.0f * u * t * t * keys[next].incoming + t * t * t * keys[next].val :
		keys[k].val + (keys[next].val - keys[k].val) * t;
}

static void evalOriginalCam(uint32_t elapsed, float eye[3], float target[3], float* fovY, float* rollDeg) {
	float* out[2] = { eye, target };
	for (int track = 0; track < 2; track++) {
		const CamKey* keys = s_camera[track];
		int k = 0;
		while (k + 1 < s_camCount[track] && elapsed > keys[k + 1].time) k++;
		const int next = k + 1 < s_camCount[track] ? k + 1 : k;
		const float t = next == k || keys[next].time == keys[k].time ? 0.0f :
			(float)(elapsed - keys[k].time) / (keys[next].time - keys[k].time);
		const bool spline = next != k && keys[k].outValid && keys[next].inValid;
		const float u = 1.0f - t;
		for (int j = 0; j < 3; j++)
			out[track][j] = s_offset[j] + (spline ?
				u * u * u * keys[k].xyz[j] + 3.0f * u * u * t * keys[k].outgoing[j] +
				3.0f * u * t * t * keys[next].incoming[j] + t * t * t * keys[next].xyz[j] :
				keys[k].xyz[j] + (keys[next].xyz[j] - keys[k].xyz[j]) * t);
	}
	if (fovY) {
		// SA .dat stores horizontal FOV (degrees); convert to 4:3 vertical FOV for gluPerspective.
		float fovH = evalScalarTrack(0, elapsed, 70.0f);
		if (!isfinite(fovH) || fovH < 20.0f) fovH = 20.0f;
		if (fovH > 110.0f) fovH = 110.0f;
		float fy = 2.0f * atanf(tanf(fovH * (0.5f * 3.14159265f / 180.0f)) * (192.0f / 256.0f)) * (180.0f / 3.14159265f);
		if (fy < 18.0f) fy = 18.0f;
		if (fy > 85.0f) fy = 85.0f;
		*fovY = fy;
	}
	if (rollDeg) {
		float roll = evalScalarTrack(1, elapsed, 0.0f);
		if (!isfinite(roll) || fabsf(roll) > 90.0f) roll = 0.0f;
		*rollDeg = roll;
	}
}

bool view(float eye[3], float target[3], float* fovY, float* rollDeg) {
	if (!active()) return false;
	uint32_t elapsed = timing::vblanks() - s_start;
	if (s_original) {
		evalOriginalCam(elapsed, eye, target, fovY, rollDeg);
		return true;
	}
	if (fovY) *fovY = 60.0f;
	if (rollDeg) *rollDeg = 0.0f;
	const uint8_t i = shotAt(elapsed);
	const Shot& a = s_shots[i];
	const Shot& b = s_shots[i + (i + 1 < s_count ? 1 : 0)];
	const float t = i + 1 < s_count ? (float)elapsed / a.frames : 0.0f;
	for (int j = 0; j < 3; j++) {
		eye[j] = a.eye[j] + (b.eye[j] - a.eye[j]) * t;
		target[j] = a.target[j] + (b.target[j] - a.target[j]) * t;
	}
	return true;
}

static bool readTrack(FILE* f, int section) {
	char line[256];
	if (!fgets(line, sizeof line, f)) return false;
	const int n = atoi(line);
	if (n < 2 || n > MAX_CAM_KEYS) return false;
	for (int i = 0; i < n; i++) {
		if (!fgets(line, sizeof line, f)) return false;
		float v[10];
		char* p = line;
		for (int j = 0; j < (section >= 2 ? 10 : 4); j++) {
			char* end;
			char* start = p;
			v[j] = strtof(start, &end);
			if (end == start) return false;
			p = strchr(end, ',');
			if (!p) return false;
			p++;
		}
		if (section < 2) {
			ScalarKey& k = s_scalar[section][i];
			if (!isfinite(v[0]) || v[0] < 0.0f || v[0] > 120.0f) return false;
			k.time = (uint16_t)(v[0] * 60.0f + 0.5f);
			if (!isfinite(v[1]) || fabsf(v[1]) > 360.0f) return false;
			k.val = v[1];
			k.incoming = v[2];
			k.outgoing = v[3];
			k.inValid = isfinite(k.incoming) && fabsf(k.incoming) <= 360.0f;
			k.outValid = isfinite(k.outgoing) && fabsf(k.outgoing) <= 360.0f;
			if (i && k.time < s_scalar[section][i - 1].time) return false;
		} else {
			CamKey& k = s_camera[section - 2][i];
			if (!isfinite(v[0]) || v[0] < 0.0f || v[0] > 120.0f) return false;
			k.time = (uint16_t)(v[0] * 60.0f + 0.5f);
			for (int j = 0; j < 3; j++) {
				if (!isfinite(v[j + 1]) || fabsf(v[j + 1]) > 500.0f) return false;
				k.xyz[j] = v[j + 1];
			}
			k.inValid = k.outValid = true;
			for (int j = 0; j < 3; j++) {
				k.incoming[j] = v[j + 4];
				k.outgoing[j] = v[j + 7];
				k.inValid &= isfinite(k.incoming[j]) && fabsf(k.incoming[j]) <= 500.0f;
				k.outValid &= isfinite(k.outgoing[j]) && fabsf(k.outgoing[j]) <= 500.0f;
			}
			if (i && k.time < s_camera[section - 2][i - 1].time) return false;
		}
	}
	if (section < 2) s_scalarCount[section] = (uint8_t)n;
	else s_camCount[section - 2] = (uint8_t)n;
	return fgets(line, sizeof line, f) && line[0] == ';';
}

bool preloadOriginal(const char* name) {
	releaseCars();
	releaseActors();
	s_actorStage = 0;
	s_ready = false;
	s_scalarCount[0] = s_scalarCount[1] = 0;
	s_camCount[0] = s_camCount[1] = s_subCount = 0;
	s_numActors = s_numCars = s_numAttach = 0;
	if (!name || strlen(name) > 16) return false;
	for (const char* p = name; *p; p++)
		if (!(*p >= 'a' && *p <= 'z') && !(*p >= '0' && *p <= '9')) return false;
	snprintf(s_curName, sizeof s_curName, "%s", name);
	s_stage = strcmp(name, "prolog1") == 0 ? 0 : 1;
	s_cutArea = defaultAreaForScene(name);
	s_audioTrack = audioTrackForScene(name);
	char path[64], line[256];
	snprintf(path, sizeof path, "game:/anim/cuts/%s.cut", name);
	FILE* f = fopen(path, "rb");
	bool offset = false;
	enum Sec { SEC_NONE, SEC_MODEL, SEC_TEXT, SEC_ATTACH } sec = SEC_NONE;
	while (f && fgets(line, sizeof line, f)) {
		if (sscanf(line, "offset %f %f %f", &s_offset[0], &s_offset[1], &s_offset[2]) == 3)
			offset = true;
		if (!strncmp(line, "model", 5)) { sec = SEC_MODEL; continue; }
		if (!strncmp(line, "text", 4)) { sec = SEC_TEXT; continue; }
		if (!strncmp(line, "attach", 6)) { sec = SEC_ATTACH; continue; }
		if (sec != SEC_NONE && !strncmp(line, "end", 3)) { sec = SEC_NONE; continue; }
		if (sec == SEC_MODEL) {
			int slotFlag = 0;
			char mdlName[24] = {}, animName[24] = {};
			if (sscanf(line, "%d , %23[^,\r\n ] , %23[^,\r\n ]", &slotFlag, mdlName, animName) == 3) {
				if (!strcasecmp(mdlName, "csplay")) continue; // CJ driven by cj::startCutsceneClip
				const int vehId = resolveCutVehicleModelId(mdlName);
				if (vehId > 0) {
					if (s_numCars < MAX_CARS) {
						CarActor& car = s_cars[s_numCars++];
						car = {};
						snprintf(car.model, sizeof car.model, "%s", mdlName);
						snprintf(car.animation, sizeof car.animation, "%s", animName);
						car.vehModelId = vehId;
					}
				} else if (s_numActors < MAX_ACTORS) {
					Actor& a = s_actors[s_numActors++];
					a = {};
					char stockPed[24];
					if (resolveStockPedFallback(mdlName, stockPed, sizeof stockPed)) {
						snprintf(a.model, sizeof a.model, "%s", stockPed);
						a.cutsceneModel = false;
					} else {
						snprintf(a.model, sizeof a.model, "%s", mdlName);
						a.cutsceneModel = true;
					}
					snprintf(a.animation, sizeof a.animation, "%s", animName);
				}
			}
		} else if (sec == SEC_TEXT && s_subCount < 32) {
			unsigned from, duration;
			char key[16];
			if (sscanf(line, "%u,%u,%15[A-Za-z0-9@_]", &from, &duration, key) == 3 &&
			    from < 120000 && duration < 120000 && from + duration <= 120000) {
				Subtitle& sub = s_subtitles[s_subCount++];
				sub.from = (uint16_t)(from * 60 / 1000);
				sub.to = (uint16_t)((from + duration) * 60 / 1000);
				snprintf(sub.key, sizeof sub.key, "%s", key);
			}
		} else if (sec == SEC_ATTACH && s_numAttach < 8) {
			int propId = -1, parentId = -1, boneId = 0;
			if (sscanf(line, "%d, %d, %d", &propId, &parentId, &boneId) == 3 && propId >= 0 && parentId >= 0) {
				s_attach[s_numAttach++] = { (int8_t)propId, (int8_t)parentId, (int16_t)boneId };
			}
		}
	}
	if (f) fclose(f);
	if (!offset) return false;
	snprintf(path, sizeof path, "game:/anim/cuts/%s.dat", name);
	f = fopen(path, "rb");
	bool camera = f != nullptr;
	for (int i = 0; camera && i < 4; i++) camera = readTrack(f, i);
	if (f) fclose(f);
	if (!camera || !s_camCount[0] || !s_camCount[1]) return false;
	s_total = s_camera[0][s_camCount[0] - 1].time;
	if (s_total < 60 || s_total > 60 * 120) return false;
	snprintf(path, sizeof path, "game:/anim/cuts/%s.ifp", name);
	s_animBlock = animstore::findBlock(name);
	if (s_animBlock == animstore::NO_BLOCK) s_animBlock = animstore::openFile(path);
	animstore::Clip* clip = animstore::acquire(s_animBlock, "csplay");
	if (!clip) return false;
	s32 root[3];
	const bool valid = anim::clipRootStart(animstore::entry(clip), root);
	if (valid) {
		for (int i = 0; i < 3; i++) s_root[i] = root[i] / 4096.0f;
	}
	animstore::release(clip);
	s_ready = valid;
	if (valid && s_chainAfter[0] && strcasecmp(name, s_chainAfter) != 0) {
		snprintf(s_nextName, sizeof s_nextName, "%s", s_chainAfter);
		s_nextArea = defaultAreaForScene(s_chainAfter);
		s_chainAfter[0] = '\0';
	}
	hud::log("cutscene: %s %s (%u actors, %u cars)", name, valid ? "loaded" : "invalid", s_numActors, s_numCars);
	return valid;
}

bool preloadActorsStep() {
	if (!s_ready || !s_placed) return true;
	if (!s_actorStage) {
		peds::suspendForCutscene();
		for (int i = 0; i < s_numActors; i++) {
			Actor& a = s_actors[i];
			a.handle = pedmodel::requestCutscene(a.model, a.cutsceneModel);
		}
		s_actorStage = 1;
		s_actorWaitAt = timing::vblanks();
		return false;
	}
	pedmodel::update();
	bool waiting = false;
	for (int i = 0; i < s_numActors; i++) {
		const Actor& a = s_actors[i];
		const pedmodel::Model* m = pedmodel::get(a.handle);
		waiting |= m && (m->state == pedmodel::STATE_PENDING || m->state == pedmodel::STATE_TEXTURES);
	}
	if (waiting && timing::vblanks() - s_actorWaitAt < 180) return false;
	for (int i = 0; i < s_numActors; i++) {
		Actor& a = s_actors[i];
		const pedmodel::Model* m = pedmodel::get(a.handle);
		a.clip = m && pedmodel::ready(a.handle) ? animstore::acquire(s_animBlock, a.animation) : nullptr;
		if (a.clip && anim::play(a.player, m->skel, animstore::entry(a.clip))) {
			a.player.loop = 0;
			hud::log("cutscene actor %s: ready", a.model);
		} else {
			hud::log("cutscene actor %s: missing h=%d state=%d clip=%d",
			         a.model, a.handle, m ? m->state : -1, a.clip != nullptr);
			animstore::release(a.clip);
			pedmodel::release(a.handle);
			a.clip = nullptr;
			a.handle = -1;
		}
	}
	return true;
}

bool preloadVehiclesStep() {
	if (!s_ready || !s_placed) return true;
	if (!s_carStage) {
		for (int i = 0; i < s_numCars; i++) {
			CarActor& car = s_cars[i];
			car.clip = animstore::acquire(s_animBlock, car.animation);
			const int index = vehdata::findModel(car.vehModelId);
			if (car.clip && index >= 0)
				car.id = veh::spawn(index, s_offset[0], s_offset[1], s_offset[2], 0.0f, -1, car.model);
			positionCar(car, 0);
		}
		s_carStage = 1;
		s_carWaitAt = timing::vblanks();
		return false;
	}
	vehmdl::update();
	bool waiting = false;
	for (int i = 0; i < s_numCars; i++) {
		CarActor& car = s_cars[i];
		if (car.id < 0) continue;
		const veh::Vehicle* v = veh::get(car.id);
		const vehmdl::Model* m = v ? vehmdl::get(v->model) : nullptr;
		if (m && (m->state == vehmdl::STATE_PENDING || m->state == vehmdl::STATE_TEXTURES)) waiting = true;
		else if (!veh::prepareCutscene(car.id)) {
			hud::log("cutscene car %s: missing", car.model);
			veh::remove(car.id);
			car.id = -1;
		}
	}
	if (waiting && timing::vblanks() - s_carWaitAt < 180) return false;
	if (waiting)
		for (int i = 0; i < s_numCars; i++) {
			CarActor& car = s_cars[i];
			const veh::Vehicle* v = veh::get(car.id);
			if (!v || vehmdl::ready(v->model)) continue;
			hud::log("cutscene car %s: timed out", car.model);
			veh::remove(car.id);
			car.id = -1;
		}
	for (int i = 0; i < s_numCars; i++)
		if (s_cars[i].id >= 0) hud::log("cutscene car %s: ready", s_cars[i].model);
	return true;
}

bool placeOriginal() {
	if (!s_ready || s_placed) return false;
	if (!s_haveReturn) {
		s_return[0] = player::g.x;
		s_return[1] = player::g.y;
		s_return[2] = player::g.z;
		s_return[3] = player::g.heading;
		s_haveReturn = true;
	}
	syncAnchor(0);
	s_placed = true;
	return true;
}

bool startOriginal() {
	if (!s_ready || !s_placed || active()) return false;
	s_original = true;
	s_animTick = 0;
	cj::setCutsceneBlock(s_animBlock);
	cj::startCutsceneClip("csplay");
	for (Actor& a : s_actors)
		if (a.clip) anim::setTime(a.player, 0);
	for (int i = 0; i < s_numCars; i++) positionCar(s_cars[i], 0);
	syncAnchor(0);
	peds::suspendForCutscene();
	begin(s_total);
	return true;
}

void drawPlayer(float x, float y, float z) {
	if (!s_original) return;
	cj::drawCutscene(s_offset[0] - x, s_offset[1] - y, s_offset[2] + OBJ_Z_OFFSET - z);
}

void drawActors(float x, float y, float z) {
	if (!s_original) return;
	float eye[3], target[3], fovY = 60.0f;
	if (!view(eye, target, &fovY)) return;
	const float dir[3] = { target[0] - eye[0], target[1] - eye[1], target[2] - eye[2] };
	const float dirLength = sqrtf(dir[0] * dir[0] + dir[1] * dir[1] + dir[2] * dir[2]);
	const float coneTan = tanf(fovY * (0.5f * 3.14159265f / 180.0f)) * (256.0f / 192.0f) * 1.15f;
	MATRIX_STORE = pedmodel::SLOT_VIEW;
	for (int ai = 0; ai < s_numActors; ai++) {
		Actor& a = s_actors[ai];
		const pedmodel::Model* m = pedmodel::get(a.handle);
		if (!a.clip || !m || !pedmodel::ready(a.handle)) continue;
		s32 root[3];
		if (dirLength > 0.001f && anim::rootTranslation(a.player, m->skel, a.player.time, root)) {
			const float dx = s_offset[0] + root[0] / 4096.0f - eye[0];
			const float dy = s_offset[1] + root[1] / 4096.0f - eye[1];
			const float dz = s_offset[2] + OBJ_Z_OFFSET + root[2] / 4096.0f - eye[2];
			const float forward = (dx * dir[0] + dy * dir[1] + dz * dir[2]) / dirLength;
			const float pad = m->skel->numBones <= 4 ? 1.5f : 3.5f;
			const float radius = (forward > 0.0f ? forward * coneTan : 0.0f) + pad;
			if (forward < -pad || forward > 80.0f ||
			    dx * dx + dy * dy + dz * dz - forward * forward > radius * radius) continue;
		}
		mem::Scratch scratch;
		anim::Local* local = (anim::Local*)scratch.alloc(sizeof(anim::Local) * m->skel->numBones);
		if (!local) continue;
		anim::sampleLocal(m->skel, a.player, local);
		const anim::Local* poses = local;
		const s32 weight = 4096;
		anim::blendWorld(m->skel, &poses, &weight, 1, a.world);
		MATRIX_RESTORE = pedmodel::SLOT_VIEW;
		glTranslatef(s_offset[0] - x, s_offset[2] + OBJ_Z_OFFSET - z, -(s_offset[1] - y));
		glRotatef(-90.0f, 1.0f, 0.0f, 0.0f);
		// Apply .cut `attach` prop-to-bone binding if this actor/prop attaches to an evaluated parent bone
		for (int bi = 0; bi < s_numAttach; bi++) {
			const AttachBinding& ab = s_attach[bi];
			if (ab.propSlot == ai && ab.parentSlot >= 0 && ab.parentSlot < ai) {
				const pedmodel::Model* pm = pedmodel::get(s_actors[ab.parentSlot].handle);
				if (pm && pm->skel) {
					for (int b = 0; b < pm->skel->numBones; b++) {
						if (pm->skel->nodes[b].boneId == ab.boneId) {
							glMultMatrix4x3((const m4x3*)(s_actors[ab.parentSlot].world + b * 12));
							break;
						}
					}
				}
				break;
			}
		}
		MATRIX_STORE = pedmodel::SLOT_ENTITY;
		pedmodel::draw(*m, a.world);
	}
	MATRIX_RESTORE = pedmodel::SLOT_VIEW;
	pedmodel::endDraw();
}

#ifdef GTASADS_DEBUG
uint32_t elapsed() { return active() ? timing::vblanks() - s_start : 0; }
uint32_t total() { return s_total; }
uint8_t stage() { return s_stage; }
void debugSeek(uint32_t frame) {
	if (!s_original) return;
	if (frame > s_total) frame = s_total;
	s_start = timing::vblanks() - frame;
	s_animTick = frame;
	cj::setCutsceneTime((int32_t)frame);
	for (Actor& a : s_actors)
		if (a.clip) anim::setTime(a.player, (int32_t)frame);
	for (int i = 0; i < s_numCars; i++) positionCar(s_cars[i], frame);
	syncAnchor(frame);
}
#endif

void drawOverlay() {
	if (!active()) return;
	uint32_t elapsed = timing::vblanks() - s_start;
	sprite::beginFrame();
	sprite::rect({ 0, 0, 640, 46 }, { 0, 0, 0 });
	sprite::rect({ 0, 434, 640, 480 }, { 0, 0, 0 });
	const uint32_t remaining = elapsed < s_total ? s_total - elapsed : 0;
	uint32_t fade = elapsed < 15 ? 15 - elapsed : remaining < 15 ? 15 - remaining : 0;
	if (fade) {
		sprite::alpha((uint8_t)(fade * 31 / 15));
		sprite::rect({ 0, 0, 640, 480 }, { 0, 0, 0 });
	}
	sprite::endFrame();
}

}
