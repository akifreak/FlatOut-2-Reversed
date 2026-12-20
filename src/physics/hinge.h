#ifndef FO2_PHYSICS_HINGE_H
#define FO2_PHYSICS_HINGE_H

#include "physics/body.h"

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Two four-float slots for the anchors, followed by two local axes
 * and the relative (x, y, z, w) rotation at the joint's reference pose. */
typedef struct {
    float anchors[8];
    float axis_a[4], axis_b[4];
    float relative_rotation[4];
} Fo2HingePose;

/* Positions and axes are in world space. Bodies use row-major transforms.
 * A missing B attaches the hinge to the world. The axis setter requires
 * a first body and a nonzero axis. */
void fo2_hinge_set_anchor(Fo2HingePose *pose, const float *body_a, const float *body_b,
                          const float point[3]);
Fo2JointAxis fo2_hinge_set_axis(Fo2HingePose *pose, const float body_a[16], const float *body_b,
                        const float axis[3]);
void fo2_hinge_store_relative_rotation(Fo2HingePose *pose, const float *quat_a, const float *quat_b);

enum { FO2_LIMIT_FREE, FO2_LIMIT_LOWER, FO2_LIMIT_UPPER };
typedef struct {
    float lower, upper;
    float target_velocity, max_force;
    float bounce;       /* lower stop's restitution; positive enables it at both stops */
    float bounce_upper; /* upper stop's restitution */
    float motor_softness, stop_softness;
    float stop_correction, force_scale;
    uint32_t active_limit;
    float error;
} Fo2LimitMotor;

void fo2_limit_motor_init(Fo2LimitMotor *motor);
/* Both bounds count as contact. Only read error while a limit is active. */
bool fo2_limit_motor_test(Fo2LimitMotor *motor, float angle);

/* The constructor writes guest addresses into both body links.
 * Use fixed-width fields here so these offsets also hold on a 64-bit host. */
typedef struct {
    uint32_t joint_address, body_address;
    uint32_t next_address, prev_address;
} Fo2JointLink;

typedef struct {
    uint32_t unknown_00, type, unknown_08, unknown_0c, unknown_10;
    Fo2JointLink links[2];
    uint32_t unknown_34;
} Fo2Joint;

typedef struct {
    Fo2Joint joint;
    uint32_t unknown_38[2];
    Fo2HingePose pose;
    Fo2LimitMotor motor;
    float angle;
} Fo2Hinge;

/* Initialize only the fields written by the guest constructors. */
void fo2_joint_init(Fo2Joint *joint, uint32_t guest_address);
void fo2_hinge_init(Fo2Hinge *hinge, uint32_t guest_address);

#ifdef __cplusplus
}
#endif

#endif
