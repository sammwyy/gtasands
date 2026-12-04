#pragma once

#include <stdint.h>

namespace world {

// DS DWLD file access; only the NDS collision reader needs these offsets.
bool readAt(uint32_t offset, void* dst, uint32_t bytes);
uint32_t colOffset();

}
