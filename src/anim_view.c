/* anim_view.c -- the animation and image viewer, for a person. Opens a window.
 *
 * The same rendering as `anim.exe`, behind controls instead of command lines: it plays an
 * anim_clip.anim against a character.char, scrubs through it, and saves any frame it shows. Sharing
 * the core is the point rather than a detail -- a frame saved from this window is byte-identical to
 * the one the console tool would have written for the same pose, so what a person sees and what a
 * test compares can never disagree.
 *
 *   bin/anim_view.exe                        play ./anim_clip.anim with ./character.char
 *   bin/anim_view.exe character.char anim_clip.anim
 *   bin/anim_view.exe picture.pcx            just display an image, PCX or BMP
 *
 * Naming an image file is the other job. PCX is what the engine stores art in and what every tool
 * here writes, and Windows has no viewer for it, so this is one: it displays, zooms without
 * smoothing, and re-writes what is on screen as BMP for anything that cannot read PCX.
 *
 * Keys are polled with GetAsyncKeyState rather than through WM_KEYDOWN, which is what the other
 * tools in this project do: a viewer wants held keys to keep moving something, and polling means the
 * window never needs focus to keep animating.
 */

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include "anim_studio.h"

#define STRIP_H   84                      /* filmstrip cell height, in the lower band */
#define STRIP_TOP (PVR_HEIGHT - 108 - STRIP_H)

typedef struct {
    AnimDoc   doc;
    PvrImage  im;
    int       image_mode;

    uint32_t *strip;                      /* the filmstrip, rendered once per change */
    int       strip_w, strip_h;
    int       strip_dirty;
    int       cells;

    int       samples;                    /* 1 = interpolated time, 0 = authored keyframes */
    float     t;                          /* playhead, seconds into the loop */
    int       playing;
    int       speed_idx;
    float     cam_y, cam_dist, yaw;

    int       zoom;                       /* 0 = fit, otherwise an exact integer multiple */
    int       pan_x, pan_y;

    int       saved;
    char      source[PYRE_PATH_MAX];      /* what was opened, shown in the HUD */
    char      banner[220];
    int       banner_timer;
    const char *load_note;
} View;

static const int SPEEDS[] = { 12, 25, 50, 100 };
#define N_SPEEDS ((int)(sizeof SPEEDS / sizeof *SPEEDS))

static void say(View *v, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(v->banner, sizeof v->banner, fmt, ap);
    va_end(ap);
    v->banner_timer = 150;                /* frames; the loop paces at PVR_TARGET_FPS */
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;
    if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

/* One token of the command line, honouring quotes, so paths with spaces work. */
static int next_token(const char **p, char *out, size_t n) {
    const char *s = *p;
    while (*s == ' ' || *s == '\t') s++;
    if (!*s) { *p = s; out[0] = 0; return 0; }

    size_t i = 0;
    if (*s == '"') {
        s++;
        while (*s && *s != '"' && i + 1 < n) out[i++] = *s++;
        if (*s == '"') s++;
    } else {
        while (*s && *s != ' ' && *s != '\t' && i + 1 < n) out[i++] = *s++;
    }
    out[i] = 0;
    *p = s;
    return 1;
}

/* The playhead onto the nearest authored keyframe. In keyframe mode the pose is whatever is keyed,
   so the time has to agree with it or the HUD would read one thing and show another. */
static float key_start(const View *v, int k) {
    float t = 0.0f;
    for (int i = 0; i < k && i < v->doc.key_count; i++) t += v->doc.keys[i].duration;
    return t;
}

static void snap_to_key(View *v, int k) {
    if (k < 0) k += v->doc.key_count;
    if (k >= v->doc.key_count) k %= v->doc.key_count;
    v->t = key_start(v, k);
}

static int key_at(const View *v, float t) {
    float acc = 0.0f;
    for (int k = 0; k < v->doc.key_count; k++) {
        if (t < acc + v->doc.keys[k].duration) return k;
        acc += v->doc.keys[k].duration;
    }
    return v->doc.key_count - 1;
}

/* The filmstrip along the bottom: one pose per cell, so a broken frame is obvious next to its
   neighbours. Rebuilt only when something it depends on changes, because each cell is a full render
   and eight of them every frame would put the window's own frame budget on the wrong side of the
   screen. */
static void strip_rebuild(View *v) {
    int n = v->cells;
    int cw = (PVR_WIDTH - 32) / n;

    if (!v->strip || v->strip_w != cw * n) {
        free(v->strip);
        v->strip_w = cw * n;
        v->strip_h = STRIP_H;
        v->strip = malloc((size_t)v->strip_w * v->strip_h * sizeof(uint32_t));
        if (!v->strip) return;
    }

    anim_stage(1.35f, 3.4f);
    for (int i = 0; i < n; i++) {
        if (v->samples) anim_pose_at(&v->doc, ((float)i + 0.5f) / (float)n * v->doc.cycle);
        else            anim_pose_key(&v->doc, (int)((long)i * v->doc.key_count / n));
        anim_render_view(&v->doc, v->yaw);
        anim_blit_cell(v->strip, v->strip_w, i * cw, 0, cw, STRIP_H, 1);
    }
    v->strip_dirty = 0;
}

static void strip_paste(const View *v) {
    if (!v->strip) return;

    int cw = v->strip_w / v->cells;
    for (int row = 0; row < STRIP_H; row++) {
        uint32_t *d = pvr_get_overlay() + (size_t)(STRIP_TOP + row) * PVR_WIDTH + 16;
        const uint32_t *s = v->strip + (size_t)row * v->strip_w;
        for (int px = 0; px < v->strip_w; px++) d[px] = 0xFF000000u | s[px];
    }

    int key = key_at(v, v->t);
    for (int i = 0; i < v->cells; i++)
        pvr_draw_frame_rect(pvr_get_overlay(), 16 + i * cw - 1, STRIP_TOP - 1, cw + 2, STRIP_H + 2,
                            (!v->samples && i == key) ? 0xFF60F596u : 0xFF3D526Bu);

    float frac = v->doc.cycle > 0 ? v->t / v->doc.cycle : 0;
    if (frac < 0) frac = 0;
    if (frac > 1) frac = 1;
    pvr_fill_rect(pvr_get_overlay(), 16 + (int)(frac * v->strip_w) - 1, STRIP_TOP - 7, 3, STRIP_H + 14,
                  0xFFFFFFFFu);
}

/* The HUD is built out of pieces rather than one big format string. tcc's printf-family calls go
   wrong when a long argument list mixes doubles, %% and %s -- the arguments land in the wrong slots
   and the frame is left unbalanced, which shows up as garbage numbers here and a segfault there. Two
   arguments per call, no doubles, no percent escapes: times print as milliseconds for the same
   reason, and read no worse for it. */
static char *put(char *p, const char *text) { strcpy(p, text); return p + strlen(text); }
static char *puti(char *p, const char *fmt, int a) { return p + sprintf(p, fmt, a); }
static char *puts_(char *p, const char *fmt, const char *a) { return p + sprintf(p, fmt, a); }

static void draw_hud(const View *v, HDC dc) {
    static char line[1024];
    char *p = line;

    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(235, 242, 255));

    if (v->image_mode) {
        p = put(p, "IMAGE VIEWER  |  ");
        p = puts_(p, "%s  ", v->source);
        p = puti(p, "%dx%d  ", v->im.w);
        p = puti(p, "x%d  |  [1] 1:1  [2] 2x  [F] Fit  [+ -] Zoom  [Arrows] Pan  [P] Save the other format  [Esc] Quit", v->im.h);
        TextOutA(dc, 18, 14, line, (int)strlen(line));

        int distinct = pvr_count_colors(v->im.px, (size_t)v->im.w * v->im.h, NULL);
        int tight = distinct <= PVR_IMG_MAX_COLORS;
        SetTextColor(dc, tight ? RGB(165, 195, 230) : RGB(255, 200, 120));
        p = line;
        p = puti(p, "%d distinct colour", distinct);
        p = put(p, distinct == 1 ? "" : "s");
        p = put(p, tight
                ? "  -  fits a PCX palette exactly, so saving is lossless"
                : "  -  more than a PCX palette holds, so saving as PCX quantises to a 6x6x6 cube");
        TextOutA(dc, 18, 38, line, (int)strlen(line));
        return;
    }

    p = line;
    p = put(p, "ANIMATION VIEWER  |  [Space] ");
    p = put(p, v->playing ? "Pause" : "Play");
    p = put(p, "  [, .] Step one frame  [< >] Step one cell  [K] ");
    p = put(p, v->samples ? "switch to keyframes" : "switch to interpolated time");
    TextOutA(dc, 18, 14, line, (int)strlen(line));

    SetTextColor(dc, RGB(165, 195, 230));
    int k = key_at(v, v->t);
    p = line;
    p = puti(p, "t=%dms", (int)(v->t * 1000.0f));
    p = puti(p, " of %dms loop  K", (int)(v->doc.cycle * 1000.0f));
    p = puti(p, " K%d", k);
    p = puti(p, "->K%d  ", (k + 1) % v->doc.key_count);
    p = puti(p, "%d cells  speed ", v->cells);
    p = puti(p, "%d", SPEEDS[v->speed_idx]);
    p = put(p, "/100  ");
    p = puts_(p, "%s", v->source);
    p = put(p, "  [AD] Turn  [WS] Zoom  [Up Dn] Height  [B] Sheet  [P] Save");
    TextOutA(dc, 18, 38, line, (int)strlen(line));

    if (v->load_note) {
        SetTextColor(dc, RGB(255, 200, 120));
        TextOutA(dc, 18, 62, v->load_note, (int)strlen(v->load_note));
    }
}

static void save_view(View *v, const uint32_t *px, int w, int h, int as_bmp, const char *stem) {
    char path[PYRE_PATH_MAX];
    char *q = path;                       /* one argument per call, same reason as the HUD */
    q = put(q, stem);
    q = put(q, as_bmp ? ".bmp" : ".pcx");

    if (pvr_image_save(path, px, w, h)) { v->saved++; say(v, "saved %s", path); }
    else say(v, "could not save: %s", pvr_image_error);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE hPrev, LPSTR cmd, int show) {
    (void)hPrev; (void)show;

    static View v;                        /* 40 KB of Mannequin; not a stack candidate */
    memset(&v, 0, sizeof v);
    v.samples    = 1;
    v.cells      = 8;
    v.speed_idx  = N_SPEEDS - 1;
    v.cam_y      = 1.38f;
    v.cam_dist   = 3.75f;
    v.yaw        = ANIM_VIEW_YAW;
    v.strip_dirty = 1;

    char a[PYRE_PATH_MAX] = "", b[PYRE_PATH_MAX] = "";
    const char *line = cmd ? cmd : "";
    if (next_token(&line, a, sizeof a)) next_token(&line, b, sizeof b);

    if (ext_is(a, "pcx") || ext_is(a, "bmp")) {
        if (!pvr_image_load(a, &v.im)) {
            MessageBoxA(NULL, pvr_image_error, "anim_view", MB_ICONERROR);
            return 1;
        }
        v.image_mode = 1;
        snprintf(v.source, sizeof v.source, "%s", a);
    } else {
        if (!anim_doc_open(&v.doc, a[0] ? a : NULL, b[0] ? b : NULL)) {
            MessageBoxA(NULL, anim_error(), "anim_view", MB_ICONERROR);
            return 1;
        }
        snprintf(v.source, sizeof v.source, "%s", v.doc.clip_path);
        if (v.doc.built_in) v.load_note = "the .char rig is missing, showing the built-in mesh";
    }

    WNDCLASSA wc = {0};
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = "PVR_ANIM_VIEW";
    RegisterClassA(&wc);

    RECT r = {0, 0, PVR_WIDTH, PVR_HEIGHT};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowA("PVR_ANIM_VIEW", "Animation & Image Viewer",
                              WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                              CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                              NULL, NULL, hInst, NULL);

    HDC hdc = GetDC(hwnd);
    HDC mem_dc = CreateCompatibleDC(hdc);
    BITMAPINFO bmi = {0};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = PVR_WIDTH;
    bmi.bmiHeader.biHeight = -PVR_HEIGHT;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void *dib_bits = NULL;
    HBITMAP mem_bmp = CreateDIBSection(mem_dc, &bmi, DIB_RGB_COLORS, &dib_bits, NULL, 0);
    SelectObject(mem_dc, mem_bmp);

    LARGE_INTEGER freq, t_prev, t_now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t_prev);

    int p_space=0, p_k=0, p_comma=0, p_dot=0, p_left=0, p_right=0, p_p=0, p_f=0;
    int p_1=0, p_2=0, p_b=0, p_plus=0, p_minus=0, p_up=0, p_down=0;
    int frame = 0;
    MSG msg;

    while (1) {
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) goto done;
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }

        QueryPerformanceCounter(&t_now);
        float dt = (float)(t_now.QuadPart - t_prev.QuadPart) / (float)freq.QuadPart;
        t_prev = t_now;
        if (dt > 0.05f) dt = 0.05f;

        int c_space = (GetAsyncKeyState(VK_SPACE)     & 0x8000) != 0;
        int c_k     = (GetAsyncKeyState('K')          & 0x8000) != 0;
        int c_comma = (GetAsyncKeyState(VK_OEM_COMMA) & 0x8000) != 0;
        int c_dot   = (GetAsyncKeyState(VK_OEM_PERIOD)& 0x8000) != 0;
        int c_left  = (GetAsyncKeyState(VK_LEFT)      & 0x8000) != 0;
        int c_right = (GetAsyncKeyState(VK_RIGHT)     & 0x8000) != 0;
        int c_p     = (GetAsyncKeyState('P')          & 0x8000) != 0;
        int c_f     = (GetAsyncKeyState('F')          & 0x8000) != 0;
        int c_1     = (GetAsyncKeyState('1')          & 0x8000) != 0;
        int c_2     = (GetAsyncKeyState('2')          & 0x8000) != 0;
        int c_b     = (GetAsyncKeyState('B')          & 0x8000) != 0;
        int c_plus  = (GetAsyncKeyState(VK_ADD)       & 0x8000) != 0;
        int c_minus = (GetAsyncKeyState(VK_SUBTRACT)  & 0x8000) != 0
                   || (GetAsyncKeyState(VK_OEM_6)     & 0x8000) != 0;   /* hyphen, for keyboards
                                                                            with no keypad */
        int c_up    = (GetAsyncKeyState(VK_UP)        & 0x8000) != 0;
        int c_down  = (GetAsyncKeyState(VK_DOWN)      & 0x8000) != 0;
        int shift   = (GetAsyncKeyState(VK_SHIFT)     & 0x8000) != 0;

        if (GetAsyncKeyState(VK_ESCAPE) & 0x8000) break;

        if (v.image_mode) {
            /* Zoom and pan first, then draw, then save: saving has to write the pixels on screen at
               the moment the key went down, not the ones from the frame before it. */
            if (c_1 && !p_1)     { v.zoom = 1; say(&v, "1:1, every pixel of the file"); }
            if (c_2 && !p_2)     { v.zoom = 2; say(&v, "2x, nearest neighbour, no smoothing"); }
            if (c_f && !p_f)     { v.zoom = 0; v.pan_x = v.pan_y = 0; say(&v, "fit to window"); }
            if (c_plus && !p_plus  && v.zoom < 8)  { v.zoom = v.zoom ? v.zoom * 2 : 1; }
            if (c_minus && !p_minus && v.zoom > 1) { v.zoom /= 2; }

            int pan = c_left || c_right || c_up || c_down;
            if (c_up && !p_up) v.pan_y += 24;
            if (c_down && !p_down) v.pan_y -= 24;
            if (c_left && !p_left) v.pan_x -= 24;
            if (c_right && !p_right) v.pan_x += 24;
            if (pan) v.zoom = v.zoom ? v.zoom : 1;

            uint32_t *fb = pvr_get_framebuffer();
            for (int i = 0; i < PVR_WIDTH * PVR_HEIGHT; i++) fb[i] = 0x000C1018;

            int w, h;
            if (v.zoom == 0) {
                float ar = (float)v.im.w / (float)v.im.h;
                if (ar >= (float)PVR_WIDTH / (float)PVR_HEIGHT) { w = PVR_WIDTH; h = (int)(PVR_WIDTH / ar); }
                else { h = PVR_HEIGHT; w = (int)(PVR_HEIGHT * ar); }
                pvr_stretch(fb, &v.im, (PVR_WIDTH - w) / 2, (PVR_HEIGHT - h) / 2, w, h, -1);
            } else {
                w = v.im.w * v.zoom; h = v.im.h * v.zoom;
                pvr_stretch(fb, &v.im, (PVR_WIDTH - w) / 2 + v.pan_x, (PVR_HEIGHT - h) / 2 + v.pan_y,
                            w, h, -1);
            }

            if (c_p && !p_p) {
                char stem[PYRE_PATH_MAX];
                snprintf(stem, sizeof stem, "%s", v.source);
                char *dot = strrchr(stem, '.');
                if (dot) *dot = 0;
                save_view(&v, fb, PVR_WIDTH, PVR_HEIGHT, shift, stem);
            }

            memcpy(dib_bits, fb, PVR_WIDTH * PVR_HEIGHT * sizeof(uint32_t));
        } else {
            if (c_space && !p_space) v.playing = !v.playing;
            if (c_k && !p_k) {
                v.samples = !v.samples;
                if (!v.samples) snap_to_key(&v, key_at(&v, v.t));
                v.strip_dirty = 1;
                say(&v, v.samples ? "interpolated time: what the engine plays"
                                  : "authored keyframes: what was keyed");
            }
            if (c_minus && !p_minus && v.speed_idx > 0)        v.speed_idx--;
            if (c_plus && !p_plus && v.speed_idx < N_SPEEDS-1) v.speed_idx++;

            float cell = v.doc.cycle / (float)v.cells;
            if (v.playing) {
                v.t += dt * (float)SPEEDS[v.speed_idx] / 100.0f;
                while (v.t >= v.doc.cycle) v.t -= v.doc.cycle;
            }
            if (c_comma && !p_comma) { v.playing = 0; v.t -= 1.0f / PVR_TARGET_FPS;
                                       if (v.t < 0.0f) v.t += v.doc.cycle; }
            if (c_dot && !p_dot)     { v.playing = 0; v.t += 1.0f / PVR_TARGET_FPS;
                                       while (v.t >= v.doc.cycle) v.t -= v.doc.cycle; }
            if (c_left && !p_left)   { v.playing = 0; v.t -= cell; if (v.t < 0.0f) v.t += v.doc.cycle; }
            if (c_right && !p_right) { v.playing = 0; v.t += cell; while (v.t >= v.doc.cycle) v.t -= v.doc.cycle; }

            if (GetAsyncKeyState('A') & 0x8000) v.yaw -= 1.4f * dt;
            if (GetAsyncKeyState('D') & 0x8000) v.yaw += 1.4f * dt;
            if (GetAsyncKeyState('W') & 0x8000) v.cam_dist += 2.0f * dt;
            if (GetAsyncKeyState('S') & 0x8000) v.cam_dist -= 2.0f * dt;
            if (c_up)   v.cam_y += 1.2f * dt;
            if (c_down) v.cam_y -= 1.2f * dt;

            if (!v.samples) snap_to_key(&v, key_at(&v, v.t));

            if (c_b && !p_b) {
                char stem[PYRE_PATH_MAX];
                snprintf(stem, sizeof stem, "sheet_%dx%d", v.cells,
                         (v.cells + ANIM_SHEET_COLS - 1) / ANIM_SHEET_COLS);
                AnimSheet plan = anim_sheet_plan(v.samples ? ANIM_SAMPLES : ANIM_KEYS,
                                                 v.cells, v.doc.key_count);
                uint32_t *sheet = malloc((size_t)plan.w * plan.h * sizeof(uint32_t));
                if (!sheet) say(&v, "out of memory for a %dx%d sheet", plan.w, plan.h);
                else {
                    anim_stage(1.35f, 3.4f);
                    anim_sheet_render(sheet, &v.doc, v.samples ? ANIM_SAMPLES : ANIM_KEYS, plan, v.yaw);
                    save_view(&v, sheet, plan.w, plan.h, shift, stem);
                    free(sheet);
                    v.strip_dirty = 1;      /* the stage camera moved; the strip must match */
                }
            }

            /* Strip first: every cell is a full render into the shared framebuffer, so they all have
               to happen before the view the viewer is about to look at is drawn over them. */
            if (v.strip_dirty) strip_rebuild(&v);

            anim_stage(v.cam_y, v.cam_dist);
            if (v.samples) anim_pose_at(&v.doc, v.t);
            else           anim_pose_key(&v.doc, key_at(&v, v.t));
            anim_render_view(&v.doc, v.yaw);

            if (c_p && !p_p) {
                char stem[PYRE_PATH_MAX];
                if (v.samples) snprintf(stem, sizeof stem, "frame_t%dms", (int)(v.t * 1000.0f));
                else           snprintf(stem, sizeof stem, "frame_k%d", key_at(&v, v.t));
                save_view(&v, pvr_get_framebuffer(), PVR_WIDTH, PVR_HEIGHT, shift, stem);
            }

            strip_paste(&v);               /* into the overlay, after begin_frame cleared it */
            pvr_draw_gauge(pvr_get_overlay(), 16, PVR_HEIGHT - 40, 360, 14,
                           v.doc.cycle > 0 ? v.t / v.doc.cycle : 0.0f, 0x90000000u, 0xE060F596u);
            pvr_composite_overlay();
            memcpy(dib_bits, pvr_get_framebuffer(), PVR_WIDTH * PVR_HEIGHT * sizeof(uint32_t));
        }

        draw_hud(&v, mem_dc);
        if (v.banner_timer > 0) {
            v.banner_timer--;
            SetTextColor(mem_dc, RGB(110, 245, 150));
            TextOutA(mem_dc, 18, PVR_HEIGHT - 24, v.banner, (int)strlen(v.banner));
        }

        BitBlt(hdc, 0, 0, PVR_WIDTH, PVR_HEIGHT, mem_dc, 0, 0, SRCCOPY);

        for (;;) {
            LARGE_INTEGER w;
            QueryPerformanceCounter(&w);
            double elapsed = (double)(w.QuadPart - t_now.QuadPart) / (double)freq.QuadPart;
            if (elapsed >= PVR_FRAME_SEC) break;
            if ((PVR_FRAME_SEC - elapsed) > 0.002) Sleep(1);
        }

        p_space=c_space; p_k=c_k; p_comma=c_comma; p_dot=c_dot; p_left=c_left; p_right=c_right;
        p_p=c_p; p_f=c_f; p_1=c_1; p_2=c_2; p_b=c_b; p_plus=c_plus; p_minus=c_minus;
        p_up=c_up; p_down=c_down;

        if ((++frame & 15) == 0) {
            char title[200], *tp = title;
            tp = put(tp, v.image_mode ? "Image Viewer | " : "Animation Viewer | ");
            tp = puti(tp, "%d", v.image_mode ? v.im.w : (int)(v.doc.cycle * 1000.0f));
            tp = put(tp, v.image_mode ? "x" : "ms loop |");
            tp = puti(tp, v.image_mode ? "%d" : " %d keys", v.image_mode ? v.im.h : v.doc.key_count);
            tp = puts_(tp, " | %s", v.image_mode ? v.source : (v.playing ? "playing" : "paused"));
            SetWindowTextA(hwnd, title);
        }
    }

done:
    if (v.image_mode) pvr_image_free(&v.im);
    free(v.strip);
    ReleaseDC(hwnd, hdc);
    return 0;
}
