#pragma once

#include <stdint.h>

namespace anim_source {

struct Entry {
	uint32_t hash, offset, size;
};
struct Directory {
	uint32_t hash, count;
	Entry* entries;
};
struct Reader;

// Backends own the source format, archive lookup, clip bytes and I/O. The
// shared animation cache owns the returned directory and clip lifetimes.
Reader* openFile(const char* path, Directory& out);
Reader* openArchive(const char* name, Directory& out);
bool read(Reader* source, uint32_t offset, void* dst, uint32_t size);
void close(Reader* source);

}
