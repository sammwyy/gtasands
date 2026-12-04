#include "platform/log.h"

#include <stdarg.h>
#include <stdio.h>

#include "hud/hud.h"

namespace logging {

void message(const char* fmt, ...) {
	char text[128];
	va_list args;
	va_start(args, fmt);
	vsnprintf(text, sizeof text, fmt, args);
	va_end(args);
	hud::log("%s", text);
}

}
