#include "svb/orientation.h"

#include <string.h>

#define SVB_HALF_PI 1.5707963267948966f

static const svb_vec3 k_axis_x = {1.0f, 0.0f, 0.0f};
static const svb_vec3 k_axis_y = {0.0f, 1.0f, 0.0f};
static const svb_vec3 k_axis_z = {0.0f, 0.0f, 1.0f};

void svb_orientation_init(svb_orientation *o, svb_world_frame world, svb_mount mount)
{
    /* ENU (Z up, Y north) -> OpenVR (Y up, -Z north): -90 deg about X,
     * which maps (x, y, z) to (x, z, -y). */
    o->world_fix = world == SVB_WORLD_ENU_Z_UP ? svb_quat_from_axis_angle(k_axis_x, -SVB_HALF_PI)
                                               : SVB_QUAT_IDENTITY;
    /* Head axes in device coordinates, screen facing the eyes (device +Z is
     * head +Z, pointing back). Landscape-left: head right = device -Y,
     * head up = device +X, i.e. -90 deg about Z. */
    switch (mount) {
    case SVB_MOUNT_LANDSCAPE_LEFT:
        o->mount_fix = svb_quat_from_axis_angle(k_axis_z, -SVB_HALF_PI);
        break;
    case SVB_MOUNT_LANDSCAPE_RIGHT:
        o->mount_fix = svb_quat_from_axis_angle(k_axis_z, SVB_HALF_PI);
        break;
    case SVB_MOUNT_PORTRAIT:
    default:
        o->mount_fix = SVB_QUAT_IDENTITY;
        break;
    }
    o->recenter = SVB_QUAT_IDENTITY;
    o->recenter_pending = true; /* first sample defines "forward" */
}

void svb_orientation_request_recenter(svb_orientation *o)
{
    o->recenter_pending = true;
}

svb_quat svb_orientation_apply(svb_orientation *o, svb_quat q_device)
{
    const svb_quat q = svb_quat_mul(svb_quat_mul(o->world_fix, q_device), o->mount_fix);
    if (o->recenter_pending) {
        o->recenter = svb_quat_from_axis_angle(k_axis_y, -svb_quat_yaw(q));
        o->recenter_pending = false;
    }
    return svb_quat_normalize(svb_quat_mul(o->recenter, q));
}

bool svb_world_frame_from_str(const char *s, svb_world_frame *out)
{
    if (strcmp(s, "enu") == 0 || strcmp(s, "android") == 0) {
        *out = SVB_WORLD_ENU_Z_UP;
    } else if (strcmp(s, "y_up") == 0 || strcmp(s, "none") == 0) {
        *out = SVB_WORLD_Y_UP;
    } else {
        return false;
    }
    return true;
}

bool svb_mount_from_str(const char *s, svb_mount *out)
{
    if (strcmp(s, "landscape_left") == 0) {
        *out = SVB_MOUNT_LANDSCAPE_LEFT;
    } else if (strcmp(s, "landscape_right") == 0) {
        *out = SVB_MOUNT_LANDSCAPE_RIGHT;
    } else if (strcmp(s, "portrait") == 0) {
        *out = SVB_MOUNT_PORTRAIT;
    } else {
        return false;
    }
    return true;
}
