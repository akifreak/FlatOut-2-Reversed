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

/* The row removal calls two lifted routines: the rank one update of the factor
 * (0x005B1A00, cdecl, five arguments) and the CRT's move of memory
 * (0x005FFC40). Both are called with the registers the game holds there,
 * since the callees save some of them on the stack. */
extern void sub_005B1A00(void);
extern void sub_005FFC40(void);

typedef struct {
    uint32_t entry, lcp, r, ebx_at_update, edi_at_update, esi_end, edi_end;
    unsigned moves;
} RemoveCall;

static void remove_add_term(void *context, uint32_t l, uint32_t d, uint32_t a, int32_t n, uint32_t work)
{
    RemoveCall *call = context;
    const uint32_t sp = call->entry - 0x34;
    MEM32(sp - 4) = work;
    MEM32(sp - 8) = (uint32_t)n;
    MEM32(sp - 12) = a;
    MEM32(sp - 16) = d;
    MEM32(sp - 20) = l;
    MEM32(sp - 24) = RECOMP_RETADDR;
    g_esp = sp - 24;
    g_esi = call->lcp;
    g_ebp = call->entry - 4;
    g_ebx = call->ebx_at_update;
    g_edi = call->edi_at_update;
    sub_005B1A00();
    g_ecx = call->r;
    g_flag_k = FK_ADD;
    g_flag_a = sp - 20;
    g_flag_b = 0x14;
    g_flag_cf = 0;
    g_esp = sp;
}

static void remove_move(void *context, uint32_t to, uint32_t from, uint32_t bytes)
{
    RemoveCall *call = context;
    const uint32_t sp = call->entry - 0x34, lcp = call->lcp;
    const uint32_t d = MEM32(lcp + FO2_LCP_D), l = MEM32(lcp + FO2_LCP_L);
    MEM32(sp - 4) = bytes;
    MEM32(sp - 8) = from;
    MEM32(sp - 12) = to;
    MEM32(sp - 16) = RECOMP_RETADDR;
    g_esp = sp - 16;
    g_esi = lcp;
    g_ebp = call->entry - 4;
    g_ebx = from;
    g_edi = to;
    g_edx = bytes;
    if (to == d + 4u * call->r) {
        /* the last move, of d: the registers the loops of the block left */
        g_eax = to;
        g_ecx = from;
        g_edx = call->r;
        g_ebx = bytes;
        g_esi = call->esi_end;
        g_edi = call->edi_end;
    } else {
        g_eax = call->moves ? call->r - call->moves : l;
        if (!call->moves)
            g_ecx = call->r;
        ++call->moves;
    }
    sub_005FFC40();
    g_flag_k = FK_ADD;
    g_flag_a = sp - 12;
    g_flag_b = 12;
    g_flag_cf = 0;
    g_esp = sp;
}

/* 0x00575420 takes the object and r on the stack and pops them (ret 8). Its
 * frame is 0x24 bytes of locals below the saved ebp. */
void __wrap_sub_00575420(void)
{
    const uint32_t entry = g_esp, lcp = MEM32(entry + 4);
    const int32_t r = (int32_t)MEM32(entry + 8);
    const uint32_t ebx = g_ebx, esi = g_esi, edi = g_edi, ebp = g_ebp;
    const int32_t n = (int32_t)MEM32(lcp + FO2_LCP_NC);
    MEM32(entry - 4) = ebp;
    MEM32(entry - 8) = (uint32_t)n;
    MEM32(entry - 0x18) = (uint32_t)(n - 1);
    MEM32(entry - 0x2c) = esi;
    if (r == n - 1) {
        g_eax = (uint32_t)r;
        g_ecx = (uint32_t)(n - 1);
        g_edx = (uint32_t)n;
        flags_cmp((uint32_t)r, (uint32_t)(n - 1));
        g_esp = entry + 12;
        return;
    }
    MEM32(entry - 0x30) = ebx;
    MEM32(entry - 0x34) = edi;
    const uint32_t a = MEM32(lcp + FO2_LCP_A), l = MEM32(lcp + FO2_LCP_L);
    const uint32_t c = MEM32(lcp + FO2_LCP_C), work = MEM32(lcp + FO2_LDLT_WORK);
    RemoveCall call = {entry, lcp, (uint32_t)r, 0, 0, 0, 0, 0};
    if (r == 0) {
        const uint32_t first = MEM32(c), last = MEM32(c + 4u * (uint32_t)(n - 1));
        if (n < 4 || n % 4) {
            const uint32_t low = first < last ? first : last, high = first < last ? last : first;
            call.ebx_at_update = first;
            call.edi_at_update = low + 8 * high;
        } else {
            call.ebx_at_update = a;
            call.edi_at_update = (uint32_t)n;
        }
    } else {
        call.ebx_at_update = 4u * (uint32_t)r;
        call.edi_at_update = work;
    }
    /* the registers after the moves inside the block: its rows are 0x20 apart */
    const uint32_t m = (uint32_t)(n - r - 1);
    call.esi_end = l + 36u * (uint32_t)r + 36u * m;
    call.edi_end = call.esi_end - 32;
    Fo2LdltRemoveTrace trace = {0};
    const Fo2LdltHooks hooks = {remove_add_term, remove_move, &call};
    fo2_ldlt_remove_row((unsigned char *)ADDR(0), lcp, r, &hooks, &trace);

    /* The locals that are left: some are counters that run down to zero. */
    if (r == 0) {
        if (n >= 4) {
            MEM32(entry - 0xc) = c + 12 + 16u * (uint32_t)(n / 4);
            MEM32(entry - 0x14) = 0;
            MEM32(entry - 0x1c) = 4u * (uint32_t)(n / 4);
        }
    } else {
        MEM32(entry - 0x1c) = l + 32u * (uint32_t)n;
        MEM32(entry - 0xc) = (uint32_t)(n - r);
        MEM32(entry - 0x10) = trace.last_dot;
        MEM32(entry - 0x14) = 4u * (uint32_t)n;
        MEM32(entry - 0x24) = work;
    }
    MEM32(entry - 0x20) = 0;
    if (r > 0)
        MEM32(entry - 0x28) = 4u * (uint32_t)r;  /* r = 0 skips the rows above */
    g_flag_k = FK_ADD;
    g_flag_a = entry - 0x40;
    g_flag_b = 12;
    g_flag_cf = 0;
    g_ebx = ebx;
    g_esi = esi;
    g_edi = edi;
    g_ebp = ebp;
    g_esp = entry + 12;
}
