#ifndef SAREWRITE_PC_INPUT_BRIDGE_H
#define SAREWRITE_PC_INPUT_BRIDGE_H

#include <stdint.h>

typedef struct {
	float world_x, world_y;
	int walk, sprint, jump, attack, aim, interact;
} pc_actions;

#ifdef __cplusplus
extern "C" {
#endif
void pc_actions_update(uint32_t held, uint32_t pressed, float camera_yaw,
                       float dt, pc_actions *actions);
#ifdef __cplusplus
}
#endif

#endif
