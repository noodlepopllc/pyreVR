#include <string.h>
#include <math.h>
#include "pvr_engine.h"

#define floorf(x) ((float)floor((double)(x)))
#define ceilf(x)  ((float)ceil((double)(x)))

#define TILE_SIZE   32
#define TILES_X     (PVR_WIDTH / TILE_SIZE)
#define TILES_Y     ((PVR_HEIGHT + TILE_SIZE - 1) / TILE_SIZE)
#define NUM_TILES   (TILES_X * TILES_Y)
#define MAX_TRIS    8192
#define MAX_BIN_LEN 512
#define Z_NEAR      0.25f

typedef struct { float x, y, inv_w; } ScreenVert;

typedef struct {
    ScreenVert v0, v1, v2;
    uint32_t   color;
    int        min_x, max_x, min_y, max_y;
    float bias0, bias1, bias2;
    float dw0_dx, dw0_dy;
    float dw1_dx, dw1_dy;
    float dw2_dx, dw2_dy;
    float iw0, diw_dx, diw_dy;
} Triangle;

static uint32_t g_framebuffer[PVR_WIDTH * PVR_HEIGHT];
static uint32_t g_background[PVR_WIDTH * PVR_HEIGHT]; /* shows through wherever no triangle lands */
static uint32_t g_overlay[PVR_WIDTH * PVR_HEIGHT];     /* 0xAARRGGBB, alpha-blended after the 3D */
static Triangle g_tri_pool[MAX_TRIS];
static int      g_tri_count = 0;

static uint16_t g_tile_bins[NUM_TILES][MAX_BIN_LEN];
static uint16_t g_tile_counts[NUM_TILES];

static PvrCamera g_cam;
static Vec3      g_sun_dir      = { 0.48f, 0.80f, -0.36f };
static float     g_ambient      = 0.32f;
static uint32_t  g_clear_color  = 0x00141A26;
static int       g_shadow_on    = 1;
static float     g_shadow_y     = 0.0f;
static uint32_t  g_shadow_color = 0x001B2330;

/* The two layer buffers are zero-initialised, but the framebuffer's default clear is a dark navy,
   not black. Seeded on first use so an app that never calls pvr_set_clear_color still clears to
   that navy exactly as before, rather than to black. */
static int g_background_seeded = 0;
static void ensure_background(void) {
    if (g_background_seeded) return;
    for (int i = 0; i < PVR_WIDTH * PVR_HEIGHT; i++) g_background[i] = g_clear_color;
    g_background_seeded = 1;
}

void pvr_set_camera(const PvrCamera *cam) {
    g_cam = *cam;
    g_cam.cy = (float)cos(-g_cam.yaw);
    g_cam.sy = (float)sin(-g_cam.yaw);
    g_cam.cp = (float)cos(-g_cam.pitch);
    g_cam.sp = (float)sin(-g_cam.pitch);
}

void pvr_set_sun(Vec3 dir, float ambient) {
    float len = (float)sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
    if (len > 1e-6f) {
        g_sun_dir = (Vec3){ dir.x / len, dir.y / len, dir.z / len };
    }
    g_ambient = ambient;
}

void pvr_set_clear_color(uint32_t rgb) {
    g_clear_color = rgb;
    /* A solid clear IS a background fill, so the two are kept in sync and an app that only ever
       wanted a flat sky needs no background code at all. */
    for (int i = 0; i < PVR_WIDTH * PVR_HEIGHT; i++) g_background[i] = rgb;
    g_background_seeded = 1;
}

void pvr_set_shadow_plane(int enabled, float plane_y, uint32_t shadow_rgb) {
    g_shadow_on    = enabled;
    g_shadow_y     = plane_y;
    g_shadow_color = shadow_rgb;
}

void pvr_begin_frame(void) {
    g_tri_count = 0;
    /* Start every frame with a transparent overlay so UI drawn last frame never ghosts into this
       one. A zero pixel has alpha 0, which compositing skips entirely. */
    memset(g_overlay, 0, sizeof(g_overlay));
}
uint32_t *pvr_get_framebuffer(void) { return g_framebuffer; }
uint32_t *pvr_get_background(void)  { ensure_background(); return g_background; }
uint32_t *pvr_get_overlay(void)     { return g_overlay; }
int pvr_get_tri_count(void)         { return g_tri_count; }

static float top_left_bias(float x0, float y0, float x1, float y1) {
    float dx = x1 - x0, dy = y1 - y0;
    return ((dy == 0.0f && dx < 0.0f) || (dy > 0.0f)) ? 0.0f : -1e-4f;
}

static Vec3 world_to_view(Vec3 p) {
    float dx = p.x - g_cam.x;
    float dy = p.y - g_cam.y;
    float dz = p.z - g_cam.z;

    float x1 =  dx * g_cam.cy + dz * g_cam.sy;
    float z1 = -dx * g_cam.sy + dz * g_cam.cy;
    float y2 =  dy * g_cam.cp - z1 * g_cam.sp;
    float z2 =  dy * g_cam.sp + z1 * g_cam.cp;
    return (Vec3){ x1, y2, z2 };
}

static ScreenVert project_vert(Vec3 v) {
    float inv_w = 1.0f / v.z;
    float fov = 640.0f;
    return (ScreenVert){
        (PVR_WIDTH * 0.5f)  + (v.x * fov * inv_w),
        (PVR_HEIGHT * 0.5f) - (v.y * fov * inv_w),
        inv_w
    };
}

static void push_clipped_tri(Vec3 w0, Vec3 w1, Vec3 w2, uint32_t lit_color) {
    Vec3 in_p[3] = { world_to_view(w0), world_to_view(w1), world_to_view(w2) };
    Vec3 out_p[4];
    int out_cnt = 0, i;

    for (i = 0; i < 3; i++) {
        Vec3 cur = in_p[i], prev = in_p[(i + 2) % 3];
        int cur_in = (cur.z >= Z_NEAR), prev_in = (prev.z >= Z_NEAR);
        if (cur_in != prev_in) {
            float t = (Z_NEAR - prev.z) / (cur.z - prev.z);
            out_p[out_cnt++] = (Vec3){
                prev.x + (cur.x - prev.x) * t,
                prev.y + (cur.y - prev.y) * t,
                Z_NEAR
            };
        }
        if (cur_in) out_p[out_cnt++] = cur;
    }

    if (out_cnt >= 3 && g_tri_count < MAX_TRIS) {
        g_tri_pool[g_tri_count++] = (Triangle){
            .v0 = project_vert(out_p[0]),
            .v1 = project_vert(out_p[1]),
            .v2 = project_vert(out_p[2]),
            .color = lit_color
        };
    }
    if (out_cnt == 4 && g_tri_count < MAX_TRIS) {
        g_tri_pool[g_tri_count++] = (Triangle){
            .v0 = project_vert(out_p[0]),
            .v1 = project_vert(out_p[2]),
            .v2 = project_vert(out_p[3]),
            .color = lit_color
        };
    }
}

void pvr_submit_tri(Vec3 w0, Vec3 w1, Vec3 w2, uint32_t base_rgb, int cast_shadow) {
    float ux = w1.x - w0.x, uy = w1.y - w0.y, uz = w1.z - w0.z;
    float vx = w2.x - w0.x, vy = w2.y - w0.y, vz = w2.z - w0.z;

    float nx = uy * vz - uz * vy;
    float ny = uz * vx - ux * vz;
    float nz = ux * vy - uy * vx;
    float len = (float)sqrt(nx * nx + ny * ny + nz * nz);

    uint32_t lit_color = base_rgb;
    if (len > 1e-6f) {
        float inv_len = 1.0f / len;
        float ndotl = (nx * g_sun_dir.x + ny * g_sun_dir.y + nz * g_sun_dir.z) * inv_len;
        if (ndotl < 0.0f) ndotl = 0.0f;

        float diffuse = 1.0f - g_ambient;
        uint32_t shade = (uint32_t)((g_ambient + diffuse * ndotl) * 256.0f);
        if (shade > 256) shade = 256;

        uint32_t r = (((base_rgb >> 16) & 0xFF) * shade) >> 8;
        uint32_t g = (((base_rgb >>  8) & 0xFF) * shade) >> 8;
        uint32_t b = (( base_rgb        & 0xFF) * shade) >> 8;
        lit_color = (r << 16) | (g << 8) | b;
    }

    push_clipped_tri(w0, w1, w2, lit_color);

    if (g_shadow_on && cast_shadow && ny > 0.0f && g_sun_dir.y > 0.05f &&
        w0.y >= g_shadow_y && w1.y >= g_shadow_y && w2.y >= g_shadow_y) {
        float inv_ly = 1.0f / g_sun_dir.y;
        float sy = g_shadow_y + 0.004f;

        float d0 = (w0.y - g_shadow_y) * inv_ly;
        float d1 = (w1.y - g_shadow_y) * inv_ly;
        float d2 = (w2.y - g_shadow_y) * inv_ly;

        Vec3 s0 = { w0.x - g_sun_dir.x * d0, sy, w0.z - g_sun_dir.z * d0 };
        Vec3 s1 = { w1.x - g_sun_dir.x * d1, sy, w1.z - g_sun_dir.z * d1 };
        Vec3 s2 = { w2.x - g_sun_dir.x * d2, sy, w2.z - g_sun_dir.z * d2 };

        push_clipped_tri(s0, s1, s2, g_shadow_color);
    }
}

static void bin_triangles(void) {
    int i, tx, ty;
    memset(g_tile_counts, 0, sizeof(g_tile_counts));

    for (i = 0; i < g_tri_count; i++) {
        Triangle *t = &g_tri_pool[i];
        float area = (t->v1.x - t->v0.x) * (t->v2.y - t->v0.y) -
                     (t->v1.y - t->v0.y) * (t->v2.x - t->v0.x);
        if (area <= 0.0f) continue;

        float fmin_x = fminf(t->v0.x, fminf(t->v1.x, t->v2.x));
        float fmax_x = fmaxf(t->v0.x, fmaxf(t->v1.x, t->v2.x));
        float fmin_y = fminf(t->v0.y, fminf(t->v1.y, t->v2.y));
        float fmax_y = fmaxf(t->v0.y, fmaxf(t->v1.y, t->v2.y));

        int min_x = (int)floorf(fmin_x + 0.5f);
        int max_x = (int)floorf(fmax_x - 0.5f);
        int min_y = (int)floorf(fmin_y + 0.5f);
        int max_y = (int)floorf(fmax_y - 0.5f);

        if (min_x < 0) min_x = 0;
        if (min_y < 0) min_y = 0;
        if (max_x >= PVR_WIDTH)  max_x = PVR_WIDTH - 1;
        if (max_y >= PVR_HEIGHT) max_y = PVR_HEIGHT - 1;
        if (min_x > max_x || min_y > max_y) continue;

        t->min_x = min_x; t->max_x = max_x;
        t->min_y = min_y; t->max_y = max_y;

        float inv_area = 1.0f / area;
        t->bias0 = top_left_bias(t->v0.x, t->v0.y, t->v1.x, t->v1.y);
        t->bias1 = top_left_bias(t->v1.x, t->v1.y, t->v2.x, t->v2.y);
        t->bias2 = top_left_bias(t->v2.x, t->v2.y, t->v0.x, t->v0.y);

        t->dw0_dx = -(t->v1.y - t->v0.y); t->dw0_dy = (t->v1.x - t->v0.x);
        t->dw1_dx = -(t->v2.y - t->v1.y); t->dw1_dy = (t->v2.x - t->v1.x);
        t->dw2_dx = -(t->v0.y - t->v2.y); t->dw2_dy = (t->v0.x - t->v2.x);

        t->iw0    = t->v0.inv_w;
        t->diw_dx = (t->dw1_dx * t->v0.inv_w + t->dw2_dx * t->v1.inv_w + t->dw0_dx * t->v2.inv_w) * inv_area;
        t->diw_dy = (t->dw1_dy * t->v0.inv_w + t->dw2_dy * t->v1.inv_w + t->dw0_dy * t->v2.inv_w) * inv_area;

        int tx0 = min_x >> 5, tx1 = max_x >> 5;
        int ty0 = min_y >> 5, ty1 = max_y >> 5;

        for (ty = ty0; ty <= ty1; ty++) {
            for (tx = tx0; tx <= tx1; tx++) {
                int tid = ty * TILES_X + tx;
                uint16_t cnt = g_tile_counts[tid];
                if (cnt < MAX_BIN_LEN) {
                    g_tile_bins[tid][cnt] = (uint16_t)i;
                    g_tile_counts[tid] = cnt + 1;
                }
            }
        }
    }
}

void pvr_render_frame(void) {
    float    depth_buf[TILE_SIZE * TILE_SIZE];
    uint16_t tag_buf[TILE_SIZE * TILE_SIZE];
    int tx, ty;

    ensure_background();
    bin_triangles();

    for (ty = 0; ty < TILES_Y; ty++) {
        for (tx = 0; tx < TILES_X; tx++) {
            int tid = ty * TILES_X + tx;
            int bin_len = g_tile_counts[tid];
            int base_x = tx * TILE_SIZE;
            int base_y = ty * TILE_SIZE;
            int end_x  = (base_x + TILE_SIZE <= PVR_WIDTH)  ? (base_x + TILE_SIZE) : PVR_WIDTH;
            int end_y  = (base_y + TILE_SIZE <= PVR_HEIGHT) ? (base_y + TILE_SIZE) : PVR_HEIGHT;
            int max_px = end_x - base_x;
            int max_py = end_y - base_y;
            int i, py, px;

            if (bin_len == 0) {
                /* Nothing here: the background shows straight through. This is a plain row copy, not
                   a blend -- the whole reason the background is a layer and not a quad. */
                for (py = 0; py < max_py; py++)
                    memcpy(&g_framebuffer[(base_y + py) * PVR_WIDTH + base_x],
                           &g_background[(base_y + py) * PVR_WIDTH + base_x],
                           (size_t)max_px * sizeof(uint32_t));
                continue;
            }

            memset(tag_buf, 0xFF, sizeof(tag_buf));

            for (i = 0; i < bin_len; i++) {
                uint16_t tri_id = g_tile_bins[tid][i];
                Triangle *t = &g_tri_pool[tri_id];

                int x0 = (t->min_x > base_x) ? t->min_x : base_x;
                int x1 = (t->max_x < end_x - 1) ? t->max_x : (end_x - 1);
                int y0 = (t->min_y > base_y) ? t->min_y : base_y;
                int y1 = (t->max_y < end_y - 1) ? t->max_y : (end_y - 1);

                int px0 = x0 - base_x, px1 = x1 - base_x;
                int py0 = y0 - base_y, py1 = y1 - base_y;

                float start_x = (float)x0 + 0.5f;
                float start_y = (float)y0 + 0.5f;

                float w0_row = (t->v1.x - t->v0.x) * (start_y - t->v0.y) - (t->v1.y - t->v0.y) * (start_x - t->v0.x) + t->bias0;
                float w1_row = (t->v2.x - t->v1.x) * (start_y - t->v1.y) - (t->v2.y - t->v1.y) * (start_x - t->v1.x) + t->bias1;
                float w2_row = (t->v0.x - t->v2.x) * (start_y - t->v2.y) - (t->v0.y - t->v2.y) * (start_x - t->v2.x) + t->bias2;
                float iw_row = t->iw0 + (start_x - t->v0.x) * t->diw_dx + (start_y - t->v0.y) * t->diw_dy;

                for (py = py0; py <= py1; py++) {
                    float w0 = w0_row, w1 = w1_row, w2 = w2_row, iw = iw_row;
                    int row_off = py * TILE_SIZE;
                    for (px = px0; px <= px1; px++) {
                        if (w0 >= 0.0f && w1 >= 0.0f && w2 >= 0.0f) {
                            int idx = row_off + px;
                            if (tag_buf[idx] == 0xFFFF || iw > depth_buf[idx]) {
                                depth_buf[idx] = iw;
                                tag_buf[idx]   = tri_id;
                            }
                        }
                        w0 += t->dw0_dx; w1 += t->dw1_dx; w2 += t->dw2_dx; iw += t->diw_dx;
                    }
                    w0_row += t->dw0_dy; w1_row += t->dw1_dy; w2_row += t->dw2_dy; iw_row += t->diw_dy;
                }
            }

            for (py = 0; py < max_py; py++) {
                uint32_t *dst = &g_framebuffer[(base_y + py) * PVR_WIDTH + base_x];
                uint32_t *bgr = &g_background[(base_y + py) * PVR_WIDTH + base_x];
                uint16_t *tags = &tag_buf[py * TILE_SIZE];
                for (px = 0; px < max_px; px++) {
                    uint16_t tag = tags[px];
                    dst[px] = (tag == 0xFFFF) ? bgr[px] : g_tri_pool[tag].color;
                }
            }
        }
    }
}

/* ---- layer compositing and 2D fills ---- */

/* Alpha merge of the UI layer onto the finished 3D. Alpha 0 (the memset state) is skipped, so a
   screen with one small health bar costs a compare per pixel and nothing else. */
void pvr_composite_overlay(void) {
    for (int i = 0; i < PVR_WIDTH * PVR_HEIGHT; i++) {
        uint32_t o = g_overlay[i];
        unsigned a = o >> 24;
        if (!a) continue;

        uint32_t d = g_framebuffer[i];
        if (a == 255) { g_framebuffer[i] = o & 0x00FFFFFF; continue; }

        unsigned inv = 255 - a;
        unsigned r = ((o >> 16 & 255) * a + (d >> 16 & 255) * inv) / 255;
        unsigned g = ((o >>  8 & 255) * a + (d >>  8 & 255) * inv) / 255;
        unsigned b = ((o        & 255) * a + (d        & 255) * inv) / 255;
        g_framebuffer[i] = (r << 16) | (g << 8) | b;
    }
}

static void clamp_rect(int *x, int *y, int *w, int *h) {
    if (*x < 0) { *w += *x; *x = 0; }
    if (*y < 0) { *h += *y; *y = 0; }
    if (*x + *w > PVR_WIDTH)  *w = PVR_WIDTH  - *x;
    if (*y + *h > PVR_HEIGHT) *h = PVR_HEIGHT - *y;
    if (*w < 0) *w = 0;
    if (*h < 0) *h = 0;
}

void pvr_fill_rect(uint32_t *buf, int x, int y, int w, int h, uint32_t argb) {
    clamp_rect(&x, &y, &w, &h);
    for (int row = 0; row < h; row++) {
        uint32_t *dst = buf + (size_t)(y + row) * PVR_WIDTH + x;
        for (int col = 0; col < w; col++) dst[col] = argb;
    }
}

void pvr_draw_frame_rect(uint32_t *buf, int x, int y, int w, int h, uint32_t argb) {
    if (w <= 0 || h <= 0) return;
    pvr_fill_rect(buf, x, y, w, 1, argb);
    pvr_fill_rect(buf, x, y + h - 1, w, 1, argb);
    pvr_fill_rect(buf, x, y, 1, h, argb);
    pvr_fill_rect(buf, x + w - 1, y, 1, h, argb);
}

void pvr_draw_gauge(uint32_t *buf, int x, int y, int w, int h, float frac,
                    uint32_t bg_argb, uint32_t fg_argb) {
    if (frac < 0.0f) frac = 0.0f;
    if (frac > 1.0f) frac = 1.0f;
    pvr_fill_rect(buf, x, y, w, h, bg_argb);
    int fill = (int)(frac * (float)w + 0.5f);
    if (fill > 0) pvr_fill_rect(buf, x, y, fill, h, fg_argb);
}
