#pragma once

namespace col { struct Model; struct ModelIndex; }

namespace collision_source {

bool available();
bool index(col::ModelIndex* out, int count);
bool model(const col::ModelIndex& info, col::Model* out);

}
