#pragma once

#include <stdint.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

namespace perf {

using Tick = uint64_t;
inline Tick ticks() {
#ifdef _WIN32
	LARGE_INTEGER counter;
	QueryPerformanceCounter(&counter);
	return (Tick)counter.QuadPart;
#else
	timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint64_t)now.tv_sec * 1000000000u + (uint64_t)now.tv_nsec;
#endif
}
inline uint32_t usSince(Tick start) {
#ifdef _WIN32
	LARGE_INTEGER frequency;
	QueryPerformanceFrequency(&frequency);
	return (uint32_t)((ticks() - start) * 1000000 / frequency.QuadPart);
#else
	return (uint32_t)((ticks() - start) / 1000);
#endif
}

}
