/*
 * quat.h - minimal quaternion and vector math.
 *
 * Quaternions are unit rotations in Hamilton convention. svb_quat_rotate(q, v)
 * maps a vector expressed in the rotated (child) frame into the parent frame.
 */
#ifndef SVB_QUAT_H
#define SVB_QUAT_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct svb_vec3 {
    float x, y, z;
} svb_vec3;

typedef struct svb_quat {
    float w, x, y, z;
} svb_quat;

/* Yaw/pitch/roll in degrees, decomposed as R = Ry(yaw) * Rx(pitch) * Rz(roll)
 * in an OpenVR-style frame (+X right, +Y up, -Z forward). Positive yaw turns
 * left, positive pitch looks up, positive roll tilts the head to the left. */
typedef struct svb_euler {
    double yaw, pitch, roll;
} svb_euler;

#define SVB_QUAT_IDENTITY ((svb_quat){1.0f, 0.0f, 0.0f, 0.0f})

svb_quat svb_quat_from_axis_angle(svb_vec3 axis, float radians);
svb_quat svb_quat_mul(svb_quat a, svb_quat b);
svb_quat svb_quat_conj(svb_quat q);
svb_quat svb_quat_normalize(svb_quat q);
bool svb_quat_is_finite(svb_quat q);
svb_vec3 svb_quat_rotate(svb_quat q, svb_vec3 v);
float svb_quat_angle_between(svb_quat a, svb_quat b); /* radians, 0..pi */

/* Spherical interpolation from a (t = 0) to b (t = 1), shortest path. */
svb_quat svb_quat_slerp(svb_quat a, svb_quat b, float t);

/* Rotation vector (axis * angle, radians) <-> unit quaternion. */
svb_vec3 svb_quat_to_rotvec(svb_quat q);
svb_quat svb_quat_from_rotvec(svb_vec3 v);

float svb_vec3_length(svb_vec3 v);
svb_vec3 svb_vec3_scale(svb_vec3 v, float s);

/* Yaw of q around +Y (radians), from where its -Z axis points. */
float svb_quat_yaw(svb_quat q);
svb_euler svb_quat_to_euler_yxz(svb_quat q);

#ifdef __cplusplus
}
#endif

#endif /* SVB_QUAT_H */
