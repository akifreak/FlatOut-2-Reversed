/* The solver passes pointers to 32-bit cursors. Keep the native pointers
 * local and publish only guest addresses, including stack temporaries. */
#include "recomp_types.h"
#include "physics/solver.h"

static void return_after_add(uint32_t bytes)
{
    g_flag_k = FK_ADD;
    g_flag_a = g_esp - bytes;
    g_flag_b = bytes;
    g_flag_cf = g_esp < bytes;
    g_esp += 4;
}

void __wrap_sub_00572CE0(void)
{
    g_eax = MEM32(g_esp + 4);
    g_ecx = MEM32(g_esp + 8);
    g_edx = g_esp - 12;
    const Fo2AngularMomentum momentum = fo2_subtract_gyroscopic_torque(
        (float *)ADDR(g_eax), (const float *)ADDR(g_ecx),
        (const float *)ADDR(MEM32(g_esp + 12)));
    MEM32(g_esp - 16) = g_edx;
    memcpy((void *)ADDR(g_edx), momentum.vector, sizeof momentum.vector);
    return_after_add(16);
}

static void advance_cursors(uint32_t dst, uint32_t src, uint32_t count)
{
    const uint32_t bytes = count * sizeof(Fo2ConstraintRow);
    g_eax = MEM32(dst) + bytes;
    g_ecx = MEM32(src) + bytes;
    MEM32(src) = g_ecx;
    MEM32(dst) = g_eax;
}

void __wrap_sub_00572DA0(void)
{
    const int count = (int)g_eax;
    MEM32(g_esp - 12) = g_ebp;
    if (count > 0) {
        MEM32(g_esp - 16) = g_ebx;
        g_edx = MEM32(g_esp + 8);
        Fo2ConstraintRow *dst = (Fo2ConstraintRow *)ADDR(MEM32(g_edi));
        const Fo2ConstraintRow *src = (const Fo2ConstraintRow *)ADDR(MEM32(g_esi));
        fo2_apply_inverse_mass(&dst, &src, count, *(float *)ADDR(g_esp + 4),
                               (const float *)ADDR(g_edx));
        advance_cursors(g_edi, g_esi, count);
        MEM32(g_esp - 8) = g_eax - 16;
        MEM32(g_esp - 4) = g_ecx - 16;
    } else {
        --g_eax;
    }
    return_after_add(8);
}

void __wrap_sub_00572E60(void)
{
    const uint32_t frame = ((g_esp - 4) & ~15u) - 0x60;
    MEM32(g_esp - 4) = g_ebp;
    MEM32(frame + 8) = g_ebx;
    MEM32(frame + 4) = g_esi;
    MEM32(frame) = g_edi;
    const int count = (int)g_eax;
    const uint32_t out = MEM32(g_esp + 4), in = MEM32(g_esp + 8);
    Fo2ConstraintRow *dst = count > 0 ? (Fo2ConstraintRow *)ADDR(MEM32(out)) : NULL;
    const Fo2ConstraintRow *src = count > 0 ? (const Fo2ConstraintRow *)ADDR(MEM32(in)) : NULL;
    const Fo2ScaledMass scaled = fo2_apply_scaled_inverse_mass(
        &dst, &src, count, *(float *)ADDR(g_esp + 12),
        (const float *)ADDR(g_edx), *(float *)ADDR(g_esp + 16));
    memcpy((void *)ADDR(frame + 0x20), scaled.inertia, sizeof scaled.inertia);
    memcpy((void *)ADDR(g_esp + 12), &scaled.inverse_mass, sizeof(float));

    /* The final DEC is the loop countdown, or the initial count check. */
    g_flag_k = FK_DEC;
    g_flag_b = 1;
    g_flag_cf = 0;
    if (count > 0) {
        advance_cursors(out, in, count);
        g_edx = frame + 0x20;
        MEM32(frame + 0x14) = g_eax - 16;
        MEM32(frame + 0x18) = g_edx;
        MEM32(frame + 0x1c) = g_ecx - 16;
        g_flag_a = 1;
    } else {
        g_flag_a = g_eax;
        --g_eax;
        g_ecx = 0;
    }
    g_esp += 4;
}
