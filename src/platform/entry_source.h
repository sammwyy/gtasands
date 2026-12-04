#pragma once

#include <stdint.h>

namespace entryexits { struct Entry; }

namespace entry_source {

bool load(entryexits::Entry*& out, uint16_t& count);
bool interiorsOpen();

}
