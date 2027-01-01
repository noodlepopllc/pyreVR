/* anim.c -- the animation image tool: what a clip looks like, as a file. Console only, no window.
 *
 * This is the half of the toolchain meant for a machine. It renders the same poses the engine plays
 * and writes them as PCX or BMP, so an AI can edit an anim_clip.anim, ask for pictures, look at them,
 * and edit again, without anyone opening an editor. `anim_view.exe` is the same core behind a window
 * for when a person wants to watch the thing instead.
 *
 *   bin/anim.exe sheet  [-k|-s] [-n N] [char clip out.pcx]   a grid of poses   (was render_sheet)
 *   bin/anim.exe frame  --key K | --time T [out.pcx]         one full-size pose
 *   bin/anim.exe frames -n N [--out f_%d.pcx]                N full-size frames across the loop
 *   bin/anim.exe poses  [char clip]                         what the clip contains, and when
 *   bin/anim.exe convert IN OUT                             BMP <-> PCX, by extension (was pcxtool)
 *   bin/anim.exe info FILE                                  dimensions, format, colour count
 *   bin/anim.exe compare A B                                exit 1 unless they decode identically
 *
 * With no subcommand it behaves like `sheet`, so the old invocations still work.
 *
 * Output format always comes from the file name. Nothing in the pose code knows a format exists, so
 * the same render can become a PCX for committing, a BMP for a viewer, or a checksum for a test.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "anim_studio.h"

/* One small format call per line. A usage message with a dozen arguments is exactly the shape tcc's
   printf mishandles, and the program name repeated seven times buys nothing, so the binary is called
   `anim` here the way it always is on disk. */
static void usage(const char *argv0) {
    fprintf(stderr, "usage: %s sheet [-k|-s] [-n N] [--yaw DEG] [character.char] [anim_clip.anim] [out.pcx]\n", argv0);
    fputs("       anim frame  (--key K | --time T) [--yaw DEG] [out.pcx]\n"
          "       anim frames [-n N] [--from T] [--step DT] [--out f_%d.pcx]\n"
          "       anim poses\n"
          "       anim convert IN OUT        (BMP <-> PCX, direction from the extensions)\n"
          "       anim info FILE\n"
          "       anim compare A B          (exit 1 unless the pixels match)\n"
          "\n"
          "  -k / --keys      one cell per AUTHORED keyframe - shows exactly what was keyed.\n"
          "  -s / --samples   N evenly spaced INTERPOLATED samples - shows what actually plays,\n"
          "                   including easing and the in-betweens between keys.\n"
          "  -n N             cell or frame count. Default: every keyframe with -k, 8 with -s.\n",
          stderr);

    fprintf(stderr, "                   The grid is always %d cells wide, so 8 gives %dx2 and 16 gives %dx%d.\n",
            ANIM_SHEET_COLS, ANIM_SHEET_COLS, ANIM_SHEET_COLS, ANIM_SHEET_COLS);
    fprintf(stderr, "  --yaw DEG        turntable angle. Default %.0f degrees, a 3/4 view.\n",
            (double)ANIM_VIEW_YAW * 57.29578);
    fputs("  out.pcx          extension picks the format (.pcx or .bmp). PCX is 8-bit and ~80x\n"
          "                   smaller; flat-shaded art fits its palette exactly, so nothing is lost.\n"
          "\n", stderr);
    fprintf(stderr, "Paths default to the current directory, or to $%s if that is set. Arguments win over it.\n",
            PYRE_DATA_ENV);
}

typedef struct {
    const char *char_path, *clip_path, *out;
    int   mode, cells, yaw_deg;
    int   key, has_key;
    float time, has_time;
    int   count;
    float from, step;
} Opts;

static void opts_init(Opts *o) {
    memset(o, 0, sizeof *o);
    o->mode = ANIM_KEYS;
    o->yaw_deg = -1;                    /* -1 = the default 3/4 view */
}

/* Consumes the flags from argv[i..], leaving i at the first positional argument. Shared so every
   subcommand takes the same spellings. */
static int parse_flags(int argc, char **argv, int i, Opts *o) {
    for (; i < argc; i++) {
        const char *a = argv[i];
        if      (!strcmp(a, "-k") || !strcmp(a, "--keys"))    o->mode = ANIM_KEYS;
        else if (!strcmp(a, "-s") || !strcmp(a, "--samples")) o->mode = ANIM_SAMPLES;
        else if (!strcmp(a, "-n") || !strcmp(a, "--cells") || !strcmp(a, "--frames")) {
            if (++i < argc) o->count = atoi(argv[i]);
        }
        else if (!strcmp(a, "--yaw"))  { if (++i < argc) o->yaw_deg = atoi(argv[i]); }
        else if (!strcmp(a, "--key"))  { if (++i < argc) { o->key = atoi(argv[i]); o->has_key = 1; } }
        else if (!strcmp(a, "--time")) { if (++i < argc) { o->time = (float)atof(argv[i]); o->has_time = 1; } }
        else if (!strcmp(a, "--from")) { if (++i < argc) o->from = (float)atof(argv[i]); }
        else if (!strcmp(a, "--step")) { if (++i < argc) o->step = (float)atof(argv[i]); }
        else if (!strcmp(a, "--out") || !strcmp(a, "-o")) { if (++i < argc) o->out = argv[i]; }
        else if (!strcmp(a, "-h") || !strcmp(a, "--help"))   { usage(argv[0]); exit(0); }
        else break;
    }
    return i;
}

/* The three positional slots every subcommand understands: character, clip, then output. */
static void take_paths(int argc, char **argv, int i, Opts *o) {
    const char *pos[3] = { NULL, NULL, NULL };
    int n = 0;
    for (; i < argc && n < 3; i++) pos[n++] = argv[i];
    o->char_path = pos[0];
    o->clip_path = pos[1];
    if (pos[2]) o->out = pos[2];
    for (; i < argc; i++) fprintf(stderr, "anim: ignoring extra argument '%s'\n", argv[i]);
}

static int open_doc(Opts *o, AnimDoc *d) {
    if (!anim_doc_open(d, o->char_path, o->clip_path)) {
        fprintf(stderr, "anim: %s\n", anim_error());
        return 0;
    }
    if (d->built_in)
        printf("  note: %s not found, using the built-in mesh\n", d->char_path);
    return 1;
}

static float yaw_of(const Opts *o) {
    return (o->yaw_deg < 0) ? ANIM_VIEW_YAW : (float)o->yaw_deg * 0.0174532925199433f;
}

static int save(const char *path, const uint32_t *px, int w, int h) {
    if (!pvr_image_save(path, px, w, h)) {
        fprintf(stderr, "anim: %s: %s\n", path, pvr_image_error);
        return 0;
    }
    printf("  wrote %s\n", path);
    return 1;
}

/* ------------------------------------------------------------------ *
 * sheet
 * ------------------------------------------------------------------ */

static int cmd_sheet(int argc, char **argv, int i) {
    Opts o; opts_init(&o);
    i = parse_flags(argc, argv, i, &o);
    take_paths(argc, argv, i, &o);

    char def[PYRE_PATH_MAX];
    const char *out = o.out ? o.out
        : asset_path(NULL, "walk_sheet.pcx", def, sizeof def);

    AnimDoc d;
    if (!open_doc(&o, &d)) return 1;

    AnimSheet plan = anim_sheet_plan(o.mode, o.count, d.key_count);
    uint32_t *sheet = calloc((size_t)plan.w * plan.h, sizeof(uint32_t));
    if (!sheet) { fprintf(stderr, "anim: out of memory for a %dx%d sheet\n", plan.w, plan.h); return 1; }

    anim_stage(1.35f, 3.4f);
    anim_sheet_render(sheet, &d, o.mode, plan, yaw_of(&o));
    int ok = save(out, sheet, plan.w, plan.h);
    free(sheet);

    printf("%s: %dx%d, %dx%d grid, %s\n", out, plan.w, plan.h, plan.cols, plan.rows,
           o.mode == ANIM_KEYS ? "authored keyframes" : "interpolated samples");
    /* The string comes before the float in every call here, and the lists stay short: past that
       tcc's printf puts the arguments in the wrong slots, which reads as a garbled number and shows
       up as a crash when the caller is a render loop rather than a one-shot report. */
    printf("  %s: %d cell(s) from %d keyframe(s), %.2fs cycle\n",
           d.clip_path, plan.cells, d.key_count, (double)d.cycle);
    if (o.mode == ANIM_KEYS && d.key_count > plan.cells)
        printf("  NOTE: showing the first %d of %d keyframes. Use -n %d to show all.\n",
               plan.cells, d.key_count, d.key_count);
    return ok ? 0 : 1;
}

/* ------------------------------------------------------------------ *
 * frame / frames
 * ------------------------------------------------------------------ */

static int cmd_frame(int argc, char **argv, int i) {
    Opts o; opts_init(&o);
    i = parse_flags(argc, argv, i, &o);
    take_paths(argc, argv, i, &o);

    if (!o.has_key && !o.has_time) {
        fprintf(stderr, "anim: frame needs --key K or --time T\n");
        return 2;
    }

    char def[PYRE_PATH_MAX];
    const char *out = o.out ? o.out : asset_path(NULL, "frame.pcx", def, sizeof def);

    AnimDoc d;
    if (!open_doc(&o, &d)) return 1;

    if (o.has_time) o.key = 0;
    if (!o.has_time && (o.key < 0 || o.key >= d.key_count)) {
        fprintf(stderr, "anim: key %d is out of range, %s has %d\n", o.key, d.clip_path, d.key_count);
        return 1;
    }

    anim_stage(1.38f, 3.75f);
    if (o.has_time) anim_pose_at(&d, o.time);
    else            anim_pose_key(&d, o.key);
    anim_render_view(&d, yaw_of(&o));

    int ok = save(out, pvr_get_framebuffer(), PVR_WIDTH, PVR_HEIGHT);

    float start = 0.0f;
    if (!o.has_time) for (int k = 0; k < o.key; k++) start += d.keys[k].duration;

    printf("%s: %s\n", out, o.has_time ? "interpolated pose" : "authored keyframe");
    if (o.has_time)
        printf("  the pose the engine plays at t=%.3fs of a %.2fs cycle\n", (double)o.time, (double)d.cycle);
    else
        printf("  K%d, authored at t=%.3fs, easing to the next key over %.3fs\n",
               o.key, (double)start, (double)d.keys[o.key].duration);
    return ok ? 0 : 1;
}

static int cmd_frames(int argc, char **argv, int i) {
    Opts o; opts_init(&o);
    o.count = 8;
    i = parse_flags(argc, argv, i, &o);
    take_paths(argc, argv, i, &o);

    char def[PYRE_PATH_MAX];
    const char *fmt = o.out ? o.out : asset_path(NULL, "frame_%d.pcx", def, sizeof def);

    AnimDoc d;
    if (!open_doc(&o, &d)) return 1;
    if (o.count < 1) o.count = 1;

    float step = (o.step > 0.0f) ? o.step : d.cycle / (float)o.count;
    anim_stage(1.38f, 3.75f);

    int written = 0;
    for (int n = 0; n < o.count; n++) {
        anim_pose_at(&d, o.from + step * (float)n);
        anim_render_view(&d, yaw_of(&o));

        char path[PYRE_PATH_MAX];
        if (strstr(fmt, "%d")) snprintf(path, sizeof path, fmt, n);
        else snprintf(path, sizeof path, "%s", fmt);

        if (!save(path, pvr_get_framebuffer(), PVR_WIDTH, PVR_HEIGHT)) return 1;
        written++;
    }
    printf("%d frame(s) from %s, %.3fs apart across a %.2fs cycle\n",
           written, d.clip_path, (double)step, (double)d.cycle);
    return 0;
}

/* The clip as data, so a program can ask what is in it and then request specific frames. */
static int cmd_poses(int argc, char **argv, int i) {
    Opts o; opts_init(&o);
    i = parse_flags(argc, argv, i, &o);
    take_paths(argc, argv, i, &o);

    AnimDoc d;
    if (!open_doc(&o, &d)) return 1;

    printf("%s\n", d.clip_path);
    if (d.built_in) fputs("  built-in mesh,", stdout);
    printf("  %d keyframe(s), %.3fs cycle\n", d.key_count, (double)d.cycle);

    float t = 0.0f;
    for (int k = 0; k < d.key_count; k++) {
        static const char *EASE[] = { "linear", "ease-in", "ease-out", "smooth" };
        printf("  K%-2d  %6.3fs + %5.3fs  %-8s", k, (double)t, (double)d.keys[k].duration,
               EASE[d.keys[k].accel_curve & 3]);
        for (int b = 0; b < d.body.bone_count && b < MANNEQUIN_MAX_BONES; b++) {
            float x = d.keys[k].pose.rot[b].x, y = d.keys[k].pose.rot[b].y, z = d.keys[k].pose.rot[b].z;
            if (x || y || z) printf(" b%d(%.2f,%.2f,%.2f)", b, (double)x, (double)y, (double)z);
        }
        Vec3 r = d.keys[k].pose.root_offset;
        if (r.x || r.y || r.z) printf(" root(%.2f,%.2f,%.2f)", (double)r.x, (double)r.y, (double)r.z);
        printf("\n");
        t += d.keys[k].duration;
    }
    return 0;
}

/* ------------------------------------------------------------------ *
 * images (was pcxtool)
 * ------------------------------------------------------------------ */

static void describe(const char *label, const PvrImage *im) {
    int distinct = pvr_count_colors(im->px, (size_t)im->w * im->h, NULL);

    printf("%s: %dx%d %s, %d distinct colour%s\n",
           label, im->w, im->h, im->colors ? "indexed" : "truecolour",
           distinct, distinct == 1 ? "" : "s");

    if (distinct > PVR_IMG_MAX_COLORS)
        printf("  more than %d colours: writing this as PCX quantises to a 6x6x6 cube (worst\n"
               "  per-channel error 25). For flat art that never happens, so check the source.\n",
               PVR_IMG_MAX_COLORS);
}

static int cmd_info(int argc, char **argv, int i) {
    if (i + 1 != argc) { fprintf(stderr, "anim: info needs one file\n"); return 2; }
    PvrImage im;
    if (!pvr_image_load(argv[i], &im)) { fprintf(stderr, "anim: %s\n", pvr_image_error); return 1; }
    describe(argv[i], &im);
    pvr_image_free(&im);
    return 0;
}

static int cmd_convert(int argc, char **argv, int i) {
    if (i + 2 != argc) { fprintf(stderr, "anim: convert needs an input and an output\n"); return 2; }

    PvrImage im;
    if (!pvr_image_load(argv[i], &im)) { fprintf(stderr, "anim: %s\n", pvr_image_error); return 1; }
    describe(argv[i], &im);

    int lossless = pvr_count_colors(im.px, (size_t)im.w * im.h, NULL) <= PVR_IMG_MAX_COLORS;
    int ok = save(argv[i + 1], im.px, im.w, im.h);
    printf("  %s\n", lossless ? "(lossless, exact palette)" : "(quantised to 256 colours)");
    pvr_image_free(&im);
    return ok ? 0 : 1;
}

/* A PCX is deterministic, so this is what a golden image check looks like: no human eyeballing a
   screenshot, and no format knowledge in whatever produced the two files. */
static int cmd_compare(int argc, char **argv, int i) {
    if (i + 2 != argc) { fprintf(stderr, "anim: compare needs two files\n"); return 2; }

    PvrImage a, b;
    if (!pvr_image_load(argv[i], &a)) { fprintf(stderr, "anim: %s\n", pvr_image_error); return 1; }
    if (!pvr_image_load(argv[i + 1], &b)) {
        fprintf(stderr, "anim: %s\n", pvr_image_error);
        pvr_image_free(&a);
        return 1;
    }

    if (a.w != b.w || a.h != b.h) {
        printf("%dx%d vs %dx%d: DIFFERENT DIMENSIONS\n", a.w, a.h, b.w, b.h);
        pvr_image_free(&a); pvr_image_free(&b);
        return 1;
    }

    size_t n = (size_t)a.w * a.h, diff = 0;
    int worst = 0;
    for (size_t p = 0; p < n; p++) {
        if (a.px[p] == b.px[p]) continue;
        diff++;
        for (int s = 16; s >= 0; s -= 8) {
            int d = abs((int)((a.px[p] >> s) & 255) - (int)((b.px[p] >> s) & 255));
            if (d > worst) worst = d;
        }
    }

    printf("%s (%ld of %zu pixels differ, worst channel error %d)\n",
           diff ? "DIFFERS" : "IDENTICAL", (long)diff, n, worst);
    pvr_image_free(&a); pvr_image_free(&b);
    return diff != 0;
}

int main(int argc, char **argv) {
    const char *cmd = argc > 1 ? argv[1] : NULL;

    if (cmd && (!strcmp(cmd, "-h") || !strcmp(cmd, "--help"))) { usage(argv[0]); return 0; }

    if (!cmd || *cmd == '-') return cmd_sheet(argc, argv, 1);   /* the render_sheet spelling */

    int rest = 2;
    if      (!strcmp(cmd, "sheet"))                          return cmd_sheet(argc, argv, rest);
    else if (!strcmp(cmd, "frame")  || !strcmp(cmd, "pose")) return cmd_frame(argc, argv, rest);
    else if (!strcmp(cmd, "frames") || !strcmp(cmd, "film")) return cmd_frames(argc, argv, rest);
    else if (!strcmp(cmd, "poses")  || !strcmp(cmd, "keys")) return cmd_poses(argc, argv, rest);
    else if (!strcmp(cmd, "convert") || !strcmp(cmd, "cv"))  return cmd_convert(argc, argv, rest);
    else if (!strcmp(cmd, "info"))                           return cmd_info(argc, argv, rest);
    else if (!strcmp(cmd, "compare") || !strcmp(cmd, "--compare")) return cmd_compare(argc, argv, rest);

    /* A bare pair of files is the old converter invocation; anything else is a mistake. */
    if (!strcmp(cmd, "--info") || !strcmp(cmd, "-i"))    return cmd_info(argc, argv, rest);
    fprintf(stderr, "anim: unknown command '%s'\n\n", cmd);
    usage(argv[0]);
    return 2;
}
