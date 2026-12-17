#include <stdio.h>
#include <string.h>

#include "svb/atomics.h"
#include "svb/clock.h"
#include "svb/pose_protocol.h"
#include "svb/shared_frame.h"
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

static void test_render_section(void **state)
{
    (void)state;
    svb_shared_init(&g_block);
    svb_render_state r;
    assert_false(svb_shared_read_render(&g_block, &r)); /* older bridge: all zero */
    const svb_render_state w = {true, {1.0f, 0.9f, 1.1f, 1.2f}, true};
    svb_shared_write_render(&g_block, &w);
    assert_true(svb_shared_read_render(&g_block, &r));
    assert_true(r.fov_set && r.mark_strip);
    assert_true(r.fov.tan_inner == 0.9f && r.fov.tan_down == 1.2f);
    /* An invalid FOV is not passed on. */
    const svb_render_state bad = {true, {0.0f, 0.9f, 1.1f, 1.2f}, false};
    svb_shared_write_render(&g_block, &bad);
    assert_true(svb_shared_read_render(&g_block, &r));
    assert_false(r.fov_set);
}

static svb_frame_block g_frames;

static void test_frame_channel(void **state)
{
    (void)state;
    svb_frame_init(&g_frames);
    assert_true(svb_frame_valid(&g_frames));
    svb_render_info ri;
    assert_false(svb_frame_read_render(&g_frames, &ri));
    const svb_render_info w = {SVB_RENDER_INFO_MARK_FRAME_INDEX, 1200, 1016, 64, 16,
                               {1.0f, 0.9f, 1.1f, 1.2f}};
    svb_frame_write_render(&g_frames, &w);
    assert_true(svb_frame_read_render(&g_frames, &ri));
    assert_int_equal(ri.eye_height, 1016);
    assert_int_equal(ri.image_top, 64);
    assert_int_equal(ri.flags, SVB_RENDER_INFO_MARK_FRAME_INDEX);
    assert_true(ri.fov.tan_up == 1.1f);

    uint64_t cursor = 0;
    svb_frame_state out[SVB_FRAME_RING];
    assert_int_equal(svb_frame_read_new(&g_frames, &cursor, out, SVB_FRAME_RING), 0);
    for (uint64_t i = 1; i <= 5; i++) {
        const svb_frame_state f = {i, 100 + i, (int64_t)i * 11000, true, SVB_QUAT_IDENTITY, 0.02f};
        svb_frame_write(&g_frames, &f);
    }
    assert_int_equal(svb_frame_read_new(&g_frames, &cursor, out, SVB_FRAME_RING), 5);
    assert_int_equal(out[0].frame_index, 1);
    assert_int_equal(out[4].pose_id, 105);
    assert_true(out[4].matched);
    assert_int_equal(svb_frame_heartbeat(&g_frames), 55000);
    assert_int_equal(svb_frame_read_new(&g_frames, &cursor, out, SVB_FRAME_RING), 0);

    /* A slow reader skips what the ring overwrote and keeps the newest. */
    for (uint64_t i = 6; i <= 100; i++) {
        const svb_frame_state f = {i, 100 + i, 0, false, SVB_QUAT_IDENTITY, 0.0f};
        svb_frame_write(&g_frames, &f);
    }
    const size_t n = svb_frame_read_new(&g_frames, &cursor, out, SVB_FRAME_RING);
    assert_int_equal(n, SVB_FRAME_RING - 1);
    assert_int_equal(out[n - 1].frame_index, 100);
    assert_false(out[n - 1].matched);

    /* Driver restarted (count went back): read from the start again. */
    svb_frame_init(&g_frames);
    const svb_frame_state f = {1, 7, 0, true, SVB_QUAT_IDENTITY, 0.0f};
    svb_frame_write(&g_frames, &f);
    assert_int_equal(svb_frame_read_new(&g_frames, &cursor, out, SVB_FRAME_RING), 1);
    assert_int_equal(out[0].pose_id, 7);
}

static void test_frame_mapping(void **state)
{
    (void)state;
    char name[64];
    snprintf(name, sizeof name, "svb-test-frame-%lld", (long long)svb_clock_now_us());
    svb_frame_shm driver, bridge;
    assert_int_equal(svb_frame_shm_open(&bridge, name), SVB_ERR_IO); /* not yet */
    assert_int_equal(svb_frame_shm_create(&driver, name), SVB_OK);
    assert_int_equal(svb_frame_shm_open(&bridge, name), SVB_OK);
    assert_true(svb_frame_valid(bridge.block));
    const svb_frame_state f = {1, 9, 0, true, SVB_QUAT_IDENTITY, 0.0f};
    svb_frame_write(driver.block, &f);
    uint64_t cursor = 0;
    svb_frame_state out[4];
    assert_int_equal(svb_frame_read_new(bridge.block, &cursor, out, 4), 1);
    svb_frame_shm_close(&driver);
    assert_false(svb_frame_valid(bridge.block));
    svb_frame_shm_close(&bridge);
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
        cmocka_unit_test(test_ring),           cmocka_unit_test(test_platform_mapping),
        cmocka_unit_test(test_render_section), cmocka_unit_test(test_frame_channel),
        cmocka_unit_test(test_frame_mapping),
#ifndef _WIN32
        cmocka_unit_test(test_no_torn_reads),
#endif
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
