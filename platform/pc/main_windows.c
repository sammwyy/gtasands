#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>

#include "platform/pc/world_view.h"
#include "platform/pc/input_bridge.h"
#include "platform/pc/assets/anim_source.h"
#include "platform/pc/game_state_bridge.h"
#include "platform/pc/platform/files.h"
#include "engine/input_bits.h"

#include <stdio.h>

static int s_running = 1;

static LRESULT CALLBACK window_proc(HWND window, UINT message, WPARAM wp, LPARAM lp) {
    if (message == WM_CLOSE) { s_running = 0; return 0; }
    if (message == WM_DESTROY) { s_running = 0; return 0; }
    return DefWindowProcA(window, message, wp, lp);
}

static int down(int key) { return (GetAsyncKeyState(key) & 0x8000) != 0; }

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
    HINSTANCE instance = GetModuleHandleA(NULL);
    WNDCLASSA cls = {0};
    cls.style = CS_OWNDC;
    cls.lpfnWndProc = window_proc;
    cls.hInstance = instance;
    cls.lpszClassName = "SARewritePC";
    if (!RegisterClassA(&cls)) { pc_world_close(&view); return 1; }
    HWND window = CreateWindowA(cls.lpszClassName, "SARewrite PC - original world",
        WS_OVERLAPPEDWINDOW | WS_VISIBLE, CW_USEDEFAULT, CW_USEDEFAULT,
        1280, 720, NULL, NULL, instance, NULL);
    HDC dc = window ? GetDC(window) : NULL;
    PIXELFORMATDESCRIPTOR pfd = {0};
    pfd.nSize = sizeof pfd;
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 24;
    pfd.cDepthBits = 24;
    pfd.iLayerType = PFD_MAIN_PLANE;
    int format = dc ? ChoosePixelFormat(dc, &pfd) : 0;
    HGLRC context = format && SetPixelFormat(dc, format, &pfd) ?
                    wglCreateContext(dc) : NULL;
    if (!context || !wglMakeCurrent(dc, context)) {
        fprintf(stderr, "Could not create an OpenGL context.\n");
        if (context) wglDeleteContext(context);
        if (dc) ReleaseDC(window, dc);
        if (window) DestroyWindow(window);
        pc_world_close(&view);
        return 1;
    }
    LARGE_INTEGER frequency, previous, current;
    QueryPerformanceFrequency(&frequency);
    QueryPerformanceCounter(&previous);
    uint32_t previous_buttons = 0;
    while (s_running) {
        MSG message;
        while (PeekMessageA(&message, NULL, 0, 0, PM_REMOVE)) {
            if (message.message == WM_QUIT) s_running = 0;
            TranslateMessage(&message);
            DispatchMessageA(&message);
        }
        if (!s_running || down(VK_ESCAPE)) break;
        QueryPerformanceCounter(&current);
        float dt = (float)(current.QuadPart - previous.QuadPart) /
                   (float)frequency.QuadPart;
        previous = current;
        uint32_t buttons =
            (down('W') ? SA_INPUT_UP : 0) |
            (down('S') ? SA_INPUT_DOWN : 0) |
            (down('A') ? SA_INPUT_LEFT : 0) |
            (down('D') ? SA_INPUT_RIGHT : 0) |
            (down(VK_SHIFT) ? SA_INPUT_SECONDARY : 0) |
            (down(VK_MENU) ? SA_INPUT_WALK : 0) |
            (down(VK_SPACE) ? SA_INPUT_JUMP : 0) |
            (down('E') ? SA_INPUT_INTERACT : 0);
        pc_actions actions;
        pc_actions_update(buttons, buttons & ~previous_buttons, -view.yaw, dt, &actions);
        previous_buttons = buttons;
        float speed = actions.sprint ? 55.0f : actions.walk ? 8.0f : 16.0f;
        pc_world_move(&view, actions.world_x * speed, actions.world_y * speed,
                      (float)(down(VK_RIGHT) - down(VK_LEFT)) * 1.8f,
                      (float)(down(VK_UP) - down(VK_DOWN)) * 1.8f,
                      (float)(down(VK_SPACE) - down(VK_CONTROL)) * speed, dt);
        RECT area;
        GetClientRect(window, &area);
        pc_world_draw(&view, area.right - area.left, area.bottom - area.top);
        SwapBuffers(dc);
        static unsigned frames;
        if (++frames % 60 == 0) {
            char title[160];
            snprintf(title, sizeof title,
                     "SARewrite PC %02u:%02u - %.0f %.0f %.0f | %s",
                     view.clock.hour, view.clock.minute, view.x, view.y, view.z,
                     pc_game_zone(view.x, view.y) ? pc_game_zone(view.x, view.y) : "San Andreas");
            SetWindowTextA(window, title);
        }
    }
    wglMakeCurrent(NULL, NULL);
    wglDeleteContext(context);
    ReleaseDC(window, dc);
    DestroyWindow(window);
    pc_world_close(&view);
    return 0;
}
