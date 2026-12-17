/* Render FOV modes ([render] in the bridge ini). */
#include <math.h>

#include "svb/render_fov.h"
#include "test_util.h"

static const svb_fov LENS = {1.2f, 0.9f, 1.1f, 1.3f};

static void test_modes(void **state)
{
    (void)state;
    svb_fov_config c;
    svb_fov_config_defaults(&c);
    assert_int_equal(c.mode, SVB_FOV_SYMMETRIC);
    svb_fov f;

    /* Symmetric and asymmetric follow the phone: nothing without it. */
    assert_false(svb_fov_compute(&c, NULL, &f));
    assert_true(svb_fov_compute(&c, &LENS, &f));
    assert_true(f.tan_outer == 1.2f && f.tan_inner == 1.2f);
    assert_true(f.tan_up == 1.3f && f.tan_down == 1.3f);

    c.mode = SVB_FOV_ASYMMETRIC;
    assert_false(svb_fov_compute(&c, NULL, &f));
    assert_true(svb_fov_compute(&c, &LENS, &f));
    assert_true(f.tan_outer == 1.2f && f.tan_inner == 0.9f);
    assert_true(f.tan_up == 1.1f && f.tan_down == 1.3f);

    /* Overscan widens every side. */
    c.overscan = 1.5f;
    assert_true(svb_fov_compute(&c, &LENS, &f));
    assert_float_equal(f.tan_inner, 1.35f, 1e-6f);
    c.overscan = 0.5f; /* below 1 is ignored */
    assert_true(svb_fov_compute(&c, &LENS, &f));
    assert_float_equal(f.tan_inner, 0.9f, 1e-6f);

    /* Custom ignores the phone. */
    c.mode = SVB_FOV_CUSTOM;
    c.overscan = 1.0f;
    c.outer_deg = 45.0f;
    c.inner_deg = 30.0f;
    c.up_deg = 45.0f;
    c.down_deg = 60.0f;
    assert_true(svb_fov_compute(&c, NULL, &f));
    assert_float_equal(f.tan_outer, 1.0f, 1e-5f);
    assert_float_equal(f.tan_inner, tanf(30.0f * 0.01745329f), 1e-5f);
    assert_float_equal(f.tan_down, tanf(60.0f * 0.01745329f), 1e-5f);

    /* Out of range: 80 degrees with overscan 2 is tan 11.3. */
    c.outer_deg = 80.0f;
    c.overscan = 2.0f;
    assert_false(svb_fov_compute(&c, NULL, &f));
}

static void test_projection(void **state)
{
    (void)state;
    float l, r, t, b;
    svb_fov_projection_raw(&LENS, 0, &l, &r, &t, &b);
    assert_true(l == -1.2f && r == 0.9f && t == -1.1f && b == 1.3f);
    svb_fov_projection_raw(&LENS, 1, &l, &r, &t, &b);
    assert_true(l == -0.9f && r == 1.2f && t == -1.1f && b == 1.3f);

    const svb_fov s = svb_fov_symmetric_deg(90.0f, 90.0f);
    assert_float_equal(s.tan_outer, 1.0f, 1e-5f);
    assert_float_equal(s.tan_down, 1.0f, 1e-5f);
    assert_true(svb_fov_valid(&s));
    const svb_fov bad = {NAN, 1.0f, 1.0f, 1.0f};
    assert_false(svb_fov_valid(&bad));
}

static void test_parse(void **state)
{
    (void)state;
    svb_fov_mode m;
    assert_true(svb_fov_mode_parse("Asymmetric", &m));
    assert_int_equal(m, SVB_FOV_ASYMMETRIC);
    assert_true(svb_fov_mode_parse("custom", &m));
    assert_string_equal(svb_fov_mode_str(m), "custom");
    assert_true(svb_fov_mode_parse("symmetric", &m));
    assert_false(svb_fov_mode_parse("wide", &m));
    assert_false(svb_fov_mode_parse("", &m));
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_modes),
        cmocka_unit_test(test_projection),
        cmocka_unit_test(test_parse),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
