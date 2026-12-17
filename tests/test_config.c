#include <string.h>

#include "config.h"
#include "test_util.h"

static void test_defaults(void **state)
{
    (void)state;
    svb_config c;
    svb_config_defaults(&c);
    assert_int_equal(c.listen_port, 6970);
    assert_int_equal(c.opentrack_port, 4242);
    assert_true(c.opentrack_enabled);
    assert_int_equal(c.mount, SVB_MOUNT_LANDSCAPE_LEFT);
}

static void test_load(void **state)
{
    (void)state;
    svb_config c;
    svb_config_defaults(&c);
    char err[128];
    const char *ini = "\xEF\xBB\xBF; comment\r\n"
                      "[network]\r\n"
                      "listen_port = 7000 ; inline comment\r\n"
                      "bind_address=::\n"
                      "\n"
                      "# another comment\n"
                      "[orientation]\n"
                      "mount = portrait\n"
                      "world = y_up\n"
                      "[opentrack]\n"
                      "enabled = no\n"
                      "invert_yaw = true\n"
                      "[filter]\n"
                      "enabled = yes\n"
                      "min_cutoff_hz = 2.5\n"
                      "[prediction]\n"
                      "horizon_ms = 25\n"
                      "max_ms = 80\n"
                      "[shared_memory]\n"
                      "enabled = off\n"
                      "[log]\n"
                      "level = debug\n"
                      "file =\n";
    assert_int_equal(svb_config_load_string(&c, ini, err, sizeof err), SVB_OK);
    assert_int_equal(c.listen_port, 7000);
    assert_string_equal(c.bind_address, "::");
    assert_int_equal(c.mount, SVB_MOUNT_PORTRAIT);
    assert_int_equal(c.world, SVB_WORLD_Y_UP);
    assert_false(c.opentrack_enabled);
    assert_true(c.invert_yaw);
    assert_int_equal(c.log_level, SVB_LOG_DEBUG);
    assert_true(c.tracker.filter_enabled);
    assert_float_near(c.tracker.min_cutoff_hz, 2.5, 1e-6);
    assert_int_equal(c.prediction_horizon_ms, 25);
    assert_int_equal(c.tracker.max_predict_us, 80000);
    assert_false(c.shm_enabled);
    assert_string_equal(c.log_file, "");
}

static void test_errors(void **state)
{
    (void)state;
    svb_config c;
    char err[128];
    svb_config_defaults(&c);
    assert_int_equal(
        svb_config_load_string(&c, "[network]\nlisten_port = 70000\n", err, sizeof err),
        SVB_ERR_CONFIG);
    assert_non_null(strstr(err, "line 2"));

    svb_config_defaults(&c);
    assert_int_equal(svb_config_load_string(&c, "[network]\nnope = 1\n", err, sizeof err),
                     SVB_ERR_CONFIG);
    assert_non_null(strstr(err, "nope"));

    svb_config_defaults(&c);
    assert_int_equal(svb_config_load_string(&c, "[network\n", err, sizeof err), SVB_ERR_CONFIG);
    assert_non_null(strstr(err, "syntax error"));

    svb_config_defaults(&c);
    assert_int_equal(svb_config_load_string(&c, "just text\n", err, sizeof err), SVB_ERR_CONFIG);
    svb_config_defaults(&c);
    assert_int_equal(svb_config_load_string(&c, "[filter]\nbeta = abc\n", err, sizeof err),
                     SVB_ERR_CONFIG);

    svb_config_defaults(&c);
    assert_int_equal(svb_config_load_string(&c, "[display]\ntarget = 99999\n", err, sizeof err),
                     SVB_ERR_CONFIG);

    assert_int_equal(svb_config_load(&c, "/nonexistent/svb.ini", err, sizeof err), SVB_ERR_IO);
}

static void test_display(void **state)
{
    (void)state;
    svb_config c;
    svb_config_defaults(&c);
    assert_string_equal(c.display_target, "auto");
    assert_true(c.display_extend);
    char err[128];
    assert_int_equal(svb_config_load_string(
                         &c, "[display]\ntarget = \\\\.\\DISPLAY2\nextend = no\n", err, sizeof err),
                     SVB_OK);
    assert_string_equal(c.display_target, "\\\\.\\DISPLAY2");
    assert_false(c.display_extend);
}

static void test_render(void **state)
{
    (void)state;
    svb_config c;
    svb_config_defaults(&c);
    assert_int_equal(c.fov.mode, SVB_FOV_SYMMETRIC);
    assert_false(c.mark_strip);
    char err[128];
    assert_int_equal(svb_config_load_string(&c,
                                            "[render]\nfov = custom\nfov_outer_deg = 52\n"
                                            "fov_inner_deg = 41.5\nfov_up_deg = 48\n"
                                            "fov_down_deg = 55\noverscan = 1.2\nmark_strip = yes\n",
                                            err, sizeof err),
                     SVB_OK);
    assert_int_equal(c.fov.mode, SVB_FOV_CUSTOM);
    assert_float_equal(c.fov.inner_deg, 41.5f, 1e-6f);
    assert_float_equal(c.fov.overscan, 1.2f, 1e-6f);
    assert_true(c.mark_strip);
    assert_int_equal(svb_config_load_string(&c, "[render]\nfov = wide\n", err, sizeof err),
                     SVB_ERR_CONFIG);
    assert_int_equal(svb_config_load_string(&c, "[render]\nfov_outer_deg = 85\n", err, sizeof err),
                     SVB_ERR_CONFIG);
    assert_int_equal(svb_config_load_string(&c, "[render]\noverscan = 0.9\n", err, sizeof err),
                     SVB_ERR_CONFIG);
}

static void test_shipped_config_loads(void **state)
{
    (void)state;
    svb_config c;
    svb_config_defaults(&c);
    char err[128];
    assert_int_equal(svb_config_load(&c, SVB_SHIPPED_CONFIG, err, sizeof err), SVB_OK);
    svb_config d;
    svb_config_defaults(&d);
    assert_memory_equal(&c, &d, sizeof c);
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_defaults), cmocka_unit_test(test_load),
        cmocka_unit_test(test_errors),   cmocka_unit_test(test_display),
        cmocka_unit_test(test_render),   cmocka_unit_test(test_shipped_config_loads),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
