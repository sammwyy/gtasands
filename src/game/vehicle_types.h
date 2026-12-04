#pragma once

#include <stdint.h>

namespace vehdata {

enum Type : uint8_t {
	VEH_CAR, VEH_MTRUCK, VEH_QUAD, VEH_HELI, VEH_PLANE, VEH_BOAT, VEH_TRAIN,
	VEH_FHELI, VEH_FPLANE, VEH_BIKE, VEH_BMX, VEH_TRAILER, VEH_UNKNOWN = 0xFF
};
enum Extension : uint8_t { EXT_NONE, EXT_BIKE, EXT_BOAT };

// Logical vehicle and handling data (original IDE/handling on PC, DVEH on DS).
// Accelerated physics converts this record into fixed point once per vehicle.
struct Info {
	char model[24], txd[24], gxt[8], anims[16];
	uint16_t modelId;
	uint8_t type, numColours;
	uint32_t ideFlags;
	uint8_t colours[8][2];
	float wheelScaleF, wheelScaleR;
	float mass, turnMass, dragMult, com[3];
	float tractionMult, tractionLoss, tractionBias;
	float maxVelocity, maxFlatVelocity, maxReverseVelocity, engineAccel, engineInertia;
	uint8_t numGears, driveType, engineType, abs;
	float brakeDecel, brakeBias, steeringLock;
	float suspForce, suspDamping, suspHighSpdDamp, suspUpper, suspLower, suspBias, suspAntiDive;
	float seatOffset, collisionDamageMult;
	uint32_t modelFlags, handlingFlags, value;
	uint8_t frontLights, rearLights, animGroup, percentSubmerged;
	uint8_t extKind, hasFlying, pad[2];
	float bikeSteerAngle;
	float ext[15], fly[21];
};

struct WaterPolygon {
	int16_t x[4], y[4], z[4];   // x/y metres, z centimetres
	uint8_t numVerts, flags;
	uint16_t pad;
};
struct TrackInfo { uint16_t first, count; float length; };
struct TrackNode { int16_t x, y, z; uint16_t dist; };

}

namespace vehmdl {

enum Wheel : uint8_t { WHEEL_FL, WHEEL_RL, WHEEL_FR, WHEEL_RR, NUM_WHEELS };

enum Comp : uint8_t {
	COMP_NONE, COMP_CHASSIS, COMP_WHEEL,
	COMP_DOOR_LF, COMP_DOOR_RF, COMP_DOOR_LR, COMP_DOOR_RR,
	COMP_BONNET, COMP_BOOT, COMP_BUMP_FRONT, COMP_BUMP_REAR, COMP_WINDSCREEN,
	COMP_WING_LF, COMP_WING_RF, COMP_WING_LR, COMP_WING_RR,
	COMP_COUNT
};

}
