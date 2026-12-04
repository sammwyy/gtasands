#include "platform/collision_source.h"

#include <stddef.h>

#include "assets/ds_formats.h"
#include "game/collision_types.h"
#include "game/world.h"
#include "platform/nds/game/world_file.h"

namespace collision_source {

static_assert(sizeof(col::ModelIndex) == sizeof(ds::WorldColIndex) &&
              sizeof(col::Model) == sizeof(ds::WorldCol) &&
              sizeof(col::Sphere) == sizeof(ds::WorldColSphere) &&
              sizeof(col::Box) == sizeof(ds::WorldColBox) &&
              sizeof(col::Node) == sizeof(ds::WorldColNode) &&
              sizeof(col::Face) == sizeof(ds::WorldColFace));
static_assert(offsetof(col::Model, numSpheres) == offsetof(ds::WorldCol, numSpheres) &&
              offsetof(col::Face, n) == offsetof(ds::WorldColFace, n));

bool available() { return world::colOffset() != 0; }
bool index(col::ModelIndex* out, int count) {
	return out && world::readAt(world::colOffset(), out,
	                            (uint32_t)count * sizeof(ds::WorldColIndex));
}
bool model(const col::ModelIndex& info, col::Model* out) {
	return out && world::readAt(info.offset, out, info.size);
}

}
