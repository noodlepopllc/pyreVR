/* pcxtool.c -- the image pipeline utility: convert between BMP and PCX, inspect, and diff.
 *
 * PCX is what the engine stores art in; BMP is what a paint program can write. This is the bridge,
 * and it decides the direction from the file extensions, so it is one command either way.
 *
 * Console only, no window and no GDI, like every other headless target here.
 *
 *   bin/pcxtool.exe art.bmp sky.pcx            author a PCX from a paint program's BMP
 *   bin/pcxtool.exe sky.pcx preview.bmp        get it back out to look at in any viewer
 *   bin/pcxtool.exe --info sky.pcx             dimensions, format, how many colours it uses
 *   bin/pcxtool.exe --compare a.pcx b.pcx      exit 1 unless the two decode identically
 *
 * --compare is the reason this is more than a converter: a PCX is a deterministic file, so it can
 * be a golden image. A render script can produce a PCX and this checks it against the stored one
 * without a human eyeballing a screenshot.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pvr_image.h"

static void usage(const char *argv0) {
    fprintf(stderr,
        "usage: %s IN OUT            convert between .bmp and .pcx (direction from the names)\n"
        "       %s --info FILE       dimensions, format and colour count\n"
        "       %s --compare A B     exit 1 unless the two images decode identically\n"
        "\n"
        "PCX is 8-bit indexed, so a source with more than 256 colours is reduced to a 6x6x6 cube\n"
        "and reported. Flat art is never reduced, because it never has that many colours.\n",
        argv0, argv0, argv0);
}

static void describe(const char *label, const PvrImage *im) {
    int distinct = pvr_count_colors(im->px, (size_t)im->w * im->h, NULL);

    printf("%s: %dx%d %s, %d distinct colour%s\n",
           label, im->w, im->h,
           im->colors ? "indexed" : "truecolour",
           distinct, distinct == 1 ? "" : "s");

    if (distinct > PVR_IMG_MAX_COLORS)
        printf("  more than %d colours: writing this as PCX quantises to a 6x6x6 cube (worst\n"
               "  per-channel error 25). For flat art that never happens, so check the source.\n",
               PVR_IMG_MAX_COLORS);
}

int main(int argc, char **argv) {
    if (argc == 3 && !strcmp(argv[1], "--info")) {
        PvrImage im;
        if (!pvr_image_load(argv[2], &im)) { fprintf(stderr, "%s\n", pvr_image_error); return 1; }
        describe(argv[2], &im);
        pvr_image_free(&im);
        return 0;
    }

    if (argc == 4 && !strcmp(argv[1], "--compare")) {
        PvrImage a, b;
        if (!pvr_image_load(argv[2], &a)) { fprintf(stderr, "%s\n", pvr_image_error); return 1; }
        if (!pvr_image_load(argv[3], &b)) { fprintf(stderr, "%s\n", pvr_image_error); pvr_image_free(&a); return 1; }

        if (a.w != b.w || a.h != b.h) {
            printf("%dx%d vs %dx%d: DIFFERENT DIMENSIONS\n", a.w, a.h, b.w, b.h);
            pvr_image_free(&a); pvr_image_free(&b);
            return 1;
        }

        size_t n = (size_t)a.w * a.h;
        size_t diff = 0;
        int worst = 0;
        for (size_t i = 0; i < n; i++) {
            if (a.px[i] == b.px[i]) continue;
            diff++;
            int dr = abs((int)((a.px[i] >> 16) & 255) - (int)((b.px[i] >> 16) & 255));
            int dg = abs((int)((a.px[i] >>  8) & 255) - (int)((b.px[i] >>  8) & 255));
            int db = abs((int)( a.px[i]        & 255) - (int)( b.px[i]        & 255));
            if (dr > worst) worst = dr;
            if (dg > worst) worst = dg;
            if (db > worst) worst = db;
        }

        printf("%s: %s (%ld of %zu pixels differ, worst channel error %d)\n",
               diff ? "DIFFERS" : "IDENTICAL", argv[2], (long)diff, n, worst);
        pvr_image_free(&a); pvr_image_free(&b);
        return diff != 0;
    }

    if (argc != 3) { usage(argv[0]); return 2; }

    PvrImage im;
    if (!pvr_image_load(argv[1], &im)) { fprintf(stderr, "%s\n", pvr_image_error); return 1; }
    describe(argv[1], &im);

    int lossless = pvr_count_colors(im.px, (size_t)im.w * im.h, NULL) <= PVR_IMG_MAX_COLORS;
    if (!pvr_image_save(argv[2], im.px, im.w, im.h)) {
        fprintf(stderr, "%s\n", pvr_image_error);
        pvr_image_free(&im);
        return 1;
    }

    printf("  -> %s %s\n", argv[2], lossless ? "(lossless, exact palette)" : "(quantised)");
    pvr_image_free(&im);
    return 0;
}
