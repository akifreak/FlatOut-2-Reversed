#include "math/matrix.h"
#include "math/transform.h"

static void compare_angles(int n, const float left[16], const float right[16])
{
    float out[16];
    reset_guest(left, right);
    g_ecx = LEFT;
    memcpy(memory + STACK + 4, right, sizeof(float));
    check_product("axis angle", n, sub_0052A790, __wrap_sub_0052A790);
    fo2_axis_angle_to_matrix(out, left, right[0]);
    check("axis-angle", n, OUT, out);

    reset_guest(left, right);
    g_eax = RIGHT;
    MEM32(STACK + 4) = OUT;
    MEM32(STACK + 8) = LEFT;
    check_product("relative transform", n, sub_0052A850, __wrap_sub_0052A850);
    fo2_relative_transform(out, left, right);
    check("relative transform", n, OUT, out);

    static const struct {
        const char *name;
        int dst, lhs, rhs;
    } layouts[] = {
        {"4x4",         OUT,   LEFT,  RIGHT},
        {"4x4 (left)",  LEFT,  LEFT,  RIGHT},
        {"4x4 (right)", RIGHT, LEFT,  RIGHT},
        {"4x4 (both)",  RIGHT, RIGHT, RIGHT},
    };
    for (size_t i = 0; i < sizeof layouts / sizeof layouts[0]; ++i) {
        const int dst = layouts[i].dst;
        reset_guest(left, right);
        g_ecx = dst;
        MEM32(STACK + 4) = layouts[i].lhs;
        MEM32(STACK + 8) = layouts[i].rhs;
        check_product("matrix", n, sub_0052A920, __wrap_sub_0052A920);
        memcpy(out, dst == LEFT ? left : right, sizeof out);
        fo2_multiply_matrix(out, dst == layouts[i].lhs ? out : left,
                            dst == layouts[i].rhs ? out : right);
        check(layouts[i].name, n, dst, out);
    }

    for (int same = 0; same <= 1; ++same) {
        reset_guest(left, right);
        g_ecx = LEFT;
        MEM32(STACK + 4) = same ? LEFT : RIGHT;
        check_product("affine in place", n, sub_0052A9E0, __wrap_sub_0052A9E0);
        memcpy(out, left, sizeof out);
        fo2_multiply_affine_in_place(out, same ? out : right);
        check(same ? "affine in place (self)" : "affine in place", n, LEFT, out);
    }
}
