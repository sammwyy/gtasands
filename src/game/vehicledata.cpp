#include "game/vehicledata.h"

namespace vehdata {

int findModel(int id) {
	for (int i = 0; i < count(); i++)
		if (modelId(i) == id) return i;
	return -1;
}

bool spawnable(int i) { return type(i) != VEH_UNKNOWN; }

bool enterable(int i) {
	const uint8_t t = type(i);
	return t != VEH_TRAILER && t != VEH_FHELI && t != VEH_FPLANE && t != VEH_UNKNOWN;
}

}
