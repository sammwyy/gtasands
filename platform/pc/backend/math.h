#pragma once

#include <math.h>
#include <stdint.h>

namespace math_backend {

inline int32_t divide64(int64_t numerator, int32_t denominator) {
	return (int32_t)(numerator / denominator);
}
inline int32_t divide32(int32_t numerator, int32_t denominator) {
	return numerator / denominator;
}
inline uint32_t squareRoot32(uint32_t number) {
	return (uint32_t)sqrt((double)number);
}
inline uint32_t squareRoot64(uint64_t number) {
	return (uint32_t)sqrt((double)number);
}
inline float squareRoot(float number) { return sqrtf(number); }
inline int32_t multiplyFixed(int32_t a, int32_t b) {
	return (int32_t)(((int64_t)a * b) >> 12);
}
inline int32_t divideFixed(int32_t a, int32_t b) {
	return (int32_t)(((int64_t)a * 4096) / b);
}
inline int32_t squareRootFixed(int32_t a) {
	return a > 0 ? (int32_t)sqrt((double)a * 4096.0) : 0;
}
inline float angle(float y, float x) { return atan2f(y, x); }
inline void sincos(float radians, float& s, float& c) {
	s = sinf(radians);
	c = cosf(radians);
}

}
