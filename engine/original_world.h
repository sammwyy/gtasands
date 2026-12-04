#ifndef SAREWRITE_ORIGINAL_WORLD_H
#define SAREWRITE_ORIGINAL_WORLD_H

#include "tools/portable/dff_mesh.h"
#include "tools/portable/gamefiles.h"
#include "tools/portable/ide.h"
#include "tools/portable/img.h"
#include "tools/portable/ipl.h"

#include <stddef.h>
#include <stdint.h>

typedef struct {
    gamefiles files;
    ide_object *models;
    size_t model_count;
    ide_parent *parents;
    size_t parent_count;
    ipl_instance *instances;
    size_t instance_count;
    img_entry *archives[2];
    size_t archive_count[2];
} original_world;

int original_world_open(original_world *world, const char *directory);
void original_world_close(original_world *world);
const ide_object *original_world_model(const original_world *world, int32_t id);
int original_world_load_mesh(const original_world *world, const ide_object *model,
                             dff_model *mesh);
int original_world_load_texture(const original_world *world, const char *txd,
                                const char *name, uint8_t **rgba,
                                uint16_t *width, uint16_t *height);

#endif
