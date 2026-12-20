#include "physics/body.h"

static void compare_body(int n, const float left[16], const float right[16])
{
    /* Rotate through body and output combinations, including a world joint
     * and a detached joint. Keep the point and axis separate from the bodies. */
    enum { JOINT_ADDRESS = 0x2600, INPUT_ADDRESS = 0x2700 };
    const float *body_a = n % 17 ? left : NULL;
    const float *body_b = n % 2 ? right : NULL;
    const float *point = left + 9;
    const float *axis = right + 3;
    float out[8];

    reset_guest(left, right);
    MEM32(JOINT_ADDRESS + 0x18) = body_a ? LEFT : 0;
    MEM32(JOINT_ADDRESS + 0x28) = body_b ? RIGHT : 0;
    memcpy(memory + INPUT_ADDRESS, point, 3 * sizeof(float));
    g_esi = JOINT_ADDRESS;
    g_ecx = INPUT_ADDRESS;
    MEM32(STACK + 4) = OUT;
    check_adapter("anchors", n, sub_00564F40, __wrap_sub_00564F40, LEFT, OUT + 0x100 - LEFT);
    memcpy(out, right, sizeof out);
    fo2_joint_local_anchors(out, body_a, body_b, point);
    check_values("joint anchors", n, OUT, out, 8);

    reset_guest(left, right);
    memcpy(memory + INPUT_ADDRESS, axis, 3 * sizeof(float));
    g_edi = JOINT_ADDRESS;
    g_esi = INPUT_ADDRESS;
    MEM32(STACK + 4) = (n & 2) ? 0 : OUT;
    MEM32(STACK + 8) = (n & 4) ? 0 : OUT + 16;
    check_adapter("joint axes", n, sub_005650C0, __wrap_sub_005650C0, LEFT, OUT + 0x100 - LEFT);
    memcpy(out, right, sizeof out);
    fo2_joint_local_axes((n & 2) ? NULL : out, (n & 4) ? NULL : out + 4,
                         body_a, body_b, axis);
    check_values("joint axes", n, OUT, out, 8);

    reset_guest(left, right);
    g_eax = LEFT;
    g_ecx = RIGHT;
    check_adapter("angle", n, sub_00564ED0, __wrap_sub_00564ED0, LEFT, OUT + 0x100 - LEFT);
    if (g_fp_sp != RECOMP_X87_SLOTS / 2 - 1) {
        fprintf(stderr, "joint angle case %d: unexpected x87 depth\n", n);
        exit(EXIT_FAILURE);
    }
    const double expected = g_cpu.st_win[g_fp_sp];
    const double actual = fo2_joint_axis_angle(left, right);
    if (memcmp(&expected, &actual, sizeof actual) != 0) {
        fprintf(stderr, "joint angle case %d: C %a, lift %a\n", n, actual, expected);
        exit(EXIT_FAILURE);
    }
    ++comparisons;
}
