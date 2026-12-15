#include "svb/orientation.h"
#include "test_util.h"

#define DEG(x) ((float)((x) * 3.14159265358979323846 / 180.0))

static const svb_vec3 EX = {1, 0, 0}, EZ = {0, 0, 1};

static void assert_vec(svb_vec3 v, float x, float y, float z)
{
    assert_float_near(v.x, x, 1e-4);
    assert_float_near(v.y, y, 1e-4);
    assert_float_near(v.z, z, 1e-4);
}

static svb_quat device_from_axes(svb_vec3 dx, svb_vec3 dy, svb_vec3 dz)
{
    /* Rotation matrix with columns dx, dy, dz -> quaternion. */
    const double m00 = (double)dx.x, m10 = (double)dx.y, m20 = (double)dx.z;
    const double m01 = (double)dy.x, m11 = (double)dy.y, m21 = (double)dy.z;
    const double m02 = (double)dz.x, m12 = (double)dz.y, m22 = (double)dz.z;
    const double tr = m00 + m11 + m22;
    svb_quat q;
    if (tr > 0) {
        const double s = sqrt(tr + 1.0) * 2;
        q = (svb_quat){(float)(0.25 * s), (float)((m21 - m12) / s), (float)((m02 - m20) / s),
                       (float)((m10 - m01) / s)};
    } else if (m00 > m11 && m00 > m22) {
        const double s = sqrt(1.0 + m00 - m11 - m22) * 2;
        q = (svb_quat){(float)((m21 - m12) / s), (float)(0.25 * s), (float)((m01 + m10) / s),
                       (float)((m02 + m20) / s)};
    } else if (m11 > m22) {
        const double s = sqrt(1.0 + m11 - m00 - m22) * 2;
        q = (svb_quat){(float)((m02 - m20) / s), (float)((m01 + m10) / s), (float)(0.25 * s),
                       (float)((m12 + m21) / s)};
    } else {
        const double s = sqrt(1.0 + m22 - m00 - m11) * 2;
        q = (svb_quat){(float)((m10 - m01) / s), (float)((m02 + m20) / s), (float)((m12 + m21) / s),
                       (float)(0.25 * s)};
    }
    return svb_quat_normalize(q);
}

static void test_level_north_is_identity(void **state)
{
    (void)state;
    /* ENU: X east, Y north, Z up. Device X -> up, Y -> west, Z -> south. */
    const svb_quat dev =
        device_from_axes((svb_vec3){0, 0, 1}, (svb_vec3){-1, 0, 0}, (svb_vec3){0, -1, 0});
    svb_orientation o;
    svb_orientation_init(&o, SVB_WORLD_ENU_Z_UP, SVB_MOUNT_LANDSCAPE_LEFT);
    o.recenter_pending = false; /* keep north as forward */
    const svb_quat head = svb_orientation_apply(&o, dev);
    assert_true(svb_quat_angle_between(head, SVB_QUAT_IDENTITY) < 1e-3f);
}

static void test_head_turns(void **state)
{
    (void)state;
    svb_orientation o;
    svb_orientation_init(&o, SVB_WORLD_ENU_Z_UP, SVB_MOUNT_LANDSCAPE_LEFT);
    o.recenter_pending = false;

    /* Facing west (turned left): device X up, Y south, Z east. */
    svb_quat head = svb_orientation_apply(
        &o, device_from_axes((svb_vec3){0, 0, 1}, (svb_vec3){0, -1, 0}, (svb_vec3){1, 0, 0}));
    svb_euler e = svb_quat_to_euler_yxz(head);
    assert_float_near(e.yaw, 90.0, 1e-2);
    assert_float_near(e.pitch, 0.0, 1e-2);

    /* Looking up at the sky while facing north: screen normal (Z) points
     * down, device X (up in the view) points north. */
    head = svb_orientation_apply(
        &o, device_from_axes((svb_vec3){0, 1, 0}, (svb_vec3){-1, 0, 0}, (svb_vec3){0, 0, -1}));
    e = svb_quat_to_euler_yxz(head);
    assert_float_near(e.pitch, 90.0, 1e-2);

    /* Head tilted left (roll): device X (view up) points west-ish. */
    const float c = cosf(DEG(20)), s = sinf(DEG(20));
    head = svb_orientation_apply(
        &o, device_from_axes((svb_vec3){-s, 0, c}, (svb_vec3){-c, 0, -s}, (svb_vec3){0, -1, 0}));
    e = svb_quat_to_euler_yxz(head);
    assert_float_near(e.roll, 20.0, 1e-2);
    assert_float_near(e.yaw, 0.0, 1e-2);

    /* The head frame axes come out where OpenVR expects them. */
    assert_vec(svb_quat_rotate(svb_orientation_apply(&o, device_from_axes((svb_vec3){0, 0, 1},
                                                                          (svb_vec3){-1, 0, 0},
                                                                          (svb_vec3){0, -1, 0})),
                               EX),
               1, 0, 0);
}

static void test_recenter_removes_yaw_only(void **state)
{
    (void)state;
    svb_orientation o;
    svb_orientation_init(&o, SVB_WORLD_ENU_Z_UP, SVB_MOUNT_LANDSCAPE_LEFT);
    /* First sample, facing west, becomes forward. */
    const svb_quat west =
        device_from_axes((svb_vec3){0, 0, 1}, (svb_vec3){0, -1, 0}, (svb_vec3){1, 0, 0});
    svb_quat head = svb_orientation_apply(&o, west);
    svb_euler e = svb_quat_to_euler_yxz(head);
    assert_float_near(e.yaw, 0.0, 1e-2);

    /* Now turn to north: that is 90 deg to the right of the new forward. */
    head = svb_orientation_apply(
        &o, device_from_axes((svb_vec3){0, 0, 1}, (svb_vec3){-1, 0, 0}, (svb_vec3){0, -1, 0}));
    e = svb_quat_to_euler_yxz(head);
    assert_float_near(e.yaw, -90.0, 1e-2);

    svb_orientation_request_recenter(&o);
    head = svb_orientation_apply(
        &o, device_from_axes((svb_vec3){0, 0, 1}, (svb_vec3){-1, 0, 0}, (svb_vec3){0, -1, 0}));
    e = svb_quat_to_euler_yxz(head);
    assert_float_near(e.yaw, 0.0, 1e-2);
}

static void test_mount_variants(void **state)
{
    (void)state;
    svb_orientation o;
    /* Landscape-right, facing north: device X down, Y east, Z south. */
    svb_orientation_init(&o, SVB_WORLD_ENU_Z_UP, SVB_MOUNT_LANDSCAPE_RIGHT);
    o.recenter_pending = false;
    svb_quat head = svb_orientation_apply(
        &o, device_from_axes((svb_vec3){0, 0, -1}, (svb_vec3){1, 0, 0}, (svb_vec3){0, -1, 0}));
    assert_true(svb_quat_angle_between(head, SVB_QUAT_IDENTITY) < 1e-3f);

    /* Portrait, facing north: device X east, Y up, Z south. */
    svb_orientation_init(&o, SVB_WORLD_ENU_Z_UP, SVB_MOUNT_PORTRAIT);
    o.recenter_pending = false;
    head = svb_orientation_apply(
        &o, device_from_axes((svb_vec3){1, 0, 0}, (svb_vec3){0, 0, 1}, (svb_vec3){0, -1, 0}));
    assert_true(svb_quat_angle_between(head, SVB_QUAT_IDENTITY) < 1e-3f);

    /* y_up world passes rotations through (besides the mount). */
    svb_orientation_init(&o, SVB_WORLD_Y_UP, SVB_MOUNT_PORTRAIT);
    o.recenter_pending = false;
    const svb_quat q = svb_quat_from_axis_angle(EZ, DEG(33));
    head = svb_orientation_apply(&o, q);
    assert_true(svb_quat_angle_between(head, q) < 1e-4f);
}

static void test_names(void **state)
{
    (void)state;
    svb_mount m;
    svb_world_frame w;
    assert_true(svb_mount_from_str("landscape_right", &m));
    assert_int_equal(m, SVB_MOUNT_LANDSCAPE_RIGHT);
    assert_false(svb_mount_from_str("sideways", &m));
    assert_true(svb_world_frame_from_str("y_up", &w));
    assert_int_equal(w, SVB_WORLD_Y_UP);
    assert_false(svb_world_frame_from_str("ned", &w));
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_level_north_is_identity),
        cmocka_unit_test(test_head_turns),
        cmocka_unit_test(test_recenter_removes_yaw_only),
        cmocka_unit_test(test_mount_variants),
        cmocka_unit_test(test_names),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
