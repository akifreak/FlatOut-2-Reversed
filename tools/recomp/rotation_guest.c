/* Guest ABI for rotations and quaternion conversions. */
#include "recomp_types.h"
#include "math/matrix.h"
#include "math/interpolation.h"
#include "math/euler.h"
#include "math/quaternion.h"

static void rotation(void (*construct)(float *, float), int sets_edx)
{
    float angle, matrix[16];
    memcpy(&angle, (const void *)ADDR(g_esp + 4), sizeof angle);
    construct(matrix, angle);
    memcpy((void *)ADDR(g_eax), matrix, sizeof matrix);

    /* xor ecx,ecx is the final flag writer. Only Y and Z materialize
     * the 1.0f constant in EDX. ret 4 consumes the return PC and angle. */
    g_ecx = 0;
    g_flag_k = FK_TEST;
    g_flag_a = g_flag_b = g_flag_cf = 0;
    if (sets_edx)
        g_edx = 0x3f800000u;
    g_esp += 8;
}

void __wrap_sub_0052A5E0(void) { rotation(fo2_rotation_x, 0); }
void __wrap_sub_0052A630(void) { rotation(fo2_rotation_y, 1); }
void __wrap_sub_0052A680(void) { rotation(fo2_rotation_z, 1); }

void __wrap_sub_0052A6D0(void)
{
    float angles[3];
    memcpy(angles, (const void *)ADDR(g_esp + 4), sizeof angles);
    const Fo2EulerTerms terms = fo2_euler_to_matrix((float *)ADDR(g_eax),
                                                    angles[0], angles[1], angles[2]);
    memcpy((void *)ADDR(g_esp + 4), &terms, sizeof terms);
    g_ecx = 0;
    g_flag_k = FK_TEST;
    g_flag_a = g_flag_b = g_flag_cf = 0;
    g_esp += 16;
}

void __wrap_sub_0052A790(void)
{
    const Fo2AxisTerms terms = fo2_axis_angle_to_matrix(
        (float *)ADDR(g_eax), (const float *)ADDR(g_ecx), *(float *)ADDR(g_esp + 4));
    memcpy((void *)ADDR(g_esp - 4), &terms.sx, sizeof(float));
    memcpy((void *)ADDR(g_esp + 4), &terms.xy, sizeof(float));
    g_ecx = MEM32(g_esp - 4);
    g_flag_k = FK_TEST;
    g_flag_a = g_flag_b = g_flag_cf = 0;
    g_esp += 8;
}

void __wrap_sub_0052A170(void)
{
    const Fo2QuaternionTerms terms = fo2_quat_to_matrix((float *)ADDR(g_eax),
                                                        (const float *)ADDR(g_ecx));
    _Static_assert(sizeof terms == 28, "seven quaternion stack slots");
    memcpy((void *)ADDR(g_esp - 28), &terms, sizeof terms);
    g_ecx = 0;
    g_flag_k = FK_ADD;
    g_flag_a = g_esp - 28;
    g_flag_b = 28;
    g_flag_cf = g_esp < 28;
    g_esp += 4;
}

void __wrap_sub_0052AE30(void)
{
    const float scale = fo2_axis_angle_to_quat((float *)ADDR(g_ecx), (const float *)ADDR(g_eax),
                                               *(float *)ADDR(g_esp + 4));
    memcpy((void *)ADDR(g_esp + 4), &scale, sizeof scale);
    g_flag_k = FK_NONE;
    g_flag_a = g_flag_b = g_flag_cf = 0;
    g_esp += 8;
}

void __wrap_sub_0052AD00(void)
{
    MEM32(g_esp - 4) = g_ebx;
    const int axis = fo2_matrix_to_quat((float *)ADDR(MEM32(g_esp + 4)),
                                        (const float *)ADDR(g_ecx));
    /* FNSTSW observes one extra x87 value during the successful comparison. */
    const uint32_t status = ((7u - g_fp_top) & 7u) << 11;
    g_flag_k = FK_NARROW(FK_TEST, 24);
    g_flag_a = status << 16;
    g_flag_cf = 0;
    if (axis == 3) {
        g_eax = (g_eax & 0xffff0000u) | status;
        g_flag_b = 0x41000000u;
    } else {
        MEM32(g_esp - 8) = g_ebp;
        MEM32(g_esp - 12) = g_esi;
        MEM32(g_esp - 16) = g_edi;
        if (axis < 0) {
            g_eax = 0;
            g_flag_k = FK_TEST;
            g_flag_a = g_flag_b = 0;
        } else {
            const int k = (axis + 2) % 3;
            g_eax = axis + 4*k;
            g_edx = k + 4*axis;
            g_flag_b = 0x05000000u;
        }
    }
    g_esp += 8;
}

extern void sub_0064F050(void);

static double guest_asin(double cosine)
{
    const uint32_t caller = g_cur_func;
    g_eax = (g_eax & 0xffff0000u) | (((0u - g_fp_top) & 7u) << 11);
    g_flag_a = g_eax << 16;
    g_flag_b = 0x41000000u;
    g_flag_k = FK_NARROW(FK_TEST, 24);
    g_flag_cf = 0;
    *(float *)ADDR(g_esp - 8) = (float)cosine;
    fp_push_impl(g_st, &g_fp_top, cosine);
    g_esp -= 12;
    MEM32(g_esp) = RECOMP_RETADDR;
    sub_0064F050();
    g_cur_func = caller;
    g_esp += 8;
    return fp_pop_impl(g_st, &g_fp_top);
}

void __wrap_sub_0052AEA0(void)
{
    const Fo2SlerpTerms terms = fo2_quat_slerp_with_asin(
        (float *)ADDR(g_ebx), (const float *)ADDR(g_edi), (const float *)ADDR(g_esi),
        *(float *)ADDR(g_esp + 4), guest_asin);
    if (terms.scale != 0) {
        *(float *)ADDR(g_esp - 8) = terms.angle;
        *(float *)ADDR(g_esp - 4) = terms.scale;
    } else {
        /* The first comparison still has dot on the x87 stack. */
        const int antipodal = 1.0 + terms.dot <= FO2_SLERP_THRESHOLD;
        const double distance = antipodal ? 1.0 + terms.dot : 1.0 - (float)terms.dot;
        const uint32_t top = ((0u - g_fp_top - antipodal) & 7u) << 11;
        g_eax = (g_eax & 0xffff0000u) | top |
                (distance == FO2_SLERP_THRESHOLD ? 0x4000u : 0x100u);
        *(float *)ADDR(g_esp - 8) = (float)terms.dot;
    }
    g_flag_k = FK_ADD;
    g_flag_a = g_esp - 8;
    g_flag_b = 8;
    g_flag_cf = g_esp < 8;
    g_esp += 8;
}
