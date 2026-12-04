#pragma once

#include "game/collision_types.h"

namespace col::internal {

constexpr int32_t WALL_NZ = 2458;

struct View {
	const Sphere* sph;
	const Box* box;
	const Node* node;
	const Face* face;
	const int16_t* vert;
};

inline View view(const Model* model) {
	const uint8_t* p = (const uint8_t*)(model + 1);
	View v;
	v.sph = (const Sphere*)p;
	p += model->numSpheres * sizeof(Sphere);
	v.box = (const Box*)p;
	p += model->numBoxes * sizeof(Box);
	v.node = (const Node*)p;
	p += model->numNodes * sizeof(Node);
	v.face = (const Face*)p;
	p += model->numFaces * sizeof(Face);
	v.vert = (const int16_t*)p;
	return v;
}

inline void toLocal(const Near& n, const int32_t w[3], int32_t l[3]) {
	const int32_t d0 = w[0] - (n.pos[0] >> 5), d1 = w[1] - (n.pos[1] >> 5), d2 = w[2] - (n.pos[2] >> 5);
	for (int k = 0; k < 3; k++)
		l[k] = (d0 * n.r[k * 3] + d1 * n.r[k * 3 + 1] + d2 * n.r[k * 3 + 2]) >> 12;
}

inline void toWorldDir(const Near& n, const int32_t l[3], int32_t w[3]) {
	for (int j = 0; j < 3; j++)
		w[j] = (l[0] * n.r[j] + l[1] * n.r[3 + j] + l[2] * n.r[6 + j]) >> 12;
}

inline int32_t worldNz(const Near& n, const int16_t nl[3]) {
	return (nl[0] * n.r[2] + nl[1] * n.r[5] + nl[2] * n.r[8]) >> 12;
}

inline bool overlaps(const int16_t mn[3], const int16_t mx[3], const int32_t lo[3], const int32_t hi[3]) {
	return lo[0] <= mx[0] && hi[0] >= mn[0] && lo[1] <= mx[1] && hi[1] >= mn[1] && lo[2] <= mx[2] && hi[2] >= mn[2];
}

inline bool faceOverlaps(const int16_t* const tri[3], const int32_t lo[3], const int32_t hi[3]) {
	for (int k = 0; k < 3; k++) {
		const int32_t a = tri[0][k], b = tri[1][k], c = tri[2][k];
		if ((a < lo[k] && b < lo[k] && c < lo[k]) || (a > hi[k] && b > hi[k] && c > hi[k])) return false;
	}
	return true;
}

template <class F>
inline void forFaces(const Model* model, const View& v, const int32_t lo[3],
                     const int32_t hi[3], F&& fn, uint32_t* tests = nullptr) {
	if (!model->numNodes) return;
	uint16_t stack[48];
	int sp = 0;
	stack[sp++] = 0;
	while (sp) {
		const Node& nd = v.node[stack[--sp]];
		if (!overlaps(nd.min, nd.max, lo, hi)) continue;
		if (nd.b & 0x8000) {
			for (int fi = nd.a, end = nd.a + (nd.b & 0x7FFF); fi < end; fi++) {
				const Face& face = v.face[fi];
				const int16_t* const tri[3] = { v.vert + face.a * 3, v.vert + face.b * 3, v.vert + face.c * 3 };
				if (tests) ++*tests;
				if (faceOverlaps(tri, lo, hi)) fn(face, tri);
			}
		} else if (sp + 2 <= (int)(sizeof stack / sizeof stack[0])) {
			stack[sp++] = nd.b;
			stack[sp++] = nd.a;
		}
	}
}

}
