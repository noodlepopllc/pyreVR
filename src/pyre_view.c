/* pyre_view.c -- the previewer: a .pyre in, a window and a sound card out.
 *
 * The third host for one language. `pyre_run` is a console, and it is the reason `render` hands its
 * pixels to the host instead of writing a file itself: the README says the same script must work
 * under a host that writes PNGs, blits to a window, or compares frames against a golden image. This
 * is the blitting host, so that claim is a thing you can run rather than a sentence.
 *
 *   bin/pyre_view.exe                          play scene.pyre
 *   bin/pyre_view.exe showcase.pyre            play that instead
 *   bin/pyre_view.exe jingle.pyre              play a tune that has no frames in it
 *   bin/pyre_view.exe town.txt                 build a town and look at what it rendered
 *   bin/pyre_view.exe --quiet show.pyre        no sound card, for a machine with none
 *
 * Space replays, Escape quits, M mutes, File>Open loads another script.
 *
 * WHY THIS CLOCK IS NOT THE RUNNER'S. pyre_run steps a scene a fixed 33 ms per frame, because the
 * frames it writes must not depend on how busy the machine is -- that is what makes a fingerprint a
 * fingerprint, and it is the right choice for a test. It is the wrong one for a person: 191 fixed
 * steps finish in 3.4 seconds on this machine, so a six-second show arrives in three and every
 * sound cue lands before the picture it belongs to. So the player advances by ELAPSED REAL TIME and
 * draws whichever frame the moment happens to be. What fires, when, and what each cue does is the
 * same in both hosts -- the one thing a slow machine can change here is how many of the frames in
 * between reach the screen. Same division as every other output: the script says what happens, the
 * host decides what it costs to watch.
 *
 * The other half of the point: nothing here is a scene's equal. A script that only builds geometry
 * has its `render` frames blitted as they are produced, by the same sink the console attaches a BMP
 * writer to; a script that only writes a tune gets an audition, scores laid end to end with the
 * same seam `--wav` uses. So there is no script this window cannot be told to run.
 */

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "studio_host.h"          /* the window, the back buffer, the pacer, the HUD text */
#include "str_build.h"            /* tcc's printf trap: one value per format call */
#include "pick_file.h"
#include "pyre_docs.h"
#include "pyre_play.h"
#include "pyre_words_world.h"
#include "pyre_words_audio.h"
#include "pyre_words_file.h"
#include "pyre_words_scene.h"
#include "asset_io.h"
#include "mannequin.h"
#include "humanoid_data.h"

#define VIEW_CMD_OPEN    10
#define VIEW_CMD_REPLAY  11
#define BANK_DIR         "scratch/pyre_sfx"
#define SCORE_SEAM_MS    50       /* the same gap --wav lays between the scores of a bank */

static PyreWorld  pw;                 /* the level the world words edit */
static PyreScores ps;                 /* the score list the audio words build */
static PyreScene  pscene;             /* the cue sheet */
static PyreVm     vm;                 /* one machine, for as long as the window is up */
static Studio     view;

static Mannequin    doc_char;
static TimelineKey  doc_clip[MAX_TIMELINE_KEYS];
static int          doc_clip_len;

static PyreBank bank;
static int muted;

enum { MODE_BUILD = 0, MODE_SCENE, MODE_SCORES };
static int mode;
static char script_path[PYRE_PATH_MAX];
static char script_name[64];
static int  end_ms;               /* when the show is over; after it the last frame simply stays */
static int  cues_total;
static int  frames_seen;

/* A score with no cue sheet is an audition: the scores laid end to end, which is what --wav does
   with them. The times are computed once, from the same sums `score-ms` reports. */
static struct { int at, score; } aud[PYRE_SCORES_MAX];
static int aud_n, aud_next;

/* What the script did ABOVE the blocks -- which no cue will ever do again. Replaying is not
   re-running the script: a `group` twice is twelve templates, `score-next` twice doubles the bank,
   and the cue sheet would double with them. So the setup is snapshotted once and restored. */
static struct {
    int   fired[SCENE_MAX_ENTITIES];
    int   inst_count;
    int   img_count;
    int   layer[2];
    float cam[5];
} setup;

/* ---------------- the host's idea of a frame ----------------------------------------------

   The runner attaches a BMP writer to this slot and --hash attaches a checksum reader. Here it
   goes to the screen, which is the case the rule was written for: a build script's `render` words
   produced pixels for a file, and they are the same pixels, so what is in the window and what is
   in the file cannot disagree. */
static int view_frame(const uint32_t *pixels, int w, int h, int index, void *user) {
    (void)index; (void)user;
    if (w != PVR_WIDTH || h != PVR_HEIGHT) return 1;     /* a frame this window has no size for */
    memcpy(view.bits, pixels, (size_t)w * h * sizeof(uint32_t));
    frames_seen++;
    MSG m;
    while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) { TranslateMessage(&m); DispatchMessageA(&m); }
    studio_present(&view);           /* one blit, after the pixels are in and before anything else */
    return 1;
}

static void view_sound(PyreVm *v, int score, int now_ms, void *user) {
    (void)v; (void)now_ms; (void)user;
    if (!muted) pyre_bank_play(&bank, score);
}

static const char *base_name(const char *p) {
    const char *slash = strrchr(p, '/');
    const char *bs    = strrchr(p, '\\');
    if (bs && (!slash || bs > slash)) slash = bs;
    return slash ? slash + 1 : p;
}

/* Read and run a script, and work out what kind of show it is. Registration resets the machine,
   the level and the bank -- but not the cue sheet, so that is cleared by hand: a second script
   must not inherit the first one's cues. */
static int load_script(const char *path, char *err, size_t cap) {
    memset(&pscene, 0, sizeof pscene);
    pyre_docs_bind(&pw, &doc_char, doc_clip, &doc_clip_len);
    PyreFiles docs = pyre_docs_files();

    py_reg_world(&vm, &pw);
    py_reg_audio(&vm, &ps);
    py_reg_files(&vm, &docs);
    py_reg_scene(&vm, &pscene, &pw, &ps);
    pscene.on_sound = view_sound;
    pscene.sound_user = NULL;

    /* The runner's default orbit: a build script that never says where the camera is should frame
       the same thing here that it does there, because a frame with no camera is silently empty. */
    PvrCamera cam = { -18.0f, 12.0f, -26.0f, 0.6f, 0.2f };
    pvr_set_camera(&cam);

    pw.on_frame = view_frame;
    pw.frame_user = NULL;
    frames_seen = 0;

    snprintf(script_path, sizeof script_path, "%s", path);
    snprintf(script_name, sizeof script_name, "%s", base_name(path));

    if (!py_run_file(&vm, path)) {
        snprintf(err, cap, "%s", vm.error[0] ? vm.error : "the script failed");
        return 0;
    }
    if (vm.failed) { snprintf(err, cap, "%s", vm.error); return 0; }

    if (pscene.cue_count > 0) {
        mode = MODE_SCENE;
        cues_total = pscene.cue_count;
        end_ms = pscene.cues[pscene.cue_count - 1].t + 1000;   /* the runner's tail, so a sting that
                                                                  starts on the last cue keeps it */
    } else {
        int t = 0;
        aud_n = aud_next = 0;
        for (int s = 0; s < ps.count; s++) {
            if (!ps.score[s].count) continue;
            aud[aud_n].at = t;
            aud[aud_n].score = s;
            aud_n++;
            t += (int)pyre_score_end_ms(&ps.score[s]) + SCORE_SEAM_MS;
        }
        cues_total = 0;
        end_ms = t;
        mode = aud_n ? MODE_SCORES : MODE_BUILD;
    }

    if (!muted) pyre_bank_open(&bank, BANK_DIR, &ps);

    for (int i = 0; i < SCENE_MAX_ENTITIES; i++) setup.fired[i] = pscene.ent[i].fired;
    setup.inst_count = pw.props.inst_count;
    setup.img_count  = pscene.img_count;
    setup.layer[0]   = pscene.layer_img[0];
    setup.layer[1]   = pscene.layer_img[1];
    for (int i = 0; i < 5; i++) setup.cam[i] = pscene.cam[i];

    char title[256], *p = title;
    p = put(p, "pyre preview - ");
    p = puts_(p, "%s", script_name);
    snprintf(view.title, sizeof view.title, "%s", title);
    studio_show_title(&view);
    return 1;
}

/* Back to the first frame of the same show. */
static void replay(LARGE_INTEGER *start) {
    pscene.cue_next = 0;
    for (int i = 0; i < pscene.ent_count; i++) {
        /* A body placed above the first block is on the stage from frame one; one placed by a cue
           is not. Nothing is playing on either of them until a play cue says otherwise. */
        pscene.ent[i].fired    = setup.fired[i];
        pscene.ent[i].clip_idx = -1;
        pscene.ent[i].loop     = 0;
        pscene.ent[i].start_ms = 0;
    }
    pw.props.inst_count = setup.inst_count;   /* a place cue APPENDS, so without this the seventh
                                                 banner appears on the second showing */
    pscene.img_count = setup.img_count;
    pscene.layer_img[0] = setup.layer[0];
    pscene.layer_img[1] = setup.layer[1];
    for (int i = 0; i < 5; i++) pscene.cam[i] = setup.cam[i];
    aud_next = 0;
    QueryPerformanceCounter(start);
}

static void draw_hud(int t_ms, int alive) {
    HDC hud = studio_hud(&view);
    char line[320], *p = line;

    p = line;
    p = puts_(p, "%s", script_name);
    if (mode == MODE_SCENE) {
        p = put(p, "   cues ");
        p = putii(p, "%d/%d", pscene.cue_next, cues_total);
    } else if (mode == MODE_SCORES) {
        p = put(p, "   scores ");
        p = puti(p, "%d", aud_n);
    } else {
        p = put(p, "   frames rendered ");
        p = puti(p, "%d", frames_seen);
    }
    p = put(p, "   sound ");
    p = put(p, muted ? "off" : "on");
    studio_text(hud, 16, PVR_HEIGHT - 56, RGB(235, 242, 255), line);

    p = line;
    p = putii(p, "%d.%03d s", t_ms / 1000, t_ms % 1000);
    if (end_ms > 0) p = putii(p, " of %d.%03d s", end_ms / 1000, end_ms % 1000);
    studio_text(hud, 16, PVR_HEIGHT - 32, RGB(235, 242, 255), line);

    if (!alive) {
        p = line;
        p = put(p, "the end   space replays   esc quits");
        studio_text(hud, 16, PVR_HEIGHT - 80, RGB(187, 145, 48), line);
    } else if (mode == MODE_BUILD) {
        p = line;
        p = put(p, "a build, not a show   esc quits   File>Open plays another");
        studio_text(hud, 16, PVR_HEIGHT - 80, RGB(140, 150, 165), line);
    } else {
        p = line;
        p = put(p, "space replays   esc quits   m mutes");
        studio_text(hud, 16, PVR_HEIGHT - 80, RGB(140, 150, 165), line);
    }
}

int WINAPI WinMain(HINSTANCE inst, HINSTANCE prev, LPSTR args, int show) {
    (void)prev; (void)show;
    const char *script = "scene.pyre";
    int quiet = 0;

    /* The command line, one token at a time: the same shape as the other tools, where a bare word
       is the document and a dash says something about the host rather than the script. */
    static char arg_script[PYRE_PATH_MAX];
    if (args && args[0]) {
        char *tok = strtok(args, " \t");
        while (tok) {
            if (!strcmp(tok, "--quiet")) quiet = 1;
            else if (tok[0] != '-') { snprintf(arg_script, sizeof arg_script, "%s", tok); script = arg_script; }
            tok = strtok(NULL, " \t");
        }
    }
    muted = quiet;

    if (!studio_open(&view, inst, "pyre preview")) {
        MessageBoxA(NULL, "could not open a window or its back buffer", "pyre preview", MB_ICONERROR);
        return 1;
    }
    static const StudioMenuItem file_items[] = {
        { VIEW_CMD_OPEN,   "Open script..." },
        { VIEW_CMD_REPLAY, "Replay" },
        STUDIO_SEP,
        { STUDIO_CMD_QUIT, "Exit" },
        { 0, NULL },               /* the end of the table, which is not STUDIO_SEP: without it the
                                      loop walks off the array and Appends a menu item from garbage */
    };
    studio_add_menu(&view, "File", file_items);

    LARGE_INTEGER freq, start, now;
    QueryPerformanceFrequency(&freq);

    char err[512];
    if (!load_script(script, err, sizeof err)) {
        MessageBoxA(view.hwnd, err, script_name, MB_ICONERROR);
        return 1;
    }
    replay(&start);

    KeyEdge k_space = {0}, k_esc = {0}, k_m = {0};
    int running = 1, again = 0;

    while (1) {
        LARGE_INTEGER frame_start;
        QueryPerformanceCounter(&frame_start);

        MSG m;
        int alive = 1;
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            if (m.message == WM_QUIT) alive = 0;
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
        if (!alive) break;

        int cmd = studio_take_command();
        if (cmd == STUDIO_CMD_QUIT) break;
        if (cmd == VIEW_CMD_REPLAY) again = 1;
        if (cmd == VIEW_CMD_OPEN) {
            char path[PYRE_PATH_MAX];
            if (pick_file_open(view.hwnd, "play a script", "pyre scripts\0*.pyre;*.txt\0All files\0*.*\0",
                               path, sizeof path)) {
                if (!load_script(path, err, sizeof err)) {
                    /* The attempt cleared the cue sheet before it failed, so there is no earlier
                       show left to fall back on. Say so in the box and hold a black frame. */
                    mode = MODE_BUILD; cues_total = 0; end_ms = 0; aud_n = 0;
                    MessageBoxA(view.hwnd, err, base_name(path), MB_ICONERROR);
                } else again = 1;
            }
        }
        if (key_pressed(&k_space, VK_SPACE)) again = 1;
        if (key_pressed(&k_m, 'M')) { muted = !muted; if (muted) pyre_bank_stop(&bank); }
        if (key_pressed(&k_esc, VK_ESCAPE)) break;
        if (again) { replay(&start); again = 0; running = 1; }

        QueryPerformanceCounter(&now);
        int t_ms = (int)((now.QuadPart - start.QuadPart) * 1000 / freq.QuadPart);
        if (t_ms > end_ms) running = 0;

        if (running && mode == MODE_SCENE) {
            while (pscene.cue_next < pscene.cue_count && pscene.cues[pscene.cue_next].t <= t_ms)
                scene_fire(&vm, &pscene.cues[pscene.cue_next++], t_ms);
            if (vm.failed) {
                MessageBoxA(view.hwnd, vm.error, script_name, MB_ICONERROR);
                break;
            }
            scene_render(&vm, t_ms);
        } else if (running && mode == MODE_SCORES) {
            while (aud_next < aud_n && t_ms >= aud[aud_next].at) pyre_bank_play(&bank, aud[aud_next++].score);
        }
        /* Uploading the framebuffer every frame, rendered or not, is what keeps a player honest: it
           is how the show's last frame stays on the screen after the last cue (nothing renders
           then, so the array still holds what it held), and how the previous frame's HUD text gets
           erased. A player that skipped this would cut to black when the script stopped talking,
           and smear its own timecode. */
        studio_upload(&view);

        draw_hud(mode == MODE_BUILD ? 0 : (running ? t_ms : end_ms), running);
        studio_present(&view);
        studio_pace(frame_start, freq);
    }
    pyre_bank_stop(&bank);
    return 0;
}
