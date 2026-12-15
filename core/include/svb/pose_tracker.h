/*
 * pose_tracker.h - smoothing, angular velocity and prediction of the head
 * rotation.
 *
 * The filter is a One Euro filter on the rotation (slerp towards each new
 * sample, with a cutoff that rises with angular speed): little smoothing
 * when the head moves, more when it is still. Angular velocity comes from
 * consecutive samples and their timestamps, low-pass filtered, and drives
 * prediction: q(t) = q * exp(omega * (t - t_sample)).
 *
 * Times are bridge-clock microseconds. The same code runs in the driver to
 * predict to the display time.
 */
#ifndef SVB_POSE_TRACKER_H
#define SVB_POSE_TRACKER_H

#include <stdbool.h>
#include <stdint.h>

#include "svb/quat.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct svb_pose_tracker_config {
    bool filter_enabled;
    float min_cutoff_hz;      /* One Euro: cutoff at rest */
    float beta;               /* One Euro: cutoff increase per rad/s */
    float velocity_cutoff_hz; /* low-pass on the angular velocity */
    int64_t max_predict_us;   /* prediction horizon is clamped to this */
} svb_pose_tracker_config;

typedef struct svb_pose_tracker {
    svb_pose_tracker_config cfg;
    bool has_sample;
    svb_quat q_raw; /* last raw sample */
    svb_quat q;     /* filtered rotation */
    svb_vec3 omega; /* filtered angular velocity, rad/s, head frame */
    int64_t t_us;   /* time of the last sample */
} svb_pose_tracker;

void svb_pose_tracker_config_defaults(svb_pose_tracker_config *cfg);
void svb_pose_tracker_init(svb_pose_tracker *pt, const svb_pose_tracker_config *cfg);
void svb_pose_tracker_reset(svb_pose_tracker *pt);

void svb_pose_tracker_update(svb_pose_tracker *pt, svb_quat q, int64_t t_us);

/* Rotation predicted to time t_us (clamped to max_predict_us ahead). */
svb_quat svb_pose_tracker_predict(const svb_pose_tracker *pt, int64_t t_us);

/* Predict any stored state (used by the driver on shared-memory entries). */
svb_quat svb_predict_rotation(svb_quat q, svb_vec3 omega, int64_t sample_us, int64_t t_us,
                              int64_t max_predict_us);

#ifdef __cplusplus
}
#endif

#endif /* SVB_POSE_TRACKER_H */
