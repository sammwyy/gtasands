#include "platform/pc/world_view.h"
#include "platform/pc/input_bridge.h"
#include "platform/pc/assets/anim_source.h"
#include "platform/pc/game_state_bridge.h"
#include "platform/pc/platform/files.h"
#include "engine/input_bits.h"

#include <SDL2/SDL.h>
#include <stdio.h>

int main(int argc, char **argv) {
    const char *source = argc > 1 ? argv[1] : "game";
    pc_world_view view;
    if (!pc_world_open(&view, source)) {
        fprintf(stderr, "Could not load original game data from %s\n", source);
        return 1;
    }
    pc_anim_set_root(source);
    pc_files_set_root(source);
    pc_game_load_text();
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER)) {
        fprintf(stderr, "SDL: %s\n", SDL_GetError());
        pc_world_close(&view);
        return 1;
    }
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 2);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24);
    SDL_Window *window = SDL_CreateWindow("SARewrite PC - original world",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, 1280, 720,
        SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE);
    SDL_GLContext context = window ? SDL_GL_CreateContext(window) : NULL;
    if (!context) {
        fprintf(stderr, "OpenGL: %s\n", SDL_GetError());
        if (window) SDL_DestroyWindow(window);
        SDL_Quit();
        pc_world_close(&view);
        return 1;
    }
    SDL_GL_SetSwapInterval(1);
    uint64_t previous = SDL_GetPerformanceCounter();
    int running = 1, mouse = 0;
    uint32_t previous_buttons = 0;
    while (running) {
        int mx = 0, my = 0;
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            if (event.type == SDL_QUIT) running = 0;
            if (event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_ESCAPE)
                running = 0;
            if (event.type == SDL_MOUSEBUTTONDOWN && event.button.button == SDL_BUTTON_RIGHT) {
                mouse = 1;
                SDL_SetRelativeMouseMode(SDL_TRUE);
            }
            if (event.type == SDL_MOUSEBUTTONUP && event.button.button == SDL_BUTTON_RIGHT) {
                mouse = 0;
                SDL_SetRelativeMouseMode(SDL_FALSE);
            }
            if (event.type == SDL_MOUSEMOTION && mouse) {
                mx += event.motion.xrel;
                my += event.motion.yrel;
            }
        }
        uint64_t now = SDL_GetPerformanceCounter();
        float dt = (float)(now - previous) / (float)SDL_GetPerformanceFrequency();
        previous = now;
        const uint8_t *keys = SDL_GetKeyboardState(NULL);
        uint32_t buttons =
            (keys[SDL_SCANCODE_W] ? SA_INPUT_UP : 0) |
            (keys[SDL_SCANCODE_S] ? SA_INPUT_DOWN : 0) |
            (keys[SDL_SCANCODE_A] ? SA_INPUT_LEFT : 0) |
            (keys[SDL_SCANCODE_D] ? SA_INPUT_RIGHT : 0) |
            (keys[SDL_SCANCODE_LSHIFT] ? SA_INPUT_SECONDARY : 0) |
            (keys[SDL_SCANCODE_LALT] ? SA_INPUT_WALK : 0) |
            (keys[SDL_SCANCODE_SPACE] ? SA_INPUT_JUMP : 0) |
            (keys[SDL_SCANCODE_E] ? SA_INPUT_INTERACT : 0) |
            (mouse ? SA_INPUT_AIM : 0);
        pc_actions actions;
        pc_actions_update(buttons, buttons & ~previous_buttons, -view.yaw, dt, &actions);
        previous_buttons = buttons;
        float speed = actions.sprint ? 55.0f : actions.walk ? 8.0f : 16.0f;
        float turn = (float)(keys[SDL_SCANCODE_RIGHT] - keys[SDL_SCANCODE_LEFT]) * 1.8f +
                     (float)mx * 0.003f / (dt > 0.001f ? dt : 0.001f);
        float look = (float)(keys[SDL_SCANCODE_UP] - keys[SDL_SCANCODE_DOWN]) * 1.8f -
                     (float)my * 0.003f / (dt > 0.001f ? dt : 0.001f);
        float vertical = (float)(keys[SDL_SCANCODE_SPACE] -
                                 keys[SDL_SCANCODE_LCTRL]) * speed;
        pc_world_move(&view, actions.world_x * speed, actions.world_y * speed,
                      turn, look, vertical, dt);
        int width, height;
        SDL_GL_GetDrawableSize(window, &width, &height);
        pc_world_draw(&view, width, height);
        SDL_GL_SwapWindow(window);
        static unsigned frames;
        if (++frames % 60 == 0) {
            char title[160];
            snprintf(title, sizeof title,
                     "SARewrite PC %02u:%02u - %.0f %.0f %.0f | %s",
                     view.clock.hour, view.clock.minute, view.x, view.y, view.z,
                     pc_game_zone(view.x, view.y) ? pc_game_zone(view.x, view.y) : "San Andreas");
            SDL_SetWindowTitle(window, title);
        }
    }
    SDL_GL_DeleteContext(context);
    SDL_DestroyWindow(window);
    SDL_Quit();
    pc_world_close(&view);
    return 0;
}
