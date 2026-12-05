#include "game/scm_vm.h"

#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <vector>

struct Builder {
	std::vector<uint8_t> buf;
	uint32_t pos() const { return (uint32_t)buf.size(); }
	void u8(uint8_t v) { buf.push_back(v); }
	void u16(uint16_t v) { u8((uint8_t)v); u8((uint8_t)(v >> 8)); }
	void u32(uint32_t v) { u16((uint16_t)v); u16((uint16_t)(v >> 16)); }
	void op(uint16_t code, bool neg = false) { u16((uint16_t)(code | (neg ? 0x8000u : 0u))); }
	void pI8(int8_t v) { u8(scm::PARAM_INT8); u8((uint8_t)v); }
	void pI16(int16_t v) { u8(scm::PARAM_INT16); u16((uint16_t)v); }
	void pI32(int32_t v) { u8(scm::PARAM_INT32); u32((uint32_t)v); }
	void pF32(float f) { u8(scm::PARAM_FLOAT); uint32_t b = 0; memcpy(&b, &f, 4); u32(b); }
	void pGlobal(uint16_t off) { u8(scm::PARAM_GLOBAL_VAR); u16(off); }
	void pLocal(uint16_t idx) { u8(scm::PARAM_LOCAL_VAR); u16(idx); }
	void pGlobalArr(uint16_t base, uint16_t idxVar, uint8_t size, uint8_t elemType, bool idxGlobal) {
		u8(scm::PARAM_GLOBAL_ARR);
		u16(base);
		u16(idxVar);
		u8(size);
		u8((uint8_t)((elemType & 0x7Fu) | (idxGlobal ? 0x80u : 0u)));
	}
	void pShortStr(const char* s) {
		u8(scm::PARAM_SHORT_STR);
		char tmp[8] = {};
		for (int i = 0; i < 8 && s[i]; i++) tmp[i] = s[i];
		for (int i = 0; i < 8; i++) u8((uint8_t)tmp[i]);
	}
	void pEnd() { u8(scm::PARAM_END); }
	void patchI32(uint32_t at, int32_t v) {
		uint32_t u = (uint32_t)v;
		buf[at] = (uint8_t)u;
		buf[at + 1] = (uint8_t)(u >> 8);
		buf[at + 2] = (uint8_t)(u >> 16);
		buf[at + 3] = (uint8_t)(u >> 24);
	}
};

struct MockHost : scm::Host {
	float px = 0, py = 0, pz = 0, phead = 0;
	int money = 0, clockH = 12, clockM = 0, weather = 0;
	int carCount = 0, lastCarModel = 0, blipCount = 0, removedBlips = 0;
	int unknownCount = 0;
	uint16_t lastUnknown = 0;
	char lastPrint[32] = {};
	char lastEntry[32] = {};
	bool lastEntryState = false;

	void setPlayerPos(float x, float y, float z) override { px = x; py = y; pz = z; }
	void getPlayerPos(float& x, float& y, float& z) override { x = px; y = py; z = pz; }
	void setPlayerHeading(float deg) override { phead = deg; }
	float getPlayerHeading() override { return phead; }
	void addMoney(int delta) override { money += delta; }
	int getMoney() override { return money; }
	int createCar(int modelId, float x, float y, float z) override {
		(void)x; (void)y; (void)z;
		lastCarModel = modelId;
		return ++carCount;
	}
	int addBlipForCoord(float x, float y, float z, int sprite) override {
		(void)x; (void)y; (void)z; (void)sprite;
		return ++blipCount;
	}
	void removeBlip(int h) override { if (h > 0) removedBlips++; }
	void setTimeOfDay(int h, int m) override { clockH = h; clockM = m; }
	void getTimeOfDay(int& h, int& m) override { h = clockH; m = clockM; }
	void forceWeather(int w, bool now) override { (void)now; weather = w; }
	void switchEntryExit(const char* name, bool en) override {
		snprintf(lastEntry, sizeof lastEntry, "%s", name);
		lastEntryState = en;
	}
	void printText(const char* key, int ms, int style) override {
		(void)ms; (void)style;
		snprintf(lastPrint, sizeof lastPrint, "%s", key);
	}
	void onUnknownOpcode(uint16_t op, uint32_t ip, const char* tn) override {
		(void)ip; (void)tn;
		unknownCount++;
		lastUnknown = op;
	}
};

static void testCoreLanguage() {
	// Tests arithmetic, casts, arrays, ANDOR (AND/OR/NOT), GOSUB/RETURN, WAIT, timers, SWITCH, threads.
	Builder b;
	// 0: SCRIPT_NAME "core"
	b.op(0x03A4); b.pShortStr("CORE");
	// $0 = 10; $4 = -3; $0 += $4 (7); $0 *= 6 (42)
	b.op(0x0004); b.pGlobal(0); b.pI8(10);
	b.op(0x0004); b.pGlobal(4); b.pI8(-3);
	b.op(0x0058); b.pGlobal(0); b.pGlobal(4);
	b.op(0x0010); b.pGlobal(0); b.pI8(6);
	// Cast float -> int -> global array[idx=2]
	b.op(0x0007); b.pLocal(0); b.pF32(12.75f);
	b.op(0x0090); b.pGlobal(8); b.pLocal(0);       // $8 = (int)12.75 = 12
	b.op(0x0006); b.pLocal(1); b.pI8(2);           // 1@ = 2
	b.op(0x0004); b.pGlobalArr(32, 1, 8, 0, false); b.pI16(1337); // $32[2] ($40) = 1337
	// Compound ANDOR (AND_2: $0 == 42 AND NOT ($8 > 20)) -> true -> skip else
	b.op(0x00D6); b.pI8(1); // ANDS_1 -> 2 conditions
	b.op(0x0038); b.pGlobal(0); b.pI8(42);
	b.op(0x0018, true); b.pGlobal(8); b.pI8(20);
	b.op(0x004D); uint32_t jf1 = b.pos() + 1; b.pI32(0);
	// GOSUB helper -> sets $12 = 99
	b.op(0x0050); uint32_t subCall = b.pos() + 1; b.pI32(0);
	// Spawn child thread with local arg 0@ = 77
	b.op(0x004F); uint32_t thrCall = b.pos() + 1; b.pI32(0); b.pI8(77); b.pEnd();
	// WAIT 100ms, then store timerA (32@) into $16, then SWITCH on $12 (99 -> sets $20 = 555)
	b.op(0x0001); b.pI16(100);
	b.op(0x008A); b.pGlobal(16); b.pLocal(32);
	b.op(0x0871); b.pGlobal(12); b.pI8(2); b.pI8(0); b.pI32(0);
	  b.pI8(10); uint32_t sw10 = b.pos() + 1; b.pI32(0);
	  b.pI8(99); uint32_t sw99 = b.pos() + 1; b.pI32(0);
	const uint32_t lblFail = b.pos();
	b.op(0x0004); b.pGlobal(20); b.pI16(-1);
	b.op(0x004E);
	const uint32_t lbl99 = b.pos();
	b.op(0x0004); b.pGlobal(20); b.pI16(555);
	b.op(0x004E);
	const uint32_t lblSub = b.pos();
	b.op(0x0004); b.pGlobal(12); b.pI8(99);
	b.op(0x0051);
	const uint32_t lblChild = b.pos();
	b.op(0x03A4); b.pShortStr("CHILD");
	b.op(0x008A); b.pGlobal(24); b.pLocal(0); // $24 = 0@ (77)
	b.op(0x004E);

	b.patchI32(jf1, (int32_t)lblFail);
	b.patchI32(subCall, (int32_t)lblSub);
	b.patchI32(thrCall, (int32_t)lblChild);
	b.patchI32(sw10, (int32_t)lblFail);
	b.patchI32(sw99, (int32_t)lbl99);

	scm::Vm vm;
	MockHost host;
	vm.setHost(&host);
	assert(vm.openBuffer(b.buf.data(), (uint32_t)b.buf.size(), 1024, false));
	assert(vm.startThread(0, 0, "main") >= 0);

	vm.update(16);
	assert(vm.globalInt(0) == 42);
	assert(vm.globalInt(8) == 12);
	assert(vm.globalInt(40) == 1337);
	assert(vm.globalInt(12) == 99);
	assert(vm.globalInt(24) == 77); // child thread ran!
	assert(vm.globalInt(20) == 0);  // main still waiting 100ms

	vm.update(120);
	assert(vm.globalInt(16) >= 120);
	assert(vm.globalInt(20) == 555);
	assert(vm.stats().activeThreads == 0);
	assert(vm.stats().unknownOpcodes == 0);
	printf("  [PASS] testCoreLanguage (%u ops)\n", vm.stats().commandsExecuted);
}

static void testVerticalMission() {
	// Vertical GTA SA mission: set clock/weather, spawn BMX, add blip, print prompt,
	// loop WAIT until player reaches (2495, -1670), then unlock house, award $350, finish.
	Builder b;
	b.op(0x03A4); b.pShortStr("TESTMSN");
	b.op(0x0180); b.pGlobal(0);                    // DECLARE_MISSION_FLAG $0
	b.op(0x0004); b.pGlobal(0); b.pI8(1);          // $ONMISSION = 1
	b.op(0x00C0); b.pI8(6); b.pI8(30);             // SET_TIME_OF_DAY 6 30
	b.op(0x01B6); b.pI8(2);                        // FORCE_WEATHER_NOW 2
	b.op(0x00A5); b.pI16(481); b.pF32(2246.0f); b.pF32(-1263.0f); b.pF32(23.5f); b.pLocal(0); // CREATE_CAR BMX -> 0@
	b.op(0x018A); b.pF32(2495.0f); b.pF32(-1670.0f); b.pF32(13.5f); b.pLocal(1);              // ADD_BLIP_FOR_COORD -> 1@
	b.op(0x00BC); b.pShortStr("INT_01"); b.pI16(5000); b.pI8(1);                              // PRINT_NOW
	const uint32_t loopIp = b.pos();
	b.op(0x0001); b.pI8(16);                       // WAIT 16
	b.op(0x00D6); b.pI8(0);
	b.op(0x00EC); b.pI8(1); b.pF32(2495.0f); b.pF32(-1670.0f); b.pF32(5.0f); b.pF32(5.0f); b.pI8(1);
	b.op(0x004D); b.pI32((int32_t)loopIp);         // GOTO_IF_FALSE loopIp
	b.op(0x0164); b.pLocal(1);                     // REMOVE_BLIP 1@
	b.op(0x07FB); b.pShortStr("CJHOUSE"); b.pI8(1);// SWITCH_ENTRY_EXIT "CJHOUSE" 1
	b.op(0x0109); b.pI8(0); b.pI16(350);           // ADD_SCORE 0 350
	b.op(0x00D8);                                  // MISSION_HAS_FINISHED
	b.op(0x004E);                                  // TERMINATE_THIS_SCRIPT

	scm::Vm vm;
	MockHost host;
	host.px = 2239.0f; host.py = -1262.0f; host.pz = 23.5f;
	vm.setHost(&host);
	assert(vm.openBuffer(b.buf.data(), (uint32_t)b.buf.size(), 1024, false));
	assert(vm.startThread(0, 0, "testmsn", true) >= 0);

	vm.update(16);
	assert(vm.globalInt(0) == 1);
	assert(host.clockH == 6 && host.clockM == 30);
	assert(host.weather == 2);
	assert(host.lastCarModel == 481 && host.carCount == 1);
	assert(host.blipCount == 1 && host.removedBlips == 0);
	assert(strcmp(host.lastPrint, "INT_01") == 0);
	assert(host.money == 0);

	// Still far away after another tick
	vm.update(32);
	assert(vm.globalInt(0) == 1);

	// Player arrives at Grove Street!
	host.px = 2494.5f; host.py = -1671.0f; host.pz = 13.5f;
	vm.update(32);
	assert(vm.globalInt(0) == 0);
	assert(host.removedBlips == 1);
	assert(strcmp(host.lastEntry, "CJHOUSE") == 0 && host.lastEntryState == true);
	assert(host.money == 350);
	assert(vm.stats().activeThreads == 0);
	printf("  [PASS] testVerticalMission ($%d, entry=%s, %u ops)\n", host.money, host.lastEntry, vm.stats().commandsExecuted);
}

static void testFaultIsolation() {
	Builder b;
	// Thread 0 executes unknown opcode 0x0FFF -> faults cleanly without breaking Thread 1
	b.op(0x03A4); b.pShortStr("BADTHR");
	b.op(0x0FFF);
	const uint32_t goodIp = b.pos();
	b.op(0x03A4); b.pShortStr("GOODTHR");
	b.op(0x0004); b.pGlobal(0); b.pI16(4242);
	b.op(0x004E);

	scm::Vm vm;
	MockHost host;
	vm.setHost(&host);
	assert(vm.openBuffer(b.buf.data(), (uint32_t)b.buf.size(), 256, false));
	assert(vm.startThread(0, 0, "bad") >= 0);
	assert(vm.startThread(goodIp, 0, "good") >= 0);
	vm.update(16);
	assert(host.unknownCount == 1 && host.lastUnknown == 0x0FFF);
	assert(vm.globalInt(0) == 4242);
	assert(vm.stats().unknownOpcodes == 1 && vm.stats().lastUnknownOp == 0x0FFF);
	assert(strcmp(vm.stats().lastUnknownThread, "badthr") == 0);
	printf("  [PASS] testFaultIsolation (unknown=0x%04X in '%s')\n",
	       vm.stats().lastUnknownOp, vm.stats().lastUnknownThread);
}

static void testRealMainScm() {
	scm::Vm vm;
	MockHost host;
	vm.setHost(&host);
	const char* path = "nitrofs/data/script/main.scm";
	if (!vm.openFile(path)) {
		printf("  [SKIP] testRealMainScm (%s not present)\n", path);
		return;
	}
	const scm::Header& h = vm.header();
	assert(h.valid);
	assert(h.globalBytes == 43808);
	assert(h.numMissions == 135);
	assert(h.numUsedObjects == 389);
	assert(vm.missionOffset(2) == 274916);
	assert(vm.missionOffset(11) == 455277);

	char objName[25] = {};
	assert(vm.usedObjectName(-1, objName) && objName[0] != '\0');

	// 1. Open script.img (79 real GTA SA streamed scripts)
	const bool hasImg = vm.openScriptImg("nitrofs/data/script/script.img");
	assert(hasImg && vm.header().scriptImgEntries == 79);
	assert(vm.loadStreamedScript(0) && vm.isStreamedScriptLoaded(0));

	// 2. Step REAL GTA SA MAIN startup script for 2,000+ ops with ZERO unknown-opcode faults!
	assert(vm.startThread(h.mainEntry, 0, "main") >= 0);
	for (int tick = 0; tick < 10; tick++) vm.update(16, 256);
	const uint32_t mainOps = vm.stats().commandsExecuted;
	const uint32_t mainUnk = vm.stats().unknownOpcodes;
	assert(mainOps >= 500);
	assert(mainUnk == 0);
	assert(strcmp(vm.thread(0)->name, "main") == 0);

	// 3. Step REAL GTA SA mission 2 (INTRO) with ZERO unknown-opcode faults!
	vm.stopAllThreads();
	assert(vm.startMission(2) >= 0);
	for (int tick = 0; tick < 10; tick++) vm.update(16, 256);
	const uint32_t introUnk = vm.stats().unknownOpcodes;
	assert(strcmp(vm.thread(0)->name, "intro") == 0);
	assert(vm.globalInt(0x0664) == 1);
	assert(introUnk == 0);

	// 4. Step REAL GTA SA mission 11 (INTRO1 - Big Smoke) with ZERO unknown-opcode faults!
	vm.stopAllThreads();
	assert(vm.startMission(11) >= 0);
	for (int tick = 0; tick < 10; tick++) vm.update(16, 256);
	assert(strcmp(vm.thread(0)->name, "intro1") == 0);
	assert(vm.stats().unknownOpcodes == 0);

	// 5. Launch and step a REAL streamed script from script.img!
	vm.stopAllThreads();
	const int stid = vm.startStreamedScript(0);
	assert(stid >= 0);
	vm.update(16, 64);
	assert(vm.stats().unknownOpcodes == 0);

	printf("  [PASS] testRealMainScm (missions=%u, scriptImg=%u, usedObj1='%s', totalOps=%u, stubbed=%u, unk=%u, pages hit=%u miss=%u)\n",
	       h.numMissions, h.scriptImgEntries, objName,
	       vm.stats().commandsExecuted, vm.stats().stubbedOpcodes, vm.stats().unknownOpcodes,
	       vm.stats().pageHits, vm.stats().pageMisses);
}

int main() {
	printf("Running SCM VM host tests...\n");
	testCoreLanguage();
	testVerticalMission();
	testFaultIsolation();
	testRealMainScm();
	printf("All SCM VM tests passed!\n");
	return 0;
}
