#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include "pvr_engine.h"
#include "mannequin.h"
#include "humanoid_data.h"
#include "asset_io.h"

#define SHEET_COLS 4
#define MAX_CELLS  32
#define CELL_W     320
#define CELL_H     320

static float eval_ease(float t, int curve) {
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    switch (curve) {
        case 1:  return t * t;
        case 2:  { float u = 1.0f - t; return 1.0f - u * u; }
        case 3:  return t * t * (3.0f - 2.0f * t);
        default: return t;
    }
}

/* SAMPLES mode: the pose the engine actually plays at time t, i.e. eased interpolation
   between keyframes. This is what reveals bad in-betweens, popping and easing problems. */
static void eval_clip_at_time(Mannequin *m, const TimelineKey *keys, int count, float t_sec) {
    if (count <= 0) return;
    int seg = 0;
    while (seg < count - 1 && t_sec >= keys[seg].duration) {
        t_sec -= keys[seg].duration;
        seg++;
    }
    int next = (seg + 1) % count;
    float dur = (keys[seg].duration > 0.001f) ? keys[seg].duration : 0.001f;
    float s = eval_ease(t_sec / dur, keys[seg].accel_curve);

    m->pose_root_offset.x = keys[seg].pose.root_offset.x + (keys[next].pose.root_offset.x - keys[seg].pose.root_offset.x) * s;
    m->pose_root_offset.y = keys[seg].pose.root_offset.y + (keys[next].pose.root_offset.y - keys[seg].pose.root_offset.y) * s;
    m->pose_root_offset.z = keys[seg].pose.root_offset.z + (keys[next].pose.root_offset.z - keys[seg].pose.root_offset.z) * s;

    for (int i = 0; i < m->bone_count; i++) {
        m->pose_rot[i].x = keys[seg].pose.rot[i].x + (keys[next].pose.rot[i].x - keys[seg].pose.rot[i].x) * s;
        m->pose_rot[i].y = keys[seg].pose.rot[i].y + (keys[next].pose.rot[i].y - keys[seg].pose.rot[i].y) * s;
        m->pose_rot[i].z = keys[seg].pose.rot[i].z + (keys[next].pose.rot[i].z - keys[seg].pose.rot[i].z) * s;
    }
    mannequin_clamp_pose(m);
}

/* KEYS mode: the AUTHORED pose of one keyframe, no interpolation. A grid of these is a
   true contact sheet, so nothing is hidden between the frames you actually keyed. */
static void eval_key(Mannequin *m, const TimelineKey *k) {
    m->pose_root_offset = k->pose.root_offset;
    for (int i = 0; i < m->bone_count; i++) {
        m->pose_rot[i]   = k->pose.rot[i];
        m->active_roles[i] = k->bone_roles[i];
    }
    mannequin_clamp_pose(m);
}

static void draw_floor_grid(void) {
    float w = 0.60f, start = -3.0f * w;
    for (int gz = 0; gz < 6; gz++) {
        for (int gx = 0; gx < 6; gx++) {
            float x0 = start + gx * w, z0 = start + gz * w;
            float x1 = x0 + w,         z1 = z0 + w;
            uint32_t col = ((gx + gz) & 1) ? 0x003D526B : 0x002E3F54;
            pvr_submit_tri((Vec3){x0,0,z0}, (Vec3){x0,0,z1}, (Vec3){x1,0,z1}, col, 0);
            pvr_submit_tri((Vec3){x0,0,z0}, (Vec3){x1,0,z1}, (Vec3){x1,0,z0}, col, 0);
        }
    }
}

static int write_bmp_24(const char *path, const uint32_t *rgb, int w, int h) {
    FILE *f = fopen(path, "wb");
    if (!f) return 0;
    int row_bytes = w * 3;
    int img_bytes = row_bytes * h;
    int file_size = 54 + img_bytes;

    uint8_t hdr[54] = {
        'B','M', file_size, file_size>>8, file_size>>16, file_size>>24,
        0,0,0,0, 54,0,0,0, 40,0,0,0,
        w, w>>8, w>>16, w>>24, h, h>>8, h>>16, h>>24,
        1,0, 24,0, 0,0,0,0,
        img_bytes, img_bytes>>8, img_bytes>>16, img_bytes>>24
    };
    fwrite(hdr, 1, 54, f);

    for (int y = h - 1; y >= 0; y--) {
        for (int x = 0; x < w; x++) {
            uint32_t c = rgb[y * w + x];
            uint8_t bgr[3] = { (uint8_t)(c & 0xFF), (uint8_t)((c >> 8) & 0xFF), (uint8_t)((c >> 16) & 0xFF) };
            fwrite(bgr, 1, 3, f);
        }
    }
    fclose(f);
    return 1;
}

static void usage(const char *argv0) {
    printf("Usage: %s [-k|--keys | -s|--samples] [-n N] [character.txt] [anim_clip.txt] [out.bmp]\n", argv0);
    printf("  --keys     (default) one cell per AUTHORED keyframe - shows exactly what you keyed.\n");
    printf("  --samples  N evenly spaced INTERPOLATED samples across the loop - shows the motion the\n");
    printf("             engine actually plays, including easing and the in-betweens between keys.\n");
    printf("  -n N       cell count. Default: every keyframe in --keys mode, 8 in --samples mode.\n");
    printf("             The grid is always 4 cells wide, so N=8 gives 4x2 and N=16 gives 4x4.\n");
    printf("  Paths default to the current directory, or to $%s if that is set. Arguments here win\n", PYRE_DATA_ENV);
    printf("             over it. Run with no arguments to use ./character.txt and ./anim_clip.txt.\n");
}

int main(int argc, char **argv) {
    int mode_keys = 1, want_cells = -1;
    const char *pos[3] = { NULL, NULL, NULL };
    int npos = 0;

    /* Flags may appear anywhere; the remaining arguments fill the classic positional
       slots in order, so the original "char clip out" invocation still works unchanged. */
    for (int i = 1; i < argc; i++) {
        if      (!strcmp(argv[i], "-k") || !strcmp(argv[i], "--keys"))    mode_keys = 1;
        else if (!strcmp(argv[i], "-s") || !strcmp(argv[i], "--samples")) mode_keys = 0;
        else if (!strcmp(argv[i], "-n") || !strcmp(argv[i], "--cells")) { if (++i < argc) want_cells = atoi(argv[i]); }
        else if (!strcmp(argv[i], "-h") || !strcmp(argv[i], "--help")) { usage(argv[0]); return 0; }
        else if (npos < 3) pos[npos++] = argv[i];
        else fprintf(stderr, "render_sheet: ignoring extra argument '%s'\n", argv[i]);
    }

    /* Argument > PYRE_DATA > bare name in the CWD (see asset_io.h). */
    char b_char[PYRE_PATH_MAX], b_clip[PYRE_PATH_MAX], b_out[PYRE_PATH_MAX];
    const char *char_path = asset_path(pos[0], "character.txt",  b_char,  sizeof b_char);
    const char *clip_path = asset_path(pos[1], "anim_clip.txt",  b_clip,  sizeof b_clip);
    const char *out_path  = asset_path(pos[2], "walk_sheet.bmp", b_out,   sizeof b_out);

    Mannequin hero;
    if (!load_character_txt(char_path, &hero, (Vec3){0,0,0}, 0.0f)) {
        HumanoidConfig cfg = { .color_idx = {7,1,1,7,3,2,5,0}, .scale = {1,1,1,1,1,1,1,1} };
        humanoid_build_skinned(&hero, (Vec3){0,0,0}, 0.0f, &cfg);
    }

    TimelineKey keys[MAX_TIMELINE_KEYS];
    int key_count = 0;
    if (!load_timeline_txt(clip_path, keys, &key_count)) {
        printf("Failed to load %s\n", clip_path);
        return 1;
    }

    float total_dur = 0.0f;
    for (int i = 0; i < key_count; i++) total_dur += keys[i].duration;
    if (total_dur <= 0.001f) total_dur = 1.0f;

    int cells = (want_cells > 0) ? want_cells : (mode_keys ? key_count : 8);
    if (cells > MAX_CELLS) cells = MAX_CELLS;
    if (mode_keys && cells > key_count) cells = key_count;
    if (cells < 1) cells = 1;

    int sheet_rows = (cells + SHEET_COLS - 1) / SHEET_COLS;
    int sheet_w = SHEET_COLS * CELL_W, sheet_h = sheet_rows * CELL_H;

    uint32_t *sheet = (uint32_t *)calloc((size_t)sheet_w * sheet_h, sizeof(uint32_t));
    if (!sheet) { printf("Out of memory for a %dx%d sheet\n", sheet_w, sheet_h); return 1; }
    /* Paint the backdrop rather than leaving calloc's black, so unused trailing cells
       read as empty stage instead of a black hole in the grid. */
    for (int i = 0; i < sheet_w * sheet_h; i++) sheet[i] = 0x00151C28;

    /* Centred on the figure's mid-height; see the note in char_editor.c about pitch being
       positive downward. A sheet of keyframes is useless if every cell frames the boots. */
    PvrCamera cam = { 0.0f, 1.35f, -3.4f, 0.0f, (float)atan2(1.35f - 0.9f, 3.4f) };
    pvr_set_camera(&cam);
    pvr_set_sun((Vec3){ 0.48f, 0.80f, -0.36f }, 0.34f);
    pvr_set_clear_color(0x00151C28);
    pvr_set_shadow_plane(1, 0.0f, 0x001B2330);

    /* One 3/4 view for every cell. Two rows used to be two camera angles at the same four
       times, which halved the useful information; a single view that shows lateral AND depth
       displacement is worth more than a second angle here. */
    hero.yaw = 0.62f;

    for (int i = 0; i < cells; i++) {
        int r = i / SHEET_COLS, c = i % SHEET_COLS;
        if (mode_keys) {
            eval_key(&hero, &keys[i]);
        } else {
            /* Cell-centred, so a looping clip never doubles back onto its first pose. */
            eval_clip_at_time(&hero, keys, key_count, ((float)i + 0.5f) / (float)cells * total_dur);
        }

        pvr_begin_frame();
        mannequin_draw(&hero);
        draw_floor_grid();
        pvr_render_frame();

        /* Downsample center 640x640 square of 1280x720 framebuffer into 320x320 cell */
        uint32_t *fb = pvr_get_framebuffer();
        int src_x0 = (PVR_WIDTH - 640) / 2;
        int src_y0 = (PVR_HEIGHT - 640) / 2;
        for (int py = 0; py < CELL_H; py++) {
            for (int px = 0; px < CELL_W; px++) {
                uint32_t pix = fb[(src_y0 + py * 2) * PVR_WIDTH + (src_x0 + px * 2)];
                if (px == 0 || py == 0) pix = 0x004A6080; /* Grid border */
                sheet[(size_t)(r * CELL_H + py) * sheet_w + (c * CELL_W + px)] = pix;
            }
        }
    }

    write_bmp_24(out_path, sheet, sheet_w, sheet_h);
    free(sheet);

    printf("Rendered %s (%dx%d, %dx%d grid, %s)\n", out_path, sheet_w, sheet_h, SHEET_COLS, sheet_rows,
           mode_keys ? "authored keyframes" : "interpolated samples");
    if (mode_keys) {
        printf("  %d keyframe(s) in clip, %d shown, %.2fs cycle\n", key_count, cells, total_dur);
        if (key_count > cells)
            printf("  NOTE: showing the first %d of %d keyframes. Use -n %d to show all.\n", cells, key_count, key_count);
    } else {
        printf("  %d interpolated samples across a %.2fs loop of %d keyframe(s)\n", cells, total_dur, key_count);
    }
    return 0;
}
