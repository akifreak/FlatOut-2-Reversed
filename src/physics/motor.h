#ifndef FO2_PHYSICS_MOTOR_H
#define FO2_PHYSICS_MOTOR_H

#include "physics/hinge.h"
#include "physics/solver.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Solver storage for a joint. fps is the reciprocal step duration and
 * erp is the fraction of positional error corrected each step.
 * The two Jacobians share a row index with the right-hand side, softness
 * (constraint force mixing) and lower and upper force bounds. */
typedef struct {
    float fps, erp;
    Fo2ConstraintRow *first, *second;
    float *rhs, *cfm, *lo, *hi;
} Fo2JointRows;

/* The fields used by the motor are at body +0xE0 and +0x100 in the guest. */
typedef struct {
    float angular_velocity[3], torque[3];
} Fo2MotorBody;

typedef struct {
    int added;
    bool torque_applied, tested_rebound;
    float torque_delta[3], correction;
} Fo2MotorResult;

Fo2MotorResult fo2_build_motor_row(Fo2JointRows *rows, int row, const Fo2LimitMotor *motor,
                                   const float axis[3], Fo2MotorBody *first, Fo2MotorBody *second);

/* Add the angular constraint about a world-space axis. Returns one if
 * the motor or a stop needs the row, zero if the row is untouched.
 * A null second body attaches the joint to the world. */
int fo2_add_motor_row(Fo2JointRows *rows, int row, const Fo2LimitMotor *motor,
                      const float axis[3], Fo2MotorBody *first, Fo2MotorBody *second);

#ifdef __cplusplus
}
#endif

#endif
