#include "svbd.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "svb/pose_mark.h"
#include "svb/shared_pose.h"

static svbd_log_fn g_log;

void svbd_set_log(svbd_log_fn fn)
{
    g_log = fn;
}

void svbd_log(const char *fmt, ...)
{
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    /* NOLINTNEXTLINE(clang-analyzer-valist.Uninitialized): false positive */
    const int n = vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    if (n < 0) {
        return;
    }
    if (g_log) {
        g_log(line);
    } else {
        (void)fprintf(stderr, "%s\n", line);
    }
}

void svbd_settings_defaults(svbd_settings *s)
{
    memset(s, 0, sizeof *s);
    (void)snprintf(s->serial, sizeof s->serial, "%s", "SVB-HMD-0001");
    (void)snprintf(s->shm_name, sizeof s->shm_name, "%s", SVB_SHM_NAME);
    s->eye_width = 1200;
    s->eye_height = 1080;
    s->refresh_hz = 60.0f;
    s->fov_h_deg = 90.0f;
    s->fov_v_deg = 90.0f;
    s->ipd_m = 0.063f;
    (void)snprintf(s->display_target, sizeof s->display_target, "%s", "auto");
    s->monitor_index = -1;
    s->extend_desktop = true;
    s->direct_mode = true;
    s->pose_mark = true;
    s->mark_cell_px = 16;
    s->mark_strip = false;
    s->mark_alternate = true;
    s->steamvr_prediction = false;
    s->vsync_to_photons_ms = 11.0f;
    s->stale_ms = 100;
    svbd_settings_resolve(s);
}

void svbd_settings_resolve(svbd_settings *s)
{
    if (s->fov_outer_deg > 0.0f && s->fov_inner_deg > 0.0f && s->fov_up_deg > 0.0f &&
        s->fov_down_deg > 0.0f) {
        svb_fov_config c;
        svb_fov_config_defaults(&c);
        c.mode = SVB_FOV_CUSTOM;
        c.outer_deg = s->fov_outer_deg;
        c.inner_deg = s->fov_inner_deg;
        c.up_deg = s->fov_up_deg;
        c.down_deg = s->fov_down_deg;
        if (svb_fov_compute(&c, NULL, &s->fov)) {
            return;
        }
        svbd_log("fov_*_deg settings out of range: using fov_h_deg/fov_v_deg");
    }
    s->fov = svb_fov_symmetric_deg(s->fov_h_deg, s->fov_v_deg);
    if (!svb_fov_valid(&s->fov)) {
        s->fov = svb_fov_symmetric_deg(90.0f, 90.0f);
    }
}

bool svbd_settings_apply_render(svbd_settings *s, const void *shared_block)
{
    if (!shared_block) {
        return false;
    }
    svb_render_state r;
    if (!svb_shared_read_render(shared_block, &r)) {
        return false;
    }
    s->mark_strip = r.mark_strip;
    if (r.fov_set) {
        s->fov = r.fov;
    }
    return r.fov_set;
}

bool svbd_settings_apply_display_options(svbd_settings *s, const void *shared_block)
{
    if (!shared_block) {
        return false;
    }
    char target[sizeof s->display_target];
    bool extend = true;
    if (!svb_shared_read_display_options(shared_block, target, sizeof target, &extend)) {
        return false;
    }
    (void)snprintf(s->display_target, sizeof s->display_target, "%s", target);
    s->extend_desktop = extend;
    return true;
}

bool svbd_settings_apply_display_info(svbd_settings *s, const void *shared_block)
{
    if (!shared_block) {
        return false;
    }
    svb_display_state d;
    if (!svb_shared_read_display(shared_block, &d)) {
        return false;
    }
    s->eye_width = d.width / 2u;
    s->eye_height = d.height;
    s->refresh_hz = d.refresh_hz;
    s->ipd_m = d.ipd_m;
    /* The FOV comes from the bridge's [render] (svbd_settings_apply_render). */
    return true;
}

uint32_t svbd_image_top(const svbd_settings *s)
{
    if (!s->pose_mark || !s->mark_strip) {
        return 0;
    }
    const uint32_t cell = s->mark_cell_px ? s->mark_cell_px : SVB_MARK_DEFAULT_CELL_PX;
    const uint32_t top = SVB_MARK_ROWS * cell;
    return top * 2u < s->eye_height ? top : 0u; /* never more than half the image */
}

svbd_viewport svbd_eye_viewport(const svbd_settings *s, int eye)
{
    const uint32_t top = svbd_image_top(s);
    svbd_viewport v = {eye == 0 ? 0u : s->eye_width, top, s->eye_width, s->eye_height - top};
    return v;
}

void svbd_projection_raw(const svbd_settings *s, int eye, float *left, float *right, float *top,
                         float *bottom)
{
    svb_fov_projection_raw(&s->fov, eye, left, right, top, bottom);
}

svb_quat svbd_quat_from_matrix34(const float *m12)
{
#define M(r, c) m12[(r) * 4 + (c)]
    const float tr = M(0, 0) + M(1, 1) + M(2, 2);
    svb_quat q;
    if (tr > 0.0f) {
        const float r = sqrtf(1.0f + tr) * 2.0f;
        q.w = 0.25f * r;
        q.x = (M(2, 1) - M(1, 2)) / r;
        q.y = (M(0, 2) - M(2, 0)) / r;
        q.z = (M(1, 0) - M(0, 1)) / r;
    } else if (M(0, 0) > M(1, 1) && M(0, 0) > M(2, 2)) {
        const float r = sqrtf(1.0f + M(0, 0) - M(1, 1) - M(2, 2)) * 2.0f;
        q.w = (M(2, 1) - M(1, 2)) / r;
        q.x = 0.25f * r;
        q.y = (M(0, 1) + M(1, 0)) / r;
        q.z = (M(0, 2) + M(2, 0)) / r;
    } else if (M(1, 1) > M(2, 2)) {
        const float r = sqrtf(1.0f + M(1, 1) - M(0, 0) - M(2, 2)) * 2.0f;
        q.w = (M(0, 2) - M(2, 0)) / r;
        q.x = (M(0, 1) + M(1, 0)) / r;
        q.y = 0.25f * r;
        q.z = (M(1, 2) + M(2, 1)) / r;
    } else {
        const float r = sqrtf(1.0f + M(2, 2) - M(0, 0) - M(1, 1)) * 2.0f;
        q.w = (M(1, 0) - M(0, 1)) / r;
        q.x = (M(0, 2) + M(2, 0)) / r;
        q.y = (M(1, 2) + M(2, 1)) / r;
        q.z = 0.25f * r;
    }
#undef M
    return svb_quat_normalize(q);
}
