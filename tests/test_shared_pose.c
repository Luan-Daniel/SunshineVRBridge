#include <stdio.h>
#include <string.h>

#include "svb/atomics.h"
#include "svb/clock.h"
#include "svb/shared_pose.h"
#include "test_util.h"

#ifndef _WIN32
#include <pthread.h>
#endif

static svb_shared_block g_block;

static svb_pose_state make_pose(uint64_t id)
{
    svb_pose_state p;
    memset(&p, 0, sizeof p);
    p.pose_id = id;
    p.sample_time_us = (int64_t)id * 1000;
    p.flags = SVB_POSE_SYNCED;
    p.q = svb_quat_from_axis_angle((svb_vec3){0, 1, 0}, (float)id * 0.001f);
    p.omega = (svb_vec3){0.0f, (float)id, 0.0f};
    return p;
}

static void test_ring(void **state)
{
    (void)state;
    svb_shared_init(&g_block);
    assert_true(svb_shared_valid(&g_block));
    svb_pose_state out;
    assert_false(svb_shared_read_latest(&g_block, &out));

    for (uint64_t id = 1; id <= 100; id++) {
        const svb_pose_state p = make_pose(id);
        svb_shared_write_pose(&g_block, &p);
    }
    assert_true(svb_shared_read_latest(&g_block, &out));
    assert_int_equal(out.pose_id, 100);
    assert_int_equal(out.sample_time_us, 100000);
    assert_float_near(out.omega.y, 100.0, 0);
    assert_int_equal(out.flags, SVB_POSE_SYNCED);

    assert_true(svb_shared_find(&g_block, 77, &out)); /* still in the ring */
    assert_int_equal(out.pose_id, 77);
    assert_false(svb_shared_find(&g_block, 30, &out)); /* overwritten */

    /* Nearest rotation: pose 90 rotated by a hair. */
    const svb_quat q = svb_quat_from_axis_angle((svb_vec3){0, 1, 0}, 0.0901f);
    assert_true(svb_shared_find_nearest(&g_block, q, 100000, 1000000, &out));
    assert_int_equal(out.pose_id, 90);
    /* Too old for the age limit. */
    assert_false(svb_shared_find_nearest(&g_block, q, 10000000, 1000, &out));

    svb_shared_set_status(&g_block, 123, true);
    bool active = false;
    assert_int_equal(svb_shared_heartbeat(&g_block, &active), 123);
    assert_true(active);
    svb_shared_mark_closed(&g_block);
    assert_false(svb_shared_valid(&g_block));
}

static void test_platform_mapping(void **state)
{
    (void)state;
    char name[64];
    snprintf(name, sizeof name, "svb-test-%lld", (long long)svb_clock_now_us());
    svb_shm writer, reader;
    assert_int_equal(svb_shm_create(&writer, name), SVB_OK);
    assert_int_equal(svb_shm_open(&reader, name), SVB_OK);
    assert_true(svb_shared_valid(reader.block));
    const svb_pose_state p = make_pose(5);
    svb_shared_write_pose(writer.block, &p);
    svb_pose_state out;
    assert_true(svb_shared_read_latest(reader.block, &out));
    assert_int_equal(out.pose_id, 5);
    svb_shm_close(&writer);
    /* The reader's mapping stays readable and shows the writer left. */
    assert_false(svb_shared_valid(reader.block));
    svb_shm_close(&reader);
    svb_shm missing;
    assert_int_equal(svb_shm_open(&missing, "svb-test-does-not-exist"), SVB_ERR_IO);
}

#ifndef _WIN32
static volatile int g_stop;

static void *writer_thread(void *arg)
{
    (void)arg;
    for (uint64_t id = 1; !g_stop; id++) {
        const svb_pose_state p = make_pose(id);
        svb_shared_write_pose(&g_block, &p);
    }
    return NULL;
}

/* A reader racing the writer must never see a torn entry. */
static void test_no_torn_reads(void **state)
{
    (void)state;
    svb_shared_init(&g_block);
    g_stop = 0;
    pthread_t th;
    assert_int_equal(pthread_create(&th, NULL, writer_thread, NULL), 0);
    /* Wait for the writer to start, then race it for a bounded time: on a
     * loaded CI runner the thread may start late. */
    const int64_t deadline = svb_clock_now_us() + 5000000;
    while (svb_load_acquire_u64(&g_block.write_count) == 0 && svb_clock_now_us() < deadline) {
    }
    long reads = 0;
    long attempts = 0;
    while ((attempts < 200000 || reads < 100) && svb_clock_now_us() < deadline) {
        attempts++;
        svb_pose_state out;
        if (svb_shared_read_latest(&g_block, &out)) {
            reads++;
            assert_int_equal(out.sample_time_us, (int64_t)out.pose_id * 1000);
            assert_float_near(out.omega.y, (double)(float)out.pose_id, 0);
        }
    }
    g_stop = 1;
    pthread_join(th, NULL);
    assert_true(reads > 0);
}
#endif

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_ring),
        cmocka_unit_test(test_platform_mapping),
#ifndef _WIN32
        cmocka_unit_test(test_no_torn_reads),
#endif
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
