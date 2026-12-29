#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "pvr_engine.h"
#include "mannequin.h"
#include "humanoid_data.h"
#include "asset_io.h"

enum {
    EASE_LINEAR = 0,
    EASE_ACCEL  = 1,
    EASE_DECEL  = 2,
    EASE_SMOOTH = 3,
    EASE_COUNT
};

static const char *EASE_NAMES[EASE_COUNT] = { "LINEAR", "ACCEL(t^2)", "DECEL", "SMOOTH" };
static const char *ROLE_NAMES[3]          = { "NONE", "HURTBOX", "HITBOX(ATK)" };

static float eval_ease(float t, int curve) {
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    switch (curve) {
        case EASE_ACCEL:  return t * t;
        case EASE_DECEL:  { float u = 1.0f - t; return 1.0f - u * u; }
        case EASE_SMOOTH: return t * t * (3.0f - 2.0f * t);
        default:          return t;
    }
}

static void apply_timeline_interp(Mannequin *m, const TimelineKey *k0, const TimelineKey *k1, float t_norm) {
    float s = eval_ease(t_norm, k0->accel_curve);
    m->pose_root_offset.x = k0->pose.root_offset.x + (k1->pose.root_offset.x - k0->pose.root_offset.x) * s;
    m->pose_root_offset.y = k0->pose.root_offset.y + (k1->pose.root_offset.y - k0->pose.root_offset.y) * s;
    m->pose_root_offset.z = k0->pose.root_offset.z + (k1->pose.root_offset.z - k0->pose.root_offset.z) * s;

    for (int i = 0; i < m->bone_count; i++) {
        m->pose_rot[i].x = k0->pose.rot[i].x + (k1->pose.rot[i].x - k0->pose.rot[i].x) * s;
        m->pose_rot[i].y = k0->pose.rot[i].y + (k1->pose.rot[i].y - k0->pose.rot[i].y) * s;
        m->pose_rot[i].z = k0->pose.rot[i].z + (k1->pose.rot[i].z - k0->pose.rot[i].z) * s;
        m->bones[i].collide_role = k0->bone_roles[i];
    }
}

static void snapshot_live_pose(const Mannequin *m, KeyframePose *out) {
    out->root_offset = m->pose_root_offset;
    for (int i = 0; i < m->bone_count; i++) out->rot[i] = m->pose_rot[i];
}

static void init_neutral_key(TimelineKey *k, const Mannequin *ref) {
    memset(k, 0, sizeof(*k));
    k->duration    = 0.20f;
    k->accel_curve = EASE_SMOOTH;
    k->cancellable = 1;
    for (int i = 0; i < MANNEQUIN_MAX_BONES; i++) {
        k->bone_roles[i] = (i == B_L_HAND || i == B_L_FOOT || i == B_WEAPON)
                           ? BONE_COLLIDE_NONE : ref->bones[i].collide_role;
    }
}

static void draw_bone_gizmos(const Mannequin *m, int selected_bone) {
    for (int i = 0; i < m->bone_count; i++) {
        int is_sel = (i == selected_bone);
        int is_hit = (m->bones[i].collide_role == BONE_COLLIDE_HITBOX);
        if (!is_sel && !is_hit) continue;

        Vec3 a = m->world_base[i];
        Vec3 b = m->world_tip[i];
        Vec3 mid = { (a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f };
        float r = m->bones[i].radius + (is_hit ? 0.055f : 0.035f);
        uint32_t col = is_hit ? 0x00FF3B3B : 0x00FFD24C;

        Vec3 top = { mid.x, mid.y + r, mid.z };
        Vec3 bot = { mid.x, mid.y - r, mid.z };
        Vec3 p0  = { mid.x + r, mid.y, mid.z };
        Vec3 p1  = { mid.x, mid.y, mid.z - r };
        Vec3 p2  = { mid.x - r, mid.y, mid.z };
        Vec3 p3  = { mid.x, mid.y, mid.z + r };

        pvr_submit_tri(p0, p1, top, col, 0);
        pvr_submit_tri(p1, p2, top, col, 0);
        pvr_submit_tri(p2, p3, top, col, 0);
        pvr_submit_tri(p3, p0, top, col, 0);
        pvr_submit_tri(p1, p0, bot, col, 0);
        pvr_submit_tri(p2, p1, bot, col, 0);
        pvr_submit_tri(p3, p2, bot, col, 0);
        pvr_submit_tri(p0, p3, bot, col, 0);
    }
}

static void draw_turntable_pedestal(void) {
    int gx, gz;
    float tile_w = 0.75f, start = -3.0f * tile_w;
    for (gz = 0; gz < 6; gz++) {
        for (gx = 0; gx < 6; gx++) {
            float x0 = start + gx * tile_w, z0 = start + gz * tile_w;
            float x1 = x0 + tile_w,         z1 = z0 + tile_w;
            int is_edge = (gx == 0 || gx == 5 || gz == 0 || gz == 5);
            uint32_t col = is_edge ? 0x00D8A838 : (((gx + gz) & 1) ? 0x003D526B : 0x002E3F54);
            pvr_submit_tri((Vec3){x0,0,z0}, (Vec3){x0,0,z1}, (Vec3){x1,0,z1}, col, 0);
            pvr_submit_tri((Vec3){x0,0,z0}, (Vec3){x1,0,z1}, (Vec3){x1,0,z0}, col, 0);
        }
    }
}

static void draw_timeline_hud(HDC dc, const TimelineKey *keys, int key_count,
                              int active_key, int selected_bone, int playing,
                              int play_seg, float play_t, int cancel_blend_active) {
    int bar_x = 18, bar_y = PVR_HEIGHT - 138;
    int bar_w = PVR_WIDTH - 36, bar_h = 122;

    HBRUSH bg_brush = CreateSolidBrush(RGB(14, 19, 28));
    RECT panel = { bar_x, bar_y, bar_x + bar_w, bar_y + bar_h };
    FillRect(dc, &panel, bg_brush);
    DeleteObject(bg_brush);

    HPEN border_pen = CreatePen(PS_SOLID, 1, RGB(65, 88, 120));
    HGDIOBJ old_pen = SelectObject(dc, border_pen);
    MoveToEx(dc, bar_x, bar_y, NULL);
    LineTo(dc, bar_x + bar_w, bar_y);

    float total_dur = 0.0f;
    for (int i = 0; i < key_count; i++) total_dur += keys[i].duration;
    if (total_dur < 0.01f) total_dur = 1.0f;

    int track_x = bar_x + 175;
    int track_w = bar_w - 190;
    int cur_x   = track_x;

    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(190, 210, 240));
    char side_lbl[128];
    sprintf(side_lbl, "TIMELINE (%s)", playing ? "PLAYING 30FPS" : "PAUSED - EDIT");
    TextOutA(dc, bar_x + 10, bar_y + 8, side_lbl, (int)strlen(side_lbl));

    sprintf(side_lbl, "%s", HUMANOID_BONE_NAMES[selected_bone]);
    TextOutA(dc, bar_x + 10, bar_y + 52, side_lbl, (int)strlen(side_lbl));

    int role = keys[active_key].bone_roles[selected_bone];
    SetTextColor(dc, (role == BONE_COLLIDE_HITBOX) ? RGB(255, 100, 100) : RGB(130, 220, 180));
    sprintf(side_lbl, "Hitbox [F]: %s", ROLE_NAMES[role]);
    TextOutA(dc, bar_x + 10, bar_y + 74, side_lbl, (int)strlen(side_lbl));

    const Vec3 *br = &keys[active_key].pose.rot[selected_bone];
    SetTextColor(dc, RGB(165, 185, 210));
    sprintf(side_lbl, "XYZ: %.2f, %.2f, %.2f", br->x, br->y, br->z);
    TextOutA(dc, bar_x + 10, bar_y + 96, side_lbl, (int)strlen(side_lbl));

    for (int i = 0; i < key_count; i++) {
        int seg_w = (int)((keys[i].duration / total_dur) * (float)track_w);
        if (seg_w < 44) seg_w = 44;
        if (i == key_count - 1) seg_w = (track_x + track_w) - cur_x;

        COLORREF seg_col = keys[i].cancellable ? RGB(24, 58, 52) : RGB(78, 32, 36);
        if (!playing && i == active_key) seg_col = RGB(45, 78, 125);

        HBRUSH seg_br = CreateSolidBrush(seg_col);
        RECT sr = { cur_x + 1, bar_y + 6, cur_x + seg_w - 1, bar_y + 48 };
        FillRect(dc, &sr, seg_br);
        DeleteObject(seg_br);

        HPEN curve_pen = CreatePen(PS_SOLID, 2, RGB(245, 200, 80));
        SelectObject(dc, curve_pen);
        for (int step = 0; step <= 12; step++) {
            float u = (float)step / 12.0f;
            float e = eval_ease(u, keys[i].accel_curve);
            int px = cur_x + 4 + (int)(u * (float)(seg_w - 8));
            int py = (bar_y + 44) - (int)(e * 18.0f);
            if (step == 0) MoveToEx(dc, px, py, NULL);
            else           LineTo(dc, px, py);
        }
        SelectObject(dc, border_pen);
        DeleteObject(curve_pen);

        SetTextColor(dc, RGB(235, 242, 255));
        char klbl[64];
        sprintf(klbl, "K%d %.2fs %s %s", i + 1, keys[i].duration,
                EASE_NAMES[keys[i].accel_curve], keys[i].cancellable ? "[CAN]" : "[LOCK]");
        TextOutA(dc, cur_x + 5, bar_y + 8, klbl, (int)strlen(klbl));

        int hit_cnt = 0;
        for (int b = 0; b < 16; b++) if (keys[i].bone_roles[b] == BONE_COLLIDE_HITBOX) hit_cnt++;
        if (hit_cnt > 0) {
            SetTextColor(dc, RGB(255, 110, 110));
            sprintf(klbl, "ATK BONES: %d", hit_cnt);
            TextOutA(dc, cur_x + 6, bar_y + 62, klbl, (int)strlen(klbl));
        }

        if (playing && i == play_seg) {
            int head_x = cur_x + (int)(play_t * (float)seg_w);
            HPEN play_pen = CreatePen(PS_SOLID, 2, cancel_blend_active ? RGB(90, 200, 255) : RGB(255, 255, 255));
            SelectObject(dc, play_pen);
            MoveToEx(dc, head_x, bar_y + 2, NULL);
            LineTo(dc, head_x, bar_y + bar_h - 4);
            SelectObject(dc, border_pen);
            DeleteObject(play_pen);
        }

        cur_x += seg_w;
    }

    SelectObject(dc, old_pen);
    DeleteObject(border_pen);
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
    wc.lpszClassName = "PVR_TIMELINE_ED";
    RegisterClassA(&wc);

    RECT r = {0, 0, PVR_WIDTH, PVR_HEIGHT};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowA("PVR_TIMELINE_ED", "3D Character & Timeline Studio (character.txt / anim_clip.txt)",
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

    LARGE_INTEGER freq, prev_time, t0, t1, t2;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&prev_time);

    PvrCamera cam = { 0.0f, 1.38f, -3.75f, 0.0f, -0.08f };
    pvr_set_sun((Vec3){ 0.48f, 0.80f, -0.36f }, 0.34f);
    pvr_set_clear_color(0x00151C28);
    pvr_set_shadow_plane(1, 0.0f, 0x001B2330);

    HumanoidConfig cfg = {
        .color_idx = { 0, 0, 0, 0, 0, 0, 0, 4 },
        .variant   = { 0, 0, 0, 0, 0, 0, 0, 0 },
        .scale     = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f }
    };

    Mannequin hero;
    float turntable_yaw = 0.55f;
    humanoid_build_skinned(&hero, (Vec3){0,0,0}, turntable_yaw, &cfg);

    TimelineKey timeline[MAX_TIMELINE_KEYS];
    init_neutral_key(&timeline[0], &hero);
    int key_count      = 1;
    int studio_mode    = 1;
    int selected_group = GROUP_TORSO;
    int selected_bone  = B_L_SH;
    int active_key     = 0;
    int playing        = 0;
    int play_seg       = 0;
    float play_seg_timer = 0.0f;
    int preset_cursor  = 0;

    int          cancel_active = 0;
    float        cancel_timer  = 0.0f;
    KeyframePose cancel_snapshot;

    int banner_timer = 0;
    const char *banner_msg = "";

    int prev_tab=0, prev_c=0, prev_v=0, prev_sp=0, prev_p=0, prev_o=0, prev_m=0;
    int prev_z=0, prev_x=0, prev_g=0, prev_t=0, prev_b=0, prev_lbr=0, prev_rbr=0;
    int prev_del=0, prev_n=0, prev_y=0, prev_f=0;
    int frame = 0;
    MSG msg;

    const double TARGET_FRAME_SEC = 1.0 / 30.0;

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

        int shift_down = (GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0;

        if (GetAsyncKeyState(VK_LEFT)  & 0x8000) turntable_yaw -= 2.2f * dt;
        if (GetAsyncKeyState(VK_RIGHT) & 0x8000) turntable_yaw += 2.2f * dt;
        if (GetAsyncKeyState('W')      & 0x8000 && studio_mode == 0) cam.z += 2.5f * dt;
        if (GetAsyncKeyState('S')      & 0x8000 && studio_mode == 0) cam.z -= 2.5f * dt;
        if (GetAsyncKeyState(VK_UP)    & 0x8000) cam.y += 1.5f * dt;
        if (GetAsyncKeyState(VK_DOWN)  & 0x8000) cam.y -= 1.5f * dt;

        int cur_tab = (GetAsyncKeyState(VK_TAB)   & 0x8000) != 0;
        int cur_c   = (GetAsyncKeyState('C')      & 0x8000) != 0;
        int cur_v   = (GetAsyncKeyState('V')      & 0x8000) != 0;
        int cur_sp  = (GetAsyncKeyState(VK_SPACE) & 0x8000) != 0;
        int cur_p   = (GetAsyncKeyState('P')      & 0x8000) != 0;
        int cur_o   = (GetAsyncKeyState('O')      & 0x8000) != 0;
        int cur_m   = (GetAsyncKeyState('M')      & 0x8000) != 0;
        int cur_z   = (GetAsyncKeyState('Z')      & 0x8000) != 0;
        int cur_x   = (GetAsyncKeyState('X')      & 0x8000) != 0;
        int cur_g   = (GetAsyncKeyState('G')      & 0x8000) != 0;
        int cur_t   = (GetAsyncKeyState('T')      & 0x8000) != 0;
        int cur_b   = (GetAsyncKeyState('B')      & 0x8000) != 0;
        int cur_lbr = (GetAsyncKeyState(VK_OEM_4) & 0x8000) != 0;
        int cur_rbr = (GetAsyncKeyState(VK_OEM_6) & 0x8000) != 0;
        int cur_del = (GetAsyncKeyState(VK_BACK)  & 0x8000) != 0;
        int cur_n   = (GetAsyncKeyState('N')      & 0x8000) != 0;
        int cur_y   = (GetAsyncKeyState('Y')      & 0x8000) != 0;
        int cur_f   = (GetAsyncKeyState('F')      & 0x8000) != 0;

        if (cur_m && !prev_m) studio_mode = !studio_mode;
        if (cur_sp && !prev_sp) {
            playing = !playing;
            cancel_active = 0;
            if (playing) { play_seg = active_key; play_seg_timer = 0.0f; }
        }

        /* Save / Load Character (P = Save character.txt, Shift+P = Load character.txt) */
        if (cur_p && !prev_p) {
            if (shift_down) {
                if (load_character_txt("character.txt", &hero, (Vec3){0,0,0}, turntable_yaw)) {
                    banner_msg = "Loaded character.txt!";
                } else {
                    banner_msg = "Error: character.txt not found!";
                }
            } else {
                save_character_txt("character.txt", &hero);
                banner_msg = "Saved character.txt!";
            }
            banner_timer = 45;
        }

        /* Save / Load Animation Clip (O = Save anim_clip.txt, Shift+O = Load anim_clip.txt) */
        if (cur_o && !prev_o) {
            if (shift_down) {
                if (load_timeline_txt("anim_clip.txt", timeline, &key_count)) {
                    active_key = 0;
                    play_seg = 0;
                    play_seg_timer = 0.0f;
                    banner_msg = "Loaded anim_clip.txt!";
                } else {
                    banner_msg = "Error: anim_clip.txt not found!";
                }
            } else {
                save_timeline_txt("anim_clip.txt", timeline, key_count);
                banner_msg = "Saved anim_clip.txt!";
            }
            banner_timer = 45;
        }

        if (cur_b && !prev_b && playing) {
            if (timeline[play_seg].cancellable) {
                snapshot_live_pose(&hero, &cancel_snapshot);
                cancel_active = 1;
                cancel_timer  = 0.0f;
                banner_msg    = "FEINT CANCELLED! Blended back to K1!";
                banner_timer  = 40;
            } else {
                banner_msg    = "COMMITTED! Cannot cancel active strike frame!";
                banner_timer  = 40;
            }
        }

        int dirty = 0;
        if (studio_mode == 0) {
            if (cur_tab && !prev_tab) selected_group = (selected_group + 1) % GROUP_COUNT;
            for (int k = 0; k < GROUP_COUNT; k++) {
                if (GetAsyncKeyState('1' + k) & 0x8000) selected_group = k;
            }
            if (cur_c && !prev_c) { cfg.color_idx[selected_group] = (cfg.color_idx[selected_group] + 1) % HUMANOID_PALETTE_COUNT; dirty = 1; }
            if (cur_v && !prev_v) {
                int max_v = (selected_group == GROUP_WEAPON) ? 4 : 3;
                cfg.variant[selected_group] = (cfg.variant[selected_group] + 1) % max_v;
                dirty = 1;
            }
        } else {
            if (cur_n && !prev_n) {
                playing = 0;
                init_neutral_key(&timeline[active_key], &hero);
                banner_msg = "Reset Keyframe to Neutral Standing Pose";
                banner_timer = 35;
            }
            if (cur_y && !prev_y) {
                playing = 0;
                preset_cursor = (preset_cursor + 1) % 5;
                if (preset_cursor == 0) {
                    init_neutral_key(&timeline[active_key], &hero);
                    banner_msg = "Loaded Preset: Neutral Standing";
                } else if (preset_cursor == 1) {
                    timeline[active_key].pose = POSE_IDLE;
                    banner_msg = "Loaded Preset: Fighting Idle";
                } else if (preset_cursor == 2) {
                    timeline[active_key].pose = POSE_JAB;
                    timeline[active_key].bone_roles[B_L_HAND] = BONE_COLLIDE_HITBOX;
                    banner_msg = "Loaded Preset: Straight Jab (L_Hand HITBOX)";
                } else if (preset_cursor == 3) {
                    timeline[active_key].pose = POSE_KICK;
                    timeline[active_key].bone_roles[B_L_FOOT] = BONE_COLLIDE_HITBOX;
                    banner_msg = "Loaded Preset: High Kick (L_Foot HITBOX)";
                } else {
                    timeline[active_key].pose = POSE_BLOCK;
                    banner_msg = "Loaded Preset: Guard Block";
                }
                banner_timer = 45;
            }
            if (cur_f && !prev_f) {
                playing = 0;
                timeline[active_key].bone_roles[selected_bone] =
                    (timeline[active_key].bone_roles[selected_bone] + 1) % 3;
            }

            if (cur_z && !prev_z) {
                playing = 0;
                active_key = (active_key + key_count - 1) % key_count;
            }
            if (cur_x && !prev_x) {
                playing = 0;
                if (active_key + 1 < key_count) {
                    active_key++;
                } else if (key_count < MAX_TIMELINE_KEYS) {
                    timeline[key_count] = timeline[active_key];
                    active_key = key_count++;
                    banner_msg = "Cloned Pose into New Keyframe!";
                    banner_timer = 35;
                } else {
                    active_key = 0;
                }
            }
            if (cur_del && !prev_del && key_count > 1) {
                for (int k = active_key; k < key_count - 1; k++) timeline[k] = timeline[k + 1];
                key_count--;
                if (active_key >= key_count) active_key = key_count - 1;
                banner_msg = "Removed Keyframe";
                banner_timer = 35;
            }

            if (cur_g && !prev_g) timeline[active_key].accel_curve = (timeline[active_key].accel_curve + 1) % EASE_COUNT;
            if (cur_t && !prev_t) timeline[active_key].cancellable = !timeline[active_key].cancellable;
            if (cur_lbr && !prev_lbr) {
                timeline[active_key].duration -= 0.03f;
                if (timeline[active_key].duration < 0.06f) timeline[active_key].duration = 0.06f;
            }
            if (cur_rbr && !prev_rbr) {
                timeline[active_key].duration += 0.03f;
                if (timeline[active_key].duration > 1.00f) timeline[active_key].duration = 1.00f;
            }

            if (cur_tab && !prev_tab) selected_bone = (selected_bone + 1) % 16;

            float rot_spd = 1.8f * dt;
            int posed = 0;
            if (GetAsyncKeyState('W') & 0x8000) { timeline[active_key].pose.rot[selected_bone].x -= rot_spd; posed = 1; }
            if (GetAsyncKeyState('S') & 0x8000) { timeline[active_key].pose.rot[selected_bone].x += rot_spd; posed = 1; }
            if (GetAsyncKeyState('A') & 0x8000) { timeline[active_key].pose.rot[selected_bone].y -= rot_spd; posed = 1; }
            if (GetAsyncKeyState('D') & 0x8000) { timeline[active_key].pose.rot[selected_bone].y += rot_spd; posed = 1; }
            if (GetAsyncKeyState('Q') & 0x8000) { timeline[active_key].pose.rot[selected_bone].z -= rot_spd; posed = 1; }
            if (GetAsyncKeyState('E') & 0x8000) { timeline[active_key].pose.rot[selected_bone].z += rot_spd; posed = 1; }

            float mov_spd = 0.8f * dt;
            if (GetAsyncKeyState('I') & 0x8000) { timeline[active_key].pose.root_offset.z += mov_spd; posed = 1; }
            if (GetAsyncKeyState('K') & 0x8000) { timeline[active_key].pose.root_offset.z -= mov_spd; posed = 1; }
            if (GetAsyncKeyState('J') & 0x8000) { timeline[active_key].pose.root_offset.x -= mov_spd; posed = 1; }
            if (GetAsyncKeyState('L') & 0x8000) { timeline[active_key].pose.root_offset.x += mov_spd; posed = 1; }
            if (GetAsyncKeyState('U') & 0x8000) { timeline[active_key].pose.root_offset.y += mov_spd; posed = 1; }
            if (GetAsyncKeyState('H') & 0x8000) { timeline[active_key].pose.root_offset.y -= mov_spd; posed = 1; }
            if (posed) playing = 0;
        }

        prev_tab=cur_tab; prev_c=cur_c; prev_v=cur_v; prev_sp=cur_sp;
        prev_p=cur_p; prev_o=cur_o; prev_m=cur_m; prev_z=cur_z; prev_x=cur_x;
        prev_g=cur_g; prev_t=cur_t; prev_b=cur_b; prev_lbr=cur_lbr; prev_rbr=cur_rbr;
        prev_del=cur_del; prev_n=cur_n; prev_y=cur_y; prev_f=cur_f;

        if (dirty) humanoid_build_skinned(&hero, (Vec3){0,0,0}, turntable_yaw, &cfg);
        hero.yaw = turntable_yaw;

        float seg_t = 0.0f;
        if (cancel_active) {
            cancel_timer += dt;
            float ct = cancel_timer / 0.14f;
            if (ct >= 1.0f) {
                cancel_active = 0;
                play_seg = 0;
                play_seg_timer = 0.0f;
                apply_timeline_interp(&hero, &timeline[0], &timeline[0], 0.0f);
            } else {
                mannequin_blend_pose(&hero, &cancel_snapshot, &timeline[0].pose, ct);
            }
        } else if (playing && key_count > 1) {
            play_seg_timer += dt;
            while (play_seg_timer >= timeline[play_seg].duration) {
                play_seg_timer -= timeline[play_seg].duration;
                play_seg = (play_seg + 1) % key_count;
            }
            int next_seg = (play_seg + 1) % key_count;
            seg_t = play_seg_timer / timeline[play_seg].duration;
            apply_timeline_interp(&hero, &timeline[play_seg], &timeline[next_seg], seg_t);
        } else {
            apply_timeline_interp(&hero, &timeline[active_key], &timeline[active_key], 0.0f);
        }

        mannequin_update_fk(&hero);

        pvr_set_camera(&cam);
        pvr_begin_frame();
        mannequin_draw(&hero);
        draw_bone_gizmos(&hero, studio_mode == 1 ? selected_bone : -1);
        draw_turntable_pedestal();
        pvr_render_frame();
        QueryPerformanceCounter(&t1);

        memcpy(dib_bits, pvr_get_framebuffer(), PVR_WIDTH * PVR_HEIGHT * sizeof(uint32_t));

        SetBkMode(mem_dc, TRANSPARENT);
        SetTextColor(mem_dc, RGB(235, 242, 255));
        char hud[512];
        if (studio_mode == 0) {
            sprintf(hud, "[M] MESH EDITOR  |  Part [1-8/Tab]: %s (Var %d)  |  [C] Color  [V] Shape  [P / Shift+P] Save/Load character.txt",
                    HUMANOID_GROUP_NAMES[selected_group], cfg.variant[selected_group]);
            TextOutA(mem_dc, 18, 14, hud, (int)strlen(hud));
        } else {
            sprintf(hud, "[M] TIMELINE  |  Key [Z/X]: K%d/%d  |  [Y] Preset  [N] Neutral  [F] Hitbox  |  [O / Shift+O] Save/Load anim_clip.txt",
                    active_key + 1, key_count);
            TextOutA(mem_dc, 18, 14, hud, (int)strlen(hud));

            SetTextColor(mem_dc, RGB(165, 195, 230));
            const char *c2 = "[Tab] Bone  [WS/AD/QE] Rot  [IK/JL/UH] Root  [G] Accel  [T] Cancel  [Space] Play  [B] Feint  [P/Shift+P] Char IO";
            TextOutA(mem_dc, 18, 38, c2, (int)strlen(c2));
        }

        if (banner_timer > 0) {
            banner_timer--;
            SetTextColor(mem_dc, RGB(110, 245, 150));
            TextOutA(mem_dc, 18, 64, banner_msg, (int)strlen(banner_msg));
        }

        draw_timeline_hud(mem_dc, timeline, key_count, active_key, selected_bone,
                          playing, play_seg, seg_t, cancel_active);

        BitBlt(hdc, 0, 0, PVR_WIDTH, PVR_HEIGHT, mem_dc, 0, 0, SRCCOPY);
        QueryPerformanceCounter(&t2);

        LARGE_INTEGER t_now;
        while (1) {
            QueryPerformanceCounter(&t_now);
            double elapsed = (double)(t_now.QuadPart - t0.QuadPart) / (double)freq.QuadPart;
            if (elapsed >= TARGET_FRAME_SEC) break;
            if ((TARGET_FRAME_SEC - elapsed) > 0.002) Sleep(1);
        }

        if ((++frame & 7) == 0) {
            double render_ms = (double)(t1.QuadPart - t0.QuadPart) * 1000.0 / (double)freq.QuadPart;
            QueryPerformanceCounter(&t_now);
            double paced_fps = (double)freq.QuadPart / (double)(t_now.QuadPart - t0.QuadPart);
            char title[160];
            sprintf(title, "3D Timeline & Pose Studio | Render: %.2f ms | Paced: %.1f FPS (30.0 Target)",
                    render_ms, paced_fps);
            SetWindowTextA(hwnd, title);
        }
    }
}
