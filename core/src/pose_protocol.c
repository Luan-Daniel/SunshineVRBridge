#include "svb/pose_protocol.h"

#include <math.h>
#include <string.h>

#include "bytes.h"

/* ---- Decoding ----------------------------------------------------------- */

static svb_status quat_checked(float x, float y, float z, float w, svb_quat *out)
{
    const svb_quat q = {w, x, y, z};
    if (!svb_quat_is_finite(q)) {
        return SVB_ERR_PROTOCOL;
    }
    const float n2 = w * w + x * x + y * y + z * z;
    if (!(n2 > 1e-6f)) {
        return SVB_ERR_PROTOCOL;
    }
    *out = svb_quat_normalize(q);
    return SVB_OK;
}

static float finite_or_zero(float f)
{
    return isfinite(f) ? f : 0.0f;
}

static svb_status decode_handshake(svb_reader *r, svb_handshake *hs)
{
    memset(hs, 0, sizeof *hs);
    /* Every field is optional, as in SlimeVR-Server: old OwoTrack builds send
     * a truncated handshake. */
    if (svb_reader_remaining(r) >= 4) {
        hs->board_type = svb_read_i32(r);
    }
    if (svb_reader_remaining(r) >= 4) {
        hs->imu_type = svb_read_i32(r);
    }
    if (svb_reader_remaining(r) >= 4) {
        hs->mcu_type = svb_read_i32(r);
    }
    if (svb_reader_remaining(r) >= 12) {
        (void)svb_read_u32(r);
        (void)svb_read_u32(r);
        (void)svb_read_u32(r);
    }
    if (svb_reader_remaining(r) >= 4) {
        hs->protocol_version = svb_read_i32(r);
    }
    size_t fw_len = 0;
    if (svb_reader_remaining(r) >= 1) {
        fw_len = svb_read_u8(r);
    }
    if (fw_len > svb_reader_remaining(r)) {
        fw_len = svb_reader_remaining(r);
    }
    const uint8_t *fw = NULL;
    if (fw_len > 0 && svb_reader_take(r, fw_len, &fw)) {
        size_t n = 0;
        while (n < fw_len && n < SVB_FIRMWARE_MAX - 1 && fw[n] != 0) {
            const uint8_t c = fw[n];
            /* Printable ASCII only, so the narrowing to char is exact. */
            // NOLINTNEXTLINE(bugprone-narrowing-conversions)
            hs->firmware[n] = (c >= 0x20 && c < 0x7f) ? (char)c : '?';
            n++;
        }
        hs->firmware[n] = '\0';
    }
    const uint8_t *mac = NULL;
    if (svb_reader_remaining(r) >= 6 && svb_reader_take(r, 6, &mac)) {
        memcpy(hs->mac, mac, 6);
        static const uint8_t zero[6] = {0};
        hs->has_mac = memcmp(hs->mac, zero, 6) != 0;
    }
    return r->err ? SVB_ERR_PROTOCOL : SVB_OK;
}

/* Decode the body of one packet of the given type. */
static svb_status decode_body(int32_t type, svb_reader *r, svb_packet *p)
{
    memset(p, 0, sizeof *p);
    p->type = type;
    svb_status st = SVB_OK;

    switch (type) {
    case SVB_PKT_HEARTBEAT:
        break;
    case SVB_PKT_ROTATION: {
        /* Legacy OwoTrack rotation: x, y, z, w floats. An empty body is a
         * heartbeat (what the bridge itself sends with this id). */
        if (svb_reader_remaining(r) == 0) {
            p->type = SVB_PKT_HEARTBEAT;
            break;
        }
        const float x = svb_read_f32(r), y = svb_read_f32(r), z = svb_read_f32(r),
                    w = svb_read_f32(r);
        if (r->err) {
            return SVB_ERR_PROTOCOL;
        }
        p->u.rotation.sensor_id = 0;
        st = quat_checked(x, y, z, w, &p->u.rotation.q);
        break;
    }
    case SVB_PKT_HANDSHAKE:
        st = decode_handshake(r, &p->u.handshake);
        break;
    case SVB_PKT_ACCEL: {
        p->u.accel.accel.x = finite_or_zero(svb_read_f32(r));
        p->u.accel.accel.y = finite_or_zero(svb_read_f32(r));
        p->u.accel.accel.z = finite_or_zero(svb_read_f32(r));
        if (r->err) {
            return SVB_ERR_PROTOCOL;
        }
        /* OwoTrack omits the sensor id. */
        p->u.accel.sensor_id = svb_reader_remaining(r) >= 1 ? svb_read_u8(r) : 0;
        break;
    }
    case SVB_PKT_PING_PONG:
        p->u.ping_id = svb_read_i32(r);
        break;
    case SVB_PKT_SENSOR_INFO:
        p->u.sensor_info.sensor_id = svb_read_u8(r);
        p->u.sensor_info.status = svb_read_u8(r);
        if (!r->err && svb_reader_remaining(r) >= 1) {
            p->u.sensor_info.imu_type = svb_read_u8(r);
        }
        break;
    case SVB_PKT_ROTATION_DATA: {
        p->u.rotation.sensor_id = svb_read_u8(r);
        (void)svb_read_u8(r); /* data type: 1 normal, 2 correction */
        const float x = svb_read_f32(r), y = svb_read_f32(r), z = svb_read_f32(r),
                    w = svb_read_f32(r);
        if (r->err) {
            return SVB_ERR_PROTOCOL;
        }
        /* The trailing calibration-info byte is optional. */
        st = quat_checked(x, y, z, w, &p->u.rotation.q);
        break;
    }
    case SVB_PKT_USER_ACTION:
        p->u.user_action = svb_read_u8(r);
        break;
    case SVB_PKT_ROTATION_AND_ACCEL: {
        const float qs = 1.0f / 32768.0f; /* Q15 */
        const float as = 1.0f / 128.0f;
        p->u.rotation.sensor_id = svb_read_u8(r);
        const float x = (float)svb_read_i16(r) * qs, y = (float)svb_read_i16(r) * qs,
                    z = (float)svb_read_i16(r) * qs, w = (float)svb_read_i16(r) * qs;
        p->u.rotation.accel.x = (float)svb_read_i16(r) * as;
        p->u.rotation.accel.y = (float)svb_read_i16(r) * as;
        p->u.rotation.accel.z = (float)svb_read_i16(r) * as;
        if (r->err) {
            return SVB_ERR_PROTOCOL;
        }
        p->u.rotation.has_accel = true;
        st = quat_checked(x, y, z, w, &p->u.rotation.q);
        break;
    }
    case SVB_PKT_EXT_POSE_TIMESTAMP:
        p->u.pose_timestamp.sensor_id = svb_read_u8(r);
        p->u.pose_timestamp.sensor_time_us = svb_read_i64(r);
        p->u.pose_timestamp.send_time_us = svb_read_i64(r);
        break;
    case SVB_PKT_EXT_TIME_SYNC:
        p->u.time_sync.ping_id = svb_read_i32(r);
        p->u.time_sync.client_time_us = svb_read_i64(r);
        break;
    case SVB_PKT_EXT_DISPLAY_INFO: {
        svb_display_info *di = &p->u.display_info;
        di->width = svb_read_u16(r);
        di->height = svb_read_u16(r);
        di->refresh_hz = svb_read_f32(r);
        di->ipd_m = svb_read_f32(r);
        di->tan_left = svb_read_f32(r);
        di->tan_right = svb_read_f32(r);
        di->tan_up = svb_read_f32(r);
        di->tan_down = svb_read_f32(r);
        if (r->err) {
            return SVB_ERR_PROTOCOL;
        }
        st = svb_display_info_valid(di) ? SVB_OK : SVB_ERR_PROTOCOL;
        break;
    }
    case SVB_PKT_EXT_RENDER_INFO: {
        svb_render_info_pkt *ri = &p->u.render_info;
        ri->eye_width = svb_read_u16(r);
        ri->eye_height = svb_read_u16(r);
        ri->image_top = svb_read_u16(r);
        ri->mark_cell_px = svb_read_u16(r);
        ri->flags = svb_read_u32(r);
        ri->tan_outer = svb_read_f32(r);
        ri->tan_inner = svb_read_f32(r);
        ri->tan_up = svb_read_f32(r);
        ri->tan_down = svb_read_f32(r);
        break;
    }
    case SVB_PKT_EXT_FRAME_POSE: {
        svb_frame_pose *fp = &p->u.frame_pose;
        fp->pose_id = svb_read_u64(r);
        fp->frame_index = svb_read_u64(r);
        const float x = svb_read_f32(r);
        const float y = svb_read_f32(r);
        const float z = svb_read_f32(r);
        const float w = svb_read_f32(r);
        fp->prediction_s = finite_or_zero(svb_read_f32(r));
        if (r->err) {
            return SVB_ERR_PROTOCOL;
        }
        st = quat_checked(x, y, z, w, &fp->delta);
        break;
    }
    default:
        /* Unknown or not needed by the bridge: keep the type only. */
        break;
    }
    if (r->err) {
        return SVB_ERR_PROTOCOL;
    }
    return st;
}

static svb_status push_packet(svb_datagram *out, int32_t type, svb_reader *body)
{
    if (out->count >= SVB_MAX_PACKETS_PER_DATAGRAM) {
        out->dropped++;
        return SVB_OK;
    }
    const svb_status st = decode_body(type, body, &out->packets[out->count]);
    if (st != SVB_OK) {
        return st;
    }
    out->count++;
    return SVB_OK;
}

static svb_status decode_bundle(svb_reader *r, svb_datagram *out, bool compact)
{
    while (svb_reader_remaining(r) > 0) {
        size_t len = compact ? svb_read_u8(r) : svb_read_u16(r);
        if (r->err) {
            return SVB_ERR_PROTOCOL;
        }
        if (len > svb_reader_remaining(r)) {
            return SVB_ERR_PROTOCOL;
        }
        if (len == 0) {
            continue;
        }
        const uint8_t *inner = NULL;
        (void)svb_reader_take(r, len, &inner);
        svb_reader ir = svb_reader_make(inner, len);
        const int32_t type = compact ? (int32_t)svb_read_u8(&ir) : svb_read_i32(&ir);
        if (ir.err) {
            return SVB_ERR_PROTOCOL;
        }
        if (type == SVB_PKT_BUNDLE || type == SVB_PKT_BUNDLE_COMPACT || type == SVB_PKT_HANDSHAKE) {
            return SVB_ERR_PROTOCOL; /* no nesting, no handshake in bundles */
        }
        const svb_status st = push_packet(out, type, &ir);
        if (st != SVB_OK) {
            return st;
        }
    }
    return SVB_OK;
}

svb_status svb_proto_decode(const uint8_t *buf, size_t len, svb_datagram *out)
{
    if (!buf || !out) {
        return SVB_ERR_INVALID_ARG;
    }
    out->count = 0;
    out->dropped = 0;
    svb_reader r = svb_reader_make(buf, len);
    out->outer_type = svb_read_i32(&r);
    out->packet_number = svb_read_u64(&r);
    if (r.err) {
        return SVB_ERR_PROTOCOL;
    }
    if (out->outer_type == SVB_PKT_BUNDLE) {
        return decode_bundle(&r, out, false);
    }
    if (out->outer_type == SVB_PKT_BUNDLE_COMPACT) {
        return decode_bundle(&r, out, true);
    }
    return push_packet(out, out->outer_type, &r);
}

/* ---- Encoding ----------------------------------------------------------- */

static svb_status finish(const svb_writer *w, size_t *written)
{
    if (w->err) {
        return SVB_ERR_NOSPACE;
    }
    if (written) {
        *written = w->pos;
    }
    return SVB_OK;
}

static void write_header(svb_writer *w, int32_t type, uint64_t number)
{
    svb_write_i32(w, type);
    svb_write_u64(w, number);
}

svb_status svb_proto_write_handshake_reply(uint8_t *buf, size_t cap, size_t *written)
{
    if (!buf) {
        return SVB_ERR_INVALID_ARG;
    }
    if (cap < SVB_HANDSHAKE_REPLY_SIZE) {
        return SVB_ERR_NOSPACE;
    }
    memset(buf, 0, SVB_HANDSHAKE_REPLY_SIZE);
    buf[0] = SVB_PKT_HANDSHAKE;
    memcpy(buf + 1, SVB_HANDSHAKE_REPLY_TEXT, sizeof SVB_HANDSHAKE_REPLY_TEXT - 1);
    if (written) {
        *written = SVB_HANDSHAKE_REPLY_SIZE;
    }
    return SVB_OK;
}

svb_status svb_proto_write_heartbeat(uint8_t *buf, size_t cap, size_t *written)
{
    if (!buf) {
        return SVB_ERR_INVALID_ARG;
    }
    svb_writer w = svb_writer_make(buf, cap);
    write_header(&w, SVB_PKT_ROTATION, 0); /* id 1, empty: SlimeVR heartbeat */
    return finish(&w, written);
}

svb_status svb_proto_write_ping(uint8_t *buf, size_t cap, int32_t ping_id, size_t *written)
{
    if (!buf) {
        return SVB_ERR_INVALID_ARG;
    }
    svb_writer w = svb_writer_make(buf, cap);
    write_header(&w, SVB_PKT_PING_PONG, 0);
    svb_write_i32(&w, ping_id);
    return finish(&w, written);
}

svb_status svb_proto_write_sensor_info_ack(uint8_t *buf, size_t cap, uint8_t sensor_id,
                                           uint8_t status, size_t *written)
{
    if (!buf) {
        return SVB_ERR_INVALID_ARG;
    }
    /* SlimeVR-Server sends this one without a packet number. */
    svb_writer w = svb_writer_make(buf, cap);
    svb_write_i32(&w, SVB_PKT_SENSOR_INFO);
    svb_write_u8(&w, sensor_id);
    svb_write_u8(&w, status);
    return finish(&w, written);
}

svb_status svb_proto_write_handshake(uint8_t *buf, size_t cap, uint64_t packet_number,
                                     const svb_handshake *hs, size_t *written)
{
    if (!buf || !hs) {
        return SVB_ERR_INVALID_ARG;
    }
    svb_writer w = svb_writer_make(buf, cap);
    write_header(&w, SVB_PKT_HANDSHAKE, packet_number);
    svb_write_i32(&w, hs->board_type);
    svb_write_i32(&w, hs->imu_type);
    svb_write_i32(&w, hs->mcu_type);
    svb_write_u32(&w, 0);
    svb_write_u32(&w, 0);
    svb_write_u32(&w, 0);
    svb_write_i32(&w, hs->protocol_version);
    size_t fw_len = 0;
    while (fw_len < SVB_FIRMWARE_MAX - 1 && hs->firmware[fw_len] != '\0') {
        fw_len++;
    }
    svb_write_u8(&w, (uint8_t)fw_len);
    svb_write_bytes(&w, hs->firmware, fw_len);
    svb_write_bytes(&w, hs->mac, 6);
    return finish(&w, written);
}

void svb_bundle_begin(svb_bundle_writer *w, uint8_t *buf, size_t cap, uint64_t packet_number)
{
    w->buf = buf;
    w->cap = cap;
    w->len = 0;
    w->status = buf ? SVB_OK : SVB_ERR_INVALID_ARG;
    if (w->status != SVB_OK) {
        return;
    }
    svb_writer bw = svb_writer_make(buf, cap);
    write_header(&bw, SVB_PKT_BUNDLE, packet_number);
    w->len = bw.pos;
    if (bw.err) {
        w->status = SVB_ERR_NOSPACE;
    }
}

/* Inner packet framing: u16 length, then int32 type + body. */
static svb_writer bundle_inner_begin(svb_bundle_writer *w, int32_t type)
{
    svb_writer iw = svb_writer_make(w->buf + w->len, w->status == SVB_OK ? w->cap - w->len : 0);
    if (w->status != SVB_OK) {
        iw.err = true;
    }
    svb_write_u16(&iw, 0); /* patched in bundle_inner_end */
    svb_write_i32(&iw, type);
    return iw;
}

static void bundle_inner_end(svb_bundle_writer *w, svb_writer *iw)
{
    if (w->status != SVB_OK) {
        return;
    }
    if (iw->err || iw->pos - 2 > 0xFFFF) {
        w->status = SVB_ERR_NOSPACE;
        return;
    }
    const size_t inner = iw->pos - 2;
    iw->p[0] = (uint8_t)(inner >> 8);
    iw->p[1] = (uint8_t)inner;
    w->len += iw->pos;
}

void svb_bundle_add_rotation_data(svb_bundle_writer *w, uint8_t sensor_id, svb_quat q)
{
    svb_writer iw = bundle_inner_begin(w, SVB_PKT_ROTATION_DATA);
    svb_write_u8(&iw, sensor_id);
    svb_write_u8(&iw, 1); /* data type: normal */
    svb_write_f32(&iw, q.x);
    svb_write_f32(&iw, q.y);
    svb_write_f32(&iw, q.z);
    svb_write_f32(&iw, q.w);
    svb_write_u8(&iw, 0); /* calibration info */
    bundle_inner_end(w, &iw);
}

void svb_bundle_add_accel(svb_bundle_writer *w, uint8_t sensor_id, svb_vec3 accel)
{
    svb_writer iw = bundle_inner_begin(w, SVB_PKT_ACCEL);
    svb_write_f32(&iw, accel.x);
    svb_write_f32(&iw, accel.y);
    svb_write_f32(&iw, accel.z);
    svb_write_u8(&iw, sensor_id);
    bundle_inner_end(w, &iw);
}

void svb_bundle_add_pose_timestamp(svb_bundle_writer *w, const svb_pose_timestamp *ts)
{
    svb_writer iw = bundle_inner_begin(w, SVB_PKT_EXT_POSE_TIMESTAMP);
    svb_write_u8(&iw, ts->sensor_id);
    svb_write_i64(&iw, ts->sensor_time_us);
    svb_write_i64(&iw, ts->send_time_us);
    bundle_inner_end(w, &iw);
}

void svb_bundle_add_pong(svb_bundle_writer *w, int32_t ping_id)
{
    svb_writer iw = bundle_inner_begin(w, SVB_PKT_PING_PONG);
    svb_write_i32(&iw, ping_id);
    bundle_inner_end(w, &iw);
}

void svb_bundle_add_time_sync(svb_bundle_writer *w, const svb_time_sync *ts)
{
    svb_writer iw = bundle_inner_begin(w, SVB_PKT_EXT_TIME_SYNC);
    svb_write_i32(&iw, ts->ping_id);
    svb_write_i64(&iw, ts->client_time_us);
    bundle_inner_end(w, &iw);
}

void svb_bundle_add_display_info(svb_bundle_writer *w, const svb_display_info *di)
{
    svb_writer iw = bundle_inner_begin(w, SVB_PKT_EXT_DISPLAY_INFO);
    svb_write_u16(&iw, di->width);
    svb_write_u16(&iw, di->height);
    svb_write_f32(&iw, di->refresh_hz);
    svb_write_f32(&iw, di->ipd_m);
    svb_write_f32(&iw, di->tan_left);
    svb_write_f32(&iw, di->tan_right);
    svb_write_f32(&iw, di->tan_up);
    svb_write_f32(&iw, di->tan_down);
    bundle_inner_end(w, &iw);
}

void svb_bundle_add_render_info(svb_bundle_writer *w, const svb_render_info_pkt *ri)
{
    svb_writer iw = bundle_inner_begin(w, SVB_PKT_EXT_RENDER_INFO);
    svb_write_u16(&iw, ri->eye_width);
    svb_write_u16(&iw, ri->eye_height);
    svb_write_u16(&iw, ri->image_top);
    svb_write_u16(&iw, ri->mark_cell_px);
    svb_write_u32(&iw, ri->flags);
    svb_write_f32(&iw, ri->tan_outer);
    svb_write_f32(&iw, ri->tan_inner);
    svb_write_f32(&iw, ri->tan_up);
    svb_write_f32(&iw, ri->tan_down);
    bundle_inner_end(w, &iw);
}

void svb_bundle_add_frame_pose(svb_bundle_writer *w, const svb_frame_pose *fp)
{
    svb_writer iw = bundle_inner_begin(w, SVB_PKT_EXT_FRAME_POSE);
    svb_write_u64(&iw, fp->pose_id);
    svb_write_u64(&iw, fp->frame_index);
    svb_write_f32(&iw, fp->delta.x);
    svb_write_f32(&iw, fp->delta.y);
    svb_write_f32(&iw, fp->delta.z);
    svb_write_f32(&iw, fp->delta.w);
    svb_write_f32(&iw, fp->prediction_s);
    bundle_inner_end(w, &iw);
}

svb_status svb_bundle_end(svb_bundle_writer *w, size_t *written)
{
    if (w->status == SVB_OK && written) {
        *written = w->len;
    }
    return w->status;
}

bool svb_handshake_is_extended_client(const svb_handshake *hs)
{
    const size_t n = sizeof SVB_CLIENT_FIRMWARE_PREFIX - 1;
    return hs && strncmp(hs->firmware, SVB_CLIENT_FIRMWARE_PREFIX, n) == 0;
}

static bool in_range(float v, float lo, float hi)
{
    return v >= lo && v <= hi; /* false for NaN */
}

bool svb_display_info_valid(const svb_display_info *di)
{
    return di->width >= 64 && di->width <= 8192 && (di->width % 2) == 0 && di->height >= 64 &&
           di->height <= 8192 && in_range(di->refresh_hz, 20.0f, 500.0f) &&
           in_range(di->ipd_m, 0.04f, 0.09f) && in_range(di->tan_left, 0.1f, 10.0f) &&
           in_range(di->tan_right, 0.1f, 10.0f) && in_range(di->tan_up, 0.1f, 10.0f) &&
           in_range(di->tan_down, 0.1f, 10.0f);
}
