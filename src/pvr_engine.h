#ifndef PVR_ENGINE_H
#define PVR_ENGINE_H

#include <stdint.h>

#define PVR_WIDTH  1280
#define PVR_HEIGHT 720

/* Authoring frame rate. This is the tick the frame-pacing loop waits for (each app paces at
   PVR_FRAME_SEC), i.e. the "counter that fires X times a second". Runtime timing is NOT
   derived from it -- animation integrates measured wall-clock dt -- so playback tempo is
   unchanged no matter what this is set to; raising it only densifies sampling. All runtime
   frame rates are assumed to be whole multiples of it (30/60/120/240), so a keyframe
   boundary always coincides with a rendered tick at any supported rate. Change the pacing
   rate by editing PVR_TARGET_FPS alone. */
#define PVR_TARGET_FPS 30
#define PVR_FRAME_SEC  (1.0 / (double)PVR_TARGET_FPS)

typedef struct { float x, y, z; } Vec3;

typedef struct {
    float x, y, z;
    /* yaw 0 looks along +Z and turns toward +X; pitch is POSITIVE = LOOK DOWN (both verified
       against the rasteriser, not just from the rotation maths). Anything aiming at a subject
       below the camera therefore wants a positive pitch. */
    float yaw, pitch;
    float cy, sy, cp, sp;
} PvrCamera;

void      pvr_set_camera(const PvrCamera *cam);
void      pvr_set_sun(Vec3 dir, float ambient);
void      pvr_set_clear_color(uint32_t rgb);
void      pvr_set_shadow_plane(int enabled, float plane_y, uint32_t shadow_rgb);

/* A frame has three layers, composited in this order:

     1. BACKGROUND  pvr_get_background()  -- draw into it BEFORE pvr_render_frame(). Skybox, sky
        gradients, distant trees, parallax flats. This is not blended over the 3D: on a tile
        renderer there is no separate clear pass, so the background buffer IS the source that
        shows wherever no triangle lands. Drawing here therefore costs a copy, not a blend, and it
        correctly peeks through the gaps between geometry rather than only behind a full-screen
        clear. pvr_set_clear_color just fills this buffer, so a solid-colour sky needs no code.

     2. 3D          pvr_submit_tri / pvr_render_frame, unchanged.

     3. OVERLAY     pvr_get_overlay()     -- draw into it AFTER pvr_render_frame(), then call
        pvr_composite_overlay() to merge it on top. Health bars, gauges, text, cursors. It carries
        alpha in the top byte (0x00 = the 3D shows through, 0xFF = fully opaque UI), so an
        untouched pixel costs nothing and a semi-transparent panel is one colour. pvr_begin_frame
        clears it to transparent so last frame's UI never ghosts into this one.

   The overlay is deliberately a separate buffer and a separate call rather than drawn straight
   into the framebuffer: it lets UI be written once and re-blended, and keeps the pixel format the
   3D pass promises (0x00RRGGBB) separate from the UI format (0xAARRGGBB). */
uint32_t *pvr_get_background(void);
uint32_t *pvr_get_overlay(void);
void      pvr_composite_overlay(void);

/* 2D fills that work on any of the three buffers. A colour is 0xAARRGGBB; pvr_fill_rect writes the
   value verbatim (so it also seeds a background), while the UI helpers below blend using the alpha
   byte only when compositing. pvr_draw_gauge paints a bar whose width is `frac` of the frame -- a
   health/charge meter in one call. pvr_draw_frame_rect is a 1px border for panels. */
void      pvr_fill_rect(uint32_t *buf, int x, int y, int w, int h, uint32_t argb);
void      pvr_draw_frame_rect(uint32_t *buf, int x, int y, int w, int h, uint32_t argb);
void      pvr_draw_gauge(uint32_t *buf, int x, int y, int w, int h, float frac,
                         uint32_t bg_argb, uint32_t fg_argb);

void      pvr_begin_frame(void);
void      pvr_submit_tri(Vec3 w0, Vec3 w1, Vec3 w2, uint32_t base_rgb, int cast_shadow);
void      pvr_render_frame(void);
uint32_t *pvr_get_framebuffer(void);
int       pvr_get_tri_count(void);

#endif /* PVR_ENGINE_H */
