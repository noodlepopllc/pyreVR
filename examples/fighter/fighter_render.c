/* fighter_render.c -- everything painted over the 3D scene: the health bars and round pips in the
 * framebuffer, and the text screens (title, round card, round result, timer) on the window.
 *
 * The bars are drawn into the framebuffer before it is copied to the window, exactly like the 3D
 * geometry. The text is drawn onto the memory DC after that copy but before the single BitBlt, so it
 * rides along in the same blit and never strobes. All of it goes in one frame's worth of drawing.
 */
#include "fighter.h"

void render_hud_bars(uint32_t *fb, int p1_hp, int p2_hp, int wins_p1, int wins_p2) {
    int bar_w = 460, bar_h = 22, y0 = 22;

    int p1_fill = (p1_hp * bar_w) / 100;
    for (int y = y0; y < y0 + bar_h; y++) {
        uint32_t *row = &fb[y * PVR_WIDTH];
        for (int x = 40; x < 40 + bar_w; x++)
            row[x] = (x >= 40 + (bar_w - p1_fill)) ? 0x00E8C538 : 0x00242E3D;
    }
    int p2_x0 = PVR_WIDTH - 40 - bar_w;
    int p2_fill = (p2_hp * bar_w) / 100;
    for (int y = y0; y < y0 + bar_h; y++) {
        uint32_t *row = &fb[y * PVR_WIDTH];
        for (int x = p2_x0; x < p2_x0 + bar_w; x++)
            row[x] = (x < p2_x0 + p2_fill) ? 0x00E8C538 : 0x00242E3D;
    }

    /* Round pips: one square per round needed to win, filled once it is taken. A best-of-three shows
       two per side, so the match state is legible without reading the health bars. */
    int pip = 12, gap = 8, py = y0 + bar_h + 6;
    for (int i = 0; i < ROUNDS_TO_WIN; i++) {
        int on1 = i < wins_p1, on2 = i < wins_p2;
        int px1 = 40 + i * (pip + gap);
        int px2 = PVR_WIDTH - 40 - pip - i * (pip + gap);
        for (int y = py; y < py + pip; y++) {
            uint32_t *row = &fb[y * PVR_WIDTH];
            for (int x = px1; x < px1 + pip; x++) row[x] = on1 ? 0x00E8C538 : 0x003A4658;
            for (int x = px2; x < px2 + pip; x++) row[x] = on2 ? 0x00E8C538 : 0x003A4658;
        }
    }
}

/* Two lazily-created fonts: a display size for the big line, a reading size for the sub line. */
static HFONT big_font(HINSTANCE h) {
    static HFONT f;
    if (!f) f = CreateFontA(-96, 0, 0, 0, FW_BOLD, FALSE, 0, 0, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                            DEFAULT_PITCH | FF_SWISS, "Arial");
    (void)h;
    return f;
}
static HFONT small_font(void) {
    static HFONT f;
    if (!f) f = CreateFontA(-30, 0, 0, 0, FW_NORMAL, FALSE, 0, 0, DEFAULT_CHARSET,
                            OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
                            DEFAULT_PITCH | FF_SWISS, "Arial");
    return f;
}

static void draw_center(HDC dc, int y, HFONT font, COLORREF color, const char *text) {
    SIZE sz;
    HGDIOBJ old = SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, color);
    GetTextExtentPoint32A(dc, text, (int)strlen(text), &sz);
    TextOutA(dc, (PVR_WIDTH - sz.cx) / 2, y, text, (int)strlen(text));
    SelectObject(dc, old);
}

void render_banner(HDC dc, const Game *g) {
    static char buf[64];
    COLORREF bright = RGB(240, 245, 255), gold = RGB(232, 197, 56), dim = RGB(150, 170, 200);

    switch (g->state) {
        case GS_TITLE:
            draw_center(dc, 150, big_font(NULL), gold,   "pyreVR FIGHTER");
            draw_center(dc, 300, small_font(), bright, "PRESS J TO FIGHT");
            draw_center(dc, 360, small_font(), dim,    "A / D Step    W Jump    J Attack    L Guard");
            break;

        case GS_ROUND_INTRO:
            draw_center(dc, 260, big_font(NULL), gold, g->banner_a);
            break;

        case GS_ROUND_END:
            draw_center(dc, 200, big_font(NULL), gold, g->banner_a);
            draw_center(dc, 360, small_font(), bright, g->banner_b);
            break;

        case GS_MATCH_OVER:
            draw_center(dc, 200, big_font(NULL), gold, g->banner_a);
            draw_center(dc, 360, small_font(), bright, g->banner_b);
            draw_center(dc, 420, small_font(), dim,    "PRESS J FOR THE TITLE SCREEN");
            break;

        case GS_FIGHT:
            /* The clock, big and centred, then the live combat line just under the health bars. */
            snprintf(buf, sizeof buf, "%d", (int)g->timer);
            draw_center(dc, 48, big_font(NULL), gold, buf);
            if (g->banner_a && g->banner_a[0])
                draw_center(dc, 54, small_font(), bright, g->banner_a);
            break;
    }
}
