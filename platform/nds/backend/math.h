#pragma once

#include <nds.h>
#include <stdint.h>
#include <math.h>

namespace math_backend {

inline int32_t divide64(int64_t numerator, int32_t denominator) {
	return ::div64(numerator, denominator);
}
inline int32_t divide32(int32_t numerator, int32_t denominator) {
	return ::div32(numerator, denominator);
}
inline uint32_t squareRoot32(uint32_t number) { return ::sqrt32(number); }
inline uint32_t squareRoot64(uint64_t number) { return ::sqrt64(number); }
inline float squareRoot(float number) { return ::hw_sqrtf(number); }
inline int32_t multiplyFixed(int32_t a, int32_t b) { return ::mulf32(a, b); }
inline int32_t divideFixed(int32_t a, int32_t b) { return ::divf32(a, b); }
inline int32_t squareRootFixed(int32_t a) { return ::sqrtf32(a); }
inline float angle(float y, float x) {
	const int32_t fy = floattof32(y), fx = floattof32(x);
	if (fy || fx) return f32tofloat(atan2_f32(fy, fx));
	return y == 0.0f && x == 0.0f ? 0.0f : atan2f(y, x);
}
inline void sincos(float radians, float& s, float& c) {
	const int angle = (int)(radians * 5215.19f) & 0x7FFF;
	s = (float)sinLerp(angle) * (1.0f / 4096.0f);
	c = (float)cosLerp(angle) * (1.0f / 4096.0f);
}

}
