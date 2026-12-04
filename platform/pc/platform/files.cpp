#include "platform/files.h"

#include <string.h>

#include "platform/pc/platform/files.h"
#include "tools/portable/gamefiles.h"

static gamefiles s_game;
static bool s_ready;

extern "C" void pc_files_set_root(const char* root) {
	s_ready = gamefiles_init(&s_game, root) != 0;
}

namespace files {

FILE* open(const char* path, const char* mode) {
	if (!s_ready || !path || !mode || (strcmp(mode, "r") && strcmp(mode, "rb")))
		return nullptr;
	char resolved[PATH_MAX];
	const char* relative = !strncmp(path, "game:/", 6) ? path + 6 : path;
	return gamefiles_resolve(&s_game, relative, resolved) ? fopen(resolved, mode) : nullptr;
}

}
