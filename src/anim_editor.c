/* anim_editor.c -- the keyframes: poses, timing, easing and hitboxes.
 *
 * Half of what used to be one program called char_editor, which switched between this and sculpting
 * the mesh with the M key. Split apart, the window can say one true thing in its title bar: the clip
 * it is showing is the clip it will save.
 *
 * This editor needs two files. The clip is its document. The rig is a reference it poses against, and
 * it matters more than it sounds: joint limits come from the rig, and posing against default limits
 * rather than the ones authored in the rig produces angles the game will silently clamp later. Both
 * are picked with the normal Windows dialogs, under File.
 *
 *   bin/anim_editor.exe                 default rig and clip
 *   bin/anim_editor.exe hero.char       pose against that rig
 *   bin/anim_editor.exe hero.char walk.anim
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

enum { EASE_LINEAR = 0, EASE_ACCEL = 1, EASE_DECEL = 2, EASE_SMOOTH = 3, EASE_COUNT };
static const char *EASE_NAMES[EASE_COUNT] = { "LINEAR", "ACCEL(t^2)", "DECEL", "SMOOTH" };
static const char *ROLE_NAMES[3] = { "NONE", "HURTBOX", "HITBOX(ATK)" };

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

    /* Interpolation is a pure lerp and knows nothing about anatomy. Clamp last, so playing a
       hand-authored or loaded clip can never take a joint past the stop the rig says it has. */
    mannequin_clamp_pose(m);
}

static void snapshot_live_pose(const Mannequin *m, KeyframePose *out) {
    out->root_offset = m->pose_root_offset;
    for (int i = 0; i < m->bone_count; i++) out->rot[i] = m->pose_rot[i];
}

static void init_neutral_key(TimelineKey *k, const Mannequin *ref) {
    memset(k, 0, sizeof *k);
    k->duration    = 0.20f;
    k->accel_curve = EASE_SMOOTH;
    k->cancellable = 1;
    for (int i = 0; i < MANNEQUIN_MAX_BONES; i++) k->bone_roles[i] = ref->bones[i].default_role;
}

typedef struct {
    Mannequin   body;
    TimelineKey keys[MAX_TIMELINE_KEYS];
    int key_count, key_limit, active_key;
    int playing, play_seg;
    float play_seg_timer;
    int   cancel_active;
    float cancel_timer;
    KeyframePose cancel_snapshot;

    char rig_path[PYRE_PATH_MAX], clip_path[PYRE_PATH_MAX];
    int  dirty;
    int  bone;                      /* which bone the rotate keys move */
    float cam_y, cam_dist, turntable_yaw;
    char banner[256];
    int  banner_frames;
} Clip;

static void say(Clip *c, const char *msg) {
    snprintf(c->banner, sizeof c->banner, "%s", msg);
    c->banner_frames = 90;
}

/* Each dialog offers the extension of what it actually handles: a clip is a .anim, a rig a .char. */
static const char *CLIP_FILTER = "pyreVR animation clips\0*.anim\0All files\0*.*\0";
static const char *RIG_FILTER  = "pyreVR character rigs\0*.char\0All files\0*.*\0";

static void open_clip(Clip *c, HWND hwnd) {
    char chosen[PYRE_PATH_MAX], msg[PYRE_PATH_MAX + 96];
    snprintf(chosen, sizeof chosen, "%s", c->clip_path);

    if (!pick_file_open(hwnd, "Open animation clip", CLIP_FILTER, chosen, sizeof chosen)) {
        if (pick_error()[0]) say(c, pick_error());
        return;
    }
    /* Reading is clamped to the visible track, so a 16-key clip opened in 8-slot mode keeps its first
       8 instead of overflowing the panel into slots the editor cannot draw. */
    int n = 0;
    if (!load_timeline_txt_n(chosen, c->keys, &n, c->key_limit)) {
        /* An empty clip and a missing file both fail the load but need different fixes, and "not
           found" sends you looking in the wrong place. Quote the path actually tried. */
        int present = timeline_txt_key_count(chosen);
        if (present == 0) snprintf(msg, sizeof msg, "%s exists but has no keyframe lines", chosen);
        else              snprintf(msg, sizeof msg, "%s could not be read as a clip", chosen);
        say(c, msg);
        return;
    }
    snprintf(c->clip_path, sizeof c->clip_path, "%s", chosen);
    c->key_count = n;
    c->active_key = 0;
    c->playing = 0;
    c->play_seg = 0;
    c->play_seg_timer = 0.0f;
    c->cancel_active = 0;
    c->dirty = 0;

    int file_keys = timeline_txt_key_count(chosen);
    if (file_keys > c->key_limit)
        say(c, "Opened the clip. Showing the first keys - File, Open Character or press R for 16 slots.");
    else
        say(c, "Opened the clip.");
}

static void save_clip(Clip *c, HWND hwnd, int ask_where) {
    char chosen[PYRE_PATH_MAX], msg[PYRE_PATH_MAX + 64];
    snprintf(chosen, sizeof chosen, "%s", c->clip_path);

    if (ask_where || !c->clip_path[0]) {
        if (!pick_file_save(hwnd, "Save animation clip", CLIP_FILTER, "anim", chosen, sizeof chosen)) {
            if (pick_error()[0]) say(c, pick_error());
            return;
        }
    }
    if (!save_timeline_txt(chosen, c->keys, c->key_count)) {
        snprintf(msg, sizeof msg, "%s could not be written", chosen);
        say(c, msg);
        return;
    }
    snprintf(c->clip_path, sizeof c->clip_path, "%s", chosen);
    c->dirty = 0;
    say(c, "Saved the clip.");
}

static void open_rig(Clip *c, HWND hwnd) {
    char chosen[PYRE_PATH_MAX], msg[PYRE_PATH_MAX + 64];
    snprintf(chosen, sizeof chosen, "%s", c->rig_path);

    if (!pick_file_open(hwnd, "Open character to pose against", RIG_FILTER, chosen, sizeof chosen)) {
        if (pick_error()[0]) say(c, pick_error());
        return;
    }
    if (!load_character_txt(chosen, &c->body, (Vec3){0, 0, 0}, c->turntable_yaw)) {
        snprintf(msg, sizeof msg, "%s could not be read as a character", chosen);
        say(c, msg);
        return;
    }
    snprintf(c->rig_path, sizeof c->rig_path, "%s", chosen);
    say(c, "Now posing against that rig and its joint limits.");
}

static void draw_timeline_panel(Clip *c, HDC dc) {
    int bar_x = 18, bar_y = PVR_HEIGHT - 138, bar_w = PVR_WIDTH - 36, bar_h = 122;

    HBRUSH bg = CreateSolidBrush(RGB(14, 19, 28));
    RECT panel = { bar_x, bar_y, bar_x + bar_w, bar_y + bar_h };
    FillRect(dc, &panel, bg);
    DeleteObject(bg);

    HPEN border = CreatePen(PS_SOLID, 1, RGB(65, 88, 120));
    HGDIOBJ old = SelectObject(dc, border);

    float total = 0.0f;
    for (int i = 0; i < c->key_count; i++) total += c->keys[i].duration;
    if (total < 0.01f) total = 1.0f;

    int track_x = bar_x + 175, track_w = bar_w - 190, cur_x = track_x;

    char lbl[160], *p = lbl;
    p = put(p, c->playing ? "TIMELINE (PLAYING " : "TIMELINE (PAUSED - EDIT)");
    if (c->playing) p = puti(p, "%d FPS)", PVR_TARGET_FPS);
    studio_text(dc, bar_x + 10, bar_y + 8, RGB(190, 210, 240), lbl);

    studio_text(dc, bar_x + 10, bar_y + 52, RGB(190, 210, 240), HUMANOID_BONE_NAMES[c->bone]);

    int role = c->keys[c->active_key].bone_roles[c->bone];
    p = lbl;
    p = put(p, "Hitbox [F]: ");
    p = put(p, ROLE_NAMES[role]);
    studio_text(dc, bar_x + 10, bar_y + 74,
                role == BONE_COLLIDE_HITBOX ? RGB(255, 100, 100) : RGB(130, 220, 180), lbl);

    /* The live angle, not the stored one: it is what the clamp allowed, which is the number worth
       reading when a limb refuses to go further. */
    const Vec3 *br = &c->body.pose_rot[c->bone];
    p = lbl;
    p = puti(p, "X %d", (int)(br->x * 100.0f));
    p = puti(p, "  Y %d", (int)(br->y * 100.0f));
    p = puti(p, "  Z %d", (int)(br->z * 100.0f));
    studio_text(dc, bar_x + 10, bar_y + 96, RGB(165, 185, 210), lbl);

    for (int i = 0; i < c->key_count; i++) {
        int seg_w = (int)((c->keys[i].duration / total) * (float)track_w);
        if (seg_w < 44) seg_w = 44;
        if (i == c->key_count - 1) seg_w = (track_x + track_w) - cur_x;

        COLORREF seg = c->keys[i].cancellable ? RGB(24, 58, 52) : RGB(78, 32, 36);
        if (!c->playing && i == c->active_key) seg = RGB(45, 78, 125);

        HBRUSH sb = CreateSolidBrush(seg);
        RECT sr = { cur_x + 1, bar_y + 6, cur_x + seg_w - 1, bar_y + 48 };
        FillRect(dc, &sr, sb);
        DeleteObject(sb);

        HPEN curve = CreatePen(PS_SOLID, 2, RGB(245, 200, 80));
        SelectObject(dc, curve);
        for (int step = 0; step <= 12; step++) {
            float u = (float)step / 12.0f;
            int px = cur_x + 4 + (int)(u * (float)(seg_w - 8));
            int py = (bar_y + 44) - (int)(eval_ease(u, c->keys[i].accel_curve) * 18.0f);
            if (step == 0) MoveToEx(dc, px, py, NULL);
            else           LineTo(dc, px, py);
        }
        SelectObject(dc, border);
        DeleteObject(curve);

        /* Labels must not spill into the neighbouring cell. The curve is already plotted above and
           cancellable-ness is the segment's colour, so the compact form loses nothing but the exact
           duration once the track is 16 slots wide. */
        p = lbl;
        p = puti(p, "K%d", i + 1);
        if (seg_w > 150) {
            p = put_ms(p, " %dms", c->keys[i].duration);
            p = put(p, " ");
            p = put(p, EASE_NAMES[c->keys[i].accel_curve]);
        }
        if (seg_w > 74) p = put(p, c->keys[i].cancellable ? " [CAN]" : " [LOCK]");
        studio_text(dc, cur_x + 5, bar_y + 8, RGB(235, 242, 255), lbl);

        int atk = 0;
        for (int b = 0; b < 16; b++) if (c->keys[i].bone_roles[b] == BONE_COLLIDE_HITBOX) atk++;
        if (atk > 0) {
            p = lbl;
            p = put(p, seg_w > 120 ? "ATK BONES: " : "");
            p = puti(p, "%d", atk);
            studio_text(dc, cur_x + 6, bar_y + 62, RGB(255, 110, 110), lbl);
        }

        if (c->playing && i == c->play_seg) {
            int head_x = cur_x + (int)((c->play_seg_timer /
                (c->keys[i].duration > 0.001f ? c->keys[i].duration : 1.0f)) * (float)seg_w);
            HPEN pp = CreatePen(PS_SOLID, 2, c->cancel_active ? RGB(90, 200, 255) : RGB(255, 255, 255));
            SelectObject(dc, pp);
            MoveToEx(dc, head_x, bar_y + 2, NULL);
            LineTo(dc, head_x, bar_y + bar_h - 4);
            SelectObject(dc, border);
            DeleteObject(pp);
        }
        cur_x += seg_w;
    }

    SelectObject(dc, old);
    DeleteObject(border);
}

static void draw_hud(Clip *c, HDC dc) {
    char line[700], *p = line;

    p = put(p, "ANIMATION EDITOR   |   [Space] Play / Pause      [Z] Previous key      [X] Next key (adds one)      [Backspace] Remove key      [R] 8 / 16 slots");
    studio_text(dc, 18, 14, RGB(235, 242, 255), line);

    p = line;
    p = put(p, "Bone: [Tab] cycle      Pose: [W/S] [A/D] [Q/E] rotate      Root: [I/K] [J/L] [U/H] move      [G] Ease      [T] Cancellable      [F] Hitbox role      [[ / ]] Key length      [B] Feint");
    studio_text(dc, 18, 34, RGB(190, 214, 244), line);

    p = line;
    p = put(p, "File:  Ctrl+O Open clip    Ctrl+S Save    Ctrl+Shift+S Save As    File > Open character to pose against    Esc Quit");
    studio_text(dc, 18, 54, RGB(150, 178, 212), line);

    p = line;
    p = putii(p, "K%d of %d", c->active_key + 1, c->key_count);
    p = puti(p, " (%d slots)   ", c->key_limit);
    p = puts_(p, "%s", c->clip_path[0] ? c->clip_path : "unsaved");
    p = put(p, c->dirty ? "  *unsaved" : "");
    p = put(p, "     posed against ");
    p = puts_(p, "%s", c->rig_path[0] ? c->rig_path : "the built-in mesh");
    studio_text(dc, 18, 78, RGB(140, 165, 200), line);

    if (c->banner_frames > 0) {
        c->banner_frames--;
        studio_text(dc, 18, 102, RGB(110, 245, 150), c->banner);
    }
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR cmd, int show) {
    (void)hPrev; (void)show;

    static Clip c;                        /* a Mannequin is ~40 KB; not a stack candidate */
    c.key_limit = 8;
    c.key_count = 1;
    c.bone = B_L_SH;
    c.cam_y = 1.38f;
    c.cam_dist = 3.75f;
    c.turntable_yaw = 0.55f;

    Studio s;
    if (!studio_open(&s, hInst, "Animation Editor")) return 1;

    static const StudioMenuItem file_menu[] = {
        { STUDIO_CMD_OPEN,    "&Open clip...\tCtrl+O" },
        { STUDIO_CMD_SAVE,    "&Save clip\tCtrl+S" },
        { STUDIO_CMD_SAVE_AS, "Save clip &as...\tCtrl+Shift+S" },
        STUDIO_SEP,
        { STUDIO_CMD_OPEN_2,  "Open &character to pose against..." },
        STUDIO_SEP,
        { STUDIO_CMD_QUIT,    "&Quit\tEsc" },
        { 0, NULL }
    };
    studio_add_menu(&s, "&File", file_menu);

    /* A command line of "rig.char [clip.anim]" seeds both files; the dialogs replace either afterwards. */
    char seed[PYRE_PATH_MAX], seed2[PYRE_PATH_MAX];
    snprintf(c.rig_path, sizeof c.rig_path, "%s", asset_path(NULL, "character.char", seed, sizeof seed));
    snprintf(c.clip_path, sizeof c.clip_path, "%s", asset_path(NULL, "anim_clip.anim", seed2, sizeof seed2));

    int rig_loaded = load_character_txt(c.rig_path, &c.body, (Vec3){0, 0, 0}, c.turntable_yaw);
    if (!rig_loaded) {
        HumanoidConfig cfg = {
            { 7, 1, 1, 7, 3, 2, 5, 0 },
            { 0, 0, 0, 0, 0, 0, 0, 0 },
            { 1, 1, 1, 1, 1, 1, 1, 1 }
        };
        humanoid_build_skinned(&c.body, (Vec3){0, 0, 0}, c.turntable_yaw, &cfg);
        c.rig_path[0] = 0;
    }

    int clip_n = 0;
    if (load_timeline_txt_n(c.clip_path, c.keys, &clip_n, c.key_limit)) {
        c.key_count = clip_n;
    } else {
        init_neutral_key(&c.keys[0], &c.body);
        c.clip_path[0] = 0;
        say(&c, "New clip. Pose K1, then Ctrl+S to write it out.");
    }
    if (!rig_loaded && c.clip_path[0]) say(&c, "No rig found - posing against the built-in mesh and its default limits.");

    KeyEdge k_esc, k_open, k_save, k_tab, k_sp, k_z, k_x, k_del, k_slot, k_lbr, k_rbr, k_g, k_t, k_n, k_y, k_f, k_b;
    memset(&k_esc, 0, sizeof k_esc); memset(&k_open, 0, sizeof k_open); memset(&k_save, 0, sizeof k_save);
    memset(&k_tab, 0, sizeof k_tab); memset(&k_sp, 0, sizeof k_sp);
    memset(&k_z, 0, sizeof k_z); memset(&k_x, 0, sizeof k_x); memset(&k_del, 0, sizeof k_del);
    memset(&k_slot, 0, sizeof k_slot); memset(&k_lbr, 0, sizeof k_lbr); memset(&k_rbr, 0, sizeof k_rbr);
    memset(&k_g, 0, sizeof k_g); memset(&k_t, 0, sizeof k_t); memset(&k_n, 0, sizeof k_n);
    memset(&k_y, 0, sizeof k_y); memset(&k_f, 0, sizeof k_f); memset(&k_b, 0, sizeof k_b);

    LARGE_INTEGER freq, frame_start, prev;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&prev);

    int preset = 0, frame = 0;
    MSG msg;

    while (1) {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) return 0;
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        QueryPerformanceCounter(&frame_start);

        if (key_pressed(&k_esc, VK_ESCAPE)) PostMessageA(s.hwnd, WM_CLOSE, 0, 0);

        int command = studio_take_command();
        if (key_pressed(&k_open, 'O') && key_held(VK_CONTROL)) command = STUDIO_CMD_OPEN;
        if (key_pressed(&k_save, 'S') && key_held(VK_CONTROL)) command = key_held(VK_SHIFT) ? STUDIO_CMD_SAVE_AS : STUDIO_CMD_SAVE;

        switch (command) {
            case STUDIO_CMD_OPEN:    open_clip(&c, s.hwnd); k_open.was_down = 1; break;
            case STUDIO_CMD_OPEN_2:  open_rig(&c, s.hwnd); break;
            case STUDIO_CMD_SAVE:    save_clip(&c, s.hwnd, 0); k_save.was_down = 1; break;
            case STUDIO_CMD_SAVE_AS: save_clip(&c, s.hwnd, 1); k_save.was_down = 1; break;
            case STUDIO_CMD_QUIT:    PostMessageA(s.hwnd, WM_CLOSE, 0, 0); break;
            default: break;
        }

        if (key_pressed(&k_sp, VK_SPACE)) {
            c.playing = !c.playing;
            c.cancel_active = 0;
            if (c.playing) { c.play_seg = c.active_key; c.play_seg_timer = 0.0f; }
        }
        if (key_pressed(&k_tab, VK_TAB)) c.bone = (c.bone + 1) % MANNEQUIN_MAX_BONES;

        if (key_pressed(&k_z, 'Z')) { c.playing = 0; c.active_key = (c.active_key + c.key_count - 1) % c.key_count; }
        if (key_pressed(&k_x, 'X')) {
            c.playing = 0;
            if (c.active_key + 1 < c.key_count) {
                c.active_key++;
            } else if (c.key_count < c.key_limit) {
                c.keys[c.key_count] = c.keys[c.active_key];
                c.active_key = c.key_count++;
                c.dirty = 1;
                say(&c, "Cloned the pose into a new keyframe.");
            } else {
                say(&c, c.key_limit == 8 ? "Track full - File shows 16 slots, or press R"
                                         : "Track full at the 16-key maximum");
            }
        }
        if (key_pressed(&k_del, VK_BACK) && c.key_count > 1) {
            c.playing = 0;
            for (int k = c.active_key; k < c.key_count - 1; k++) c.keys[k] = c.keys[k + 1];
            c.key_count--;
            if (c.active_key >= c.key_count) c.active_key = c.key_count - 1;
            c.dirty = 1;
            say(&c, "Removed the keyframe.");
        }

        /* R toggles the track between 8 and 16 slots. Shrinking clamps it, so it reports which
           keyframes it had to drop instead of destroying poses in silence. */
        if (key_pressed(&k_slot, 'R')) {
            c.playing = 0;
            c.cancel_active = 0;
            c.key_limit = (c.key_limit == 8) ? 16 : 8;
            int dropped = c.key_count - c.key_limit;
            if (dropped > 0) c.key_count = c.key_limit;
            if (c.active_key >= c.key_count) c.active_key = c.key_count - 1;
            if (c.play_seg >= c.key_count) { c.play_seg = 0; c.play_seg_timer = 0.0f; }
            char m[96];
            if (dropped > 0) {
                char *q = m;
                q = putii(q, "%d-SLOT track: dropped the last %d key(s) to fit", c.key_limit, dropped);
                say(&c, m);
            } else {
                char *q = m;
                q = puti(q, "%d-SLOT track (", c.key_limit);
                q = putii(q, "%d of %d used)", c.key_count, c.key_limit);
                say(&c, m);
            }
        }

        if (key_pressed(&k_n, 'N')) {
            c.playing = 0;
            init_neutral_key(&c.keys[c.active_key], &c.body);
            c.dirty = 1;
            say(&c, "Reset the keyframe to a neutral standing pose.");
        }
        if (key_pressed(&k_y, 'Y')) {
            c.playing = 0;
            preset = (preset + 1) % 5;
            init_neutral_key(&c.keys[c.active_key], &c.body);
            const char *name = "Neutral standing";
            if (preset == 1) { c.keys[c.active_key].pose = POSE_IDLE; name = "Fighting idle"; }
            if (preset == 2) { c.keys[c.active_key].pose = POSE_JAB;
                               c.keys[c.active_key].bone_roles[B_L_HAND] = BONE_COLLIDE_HITBOX;
                               name = "Straight jab (left hand is a hitbox)"; }
            if (preset == 3) { c.keys[c.active_key].pose = POSE_KICK;
                               c.keys[c.active_key].bone_roles[B_L_FOOT] = BONE_COLLIDE_HITBOX;
                               name = "High kick (left foot is a hitbox)"; }
            if (preset == 4) { c.keys[c.active_key].pose = POSE_BLOCK; name = "Guard block"; }
            c.dirty = 1;
            say(&c, name);
        }
        if (key_pressed(&k_f, 'F')) {
            c.playing = 0;
            c.keys[c.active_key].bone_roles[c.bone] =
                (c.keys[c.active_key].bone_roles[c.bone] + 1) % 3;
            c.dirty = 1;
        }
        if (key_pressed(&k_g, 'G')) {
            c.keys[c.active_key].accel_curve = (c.keys[c.active_key].accel_curve + 1) % EASE_COUNT;
            c.dirty = 1;
        }
        if (key_pressed(&k_t, 'T')) { c.keys[c.active_key].cancellable = !c.keys[c.active_key].cancellable; c.dirty = 1; }

        /* One press = one tick at the pacing rate, floor two ticks. Every reachable duration is then a
           whole number of frames and lands exactly on a rendered tick. */
        if (key_pressed(&k_lbr, VK_OEM_4)) {
            c.keys[c.active_key].duration -= 1.0f / (float)PVR_TARGET_FPS;
            if (c.keys[c.active_key].duration < 2.0f / (float)PVR_TARGET_FPS)
                c.keys[c.active_key].duration = 2.0f / (float)PVR_TARGET_FPS;
            c.dirty = 1;
        }
        if (key_pressed(&k_rbr, VK_OEM_6)) {
            c.keys[c.active_key].duration += 1.0f / (float)PVR_TARGET_FPS;
            if (c.keys[c.active_key].duration > 1.00f) c.keys[c.active_key].duration = 1.00f;
            c.dirty = 1;
        }

        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        float dt = (float)(now.QuadPart - prev.QuadPart) / (float)freq.QuadPart;
        prev = now;
        if (dt > 0.05f) dt = 0.05f;

        if (key_held(VK_LEFT))   c.turntable_yaw -= 2.2f * dt;
        if (key_held(VK_RIGHT))  c.turntable_yaw += 2.2f * dt;
        if (key_held(VK_UP))     c.cam_y += 1.5f * dt;
        if (key_held(VK_DOWN))   c.cam_y -= 1.5f * dt;
        if (c.cam_y < 0.1f) c.cam_y = 0.1f;
        if (c.cam_y > 3.5f) c.cam_y = 3.5f;

        /* Rotation is round-tripped through the rig so the anatomical limits bite while posing: apply
           clamps, and the clamped angle is written back, so holding a key parks the limb on its stop
           and what the viewport shows is what gets saved. */
        int rotated = 0;
        float spd = 1.8f * dt;
        Vec3 *rot = &c.keys[c.active_key].pose.rot[c.bone];
        if (key_held('W')) { rot->x -= spd; rotated = 1; }
        if (key_held('S') && !key_held(VK_CONTROL)) { rot->x += spd; rotated = 1; }
        if (key_held('A')) { rot->y -= spd; rotated = 1; }
        if (key_held('D')) { rot->y += spd; rotated = 1; }
        if (key_held('Q')) { rot->z -= spd; rotated = 1; }
        if (key_held('E')) { rot->z += spd; rotated = 1; }
        if (rotated) {
            mannequin_apply_pose(&c.body, &c.keys[c.active_key].pose);
            c.keys[c.active_key].pose.rot[c.bone] = c.body.pose_rot[c.bone];
            c.playing = 0;
            c.dirty = 1;
        }

        Vec3 *root = &c.keys[c.active_key].pose.root_offset;
        float mov = 0.8f * dt;
        int moved = 0;
        if (key_held('I')) { root->z += mov; moved = 1; }
        if (key_held('K')) { root->z -= mov; moved = 1; }
        if (key_held('J')) { root->x -= mov; moved = 1; }
        if (key_held('L')) { root->x += mov; moved = 1; }
        if (key_held('U')) { root->y += mov; moved = 1; }
        if (key_held('H')) { root->y -= mov; moved = 1; }
        if (moved) { c.playing = 0; c.dirty = 1; }

        if (key_pressed(&k_b, 'B') && c.playing) {
            if (c.keys[c.play_seg].cancellable) {
                snapshot_live_pose(&c.body, &c.cancel_snapshot);
                c.cancel_active = 1;
                c.cancel_timer = 0.0f;
                say(&c, "Feint cancelled - blending back to K1.");
            } else {
                say(&c, "Committed - a LOCK frame cannot be cancelled.");
            }
        }

        if (c.cancel_active) {
            c.cancel_timer += dt;
            float ct = c.cancel_timer / 0.14f;
            if (ct >= 1.0f) {
                c.cancel_active = 0;
                c.play_seg = 0;
                c.play_seg_timer = 0.0f;
                apply_timeline_interp(&c.body, &c.keys[0], &c.keys[0], 0.0f);
            } else {
                mannequin_blend_pose(&c.body, &c.cancel_snapshot, &c.keys[0].pose, ct);
            }
        } else if (c.playing && c.key_count > 1) {
            c.play_seg_timer += dt;
            /* A duration of 0.000 is legal in the file and stored verbatim. Left unbounded this loop
               never ends, because play_seg wraps instead of advancing and so can never satisfy the
               condition. One frame of dt cannot honestly span more than one lap, so bounding the walk
               to a lap is enough. */
            int guard = c.key_count + 1;
            while (c.play_seg_timer >= c.keys[c.play_seg].duration && guard-- > 0) {
                c.play_seg_timer -= c.keys[c.play_seg].duration;
                c.play_seg = (c.play_seg + 1) % c.key_count;
            }
            int next = (c.play_seg + 1) % c.key_count;
            float dur = c.keys[c.play_seg].duration;
            float t = (dur > 0.001f) ? c.play_seg_timer / dur : 1.0f;
            if (t > 1.0f) t = 1.0f;
            apply_timeline_interp(&c.body, &c.keys[c.play_seg], &c.keys[next], t);
        } else {
            apply_timeline_interp(&c.body, &c.keys[c.active_key], &c.keys[c.active_key], 0.0f);
        }

        mannequin_update_fk(&c.body);
        c.body.yaw = c.turntable_yaw;

        PvrCamera cam = studio_camera_at(c.cam_y, c.cam_dist);
        studio_stage(&cam);
        pvr_begin_frame();
        mannequin_draw(&c.body);
        studio_gizmos(&c.body, c.bone);
        studio_pedestal();
        pvr_render_frame();

        studio_upload(&s);
        draw_hud(&c, studio_hud(&s));
        draw_timeline_panel(&c, studio_hud(&s));
        studio_present(&s);

        if ((++frame & 7) == 0) {
            char *p = s.title;
            p = put(p, "Animation Editor | ");
            p = puts_(p, "%s", c.clip_path[0] ? c.clip_path : "unsaved");
            p = put(p, c.dirty ? " *" : "");
            p = put(p, " | ");
            p = puti(p, "%d keys", c.key_count);
            studio_show_title(&s);
        }

        studio_pace(frame_start, freq);
    }
}
