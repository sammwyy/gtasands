#pragma once

#include "platform/timing.h"

namespace perf {

using Tick = u32;
inline Tick ticks() { return timing::ticks(); }
inline u32 usSince(Tick start) { return timing::usSince(start); }

}
