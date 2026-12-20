#include "physics/constraints.h"

static void check_constraint_bytes(const char *name, int n, int address,
                                   const void *actual, size_t size)
{
    const unsigned char *data = actual;
    for (size_t i = 0; i < size; ++i) {
        if (data[i] != memory[address+i]) {
            fprintf(stderr, "%s case %d at +0x%zx: C %02x, lift %02x\n",
                    name, n, i, data[i], memory[address+i]);
            exit(EXIT_FAILURE);
        }
    }
    ++comparisons;
}

static void compare_constraints(int n, const float left[16], const float right[16])
{
    enum {
        HINGE = 0x4000, BODY_A = 0x4100, BODY_B = 0x4300, COUNTS = 0x4500,
        INFO = 0x4600, JAC_A = 0x4700, JAC_B = 0x4800, SCALARS = 0x4900
    };

    /* Check all three components, ignoring the two copied stack padding words. */
    reset_guest(left, right);
    g_ecx = LEFT;
    g_esi = OUT;
    g_edx = OUT + 16;
    memset(memory + STACK - 80, n & 255, 80);
    g_ebp = 0x12344567;
    g_edi = 0x55667788;
    check_adapter("plane space", n, sub_00564B40, __wrap_sub_00564B40, OUT, 64);
    float p[3], q[3];
    fo2_plane_space(p, q, left);
    check_values("plane first", n, OUT, p, 3);
    check_values("plane second", n, OUT + 16, q, 3);

    const bool paired = n % 2;
    Fo2Hinge hinge = {0};
    fo2_hinge_init(&hinge, HINGE);
    hinge.joint.links[0].body_address = BODY_A;
    hinge.joint.links[1].body_address = paired ? BODY_B : 0;
    memcpy(hinge.pose.anchors, left + 8, sizeof hinge.pose.anchors);
    memcpy(hinge.pose.axis_a, right + 8, sizeof hinge.pose.axis_a);
    memcpy(hinge.pose.axis_b, right + 12, sizeof hinge.pose.axis_b);
    memcpy(hinge.pose.relative_rotation, left + 4, sizeof hinge.pose.relative_rotation);
    hinge.motor.lower = -1;
    hinge.motor.upper = 1;
    hinge.motor.max_force = (n & 2) ? 5 : 0;
    hinge.motor.target_velocity = left[1];

    reset_guest(left, right);
    memcpy(memory + HINGE, &hinge, sizeof hinge);
    memcpy(memory + BODY_A, left, 16 * sizeof(float));
    memcpy(memory + BODY_B, right, 16 * sizeof(float));
    memcpy(memory + BODY_A + 0xc0, left, 4 * sizeof(float));
    memcpy(memory + BODY_B + 0xc0, right, 4 * sizeof(float));
    g_ecx = HINGE;
    MEM32(STACK + 4) = COUNTS;
    check_adapter("hinge rows", n, sub_00565530, __wrap_sub_00565530, HINGE, COUNTS + 8 - HINGE);
    const Fo2RowCount counts = fo2_hinge_row_count(&hinge, left, paired ? right : NULL);
    check_constraint_bytes("hinge row count", n, COUNTS, &counts, sizeof counts);
    check_constraint_bytes("hinge motor", n, HINGE + 0x90, &hinge.motor, sizeof hinge.motor);
    check_values("hinge angle", n, HINGE + 0xc0, &hinge.angle, 1);

    /* Feed the updated limit state from each implementation into its own
     * constraint assembly. The guest calls sub_00564CC0 for rows 0..2
     * and sub_0056DE30 for the optional final row. */
    Fo2MotorBody motion_a = {0}, motion_b = {0};
    Fo2ConstraintRow first[6] = {0}, second[6] = {0};
    float scalars[24] = {0};
    Fo2JointRows rows = {
        .fps = 60, .first = first, .second = paired ? second : NULL,
        .rhs = scalars, .cfm = scalars + 6, .lo = scalars + 12, .hi = scalars + 18
    };
    memset(memory + BODY_A + 0x100, 0, sizeof motion_a.torque);
    memset(memory + BODY_B + 0x100, 0, sizeof motion_b.torque);
    memcpy(memory + INFO, &rows.fps, sizeof(float));
    MEM32(INFO + 8) = JAC_A;
    MEM32(INFO + 12) = JAC_A + 16;
    MEM32(INFO + 16) = paired ? JAC_B : 0;
    MEM32(INFO + 20) = paired ? JAC_B + 16 : 0;
    for (int i = 0; i < 4; ++i)
        MEM32(INFO + 24 + 4*i) = SCALARS + 24*i;
    memcpy(memory + JAC_A, first, sizeof first);
    memcpy(memory + JAC_B, second, sizeof second);
    memcpy(memory + SCALARS, scalars, sizeof scalars);
    g_esp = STACK + 4 * (n % 4);
    g_ecx = HINGE;
    g_eax = INFO;
    g_esi = 0x1234abcd;
    g_edi = 0x57654321;
    g_ebp = 0x12345678;
    g_ebx = 0x98765432;
    MEM32(g_esp + 4) = HINGE + 0x40;
    memcpy(memory + INFO + 4, right, sizeof(float));
    check_adapter("anchors", n, sub_00564CC0, __wrap_sub_00564CC0,
                  HINGE, SCALARS + sizeof scalars - HINGE);
    memcpy(memory + JAC_A, first, sizeof first);
    memcpy(memory + JAC_B, second, sizeof second);
    memcpy(memory + SCALARS, scalars, sizeof scalars);
    g_esp = STACK;
    g_ecx = HINGE;
    MEM32(STACK + 4) = INFO;
    check_adapter("hinge constraints", n, sub_005657C0, __wrap_sub_005657C0,
                  HINGE, SCALARS + sizeof scalars - HINGE);
    fo2_hinge_constraints(&rows, &hinge, left, paired ? right : NULL,
                          &motion_a, paired ? &motion_b : NULL);
    check_constraint_bytes("hinge Jacobian A", n, JAC_A, first, sizeof first);
    check_constraint_bytes("hinge Jacobian B", n, JAC_B, second, sizeof second);
    check_constraint_bytes("hinge solver parameters", n, SCALARS, scalars, sizeof scalars);
    check_values("hinge ERP", n, INFO + 4, &rows.erp, 1);
    check_values("hinge torque A", n, BODY_A + 0x100, motion_a.torque, 3);
    check_values("hinge torque B", n, BODY_B + 0x100, motion_b.torque, 3);
}
