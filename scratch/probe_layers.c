/* tmp_layers.c -- headless proof of the background / 3D / overlay layering. Console only.
 *
 * The claim has four parts, checked independently:
 *   1. no geometry  -> the whole screen is the background buffer, per pixel
 *   2. full geometry -> geometry wins where it lands, background where it does not
 *   3. set_clear_color alone still clears to that colour (existing apps unchanged)
 *   4. the overlay composites on top -- opaque replaces, partial alpha blends, and a new frame
 *      starts transparent so last frame's UI never ghosts
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include "pvr_engine.h"

static int fails = 0;
static void check(const char *what, int cond) {
    printf("  [%s] %s\n", cond ? "PASS" : "FAIL", what);
    if (!cond) fails++;
}

/* A quad large enough to cover the whole frustum from a camera at the origin looking +Z.
   Winding is the front-facing order verified against the rasteriser earlier (clockwise in screen
   space), so it lights and covers instead of rasterising to nothing. */
static void submit_wall(uint32_t col) {
    Vec3 a = {-20,-20,2}, b = {20,-20,2}, c = {20,20,2}, d = {-20,20,2};
    pvr_submit_tri(a,c,b,col,0);
    pvr_submit_tri(a,d,c,col,0);
}

static uint32_t px(int x, int y) { return pvr_get_framebuffer()[(size_t)y * PVR_WIDTH + x]; }

int main(void) {
    PvrCamera cam = { 0, 0, 0, 0.0f, 0.0f };
    pvr_set_camera(&cam);
    pvr_set_sun((Vec3){0, 0, -1}, 1.0f);       /* straight-on light so a lit colour is predictable */
    pvr_set_shadow_plane(0, 0, 0);

    printf("1. background shows through empty space\n");
    pvr_set_clear_color(0x00102030);
    uint32_t *bg = pvr_get_background();
    /* A two-band sky: warm top half, cool bottom half, nothing else drawn. */
    pvr_fill_rect(bg, 0, 0, PVR_WIDTH, PVR_HEIGHT / 2, 0x00FF8040);
    pvr_fill_rect(bg, 0, PVR_HEIGHT / 2, PVR_WIDTH, PVR_HEIGHT / 2, 0x00204080);
    pvr_begin_frame();
    pvr_render_frame();
    check("top-left pixel is the warm sky band", px(10, 10) == 0x00FF8040);
    check("bottom-right pixel is the cool sky band", px(PVR_WIDTH - 10, PVR_HEIGHT - 10) == 0x00204080);
    check("centre-ish pixel still a background band (no blend, exact value)", px(640, 300) == 0x00FF8040);

    printf("2. geometry occludes the background where it lands\n");
    pvr_begin_frame();
    submit_wall(0x00336699);
    pvr_render_frame();
    check("a covered pixel is the wall, not the sky", px(640, 360) == 0x00336699);
    check("a covered pixel differs from the sky behind it", px(640, 360) != 0x00FF8040);

    printf("3. set_clear_color alone still clears exactly (existing apps)\n");
    pvr_set_clear_color(0x00ABCDEF);
    pvr_begin_frame();
    pvr_render_frame();
    check("empty screen equals the clear colour everywhere sampled",
          px(5, 5) == 0x00ABCDEF && px(1274, 714) == 0x00ABCDEF && px(640, 360) == 0x00ABCDEF);

    printf("4. overlay composites on top of the finished 3D\n");
    pvr_set_clear_color(0x00404040);
    pvr_begin_frame();
    pvr_render_frame();                                     /* fb is flat 0x00404040 */
    uint32_t *ui = pvr_get_overlay();
    pvr_draw_gauge(ui, 100, 100, 200, 30, 0.5f, 0xFF101010, 0xFF00FF00);  /* half-full health bar */
    pvr_draw_frame_rect(ui, 99, 99, 202, 32, 0xFFFFFFFF);                 /* white panel border  */
    /* A known-alpha red patch over the flat grey for the blend check. */
    pvr_fill_rect(ui, 400, 400, 20, 20, 0x80FF0000);
    pvr_composite_overlay();

    check("opaque gauge fill is exactly the foreground green", px(120, 115) == 0x0000FF00);
    check("gauge background (past the 50%) is the panel fill", px(260, 115) == 0x00101010);
    check("gauge frame border drew over the scene (alpha byte stripped by compositing)", px(99, 115) == 0x00FFFFFF);

    uint32_t blended = px(405, 405);
    int br = (blended >> 16) & 255, bg_ = (blended >> 8) & 255, bb = blended & 255;
    /* 0x80 (128) alpha of pure red over 0x404040: (255*128 + 64*127)/255 per channel. */
    int exp_r = (255 * 128 + 64 * 127) / 255, exp_g = (0 * 128 + 64 * 127) / 255;
    check("alpha 0x80 red over grey blends on the red channel", abs(br - exp_r) <= 1);
    check("alpha 0x80 red over grey blends down green",         abs(bg_ - exp_g) <= 1);
    check("alpha 0x80 red over grey blends down blue",          abs(bb - exp_g) <= 1);

    printf("5. a new frame starts transparent (no ghosting)\n");
    uint32_t *after = malloc((size_t)PVR_WIDTH * PVR_HEIGHT * 4);
    memcpy(after, pvr_get_framebuffer(), (size_t)PVR_WIDTH * PVR_HEIGHT * 4);
    pvr_begin_frame();                 /* overlay should be cleared */
    pvr_composite_overlay();           /* composite nothing */
    int ghost = 0;
    for (int i = 0; i < PVR_WIDTH * PVR_HEIGHT; i++) if (pvr_get_framebuffer()[i] != after[i]) ghost++;
    check("compositing an empty overlay changes no pixels", ghost == 0);
    check("the gauge pixel stayed put rather than re-adding", px(120, 115) == 0x0000FF00);
    free(after);

    printf("%s\n", fails ? "FAIL" : "PASS - background, 3D and overlay layer exactly as ordered");
    return fails != 0;
}
