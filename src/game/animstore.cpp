#include "game/animstore.h"

#include "engine/hash.h"
#include "mem/mem.h"
#include "platform/anim_source.h"

namespace animstore {

using DirRef = anim_source::Entry;

struct Block {
	anim_source::Reader* reader;
	uint32_t count;
	uint32_t blockHash;  // fnv1a(animation block name)
	DirRef* dir;         // sorted by hash
};

struct Clip {
	uint32_t hash;
	uint32_t size;
	uint32_t lastUse;
	uint16_t refs;
	uint8_t block;
	uint8_t pinned;
	uint8_t used;
	void* data;
};

static Block s_blocks[mem::budget::MAX_ANIM_BLOCKS];
static int s_numBlocks;
static Clip* s_clips;
static int s_numClips;
static uint32_t s_bytes, s_clock;

void init() {
	if (!s_clips)
		s_clips = (Clip*)mem::zalloc(mem::budget::MAX_ANIM_CLIPS * sizeof(Clip), mem::TAG_ANIM);
}

static bool readAt(const Block& b, uint32_t off, void* dst, uint32_t size) {
	return anim_source::read(b.reader, off, dst, size);
}

static int addBlock(anim_source::Reader* reader, const anim_source::Directory& dir) {
	Block b{ reader, dir.count, dir.hash, dir.entries };
	// insertion sort: directories are a few hundred entries, once per load
	for (uint32_t i = 1; i < b.count; i++) {
		const DirRef v = b.dir[i];
		uint32_t j = i;
		for (; j > 0 && b.dir[j - 1].hash > v.hash; j--) b.dir[j] = b.dir[j - 1];
		b.dir[j] = v;
	}
	s_blocks[s_numBlocks] = b;
	return s_numBlocks++;
}

int openFile(const char* path) {
	init();
	if (!s_clips || s_numBlocks >= mem::budget::MAX_ANIM_BLOCKS) return NO_BLOCK;
	anim_source::Directory dir{};
	anim_source::Reader* reader = anim_source::openFile(path, dir);
	return reader ? addBlock(reader, dir) : NO_BLOCK;
}

int openArchive(const char* entry) {
	init();
	if (!s_clips || s_numBlocks >= mem::budget::MAX_ANIM_BLOCKS) return NO_BLOCK;
	anim_source::Directory dir{};
	anim_source::Reader* reader = anim_source::openArchive(entry, dir);
	return reader ? addBlock(reader, dir) : NO_BLOCK;
}

int findBlock(const char* name) {
	const uint32_t h = sa_hash::fnv1a(name);
	for (int i = 0; i < s_numBlocks; i++)
		if (s_blocks[i].blockHash == h) return i;
	return NO_BLOCK;
}

static const DirRef* lookup(int block, uint32_t h) {
	if ((unsigned)block >= (unsigned)s_numBlocks) return nullptr;
	const Block& b = s_blocks[block];
	uint32_t lo = 0, hi = b.count;
	while (lo < hi) {
		const uint32_t mid = (lo + hi) / 2;
		if (b.dir[mid].hash < h) lo = mid + 1;
		else hi = mid;
	}
	return lo < b.count && b.dir[lo].hash == h ? &b.dir[lo] : nullptr;
}

bool hasClip(int block, const char* name) { return name && lookup(block, sa_hash::fnv1a(name)); }

static void evict(Clip& c) {
	s_bytes -= c.size;
	mem::free(c.data);
	c = {};
	s_numClips--;
}

// Least-recently-used unreferenced clip, or nullptr.
static Clip* lruVictim() {
	Clip* best = nullptr;
	for (int i = 0; i < mem::budget::MAX_ANIM_CLIPS; i++) {
		Clip& c = s_clips[i];
		if (!c.used) continue;
		if (!c.refs && !c.pinned && (!best || c.lastUse < best->lastUse)) best = &c;
	}
	return best;
}

void trim(uint32_t budget) {
	while (s_bytes > budget) {
		Clip* v = lruVictim();
		if (!v) break;
		evict(*v);
	}
}

Clip* acquire(int block, const char* name) {
	if (!s_clips || !name || (unsigned)block >= (unsigned)s_numBlocks) return nullptr;
	const uint32_t h = sa_hash::fnv1a(name);
	Clip* hit = nullptr;
	for (int i = 0; i < mem::budget::MAX_ANIM_CLIPS; i++) {
		Clip& c = s_clips[i];
		if (!c.used) continue;
		if (c.block == block && c.hash == h) hit = &c;
	}
	if (hit) {
		hit->refs++;
		hit->lastUse = ++s_clock;
		return hit;
	}
	const DirRef* d = lookup(block, h);
	if (!d) return nullptr;
	trim(mem::budget::ANIM_CACHE_BYTES > d->size ? mem::budget::ANIM_CACHE_BYTES - d->size : 0);
	if (s_numClips >= mem::budget::MAX_ANIM_CLIPS) {
		Clip* v = lruVictim();
		if (!v) return nullptr;
		evict(*v);
	}
	void* data = mem::alloc(d->size, mem::TAG_ANIM);
	while (!data) {   // heap pressure: give back cached clips before failing
		Clip* v = lruVictim();
		if (!v) break;
		evict(*v);
		data = mem::alloc(d->size, mem::TAG_ANIM);
	}
	if (!data) return nullptr;
	if (!readAt(s_blocks[block], d->offset, data, d->size)) {
		mem::free(data);
		return nullptr;
	}
	Clip* c = nullptr;
	for (int i = 0; i < mem::budget::MAX_ANIM_CLIPS; i++)
		if (!s_clips[i].used) { c = &s_clips[i]; break; }
	if (!c) { mem::free(data); return nullptr; }
	s_numClips++;
	c->hash = h;
	c->size = d->size;
	c->lastUse = ++s_clock;
	c->refs = 1;
	c->block = (uint8_t)block;
	c->pinned = 0;
	c->used = 1;
	c->data = data;
	s_bytes += d->size;
	return c;
}

void release(Clip* c) {
	if (c && c->refs) c->refs--;
}

bool pin(int block, const char* name) {
	Clip* c = acquire(block, name);
	if (!c) return false;
	c->pinned = 1;
	c->refs--;   // the pin is the permanent reference
	return true;
}

anim::Clip entry(const Clip* c) { return { c ? c->data : nullptr }; }
uint32_t residentBytes() { return s_bytes; }
int residentClips() { return s_numClips; }

}
