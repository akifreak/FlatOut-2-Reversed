#include "physics/motor.h"

#include <math.h>

/* A stop takes the solver row, so the motor applies torque directly.
 * The force scale only applies when driving away from the stop. */
static void apply_stop_torque(Fo2MotorResult *result, const Fo2LimitMotor *motor, const float axis[3],
                              Fo2MotorBody *first, Fo2MotorBody *second)
{
    result->torque_applied = true;
    const float speed = motor->target_velocity;
    double force = speed > 0 ? -motor->max_force : motor->max_force;
    if ((motor->active_limit == FO2_LIMIT_LOWER && speed > 0) ||
        (motor->active_limit == FO2_LIMIT_UPPER && speed < 0))
        force *= motor->force_scale;

    /* At 0x0056DF89..0x0056E00B only the first body's X component and
     * the second body's Z component stay in double until accumulation. */
    for (int i = 0; i < 3; ++i) {
        const double change = -force * axis[i];
        result->torque_delta[i] = (float)change;
        first->torque[i] = (float)((i == 0 ? change : (float)change) + first->torque[i]);
    }
    if (second) {
        for (int i = 0; i < 3; ++i) {
            const double change = force * axis[i];
            if (i < 2) result->torque_delta[i] = (float)change;
            second->torque[i] = (float)((i == 2 ? change : (float)change) + second->torque[i]);
        }
    }
}

static double axis_speed(const float axis[3], const Fo2MotorBody *body)
{
    const float *v = body->angular_velocity;
    return (double)axis[2] * v[2] + (double)axis[1] * v[1] + (double)axis[0] * v[0];
}

/* 0x0056DE30. ECX points to the solver arrays, EDI selects the row,
 * EAX holds the axis. The stack arguments are the motor and joint. */
int fo2_add_motor_row(Fo2JointRows *rows, int row, const Fo2LimitMotor *motor,
                      const float axis[3], Fo2MotorBody *first, Fo2MotorBody *second)
{
    return fo2_build_motor_row(rows, row, motor, axis, first, second).added;
}

Fo2MotorResult fo2_build_motor_row(Fo2JointRows *rows, int row, const Fo2LimitMotor *motor,
                                   const float axis[3], Fo2MotorBody *first, Fo2MotorBody *second)
{
    Fo2MotorResult result = {0};
    const bool powered = motor->max_force > 0;
    const bool at_stop = motor->active_limit != FO2_LIMIT_FREE;
    if (!powered && !at_stop)
        return result;
    result.added = 1;

    for (int i = 0; i < 3; ++i) {
        rows->first[row].angular[i] = axis[i];
        if (second)
            rows->second[row].angular[i] = -axis[i];
    }

    if (!at_stop) {
        rows->rhs[row] = motor->target_velocity;
        rows->cfm[row] = motor->motor_softness;
        rows->lo[row] = -motor->max_force;
        rows->hi[row] = motor->max_force;
        return result;
    }

    const bool locked = motor->lower == motor->upper;
    if (powered && !locked)
        apply_stop_torque(&result, motor, axis, first, second);

    const double correction = (double)motor->stop_correction * rows->fps;
    rows->rhs[row] = (float)-(correction * motor->error);
    result.correction = rows->rhs[row];
    rows->cfm[row] = motor->stop_softness;
    const bool lower = motor->active_limit == FO2_LIMIT_LOWER;
    rows->lo[row] = lower && !locked ? 0.0f : -INFINITY;
    rows->hi[row] = lower || locked ? INFINITY : 0.0f;

    if (!locked && motor->bounce > 0) {
        double speed = axis_speed(axis, first);
        if (second)
            speed -= axis_speed(axis, second);

        /* Restitution only while moving into the active stop, each stop
         * with its own coefficient. The rebound replaces the correction
         * when it pushes harder away from the stop. Lifts before pcrecomp
         * patch 0017 lost the lower stop at 0x0056E10A. */
        result.tested_rebound = lower ? speed < 0 : speed > 0;
        if (lower) {
            const double rebound = -(speed * motor->bounce);
            if (speed < 0 && rebound > rows->rhs[row])
                rows->rhs[row] = (float)rebound;
        } else {
            const double rebound = -(speed * motor->bounce_upper);
            if (speed > 0 && rebound < rows->rhs[row])
                rows->rhs[row] = (float)rebound;
        }
    }
    return result;
}
