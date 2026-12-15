#include "opentrack.h"

#include <string.h>

static void put_f64_le(uint8_t *dst, double v)
{
    uint64_t u;
    memcpy(&u, &v, sizeof u);
    for (int i = 0; i < 8; i++) {
        dst[i] = (uint8_t)(u >> (8 * i));
    }
}

void svb_opentrack_encode(svb_vec3 position_cm, svb_quat head, const svb_opentrack_axes *axes,
                          uint8_t out[SVB_OPENTRACK_PACKET_SIZE])
{
    const svb_euler e = svb_quat_to_euler_yxz(head);
    const double v[6] = {
        (double)position_cm.x,
        (double)position_cm.y,
        (double)position_cm.z,
        axes && axes->invert_yaw ? -e.yaw : e.yaw,
        axes && axes->invert_pitch ? -e.pitch : e.pitch,
        axes && axes->invert_roll ? -e.roll : e.roll,
    };
    for (size_t i = 0; i < 6; i++) {
        put_f64_le(out + 8 * i, v[i]);
    }
}

svb_status svb_opentrack_open(svb_opentrack_out *o, const char *host, uint16_t port,
                              const svb_opentrack_axes *axes)
{
    memset(o, 0, sizeof *o);
    o->sock.fd = -1;
    o->axes = *axes;
    svb_status st = svb_addr_resolve(host, port, &o->dest);
    if (st != SVB_OK) {
        return st;
    }
    return svb_udp_open_for(&o->sock, &o->dest);
}

void svb_opentrack_close(svb_opentrack_out *o)
{
    svb_udp_close(&o->sock);
}

void svb_opentrack_send(svb_opentrack_out *o, svb_quat head)
{
    uint8_t pkt[SVB_OPENTRACK_PACKET_SIZE];
    svb_opentrack_encode((svb_vec3){0.0f, 0.0f, 0.0f}, head, &o->axes, pkt);
    if (svb_udp_send(&o->sock, &o->dest, pkt, sizeof pkt) == SVB_OK) {
        o->sent++;
    } else {
        o->errors++;
    }
}
