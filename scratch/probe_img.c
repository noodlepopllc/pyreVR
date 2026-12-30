/* probe_img.c -- headless checks for pvr_image.h. Not part of the build. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pvr_image.h"

static int fails = 0;

static void check(int ok, const char *what) {
    printf("%s  %s%s\n", ok ? "PASS" : "FAIL", what, ok ? "" : "   <-- ");
    if (!ok && pvr_image_error) printf("      %s\n", pvr_image_error);
    if (!ok) fails++;
}

static int cmp_px(const uint32_t *a, const uint32_t *b, size_t n, size_t *first_diff) {
    for (size_t i = 0; i < n; i++)
        if (a[i] != b[i]) { if (first_diff) *first_diff = i; return 0; }
    if (first_diff) *first_diff = (size_t)-1;
    return 1;
}

static long file_bytes(const char *p) {
    FILE *f = fopen(p, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fclose(f);
    return n;
}

/* ---- the images the checks are built from ---- */

#define W 320
#define H 200
static uint32_t img[W * H];

static void flat_blocks(void) {           /* 6 flat colours, plus one >= 0xC0 to trip the RLE rule */
    uint32_t cols[6] = { 0x000000, 0x00FF00, 0x0000FF, 0xFF0000, 0xC0C0C0, 0xFFFFFF };
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            img[y * W + x] = cols[(x / 40 + y / 40) % 6];
}

static void wide_run(void) {              /* one row of 320 identical pixels: runs must chunk at 63 */
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            img[y * W + x] = (y == 7) ? 0x123456 : 0x000000;
}

static void gradient(void) {              /* far more than 256 colours */
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            img[y * W + x] = (uint32_t)(((x * 255) / (W - 1)) << 16) |
                             (((y * 255) / (H - 1)) << 8) |
                             (((x + y) * 255) / (W + H - 2));
}

/* ------------------------------------------------------------------ */

static void round_trip(const char *label, int w, int h, const uint32_t *px) {
    size_t n = (size_t)w * h;

    if (!pvr_pcx_write("scratch/rt.pcx", px, w, h)) { check(0, label); return; }

    PvrImage im;
    if (!pvr_pcx_read("scratch/rt.pcx", &im)) { check(0, label); return; }

    int dims = (im.w == w && im.h == h);
    size_t at;
    int same = dims && cmp_px(im.px, px, n, &at);

    if (same) {
        check(1, label);
    } else {
        printf("FAIL  %s  (%dx%d read as %dx%d, first diff at %ld: %06X vs %06X)\n",
               label, w, h, im.w, im.h, (long)at,
               at == (size_t)-1 ? 0 : im.px[at], at == (size_t)-1 ? 0 : px[at]);
        fails++;
    }
    pvr_image_free(&im);
}

int main(void) {
    printf("--- pvr_image.h ---\n");

    /* 1. lossless round trip on art that fits a palette */
    flat_blocks();
    round_trip("PCX round trip, 6 flat colours", W, H, img);

    /* 2. an odd width needs an even bytes-per-line, and the pad must not shift the pixels */
    wide_run();
    round_trip("PCX round trip, width 320 (bpl = width)", W, H, img);
    {
        uint32_t odd[15 * 9];
        for (int y = 0; y < 9; y++)
            for (int x = 0; x < 15; x++)
                odd[y * 15 + x] = (x == 7 && y == 4) ? 0xABCDEF : 0x0F0F0F;
        round_trip("PCX round trip, width 15 (bpl = 16, padded)", 15, 9, odd);
    }

    /* 3. a row of 320 identical pixels has to leave as six runs, because a count tops out at 63.
       Every row here is uniform, so the file is exactly 12 data bytes tall per row. */
    wide_run();
    {
        if (!pvr_pcx_write("scratch/rt.pcx", img, W, H)) { check(0, "PCX write of a uniform image"); }
        long bytes = file_bytes("scratch/rt.pcx");
        long want = 128 + 200L * 12 + 769;   /* 6 count/value pairs a row, plus header and palette */
        printf("%s  PCX size matches a 63-chunked RLE (%ld bytes, expected %ld)\n",
               bytes == want ? "PASS" : "FAIL", bytes, want);
        if (bytes != want) fails++;
    }

    /* 4. long run of one value, with the value above the tag threshold */
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            img[y * W + x] = (y % 2) ? 0xC0C0C0 : 0xF0F0F0;
    round_trip("PCX round trip, long runs of values >= 0xC0", W, H, img);

    /* 5. more colours than a palette can hold: quantised, and the error must stay bounded */
    gradient();
    {
        int distinct = pvr_count_colors(img, (size_t)W * H, NULL);
        check(distinct > PVR_IMG_MAX_COLORS, "a gradient really does exceed 256 colours");

        if (!pvr_pcx_write("scratch/grad.pcx", img, W, H)) { check(0, "PCX write of a gradient"); }
        else {
            PvrImage im;
            if (!pvr_pcx_read("scratch/grad.pcx", &im)) { check(0, "PCX read of a gradient"); }
            else {
                int worst = 0;
                for (size_t i = 0; i < (size_t)W * H; i++) {
                    for (int s = 16; s >= 0; s -= 8) {
                        int d = abs((int)((img[i] >> s) & 255) - (int)((im.px[i] >> s) & 255));
                        if (d > worst) worst = d;
                    }
                }
                printf("%s  quantised gradient, worst channel error %d (cube promises 25)\n",
                       worst <= 25 ? "PASS" : "FAIL", worst);
                if (worst > 25) fails++;
                pvr_image_free(&im);
            }
        }
    }

    /* 6. the encoder's bytes, by hand. w=3 h=2 bpl=4: row 0 is three literals, row 1 a run of 4. */
    {
        FILE *f = fopen("scratch/hand.pcx", "wb");
        uint8_t hdr[128] = {0};
        hdr[0] = 10; hdr[1] = 5; hdr[2] = 1; hdr[3] = 8;
        hdr[8] = 2; hdr[10] = 1; hdr[65] = 1; hdr[66] = 4;
        fwrite(hdr, 1, 128, f);
        uint8_t data[] = { 0x01, 0x02, 0x01, 0x00, 0xC4, 0x05 };
        fwrite(data, 1, sizeof(data), f);
        fputc(0x0C, f);
        uint8_t pal[768] = {0};
        pal[1 * 3 + 0] = 10; pal[1 * 3 + 1] = 20; pal[1 * 3 + 2] = 30;
        pal[2 * 3 + 0] = 40; pal[2 * 3 + 1] = 50; pal[2 * 3 + 2] = 60;
        pal[5 * 3 + 0] = 70; pal[5 * 3 + 1] = 80; pal[5 * 3 + 2] = 90;
        fwrite(pal, 1, 768, f);
        fclose(f);

        PvrImage im;
        int ok = pvr_pcx_read("scratch/hand.pcx", &im);
        uint32_t want[6] = { 0x0A141E, 0x28323C, 0x0A141E, 0x46505A, 0x46505A, 0x46505A };
        check(ok && im.w == 3 && im.h == 2 && !memcmp(im.px, want, sizeof(want)),
              "hand-written PCX decodes to the palette colours it says");
        pvr_image_free(&im);
    }

    /* 7. malformed files must be rejected, not decoded into garbage or a hang. Each case keeps a
       valid header and palette trailer and breaks only the pixel data, so it is the DECODER being
       tested rather than the header checks. */
    {
        uint8_t pal[768];
        memset(pal, 0x40, sizeof(pal));

        struct { const char *name; uint8_t data[16]; int ndata; const char *expect; } cases[] = {
            /* rows of 4: the second row stops three pixels short of the header's height */
            { "short",   { 0x01,0x01,0x01,0x01, 0x01,0x01,0x01 }, 7,
              "compressed data ended before the last row" },
            /* 0xC0 is count zero, which encodes nothing and would otherwise spin forever */
            { "zero",    { 0xC4,0x05, 0xC0,0x05 }, 4,
              "compressed data ended before the last row" },
        };

        for (int c = 0; c < 2; c++) {
            char path[64];
            snprintf(path, sizeof(path), "scratch/bad_%s.pcx", cases[c].name);
            FILE *f = fopen(path, "wb");
            uint8_t hdr[128] = {0};
            hdr[0] = 10; hdr[1] = 5; hdr[2] = 1; hdr[3] = 8;
            hdr[8] = 3; hdr[10] = 1; hdr[65] = 1; hdr[66] = 4;
            fwrite(hdr, 1, 128, f);
            fwrite(cases[c].data, 1, (size_t)cases[c].ndata, f);
            fputc(0x0C, f);
            fwrite(pal, 1, 768, f);
            fclose(f);

            PvrImage im;
            int ok = pvr_pcx_read(path, &im);
            printf("%s  a PCX whose data is %s is rejected: \"%s\"\n",
                   (!ok && strstr(pvr_image_error, cases[c].expect)) ? "PASS" : "FAIL",
                   cases[c].name, pvr_image_error);
            if (ok || !strstr(pvr_image_error, cases[c].expect)) fails++;
            pvr_image_free(&im);
        }

        /* and a file whose palette trailer simply is not there */
        FILE *in = fopen("scratch/rt.pcx", "rb"), *out = fopen("scratch/trunc.pcx", "wb");
        fseek(in, 0, SEEK_END);
        long n = ftell(in);
        fseek(in, 0, SEEK_SET);
        uint8_t *b = malloc((size_t)n);
        fread(b, 1, (size_t)n, in);
        fwrite(b, 1, (size_t)(n - 400), out);      /* the trailer goes, and with it the palette */
        fclose(in); fclose(out); free(b);

        PvrImage im;
        int ok = pvr_pcx_read("scratch/trunc.pcx", &im);
        check(!ok, "a PCX with no palette trailer is rejected");
        if (!ok) printf("      \"%s\"\n", pvr_image_error);
        pvr_image_free(&im);
    }

    /* 8. BMP write then read is the identity, including an odd width that needs row padding */
    flat_blocks();
    if (!pvr_bmp_write("scratch/rt.bmp", img, W, H)) check(0, "BMP write");
    else {
        PvrImage im;
        if (!pvr_bmp_read("scratch/rt.bmp", &im)) check(0, "BMP read");
        else {
            size_t at;
            int same = im.w == W && im.h == H && cmp_px(im.px, img, (size_t)W * H, &at);
            check(same, "BMP round trip, 24 bpp");
            pvr_image_free(&im);
        }
    }
    {
        uint32_t odd[7 * 5];
        for (int y = 0; y < 5; y++)
            for (int x = 0; x < 7; x++)
                odd[y * 7 + x] = (uint32_t)((x * 31 + y * 57) * 2731 & 0xFFFFFF);
        if (!pvr_bmp_write("scratch/odd.bmp", odd, 7, 5)) check(0, "BMP write, width 7 (padded rows)");
        else {
            PvrImage im;
            if (!pvr_bmp_read("scratch/odd.bmp", &im)) check(0, "BMP read, width 7");
            else {
                size_t at;
                int same = im.w == 7 && im.h == 5 && cmp_px(im.px, odd, 35, &at);
                check(same, "BMP round trip, width 7 (stride 24, padded)");
                pvr_image_free(&im);
            }
        }
    }

    /* 9. the two codecs have to agree through the pipeline an artist would use */
    flat_blocks();
    pvr_bmp_write("scratch/a.bmp", img, W, H);
    {
        PvrImage im;
        pvr_bmp_read("scratch/a.bmp", &im);
        pvr_pcx_write("scratch/a.pcx", im.px, im.w, im.h);
        pvr_image_free(&im);

        PvrImage back;
        pvr_pcx_read("scratch/a.pcx", &back);
        pvr_bmp_write("scratch/b.bmp", back.px, back.w, back.h);
        pvr_image_free(&back);

        long x = file_bytes("scratch/a.bmp"), y = file_bytes("scratch/b.bmp");
        FILE *fa = fopen("scratch/a.bmp", "rb"), *fb = fopen("scratch/b.bmp", "rb");
        uint8_t ba[4096], bb[4096];
        int identical = (x == y);
        for (;;) {
            size_t na = fread(ba, 1, sizeof(ba), fa), nb = fread(bb, 1, sizeof(bb), fb);
            if (na != nb || (na && memcmp(ba, bb, na) != 0)) { identical = 0; break; }
            if (!na) break;
        }
        fclose(fa); fclose(fb);
        printf("%s  BMP -> PCX -> BMP is byte identical (%ld vs %ld bytes)\n",
               identical ? "PASS" : "FAIL", x, y);
        if (!identical) fails++;
    }

    /* 10. count colours the way the encoder does */
    {
        uint32_t three[6] = { 0x111111, 0x222222, 0x111111, 0x333333, 0x222222, 0x111111 };
        uint32_t list[8] = {0};
        int n = pvr_count_colors(three, 6, list);
        check(n == 3 && list[0] == 0x111111 && list[1] == 0x222222 && list[2] == 0x333333,
              "distinct colour count reports the colours themselves, in first-seen order");

        uint32_t *many = malloc(600 * sizeof(uint32_t));
        for (int i = 0; i < 600; i++) many[i] = (uint32_t)(i * 2654435761u >> 8) & 0xFFFFFF;
        int c = pvr_count_colors(many, 600, NULL);
        printf("%s  colour count signals overflow past 256 rather than wrapping (got %d)\n",
               c == PVR_IMG_MAX_COLORS + 1 ? "PASS" : "FAIL", c);
        if (c != PVR_IMG_MAX_COLORS + 1) fails++;
        free(many);
    }

    /* 11. the BMP paths no writer here produces: an 8-bit indexed file and a 32-bit top-down one.
       Both are built byte by byte, so the reader is checked against the format rather than against
       pvr_bmp_write's idea of it. */
    {
        /* 4x2, 8 bpp, bottom-up, biClrUsed = 3. File row 0 is the BOTTOM of the image, and the
           pixel data starts after the palette, which is what bfOffBits has to say. */
        FILE *f = fopen("scratch/pal8.bmp", "wb");
        uint8_t h24[54] = { 'B','M', 0,0,0,0, 0,0,0,0, 0,0,0,0, 40,0,0,0,
                            4,0,0,0, 2,0,0,0, 1,0, 8,0, 0,0,0,0, 8,0,0,0 };
        uint32_t size = 54 + 1024 + 8, off = 54 + 1024;
        h24[2] = size; h24[3] = size >> 8; h24[4] = size >> 16; h24[5] = size >> 24;
        h24[10] = off; h24[11] = off >> 8; h24[12] = off >> 16; h24[13] = off >> 24;
        uint32_t used = 3;
        h24[46] = used;
        fwrite(h24, 1, 54, f);
        uint8_t pal[1024] = {0};
        pal[0 * 4 + 2] = 255;   /* entry 0: BGRA, so red lives in the third byte */
        pal[1 * 4 + 1] = 255;   /* entry 1: green */
        pal[2 * 4 + 0] = 255;   /* entry 2: blue */
        fwrite(pal, 1, 1024, f);
        uint8_t data[8] = { 2,2,2,2, 0,1,0,1 };
        fwrite(data, 1, 8, f);
        fclose(f);

        PvrImage im;
        uint32_t want[8] = { 0xFF0000, 0x00FF00, 0xFF0000, 0x00FF00, 0x0000FF, 0x0000FF, 0x0000FF, 0x0000FF };
        int ok = pvr_bmp_read("scratch/pal8.bmp", &im);
        if (!ok || im.w != 4 || im.h != 2 || im.colors != 256 || memcmp(im.px, want, sizeof(want))) {
            printf("FAIL  an 8-bit BMP decodes through its palette, bottom-up rows flipped "
                   "(%dx%d, %s, px[0]=%06X px[4]=%06X)\n",
                   im.w, im.h, ok ? "loaded" : pvr_image_error, im.px ? im.px[0] : 0u,
                   im.px ? im.px[4] : 0u);
            fails++;
        } else {
            printf("PASS  an 8-bit BMP decodes through its palette, bottom-up rows flipped\n");
        }
        pvr_image_free(&im);

        /* 3x2, 32 bpp, NEGATIVE height = top-down. Three pixels are 12 bytes, already 4-aligned,
           so there is no padding here at all. */
        f = fopen("scratch/top32.bmp", "wb");
        uint8_t h32[54] = { 'B','M', 0,0,0,0, 0,0,0,0, 54,0,0,0, 40,0,0,0,
                            3,0,0,0, 0,0,0,0, 1,0, 32,0, 0,0,0,0 };
        size = 54 + 24;
        h32[2] = size; h32[3] = size >> 8; h32[4] = size >> 16; h32[5] = size >> 24;
        int32_t nh = -2;
        memcpy(h32 + 22, &nh, 4);
        fwrite(h32, 1, 54, f);
        uint8_t d32[24] = {
            0x11,0x22,0x33,0xFF, 0x44,0x55,0x66,0xFF, 0x77,0x88,0x99,0xFF,
            0xAA,0xBB,0xCC,0xFF, 0x01,0x02,0x03,0xFF, 0x04,0x05,0x06,0xFF
        };
        fwrite(d32, 1, 24, f);
        fclose(f);

        uint32_t want32[6] = { 0x332211, 0x665544, 0x998877, 0xCCBBAA, 0x030201, 0x060504 };
        ok = pvr_bmp_read("scratch/top32.bmp", &im);
        if (!ok || im.w != 3 || im.h != 2 || memcmp(im.px, want32, sizeof(want32))) {
            printf("FAIL  a 32-bit BMP with a negative height reads top-down (%dx%d, first px %06X)\n",
                   im.w, im.h, ok ? im.px[0] : 0u);
            fails++;
        } else {
            printf("PASS  a 32-bit BMP with a negative height reads top-down with the alpha byte dropped\n");
        }
        pvr_image_free(&im);
    }

    /* 12. the layer blits the README shows. The destination has the framebuffer's row stride,
       because that is what they index with, and everything is parked against the top-left corner
       so the off-screen cases are the interesting ones. */
    {
        static uint32_t dst[PVR_WIDTH * PVR_HEIGHT];
#define AT(x, y) dst[(size_t)(y) * PVR_WIDTH + (x)]
        const uint32_t EMPTY = 0x00101010;
        PvrImage im = { 4, 2, NULL, NULL, 0 };
        uint32_t px[8] = { 0x111111, 0x222222, 0x333333, 0x444444,
                           0x555555, 0x666666, 0x777777, 0x000000 };   /* last = the colour key */
        im.px = px;

        for (size_t i = 0; i < sizeof(dst) / sizeof(*dst); i++) dst[i] = EMPTY;
        pvr_blit(dst, &im, -1, -1, -1);       /* the sprite's top-left pixel lands off-screen */
        check(AT(0,0) == 0x666666 && AT(1,0) == 0x777777 && AT(2,0) == 0x000000 &&
              AT(3,0) == EMPTY && AT(0,1) == EMPTY,
              "a blit that starts off-screen clips and copies the pixels that remain");

        for (size_t i = 0; i < sizeof(dst) / sizeof(*dst); i++) dst[i] = EMPTY;
        pvr_blit(dst, &im, 0, 0, 0x000000);
        check(AT(0,1) == 0x555555 && AT(2,1) == 0x777777 && AT(3,1) == EMPTY,
              "the colour key leaves the destination alone and everything else is written");

        for (size_t i = 0; i < sizeof(dst) / sizeof(*dst); i++) dst[i] = EMPTY;
        pvr_blit(dst, &im, PVR_WIDTH - 2, PVR_HEIGHT - 1, -1);   /* hanging off the bottom-right */
        check(AT(PVR_WIDTH - 2, PVR_HEIGHT - 1) == 0x111111 &&
              AT(PVR_WIDTH - 1, PVR_HEIGHT - 1) == 0x222222,
              "a blit past the framebuffer edge stops at the edge");

        /* 4x2 into 4x4: no horizontal change, so every source row has to appear twice, and the
           bottom row's key pixel has to stay a key pixel rather than a blend. */
        for (size_t i = 0; i < sizeof(dst) / sizeof(*dst); i++) dst[i] = EMPTY;
        pvr_stretch(dst, &im, 0, 0, 4, 4, -1);
        check(AT(0,0) == 0x111111 && AT(1,0) == 0x222222 && AT(3,0) == 0x444444 &&
              AT(0,1) == 0x111111 && AT(0,2) == 0x555555 && AT(3,3) == 0x000000,
              "a stretch repeats source pixels instead of smearing between them");

        pvr_stretch(dst, &im, 0, 0, 0, 4, -1);      /* degenerate target: must not divide by zero */
        check(AT(0,0) == 0x111111, "a zero-sized stretch is ignored");
#undef AT
    }

    printf("--- %s (%d failures) ---\n", fails ? "FAILED" : "ALL PASS", fails);
    return fails != 0;
}
