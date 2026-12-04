#pragma once

namespace anim {

// Backend-owned clip and track handles. The evaluator only sees canonical
// fixed-point quaternion/translation keys through backend/animation.h.
struct Clip {
	const void* data;
	explicit operator bool() const { return data != nullptr; }
};

struct Sequence {
	const void* data;
	explicit operator bool() const { return data != nullptr; }
};

}
