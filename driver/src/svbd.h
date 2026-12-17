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
#include "svb/render_fov.h"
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
    /* Field of view when the bridge does not give one ([render] in its ini
     * wins): symmetric full angles, or half angles of the left eye when all
     * four fov_*_deg are > 0 (asymmetric; the right eye mirrors). */
    float fov_h_deg;
    float fov_v_deg;
    float fov_outer_deg;
    float fov_inner_deg;
    float fov_up_deg;
    float fov_down_deg;
    svb_fov fov; /* resolved: svbd_settings_resolve / svbd_settings_apply_render */
    float ipd_m;
    /* Monitor the frames are shown on (the one the host captures):
     * svb_display_target_parse text. The bridge's [display] target wins
     * when it is running. monitor_index >= 0 with target "auto" is the
     * older way to name the n-th monitor. */
    char display_target[32];
    int32_t monitor_index;
    bool extend_desktop; /* switch Windows from Duplicate to Extend when needed */
    bool direct_mode;    /* false: let the SteamVR compositor draw (extended mode) */
    bool pose_mark;      /* stamp the pose ID in the top-left corner of the stream */
    uint32_t mark_cell_px;
    bool mark_strip;           /* keep the top rows for the mark; eyes start below them */
    bool mark_alternate;       /* invert the mark every other frame (encoder never skips it) */
    bool steamvr_prediction;   /* report velocity and sample age so SteamVR predicts */
    float vsync_to_photons_ms; /* Prop_SecondsFromVsyncToPhotons: SteamVR predicts this far */
    int32_t stale_ms;          /* older poses mark the HMD as "running out of range" */
} svbd_settings;

void svbd_settings_defaults(svbd_settings *s);
/* Computes fov from the fov_* angles. Call after changing them. */
void svbd_settings_resolve(svbd_settings *s);

/* FOV and pose mark strip from the bridge's [render], if it published one. */
bool svbd_settings_apply_render(svbd_settings *s, const void *shared_block);

/* Overrides from the client's display info (protocol v1), if the bridge has it. */
bool svbd_settings_apply_display_info(svbd_settings *s, const void *shared_block);

/* Overrides display_target and extend_desktop with the bridge's [display]
 * options, if it published them. */
bool svbd_settings_apply_display_options(svbd_settings *s, const void *shared_block);

/* ---- Display geometry ------------------------------------------------------ */

typedef struct svbd_viewport {
    uint32_t x, y, width, height;
} svbd_viewport;

/* Rows above the eye images (the pose mark strip), 0 without one. */
uint32_t svbd_image_top(const svbd_settings *s);
/* Eyes side by side below the strip: left eye on the left half. eye: 0 left, 1 right. */
svbd_viewport svbd_eye_viewport(const svbd_settings *s, int eye);
void svbd_projection_raw(const svbd_settings *s, int eye, float *left, float *right, float *top,
                         float *bottom);

/* ---- Tracking -------------------------------------------------------------- */

typedef struct svbd_hmd_pose {
    bool valid;     /* a pose is available */
    bool connected; /* bridge alive and a source active */
    bool fresh;     /* newer than the last call */
    bool synced;    /* sample time from the phone's clock (else: bridge receive time) */
    uint64_t pose_id;
    svb_quat q;           /* head rotation, OpenVR space */
    svb_vec3 omega_head;  /* rad/s, head frame */
    svb_vec3 omega_world; /* rad/s, world frame (what DriverPose_t wants) */
    int64_t sample_time_us;
    int64_t age_us;        /* now - sample time */
    int64_t age_smooth_us; /* age averaged over the last ~32 samples (poseTimeOffset) */
} svbd_hmd_pose;

/* How a rendered rotation relates to a reported pose. */
typedef struct svbd_pose_match {
    uint64_t pose_id;    /* 0 if no reported pose explains the rotation */
    svb_quat delta;      /* rendered = q(pose_id) * delta, head frame */
    float prediction_s;  /* how far SteamVR extrapolated with the velocity */
    float residual_rad;  /* what the extrapolation does not explain */
    bool local_velocity; /* matched with the velocity read as head-frame */
    bool nearest;        /* no extrapolation explains it: the closest reported pose */
} svbd_pose_match;

typedef struct svbd_tracking svbd_tracking;

svbd_tracking *svbd_tracking_create(const svbd_settings *s);
void svbd_tracking_destroy(svbd_tracking *t);

/* Read the newest pose from the bridge (opening the shared memory when it
 * appears). Remembers what it returns, for svbd_tracking_pose_id_for. */
void svbd_tracking_poll(svbd_tracking *t, int64_t now_us, svbd_hmd_pose *out);

/* Note that this pose was sent to SteamVR (with or without velocity). */
void svbd_tracking_reported(svbd_tracking *t, const svbd_hmd_pose *p, bool with_velocity);

/* The reported pose this rendered rotation (the mHmdPose SteamVR passes with
 * each layer) comes from. SteamVR renders a rotation predicted from a
 * reported pose with its velocity; this finds the pose whose extrapolation
 * gives the rendered rotation and the rest as a delta. When no extrapolation
 * explains it (SteamVR predicts in its own way), it falls back to the
 * closest recent pose (nearest): the delta is still exact, so the phone's
 * reprojection is too. False only with no pose within SVBD_NEAREST_MAX_RAD. */
bool svbd_tracking_match(const svbd_tracking *t, svb_quat rendered, svbd_pose_match *out);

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
/* One call per layer of the frame (scene first, then overlays). */
void svbd_presenter_submit_layer(svbd_presenter *p, const uint64_t textures[2],
                                 const svbd_texture_bounds bounds[2], const svb_quat rendered[2]);
/* Draw the submitted layers (GPU work only), stamped with pose_id. */
void svbd_presenter_present(svbd_presenter *p, uint64_t sync_texture, uint64_t pose_id);
/* Show the frame on the virtual monitor; blocks until its vsync. True if a
 * frame was shown (the caller then reports a vsync to SteamVR). */
bool svbd_presenter_post_present(svbd_presenter *p);
/* LUID of the GPU the presenter uses (Prop_GraphicsAdapterLuid_Uint64). */
uint64_t svbd_presenter_adapter_luid(const svbd_presenter *p);
/* Rotation of the first layer of the frame being built (for the pose ID). */
svb_quat svbd_presenter_frame_rotation(const svbd_presenter *p);
/* "frames N, layers ..." for DebugRequest and the periodic log. */
void svbd_presenter_stats(svbd_presenter *p, char *buf, size_t cap);
/* Size of the window the frames are shown in (= the captured monitor). */
void svbd_presenter_window_size(const svbd_presenter *p, uint32_t *width, uint32_t *height);

#ifdef __cplusplus
}
#endif

#endif /* SVBD_H */
