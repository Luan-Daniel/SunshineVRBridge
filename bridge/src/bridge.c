#include "bridge.h"

#include <inttypes.h>
#include <stdio.h>
#include <string.h>

#include "log.h"
#include "svb/clock.h"

/* ---- Session callbacks -------------------------------------------------- */

static void cb_send(void *ctx, const svb_addr *to, const uint8_t *buf, size_t len)
{
    svb_bridge *b = ctx;
    if (svb_udp_send(&b->pose_sock, to, buf, len) != SVB_OK) {
        SVB_DEBUG("send to client failed");
    }
}

static void cb_pose(void *ctx, const svb_pose_sample *sample)
{
    svb_bridge *b = ctx;
    const svb_quat head = svb_orientation_apply(&b->orient, sample->q_device);
    b->last_head = head;
    b->last_pose_id = sample->pose_id;
    if (b->opentrack_open) {
        svb_opentrack_send(&b->opentrack, head);
    }
}

static void cb_recenter(void *ctx, int client_index)
{
    svb_bridge *b = ctx;
    SVB_INFO("recenter requested by %s", b->session.clients[client_index].name);
    svb_orientation_request_recenter(&b->orient);
}

static void cb_source_changed(void *ctx, int client_index)
{
    svb_bridge *b = ctx;
    if (client_index >= 0) {
        /* A new source has its own idea of north: recenter on its first pose. */
        svb_orientation_request_recenter(&b->orient);
    }
}

/* ---- Lifecycle ---------------------------------------------------------- */

svb_status svb_bridge_init(svb_bridge *b, const svb_config *cfg, volatile sig_atomic_t *stop_flag)
{
    memset(b, 0, sizeof *b);
    b->cfg = *cfg;
    b->pose_sock.fd = -1;
    b->control_sock.fd = -1;
    b->opentrack.sock.fd = -1;
    b->stop_flag = stop_flag;
    b->last_head = SVB_QUAT_IDENTITY;

    svb_status st = svb_udp_open_bound(&b->pose_sock, cfg->bind_address, cfg->listen_port);
    if (st != SVB_OK) {
        SVB_ERROR("cannot listen on %s:%u: %s", cfg->bind_address, (unsigned)cfg->listen_port,
                  svb_status_str(st));
        return st;
    }
    SVB_INFO("listening for pose clients on %s:%u", cfg->bind_address, (unsigned)cfg->listen_port);

    if (cfg->control_port != 0) {
        st = svb_udp_open_bound(&b->control_sock, "127.0.0.1", cfg->control_port);
        if (st != SVB_OK) {
            SVB_ERROR("cannot open control port 127.0.0.1:%u (another bridge running?)",
                      (unsigned)cfg->control_port);
            svb_bridge_destroy(b);
            return st;
        }
    }

    if (cfg->opentrack_enabled) {
        const svb_opentrack_axes axes = {cfg->invert_yaw, cfg->invert_pitch, cfg->invert_roll};
        st = svb_opentrack_open(&b->opentrack, cfg->opentrack_host, cfg->opentrack_port, &axes);
        if (st != SVB_OK) {
            SVB_ERROR("cannot set up OpenTrack output to %s:%u", cfg->opentrack_host,
                      (unsigned)cfg->opentrack_port);
            svb_bridge_destroy(b);
            return st;
        }
        b->opentrack_open = true;
        SVB_INFO("OpenTrack output to %s:%u", cfg->opentrack_host, (unsigned)cfg->opentrack_port);
    }

    svb_orientation_init(&b->orient, cfg->world, cfg->mount);
    const svb_session_callbacks cb = {b, cb_send, cb_pose, cb_recenter, cb_source_changed};
    svb_session_init(&b->session, &cb, cfg->source_timeout_ms, cfg->client_forget_ms,
                     (uint8_t)cfg->sensor_id);
    return SVB_OK;
}

void svb_bridge_destroy(svb_bridge *b)
{
    if (b->opentrack_open) {
        svb_opentrack_close(&b->opentrack);
        b->opentrack_open = false;
    }
    svb_udp_close(&b->control_sock);
    svb_udp_close(&b->pose_sock);
}

/* ---- Control port ------------------------------------------------------- */

static void handle_control(svb_bridge *b, const char *cmd, const svb_addr *from)
{
    char reply[256];
    if (strcmp(cmd, SVB_CMD_RECENTER) == 0) {
        svb_orientation_request_recenter(&b->orient);
        SVB_INFO("recenter requested on the control port");
        snprintf(reply, sizeof reply, "ok");
    } else if (strcmp(cmd, SVB_CMD_QUIT) == 0) {
        SVB_INFO("quit requested on the control port");
        *b->stop_flag = 1;
        snprintf(reply, sizeof reply, "ok");
    } else if (strcmp(cmd, SVB_CMD_STATUS) == 0) {
        const svb_euler e = svb_quat_to_euler_yxz(b->last_head);
        const int a = b->session.active;
        snprintf(reply, sizeof reply,
                 "source=%s poses=%" PRIu64 " last_pose_id=%" PRIu64
                 " yaw=%.1f pitch=%.1f roll=%.1f",
                 a >= 0 ? b->session.clients[a].name : "none", b->session.stats.poses,
                 b->last_pose_id, e.yaw, e.pitch, e.roll);
    } else {
        snprintf(reply, sizeof reply, "error: unknown command");
    }
    (void)svb_udp_send(&b->control_sock, from, (const uint8_t *)reply, strlen(reply));
}

static void drain_control(svb_bridge *b)
{
    uint8_t buf[256];
    size_t n = 0;
    svb_addr from;
    while (svb_udp_recv(&b->control_sock, buf, sizeof buf - 1, &n, &from) == SVB_OK) {
        while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r' || buf[n - 1] == ' ')) {
            n--;
        }
        buf[n] = '\0';
        handle_control(b, (const char *)buf, &from);
    }
}

/* ---- Main loop ---------------------------------------------------------- */

static void drain_poses(svb_bridge *b)
{
    uint8_t buf[SVB_MAX_DATAGRAM];
    size_t n = 0;
    svb_addr from;
    /* Bounded so a flood cannot starve the keepalive timers. */
    for (int i = 0; i < 256; i++) {
        const svb_status st = svb_udp_recv(&b->pose_sock, buf, sizeof buf, &n, &from);
        if (st != SVB_OK) {
            break;
        }
        svb_session_on_datagram(&b->session, &from, buf, n, svb_clock_now_us());
    }
}

static void log_stats(svb_bridge *b, int64_t now)
{
    if (b->cfg.stats_interval_s <= 0) {
        return;
    }
    if (b->next_stats_us == 0) {
        b->next_stats_us = now + (int64_t)b->cfg.stats_interval_s * 1000000;
        return;
    }
    if (now < b->next_stats_us) {
        return;
    }
    const svb_session_stats *st = &b->session.stats;
    const double rate = (double)(st->poses - b->poses_at_last_stats) / b->cfg.stats_interval_s;
    b->poses_at_last_stats = st->poses;
    b->next_stats_us = now + (int64_t)b->cfg.stats_interval_s * 1000000;
    const int a = b->session.active;
    if (a < 0) {
        SVB_INFO("stats: no source; datagrams=%" PRIu64 " malformed=%" PRIu64
                 " unknown_sender=%" PRIu64,
                 st->datagrams, st->malformed, st->unknown_sender);
        return;
    }
    const svb_client *c = &b->session.clients[a];
    SVB_INFO("stats: %s %.1f poses/s, rtt=%.1f ms, out_of_order=%" PRIu64 ", malformed=%" PRIu64
             ", ignored=%" PRIu64 ", opentrack_sent=%" PRIu64,
             c->name, rate, c->rtt_us >= 0 ? (double)c->rtt_us / 1000.0 : -1.0, st->out_of_order,
             st->malformed, st->poses_ignored, b->opentrack.sent);
}

svb_status svb_bridge_run(svb_bridge *b)
{
    svb_udp *socks[2] = {&b->pose_sock, &b->control_sock};
    bool ready[2];
    while (!*b->stop_flag) {
        if (svb_net_wait(socks, ready, 2, 20) != SVB_OK) {
            SVB_ERROR("socket wait failed");
            return SVB_ERR_IO;
        }
        if (ready[0]) {
            drain_poses(b);
        }
        if (ready[1]) {
            drain_control(b);
        }
        const int64_t now = svb_clock_now_us();
        svb_session_tick(&b->session, now);
        log_stats(b, now);
    }
    SVB_INFO("stopping");
    return SVB_OK;
}

svb_status svb_bridge_send_command(uint16_t control_port, const char *cmd)
{
    svb_addr dest;
    svb_status st = svb_addr_resolve("127.0.0.1", control_port, &dest);
    if (st != SVB_OK) {
        return st;
    }
    svb_udp s;
    st = svb_udp_open_for(&s, &dest);
    if (st != SVB_OK) {
        return st;
    }
    st = svb_udp_send(&s, &dest, (const uint8_t *)cmd, strlen(cmd));
    if (st == SVB_OK) {
        svb_udp *socks[1] = {&s};
        bool ready[1];
        st = svb_net_wait(socks, ready, 1, 1000);
        if (st == SVB_OK && !ready[0]) {
            fprintf(stderr, "no answer from the bridge on port %u\n", (unsigned)control_port);
            st = SVB_ERR_IO;
        } else if (st == SVB_OK) {
            uint8_t buf[512];
            size_t n = 0;
            svb_addr from;
            st = svb_udp_recv(&s, buf, sizeof buf - 1, &n, &from);
            if (st == SVB_OK) {
                buf[n] = '\0';
                printf("%s\n", (const char *)buf);
                if (strncmp((const char *)buf, "error", 5) == 0) {
                    st = SVB_ERR_INVALID_ARG;
                }
            }
        }
    }
    svb_udp_close(&s);
    return st;
}
