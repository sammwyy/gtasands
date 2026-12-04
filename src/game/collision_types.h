#pragma once

#include <stdint.h>

namespace col {

// Compact runtime collision geometry: integer world units (1/128 metre)
// and a face BVH. The DS reader decodes DWLD records into these structures;
// the PC reader can build the same view from original COL archives.
struct ModelIndex {
	uint32_t offset, size;
	uint16_t radius, pad;
};
struct Model {
	int16_t bmin[3], bmax[3];
	uint16_t numSpheres, numBoxes, numNodes, numVerts;
	uint16_t numFaces, pad;
};
struct Sphere { int16_t c[3]; uint16_t r; uint8_t surface, light, pad[2]; };
struct Box { int16_t min[3], max[3]; uint8_t surface, light, pad[2]; };
struct Node { int16_t min[3], max[3]; uint16_t a, b; };
struct Face { uint16_t a, b, c; uint8_t surface, light; int16_t n[3]; uint16_t pad; };

// An instance held in the near-query window. The backing model stays
// resident until the next collision update.
struct Near {
	int32_t pos[3];
	int16_t r[9];
	uint16_t model;
	const Model* c;
	int32_t dist, lo[3], hi[3];
};

}
