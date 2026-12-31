/* fighter_game.c -- the reference game: a two-player 3D fighter built entirely on the pyreVR engine.
 *
 * It lives in examples/ rather than src/ on purpose. Everything in src/ is a tool or the engine; a game
 * is something built ON the engine, and this is the worked example of how that is done. It includes the
 * engine headers by bare name and relies on the build's -Isrc to find them, which is the one contract an
 * example has to keep with the tree it sits beside.
 *
 * Read it as the consumer of the editors: the rig it animates comes from the same character.txt the
 * mesh editor writes, and its attacks come from the same anim_clip.txt the timeline editor writes. With
 * no assets present it still runs, falling back to a built-in fighter, a three-key jab, and a courtyard.
 */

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

enum {
    EASE_LINEAR = 0,
    EASE_ACCEL  = 1,
    EASE_DECEL  = 2,
    EASE_SMOOTH = 3
};

enum {
    STATE_IDLE  = 0,
    STATE_CLIP  = 1,
    STATE_BLOCK = 2
};

typedef struct {
    Mannequin    body;
    int          state;
    int          hp;
    float        vel_x;
    float        vel_y;
    int          grounded;
    float        idle_phase;
    float        flash_timer;

    TimelineKey  clip[MAX_TIMELINE_KEYS];
    int          clip_len;
    int          clip_seg;
    float        clip_timer;
    int          has_hit_this_swing;

    /* Transitions are rate-limited from the live pose by mannequin_step_constrained, which needs
       no start-pose snapshot; blend_timer is only a stuck-blend watchdog. */
    int          blending_in;
    float        blend_timer;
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
        m->active_roles[i] = k0->bone_roles[i];
    }
    mannequin_clamp_pose(m);
}

static void build_fallback_arena(VoxelWorld *vw) {
    voxel_world_init(vw, 1.0f);
    /* 12x10 Voxel Courtyard Floor at y=0 (Top surface sits at world Y = 1.0m) */
    for (int z = 11; z <= 20; z++) {
        for (int x = 10; x <= 21; x++) {
            uint8_t mat = (x == 10 || x == 21 || z == 11 || z == 20) ? 5 : (((x + z) & 1) ? 1 : 6);
            voxel_set(vw, x, 0, z, mat);
        }
    }
    /* Back Fortress Wall (z=20) + Raised Corner Blocks */
    for (int y = 1; y <= 3; y++) {
        for (int x = 11; x <= 20; x++) {
            if (x >= 15 && x <= 16 && y <= 2) continue;
            voxel_set(vw, x, y, 20, (y == 3) ? 6 : 2);
        }
    }
    voxel_set(vw, 11, 1, 15, 4);
    voxel_set(vw, 20, 1, 15, 4);
}

static void build_fallback_jab_clip(Fighter *f) {
    memset(f->clip, 0, sizeof(f->clip));
    f->clip_len = 3;
    f->clip[0] = (TimelineKey){ POSE_IDLE,  0.12f, EASE_ACCEL,  1, {0} };
    f->clip[1] = (TimelineKey){ POSE_JAB,   0.16f, EASE_DECEL,  0, {0} };
    f->clip[2] = (TimelineKey){ POSE_IDLE,  0.16f, EASE_SMOOTH, 1, {0} };
    for (int k = 0; k < 3; k++) {
        for (int b = 0; b < f->body.bone_count; b++) f->clip[k].bone_roles[b] = f->body.bones[b].default_role;
    }
    f->clip[1].bone_roles[B_L_HAND] = BONE_COLLIDE_HITBOX;
}

/* Asset locations, resolved once at startup. With PYRE_DATA unset these stay the bare names
   in the current directory; with it set they follow the folder, so nothing is hardcoded. */
static char g_path_char[PYRE_PATH_MAX];
static char g_path_clip[PYRE_PATH_MAX];
static char g_path_level[PYRE_PATH_MAX];

static void resolve_asset_paths(void) {
    asset_path(NULL, "character.txt", g_path_char,  sizeof g_path_char);
    asset_path(NULL, "anim_clip.txt", g_path_clip,  sizeof g_path_clip);
    asset_path(NULL, "level.txt",     g_path_level, sizeof g_path_level);
}

static void fighter_init(Fighter *f, Vec3 pos, float yaw, int is_p2) {
    memset(f, 0, sizeof(*f));
    f->hp       = 100;
    f->grounded = 1;

    if (!load_character_txt(g_path_char, &f->body, pos, yaw)) {
        HumanoidConfig cfg = {
            .color_idx = { 7, is_p2 ? 2 : 1, is_p2 ? 2 : 1, 7, 3, is_p2 ? 5 : 2, 5, 4 },
            .variant   = { 0, 0, 0, 0, 0, 0, 0, 0 },
            .scale     = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f }
        };
        humanoid_build_skinned(&f->body, pos, yaw, &cfg);
    } else if (is_p2) {
        for (int i = 0; i < f->body.tri_count; i++) {
            if (f->body.tris[i].part_group == GROUP_TORSO || f->body.tris[i].part_group == GROUP_PELVIS) {
                f->body.tris[i].color = 0x002B58DE;
            }
        }
    }

    if (!load_timeline_txt(g_path_clip, f->clip, &f->clip_len)) {
        build_fallback_jab_clip(f);
    }
}

static void fighter_trigger_attack(Fighter *f) {
    if (f->state == STATE_CLIP && !f->clip[f->clip_seg].cancellable) return;
    f->state              = STATE_CLIP;
    f->clip_seg           = 0;
    f->clip_timer         = 0.0f;
    f->has_hit_this_swing = 0;
    f->blending_in        = 1;
    f->blend_timer        = 0.0f;
}

static void fighter_set_block(Fighter *f, int want_block) {
    /* No pose snapshot needed: the blend ramps from wherever the rig physically is right now. */
    if (want_block && f->state != STATE_BLOCK) {
        if (f->state == STATE_CLIP && !f->clip[f->clip_seg].cancellable) return;
        f->state       = STATE_BLOCK;
        f->blending_in = 1;
        f->blend_timer = 0.0f;
    } else if (!want_block && f->state == STATE_BLOCK) {
        f->state       = STATE_IDLE;
        f->blending_in = 1;
        f->blend_timer = 0.0f;
    }
}

/* Automatic Voxel Wall Blocking, Step-Up Ledges & Gravity */
static void resolve_voxel_physics(Fighter *f, const VoxelWorld *vw, float dt) {
    float s  = vw->block_size;
    float ox = -(float)VX_X * 0.5f * s;
    float oz = -(float)VX_Z * 0.5f * s;

    /* 1. Horizontal Wall Collision (check left/right body edges at chest & hip height) */
    const float BODY_RAD = 0.34f;
    int gz = (int)floor((f->body.pos.z - oz) / s);
    int gy_feet = (int)floor((f->body.pos.y + 0.05f) / s);

    /* Right wall check (+X) */
    int gx_r = (int)floor((f->body.pos.x + BODY_RAD - ox) / s);
    if (voxel_get(vw, gx_r, gy_feet + 1, gz) != 0) {
        float wall_x = ox + (float)gx_r * s - BODY_RAD;
        if (f->body.pos.x > wall_x) { f->body.pos.x = wall_x; if (f->vel_x > 0) f->vel_x = 0; }
    }
    /* Left wall check (-X) */
    int gx_l = (int)floor((f->body.pos.x - BODY_RAD - ox) / s);
    if (voxel_get(vw, gx_l, gy_feet + 1, gz) != 0) {
        float wall_x = ox + (float)(gx_l + 1) * s + BODY_RAD;
        if (f->body.pos.x < wall_x) { f->body.pos.x = wall_x; if (f->vel_x < 0) f->vel_x = 0; }
    }

    /* 2. Ground Support & 1-Block Step-Up Ledge Scan */
    int gx_c = (int)floor((f->body.pos.x - ox) / s);
    float support_y = -99.0f;
    for (int y = VX_Y - 1; y >= 0; y--) {
        if (voxel_get(vw, gx_c, y, gz) != 0) {
            float top_y = (float)(y + 1) * s;
            /* Allow stepping up 1 block (<= s + 0.1m) or landing from above */
            if (top_y <= f->body.pos.y + s * 1.05f) {
                support_y = top_y;
                break;
            }
        }
    }

    if (support_y > -50.0f && f->body.pos.y <= support_y + 0.08f && f->vel_y <= 0.0f) {
        f->body.pos.y = support_y;
        f->vel_y      = 0.0f;
        f->grounded   = 1;
    } else {
        f->grounded = 0;
        f->vel_y   -= 18.0f * dt; /* Gravity */
        f->body.pos.y += f->vel_y * dt;
        if (support_y > -50.0f && f->body.pos.y < support_y && f->vel_y < 0.0f) {
            f->body.pos.y = support_y;
            f->vel_y      = 0.0f;
            f->grounded   = 1;
        }
    }
}

static void fighter_update(Fighter *f, const VoxelWorld *vw, float dt, float hitstop_timer) {
    f->idle_phase += 3.5f * dt;

    if (f->flash_timer > 0.0f) {
        f->flash_timer -= dt;
        if (f->flash_timer <= 0.0f) f->body.flash_rgb = 0;
    }

    if (hitstop_timer > 0.0f) {
        mannequin_update_fk(&f->body);
        return;
    }

    f->body.pos.x += f->vel_x * dt;
    f->vel_x *= (float)pow(0.015, dt);

    resolve_voxel_physics(f, vw, dt);

    if (f->state == STATE_CLIP) {
        f->clip_timer += dt;
        while (f->clip_seg < f->clip_len && f->clip_timer >= f->clip[f->clip_seg].duration) {
            f->clip_timer -= f->clip[f->clip_seg].duration;
            f->clip_seg++;
        }
        if (f->clip_seg >= f->clip_len) {
            /* Clip exhausted. Do NOT snap to idle here - hand off to the rate-limited
               recovery below so the limb travels back at its anatomical max_vel. */
            f->state       = STATE_IDLE;
            f->blending_in = 1;
            f->blend_timer = 0.0f;
        } else {
            int next_seg = (f->clip_seg + 1 < f->clip_len) ? (f->clip_seg + 1) : f->clip_seg;
            float t_norm = f->clip_timer / f->clip[f->clip_seg].duration;
            apply_clip_interp(&f->body, &f->clip[f->clip_seg], &f->clip[next_seg], t_norm);
        }
    } else if (f->state == STATE_BLOCK) {
        if (f->blending_in) {
            /* Guard rises at the speed the joints physically allow (per-bone max_vel) rather than
               on a fixed timer, so a long limb travel reads as real movement. blend_timer is only a
               watchdog so a pathological pose can never hang the fighter in a blend. */
            f->blend_timer += dt;
            if (mannequin_step_constrained(&f->body, &POSE_BLOCK, dt) || f->blend_timer > 0.60f) {
                f->blending_in = 0;
                mannequin_apply_pose(&f->body, &POSE_BLOCK);
            }
        } else {
            mannequin_apply_pose(&f->body, &POSE_BLOCK);
        }
    } else {
        if (f->blending_in) {
            f->blend_timer += dt;
            if (mannequin_step_constrained(&f->body, &POSE_IDLE, dt) || f->blend_timer > 0.60f) {
                f->blending_in = 0;
                mannequin_apply_pose(&f->body, &POSE_IDLE);
            }
        } else {
            mannequin_apply_pose(&f->body, &POSE_IDLE);
            f->body.pose_root_offset.y += (float)sin(f->idle_phase * 2.0f) * 0.02f;
        }
    }

    mannequin_update_fk(&f->body);
}

static void resolve_combat_and_round(Fighter *p1, Fighter *p2, float floor_y,
                                     float *hitstop_timer, const char **status_msg) {
    /* 1. Pushbox Separation */
    const float MIN_DIST = 0.72f;
    float dx = p2->body.pos.x - p1->body.pos.x;
    if ((float)fabs(dx) < MIN_DIST && (float)fabs(p2->body.pos.y - p1->body.pos.y) < 1.2f) {
        float push = (MIN_DIST - (float)fabs(dx)) * 0.5f;
        if (dx >= 0.0f) { p1->body.pos.x -= push; p2->body.pos.x += push; }
        else            { p1->body.pos.x += push; p2->body.pos.x -= push; }
    }

    p1->body.yaw = (p2->body.pos.x >= p1->body.pos.x) ?  1.5708f : -1.5708f;
    p2->body.yaw = (p1->body.pos.x >= p2->body.pos.x) ?  1.5708f : -1.5708f;

    /* 2. 3D Capsule Hit Detection */
    Fighter *pair[2][2] = { {p1, p2}, {p2, p1} };
    for (int side = 0; side < 2; side++) {
        Fighter *atk = pair[side][0];
        Fighter *def = pair[side][1];
        if (atk->state != STATE_CLIP || atk->has_hit_this_swing) continue;

        HitResult hr = mannequin_check_hits(&atk->body, &def->body);
        if (hr.hit) {
            atk->has_hit_this_swing = 1;
            *hitstop_timer = 0.10f;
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

    /* 3. Voxel Ledge Ring-Out (fell below floor_y - 1.5m) or K.O. Reset */
    int ring_out = (p1->body.pos.y < floor_y - 1.5f || p2->body.pos.y < floor_y - 1.5f);
    if (p1->hp <= 0 || p2->hp <= 0 || ring_out) {
        *status_msg = ring_out ? "RING OUT! Fell Off Voxel Arena" : "K.O.! Round Reset";
        p1->hp = 100; p2->hp = 100;
        p1->vel_x = 0.0f; p1->vel_y = 0.0f;
        p2->vel_x = 0.0f; p2->vel_y = 0.0f;
        p1->body.pos = (Vec3){-1.20f, floor_y, 0.0f};
        p2->body.pos = (Vec3){ 1.20f, floor_y, 0.0f};
        p1->state = STATE_IDLE; p2->state = STATE_IDLE;
    }
}

static void draw_hud_bars(uint32_t *fb, int p1_hp, int p2_hp) {
    int bar_w = 460, bar_h = 22, y0 = 22;
    int p1_fill = (p1_hp * bar_w) / 100;
    for (int y = y0; y < y0 + bar_h; y++) {
        uint32_t *row = &fb[y * PVR_WIDTH];
        for (int x = 40; x < 40 + bar_w; x++) {
            row[x] = (x >= 40 + (bar_w - p1_fill)) ? 0x00E8C538 : 0x00242E3D;
        }
    }
    int p2_x0 = PVR_WIDTH - 40 - bar_w;
    int p2_fill = (p2_hp * bar_w) / 100;
    for (int y = y0; y < y0 + bar_h; y++) {
        uint32_t *row = &fb[y * PVR_WIDTH];
        for (int x = p2_x0; x < p2_x0 + bar_w; x++) {
            row[x] = (x < p2_x0 + p2_fill) ? 0x00E8C538 : 0x00242E3D;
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
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.hCursor       = LoadCursorA(NULL, IDC_ARROW);
    wc.lpszClassName = "PVR_FIGHTER_GAME";
    RegisterClassA(&wc);

    RECT r = {0, 0, PVR_WIDTH, PVR_HEIGHT};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowA("PVR_FIGHTER_GAME", "pyreVR 3D Voxel Fighter [A/D=Move, W=Jump, J=Attack, L=Guard]",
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

    LARGE_INTEGER freq, prev_time, t0;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&prev_time);

    /* Load Voxel Arena from level.txt (or build default courtyard) */
    resolve_asset_paths();
    VoxelWorld arena;
    int loaded_lvl = load_voxel_level_txt(g_path_level, &arena);
    if (!loaded_lvl) build_fallback_arena(&arena);

    float floor_y = arena.block_size; /* Top of y=0 floor layer */
    /* Aimed at fighter mid-height. Pitch is positive DOWN, so the old -0.18 looked 25 degrees up
       and left the fighters' feet below the window with half the frame showing sky. */
    PvrCamera cam = { 0.0f, floor_y + 2.35f, -5.6f, 0.0f,
                      (float)atan2(2.35f - 0.9f, 5.6f) };
    pvr_set_sun((Vec3){ 0.48f, 0.80f, -0.36f }, 0.34f);
    pvr_set_clear_color(0x00141A26);
    pvr_set_shadow_plane(1, floor_y + 0.005f, 0x001B2330);

    Fighter p1, p2;
    fighter_init(&p1, (Vec3){-1.20f, floor_y, 0.0f},  1.5708f, 0);
    fighter_init(&p2, (Vec3){ 1.20f, floor_y, 0.0f}, -1.5708f, 1);

    float hitstop_timer = 0.0f;
    float ai_timer      = 0.0f;
    int   prev_j        = 0, prev_w = 0;
    const char *status_msg = loaded_lvl
        ? "LOADED level.txt! [A/D] Step  [W] Jump  [J] Attack  [L] Guard"
        : "FIGHT! [A/D] Step  [W] Jump  [J] Attack  [L] Guard";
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

        if (hitstop_timer > 0.0f) hitstop_timer -= dt;

        /* Player 1 Movement, Jump & Combat Inputs */
        float walk_spd = 2.8f * dt;
        if (p1.state == STATE_IDLE && hitstop_timer <= 0.0f) {
            if (GetAsyncKeyState('A') & 0x8000) p1.body.pos.x -= walk_spd;
            if (GetAsyncKeyState('D') & 0x8000) p1.body.pos.x += walk_spd;
        }
        int cur_w = (GetAsyncKeyState('W') & 0x8000) != 0;
        if (cur_w && !prev_w && p1.grounded) {
            p1.vel_y    = 6.8f;
            p1.grounded = 0;
        }
        prev_w = cur_w;

        int cur_j = (GetAsyncKeyState('J') & 0x8000) != 0;
        if (cur_j && !prev_j) fighter_trigger_attack(&p1);
        prev_j = cur_j;

        fighter_set_block(&p1, (GetAsyncKeyState('L') & 0x8000) != 0);

        /* Player 2 Sparring AI */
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

        fighter_update(&p1, &arena, dt, hitstop_timer);
        fighter_update(&p2, &arena, dt, hitstop_timer);
        resolve_combat_and_round(&p1, &p2, floor_y, &hitstop_timer, &status_msg);

        cam.x = (p1.body.pos.x + p2.body.pos.x) * 0.5f;
        cam.y = ((p1.body.pos.y + p2.body.pos.y) * 0.5f) + 2.35f;
        pvr_set_camera(&cam);

        pvr_begin_frame();
        voxel_world_draw(&arena);
        mannequin_draw(&p1.body);
        mannequin_draw(&p2.body);
        pvr_render_frame();

        uint32_t *fb = pvr_get_framebuffer();
        draw_hud_bars(fb, p1.hp, p2.hp);
        memcpy(dib_bits, fb, PVR_WIDTH * PVR_HEIGHT * sizeof(uint32_t));

        SetBkMode(mem_dc, TRANSPARENT);
        SetTextColor(mem_dc, RGB(240, 245, 255));
        TextOutA(mem_dc, (PVR_WIDTH / 2) - 180, 52, status_msg, (int)strlen(status_msg));

        BitBlt(hdc, 0, 0, PVR_WIDTH, PVR_HEIGHT, mem_dc, 0, 0, SRCCOPY);

        LARGE_INTEGER t_now;
        while (1) {
            QueryPerformanceCounter(&t_now);
            double elapsed = (double)(t_now.QuadPart - t0.QuadPart) / (double)freq.QuadPart;
            if (elapsed >= TARGET_FRAME_SEC) break;
            if ((TARGET_FRAME_SEC - elapsed) > 0.002) Sleep(1);
        }
    }
}
