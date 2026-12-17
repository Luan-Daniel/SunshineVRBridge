/*
 * display_target.h - which monitor the VR frames are shown on.
 *
 * The streaming host captures one monitor; the driver must draw both eyes
 * on that same monitor. The bridge reads the choice from its ini
 * ([display] target) and passes it to the driver in shared memory; the
 * driver lists the monitors (Windows) and picks one with svb_display_pick.
 * Plain C, no platform code, so both halves are unit tested everywhere.
 */
#ifndef SVB_DISPLAY_TARGET_H
#define SVB_DISPLAY_TARGET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { SVB_DISPLAY_NAME_MAX = 32 };

typedef enum svb_display_kind {
    SVB_DISPLAY_AUTO,      /* the monitor of the stream size, preferring a virtual one */
    SVB_DISPLAY_VIRTUAL,   /* a virtual monitor (Apollo/SudoVDA, Virtual Display Driver...) */
    SVB_DISPLAY_PRIMARY,   /* the Windows main display */
    SVB_DISPLAY_SECONDARY, /* a real monitor that is not the main one */
    SVB_DISPLAY_INDEX,     /* n-th monitor in Windows' order, from 0 */
    SVB_DISPLAY_NAME       /* "\\.\DISPLAY2", "DISPLAY2" or part of the monitor's name */
} svb_display_kind;

typedef struct svb_display_target {
    svb_display_kind kind;
    int index;
    char name[SVB_DISPLAY_NAME_MAX];
} svb_display_target;

/* Parses "auto", "virtual", "primary", "secondary", a number or a name
 * (case is ignored). Empty means auto. False if the text does not fit. */
bool svb_display_target_parse(const char *text, svb_display_target *out);

/* Short text for logs: "auto", "index 2", "name 'DISPLAY3'"... */
const char *svb_display_kind_str(svb_display_kind kind);

typedef struct svb_monitor_info {
    char gdi_name[SVB_DISPLAY_NAME_MAX]; /* \\.\DISPLAY1 */
    char friendly[64];                   /* "DELL U2415", "SudoMaker Virtual Display" */
    int32_t x, y;
    uint32_t width, height;
    bool primary;
    bool is_virtual; /* indirect display (IddCx) or a known virtual display name */
} svb_monitor_info;

/* Index of the monitor to use for a stream of want_w x want_h, or -1 if
 * none fits the target. Rules (first match wins):
 *   auto:      virtual of the stream size, any of the stream size, any virtual
 *   virtual:   virtual of the stream size, any virtual
 *   primary:   the main display
 *   secondary: real non-main of the stream size, any real non-main
 *   index:     that position
 *   name:      exact GDI name, then the first friendly name containing it */
int svb_display_pick(const svb_display_target *target, const svb_monitor_info *monitors,
                     size_t count, uint32_t want_w, uint32_t want_h);

/* True if a monitor's friendly name looks like a known virtual display. */
bool svb_display_name_is_virtual(const char *friendly);

/* ---- Platform (display_platform.c) --------------------------------------- */

/* Active monitors, in EnumDisplayMonitors order (what an index means).
 * *mirrored is set when Windows shows one desktop on several screens
 * ("Duplicate"). Returns how many were written; 0 where not implemented. */
int svb_display_list(svb_monitor_info *out, int cap, bool *mirrored);

/* Switches Windows to "Extend" (like Win+P) and waits up to timeout_ms for
 * the mirroring to end. False where not implemented or if it failed. */
bool svb_display_extend(int timeout_ms);

#ifdef __cplusplus
}
#endif

#endif /* SVB_DISPLAY_TARGET_H */
