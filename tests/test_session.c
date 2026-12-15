#include <string.h>

#include "log.h"
#include "session.h"
#include "test_util.h"

typedef struct sent_msg {
    svb_addr to;
    uint8_t buf[128];
    size_t len;
} sent_msg;

typedef struct recorder {
    sent_msg sent[64];
    size_t nsent;
    svb_pose_sample poses[64];
    size_t nposes;
    int recenters;
    int last_source;
    int source_changes;
} recorder;

static void rec_send(void *ctx, const svb_addr *to, const uint8_t *buf, size_t len)
{
    recorder *r = ctx;
    if (r->nsent < 64 && len <= sizeof r->sent[0].buf) {
        r->sent[r->nsent].to = *to;
        memcpy(r->sent[r->nsent].buf, buf, len);
        r->sent[r->nsent].len = len;
        r->nsent++;
    }
}

static void rec_pose(void *ctx, const svb_pose_sample *s)
{
    recorder *r = ctx;
    if (r->nposes < 64) {
        r->poses[r->nposes++] = *s;
    }
}

static void rec_recenter(void *ctx, int idx)
{
    (void)idx;
    ((recorder *)ctx)->recenters++;
}

static void rec_source(void *ctx, int idx)
{
    recorder *r = ctx;
    r->last_source = idx;
    r->source_changes++;
}

typedef struct fixture {
    recorder rec;
    svb_session s;
} fixture;

static int setup(void **state)
{
    static fixture f;
    memset(&f, 0, sizeof f);
    f.rec.last_source = -1;
    const svb_session_callbacks cb = {&f.rec, rec_send, rec_pose, rec_recenter, rec_source, NULL};
    svb_session_init(&f.s, &cb, 1000, 10000, 0);
    *state = &f;
    return 0;
}

static void feed_vector(fixture *f, const svb_addr *from, const char *name, int64_t now)
{
    uint8_t buf[SVB_MAX_DATAGRAM];
    const size_t n = svb_test_vector(name, buf, sizeof buf);
    svb_session_on_datagram(&f->s, from, buf, n, now);
}

static void send_pose_ts(fixture *f, const svb_addr *from, uint64_t number, int64_t now,
                         int64_t sensor_us)
{
    uint8_t buf[SVB_MAX_DATAGRAM];
    svb_bundle_writer w;
    svb_bundle_begin(&w, buf, sizeof buf, number);
    svb_bundle_add_rotation_data(&w, 0, SVB_QUAT_IDENTITY);
    const svb_pose_timestamp ts = {0, sensor_us, sensor_us + 100};
    svb_bundle_add_pose_timestamp(&w, &ts);
    size_t n = 0;
    assert_int_equal(svb_bundle_end(&w, &n), SVB_OK);
    svb_session_on_datagram(&f->s, from, buf, n, now);
}

static void send_pose(fixture *f, const svb_addr *from, uint64_t number, int64_t now)
{
    uint8_t buf[SVB_MAX_DATAGRAM];
    svb_bundle_writer w;
    svb_bundle_begin(&w, buf, sizeof buf, number);
    svb_bundle_add_rotation_data(&w, 0, SVB_QUAT_IDENTITY);
    const svb_pose_timestamp ts = {0, 1000 + (int64_t)number, 2000 + (int64_t)number};
    svb_bundle_add_pose_timestamp(&w, &ts);
    size_t n = 0;
    assert_int_equal(svb_bundle_end(&w, &n), SVB_OK);
    svb_session_on_datagram(&f->s, from, buf, n, now);
}

static void test_handshake_reply(void **state)
{
    fixture *f = *state;
    const svb_addr a = svb_test_addr(40000);
    feed_vector(f, &a, "handshake_client", 1000);
    assert_int_equal(f->rec.nsent, 1);
    assert_int_equal(f->rec.sent[0].len, SVB_HANDSHAKE_REPLY_SIZE);
    assert_true(svb_addr_equal(&f->rec.sent[0].to, &a));
    uint8_t want[SVB_MAX_DATAGRAM];
    const size_t n = svb_test_vector("handshake_reply", want, sizeof want);
    assert_memory_equal(f->rec.sent[0].buf, want, n);
    assert_true(f->s.clients[0].used);
    assert_true(f->s.clients[0].extended);
}

static void test_pose_needs_handshake(void **state)
{
    fixture *f = *state;
    const svb_addr a = svb_test_addr(40000);
    send_pose(f, &a, 5, 1000);
    assert_int_equal(f->rec.nposes, 0);
    assert_int_equal(f->s.stats.unknown_sender, 1);
}

static void test_pose_flow_and_ordering(void **state)
{
    fixture *f = *state;
    const svb_addr a = svb_test_addr(40000);
    feed_vector(f, &a, "handshake_client", 1000);
    send_pose(f, &a, 10, 2000);
    send_pose(f, &a, 11, 3000);
    send_pose(f, &a, 11, 4000); /* duplicate */
    send_pose(f, &a, 9, 5000);  /* late */
    assert_int_equal(f->rec.nposes, 2);
    assert_int_equal(f->rec.poses[0].pose_id, 10);
    assert_true(f->rec.poses[0].has_timestamp);
    assert_int_equal(f->rec.poses[0].sensor_time_us, 1010);
    assert_int_equal(f->rec.poses[0].send_time_us, 2010);
    assert_int_equal(f->rec.poses[1].recv_time_us, 3000);
    assert_int_equal(f->s.stats.out_of_order, 2);
    assert_int_equal(f->rec.last_source, 0);
    assert_int_equal(f->rec.source_changes, 1);
}

static void test_owotrack_rotation_without_timestamp(void **state)
{
    fixture *f = *state;
    const svb_addr a = svb_test_addr(40001);
    const uint8_t hs[] = {0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4};
    svb_session_on_datagram(&f->s, &a, hs, sizeof hs, 100);
    assert_false(f->s.clients[0].extended);
    feed_vector(f, &a, "rotation_owotrack", 200);
    assert_int_equal(f->rec.nposes, 1);
    assert_false(f->rec.poses[0].has_timestamp);
    assert_int_equal(f->rec.poses[0].pose_id, 7);
}

static void test_keepalive_and_time_sync(void **state)
{
    fixture *f = *state;
    const svb_addr a = svb_test_addr(40000);
    feed_vector(f, &a, "handshake_client", 1000000);
    f->rec.nsent = 0;
    svb_session_tick(&f->s, 1000000);
    assert_int_equal(f->rec.nsent, 2);
    uint8_t want[SVB_MAX_DATAGRAM];
    size_t n = svb_test_vector("heartbeat_bridge", want, sizeof want);
    assert_int_equal(f->rec.sent[0].len, n);
    assert_memory_equal(f->rec.sent[0].buf, want, n);
    assert_int_equal(f->rec.sent[1].len, 16);
    assert_int_equal(f->rec.sent[1].buf[3], SVB_PKT_PING_PONG);

    /* No new keepalive before 500 ms. */
    svb_session_tick(&f->s, 1400000);
    assert_int_equal(f->rec.nsent, 2);

    /* Pong 20 ms later, client clock 5 s ahead. */
    const int32_t id = f->s.clients[0].ping_id;
    uint8_t buf[SVB_MAX_DATAGRAM];
    svb_bundle_writer w;
    svb_bundle_begin(&w, buf, sizeof buf, 59);
    svb_bundle_add_pong(&w, id);
    const svb_time_sync ts = {id, 1000000 + 10000 + 5000000};
    svb_bundle_add_time_sync(&w, &ts);
    assert_int_equal(svb_bundle_end(&w, &n), SVB_OK);
    svb_session_on_datagram(&f->s, &a, buf, n, 1020000);
    assert_int_equal(f->s.clients[0].rtt_us, 20000);
    svb_clock_sample cs;
    assert_true(svb_clock_sync_estimate(&f->s.clients[0].clock, 1020000, &cs));
    assert_int_equal(cs.offset_us, 5000000);
    assert_int_equal(cs.rtt_us, 20000);

    /* Later poses carry sensor times converted to the bridge clock. */
    send_pose_ts(f, &a, 60, 1030000, 1025000 + 5000000);
    assert_true(f->rec.poses[f->rec.nposes - 1].synced);
    assert_int_equal(f->rec.poses[f->rec.nposes - 1].sample_time_us, 1025000);
    /* Implausible times (in the future, or over 1 s old) fall back to receive time. */
    send_pose_ts(f, &a, 61, 1040000, 1050000 + 5000000);
    assert_false(f->rec.poses[f->rec.nposes - 1].synced);
    assert_int_equal(f->rec.poses[f->rec.nposes - 1].sample_time_us, 1040000);
    send_pose_ts(f, &a, 62, 3000000, 1000000 + 5000000);
    assert_false(f->rec.poses[f->rec.nposes - 1].synced);

    svb_client_report r;
    assert_true(svb_session_take_stats(&f->s, 0, 1.0, 3000000, &r));
    assert_true(r.synced);
    assert_true(r.has_latency);
    assert_float_near(r.latency_ms, 5.0, 1e-9);
    assert_float_near(r.rtt_ms, 20.0, 1e-9);
    assert_float_near(r.poses_per_s, 3.0, 1e-9);
    assert_float_near(r.loss_pct, 0.0, 1e-9);

    svb_session_tick(&f->s, 1500000);
    assert_int_equal(f->rec.nsent, 4);
}

static void test_sensor_info_ack(void **state)
{
    fixture *f = *state;
    const svb_addr a = svb_test_addr(40000);
    feed_vector(f, &a, "handshake_client", 1000);
    f->rec.nsent = 0;
    feed_vector(f, &a, "sensor_info_client", 2000);
    assert_int_equal(f->rec.nsent, 1);
    uint8_t want[SVB_MAX_DATAGRAM];
    const size_t n = svb_test_vector("sensor_info_ack", want, sizeof want);
    assert_int_equal(f->rec.sent[0].len, n);
    assert_memory_equal(f->rec.sent[0].buf, want, n);
}

static void test_user_action_recenter(void **state)
{
    fixture *f = *state;
    const svb_addr a = svb_test_addr(40000);
    feed_vector(f, &a, "handshake_client", 1000);
    feed_vector(f, &a, "user_action_reset_yaw", 2000);
    assert_int_equal(f->rec.recenters, 1);
}

static void test_source_switching(void **state)
{
    fixture *f = *state;
    const svb_addr a = svb_test_addr(40000);
    const svb_addr b = svb_test_addr(40002);
    feed_vector(f, &a, "handshake_client", 0);
    feed_vector(f, &b, "handshake_client", 0);
    send_pose(f, &a, 10, 100000);
    send_pose(f, &b, 10, 110000); /* ignored: a is active */
    assert_int_equal(f->rec.nposes, 1);
    assert_int_equal(f->s.stats.poses_ignored, 1);

    /* a goes silent for longer than the source timeout. */
    svb_session_tick(&f->s, 1200000);
    assert_int_equal(f->s.active, -1);
    send_pose(f, &b, 11, 1300000);
    assert_int_equal(f->rec.nposes, 2);
    assert_int_equal(f->rec.poses[1].client_index, 1);
    assert_int_equal(f->s.active, 1);

    /* Clients that stay silent past forget_ms are dropped. */
    svb_session_tick(&f->s, 20000000);
    assert_false(f->s.clients[0].used);
    assert_false(f->s.clients[1].used);
}

static void test_garbage_counted(void **state)
{
    fixture *f = *state;
    const svb_addr a = svb_test_addr(40000);
    const uint8_t junk[] = {1, 2, 3};
    svb_session_on_datagram(&f->s, &a, junk, sizeof junk, 0);
    assert_int_equal(f->s.stats.malformed, 1);
}

static void test_loss_estimate(void **state)
{
    fixture *f = *state;
    const svb_addr a = svb_test_addr(40000);
    feed_vector(f, &a, "handshake_client", 0);
    for (uint64_t n = 10; n < 30; n += 2) { /* every other datagram lost */
        send_pose(f, &a, n, (int64_t)n * 1000);
    }
    svb_client_report r;
    assert_true(svb_session_take_stats(&f->s, 0, 1.0, 40000, &r));
    assert_float_near(r.loss_pct, 100.0 * 9.0 / 19.0, 1e-9);
    assert_false(svb_session_take_stats(&f->s, 5, 1.0, 40000, &r));
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test_setup(test_handshake_reply, setup),
        cmocka_unit_test_setup(test_pose_needs_handshake, setup),
        cmocka_unit_test_setup(test_pose_flow_and_ordering, setup),
        cmocka_unit_test_setup(test_owotrack_rotation_without_timestamp, setup),
        cmocka_unit_test_setup(test_keepalive_and_time_sync, setup),
        cmocka_unit_test_setup(test_sensor_info_ack, setup),
        cmocka_unit_test_setup(test_user_action_recenter, setup),
        cmocka_unit_test_setup(test_source_switching, setup),
        cmocka_unit_test_setup(test_garbage_counted, setup),
        cmocka_unit_test_setup(test_loss_estimate, setup),
    };
    svb_log_set_level(SVB_LOG_OFF);
    if (svb_net_init() != SVB_OK) { /* WSAStartup, needed for address parsing on Windows */
        return 1;
    }
    const int failed = cmocka_run_group_tests(tests, NULL, NULL);
    svb_net_cleanup();
    return failed;
}
