/*
 * svb_simclient - fake moonlightVRmod client for testing the bridge.
 *
 * Performs the handshake, sends sensor info until acknowledged, then streams
 * pose bundles (rotation + POSE_TIMESTAMP) of a head turning left and right,
 * and answers pings with PONG + TIME_SYNC. With --owo it sends plain
 * OwoTrack-style rotation packets (type 1) instead.
 */
#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "net.h"
#include "svb/clock.h"
#include "svb/orientation.h"
#include "svb/pose_protocol.h"

#define SVB_PI 3.14159265358979323846

typedef struct options {
    const char *host;
    uint16_t port;
    int rate_hz;
    double seconds;
    double amplitude_deg;
    bool owo;
} options;

static void usage(void)
{
    fprintf(stderr, "Usage: svb_simclient [--host H] [--port P] [--rate HZ] [--seconds S]\n"
                    "                     [--amplitude DEG] [--owo]\n");
}

static bool parse_num(const char *s, double lo, double hi, double *out)
{
    char *end = NULL;
    const double v = strtod(s, &end);
    if (end == s || *end != '\0' || !(v >= lo && v <= hi)) {
        return false;
    }
    *out = v;
    return true;
}

static bool parse_args(int argc, char **argv, options *o)
{
    *o = (options){"127.0.0.1", SVB_PORT_BRIDGE, 200, 10.0, 45.0, false};
    for (int i = 1; i < argc; i++) {
        const bool has_val = i + 1 < argc;
        if (strcmp(argv[i], "--host") == 0 && has_val) {
            o->host = argv[++i];
        } else if (strcmp(argv[i], "--port") == 0 && has_val) {
            double v = 0;
            if (!parse_num(argv[++i], 1, 65535, &v)) {
                return false;
            }
            o->port = (uint16_t)v;
        } else if (strcmp(argv[i], "--rate") == 0 && has_val) {
            double v = 0;
            if (!parse_num(argv[++i], 1, 2000, &v)) {
                return false;
            }
            o->rate_hz = (int)v;
        } else if (strcmp(argv[i], "--seconds") == 0 && has_val) {
            if (!parse_num(argv[++i], 0.1, 86400, &o->seconds)) {
                return false;
            }
        } else if (strcmp(argv[i], "--amplitude") == 0 && has_val) {
            if (!parse_num(argv[++i], 0, 180, &o->amplitude_deg)) {
                return false;
            }
        } else if (strcmp(argv[i], "--owo") == 0) {
            o->owo = true;
        } else {
            return false;
        }
    }
    return o->rate_hz > 0 && o->rate_hz <= 2000 && o->seconds > 0.0 && o->port != 0;
}

/* Device rotation (ENU world, landscape-left mount) for a head yaw angle. */
static svb_quat device_for_head_yaw(double yaw_deg)
{
    svb_orientation o;
    svb_orientation_init(&o, SVB_WORLD_ENU_Z_UP, SVB_MOUNT_LANDSCAPE_LEFT);
    const svb_quat head =
        svb_quat_from_axis_angle((svb_vec3){0.0f, 1.0f, 0.0f}, (float)(yaw_deg * SVB_PI / 180.0));
    /* q_head = W * q_dev * M  =>  q_dev = W^-1 * q_head * M^-1 */
    return svb_quat_mul(svb_quat_mul(svb_quat_conj(o.world_fix), head), svb_quat_conj(o.mount_fix));
}

int main(int argc, char **argv)
{
    options opt;
    if (!parse_args(argc, argv, &opt)) {
        usage();
        return EXIT_FAILURE;
    }
    if (svb_net_init() != SVB_OK) {
        return EXIT_FAILURE;
    }
    svb_addr bridge;
    svb_udp sock;
    if (svb_addr_resolve(opt.host, opt.port, &bridge) != SVB_OK ||
        svb_udp_open_for(&sock, &bridge) != SVB_OK) {
        fprintf(stderr, "cannot reach %s:%u\n", opt.host, (unsigned)opt.port);
        return EXIT_FAILURE;
    }

    uint64_t number = 1;
    uint8_t buf[SVB_MAX_DATAGRAM];
    size_t n = 0;
    svb_handshake hs;
    memset(&hs, 0, sizeof hs);
    hs.board_type = 4; /* CUSTOM */
    hs.mcu_type = 3;   /* OWOTRACK_ANDROID */
    hs.protocol_version = 22;
    snprintf(hs.firmware, sizeof hs.firmware, "%s",
             opt.owo ? "" : SVB_CLIENT_FIRMWARE_PREFIX "sim");
    const uint8_t mac[6] = {0x02, 0x53, 0x56, 0x42, 0x00, 0x01}; /* locally administered */
    memcpy(hs.mac, mac, sizeof mac);

    bool connected = false;
    bool sensor_acked = opt.owo;
    int64_t last_handshake = 0, last_sensor_info = 0;
    const int64_t start = svb_clock_now_us();
    const int64_t period = 1000000 / opt.rate_hz;
    int64_t next_pose = start;
    uint64_t sent = 0, pongs = 0;
    uint64_t render_infos = 0, frame_poses = 0;
    svb_frame_pose last_frame;
    memset(&last_frame, 0, sizeof last_frame);
    svb_udp *socks[1] = {&sock};

    while (svb_clock_now_us() - start < (int64_t)(opt.seconds * 1e6)) {
        const int64_t now = svb_clock_now_us();
        if (!connected && now - last_handshake > 500000) {
            if (svb_proto_write_handshake(buf, sizeof buf, number++, &hs, &n) == SVB_OK) {
                svb_udp_send(&sock, &bridge, buf, n);
            }
            last_handshake = now;
        }
        if (connected && !sensor_acked && now - last_sensor_info > 1000000) {
            /* sensor info: id 0, status 1 (OK), imu type 0 */
            const uint8_t info[] = {0, 0, 0, 15, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 0};
            memcpy(buf, info, sizeof info);
            for (int b = 0; b < 8; b++) {
                buf[4 + b] = (uint8_t)(number >> (56 - 8 * b));
            }
            number++;
            svb_udp_send(&sock, &bridge, buf, sizeof info);
            last_sensor_info = now;
        }
        if (connected && now >= next_pose) {
            const double t = (double)(now - start) / 1e6;
            const svb_quat q = device_for_head_yaw(opt.amplitude_deg * sin(t * 2.0 * SVB_PI / 4.0));
            if (opt.owo) {
                /* Legacy rotation packet: header + x, y, z, w floats. */
                uint8_t *p = buf;
                const float comps[4] = {q.x, q.y, q.z, q.w};
                p[0] = 0;
                p[1] = 0;
                p[2] = 0;
                p[3] = 1;
                for (int b = 0; b < 8; b++) {
                    p[4 + b] = (uint8_t)(number >> (56 - 8 * b));
                }
                for (int c = 0; c < 4; c++) {
                    uint32_t u;
                    memcpy(&u, &comps[c], sizeof u);
                    p[12 + 4 * c] = (uint8_t)(u >> 24);
                    p[13 + 4 * c] = (uint8_t)(u >> 16);
                    p[14 + 4 * c] = (uint8_t)(u >> 8);
                    p[15 + 4 * c] = (uint8_t)u;
                }
                n = 28;
                number++;
            } else {
                svb_bundle_writer w;
                svb_bundle_begin(&w, buf, sizeof buf, number++);
                svb_bundle_add_rotation_data(&w, 0, q);
                const svb_pose_timestamp ts = {0, now - 2000, svb_clock_now_us()};
                svb_bundle_add_pose_timestamp(&w, &ts);
                if (sent % (uint64_t)opt.rate_hz == 0) {
                    /* Once a second, like the client: a 2400x1080 phone at 60 Hz. */
                    const svb_display_info di = {2400, 1080, 60.0f, 0.063f, 1.0f, 1.0f, 1.0f, 1.0f};
                    svb_bundle_add_display_info(&w, &di);
                }
                if (svb_bundle_end(&w, &n) != SVB_OK) {
                    n = 0;
                }
            }
            if (n > 0 && svb_udp_send(&sock, &bridge, buf, n) == SVB_OK) {
                sent++;
            }
            next_pose += period;
            if (next_pose < now) {
                next_pose = now + period;
            }
        }

        bool ready[1];
        const int64_t wait_us = next_pose - svb_clock_now_us();
        svb_net_wait(socks, ready, 1, wait_us > 1000 ? (int)(wait_us / 1000) : 0);
        if (!ready[0]) {
            continue;
        }
        svb_addr from;
        while (svb_udp_recv(&sock, buf, sizeof buf, &n, &from) == SVB_OK) {
            if (n == SVB_HANDSHAKE_REPLY_SIZE && buf[0] == SVB_PKT_HANDSHAKE &&
                memcmp(buf + 1, SVB_HANDSHAKE_REPLY_TEXT, sizeof SVB_HANDSHAKE_REPLY_TEXT - 1) ==
                    0) {
                if (!connected) {
                    printf("handshake accepted\n");
                }
                connected = true;
                continue;
            }
            if (n == 6 && buf[3] == SVB_PKT_SENSOR_INFO && buf[0] == 0 && buf[1] == 0 &&
                buf[2] == 0) {
                if (!sensor_acked) {
                    printf("sensor info acknowledged\n");
                }
                sensor_acked = true;
                continue;
            }
            svb_datagram d;
            if (svb_proto_decode(buf, n, &d) != SVB_OK || d.count != 1) {
                continue;
            }
            if (d.packets[0].type == SVB_PKT_EXT_RENDER_INFO) {
                const svb_render_info_pkt *ri = &d.packets[0].u.render_info;
                if (render_infos++ == 0) {
                    printf("render info: %ux%u per eye below %u rows, mark cell %u, tan outer %.3f "
                           "inner %.3f up %.3f down %.3f\n",
                           (unsigned)ri->eye_width, (unsigned)ri->eye_height,
                           (unsigned)ri->image_top, (unsigned)ri->mark_cell_px,
                           (double)ri->tan_outer, (double)ri->tan_inner, (double)ri->tan_up,
                           (double)ri->tan_down);
                }
                continue;
            }
            if (d.packets[0].type == SVB_PKT_EXT_FRAME_POSE) {
                frame_poses++;
                last_frame = d.packets[0].u.frame_pose;
                continue;
            }
            if (d.packets[0].type == SVB_PKT_PING_PONG) {
                const int32_t id = d.packets[0].u.ping_id;
                svb_bundle_writer w;
                svb_bundle_begin(&w, buf, sizeof buf, number++);
                svb_bundle_add_pong(&w, id);
                if (!opt.owo) {
                    const svb_time_sync ts = {id, svb_clock_now_us()};
                    svb_bundle_add_time_sync(&w, &ts);
                }
                if (svb_bundle_end(&w, &n) == SVB_OK) {
                    svb_udp_send(&sock, &bridge, buf, n);
                    pongs++;
                }
            }
        }
    }
    printf("sent %" PRIu64 " poses, answered %" PRIu64 " pings\n", sent, pongs);
    if (frame_poses > 0) {
        printf("got %" PRIu64 " render infos and %" PRIu64 " frame poses; last: pose %" PRIu64
               ", frame %" PRIu64 ", predicted %.1f ms\n",
               render_infos, frame_poses, last_frame.pose_id, last_frame.frame_index,
               (double)last_frame.prediction_s * 1000.0);
    }
    svb_udp_close(&sock);
    svb_net_cleanup();
    return connected ? EXIT_SUCCESS : EXIT_FAILURE;
}
