#include "game/peddata.h"

namespace peddata {

int pedGroupOf(int group, int worldZone) {
	// ePopcycleGroup -> first ePopcyclePedGroup; LA/SF/VG variants are adjacent.
	static const uint8_t base[18] = { 0, 3, 6, 9, 10, 11, 14, 17, 20, 23, 26, 29, 30, 33, 36, 39, 40, 41 };
	static const uint8_t triple[18] = { 1, 1, 1, 0, 0, 1, 1, 1, 1, 1, 1, 0, 1, 1, 1, 0, 0, 0 };
	if (worldZone < 0 || worldZone > 2) worldZone = 0;
	if (group >= 0 && group < 18) return base[group] + (triple[group] ? worldZone : 0);
	if (group >= 18 && group < 33) return group + 24;
	return -1;
}

const Zone* zoneAt(float x, float y) {
	const Zone* best = nullptr;
	int32_t bestArea = 0x7FFFFFFF;
	const int32_t ix = (int32_t)(x * 16.0f), iy = (int32_t)(y * 16.0f);
	int count;
	const Zone* table = zoneTable(count);
	for (int i = 0; i < count; i++) {
		const Zone& z = table[i];
		if (ix < z.x1 * 16 || ix > z.x2 * 16 || iy < z.y1 * 16 || iy > z.y2 * 16) continue;
		const int32_t area = (int32_t)(z.x2 - z.x1) * (z.y2 - z.y1);
		if (area < bestArea) { bestArea = area; best = &z; }
	}
	return best;
}

int nearestNode(float x, float y, float z, float range) {
	int best = -1;
	float bestDistance = range * range;
	forNodesNear(x, y, range, [&](int i) {
		const PathNode* n = node(i);
		if (!n) return true;
		const float dx = nodeX(n) - x, dy = nodeY(n) - y, dz = (nodeZ(n) - z) * 3.0f;
		const float distance = dx * dx + dy * dy + dz * dz;
		if (distance < bestDistance) { bestDistance = distance; best = i; }
		return true;
	});
	return best;
}

}
