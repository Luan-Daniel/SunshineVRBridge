#include "svb/quat.h"

#include <math.h>

svb_quat svb_quat_from_axis_angle(svb_vec3 axis, float radians)
{
    const float n = sqrtf(axis.x * axis.x + axis.y * axis.y + axis.z * axis.z);
    if (n <= 0.0f) {
        return SVB_QUAT_IDENTITY;
    }
    const float s = sinf(radians * 0.5f) / n;
    return (svb_quat){cosf(radians * 0.5f), axis.x * s, axis.y * s, axis.z * s};
}

svb_quat svb_quat_mul(svb_quat a, svb_quat b)
{
    return (svb_quat){
        a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
        a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
        a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
        a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w,
    };
}

svb_quat svb_quat_conj(svb_quat q)
{
    return (svb_quat){q.w, -q.x, -q.y, -q.z};
}

svb_quat svb_quat_normalize(svb_quat q)
{
    const float n = sqrtf(q.w * q.w + q.x * q.x + q.y * q.y + q.z * q.z);
    if (!(n > 1e-6f) || !isfinite(n)) {
        return SVB_QUAT_IDENTITY;
    }
    return (svb_quat){q.w / n, q.x / n, q.y / n, q.z / n};
}

bool svb_quat_is_finite(svb_quat q)
{
    return isfinite(q.w) && isfinite(q.x) && isfinite(q.y) && isfinite(q.z);
}

svb_vec3 svb_quat_rotate(svb_quat q, svb_vec3 v)
{
    /* v' = v + 2w(u x v) + 2 u x (u x v), u = (x, y, z) */
    const svb_vec3 u = {q.x, q.y, q.z};
    const svb_vec3 t = {
        2.0f * (u.y * v.z - u.z * v.y),
        2.0f * (u.z * v.x - u.x * v.z),
        2.0f * (u.x * v.y - u.y * v.x),
    };
    return (svb_vec3){
        v.x + q.w * t.x + (u.y * t.z - u.z * t.y),
        v.y + q.w * t.y + (u.z * t.x - u.x * t.z),
        v.z + q.w * t.z + (u.x * t.y - u.y * t.x),
    };
}

float svb_quat_angle_between(svb_quat a, svb_quat b)
{
    /* atan2 form: accurate for small angles, unlike acos of the dot product. */
    const svb_quat d = svb_quat_mul(svb_quat_conj(a), b);
    const float v = sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
    return 2.0f * atan2f(v, fabsf(d.w));
}

float svb_quat_yaw(svb_quat q)
{
    const svb_vec3 f = svb_quat_rotate(q, (svb_vec3){0.0f, 0.0f, -1.0f});
    if (fabsf(f.x) < 1e-6f && fabsf(f.z) < 1e-6f) {
        /* Looking straight up or down: use the up vector instead. */
        const svb_vec3 up = svb_quat_rotate(q, (svb_vec3){0.0f, 1.0f, 0.0f});
        return f.y > 0.0f ? atan2f(up.x, up.z) : atan2f(-up.x, -up.z);
    }
    return atan2f(-f.x, -f.z);
}

svb_euler svb_quat_to_euler_yxz(svb_quat q)
{
    /* Rotation matrix entries needed for R = Ry * Rx * Rz. */
    const double w = (double)q.w, x = (double)q.x, y = (double)q.y, z = (double)q.z;
    const double r02 = 2.0 * (x * z + w * y);
    const double r12 = 2.0 * (y * z - w * x);
    const double r22 = 1.0 - 2.0 * (x * x + y * y);
    const double r10 = 2.0 * (x * y + w * z);
    const double r11 = 1.0 - 2.0 * (x * x + z * z);
    const double r00 = 1.0 - 2.0 * (y * y + z * z);
    const double r01 = 2.0 * (x * y - w * z);

    const double rad2deg = 57.29577951308232;
    /* atan2 keeps pitch accurate near +-90 deg, where asin is ill-conditioned. */
    const double cos_pitch = sqrt(r02 * r02 + r22 * r22);
    svb_euler e;
    e.pitch = atan2(-r12, cos_pitch) * rad2deg;
    if (cos_pitch > 1e-4) {
        e.yaw = atan2(r02, r22) * rad2deg;
        e.roll = atan2(r10, r11) * rad2deg;
    } else {
        /* Gimbal lock: fold roll into yaw. */
        e.yaw = atan2(-r12 > 0.0 ? r01 : -r01, r00) * rad2deg;
        e.roll = 0.0;
    }
    return e;
}

float svb_vec3_length(svb_vec3 v)
{
    return sqrtf(v.x * v.x + v.y * v.y + v.z * v.z);
}

svb_vec3 svb_vec3_scale(svb_vec3 v, float s)
{
    return (svb_vec3){v.x * s, v.y * s, v.z * s};
}

svb_vec3 svb_quat_to_rotvec(svb_quat q)
{
    if (q.w < 0.0f) { /* shortest rotation */
        q = (svb_quat){-q.w, -q.x, -q.y, -q.z};
    }
    const float s = sqrtf(q.x * q.x + q.y * q.y + q.z * q.z);
    if (s < 1e-7f) {
        return (svb_vec3){2.0f * q.x, 2.0f * q.y, 2.0f * q.z};
    }
    const float angle = 2.0f * atan2f(s, q.w);
    return (svb_vec3){q.x / s * angle, q.y / s * angle, q.z / s * angle};
}

svb_quat svb_quat_from_rotvec(svb_vec3 v)
{
    const float angle = svb_vec3_length(v);
    if (angle < 1e-7f) {
        return svb_quat_normalize((svb_quat){1.0f, 0.5f * v.x, 0.5f * v.y, 0.5f * v.z});
    }
    return svb_quat_from_axis_angle(v, angle);
}

svb_quat svb_quat_slerp(svb_quat a, svb_quat b, float t)
{
    /* a * exp(t * log(a^-1 * b)) */
    const svb_vec3 d = svb_quat_to_rotvec(svb_quat_mul(svb_quat_conj(a), b));
    return svb_quat_normalize(svb_quat_mul(a, svb_quat_from_rotvec(svb_vec3_scale(d, t))));
}
