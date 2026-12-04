#include "platform/log.h"

#include <stdarg.h>
#include <stdio.h>

namespace logging {

void message(const char* fmt, ...) {
	va_list args;
	va_start(args, fmt);
	vfprintf(stderr, fmt, args);
	va_end(args);
	fputc('\n', stderr);
}

}
