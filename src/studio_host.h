#ifndef STUDIO_HOST_H
#define STUDIO_HOST_H
/* studio_host.h -- the part of an editor that is not the thing being edited.
 *
 * Two programs use this: `char_editor` (shape, colour and rig) and `anim_editor` (keyframes and
 * timing). Before they were split they were one program with an M key switching between them, which
 * meant every keystroke had to be rechecked for which half it belonged to, and both halves shared a
 * window, a frame pacer and a HUD. Those are here instead.
 *
 * What is deliberately NOT here: any file format, and any idea what a keyframe or a part group is.
 * The stage is the same one `anim_studio.h` sets up for the headless tools, so a character framed in
 * an editor is framed identically in a rendered sheet.
 */

#include <windows.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "pvr_engine.h"
#include "mannequin.h"

#define STUDIO_CLASS   "PVR_STUDIO"
#define STUDIO_SUBJECT_Y 0.9f          /* the mannequin's mid-height, what the camera aims at */

typedef struct {
    HWND   hwnd;
    HDC    screen;
    HDC    dc;            /* a memory DC; the viewport is copied in, then the HUD is drawn over it */
    void  *bits;          /* the DIB's pixels, written straight from the framebuffer */
    char   title[256];    /* built one piece at a time; see str_build.h */
} Studio;

/* Menu command ids. Low numbers so an app can spell them without colliding with a control id. */
#define STUDIO_CMD_OPEN   1
#define STUDIO_CMD_OPEN_2 2
#define STUDIO_CMD_SAVE   3
#define STUDIO_CMD_SAVE_AS 4
#define STUDIO_CMD_NEW    5
#define STUDIO_CMD_QUIT   6

/* A menu table is a list of these, ended by an all-zero entry. STUDIO_SEP draws a separator, and is
   NOT the end of the table -- which is why it carries an id of -1 rather than 0. Using {0, NULL} for a
   separator looks obvious, and silently deletes every item after it, Quit included. */
typedef struct { int id; const char *label; } StudioMenuItem;
#define STUDIO_SEP { -1, NULL }

/* A menu pick is stashed here and eaten by the app's own loop. The editors read keys by polling and
   do their work between frames, so a menu item is just another thing that happened since last frame
   -- routing it through a callback instead would run file code in the middle of message handling. */
static int g_studio_command = 0;

/* One window per process, so the window proc can find the back buffer without a message. Set once by
   studio_open and read by WM_PAINT. */
static Studio *g_studio = NULL;

static LRESULT CALLBACK studio_wndproc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == WM_ERASEBKGND) return 1;      /* we repaint every pixel ourselves; erasing flickers */
    if (msg == WM_PAINT) {
        /* Paint from the back buffer instead of just validating. A file dialog dragged across this
           window, or another window moved off it, invalidates the client; letting DefWindowProc
           validate without drawing leaves those exposed pixels showing whatever was underneath until
           the next frame, which reads as a flicker. */
        PAINTSTRUCT ps;
        HDC win = BeginPaint(hwnd, &ps);
        if (g_studio && g_studio->bits)
            BitBlt(win, 0, 0, PVR_WIDTH, PVR_HEIGHT, g_studio->dc, 0, 0, SRCCOPY);
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_COMMAND) { g_studio_command = LOWORD(wp); return 0; }
    if (msg == WM_DESTROY) { PostQuitMessage(0); return 0; }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static int studio_take_command(void) { int c = g_studio_command; g_studio_command = 0; return c; }

/* One top-level menu, appended to whatever the window already has. The popup is intentionally left
   alive: the bar owns it once appended, and destroying it here would leave a dangling submenu. */
static void studio_add_menu(Studio *s, const char *title, const StudioMenuItem *items) {
    HMENU bar = GetMenu(s->hwnd);
    if (!bar) { bar = CreateMenu(); SetMenu(s->hwnd, bar); }

    HMENU pop = CreatePopupMenu();
    for (int i = 0; items[i].id || items[i].label; i++)
        AppendMenuA(pop, items[i].id < 0 ? MF_SEPARATOR : MF_STRING,
                    (UINT_PTR)(items[i].id < 0 ? 0 : items[i].id), items[i].label);
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)pop, title);

    /* A menu attached to a window that is already visible is neither drawn nor given the non-client
       area it needs: the client stays exactly PVR_HEIGHT tall, so the bar would sit on top of the
       framebuffer and eat the bottom of the HUD. Ask for the bar, then hand back the rows it took, so
       the viewport stays pixel-for-pixel the size the framebuffer is. Measured rather than assumed,
       because a menu bar's height is a per-machine DPI setting. */
    DrawMenuBar(s->hwnd);
    for (int tries = 0; tries < 4; tries++) {
        RECT cr, wr;
        int short_by;
        GetClientRect(s->hwnd, &cr);
        short_by = PVR_HEIGHT - (cr.bottom - cr.top);
        if (short_by <= 0) break;
        GetWindowRect(s->hwnd, &wr);
        MoveWindow(s->hwnd, wr.left, wr.top, wr.right - wr.left, wr.bottom - wr.top + short_by, TRUE);
    }
}

/* Returns 0 if the window or its back buffer could not be created, with the reason in the title bar,
   which is the only place left to say it once there is no window to print in. */
static int studio_open(Studio *s, HINSTANCE inst, const char *title) {
    BITMAPINFO bmi = {0};
    WNDCLASSA wc = {0};

    memset(s, 0, sizeof *s);
    g_studio = s;                        /* so WM_PAINT has somewhere to get pixels from */
    wc.lpfnWndProc   = studio_wndproc;
    wc.hInstance     = inst;
    wc.hCursor       = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = STUDIO_CLASS;
    RegisterClassA(&wc);                 /* already registered on the second call: harmless */

    RECT r = {0, 0, PVR_WIDTH, PVR_HEIGHT};
    AdjustWindowRect(&r, WS_OVERLAPPEDWINDOW, FALSE);
    s->hwnd = CreateWindowA(STUDIO_CLASS, title, WS_OVERLAPPEDWINDOW | WS_VISIBLE,
                           CW_USEDEFAULT, CW_USEDEFAULT, r.right - r.left, r.bottom - r.top,
                           NULL, NULL, inst, NULL);
    if (!s->hwnd) return 0;

    s->screen = GetDC(s->hwnd);
    s->dc = CreateCompatibleDC(s->screen);

    bmi.bmiHeader.biSize        = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth       = PVR_WIDTH;
    bmi.bmiHeader.biHeight      = -PVR_HEIGHT;   /* negative: top-down, matching the framebuffer */
    bmi.bmiHeader.biPlanes      = 1;
    bmi.bmiHeader.biBitCount    = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    HBITMAP dib = CreateDIBSection(s->dc, &bmi, DIB_RGB_COLORS, &s->bits, NULL, 0);
    if (!dib) return 0;
    SelectObject(s->dc, dib);
    return 1;
}

/* The frame is handed over in two steps, and the order matters. studio_upload() copies the rendered
 * image into the back buffer; studio_hud() is that same buffer's DC, which is where the HUD belongs;
 * studio_present() puts the whole thing on screen in a single BitBlt.
 *
 * One blit is the whole point. Text drawn straight onto the window DC after the blit is a second,
 * separate paint: the next frame's blit wipes it and it reappears a moment later, which is exactly the
 * flicker that shows up as a HUD that strobes at 30 FPS. Nothing between upload and present should
 * touch the screen. */
static void studio_upload(Studio *s) {
    memcpy(s->bits, pvr_get_framebuffer(), (size_t)PVR_WIDTH * PVR_HEIGHT * sizeof(uint32_t));
}

static HDC studio_hud(Studio *s) { return s->dc; }

static void studio_present(Studio *s) {
    BitBlt(s->screen, 0, 0, PVR_WIDTH, PVR_HEIGHT, s->dc, 0, 0, SRCCOPY);
}

static void studio_text(HDC dc, int x, int y, COLORREF color, const char *text) {
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    TextOutA(dc, x, y, text, (int)strlen(text));
}

/* Same stage as anim_studio.h's anim_stage: pitch is POSITIVE looking down, so aiming at the figure
   is atan2(height - mid, distance) rather than a guessed constant. Keep the two in step. */
static PvrCamera studio_camera_at(float height, float distance) {
    PvrCamera c;
    c.x = 0.0f; c.y = height; c.z = -distance; c.yaw = 0.0f;
    c.pitch = (float)atan2(height - STUDIO_SUBJECT_Y, distance);
    return c;
}

static void studio_stage(const PvrCamera *cam) {
    pvr_set_camera(cam);
    pvr_set_sun((Vec3){ 0.48f, 0.80f, -0.36f }, 0.34f);
    pvr_set_clear_color(0x00151C28);
    pvr_set_shadow_plane(1, 0.0f, 0x001B2330);
}

/* A checkered turntable with a marked rim, so the figure visibly slides when something moves it and
   the pose you are looking at is not quietly drifting off the origin. */
static void studio_pedestal(void) {
    float tile_w = 0.75f, start = -3.0f * tile_w;
    for (int gz = 0; gz < 6; gz++) {
        for (int gx = 0; gx < 6; gx++) {
            float x0 = start + gx * tile_w, z0 = start + gz * tile_w;
            float x1 = x0 + tile_w,         z1 = z0 + tile_w;
            int is_edge = (gx == 0 || gx == 5 || gz == 0 || gz == 5);
            uint32_t col = is_edge ? 0x00D8A838 : (((gx + gz) & 1) ? 0x003D526B : 0x002E3F54);
            pvr_submit_tri((Vec3){x0,0,z0}, (Vec3){x0,0,z1}, (Vec3){x1,0,z1}, col, 0);
            pvr_submit_tri((Vec3){x0,0,z0}, (Vec3){x1,0,z1}, (Vec3){x1,0,z0}, col, 0);
        }
    }
}

/* The selected bone in gold and every active hitbox in red, as a small octahedron at the bone's
   midpoint. Passing -1 draws the hitboxes only, which is what a mesh editor wants: the shape is the
   subject, not the skeleton. */
static void studio_gizmos(const Mannequin *m, int selected_bone) {
    for (int i = 0; i < m->bone_count; i++) {
        int is_sel = (i == selected_bone);
        int is_hit = (m->active_roles[i] == BONE_COLLIDE_HITBOX);
        if (!is_sel && !is_hit) continue;

        Vec3 a = m->world_base[i];
        Vec3 b = m->world_tip[i];
        Vec3 mid = { (a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f, (a.z + b.z) * 0.5f };
        float r = m->bones[i].radius + (is_hit ? 0.055f : 0.035f);
        uint32_t col = is_hit ? 0x00FF3B3B : 0x00FFD24C;

        Vec3 top = { mid.x, mid.y + r, mid.z };
        Vec3 bot = { mid.x, mid.y - r, mid.z };
        Vec3 p0 = { mid.x + r, mid.y, mid.z };
        Vec3 p1 = { mid.x, mid.y, mid.z - r };
        Vec3 p2 = { mid.x - r, mid.y, mid.z };
        Vec3 p3 = { mid.x, mid.y, mid.z + r };

        pvr_submit_tri(p0, p1, top, col, 0);
        pvr_submit_tri(p1, p2, top, col, 0);
        pvr_submit_tri(p2, p3, top, col, 0);
        pvr_submit_tri(p3, p0, top, col, 0);
        pvr_submit_tri(p1, p0, bot, col, 0);
        pvr_submit_tri(p2, p1, bot, col, 0);
        pvr_submit_tri(p3, p2, bot, col, 0);
        pvr_submit_tri(p0, p3, bot, col, 0);
    }
}

static void studio_show_title(Studio *s) { SetWindowTextA(s->hwnd, s->title); }

/* Block until the frame budget is spent, sleeping only while there is real time left to lose. A busy
   wait alone pins a core; a Sleep(1) alone overshoots the 30 FPS tick by the scheduler granularity. */
static void studio_pace(LARGE_INTEGER frame_start, LARGE_INTEGER freq) {
    for (;;) {
        LARGE_INTEGER now;
        QueryPerformanceCounter(&now);
        double elapsed = (double)(now.QuadPart - frame_start.QuadPart) / (double)freq.QuadPart;
        if (elapsed >= PVR_FRAME_SEC) break;
        if ((PVR_FRAME_SEC - elapsed) > 0.002) Sleep(1);
    }
}

/* An edge detector for GetAsyncKeyState polling. The editors read keys by polling rather than by
   WM_KEYDOWN so that a held key keeps moving something; that only works if the code can tell "down
   this frame" from "still down from last frame", which is what these do. */
typedef struct { int was_down; } KeyEdge;
static int key_pressed(KeyEdge *e, int vk) {
    int down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    int just = down && !e->was_down;
    e->was_down = down;
    return just;
}
/* For a key that must repeat while held, e.g. a bone rotation: still polled, but the caller gets to
   see whether this frame is the first one, which is how it avoids re-triggering a discrete action. */
static int key_held(int vk) { return (GetAsyncKeyState(vk) & 0x8000) != 0; }

#endif
