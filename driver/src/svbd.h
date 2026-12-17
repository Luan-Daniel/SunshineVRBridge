/*
 * svbd.h - C core of the sunshineVRbridge OpenVR driver.
 *
 * The C++ layer (svbd_*.cpp) only implements the OpenVR interfaces and
 * forwards to these functions. Everything here is plain C17 and builds on
 * Windows and Linux; only the direct-mode presenter is platform specific.
 */
#ifndef SVBD_H
#define SVBD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "svb/quat.h"
#include "svb/status.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Logging: the C++ layer routes this to VRDriverLog --------------------- */

typedef void (*svbd_log_fn)(const char *line);
void svbd_set_log(svbd_log_fn fn);
void svbd_log(const char *fmt, ...)
#if defined(__GNUC__) || defined(__clang__)
    __attribute__((format(printf, 1, 2)))
#endif
    ;

/* ---- Settings (section "driver_sunshinevr" of steamvr.vrsettings) ---------- */

typedef struct svbd_settings {
    char serial[32];
    char shm_name[64]; /* SVB_SHM_NAME; other names for tests or a second bridge */
    /* Per-eye render size and the phone's refresh rate. */
    uint32_t eye_width;
    uint32_t eye_height;
    float refresh_hz;
    /* Symmetric field of view of each eye, degrees. */
    float fov_h_deg;
    float fov_v_deg;
    float ipd_m;
    /* Monitor the frames are shown on (the one the host captures):
     * svb_display_target_parse text. The bridge's [display] target wins
     * when it is running. monitor_index >= 0 with target "auto" is the
     * older way to name the n-th monitor. */
    char display_target[32];
    int32_t monitor_index;
    bool extend_desktop; /* switch Windows from Duplicate to Extend when needed */
    bool direct_mode;    /* false: let the SteamVR compositor draw (extended mode) */
    bool pose_mark;      /* stamp the pose ID in the top-left corner of the left eye */
    uint32_t mark_cell_px;
    int32_t prediction_ms; /* 0: report the newest sample as is (see docs/driver.md) */
    int32_t stale_ms;      /* older poses mark the HMD as "running out of range" */
} svbd_settings;

void svbd_settings_defaults(svbd_settings *s);

/* Overrides from the client's display info (protocol v1), if the bridge has it. */
bool svbd_settings_apply_display_info(svbd_settings *s, const void *shared_block);

/* Overrides display_target and extend_desktop with the bridge's [display]
 * options, if it published them. */
bool svbd_settings_apply_display_options(svbd_settings *s, const void *shared_block);

/* ---- Display geometry ------------------------------------------------------ */

typedef struct svbd_viewport {
    uint32_t x, y, width, height;
} svbd_viewport;

/* Eyes side by side: left eye on the left half. eye: 0 left, 1 right. */
svbd_viewport svbd_eye_viewport(const svbd_settings *s, int eye);
void svbd_projection_raw(const svbd_settings *s, int eye, float *left, float *right, float *top,
                         float *bottom);

/* ---- Tracking -------------------------------------------------------------- */

typedef struct svbd_hmd_pose {
    bool valid;     /* a pose is available */
    bool connected; /* bridge alive and a source active */
    bool fresh;     /* newer than the last call */
    uint64_t pose_id;
    svb_quat q;     /* what to report to SteamVR */
    int64_t age_us; /* now - sample time */
} svbd_hmd_pose;

typedef struct svbd_tracking svbd_tracking;

svbd_tracking *svbd_tracking_create(const svbd_settings *s);
void svbd_tracking_destroy(svbd_tracking *t);

/* Read the newest pose from the bridge (opening the shared memory when it
 * appears). Remembers what it returns, for svbd_tracking_pose_id_for. */
void svbd_tracking_poll(svbd_tracking *t, int64_t now_us, svbd_hmd_pose *out);

/* Pose ID of the reported pose closest to this rendered rotation (the
 * mHmdPose SteamVR passes with each layer). 0 if unknown. */
uint64_t svbd_tracking_pose_id_for(svbd_tracking *t, svb_quat rendered);

/* The shared block, or NULL while the bridge is not running. */
const void *svbd_tracking_shared_block(svbd_tracking *t);

/* Rotation part of an OpenVR 3x4 matrix (12 floats, row-major) as a quaternion. */
svb_quat svbd_quat_from_matrix34(const float *m);

/* ---- Direct mode presenter ------------------------------------------------- */

typedef struct svbd_presenter svbd_presenter;

typedef struct svbd_texture_bounds {
    float u_min, v_min, u_max, v_max;
} svbd_texture_bounds;

/* NULL with SVB_ERR_UNSUPPORTED where direct mode is not implemented (Linux:
 * Vulkan presenter pending), so the driver falls back to extended mode. */
svbd_presenter *svbd_presenter_create(const svbd_settings *s, svb_status *status);
void svbd_presenter_destroy(svbd_presenter *p);

svb_status svbd_presenter_create_swap_set(svbd_presenter *p, uint32_t pid, uint32_t width,
                                          uint32_t height, uint32_t format, uint32_t samples,
                                          uint64_t handles_out[3], uint32_t *flags_out);
void svbd_presenter_destroy_swap_set(svbd_presenter *p, uint64_t any_handle);
void svbd_presenter_destroy_all(svbd_presenter *p, uint32_t pid);
void svbd_presenter_next_index(svbd_presenter *p, const uint64_t handles[2], uint32_t indices[2]);
void svbd_presenter_submit_layer(svbd_presenter *p, const uint64_t textures[2],
                                 const svbd_texture_bounds bounds[2], svb_quat rendered);
/* Draw the submitted layers (GPU work only), stamped with pose_id. */
void svbd_presenter_present(svbd_presenter *p, uint64_t sync_texture, uint64_t pose_id);
/* Show the frame on the virtual monitor; blocks until its vsync. True if a
 * frame was shown (the caller then reports a vsync to SteamVR). */
bool svbd_presenter_post_present(svbd_presenter *p);
/* LUID of the GPU the presenter uses (Prop_GraphicsAdapterLuid_Uint64). */
uint64_t svbd_presenter_adapter_luid(const svbd_presenter *p);
/* Rotation of the first layer of the frame being built (for the pose ID). */
svb_quat svbd_presenter_frame_rotation(const svbd_presenter *p);

#ifdef __cplusplus
}
#endif

#endif /* SVBD_H */
