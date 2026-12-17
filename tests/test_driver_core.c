/* C core of the OpenVR driver: settings, geometry, tracking over the shared
 * memory, pose ID lookup. */
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "svb/clock.h"
#include "svb/shared_pose.h"
#include "svbd.h"
#include "test_util.h"

static void test_geometry(void **state)
{
    (void)state;
    svbd_settings s;
    svbd_settings_defaults(&s);
    assert_string_equal(s.shm_name, SVB_SHM_NAME);
    float l, r, t, b;
    svbd_projection_raw(&s, 0, &l, &r, &t, &b);
    assert_float_equal(l, -1.0f, 1e-5f);
    assert_float_equal(r, 1.0f, 1e-5f);
    assert_float_equal(t, -1.0f, 1e-5f);
    assert_float_equal(b, 1.0f, 1e-5f);
    const svbd_viewport v0 = svbd_eye_viewport(&s, 0);
    const svbd_viewport v1 = svbd_eye_viewport(&s, 1);
    assert_int_equal(v0.x, 0);
    assert_int_equal(v1.x, s.eye_width);
    assert_int_equal(v1.width, s.eye_width);
    assert_int_equal(v1.height, s.eye_height);
}

static void matrix_from_quat(svb_quat q, float m[3][4])
{
    const svb_vec3 cols[3] = {svb_quat_rotate(q, (svb_vec3){1, 0, 0}),
                              svb_quat_rotate(q, (svb_vec3){0, 1, 0}),
                              svb_quat_rotate(q, (svb_vec3){0, 0, 1})};
    for (int c = 0; c < 3; c++) {
        m[0][c] = cols[c].x;
        m[1][c] = cols[c].y;
        m[2][c] = cols[c].z;
    }
    m[0][3] = 1.0f; /* translation is ignored */
    m[1][3] = 2.0f;
    m[2][3] = 3.0f;
}

static void test_matrix_to_quat(void **state)
{
    (void)state;
    /* All four branches of the conversion: small angles, and 180 degree
     * turns about each axis. */
    const svb_quat cases[] = {
        SVB_QUAT_IDENTITY,
        svb_quat_from_axis_angle((svb_vec3){0, 1, 0}, 0.7f),
        svb_quat_from_axis_angle(svb_vec3_scale((svb_vec3){1, 2, 3}, 0.2672612f), 2.0f),
        svb_quat_from_axis_angle((svb_vec3){1, 0, 0}, 3.14159265f),
        svb_quat_from_axis_angle((svb_vec3){0, 1, 0}, 3.14159265f),
        svb_quat_from_axis_angle((svb_vec3){0, 0, 1}, 3.14159265f),
        svb_quat_from_axis_angle((svb_vec3){0.6f, 0.0f, 0.8f}, -2.9f),
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        float m[3][4];
        matrix_from_quat(cases[i], m);
        const svb_quat q = svbd_quat_from_matrix34(&m[0][0]);
        assert_true(svb_quat_angle_between(q, cases[i]) < 1e-3f);
    }
}

static void test_display_info_overrides(void **state)
{
    (void)state;
    static svb_shared_block block;
    svb_shared_init(&block);
    svbd_settings s;
    svbd_settings_defaults(&s);
    assert_false(svbd_settings_apply_display_info(&s, NULL));
    assert_false(svbd_settings_apply_display_info(&s, &block)); /* none sent yet */

    const svb_display_state d = {2400, 1080, 90.0f, 0.064f, {1.0f, 0.8f, 1.2f, 1.2f}};
    svb_shared_write_display(&block, &d);
    assert_true(svbd_settings_apply_display_info(&s, &block));
    assert_int_equal(s.eye_width, 1200);
    assert_int_equal(s.eye_height, 1080);
    assert_float_equal(s.refresh_hz, 90.0f, 1e-6f);
    assert_float_equal(s.fov_h_deg, 90.0f, 1e-3f); /* wider side: tan 1.0 */
    float l, r, t, b;
    svbd_projection_raw(&s, 0, &l, &r, &t, &b);
    assert_float_equal(b, 1.2f, 1e-4f);

    /* [display] options from the bridge replace the driver's own. */
    assert_string_equal(s.display_target, "auto");
    assert_true(s.extend_desktop);
    assert_false(svbd_settings_apply_display_options(&s, &block)); /* older bridge */
    svb_shared_write_display_options(&block, "secondary", false);
    assert_true(svbd_settings_apply_display_options(&s, &block));
    assert_string_equal(s.display_target, "secondary");
    assert_false(s.extend_desktop);
}

static svb_pose_state pose(uint64_t id, int64_t t_us, float yaw)
{
    svb_pose_state p;
    memset(&p, 0, sizeof p);
    p.pose_id = id;
    p.sample_time_us = t_us;
    p.q = svb_quat_from_axis_angle((svb_vec3){0, 1, 0}, yaw);
    return p;
}

static void test_tracking(void **state)
{
    (void)state;
    svbd_settings s;
    svbd_settings_defaults(&s);
    (void)snprintf(s.shm_name, sizeof s.shm_name, "svb-test-driver-%lld",
                   (long long)svb_clock_now_us());
    svbd_tracking *t = svbd_tracking_create(&s);
    assert_non_null(t);

    int64_t now = svb_clock_now_us();
    svbd_hmd_pose p;
    svbd_tracking_poll(t, now, &p); /* no bridge yet */
    assert_false(p.valid);
    assert_false(p.connected);
    assert_null(svbd_tracking_shared_block(t));

    svb_shm bridge;
    assert_int_equal(svb_shm_create(&bridge, s.shm_name), SVB_OK);
    svb_shared_set_status(bridge.block, now, true);
    svbd_tracking_poll(t, now + 100, &p); /* retry is rate limited */
    assert_false(p.valid);
    now += 1100000;
    svb_shared_set_status(bridge.block, now, true);
    svbd_tracking_poll(t, now, &p); /* found, but no pose yet */
    assert_non_null(svbd_tracking_shared_block(t));
    assert_true(p.connected);
    assert_false(p.valid);

    for (uint64_t id = 1; id <= 10; id++) {
        const svb_pose_state ps = pose(id, now - 2000, (float)id * 0.1f);
        svb_shared_write_pose(bridge.block, &ps);
        svbd_tracking_poll(t, now, &p);
        assert_true(p.valid);
        assert_true(p.fresh);
        assert_int_equal(p.pose_id, id);
        assert_int_equal(p.age_us, 2000);
    }
    svbd_tracking_poll(t, now, &p);
    assert_false(p.fresh); /* same pose again */

    /* The compositor hands back the rotations we reported. */
    for (uint64_t id = 1; id <= 10; id++) {
        const svb_quat q = svb_quat_from_axis_angle((svb_vec3){0, 1, 0}, (float)id * 0.1f);
        assert_int_equal(svbd_tracking_pose_id_for(t, q), id);
    }
    const svb_quat other = svb_quat_from_axis_angle((svb_vec3){1, 0, 0}, 0.3f);
    assert_int_equal(svbd_tracking_pose_id_for(t, other), 0);

    /* Bridge stops updating its heartbeat: disconnected, last pose kept. */
    svbd_tracking_poll(t, now + 600000, &p);
    assert_false(p.connected);
    assert_true(p.valid);

    /* Bridge exits: the block goes invalid, the driver lets go. */
    svb_shm_close(&bridge);
    svbd_tracking_poll(t, now + 700000, &p);
    assert_false(p.valid);
    assert_null(svbd_tracking_shared_block(t));
    svbd_tracking_destroy(t);
}

static void test_prediction_setting(void **state)
{
    (void)state;
    svbd_settings s;
    svbd_settings_defaults(&s);
    s.prediction_ms = 20;
    (void)snprintf(s.shm_name, sizeof s.shm_name, "svb-test-pred-%lld",
                   (long long)svb_clock_now_us());
    svb_shm bridge;
    assert_int_equal(svb_shm_create(&bridge, s.shm_name), SVB_OK);
    svbd_tracking *t = svbd_tracking_create(&s);
    const int64_t now = svb_clock_now_us();
    svb_shared_set_status(bridge.block, now, true);
    svb_pose_state ps = pose(5, now, 0.0f);
    ps.omega = (svb_vec3){0.0f, 1.0f, 0.0f}; /* 1 rad/s yaw */
    svb_shared_write_pose(bridge.block, &ps);
    svbd_hmd_pose p;
    svbd_tracking_poll(t, now, &p);
    assert_true(p.valid);
    assert_float_equal(svb_quat_angle_between(p.q, SVB_QUAT_IDENTITY), 0.02f, 1e-3f);
    /* The predicted rotation is what was reported, so it is what matches. */
    assert_int_equal(svbd_tracking_pose_id_for(t, p.q), 5);
    svbd_tracking_destroy(t);
    svb_shm_close(&bridge);
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_geometry),
        cmocka_unit_test(test_matrix_to_quat),
        cmocka_unit_test(test_display_info_overrides),
        cmocka_unit_test(test_tracking),
        cmocka_unit_test(test_prediction_setting),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
