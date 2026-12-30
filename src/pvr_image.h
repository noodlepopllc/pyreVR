#ifndef PVR_IMAGE_H
#define PVR_IMAGE_H

/* pvr_image.h -- stored images: PCX and BMP codecs plus blitting into the frame layers.
 *
 * PCX is the storage format for engine art. It is 8-bit INDEXED with a palette and a trivial
 * run-length encoding, which suits this engine exactly: flat-shaded scenes, sky gradients, HUD
 * panels and sprite atlases are all under 256 colours by construction, so PCX is lossless on them
 * while a PNG would need a DEFLATE and a zlib. Files are tiny and a decoder is a while loop, which
 * matters when the whole project is dependency-free C99 under tcc.
 *
 * The decoded representation is always 0x00RRGGBB in a malloc'd array, so the codecs are the only
 * place a format is understood and everything downstream (layer buffers, the 3D pass, a script's
 * pixel array) sees one thing. PCX stores no alpha, so transparency for UI sprites is a colour key
 * -- index 0 by convention, which the blit helpers take as an argument.
 *
 * BMP exists here for the art pipeline, not for storage: BMP is what every paint program can write,
 * so `anim convert` reads a BMP an artist made and writes the PCX the engine loads. Both directions.
 */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pvr_engine.h"

#define PCX_MARKER 0x0C              /* byte introducing a PCX VGA palette, near the last 769 bytes */
#define PVR_IMG_MAX_COLORS 256

typedef struct {
    int      w, h;
    uint32_t *px;                    /* 0x00RRGGBB, top-down, w*h, owned by the image */

    /* Set when the source carried a palette; `colors` counts palette ENTRIES, so a truecolour BMP
       leaves it 0. Owned by the loader, released by pvr_image_free. */
    uint32_t *palette;
    int      colors;
} PvrImage;

/* The last error, so a tool can explain a failure instead of saying "could not load". */
static const char *pvr_image_error = "no image operation performed yet";

static void pvr_image_free(PvrImage *im) {
    free(im->px);
    free(im->palette);
    im->px = NULL;
    im->palette = NULL;
    im->colors = 0;
}

/* ------------------------------------------------------------------ *
 * distinct-colour bookkeeping
 * ------------------------------------------------------------------ */

#define COLOR_HASH_SLOTS 4096

/* An open-addressed set of colours. Testing a 1280x720 frame against a linear list is 236 million
   compares; this makes "can this be palettised losslessly" a single pass. `overflow` is what makes
   an over-full palette visible: the count alone stops at 256 and would look like a clean fit. */
typedef struct {
    uint32_t list[PVR_IMG_MAX_COLORS];
    int      slot[COLOR_HASH_SLOTS];      /* index+1 into list, 0 = empty */
    int      count;
    int      overflow;
} ColorSet;

static unsigned color_hash(uint32_t c) { return (unsigned)((c * 2654435761u) >> 20) & (COLOR_HASH_SLOTS - 1); }

static void colorset_init(ColorSet *cs) {
    memset(cs->slot, 0, sizeof(cs->slot));
    cs->count = 0;
    cs->overflow = 0;
}

static int colorset_find(const ColorSet *cs, uint32_t c) {
    unsigned i = color_hash(c);
    for (unsigned probes = 0; probes < COLOR_HASH_SLOTS; probes++) {
        int s = (int)((i + probes) & (COLOR_HASH_SLOTS - 1));
        if (!cs->slot[s]) return -1;
        if (cs->list[cs->slot[s] - 1] == c) return cs->slot[s] - 1;
    }
    return -1;
}

/* Adds `c` and returns its index, or PVR_IMG_MAX_COLORS once the palette is full. Overflow keeps a
   legal index so the caller's loop needs no branch; `count`/`overflow` are what reveal it. */
static int colorset_add(ColorSet *cs, uint32_t c) {
    int found = colorset_find(cs, c);
    if (found >= 0) return found;

    unsigned i = color_hash(c);
    for (unsigned probes = 0; probes < COLOR_HASH_SLOTS; probes++) {
        int s = (int)((i + probes) & (COLOR_HASH_SLOTS - 1));
        if (!cs->slot[s]) {
            if (cs->count >= PVR_IMG_MAX_COLORS) { cs->overflow = 1; return PVR_IMG_MAX_COLORS; }
            cs->list[cs->count] = c;
            cs->slot[s] = ++cs->count;
            return cs->count - 1;
        }
    }
    cs->overflow = 1;
    return PVR_IMG_MAX_COLORS;
}

/* Distinct colours, capped: PVR_IMG_MAX_COLORS+1 means "more than a palette can hold". When `list`
   is non-NULL it receives the colours, which ARE the palette on the lossless path. */
static int pvr_count_colors(const uint32_t *px, size_t n, uint32_t *list) {
    ColorSet *cs = malloc(sizeof *cs);
    if (!cs) return PVR_IMG_MAX_COLORS + 1;

    colorset_init(cs);
    for (size_t i = 0; i < n; i++) colorset_add(cs, px[i] & 0x00FFFFFF);

    if (list) memcpy(list, cs->list, (size_t)cs->count * sizeof(uint32_t));
    int count = cs->overflow ? PVR_IMG_MAX_COLORS + 1 : cs->count;
    free(cs);
    return count;
}

/* A uniform 6x6x6 cube plus a grey ramp: 256 entries indexable with no table at all, worst
   per-channel error half a step (25). Used only when an image has more colours than a palette can
   hold, which for this engine means a photograph rather than art. */
static void cube_palette(uint32_t pal[256]) {
    for (int i = 0; i < 216; i++) {
        int r = (i / 36) * 51, g = ((i / 6) % 6) * 51, b = (i % 6) * 51;
        pal[i] = (uint32_t)((r << 16) | (g << 8) | b);
    }
    for (int i = 0; i < 40; i++) {
        int v = (i * 255) / 39;
        pal[216 + i] = (uint32_t)((v << 16) | (v << 8) | v);
    }
}

static int cube_index(uint32_t c) {
    int r = (c >> 16) & 255, g = (c >> 8) & 255, b = c & 255;
    return ((r * 5 + 127) / 255) * 36 + ((g * 5 + 127) / 255) * 6 + ((b * 5 + 127) / 255);
}

/* ------------------------------------------------------------------ *
 * PCX
 * ------------------------------------------------------------------ */

static unsigned pcx_le16(const uint8_t *p) { return (unsigned)(p[0] | (p[1] << 8)); }

/* One scanline as RLE. Counts cap at 63 because the count shares a byte with the 0xC0 tag, and a
   lone value of 0xC0 or above has to go out as a run of one or it reads back as a count. */
static void pcx_rle_row(FILE *f, const uint8_t *row, int len) {
    int i = 0;
    while (i < len) {
        int v = row[i], n = 1;
        while (i + n < len && row[i + n] == v && n < 63) n++;
        if (n > 1 || v >= 0xC0) { fputc(0xC0 | n, f); fputc(v, f); }
        else                    fputc(v, f);
        i += n;
    }
}

static int pvr_pcx_write(const char *path, const uint32_t *px, int w, int h) {
    if (w <= 0 || h <= 0 || w > 65535 || h > 65535) { pvr_image_error = "PCX: dimensions out of range"; return 0; }

    size_t n = (size_t)w * h;
    uint32_t pal[256], list[PVR_IMG_MAX_COLORS];
    int distinct = pvr_count_colors(px, n, list);

    /* The exact path builds the palette, then re-uses the same hash so mapping is O(1) per pixel.
       The cube path needs no map at all, which is why a cube was chosen. */
    ColorSet *cs = NULL;
    int exact = (distinct <= PVR_IMG_MAX_COLORS);
    if (exact) {
        cs = malloc(sizeof *cs);
        if (!cs) { pvr_image_error = "PCX: out of memory"; return 0; }
        colorset_init(cs);
        for (int i = 0; i < distinct; i++) colorset_add(cs, list[i]);
        memcpy(pal, list, (size_t)distinct * sizeof(uint32_t));
    } else {
        cube_palette(pal);
    }

    int bpl = (w + 1) & ~1;            /* PCX scanlines pad to an even byte count, inside the RLE */

    FILE *f = fopen(path, "wb");
    if (!f) { free(cs); pvr_image_error = "PCX: cannot open file for writing"; return 0; }

    uint8_t hdr[128] = {0};
    hdr[0] = 10;                       /* ZSoft magic */
    hdr[1] = 5;                        /* version 5 = RLE with a palette trailer */
    hdr[2] = 1;                        /* encoding: run-length */
    hdr[3] = 8;                        /* bits per pixel */
    hdr[8]  = (uint8_t)(w - 1); hdr[9]  = (uint8_t)((w - 1) >> 8);
    hdr[10] = (uint8_t)(h - 1); hdr[11] = (uint8_t)((h - 1) >> 8);
    hdr[12] = 72; hdr[13] = 72;        /* resolution, unused */
    hdr[65] = 1;                       /* planes */
    hdr[66] = (uint8_t)bpl; hdr[67] = (uint8_t)(bpl >> 8);
    hdr[68] = 1;                       /* a colour palette follows the image */
    if (fwrite(hdr, 1, 128, f) != 128) { fclose(f); free(cs); pvr_image_error = "PCX: short write"; return 0; }

    uint8_t *row = malloc((size_t)bpl);
    if (!row) { fclose(f); free(cs); pvr_image_error = "PCX: out of memory"; return 0; }

    for (int y = 0; y < h; y++) {
        const uint32_t *src = px + (size_t)y * w;
        for (int x = 0; x < w; x++) {
            uint32_t c = src[x] & 0x00FFFFFF;
            row[x] = (uint8_t)(exact ? colorset_find(cs, c) : cube_index(c));
        }
        if (w < bpl) row[w] = 0;
        pcx_rle_row(f, row, bpl);
    }
    free(row);
    free(cs);

    fputc(PCX_MARKER, f);
    for (int i = 0; i < 256; i++) {
        uint32_t c = (i < (exact ? distinct : 256)) ? pal[i] : 0;
        uint8_t rgb[3] = { (uint8_t)((c >> 16) & 255), (uint8_t)((c >> 8) & 255), (uint8_t)(c & 255) };
        fwrite(rgb, 1, 3, f);
    }

    int ok = (ferror(f) == 0);
    fclose(f);
    if (!ok) pvr_image_error = "PCX: write error";
    return ok;
}

static uint8_t *read_whole_file(const char *path, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (len < 0) { fclose(f); return NULL; }

    uint8_t *buf = malloc((size_t)len + 1);
    if (!buf) { fclose(f); return NULL; }

    size_t got = fread(buf, 1, (size_t)len, f);
    fclose(f);
    buf[got] = 0;
    *out_len = got;
    return buf;
}

static int pvr_pcx_read(const char *path, PvrImage *out) {
    memset(out, 0, sizeof(*out));

    size_t len = 0;
    uint8_t *buf = read_whole_file(path, &len);
    if (!buf) { pvr_image_error = "PCX: cannot open file"; return 0; }

    /* Every dimension comes from the header, so all of them must be validated BEFORE anything is
       sized from them. The classic PCX bug is a decoder that trusts the header and then walks off
       the end of the data; both the byte budget and the row/column counters are enforced below. */
    if (len < 128 + 769) { free(buf); pvr_image_error = "PCX: too small to hold a header and a palette"; return 0; }
    if (buf[0] != 10)    { free(buf); pvr_image_error = "PCX: bad manufacturer byte (not a PCX file)"; return 0; }
    if (buf[2] != 1)     { free(buf); pvr_image_error = "PCX: only run-length encoding is supported"; return 0; }
    if (buf[3] != 8)     { free(buf); pvr_image_error = "PCX: only 8 bits per pixel is supported"; return 0; }
    if (buf[65] != 1)    { free(buf); pvr_image_error = "PCX: only a single plane is supported"; return 0; }

    int w = (int)pcx_le16(buf + 8) + 1;
    int h = (int)pcx_le16(buf + 10) + 1;
    int bpl = (int)pcx_le16(buf + 66);

    if (w <= 0 || h <= 0 || w > 65536 || h > 65536) { free(buf); pvr_image_error = "PCX: bad dimensions"; return 0; }
    if (bpl < w || bpl < 1 || (bpl & 1)) { free(buf); pvr_image_error = "PCX: bad bytes-per-line"; return 0; }

    /* A PCX is smaller than the image it holds, so the file size says nothing useful on its own.
       What does bound it is the expansion ratio: a run costs two bytes and yields at most 63, so
       anything claiming more than that from the bytes present is a corrupt or hostile header. */
    size_t data_end = len - 769;
    size_t data_len = data_end - 128;
    if ((size_t)w * (size_t)h > (size_t)64 << 20) {
        free(buf); pvr_image_error = "PCX: dimensions are implausibly large"; return 0;
    }
    if ((size_t)bpl * (size_t)h > data_len * 64 + 64) {
        free(buf); pvr_image_error = "PCX: too little compressed data for the image it claims"; return 0;
    }
    if (buf[len - 769] != PCX_MARKER) {
        free(buf); pvr_image_error = "PCX: no VGA palette trailer (needs an 8bpp version 5 file)"; return 0;
    }

    uint32_t pal[256];
    const uint8_t *q = buf + len - 768;
    for (int i = 0; i < 256; i++, q += 3)
        pal[i] = ((uint32_t)q[0] << 16) | ((uint32_t)q[1] << 8) | q[2];

    /* One row at a time, indices first and colours second. Nothing is sized from the decoded data,
       the run loop stops at data_end whatever the bytes claim, and a run that would cross the end
       of a scanline is clamped: a bad file gets an error, never a write outside these buffers. */
    uint8_t  *row    = malloc((size_t)bpl);
    uint32_t *px     = malloc((size_t)w * h * sizeof(uint32_t));
    uint32_t *palmem = malloc(256 * sizeof(uint32_t));
    if (!row || !px || !palmem) {
        free(row); free(px); free(palmem); free(buf);
        pvr_image_error = "PCX: out of memory";
        return 0;
    }

    size_t pos = 128;
    int truncated = 0;

    for (int y = 0; y < h && !truncated; y++) {
        int x = 0;
        while (x < bpl) {
            if (pos >= data_end) { truncated = 1; break; }
            uint8_t b = buf[pos++];

            int count = 1;
            uint8_t value = b;
            if (b >= 0xC0) {
                count = b & 0x3F;
                if (!count || pos >= data_end) { truncated = 1; break; }   /* 0xC0 encodes nothing */
                value = buf[pos++];
            }
            if (x + count > bpl) count = bpl - x;
            memset(row + x, value, (size_t)count);
            x += count;
        }
        if (truncated) break;

        uint32_t *dst = px + (size_t)y * w;
        for (int x = 0; x < w; x++) dst[x] = pal[row[x]] & 0x00FFFFFF;
    }

    free(buf);
    free(row);
    if (truncated) {
        free(px); free(palmem);
        pvr_image_error = "PCX: compressed data ended before the last row";
        return 0;
    }

    memcpy(palmem, pal, 256 * sizeof(uint32_t));

    out->w = w; out->h = h; out->px = px;
    out->palette = palmem; out->colors = 256;
    return 1;
}

/* ------------------------------------------------------------------ *
 * BMP (24/32-bit truecolour and 8-bit paletted, uncompressed)
 * ------------------------------------------------------------------ */

static unsigned bmp_le32(const uint8_t *p) {
    return (unsigned)p[0] | ((unsigned)p[1] << 8) | ((unsigned)p[2] << 16) | ((unsigned)p[3] << 24);
}

static int pvr_bmp_write(const char *path, const uint32_t *px, int w, int h) {
    if (w <= 0 || h <= 0) { pvr_image_error = "BMP: bad dimensions"; return 0; }

    int stride = (w * 3 + 3) & ~3;                     /* rows pad to a multiple of 4 */
    size_t img = (size_t)stride * h;

    FILE *f = fopen(path, "wb");
    if (!f) { pvr_image_error = "BMP: cannot open file for writing"; return 0; }

    uint32_t file_size = 54 + (uint32_t)img;
    uint8_t hdr[54] = {
        'B','M',
        (uint8_t)file_size, (uint8_t)(file_size >> 8), (uint8_t)(file_size >> 16), (uint8_t)(file_size >> 24),
        0,0,0,0,
        54,0,0,0,
        40,0,0,0,
        (uint8_t)w, (uint8_t)(w >> 8), (uint8_t)(w >> 16), (uint8_t)(w >> 24),
        (uint8_t)h, (uint8_t)(h >> 8), (uint8_t)(h >> 16), (uint8_t)(h >> 24),
        1,0, 24,0, 0,0,0,0,
        (uint8_t)img, (uint8_t)(img >> 8), (uint8_t)(img >> 16), (uint8_t)(img >> 24)
    };
    if (fwrite(hdr, 1, 54, f) != 54) { fclose(f); pvr_image_error = "BMP: short write"; return 0; }

    uint8_t *row = malloc((size_t)stride);
    if (!row) { fclose(f); pvr_image_error = "BMP: out of memory"; return 0; }

    for (int y = h - 1; y >= 0; y--) {                 /* bottom-up: file row 0 is the image bottom */
        const uint32_t *src = px + (size_t)y * w;
        for (int x = 0; x < w; x++) {
            uint32_t c = src[x];
            row[x * 3 + 0] = (uint8_t)(c & 0xFF);
            row[x * 3 + 1] = (uint8_t)((c >> 8) & 0xFF);
            row[x * 3 + 2] = (uint8_t)((c >> 16) & 0xFF);
        }
        for (int x = w * 3; x < stride; x++) row[x] = 0;
        if (fwrite(row, 1, (size_t)stride, f) != (size_t)stride) break;
    }
    free(row);

    int ok = (ferror(f) == 0);
    fclose(f);
    if (!ok) pvr_image_error = "BMP: write error";
    return ok;
}

static int pvr_bmp_read(const char *path, PvrImage *out) {
    memset(out, 0, sizeof(*out));

    size_t len = 0;
    uint8_t *buf = read_whole_file(path, &len);
    if (!buf) { pvr_image_error = "BMP: cannot open file"; return 0; }
    if (len < 54 || buf[0] != 'B' || buf[1] != 'M') {
        free(buf); pvr_image_error = "BMP: bad signature (not a BMP file)"; return 0;
    }

    size_t data_off = bmp_le32(buf + 10);
    int w = (int)bmp_le32(buf + 18);
    int hh = (int)bmp_le32(buf + 22);
    int bpp = (int)(buf[28] | (buf[29] << 8));      /* 28 planes, 30 compression: the DIB starts at 14 */
    int compression = (int)bmp_le32(buf + 30);

    int top_down = (hh < 0);                           /* a negative height means top-down */
    int h = top_down ? -hh : hh;

    if (w <= 0 || h <= 0 || w > 65536 || h > 65536) { free(buf); pvr_image_error = "BMP: bad dimensions"; return 0; }
    if (compression != 0) { free(buf); pvr_image_error = "BMP: compressed images are not supported"; return 0; }
    if (bpp != 24 && bpp != 32 && bpp != 8) { free(buf); pvr_image_error = "BMP: only 8, 24 or 32 bpp is supported"; return 0; }

    int stride = ((w * bpp + 31) / 32) * 4;
    if (data_off >= len || (size_t)stride * (size_t)h > len - data_off) {
        free(buf); pvr_image_error = "BMP: pixel data runs past the end of the file"; return 0;
    }

    uint32_t pal[256], *palmem = NULL;
    if (bpp == 8) {
        unsigned used = bmp_le32(buf + 46);         /* biClrUsed: DIB offset 32, file offset 46 */
        int entries = used ? (int)used : 256;
        if (entries > 256) entries = 256;
        const uint8_t *c = buf + 54;
        if ((size_t)(c - buf) + (size_t)entries * 4 > data_off) {
            free(buf); pvr_image_error = "BMP: palette runs past the pixel data"; return 0;
        }
        for (int i = 0; i < 256; i++)
            pal[i] = (i < entries) ? (((uint32_t)c[i * 4 + 2] << 16) | ((uint32_t)c[i * 4 + 1] << 8) | c[i * 4]) : 0;

        palmem = malloc(256 * sizeof(uint32_t));
        if (!palmem) { free(buf); pvr_image_error = "BMP: out of memory"; return 0; }
        memcpy(palmem, pal, 256 * sizeof(uint32_t));
    }

    uint32_t *px = malloc((size_t)w * h * sizeof(uint32_t));
    if (!px) { free(palmem); free(buf); pvr_image_error = "BMP: out of memory"; return 0; }

    for (int y = 0; y < h; y++) {
        const uint8_t *src = buf + data_off + (size_t)(top_down ? y : h - 1 - y) * stride;
        uint32_t *dst = px + (size_t)y * w;
        if (bpp == 24) {
            for (int x = 0; x < w; x++)
                dst[x] = ((uint32_t)src[x * 3 + 2] << 16) | ((uint32_t)src[x * 3 + 1] << 8) | src[x * 3];
        } else if (bpp == 32) {
            for (int x = 0; x < w; x++)
                dst[x] = ((uint32_t)src[x * 4 + 2] << 16) | ((uint32_t)src[x * 4 + 1] << 8) | src[x * 4];
        } else {
            for (int x = 0; x < w; x++) dst[x] = pal[src[x]];
        }
    }

    free(buf);
    out->w = w; out->h = h; out->px = px;
    out->palette = palmem; out->colors = palmem ? 256 : 0;
    return 1;
}

/* ------------------------------------------------------------------ *
 * by-extension dispatch, and blitting
 * ------------------------------------------------------------------ */

static int ext_is(const char *path, const char *ext) {
    const char *dot = strrchr(path, '.');
    if (!dot) return 0;
    for (int i = 0; ext[i]; i++) {
        char a = dot[i + 1], b = ext[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
        if (a != b) return 0;
    }
    return dot[1 + (int)strlen(ext)] == 0;
}

static int pvr_image_save(const char *path, const uint32_t *px, int w, int h) {
    if (ext_is(path, "pcx")) return pvr_pcx_write(path, px, w, h);
    if (ext_is(path, "bmp")) return pvr_bmp_write(path, px, w, h);
    pvr_image_error = "cannot tell the image format from the file name (use .pcx or .bmp)";
    return 0;
}

static int pvr_image_load(const char *path, PvrImage *out) {
    if (ext_is(path, "pcx")) return pvr_pcx_read(path, out);
    if (ext_is(path, "bmp")) return pvr_bmp_read(path, out);
    pvr_image_error = "cannot tell the image format from the file name (use .pcx or .bmp)";
    return 0;
}

/* Clipped blit into a layer buffer: background flats, HUD panels, sprites. `colorkey` of -1 writes
   every pixel; otherwise a source pixel equal to it leaves the destination alone, which is how a
   PCX gets transparency despite having no alpha channel. */
static void pvr_blit(uint32_t *dst, const PvrImage *im, int x, int y, int colorkey) {
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + im->w > PVR_WIDTH  ? PVR_WIDTH  : x + im->w;
    int y1 = y + im->h > PVR_HEIGHT ? PVR_HEIGHT : y + im->h;
    if (x1 <= x0 || y1 <= y0) return;

    for (int dy = y0; dy < y1; dy++) {
        uint32_t *d = dst + (size_t)dy * PVR_WIDTH + x0;
        const uint32_t *s = im->px + (size_t)(dy - y) * im->w + (x0 - x);
        for (int dx = 0; dx < x1 - x0; dx++)
            if (colorkey < 0 || s[dx] != (uint32_t)colorkey) d[dx] = s[dx];
    }
}

/* Stretched blit, which is how a small authored gradient becomes a sky: authored 256 tall, displayed
   720, and one PCX instead of a per-frame fill loop. */
static void pvr_stretch(uint32_t *dst, const PvrImage *im, int x, int y, int w, int h, int colorkey) {
    if (w <= 0 || h <= 0 || im->w <= 0 || im->h <= 0) return;
    int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
    int x1 = x + w > PVR_WIDTH  ? PVR_WIDTH  : x + w;
    int y1 = y + h > PVR_HEIGHT ? PVR_HEIGHT : y + h;
    if (x1 <= x0 || y1 <= y0) return;

    for (int dy = y0; dy < y1; dy++) {
        uint32_t *d = dst + (size_t)dy * PVR_WIDTH + x0;
        const uint32_t *s = im->px + (size_t)(((long)(dy - y) * im->h) / h) * im->w;
        for (int dx = 0; dx < x1 - x0; dx++) {
            uint32_t c = s[((long)(dx + x0 - x) * im->w) / w];
            if (colorkey < 0 || c != (uint32_t)colorkey) d[dx] = c;
        }
    }
}

#endif /* PVR_IMAGE_H */
