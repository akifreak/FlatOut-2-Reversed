#include "physics/body.h"

#include <math.h>
#include <string.h>

/* Project a world vector onto each basis row. This is the inverse
 * rotation for an orthonormal body transform. */
void fo2_body_local_vector(float out[3], const float body[16], const float vector[3])
{
    const double x = vector[0], y = vector[1], z = vector[2];
    for (int i = 0; i < 3; ++i) {
        const float *row = body + 4*i;
        out[i] = (float)(x * row[0] + y * row[1] + z * row[2]);
    }
}

static void local_point(float out[3], const float body[16], const float point[3])
{
    const float offset[3] = {
        point[0] - body[12],
        point[1] - body[13],
        point[2] - body[14]
    };
    fo2_body_local_vector(out, body, offset);
}

/* 0x00564F40. The joint holds body pointers at +0x18 and +0x28. */
void fo2_joint_local_anchors(float out[8], const float *body_a, const float *body_b,
                             const float point[3])
{
    if (!body_a)
        return;

    /* Capture the world point before writing a potentially overlapping anchor. */
    const float world[3] = {point[0], point[1], point[2]};
    local_point(out, body_a, world);
    if (body_b) {
        local_point(out + 4, body_b, world);
    } else {
        memcpy(out + 4, world, sizeof world);
        out[7] = 0.0f;
    }
}

/* 0x005650C0 and 0x00565280 both keep the reciprocal length in an
 * x87 register for X, then reload its rounded float copy for Y and Z. */
Fo2JointAxis fo2_normalize_joint_axis(const float axis[3])
{
    const double x = axis[0], y = axis[1], z = axis[2];
    const double scale = 1.0 / sqrt(z*z + y*y + x*x);
    return (Fo2JointAxis){
        .unit = {(float)(scale * x), (float)((float)scale * y), (float)((float)scale * z)},
        .inverse_length = (float)scale
    };
}

/* 0x005650C0. A missing second body denotes a joint to the world. */
Fo2JointAxis fo2_joint_local_axes(float *axis_a, float *axis_b, const float *body_a,
                          const float *body_b, const float axis[3])
{
    if (!body_a)
        return (Fo2JointAxis){0};

    const Fo2JointAxis normalized = fo2_normalize_joint_axis(axis);
    if (axis_a)
        fo2_body_local_vector(axis_a, body_a, normalized.unit);
    if (axis_b) {
        if (body_b)
            fo2_body_local_vector(axis_b, body_b, normalized.unit);
        else
            memmove(axis_b, axis, sizeof normalized.unit);
    }
    return normalized;
}

/* 0x00564ED0. Keep the game's binary32 constants when wrapping at pi.
 * The result remains in x87 ST(0) at the lift's double precision. */
double fo2_joint_axis_angle(const float quat[4], const float axis[3])
{
    const double x = quat[0], y = quat[1], z = quat[2], w = quat[3];
    const double magnitude = sqrt(x*x + y*y + z*z);
    const double alignment = axis[2] * z + axis[1] * y + x * axis[0];
    double angle = 2.0 * atan2(magnitude, alignment < 0.0 ? -w : w);
    if (angle > 0x1.921fb6p+1f)
        angle -= 0x1.921fb6p+2f;
    return -angle;
}
