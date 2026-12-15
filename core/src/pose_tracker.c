#include "svb/pose_tracker.h"

#include <string.h>

#define SVB_TWO_PI 6.283185307179586f

enum {
    MAX_DT_US = 200000, /* longer gaps restart the velocity estimate */
};

void svb_pose_tracker_config_defaults(svb_pose_tracker_config *cfg)
{
    cfg->filter_enabled = false;
    cfg->min_cutoff_hz = 1.0f;
    cfg->beta = 0.5f;
    cfg->velocity_cutoff_hz = 20.0f;
    cfg->max_predict_us = 50000;
}

void svb_pose_tracker_init(svb_pose_tracker *pt, const svb_pose_tracker_config *cfg)
{
    const svb_pose_tracker_config c = *cfg; /* cfg may point into pt */
    memset(pt, 0, sizeof *pt);
    pt->cfg = c;
    pt->q = SVB_QUAT_IDENTITY;
    pt->q_raw = SVB_QUAT_IDENTITY;
}

void svb_pose_tracker_reset(svb_pose_tracker *pt)
{
    const svb_pose_tracker_config cfg = pt->cfg; /* init clears pt first */
    svb_pose_tracker_init(pt, &cfg);
}

/* Smoothing factor of a first-order low-pass at the given cutoff. */
static float lowpass_alpha(float cutoff_hz, float dt_s)
{
    const float tau = 1.0f / (SVB_TWO_PI * cutoff_hz);
    return 1.0f / (1.0f + tau / dt_s);
}

void svb_pose_tracker_update(svb_pose_tracker *pt, svb_quat q, int64_t t_us)
{
    q = svb_quat_normalize(q);
    const int64_t dt_us = t_us - pt->t_us;
    if (!pt->has_sample || dt_us <= 0 || dt_us > MAX_DT_US) {
        /* First sample, clock jump or long gap: restart from here. */
        const bool fresh = !pt->has_sample || dt_us > MAX_DT_US;
        pt->has_sample = true;
        pt->q_raw = q;
        pt->q = q;
        if (fresh) {
            pt->omega = (svb_vec3){0.0f, 0.0f, 0.0f};
        }
        pt->t_us = t_us > pt->t_us ? t_us : pt->t_us;
        return;
    }
    const float dt = (float)dt_us * 1e-6f;

    /* Body-frame angular velocity from the raw samples. */
    const svb_vec3 d = svb_quat_to_rotvec(svb_quat_mul(svb_quat_conj(pt->q_raw), q));
    const svb_vec3 w_raw = svb_vec3_scale(d, 1.0f / dt);
    const float a_w = lowpass_alpha(pt->cfg.velocity_cutoff_hz, dt);
    pt->omega.x += a_w * (w_raw.x - pt->omega.x);
    pt->omega.y += a_w * (w_raw.y - pt->omega.y);
    pt->omega.z += a_w * (w_raw.z - pt->omega.z);

    if (pt->cfg.filter_enabled) {
        const float cutoff = pt->cfg.min_cutoff_hz + pt->cfg.beta * svb_vec3_length(pt->omega);
        pt->q = svb_quat_slerp(pt->q, q, lowpass_alpha(cutoff, dt));
    } else {
        pt->q = q;
    }
    pt->q_raw = q;
    pt->t_us = t_us;
}

svb_quat svb_predict_rotation(svb_quat q, svb_vec3 omega, int64_t sample_us, int64_t t_us,
                              int64_t max_predict_us)
{
    int64_t ahead = t_us - sample_us;
    if (ahead <= 0) {
        return q;
    }
    if (ahead > max_predict_us) {
        ahead = max_predict_us;
    }
    const svb_vec3 step = svb_vec3_scale(omega, (float)ahead * 1e-6f);
    return svb_quat_normalize(svb_quat_mul(q, svb_quat_from_rotvec(step)));
}

svb_quat svb_pose_tracker_predict(const svb_pose_tracker *pt, int64_t t_us)
{
    if (!pt->has_sample) {
        return SVB_QUAT_IDENTITY;
    }
    return svb_predict_rotation(pt->q, pt->omega, pt->t_us, t_us, pt->cfg.max_predict_us);
}
