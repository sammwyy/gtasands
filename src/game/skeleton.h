#pragma once

#include "engine/types.h"

namespace anim {

// Runtime bone hierarchy, independent of DMDL or the original DFF skin.
// Matrices and positions use the game's 20.12 fixed-point convention.
struct Node {
	int16_t parent, boneId;
};

struct Skeleton {
	uint16_t numBones;
	const Node* nodes;
	const s32* invBone;    // numBones * 12
	const s32* bindLocal;  // numBones * 12
	const s32* bonePos;    // numBones * 3
	s32* bindQ;            // numBones * 4, computed on first use
};

}
