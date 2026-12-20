#include "physics/motor.h"

static void compare_motor(int n, const float left[16], const float right[16])
{
    enum {
        MOTOR = 0x3000, JOINT = 0x3100, INFO = 0x3200,
        JAC_A = 0x3300, JAC_B = 0x3400, SCALARS = 0x3500,
        BODY_A = 0x3600, BODY_B = 0x3800
    };
    const int row = n % 2;
    const bool paired = (n & 2) != 0;
    const Fo2LimitMotor motor = {
        .lower = -1, .upper = (n & 4) ? -1 : 1,
        .target_velocity = right[0], .max_force = (n & 8) ? fabsf(right[1]) : 0,
        .bounce = right[2], .bounce_upper = fabsf(right[3]),
        .motor_softness = right[4], .stop_softness = right[5],
        .stop_correction = fabsf(right[6]), .force_scale = right[7],
        .active_limit = n % 3, .error = right[8]
    };
    Fo2MotorBody a, b;
    memcpy(a.angular_velocity, left + 3, sizeof a.angular_velocity);
    memcpy(a.torque, left + 6, sizeof a.torque);
    memcpy(b.angular_velocity, left + 9, sizeof b.angular_velocity);
    memcpy(b.torque, left + 12, sizeof b.torque);
    Fo2ConstraintRow jac_a[2], jac_b[2];
    memcpy(jac_a, left, sizeof jac_a);
    memcpy(jac_b, right, sizeof jac_b);
    float scalars[8];
    memcpy(scalars, left, sizeof scalars);
    Fo2JointRows rows = {
        .fps = 60, .first = jac_a, .second = paired ? jac_b : NULL,
        .rhs = scalars, .cfm = scalars + 2, .lo = scalars + 4, .hi = scalars + 6
    };

    reset_guest(left, right);
    memcpy(memory + MOTOR, &motor, sizeof motor);
    MEM32(JOINT + 0x18) = BODY_A;
    MEM32(JOINT + 0x28) = paired ? BODY_B : 0;
    memcpy(memory + BODY_A + 0xE0, a.angular_velocity, sizeof a.angular_velocity);
    memcpy(memory + BODY_A + 0x100, a.torque, sizeof a.torque);
    memcpy(memory + BODY_B + 0xE0, b.angular_velocity, sizeof b.angular_velocity);
    memcpy(memory + BODY_B + 0x100, b.torque, sizeof b.torque);
    memcpy(memory + INFO, &rows.fps, sizeof(float));
    MEM32(INFO + 0x0C) = JAC_A + 16;
    MEM32(INFO + 0x14) = paired ? JAC_B + 16 : 0;
    for (int i = 0; i < 4; ++i)
        MEM32(INFO + 0x18 + 4 * i) = SCALARS + 8 * i;
    memcpy(memory + JAC_A, jac_a, sizeof jac_a);
    memcpy(memory + JAC_B, jac_b, sizeof jac_b);
    memcpy(memory + SCALARS, scalars, sizeof scalars);
    g_eax = LEFT;
    g_ecx = INFO;
    g_edi = row;
    MEM32(STACK + 4) = MOTOR;
    MEM32(STACK + 8) = JOINT;
    g_ebp = 0xabcdef01;
    g_esi = 0xdeadbeef;
    g_ebx = 0x56781234;
    check_adapter("motor", n, sub_0056DE30, __wrap_sub_0056DE30,
                  MOTOR, BODY_B + 0x110 - MOTOR);

    int added = fo2_add_motor_row(&rows, row, &motor, left, &a, paired ? &b : NULL);
    if ((uint32_t)added != g_eax) {
        fprintf(stderr, "motor row count differs at case %d\n", n);
        exit(EXIT_FAILURE);
    }
    float actual[16];
    memcpy(actual, jac_a, sizeof actual);
    check("motor Jacobian A", n, JAC_A, actual);
    memcpy(actual, jac_b, sizeof actual);
    check("motor Jacobian B", n, JAC_B, actual);
    check_values("motor solver parameters", n, SCALARS, scalars, 8);
    check_values("motor torque A", n, BODY_A + 0x100, a.torque, 3);
    check_values("motor torque B", n, BODY_B + 0x100, b.torque, 3);
}
