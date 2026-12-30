/* pyre_run.c -- the scripting front door: a build script in, a world (and frames) out.
 *
 * Console only: no WinMain, no GDI, no window. That is not incidental -- it is the reason the
 * language exists as its own target. Everything the GUI editors can do to a level is reachable
 * here without a desktop session, which is what makes a level verifiable in one command.
 *
 * This program, not the script, decides what a frame becomes. A `render` word produces a pixel
 * array and hands it to whichever sink was registered here -- a BMP writer, a checksum, or nothing.
 * The script never names a format, so the same script works under a host that writes PNGs, blits
 * to a window, or compares frames against a golden image.
 *
 * Usage:
 *   bin/pyre_run.exe town.txt                        build and report
 *   bin/pyre_run.exe town.txt --save level.txt        ... and write the level the game loads
 *   bin/pyre_run.exe town.txt --bmp view_%d.bmp       ... and write every rendered frame
 *   bin/pyre_run.exe town.txt --hash                  ... or just summarise the frames
 *   bin/pyre_run.exe -e "floor 0 0 31 31 3 count"     one line, for a quick question
 *   bin/pyre_run.exe --words                          the whole vocabulary, with signatures
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pyre_words_world.h"
#include "asset_io.h"
#include "pvr_image.h"

typedef struct {
    char fmt[PYRE_PATH_MAX];   /* "%d" replaced by the frame index; no "%d" = one fixed name */
    int  hash;                 /* 1 = summarise frames instead of writing them */
    int  written;
    unsigned long long fingerprint; /* over every frame, so two hosts can agree without files */
} Sink;

static void usage(const char *argv0) {
    fprintf(stderr,
        "usage: %s SCRIPT [--bmp OUT[_%%d].bmp] [--hash] [--save level.txt] [--stats]\n"
        "       %s -e \"WORDS\" [--bmp OUT.bmp] [--hash] [--save level.txt]\n"
        "       %s --words\n"
        "\n"
        "Levels are built by calling the same C functions the voxel editor's keys call, so a\n"
        "script and a hand-built arena cannot drift apart. Add `assert-eq` / `assert-le` to a\n"
        "script and it becomes a test: exit code 0 means the level is what the script claims.\n"
        "\n"
        "--bmp writes the frames a script renders; --hash reads the same frames and writes\n"
        "nothing, which is how you check a render without an image format in the loop. The\n"
        "format comes from the output name, so naming it .pcx stores frames as engine art and\n"
        "lets pcxtool --compare diff them against a golden set.\n",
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
       same format the engine loads art from and then diffed with `pcxtool --compare`. */
    if (!pvr_image_save(path, pixels, w, h)) {
        fprintf(stderr, "  %s: %s\n", path, pvr_image_error);
        return 0;
    }
    printf("  wrote %s\n", path);
    s->written++;
    return 1;
}

int main(int argc, char **argv) {
    const char *script = NULL, *eval = NULL, *save = NULL;
    Sink sink;
    memset(&sink, 0, sizeof(sink));
    int stats = 0;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--bmp") && i + 1 < argc)      { snprintf(sink.fmt, sizeof(sink.fmt), "%s", argv[++i]); }
        else if (!strcmp(argv[i], "--save") && i + 1 < argc) save = argv[++i];
        else if (!strcmp(argv[i], "-e") && i + 1 < argc)     eval = argv[++i];
        else if (!strcmp(argv[i], "--hash"))                 sink.hash = 1;
        else if (!strcmp(argv[i], "--stats"))                stats = 1;
        else if (!strcmp(argv[i], "--words"))              { static PyreWorld pw; PyreVm vm; py_reg_world(&vm, &pw); print_words(&vm); return 0; }
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) { usage(argv[0]); return 0; }
        else if (!script) script = argv[i];
        else { fprintf(stderr, "unexpected argument \"%s\"\n\n", argv[i]); usage(argv[0]); return 2; }
    }

    if (!script && !eval) { usage(argv[0]); return 2; }

    static PyreWorld pw;
    PyreVm vm;
    py_reg_world(&vm, &pw);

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

    if (save) {
        /* asset_path only fills `path` when it has to build a PYRE_DATA path -- given an explicit
           --save it hands back `save` untouched. Printing `path` regardless therefore logged
           uninitialised stack, so the resolved value is kept and reported. */
        char path[PYRE_PATH_MAX];
        const char *out = asset_path(save, "level.txt", path, sizeof(path));
        if (!save_voxel_level_txt(out, &pw.world)) {
            fprintf(stderr, "error: could not write %s\n", out);
            return 1;
        }
        printf("  wrote %s\n", out);
    }

    long cells = 0;
    for (int x = 0; x < VX_X; x++)
        for (int y = 0; y < VX_Y; y++)
            for (int z = 0; z < VX_Z; z++) cells += (pw.world.cells[x][y][z] != 0);

    printf("%s: %ld cells", eval ? "-e" : script, cells);
    if (sink.written) printf(", %d image%s", sink.written, sink.written == 1 ? "" : "s");
    printf("\n");

    if (sink.hash) printf("  frames %d, fingerprint %016llX\n", pw.frames, sink.fingerprint);
    if (stats)     printf("  last render %d tris, stack high water %d\n", pw.render_tris, vm.high_water);

    return 0;
}
