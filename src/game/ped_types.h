#pragma once

#include <stdint.h>

namespace peddata {

// Logical population and path graph data. Platform readers decode their
// respective on-disk formats into these compact runtime records.
struct Model {
	uint16_t modelId;
	uint8_t pedType, stat, animGroup, race, flags, pad;
	uint16_t carsMask, pad2;
};

struct Name { char model[24], txd[24]; };

struct Stat {
	uint8_t fleeDistance, headingChangeRate;
	uint8_t fear, temper, lawfulness, sexiness;
	uint8_t attackStrength, defendWeakness;
	uint8_t shootingRate, decisionMaker, pad[2];
};

enum AnimClip : uint8_t {
	ANIM_WALK, ANIM_RUN, ANIM_SPRINT, ANIM_IDLE, ANIM_ROADCROSS,
	ANIM_WALKSTART, ANIM_COUNT
};
struct AnimGroup { char name[16]; char clip[ANIM_COUNT][24]; };

struct PopRow {
	uint8_t maxPeds, maxCars, percDealers, percGang, percCops, percOther;
	uint8_t group[18];
};

struct Zone {
	int16_t x1, y1, x2, y2;
	uint8_t popType, races, dealer, pad;
	uint8_t gang[10], pad2[2];
};

struct PathCell { uint16_t first, count; };
enum PathNodeFlags : uint8_t {
	PATHNODE_DONT_WANDER = 1, PATHNODE_SWITCHED_OFF = 2, PATHNODE_DEAD_END = 4,
	ROAD_SWITCHED_OFF = 1, ROAD_BLOCK = 2, ROAD_WATER = 4
};
struct PathNode {
	int16_t x, y, z;      // 1/8 metre
	uint16_t pad0;
	uint32_t firstLink;
	uint8_t numLinks, width, flags, pad;
};

}
