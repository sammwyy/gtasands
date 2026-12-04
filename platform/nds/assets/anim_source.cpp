#include "platform/anim_source.h"

#include <stdio.h>
#include <string.h>

#include "assets/ds_formats.h"
#include "assets/pack.h"
#include "game/streaming.h"
#include "hud/hud.h"
#include "mem/mem.h"

namespace anim_source {

struct Reader {
	FILE* file;
	const Pack* pack;
	uint32_t base;
};

bool read(Reader* r, uint32_t off, void* dst, uint32_t bytes) {
	if (r->pack) return r->pack->read(r->base + off, dst, bytes);
	return fseek(r->file, (long)(r->base + off), SEEK_SET) == 0 &&
	       fread(dst, 1, bytes, r->file) == bytes;
}

void close(Reader* r) {
	if (!r) return;
	if (r->file) fclose(r->file);
	mem::free(r);
}

static bool directory(Reader* r, Directory& out) {
	ds::AnimHeader h;
	if (!read(r, 0, &h, sizeof h) || h.magic != DS_FOURCC('D', 'A', 'N', 'M') ||
	    (h.version != 2 && h.version != 3)) {
		hud::log("\x1b[31manim block: bad DANM (rebuild assets)\x1b[39m");
		return false;
	}
	Entry* entries = (Entry*)mem::alloc((size_t)h.numAnims * sizeof(Entry), mem::TAG_ANIM);
	if (!entries) return false;
	mem::Scratch scratch;
	ds::AnimDirEntry* raw = (ds::AnimDirEntry*)scratch.alloc((size_t)h.numAnims * sizeof(ds::AnimDirEntry));
	if (!raw || !read(r, sizeof h, raw, (uint32_t)h.numAnims * sizeof(ds::AnimDirEntry))) {
		mem::free(entries);
		return false;
	}
	for (unsigned i = 0; i < h.numAnims; i++) {
		char name[25];
		memcpy(name, raw[i].name, 24);
		name[24] = 0;
		entries[i] = { ds::fnv1a(name), raw[i].offset, raw[i].size };
	}
	out = { ds::fnv1a(h.block), h.numAnims, entries };
	return true;
}

Reader* openFile(const char* path, Directory& out) {
	FILE* file = fopen(path, "rb");
	if (!file) return nullptr;
	Reader* r = (Reader*)mem::alloc(sizeof(Reader), mem::TAG_ANIM);
	if (!r) { fclose(file); return nullptr; }
	*r = { file, nullptr, 0 };
	if (!directory(r, out)) { close(r); return nullptr; }
	return r;
}

Reader* openArchive(const char* name, Directory& out) {
	ds::PackEntry e;
	if (!streaming::g_anim.find(name, e)) return nullptr;
	Reader* r = (Reader*)mem::alloc(sizeof(Reader), mem::TAG_ANIM);
	if (!r) return nullptr;
	*r = { nullptr, &streaming::g_anim, e.offset };
	if (!directory(r, out)) { close(r); return nullptr; }
	return r;
}

}
