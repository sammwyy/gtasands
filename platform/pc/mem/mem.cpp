#include "mem/mem.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace mem {

struct Block {
	void* raw;
	size_t bytes;
	Tag tag;
};

static size_t s_used[TAG_COUNT], s_peak, s_total;

void init() {}

void* alloc(size_t n, Tag tag, size_t align) {
	if (tag >= TAG_COUNT || !align || (align & (align - 1))) return nullptr;
	if (align < alignof(Block)) align = alignof(Block);
	if (n > SIZE_MAX - align - sizeof(Block)) return nullptr;
	void* raw = malloc(n + align + sizeof(Block));
	if (!raw) return nullptr;
	const uintptr_t start = (uintptr_t)raw + sizeof(Block);
	uintptr_t address = (start + align - 1) & ~(uintptr_t)(align - 1);
	Block* info = (Block*)(address - sizeof(Block));
	*info = { raw, n, tag };
	s_used[tag] += n;
	s_total += n;
	if (s_total > s_peak) s_peak = s_total;
	return (void*)address;
}

void* zalloc(size_t n, Tag tag) {
	void* p = alloc(n, tag);
	if (p) memset(p, 0, n);
	return p;
}

void free(void* p) {
	if (!p) return;
	const Block info = *(Block*)((uintptr_t)p - sizeof(Block));
	s_used[info.tag] -= info.bytes;
	s_total -= info.bytes;
	::free(info.raw);
}

void* realloc(void* p, size_t n, Tag tag) {
	if (!p) return alloc(n, tag);
	if (!n) { free(p); return nullptr; }
	const size_t previous = ((Block*)((uintptr_t)p - sizeof(Block)))->bytes;
	void* next = alloc(n, tag);
	if (!next) return nullptr;
	memcpy(next, p, previous < n ? previous : n);
	free(p);
	return next;
}

void* perm(size_t n, Tag tag, size_t align) { return alloc(n, tag, align); }

struct Spill {
	Spill* next;
	void* data;
};

Scratch::Scratch() : m_mark(nullptr), m_spill{}, m_nspill(0) {}

Scratch::~Scratch() {
	for (int i = 0; i < m_nspill; i++) mem::free(m_spill[i]);
	Spill* entry = (Spill*)m_mark;
	while (entry) {
		Spill* next = entry->next;
		mem::free(entry->data);
		::free(entry);
		entry = next;
	}
}

void* Scratch::alloc(size_t n, size_t align) {
	void* data = mem::alloc(n, TAG_TEMP, align);
	if (!data) return nullptr;
	if (m_nspill < 4) {
		m_spill[m_nspill++] = data;
		return data;
	}
	Spill* entry = (Spill*)malloc(sizeof(Spill));
	if (!entry) { mem::free(data); return nullptr; }
	*entry = { (Spill*)m_mark, data };
	m_mark = (uint8_t*)entry;
	return data;
}

RegionStats stats(Region region) {
	return { region == REGION_STREAM ? SIZE_MAX : 0, region == REGION_STREAM ? s_total : 0,
	         region == REGION_STREAM ? s_peak : 0, region == REGION_STREAM ? SIZE_MAX - s_total : 0,
	         0, 0 };
}

uint32_t tagBytes(Tag tag) { return tag < TAG_COUNT && s_used[tag] <= UINT32_MAX ? (uint32_t)s_used[tag] : 0; }

const char* tagName(Tag tag) {
	static const char* const names[] = { "sys", "text", "model", "texture", "anim",
	                                    "audio", "radar", "hud", "pack", "world",
	                                    "col", "ped", "temp" };
	return tag < TAG_COUNT ? names[tag] : "?";
}

size_t totalBytes() { return s_total; }
void summary(char* buf, int n) {
	if (buf && n > 0) snprintf(buf, (size_t)n, "host %u KB", (unsigned)(s_total >> 10));
}
bool check() { return true; }

}
