#pragma once

#include <stddef.h>
#include <stdint.h>

#include "assets/ds_formats.h"
#include "game/anim_clip.h"

// The DANM record layout and decoding stay in the DS backend. All accessors
// are inline so bone sampling adds no virtual dispatch or copies on ARM9.
namespace anim_backend {

inline const ds::AnimEntry* wire(anim::Clip c) { return (const ds::AnimEntry*)c.data; }
inline const ds::AnimSeq* wire(anim::Sequence s) { return (const ds::AnimSeq*)s.data; }

inline int count(anim::Clip c) { return wire(c)->numSeqs; }
inline anim::Sequence first(anim::Clip c) { return { wire(c) + 1 }; }
inline int boneTag(anim::Sequence s) { return wire(s)->boneTag; }
inline int frames(anim::Sequence s) { return wire(s)->numFrames; }
inline bool hasTranslation(anim::Sequence s) { return wire(s)->hasTrans != 0; }
inline int translationShift(anim::Sequence s) { return wire(s)->transShift; }
inline int keyStride(anim::Sequence s) { return hasTranslation(s) ? 16 : 10; }
inline const uint8_t* keys(anim::Sequence s) { return (const uint8_t*)(wire(s) + 1); }
inline anim::Sequence next(anim::Sequence s) {
	const size_t bytes = ((size_t)frames(s) * keyStride(s) + 3) & ~3u;
	return { keys(s) + bytes };
}

}
