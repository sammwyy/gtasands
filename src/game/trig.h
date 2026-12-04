#pragma once

#include "backend/math.h"

namespace trig {

inline float atan2(float y, float x) {
	return math_backend::angle(y, x);
}

inline void sincos(float radians, float& s, float& c) {
	math_backend::sincos(radians, s, c);
}

}
