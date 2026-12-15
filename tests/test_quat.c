#include "svb/quat.h"
#include "test_util.h"

#define DEG(x) ((float)((x) * 3.14159265358979323846 / 180.0))

static const svb_vec3 X = {1, 0, 0}, Y = {0, 1, 0}, Z = {0, 0, 1};

static void test_rotate_axes(void **state)
{
    (void)state;
    const svb_quat qz = svb_quat_from_axis_angle(Z, DEG(90));
    const svb_vec3 v = svb_quat_rotate(qz, X);
    assert_float_near(v.x, 0.0, 1e-6);
    assert_float_near(v.y, 1.0, 1e-6);
    assert_float_near(v.z, 0.0, 1e-6);

    const svb_quat qx = svb_quat_from_axis_angle(X, DEG(-90));
    const svb_vec3 w = svb_quat_rotate(qx, (svb_vec3){1, 2, 3});
    /* (x, y, z) -> (x, z, -y) */
    assert_float_near(w.x, 1.0, 1e-5);
    assert_float_near(w.y, 3.0, 1e-5);
    assert_float_near(w.z, -2.0, 1e-5);
}

static void test_mul_and_conj(void **state)
{
    (void)state;
    const svb_quat a = svb_quat_from_axis_angle(Y, DEG(30));
    const svb_quat b = svb_quat_from_axis_angle(Y, DEG(60));
    const svb_quat c = svb_quat_mul(a, b);
    assert_float_near(svb_quat_angle_between(c, svb_quat_from_axis_angle(Y, DEG(90))), 0.0, 1e-3);
    const svb_quat id = svb_quat_mul(c, svb_quat_conj(c));
    assert_float_near(id.w, 1.0, 1e-6);
}

static void test_normalize_degenerate(void **state)
{
    (void)state;
    const svb_quat q = svb_quat_normalize((svb_quat){0, 0, 0, 0});
    assert_float_near(q.w, 1.0, 0);
    const svb_quat n = svb_quat_normalize((svb_quat){2, 0, 0, 0});
    assert_float_near(n.w, 1.0, 1e-6);
}

static void test_euler_each_axis(void **state)
{
    (void)state;
    svb_euler e = svb_quat_to_euler_yxz(svb_quat_from_axis_angle(Y, DEG(40)));
    assert_float_near(e.yaw, 40.0, 1e-3);
    assert_float_near(e.pitch, 0.0, 1e-3);
    assert_float_near(e.roll, 0.0, 1e-3);

    e = svb_quat_to_euler_yxz(svb_quat_from_axis_angle(X, DEG(-25)));
    assert_float_near(e.pitch, -25.0, 1e-3);
    assert_float_near(e.yaw, 0.0, 1e-3);

    e = svb_quat_to_euler_yxz(svb_quat_from_axis_angle(Z, DEG(15)));
    assert_float_near(e.roll, 15.0, 1e-3);
}

static void test_euler_combined(void **state)
{
    (void)state;
    const svb_quat q = svb_quat_mul(
        svb_quat_mul(svb_quat_from_axis_angle(Y, DEG(-70)), svb_quat_from_axis_angle(X, DEG(20))),
        svb_quat_from_axis_angle(Z, DEG(-10)));
    const svb_euler e = svb_quat_to_euler_yxz(q);
    assert_float_near(e.yaw, -70.0, 1e-3);
    assert_float_near(e.pitch, 20.0, 1e-3);
    assert_float_near(e.roll, -10.0, 1e-3);
    assert_float_near(svb_quat_yaw(q), DEG(-70), 1e-4);
}

static void test_euler_gimbal_lock(void **state)
{
    (void)state;
    const svb_quat q =
        svb_quat_mul(svb_quat_from_axis_angle(Y, DEG(30)), svb_quat_from_axis_angle(X, DEG(90)));
    const svb_euler e = svb_quat_to_euler_yxz(q);
    assert_float_near(e.pitch, 90.0, 1e-2);
    assert_float_near(e.yaw, 30.0, 1e-2);
    assert_float_near(e.roll, 0.0, 1e-9);
    /* Looking straight up still gives a usable yaw. */
    assert_float_near(svb_quat_yaw(q), DEG(30), 1e-3);
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_rotate_axes),          cmocka_unit_test(test_mul_and_conj),
        cmocka_unit_test(test_normalize_degenerate), cmocka_unit_test(test_euler_each_axis),
        cmocka_unit_test(test_euler_combined),       cmocka_unit_test(test_euler_gimbal_lock),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
