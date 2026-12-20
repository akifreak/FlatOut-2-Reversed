#include "physics/hinge.h"

/* Compare mixed guest records, including untouched fields and back-references. */
static void check_joint_record(const char *name, int n, const void *actual, size_t size)
{
    const unsigned char *bytes = actual;
    for (size_t i = 0; i < size; ++i) {
        if (bytes[i] != memory[OUT + i]) {
            fprintf(stderr, "%s case %d at +0x%zx: C %02x, lift %02x\n",
                    name, n, i, bytes[i], memory[OUT + i]);
            exit(EXIT_FAILURE);
        }
    }
    ++comparisons;
}

static void compare_pose(int n, const float left[16], const float right[16])
{
    Fo2Hinge hinge;
    memset(&hinge, 0x5a, sizeof hinge);
    if (n == 0) {
        reset_guest(left, right);
        memcpy(memory + OUT, &hinge, sizeof hinge);
        g_ecx = OUT;
        sub_00565220();
        fo2_joint_init(&hinge.joint, OUT);
        check_joint_record("joint init", n, &hinge, sizeof hinge);

        reset_guest(left, right);
        memset(&hinge, 0x5a, sizeof hinge);
        memcpy(memory + OUT, &hinge, sizeof hinge);
        g_ecx = OUT;
        sub_00565250();
        fo2_hinge_init(&hinge, OUT);
        check_joint_record("hinge init", n, &hinge, sizeof hinge);

        reset_guest(left, right);
        memset(&hinge.motor, 0x5a, sizeof hinge.motor);
        memcpy(memory + OUT, &hinge.motor, sizeof hinge.motor);
        sub_0056DD90();
        fo2_limit_motor_init(&hinge.motor);
        check_joint_record("motor init", n, &hinge.motor, sizeof hinge.motor);
    }

    reset_guest(left, right);
    Fo2LimitMotor motor = {.lower = -1, .upper = 1, .active_limit = FO2_LIMIT_UPPER, .error = 7};
    memcpy(memory + OUT, &motor, sizeof motor);
    g_ecx = OUT;
    memcpy(memory + STACK + 4, left, sizeof(float));
    check_adapter("limit test", n, sub_0056DDD0, __wrap_sub_0056DDD0, LEFT, OUT + 0x100 - LEFT);
    if (g_eax != (uint32_t)fo2_limit_motor_test(&motor, left[0])) {
        fprintf(stderr, "motor limit case %d: different contact result\n", n);
        exit(EXIT_FAILURE);
    }
    check_joint_record("motor limit", n, &motor, sizeof motor);

    /* Recreate the caller's three steps at 0x00428C04. The first body is
     * required for axis projection. Every other case attaches to the world. */
    const float *body_b = n % 2 ? right : NULL;
    const float *axis = n < 2 ? (float[]){1,2,3} : left + 4;
    reset_guest(left, right);
    memset(&hinge.pose, 0x5a, sizeof hinge.pose);
    memcpy(memory + OUT + 0x40, &hinge.pose, sizeof hinge.pose);
    MEM32(OUT + 0x18) = LEFT;
    MEM32(OUT + 0x28) = body_b ? RIGHT : 0;
    g_eax = OUT;
    g_ecx = RIGHT + 0x20;
    check_adapter("hinge anchor", n, sub_00565270, __wrap_sub_00565270, LEFT, OUT + 0x100 - LEFT);
    fo2_hinge_set_anchor(&hinge.pose, left, body_b, right + 8);
    check_values("hinge anchors", n, OUT + 0x40, hinge.pose.anchors, 8);

    g_eax = LEFT + 0x40;
    memcpy(memory + g_eax, axis, 3 * sizeof(float));
    g_ecx = OUT;
    check_adapter("hinge axes", n, sub_00565280, __wrap_sub_00565280, LEFT, OUT + 0x100 - LEFT);
    fo2_hinge_set_axis(&hinge.pose, left, body_b, axis);
    check_values("hinge axis A", n, OUT + 0x60, hinge.pose.axis_a, 4);
    check_values("hinge axis B", n, OUT + 0x70, hinge.pose.axis_b, 4);

    const float *quat_a = n % 7 ? left + 8 : NULL;
    const float *quat_b = body_b ? right + 8 : NULL;
    MEM32(OUT + 0x18) = quat_a ? LEFT : 0;
    memcpy(memory + LEFT + 0xc0, left + 8, 4 * sizeof(float));
    memcpy(memory + RIGHT + 0xc0, right + 8, 4 * sizeof(float));
    g_edx = OUT;
    check_adapter("hinge rotation", n, sub_005653F0, __wrap_sub_005653F0, LEFT, OUT + 0x100 - LEFT);
    fo2_hinge_store_relative_rotation(&hinge.pose, quat_a, quat_b);
    check_values("hinge rotation", n, OUT + 0x80, hinge.pose.relative_rotation, 4);
}
