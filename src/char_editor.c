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
        m->active_roles[i] = k0->bone_roles[i];
    }

    /* Interpolation is a pure lerp and knows nothing about anatomy. Clamp last so playback of a
       hand-authored or loaded keyframe can never pop a joint past its anatomical stop. */
    mannequin_clamp_pose(m);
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
        k->bone_roles[i] = ref->bones[i].default_role;
    }
}

static void draw_bone_gizmos(const Mannequin *m, int selected_bone) {
    for (int i = 0; i < m->bone_count; i++) {
        int is_sel = (i == selected_bone);
        int is_hit = (m->active_roles[i] == BONE_COLLIDE_HITBOX);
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
    if (playing) sprintf(side_lbl, "TIMELINE (PLAYING %dFPS)", PVR_TARGET_FPS);
    else         strcpy(side_lbl, "TIMELINE (PAUSED - EDIT)");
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
        /* Labels must not spill into the neighbouring cell. The ease curve is already plotted
           graphically above and [CAN]/[LOCK] is the segment's fill colour, so the compact form
           (used in the 16-slot track) still conveys everything except the exact duration. */
        char klbl[64];
        if (seg_w > 150) {
            sprintf(klbl, "K%d %.2fs %s %s", i + 1, keys[i].duration,
                    EASE_NAMES[keys[i].accel_curve], keys[i].cancellable ? "[CAN]" : "[LOCK]");
        } else if (seg_w > 74) {
            sprintf(klbl, "K%d %s", i + 1, keys[i].cancellable ? "[CAN]" : "[LOCK]");
        } else {
            sprintf(klbl, "K%d", i + 1);
        }
        TextOutA(dc, cur_x + 5, bar_y + 8, klbl, (int)strlen(klbl));

        int hit_cnt = 0;
        for (int b = 0; b < 16; b++) if (keys[i].bone_roles[b] == BONE_COLLIDE_HITBOX) hit_cnt++;
        if (hit_cnt > 0 && seg_w > 120) {
            SetTextColor(dc, RGB(255, 110, 110));
            sprintf(klbl, "ATK BONES: %d", hit_cnt);
            TextOutA(dc, cur_x + 6, bar_y + 62, klbl, (int)strlen(klbl));
        } else if (hit_cnt > 0) {
            SetTextColor(dc, RGB(255, 110, 110));
            sprintf(klbl, "%d ATK", hit_cnt);
            TextOutA(dc, cur_x + 5, bar_y + 62, klbl, (int)strlen(klbl));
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

    /* Aimed at the mannequin's mid-height (0.9) rather than slightly above it: pitch is positive
       DOWN here, so -0.08 pushed the figure into the bottom third of every cell. */
    PvrCamera cam = { 0.0f, 1.38f, -3.75f, 0.0f, (float)atan2(1.38f - 0.9f, 3.75f) };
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
    int key_limit      = 8;     /* Runtime slot count: 8 (simple) or 16 (complex), toggled with R */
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
    char clip_msg[160];
    /* Asset locations, resolved once (PYRE_DATA can point them at a project folder). */
    char char_path[PYRE_PATH_MAX], clip_path[PYRE_PATH_MAX];
    char path_msg[PYRE_PATH_MAX + 64];
    asset_path(NULL, "character.txt", char_path, sizeof char_path);
    asset_path(NULL, "anim_clip.txt",  clip_path, sizeof clip_path);

    int prev_tab=0, prev_c=0, prev_v=0, prev_sp=0, prev_p=0, prev_o=0, prev_m=0;
    int prev_z=0, prev_x=0, prev_g=0, prev_t=0, prev_b=0, prev_lbr=0, prev_rbr=0;
    int prev_del=0, prev_n=0, prev_y=0, prev_f=0, prev_slot=0;
    int frame = 0;
    MSG msg;

    const double TARGET_FRAME_SEC = PVR_FRAME_SEC;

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
        int cur_slot= (GetAsyncKeyState('R')      & 0x8000) != 0;

        if (cur_m && !prev_m) studio_mode = !studio_mode;
        if (cur_sp && !prev_sp) {
            playing = !playing;
            cancel_active = 0;
            if (playing) { play_seg = active_key; play_seg_timer = 0.0f; }
        }

        /* Save / Load Character (P = Save character.txt, Shift+P = Load character.txt) */
        if (cur_p && !prev_p) {
            if (shift_down) {
                if (load_character_txt(char_path, &hero, (Vec3){0,0,0}, turntable_yaw)) {
                    banner_msg = "Loaded character.txt!";
                } else {
                    sprintf(path_msg, "Error: %s not found", char_path);
                    banner_msg = path_msg;
                }
            } else {
                save_character_txt(char_path, &hero);
                banner_msg = asset_dir_override() ? "Saved character.txt (PYRE_DATA)!" : "Saved character.txt!";
            }
            banner_timer = 45;
        }

        /* Save / Load Animation Clip (O = Save anim_clip.txt, Shift+O = Load anim_clip.txt) */
        if (cur_o && !prev_o) {
            if (shift_down) {
                /* Reading is clamped to the active slot count, so a 16-key clip loaded in 8-slot
                   mode keeps its first 8 instead of overflowing the visible track. */
                if (load_timeline_txt_n(clip_path, timeline, &key_count, key_limit)) {
                    int file_keys = timeline_txt_key_count(clip_path);
                    active_key = 0;
                    play_seg = 0;
                    play_seg_timer = 0.0f;
                    if (file_keys > key_limit) {
                        sprintf(clip_msg, "Loaded anim_clip.txt! First %d of %d keys (press R for 16 slots)",
                                key_count, file_keys);
                    } else {
                        sprintf(clip_msg, "Loaded anim_clip.txt! %d keys", key_count);
                    }
                    banner_msg = clip_msg;
                } else {
                    /* An empty clip and a missing file both fail the load, but they need different
                       fixes, and "not found" sends you looking in the wrong place. Quote the
                       resolved path: with PYRE_DATA set, the CWD is not where the file was sought. */
                    int present = timeline_txt_key_count(clip_path);
                    if (present == 0) sprintf(path_msg, "%s exists but has no K| keyframe lines", clip_path);
                    else              sprintf(path_msg, "Error: %s not found", clip_path);
                    banner_msg = path_msg;
                }
            } else {
                save_timeline_txt(clip_path, timeline, key_count);
                banner_msg = asset_dir_override() ? "Saved anim_clip.txt (PYRE_DATA)!" : "Saved anim_clip.txt!";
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
                } else if (key_count < key_limit) {
                    timeline[key_count] = timeline[active_key];
                    active_key = key_count++;
                    banner_msg = "Cloned Pose into New Keyframe!";
                    banner_timer = 35;
                } else {
                    active_key = 0;
                    if (key_limit == 8) {
                        sprintf(clip_msg, "Track full at %d slots - press R for 16-slot mode", key_limit);
                    } else {
                        sprintf(clip_msg, "Track full at %d slots (the maximum)", key_limit);
                    }
                    banner_msg = clip_msg;
                    banner_timer = 45;
                }
            }
            if (cur_del && !prev_del && key_count > 1) {
                for (int k = active_key; k < key_count - 1; k++) timeline[k] = timeline[k + 1];
                key_count--;
                if (active_key >= key_count) active_key = key_count - 1;
                banner_msg = "Removed Keyframe";
                banner_timer = 35;
            }

            /* R toggles the track between 8 and 16 slots. Shrinking clamps the track, so it
               reports how much it had to drop instead of destroying poses in silence. */
            if (cur_slot && !prev_slot) {
                playing = 0;
                cancel_active = 0;
                key_limit = (key_limit == 8) ? 16 : 8;
                int dropped = key_count - key_limit;
                if (dropped > 0) key_count = key_limit;
                if (active_key >= key_count) active_key = key_count - 1;
                if (play_seg >= key_count) { play_seg = 0; play_seg_timer = 0.0f; }
                if (dropped > 0) {
                    sprintf(clip_msg, "%d-SLOT track: dropped K%d-K%d to fit",
                            key_limit, key_limit + 1, key_limit + dropped);
                } else {
                    sprintf(clip_msg, "%d-SLOT track (%d of %d used)", key_limit, key_count, key_limit);
                }
                banner_msg = clip_msg;
                banner_timer = 50;
            }

            if (cur_g && !prev_g) timeline[active_key].accel_curve = (timeline[active_key].accel_curve + 1) % EASE_COUNT;
            if (cur_t && !prev_t) timeline[active_key].cancellable = !timeline[active_key].cancellable;
            if (cur_lbr && !prev_lbr) {
                /* One press = one tick at the pacing rate; floor = 2 ticks. At 30 this is
                   0.0333s per press with a 0.0666s floor, so every reachable duration is a
                   whole number of frames and lands exactly on a rendered tick. */
                timeline[active_key].duration -= 1.0f / (float)PVR_TARGET_FPS;
                if (timeline[active_key].duration < 2.0f / (float)PVR_TARGET_FPS)
                    timeline[active_key].duration = 2.0f / (float)PVR_TARGET_FPS;
            }
            if (cur_rbr && !prev_rbr) {
                timeline[active_key].duration += 1.0f / (float)PVR_TARGET_FPS;
                if (timeline[active_key].duration > 1.00f) timeline[active_key].duration = 1.00f;
            }

            if (cur_tab && !prev_tab) selected_bone = (selected_bone + 1) % 16;

            float rot_spd = 1.8f * dt;
            int posed = 0;
            int rotated = 0;
            if (GetAsyncKeyState('W') & 0x8000) { timeline[active_key].pose.rot[selected_bone].x -= rot_spd; rotated = posed = 1; }
            if (GetAsyncKeyState('S') & 0x8000) { timeline[active_key].pose.rot[selected_bone].x += rot_spd; rotated = posed = 1; }
            if (GetAsyncKeyState('A') & 0x8000) { timeline[active_key].pose.rot[selected_bone].y -= rot_spd; rotated = posed = 1; }
            if (GetAsyncKeyState('D') & 0x8000) { timeline[active_key].pose.rot[selected_bone].y += rot_spd; rotated = posed = 1; }
            if (GetAsyncKeyState('Q') & 0x8000) { timeline[active_key].pose.rot[selected_bone].z -= rot_spd; rotated = posed = 1; }
            if (GetAsyncKeyState('E') & 0x8000) { timeline[active_key].pose.rot[selected_bone].z += rot_spd; rotated = posed = 1; }

            /* Round-trip the keyframe through the rig so anatomical joint limits bite while posing:
               apply_pose clamps, and we write the clamped angle back so holding a key parks on the stop. */
            if (rotated) {
                mannequin_apply_pose(&hero, &timeline[active_key].pose);
                timeline[active_key].pose.rot[selected_bone] = hero.pose_rot[selected_bone];
            }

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
        prev_del=cur_del; prev_n=cur_n; prev_y=cur_y; prev_f=cur_f; prev_slot=cur_slot;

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
            /* A duration of 0.000 is legal in the file and the loader stores it verbatim. It would
               otherwise hang here: the condition stays true forever because play_seg wraps around
               instead of advancing, so the loop can never satisfy itself. Bounding the walk to one
               lap is enough, since one frame of dt cannot honestly span more than the whole clip. */
            int lap_guard = key_count + 1;
            while (play_seg_timer >= timeline[play_seg].duration && lap_guard-- > 0) {
                play_seg_timer -= timeline[play_seg].duration;
                play_seg = (play_seg + 1) % key_count;
            }
            int next_seg = (play_seg + 1) % key_count;
            float seg_dur = timeline[play_seg].duration;
            seg_t = (seg_dur > 0.001f) ? play_seg_timer / seg_dur : 1.0f;
            if (seg_t > 1.0f) seg_t = 1.0f;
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
            sprintf(hud, "[M] TIMELINE  |  Key [Z/X]: K%d/%d of %d slots [R]  |  [Y] Preset  [N] Neutral  [F] Hitbox  |  [O / Shift+O] Save/Load anim_clip.txt",
                    active_key + 1, key_count, key_limit);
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
            sprintf(title, "3D Timeline & Pose Studio | Render: %.2f ms | Paced: %.1f FPS (%.1f Target)",
                    render_ms, paced_fps, (double)PVR_TARGET_FPS);
            SetWindowTextA(hwnd, title);
        }
    }
}
