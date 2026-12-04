#include "platform/files.h"

namespace files {

FILE* open(const char* path, const char* mode) { return fopen(path, mode); }

}
