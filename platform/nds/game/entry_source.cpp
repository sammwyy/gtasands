#include "platform/entry_source.h"

#include <stddef.h>
#include <stdio.h>

#include "assets/ds_formats.h"
#include "game/entryexits.h"
#include "game/streaming.h"
#include "mem/mem.h"

namespace entry_source {

static_assert(sizeof(entryexits::Entry) == sizeof(ds::EntryExit) &&
              offsetof(entryexits::Entry, link) == offsetof(ds::EntryExit, link));

bool load(entryexits::Entry*& out, uint16_t& count) {
	FILE* file = fopen("game:/data/entry_exits.denx", "rb");
	if (!file) return false;
	ds::EntryExitHeader header;
	const bool valid = fread(&header, sizeof header, 1, file) == 1 &&
	                   header.magic == DS_FOURCC('D', 'E', 'N', 'X') &&
	                   header.version == 3 && header.count <= 1024;
	entryexits::Entry* entries = valid
		? (entryexits::Entry*)mem::alloc(sizeof(entryexits::Entry) * header.count, mem::TAG_WORLD)
		: nullptr;
	const bool ok = entries && fread(entries, sizeof(entryexits::Entry), header.count, file) == header.count;
	fclose(file);
	if (!ok) { mem::free(entries); return false; }
	out = entries;
	count = header.count;
	return true;
}

bool interiorsOpen() { return streaming::g_interiors.isOpen(); }

}
