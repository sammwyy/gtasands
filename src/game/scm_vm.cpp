#include "game/scm_vm.h"

#include <ctype.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace scm {

#include "game/scm_opcodes_table.inc"

static constexpr float DEG_TO_RAD = 3.14159265358979323846f / 180.0f;
static constexpr float RAD_TO_DEG = 180.0f / 3.14159265358979323846f;

static void copyLowerName(char dst[12], const char* src) {
	int i = 0;
	for (; i < 11 && src && src[i]; i++)
		dst[i] = (char)tolower((unsigned char)src[i]);
	dst[i] = '\0';
}

static bool eqNoCase(const char* a, const char* b) {
	if (!a || !b) return false;
	while (*a && *b) {
		if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
		a++; b++;
	}
	return *a == *b;
}

static inline uint16_t le16(const uint8_t* p) {
	return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t le32(const uint8_t* p) {
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	       ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

// --- Storage & Paged Bytecode Cache -----------------------------------------

bool Vm::allocStorage(uint32_t globalBytes, bool needPages) {
	if (globalBytes < 64) globalBytes = 64;
	if (globalBytes > 128 * 1024) return false;
	m_globals = (uint8_t*)(m_host ? m_host->allocBytes(globalBytes) : nullptr);
	m_globalsFromHost = m_globals != nullptr;
	if (!m_globals) m_globals = (uint8_t*)malloc(globalBytes);
	if (!m_globals) return false;
	memset(m_globals, 0, globalBytes);
	m_globalBytes = globalBytes;

	if (needPages) {
		const size_t total = (size_t)PAGE_COUNT * PAGE_SIZE;
		m_pageMem = (uint8_t*)(m_host ? m_host->allocBytes(total) : nullptr);
		m_pagesFromHost = m_pageMem != nullptr;
		if (!m_pageMem) m_pageMem = (uint8_t*)malloc(total);
		if (!m_pageMem) return false;
		for (int i = 0; i < PAGE_COUNT; i++) {
			m_pages[i].block = UINT32_MAX;
			m_pages[i].lastUse = 0;
			m_pages[i].data = m_pageMem + i * PAGE_SIZE;
		}
	}
	return true;
}

void Vm::shutdown() {
	if (m_file) {
		fclose(m_file);
		m_file = nullptr;
	}
	if (m_imgFile) {
		fclose(m_imgFile);
		m_imgFile = nullptr;
	}
	for (StreamSlot& s : m_streamSlots) {
		if (s.data) {
			if (s.fromHost && m_host) m_host->freeBytes(s.data);
			else free(s.data);
		}
		s = { -1, 0, nullptr, false };
	}
	m_imgCount = 0;
	if (m_globals) {
		if (m_globalsFromHost && m_host) m_host->freeBytes(m_globals);
		else free(m_globals);
		m_globals = nullptr;
		m_globalsFromHost = false;
	}
	if (m_pageMem) {
		if (m_pagesFromHost && m_host) m_host->freeBytes(m_pageMem);
		else free(m_pageMem);
		m_pageMem = nullptr;
		m_pagesFromHost = false;
	}
	m_memBuf = nullptr;
	m_memSize = 0;
	m_globalBytes = 0;
	m_ready = false;
	m_hdr = {};
	m_stats = {};
	m_pageClock = 0;
	m_missionFlagOff = 0;
	m_hasMissionFlag = false;
	m_missionRunning = false;
	memset(m_pages, 0, sizeof m_pages);
	memset(m_missionOffsets, 0, sizeof m_missionOffsets);
	memset(m_imgDir, 0, sizeof m_imgDir);
	memset(m_threads, 0, sizeof m_threads);
}

bool Vm::ensureStorage() {
	if (m_globals && (m_memBuf || m_pageMem)) return true;
	const uint32_t gBytes = m_hdr.globalBytes ? m_hdr.globalBytes : m_globalBytes;
	if (!allocStorage(gBytes, m_file != nullptr)) return false;
	if (m_file && m_hdr.valid) {
		if (fseek(m_file, 0, SEEK_SET) == 0) {
			const size_t n = fread(m_globals, 1, m_globalBytes, m_file);
			if (n < m_globalBytes) memset(m_globals + n, 0, m_globalBytes - n);
		}
	} else if (m_memBuf && m_hdr.valid && m_hdr.globalBytes <= m_memSize) {
		memcpy(m_globals, m_memBuf, m_hdr.globalBytes);
	}
	return true;
}

bool Vm::readBytes(uint32_t off, void* dst, uint32_t len, int8_t streamSlot) {
	if (len == 0) return true;
	if (streamSlot >= 0 && streamSlot < MAX_STREAM_SLOTS) {
		const StreamSlot& s = m_streamSlots[streamSlot];
		if (!s.data || off > s.size || len > s.size - off) return false;
		memcpy(dst, s.data + off, len);
		return true;
	}
	if (m_memBuf) {
		if (off > m_memSize || len > m_memSize - off) return false;
		memcpy(dst, m_memBuf + off, len);
		return true;
	}
	if (!m_file || off >= m_hdr.fileSize) return false;
	if (!m_pageMem) {
		return fseek(m_file, (long)off, SEEK_SET) == 0 && fread(dst, 1, len, m_file) == len;
	}
	uint8_t* out = (uint8_t*)dst;
	while (len > 0) {
		const uint32_t blk = off / PAGE_SIZE;
		const uint32_t inPage = off % PAGE_SIZE;
		uint32_t chunk = PAGE_SIZE - inPage;
		if (chunk > len) chunk = len;

		int hit = -1;
		for (int i = 0; i < PAGE_COUNT; i++) {
			if (m_pages[i].block == blk) { hit = i; break; }
		}
		if (hit >= 0) {
			m_stats.pageHits++;
			m_pages[hit].lastUse = ++m_pageClock;
		} else {
			m_stats.pageMisses++;
			int victim = 0;
			for (int i = 1; i < PAGE_COUNT; i++)
				if (m_pages[i].block == UINT32_MAX || m_pages[i].lastUse < m_pages[victim].lastUse) {
					victim = i;
					if (m_pages[i].block == UINT32_MAX) break;
				}
			const uint32_t fileOff = blk * PAGE_SIZE;
			if (fseek(m_file, (long)fileOff, SEEK_SET) != 0) return false;
			const size_t got = fread(m_pages[victim].data, 1, PAGE_SIZE, m_file);
			if (got == 0) return false;
			if (got < PAGE_SIZE) memset(m_pages[victim].data + got, 0, PAGE_SIZE - got);
			m_pages[victim].block = blk;
			m_pages[victim].lastUse = ++m_pageClock;
			hit = victim;
		}
		memcpy(out, m_pages[hit].data + inPage, chunk);
		out += chunk;
		off += chunk;
		len -= chunk;
	}
	return true;
}

bool Vm::parseHeader() {
	// GTA SA main.scm chunk chain (SCMChunks.hpp):
	// seg0 ('s'): global variable space -> goto seg1
	// seg1 (0):   used object names -> goto seg2
	// seg2 (1):   script file info + mission offset table -> goto seg3
	// seg3 (2):   streamed script definitions -> goto seg4
	// seg4 (3):   unknown/padding chunk -> goto seg5
	// seg5 (4):   extra info (globalVarSize, build) -> goto mainEntry
	uint8_t h[24];
	if (!readBytes(0, h, 8)) return false;
	if (h[0] != 2 || h[1] != 0 || h[2] != 1 || h[7] != 's') return false;
	const uint32_t seg1 = le32(h + 3);
	if (seg1 < 8 || seg1 > m_hdr.fileSize) return false;

	if (!readBytes(seg1, h, 12)) return false;
	if (h[0] != 2 || h[1] != 0 || h[2] != 1 || h[7] != 0) return false;
	const uint32_t seg2 = le32(h + 3);
	const uint32_t numUsedObj = le32(h + 8);
	if (seg2 < seg1 + 12 || seg2 > m_hdr.fileSize) return false;

	if (!readBytes(seg2, h, 24)) return false;
	if (h[0] != 2 || h[1] != 0 || h[2] != 1 || h[7] != 1) return false;
	const uint32_t seg3 = le32(h + 3);
	const uint32_t mainSize = le32(h + 8);
	const uint32_t largestMission = le32(h + 12);
	const uint16_t numMissions = le16(h + 16);
	const uint16_t numExcl = le16(h + 18);
	if (seg3 < seg2 + 24 || seg3 > m_hdr.fileSize) return false;

	const uint16_t loadMissions = numMissions < MAX_MISSIONS ? numMissions : (uint16_t)MAX_MISSIONS;
	for (uint16_t i = 0; i < loadMissions; i++) {
		uint8_t b[4];
		if (!readBytes(seg2 + 24 + (uint32_t)i * 4, b, 4)) return false;
		m_missionOffsets[i] = le32(b);
	}

	if (!readBytes(seg3, h, 16)) return false;
	if (h[0] != 2 || h[1] != 0 || h[2] != 1 || h[7] != 2) return false;
	const uint32_t seg4 = le32(h + 3);
	const uint32_t numStreamed = le32(h + 12);
	if (seg4 < seg3 + 16 || seg4 > m_hdr.fileSize) return false;

	if (!readBytes(seg4, h, 12)) return false;
	if (h[0] != 2 || h[1] != 0 || h[2] != 1 || h[7] != 3) return false;
	const uint32_t seg5 = le32(h + 3);
	if (seg5 < seg4 + 8 || seg5 > m_hdr.fileSize) return false;

	if (!readBytes(seg5, h, 16)) return false;
	if (h[0] != 2 || h[1] != 0 || h[2] != 1 || h[7] != 4) return false;
	const uint32_t mainEntry = le32(h + 3);
	if (mainEntry < seg5 + 8 || mainEntry >= m_hdr.fileSize) return false;

	m_hdr.valid = true;
	m_hdr.globalBytes = seg1; // SA global var byte offsets index directly into ScriptSpace[0..seg1]
	m_hdr.seg1UsedObjects = seg1;
	m_hdr.numUsedObjects = numUsedObj;
	m_hdr.seg2Info = seg2;
	m_hdr.mainSize = mainSize;
	m_hdr.largestMission = largestMission;
	m_hdr.numMissions = numMissions;
	m_hdr.numExclusiveMissions = numExcl;
	m_hdr.seg3Streamed = seg3;
	m_hdr.numStreamed = numStreamed;
	m_hdr.mainEntry = mainEntry;
	return true;
}

bool Vm::openFile(const char* path) {
	shutdown();
	if (!path) return false;
	m_file = fopen(path, "rb");
	if (!m_file) return false;
	if (fseek(m_file, 0, SEEK_END) != 0) { shutdown(); return false; }
	const long sz = ftell(m_file);
	if (sz < 64) { shutdown(); return false; }
	m_hdr.fileSize = (uint32_t)sz;

	// Parse header directly from file; globals + page cache allocate lazily when a thread starts.
	if (!parseHeader()) { shutdown(); return false; }
	m_globalBytes = m_hdr.globalBytes;
	m_ready = true;
	return true;
}

bool Vm::openBuffer(const uint8_t* data, uint32_t size, uint32_t globalBytes, bool parseSaHeader) {
	shutdown();
	if (!data || size < 2) return false;
	m_memBuf = data;
	m_memSize = size;
	m_hdr.fileSize = size;
	if (parseSaHeader) {
		if (!parseHeader()) { shutdown(); return false; }
		if (!allocStorage(m_hdr.globalBytes, false)) { shutdown(); return false; }
		memcpy(m_globals, data, m_hdr.globalBytes < size ? m_hdr.globalBytes : size);
	} else {
		if (!allocStorage(globalBytes, false)) { shutdown(); return false; }
		m_hdr.valid = true;
		m_hdr.globalBytes = m_globalBytes;
		m_hdr.mainSize = size;
		m_hdr.mainEntry = 0;
	}
	m_ready = true;
	return true;
}

bool Vm::openScriptImg(const char* path) {
	if (m_imgFile) { fclose(m_imgFile); m_imgFile = nullptr; }
	m_imgCount = 0;
	m_hdr.scriptImgEntries = 0;
	if (!path) return false;
	m_imgFile = fopen(path, "rb");
	if (!m_imgFile) return false;
	uint8_t h[8];
	if (fread(h, 1, 8, m_imgFile) != 8 || memcmp(h, "VER2", 4) != 0) {
		fclose(m_imgFile);
		m_imgFile = nullptr;
		return false;
	}
	const uint32_t n = le32(h + 4);
	const uint32_t keep = n < MAX_STREAMED_ENTRIES ? n : (uint32_t)MAX_STREAMED_ENTRIES;
	for (uint32_t i = 0; i < keep; i++) {
		uint8_t e[32];
		if (fread(e, 1, 32, m_imgFile) != 32) break;
		m_imgDir[i].offset = le32(e) * 2048u;
		m_imgDir[i].size = (uint32_t)le16(e + 4) * 2048u;
		memcpy(m_imgDir[i].name, e + 8, 24);
		m_imgDir[i].name[23] = '\0';
		m_imgCount++;
	}
	m_hdr.scriptImgEntries = m_imgCount;
	for (StreamSlot& s : m_streamSlots) s = { -1, 0, nullptr, false };
	return m_imgCount > 0;
}

int Vm::findStreamSlot(int id) const {
	for (int i = 0; i < MAX_STREAM_SLOTS; i++)
		if (m_streamSlots[i].scriptId == id && m_streamSlots[i].data) return i;
	return -1;
}

bool Vm::loadStreamedScript(int id) {
	if (!m_ready || !m_imgFile || id < 0) return false;
	if (findStreamSlot(id) >= 0) return true;
	// Look up entry name from main.scm seg3Streamed table (or direct index into script.img)
	int imgIdx = -1;
	if (m_hdr.seg3Streamed && (uint32_t)id < m_hdr.numStreamed) {
		uint8_t rec[28] = {};
		if (readBytes(m_hdr.seg3Streamed + 16 + (uint32_t)id * 28, rec, 28, -1)) {
			char want[28] = {};
			memcpy(want, rec, 20);
			// Match against script.img entry (e.g. "bar_staff" -> "bar_staff.scm")
			for (uint16_t i = 0; i < m_imgCount; i++) {
				char nm[24];
				memcpy(nm, m_imgDir[i].name, 24);
				for (char* c = nm; *c; c++) if (*c == '.') { *c = '\0'; break; }
				if (eqNoCase(nm, want)) { imgIdx = i; break; }
			}
		}
	}
	if (imgIdx < 0 && id < m_imgCount) imgIdx = id;
	if (imgIdx < 0) return false;

	const ImgEntry& ie = m_imgDir[imgIdx];
	if (!ie.size || ie.size > 48 * 1024) return false;

	int slot = -1;
	for (int i = 0; i < MAX_STREAM_SLOTS; i++)
		if (!m_streamSlots[i].data) { slot = i; break; }
	if (slot < 0) {
		// Evict a slot with no active threads
		for (int i = 0; i < MAX_STREAM_SLOTS; i++) {
			bool inUse = false;
			for (const Thread& th : m_threads)
				if (th.active && th.streamSlot == i) { inUse = true; break; }
			if (!inUse) { slot = i; break; }
		}
	}
	if (slot < 0) return false;
	if (m_streamSlots[slot].data) {
		if (m_streamSlots[slot].fromHost && m_host) m_host->freeBytes(m_streamSlots[slot].data);
		else free(m_streamSlots[slot].data);
		m_streamSlots[slot] = { -1, 0, nullptr, false };
	}
	uint8_t* buf = (uint8_t*)(m_host ? m_host->allocBytes(ie.size) : nullptr);
	const bool fromHost = buf != nullptr;
	if (!buf) buf = (uint8_t*)malloc(ie.size);
	if (!buf) return false;
	if (fseek(m_imgFile, (long)ie.offset, SEEK_SET) != 0 || fread(buf, 1, ie.size, m_imgFile) != ie.size) {
		if (fromHost && m_host) m_host->freeBytes(buf); else free(buf);
		return false;
	}
	m_streamSlots[slot] = { (int16_t)id, ie.size, buf, fromHost };
	return true;
}

bool Vm::isStreamedScriptLoaded(int id) const { return findStreamSlot(id) >= 0; }

int Vm::startStreamedScript(int id) {
	if (!loadStreamedScript(id)) return -1;
	const int slot = findStreamSlot(id);
	if (slot < 0) return -1;
	return startThread(0, 0, "stream", false, (int8_t)slot);
}

void Vm::unloadStreamedScript(int id) {
	const int slot = findStreamSlot(id);
	if (slot < 0) return;
	for (const Thread& th : m_threads)
		if (th.active && th.streamSlot == slot) return; // still running
	if (m_streamSlots[slot].fromHost && m_host) m_host->freeBytes(m_streamSlots[slot].data);
	else free(m_streamSlots[slot].data);
	m_streamSlots[slot] = { -1, 0, nullptr, false };
}

uint32_t Vm::missionOffset(uint16_t id) const {
	return id < m_hdr.numMissions && id < MAX_MISSIONS ? m_missionOffsets[id] : 0;
}

bool Vm::usedObjectName(int32_t negModelId, char out[25]) {
	if (!m_ready || negModelId >= 0) return false;
	const uint32_t idx = (uint32_t)(-negModelId);
	if (idx == 0 || idx >= m_hdr.numUsedObjects) return false;
	if (!readBytes(m_hdr.seg1UsedObjects + 12 + idx * 24, out, 24)) return false;
	out[24] = '\0';
	return true;
}

// --- Stream Readers ---------------------------------------------------------

uint8_t Vm::readU8(Thread& t) {
	uint8_t v = 0;
	if (!readBytes(t.ip, &v, 1, t.streamSlot)) { t.faulted = true; return 0; }
	t.ip += 1;
	return v;
}

int8_t Vm::readS8(Thread& t) { return (int8_t)readU8(t); }

uint16_t Vm::readU16(Thread& t) {
	uint8_t b[2] = {};
	if (!readBytes(t.ip, b, 2, t.streamSlot)) { t.faulted = true; return 0; }
	t.ip += 2;
	return le16(b);
}

int16_t Vm::readS16(Thread& t) { return (int16_t)readU16(t); }

uint32_t Vm::readU32(Thread& t) {
	uint8_t b[4] = {};
	if (!readBytes(t.ip, b, 4, t.streamSlot)) { t.faulted = true; return 0; }
	t.ip += 4;
	return le32(b);
}

int32_t Vm::readS32(Thread& t) { return (int32_t)readU32(t); }

float Vm::readF32(Thread& t) {
	const uint32_t bits = readU32(t);
	float f = 0.0f;
	memcpy(&f, &bits, 4);
	return f;
}

// --- Variables, Arrays & Parameters -----------------------------------------

uint8_t* Vm::globalPtr(uint32_t byteOffset, uint32_t accessBytes) {
	if (!m_globals || byteOffset > m_globalBytes || accessBytes > m_globalBytes - byteOffset)
		return nullptr;
	return m_globals + byteOffset;
}

int32_t Vm::globalInt(uint32_t byteOffset) const {
	if (!m_globals || byteOffset + 4 > m_globalBytes) return 0;
	int32_t v = 0;
	memcpy(&v, m_globals + byteOffset, 4);
	return v;
}

void Vm::setGlobalInt(uint32_t byteOffset, int32_t value) {
	if (!m_globals || byteOffset + 4 > m_globalBytes) return;
	memcpy(m_globals + byteOffset, &value, 4);
}

float Vm::globalFloat(uint32_t byteOffset) const {
	if (!m_globals || byteOffset + 4 > m_globalBytes) return 0.0f;
	float v = 0.0f;
	memcpy(&v, m_globals + byteOffset, 4);
	return v;
}

void Vm::setGlobalFloat(uint32_t byteOffset, float value) {
	if (!m_globals || byteOffset + 4 > m_globalBytes) return;
	memcpy(m_globals + byteOffset, &value, 4);
}

void Vm::readArrayInfo(Thread& t, bool advanceIp, uint16_t& base, int32_t& idx) {
	const uint32_t savedIp = t.ip;
	base = readU16(t);
	const uint16_t idxVar = readU16(t);
	const uint8_t size = readU8(t);
	const uint8_t flags = readU8(t);
	(void)size;
	const bool idxIsGlobal = (flags & 0x80u) != 0;
	if (idxIsGlobal) {
		idx = globalInt(idxVar);
	} else {
		idx = idxVar < MAX_LOCAL_VARS + MAX_TIMERS ? t.locals[idxVar].i : 0;
	}
	if (idx < 0) idx = 0;
	if (!advanceIp) t.ip = savedIp;
}

Param* Vm::varPtr(Thread& t, uint32_t accessBytes) {
	const uint8_t type = readU8(t);
	switch (type) {
	case PARAM_GLOBAL_VAR:
	case PARAM_GLOBAL_SHORT_STR:
	case PARAM_GLOBAL_LONG_STR: {
		const uint16_t off = readU16(t);
		return (Param*)globalPtr(off, accessBytes);
	}
	case PARAM_LOCAL_VAR:
	case PARAM_LOCAL_SHORT_STR:
	case PARAM_LOCAL_LONG_STR: {
		const uint16_t idx = readU16(t);
		const uint32_t slots = (accessBytes + 3) / 4;
		if (idx + slots > MAX_LOCAL_VARS + MAX_TIMERS) return nullptr;
		return &t.locals[idx];
	}
	case PARAM_GLOBAL_ARR:
	case PARAM_GLOBAL_SHORT_STR_ARR:
	case PARAM_GLOBAL_LONG_STR_ARR: {
		uint16_t base = 0;
		int32_t idx = 0;
		readArrayInfo(t, true, base, idx);
		const uint32_t stride = type == PARAM_GLOBAL_LONG_STR_ARR ? 16u :
		                        type == PARAM_GLOBAL_SHORT_STR_ARR ? 8u : 4u;
		return (Param*)globalPtr(base + (uint32_t)idx * stride, accessBytes);
	}
	case PARAM_LOCAL_ARR:
	case PARAM_LOCAL_SHORT_STR_ARR:
	case PARAM_LOCAL_LONG_STR_ARR: {
		uint16_t base = 0;
		int32_t idx = 0;
		readArrayInfo(t, true, base, idx);
		const uint32_t strideSlots = type == PARAM_LOCAL_LONG_STR_ARR ? 4u :
		                             type == PARAM_LOCAL_SHORT_STR_ARR ? 2u : 1u;
		const uint32_t slot = base + (uint32_t)idx * strideSlots;
		const uint32_t need = (accessBytes + 3) / 4;
		if (slot + need > MAX_LOCAL_VARS + MAX_TIMERS) return nullptr;
		return &t.locals[slot];
	}
	default:
		t.faulted = true;
		return nullptr;
	}
}

void Vm::collectParams(Thread& t, int count) {
	for (int i = 0; i < count && i < MAX_PARAMS; i++) {
		const uint8_t type = readU8(t);
		m_params[i].i = 0;
		switch (type) {
		case PARAM_INT32:
			m_params[i].i = readS32(t);
			break;
		case PARAM_GLOBAL_VAR: {
			const uint16_t off = readU16(t);
			m_params[i].i = globalInt(off);
			break;
		}
		case PARAM_LOCAL_VAR: {
			const uint16_t idx = readU16(t);
			if (idx < MAX_LOCAL_VARS + MAX_TIMERS) m_params[i] = t.locals[idx];
			break;
		}
		case PARAM_INT8:
			m_params[i].i = (int32_t)readS8(t);
			break;
		case PARAM_INT16:
			m_params[i].i = (int32_t)readS16(t);
			break;
		case PARAM_FLOAT:
			m_params[i].f = readF32(t);
			break;
		case PARAM_GLOBAL_ARR: {
			uint16_t base = 0; int32_t idx = 0;
			readArrayInfo(t, true, base, idx);
			m_params[i].i = globalInt(base + (uint32_t)idx * 4u);
			break;
		}
		case PARAM_LOCAL_ARR: {
			uint16_t base = 0; int32_t idx = 0;
			readArrayInfo(t, true, base, idx);
			const uint32_t slot = base + (uint32_t)idx;
			if (slot < MAX_LOCAL_VARS + MAX_TIMERS) m_params[i] = t.locals[slot];
			break;
		}
		default:
			t.faulted = true;
			return;
		}
	}
}

void Vm::storeParams(Thread& t, int count) {
	for (int i = 0; i < count && i < MAX_PARAMS; i++) {
		Param* dst = varPtr(t, 4);
		if (dst) {
			memcpy(dst, &m_params[i], 4);
		}
	}
}

void Vm::readTextLabel(Thread& t, char* out, uint8_t outCap) {
	if (!out || outCap == 0) return;
	memset(out, 0, outCap);
	const uint8_t type = readU8(t);
	switch (type) {
	case PARAM_SHORT_STR: {
		char tmp[8] = {};
		if (!readBytes(t.ip, tmp, 8, t.streamSlot)) { t.faulted = true; return; }
		t.ip += 8;
		const uint8_t n = outCap - 1 < 8 ? (uint8_t)(outCap - 1) : 8;
		memcpy(out, tmp, n);
		out[n] = '\0';
		break;
	}
	case PARAM_LONG_STR: {
		char tmp[16] = {};
		if (!readBytes(t.ip, tmp, 16, t.streamSlot)) { t.faulted = true; return; }
		t.ip += 16;
		const uint8_t n = outCap - 1 < 16 ? (uint8_t)(outCap - 1) : 16;
		memcpy(out, tmp, n);
		out[n] = '\0';
		break;
	}
	case PARAM_PASCAL_STR: {
		const uint8_t len = readU8(t);
		uint8_t keep = len < (uint8_t)(outCap - 1) ? len : (uint8_t)(outCap - 1);
		if (keep && !readBytes(t.ip, out, keep, t.streamSlot)) { t.faulted = true; return; }
		t.ip += len;
		out[keep] = '\0';
		break;
	}
	case PARAM_GLOBAL_SHORT_STR:
	case PARAM_GLOBAL_LONG_STR: {
		const uint16_t off = readU16(t);
		const uint8_t maxLen = type == PARAM_GLOBAL_LONG_STR ? 16 : 8;
		const uint8_t* p = globalPtr(off, maxLen);
		if (p) {
			const uint8_t n = outCap - 1 < maxLen ? (uint8_t)(outCap - 1) : maxLen;
			memcpy(out, p, n);
			out[n] = '\0';
		}
		break;
	}
	case PARAM_LOCAL_SHORT_STR:
	case PARAM_LOCAL_LONG_STR: {
		const uint16_t idx = readU16(t);
		const uint8_t maxLen = type == PARAM_LOCAL_LONG_STR ? 16 : 8;
		const uint32_t slots = maxLen / 4;
		if (idx + slots <= MAX_LOCAL_VARS + MAX_TIMERS) {
			const uint8_t n = outCap - 1 < maxLen ? (uint8_t)(outCap - 1) : maxLen;
			memcpy(out, &t.locals[idx], n);
			out[n] = '\0';
		}
		break;
	}
	case PARAM_GLOBAL_SHORT_STR_ARR:
	case PARAM_GLOBAL_LONG_STR_ARR: {
		uint16_t base = 0; int32_t idx = 0;
		readArrayInfo(t, true, base, idx);
		const uint8_t maxLen = type == PARAM_GLOBAL_LONG_STR_ARR ? 16 : 8;
		const uint8_t* p = globalPtr(base + (uint32_t)idx * maxLen, maxLen);
		if (p) {
			const uint8_t n = outCap - 1 < maxLen ? (uint8_t)(outCap - 1) : maxLen;
			memcpy(out, p, n);
			out[n] = '\0';
		}
		break;
	}
	case PARAM_LOCAL_SHORT_STR_ARR:
	case PARAM_LOCAL_LONG_STR_ARR: {
		uint16_t base = 0; int32_t idx = 0;
		readArrayInfo(t, true, base, idx);
		const uint8_t maxLen = type == PARAM_LOCAL_LONG_STR_ARR ? 16 : 8;
		const uint32_t slot = base + (uint32_t)idx * (maxLen / 4);
		if (slot + (maxLen / 4) <= MAX_LOCAL_VARS + MAX_TIMERS) {
			const uint8_t n = outCap - 1 < maxLen ? (uint8_t)(outCap - 1) : maxLen;
			memcpy(out, &t.locals[slot], n);
			out[n] = '\0';
		}
		break;
	}
	default:
		t.faulted = true;
		break;
	}
}

void Vm::readNewThreadParams(Thread& src, Thread& dst) {
	int i = 0;
	for (;;) {
		const uint8_t type = readU8(src);
		if (src.faulted || type == PARAM_END) break;
		Param val{};
		switch (type) {
		case PARAM_INT32: val.i = readS32(src); break;
		case PARAM_GLOBAL_VAR: val.i = globalInt(readU16(src)); break;
		case PARAM_LOCAL_VAR: {
			const uint16_t idx = readU16(src);
			if (idx < MAX_LOCAL_VARS + MAX_TIMERS) val = src.locals[idx];
			break;
		}
		case PARAM_INT8: val.i = (int32_t)readS8(src); break;
		case PARAM_INT16: val.i = (int32_t)readS16(src); break;
		case PARAM_FLOAT: val.f = readF32(src); break;
		case PARAM_GLOBAL_ARR: {
			uint16_t base = 0; int32_t idx = 0;
			readArrayInfo(src, true, base, idx);
			val.i = globalInt(base + (uint32_t)idx * 4u);
			break;
		}
		case PARAM_LOCAL_ARR: {
			uint16_t base = 0; int32_t idx = 0;
			readArrayInfo(src, true, base, idx);
			if (base + (uint32_t)idx < MAX_LOCAL_VARS + MAX_TIMERS) val = src.locals[base + idx];
			break;
		}
		default:
			src.faulted = true;
			return;
		}
		if (i < MAX_LOCAL_VARS) dst.locals[i++] = val;
	}
}

bool Vm::skipOneParam(Thread& t, bool zeroIfVar) {
	const uint8_t type = readU8(t);
	if (t.faulted) return false;
	switch (type) {
	case PARAM_INT8: (void)readU8(t); return !t.faulted;
	case PARAM_INT16: (void)readU16(t); return !t.faulted;
	case PARAM_INT32:
	case PARAM_FLOAT: (void)readU32(t); return !t.faulted;
	case PARAM_GLOBAL_VAR: {
		const uint16_t off = readU16(t);
		if (zeroIfVar) setGlobalInt(off, 0);
		return !t.faulted;
	}
	case PARAM_LOCAL_VAR: {
		const uint16_t idx = readU16(t);
		if (zeroIfVar && idx < MAX_LOCAL_VARS + MAX_TIMERS) t.locals[idx].i = 0;
		return !t.faulted;
	}
	case PARAM_GLOBAL_ARR: {
		uint16_t base = 0; int32_t idx = 0;
		readArrayInfo(t, true, base, idx);
		if (zeroIfVar) setGlobalInt(base + (uint32_t)idx * 4u, 0);
		return !t.faulted;
	}
	case PARAM_LOCAL_ARR: {
		uint16_t base = 0; int32_t idx = 0;
		readArrayInfo(t, true, base, idx);
		if (zeroIfVar && base + (uint32_t)idx < MAX_LOCAL_VARS + MAX_TIMERS) t.locals[base + idx].i = 0;
		return !t.faulted;
	}
	case PARAM_SHORT_STR: t.ip += 8; return true;
	case PARAM_LONG_STR: t.ip += 16; return true;
	case PARAM_PASCAL_STR: { const uint8_t len = readU8(t); t.ip += len; return !t.faulted; }
	case PARAM_GLOBAL_SHORT_STR:
	case PARAM_LOCAL_SHORT_STR:
	case PARAM_GLOBAL_LONG_STR:
	case PARAM_LOCAL_LONG_STR: (void)readU16(t); return !t.faulted;
	case PARAM_GLOBAL_SHORT_STR_ARR:
	case PARAM_LOCAL_SHORT_STR_ARR:
	case PARAM_GLOBAL_LONG_STR_ARR:
	case PARAM_LOCAL_LONG_STR_ARR: {
		uint16_t base = 0; int32_t idx = 0;
		readArrayInfo(t, true, base, idx);
		return !t.faulted;
	}
	default:
		t.faulted = true;
		return false;
	}
}

// --- Thread Lifecycle -------------------------------------------------------

int Vm::startThread(uint32_t entryIp, uint32_t baseIp, const char* name, bool isMission, int8_t streamSlot) {
	const uint32_t limit = (streamSlot >= 0 && streamSlot < MAX_STREAM_SLOTS)
	                       ? m_streamSlots[streamSlot].size : m_hdr.fileSize;
	if (!m_ready || entryIp >= limit || !ensureStorage()) return -1;
	for (int i = 0; i < MAX_THREADS; i++) {
		if (!m_threads[i].active) {
			Thread& t = m_threads[i];
			t = {};
			copyLowerName(t.name, name ? name : "noname");
			t.baseIp = baseIp;
			t.ip = entryIp;
			t.streamSlot = streamSlot;
			t.active = true;
			t.isMission = isMission;
			t.usesCleanup = isMission;
			t.deathArrestCheck = true;
			return i;
		}
	}
	return -1;
}

int Vm::startMission(uint16_t missionId) {
	const uint32_t off = missionOffset(missionId);
	if (!off || off >= m_hdr.fileSize) return -1;
	m_missionRunning = true;
	return startThread(off, off, "mission", true);
}

void Vm::stopAllThreads() {
	memset(m_threads, 0, sizeof m_threads);
	m_missionRunning = false;
	m_stats.activeThreads = 0;
}

void Vm::terminateByName(const char* name) {
	if (!name) return;
	for (Thread& t : m_threads) {
		if (t.active && eqNoCase(t.name, name)) {
			if (t.isMission) m_missionRunning = false;
			t.active = false;
		}
	}
}

// --- Condition & Jump Helpers -----------------------------------------------

void Vm::updateCompareFlag(Thread& t, bool state) {
	if (t.notFlag) state = !state;
	if (t.andOrState == 0) {
		t.condResult = state;
	} else if (t.andOrState >= 1 && t.andOrState <= 8) {
		t.condResult = t.condResult && state;
		t.andOrState = t.andOrState == 1 ? 0 : (uint8_t)(t.andOrState - 1);
	} else if (t.andOrState >= 21 && t.andOrState <= 28) {
		t.condResult = t.condResult || state;
		t.andOrState = t.andOrState == 21 ? 0 : (uint8_t)(t.andOrState - 1);
	}
}

void Vm::updatePc(Thread& t, int32_t target) {
	if (target >= 0) t.ip = (uint32_t)target;
	else t.ip = t.baseIp + (uint32_t)(-target);
}

uint32_t Vm::nextRand() {
	m_rng = m_rng * 1664525u + 1013904223u;
	return (m_rng >> 16) & 0x7FFFu;
}

// --- Execution Loop ---------------------------------------------------------

void Vm::update(uint32_t dtMs, uint32_t maxOpsPerThread) {
	if (!m_ready) return;
	m_timeMs += dtMs;
	m_stats.ticks++;
	uint8_t activeCount = 0;
	for (int i = 0; i < MAX_THREADS; i++) {
		Thread& t = m_threads[i];
		if (!t.active) continue;
		// Local timers 32@ (timerA) and 33@ (timerB) advance every tick (CTheScripts::Process)
		t.locals[32].i += (int32_t)dtMs;
		t.locals[33].i += (int32_t)dtMs;
		if (!t.faulted && (int32_t)(m_timeMs - t.wakeTimeMs) >= 0) {
			uint32_t ops = 0;
			while (t.active && !t.faulted && ops < maxOpsPerThread) {
				const int r = stepThread(t);
				ops++;
				if (r != 0) break;
			}
		}
		if (t.active) activeCount++;
	}
	m_stats.activeThreads = activeCount;
}

int Vm::stepThread(Thread& t) {
	const uint32_t opIp = t.ip;
	const uint16_t raw = readU16(t);
	if (t.faulted) { t.active = false; return 2; }
	const uint16_t op = raw & 0x7FFFu;
	t.notFlag = (raw & 0x8000u) != 0;
	m_stats.commandsExecuted++;

	auto storeGlobalOrLocalInt = [&](int32_t v) {
		m_params[0].i = v;
		storeParams(t, 1);
	};
	auto storeGlobalOrLocalFloat = [&](float v) {
		m_params[0].f = v;
		storeParams(t, 1);
	};

	switch (op) {
	// --- Control flow & threads ---------------------------------------------
	case 0x0000: // NOP
		return 0;
	case 0x0001: // WAIT ms
		collectParams(t, 1);
		t.wakeTimeMs = m_timeMs + (uint32_t)(m_params[0].i > 0 ? m_params[0].i : 0);
		return 1;
	case 0x0002: // GOTO addr
		collectParams(t, 1);
		updatePc(t, m_params[0].i);
		return 0;
	case 0x0003: // SHAKE_CAM strength
		collectParams(t, 1);
		return 0;
	case 0x004D: // GOTO_IF_FALSE addr
		collectParams(t, 1);
		if (!t.condResult) updatePc(t, m_params[0].i);
		return 0;
	case 0x004E: // TERMINATE_THIS_SCRIPT
		if (t.isMission) m_missionRunning = false;
		t.active = false;
		return 2;
	case 0x004F: { // START_NEW_SCRIPT addr [args...] 0x00
		collectParams(t, 1);
		const uint32_t target = m_params[0].i >= 0 ? (uint32_t)m_params[0].i : t.baseIp + (uint32_t)(-m_params[0].i);
		const int idx = startThread(target, 0, "script", false);
		if (idx >= 0) {
			readNewThreadParams(t, m_threads[idx]);
		} else {
			// Consume args so caller IP stays valid
			Thread dummy{};
			readNewThreadParams(t, dummy);
		}
		return 0;
	}
	case 0x0050: // GOSUB addr
		collectParams(t, 1);
		if (t.stackDepth < MAX_STACK_DEPTH) {
			t.stack[t.stackDepth++] = t.ip;
			updatePc(t, m_params[0].i);
		} else {
			t.faulted = true;
			return 2;
		}
		return 0;
	case 0x0051: // RETURN
		if (t.stackDepth > 0) t.ip = t.stack[--t.stackDepth];
		else { t.faulted = true; return 2; }
		return 0;
	case 0x00C5: // RETURN_TRUE
		updateCompareFlag(t, true);
		return 0;
	case 0x00C6: // RETURN_FALSE
		updateCompareFlag(t, false);
		return 0;
	case 0x00D6: { // ANDOR op
		collectParams(t, 1);
		const int32_t v = m_params[0].i;
		if (v == 0) {
			t.andOrState = 0;
			t.condResult = false;
		} else if (v >= 1 && v <= 7) {
			t.andOrState = (uint8_t)(v + 1);
			t.condResult = true;
		} else if (v >= 21 && v <= 27) {
			t.andOrState = (uint8_t)(v + 1);
			t.condResult = false;
		} else {
			t.andOrState = 0;
			t.condResult = false;
		}
		return 0;
	}
	case 0x00D7: { // LAUNCH_MISSION label (starts background thread with no varargs)
		collectParams(t, 1);
		const uint32_t target = m_params[0].i >= 0 ? (uint32_t)m_params[0].i : t.baseIp + (uint32_t)(-m_params[0].i);
		startThread(target, 0, "thread", false);
		return 0;
	}
	case 0x00D8: // MISSION_HAS_FINISHED
		if (m_hasMissionFlag) setGlobalInt(m_missionFlagOff, 0);
		m_missionRunning = false;
		if (m_host) m_host->onMissionCleanup();
		return 0;
	case 0x0111: // SET_DEATHARREST_STATE bool
		collectParams(t, 1);
		t.deathArrestCheck = m_params[0].i != 0;
		return 0;
	case 0x0112: // HAS_DEATHARREST_BEEN_EXECUTED
		updateCompareFlag(t, t.doneDeathArrest);
		return 0;
	case 0x0180: { // DECLARE_MISSION_FLAG $var
		const uint8_t type = readU8(t);
		if (type == PARAM_GLOBAL_VAR) {
			m_missionFlagOff = readU16(t);
			m_hasMissionFlag = true;
		} else if (type == PARAM_GLOBAL_ARR) {
			uint16_t base = 0; int32_t idx = 0;
			readArrayInfo(t, true, base, idx);
			m_missionFlagOff = base + (uint32_t)idx * 4u;
			m_hasMissionFlag = true;
		}
		return 0;
	}
	case 0x03A4: { // SCRIPT_NAME "name"
		char nm[16];
		readTextLabel(t, nm, sizeof nm);
		copyLowerName(t.name, nm);
		return 0;
	}
	case 0x0417: // LOAD_AND_LAUNCH_MISSION_INTERNAL id
		collectParams(t, 1);
		if (m_params[0].i >= 0 && m_params[0].i < MAX_MISSIONS)
			startMission((uint16_t)m_params[0].i);
		return 0;
	case 0x0459: { // TERMINATE_ALL_SCRIPTS_WITH_THIS_NAME "name"
		char nm[16];
		readTextLabel(t, nm, sizeof nm);
		terminateByName(nm);
		return 0;
	}
	case 0x0871: { // SWITCH_START val totalCases hasDefault defaultAddr (val, addr) x min(totalCases, 7)
		collectParams(t, 4);
		m_switchVal = m_params[0].i;
		const int32_t total = m_params[1].i;
		const bool hasDef = m_params[2].i != 0;
		const int32_t defAddr = m_params[3].i;
		const int n = total < 7 ? (total > 0 ? total : 0) : 7;
		m_switchCasesLeft = total - n;
		bool matched = false;
		int32_t matchAddr = defAddr;
		for (int i = 0; i < n; i++) {
			collectParams(t, 2);
			if (!matched && m_params[0].i == m_switchVal) {
				matched = true;
				matchAddr = m_params[1].i;
			}
		}
		if (matched) updatePc(t, matchAddr);
		else if (m_switchCasesLeft <= 0 && hasDef) updatePc(t, defAddr);
		return 0;
	}
	case 0x0872: { // SWITCH_CONTINUED (val, addr) x min(casesLeft, 9)
		const int n = m_switchCasesLeft < 9 ? (m_switchCasesLeft > 0 ? m_switchCasesLeft : 0) : 9;
		m_switchCasesLeft -= n;
		bool matched = false;
		int32_t matchAddr = 0;
		for (int i = 0; i < n; i++) {
			collectParams(t, 2);
			if (!matched && m_params[0].i == m_switchVal) {
				matched = true;
				matchAddr = m_params[1].i;
			}
		}
		if (matched) updatePc(t, matchAddr);
		return 0;
	}

	// --- Assignment & Casting -----------------------------------------------
	case 0x0004: case 0x0006: // SET_VAR_INT / SET_LVAR_INT
	case 0x04AE: case 0x04AF: // SET_VAR_INT_TO_CONSTANT / SET_LVAR_INT_TO_CONSTANT
	case 0x0084: case 0x0085: case 0x008A: case 0x008B: { // SET_*_INT_TO_*_INT
		Param* dst = varPtr(t, 4);
		collectParams(t, 1);
		if (dst) dst->i = m_params[0].i;
		return 0;
	}
	case 0x0005: case 0x0007: // SET_VAR_FLOAT / SET_LVAR_FLOAT
	case 0x0086: case 0x0087: case 0x0088: case 0x0089: { // SET_*_FLOAT_TO_*_FLOAT
		Param* dst = varPtr(t, 4);
		collectParams(t, 1);
		if (dst) dst->f = m_params[0].f;
		return 0;
	}
	case 0x008C: case 0x008E: case 0x0090: case 0x0092: { // CSET_*_INT_TO_*_FLOAT
		Param* dst = varPtr(t, 4);
		collectParams(t, 1);
		if (dst) dst->i = (int32_t)m_params[0].f;
		return 0;
	}
	case 0x008D: case 0x008F: case 0x0091: case 0x0093: { // CSET_*_FLOAT_TO_*_INT
		Param* dst = varPtr(t, 4);
		collectParams(t, 1);
		if (dst) dst->f = (float)m_params[0].i;
		return 0;
	}

	// --- Integer Arithmetic -------------------------------------------------
	case 0x0008: case 0x000A: // ADD_VAL_TO_INT_VAR / LVAR
	case 0x0058: case 0x005A: case 0x005C: case 0x005E: { // ADD_INT_*_TO_INT_*
		Param* dst = varPtr(t, 4);
		collectParams(t, 1);
		if (dst) dst->i += m_params[0].i;
		return 0;
	}
	case 0x000C: case 0x000E: // SUB_VAL_FROM_INT_VAR / LVAR
	case 0x0060: case 0x0062: case 0x0064: case 0x0066: { // SUB_INT_*_FROM_INT_*
		Param* dst = varPtr(t, 4);
		collectParams(t, 1);
		if (dst) dst->i -= m_params[0].i;
		return 0;
	}
	case 0x0010: case 0x0012: // MULT_INT_*_BY_VAL
	case 0x0068: case 0x006A: case 0x006C: case 0x006E: { // MULT_INT_*_BY_INT_*
		Param* dst = varPtr(t, 4);
		collectParams(t, 1);
		if (dst) dst->i *= m_params[0].i;
		return 0;
	}
	case 0x0014: case 0x0016: // DIV_INT_*_BY_VAL
	case 0x0070: case 0x0072: case 0x0074: case 0x0076: { // DIV_INT_*_BY_INT_*
		Param* dst = varPtr(t, 4);
		collectParams(t, 1);
		if (dst && m_params[0].i != 0) dst->i /= m_params[0].i;
		return 0;
	}
	case 0x0094: case 0x0095: { // ABS_VAR_INT / ABS_LVAR_INT
		Param* dst = varPtr(t, 4);
		if (dst && dst->i < 0) dst->i = -dst->i;
		return 0;
	}

	// --- Float Arithmetic ---------------------------------------------------
	case 0x0009: case 0x000B: // ADD_VAL_TO_FLOAT_VAR / LVAR
	case 0x0059: case 0x005B: case 0x005D: case 0x005F: { // ADD_FLOAT_*_TO_FLOAT_*
		Param* dst = varPtr(t, 4);
		collectParams(t, 1);
		if (dst) dst->f += m_params[0].f;
		return 0;
	}
	case 0x000D: case 0x000F: // SUB_VAL_FROM_FLOAT_VAR / LVAR
	case 0x0061: case 0x0063: case 0x0065: case 0x0067: { // SUB_FLOAT_*_FROM_FLOAT_*
		Param* dst = varPtr(t, 4);
		collectParams(t, 1);
		if (dst) dst->f -= m_params[0].f;
		return 0;
	}
	case 0x0011: case 0x0013: // MULT_FLOAT_*_BY_VAL
	case 0x0069: case 0x006B: case 0x006D: case 0x006F: { // MULT_FLOAT_*_BY_FLOAT_*
		Param* dst = varPtr(t, 4);
		collectParams(t, 1);
		if (dst) dst->f *= m_params[0].f;
		return 0;
	}
	case 0x0015: case 0x0017: // DIV_FLOAT_*_BY_VAL
	case 0x0071: case 0x0073: case 0x0075: case 0x0077: { // DIV_FLOAT_*_BY_FLOAT_*
		Param* dst = varPtr(t, 4);
		collectParams(t, 1);
		if (dst && m_params[0].f != 0.0f) dst->f /= m_params[0].f;
		return 0;
	}
	case 0x0078: case 0x0079: case 0x007A: case 0x007B: case 0x007C: case 0x007D: { // ADD_TIMED_FLOAT
		Param* dst = varPtr(t, 4);
		collectParams(t, 1);
		if (dst) dst->f += m_params[0].f * (50.0f / 60.0f);
		return 0;
	}
	case 0x007E: case 0x007F: case 0x0080: case 0x0081: case 0x0082: case 0x0083: { // SUB_TIMED_FLOAT
		Param* dst = varPtr(t, 4);
		collectParams(t, 1);
		if (dst) dst->f -= m_params[0].f * (50.0f / 60.0f);
		return 0;
	}
	case 0x0096: case 0x0097: { // ABS_VAR_FLOAT / ABS_LVAR_FLOAT
		Param* dst = varPtr(t, 4);
		if (dst) dst->f = fabsf(dst->f);
		return 0;
	}

	// --- Comparisons (Int & Float) ------------------------------------------
	case 0x0018: case 0x0019: case 0x001A: case 0x001B:
	case 0x001C: case 0x001D: case 0x001E: case 0x001F: // IS_INT_*_GREATER_THAN_*
		collectParams(t, 2);
		updateCompareFlag(t, m_params[0].i > m_params[1].i);
		return 0;
	case 0x0020: case 0x0021: case 0x0022: case 0x0023:
	case 0x0024: case 0x0025: case 0x0026: case 0x0027: // IS_FLOAT_*_GREATER_THAN_*
		collectParams(t, 2);
		updateCompareFlag(t, m_params[0].f > m_params[1].f);
		return 0;
	case 0x0028: case 0x0029: case 0x002A: case 0x002B:
	case 0x002C: case 0x002D: case 0x002E: case 0x002F: // IS_INT_*_GREATER_OR_EQUAL_*
		collectParams(t, 2);
		updateCompareFlag(t, m_params[0].i >= m_params[1].i);
		return 0;
	case 0x0030: case 0x0031: case 0x0032: case 0x0033:
	case 0x0034: case 0x0035: case 0x0036: case 0x0037: // IS_FLOAT_*_GREATER_OR_EQUAL_*
		collectParams(t, 2);
		updateCompareFlag(t, m_params[0].f >= m_params[1].f);
		return 0;
	case 0x0038: case 0x0039: case 0x003A: case 0x003B: case 0x003C: // IS_INT_*_EQUAL_*
	case 0x04A3: case 0x04A4: // IS_INT_VAR/LVAR_EQUAL_TO_CONSTANT
		collectParams(t, 2);
		updateCompareFlag(t, m_params[0].i == m_params[1].i);
		return 0;
	case 0x0042: case 0x0043: case 0x0044: case 0x0045: case 0x0046: // IS_FLOAT_*_EQUAL_*
		collectParams(t, 2);
		updateCompareFlag(t, m_params[0].f == m_params[1].f);
		return 0;

	// --- Bitwise Var Ops (0x08B4..0x08C5) -----------------------------------
	case 0x08B4: case 0x08B5: case 0x08B6:
	case 0x08B7: case 0x08B8: case 0x08B9: { // IS_*_VAR_BIT_SET_*
		collectParams(t, 2);
		const int bit = m_params[1].i;
		const bool set = bit >= 0 && bit < 32 && ((m_params[0].u >> bit) & 1u) != 0;
		updateCompareFlag(t, set);
		return 0;
	}
	case 0x08BA: case 0x08BB: case 0x08BC:
	case 0x08BD: case 0x08BE: case 0x08BF: { // SET_*_VAR_BIT_*
		Param* dst = varPtr(t, 4);
		collectParams(t, 1);
		const int bit = m_params[0].i;
		if (dst && bit >= 0 && bit < 32) dst->u |= (1u << bit);
		return 0;
	}
	case 0x08C0: case 0x08C1: case 0x08C2:
	case 0x08C3: case 0x08C4: case 0x08C5: { // CLEAR_*_VAR_BIT_*
		Param* dst = varPtr(t, 4);
		collectParams(t, 1);
		const int bit = m_params[0].i;
		if (dst && bit >= 0 && bit < 32) dst->u &= ~(1u << bit);
		return 0;
	}

	// --- Text Label Operations ----------------------------------------------
	case 0x05A9: case 0x05AA: { // SET_VAR/LVAR_TEXT_LABEL (8 bytes)
		Param* dst = varPtr(t, 8);
		char src[16];
		readTextLabel(t, src, sizeof src);
		if (dst) {
			memset(dst, 0, 8);
			memcpy(dst, src, 8);
		}
		return 0;
	}
	case 0x06D1: case 0x06D2: { // SET_VAR/LVAR_TEXT_LABEL16 (16 bytes)
		Param* dst = varPtr(t, 16);
		char src[24];
		readTextLabel(t, src, sizeof src);
		if (dst) {
			memset(dst, 0, 16);
			memcpy(dst, src, 16);
		}
		return 0;
	}
	case 0x0844: case 0x0845: case 0x0846: case 0x0847: { // IS_*_TEXT_LABEL*_EMPTY
		char s[24];
		readTextLabel(t, s, sizeof s);
		updateCompareFlag(t, s[0] == '\0');
		return 0;
	}
	case 0x05AD: case 0x05AE: case 0x06D5: case 0x06D6: { // IS_*_TEXT_LABEL*_EQUAL_TO_*
		char a[24], b[24];
		readTextLabel(t, a, sizeof a);
		readTextLabel(t, b, sizeof b);
		updateCompareFlag(t, strcmp(a, b) == 0);
		return 0;
	}

	// --- Math & Random ------------------------------------------------------
	case 0x0099: { // GENERATE_RANDOM_INT var
		storeGlobalOrLocalInt((int32_t)nextRand());
		return 0;
	}
	case 0x01FB: { // SQRT float -> var
		collectParams(t, 1);
		storeGlobalOrLocalFloat(m_params[0].f > 0.0f ? sqrtf(m_params[0].f) : 0.0f);
		return 0;
	}
	case 0x0208: { // GENERATE_RANDOM_FLOAT_IN_RANGE lo hi -> var
		collectParams(t, 2);
		const float r = (float)nextRand() * (1.0f / 32767.0f);
		storeGlobalOrLocalFloat(m_params[0].f + (m_params[1].f - m_params[0].f) * r);
		return 0;
	}
	case 0x0209: { // GENERATE_RANDOM_INT_IN_RANGE lo hi -> var
		collectParams(t, 2);
		const int32_t lo = m_params[0].i, hi = m_params[1].i;
		const int32_t span = hi - lo;
		const int32_t val = span > 0 ? lo + (int32_t)(nextRand() % (uint32_t)span) : lo;
		storeGlobalOrLocalInt(val);
		return 0;
	}
	case 0x02F6: { // SIN deg -> var
		collectParams(t, 1);
		storeGlobalOrLocalFloat(sinf(m_params[0].f * DEG_TO_RAD));
		return 0;
	}
	case 0x02F7: { // COS deg -> var
		collectParams(t, 1);
		storeGlobalOrLocalFloat(cosf(m_params[0].f * DEG_TO_RAD));
		return 0;
	}
	case 0x0509: { // GET_DISTANCE_BETWEEN_COORDS_2D x1 y1 x2 y2 -> var
		collectParams(t, 4);
		const float dx = m_params[2].f - m_params[0].f;
		const float dy = m_params[3].f - m_params[1].f;
		storeGlobalOrLocalFloat(sqrtf(dx * dx + dy * dy));
		return 0;
	}
	case 0x050A: { // GET_DISTANCE_BETWEEN_COORDS_3D x1 y1 z1 x2 y2 z2 -> var
		collectParams(t, 6);
		const float dx = m_params[3].f - m_params[0].f;
		const float dy = m_params[4].f - m_params[1].f;
		const float dz = m_params[5].f - m_params[2].f;
		storeGlobalOrLocalFloat(sqrtf(dx * dx + dy * dy + dz * dz));
		return 0;
	}

	// --- Player & Character -------------------------------------------------
	case 0x0053: { // CREATE_PLAYER idx x y z -> handle
		collectParams(t, 4);
		if (m_host) m_host->setPlayerPos(m_params[1].f, m_params[2].f, m_params[3].f);
		storeGlobalOrLocalInt(1); // player handle = 1
		return 0;
	}
	case 0x01F5: // GET_PLAYER_CHAR player -> charHandle
		collectParams(t, 1);
		storeGlobalOrLocalInt(1); // player ped handle = 1
		return 0;
	case 0x0256: // IS_PLAYER_PLAYING player
		collectParams(t, 1);
		updateCompareFlag(t, m_host ? !m_host->isPlayerDead() : true);
		return 0;
	case 0x01B4: // SET_PLAYER_CONTROL player on
		collectParams(t, 2);
		if (m_host) m_host->setPlayerControl(m_params[1].i != 0);
		return 0;
	case 0x00A0: { // GET_CHAR_COORDINATES char -> x y z
		collectParams(t, 1);
		float x = 0, y = 0, z = 0;
		if (m_host) m_host->getCharPos(m_params[0].i, x, y, z);
		m_params[0].f = x; m_params[1].f = y; m_params[2].f = z;
		storeParams(t, 3);
		return 0;
	}
	case 0x00A1: // SET_CHAR_COORDINATES char x y z
		collectParams(t, 4);
		if (m_host) m_host->setCharPos(m_params[0].i, m_params[1].f, m_params[2].f, m_params[3].f);
		return 0;
	case 0x0172: // GET_CHAR_HEADING char -> deg
		collectParams(t, 1);
		storeGlobalOrLocalFloat(m_host ? m_host->getCharHeading(m_params[0].i) : 0.0f);
		return 0;
	case 0x0173: // SET_CHAR_HEADING char deg
		collectParams(t, 2);
		if (m_host) m_host->setCharHeading(m_params[0].i, m_params[1].f);
		return 0;
	case 0x0223: // SET_CHAR_HEALTH char hp
		collectParams(t, 2);
		if (m_host) m_host->setCharHealth(m_params[0].i, m_params[1].i);
		return 0;
	case 0x0226: // GET_CHAR_HEALTH char -> hp
		collectParams(t, 1);
		storeGlobalOrLocalInt(m_host ? m_host->getCharHealth(m_params[0].i) : 100);
		return 0;
	case 0x0118: // IS_CHAR_DEAD char
		collectParams(t, 1);
		updateCompareFlag(t, !m_host || m_host->isCharDead(m_params[0].i));
		return 0;
	case 0x056D: // DOES_CHAR_EXIST char
		collectParams(t, 1);
		updateCompareFlag(t, m_host && m_host->doesCharExist(m_params[0].i));
		return 0;
	case 0x0109: // ADD_SCORE player delta
		collectParams(t, 2);
		if (m_host) m_host->addMoney(m_params[1].i);
		return 0;
	case 0x010B: // STORE_SCORE player -> money
		collectParams(t, 1);
		storeGlobalOrLocalInt(m_host ? m_host->getMoney() : 0);
		return 0;
	case 0x010D: // ALTER_WANTED_LEVEL player level
		collectParams(t, 2);
		if (m_host) m_host->setWanted(m_params[1].i, false);
		return 0;
	case 0x010E: // ALTER_WANTED_LEVEL_NO_DROP player level
		collectParams(t, 2);
		if (m_host) m_host->setWanted(m_params[1].i, true);
		return 0;
	case 0x0110: // CLEAR_WANTED_LEVEL player
		collectParams(t, 1);
		if (m_host) m_host->setWanted(0, false);
		return 0;
	case 0x01F0: // SET_MAX_WANTED_LEVEL level
		collectParams(t, 1);
		if (m_host) m_host->setMaxWanted(m_params[0].i);
		return 0;
	case 0x01B2: // GIVE_WEAPON_TO_CHAR char wep ammo
		collectParams(t, 3);
		if (m_host) m_host->giveCharWeapon(m_params[0].i, m_params[1].i, m_params[2].i);
		return 0;
	case 0x01B9: // SET_CURRENT_CHAR_WEAPON char wep
		collectParams(t, 2);
		if (m_host) m_host->setCharWeapon(m_params[0].i, m_params[1].i);
		return 0;
	case 0x0470: // GET_CURRENT_CHAR_WEAPON char -> wep
		collectParams(t, 1);
		storeGlobalOrLocalInt(m_host ? m_host->getCharWeapon(m_params[0].i) : 0);
		return 0;
	case 0x041A: // GET_AMMO_IN_CHAR_WEAPON char wep -> ammo
		collectParams(t, 2);
		storeGlobalOrLocalInt(m_host ? m_host->getCharWeaponAmmo(m_params[0].i, m_params[1].i) : 0);
		return 0;
	case 0x0129: { // CREATE_CHAR_INSIDE_CAR car pedType modelId -> handle
		collectParams(t, 3);
		float x = 0, y = 0, z = 0;
		if (m_host) m_host->getCarPos(m_params[0].i, x, y, z);
		const int h = m_host ? m_host->createChar(m_params[1].i, m_params[2].i, x, y, z) : 0;
		storeGlobalOrLocalInt(h);
		return 0;
	}
	case 0x01C8: { // CREATE_CHAR_AS_PASSENGER car pedType modelId seat -> handle
		collectParams(t, 4);
		float x = 0, y = 0, z = 0;
		if (m_host) m_host->getCarPos(m_params[0].i, x, y, z);
		const int h = m_host ? m_host->createChar(m_params[1].i, m_params[2].i, x + 1.2f, y, z) : 0;
		storeGlobalOrLocalInt(h);
		return 0;
	}
	case 0x0187: { // ADD_BLIP_FOR_CHAR char -> blip
		collectParams(t, 1);
		const int b = m_host ? m_host->addBlipForChar(m_params[0].i) : 0;
		storeGlobalOrLocalInt(b);
		return 0;
	}
	case 0x0188: { // ADD_BLIP_FOR_OBJECT obj -> blip
		collectParams(t, 1);
		const int b = m_host ? m_host->addBlipForObject(m_params[0].i) : 0;
		storeGlobalOrLocalInt(b);
		return 0;
	}
	case 0x05CB: // TASK_ENTER_CAR_AS_DRIVER char car time
		collectParams(t, 3);
		if (m_host && m_params[0].i == 1) m_host->warpPlayerIntoCar(m_params[1].i);
		return 0;
	case 0x05CA: // TASK_ENTER_CAR_AS_PASSENGER char car time seat
		collectParams(t, 4);
		return 0;
	case 0x05CD: // TASK_LEAVE_CAR char car
		collectParams(t, 2);
		return 0;
	case 0x05D1: // TASK_CAR_DRIVE_TO_COORD char car x y z speed mode model style
		collectParams(t, 9);
		return 0;
	case 0x00A7: // CAR_GOTO_COORDINATES car x y z
		collectParams(t, 4);
		return 0;
	case 0x00D9: // STORE_CAR_CHAR_IS_IN char -> car
	case 0x03C0: // STORE_CAR_CHAR_IS_IN_NO_SAVE char -> car
		collectParams(t, 1);
		storeGlobalOrLocalInt(m_host && m_params[0].i == 1 ? m_host->getPlayerCarHandle() : 0);
		return 0;
	case 0x0449: // IS_CHAR_ON_FOOT char
		collectParams(t, 1);
		updateCompareFlag(t, !m_host || m_params[0].i != 1 || !m_host->isPlayerInAnyCar());
		return 0;
	case 0x0448: // IS_CHAR_SITTING_IN_CAR char car
		collectParams(t, 2);
		updateCompareFlag(t, m_host && m_params[0].i == 1 && m_host->isPlayerInCar(m_params[1].i));
		return 0;
	case 0x05D3: // TASK_GO_STRAIGHT_TO_COORD char x y z mode time
		collectParams(t, 6);
		if (m_host) m_host->taskGoToCoord(m_params[0].i, m_params[1].f, m_params[2].f, m_params[3].f, m_params[4].i);
		return 0;
	case 0x05E2: // TASK_KILL_CHAR_ON_FOOT char target
		collectParams(t, 2);
		if (m_host) m_host->taskKillChar(m_params[0].i, m_params[1].i);
		return 0;
	case 0x0687: // CLEAR_CHAR_TASKS char
	case 0x0792: // CLEAR_CHAR_TASKS_IMMEDIATELY char
		collectParams(t, 1);
		if (m_host) m_host->taskClear(m_params[0].i);
		return 0;
	case 0x00DF: // IS_CHAR_IN_ANY_CAR char
		collectParams(t, 1);
		updateCompareFlag(t, m_host && m_params[0].i == 1 && m_host->isPlayerInAnyCar());
		return 0;
	case 0x00DB: // IS_CHAR_IN_CAR char car
		collectParams(t, 2);
		updateCompareFlag(t, m_host && m_params[0].i == 1 && m_host->isPlayerInCar(m_params[1].i));
		return 0;
	case 0x00DD: // IS_CHAR_IN_MODEL char modelId
		collectParams(t, 2);
		updateCompareFlag(t, m_host && m_params[0].i == 1 && m_host->isPlayerInModel(m_params[1].i));
		return 0;
	case 0x036A: // WARP_CHAR_INTO_CAR char car
		collectParams(t, 2);
		if (m_host && m_params[0].i == 1) m_host->warpPlayerIntoCar(m_params[1].i);
		return 0;
	case 0x00E1: // IS_BUTTON_PRESSED pad button
		collectParams(t, 2);
		updateCompareFlag(t, m_host && m_host->isButtonPressed(m_params[0].i, m_params[1].i));
		return 0;

	// --- Locate / Area Checks -----------------------------------------------
	case 0x00EC: case 0x00ED: case 0x00EE: { // LOCATE_CHAR_{ANY_MEANS,ON_FOOT,IN_CAR}_2D
		collectParams(t, 6);
		float px = 0, py = 0, pz = 0;
		if (m_host) m_host->getPlayerPos(px, py, pz);
		const bool inCar = m_host && m_host->isPlayerInAnyCar();
		const bool modeOk = op == 0x00EC || (op == 0x00ED && !inCar) || (op == 0x00EE && inCar);
		const bool inside = modeOk &&
		                    fabsf(px - m_params[1].f) <= m_params[3].f &&
		                    fabsf(py - m_params[2].f) <= m_params[4].f;
		updateCompareFlag(t, inside);
		return 0;
	}
	case 0x00FE: case 0x00FF: case 0x0100: { // LOCATE_CHAR_{ANY_MEANS,ON_FOOT,IN_CAR}_3D
		collectParams(t, 8);
		float px = 0, py = 0, pz = 0;
		if (m_host) m_host->getPlayerPos(px, py, pz);
		const bool inCar = m_host && m_host->isPlayerInAnyCar();
		const bool modeOk = op == 0x00FE || (op == 0x00FF && !inCar) || (op == 0x0100 && inCar);
		const bool inside = modeOk &&
		                    fabsf(px - m_params[1].f) <= m_params[4].f &&
		                    fabsf(py - m_params[2].f) <= m_params[5].f &&
		                    fabsf(pz - m_params[3].f) <= m_params[6].f;
		updateCompareFlag(t, inside);
		return 0;
	}
	case 0x00A3: { // IS_CHAR_IN_AREA_2D char x1 y1 x2 y2 sphere
		collectParams(t, 6);
		float px = 0, py = 0, pz = 0;
		if (m_host) m_host->getPlayerPos(px, py, pz);
		const float x0 = fminf(m_params[1].f, m_params[3].f), x1 = fmaxf(m_params[1].f, m_params[3].f);
		const float y0 = fminf(m_params[2].f, m_params[4].f), y1 = fmaxf(m_params[2].f, m_params[4].f);
		updateCompareFlag(t, px >= x0 && px <= x1 && py >= y0 && py <= y1);
		return 0;
	}
	case 0x00A4: { // IS_CHAR_IN_AREA_3D char x1 y1 z1 x2 y2 z2 sphere
		collectParams(t, 8);
		float px = 0, py = 0, pz = 0;
		if (m_host) m_host->getPlayerPos(px, py, pz);
		const float x0 = fminf(m_params[1].f, m_params[4].f), x1 = fmaxf(m_params[1].f, m_params[4].f);
		const float y0 = fminf(m_params[2].f, m_params[5].f), y1 = fmaxf(m_params[2].f, m_params[5].f);
		const float z0 = fminf(m_params[3].f, m_params[6].f), z1 = fmaxf(m_params[3].f, m_params[6].f);
		updateCompareFlag(t, px >= x0 && px <= x1 && py >= y0 && py <= y1 && pz >= z0 && pz <= z1);
		return 0;
	}

	// --- Vehicles -----------------------------------------------------------
	case 0x00A5: { // CREATE_CAR modelId x y z -> handle
		collectParams(t, 4);
		const int h = m_host ? m_host->createCar(m_params[0].i, m_params[1].f, m_params[2].f, m_params[3].f) : 0;
		storeGlobalOrLocalInt(h);
		return 0;
	}
	case 0x00A6: // DELETE_CAR handle
		collectParams(t, 1);
		if (m_host) m_host->deleteCar(m_params[0].i);
		return 0;
	case 0x01C3: // MARK_CAR_AS_NO_LONGER_NEEDED handle
		collectParams(t, 1);
		if (m_host) m_host->releaseCar(m_params[0].i);
		return 0;
	case 0x0119: // IS_CAR_DEAD handle
		collectParams(t, 1);
		updateCompareFlag(t, !m_host || m_host->isCarDead(m_params[0].i));
		return 0;
	case 0x00AA: { // GET_CAR_COORDINATES handle -> x y z
		collectParams(t, 1);
		float x = 0, y = 0, z = 0;
		if (m_host) m_host->getCarPos(m_params[0].i, x, y, z);
		m_params[0].f = x; m_params[1].f = y; m_params[2].f = z;
		storeParams(t, 3);
		return 0;
	}
	case 0x00AB: // SET_CAR_COORDINATES handle x y z
		collectParams(t, 4);
		if (m_host) m_host->setCarPos(m_params[0].i, m_params[1].f, m_params[2].f, m_params[3].f);
		return 0;
	case 0x0174: // GET_CAR_HEADING handle -> deg
		collectParams(t, 1);
		storeGlobalOrLocalFloat(m_host ? m_host->getCarHeading(m_params[0].i) : 0.0f);
		return 0;
	case 0x0175: // SET_CAR_HEADING handle deg
		collectParams(t, 2);
		if (m_host) m_host->setCarHeading(m_params[0].i, m_params[1].f);
		return 0;
	case 0x0224: // SET_CAR_HEALTH handle hp
		collectParams(t, 2);
		if (m_host) m_host->setCarHealth(m_params[0].i, m_params[1].i);
		return 0;
	case 0x0227: // GET_CAR_HEALTH handle -> hp
		collectParams(t, 1);
		storeGlobalOrLocalInt(m_host ? m_host->getCarHealth(m_params[0].i) : 0);
		return 0;
	case 0x0229: // CHANGE_CAR_COLOUR handle prim sec
		collectParams(t, 3);
		if (m_host) m_host->changeCarColour(m_params[0].i, m_params[1].i, m_params[2].i);
		return 0;
	case 0x020A: // LOCK_CAR_DOORS handle lockStatus
		collectParams(t, 2);
		return 0;
	case 0x020B: // EXPLODE_CAR handle
		collectParams(t, 1);
		if (m_host) m_host->explodeCar(m_params[0].i);
		return 0;
	case 0x01AD: { // LOCATE_CAR_2D handle x y rx ry sphere
		collectParams(t, 6);
		float cx = 0, cy = 0, cz = 0;
		const bool ok = m_host && m_host->getCarPos(m_params[0].i, cx, cy, cz) &&
		                fabsf(cx - m_params[1].f) <= m_params[3].f &&
		                fabsf(cy - m_params[2].f) <= m_params[4].f;
		updateCompareFlag(t, ok);
		return 0;
	}
	case 0x01AF: { // LOCATE_CAR_3D handle x y z rx ry rz sphere
		collectParams(t, 8);
		float cx = 0, cy = 0, cz = 0;
		const bool ok = m_host && m_host->getCarPos(m_params[0].i, cx, cy, cz) &&
		                fabsf(cx - m_params[1].f) <= m_params[4].f &&
		                fabsf(cy - m_params[2].f) <= m_params[5].f &&
		                fabsf(cz - m_params[3].f) <= m_params[6].f;
		updateCompareFlag(t, ok);
		return 0;
	}

	// --- Time, Weather, World, Streaming & Entry/Exits ----------------------
	case 0x00BF: { // GET_TIME_OF_DAY -> h m
		int h = 12, m = 0;
		if (m_host) m_host->getTimeOfDay(h, m);
		m_params[0].i = h; m_params[1].i = m;
		storeParams(t, 2);
		return 0;
	}
	case 0x00C0: // SET_TIME_OF_DAY h m
		collectParams(t, 2);
		if (m_host) m_host->setTimeOfDay(m_params[0].i, m_params[1].i);
		return 0;
	case 0x01B5: // FORCE_WEATHER w
		collectParams(t, 1);
		if (m_host) m_host->forceWeather(m_params[0].i, false);
		return 0;
	case 0x01B6: // FORCE_WEATHER_NOW w
		collectParams(t, 1);
		if (m_host) m_host->forceWeather(m_params[0].i, true);
		return 0;
	case 0x01B7: // RELEASE_WEATHER
		if (m_host) m_host->releaseWeather();
		return 0;
	case 0x04BB: // SET_AREA_VISIBLE area
		collectParams(t, 1);
		if (m_host) m_host->setArea(m_params[0].i);
		return 0;
	case 0x077E: // GET_AREA_VISIBLE -> area
		storeGlobalOrLocalInt(m_host ? m_host->getArea() : 0);
		return 0;
	case 0x07FB: { // SWITCH_ENTRY_EXIT "name" enable
		char nm[16];
		readTextLabel(t, nm, sizeof nm);
		collectParams(t, 1);
		if (m_host) m_host->switchEntryExit(nm, m_params[0].i != 0);
		return 0;
	}
	case 0x0247: // REQUEST_MODEL modelId
		collectParams(t, 1);
		if (m_host) m_host->requestModel(m_params[0].i);
		return 0;
	case 0x0248: // HAS_MODEL_LOADED modelId
		collectParams(t, 1);
		updateCompareFlag(t, !m_host || m_host->hasModelLoaded(m_params[0].i));
		return 0;
	case 0x0249: // MARK_MODEL_AS_NO_LONGER_NEEDED modelId
		collectParams(t, 1);
		if (m_host) m_host->releaseModel(m_params[0].i);
		return 0;
	case 0x038B: // LOAD_ALL_MODELS_NOW
		return 0;
	case 0x04E4: // REQUEST_COLLISION x y
		collectParams(t, 2);
		return 0;
	case 0x03CB: // LOAD_SCENE x y z
		collectParams(t, 3);
		return 0;
	case 0x009A: { // CREATE_CHAR pedType modelId x y z -> handle
		collectParams(t, 5);
		const int h = m_host ? m_host->createChar(m_params[0].i, m_params[1].i, m_params[2].f, m_params[3].f, m_params[4].f) : 0;
		storeGlobalOrLocalInt(h);
		return 0;
	}
	case 0x009B: // DELETE_CHAR handle
		collectParams(t, 1);
		if (m_host) m_host->deleteChar(m_params[0].i);
		return 0;
	case 0x01C2: // MARK_CHAR_AS_NO_LONGER_NEEDED handle
		collectParams(t, 1);
		if (m_host) m_host->releaseChar(m_params[0].i);
		return 0;
	case 0x056E: // DOES_VEHICLE_EXIST handle
		collectParams(t, 1);
		updateCompareFlag(t, m_host && m_host->doesCarExist(m_params[0].i));
		return 0;
	case 0x02E3: // GET_CAR_SPEED handle -> spd
		collectParams(t, 1);
		storeGlobalOrLocalFloat(m_host ? m_host->getCarSpeed(m_params[0].i) : 0.0f);
		return 0;
	case 0x01C1: // IS_CAR_STOPPED handle
		collectParams(t, 1);
		updateCompareFlag(t, !m_host || fabsf(m_host->getCarSpeed(m_params[0].i)) < 0.2f);
		return 0;
	case 0x01F4: // IS_CAR_UPSIDEDOWN handle
		collectParams(t, 1);
		updateCompareFlag(t, m_host && m_host->isCarUpsideDown(m_params[0].i));
		return 0;
	case 0x0918: // SET_CAR_ENGINE_ON handle on
		collectParams(t, 2);
		if (m_host) m_host->setCarEngineOn(m_params[0].i, m_params[1].i != 0);
		return 0;

	// --- Objects, Pickups, Spheres, Stats & World Queries -------------------
	case 0x0107: // CREATE_OBJECT model x y z -> handle
	case 0x029B: { // CREATE_OBJECT_NO_OFFSET model x y z -> handle
		collectParams(t, 4);
		const int h = m_host ? m_host->createObject(m_params[0].i, m_params[1].f, m_params[2].f, m_params[3].f) : 0;
		storeGlobalOrLocalInt(h);
		return 0;
	}
	case 0x0176: // GET_OBJECT_HEADING handle -> deg
		collectParams(t, 1);
		storeGlobalOrLocalFloat(m_host ? m_host->getObjectHeading(m_params[0].i) : 0.0f);
		return 0;
	case 0x0177: // SET_OBJECT_HEADING handle deg
		collectParams(t, 2);
		if (m_host) m_host->setObjectHeading(m_params[0].i, m_params[1].f);
		return 0;
	case 0x014B: { // CREATE_CAR_GENERATOR x y z h model prim sec force alarm lock minD maxD -> handle
		collectParams(t, 12);
		const int h = m_host ? m_host->createCarGenerator(m_params[0].f, m_params[1].f, m_params[2].f,
		                                                  m_params[3].f, m_params[4].i, m_params[5].i, m_params[6].i) : 0;
		storeGlobalOrLocalInt(h);
		return 0;
	}
	case 0x09E2: { // CREATE_CAR_GENERATOR_WITH_PLATE x y z h model prim sec force alarm lock minD maxD "plate" -> handle
		collectParams(t, 12);
		char plate[16];
		readTextLabel(t, plate, sizeof plate);
		const int h = m_host ? m_host->createCarGenerator(m_params[0].f, m_params[1].f, m_params[2].f,
		                                                  m_params[3].f, m_params[4].i, m_params[5].i, m_params[6].i) : 0;
		storeGlobalOrLocalInt(h);
		return 0;
	}
	case 0x014C: // SWITCH_CAR_GENERATOR handle amount
		collectParams(t, 2);
		if (m_host) m_host->switchCarGenerator(m_params[0].i, m_params[1].i);
		return 0;
	case 0x0615: // OPEN_SEQUENCE_TASK -> handle
		storeGlobalOrLocalInt(1);
		return 0;
	case 0x0616: // CLOSE_SEQUENCE_TASK handle
	case 0x061B: // CLEAR_SEQUENCE_TASK handle
		collectParams(t, 1);
		return 0;
	case 0x0618: // PERFORM_SEQUENCE_TASK char seq
		collectParams(t, 2);
		return 0;
	case 0x062E: // GET_SCRIPT_TASK_STATUS char task -> status (7 = finished)
		collectParams(t, 2);
		storeGlobalOrLocalInt(7);
		return 0;
	case 0x03CF: // LOAD_MISSION_AUDIO slot audioId
		collectParams(t, 2);
		return 0;
	case 0x03D0: // HAS_MISSION_AUDIO_LOADED slot
	case 0x03D2: // HAS_MISSION_AUDIO_FINISHED slot
		collectParams(t, 1);
		updateCompareFlag(t, true);
		return 0;
	case 0x03D1: // PLAY_MISSION_AUDIO slot
	case 0x040D: // CLEAR_MISSION_AUDIO slot
		collectParams(t, 1);
		return 0;
	case 0x00BB: // PRINT "key" ms flag
		{
			char key[16];
			readTextLabel(t, key, sizeof key);
			collectParams(t, 2);
			if (m_host) m_host->printText(key, m_params[0].i, 0);
			return 0;
		}
	case 0x01E5: // PRINT_WITH_NUMBER_NOW "key" num ms flag
		{
			char key[16];
			readTextLabel(t, key, sizeof key);
			collectParams(t, 3);
			if (m_host) m_host->printText(key, m_params[1].i, 0);
			return 0;
		}
	case 0x04CE: // ADD_SHORT_RANGE_SPRITE_BLIP_FOR_COORD x y z sprite -> handle
		{
			collectParams(t, 4);
			const int b = m_host ? m_host->addBlipForCoord(m_params[0].f, m_params[1].f, m_params[2].f, m_params[3].i) : 0;
			storeGlobalOrLocalInt(b);
			return 0;
		}
	case 0x0108: // DELETE_OBJECT handle
		collectParams(t, 1);
		if (m_host) m_host->deleteObject(m_params[0].i);
		return 0;
	case 0x03CA: // DOES_OBJECT_EXIST handle
		collectParams(t, 1);
		updateCompareFlag(t, m_host && m_host->doesObjectExist(m_params[0].i));
		return 0;
	case 0x01BB: { // GET_OBJECT_COORDINATES handle -> x y z
		collectParams(t, 1);
		float x = 0, y = 0, z = 0;
		if (m_host) m_host->getObjectPos(m_params[0].i, x, y, z);
		m_params[0].f = x; m_params[1].f = y; m_params[2].f = z;
		storeParams(t, 3);
		return 0;
	}
	case 0x01BC: // SET_OBJECT_COORDINATES handle x y z
		collectParams(t, 4);
		if (m_host) m_host->setObjectPos(m_params[0].i, m_params[1].f, m_params[2].f, m_params[3].f);
		return 0;
	case 0x0213: { // CREATE_PICKUP model type x y z -> handle
		collectParams(t, 5);
		const int h = m_host ? m_host->createPickup(m_params[0].i, m_params[1].i, m_params[2].f, m_params[3].f, m_params[4].f, 0) : 0;
		storeGlobalOrLocalInt(h);
		return 0;
	}
	case 0x032B: { // CREATE_PICKUP_WITH_AMMO model type ammo x y z -> handle
		collectParams(t, 6);
		const int h = m_host ? m_host->createPickup(m_params[0].i, m_params[1].i, m_params[3].f, m_params[4].f, m_params[5].f, m_params[2].i) : 0;
		storeGlobalOrLocalInt(h);
		return 0;
	}
	case 0x0214: // HAS_PICKUP_BEEN_COLLECTED handle
		collectParams(t, 1);
		updateCompareFlag(t, m_host && m_host->hasPickupCollected(m_params[0].i));
		return 0;
	case 0x0215: // REMOVE_PICKUP handle
		collectParams(t, 1);
		if (m_host) m_host->removePickup(m_params[0].i);
		return 0;
	case 0x03BC: { // ADD_SPHERE x y z radius -> handle
		collectParams(t, 4);
		const int h = m_host ? m_host->addSphere(m_params[0].f, m_params[1].f, m_params[2].f, m_params[3].f) : 0;
		storeGlobalOrLocalInt(h);
		return 0;
	}
	case 0x03BD: // REMOVE_SPHERE handle
		collectParams(t, 1);
		if (m_host) m_host->removeSphere(m_params[0].i);
		return 0;
	case 0x02CE: // GET_GROUND_Z_FOR_3D_COORD x y z -> gz
		collectParams(t, 3);
		storeGlobalOrLocalFloat(m_host ? m_host->getGroundZ(m_params[0].f, m_params[1].f, m_params[2].f) : m_params[2].f);
		return 0;
	case 0x07C7: // GET_HEADING_FROM_VECTOR_2D dx dy -> deg
		collectParams(t, 2);
		storeGlobalOrLocalFloat(atan2f(-m_params[0].f, m_params[1].f) * RAD_TO_DEG);
		return 0;
	case 0x0629: // SET_INT_STAT stat val
		collectParams(t, 2);
		if (m_host) m_host->setIntStat(m_params[0].i, m_params[1].i);
		return 0;
	case 0x062A: // SET_FLOAT_STAT stat val
		collectParams(t, 2);
		if (m_host) m_host->setFloatStat(m_params[0].i, m_params[1].f);
		return 0;
	case 0x0623: // INCREMENT_INT_STAT stat delta
		collectParams(t, 2);
		if (m_host) m_host->setIntStat(m_params[0].i, m_host->getIntStat(m_params[0].i) + m_params[1].i);
		return 0;
	case 0x0624: // INCREMENT_FLOAT_STAT stat delta
		collectParams(t, 2);
		if (m_host) m_host->setFloatStat(m_params[0].i, m_host->getFloatStat(m_params[0].i) + m_params[1].f);
		return 0;
	case 0x0652: // GET_INT_STAT stat -> val
		collectParams(t, 1);
		storeGlobalOrLocalInt(m_host ? m_host->getIntStat(m_params[0].i) : 0);
		return 0;
	case 0x0653: // GET_FLOAT_STAT stat -> val
		collectParams(t, 1);
		storeGlobalOrLocalFloat(m_host ? m_host->getFloatStat(m_params[0].i) : 0.0f);
		return 0;
	case 0x0570: { // ADD_SHORT_RANGE_SPRITE_BLIP_FOR_COORD x y z sprite -> handle
		collectParams(t, 4);
		const int b = m_host ? m_host->addBlipForCoord(m_params[0].f, m_params[1].f, m_params[2].f, m_params[3].i) : 0;
		storeGlobalOrLocalInt(b);
		return 0;
	}
	case 0x075C: // DOES_BLIP_EXIST handle
		collectParams(t, 1);
		updateCompareFlag(t, m_host && m_host->doesBlipExist(m_params[0].i));
		return 0;

	// --- Streamed Scripts (script.img) --------------------------------------
	case 0x08A9: // STREAM_SCRIPT id
	case 0x08AA: // STREAM_SCRIPT_INTERNAL id
		collectParams(t, 1);
		loadStreamedScript(m_params[0].i);
		return 0;
	case 0x08AB: // HAS_STREAMED_SCRIPT_LOADED id
		collectParams(t, 1);
		updateCompareFlag(t, isStreamedScriptLoaded(m_params[0].i) || !m_imgFile);
		return 0;
	case 0x090F: // MARK_STREAMED_SCRIPT_AS_NO_LONGER_NEEDED id
	case 0x0910: // REMOVE_STREAMED_SCRIPT id
		collectParams(t, 1);
		unloadStreamedScript(m_params[0].i);
		return 0;
	case 0x0913: { // START_NEW_STREAMED_SCRIPT id [varargs...] 0x00
		collectParams(t, 1);
		const int idx = startStreamedScript(m_params[0].i);
		if (idx >= 0) readNewThreadParams(t, m_threads[idx]);
		else { Thread dummy{}; readNewThreadParams(t, dummy); }
		return 0;
	}
	case 0x0914: // REGISTER_STREAMED_SCRIPT_INTERNAL id
		collectParams(t, 1);
		return 0;
	case 0x0926: { // GET_NUMBER_OF_INSTANCES_OF_STREAMED_SCRIPT id -> count
		collectParams(t, 1);
		const int slot = findStreamSlot(m_params[0].i);
		int cnt = 0;
		if (slot >= 0)
			for (const Thread& th : m_threads) if (th.active && th.streamSlot == slot) cnt++;
		storeGlobalOrLocalInt(cnt);
		return 0;
	}
	case 0x01F7: // SET_POLICE_IGNORE_PLAYER player flag
	case 0x0619: // SET_CHAR_COLLISION char flag
		collectParams(t, 2);
		return 0;
	case 0x0395: // CLEAR_AREA x y z radius clearParticles
		collectParams(t, 5);
		return 0;
	case 0x03EF: // MAKE_PLAYER_SAFE_FOR_CUTSCENE player
	case 0x0581: // DISPLAY_RADAR flag
	case 0x0879: // SET_GANG_WARS_ACTIVE flag
	case 0x0997: // SET_MISSION_RESPECT_TOTAL n
	case 0x09BA: // DISPLAY_ZONE_NAMES flag
	case 0x042C: // SET_TOTAL_NUMBER_OF_MISSIONS n
	case 0x030D: // SET_PROGRESS_TOTAL n
	case 0x02ED: // SET_COLLECTABLE1_TOTAL n
		collectParams(t, 1);
		return 0;

	// --- Camera, Fade, Cutscenes, Text & Blips ------------------------------
	case 0x016A: // DO_FADE ms dir
		collectParams(t, 2);
		if (m_host) m_host->doFade(m_params[0].i, m_params[1].i);
		return 0;
	case 0x016B: // GET_FADING_STATUS
		updateCompareFlag(t, m_host && m_host->isFading());
		return 0;
	case 0x015F: // SET_FIXED_CAMERA_POSITION x y z rx ry rz
		collectParams(t, 6);
		if (m_host) m_host->setFixedCamera(m_params[0].f, m_params[1].f, m_params[2].f);
		return 0;
	case 0x0160: // POINT_CAMERA_AT_POINT x y z switchStyle
		collectParams(t, 4);
		if (m_host) m_host->pointCameraAt(m_params[0].f, m_params[1].f, m_params[2].f);
		return 0;
	case 0x015A: // RESTORE_CAMERA
		if (m_host) m_host->restoreCamera(false);
		return 0;
	case 0x02EB: // RESTORE_CAMERA_JUMPCUT
	case 0x0373: // SET_CAMERA_BEHIND_PLAYER
		if (m_host) m_host->restoreCamera(true);
		return 0;
	case 0x02A3: // SWITCH_WIDESCREEN on
		collectParams(t, 1);
		if (m_host) m_host->switchWidescreen(m_params[0].i != 0);
		return 0;
	case 0x02E4: { // LOAD_CUTSCENE "name"
		char nm[16];
		readTextLabel(t, nm, sizeof nm);
		if (m_host) m_host->loadCutscene(nm);
		return 0;
	}
	case 0x06B9: // HAS_CUTSCENE_LOADED
		updateCompareFlag(t, !m_host || m_host->hasCutsceneLoaded());
		return 0;
	case 0x02E7: // START_CUTSCENE
		if (m_host) m_host->startCutscene();
		return 0;
	case 0x02E8: // GET_CUTSCENE_TIME -> ms
		storeGlobalOrLocalInt((int32_t)(m_host ? m_host->getCutsceneTimeMs() : 0));
		return 0;
	case 0x02E9: // HAS_CUTSCENE_FINISHED
		updateCompareFlag(t, !m_host || m_host->hasCutsceneFinished());
		return 0;
	case 0x02EA: // CLEAR_CUTSCENE
		if (m_host) m_host->clearCutscene();
		return 0;
	case 0x0244: // SET_CUTSCENE_OFFSET x y z
		collectParams(t, 3);
		return 0;
	case 0x054C: { // LOAD_MISSION_TEXT "table"
		char tbl[16];
		readTextLabel(t, tbl, sizeof tbl);
		if (m_host) m_host->loadMissionText(tbl);
		return 0;
	}
	case 0x00BC: { // PRINT_NOW "key" ms flag
		char key[16];
		readTextLabel(t, key, sizeof key);
		collectParams(t, 2);
		if (m_host) m_host->printText(key, m_params[0].i, 0);
		return 0;
	}
	case 0x00BA: { // PRINT_BIG "key" ms style
		char key[16];
		readTextLabel(t, key, sizeof key);
		collectParams(t, 2);
		if (m_host) m_host->printText(key, m_params[0].i, m_params[1].i);
		return 0;
	}
	case 0x01E3: { // PRINT_WITH_NUMBER_BIG "key" num ms style (e.g. M_PASS $reward)
		char key[16];
		readTextLabel(t, key, sizeof key);
		collectParams(t, 3);
		if (m_host) m_host->printBigNumber(key, m_params[0].i, m_params[1].i, m_params[2].i);
		return 0;
	}
	case 0x0394: // PLAY_MISSION_PASSED_TUNE id
		collectParams(t, 1);
		if (m_host) m_host->playMissionPassedTune(m_params[0].i);
		return 0;
	case 0x030C: // PLAYER_MADE_PROGRESS n
		collectParams(t, 1);
		return 0;
	case 0x0318: { // REGISTER_MISSION_PASSED "name"
		char nm[16];
		readTextLabel(t, nm, sizeof nm);
		return 0;
	}
	case 0x03E5: { // PRINT_HELP "key"
		char key[16];
		readTextLabel(t, key, sizeof key);
		if (m_host) m_host->printText(key, 4000, -1);
		return 0;
	}
	case 0x00BE: // CLEAR_PRINTS
	case 0x03E6: // CLEAR_HELP
		if (m_host) m_host->clearPrints();
		return 0;
	case 0x018A: { // ADD_BLIP_FOR_COORD x y z -> handle
		collectParams(t, 3);
		const int b = m_host ? m_host->addBlipForCoord(m_params[0].f, m_params[1].f, m_params[2].f, 0) : 0;
		storeGlobalOrLocalInt(b);
		return 0;
	}
	case 0x02A8: { // ADD_SPRITE_BLIP_FOR_COORD x y z sprite -> handle
		collectParams(t, 4);
		const int b = m_host ? m_host->addBlipForCoord(m_params[0].f, m_params[1].f, m_params[2].f, m_params[3].i) : 0;
		storeGlobalOrLocalInt(b);
		return 0;
	}
	case 0x0186: { // ADD_BLIP_FOR_CAR car -> handle
		collectParams(t, 1);
		const int b = m_host ? m_host->addBlipForCar(m_params[0].i) : 0;
		storeGlobalOrLocalInt(b);
		return 0;
	}
	case 0x0164: // REMOVE_BLIP handle
		collectParams(t, 1);
		if (m_host) m_host->removeBlip(m_params[0].i);
		return 0;
	case 0x0165: // CHANGE_BLIP_COLOUR handle colour
		collectParams(t, 2);
		if (m_host) m_host->changeBlipColour(m_params[0].i, m_params[1].i);
		return 0;
	case 0x018B: // CHANGE_BLIP_DISPLAY handle display
		collectParams(t, 2);
		return 0;

	default: {
		// Complete GTA SA stock opcode parameter-metadata table (0x0000..0x0A4E):
		// safely consumes exact typed arguments + outputs + varargs without IP desync.
		if (op < k_opcodeMetaCount) {
			const uint16_t meta = k_opcodeMeta[op];
			const int totalFixed = meta & 31;
			if (totalFixed < 31) {
				const int numOut = (meta >> 5) & 15;
				const int numIn = totalFixed > numOut ? totalFixed - numOut : 0;
				const bool isCond = (meta & (1u << 9)) != 0;
				const bool defTrue = (meta & (1u << 10)) != 0;
				const bool isVar = (meta & (1u << 11)) != 0;
				bool ok = true;
				for (int i = 0; i < numIn && ok; i++) ok = skipOneParam(t, false);
				for (int i = 0; i < numOut && ok; i++) ok = skipOneParam(t, true);
				if (isVar && ok) {
					for (;;) {
						uint8_t peek = 0;
						if (!readBytes(t.ip, &peek, 1, t.streamSlot)) { ok = false; break; }
						if (peek == PARAM_END) { t.ip++; break; }
						ok = skipOneParam(t, false);
						if (!ok) break;
					}
				}
				if (ok && !t.faulted) {
					if (isCond) updateCompareFlag(t, defTrue);
					m_stats.stubbedOpcodes++;
					if (m_host) m_host->onStubbedOpcode(op);
					return 0;
				}
			}
		}
		// Genuine invalid/unknown opcode: record diagnostics and halt only this thread.
		m_stats.unknownOpcodes++;
		m_stats.lastUnknownOp = op;
		m_stats.lastUnknownIp = opIp;
		memcpy(m_stats.lastUnknownThread, t.name, sizeof m_stats.lastUnknownThread);
		t.faulted = true;
		if (m_host) m_host->onUnknownOpcode(op, opIp, t.name);
		return 2;
	}
	}
}

} // namespace scm
