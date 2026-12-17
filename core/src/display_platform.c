#include "svb/display_target.h"

#include <string.h>

#ifdef _WIN32

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <stdio.h>
#include <stdlib.h>

enum { MAX_PATHS = 32, MAX_MODES = 64 };

typedef struct path_info {
    char gdi_name[SVB_DISPLAY_NAME_MAX];
    char friendly[64];
    bool is_virtual;
    LUID adapter;
    UINT32 source_id;
} path_info;

/* Active display paths with their source GDI name, monitor name and output
 * technology. Several paths on one source = that desktop is mirrored. */
static int query_paths(path_info *out, int cap, bool *mirrored)
{
    *mirrored = false;
    UINT32 n_paths = 0;
    UINT32 n_modes = 0;
    if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &n_paths, &n_modes) != ERROR_SUCCESS) {
        return 0;
    }
    if (n_paths > MAX_PATHS) {
        n_paths = MAX_PATHS;
    }
    if (n_modes > MAX_MODES) {
        n_modes = MAX_MODES;
    }
    DISPLAYCONFIG_PATH_INFO *paths = calloc(MAX_PATHS, sizeof *paths);
    DISPLAYCONFIG_MODE_INFO *modes = calloc(MAX_MODES, sizeof *modes);
    int count = 0;
    if (paths && modes &&
        QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &n_paths, paths, &n_modes, modes, NULL) ==
            ERROR_SUCCESS) {
        for (UINT32 i = 0; i < n_paths && count < cap; i++) {
            const DISPLAYCONFIG_PATH_INFO *p = &paths[i];
            path_info *o = &out[count];
            memset(o, 0, sizeof *o);
            o->adapter = p->sourceInfo.adapterId;
            o->source_id = p->sourceInfo.id;

            DISPLAYCONFIG_SOURCE_DEVICE_NAME src;
            memset(&src, 0, sizeof src);
            src.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
            src.header.size = sizeof src;
            src.header.adapterId = p->sourceInfo.adapterId;
            src.header.id = p->sourceInfo.id;
            if (DisplayConfigGetDeviceInfo(&src.header) == ERROR_SUCCESS) {
                (void)WideCharToMultiByte(CP_UTF8, 0, src.viewGdiDeviceName, -1, o->gdi_name,
                                          (int)sizeof o->gdi_name, NULL, NULL);
            }
            DISPLAYCONFIG_TARGET_DEVICE_NAME tgt;
            memset(&tgt, 0, sizeof tgt);
            tgt.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_TARGET_NAME;
            tgt.header.size = sizeof tgt;
            tgt.header.adapterId = p->targetInfo.adapterId;
            tgt.header.id = p->targetInfo.id;
            if (DisplayConfigGetDeviceInfo(&tgt.header) == ERROR_SUCCESS) {
                (void)WideCharToMultiByte(CP_UTF8, 0, tgt.monitorFriendlyDeviceName, -1,
                                          o->friendly, (int)sizeof o->friendly, NULL, NULL);
            }
            const DISPLAYCONFIG_VIDEO_OUTPUT_TECHNOLOGY tech = p->targetInfo.outputTechnology;
            /* IddCx displays (SudoVDA, Virtual Display Driver, Parsec) are "indirect". */
            o->is_virtual = tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INDIRECT_WIRED ||
                            tech == DISPLAYCONFIG_OUTPUT_TECHNOLOGY_INDIRECT_VIRTUAL ||
                            svb_display_name_is_virtual(o->friendly);
            for (int k = 0; k < count; k++) {
                if (out[k].source_id == o->source_id &&
                    out[k].adapter.LowPart == o->adapter.LowPart &&
                    out[k].adapter.HighPart == o->adapter.HighPart) {
                    *mirrored = true;
                }
            }
            count++;
        }
    }
    free(paths);
    free(modes);
    return count;
}

typedef struct enum_ctx {
    svb_monitor_info *out;
    int cap;
    int count;
} enum_ctx;

static BOOL CALLBACK on_monitor(HMONITOR mon, HDC dc, LPRECT rect, LPARAM user)
{
    (void)dc;
    (void)rect;
    enum_ctx *ctx = (enum_ctx *)user;
    if (ctx->count >= ctx->cap) {
        return FALSE;
    }
    MONITORINFOEXW mi;
    memset(&mi, 0, sizeof mi);
    mi.cbSize = sizeof mi;
    if (!GetMonitorInfoW(mon, (MONITORINFO *)&mi)) {
        return TRUE;
    }
    svb_monitor_info *m = &ctx->out[ctx->count++];
    memset(m, 0, sizeof *m);
    (void)WideCharToMultiByte(CP_UTF8, 0, mi.szDevice, -1, m->gdi_name, (int)sizeof m->gdi_name,
                              NULL, NULL);
    m->x = mi.rcMonitor.left;
    m->y = mi.rcMonitor.top;
    m->width = (uint32_t)(mi.rcMonitor.right - mi.rcMonitor.left);
    m->height = (uint32_t)(mi.rcMonitor.bottom - mi.rcMonitor.top);
    m->primary = (mi.dwFlags & MONITORINFOF_PRIMARY) != 0;
    return TRUE;
}

int svb_display_list(svb_monitor_info *out, int cap, bool *mirrored)
{
    bool mir = false;
    path_info paths[MAX_PATHS];
    const int n_paths = query_paths(paths, MAX_PATHS, &mir);
    if (mirrored) {
        *mirrored = mir;
    }
    if (!out || cap <= 0) {
        return 0;
    }
    enum_ctx ctx = {out, cap, 0};
    EnumDisplayMonitors(NULL, NULL, on_monitor, (LPARAM)&ctx);
    for (int i = 0; i < ctx.count; i++) {
        svb_monitor_info *m = &out[i];
        /* A mirrored desktop has one monitor and several paths: name it after
         * all of them, and call it virtual only if every screen is. */
        bool any = false;
        bool all_virtual = true;
        for (int k = 0; k < n_paths; k++) {
            if (_stricmp(paths[k].gdi_name, m->gdi_name) != 0) {
                continue;
            }
            if (!any) {
                (void)snprintf(m->friendly, sizeof m->friendly, "%s", paths[k].friendly);
            } else {
                const size_t len = strlen(m->friendly);
                (void)snprintf(m->friendly + len, sizeof m->friendly - len, " + %s",
                               paths[k].friendly);
            }
            any = true;
            all_virtual = all_virtual && paths[k].is_virtual;
        }
        m->is_virtual = any && all_virtual;
    }
    return ctx.count;
}

bool svb_display_extend(int timeout_ms)
{
    const LONG rc = SetDisplayConfig(0, NULL, 0, NULL, SDC_APPLY | SDC_TOPOLOGY_EXTEND);
    if (rc != ERROR_SUCCESS) {
        return false;
    }
    for (int waited = 0; waited <= timeout_ms; waited += 100) {
        bool mirrored = true;
        (void)svb_display_list(NULL, 0, &mirrored);
        if (!mirrored) {
            Sleep(500); /* let the desktop settle before windows are placed on it */
            return true;
        }
        Sleep(100);
    }
    return false;
}

#else /* not Windows */

int svb_display_list(svb_monitor_info *out, int cap, bool *mirrored)
{
    (void)out;
    (void)cap;
    if (mirrored) {
        *mirrored = false;
    }
    return 0;
}

bool svb_display_extend(int timeout_ms)
{
    (void)timeout_ms;
    return false;
}

#endif
