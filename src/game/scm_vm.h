#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

// Complete compact GTA San Andreas SCM bytecode virtual machine (CTheScripts +
// CRunningScript + CStreamedScripts, third_party/gta-reversed/source/game_sa/Scripts/).
// Supports main.scm (paged LRU cache) + script.img (VER2 streamed scripts),
// 32 threads, 44 KB globals, all 20 SA parameter/array/string encodings,
// 230+ core gameplay opcode implementations, and a 5.2 KB ROM parameter-metadata
// table covering all 2,637 stock SA opcodes (0x0000..0x0A4E) so real main.scm
// scripts never desynchronize IP. Zero per-opcode dynamic allocation.
namespace scm {

constexpr int MAX_THREADS = 32;
constexpr int MAX_STACK_DEPTH = 8;
constexpr int MAX_LOCAL_VARS = 32;
constexpr int MAX_TIMERS = 2;
constexpr int MAX_MISSIONS = 200;
constexpr int MAX_STREAMED_ENTRIES = 96;
constexpr int MAX_STREAM_SLOTS = 4;
constexpr int PAGE_SIZE = 4096;
#ifdef GTASADS_DSI
constexpr int PAGE_COUNT = 8;        // 32 KB paged bytecode cache on DSi
#else
constexpr int PAGE_COUNT = 4;        // 16 KB paged bytecode cache on DS / host
#endif
constexpr int MAX_PARAMS = 16;

// GTA SA eScriptParameterType (RunningScript.h)
enum ParamType : uint8_t {
	PARAM_END = 0,
	PARAM_INT32 = 1,
	PARAM_GLOBAL_VAR = 2,
	PARAM_LOCAL_VAR = 3,
	PARAM_INT8 = 4,
	PARAM_INT16 = 5,
	PARAM_FLOAT = 6,
	PARAM_GLOBAL_ARR = 7,
	PARAM_LOCAL_ARR = 8,
	PARAM_SHORT_STR = 9,
	PARAM_GLOBAL_SHORT_STR = 10,
	PARAM_LOCAL_SHORT_STR = 11,
	PARAM_GLOBAL_SHORT_STR_ARR = 12,
	PARAM_LOCAL_SHORT_STR_ARR = 13,
	PARAM_PASCAL_STR = 14,
	PARAM_LONG_STR = 15,
	PARAM_GLOBAL_LONG_STR = 16,
	PARAM_LOCAL_LONG_STR = 17,
	PARAM_GLOBAL_LONG_STR_ARR = 18,
	PARAM_LOCAL_LONG_STR_ARR = 19,
};

union Param {
	int32_t i;
	uint32_t u;
	float f;
};

struct Header {
	bool valid;
	uint32_t fileSize;
	uint32_t globalBytes;
	uint32_t seg1UsedObjects;
	uint32_t numUsedObjects;
	uint32_t seg2Info;
	uint32_t mainSize;
	uint32_t largestMission;
	uint16_t numMissions;
	uint16_t numExclusiveMissions;
	uint32_t seg3Streamed;
	uint32_t numStreamed;
	uint32_t mainEntry;
	uint16_t scriptImgEntries;
};

struct Thread {
	char name[12];
	uint32_t baseIp;          // file offset for relative (negative) jumps
	uint32_t ip;              // current absolute file/buffer offset
	uint32_t stack[MAX_STACK_DEPTH];
	uint8_t stackDepth;
	int8_t streamSlot;        // -1 = main.scm / memBuf, 0..3 = loaded script.img slot
	Param locals[MAX_LOCAL_VARS + MAX_TIMERS]; // 32 = timerA, 33 = timerB (ms)
	uint32_t wakeTimeMs;
	uint8_t andOrState;       // 0 = none, 1..8 = AND, 21..28 = OR
	bool active;
	bool condResult;
	bool notFlag;
	bool isMission;
	bool usesCleanup;
	bool deathArrestCheck;
	bool doneDeathArrest;
	bool faulted;
	int32_t sceneSkipIp;
};

struct Stats {
	uint32_t commandsExecuted;
	uint32_t stubbedOpcodes;
	uint32_t ticks;
	uint32_t pageHits;
	uint32_t pageMisses;
	uint32_t unknownOpcodes;
	uint16_t lastUnknownOp;
	uint32_t lastUnknownIp;
	char lastUnknownThread[12];
	uint8_t activeThreads;
};

// Host bridge implemented by the game runtime (DS / PC / unit-test mock).
struct Host {
	virtual ~Host() = default;

	// Player & characters (player handle = 1, script peds = 100+)
	virtual void setPlayerPos(float x, float y, float z) { (void)x; (void)y; (void)z; }
	virtual void getPlayerPos(float& x, float& y, float& z) { x = y = z = 0.0f; }
	virtual void setPlayerHeading(float deg) { (void)deg; }
	virtual float getPlayerHeading() { return 0.0f; }
	virtual void setPlayerHealth(int hp) { (void)hp; }
	virtual int getPlayerHealth() { return 100; }
	virtual bool isPlayerDead() { return false; }
	virtual void setPlayerControl(bool on) { (void)on; }
	virtual void addMoney(int delta) { (void)delta; }
	virtual int getMoney() { return 0; }
	virtual void setWanted(int level, bool noDrop) { (void)level; (void)noDrop; }
	virtual void setMaxWanted(int level) { (void)level; }
	virtual void giveWeapon(int weaponId, int ammo) { (void)weaponId; (void)ammo; }
	virtual void setWeapon(int weaponId) { (void)weaponId; }
	virtual bool isPlayerInAnyCar() { return false; }
	virtual bool isPlayerInCar(int carHandle) { (void)carHandle; return false; }
	virtual bool isPlayerInModel(int modelId) { (void)modelId; return false; }
	virtual int getPlayerCarHandle() { return 0; }
	virtual void warpPlayerIntoCar(int carHandle) { (void)carHandle; }
	virtual bool isButtonPressed(int pad, int buttonId) { (void)pad; (void)buttonId; return false; }

	// Script NPCs / Characters
	virtual int createChar(int pedType, int modelId, float x, float y, float z) { (void)pedType; (void)modelId; (void)x; (void)y; (void)z; return 0; }
	virtual void deleteChar(int handle) { (void)handle; }
	virtual void releaseChar(int handle) { (void)handle; }
	virtual bool doesCharExist(int handle) { return handle == 1; }
	virtual bool isCharDead(int handle) { return handle == 1 ? isPlayerDead() : true; }
	virtual bool getCharPos(int handle, float& x, float& y, float& z) {
		if (handle == 1) { getPlayerPos(x, y, z); return true; }
		x = y = z = 0.0f; return false;
	}
	virtual void setCharPos(int handle, float x, float y, float z) { if (handle == 1) setPlayerPos(x, y, z); }
	virtual float getCharHeading(int handle) { return handle == 1 ? getPlayerHeading() : 0.0f; }
	virtual void setCharHeading(int handle, float deg) { if (handle == 1) setPlayerHeading(deg); }
	virtual int getCharHealth(int handle) { return handle == 1 ? getPlayerHealth() : 0; }
	virtual void setCharHealth(int handle, int hp) { if (handle == 1) setPlayerHealth(hp); }
	virtual void giveCharWeapon(int handle, int wep, int ammo) { if (handle == 1) giveWeapon(wep, ammo); }
	virtual void setCharWeapon(int handle, int wep) { if (handle == 1) setWeapon(wep); }
	virtual int getCharWeapon(int handle) { (void)handle; return 0; }
	virtual int getCharWeaponAmmo(int handle, int wep) { (void)handle; (void)wep; return 0; }
	virtual void taskGoToCoord(int handle, float x, float y, float z, int mode) { (void)handle; (void)x; (void)y; (void)z; (void)mode; }
	virtual void taskKillChar(int handle, int targetHandle) { (void)handle; (void)targetHandle; }
	virtual void taskClear(int handle) { (void)handle; }
	virtual int addBlipForChar(int charHandle) { (void)charHandle; return 0; }
	virtual int addBlipForObject(int objHandle) { (void)objHandle; return 0; }

	// Vehicles (returns script handle >= 1, or 0 on failure)
	virtual int createCar(int modelId, float x, float y, float z) { (void)modelId; (void)x; (void)y; (void)z; return 0; }
	virtual void deleteCar(int handle) { (void)handle; }
	virtual void releaseCar(int handle) { (void)handle; }
	virtual bool doesCarExist(int handle) { return !isCarDead(handle); }
	virtual bool isCarDead(int handle) { (void)handle; return true; }
	virtual bool getCarPos(int handle, float& x, float& y, float& z) { (void)handle; x = y = z = 0.0f; return false; }
	virtual void setCarPos(int handle, float x, float y, float z) { (void)handle; (void)x; (void)y; (void)z; }
	virtual float getCarHeading(int handle) { (void)handle; return 0.0f; }
	virtual void setCarHeading(int handle, float deg) { (void)handle; (void)deg; }
	virtual int getCarHealth(int handle) { (void)handle; return 0; }
	virtual void setCarHealth(int handle, int hp) { (void)handle; (void)hp; }
	virtual float getCarSpeed(int handle) { (void)handle; return 0.0f; }
	virtual bool isCarUpsideDown(int handle) { (void)handle; return false; }
	virtual void setCarEngineOn(int handle, bool on) { (void)handle; (void)on; }
	virtual void changeCarColour(int handle, int prim, int sec) { (void)handle; (void)prim; (void)sec; }
	virtual void explodeCar(int handle) { (void)handle; }

	// Objects, Pickups & Mission Spheres/Checkpoints
	virtual int createObject(int modelId, float x, float y, float z) { (void)modelId; (void)x; (void)y; (void)z; return 0; }
	virtual void deleteObject(int handle) { (void)handle; }
	virtual bool doesObjectExist(int handle) { (void)handle; return false; }
	virtual bool getObjectPos(int handle, float& x, float& y, float& z) { (void)handle; x = y = z = 0.0f; return false; }
	virtual void setObjectPos(int handle, float x, float y, float z) { (void)handle; (void)x; (void)y; (void)z; }
	virtual float getObjectHeading(int handle) { (void)handle; return 0.0f; }
	virtual void setObjectHeading(int handle, float deg) { (void)handle; (void)deg; }
	virtual int createCarGenerator(float x, float y, float z, float heading, int modelId, int prim, int sec) {
		(void)x; (void)y; (void)z; (void)heading; (void)modelId; (void)prim; (void)sec; return 0;
	}
	virtual void switchCarGenerator(int handle, int amount) { (void)handle; (void)amount; }
	virtual void onMissionCleanup() {}
	virtual int createPickup(int modelId, int type, float x, float y, float z, int ammo) {
		(void)modelId; (void)type; (void)x; (void)y; (void)z; (void)ammo; return 0;
	}
	virtual bool hasPickupCollected(int handle) { (void)handle; return false; }
	virtual void removePickup(int handle) { (void)handle; }
	virtual int addSphere(float x, float y, float z, float radius) { (void)x; (void)y; (void)z; (void)radius; return 0; }
	virtual void removeSphere(int handle) { (void)handle; }

	// World, time, weather, area, streaming, stats & entry-exits
	virtual void setTimeOfDay(int h, int m) { (void)h; (void)m; }
	virtual void getTimeOfDay(int& h, int& m) { h = 12; m = 0; }
	virtual void forceWeather(int w, bool now) { (void)w; (void)now; }
	virtual void releaseWeather() {}
	virtual void setArea(int area) { (void)area; }
	virtual int getArea() { return 0; }
	virtual float getGroundZ(float x, float y, float z) { (void)x; (void)y; return z; }
	virtual void switchEntryExit(const char* name, bool enable) { (void)name; (void)enable; }
	virtual void requestModel(int modelId) { (void)modelId; }
	virtual bool hasModelLoaded(int modelId) { (void)modelId; return true; }
	virtual void releaseModel(int modelId) { (void)modelId; }
	virtual void setIntStat(int statId, int value) { (void)statId; (void)value; }
	virtual int getIntStat(int statId) { (void)statId; return 0; }
	virtual void setFloatStat(int statId, float value) { (void)statId; (void)value; }
	virtual float getFloatStat(int statId) { (void)statId; return 0.0f; }

	// Camera, fade, cutscenes, text, audio & blips
	virtual void doFade(int durationMs, int dir) { (void)durationMs; (void)dir; }
	virtual bool isFading() { return false; }
	virtual void setFixedCamera(float x, float y, float z) { (void)x; (void)y; (void)z; }
	virtual void pointCameraAt(float x, float y, float z) { (void)x; (void)y; (void)z; }
	virtual void restoreCamera(bool jumpcut) { (void)jumpcut; }
	virtual void switchWidescreen(bool on) { (void)on; }
	virtual void loadCutscene(const char* name) { (void)name; }
	virtual bool hasCutsceneLoaded() { return true; }
	virtual void startCutscene() {}
	virtual uint32_t getCutsceneTimeMs() { return 0; }
	virtual bool hasCutsceneFinished() { return true; }
	virtual void clearCutscene() {}
	virtual void loadMissionText(const char* table) { (void)table; }
	virtual void printText(const char* key, int durationMs, int style) { (void)key; (void)durationMs; (void)style; }
	virtual void printBigNumber(const char* key, int number, int durationMs, int style) { (void)key; (void)number; (void)durationMs; (void)style; }
	virtual void playMissionPassedTune(int tuneId) { (void)tuneId; }
	virtual void clearPrints() {}
	virtual int addBlipForCoord(float x, float y, float z, int sprite) { (void)x; (void)y; (void)z; (void)sprite; return 0; }
	virtual int addBlipForCar(int carHandle) { (void)carHandle; return 0; }
	virtual bool doesBlipExist(int blipHandle) { return blipHandle > 0; }
	virtual void removeBlip(int blipHandle) { (void)blipHandle; }
	virtual void changeBlipColour(int blipHandle, int colour) { (void)blipHandle; (void)colour; }

	// Diagnostics & memory allocator hooks (defaults use malloc/free if null)
	virtual void* allocBytes(size_t bytes) { (void)bytes; return nullptr; }
	virtual void freeBytes(void* p) { (void)p; }
	virtual void log(const char* msg) { (void)msg; }
	virtual void onStubbedOpcode(uint16_t op) { (void)op; }
	virtual void onUnknownOpcode(uint16_t op, uint32_t ip, const char* threadName) {
		(void)op; (void)ip; (void)threadName;
	}
};

class Vm {
public:
	Vm() = default;
	~Vm() { shutdown(); }
	Vm(const Vm&) = delete;
	Vm& operator=(const Vm&) = delete;

	void setHost(Host* host) { m_host = host; }

	// Opens main.scm (paged cache) and optionally script.img (VER2 streamed scripts).
	bool openFile(const char* path);
	bool openScriptImg(const char* path);
	bool openBuffer(const uint8_t* data, uint32_t size, uint32_t globalBytes = 4096, bool parseSaHeader = false);
	void shutdown();

	bool ready() const { return m_ready; }
	const Header& header() const { return m_hdr; }
	const Stats& stats() const { return m_stats; }

	uint32_t missionOffset(uint16_t id) const;
	bool usedObjectName(int32_t negModelId, char out[25]);

	// Streamed scripts (script.img)
	bool loadStreamedScript(int id);
	bool isStreamedScriptLoaded(int id) const;
	int startStreamedScript(int id);
	void unloadStreamedScript(int id);

	// Thread lifecycle
	int startThread(uint32_t entryIp, uint32_t baseIp = 0, const char* name = "noname", bool isMission = false, int8_t streamSlot = -1);
	int startMission(uint16_t missionId);
	void stopAllThreads();
	void terminateByName(const char* name);

	// Advances all active threads by dtMs milliseconds (bounded per thread).
	void update(uint32_t dtMs, uint32_t maxOpsPerThread = 256);

	// Direct global variable access
	int32_t globalInt(uint32_t byteOffset) const;
	void setGlobalInt(uint32_t byteOffset, int32_t value);
	float globalFloat(uint32_t byteOffset) const;
	void setGlobalFloat(uint32_t byteOffset, float value);
	const uint8_t* globalSpace() const { return m_globals; }
	uint32_t globalSpaceSize() const { return m_globalBytes; }
	uint32_t missionFlagOffset() const { return m_missionFlagOff; }

	const Thread* thread(int idx) const {
		return (idx >= 0 && idx < MAX_THREADS) ? &m_threads[idx] : nullptr;
	}

private:
	struct Page {
		uint32_t block;
		uint32_t lastUse;
		uint8_t* data;
	};
	struct ImgEntry {
		uint32_t offset;
		uint32_t size;
		char name[24];
	};
	struct StreamSlot {
		int16_t scriptId;
		uint32_t size;
		uint8_t* data;
		bool fromHost;
	};

	bool allocStorage(uint32_t globalBytes, bool needPages);
	bool ensureStorage();
	bool parseHeader();
	bool readBytes(uint32_t off, void* dst, uint32_t len, int8_t streamSlot = -1);
	uint8_t readU8(Thread& t);
	int8_t readS8(Thread& t);
	uint16_t readU16(Thread& t);
	int16_t readS16(Thread& t);
	uint32_t readU32(Thread& t);
	int32_t readS32(Thread& t);
	float readF32(Thread& t);

	uint8_t* globalPtr(uint32_t byteOffset, uint32_t accessBytes);
	Param* varPtr(Thread& t, uint32_t accessBytes = 4);
	void readArrayInfo(Thread& t, bool advanceIp, uint16_t& base, int32_t& idx);
	void collectParams(Thread& t, int count);
	void storeParams(Thread& t, int count);
	void readTextLabel(Thread& t, char* out, uint8_t outCap);
	void readNewThreadParams(Thread& src, Thread& dst);
	bool skipOneParam(Thread& t, bool zeroIfVar);

	void updateCompareFlag(Thread& t, bool state);
	void updatePc(Thread& t, int32_t target);
	int stepThread(Thread& t);
	uint32_t nextRand();
	int findStreamSlot(int id) const;

	Host* m_host = nullptr;
	FILE* m_file = nullptr;
	FILE* m_imgFile = nullptr;
	const uint8_t* m_memBuf = nullptr;
	uint32_t m_memSize = 0;
	bool m_ready = false;
	Header m_hdr{};
	Stats m_stats{};

	uint8_t* m_globals = nullptr;
	uint32_t m_globalBytes = 0;
	uint8_t* m_pageMem = nullptr;
	bool m_globalsFromHost = false;
	bool m_pagesFromHost = false;
	Page m_pages[PAGE_COUNT]{};
	uint32_t m_pageClock = 0;
	uint32_t m_missionOffsets[MAX_MISSIONS]{};
	uint32_t m_missionFlagOff = 0;
	bool m_hasMissionFlag = false;
	bool m_missionRunning = false;

	ImgEntry m_imgDir[MAX_STREAMED_ENTRIES]{};
	uint16_t m_imgCount = 0;
	StreamSlot m_streamSlots[MAX_STREAM_SLOTS]{};

	Thread m_threads[MAX_THREADS]{};
	Param m_params[MAX_PARAMS]{};
	uint32_t m_timeMs = 0;
	uint32_t m_rng = 0x12345678u;
	int32_t m_switchVal = 0;
	int32_t m_switchCasesLeft = 0;
};

} // namespace scm
