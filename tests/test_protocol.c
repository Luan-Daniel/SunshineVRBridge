#include <math.h>
#include <string.h>

#include "svb/pose_protocol.h"
#include "test_util.h"

static void decode_vector(const char *name, svb_datagram *d)
{
    uint8_t buf[SVB_MAX_DATAGRAM];
    const size_t n = svb_test_vector(name, buf, sizeof buf);
    assert_int_equal(svb_proto_decode(buf, n, d), SVB_OK);
}

static void test_handshake_client(void **state)
{
    (void)state;
    svb_datagram d;
    decode_vector("handshake_client", &d);
    assert_int_equal(d.outer_type, SVB_PKT_HANDSHAKE);
    assert_int_equal(d.packet_number, 1);
    assert_int_equal(d.count, 1);
    const svb_handshake *hs = &d.packets[0].u.handshake;
    assert_int_equal(hs->board_type, 4);
    assert_int_equal(hs->imu_type, 0);
    assert_int_equal(hs->mcu_type, 3);
    assert_int_equal(hs->protocol_version, 22);
    assert_string_equal(hs->firmware, "moonlightVRmod/0.1");
    assert_true(hs->has_mac);
    const uint8_t mac[6] = {0x02, 0x53, 0x56, 0x42, 0x00, 0x01};
    assert_memory_equal(hs->mac, mac, 6);
    assert_true(svb_handshake_is_extended_client(hs));
}

static void test_handshake_roundtrip(void **state)
{
    (void)state;
    uint8_t want[SVB_MAX_DATAGRAM];
    const size_t want_n = svb_test_vector("handshake_client", want, sizeof want);
    svb_handshake hs;
    memset(&hs, 0, sizeof hs);
    hs.board_type = 4;
    hs.mcu_type = 3;
    hs.protocol_version = 22;
    strcpy(hs.firmware, "moonlightVRmod/0.1");
    const uint8_t mac[6] = {0x02, 0x53, 0x56, 0x42, 0x00, 0x01};
    memcpy(hs.mac, mac, 6);
    uint8_t buf[SVB_MAX_DATAGRAM];
    size_t n = 0;
    assert_int_equal(svb_proto_write_handshake(buf, sizeof buf, 1, &hs, &n), SVB_OK);
    assert_int_equal(n, want_n);
    assert_memory_equal(buf, want, n);
}

static void test_truncated_owotrack_handshake(void **state)
{
    (void)state;
    /* Old OwoTrack: header and board type only. */
    const uint8_t buf[] = {0, 0, 0, 3, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4};
    svb_datagram d;
    assert_int_equal(svb_proto_decode(buf, sizeof buf, &d), SVB_OK);
    assert_int_equal(d.packets[0].type, SVB_PKT_HANDSHAKE);
    assert_int_equal(d.packets[0].u.handshake.board_type, 4);
    assert_string_equal(d.packets[0].u.handshake.firmware, "");
    assert_false(d.packets[0].u.handshake.has_mac);
    assert_false(svb_handshake_is_extended_client(&d.packets[0].u.handshake));
}

static void test_bridge_messages(void **state)
{
    (void)state;
    uint8_t want[SVB_MAX_DATAGRAM], buf[SVB_MAX_DATAGRAM];
    size_t n = 0, want_n = 0;

    want_n = svb_test_vector("handshake_reply", want, sizeof want);
    assert_int_equal(svb_proto_write_handshake_reply(buf, sizeof buf, &n), SVB_OK);
    assert_int_equal(n, want_n);
    assert_memory_equal(buf, want, n);

    want_n = svb_test_vector("heartbeat_bridge", want, sizeof want);
    assert_int_equal(svb_proto_write_heartbeat(buf, sizeof buf, &n), SVB_OK);
    assert_int_equal(n, want_n);
    assert_memory_equal(buf, want, n);

    want_n = svb_test_vector("ping_bridge", want, sizeof want);
    assert_int_equal(svb_proto_write_ping(buf, sizeof buf, 0x12345678, &n), SVB_OK);
    assert_int_equal(n, want_n);
    assert_memory_equal(buf, want, n);

    want_n = svb_test_vector("sensor_info_ack", want, sizeof want);
    assert_int_equal(svb_proto_write_sensor_info_ack(buf, sizeof buf, 0, 1, &n), SVB_OK);
    assert_int_equal(n, want_n);
    assert_memory_equal(buf, want, n);

    assert_int_equal(svb_proto_write_handshake_reply(buf, 10, &n), SVB_ERR_NOSPACE);
    assert_int_equal(svb_proto_write_ping(buf, 15, 1, &n), SVB_ERR_NOSPACE);
}

static void test_pose_bundle(void **state)
{
    (void)state;
    svb_datagram d;
    decode_vector("pose_bundle", &d);
    assert_int_equal(d.outer_type, SVB_PKT_BUNDLE);
    assert_int_equal(d.packet_number, 42);
    assert_int_equal(d.count, 3);

    assert_int_equal(d.packets[0].type, SVB_PKT_ROTATION_DATA);
    const svb_rotation *r = &d.packets[0].u.rotation;
    assert_int_equal(r->sensor_id, 0);
    assert_float_near(r->q.w, 0.5, 1e-6);
    assert_float_near(r->q.x, 0.5, 1e-6);
    assert_float_near(r->q.y, 0.5, 1e-6);
    assert_float_near(r->q.z, 0.5, 1e-6);

    assert_int_equal(d.packets[1].type, SVB_PKT_ACCEL);
    assert_float_near(d.packets[1].u.accel.accel.x, 1.0, 1e-6);
    assert_float_near(d.packets[1].u.accel.accel.y, -2.0, 1e-6);
    assert_float_near(d.packets[1].u.accel.accel.z, 0.5, 1e-6);

    assert_int_equal(d.packets[2].type, SVB_PKT_EXT_POSE_TIMESTAMP);
    assert_int_equal(d.packets[2].u.pose_timestamp.sensor_id, 0);
    assert_int_equal(d.packets[2].u.pose_timestamp.sensor_time_us, 1234567890123LL);
    assert_int_equal(d.packets[2].u.pose_timestamp.send_time_us, 1234567892000LL);
}

static void test_pose_bundle_writer_matches_vector(void **state)
{
    (void)state;
    uint8_t want[SVB_MAX_DATAGRAM], buf[SVB_MAX_DATAGRAM];
    const size_t want_n = svb_test_vector("pose_bundle", want, sizeof want);
    svb_bundle_writer w;
    svb_bundle_begin(&w, buf, sizeof buf, 42);
    svb_bundle_add_rotation_data(&w, 0, (svb_quat){0.5f, 0.5f, 0.5f, 0.5f});
    svb_bundle_add_accel(&w, 0, (svb_vec3){1.0f, -2.0f, 0.5f});
    const svb_pose_timestamp ts = {0, 1234567890123LL, 1234567892000LL};
    svb_bundle_add_pose_timestamp(&w, &ts);
    size_t n = 0;
    assert_int_equal(svb_bundle_end(&w, &n), SVB_OK);
    assert_int_equal(n, want_n);
    assert_memory_equal(buf, want, n);

    /* Too small: sticky error. */
    svb_bundle_begin(&w, buf, 30, 42);
    svb_bundle_add_rotation_data(&w, 0, SVB_QUAT_IDENTITY);
    svb_bundle_add_pose_timestamp(&w, &ts);
    assert_int_equal(svb_bundle_end(&w, &n), SVB_ERR_NOSPACE);
}

static void test_pong_time_sync(void **state)
{
    (void)state;
    svb_datagram d;
    decode_vector("pong_time_sync", &d);
    assert_int_equal(d.packet_number, 43);
    assert_int_equal(d.count, 2);
    assert_int_equal(d.packets[0].type, SVB_PKT_PING_PONG);
    assert_int_equal(d.packets[0].u.ping_id, 0x12345678);
    assert_int_equal(d.packets[1].type, SVB_PKT_EXT_TIME_SYNC);
    assert_int_equal(d.packets[1].u.time_sync.ping_id, 0x12345678);
    assert_int_equal(d.packets[1].u.time_sync.client_time_us, 1234567900000LL);

    uint8_t want[SVB_MAX_DATAGRAM], buf[SVB_MAX_DATAGRAM];
    const size_t want_n = svb_test_vector("pong_time_sync", want, sizeof want);
    svb_bundle_writer w;
    svb_bundle_begin(&w, buf, sizeof buf, 43);
    svb_bundle_add_pong(&w, 0x12345678);
    const svb_time_sync ts = {0x12345678, 1234567900000LL};
    svb_bundle_add_time_sync(&w, &ts);
    size_t n = 0;
    assert_int_equal(svb_bundle_end(&w, &n), SVB_OK);
    assert_int_equal(n, want_n);
    assert_memory_equal(buf, want, n);
}

/* Bridge -> client extensions of v2 (RENDER_INFO, FRAME_POSE). */
static void test_render_info_and_frame_pose(void **state)
{
    (void)state;
    svb_datagram d;
    decode_vector("render_info", &d);
    assert_int_equal(d.packet_number, 45);
    assert_int_equal(d.count, 1);
    assert_int_equal(d.packets[0].type, SVB_PKT_EXT_RENDER_INFO);
    const svb_render_info_pkt *ri = &d.packets[0].u.render_info;
    assert_int_equal(ri->eye_width, 1200);
    assert_int_equal(ri->eye_height, 1080);
    assert_int_equal(ri->image_top, 0);
    assert_int_equal(ri->mark_cell_px, 16);
    assert_int_equal(ri->flags, SVB_RENDER_INFO_FRAME_POSES);
    assert_true(ri->tan_outer == 1.25f && ri->tan_inner == 1.0f);
    assert_true(ri->tan_up == 1.5f && ri->tan_down == 1.5f);

    uint8_t want[SVB_MAX_DATAGRAM], buf[SVB_MAX_DATAGRAM];
    size_t want_n = svb_test_vector("render_info", want, sizeof want);
    svb_bundle_writer w;
    svb_bundle_begin(&w, buf, sizeof buf, 45);
    svb_bundle_add_render_info(&w, ri);
    size_t n = 0;
    assert_int_equal(svb_bundle_end(&w, &n), SVB_OK);
    assert_int_equal(n, want_n);
    assert_memory_equal(buf, want, n);

    decode_vector("frame_pose", &d);
    assert_int_equal(d.packet_number, 46);
    assert_int_equal(d.packets[0].type, SVB_PKT_EXT_FRAME_POSE);
    const svb_frame_pose *fp = &d.packets[0].u.frame_pose;
    assert_true(fp->pose_id == 0x0102030405ull);
    assert_int_equal(fp->frame_index, 77);
    assert_float_equal(fp->delta.w, 0.8f, 1e-6f);
    assert_float_equal(fp->delta.y, 0.6f, 1e-6f);
    assert_float_equal(fp->delta.x, 0.0f, 1e-6f);
    assert_float_equal(fp->prediction_s, 0.025f, 1e-7f);

    want_n = svb_test_vector("frame_pose", want, sizeof want);
    const svb_frame_pose exact = {0x0102030405ull, 77, {0.8f, 0.0f, 0.6f, 0.0f}, 0.025f};
    svb_bundle_begin(&w, buf, sizeof buf, 46);
    svb_bundle_add_frame_pose(&w, &exact);
    assert_int_equal(svb_bundle_end(&w, &n), SVB_OK);
    assert_int_equal(n, want_n);
    assert_memory_equal(buf, want, n);
}

static void test_display_info(void **state)
{
    (void)state;
    svb_datagram d;
    decode_vector("display_info", &d);
    assert_int_equal(d.packet_number, 44);
    assert_int_equal(d.count, 1);
    assert_int_equal(d.packets[0].type, SVB_PKT_EXT_DISPLAY_INFO);
    const svb_display_info *di = &d.packets[0].u.display_info;
    assert_int_equal(di->width, 2400);
    assert_int_equal(di->height, 1080);
    assert_true(di->refresh_hz == 60.0f);
    assert_true(di->ipd_m == 0.0625f);
    assert_true(di->tan_left == 1.25f && di->tan_right == 1.0f);
    assert_true(di->tan_up == 1.5f && di->tan_down == 1.5f);

    uint8_t want[SVB_MAX_DATAGRAM], buf[SVB_MAX_DATAGRAM];
    const size_t want_n = svb_test_vector("display_info", want, sizeof want);
    svb_bundle_writer w;
    svb_bundle_begin(&w, buf, sizeof buf, 44);
    svb_bundle_add_display_info(&w, di);
    size_t n = 0;
    assert_int_equal(svb_bundle_end(&w, &n), SVB_OK);
    assert_int_equal(n, want_n);
    assert_memory_equal(buf, want, n);

    /* Implausible values are rejected as malformed. */
    svb_display_info bad = *di;
    bad.width = 2401; /* odd: eyes would not split evenly */
    assert_false(svb_display_info_valid(&bad));
    bad = *di;
    bad.ipd_m = NAN;
    assert_false(svb_display_info_valid(&bad));
    svb_bundle_begin(&w, buf, sizeof buf, 45);
    bad = *di;
    bad.refresh_hz = 1000.0f;
    svb_bundle_add_display_info(&w, &bad);
    assert_int_equal(svb_bundle_end(&w, &n), SVB_OK);
    assert_int_equal(svb_proto_decode(buf, n, &d), SVB_ERR_PROTOCOL);
}

static void test_small_packets(void **state)
{
    (void)state;
    svb_datagram d;
    decode_vector("heartbeat_client", &d);
    assert_int_equal(d.packets[0].type, SVB_PKT_HEARTBEAT);
    assert_int_equal(d.packet_number, 44);

    decode_vector("heartbeat_bridge", &d);
    assert_int_equal(d.packets[0].type, SVB_PKT_HEARTBEAT);

    decode_vector("sensor_info_client", &d);
    assert_int_equal(d.packets[0].type, SVB_PKT_SENSOR_INFO);
    assert_int_equal(d.packets[0].u.sensor_info.sensor_id, 0);
    assert_int_equal(d.packets[0].u.sensor_info.status, 1);

    decode_vector("user_action_reset_yaw", &d);
    assert_int_equal(d.packets[0].type, SVB_PKT_USER_ACTION);
    assert_int_equal(d.packets[0].u.user_action, SVB_ACTION_RESET_YAW);

    decode_vector("ping_bridge", &d);
    assert_int_equal(d.packets[0].type, SVB_PKT_PING_PONG);
    assert_int_equal(d.packets[0].u.ping_id, 0x12345678);
}

static void test_rotation_variants(void **state)
{
    (void)state;
    svb_datagram d;
    decode_vector("rotation_owotrack", &d);
    assert_int_equal(d.packets[0].type, SVB_PKT_ROTATION);
    assert_int_equal(d.packet_number, 7);
    assert_float_near(d.packets[0].u.rotation.q.w, 0.5, 1e-6);

    decode_vector("rotation_and_accel", &d);
    assert_int_equal(d.packets[0].type, SVB_PKT_ROTATION_AND_ACCEL);
    const svb_rotation *r = &d.packets[0].u.rotation;
    assert_float_near(r->q.w, 0.70710678, 1e-4);
    assert_float_near(r->q.z, 0.70710678, 1e-4);
    assert_float_near(r->q.x, 0.0, 1e-6);
    assert_true(r->has_accel);
    assert_float_near(r->accel.x, 1.0, 1e-6);
    assert_float_near(r->accel.z, -2.0, 1e-6);
}

static void test_malformed(void **state)
{
    (void)state;
    svb_datagram d;
    uint8_t buf[SVB_MAX_DATAGRAM];
    size_t n = svb_test_vector("pose_bundle", buf, sizeof buf);

    /* Every truncation of a valid bundle must be rejected or decode cleanly,
     * never read out of bounds (ASan checks that). */
    for (size_t cut = 0; cut < n; cut++) {
        (void)svb_proto_decode(buf, cut, &d);
    }
    assert_int_equal(svb_proto_decode(buf, 11, &d), SVB_ERR_PROTOCOL);

    /* Inner length larger than the rest of the datagram. */
    buf[12] = 0xFF;
    assert_int_equal(svb_proto_decode(buf, n, &d), SVB_ERR_PROTOCOL);

    /* NaN quaternion. */
    n = svb_test_vector("rotation_owotrack", buf, sizeof buf);
    buf[12] = 0x7F;
    buf[13] = 0xC0;
    buf[14] = 0x00;
    buf[15] = 0x00;
    assert_int_equal(svb_proto_decode(buf, n, &d), SVB_ERR_PROTOCOL);

    /* All-zero quaternion. */
    memset(buf + 12, 0, 16);
    assert_int_equal(svb_proto_decode(buf, n, &d), SVB_ERR_PROTOCOL);

    /* Nested bundle. */
    const uint8_t nested[] = {0, 0, 0, 100, 0, 0, 0, 0, 0, 0, 0, 1, 0, 4, 0, 0, 0, 100};
    assert_int_equal(svb_proto_decode(nested, sizeof nested, &d), SVB_ERR_PROTOCOL);

    assert_int_equal(svb_proto_decode(NULL, 0, &d), SVB_ERR_INVALID_ARG);
}

static void test_unknown_packet_kept(void **state)
{
    (void)state;
    const uint8_t buf[] = {0, 0, 0, 99, 0, 0, 0, 0, 0, 0, 0, 5, 1, 2, 3};
    svb_datagram d;
    assert_int_equal(svb_proto_decode(buf, sizeof buf, &d), SVB_OK);
    assert_int_equal(d.count, 1);
    assert_int_equal(d.packets[0].type, 99);
}

int main(void)
{
    const struct CMUnitTest tests[] = {
        cmocka_unit_test(test_handshake_client),
        cmocka_unit_test(test_handshake_roundtrip),
        cmocka_unit_test(test_truncated_owotrack_handshake),
        cmocka_unit_test(test_bridge_messages),
        cmocka_unit_test(test_pose_bundle),
        cmocka_unit_test(test_pose_bundle_writer_matches_vector),
        cmocka_unit_test(test_pong_time_sync),
        cmocka_unit_test(test_display_info),
        cmocka_unit_test(test_small_packets),
        cmocka_unit_test(test_rotation_variants),
        cmocka_unit_test(test_malformed),
        cmocka_unit_test(test_unknown_packet_kept),
        cmocka_unit_test(test_render_info_and_frame_pose),
    };
    return cmocka_run_group_tests(tests, NULL, NULL);
}
