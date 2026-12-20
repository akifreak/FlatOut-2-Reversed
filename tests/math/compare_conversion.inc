#include "math/conversion.h"

static void compare_conversion(int n, const float left[16], const float right[16])
{
    float out[16];
    static const struct {
        const char *name;
        int dst, lhs, rhs;
    } layouts[] = {
        {"buffered",         OUT,   LEFT,  RIGHT},
        {"buffered (left)",  LEFT,  LEFT,  RIGHT},
        {"buffered (right)", RIGHT, LEFT,  RIGHT},
        {"buffered (both)",  LEFT,  LEFT,  LEFT},
    };
    for (size_t i = 0; i < sizeof layouts / sizeof layouts[0]; ++i) {
        const int dst = layouts[i].dst;
        reset_guest(left, right);
        g_eax = dst;
        g_ecx = layouts[i].rhs;
        MEM32(STACK + 4) = layouts[i].lhs;
        check_product("buffered matrix", n, sub_00529F30, __wrap_sub_00529F30);
        memcpy(out, dst == LEFT ? left : right, sizeof out);
        fo2_multiply_matrix_buffered(out, dst == layouts[i].lhs ? out : left,
                                         dst == layouts[i].rhs ? out : right);
        check(layouts[i].name, n, dst, out);
    }

    reset_guest(left, right);
    g_eax = LEFT;
    g_ecx = OUT;
    check_product("inverse", n, sub_0052A330, __wrap_sub_0052A330);
    fo2_invert_affine(out, left);
    check("affine inverse", n, OUT, out);

    reset_guest(left, right);
    g_eax = LEFT;
    check_product("inverse in place", n, sub_0052A300, __wrap_sub_0052A300);
    memcpy(out, left, sizeof out);
    fo2_invert_affine_in_place(out);
    check("affine inverse (in place)", n, LEFT, out);

    reset_guest(left, right);
    MEM32(STACK + 4) = LEFT;
    check_product("orthonormalization", n, sub_0052A4B0, __wrap_sub_0052A4B0);
    memcpy(out, left, sizeof out);
    fo2_orthonormalize_matrix(out);
    check("orthonormalization", n, LEFT, out);
}
