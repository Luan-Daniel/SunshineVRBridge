/*
 * orientation.h - turns a raw device rotation into an OpenVR head rotation.
 *
 *   q_head = recenter * world_fix * q_device * mount_fix
 *
 * world_fix maps the client's world frame to OpenVR's (+Y up, -Z forward),
 * mount_fix maps the head frame to the phone's frame as it sits in the
 * viewer, and recenter removes the yaw captured at the last recenter.
 */
#ifndef SVB_ORIENTATION_H
#define SVB_ORIENTATION_H

#include <stdbool.h>

#include "svb/quat.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum svb_world_frame {
    SVB_WORLD_ENU_Z_UP = 0, /* Android rotation vector: X east, Y north, Z up */
    SVB_WORLD_Y_UP,         /* already OpenVR-like, no change */
} svb_world_frame;

typedef enum svb_mount {
    SVB_MOUNT_LANDSCAPE_LEFT = 0, /* phone top to the user's left (Cardboard) */
    SVB_MOUNT_LANDSCAPE_RIGHT,    /* phone top to the user's right */
    SVB_MOUNT_PORTRAIT,           /* phone upright, screen facing the user */
} svb_mount;

typedef struct svb_orientation {
    svb_quat world_fix;
    svb_quat mount_fix;
    svb_quat recenter;
    bool recenter_pending;
} svb_orientation;

void svb_orientation_init(svb_orientation *o, svb_world_frame world, svb_mount mount);

/* Recenter yaw on the next call to svb_orientation_apply. */
void svb_orientation_request_recenter(svb_orientation *o);

svb_quat svb_orientation_apply(svb_orientation *o, svb_quat q_device);

/* Parse names used in the configuration file. Return false if unknown. */
bool svb_world_frame_from_str(const char *s, svb_world_frame *out);
bool svb_mount_from_str(const char *s, svb_mount *out);

#ifdef __cplusplus
}
#endif

#endif /* SVB_ORIENTATION_H */
