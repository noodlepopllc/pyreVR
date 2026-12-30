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

void      pvr_begin_frame(void);
void      pvr_submit_tri(Vec3 w0, Vec3 w1, Vec3 w2, uint32_t base_rgb, int cast_shadow);
void      pvr_render_frame(void);
uint32_t *pvr_get_framebuffer(void);
int       pvr_get_tri_count(void);

#endif /* PVR_ENGINE_H */
