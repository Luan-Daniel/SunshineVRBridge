/*
 * window_win32.c - full-screen GDI window for the pose mark prototype.
 *
 * Each vsync (paced with DwmFlush) the frame counter is stamped as a pose
 * mark in the top-left corner and printed as text next to it. With --busy a
 * moving pattern fills the rest of the screen so the encoder works as hard
 * as it would on a game.
 */
#include "posemark_window.h"

#include <dwmapi.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <windows.h>

#include "svb/pose_mark.h"

typedef struct monitor_pick {
    int wanted;
    int seen;
    RECT rect;
    BOOL found;
} monitor_pick;

static BOOL CALLBACK on_monitor(HMONITOR mon, HDC dc, LPRECT rect, LPARAM user)
{
    (void)mon;
    (void)dc;
    monitor_pick *p = (monitor_pick *)user;
    if (p->seen == p->wanted) {
        p->rect = *rect;
        p->found = TRUE;
        return FALSE;
    }
    p->seen++;
    return TRUE;
}

static volatile LONG g_quit = 0;

static LRESULT CALLBACK wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_KEYDOWN:
        if (wp == VK_ESCAPE) {
            InterlockedExchange(&g_quit, 1);
        }
        return 0;
    case WM_CLOSE:
    case WM_DESTROY:
        InterlockedExchange(&g_quit, 1);
        return 0;
    case WM_SETCURSOR:
        SetCursor(NULL);
        return TRUE;
    default:
        return DefWindowProcA(hwnd, msg, wp, lp);
    }
}

typedef struct mark_bitmap {
    BITMAPINFO info;
    uint32_t *bgra;
    uint8_t *gray;
    int w, h;
} mark_bitmap;

static svb_status mark_bitmap_init(mark_bitmap *m, int cell_px)
{
    m->w = SVB_MARK_COLS * cell_px;
    m->h = SVB_MARK_ROWS * cell_px;
    m->gray = malloc((size_t)m->w * (size_t)m->h);
    m->bgra = malloc((size_t)m->w * (size_t)m->h * sizeof *m->bgra);
    if (!m->gray || !m->bgra) {
        free(m->gray);
        free(m->bgra);
        return SVB_ERR_NOMEM;
    }
    ZeroMemory(&m->info, sizeof m->info);
    m->info.bmiHeader.biSize = sizeof m->info.bmiHeader;
    m->info.bmiHeader.biWidth = m->w;
    m->info.bmiHeader.biHeight = -m->h; /* top-down */
    m->info.bmiHeader.biPlanes = 1;
    m->info.bmiHeader.biBitCount = 32;
    m->info.bmiHeader.biCompression = BI_RGB;
    return SVB_OK;
}

static void mark_bitmap_draw(mark_bitmap *m, HDC dc, uint32_t id, int cell_px)
{
    svb_mark_render_gray(id, m->gray, (size_t)m->w, cell_px, 0, 255);
    const size_t n = (size_t)m->w * (size_t)m->h;
    for (size_t i = 0; i < n; i++) {
        const uint32_t v = m->gray[i];
        m->bgra[i] = v | (v << 8) | (v << 16);
    }
    SetDIBitsToDevice(dc, 0, 0, (DWORD)m->w, (DWORD)m->h, 0, 0, 0, (UINT)m->h, m->bgra, &m->info,
                      DIB_RGB_COLORS);
}

static void draw_busy(HDC dc, int width, int height, int top, uint32_t frame)
{
    /* Vertical bars scrolling sideways: lots of motion for the encoder. */
    const int bar = 64;
    const int shift = (int)(frame * 8u % (unsigned)(2 * bar));
    for (int x = -2 * bar; x < width; x += bar) {
        const int shade = ((x / bar) & 1) ? 200 : 60;
        HBRUSH br = CreateSolidBrush(RGB(shade, (shade + (int)frame) & 0xFF, 255 - shade));
        RECT r = {x + shift, top, x + shift + bar, height};
        FillRect(dc, &r, br);
        DeleteObject(br);
    }
}

svb_status svb_posemark_window_run(const svb_window_options *opt)
{
    SetProcessDPIAware();
    monitor_pick pick = {opt->monitor, 0, {0, 0, 0, 0}, FALSE};
    EnumDisplayMonitors(NULL, NULL, on_monitor, (LPARAM)&pick);
    if (!pick.found) {
        fprintf(stderr, "monitor %d not found\n", opt->monitor);
        return SVB_ERR_INVALID_ARG;
    }
    const int width = pick.rect.right - pick.rect.left;
    const int height = pick.rect.bottom - pick.rect.top;

    WNDCLASSA wc;
    ZeroMemory(&wc, sizeof wc);
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.lpszClassName = "svb_posemark";
    wc.hbrBackground = (HBRUSH)GetStockObject(BLACK_BRUSH);
    if (!RegisterClassA(&wc)) {
        return SVB_ERR_IO;
    }
    HWND hwnd = CreateWindowExA(WS_EX_TOPMOST, wc.lpszClassName, "svb_posemark",
                                WS_POPUP | WS_VISIBLE, pick.rect.left, pick.rect.top, width, height,
                                NULL, NULL, wc.hInstance, NULL);
    if (!hwnd) {
        return SVB_ERR_IO;
    }

    mark_bitmap mark;
    svb_status st = mark_bitmap_init(&mark, opt->cell_px);
    if (st != SVB_OK) {
        DestroyWindow(hwnd);
        return st;
    }

    HDC dc = GetDC(hwnd);
    HFONT font = CreateFontA(mark.h / 2, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, ANSI_CHARSET,
                             OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, NONANTIALIASED_QUALITY,
                             FIXED_PITCH, "Consolas");
    SelectObject(dc, font);
    SetTextColor(dc, RGB(255, 255, 255));
    SetBkColor(dc, RGB(0, 0, 0));
    SetBkMode(dc, OPAQUE);

    printf("pose mark on monitor %d (%dx%d), cell %d px. Esc quits.\n", opt->monitor, width, height,
           opt->cell_px);

    uint32_t frame = 0;
    LARGE_INTEGER freq, t0, t1;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
    while (!g_quit) {
        MSG msg;
        while (PeekMessageA(&msg, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageA(&msg);
        }
        if (opt->busy_background) {
            draw_busy(dc, width, height, mark.h + 8, frame);
        }
        mark_bitmap_draw(&mark, dc, frame, opt->cell_px);
        char text[32];
        const int len = snprintf(text, sizeof text, " %010lu ", (unsigned long)frame);
        TextOutA(dc, mark.w + 16, mark.h / 4, text, len);
        GdiFlush();
        DwmFlush(); /* wait for the next composition (vsync) */
        frame++;

        if (frame % 600 == 0) {
            QueryPerformanceCounter(&t1);
            const double secs = (double)(t1.QuadPart - t0.QuadPart) / (double)freq.QuadPart;
            printf("frame %lu, %.1f fps\n", (unsigned long)frame, 600.0 / secs);
            t0 = t1;
        }
    }

    DeleteObject(font);
    ReleaseDC(hwnd, dc);
    DestroyWindow(hwnd);
    free(mark.gray);
    free(mark.bgra);
    return SVB_OK;
}
