/*
 * opentrack.h - OpenTrack "UDP over network" output, read by VRto3D.
 *
 * One datagram is 6 little-endian IEEE-754 doubles: x, y, z in centimetres,
 * then yaw, pitch, roll in degrees.
 */
#ifndef SVB_OPENTRACK_H
#define SVB_OPENTRACK_H

#include <stdbool.h>
#include <stdint.h>

#include "net.h"
#include "svb/quat.h"

enum { SVB_OPENTRACK_PACKET_SIZE = 48 };

typedef struct svb_opentrack_axes {
    bool invert_yaw, invert_pitch, invert_roll;
} svb_opentrack_axes;

/* Pure encoder: position (cm) and rotation into the 48-byte packet. */
void svb_opentrack_encode(svb_vec3 position_cm, svb_quat head, const svb_opentrack_axes *axes,
                          uint8_t out[SVB_OPENTRACK_PACKET_SIZE]);

typedef struct svb_opentrack_out {
    svb_udp sock;
    svb_addr dest;
    svb_opentrack_axes axes;
    uint64_t sent;
    uint64_t errors;
} svb_opentrack_out;

svb_status svb_opentrack_open(svb_opentrack_out *o, const char *host, uint16_t port,
                              const svb_opentrack_axes *axes);
void svb_opentrack_close(svb_opentrack_out *o);
void svb_opentrack_send(svb_opentrack_out *o, svb_quat head);

#endif /* SVB_OPENTRACK_H */
