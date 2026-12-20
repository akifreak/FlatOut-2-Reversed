#include "math/basis.h"
#include "math/quaternion.h"

static void compare_basis(int n, const float left[16], const float right[16])
{
    float out[16];
    for (int same = 0; same <= 1; ++same) {
        reset_guest(left, right);
        g_ecx = LEFT;
        MEM32(STACK + 4) = same ? LEFT : RIGHT;
        check_product("basis in place", n, sub_0052AB10, __wrap_sub_0052AB10);
        memcpy(out, left, sizeof out);
        fo2_multiply_basis_in_place(out, same ? out : right);
        check(same ? "basis (self)" : "basis (in place)", n, LEFT, out);
    }

    static const struct {
        const char *name;
        void (*lift)(void);
        void (*adapter)(void);
        void (*multiply)(float *, const float *, const float *);
    } products[] = {
        {"basis", sub_0052AB80, __wrap_sub_0052AB80, fo2_multiply_basis},
        {"basis transpose right", sub_0052AC00, __wrap_sub_0052AC00, fo2_multiply_basis_transpose_right},
        {"basis transpose left", sub_0052AC80, __wrap_sub_0052AC80, fo2_multiply_basis_transpose_left},
    };
    for (int i = 0; i < 3; ++i) {
        const int destinations[] = {OUT, LEFT, RIGHT};
        for (int j = 0; j < 3; ++j) {
            const int dst = destinations[j];
            reset_guest(left, right);
            g_ecx = dst;
            MEM32(STACK + 4) = LEFT;
            MEM32(STACK + 8) = RIGHT;
            check_product(products[i].name, n, products[i].lift, products[i].adapter);
            memcpy(out, dst == LEFT ? left : right, sizeof out);
            products[i].multiply(out, dst == LEFT ? out : left, dst == RIGHT ? out : right);
            check(products[i].name, n, dst, out);
        }
    }

    reset_guest(left, right);
    g_ecx = LEFT;
    MEM32(STACK + 4) = OUT;
    g_eax = 0x1234abcd;
    g_edx = 0xdeadbeef;
    g_fp_top = n % 8;
    check_product("matrix to quaternion", n, sub_0052AD00, __wrap_sub_0052AD00);
    fo2_matrix_to_quat(out, left);
    check_values("matrix to quaternion", n, OUT, out, 4);

    reset_guest(left, right);
    g_ecx = OUT;
    g_eax = LEFT;
    memcpy(memory + STACK + 4, right, sizeof(float));
    check_product("axis quaternion", n, sub_0052AE30, __wrap_sub_0052AE30);
    fo2_axis_angle_to_quat(out, left, right[0]);
    check_values("axis angle to quaternion", n, OUT, out, 4);
}
