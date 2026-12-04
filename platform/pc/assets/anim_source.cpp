#include "platform/anim_source.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "backend/animation.h"
#include "engine/hash.h"
#include "mem/mem.h"
#include "platform/pc/assets/anim_source.h"
#include "tools/portable/gamefiles.h"
#include "tools/portable/ifp.h"
#include "tools/portable/img.h"

namespace anim_source {

struct Reader {
	ifp_package* original;
};

static gamefiles s_game;
static bool s_rootReady;
static img_entry* s_index;
static size_t s_indexCount;

static bool same(const char* a, const char* b) {
	while (*a && *b) {
		char x = *a++, y = *b++;
		if (x >= 'A' && x <= 'Z') x += 'a' - 'A';
		if (y >= 'A' && y <= 'Z') y += 'a' - 'A';
		if (x != y) return false;
	}
	return !*a && !*b;
}

void close(Reader* reader) {
	if (!reader) return;
	ifp_release(reader->original);
	mem::free(reader);
}

static Reader* parsed(uint8_t* bytes, size_t length, Directory& out) {
	ifp_package* package = ifp_parse(bytes, length);
	::free(bytes);
	if (!package) return nullptr;
	const size_t count = ifp_animation_count(package);
	if (count > UINT32_MAX / sizeof(Entry)) {
		ifp_release(package);
		return nullptr;
	}
	Entry* entries = (Entry*)mem::alloc(count * sizeof(Entry), mem::TAG_ANIM);
	Reader* reader = (Reader*)mem::alloc(sizeof(Reader), mem::TAG_ANIM);
	if (!entries || !reader) {
		mem::free(entries);
		mem::free(reader);
		ifp_release(package);
		return nullptr;
	}
	reader->original = package;
	for (size_t i = 0; i < count; i++) {
		const size_t seqCount = ifp_sequence_count(package, i);
		if (seqCount > UINT16_MAX || seqCount > (SIZE_MAX - sizeof(anim_backend::ClipData)) / sizeof(anim_backend::Track)) {
			mem::free(entries);
			close(reader);
			return nullptr;
		}
		size_t size = sizeof(anim_backend::ClipData) + seqCount * sizeof(anim_backend::Track);
		for (size_t j = 0; j < seqCount; j++) {
			ifp_sequence_info seq;
			if (!ifp_sequence_view(package, i, j, &seq) || seq.frames > UINT16_MAX ||
			    seq.frames > (SIZE_MAX - size) / (seq.translated ? 16u : 10u)) {
				mem::free(entries);
				close(reader);
				return nullptr;
			}
			size += seq.frames * (seq.translated ? 16u : 10u);
		}
		if (size > UINT32_MAX) {
			mem::free(entries);
			close(reader);
			return nullptr;
		}
		entries[i] = { sa_hash::fnv1a(ifp_animation_name(package, i)), (uint32_t)i, (uint32_t)size };
	}
	out = { sa_hash::fnv1a(ifp_block_name(package)), (uint32_t)count, entries };
	return reader;
}

Reader* openFile(const char* path, Directory& out) {
	if (!s_rootReady || !path) return nullptr;
	const char* relative = !strncmp(path, "game:/", 6) ? path + 6 : path;
	uint8_t* bytes = nullptr;
	size_t length = 0;
	return gamefiles_read_file(&s_game, relative, &bytes, &length) ?
	       parsed(bytes, length, out) : nullptr;
}

static bool loadIndex() {
	if (s_index) return true;
	char path[PATH_MAX];
	if (!gamefiles_resolve(&s_game, "anim/anim.img", path)) return false;
	FILE* file = fopen(path, "rb");
	if (!file) return false;
	uint8_t header[8];
	size_t length = 0;
	bool ok = fread(header, 1, sizeof header, file) == sizeof header &&
	          img_index_size(header, sizeof header, &length) && length <= 32 * 1024 * 1024;
	uint8_t* bytes = ok ? (uint8_t*)malloc(length) : nullptr;
	if (!bytes) ok = false;
	if (ok) {
		memcpy(bytes, header, sizeof header);
		ok = fread(bytes + sizeof header, 1, length - sizeof header, file) == length - sizeof header &&
		     img_parse_index(bytes, length, &s_index, &s_indexCount);
	}
	free(bytes);
	fclose(file);
	return ok;
}

Reader* openArchive(const char* name, Directory& out) {
	if (!s_rootReady || !name || !loadIndex()) return nullptr;
	const img_entry* entry = nullptr;
	for (size_t i = 0; i < s_indexCount; i++)
		if (same(s_index[i].name, name)) { entry = &s_index[i]; break; }
	if (!entry || entry->offset > LONG_MAX) return nullptr;
	char path[PATH_MAX];
	if (!gamefiles_resolve(&s_game, "anim/anim.img", path)) return nullptr;
	FILE* file = fopen(path, "rb");
	if (!file) return nullptr;
	uint8_t* bytes = (uint8_t*)malloc(entry->size);
	const bool ok = bytes && fseek(file, (long)entry->offset, SEEK_SET) == 0 &&
	                fread(bytes, 1, entry->size, file) == entry->size;
	fclose(file);
	if (!ok) { free(bytes); return nullptr; }
	return parsed(bytes, entry->size, out);
}

static void put16(uint8_t* dst, int value) {
	dst[0] = (uint8_t)value;
	dst[1] = (uint8_t)(value >> 8);
}

static int shiftFor(const ifp_package* pkg, size_t animation, size_t sequence, size_t frames) {
	int64_t max = 0;
	for (size_t i = 0; i < frames; i++)
		for (unsigned c = 5; c < 8; c++) {
			const int64_t value = ifp_frame_value(pkg, animation, sequence, i, c);
			const int64_t magnitude = value < 0 ? -value : value;
			if (magnitude > max) max = magnitude;
		}
	int shift = 0;
	while (shift < 12 && max > (32767 << shift)) shift++;
	return shift < 12 ? shift : -1;
}

static int shifted(int32_t value, int shift) {
	if (!shift) return value;
	const int64_t magnitude = value < 0 ? -(int64_t)value : (int64_t)value;
	const int64_t base = magnitude >> shift;
	const int64_t fraction = magnitude & ((1 << shift) - 1);
	const int64_t half = 1 << (shift - 1);
	const int result = (int)(base + (fraction > half || (fraction == half && (base & 1))));
	return value < 0 ? -result : result;
}

bool read(Reader* reader, uint32_t index, void* dst, uint32_t bytes) {
	const ifp_package* pkg = reader->original;
	if (index >= ifp_animation_count(pkg)) return false;
	const size_t count = ifp_sequence_count(pkg, index);
	size_t size = sizeof(anim_backend::ClipData) + count * sizeof(anim_backend::Track);
	for (size_t i = 0; i < count; i++) {
		ifp_sequence_info seq;
		if (!ifp_sequence_view(pkg, index, i, &seq)) return false;
		size += seq.frames * (seq.translated ? 16u : 10u);
	}
	if (size != bytes) return false;
	uint8_t* const blob = (uint8_t*)dst;
	auto* clip = (anim_backend::ClipData*)blob;
	auto* tracks = (anim_backend::Track*)(blob + sizeof(*clip));
	uint8_t* keys = (uint8_t*)(tracks + count);
	*clip = { tracks, (uint16_t)count };
	for (size_t i = 0; i < count; i++) {
		ifp_sequence_info seq;
		if (!ifp_sequence_view(pkg, index, i, &seq)) return false;
		if (seq.bone < INT16_MIN || seq.bone > INT16_MAX) return false;
		const int shift = seq.translated ? shiftFor(pkg, index, i, seq.frames) : 0;
		if (shift < 0) return false;
		tracks[i] = { (int16_t)seq.bone, (uint16_t)seq.frames, (uint8_t)seq.translated,
		              (uint8_t)shift, keys };
		const int stride = seq.translated ? 16 : 10;
		for (size_t frame = 0; frame < seq.frames; frame++) {
			uint8_t* key = keys + frame * stride;
			for (unsigned c = 0; c < 5; c++)
				put16(key + c * 2, (int)ifp_frame_value(pkg, index, i, frame, c));
			if (seq.translated)
				for (unsigned c = 0; c < 3; c++)
					put16(key + 10 + c * 2,
					      shifted(ifp_frame_value(pkg, index, i, frame, c + 5), shift));
		}
		keys += seq.frames * stride;
	}
	return true;
}

}

extern "C" void pc_anim_set_root(const char* path) {
	using namespace anim_source;
	if (s_index) { img_free(s_index); s_index = nullptr; s_indexCount = 0; }
	s_rootReady = gamefiles_init(&s_game, path) != 0;
}
