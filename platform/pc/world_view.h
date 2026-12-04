#ifndef SAREWRITE_PC_WORLD_VIEW_H
#define SAREWRITE_PC_WORLD_VIEW_H

#include "engine/original_world.h"
#include "engine/clock.h"

#define PC_MODEL_CACHE 48
#define PC_TEXTURE_CACHE 128

typedef struct {
    int32_t id;
    dff_model mesh;
    unsigned last_used;
    int loaded;
} pc_model_slot;

typedef struct {
    char txd[128], name[128];
    unsigned id, last_used;
    int loaded;
} pc_texture_slot;

typedef struct {
    original_world world;
    pc_model_slot cache[PC_MODEL_CACHE];
    pc_texture_slot textures[PC_TEXTURE_CACHE];
    unsigned frame;
    sa_clock clock;
    float clock_fraction;
    float x, y, z;
    float yaw, pitch;
} pc_world_view;

int pc_world_open(pc_world_view *view, const char *source);
void pc_world_close(pc_world_view *view);
void pc_world_move(pc_world_view *view, float world_x, float world_y, float turn,
                   float look, float vertical, float dt);
void pc_world_draw(pc_world_view *view, int width, int height);

#endif
