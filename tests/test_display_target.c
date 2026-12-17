/* Choice of the monitor the driver draws on ([display] target). */
#include <string.h>

#include "svb/display_target.h"
#include "svb/shared_pose.h"
#include "test_util.h"

static void test_parse(void **state)
{
    (void)state;
    svb_display_target t;
    assert_true(svb_display_target_parse(NULL, &t));
    assert_int_equal(t.kind, SVB_DISPLAY_AUTO);
    assert_true(svb_display_target_parse("  ", &t));
    assert_int_equal(t.kind, SVB_DISPLAY_AUTO);
    assert_true(svb_display_target_parse("Auto", &t));
    assert_int_equal(t.kind, SVB_DISPLAY_AUTO);
    assert_true(svb_display_target_parse("VIRTUAL", &t));
    assert_int_equal(t.kind, SVB_DISPLAY_VIRTUAL);
    assert_true(svb_display_target_parse("primary", &t));
    assert_int_equal(t.kind, SVB_DISPLAY_PRIMARY);
    assert_true(svb_display_target_parse("main", &t));
    assert_int_equal(t.kind, SVB_DISPLAY_PRIMARY);
    assert_true(svb_display_target_parse(" secondary ", &t));
    assert_int_equal(t.kind, SVB_DISPLAY_SECONDARY);
    assert_true(svb_display_target_parse("2", &t));
    assert_int_equal(t.kind, SVB_DISPLAY_INDEX);
    assert_int_equal(t.index, 2);
    assert_false(svb_display_target_parse("999", &t));
    assert_true(svb_display_target_parse("\\\\.\\DISPLAY3", &t));
    assert_int_equal(t.kind, SVB_DISPLAY_NAME);
    assert_string_equal(t.name, "\\\\.\\DISPLAY3");
    assert_false(svb_display_target_parse("a name that is much too long for the field", &t));
}

/* A typical Apollo session: a real 1080p main screen, a real 1440p second
 * screen and the virtual display Apollo made at the stream size. */
static const svb_monitor_info k_monitors[] = {
    {"\\\\.\\DISPLAY1", "DELL U2415", 0, 0, 1920, 1080, true, false},
    {"\\\\.\\DISPLAY2", "LG ULTRAGEAR", 1920, 0, 2560, 1440, false, false},
    {"\\\\.\\DISPLAY9", "SudoMaker Virtual Display", 4480, 0, 2400, 1080, false, true},
};
enum { N = sizeof k_monitors / sizeof k_monitors[0] };

static int pick(const char *text, uint32_t w, uint32_t h)
{
    svb_display_target t;
    assert_true(svb_display_target_parse(text, &t));
    return svb_display_pick(&t, k_monitors, N, w, h);
}

static void test_pick(void **state)
{
    (void)state;
    assert_int_equal(pick("auto", 2400, 1080), 2);
    /* Virtual display at another size (Windows kept an older mode): still it. */
    assert_int_equal(pick("auto", 1280, 720), 2);
    /* Same size as a real screen but a virtual one exists at that size too: virtual wins. */
    assert_int_equal(pick("virtual", 1920, 1080), 2);
    assert_int_equal(pick("primary", 2400, 1080), 0);
    assert_int_equal(pick("secondary", 2400, 1080), 1);
    assert_int_equal(pick("1", 0, 0), 1);
    assert_int_equal(pick("7", 0, 0), -1);
    assert_int_equal(pick("display2", 0, 0), 1);
    assert_int_equal(pick("\\\\.\\DISPLAY9", 0, 0), 2);
    assert_int_equal(pick("ultragear", 0, 0), 1);
    assert_int_equal(pick("nothing like it", 0, 0), -1);

    /* Sunshine with only real screens: auto takes the one of the stream size. */
    svb_display_target t;
    assert_true(svb_display_target_parse("auto", &t));
    assert_int_equal(svb_display_pick(&t, k_monitors, 2, 2560, 1440), 1);
    assert_int_equal(svb_display_pick(&t, k_monitors, 2, 2400, 1080), -1);
    assert_true(svb_display_target_parse("virtual", &t));
    assert_int_equal(svb_display_pick(&t, k_monitors, 2, 1920, 1080), -1);
    assert_true(svb_display_target_parse("secondary", &t));
    assert_int_equal(svb_display_pick(&t, k_monitors, 1, 1920, 1080), -1);
    /* One monitor not flagged primary (should not happen, but): primary is that one. */
    svb_monitor_info one = k_monitors[1];
    assert_true(svb_display_target_parse("primary", &t));
    assert_int_equal(svb_display_pick(&t, &one, 1, 0, 0), 0);
}

static void test_virtual_names(void **state)
{
    (void)state;
    assert_true(svb_display_name_is_virtual("SudoMaker Virtual Display"));
    assert_true(svb_display_name_is_virtual("VDD by MTT"));
    assert_true(svb_display_name_is_virtual("Linux FHD"));
    assert_false(svb_display_name_is_virtual("DELL U2415"));
    assert_false(svb_display_name_is_virtual(NULL));
}

static void test_shared_options(void **state)
{
    (void)state;
    static svb_shared_block b;
    svb_shared_init(&b);
    char target[32];
    bool extend = false;
    assert_false(svb_shared_read_display_options(&b, target, sizeof target, &extend));
    svb_shared_write_display_options(&b, "secondary", true);
    assert_true(svb_shared_read_display_options(&b, target, sizeof target, &extend));
    assert_string_equal(target, "secondary");
    assert_true(extend);
    svb_shared_write_display_options(&b, "a target name of more than thirty-one characters", false);
    assert_true(svb_shared_read_display_options(&b, target, sizeof target, &extend));
    assert_int_equal(strlen(target), 31);
    assert_false(extend);
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_parse),
        cmocka_unit_test(test_pick),
        cmocka_unit_test(test_virtual_names),
        cmocka_unit_test(test_shared_options),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
