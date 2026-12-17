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
    assert_int_equal(svbd_image_top(&s), 0);

    /* Asymmetric driver settings: the right eye mirrors the left. */
    s.fov_outer_deg = 50.0f;
    s.fov_inner_deg = 40.0f;
    s.fov_up_deg = 45.0f;
    s.fov_down_deg = 55.0f;
    svbd_settings_resolve(&s);
    svbd_projection_raw(&s, 0, &l, &r, &t, &b);
    assert_float_equal(l, -tanf(50.0f * 0.0174533f), 1e-4f);
    assert_float_equal(r, tanf(40.0f * 0.0174533f), 1e-4f);
    assert_float_equal(t, -1.0f, 1e-4f);
    assert_float_equal(b, tanf(55.0f * 0.0174533f), 1e-4f);
    float l1, r1, t1, b1;
    svbd_projection_raw(&s, 1, &l1, &r1, &t1, &b1);
    assert_float_equal(l1, -r, 1e-6f);
    assert_float_equal(r1, -l, 1e-6f);
    assert_float_equal(t1, t, 1e-6f);

    /* Pose mark strip: the eyes start below 4 cells. */
    s.mark_strip = true;
    assert_int_equal(svbd_image_top(&s), 64);
    const svbd_viewport vs = svbd_eye_viewport(&s, 1);
    assert_int_equal(vs.y, 64);
    assert_int_equal(vs.height, s.eye_height - 64);
    s.pose_mark = false;
    assert_int_equal(svbd_image_top(&s), 0);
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

    /* The FOV comes from the bridge's [render], not from the raw lens info. */
    assert_false(svbd_settings_apply_render(&s, &block)); /* older bridge */
    svb_render_state rs = {true, {1.0f, 0.8f, 1.2f, 1.3f}, true};
    svb_shared_write_render(&block, &rs);
    assert_true(svbd_settings_apply_render(&s, &block));
    assert_true(s.mark_strip);
    float l, r, t, b;
    svbd_projection_raw(&s, 0, &l, &r, &t, &b);
    assert_float_equal(l, -1.0f, 1e-6f);
    assert_float_equal(r, 0.8f, 1e-6f);
    assert_float_equal(t, -1.2f, 1e-6f);
    assert_float_equal(b, 1.3f, 1e-6f);
    /* Strip only, no FOV (symmetric mode before the phone's DISPLAY_INFO). */
    rs.fov_set = false;
    rs.mark_strip = false;
    svb_shared_write_render(&block, &rs);
    assert_false(svbd_settings_apply_render(&s, &block));
    assert_false(s.mark_strip);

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
        assert_int_equal(p.sample_time_us, now - 2000);
        assert_int_equal(p.age_smooth_us, 2000);
        svbd_tracking_reported(t, &p, false);
        svbd_tracking_reported(t, &p, false); /* keep-alive repeat: stored once */
    }
    svbd_tracking_poll(t, now, &p);
    assert_false(p.fresh); /* same pose again */

    /* One late sample barely moves the mean age. */
    const svb_pose_state late = pose(11, now - 34000, 1.1f);
    svb_shared_write_pose(bridge.block, &late);
    svbd_tracking_poll(t, now, &p);
    assert_int_equal(p.age_us, 34000);
    assert_int_equal(p.age_smooth_us, 3000);

    /* Zero velocity: the compositor hands back the rotations we reported. */
    for (uint64_t id = 1; id <= 10; id++) {
        const svb_quat q = svb_quat_from_axis_angle((svb_vec3){0, 1, 0}, (float)id * 0.1f);
        svbd_pose_match m;
        assert_true(svbd_tracking_match(t, q, &m));
        assert_int_equal(m.pose_id, id);
        assert_true(svb_quat_angle_between(m.delta, SVB_QUAT_IDENTITY) < 1e-3f);
    }
    const svb_quat other = svb_quat_from_axis_angle((svb_vec3){1, 0, 0}, 1.2f);
    svbd_pose_match none;
    assert_false(svbd_tracking_match(t, other, &none));
    assert_int_equal(none.pose_id, 0);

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

/* SteamVR renders a rotation extrapolated from a reported pose with its
 * velocity; the match finds that pose, the prediction time and the delta. */
static void test_match_with_velocity(void **state)
{
    (void)state;
    svbd_settings s;
    svbd_settings_defaults(&s);
    (void)snprintf(s.shm_name, sizeof s.shm_name, "svb-test-vel-%lld",
                   (long long)svb_clock_now_us());
    svb_shm bridge;
    assert_int_equal(svb_shm_create(&bridge, s.shm_name), SVB_OK);
    svbd_tracking *t = svbd_tracking_create(&s);
    const int64_t now = svb_clock_now_us();
    svb_shared_set_status(bridge.block, now, true);

    /* Head pitched down 20 degrees, turning: the head-frame velocity is not
     * the world-frame one, so the two readings differ. */
    const svb_quat base = svb_quat_from_axis_angle((svb_vec3){1, 0, 0}, -0.35f);
    for (uint64_t id = 1; id <= 5; id++) {
        svb_pose_state ps = pose(id, now - 5000 + (int64_t)id * 1000, 0.0f);
        ps.q = svb_quat_mul(svb_quat_from_axis_angle((svb_vec3){0, 1, 0}, (float)id * 0.01f), base);
        ps.omega = svb_quat_rotate(svb_quat_conj(ps.q), (svb_vec3){0.0f, 2.0f, 0.0f});
        svb_shared_write_pose(bridge.block, &ps);
        svbd_hmd_pose p;
        svbd_tracking_poll(t, now, &p);
        assert_float_equal(p.omega_world.y, 2.0f, 1e-4f);
        assert_float_equal(p.omega_world.x, 0.0f, 1e-4f);
        svbd_tracking_reported(t, &p, true);
    }
    /* Pose 3 extrapolated 25 ms in world frame: exp(w t) * q. */
    const svb_quat q3 = svb_quat_mul(svb_quat_from_axis_angle((svb_vec3){0, 1, 0}, 0.03f), base);
    const svb_quat rendered =
        svb_quat_mul(svb_quat_from_rotvec((svb_vec3){0.0f, 2.0f * 0.025f, 0.0f}), q3);
    svbd_pose_match m;
    assert_true(svbd_tracking_match(t, rendered, &m));
    /* Several poses lie on the same arc (constant velocity): the newest wins,
     * and its delta still gives the rendered rotation exactly. */
    assert_true(m.pose_id >= 3);
    assert_false(m.local_velocity);
    const svb_quat qm =
        svb_quat_mul(svb_quat_from_axis_angle((svb_vec3){0, 1, 0}, (float)m.pose_id * 0.01f), base);
    assert_true(svb_quat_angle_between(svb_quat_mul(qm, m.delta), rendered) < 1e-3f);
    assert_float_equal(m.prediction_s, 0.025f - ((float)m.pose_id - 3.0f) * 0.005f, 2e-3f);

    /* Same, read as a head-frame velocity: q * exp(w_head t). */
    const svb_vec3 w_head = svb_quat_rotate(svb_quat_conj(q3), (svb_vec3){0.0f, 2.0f, 0.0f});
    const svb_quat rendered_local =
        svb_quat_mul(q3, svb_quat_from_rotvec(svb_vec3_scale(w_head, 0.025f)));
    assert_true(svbd_tracking_match(t, rendered_local, &m));
    assert_true(svb_quat_angle_between(rendered_local, rendered) < 1e-4f); /* same thing */

    assert_false(m.nearest);

    /* A rotation no velocity explains falls back to the closest pose, with
     * an exact delta. */
    const svb_quat off = svb_quat_mul(svb_quat_from_axis_angle((svb_vec3){0, 0, 1}, 0.05f), q3);
    assert_true(svbd_tracking_match(t, off, &m));
    assert_true(m.nearest);
    assert_int_equal(m.pose_id, 3);
    assert_true(svb_quat_angle_between(svb_quat_mul(q3, m.delta), off) < 1e-4f);
    /* Nothing reported near it: no match. */
    const svb_quat far = svb_quat_from_axis_angle((svb_vec3){0, 0, 1}, 1.5f);
    assert_false(svbd_tracking_match(t, far, &m));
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
        cmocka_unit_test(test_match_with_velocity),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
