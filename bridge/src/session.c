#include "session.h"

#include <string.h>

#include "log.h"

void svb_session_init(svb_session *s, const svb_session_callbacks *cb, int source_timeout_ms,
                      int client_forget_ms, uint8_t sensor_id)
{
    memset(s, 0, sizeof *s);
    s->cb = *cb;
    s->source_timeout_us = source_timeout_ms * 1000;
    s->client_forget_us = client_forget_ms * 1000;
    s->sensor_id = sensor_id;
    s->ping_seed = 0x9E3779B9u;
    s->active = -1;
}

static int32_t next_ping_id(svb_session *s)
{
    uint32_t x = s->ping_seed; /* xorshift32 */
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s->ping_seed = x;
    int32_t id;
    memcpy(&id, &x, sizeof id);
    return id;
}

static void send_buf(svb_session *s, const svb_client *c, const uint8_t *buf, size_t len)
{
    if (s->cb.send) {
        s->cb.send(s->cb.ctx, &c->addr, buf, len);
    }
}

static void set_active(svb_session *s, int index)
{
    if (s->active == index) {
        return;
    }
    s->active = index;
    if (index >= 0) {
        SVB_INFO("pose source is now %s (%s)", s->clients[index].name,
                 s->clients[index].hs.firmware[0] ? s->clients[index].hs.firmware
                                                  : "no firmware name");
    } else {
        SVB_INFO("no active pose source");
    }
    if (s->cb.source_changed) {
        s->cb.source_changed(s->cb.ctx, index);
    }
}

static int find_client(const svb_session *s, const svb_addr *addr)
{
    for (int i = 0; i < SVB_MAX_CLIENTS; i++) {
        if (s->clients[i].used && svb_addr_equal(&s->clients[i].addr, addr)) {
            return i;
        }
    }
    return -1;
}

static int alloc_client(svb_session *s)
{
    int oldest = -1;
    for (int i = 0; i < SVB_MAX_CLIENTS; i++) {
        if (!s->clients[i].used) {
            return i;
        }
        if (i != s->active &&
            (oldest < 0 || s->clients[i].last_rx_us < s->clients[oldest].last_rx_us)) {
            oldest = i;
        }
    }
    if (oldest >= 0) {
        SVB_WARN("client table full, dropping %s", s->clients[oldest].name);
    }
    return oldest;
}

static void on_handshake(svb_session *s, const svb_addr *from, const svb_handshake *hs, int64_t now)
{
    int idx = find_client(s, from);
    const bool known = idx >= 0;
    if (!known) {
        idx = alloc_client(s);
        if (idx < 0) {
            return;
        }
    }
    svb_client *c = &s->clients[idx];
    memset(c, 0, sizeof *c);
    c->used = true;
    c->addr = *from;
    svb_addr_to_string(from, c->name, sizeof c->name);
    c->hs = *hs;
    c->extended = svb_handshake_is_extended_client(hs);
    c->handshake_seq = ++s->handshakes;
    c->last_rx_us = now;
    c->last_pose_us = 0;
    c->next_keepalive_us = now; /* ping right away */
    c->rtt_us = -1;
    svb_clock_sync_init(&c->clock, 10000000, 200000); /* 10 s window, 200 ms max RTT */
    svb_stats_reset(&c->iv_latency_us);
    svb_stats_reset(&c->iv_rtt_us);

    if (!known) {
        SVB_INFO("client %s connected: firmware \"%s\", protocol %d, board %d, mcu %d%s", c->name,
                 hs->firmware, (int)hs->protocol_version, (int)hs->board_type, (int)hs->mcu_type,
                 c->extended ? ", extensions on" : "");
    } else {
        SVB_DEBUG("client %s handshake again", c->name);
    }

    uint8_t reply[SVB_HANDSHAKE_REPLY_SIZE];
    size_t n = 0;
    if (svb_proto_write_handshake_reply(reply, sizeof reply, &n) == SVB_OK) {
        send_buf(s, c, reply, n);
    }
}

static const svb_packet *find_pose_timestamp(const svb_datagram *d, uint8_t sensor)
{
    for (size_t i = 0; i < d->count; i++) {
        const svb_packet *p = &d->packets[i];
        if (p->type == SVB_PKT_EXT_POSE_TIMESTAMP && p->u.pose_timestamp.sensor_id == sensor) {
            return p;
        }
    }
    return NULL;
}

static const svb_packet *find_time_sync(const svb_datagram *d, int32_t ping_id)
{
    for (size_t i = 0; i < d->count; i++) {
        const svb_packet *p = &d->packets[i];
        if (p->type == SVB_PKT_EXT_TIME_SYNC && p->u.time_sync.ping_id == ping_id) {
            return p;
        }
    }
    return NULL;
}

static bool source_alive(const svb_session *s, int idx, int64_t now)
{
    return idx >= 0 && s->clients[idx].used && s->clients[idx].last_pose_us != 0 &&
           now - s->clients[idx].last_pose_us <= s->source_timeout_us;
}

static void on_rotation(svb_session *s, int idx, const svb_datagram *d, const svb_rotation *rot,
                        int64_t now)
{
    if (rot->sensor_id != s->sensor_id) {
        return;
    }
    svb_client *c = &s->clients[idx];
    if (s->active != idx && !source_alive(s, s->active, now)) {
        set_active(s, idx);
    }
    c->last_pose_us = now;
    c->poses++;
    c->iv_poses++;
    if (s->active != idx) {
        s->stats.poses_ignored++;
        return;
    }
    s->stats.poses++;

    svb_pose_sample sample;
    memset(&sample, 0, sizeof sample);
    sample.pose_id = d->packet_number;
    sample.q_device = rot->q;
    sample.recv_time_us = now;
    sample.client_index = idx;
    sample.sample_time_us = now;
    const svb_packet *ts = find_pose_timestamp(d, rot->sensor_id);
    if (ts) {
        sample.has_timestamp = true;
        sample.sensor_time_us = ts->u.pose_timestamp.sensor_time_us;
        sample.send_time_us = ts->u.pose_timestamp.send_time_us;
        int64_t t = 0;
        if (svb_clock_sync_to_bridge(&c->clock, now, sample.sensor_time_us, &t) && t <= now &&
            now - t < 1000000) {
            /* Plausible (in the past, under 1 s old): use it. */
            sample.sample_time_us = t;
            sample.synced = true;
            svb_stats_add(&c->iv_latency_us, (double)(now - t));
        }
    }
    if (s->cb.pose) {
        s->cb.pose(s->cb.ctx, &sample);
    }
}

static void on_pong(svb_client *c, const svb_datagram *d, int32_t id, int64_t now)
{
    if (c->ping_sent_us == 0 || id != c->ping_id) {
        return;
    }
    c->rtt_us = now - c->ping_sent_us;
    svb_stats_add(&c->iv_rtt_us, (double)c->rtt_us);
    const svb_packet *sync = find_time_sync(d, id);
    if (sync) {
        (void)svb_clock_sync_add(&c->clock, c->ping_sent_us, now, sync->u.time_sync.client_time_us);
    }
    c->ping_sent_us = 0;
}

void svb_session_on_datagram(svb_session *s, const svb_addr *from, const uint8_t *buf, size_t len,
                             int64_t now_us)
{
    s->stats.datagrams++;
    svb_datagram d;
    if (svb_proto_decode(buf, len, &d) != SVB_OK) {
        s->stats.malformed++;
        return;
    }
    if (d.outer_type == SVB_PKT_HANDSHAKE && d.count == 1) {
        on_handshake(s, from, &d.packets[0].u.handshake, now_us);
        return;
    }
    const int idx = find_client(s, from);
    if (idx < 0) {
        s->stats.unknown_sender++;
        return;
    }
    svb_client *c = &s->clients[idx];
    if (d.packet_number != 0) {
        if (d.packet_number <= c->last_packet_number) {
            c->out_of_order++;
            s->stats.out_of_order++;
            return;
        }
        c->last_packet_number = d.packet_number;
        if (c->iv_datagrams == 0) {
            c->iv_first_number = d.packet_number;
        }
        c->iv_datagrams++;
    }
    c->last_rx_us = now_us;

    for (size_t i = 0; i < d.count; i++) {
        const svb_packet *p = &d.packets[i];
        switch (p->type) {
        case SVB_PKT_ROTATION:
        case SVB_PKT_ROTATION_DATA:
        case SVB_PKT_ROTATION_AND_ACCEL:
            on_rotation(s, idx, &d, &p->u.rotation, now_us);
            break;
        case SVB_PKT_PING_PONG:
            on_pong(c, &d, p->u.ping_id, now_us);
            break;
        case SVB_PKT_SENSOR_INFO: {
            uint8_t ack[16];
            size_t n = 0;
            if (svb_proto_write_sensor_info_ack(ack, sizeof ack, p->u.sensor_info.sensor_id,
                                                p->u.sensor_info.status, &n) == SVB_OK) {
                send_buf(s, c, ack, n);
            }
            break;
        }
        case SVB_PKT_EXT_DISPLAY_INFO:
            if ((s->active == idx || s->active < 0) && s->cb.display) {
                s->cb.display(s->cb.ctx, idx, &p->u.display_info);
            }
            break;
        case SVB_PKT_USER_ACTION:
            if ((p->u.user_action == SVB_ACTION_RESET_YAW ||
                 p->u.user_action == SVB_ACTION_RESET_FULL) &&
                (s->active == idx || s->active < 0) && s->cb.recenter) {
                s->cb.recenter(s->cb.ctx, idx);
            }
            break;
        default:
            break;
        }
    }
}

void svb_session_tick(svb_session *s, int64_t now_us)
{
    for (int i = 0; i < SVB_MAX_CLIENTS; i++) {
        svb_client *c = &s->clients[i];
        if (!c->used) {
            continue;
        }
        if (now_us - c->last_rx_us > s->client_forget_us) {
            SVB_INFO("client %s timed out", c->name);
            c->used = false;
            if (s->active == i) {
                set_active(s, -1);
            }
            continue;
        }
        if (now_us >= c->next_keepalive_us) {
            uint8_t buf[32];
            size_t n = 0;
            if (svb_proto_write_heartbeat(buf, sizeof buf, &n) == SVB_OK) {
                send_buf(s, c, buf, n);
            }
            c->ping_id = next_ping_id(s);
            c->ping_sent_us = now_us;
            if (svb_proto_write_ping(buf, sizeof buf, c->ping_id, &n) == SVB_OK) {
                send_buf(s, c, buf, n);
            }
            c->next_keepalive_us = now_us + SVB_KEEPALIVE_INTERVAL_US;
        }
    }
    if (s->active >= 0 && !source_alive(s, s->active, now_us)) {
        SVB_WARN("pose source %s went silent", s->clients[s->active].name);
        set_active(s, -1);
    }
}

bool svb_session_take_stats(svb_session *s, int index, double interval_s, int64_t now_us,
                            svb_client_report *out)
{
    if (index < 0 || index >= SVB_MAX_CLIENTS || !s->clients[index].used) {
        return false;
    }
    svb_client *c = &s->clients[index];
    memset(out, 0, sizeof *out);
    memcpy(out->name, c->name, sizeof out->name);
    out->poses_per_s = interval_s > 0.0 ? (double)c->iv_poses / interval_s : 0.0;
    if (c->iv_datagrams > 0) {
        const uint64_t expected = c->last_packet_number - c->iv_first_number + 1;
        const uint64_t got = c->iv_datagrams < expected ? c->iv_datagrams : expected;
        out->loss_pct = 100.0 * (double)(expected - got) / (double)expected;
    }
    out->has_latency = c->iv_latency_us.n > 0;
    out->latency_ms = c->iv_latency_us.mean / 1000.0;
    out->jitter_ms = svb_stats_stddev(&c->iv_latency_us) / 1000.0;
    out->rtt_ms = c->iv_rtt_us.n > 0 ? c->iv_rtt_us.mean / 1000.0 : -1.0;
    svb_clock_sample cs;
    out->synced = svb_clock_sync_estimate(&c->clock, now_us, &cs);
    out->clock_offset_ms = out->synced ? (double)cs.offset_us / 1000.0 : 0.0;

    c->iv_datagrams = 0;
    c->iv_poses = 0;
    svb_stats_reset(&c->iv_latency_us);
    svb_stats_reset(&c->iv_rtt_us);
    return true;
}
