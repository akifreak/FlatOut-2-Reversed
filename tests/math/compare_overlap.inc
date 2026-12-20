#include "physics/overlap.h"

static void compare_overlap(int n, const float left[16], const float right[16])
{
    float a[6], b[6], pose_a[16], pose_b[16];
    fo2_euler_to_matrix(pose_a, left[0], left[1], left[2]);
    fo2_euler_to_matrix(pose_b, right[0], right[1], right[2]);
    for (int i = 0; i < 3; ++i) {
        a[i] = remainderf(left[3+i], 3);
        b[i] = remainderf(right[3+i], 3);
        a[i+3] = 0.1f + fmodf(fabsf(left[6+i]), 2);
        b[i+3] = 0.1f + fmodf(fabsf(right[6+i]), 2);
        pose_a[12+i] = remainderf(left[9+i], 4);
        pose_b[12+i] = remainderf(right[9+i], 4);
    }
    /* Probe both sides of the expansion for parallel boxes. */
    if (n % 5 == 0) {
        fo2_euler_to_matrix(pose_a, 0, 0, 0);
        fo2_euler_to_matrix(pose_b, 0, 0, 0);
        a[0] = a[1] = a[2] = b[0] = b[1] = b[2] = 0;
        const int axis = n % 3;
        b[axis] = a[axis+3] + b[axis+3] + (n % 13) * 0.5e-6f;
    }
    compare_contact_axis(n, a, pose_a, b, pose_b);
    compare_box_pair(n, a, pose_a, b, pose_b);
    reset_guest(pose_a, pose_b);
    g_eax = LEFT;
    g_esi = OUT;
    g_edi = OUT + sizeof a;
    memcpy(memory + g_esi, a, sizeof a);
    memcpy(memory + g_edi, b, sizeof b);
    g_esp += 4 * (n % 4);
    g_ebp = 0x1234abcd;
    g_ebx = 0xfedcba98;
    MEM32(g_esp + 4) = RIGHT;
    check_adapter("box overlap", n, sub_0056D830, __wrap_sub_0056D830, LEFT, OUT + 64 - LEFT);
    const bool actual = fo2_oriented_boxes_overlap(a, pose_a, b, pose_b);
    if ((g_eax & 0xffu) != (unsigned)actual) {
        fprintf(stderr, "oriented box overlap case %d: C %d, lift %u\n", n, actual, g_eax & 0xffu);
        exit(EXIT_FAILURE);
    }
    ++comparisons;
}
