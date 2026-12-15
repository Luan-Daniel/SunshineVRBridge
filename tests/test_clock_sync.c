#include "svb/clock_sync.h"
#include "test_util.h"

static void test_min_rtt_wins(void **state)
{
    (void)state;
    svb_clock_sync cs;
    svb_clock_sync_init(&cs, 10000000, 200000);
    svb_clock_sample s;
    assert_false(svb_clock_sync_estimate(&cs, 0, &s));

    /* True offset +5 s. Each pong is delayed asymmetrically by queueing,
     * except the fast one, which gives the true offset within 1 ms. */
    const int64_t off = 5000000;
    /* ping at 0, client replies at 30 ms bridge time, pong back at 40 ms */
    assert_true(svb_clock_sync_add(&cs, 0, 40000, 30000 + off));
    /* fast one: ping at 100 ms, reply at 101 ms, back at 102 ms */
    assert_true(svb_clock_sync_add(&cs, 100000, 102000, 101000 + off));
    /* slow one */
    assert_true(svb_clock_sync_add(&cs, 200000, 260000, 210000 + off));

    assert_true(svb_clock_sync_estimate(&cs, 300000, &s));
    assert_int_equal(s.rtt_us, 2000);
    assert_int_equal(s.offset_us, off);

    int64_t t = 0;
    assert_true(svb_clock_sync_to_bridge(&cs, 300000, 250000 + off, &t));
    assert_int_equal(t, 250000);
}

static void test_rejects_and_window(void **state)
{
    (void)state;
    svb_clock_sync cs;
    svb_clock_sync_init(&cs, 1000000, 100000);
    assert_false(svb_clock_sync_add(&cs, 1000, 500, 0));                 /* negative RTT */
    assert_false(svb_clock_sync_add(&cs, 0, 150000, 0));                 /* too slow */
    assert_true(svb_clock_sync_add(&cs, 0, 1000, 500 + 7));              /* rtt 1 ms, old */
    assert_true(svb_clock_sync_add(&cs, 5000000, 5010000, 5005000 + 9)); /* rtt 10 ms, recent */
    svb_clock_sample s;
    /* The fast sample has left the 1 s window: the recent one is used. */
    assert_true(svb_clock_sync_estimate(&cs, 5500000, &s));
    assert_int_equal(s.offset_us, 9);
    /* Nothing recent at all: newest sample is the fallback. */
    assert_true(svb_clock_sync_estimate(&cs, 60000000, &s));
    assert_int_equal(s.offset_us, 9);

    svb_clock_sync_reset(&cs);
    assert_false(svb_clock_sync_estimate(&cs, 0, &s));
}

static void test_ring_wraps(void **state)
{
    (void)state;
    svb_clock_sync cs;
    svb_clock_sync_init(&cs, 100000000, 200000);
    for (int i = 0; i < 100; i++) {
        const int64_t t = (int64_t)i * 1000000;
        assert_true(svb_clock_sync_add(&cs, t, t + 5000 + (i % 7) * 1000, t + 2500 + 42));
    }
    assert_int_equal(cs.count, SVB_CLOCK_SYNC_SAMPLES);
    svb_clock_sample s;
    assert_true(svb_clock_sync_estimate(&cs, 100000000, &s));
    assert_int_equal(s.rtt_us, 5000);
    assert_int_equal(s.offset_us, 42);
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_min_rtt_wins),
        cmocka_unit_test(test_rejects_and_window),
        cmocka_unit_test(test_ring_wraps),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
