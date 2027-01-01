/* pyre_run.c -- the scripting front door: a build script in, a world (and frames) out.
 *
 * Console only: no WinMain, no GDI, no window. That is not incidental -- it is the reason the
 * language exists as its own target. Everything the GUI editors can do to a level is reachable
 * here without a desktop session, which is what makes a level verifiable in one command.
 *
 * This program, not the script, decides what a frame becomes. A `render` word produces a pixel
 * array and hands it to whichever sink was registered here -- a BMP writer, a checksum, or nothing.
 * The script never names a format, so the same script works under a host that writes PNGs, blits
 * to a window, or compares frames against a golden image. Audio follows the same rule: the words
 * build a score in memory and only THIS file calls the synth or writes a .wav.
 *
 * Usage:
 *   bin/pyre_run.exe town.txt                        build and report
 *   bin/pyre_run.exe town.txt --save level.world       ... and write the level the game loads
 *
 * The machine also speaks of files: a quoted path names one, and its extension is the format.
 * This host reads and writes three of them -- load, save and new for .world levels, .char rigs
 * and .anim clips -- on exactly the state the build words edit (see src/pyre_words_file.h):
 *
 *   bin/pyre_run.exe -e '"level.world" new  4 4 2 1 set  "level.world" save'
 *   bin/pyre_run.exe formats.pyre                       # the formats, exercised as asserts
 *   bin/pyre_run.exe scene.pyre --bmp "scene_%d.bmp"   # play a scene: cues on a fixed clock
 *   bin/pyre_run.exe town.txt --bmp view_%d.bmp       ... and write every rendered frame
 *   bin/pyre_run.exe town.txt --hash                  ... or just summarise the frames
 *   bin/pyre_run.exe jingle.pyre --wav jingle.wav     render the score the script built
 *   bin/pyre_run.exe fighter_sfx.pyre --wav-dir assets/sfx  ... one numbered file per sound
 *   bin/pyre_run.exe -e "floor 0 0 31 31 3 count"     one line, for a quick question
 *   bin/pyre_run.exe --words                          the whole vocabulary, with signatures
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <direct.h>          /* _mkdir, for --wav-dir */
#include <windows.h>         /* LoadLibraryA/GetProcAddress, for the sound cue's PlaySound */
#include "pyre_words_world.h"
#include "pyre_words_audio.h"
#include "pyre_words_file.h"
#include "pyre_words_scene.h"
#include "asset_io.h"
#include "pvr_image.h"
#include "pvr_audio.h"
#include "mannequin.h"
#include "humanoid_data.h"

/* ---------------- the host's document kinds, offered to scripts as extensions ----------------

   The scripts say "level.world" load and the extension selects one of these rows; what each
   row does is call the SAME loader or writer the GUI editors use, on the SAME state this host
   already runs scripts against -- so a world loaded from a file and a world built word by word
   are indistinguishable, which is the same no-drift promise the build words make about the
   editor's keys. The three documents are the host's own: pw.world is the level every world word
   edits, and doc_char/doc_clip are the character and clip slots this host keeps for scripts
   (rendered and played by the GUI tools; here they load, round-trip and answer to save). */

static PyreWorld pw;          /* the level every world word edits (main registers it into the VM) */
static PyreScores ps;         /* the score list the audio words build */

static Mannequin doc_char;
static TimelineKey doc_clip[MAX_TIMELINE_KEYS];
static int         doc_clip_len;

static int doc_world_load(PyreVm *vm, const char *p)  { (void)vm; return load_voxel_level_txt_props(p, &pw.world, &pw.props); }
static int doc_world_save(PyreVm *vm, const char *p)  { (void)vm; return save_voxel_level_txt_props(p, &pw.world, &pw.props); }
static int doc_world_create(PyreVm *vm, const char *p) {
    (void)vm;
    voxel_grid_reset(&pw.world);              /* an empty LEVEL: the palette lives in the world, and
                                                 the props a script just grouped stay in it -- `new`
                                                 was asked about the level, not about the run */
    return save_voxel_level_txt_props(p, &pw.world, &pw.props);
}

static int doc_char_load(PyreVm *vm, const char *p)   { (void)vm; return load_character_txt(p, &doc_char, (Vec3){0,0,0}, 0.0f); }
static int doc_char_save(PyreVm *vm, const char *p)   { (void)vm; return save_character_txt(p, &doc_char); }
static int doc_char_create(PyreVm *vm, const char *p) {
    (void)vm;
    HumanoidConfig cfg = {
        .color_idx = { 7, 1, 1, 7, 3, 2, 5, 4 },
        .variant   = { 0, 0, 0, 0, 0, 0, 0, 0 },
        .scale     = { 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f, 1.0f }
    };
    humanoid_build_skinned(&doc_char, (Vec3){0,0,0}, 0.0f, &cfg);   /* the stock fighter, saved */
    return save_character_txt(p, &doc_char);
}

static int doc_anim_load(PyreVm *vm, const char *p)   { (void)vm; return load_timeline_txt(p, doc_clip, &doc_clip_len); }
static int doc_anim_save(PyreVm *vm, const char *p)   { (void)vm; return save_timeline_txt(p, doc_clip, doc_clip_len); }
static int doc_anim_create(PyreVm *vm, const char *p) {
    (void)vm;
    doc_clip_len = 0;                        /* the empty clip: a file ready to be grown by an editor */
    return save_timeline_txt(p, doc_clip, doc_clip_len);
}

static const PyreFileKind DOC_KINDS[] = {
    { "world", doc_world_load, doc_world_save, doc_world_create },
    { "char",  doc_char_load,  doc_char_save,  doc_char_create  },
    { "anim",  doc_anim_load,  doc_anim_save,  doc_anim_create  },
};
static PyreFiles doc_files = { DOC_KINDS, (int)(sizeof DOC_KINDS / sizeof DOC_KINDS[0]) };

/* ---------------- the host's clock, for scene scripts ------------------------------------

   A scene script is a cue sheet: `at` blocks recorded statements for a timeline, and this
   section is the timeline. The clock is FIXED-STEP -- 1/PVR_TARGET_FPS per rendered frame --
   not wall-clock, because the frames a scene produces must depend only on the script: run it
   on a busy machine or an idle one and --bmp/--hash agree byte for byte. Cues whose time has
   come are performed in script order (the language guarantees the list is in time order --
   `at` refuses to rewind), and when the last cue has passed the clock runs one second longer
   so a scheduled sting is never cut off by the script's own last line.

   What a sound cue BECOMES is the host's decision, like every other output: this host renders
   the bank to a scratch folder once and plays each score with PlaySound when its cue arrives
   -- the fighter's own playback path. --quiet declines the sound card entirely, which is what
   a frames-only run (--bmp/--hash) does by itself: a hash run must not be at the mercy of a
   sound device. */

static PyreScene pscene;
static char sfx_bank[PYRE_PATH_MAX];
static int  scene_quiet;

typedef void *(*Pv_Playsound)(const char *, void *, unsigned int);
static Pv_Playsound pv_playsound;
#define PV_SND_FILENAME  0x00020000u
#define PV_SND_ASYNC     0x00000001u
#define PV_SND_NODEFAULT 0x00000002u   /* a missing bank file is silence, never the system beep */

/* The bank rendered to files, the same bytes --wav-dir writes. If scratch is not writable the
   bank simply is not there, and the run is silent in exactly the way --quiet is: a scene
   script never learns which of the two happened, because it decides nothing. */
static void scene_bank_render(void) {
    snprintf(sfx_bank, sizeof sfx_bank, "scratch/pyre_sfx");
    char dir[PYRE_PATH_MAX];
    snprintf(dir, sizeof dir, "%s", sfx_bank);
    for (char *q = dir; *q; q++)
        if (*q == '/' || *q == '\\') { char sep = *q; *q = 0; _mkdir(dir); *q = sep; }
    _mkdir(dir);
    for (int s = 0; s < ps.count; s++) {
        PyreScore *one = &ps.score[s];
        if (!one->count) continue;
        long end_ms = 0;
        for (int i = 0; i < one->count; i++) {
            long e = (long)((double)one->notes[i].t * 1000.0 + (double)one->notes[i].dur * 1000.0 + 0.5);
            if (e > end_ms) end_ms = e;
        }
        int frames = (int)(end_ms * (AUDIO_RATE / 1000.0)) + AUDIO_RATE / 2;   /* release tail */
        float *buf = (float *)malloc((size_t)frames * sizeof(float));
        if (!buf) return;
        Chip chip;
        chip_init(&chip);
        int ok = chip_render(&chip, one->notes, one->count, buf, frames, AUDIO_RATE);
        char file[PYRE_PATH_MAX];
        snprintf(file, sizeof file, "%s/%02d.wav", sfx_bank, s);
        if (ok) wav_write(file, buf, frames, AUDIO_RATE);   /* a missing file = silence, like --quiet */
        free(buf);
    }
}

static void scene_sound(PyreVm *vm, int score, int now_ms, void *user) {
    (void)vm; (void)now_ms; (void)user;
    if (scene_quiet || !pv_playsound) return;
    char file[PYRE_PATH_MAX];
    snprintf(file, sizeof file, "%s/%02d.wav", sfx_bank, score);
    pv_playsound(file, NULL, PV_SND_FILENAME | PV_SND_ASYNC | PV_SND_NODEFAULT);
}

static void scene_audio_card_open(void) {
    HMODULE winmm = LoadLibraryA("winmm.dll");     /* tcc ships no winmm.def: resolve by hand,
                                                      the pick_file.h / fighter_sfx.h rule */
    if (winmm) pv_playsound = (Pv_Playsound)(void *)GetProcAddress(winmm, "PlaySoundA");
}

typedef struct {
    char fmt[PYRE_PATH_MAX];   /* "%d" replaced by the frame index; no "%d" = one fixed name */
    int  hash;                 /* 1 = summarise frames instead of writing them */
    int  written;
    unsigned long long fingerprint; /* over every frame, so two hosts can agree without files */
} Sink;

static void usage(const char *argv0) {
    fprintf(stderr,
        "usage: %s SCRIPT [--bmp OUT[_%%d].bmp] [--hash] [--save level.world] [--quiet]\n"
        "       %s                  [--wav out.wav | --wav-dir DIR] [--stats]\n"
        "       %s -e \"WORDS\" [--bmp OUT.bmp] [--hash] [--save level.world] [--wav out.wav]\n"
        "       %s --words\n"
        "\n"
        "Levels are built by calling the same C functions the voxel editor's keys call, so a\n"
        "script and a hand-built arena cannot drift apart. Add `assert-eq` / `assert-le` to a\n"
        "script and it becomes a test: exit code 0 means the level is what the script claims.\n"
        "\n"
        "--bmp writes the frames a script renders; --hash reads the same frames and writes\n"
        "nothing, which is how you check a render without an image format in the loop. The\n"
        "format comes from the output name, so naming it .pcx stores frames as engine art and\n"
        "lets `anim compare` diff them against a golden set. --wav renders the score the audio\n"
        "words built (note/slide/adsr/gain) to a 44.1 kHz file; like the frames, the format is\n"
        "the host's choice, never the script's. --wav-dir instead writes ONE file per score,\n"
        "numbered by section (DIR/00.wav, DIR/01.wav, ...), which is how a bank script becomes\n"
        "a game's sound folder.\n"
        "\n"
        "A script of `at <t_ms> ... end` blocks is a scene: the cues it records play on a clock\n"
        "the host steps one fixed frame at a time, so a scene is the same show every run. The\n"
        "clock advances whether or not anything is watching, so --bmp and --hash write the\n"
        "frames of that show; without either, the host opens the sound card and plays the\n"
        "scene's cues as they come. --quiet declines the sound card, and a run that is writing\n"
        "frames (--bmp/--hash) is quiet by itself: a fingerprint must not depend on a device.\n",
        argv0, argv0, argv0);
}

static void print_words(PyreVm *vm) {
    printf("%d words:\n", vm->word_count);
    for (int i = 0; i < vm->word_count; i++)
        printf("  %-12s %s\n", vm->words[i].name, vm->words[i].sig);
}

static int sink_frame(const uint32_t *pixels, int w, int h, int index, void *user) {
    Sink *s = (Sink *)user;

    /* One pass over the array, folded into a 64-bit rolling hash. The same frames under any host
       give the same number, so a render can be verified without decoding a file. */
    unsigned long long acc = 1469598103934665603ULL;
    for (size_t i = 0; (size_t)i < (size_t)w * h; i++) {
        acc ^= pixels[i];
        acc *= 1099511628211ULL;
    }
    s->fingerprint = (s->fingerprint * 1000003ULL) ^ acc;

    if (s->hash) return 1;

    char path[PYRE_PATH_MAX];
    if (strstr(s->fmt, "%d")) snprintf(path, sizeof(path), s->fmt, index);
    else snprintf(path, sizeof(path), "%s", s->fmt);

    /* pvr_image_save picks BMP or PCX from the name, so a script's frames can be stored in the
       same format the engine loads art from and then diffed with `anim compare`. */
    if (!pvr_image_save(path, pixels, w, h)) {
        fprintf(stderr, "  %s: %s\n", path, pvr_image_error);
        return 0;
    }
    printf("  wrote %s\n", path);
    s->written++;
    return 1;
}

int main(int argc, char **argv) {
    const char *script = NULL, *eval = NULL, *save = NULL, *wav = NULL, *wav_dir = NULL;
    Sink sink;
    memset(&sink, 0, sizeof(sink));
    int stats = 0;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--bmp") && i + 1 < argc)      { snprintf(sink.fmt, sizeof(sink.fmt), "%s", argv[++i]); }
        else if (!strcmp(argv[i], "--save") && i + 1 < argc) save = argv[++i];
        else if (!strcmp(argv[i], "--wav") && i + 1 < argc)  wav = argv[++i];
        else if (!strcmp(argv[i], "--wav-dir") && i + 1 < argc) wav_dir = argv[++i];
        else if (!strcmp(argv[i], "-e") && i + 1 < argc)     eval = argv[++i];
        else if (!strcmp(argv[i], "--hash"))                 sink.hash = 1;
        else if (!strcmp(argv[i], "--stats"))                stats = 1;
        else if (!strcmp(argv[i], "--quiet"))                scene_quiet = 1;
        else if (!strcmp(argv[i], "--words"))              { PyreVm vm; py_reg_world(&vm, &pw); py_reg_audio(&vm, &ps);
                                                              py_reg_files(&vm, &doc_files); py_reg_scene(&vm, &pscene, &pw, &ps);
                                                              print_words(&vm); return 0; }
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) { usage(argv[0]); return 0; }
        else if (!script) script = argv[i];
        else { fprintf(stderr, "unexpected argument \"%s\"\n\n", argv[i]); usage(argv[0]); return 2; }
    }

    if (!script && !eval) { usage(argv[0]); return 2; }

    PyreVm vm;
    py_reg_world(&vm, &pw);      /* initialises the machine */
    py_reg_audio(&vm, &ps);      /* registers into it, never over it */
    py_reg_files(&vm, &doc_files);   /* load/save/new, dispatching on the path's extension */
    py_reg_scene(&vm, &pscene, &pw, &ps);   /* at-blocks; cues edit pw.world and the score list */

    /* The host attaches its own idea of what a frame is worth. A script that renders three views
       and is run without --bmp or --hash produces frames nobody keeps, and that is the correct
       cheap behaviour rather than a wasted encoder pass. */
    if (sink.fmt[0] || sink.hash) {
        pw.on_frame = sink_frame;
        pw.frame_user = &sink;
    }

    /* A script that only builds geometry should not have to think about the camera, but a frame
       rendered without one is silently empty -- the view matrix is all zeroes, every vertex lands
       at w == 0, and the near clip drops the whole world. Default to the editor's orbit so `tris`
       and `render` mean something from the first line. */
    PvrCamera cam = { -18.0f, 12.0f, -26.0f, 0.6f, 0.2f };
    pvr_set_camera(&cam);

    int ok = eval ? py_run(&vm, eval) : py_run_file(&vm, script);

    if (!ok) {
        fprintf(stderr, "error: %s\n", vm.error[0] ? vm.error : "script failed");
        return 1;
    }

    /* The clock. A script that scheduled nothing (every script written before scenes, and
       every build script still) never comes in here -- its `render` words already produced
       whatever they produced. A script that DID schedule cues is played at a fixed step, each
       frame handed to the same sink --bmp/--hash registered, so a scene's frames are ordinary
       frames to the host. */
    if (pscene.cue_count > 0) {
        if (sink.fmt[0] || sink.hash) {   /* frames-only: the sound card stays closed */
            scene_quiet = 1;
        } else {
            scene_audio_card_open();
            pscene.on_sound = scene_sound;
            pscene.sound_user = NULL;
            if (!scene_quiet) scene_bank_render();
        }

        int last_t = pscene.cues[pscene.cue_count - 1].t;
        int end_ms = last_t + 1000;       /* one second past the last cue: a sting gets its tail */
        int step_ms = (int)(PVR_FRAME_SEC * 1000.0 + 0.5);
        int frames = 0;
        for (int now = 0; now <= end_ms; now += step_ms) {
            while (pscene.cue_next < pscene.cue_count && pscene.cues[pscene.cue_next].t <= now)
                scene_fire(&vm, &pscene.cues[pscene.cue_next++], now);
            scene_render(&vm, now);
            if (pw.on_frame &&
                !pw.on_frame(pvr_get_framebuffer(), PVR_WIDTH, PVR_HEIGHT, pw.frames, pw.frame_user)) {
                fprintf(stderr, "error: the host could not accept a scene frame\n");
                return 1;
            }
            pw.frames++;
            frames++;
            if (vm.failed) {
                fprintf(stderr, "error: %s\n", vm.error);
                return 1;
            }
        }
        while (pscene.cue_next < pscene.cue_count)          /* the loop's last step may outrun none,
                                                               but cues exactly at end_ms would not */
            scene_fire(&vm, &pscene.cues[pscene.cue_next++], end_ms);
        printf("  %d frames at %d ms, %d cues, %d characters\n",
               frames, step_ms, pscene.cue_count, pscene.ent_count);
    }

    if (save) {
        /* asset_path only fills `path` when it has to build a PYRE_DATA path -- given an explicit
           --save it hands back `save` untouched. Printing `path` regardless therefore logged
           uninitialised stack, so the resolved value is kept and reported. */
        char path[PYRE_PATH_MAX];
        const char *out = asset_path(save, "level.world", path, sizeof(path));
        if (!save_voxel_level_txt_props(out, &pw.world, &pw.props)) {
            fprintf(stderr, "error: could not write %s\n", out);
            return 1;
        }
        printf("  wrote %s\n", out);
    }

    /* The score-to-wav half, mirroring --save for the audio table: the words only appended notes
       to memory, and this is the one place the synth is instantiated and the one place a .wav is
       named. One score renders to its own end plus one second of release tail, exactly the way a
       single score always did. Several scores -- a sting set, say -- are laid end to end, each
       with a half-second tail and a short silence at the seam, so `--wav` on a sound bank is an
       audition reel of it. */
    if (wav) {
        int total_notes = 0;
        for (int s = 0; s < ps.count; s++) total_notes += ps.score[s].count;
        if (!total_notes) { fprintf(stderr, "error: --wav given but the script built no notes\n"); return 1; }

        int seg[PYRE_SCORES_MAX], seam = 2205;   /* 50 ms of silence between scores */
        long total = 0;
        for (int s = 0; s < ps.count; s++) {
            PyreScore *one = &ps.score[s];
            long end_ms = 0;
            for (int i = 0; i < one->count; i++) {
                long e = (long)((double)one->notes[i].t * 1000.0 + (double)one->notes[i].dur * 1000.0 + 0.5);
                if (e > end_ms) end_ms = e;
            }
            seg[s] = (int)(end_ms * (AUDIO_RATE / 1000.0))
                   + (ps.count == 1 ? AUDIO_RATE : AUDIO_RATE / 2);
            total += seg[s] + (s + 1 < ps.count ? seam : 0);
        }
        int frames = (int)total;
        float *buf = (float *)calloc((size_t)frames, sizeof(float));
        if (!buf) { fputs("error: out of memory rendering the scores\n", stderr); return 1; }

        int at = 0;
        for (int s = 0; s < ps.count; s++) {
            PyreScore *one = &ps.score[s];
            if (one->count) {
                Chip chip;                      /* each score is its own fresh synth: one sting's
                                                   held voice must not leak into the next one's */
                chip_init(&chip);
                if (!chip_render(&chip, one->notes, one->count, buf + at, seg[s], AUDIO_RATE)) {
                    fprintf(stderr, "error: %s\n", pvr_audio_error);
                    free(buf);
                    return 1;
                }
            }
            at += seg[s] + (s + 1 < ps.count ? seam : 0);
        }
        int peak = 0;
        for (int i = 0; i < frames; i++) {   /* (float)fabs, never fabsf: see sfx.c */
            int v = (int)(fabs((double)buf[i]) * 1000.0);
            if (v > peak) peak = v;
        }
        if (!wav_write(wav, buf, frames, AUDIO_RATE)) {
            fprintf(stderr, "error: %s\n", pvr_audio_error);
            free(buf);
            return 1;
        }
        printf("  wrote %s\n", wav);
        printf("  %d notes, %d frames, peak %d/1000\n", total_notes, frames, peak);
        free(buf);
    }

    /* --wav-dir: one file per score, named by its section number. That numbering IS the
       contract a game host reads -- fighter_sfx.h's enum says event N lives in DIR/NN.wav --
       exactly as the bank script's own `scores 13 assert-eq` pins its section order. Same
       render as --wav's segments, so a file here and the audition reel are the same bytes. */
    if (wav_dir) {
        int total_notes = 0, written = 0;
        for (int s = 0; s < ps.count; s++) total_notes += ps.score[s].count;
        if (!total_notes) { fprintf(stderr, "error: --wav-dir given but the script built no notes\n"); return 1; }

        char dir[PYRE_PATH_MAX];                       /* create the folder and its parents */
        snprintf(dir, sizeof dir, "%s", wav_dir);
        for (char *q = dir; *q; q++)
            if (*q == '/' || *q == '\\') { char sep = *q; *q = 0; _mkdir(dir); *q = sep; }
        _mkdir(dir);

        for (int s = 0; s < ps.count; s++) {
            PyreScore *one = &ps.score[s];
            if (!one->count) continue;
            long end_ms = 0;
            for (int i = 0; i < one->count; i++) {
                long e = (long)((double)one->notes[i].t * 1000.0 + (double)one->notes[i].dur * 1000.0 + 0.5);
                if (e > end_ms) end_ms = e;
            }
            int frames = (int)(end_ms * (AUDIO_RATE / 1000.0)) + AUDIO_RATE / 2;   /* release tail */
            float *buf = (float *)malloc((size_t)frames * sizeof(float));
            if (!buf) { fputs("error: out of memory rendering the scores\n", stderr); return 1; }
            Chip chip;
            chip_init(&chip);
            if (!chip_render(&chip, one->notes, one->count, buf, frames, AUDIO_RATE)) {
                fprintf(stderr, "error: %s\n", pvr_audio_error);
                free(buf);
                return 1;
            }
            char file[PYRE_PATH_MAX];
            snprintf(file, sizeof file, "%s/%02d.wav", wav_dir, s);
            if (!wav_write(file, buf, frames, AUDIO_RATE)) {
                fprintf(stderr, "error: %s\n", pvr_audio_error);
                free(buf);
                return 1;
            }
            printf("  wrote %s\n", file);
            free(buf);
            written++;
        }
        printf("%s: %d sounds, %d notes\n", wav_dir, written, total_notes);
    }

    long cells = 0;
    for (int x = 0; x < VX_X; x++)
        for (int y = 0; y < VX_Y; y++)
            for (int z = 0; z < VX_Z; z++) cells += (pw.world.cells[x][y][z] != 0);

    int notes = 0;
    for (int s = 0; s < ps.count; s++) notes += ps.score[s].count;

    printf("%s: %ld cells", eval ? "-e" : script, cells);
    if (sink.written) printf(", %d image%s", sink.written, sink.written == 1 ? "" : "s");
    if (notes) printf(", %d notes", notes);
    if (ps.count > 1) printf(" in %d scores", ps.count);
    printf("\n");

    if (sink.hash) printf("  frames %d, fingerprint %016llX\n", pw.frames, sink.fingerprint);
    if (stats)     printf("  last render %d tris, stack high water %d\n", pw.render_tris, vm.high_water);

    return 0;
}
