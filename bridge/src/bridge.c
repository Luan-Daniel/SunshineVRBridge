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
    const bool recentered = b->orient.recenter_pending;
    const svb_quat head = svb_orientation_apply(&b->orient, sample->q_device);
    if (recentered) {
        /* The frame just jumped: don't read it as head motion. */
        svb_pose_tracker_reset(&b->tracker);
    }
    svb_pose_tracker_update(&b->tracker, head, sample->sample_time_us);
    b->last_head = b->tracker.q;
    b->last_pose_id = sample->pose_id;

    if (b->shm_open) {
        const svb_pose_state st = {
            sample->pose_id, b->tracker.t_us,  sample->synced ? SVB_POSE_SYNCED : 0u,
            b->tracker.q,    b->tracker.omega,
        };
        svb_shared_write_pose(b->shm.block, &st);
    }
    if (b->opentrack_open) {
        const int64_t target = svb_clock_now_us() + (int64_t)b->cfg.prediction_horizon_ms * 1000;
        svb_opentrack_send(&b->opentrack, svb_pose_tracker_predict(&b->tracker, target));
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

static bool same_display(const svb_display_state *a, const svb_display_state *b)
{
    bool same = a->width == b->width && a->height == b->height && a->refresh_hz == b->refresh_hz &&
                a->ipd_m == b->ipd_m;
    for (int i = 0; i < 4; i++) {
        same = same && a->fov_tan[i] == b->fov_tan[i];
    }
    return same;
}

static void cb_display(void *ctx, int client_index, const svb_display_info *di)
{
    svb_bridge *b = ctx;
    if (!b->shm_open) {
        return;
    }
    svb_display_state cur;
    const bool had = svb_shared_read_display(b->shm.block, &cur);
    const svb_display_state d = {di->width,
                                 di->height,
                                 di->refresh_hz,
                                 di->ipd_m,
                                 {di->tan_left, di->tan_right, di->tan_up, di->tan_down}};
    if (had && same_display(&cur, &d)) {
        return; /* clients repeat it; only log changes */
    }
    svb_shared_write_display(b->shm.block, &d);
    SVB_INFO("display from %s: %ux%u @ %.1f Hz, ipd %.1f mm, fov tan l%.2f r%.2f u%.2f d%.2f",
             b->session.clients[client_index].name, (unsigned)d.width, (unsigned)d.height,
             (double)d.refresh_hz, (double)d.ipd_m * 1000.0, (double)d.fov_tan[0],
             (double)d.fov_tan[1], (double)d.fov_tan[2], (double)d.fov_tan[3]);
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

    if (cfg->shm_enabled) {
        st = svb_shm_create(&b->shm, SVB_SHM_NAME);
        if (st != SVB_OK) {
            SVB_ERROR("cannot create shared memory %s for the driver", SVB_SHM_NAME);
            svb_bridge_destroy(b);
            return st;
        }
        b->shm_open = true;
        svb_shared_write_display_options(b->shm.block, cfg->display_target, cfg->display_extend);
        SVB_INFO("shared memory %s ready for the driver (display target %s, extend %s)",
                 SVB_SHM_NAME, cfg->display_target, cfg->display_extend ? "on" : "off");
    }

    svb_orientation_init(&b->orient, cfg->world, cfg->mount);
    svb_pose_tracker_init(&b->tracker, &cfg->tracker);
    const svb_session_callbacks cb = {b,           cb_send,           cb_pose,
                                      cb_recenter, cb_source_changed, cb_display};
    svb_session_init(&b->session, &cb, cfg->source_timeout_ms, cfg->client_forget_ms,
                     (uint8_t)cfg->sensor_id);
    return SVB_OK;
}

void svb_bridge_destroy(svb_bridge *b)
{
    if (b->shm_open) {
        svb_shm_close(&b->shm);
        b->shm_open = false;
    }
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
    const int64_t interval_us = (int64_t)b->cfg.stats_interval_s * 1000000;
    if (b->next_stats_us == 0) {
        b->next_stats_us = now + interval_us;
        return;
    }
    if (now < b->next_stats_us) {
        return;
    }
    b->next_stats_us = now + interval_us;
    const svb_session_stats *st = &b->session.stats;
    const double secs = (double)b->cfg.stats_interval_s;
    bool any = false;
    for (int i = 0; i < SVB_MAX_CLIENTS; i++) {
        svb_client_report r;
        if (!svb_session_take_stats(&b->session, i, secs, now, &r)) {
            continue;
        }
        any = true;
        char latency[64] = "latency n/a";
        if (r.has_latency) {
            snprintf(latency, sizeof latency, "latency %.1f ms, jitter %.1f ms", r.latency_ms,
                     r.jitter_ms);
        }
        SVB_INFO("stats: %s%s %.1f poses/s, loss %.1f%%, %s, rtt %.1f ms%s", r.name,
                 i == b->session.active ? " (active)" : "", r.poses_per_s, r.loss_pct, latency,
                 r.rtt_ms, r.synced ? "" : ", clock not synced");
    }
    if (!any) {
        SVB_INFO("stats: no clients; datagrams=%" PRIu64 " malformed=%" PRIu64
                 " unknown_sender=%" PRIu64,
                 st->datagrams, st->malformed, st->unknown_sender);
    }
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
        if (b->shm_open) {
            svb_shared_set_status(b->shm.block, now, b->session.active >= 0);
        }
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
