#pragma once

#include <stdint.h>

#include "game/anim_clip.h"

// The PC decoder maps original IFP keys to contiguous canonical fixed-point
// keys at load time; the shared evaluator never sees an IFP or a DS record.
namespace anim_backend {

struct Track {
	int16_t boneTag;
	uint16_t numFrames;
	uint8_t hasTrans, transShift;
	const uint8_t* keys;
};

struct ClipData {
	const Track* tracks;
	uint16_t numSeqs;
};

inline const ClipData* wire(anim::Clip c) { return (const ClipData*)c.data; }
inline const Track* wire(anim::Sequence s) { return (const Track*)s.data; }
inline int count(anim::Clip c) { return wire(c)->numSeqs; }
inline anim::Sequence first(anim::Clip c) { return { wire(c)->tracks }; }
inline anim::Sequence next(anim::Sequence s) { return { wire(s) + 1 }; }
inline int boneTag(anim::Sequence s) { return wire(s)->boneTag; }
inline int frames(anim::Sequence s) { return wire(s)->numFrames; }
inline bool hasTranslation(anim::Sequence s) { return wire(s)->hasTrans != 0; }
inline int translationShift(anim::Sequence s) { return wire(s)->transShift; }
inline int keyStride(anim::Sequence s) { return hasTranslation(s) ? 16 : 10; }
inline const uint8_t* keys(anim::Sequence s) { return wire(s)->keys; }

}
