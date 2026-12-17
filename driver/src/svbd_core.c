#include "svbd.h"

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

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
    s->prediction_ms = 0;
    s->stale_ms = 100;
}

static float tan_half_deg(float deg)
{
    return tanf(deg * 0.5f * 3.14159265f / 180.0f);
}

static float atan_deg(float t)
{
    return atanf(t) * 180.0f / 3.14159265f;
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
    /* The HMD only has a symmetric FOV for now: take the wider side. */
    const float th = fmaxf(d.fov_tan[0], d.fov_tan[1]);
    const float tv = fmaxf(d.fov_tan[2], d.fov_tan[3]);
    s->fov_h_deg = 2.0f * atan_deg(th);
    s->fov_v_deg = 2.0f * atan_deg(tv);
    return true;
}

svbd_viewport svbd_eye_viewport(const svbd_settings *s, int eye)
{
    svbd_viewport v = {eye == 0 ? 0u : s->eye_width, 0u, s->eye_width, s->eye_height};
    return v;
}

void svbd_projection_raw(const svbd_settings *s, int eye, float *left, float *right, float *top,
                         float *bottom)
{
    (void)eye; /* symmetric */
    const float th = tan_half_deg(s->fov_h_deg);
    const float tv = tan_half_deg(s->fov_v_deg);
    *left = -th;
    *right = th;
    *top = -tv; /* OpenVR: top is negative */
    *bottom = tv;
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
