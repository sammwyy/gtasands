#include "platform/uptime.h"

#include "platform/timing.h"

namespace uptime {

uint32_t milliseconds() { return timing::vblanks() * 50 / 3; }

}
