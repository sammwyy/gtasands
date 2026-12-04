#pragma once

#include <stdio.h>

namespace files {

// Opens a logical game:/ resource. The backend resolves the original game
// tree on PC or the NitroFS/SD device on DS.
FILE* open(const char* path, const char* mode);

}
