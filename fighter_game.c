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
    EASE_SMOOTH = 3
};

enum {
    STATE_IDLE  = 0,
    STATE_CLIP  = 1, /* Playing custom anim_clip.txt attack */
    STATE_BLOCK = 2
};

typedef struct {
    Mannequin    body;
    int          state;
    int          hp;
    float        vel_x;
    float        idle_phase;
    float        flash_timer;

    /* Active Timeline Clip Playback */
    TimelineKey  clip[MAX_TIMELINE_KEYS];
    int          clip_len;
    int          clip_seg;
    float        clip_timer;
    int          has_hit_this_swing;

    /* Live Pose Snapshot for Smooth Feint/Block Cancels */
    int          blending_in;
    float        blend_timer;
    KeyframePose snap_pose;
} Fighter;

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

static void apply_clip_interp(Mannequin *m, const TimelineKey *k0, const TimelineKey *k1, float t_norm) {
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

static void snapshot_pose(const Mannequin *m, KeyframePose *out) {
    out->root_offset = m->pose_root_offset;
    for (int i = 0; i < m->bone_count; i++) out->rot[i] = m->pose_rot[i];
}

static void build_fallback_jab_clip(Fighter *f) {
    memset(f->clip, 0, sizeof(f->clip));
    f->clip_len = 3;
    f->clip[0] = (TimelineKey){ POSE_IDLE,  0.12f, EASE_ACCEL,  1, {0} };
    f->clip[1] = (TimelineKey){ POSE_JAB,   0.16f, EASE_DECEL,  0, {0} };
    f->clip[2] = (TimelineKey){ POSE_IDLE,  0.16f, EASE_SMOOTH, 1, {0} };
    for (int k = 0; k < 3; k++) {
        for (int b = 0; b < f->body.bone_count; b++) f->clip[k].bone_roles[b] = BONE_COLLIDE_HURTBOX;
    }
    f->clip[1].bone_roles[B_L_HAND] = BONE_COLLIDE_HITBOX;
}

static void fighter_init(Fighter *f, Vec3 pos, float yaw, int is_p2) {
    memset(f, 0, sizeof(*f));
    f->hp = 100;

    if (!load_character_txt("character.txt", &f->body, pos, yaw)) {
        HumanoidConfig cfg = {
            .color_idx = { 7, is_p2 ? 2 : 1, is_p2 ? 2 : 1, 7, 3, is_p2 ? 5 : 2, 5, 4 },
            .variant   = { 0, 0, 0, 0, 0, 0, 0, 0 },
            .scale     = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f }
        };
        humanoid_build_skinned(&f->body, pos, yaw, &cfg);
    } else if (is_p2) {
        /* Tint Player 2 torso/pelvis cobalt blue so shared character.txt models stay distinct */
        for (int i = 0; i < f->body.tri_count; i++) {
            if (f->body.tris[i].part_group == GROUP_TORSO || f->body.tris[i].part_group == GROUP_PELVIS) {
                f->body.tris[i].color = 0x002B58DE;
            }
        }
    }

    if (!load_timeline_txt("anim_clip.txt", f->clip, &f->clip_len)) {
        build_fallback_jab_clip(f);
    }
}

static void fighter_trigger_attack(Fighter *f) {
    if (f->state == STATE_CLIP) {
        /* Allow combo-cancel only if current timeline segment is marked cancellable */
        if (!f->clip[f->clip_seg].cancellable) return;
    }
    snapshot_pose(&f->body, &f->snap_pose);
    f->state              = STATE_CLIP;
    f->clip_seg           = 0;
    f->clip_timer         = 0.0f;
    f->has_hit_this_swing = 0;
    f->blending_in        = 1;
    f->blend_timer        = 0.0f;
}

static void fighter_set_block(Fighter *f, int want_block) {
    if (want_block && f->state != STATE_BLOCK) {
        if (f->state == STATE_CLIP && !f->clip[f->clip_seg].cancellable) return; /* Committed! */
        snapshot_pose(&f->body, &f->snap_pose);
        f->state       = STATE_BLOCK;
        f->blending_in = 1;
        f->blend_timer = 0.0f;
    } else if (!want_block && f->state == STATE_BLOCK) {
        snapshot_pose(&f->body, &f->snap_pose);
        f->state       = STATE_IDLE;
        f->blending_in = 1;
        f->blend_timer = 0.0f;
    }
}

static void fighter_update(Fighter *f, float dt, float hitstop_timer) {
    f->idle_phase += 3.5f * dt;

    if (f->flash_timer > 0.0f) {
        f->flash_timer -= dt;
        if (f->flash_timer <= 0.0f) f->body.flash_rgb = 0;
    }

    /* Freeze animation advance during hit-stop frames for crisp impact feel */
    if (hitstop_timer > 0.0f) {
        mannequin_update_fk(&f->body);
        return;
    }

    /* Apply horizontal knockback velocity & ground friction */
    f->body.pos.x += f->vel_x * dt;
    f->vel_x *= (float)pow(0.015, dt);

    /* Clear active hitboxes by default; timeline segment enables them */
    for (int i = 0; i < f->body.bone_count; i++) {
        f->body.bones[i].collide_role = (i == B_L_HAND || i == B_L_FOOT || i == B_WEAPON)
                                        ? BONE_COLLIDE_NONE : BONE_COLLIDE_HURTBOX;
    }

    if (f->state == STATE_CLIP) {
        f->clip_timer += dt;
        while (f->clip_seg < f->clip_len && f->clip_timer >= f->clip[f->clip_seg].duration) {
            f->clip_timer -= f->clip[f->clip_seg].duration;
            f->clip_seg++;
        }
        if (f->clip_seg >= f->clip_len) {
            snapshot_pose(&f->body, &f->snap_pose);
            f->state       = STATE_IDLE;
            f->blending_in = 1;
            f->blend_timer = 0.0f;
            mannequin_apply_pose(&f->body, &POSE_IDLE);
        } else {
            int next_seg = (f->clip_seg + 1 < f->clip_len) ? (f->clip_seg + 1) : f->clip_seg;
            float t_norm = f->clip_timer / f->clip[f->clip_seg].duration;
            apply_clip_interp(&f->body, &f->clip[f->clip_seg], &f->clip[next_seg], t_norm);
        }
    } else if (f->state == STATE_BLOCK) {
        if (f->blending_in) {
            f->blend_timer += dt;
            float a = f->blend_timer / 0.10f;
            if (a >= 1.0f) { f->blending_in = 0; mannequin_apply_pose(&f->body, &POSE_BLOCK); }
            else           { mannequin_blend_pose(&f->body, &f->snap_pose, &POSE_BLOCK, a); }
        } else {
            mannequin_apply_pose(&f->body, &POSE_BLOCK);
        }
    } else {
        if (f->blending_in) {
            f->blend_timer += dt;
            float a = f->blend_timer / 0.12f;
            if (a >= 1.0f) { f->blending_in = 0; mannequin_apply_pose(&f->body, &POSE_IDLE); }
            else           { mannequin_blend_pose(&f->body, &f->snap_pose, &POSE_IDLE, a); }
        } else {
            mannequin_apply_pose(&f->body, &POSE_IDLE);
            f->body.pose_root_offset.y += (float)sin(f->idle_phase * 2.0f) * 0.02f;
        }
    }

    mannequin_update_fk(&f->body);
}

static void resolve_combat_and_physics(Fighter *p1, Fighter *p2, float *hitstop_timer, const char **status_msg) {
    /* 1. Pushbox Separation (prevent fighters from overlapping horizontally) */
    const float MIN_DIST = 0.72f;
    float dx = p2->body.pos.x - p1->body.pos.x;
    if ((float)fabs(dx) < MIN_DIST) {
        float push = (MIN_DIST - (float)fabs(dx)) * 0.5f;
        if (dx >= 0.0f) { p1->body.pos.x -= push; p2->body.pos.x += push; }
        else            { p1->body.pos.x += push; p2->body.pos.x -= push; }
    }

    /* Keep fighters facing each other */
    p1->body.yaw = (p2->body.pos.x >= p1->body.pos.x) ?  1.5708f : -1.5708f;
    p2->body.yaw = (p1->body.pos.x >= p2->body.pos.x) ?  1.5708f : -1.5708f;

    /* 2. 3D Capsule Hit Detection (P1 -> P2 and P2 -> P1) */
    Fighter *pair[2][2] = { {p1, p2}, {p2, p1} };
    for (int side = 0; side < 2; side++) {
        Fighter *atk = pair[side][0];
        Fighter *def = pair[side][1];
        if (atk->state != STATE_CLIP || atk->has_hit_this_swing) continue;

        HitResult hr = mannequin_check_hits(&atk->body, &def->body);
        if (hr.hit) {
            atk->has_hit_this_swing = 1;
            *hitstop_timer = 0.10f; /* 3 frames of 30 FPS hit-stop impact freeze */
            float dir = (def->body.pos.x >= atk->body.pos.x) ? 1.0f : -1.0f;

            if (def->state == STATE_BLOCK) {
                def->vel_x = dir * 2.4f;
                def->body.flash_rgb = 0x0055BBFF;
                def->flash_timer = 0.12f;
                *status_msg = "GUARDED!";
            } else {
                def->vel_x = dir * 4.5f;
                def->body.flash_rgb = 0x00FF3838;
                def->flash_timer = 0.15f;
                def->hp -= 12;
                *status_msg = "CLEAN HIT! (-12 HP)";
            }
        }
    }

    /* 3. Ring-Out & KO Reset Check (Arena spans -5.5m to +5.5m) */
    const float RING_LIMIT = 5.35f;
    if (p1->hp <= 0 || p2->hp <= 0 ||
        (float)fabs(p1->body.pos.x) > RING_LIMIT || (float)fabs(p2->body.pos.x) > RING_LIMIT) {
        *status_msg = ((float)fabs(p1->body.pos.x) > RING_LIMIT || (float)fabs(p2->body.pos.x) > RING_LIMIT)
                      ? "RING OUT! Round Reset" : "K.O.! Round Reset";
        p1->hp = 100; p2->hp = 100;
        p1->vel_x = 0.0f; p2->vel_x = 0.0f;
        p1->body.pos = (Vec3){-1.10f, 0.0f, 0.0f};
        p2->body.pos = (Vec3){ 1.10f, 0.0f, 0.0f};
        p1->state = STATE_IDLE; p2->state = STATE_IDLE;
    }
}

static void draw_hud_bars(uint32_t *fb, int p1_hp, int p2_hp) {
    int bar_w = 460, bar_h = 22, y0 = 22;
    /* P1 Health Bar (Left, fills right-to-left) */
    int p1_fill = (p1_hp * bar_w) / 100;
    for (int y = y0; y < y0 + bar_h; y++) {
        uint32_t *row = &fb[y * PVR_WIDTH];
        for (int x = 40; x < 40 + bar_w; x++) {
            int active = (x >= 40 + (bar_w - p1_fill));
            row[x] = active ? 0x00E8C538 : 0x00242E3D;
        }
    }
    /* P2 Health Bar (Right, fills left-to-right) */
    int p2_x0 = PVR_WIDTH - 40 - bar_w;
    int p2_fill = (p2_hp * bar_w) / 100;
    for (int y = y0; y < y0 + bar_h; y++) {
        uint32_t *row = &fb[y * PVR_WIDTH];
        for (int x = p2_x0; x < p2_x0 + bar_w; x++) {
            int active = (x < p2_x0 + p2_fill);
            row[x] = active ? 0x00E8C538 : 0x00242E3D;
        }
    }
}

static void draw_arena(void) {
    float tile_w = 1.1f, start = -5.0f * tile_w;
    for (int gz = 0; gz < 10; gz++) {
        for (int gx = 0; gx < 10; gx++) {
            float x0 = start + gx * tile_w, z0 = start + gz * tile_w;
            float x1 = x0 + tile_w,         z1 = z0 + tile_w;
            int is_border = (gx == 0 || gx == 9 || gz == 0 || gz == 9);
            uint32_t col = is_border ? 0x00D8A838 : (((gx + gz) & 1) ? 0x003D526B : 0x002E3F54);
            pvr_submit_tri((Vec3){x0,0,z0}, (Vec3){x0,0,z1}, (Vec3){x1,0,z1}, col, 0);
            pvr_submit_tri((Vec3){x0,0,z0}, (Vec3){x1,0,z1}, (Vec3){x1,0,z0}, col, 0);
        }
    }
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
    wc.lpszClassName = "PVR_FIGHTER_GAME";
    RegisterClassA(&wc);

    RECT r = {0, 0, PVR_WIDTH, PVR_HEIGHT};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowA("PVR_FIGHTER_GAME", "3D Fighter Starter [A/D=Move, J=Attack Clip, L=Guard]",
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

    PvrCamera cam = { 0.0f, 2.25f, -5.4f, 0.0f, -0.18f };
    pvr_set_sun((Vec3){ 0.48f, 0.80f, -0.36f }, 0.34f);
    pvr_set_clear_color(0x00141A26);
    pvr_set_shadow_plane(1, 0.0f, 0x001B2330);

    Fighter p1, p2;
    fighter_init(&p1, (Vec3){-1.10f, 0.0f, 0.0f},  1.5708f, 0);
    fighter_init(&p2, (Vec3){ 1.10f, 0.0f, 0.0f}, -1.5708f, 1);

    float hitstop_timer = 0.0f;
    float ai_timer      = 0.0f;
    int   prev_j        = 0;
    const char *status_msg = "FIGHT! [A/D] Step   [J] Attack (anim_clip.txt)   [L] Hold Guard";
    const double TARGET_FRAME_SEC = 1.0 / 30.0;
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

        if (hitstop_timer > 0.0f) hitstop_timer -= dt;

        /* Player 1 Controls */
        float walk_spd = 2.6f * dt;
        if (p1.state == STATE_IDLE && hitstop_timer <= 0.0f) {
            if (GetAsyncKeyState('A') & 0x8000) p1.body.pos.x -= walk_spd;
            if (GetAsyncKeyState('D') & 0x8000) p1.body.pos.x += walk_spd;
        }
        int cur_j = (GetAsyncKeyState('J') & 0x8000) != 0;
        if (cur_j && !prev_j) fighter_trigger_attack(&p1);
        prev_j = cur_j;

        fighter_set_block(&p1, (GetAsyncKeyState('L') & 0x8000) != 0);

        /* Player 2 Simple Sparring AI */
        ai_timer += dt;
        if (ai_timer >= 1.10f) {
            ai_timer = 0.0f;
            float dist = (float)fabs(p2.body.pos.x - p1.body.pos.x);
            if (dist > 1.35f) {
                fighter_set_block(&p2, 0);
                p2.vel_x = (p1.body.pos.x < p2.body.pos.x) ? -3.2f : 3.2f;
            } else if (p1.state == STATE_CLIP) {
                fighter_set_block(&p2, 1);
            } else {
                fighter_set_block(&p2, 0);
                fighter_trigger_attack(&p2);
            }
        }

        fighter_update(&p1, dt, hitstop_timer);
        fighter_update(&p2, dt, hitstop_timer);
        resolve_combat_and_physics(&p1, &p2, &hitstop_timer, &status_msg);

        /* Dynamic Camera Framing Midpoint Between Both Fighters */
        cam.x = (p1.body.pos.x + p2.body.pos.x) * 0.5f;
        pvr_set_camera(&cam);

        pvr_begin_frame();
        mannequin_draw(&p1.body);
        mannequin_draw(&p2.body);
        draw_arena();
        pvr_render_frame();

        uint32_t *fb = pvr_get_framebuffer();
        draw_hud_bars(fb, p1.hp, p2.hp);
        memcpy(dib_bits, fb, PVR_WIDTH * PVR_HEIGHT * sizeof(uint32_t));

        SetBkMode(mem_dc, TRANSPARENT);
        SetTextColor(mem_dc, RGB(240, 245, 255));
        TextOutA(mem_dc, (PVR_WIDTH / 2) - 140, 52, status_msg, (int)strlen(status_msg));

        BitBlt(hdc, 0, 0, PVR_WIDTH, PVR_HEIGHT, mem_dc, 0, 0, SRCCOPY);
        QueryPerformanceCounter(&t1);

        /* Locked 30 FPS Frame Pacing */
        LARGE_INTEGER t_now;
        while (1) {
            QueryPerformanceCounter(&t_now);
            double elapsed = (double)(t_now.QuadPart - t0.QuadPart) / (double)freq.QuadPart;
            if (elapsed >= TARGET_FRAME_SEC) break;
            if ((TARGET_FRAME_SEC - elapsed) > 0.002) Sleep(1);
        }
    }
}
