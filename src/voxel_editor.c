#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "pvr_engine.h"
#include "mannequin.h"
#include "humanoid_data.h"
#include "asset_io.h"
#include "voxel_world.h"

static const char *MAT_NAMES[VX_PALETTE_COUNT] = {
    "Air", "Cobblestone", "Terracotta Brick", "Moss Grass",
    "Timber Wood", "Temple Gold", "Slate Roof", "Sandstone", "Crystal Water"
};

static void build_preset_dungeon(VoxelWorld *vw) {
    voxel_world_init(vw, 1.0f);
    /* 12x12 Stone Courtyard Floor */
    for (int z = 10; z < 22; z++) {
        for (int x = 10; x < 22; x++) {
            uint8_t mat = ((x + z) & 1) ? 1 : 6;
            if (x == 10 || x == 21 || z == 10 || z == 21) mat = 5; /* Gold trim edge */
            voxel_set(vw, x, 0, z, mat);
        }
    }
    /* Back Fortress Wall with Archway Door (3 blocks high so 2m character fits cleanly) */
    for (int y = 1; y <= 4; y++) {
        for (int x = 11; x <= 20; x++) {
            if (x >= 15 && x <= 16 && y <= 3) continue; /* 2x3 Doorway opening */
            voxel_set(vw, x, y, 20, (y == 4) ? 6 : 2);
        }
    }
    /* Corner Pillars & Stepped Ledge */
    for (int y = 1; y <= 3; y++) {
        voxel_set(vw, 11, y, 11, 7);
        voxel_set(vw, 20, y, 11, 7);
    }
    voxel_set(vw, 12, 1, 16, 4);
    voxel_set(vw, 13, 1, 16, 4);
    voxel_set(vw, 13, 2, 16, 4);
}

static void build_preset_city(VoxelWorld *vw) {
    voxel_world_init(vw, 1.0f);
    /* Street & Sidewalks */
    for (int z = 8; z < 24; z++) {
        for (int x = 8; x < 24; x++) {
            uint8_t mat = (x >= 14 && x <= 17) ? 6 : 1; /* Asphalt road down center */
            voxel_set(vw, x, 0, z, mat);
        }
    }
    /* Left Brick Building with Door & Windows */
    for (int y = 1; y <= 5; y++) {
        for (int z = 11; z <= 18; z++) {
            for (int x = 9; x <= 12; x++) {
                if (x > 9 && x < 12 && z > 11 && z < 18 && y < 5) continue; /* Hollow interior */
                if (x == 12 && z == 14 && y <= 2) continue; /* Front door */
                if (x == 12 && (z == 12 || z == 16) && y == 3) { voxel_set(vw, x, y, z, 8); continue; } /* Glass window */
                voxel_set(vw, x, y, z, (y == 5) ? 6 : 2);
            }
        }
    }
    /* Right Sandstone Tower */
    for (int y = 1; y <= 7; y++) {
        for (int z = 12; z <= 17; z++) {
            for (int x = 19; x <= 22; x++) {
                if (x > 19 && x < 22 && z > 12 && z < 17 && y < 7) continue;
                voxel_set(vw, x, y, z, (y == 7) ? 5 : 7);
            }
        }
    }
}

static void draw_cursor_box(const VoxelWorld *vw, int gx, int gy, int gz, uint32_t col) {
    float s = vw->block_size;
    Vec3 b = voxel_grid_to_world(vw, gx, gy, gz);
    float pad = 0.025f;
    float x0 = b.x - pad, y0 = b.y - pad, z0 = b.z - pad;
    float x1 = b.x + s + pad, y1 = b.y + s + pad, z1 = b.z + s + pad;

    /* Draw full 3D preview cube at cursor position so placement is always clear */
    voxel_emit_quad((Vec3){x0,y1,z1}, (Vec3){x1,y1,z1}, (Vec3){x1,y1,z0}, (Vec3){x0,y1,z0}, col, 0);
    voxel_emit_quad((Vec3){x0,y0,z0}, (Vec3){x1,y0,z0}, (Vec3){x1,y0,z1}, (Vec3){x0,y0,z1}, col, 0);
    voxel_emit_quad((Vec3){x1,y0,z1}, (Vec3){x1,y0,z0}, (Vec3){x1,y1,z0}, (Vec3){x1,y1,z1}, col, 0);
    voxel_emit_quad((Vec3){x0,y0,z0}, (Vec3){x0,y0,z1}, (Vec3){x0,y1,z1}, (Vec3){x0,y1,z0}, col, 0);
    voxel_emit_quad((Vec3){x0,y0,z1}, (Vec3){x1,y0,z1}, (Vec3){x1,y1,z1}, (Vec3){x0,y1,z1}, col, 0);
    voxel_emit_quad((Vec3){x1,y0,z0}, (Vec3){x0,y0,z0}, (Vec3){x0,y1,z0}, (Vec3){x1,y1,z0}, col, 0);
}


static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR cmd, int show) {
    WNDCLASSA wc = {0};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor       = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = "PVR_VOXEL_ED";
    RegisterClassA(&wc);

    RECT r = {0, 0, PVR_WIDTH, PVR_HEIGHT};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowA("PVR_VOXEL_ED", "pyreVR 3D Voxel Block Builder (level.world)",
                              WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                              CW_USEDEFAULT, CW_USEDEFAULT,
                              r.right - r.left, r.bottom - r.top,
                              NULL, NULL, hInst, NULL);

    HDC hdc = GetDC(hwnd);
    HDC mem_dc = CreateCompatibleDC(hdc);
    BITMAPINFO bmi = {0};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = PVR_WIDTH;
    bmi.bmiHeader.biHeight = -PVR_HEIGHT;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void *dib_bits = NULL;
    HBITMAP mem_bmp = CreateDIBSection(mem_dc, &bmi, DIB_RGB_COLORS, &dib_bits, NULL, 0);
    SelectObject(mem_dc, mem_bmp);

    LARGE_INTEGER freq, prev_time, t0, t1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&prev_time);

    pvr_set_sun((Vec3){ 0.48f, 0.80f, -0.36f }, 0.34f);
    pvr_set_clear_color(0x00151C28);
    pvr_set_shadow_plane(1, 0.0f, 0x001B2330);

    VoxelWorld world;
    build_preset_dungeon(&world);

    /* Load scale dummy so you can judge doorway & jump heights (~2 blocks tall) */
    char char_path[PYRE_PATH_MAX], level_path[PYRE_PATH_MAX];
    char path_msg[PYRE_PATH_MAX + 64], seed[PYRE_PATH_MAX];
    snprintf(char_path,  sizeof char_path,  "%s", asset_path(NULL, "character.char", seed, sizeof seed));
    snprintf(level_path, sizeof level_path, "%s", asset_path(NULL, "level.world",    seed, sizeof seed));

    Mannequin dummy;
    if (!load_character_txt(char_path, &dummy, (Vec3){0,0,0}, 0.0f)) {
        HumanoidConfig cfg = { .color_idx = {7,2,2,7,3,1,5,0}, .scale = {1,1,1,1,1,1,1,1} };
        humanoid_build_skinned(&dummy, (Vec3){0,0,0}, 0.0f, &cfg);
    }
    mannequin_apply_pose(&dummy, &POSE_IDLE);

    int cx = 15, cy = 1, cz = 15;
    uint8_t cur_mat = 2;
    int show_dummy = 1;
    int mark_set = 0, mark_x = 15, mark_y = 1, mark_z = 15;
    float cam_yaw = 0.65f, cam_dist = 13.5f, cam_height = 8.5f;
    int banner_timer = 0;
    const char *banner_msg = "";

    int prev_w=0, prev_s=0, prev_a=0, prev_d=0, prev_q=0, prev_e=0;
    int prev_sp=0, prev_del=0, prev_c=0, prev_v=0, prev_o=0, prev_1=0, prev_2=0, prev_3=0;
    int prev_g=0, prev_f=0, prev_h=0;
    int frame = 0;
    const double TARGET_FRAME_SEC = PVR_FRAME_SEC;
    MSG msg;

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

        int shift = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;

        /* Camera Orbit & Zoom */
        if (GetAsyncKeyState(VK_LEFT)  & 0x8000) cam_yaw -= 1.8f * dt;
        if (GetAsyncKeyState(VK_RIGHT) & 0x8000) cam_yaw += 1.8f * dt;
        if (GetAsyncKeyState(VK_UP)    & 0x8000) cam_height += 6.0f * dt;
        if (GetAsyncKeyState(VK_DOWN)  & 0x8000) cam_height -= 6.0f * dt;
        if (GetAsyncKeyState(VK_PRIOR) & 0x8000) cam_dist -= 8.0f * dt; /* PageUp Zoom In */
        if (GetAsyncKeyState(VK_NEXT)  & 0x8000) cam_dist += 8.0f * dt; /* PageDown Zoom Out */
        if (cam_dist < 5.0f) cam_dist = 5.0f;
        if (cam_height < 2.0f) cam_height = 2.0f;

        /* Step 3D Cursor Grid Coordinates */
        int cur_w   = (GetAsyncKeyState('W')        & 0x8000) != 0;
        int cur_s   = (GetAsyncKeyState('S')        & 0x8000) != 0;
        int cur_a   = (GetAsyncKeyState('A')        & 0x8000) != 0;
        int cur_d   = (GetAsyncKeyState('D')        & 0x8000) != 0;
        int cur_q   = (GetAsyncKeyState('Q')        & 0x8000) != 0;
        int cur_e   = (GetAsyncKeyState('E')        & 0x8000) != 0;
        int cur_sp  = (GetAsyncKeyState(VK_SPACE)   & 0x8000) != 0;
        int cur_del = (GetAsyncKeyState(VK_BACK)    & 0x8000) != 0 || (GetAsyncKeyState('X') & 0x8000) != 0;
        int cur_c   = (GetAsyncKeyState('C')        & 0x8000) != 0;
        int cur_v   = (GetAsyncKeyState('V')        & 0x8000) != 0;
        int cur_o   = (GetAsyncKeyState('O')        & 0x8000) != 0;
        int cur_1   = (GetAsyncKeyState('1')        & 0x8000) != 0;
        int cur_2   = (GetAsyncKeyState('2')        & 0x8000) != 0;
        int cur_3   = (GetAsyncKeyState('3')        & 0x8000) != 0;
        int cur_g   = (GetAsyncKeyState('G')        & 0x8000) != 0;
        int cur_f   = (GetAsyncKeyState('F')        & 0x8000) != 0;
        int cur_h   = (GetAsyncKeyState('H')        & 0x8000) != 0;

        if (cur_w && !prev_w && cz + 1 < VX_Z) cz++;
        if (cur_s && !prev_s && cz - 1 >= 0)   cz--;
        if (cur_d && !prev_d && cx + 1 < VX_X) cx++;
        if (cur_a && !prev_a && cx - 1 >= 0)   cx--;
        if (cur_e && !prev_e && cy + 1 < VX_Y) cy++;
        if (cur_q && !prev_q && cy - 1 >= 0)   cy--;

        if (cur_sp  && !prev_sp)  voxel_set(&world, cx, cy, cz, cur_mat);
        if (cur_del && !prev_del) voxel_set(&world, cx, cy, cz, 0);
        if (cur_c   && !prev_c)   cur_mat = (uint8_t)((cur_mat % (VX_PALETTE_COUNT - 1)) + 1);
        if (cur_v   && !prev_v)   show_dummy = !show_dummy;

        if (cur_1 && !prev_1) { build_preset_dungeon(&world); banner_msg = "Loaded Dungeon Courtyard Preset"; banner_timer = 40; }
        if (cur_2 && !prev_2) { build_preset_city(&world);    banner_msg = "Loaded City Street Preset";      banner_timer = 40; }
        if (cur_3 && !prev_3) {
            voxel_world_init(&world, 1.0f);
            for (int z = 10; z < 22; z++) for (int x = 10; x < 22; x++) voxel_set(&world, x, 0, z, 1);
            banner_msg = "Cleared to Flat Arena Floor"; banner_timer = 40;
        }

        /* Box fill: mark one corner with G, walk to the opposite corner, then F fills the span,
           Shift+F carves it out, H raises only the shell. The pending span is outlined live, so
           you can see the volume before committing it. All three write the same grid the mesher
           and the fighter's collision already read, so nothing else has to learn about this. */
        if (cur_g && !prev_g) {
            if (shift) {
                mark_set = 0;
                banner_msg = "Box corner cleared";
            } else {
                mark_set = 1; mark_x = cx; mark_y = cy; mark_z = cz;
                sprintf(path_msg, "Corner A set at (%d, %d, %d)", mark_x, mark_y, mark_z);
                banner_msg = path_msg;
            }
            banner_timer = 40;
        }

        if ((cur_f && !prev_f) || (cur_h && !prev_h)) {
            int hollow = (cur_h && !prev_h);
            if (!mark_set) {
                banner_msg = "Set corner A with G first";
            } else {
                uint8_t mat = (shift && !hollow) ? 0 : cur_mat;
                int dx = cx - mark_x; if (dx < 0) dx = -dx;
                int dy = cy - mark_y; if (dy < 0) dy = -dy;
                int dz = cz - mark_z; if (dz < 0) dz = -dz;

                int written = voxel_fill_box(&world, mark_x, mark_y, mark_z, cx, cy, cz, mat, hollow);
                sprintf(path_msg, "%s %dx%dx%d: %d cells -> %s",
                        hollow ? "Hollow box" : (mat ? "Filled box" : "Carved box"),
                        dx + 1, dy + 1, dz + 1, written, MAT_NAMES[mat]);
                banner_msg = path_msg;
            }
            banner_timer = 45;
        }

        if (cur_o && !prev_o) {
            if (shift) {
                if (load_voxel_level_txt(level_path, &world)) {
                    banner_msg = "Loaded the level!";
                } else {
                    sprintf(path_msg, "Error: %s not found", level_path);
                    banner_msg = path_msg;
                }
            } else {
                save_voxel_level_txt(level_path, &world);
                banner_msg = "Saved the level!";
            }
            banner_timer = 45;
        }

        prev_w=cur_w; prev_s=cur_s; prev_a=cur_a; prev_d=cur_d; prev_q=cur_q; prev_e=cur_e;
        prev_sp=cur_sp; prev_del=cur_del; prev_c=cur_c; prev_v=cur_v; prev_o=cur_o;
        prev_1=cur_1; prev_2=cur_2; prev_3=cur_3;
        prev_g=cur_g; prev_f=cur_f; prev_h=cur_h;

        /* Position Orbit Camera. Pitch is positive DOWNWARD here (world_to_view applies
           y' = dy*cos + z*sin(-pitch)), and the camera sits above the pivot, so looking down at
           it needs a POSITIVE angle. The negation that used to be here made the camera orbit the
           pivot while pointing 2x the pitch angle away from it - the level slid to the bottom of
           the frame and then off it whenever Q/E raised the camera. */
        PvrCamera cam = {
            -(float)sin(cam_yaw) * cam_dist,
            cam_height,
            -(float)cos(cam_yaw) * cam_dist,
            cam_yaw,
            (float)atan2(cam_height - 1.5f, cam_dist)
        };
        pvr_set_camera(&cam);

        pvr_begin_frame();
        voxel_world_draw(&world);
        draw_cursor_box(&world, cx, cy, cz, world.palette[cur_mat]);
        if (mark_set) voxel_draw_box_outline(&world, mark_x, mark_y, mark_z, cx, cy, cz, 0x00F0D060);

        if (show_dummy) {
            Vec3 cw = voxel_grid_to_world(&world, cx, cy, cz);
            dummy.pos = (Vec3){ cw.x + world.block_size * 0.5f, cw.y, cw.z + world.block_size * 0.5f };
            dummy.yaw = cam_yaw + 3.1416f;
            mannequin_draw(&dummy);
        }

        pvr_render_frame();
        QueryPerformanceCounter(&t1);

        memcpy(dib_bits, pvr_get_framebuffer(), PVR_WIDTH * PVR_HEIGHT * sizeof(uint32_t));

        SetBkMode(mem_dc, TRANSPARENT);
        SetTextColor(mem_dc, RGB(235, 242, 255));
        char hud[512];
        sprintf(hud, "VOXEL BUILDER  |  Cursor: (%d, %d, %d)  |  Material [C]: %s  |  Tris: %d",
                cx, cy, cz, MAT_NAMES[cur_mat], pvr_get_tri_count());
        TextOutA(mem_dc, 18, 14, hud, (int)strlen(hud));

        SetTextColor(mem_dc, RGB(165, 195, 230));
        const char *c1 = "[WASD/QE] Move Cursor   [Space] Place Block   [X / Backspace] Erase   [V] Scale Dummy   [1/2/3] Presets   [O / Shift+O] Save/Load the level";
        TextOutA(mem_dc, 18, 38, c1, (int)strlen(c1));

        /* Box fill spans two corners so a wall, tower or room takes two keystrokes instead of
           hundreds of single blocks. Shown separately because it is the two-step workflow. */
        if (mark_set) {
            int dx = cx - mark_x; if (dx < 0) dx = -dx;
            int dy = cy - mark_y; if (dy < 0) dy = -dy;
            int dz = cz - mark_z; if (dz < 0) dz = -dz;
            sprintf(hud, "BOX %d x %d x %d from (%d, %d, %d)   [F] Fill   [Shift+F] Carve   [H] Hollow   [G] Move Corner   [Shift+G] Clear",
                    dx + 1, dy + 1, dz + 1, mark_x, mark_y, mark_z);
        } else {
            sprintf(hud, "[G] Set Box Corner   then walk to the opposite corner and press [F] to fill, [Shift+F] to carve, [H] for a hollow shell");
        }
        SetTextColor(mem_dc, mark_set ? RGB(245, 205, 96) : RGB(165, 195, 230));
        TextOutA(mem_dc, 18, 58, hud, (int)strlen(hud));

        if (banner_timer > 0) {
            banner_timer--;
            SetTextColor(mem_dc, RGB(110, 245, 150));
            TextOutA(mem_dc, 18, 84, banner_msg, (int)strlen(banner_msg));
        }

        BitBlt(hdc, 0, 0, PVR_WIDTH, PVR_HEIGHT, mem_dc, 0, 0, SRCCOPY);

        /* 30 FPS Frame Pacing */
        LARGE_INTEGER t_now;
        while (1) {
            QueryPerformanceCounter(&t_now);
            double elapsed = (double)(t_now.QuadPart - t0.QuadPart) / (double)freq.QuadPart;
            if (elapsed >= TARGET_FRAME_SEC) break;
            if ((TARGET_FRAME_SEC - elapsed) > 0.002) Sleep(1);
        }

        if ((++frame & 7) == 0) {
            double render_ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
            char title[160];
            sprintf(title, "pyreVR Voxel Builder | %d Exterior Tris | Render: %.2f ms", pvr_get_tri_count(), render_ms);
            SetWindowTextA(hwnd, title);
        }
    }
}
