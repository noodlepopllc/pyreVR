/* char_editor.c -- the shape, colour and proportions of a character, and the rig that comes out of them.
 *
 * Half of what used to be one program called char_editor, which switched between posing keyframes and
 * sculpting the mesh with the M key. Splitting them means a keystroke no longer has to work out which
 * half it belonged to, and each window can show only the file it is editing. The other half is
 * anim_editor.c.
 *
 * Everything here compiles down to a `character.char`: part colours and shape variants go into a
 * HumanoidConfig, the config is built into a skinned mesh, and the mesh is what gets written. Which has
 * one consequence worth knowing -- the file records the rig, not the config, so opening a saved rig
 * shows a character you cannot re-tint without rebuilding it procedurally. The banner says so, because
 * the alternative is a mesh that silently changes under the cursor.
 *
 * Files are chosen with the normal Windows dialogs. PYRE_DATA still redirects the default for scripts
 * and headless runs; see asset_io.h.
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
#include "studio_host.h"
#include "pick_file.h"
#include "str_build.h"

typedef struct {
    HumanoidConfig cfg;
    Mannequin      body;
    char path[PYRE_PATH_MAX];     /* where this character was last read from or written to */
    int  dirty;                   /* on screen but not on disk */
    int  from_file;               /* the mesh came off disk, so it is not what cfg builds */
    int  warned_rebuild;          /* the notice about tinting shows once, not on every keypress */
    int  part;
    float cam_y, cam_dist, turntable_yaw;
    char banner[256];
    int  banner_frames;
} Editor;

static void say(Editor *e, const char *msg) {
    snprintf(e->banner, sizeof e->banner, "%s", msg);
    e->banner_frames = 90;
}

static const HumanoidConfig DEFAULT_CFG = {
    { 0, 0, 0, 0, 0, 0, 0, 4 },
    { 0, 0, 0, 0, 0, 0, 0, 0 },
    { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f }
};

/* Rebuild the mesh from the config as it stands. Everything the editor can change lives in cfg, so
   this is the only way the viewport shows an edit.

   The scale guard is not decoration. scale is a multiplier on every width and depth in the builder, so
   a config that was never filled in -- a struct that came out of static storage, where scale is 0.0 and
   not 1.0 -- produces a character with no thickness at all, which looks exactly like the model being
   destroyed. Costing one comparison per part to make that unrepresentable is cheap. */
static void rebuild(Editor *e) {
    for (int g = 0; g < GROUP_COUNT; g++)
        if (!(e->cfg.scale[g] > 0.0f)) e->cfg.scale[g] = 1.0f;
    humanoid_build_skinned(&e->body, (Vec3){0, 0, 0}, e->turntable_yaw, &e->cfg);
    e->from_file = 0;         /* what is on screen now is exactly what the config builds */
}

static void new_character(Editor *e) {
    e->cfg = DEFAULT_CFG;
    e->dirty = 0;
    e->warned_rebuild = 0;
    rebuild(e);
}

static void tint_notice(Editor *e) {
    if (e->from_file && !e->warned_rebuild) {
        e->warned_rebuild = 1;
        say(e, "A saved rig stores the mesh, not its settings - this rebuilds from the defaults.");
    }
}

static const char *RIG_FILTER = "pyreVR characters\0*.char\0All files\0*.*\0";

static void open_rig(Editor *e, HWND hwnd) {
    char chosen[PYRE_PATH_MAX], msg[PYRE_PATH_MAX + 64];
    snprintf(chosen, sizeof chosen, "%s", e->path);

    if (!pick_file_open(hwnd, "Open character", RIG_FILTER, chosen, sizeof chosen)) {
        if (pick_error()[0]) say(e, pick_error());    /* a cancel is not an error, so it stays quiet */
        return;
    }
    if (!load_character_txt(chosen, &e->body, (Vec3){0, 0, 0}, e->turntable_yaw)) {
        snprintf(msg, sizeof msg, "%s could not be read as a character", chosen);
        say(e, msg);
        return;
    }
    snprintf(e->path, sizeof e->path, "%s", chosen);
    e->dirty = 0;
    e->from_file = 1;
    e->warned_rebuild = 0;
    say(e, "Opened a saved rig. Colour and shape changes rebuild it procedurally from the defaults.");
}

static void save_rig(Editor *e, HWND hwnd, int ask_where) {
    char chosen[PYRE_PATH_MAX], msg[PYRE_PATH_MAX + 64];
    snprintf(chosen, sizeof chosen, "%s", e->path);

    if (ask_where || !e->path[0]) {
        if (!pick_file_save(hwnd, "Save character", RIG_FILTER, "char", chosen, sizeof chosen)) {
            if (pick_error()[0]) say(e, pick_error());
            return;
        }
    }
    if (!save_character_txt(chosen, &e->body)) {
        snprintf(msg, sizeof msg, "%s could not be written", chosen);
        say(e, msg);
        return;
    }
    snprintf(e->path, sizeof e->path, "%s", chosen);
    e->dirty = 0;
    say(e, "Saved the character.");
}

static void draw_hud(Editor *e, HDC dc) {
    char line[600], *p = line;

    p = put(p, "CHARACTER EDITOR   |   Part: [1-8] or [Tab]      [C] Colour      [V] Shape      [W/S] Zoom      [Left/Right] Turn      [Up/Down] Camera height");
    studio_text(dc, 18, 14, RGB(235, 242, 255), line);

    p = line;
    p = put(p, "File:  Ctrl+O Open    Ctrl+S Save    Ctrl+Shift+S Save As    File > New character    Esc Quit           ");
    p = puts_(p, "%s", e->path[0] ? e->path : "unsaved");
    p = put(p, e->dirty ? "  *unsaved changes" : "");
    studio_text(dc, 18, 34, RGB(150, 178, 212), line);

    p = line;
    p = puts_(p, "%s", HUMANOID_GROUP_NAMES[e->part]);
    p = put(p, "   shape ");
    p = puti(p, "%d", e->cfg.variant[e->part]);
    p = put(p, "   colour ");
    p = puti(p, "%d", e->cfg.color_idx[e->part]);
    studio_text(dc, 18, 54, RGB(190, 214, 244), line);

    if (e->banner_frames > 0) {
        e->banner_frames--;
        studio_text(dc, 18, 78, RGB(110, 245, 150), e->banner);
    }
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR cmd, int show) {
    (void)hPrev; (void)cmd; (void)show;

    static Editor e;                      /* a Mannequin is ~40 KB; not a stack candidate */
    e.part = GROUP_TORSO;
    e.cam_y = 1.38f;
    e.cam_dist = 3.75f;
    e.turntable_yaw = 0.55f;

    Studio s;
    if (!studio_open(&s, hInst, "Character Editor")) return 1;

    static const StudioMenuItem file_menu[] = {
        { STUDIO_CMD_OPEN,    "&Open character...\tCtrl+O" },
        { STUDIO_CMD_SAVE,    "&Save\tCtrl+S" },
        { STUDIO_CMD_SAVE_AS, "Save &as...\tCtrl+Shift+S" },
        STUDIO_SEP,
        { STUDIO_CMD_NEW,     "&New character" },
        STUDIO_SEP,
        { STUDIO_CMD_QUIT,    "&Quit\tEsc" },
        { 0, NULL }
    };
    studio_add_menu(&s, "&File", file_menu);

    /* Start from the file the name points at, so opening a project picks up where the last session
       left the rig rather than showing a default character that is about to be overwritten.

       cfg is seeded FIRST, on both paths. A saved rig stores the mesh and not the config that made it,
       so there is nothing to read the proportions back out of -- but the editor still has to own a
       config, because the first colour or shape key rebuilds the character from it. Left at what
       static storage gives you, scale would be 0.0 for every part and that rebuild would collapse the
       figure to a sheet instead of a body. */
    char seed[PYRE_PATH_MAX];
    e.cfg = DEFAULT_CFG;
    snprintf(e.path, sizeof e.path, "%s", asset_path(NULL, "character.char", seed, sizeof seed));
    if (e.path[0] && load_character_txt(e.path, &e.body, (Vec3){0,0,0}, e.turntable_yaw)) {
        e.from_file = 1;
        say(&e, "Opened a saved rig. Colour and shape changes rebuild it procedurally from the defaults.");
    } else {
        new_character(&e);
        say(&e, "New character. Edit a part, then Ctrl+S to write it out.");
    }

    KeyEdge k_part[8], k_tab, k_color, k_shape, k_esc, k_open, k_save;
    memset(k_part, 0, sizeof k_part);
    memset(&k_tab, 0, sizeof k_tab); memset(&k_color, 0, sizeof k_color);
    memset(&k_shape, 0, sizeof k_shape); memset(&k_esc, 0, sizeof k_esc);
    memset(&k_open, 0, sizeof k_open); memset(&k_save, 0, sizeof k_save);

    LARGE_INTEGER freq, frame_start, prev;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&prev);

    int frame = 0;
    MSG msg;

    while (1) {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) return 0;
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        QueryPerformanceCounter(&frame_start);

        if (key_pressed(&k_esc, VK_ESCAPE)) PostMessageA(s.hwnd, WM_CLOSE, 0, 0);

        /* A menu pick and its accelerator are the same command, so both funnel into one place. Each
           letter needs its own edge: one KeyEdge shared by 'O' and 'S' compares the second letter
           against the first letter's previous state, and one of them misfires every frame. */
        int command = studio_take_command();
        if (key_pressed(&k_open, 'O') && key_held(VK_CONTROL)) command = STUDIO_CMD_OPEN;
        if (key_pressed(&k_save, 'S') && key_held(VK_CONTROL)) command = key_held(VK_SHIFT) ? STUDIO_CMD_SAVE_AS : STUDIO_CMD_SAVE;

        switch (command) {
            case STUDIO_CMD_OPEN:    open_rig(&e, s.hwnd); k_open.was_down = 1; break;
            case STUDIO_CMD_SAVE:    save_rig(&e, s.hwnd, 0); k_save.was_down = 1; break;
            case STUDIO_CMD_SAVE_AS: save_rig(&e, s.hwnd, 1); k_save.was_down = 1; break;
            case STUDIO_CMD_NEW:     new_character(&e); say(&e, "New character."); break;
            case STUDIO_CMD_QUIT:    PostMessageA(s.hwnd, WM_CLOSE, 0, 0); break;
            default: break;
        }

        if (key_pressed(&k_tab, VK_TAB)) e.part = (e.part + 1) % GROUP_COUNT;
        for (int g = 0; g < GROUP_COUNT; g++)
            if (key_pressed(&k_part[g], '1' + g)) e.part = g;

        if (key_pressed(&k_color, 'C')) {
            tint_notice(&e);
            e.cfg.color_idx[e.part] = (e.cfg.color_idx[e.part] + 1) % HUMANOID_PALETTE_COUNT;
            e.dirty = 1;
            rebuild(&e);
        }
        if (key_pressed(&k_shape, 'V')) {
            int max_v = (e.part == GROUP_WEAPON) ? 4 : 3;
            tint_notice(&e);
            e.cfg.variant[e.part] = (e.cfg.variant[e.part] + 1) % max_v;
            e.dirty = 1;
            rebuild(&e);
        }

        /* Camera motion is driven by real elapsed time so it feels the same at any frame rate, and
           the dt cap is the stall guard: below 20 FPS the view falls behind the clock rather than
           teleporting the camera across the scene after a hitch. */
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        float dt = (float)(now.QuadPart - prev.QuadPart) / (float)freq.QuadPart;
        prev = now;
        if (dt > 0.05f) dt = 0.05f;

        if (key_held(VK_LEFT))   e.turntable_yaw -= 2.2f * dt;
        if (key_held(VK_RIGHT))  e.turntable_yaw += 2.2f * dt;
        if (key_held('W'))       e.cam_dist -= 2.5f * dt;
        if (key_held('S') && !key_held(VK_CONTROL)) e.cam_dist += 2.5f * dt;
        if (key_held(VK_UP))     e.cam_y += 1.5f * dt;
        if (key_held(VK_DOWN))   e.cam_y -= 1.5f * dt;
        if (e.cam_dist < 1.2f)   e.cam_dist = 1.2f;        /* closer than this is inside the figure */
        if (e.cam_dist > 12.0f)  e.cam_dist = 12.0f;
        if (e.cam_y < 0.1f)      e.cam_y = 0.1f;
        if (e.cam_y > 3.5f)      e.cam_y = 3.5f;

        /* The gizmos read the world positions FK writes, so it has to run - and after yaw, since the
           root rotation is part of those positions. Skipping it leaves every marker at the origin,
           which is how a hitbox ends up drawn as a lump in the middle of the floor. */
        e.body.yaw = e.turntable_yaw;
        mannequin_update_fk(&e.body);

        PvrCamera cam = studio_camera_at(e.cam_y, e.cam_dist);
        studio_stage(&cam);
        pvr_begin_frame();
        mannequin_draw(&e.body);
        studio_pedestal();
        studio_gizmos(&e.body, -1);        /* no bone marker here: the mesh is the subject */
        pvr_render_frame();

        studio_upload(&s);
        draw_hud(&e, studio_hud(&s));
        studio_present(&s);

        if ((++frame & 7) == 0) {
            char *p = s.title;
            p = put(p, "Character Editor | ");
            p = puts_(p, "%s", e.path[0] ? e.path : "unsaved");
            p = put(p, e.dirty ? " *" : "");
            studio_show_title(&s);
        }

        studio_pace(frame_start, freq);
    }
}
