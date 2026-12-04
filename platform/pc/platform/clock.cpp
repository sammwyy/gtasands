#include "platform/frame_clock.h"
#include "platform/uptime.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

namespace uptime {

uint32_t milliseconds() {
#ifdef _WIN32
	static ULONGLONG start;
	static bool initialized;
	if (!initialized) { start = GetTickCount64(); initialized = true; }
	return (uint32_t)(GetTickCount64() - start);
#else
	static timespec start;
	static bool initialized;
	timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	if (!initialized) { start = now; initialized = true; }
	const int64_t seconds = (int64_t)now.tv_sec - start.tv_sec;
	const int64_t nanoseconds = (int64_t)now.tv_nsec - start.tv_nsec;
	return (uint32_t)(seconds * 1000 + nanoseconds / 1000000);
#endif
}

}

namespace frame_clock {

uint32_t vblanks() { return (uint32_t)((uint64_t)uptime::milliseconds() * 60 / 1000); }

}
