#include "physics/hinge.h"
#include "physics/body.h"

#include <math.h>
#include <stddef.h>

_Static_assert(offsetof(Fo2Joint, links[0].body_address) == 0x18, "first body");
_Static_assert(offsetof(Fo2Joint, links[1].body_address) == 0x28, "second body");
_Static_assert(offsetof(Fo2Hinge, pose) == 0x40, "anchors");
_Static_assert(offsetof(Fo2Hinge, pose.axis_a) == 0x60, "first hinge axis");
_Static_assert(offsetof(Fo2Hinge, pose.relative_rotation) == 0x80, "reference quaternion");
_Static_assert(offsetof(Fo2Hinge, motor) == 0x90, "limit motor");
_Static_assert(offsetof(Fo2Hinge, angle) == 0xc0, "current hinge angle");
_Static_assert(sizeof(Fo2LimitMotor) == 0x30, "limit motor size");

/* 0x00565220. The two links initially refer back to the same joint. */
void fo2_joint_init(Fo2Joint *joint, uint32_t guest_address)
{
    joint->type = 0;
    joint->unknown_08 = 4;
    joint->unknown_0c = 0;
    joint->unknown_34 = 0;
    for (int i = 0; i < 2; ++i)
        joint->links[i] = (Fo2JointLink){.joint_address = guest_address};
}

/* 0x00565250. The anchor, axis and reference rotation are set separately. */
void fo2_hinge_init(Fo2Hinge *hinge, uint32_t guest_address)
{
    fo2_joint_init(&hinge->joint, guest_address);
    fo2_limit_motor_init(&hinge->motor);
    hinge->joint.type = 2;
}

/* 0x00565270. The caller at 0x00428C04 sets anchor, axis and rotation in order. */
void fo2_hinge_set_anchor(Fo2HingePose *pose, const float *body_a, const float *body_b,
                          const float point[3])
{
    fo2_joint_local_anchors(pose->anchors, body_a, body_b, point);
}

/* 0x00565280. The hinge stores a unit world axis when B is missing,
 * whereas the generic joint helper copies the original axis in that case. */
Fo2JointAxis fo2_hinge_set_axis(Fo2HingePose *pose, const float body_a[16], const float *body_b,
                        const float axis[3])
{
    const Fo2JointAxis normalized = fo2_normalize_joint_axis(axis);
    fo2_body_local_vector(pose->axis_a, body_a, normalized.unit);
    if (body_b) {
        fo2_body_local_vector(pose->axis_b, body_b, normalized.unit);
    } else {
        for (int i = 0; i < 3; ++i)
            pose->axis_b[i] = normalized.unit[i];
        pose->axis_b[3] = 0.0f;
    }
    return normalized;
}

/* 0x005653F0. Body quaternions are at +0xC0. The stored Hamilton product
 * is conjugate(A) * B, with the world acting as the identity rotation. */
void fo2_hinge_store_relative_rotation(Fo2HingePose *pose, const float *quat_a, const float *quat_b)
{
    if (!quat_a)
        return;
    float *out = pose->relative_rotation;
    const double ax = quat_a[0], ay = quat_a[1], az = quat_a[2], aw = quat_a[3];
    if (!quat_b) {
        out[0] = (float)-ax;
        out[1] = (float)-ay;
        out[2] = (float)-az;
        out[3] = quat_a[3];
        return;
    }

    const double bx = quat_b[0], by = quat_b[1], bz = quat_b[2], bw = quat_b[3];
    out[0] = (float)(aw * bx - ax * bw - ay * bz + az * by);
    out[1] = (float)(aw * by - ay * bw - az * bx + ax * bz);
    out[2] = (float)(aw * bz - az * bw - ax * by + ay * bx);
    out[3] = (float)(ax * bx + az * bz + ay * by + aw * bw);
}

/* 0x0056DD90. The initial limits are the infinities at 0x698C18/0x698C14.
 * The solver at 0x0056DE30 selects motor or stop parameters by contact. */
void fo2_limit_motor_init(Fo2LimitMotor *motor)
{
    *motor = (Fo2LimitMotor){
        .lower = -INFINITY, .upper = INFINITY,
        .motor_softness = 1e-5f, .stop_softness = 1e-5f,
        .stop_correction = 0.1f, .force_scale = 1.0f,
    };
}

/* 0x0056DDD0. The lower stop wins when both bounds coincide. */
bool fo2_limit_motor_test(Fo2LimitMotor *motor, float angle)
{
    if (angle <= motor->lower) {
        motor->active_limit = FO2_LIMIT_LOWER;
        motor->error = angle - motor->lower;
    } else if (angle >= motor->upper) {
        motor->active_limit = FO2_LIMIT_UPPER;
        motor->error = angle - motor->upper;
    } else {
        motor->active_limit = FO2_LIMIT_FREE;
        return false;
    }
    return true;
}
