#include <string.h>

#include "opentrack.h"
#include "test_util.h"

static double get_f64_le(const uint8_t *p)
{
    uint64_t u = 0;
    for (int i = 7; i >= 0; i--) {
        u = (u << 8) | p[i];
    }
    double d;
    memcpy(&d, &u, sizeof d);
    return d;
}

static void test_layout(void **state)
{
    (void)state;
    uint8_t pkt[SVB_OPENTRACK_PACKET_SIZE];
    const svb_quat q = svb_quat_from_axis_angle((svb_vec3){0, 1, 0}, 0.5235988f); /* 30 deg */
    svb_opentrack_encode((svb_vec3){1.0f, 2.0f, 3.0f}, q, NULL, pkt);
    assert_float_near(get_f64_le(pkt + 0), 1.0, 1e-9);
    assert_float_near(get_f64_le(pkt + 8), 2.0, 1e-9);
    assert_float_near(get_f64_le(pkt + 16), 3.0, 1e-9);
    assert_float_near(get_f64_le(pkt + 24), 30.0, 1e-3);
    assert_float_near(get_f64_le(pkt + 32), 0.0, 1e-3);
    assert_float_near(get_f64_le(pkt + 40), 0.0, 1e-3);

    /* Byte order: 1.0 is 00 00 00 00 00 00 f0 3f. */
    const uint8_t one[8] = {0, 0, 0, 0, 0, 0, 0xf0, 0x3f};
    assert_memory_equal(pkt, one, 8);
}

static void test_inversion(void **state)
{
    (void)state;
    uint8_t pkt[SVB_OPENTRACK_PACKET_SIZE];
    const svb_opentrack_axes axes = {true, true, true};
    const svb_quat q = svb_quat_mul(svb_quat_from_axis_angle((svb_vec3){0, 1, 0}, 0.2f),
                                    svb_quat_from_axis_angle((svb_vec3){1, 0, 0}, 0.1f));
    svb_opentrack_encode((svb_vec3){0, 0, 0}, q, &axes, pkt);
    assert_true(get_f64_le(pkt + 24) < 0.0);
    assert_true(get_f64_le(pkt + 32) < 0.0);
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_layout),
        cmocka_unit_test(test_inversion),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
