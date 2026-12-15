#include <stdlib.h>

#include "svb/pose_tracker.h"
#include "test_util.h"

#define DEG(x) ((float)((x) * 3.14159265358979323846 / 180.0))

static const svb_vec3 Y = {0, 1, 0};

static void test_quat_helpers(void **state)
{
    (void)state;
    const svb_quat a = svb_quat_from_axis_angle(Y, DEG(10));
    const svb_quat b = svb_quat_from_axis_angle(Y, DEG(50));
    const svb_quat m = svb_quat_slerp(a, b, 0.25f);
    assert_true(svb_quat_angle_between(m, svb_quat_from_axis_angle(Y, DEG(20))) < 1e-4f);

    const svb_vec3 v = svb_quat_to_rotvec(svb_quat_from_axis_angle((svb_vec3){1, 0, 0}, 1.2f));
    assert_float_near(v.x, 1.2, 1e-5);
    assert_float_near(v.y, 0.0, 1e-6);
    /* q and -q are the same rotation. */
    const svb_quat q = svb_quat_from_axis_angle(Y, DEG(30));
    const svb_vec3 w = svb_quat_to_rotvec((svb_quat){-q.w, -q.x, -q.y, -q.z});
    assert_float_near(w.y, DEG(30), 1e-5);
    assert_true(svb_quat_angle_between(svb_quat_from_rotvec(w), q) < 1e-5f);
    const svb_quat tiny = svb_quat_from_rotvec((svb_vec3){1e-9f, 0, 0});
    assert_float_near(tiny.w, 1.0, 1e-6);
}

static void test_constant_rotation_velocity_and_prediction(void **state)
{
    (void)state;
    svb_pose_tracker_config cfg;
    svb_pose_tracker_config_defaults(&cfg);
    svb_pose_tracker pt;
    svb_pose_tracker_init(&pt, &cfg);

    /* Head turning at 90 deg/s about Y, samples every 2 ms. */
    const float rate = DEG(90);
    for (int i = 0; i <= 200; i++) {
        const int64_t t = (int64_t)i * 2000;
        svb_pose_tracker_update(&pt, svb_quat_from_axis_angle(Y, rate * (float)t * 1e-6f), t);
    }
    assert_float_near(pt.omega.y, rate, 1e-3);
    assert_float_near(pt.omega.x, 0.0, 1e-4);

    /* Reset keeps the configuration (regression: it used to zero it). */
    svb_pose_tracker_reset(&pt);
    assert_float_near(pt.cfg.velocity_cutoff_hz, cfg.velocity_cutoff_hz, 0);
    for (int i = 0; i <= 200; i++) {
        const int64_t t = (int64_t)i * 2000;
        svb_pose_tracker_update(&pt, svb_quat_from_axis_angle(Y, rate * (float)t * 1e-6f), t);
    }
    assert_float_near(pt.omega.y, rate, 1e-3);

    /* 30 ms ahead: 2.7 deg further. */
    const svb_quat p = svb_pose_tracker_predict(&pt, 400000 + 30000);
    const svb_quat want = svb_quat_from_axis_angle(Y, rate * 0.43f);
    assert_true(svb_quat_angle_between(p, want) < DEG(0.05));

    /* Clamped at max_predict_us (50 ms). */
    const svb_quat far = svb_pose_tracker_predict(&pt, 400000 + 500000);
    assert_true(svb_quat_angle_between(far, svb_quat_from_axis_angle(Y, rate * 0.45f)) < DEG(0.05));
    /* Times in the past return the current state. */
    assert_true(svb_quat_angle_between(svb_pose_tracker_predict(&pt, 0), pt.q) < 1e-6f);
}

static void test_gap_resets_velocity(void **state)
{
    (void)state;
    svb_pose_tracker_config cfg;
    svb_pose_tracker_config_defaults(&cfg);
    svb_pose_tracker pt;
    svb_pose_tracker_init(&pt, &cfg);
    svb_pose_tracker_update(&pt, SVB_QUAT_IDENTITY, 0);
    svb_pose_tracker_update(&pt, svb_quat_from_axis_angle(Y, DEG(1)), 2000);
    assert_true(pt.omega.y > 1.0f);
    /* Half a second later the head is elsewhere: no huge velocity spike. */
    svb_pose_tracker_update(&pt, svb_quat_from_axis_angle(Y, DEG(90)), 500000);
    assert_float_near(pt.omega.y, 0.0, 1e-6);
    /* Out-of-order timestamp: ignored for velocity. */
    svb_pose_tracker_update(&pt, svb_quat_from_axis_angle(Y, DEG(91)), 400000);
    assert_float_near(pt.omega.y, 0.0, 1e-6);
    assert_int_equal(pt.t_us, 500000);
}

static void test_filter_smooths_noise_at_rest(void **state)
{
    (void)state;
    svb_pose_tracker_config cfg;
    svb_pose_tracker_config_defaults(&cfg);
    cfg.filter_enabled = true;
    svb_pose_tracker pt;
    svb_pose_tracker_init(&pt, &cfg);
    srand(7);
    float worst_raw = 0.0f, worst_filtered = 0.0f;
    for (int i = 0; i < 1000; i++) {
        const float n = DEG(0.3) * ((float)(rand() % 2001 - 1000) / 1000.0f);
        const svb_quat raw = svb_quat_from_axis_angle(Y, n);
        svb_pose_tracker_update(&pt, raw, (int64_t)i * 2000);
        if (i > 200) {
            const float r = svb_quat_angle_between(raw, SVB_QUAT_IDENTITY);
            const float f = svb_quat_angle_between(pt.q, SVB_QUAT_IDENTITY);
            worst_raw = r > worst_raw ? r : worst_raw;
            worst_filtered = f > worst_filtered ? f : worst_filtered;
        }
    }
    assert_true(worst_filtered < worst_raw * 0.5f);
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_quat_helpers),
        cmocka_unit_test(test_constant_rotation_velocity_and_prediction),
        cmocka_unit_test(test_gap_resets_velocity),
        cmocka_unit_test(test_filter_smooths_noise_at_rest),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
