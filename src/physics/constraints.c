#include "physics/constraints.h"
#include "physics/body.h"

#include <math.h>
#include <string.h>

/* The initial estimate uses IEEE binary32 bits. Both Newton iterations
 * run in double, with only the final result rounded back to float. */
static float inverse_sqrt(float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof bits);
    bits = 0x5f3759dfu - (bits >> 1);
    float estimate;
    memcpy(&estimate, &bits, sizeof estimate);
    const double half = 0.5 * value;
    double r = estimate;
    for (int i = 0; i < 2; ++i)
        r *= 1.5 - half * r * r;
    return (float)r;
}

/* 0x00564B40. Choose the plane containing the larger projection to avoid
 * a nearly zero denominator. The guest also copies two unused stack words
 * into padding slots. Only XYZ components feed the constraint rows. */
Fo2PlaneProjection fo2_plane_space(float first[3], float second[3], const float normal[3])
{
    const double x = normal[0], y = normal[1], z = normal[2];
    if (fabs(z) > 0x1.6a09e6p-1f) {
        const float yz = (float)(y * y + z * z);
        const double scale = inverse_sqrt(yz);
        first[0] = 0.0f;
        first[1] = (float)(-scale * z);
        first[2] = (float)(scale * y);
        second[0] = (float)(scale * yz);
        second[1] = (float)(-scale * y * x);
        second[2] = (float)(first[1] * x);
        return (Fo2PlaneProjection){yz, (float)scale, true};
    } else {
        const float xy = (float)(y * y + x * x);
        const double scale = inverse_sqrt(xy);
        first[0] = (float)(-scale * y);
        first[1] = (float)(scale * x);
        first[2] = 0.0f;
        second[0] = (float)(-scale * x * z);
        second[1] = (float)(first[0] * z);
        second[2] = (float)(scale * xy);
        return (Fo2PlaneProjection){xy, (float)scale, false};
    }
}

void fo2_world_vector(float out[3], const float body[16], const float local[3])
{
    const double x = local[0], y = local[1], z = local[2];
    for (int i = 0; i < 3; ++i)
        out[i] = (float)(x * body[i] + y * body[4+i] + z * body[8+i]);
}

/* Linear velocity plus angular velocity crossed with the anchor offset.
 * The opposite signs make the constraint measure A relative to B. */
static void anchor_jacobian(Fo2ConstraintRow rows[3], const float offset[3], float sign)
{
    for (int i = 0; i < 3; ++i) {
        const int j = (i + 1) % 3;
        const int k = (i + 2) % 3;
        rows[i].linear[i] = sign;
        rows[i].angular[j] = sign * offset[k];
        rows[i].angular[k] = -sign * offset[j];
    }
}

/* 0x00564CC0. The input anchors are local to the two bodies, except
 * that a missing body B leaves its anchor in world coordinates. */
Fo2AnchorOffsets fo2_anchor_constraints(Fo2JointRows *rows, const float anchors[8],
                            const float body_a[16], const float *body_b)
{
    Fo2AnchorOffsets offsets = {0};
    float *a = offsets.first, *b = offsets.second;
    fo2_world_vector(a, body_a, anchors);
    anchor_jacobian(rows->first, a, 1.0f);
    if (body_b) {
        fo2_world_vector(b, body_b, anchors + 4);
        anchor_jacobian(rows->second, b, -1.0f);
    }
    const float correction = rows->erp * rows->fps;
    offsets.correction = correction;
    for (int i = 0; i < 3; ++i) {
        const double target = body_b ? (double)b[i] + body_b[12+i] : anchors[4+i];
        rows->rhs[i] = (float)((target - a[i] - body_a[12+i]) * correction);
    }
    return offsets;
}

/* Compare the current relative rotation with the stored reference.
 * The two-body case keeps the intermediate quaternion in x87 registers
 * and sums its scalar component in a different order than 0x005653F0. */
static void hinge_delta(float delta[4], const float a[4], const float *b, const float ref[4])
{
    const double ax = a[0], ay = a[1], az = a[2], aw = a[3];
    const double rx = ref[0], ry = ref[1], rz = ref[2], rw = ref[3];
    if (b) {
        const double x = aw*b[0] - ax*b[3] - ay*b[2] + az*b[1];
        const double y = aw*b[1] - ay*b[3] - az*b[0] + ax*b[2];
        const double z = aw*b[2] - az*b[3] - ax*b[1] + ay*b[0];
        const double w = az*b[2] + ay*b[1] + aw*b[3] + ax*b[0];
        delta[0] = (float)(x*rw - w*rx - y*rz + z*ry);
        delta[1] = (float)(y*rw - w*ry - z*rx + x*rz);
        delta[2] = (float)(z*rw - w*rz - x*ry + y*rx);
        delta[3] = (float)(x*rx + y*ry + w*rw + z*rz);
    } else {
        /* World attachment uses the same rotation with different grouping. */
        delta[0] = (float)(rz*ay - (rw*ax + rx*aw) - ry*az);
        delta[1] = (float)(rx*az - (aw*ry + rw*ay) - rz*ax);
        delta[2] = (float)(ry*ax - (az*rw + rz*aw) - rx*ay);
        delta[3] = (float)(aw*rw - rx*ax - ry*ay - az*rz);
    }
}

/* 0x00565530. The anchor and alignment rows have no force bounds. */
Fo2HingeMeasurement fo2_measure_hinge(Fo2Hinge *hinge, const float quat_a[4], const float *quat_b)
{
    Fo2HingeMeasurement result;
    hinge_delta(result.delta, quat_a, quat_b, hinge->pose.relative_rotation);
    result.angle = fo2_joint_axis_angle(result.delta, hinge->pose.axis_a);
    hinge->angle = (float)result.angle;
    const bool at_stop = fo2_limit_motor_test(&hinge->motor, hinge->angle);
    const bool powered = hinge->motor.max_force > 0.0f;
    result.rows = (Fo2RowCount){.total = at_stop || powered ? 6 : 5, .unbounded = 5};
    return result;
}

/* 0x005657C0. Anchor alignment uses a stronger error correction than
 * axis alignment. The angular rows remove tilt but allow free twist. */
void fo2_hinge_constraints(Fo2JointRows *rows, const Fo2Hinge *hinge,
                           const float body_a[16], const float *body_b,
                           Fo2MotorBody *motion_a, Fo2MotorBody *motion_b)
{
    rows->erp = 0.35f;
    fo2_anchor_constraints(rows, hinge->pose.anchors, body_a, body_b);

    float axis[3], other[3], perpendicular[2][3];
    fo2_world_vector(axis, body_a, hinge->pose.axis_a);
    fo2_plane_space(perpendicular[0], perpendicular[1], axis);
    if (body_b)
        fo2_world_vector(other, body_b, hinge->pose.axis_b);
    else
        memcpy(other, hinge->pose.axis_b, sizeof other);

    fo2_hinge_align_rows(rows, axis, other, perpendicular[0], perpendicular[1]);
    fo2_add_motor_row(rows, 5, &hinge->motor, axis, motion_a, motion_b);
}

void fo2_hinge_align_rows(Fo2JointRows *rows, const float axis[3], const float other[3],
                          const float first[3], const float second[3])
{
    /* Project the cross product of the two world axes into each row. */
    const double x = (double)axis[1]*other[2] - (double)axis[2]*other[1];
    const double y = (double)axis[2]*other[0] - (double)axis[0]*other[2];
    const double z = (double)axis[0]*other[1] - (double)axis[1]*other[0];
    rows->erp = 0.2f;
    const double correction = (double)rows->erp * rows->fps;
    for (int i = 0; i < 2; ++i) {
        const float *p = i ? second : first;
        for (int j = 0; j < 3; ++j) {
            rows->first[3+i].angular[j] = p[j];
            if (rows->second)
                rows->second[3+i].angular[j] = -p[j];
        }
        rows->rhs[3+i] = (float)((z*p[2] + y*p[1] + x*p[0]) * correction);
    }
}
