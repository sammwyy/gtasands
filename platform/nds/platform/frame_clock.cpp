#include "platform/frame_clock.h"

#include "platform/timing.h"

namespace frame_clock {

uint32_t vblanks() { return timing::vblanks(); }

}
