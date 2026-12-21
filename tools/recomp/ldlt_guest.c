/* The LDLT routines of the LCP solver. They take their arguments on the stack
 * (0x005B1F40 takes l in ecx), save the registers they use, and leave their
 * scratch registers and flags the way the lifted code does. The adapters
 * compute with the C functions and then replay the registers, the flags and
 * the stack slots. The lifted code uses the slots of its arguments as
 * pointers (0x005B1F40). */
#include "recomp_types.h"
#include "physics/ldlt.h"
#include <string.h>

static void flags_cmp(uint32_t a, uint32_t b)
{
    g_flag_k = FK_CMP;
    g_flag_a = a;
    g_flag_b = b;
    g_flag_cf = a < b;
}

static float *floats(uint32_t address)
{
    return (float *)ADDR(address);
}

/* What 0x005B1EA0 leaves behind: l, b and n on the stack, esp at the return
 * address. The loop leaves ecx on the last row's diagonal and edx at zero once
 * a row has had a block of four. */
static void solve_l1_effect(uint32_t l, int32_t n)
{
    const uint32_t entry = g_esp;
    MEM32(entry - 4) = g_esi;
    if (n > 1) {
        MEM32(entry - 8) = g_ebx;
        MEM32(entry - 12) = g_ebp;
        MEM32(entry - 16) = g_edi;
        g_ecx = l + 36u * (uint32_t)(n - 1);
        if (n >= 5)
            g_edx = 0;
        flags_cmp((uint32_t)n, (uint32_t)n);
    } else {
        flags_cmp((uint32_t)n, 1);
    }
    g_eax = (uint32_t)n;
    g_esp = entry + 4;
}

void __wrap_sub_005B1EA0(void)
{
    const uint32_t entry = g_esp, l = MEM32(entry + 4), b = MEM32(entry + 8);
    const int32_t n = (int32_t)MEM32(entry + 12);
    fo2_ldlt_solve_l1(floats(l), floats(b), n);
    solve_l1_effect(l, n);
}

/* What 0x005B1F40 leaves behind: l in ecx, b and n on the stack. It writes
 * pointers into the slots of both arguments. */
static void solve_l1t_effect(uint32_t l, uint32_t b, int32_t n)
{
    const uint32_t entry = g_esp;
    MEM32(entry - 4) = g_ebx;
    MEM32(entry - 8) = g_esi;
    MEM32(entry + 4) = b + 4u * (uint32_t)n - 4u;
    if (n > 1) {
        MEM32(entry - 12) = g_ebp;
        MEM32(entry - 16) = g_edi;
        MEM32(entry + 8) = l + 32u * (uint32_t)(n - 1) - 4u;
        g_eax = b;
        g_ecx = l + 32u * (uint32_t)(n - 1) - 4u;
        g_edx = n >= 5 ? 0 : b;
        flags_cmp((uint32_t)n, (uint32_t)n);
    } else {
        g_eax = l + 36u * (uint32_t)n - 36u;
        g_ecx = b + 4u * (uint32_t)n - 4u;
        g_edx = b;
        flags_cmp((uint32_t)n, 1);
    }
    g_esp = entry + 4;
}

void __wrap_sub_005B1F40(void)
{
    const uint32_t entry = g_esp, l = g_ecx, b = MEM32(entry + 4);
    const int32_t n = (int32_t)MEM32(entry + 8);
    fo2_ldlt_solve_l1t(floats(l), floats(b), n);
    solve_l1t_effect(l, b, n);
}

/* 0x005B2010 takes l, d, b and n on the stack and builds a frame. It calls the
 * two solves with their arguments below its own saved registers. */
void __wrap_sub_005B2010(void)
{
    const uint32_t entry = g_esp, l = MEM32(entry + 4), d = MEM32(entry + 8);
    const uint32_t b = MEM32(entry + 12);
    const int32_t n = (int32_t)MEM32(entry + 16);
    const uint32_t ebp = g_ebp, ebx = g_ebx, esi = g_esi, edi = g_edi;
    fo2_ldlt_solve(floats(l), floats(d), floats(b), n);

    MEM32(entry - 4) = ebp;
    MEM32(entry - 8) = ebx;
    MEM32(entry - 12) = esi;
    MEM32(entry - 16) = edi;
    MEM32(entry - 20) = (uint32_t)n;
    MEM32(entry - 24) = b;
    MEM32(entry - 28) = l;
    MEM32(entry - 32) = RECOMP_RETADDR;
    g_esp = entry - 32;
    g_ebp = entry - 4;
    g_ebx = b;
    g_edi = (uint32_t)n;
    solve_l1_effect(l, n);
    /* The loop that scales b by d takes two entries per step. */
    g_esi = 8u * ((uint32_t)n / 2);
    g_esp = entry - 16;
    MEM32(entry - 20) = (uint32_t)n;
    MEM32(entry - 24) = b;
    MEM32(entry - 28) = RECOMP_RETADDR;
    g_esp = entry - 28;
    g_ecx = l;
    solve_l1t_effect(l, b, n);
    g_flag_k = FK_ADD;
    g_flag_a = entry - 24;
    g_flag_b = 8;
    g_flag_cf = 0;
    g_edi = edi;
    g_esi = esi;
    g_ebx = ebx;
    g_ebp = ebp;
    g_esp = entry + 4;
}

/* 0x005B21D0 takes a, d and n on the stack. It keeps six floats of its loop in
 * the 0x1c bytes it reserves, calls the head solves with the return address
 * below its saved registers, and leaves what those wrote. The frames of the
 * calls are laid out below the saved ebp: the pair solve (0x005B20E0) has 0x18
 * bytes of scratch under its return address, the single solve (0x005B2080)
 * 8. */
void __wrap_sub_005B21D0(void)
{
    const uint32_t entry = g_esp, a = MEM32(entry + 4), d = MEM32(entry + 8);
    const int32_t n = (int32_t)MEM32(entry + 12);
    const uint32_t ebx = g_ebx, esi = g_esi, edi = g_edi, ebp = g_ebp;
    Fo2LdltTrace trace;
    memset(&trace, 0, sizeof trace);
    fo2_ldlt_factor(floats(a), floats(d), n, &trace);

    MEM32(entry - 0x20) = edi;
    if (n >= 1) {
        MEM32(entry - 0x24) = esi;
        MEM32(entry - 4) = (uint32_t)(n - 2);
        if (n >= 2) {
            MEM32(entry - 0x28) = ebx;
            MEM32(entry - 0x2c) = ebp;
            MEM32(entry - 0x30) = RECOMP_RETADDR;
            for (unsigned k = 0; k < 6; ++k)
                if (trace.pair_written >> k & 1)
                    MEM32(entry - 0x48 + 4 * k) = trace.pair[k];
        }
        for (unsigned k = 0; k < 6; ++k)
            if (trace.loop_written >> k & 1)
                MEM32(entry - 0x1c + 4 * k) = trace.loop[k];
        if (n & 1) {
            MEM32(entry - 0x28) = RECOMP_RETADDR;
            for (unsigned k = 0; k < 2; ++k)
                if (trace.single_written >> k & 1)
                    MEM32(entry - 0x30 + 4 * k) = trace.single[k];
        }
    }
    g_eax = (uint32_t)n;
    g_ecx = a;
    if (n >= 1 && (n & 1)) {
        const uint32_t row = a + 32u * (uint32_t)(n - 1);
        g_eax = row + 4u * (uint32_t)(n - 1);
        g_ecx = n == 1 ? a : 0;
        g_edx = n == 1 ? 0 : d - row;
    } else if (n >= 1) {
        g_edx = d + 4u * (uint32_t)(n - 2);
    }
    g_flag_k = FK_ADD;
    g_flag_a = entry - 0x1c;
    g_flag_b = 0x1c;
    g_flag_cf = 0;
    g_ebx = ebx;
    g_esi = esi;
    g_edi = edi;
    g_ebp = ebp;
    g_esp = entry + 4;
}
