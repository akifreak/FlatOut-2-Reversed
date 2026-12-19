#include "physics/motor.h"

#include <assert.h>
#include <math.h>
#include <stddef.h>

int main(void)
{
    const float axis[3] = {0, 0, 1};
    Fo2MotorBody a = {0}, b = {0};
    Fo2ConstraintRow ja = {.linear = {42, 0, 0}}, jb = {0};
    float rhs = 7, cfm = 8, lo = 9, hi = 10;
    Fo2JointRows rows = {
        .fps = 64, .first = &ja, .second = &jb,
        .rhs = &rhs, .cfm = &cfm, .lo = &lo, .hi = &hi
    };
    Fo2LimitMotor motor = {
        .lower = -1, .upper = 1, .target_velocity = 3,
        .motor_softness = 0.125f, .stop_softness = 0.25f,
        .stop_correction = 0.5f, .force_scale = 0.25f
    };

    /* No motor or stop. The caller can reuse this row. */
    assert(fo2_add_motor_row(&rows, 0, &motor, axis, &a, &b) == 0);
    assert(rhs == 7 && cfm == 8 && lo == 9 && hi == 10);
    assert(ja.angular[2] == 0 && jb.angular[2] == 0);

    motor.max_force = 8;
    assert(fo2_add_motor_row(&rows, 0, &motor, axis, &a, &b) == 1);
    assert(rhs == 3 && cfm == 0.125f && lo == -8 && hi == 8);
    assert(ja.linear[0] == 42 && ja.angular[2] == 1 && jb.angular[2] == -1);
    assert(a.torque[2] == 0 && b.torque[2] == 0);

    /* A lower stop with the motor pushing away from it. Hitting the stop
     * at speed -16 rebounds with the lower coefficient: 8 beats the
     * correction of 4. */
    motor.active_limit = FO2_LIMIT_LOWER;
    motor.error = -0.125f;
    motor.bounce = 0.5f;
    motor.bounce_upper = 0.75f;
    a.angular_velocity[2] = -16;
    assert(fo2_add_motor_row(&rows, 0, &motor, axis, &a, &b) == 1);
    assert(rhs == 8 && cfm == 0.25f && lo == 0 && hi == INFINITY);
    assert(a.torque[2] == 2 && b.torque[2] == -2);

    /* Leaving the lower stop: correction only. */
    a.angular_velocity[2] = 16;
    assert(fo2_add_motor_row(&rows, 0, &motor, axis, &a, &b) == 1);
    assert(rhs == 4);
    assert(a.torque[2] == 4 && b.torque[2] == -4);

    /* Positive relative speed of 8 into the upper stop. Rebound wins
     * over correction. */
    motor.active_limit = FO2_LIMIT_UPPER;
    motor.error = 0.125f;
    a.angular_velocity[2] = 10;
    b.angular_velocity[2] = 2;
    assert(fo2_add_motor_row(&rows, 0, &motor, axis, &a, &b) == 1);
    assert(rhs == -6 && lo == -INFINITY && hi == 0);
    assert(a.torque[2] == 12 && b.torque[2] == -12);

    /* A locked joint uses bilateral bounds and disables motor torque. */
    motor.lower = motor.upper;
    rows.second = NULL;
    assert(fo2_add_motor_row(&rows, 0, &motor, axis, &a, NULL) == 1);
    assert(rhs == -4 && lo == -INFINITY && hi == INFINITY);
    assert(a.torque[2] == 12);
    return 0;
}
