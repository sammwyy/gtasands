#include "platform/pc/world_view.h"

#ifdef _WIN32
#include <windows.h>
#endif
#include <GL/gl.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define PC_PI 3.14159265358979323846f

int pc_world_open(pc_world_view *view, const char *source) {
    memset(view, 0, sizeof *view);
    if (!original_world_open(&view->world, source)) return 0;
    view->x = 2495.0f;
    view->y = -1664.0f;
    view->z = 15.2f;
    view->yaw = -0.35f;
    view->clock = (sa_clock){12, 0, 1, 1, 4, 0};
    fprintf(stderr, "Original game: %zu models, %zu map placements\n",
            view->world.model_count, view->world.instance_count);
    return 1;
}

void pc_world_close(pc_world_view *view) {
    for (unsigned i = 0; i < PC_MODEL_CACHE; i++)
        if (view->cache[i].loaded > 0) dff_free_model(&view->cache[i].mesh);
    for (unsigned i = 0; i < PC_TEXTURE_CACHE; i++)
        if (view->textures[i].loaded > 0) glDeleteTextures(1, &view->textures[i].id);
    original_world_close(&view->world);
}

void pc_world_move(pc_world_view *view, float world_x, float world_y, float turn,
                   float look, float vertical, float dt) {
    if (dt > 0.1f) dt = 0.1f;
    view->yaw += turn * dt;
    view->pitch += look * dt;
    if (view->pitch > 1.45f) view->pitch = 1.45f;
    if (view->pitch < -1.45f) view->pitch = -1.45f;
    view->x += world_x * dt;
    view->y += world_y * dt;
    view->z += vertical * dt;
    if (view->z < 1.0f) view->z = 1.0f;
    view->clock_fraction += dt;
    while (view->clock_fraction >= 1.0f) {
        view->clock_fraction -= 1.0f;
        sa_clock_next_minute(&view->clock);
    }
}

static pc_model_slot *mesh_for(pc_world_view *view, const ide_object *object) {
    pc_model_slot *oldest = &view->cache[0];
    for (unsigned i = 0; i < PC_MODEL_CACHE; i++) {
        pc_model_slot *slot = &view->cache[i];
        if (slot->loaded && slot->id == object->id) {
            slot->last_used = view->frame;
            return slot->loaded > 0 ? slot : NULL;
        }
        if (!slot->loaded || slot->last_used < oldest->last_used) oldest = slot;
    }
    if (oldest->loaded && oldest->last_used == view->frame) return NULL;
    if (oldest->loaded > 0) dff_free_model(&oldest->mesh);
    oldest->mesh = (dff_model){0};
    oldest->id = object->id;
    oldest->last_used = view->frame;
    oldest->loaded = original_world_load_mesh(&view->world, object, &oldest->mesh) ?
                     1 : -1;
    return oldest->loaded > 0 ? oldest : NULL;
}

static unsigned texture_for(pc_world_view *view, const char *txd, const char *name) {
    pc_texture_slot *oldest = &view->textures[0];
    for (unsigned i = 0; i < PC_TEXTURE_CACHE; i++) {
        pc_texture_slot *slot = &view->textures[i];
        if (slot->loaded && !strcmp(slot->txd, txd) && !strcmp(slot->name, name)) {
            slot->last_used = view->frame;
            return slot->loaded > 0 ? slot->id : 0;
        }
        if (!slot->loaded || slot->last_used < oldest->last_used) oldest = slot;
    }
    if (oldest->loaded && oldest->last_used == view->frame) return 0;
    if (oldest->loaded > 0) glDeleteTextures(1, &oldest->id);
    uint8_t *rgba = NULL;
    uint16_t width = 0, height = 0;
    int loaded = original_world_load_texture(&view->world, txd, name,
                                              &rgba, &width, &height);
    oldest->loaded = loaded ? 1 : -1;
    oldest->id = 0;
    if (loaded) {
        glGenTextures(1, &oldest->id);
        glBindTexture(GL_TEXTURE_2D, oldest->id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, rgba);
        free(rgba);
    }
    snprintf(oldest->txd, sizeof oldest->txd, "%s", txd);
    snprintf(oldest->name, sizeof oldest->name, "%s", name);
    oldest->last_used = view->frame;
    return oldest->id;
}

static void instance_matrix(const ipl_instance *instance, GLfloat m[16]) {
    double r[9];
    ipl_rotation(instance->transform[3], instance->transform[4],
                 instance->transform[5], instance->transform[6], r);
    const GLfloat matrix[16] = {
        (GLfloat)r[0], (GLfloat)r[2], (GLfloat)-r[1], 0,
        (GLfloat)r[6], (GLfloat)r[8], (GLfloat)-r[7], 0,
        (GLfloat)-r[3], (GLfloat)-r[5], (GLfloat)r[4], 0,
        0, 0, 0, 1
    };
    memcpy(m, matrix, sizeof matrix);
}

static void draw_model(pc_world_view *view, const dff_model *model,
                       const ide_object *object) {
    for (uint32_t g = 0; g < model->geometry_count; g++) {
        const dff_geometry *geometry = &model->geometries[g];
        if (!geometry->vertices || !geometry->triangles) continue;
        uint32_t groups = geometry->material_count ? geometry->material_count : 1;
        for (uint32_t m = 0; m < groups; m++) {
            unsigned texture = 0;
            if (m < geometry->material_count) {
                const dff_material *material = &geometry->materials[m];
                if (*material->texture && geometry->uvs)
                    texture = texture_for(view, object->txd, material->texture);
                glColor3ub(material->rgba[0], material->rgba[1], material->rgba[2]);
            } else {
                unsigned tint = (unsigned)object->id * 2654435761u;
                glColor3ub((GLubyte)(130 + (tint & 31)),
                           (GLubyte)(135 + ((tint >> 8) & 31)), 145);
            }
            if (texture) {
                glEnable(GL_TEXTURE_2D);
                glBindTexture(GL_TEXTURE_2D, texture);
            } else glDisable(GL_TEXTURE_2D);
            glBegin(GL_TRIANGLES);
            for (uint32_t t = 0; t < geometry->triangle_count; t++) {
                const uint16_t *triangle = geometry->triangles + t * 4;
                if (triangle[3] != m ||
                    triangle[0] >= geometry->vertex_count ||
                    triangle[1] >= geometry->vertex_count ||
                    triangle[2] >= geometry->vertex_count) continue;
                for (unsigned v = 0; v < 3; v++) {
                    uint16_t index = triangle[v];
                    const double *pos = geometry->vertices + (size_t)index * 3;
                    if (texture) {
                        const double *uv = geometry->uvs + (size_t)index * 2;
                        glTexCoord2d(uv[0], 1.0 - uv[1]);
                    }
                    glVertex3d(pos[0], pos[2], -pos[1]);
                }
            }
            glEnd();
        }
    }
}

void pc_world_draw(pc_world_view *view, int width, int height) {
    if (width < 1 || height < 1) return;
    glViewport(0, 0, width, height);
    glClearColor(0.27f, 0.48f, 0.67f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    glEnable(GL_DEPTH_TEST);
    glEnable(GL_FOG);
    glFogi(GL_FOG_MODE, GL_LINEAR);
    glFogf(GL_FOG_START, 90.0f);
    glFogf(GL_FOG_END, 230.0f);
    const GLfloat fog[4] = {0.27f, 0.48f, 0.67f, 1.0f};
    glFogfv(GL_FOG_COLOR, fog);
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    const double aspect = (double)width / height;
    glFrustum(-0.07 * aspect, 0.07 * aspect, -0.07, 0.07, 0.1, 240.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glRotatef(view->pitch * (180.0f / PC_PI), 1, 0, 0);
    glRotatef(view->yaw * (180.0f / PC_PI), 0, 1, 0);
    glTranslatef(-view->x, -view->z, view->y);
    view->frame++;
    for (size_t i = 0; i < view->world.instance_count; i++) {
        const ipl_instance *instance = &view->world.instances[i];
        if (instance->area != 0) continue;
        float dx = (float)instance->transform[0] - view->x;
        float dy = (float)instance->transform[1] - view->y;
        if (dx * dx + dy * dy > 200.0f * 200.0f) continue;
        const ide_object *object = original_world_model(&view->world, instance->model);
        if (!object) continue;
        pc_model_slot *slot = mesh_for(view, object);
        if (!slot) continue;
        GLfloat m[16];
        instance_matrix(instance, m);
        glPushMatrix();
        glTranslatef((GLfloat)instance->transform[0],
                     (GLfloat)instance->transform[2],
                     (GLfloat)-instance->transform[1]);
        glMultMatrixf(m);
        draw_model(view, &slot->mesh, object);
        glPopMatrix();
    }
    glDisable(GL_FOG);
    glDisable(GL_DEPTH_TEST);
}
