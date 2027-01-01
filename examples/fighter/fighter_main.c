/* fighter_main.c -- the window, the frame loop, and the match itself: title screen, rounds, the
 * countdown, best-of-three scoring, and the result screens between rounds.
 *
 * Everything below the state machine is thin. The bodies are in fighter_sim.c, touching is in
 * fighter_combat.c, the CPU is in fighter_ai.c, the arena in fighter_stage.c, and the overlays in
 * fighter_render.c. This file only decides WHAT happens next: it owns the Game struct and moves
 * through TITLE -> ROUND_INTRO -> FIGHT -> ROUND_END -> (next round, or MATCH_OVER).
 *
 * Like the other examples it runs from the repo root, because the character, clip and level files
 * are opened by bare name unless PYRE_DATA points somewhere else.
 */
#include "fighter.h"

/* Asset locations, resolved once at startup. With PYRE_DATA unset these stay the bare names in
   the current directory; with it set they follow the folder, so nothing is hardcoded. */
char g_path_char[PYRE_PATH_MAX];
char g_path_clip[PYRE_PATH_MAX];
char g_path_level[PYRE_PATH_MAX];
char g_path_sfx[PYRE_PATH_MAX];

void resolve_asset_paths(void) {
    /* asset_path fills its buffer ONLY when PYRE_DATA makes it build one -- without the env it
       hands back the bare name as its return value. Char/anim_editor copy that return; the
       first version of this function dropped it, so every path stayed empty and the game
       silently built procedural bodies and a fallback arena where real files sat in the CWD.
       The rule: take the return, then copy it home. */
    char tmp[PYRE_PATH_MAX];
    snprintf(g_path_char,  sizeof g_path_char,  "%s", asset_path(NULL, "character.char",   tmp, sizeof tmp));
    snprintf(g_path_clip,  sizeof g_path_clip,  "%s", asset_path(NULL, "anim_clip.anim",   tmp, sizeof tmp));
    snprintf(g_path_level, sizeof g_path_level, "%s", asset_path(NULL, "level.world",      tmp, sizeof tmp));
    snprintf(g_path_sfx,   sizeof g_path_sfx,   "%s", asset_path(NULL, "assets/sfx", tmp, sizeof tmp));
}

static Game       g;
static Fighter    p1, p2;
static VoxelWorld arena;
static float      floor_y;
static float      hitstop_timer;
static char       round_text[32];
static char       match_line[48];
static const char *status_msg = "FIGHT!";

static void start_round(int n) {
    fighter_reset(&p1, (Vec3){ -1.20f, floor_y, 0.0f },  1.5708f);
    fighter_reset(&p2, (Vec3){  1.20f, floor_y, 0.0f }, -1.5708f);
    snprintf(round_text, sizeof round_text, "ROUND %d", n);
    sfx_play(SFX_ROUND);
    g.round       = n;
    g.timer       = ROUND_SECONDS;
    g.state       = GS_ROUND_INTRO;
    g.state_timer = 0.0f;
    g.banner_a    = round_text;
    status_msg    = "FIGHT!";
    hitstop_timer = 0.0f;
}

static void start_match(void) {
    g.wins_p1 = g.wins_p2 = 0;
    g.match_winner = 0;
    g.last_result  = ROUND_GO;
    start_round(1);
}

static void end_round(int code, const char *reason) {
    g.last_result = code;
    if (code == ROUND_P1)      { g.wins_p1++; g.banner_b = "PLAYER WINS THE ROUND"; }
    else if (code == ROUND_P2) { g.wins_p2++; g.banner_b = "CPU WINS THE ROUND"; }
    else                        g.banner_b = "DRAW - REPLAYING THE ROUND";
    g.banner_a    = reason;
    g.state       = GS_ROUND_END;
    g.state_timer = 0.0f;
    /* A KO and a ring-out are both an ending; only the clock getting there is its own sound. */
    sfx_play(strcmp(reason, "TIME UP!") == 0 ? SFX_TIMEUP : SFX_KO);
}

/* Called when the round-end card has been up long enough. Match over if either side has reached
   ROUNDS_TO_WIN; otherwise the next round, except a draw, which replays the same round number. */
static void advance_round(void) {
    if (g.wins_p1 >= ROUNDS_TO_WIN || g.wins_p2 >= ROUNDS_TO_WIN) {
        g.match_winner = (g.wins_p1 >= ROUNDS_TO_WIN) ? 1 : 2;
        g.banner_a = (g.match_winner == 1) ? "PLAYER WINS THE MATCH" : "CPU WINS THE MATCH";
        snprintf(match_line, sizeof match_line, "%d - %d", g.wins_p1, g.wins_p2);
        g.banner_b = match_line;
        g.state    = GS_MATCH_OVER;
        sfx_play(g.match_winner == 1 ? SFX_WIN : SFX_LOSE);
        return;
    }
    if (g.last_result != ROUND_DRAW) g.round++;
    start_round(g.round);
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
    HWND hwnd = CreateWindowA("PVR_FIGHTER_GAME",
                              "pyreVR Fighter - best of 3 [A/D=Move, W=Jump, J=Attack, L=Guard]",
                              WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                              CW_USEDEFAULT, CW_USEDEFAULT,
                              r.right - r.left, r.bottom - r.top,
                              NULL, NULL, hInst, NULL);
    (void)hPrev; (void)cmd; (void)show;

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

    resolve_asset_paths();
    if (!load_voxel_level_txt(g_path_level, &arena)) build_fallback_arena(&arena);
    floor_y = arena.block_size; /* Top of the y=0 floor layer */

    /* Sounds are the one asset a silent build may lack: the bank lives as wavs in
       assets/sfx (rendered from fighter_sfx.pyre by pyre_run --wav-dir), and a folder that is
       missing or incomplete leaves the game playing without audio, saying so in
       fighter_sfx.txt. */
    sfx_load(g_path_sfx);

    /* Aimed at fighter mid-height. Pitch is positive DOWN, so the aim angle is atan2 over the run. */
    PvrCamera cam = { 0.0f, floor_y + 2.35f, -5.6f, 0.0f,
                      (float)atan2(2.35f - 0.9f, 5.6f) };
    pvr_set_sun((Vec3){ 0.48f, 0.80f, -0.36f }, 0.34f);
    pvr_set_clear_color(0x00141A26);
    pvr_set_shadow_plane(1, floor_y + 0.005f, 0x001B2330);

    fighter_init(&p1, (Vec3){ -1.20f, floor_y, 0.0f },  1.5708f, 0);
    fighter_init(&p2, (Vec3){  1.20f, floor_y, 0.0f }, -1.5708f, 1);

    memset(&g, 0, sizeof g);
    g.state = GS_TITLE;

    int prev_j = 0;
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

        /* One J edge serves every screen: it starts the match and returns from the result card. */
        int cur_j = (GetAsyncKeyState('J') & 0x8000) != 0;
        int j_edge = cur_j && !prev_j;
        prev_j = cur_j;

        switch (g.state) {
            case GS_TITLE:
                if (j_edge) { sfx_play(SFX_START); start_match(); }
                break;

            case GS_ROUND_INTRO:
                g.state_timer += dt;
                /* The card turns to FIGHT! once; the sting fires on exactly that frame, using dt
                   to tell "just crossed" from "has been crossed". */
                if (g.state_timer >= 0.9f && g.state_timer - dt < 0.9f) sfx_play(SFX_FIGHT);
                g.banner_a = (g.state_timer < 0.9f) ? round_text : "FIGHT!";
                if (g.state_timer >= 1.5f) g.state = GS_FIGHT;
                break;

            case GS_FIGHT: {
                if (hitstop_timer > 0.0f) hitstop_timer -= dt;

                if (p1.state == STATE_IDLE && hitstop_timer <= 0.0f) {
                    float walk_spd = 2.8f * dt;
                    if (GetAsyncKeyState('A') & 0x8000) p1.body.pos.x -= walk_spd;
                    if (GetAsyncKeyState('D') & 0x8000) p1.body.pos.x += walk_spd;
                    if ((GetAsyncKeyState('W') & 0x8000) && p1.grounded) {
                        p1.vel_y    = 6.8f;
                        p1.grounded = 0;
                    }
                }
                fighter_set_block(&p1, (GetAsyncKeyState('L') & 0x8000) != 0);
                if (j_edge) fighter_trigger_attack(&p1);

                fighter_ai(&p2, &p1, dt);

                fighter_update(&p1, &arena, dt, hitstop_timer);
                fighter_update(&p2, &arena, dt, hitstop_timer);
                combat_frame(&p1, &p2, &hitstop_timer, &status_msg);
                g.banner_a = status_msg;

                g.timer -= dt;
                const char *reason = NULL;
                int end = round_end_check(&p1, &p2, floor_y, g.timer, &reason);
                if (end != ROUND_GO) end_round(end, reason);
                break;
            }

            case GS_ROUND_END:
                g.state_timer += dt;
                if (g.state_timer >= 2.2f) advance_round();
                break;

            case GS_MATCH_OVER:
                if (j_edge) { sfx_play(SFX_SELECT); g.state = GS_TITLE; }
                break;
        }

        /* Outside a live round both bodies just breathe, so the menus have something to look at. */
        if (g.state != GS_FIGHT) {
            fighter_hold_idle(&p1);
            fighter_hold_idle(&p2);
        }

        cam.x = (p1.body.pos.x + p2.body.pos.x) * 0.5f;
        cam.y = ((p1.body.pos.y + p2.body.pos.y) * 0.5f) + 2.35f;
        pvr_set_camera(&cam);

        pvr_begin_frame();
        voxel_world_draw(&arena);
        mannequin_draw(&p1.body);
        mannequin_draw(&p2.body);
        pvr_render_frame();

        uint32_t *fb = pvr_get_framebuffer();
        render_hud_bars(fb, p1.hp, p2.hp, g.wins_p1, g.wins_p2);
        memcpy(dib_bits, fb, PVR_WIDTH * PVR_HEIGHT * sizeof(uint32_t));

        /* Text rides in the same blit as the framebuffer, so nothing strobes between frames. */
        SetBkMode(mem_dc, TRANSPARENT);
        render_banner(mem_dc, &g);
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
