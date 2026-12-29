#ifndef PVR_ENGINE_H
#define PVR_ENGINE_H

#include <stdint.h>

#define PVR_WIDTH  1280
#define PVR_HEIGHT 720

typedef struct { float x, y, z; } Vec3;

typedef struct {
    float x, y, z;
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
