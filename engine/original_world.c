#include "engine/original_world.h"
#include "tools/portable/txd.h"
#include "tools/portable/worldplan.h"

#include <ctype.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int append(void **items, size_t *used, size_t unit, const void *src, size_t count) {
    if (count > (SIZE_MAX / unit) - *used) return 0;
    void *next = realloc(*items, (*used + count) * unit);
    if (!next && count) return 0;
    *items = next;
    memcpy((uint8_t *)*items + *used * unit, src, count * unit);
    *used += count;
    return 1;
}

static int load_archive(original_world *world, unsigned pack) {
    uint8_t head[8];
    if (!gamefiles_read_range(&world->files, pack, 0, 0, sizeof head, head)) return 0;
    size_t length;
    if (!img_index_size(head, sizeof head, &length) || length > 16 * 1024 * 1024)
        return 0;
    uint8_t *bytes = malloc(length);
    if (!bytes) return 0;
    int ok = gamefiles_read_range(&world->files, pack, 0, 0, (uint32_t)length, bytes) &&
             img_parse_index(bytes, length, &world->archives[pack],
                             &world->archive_count[pack]);
    free(bytes);
    return ok;
}

static int add_text(original_world *world, const char *path, int ide) {
    uint8_t *bytes;
    size_t length;
    if (!gamefiles_read_file(&world->files, path, &bytes, &length)) return 0;
    int ok;
    if (ide) {
        ide_object *objects = NULL;
        ide_parent *parents = NULL;
        size_t count = 0, parent_count = 0;
        ok = ide_parse((const char *)bytes, length, &objects, &count,
                       &parents, &parent_count);
        if (ok && count) ok = append((void **)&world->models, &world->model_count,
                                     sizeof *objects, objects, count);
        if (ok && parent_count) ok = append((void **)&world->parents, &world->parent_count,
                                            sizeof *parents, parents, parent_count);
        free(objects);
        free(parents);
    } else {
        ipl_instance *instances = NULL;
        size_t count = 0;
        ok = ipl_parse_text((const char *)bytes, length, &instances, &count);
        if (ok && count) ok = append((void **)&world->instances, &world->instance_count,
                                     sizeof *instances, instances, count);
        free(instances);
    }
    free(bytes);
    return ok;
}

static int append_streams(original_world *world) {
    for (unsigned pack = 0; pack < 2; pack++) {
        for (size_t i = 0; i < world->archive_count[pack]; i++) {
            const img_entry *entry = &world->archives[pack][i];
            size_t n = strlen(entry->name);
            if (n < 11 || strcmp(entry->name + n - 4, ".ipl") ||
                !strstr(entry->name, "_stream")) continue;
            uint8_t *bytes = malloc(entry->size);
            if (!bytes) return 0;
            int ok = gamefiles_read_range(&world->files, pack,
                (uint32_t)entry->offset, (uint32_t)(entry->offset >> 32),
                entry->size, bytes);
            ipl_instance *instances = NULL;
            size_t count = 0;
            if (ok) ok = ipl_parse_binary(bytes, entry->size, &instances, &count);
            if (ok && count) ok = append((void **)&world->instances, &world->instance_count,
                                         sizeof *instances, instances, count);
            free(instances);
            free(bytes);
            if (!ok) return 0;
        }
    }
    return 1;
}

static int order_models(const void *first, const void *second) {
    const ide_object *a = first, *b = second;
    if (a->id != b->id) return a->id < b->id ? -1 : 1;
    return strcmp(a->name, b->name);
}

int original_world_open(original_world *world, const char *directory) {
    if (!world) return 0;
    memset(world, 0, sizeof *world);
    if (!gamefiles_init(&world->files, directory) ||
        !gamefiles_init_archives(&world->files) ||
        !load_archive(world, 0) || !load_archive(world, 1)) goto fail;
    uint8_t *data;
    size_t length;
    if (!gamefiles_read_file(&world->files, "data/gta.dat", &data, &length)) goto fail;
    worldplan_file *paths = NULL;
    size_t count = 0;
    int ok = worldplan_parse_dat((const char *)data, length, &paths, &count);
    free(data);
    if (!ok) goto fail;
    size_t loaded = 0;
    for (size_t i = 0; i < count; i++) {
        if (add_text(world, paths[i].path, !paths[i].kind)) loaded++;
        else fprintf(stderr, "Could not read original map file: %s\n", paths[i].path);
    }
    free(paths);
    if (loaded < count / 2 || !append_streams(world) ||
        !world->model_count || !world->instance_count) goto fail;
    qsort(world->models, world->model_count, sizeof *world->models, order_models);
    return 1;
fail:
    original_world_close(world);
    return 0;
}

void original_world_close(original_world *world) {
    if (!world) return;
    free(world->models);
    free(world->parents);
    free(world->instances);
    for (unsigned i = 0; i < 2; i++) img_free(world->archives[i]);
    memset(world, 0, sizeof *world);
}

const ide_object *original_world_model(const original_world *world, int32_t id) {
    size_t lo = 0, hi = world->model_count;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (world->models[mid].id < id) lo = mid + 1;
        else hi = mid;
    }
    return lo < world->model_count && world->models[lo].id == id ?
           &world->models[lo] : NULL;
}

int original_world_load_mesh(const original_world *world, const ide_object *model,
                             dff_model *mesh) {
    char name[128];
    size_t n = strlen(model->name);
    if (n > sizeof name - 5) return 0;
    memcpy(name, model->name, n);
    strcpy(name + n, ".dff");
    for (unsigned pack = 0; pack < 2; pack++)
        for (size_t i = 0; i < world->archive_count[pack]; i++) {
            const img_entry *entry = &world->archives[pack][i];
            if (strcmp(entry->name, name)) continue;
            uint8_t *bytes = malloc(entry->size);
            if (!bytes) return 0;
            int ok = gamefiles_read_range((gamefiles *)&world->files, pack,
                (uint32_t)entry->offset, (uint32_t)(entry->offset >> 32),
                entry->size, bytes) && dff_parse_model(bytes, entry->size, mesh);
            free(bytes);
            return ok;
        }
    return 0;
}

static int equal_name(const char *a, const char *b) {
    while (*a && *b) {
        if (tolower((unsigned char)*a++) != tolower((unsigned char)*b++)) return 0;
    }
    return *a == *b;
}

static int decode_texture(const uint8_t *data, size_t length, const char *name,
                          uint8_t **rgba, uint16_t *width, uint16_t *height) {
    for (size_t n = 0;; n++) {
        txd_texture texture;
        if (!txd_get(data, length, n, &texture)) return 0;
        if (equal_name(texture.name, name))
            return txd_decode(&texture, 0, rgba, width, height);
    }
}

int original_world_load_texture(const original_world *world, const char *txd,
                                const char *name, uint8_t **rgba,
                                uint16_t *width, uint16_t *height) {
    if (!txd || !name || !*txd || !*name || !rgba || !width || !height) return 0;
    for (int parent = 0; parent < 4; parent++) {
        char filename[128];
        if (snprintf(filename, sizeof filename, "%s.txd", txd) >=
            (int)sizeof filename) return 0;
        for (unsigned pack = 0; pack < 2; pack++) {
            for (size_t i = 0; i < world->archive_count[pack]; i++) {
                const img_entry *entry = &world->archives[pack][i];
                if (!equal_name(entry->name, filename)) continue;
                uint8_t *data = malloc(entry->size);
                if (!data) return 0;
                int ok = gamefiles_read_range((gamefiles *)&world->files, pack,
                    (uint32_t)entry->offset, (uint32_t)(entry->offset >> 32),
                    entry->size, data);
                if (ok) ok = decode_texture(data, entry->size, name, rgba, width, height);
                free(data);
                if (ok) return 1;
            }
        }
        char loose[256];
        if (snprintf(loose, sizeof loose, "models/txd/%s", filename) >=
            (int)sizeof loose) return 0;
        uint8_t *data;
        size_t length;
        if (gamefiles_read_file((gamefiles *)&world->files, loose, &data, &length)) {
            int ok = decode_texture(data, length, name, rgba, width, height);
            free(data);
            if (ok) return 1;
        }
        const char *next = NULL;
        for (size_t i = 0; i < world->parent_count; i++)
            if (equal_name(world->parents[i].name, txd)) {
                next = world->parents[i].parent;
                break;
            }
        if (!next) break;
        txd = next;
    }
    return 0;
}
