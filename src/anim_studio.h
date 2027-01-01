#ifndef ANIM_STUDIO_H
#define ANIM_STUDIO_H

/* anim_studio.h -- everything needed to turn a character and a clip into a picture.
 *
 * Two programs use this: `anim` (console, no window, for an AI or a script that wants an image it
 * can look at) and `anim_view` (a window, for a person who wants to watch the animation). They share
 * the pose maths, the staging, the cell layout and the sheet assembly, which is the whole point: a
 * frame an AI rendered and a frame a human saw on screen are produced by the same lines of code, so
 * neither can be quietly lying about what the clip does.
 *
 * The rules that make that true:
 *   - Poses come from the same functions the game and the editor use (mannequin_apply_pose /
 *     mannequin_clamp_pose), so a sheet can never show a pose the engine would not play.
 *   - Nothing here opens a file for writing or names a format. A caller passes pixels in or reads
 *     them out of pvr_get_framebuffer(); whether they become a PCX, a BMP or a window is the host's
 *     business, exactly as with the script words.
 *   - Both authored keyframes and interpolated samples are available, because they answer different
 *     questions. Keys show what was authored; samples show what plays, including easing.
 */

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "pvr_engine.h"
#include "mannequin.h"
#include "humanoid_data.h"
#include "asset_io.h"
#include "pvr_image.h"

#define ANIM_CELL_W     320
#define ANIM_CELL_H     320
#define ANIM_SHEET_COLS 4
#define ANIM_MAX_CELLS  32

/* The turntable angle every view uses, in radians. A 3/4 view is the one that matters: it shows
   lateral AND depth displacement at once, where a straight-on view hides one of them entirely. */
#define ANIM_VIEW_YAW   0.62f

/* Which pose a cell shows. */
#define ANIM_KEYS    0   /* the AUTHORED pose of keyframe i, nothing between */
#define ANIM_SAMPLES 1   /* the pose the engine actually plays at evenly spaced times */

typedef struct {
    Mannequin   body;
    TimelineKey keys[MAX_TIMELINE_KEYS];
    int         key_count;
    float       cycle;          /* loop length in seconds, always > 0 */
    int         built_in;       /* 1 when the .char rig was absent and the default mesh was used */
    char        char_path[PYRE_PATH_MAX];
    char        clip_path[PYRE_PATH_MAX];
} AnimDoc;

/* The last reason an animation operation failed, for a tool that has to explain itself. A buffer
   rather than a pointer, because the message quotes a path and strdup is not something to assume in
   tcc's headers. Callers print anim_error(). */
static char g_anim_error[256] = "no animation operation performed yet";

static const char *anim_error(void) { return g_anim_error; }

static const char *anim_fail(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_anim_error, sizeof g_anim_error, fmt, ap);
    va_end(ap);
    return g_anim_error;
}

/* Argument > PYRE_DATA > bare name in the CWD, same resolution every other tool uses. */
static int anim_doc_open(AnimDoc *d, const char *char_override, const char *clip_override) {
    memset(d, 0, sizeof *d);

    /* asset_path's return value is the path; its buffer is only written when PYRE_DATA is set. Keep
       the return value, or the default becomes the empty string rather than the file in the CWD. */
    char bc[PYRE_PATH_MAX], bk[PYRE_PATH_MAX];
    snprintf(d->char_path, sizeof d->char_path, "%s", asset_path(char_override, "character.char", bc, sizeof bc));
    snprintf(d->clip_path, sizeof d->clip_path, "%s", asset_path(clip_override, "anim_clip.anim", bk, sizeof bk));

    if (!load_character_txt(d->char_path, &d->body, (Vec3){0, 0, 0}, 0.0f)) {
        /* No character yet is normal on a fresh checkout, and a clip rendered against the built-in
           mesh is still worth looking at, so this is a note rather than a failure. */
        HumanoidConfig cfg = { .color_idx = {7, 1, 1, 7, 3, 2, 5, 0}, .scale = {1, 1, 1, 1, 1, 1, 1, 1} };
        humanoid_build_skinned(&d->body, (Vec3){0, 0, 0}, 0.0f, &cfg);
        d->built_in = 1;
    }

    if (!load_timeline_txt(d->clip_path, d->keys, &d->key_count)) {
        anim_fail("could not read a timeline from %s", d->clip_path);
        return 0;
    }
    if (d->key_count < 1) return anim_fail("the clip has no keyframes"), 0;

    for (int i = 0; i < d->key_count; i++) d->cycle += d->keys[i].duration;
    if (d->cycle <= 0.001f) d->cycle = 1.0f;
    return 1;
}

static float anim_ease(float t, int curve) {
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    switch (curve) {
        case 1:  return t * t;
        case 2:  { float u = 1.0f - t; return 1.0f - u * u; }
        case 3:  return t * t * (3.0f - 2.0f * t);
        default: return t;
    }
}

/* The pose at one instant of the loop: eased interpolation between keyframes. This is what reveals
   bad in-betweens, popping and easing problems, because it is the pose the engine plays. */
static void anim_pose_at(AnimDoc *d, float t_sec) {
    int count = d->key_count;
    if (count <= 0) return;

    while (t_sec < 0.0f) t_sec += d->cycle;
    while (t_sec >= d->cycle) t_sec -= d->cycle;

    int seg = 0;
    while (seg < count - 1 && t_sec >= d->keys[seg].duration) {
        t_sec -= d->keys[seg].duration;
        seg++;
    }
    int next = (seg + 1) % count;
    float dur = (d->keys[seg].duration > 0.001f) ? d->keys[seg].duration : 0.001f;
    float s = anim_ease(t_sec / dur, d->keys[seg].accel_curve);

    Mannequin *m = &d->body;
    m->pose_root_offset.x = d->keys[seg].pose.root_offset.x + (d->keys[next].pose.root_offset.x - d->keys[seg].pose.root_offset.x) * s;
    m->pose_root_offset.y = d->keys[seg].pose.root_offset.y + (d->keys[next].pose.root_offset.y - d->keys[seg].pose.root_offset.y) * s;
    m->pose_root_offset.z = d->keys[seg].pose.root_offset.z + (d->keys[next].pose.root_offset.z - d->keys[seg].pose.root_offset.z) * s;

    for (int i = 0; i < m->bone_count; i++) {
        m->pose_rot[i].x = d->keys[seg].pose.rot[i].x + (d->keys[next].pose.rot[i].x - d->keys[seg].pose.rot[i].x) * s;
        m->pose_rot[i].y = d->keys[seg].pose.rot[i].y + (d->keys[next].pose.rot[i].y - d->keys[seg].pose.rot[i].y) * s;
        m->pose_rot[i].z = d->keys[seg].pose.rot[i].z + (d->keys[next].pose.rot[i].z - d->keys[seg].pose.rot[i].z) * s;
        m->active_roles[i] = d->keys[seg].bone_roles[i];
    }
    mannequin_clamp_pose(m);
}

/* The AUTHORED pose of one keyframe, with no interpolation at all, so a grid of these is a true
   contact sheet and nothing hides between the frames that were actually keyed. */
static void anim_pose_key(AnimDoc *d, int i) {
    if (i < 0 || i >= d->key_count) i = 0;
    Mannequin *m = &d->body;
    m->pose_root_offset = d->keys[i].pose.root_offset;
    for (int b = 0; b < m->bone_count; b++) {
        m->pose_rot[b]     = d->keys[i].pose.rot[b];
        m->active_roles[b] = d->keys[i].bone_roles[b];
    }
    mannequin_clamp_pose(m);
}

/* One pose, by cell index, in whichever mode the sheet is using. Samples are cell-CENTRED
   ((i + 0.5) / n * cycle) so a looping clip never doubles back onto its first pose. */
static void anim_pose_cell(AnimDoc *d, int mode, int i, int cells) {
    if (mode == ANIM_KEYS) anim_pose_key(d, i);
    else anim_pose_at(d, ((float)i + 0.5f) / (float)cells * d->cycle);
}

/* The lighting and camera every viewer uses. Aimed at the figure's mid-height rather than at the
   pivot, and pitch is positive DOWNWARD (see PvrCamera), which took four attempts to get right and
   is why it lives here instead of in each caller. */
static void anim_stage(float cam_y, float cam_z) {
    PvrCamera cam = { 0.0f, cam_y, -cam_z, 0.0f, (float)atan2(cam_y - 0.9f, cam_z) };
    pvr_set_camera(&cam);
    pvr_set_sun((Vec3){ 0.48f, 0.80f, -0.36f }, 0.34f);
    pvr_set_clear_color(0x00151C28);
    pvr_set_shadow_plane(1, 0.0f, 0x001B2330);
}

/* A checkered floor, so displacement reads: a pose that drifts sideways shows up as the figure
   sliding across the tiles instead of floating in a void. */
static void anim_draw_stage(void) {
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

/* One pose, drawn. The framebuffer is the result; the host decides what to do with it. */
static void anim_render_view(AnimDoc *d, float yaw) {
    d->body.yaw = yaw;
    pvr_begin_frame();
    mannequin_draw(&d->body);
    anim_draw_stage();
    pvr_render_frame();
}

/* Copy the finished 3D view into a cell, nearest-sampling a centred square of the framebuffer.
   Square source, so a cell is always the same shape no matter how big it is asked to be, and the
   first row and column can be a border to make a grid readable. */
static void anim_blit_cell(uint32_t *dst, int dst_stride, int ox, int oy, int cw, int ch, int border) {
    const uint32_t *fb = pvr_get_framebuffer();
    int side = PVR_HEIGHT < PVR_WIDTH ? PVR_HEIGHT : PVR_WIDTH;
    if (2 * (cw < ch ? cw : ch) < side) side = 2 * (cw < ch ? cw : ch);
    int sx0 = (PVR_WIDTH  - side) / 2;
    int sy0 = (PVR_HEIGHT - side) / 2;

    for (int py = 0; py < ch; py++) {
        uint32_t *d = dst + (size_t)(oy + py) * dst_stride + ox;
        const uint32_t *s = fb + (size_t)(sy0 + (py * side) / ch) * PVR_WIDTH + sx0;
        for (int px = 0; px < cw; px++) {
            uint32_t pix = s[(px * side) / cw];
            if (border && (px == 0 || py == 0)) pix = 0x004A6080;   /* the grid's top and left edge */
            d[px] = pix;
        }
    }
}

typedef struct { int cells, cols, rows, w, h; } AnimSheet;

/* How many cells and what grid. The grid is always 4 wide, so 8 gives 4x2 and 16 gives 4x4, which
   keeps every cell the same size across sheets and makes two sheets comparable pixel for pixel. */
static AnimSheet anim_sheet_plan(int mode, int want, int key_count) {
    AnimSheet s;
    int cells = want;
    if (cells <= 0) cells = (mode == ANIM_KEYS) ? key_count : 8;
    if (cells > ANIM_MAX_CELLS) cells = ANIM_MAX_CELLS;
    if (mode == ANIM_KEYS && cells > key_count) cells = key_count;
    if (cells < 1) cells = 1;

    s.cells = cells;
    s.cols  = ANIM_SHEET_COLS;
    s.rows  = (cells + ANIM_SHEET_COLS - 1) / ANIM_SHEET_COLS;
    s.w     = s.cols * ANIM_CELL_W;
    s.h     = s.rows * ANIM_CELL_H;
    return s;
}

/* The whole contact sheet into a caller's buffer of anim_sheet_plan's size. The backdrop is painted
   rather than left as calloc's black so unused trailing cells read as empty stage. */
static void anim_sheet_render(uint32_t *sheet, AnimDoc *d, int mode, AnimSheet plan, float yaw) {
    for (int i = 0; i < plan.w * plan.h; i++) sheet[i] = 0x00151C28;

    for (int i = 0; i < plan.cells; i++) {
        anim_pose_cell(d, mode, i, plan.cells);
        anim_render_view(d, yaw);
        anim_blit_cell(sheet, plan.w, (i % plan.cols) * ANIM_CELL_W, (i / plan.cols) * ANIM_CELL_H,
                       ANIM_CELL_W, ANIM_CELL_H, 1);
    }
}

#endif /* ANIM_STUDIO_H */
