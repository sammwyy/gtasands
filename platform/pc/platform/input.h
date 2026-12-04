#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// The native window loop supplies logical buttons once per frame.
void pc_input_submit(uint32_t held, uint32_t pressed);

#ifdef __cplusplus
}
#endif
