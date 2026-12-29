#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <math.h>
#include "pvr_engine.h"
#include "demo_vf.h"

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR cmd, int show) {
    WNDCLASSA wc = {0};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.lpszClassName = "PVR_MINI_ENGINE";
    RegisterClassA(&wc);

    RECT r = {0, 0, PVR_WIDTH, PVR_HEIGHT};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowA("PVR_MINI_ENGINE", "Mini 3D Engine + Mannequin Hit Detection [J=Jab K=Kick L=Block]",
                              WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                              CW_USEDEFAULT, CW_USEDEFAULT,
                              r.right - r.left, r.bottom - r.top,
                              NULL, NULL, hInst, NULL);

    HDC hdc = GetDC(hwnd);
    BITMAPINFO bmi = {0};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = PVR_WIDTH;
    bmi.bmiHeader.biHeight = -PVR_HEIGHT;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    LARGE_INTEGER freq, prev_time, t0, t1, t2;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&prev_time);

    PvrCamera cam = { 0.0f, 2.2f, -5.2f, 0.0f, -0.18f };
    pvr_set_sun((Vec3){ 0.48f, 0.80f, -0.36f }, 0.32f);
    pvr_set_clear_color(0x00141A26);
    pvr_set_shadow_plane(1, 0.0f, 0x001B2330);

    VfFighter p1, p2;
    vf_fighter_create(&p1, (Vec3){-0.78f, 0.0f, 0.0f},  1.5708f, 0x00F0F4FF, 0x00D83030, 0x00F2B888);
    vf_fighter_create(&p2, (Vec3){ 0.78f, 0.0f, 0.0f}, -1.5708f, 0x002B58DE, 0x00F2C14E, 0x00E8A878);

    MSG msg;
    float ai_timer = 0.0f;
    int   ai_step  = 0;
    int   frame    = 0;

    while (1) {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) return 0;
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }

        QueryPerformanceCounter(&t0);
        float dt = (float)(t0.QuadPart - prev_time.QuadPart) / (float)freq.QuadPart;
        prev_time = t0;
        if (dt > 0.05f) dt = 0.05f;

        /* Fly Camera */
        float spd = 5.5f * dt, rot = 1.8f * dt;
        float sy = (float)sin(cam.yaw), cy = (float)cos(cam.yaw);
        if (GetAsyncKeyState(VK_LEFT)  & 0x8000) cam.yaw   -= rot;
        if (GetAsyncKeyState(VK_RIGHT) & 0x8000) cam.yaw   += rot;
        if (GetAsyncKeyState(VK_UP)    & 0x8000) cam.pitch += rot;
        if (GetAsyncKeyState(VK_DOWN)  & 0x8000) cam.pitch -= rot;
        if (GetAsyncKeyState('W') & 0x8000) { cam.x += sy * spd; cam.z += cy * spd; }
        if (GetAsyncKeyState('S') & 0x8000) { cam.x -= sy * spd; cam.z -= cy * spd; }
        if (GetAsyncKeyState('A') & 0x8000) { cam.x -= cy * spd; cam.z += sy * spd; }
        if (GetAsyncKeyState('D') & 0x8000) { cam.x += cy * spd; cam.z -= sy * spd; }
        if (GetAsyncKeyState('E') & 0x8000) cam.y += spd;
        if (GetAsyncKeyState('Q') & 0x8000) cam.y -= spd;

        /* Player 1 Controls */
        if (GetAsyncKeyState('J') & 0x8000)      vf_fighter_trigger(&p1, VF_MOVE_JAB);
        else if (GetAsyncKeyState('K') & 0x8000) vf_fighter_trigger(&p1, VF_MOVE_KICK);
        else if (GetAsyncKeyState('L') & 0x8000) vf_fighter_trigger(&p1, VF_MOVE_BLOCK);
        else if (p1.cur_move == VF_MOVE_BLOCK)   vf_fighter_trigger(&p1, VF_MOVE_IDLE);

        /* Player 2 AI Sparring */
        ai_timer += dt;
        if (ai_timer >= 0.90f) {
            ai_timer = 0.0f;
            int pattern[4] = { VF_MOVE_JAB, VF_MOVE_BLOCK, VF_MOVE_KICK, VF_MOVE_IDLE };
            vf_fighter_trigger(&p2, pattern[ai_step & 3]);
            ai_step++;
        }

        vf_fighter_update(&p1, dt);
        vf_fighter_update(&p2, dt);
        vf_resolve_combat(&p1, &p2);

        pvr_set_camera(&cam);
        pvr_begin_frame();

        mannequin_draw(&p1.body);
        mannequin_draw(&p2.body);
        vf_draw_arena();

        pvr_render_frame();

        QueryPerformanceCounter(&t1);

        StretchDIBits(hdc, 0, 0, PVR_WIDTH, PVR_HEIGHT, 0, 0, PVR_WIDTH, PVR_HEIGHT,
                      pvr_get_framebuffer(), &bmi, DIB_RGB_COLORS, SRCCOPY);

        QueryPerformanceCounter(&t2);

        if ((++frame & 15) == 0) {
            double render_ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
            double blit_ms   = (double)(t2.QuadPart - t1.QuadPart) * 1000.0 / (double)freq.QuadPart;
            char title[192];
            sprintf(title, "P1 HP:%d vs P2 HP:%d | %d Tris | Render: %.2f ms | Blit: %.2f ms | %.0f FPS",
                    p1.hp, p2.hp, pvr_get_tri_count(), render_ms, blit_ms, 1000.0 / (render_ms + blit_ms));
            SetWindowTextA(hwnd, title);
        }
    }
}
