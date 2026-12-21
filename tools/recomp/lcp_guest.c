/* The helpers of the LCP solver. The object comes in a register or on the
 * stack, the indices in eax and ecx. Their lifted code keeps counters and
 * temporaries in the stack slots of the arguments; the adapters leave the same
 * values there. */
#include "recomp_types.h"
#include "physics/lcp.h"
#include <stdbool.h>
#include <string.h>

extern void __wrap_sub_005739C0(void);

static unsigned char *guest_base(void)
{
    return (unsigned char *)ADDR(0);
}

/* The entry at row, column of a matrix with rows of 32 bytes. */
static uint32_t entry_at(uint32_t matrix, int32_t row, int32_t column)
{
    return matrix + 32u * (uint32_t)row + 4u * (uint32_t)column;
}

static void flags_cmp(uint32_t a, uint32_t b)
{
    g_flag_k = FK_CMP;
    g_flag_a = a;
    g_flag_b = b;
    g_flag_cf = a < b;
}

static void flags_dec(uint32_t before)
{
    g_flag_k = FK_DEC;
    g_flag_a = before;
    g_flag_b = 1;
    g_flag_cf = 0;
}

/* 0x005739C0 takes the object on the stack and the two indices in ecx and eax.
 * It saves ecx, esi, ebx and edi, and for the general case ebp too, and then
 * uses the slot of its argument as a counter or temporary. */
void __wrap_sub_005739C0(void)
{
    const uint32_t entry = g_esp, lcp = MEM32(entry + 4);
    const int32_t first = (int32_t)g_ecx, second = (int32_t)g_eax;
    MEM32(entry - 4) = g_ecx;
    MEM32(entry - 8) = g_esi;
    g_esp = entry + 8;
    if (first == second) {
        flags_cmp(g_ecx, g_eax);
        return;
    }
    MEM32(entry - 12) = g_ebx;
    MEM32(entry - 16) = g_edi;
    const uint32_t matrix = MEM32(lcp + FO2_LCP_A);
    const uint32_t kept = MEM32(MEM32(lcp + FO2_LCP_P) + 4u * (uint32_t)first);
    if (second < 3) {
        flags_dec(((uint32_t)first | (uint32_t)second) == 3 ? 2 : 1);
    } else {
        MEM32(entry - 20) = g_ebp;
        const int32_t n = (int32_t)MEM32(lcp + FO2_LCP_N);
        uint32_t slot = MEM32(entry + 4);
        if (first > 0)
            slot = 0;
        if (first + 1 < second)
            slot = MEM32(entry_at(matrix, second, second - 1));
        if (second + 1 < n) {
            slot = 0;
            g_ecx = entry_at(matrix, second + 1, second);
            MEM32(entry - 4) = g_ecx;
            flags_dec(1);
        } else {
            flags_cmp((uint32_t)second + 1, (uint32_t)n);
        }
        MEM32(entry + 4) = slot;
    }
    fo2_lcp_swap(guest_base(), lcp, first, second);
    g_edx = kept;
}

/* What the game holds in its registers when it calls the swap, and where its
 * stack ends at that point. The swap saves and leaves the registers, but its
 * stack slots show them. */
typedef struct {
    uint32_t sp, ebx, esi, edi, edx, ebp;
    bool keep_edx; /* the caller left edx as an earlier call returned it */
} SwapCall;

static void hook_swap(void *context, uint32_t lcp, int32_t first, int32_t second)
{
    const SwapCall *call = context;
    MEM32(call->sp - 4) = lcp;
    MEM32(call->sp - 8) = RECOMP_RETADDR;
    g_esp = call->sp - 8;
    g_ebx = call->ebx;
    g_esi = call->esi;
    g_edi = call->edi;
    if (!call->keep_edx)
        g_edx = call->edx;
    g_ebp = call->ebp;
    g_ecx = (uint32_t)first;
    g_eax = (uint32_t)second;
    __wrap_sub_005739C0();
    g_esp = call->sp;
}

/* 0x00573B80 takes the object on the stack and the index in eax. It adds the
 * sum of the row with 0 to 2 terms in special cases, in other registers. */
void __wrap_sub_00573B80(void)
{
    const uint32_t entry = g_esp, lcp = MEM32(entry + 4), index = g_eax;
    const uint32_t ebx = g_ebx, esi = g_esi, edi = g_edi;
    const uint32_t nc = MEM32(lcp + FO2_LCP_NC);
    MEM32(entry - 4) = ebx;
    MEM32(entry - 8) = esi;
    MEM32(entry - 12) = edi;
    MEM32(entry - 16) = lcp;
    SwapCall call = {entry - 12, lcp, esi, edi, MEM32(lcp + FO2_LCP_D), g_ebp, false};
    if (nc == 1) {
        call.esi = MEM32(lcp + FO2_LCP_A);
        call.edi = MEM32(lcp + FO2_LCP_DELL);
        call.edx = 9 * index;
    } else if (nc == 2) {
        call.esi = 9 * index;
        call.edi = MEM32(lcp + FO2_LCP_A);
        call.edx = MEM32(lcp + FO2_LCP_DELL);
    } else if (nc >= 3) {
        call.esi = MEM32(lcp + FO2_LCP_ELL) + 4 * nc;
        call.edi = MEM32(lcp + FO2_LCP_L) + 32 * nc + 4 * nc;
    }
    const Fo2LcpHooks hooks = {0, 0, 0, hook_swap, &call};
    fo2_lcp_add_to_c(guest_base(), lcp, (int32_t)index, &hooks);
    g_eax = nc + 1;
    g_ecx = MEM32(lcp + FO2_LCP_C);
    g_flag_k = FK_INC;
    g_flag_a = nc;
    g_flag_b = 1;
    g_ebx = ebx;
    g_esi = esi;
    g_edi = edi;
    g_esp = entry + 8;
}

/* The forward substitution of the lifted game code, called as it does with
 * the arguments on the stack, in the registers the caller holds at that
 * point. */
extern void sub_005B1EA0(void);

typedef struct {
    uint32_t sp, esi, ebx, ebp, edi, edx;
} SolveCall;

static void hook_solve_l1(void *context, uint32_t l, uint32_t b, int32_t n)
{
    const SolveCall *call = context;
    MEM32(call->sp - 4) = (uint32_t)n;
    MEM32(call->sp - 8) = b;
    MEM32(call->sp - 12) = l;
    MEM32(call->sp - 16) = RECOMP_RETADDR;
    g_esp = call->sp - 16;
    g_eax = b;
    g_ecx = l;
    g_edx = call->edx;
    g_ebx = call->ebx;
    g_ebp = call->ebp;
    g_esi = call->esi;
    g_edi = call->edi;
    sub_005B1EA0();
    g_esp = call->sp;
}

static void flags_test(uint32_t value)
{
    g_flag_k = FK_TEST;
    g_flag_a = g_flag_b = value;
    g_flag_cf = 0;
}

/* 0x00573F50 takes the object in ecx and the index in eax. It builds a frame
 * with ebp and keeps its sizes and pointers in it. */
void __wrap_sub_00573F50(void)
{
    const uint32_t entry = g_esp, lcp = g_ecx, index = g_eax;
    const uint32_t ebp = g_ebp, esi = g_esi, ebx = g_ebx, edi = g_edi;
    const int32_t nc = (int32_t)MEM32(lcp + FO2_LCP_NC);
    const uint32_t frame = entry - 4;
    MEM32(frame) = ebp;
    MEM32(entry - 24) = esi;
    g_esp = entry + 4;
    if (nc <= 0) {
        flags_test((uint32_t)nc);
        g_ecx = (uint32_t)nc;
        return;
    }
    MEM32(entry - 28) = ebx;
    MEM32(entry - 32) = edi;
    const uint32_t row = MEM32(lcp + FO2_LCP_A) + 32 * index;
    const uint32_t dell = MEM32(lcp + FO2_LCP_DELL), d = MEM32(lcp + FO2_LCP_D),
                   ell = MEM32(lcp + FO2_LCP_ELL);
    const int32_t nub = (int32_t)MEM32(lcp + FO2_LCP_NUB);
    SolveCall call = {entry - 32, lcp, row, frame,
                      nub < nc ? MEM32(lcp + FO2_LCP_C) - dell : (nub > 0 ? 0 : edi), 0};
    const Fo2LcpHooks hooks = {hook_solve_l1, 0, 0, 0, &call};
    fo2_lcp_solve_row(guest_base(), lcp, (int32_t)index, &hooks);
    MEM32(entry - 8) = ell;
    MEM32(entry - 12) = d;
    MEM32(entry - 16) = dell;
    MEM32(entry - 20) = (uint32_t)nc;
    /* The loop takes two entries at a time and leaves ecx at -2 or -1. */
    g_ecx = (uint32_t)nc - 2 * (uint32_t)(nc / 2) - 2;
    g_flag_k = FK_CMP;
    g_flag_a = g_ecx;
    g_flag_b = 0xfffffffeu;
    g_flag_cf = 0;
    g_eax = dell;
    g_edx = ell;
    g_ebx = ebx;
    g_esi = esi;
    g_edi = edi;
    g_ebp = ebp;
    g_esp = entry + 4;
}

/* Both calls of 0x00573C90 and 0x00573EB0 find the registers in different states. */
typedef struct {
    SolveCall solve;
    SwapCall swap;
} MoveCall;

static void move_solve_l1(void *context, uint32_t l, uint32_t b, int32_t n)
{
    hook_solve_l1(&((MoveCall *)context)->solve, l, b, n);
}

static void move_swap(void *context, uint32_t lcp, int32_t first, int32_t second)
{
    hook_swap(&((MoveCall *)context)->swap, lcp, first, second);
}

/* 0x00573C90 takes the object in esi and the index on the stack. It makes
 * room for 0x1C bytes of locals below the return address before it saves
 * ebx, ebp and edi. The locals hold the offsets between the arrays for its
 * loop of four entries. */
void __wrap_sub_00573C90(void)
{
    const uint32_t entry = g_esp, lcp = g_esi, index = MEM32(entry + 4);
    const uint32_t ebx = g_ebx, ebp = g_ebp, edi = g_edi;
    const int32_t nc = (int32_t)MEM32(lcp + FO2_LCP_NC);
    const uint32_t nn = MEM32(lcp + FO2_LCP_NN);
    const uint32_t locals = entry - 0x1c;
    MoveCall call = {{locals - 12, lcp, ebx, ebp, edi, 0}, {locals, ebx, lcp, edi, MEM32(lcp + FO2_LCP_D), ebp, false}};
    if (nc > 0) {
        MEM32(locals - 4) = ebx;
        MEM32(locals - 8) = ebp;
        MEM32(locals - 12) = edi;
        const uint32_t dell = MEM32(lcp + FO2_LCP_DELL), ell = MEM32(lcp + FO2_LCP_ELL),
                       d = MEM32(lcp + FO2_LCP_D), c = MEM32(lcp + FO2_LCP_C);
        const uint32_t target = MEM32(lcp + FO2_LCP_L) + 32 * (uint32_t)nc;
        const int32_t nub = (int32_t)MEM32(lcp + FO2_LCP_NUB);
        const uint32_t a_row = MEM32(lcp + FO2_LCP_A) + 32 * index;
        call.solve.ebp = (uint32_t)nc;
        call.solve.edi = (uint32_t)nub;
        if (nub < nc) {
            call.solve.ebx = c - dell;
            call.solve.edi = MEM32(a_row + 4 * MEM32(c + 4 * (uint32_t)(nc - 1)));
        } else if (nub > 0) {
            call.solve.ebx = 0;
        }
        /* The locals, in the order the game stores them; the last values count. */
        const uint32_t blocks = nc >= 4 ? ((uint32_t)nc - 4) / 4 + 1 : 0;
        MEM32(entry - 4) = target;
        MEM32(entry - 0x18) = 4 * blocks;
        if (blocks) {
            MEM32(entry - 0x1c) = d + 0x10 * blocks;
            MEM32(entry - 0x10) = d - ell;
            MEM32(entry - 0xc) = target - ell;
            MEM32(entry - 0x14) = dell - ell;
            MEM32(entry - 8) = target - dell;
        }
    }
    const Fo2LcpHooks hooks = {move_solve_l1, 0, 0, move_swap, &call};
    fo2_lcp_move_to_c(guest_base(), lcp, (int32_t)index, &hooks);
    g_eax = (uint32_t)nc + 1;
    g_ecx = nn - 1;
    g_flag_k = FK_ADD;
    g_flag_a = locals;
    g_flag_b = 0x1c;
    g_flag_cf = 0;
    g_ebx = ebx;
    g_ebp = ebp;
    g_edi = edi;
    g_esi = lcp;
    g_esp = entry + 8;
}

/* The removal of a row from the factor and the move of memory are lifted game
 * code as well. */
extern void sub_00575420(void);
extern void sub_005FFC40(void);

typedef struct {
    uint32_t entry, lcp, index, ebp, ebx;
    SwapCall swap;
} DropCall;

static void drop_remove(void *context, uint32_t lcp, int32_t position)
{
    const DropCall *call = context;
    const uint32_t sp = call->entry - 8;
    const uint32_t c = MEM32(lcp + FO2_LCP_C);
    MEM32(sp - 4) = (uint32_t)position;
    MEM32(sp - 8) = lcp;
    MEM32(sp - 12) = RECOMP_RETADDR;
    g_esp = sp - 12;
    g_eax = c + 4 * (uint32_t)position;
    g_ecx = call->index;
    g_ebx = call->ebx;
    g_esi = lcp;
    g_edi = (uint32_t)position;
    g_ebp = call->ebp;
    sub_00575420();
    g_esp = sp;
    /* ebp is saved at the same slot that held the position */
    MEM32(sp - 4) = call->ebp;
    g_edx = c;
}

static void drop_move(void *context, uint32_t to, uint32_t from, uint32_t bytes)
{
    const DropCall *call = context;
    const uint32_t sp = call->entry - 12;
    const uint32_t lcp = call->lcp;
    const uint32_t nc = MEM32(lcp + FO2_LCP_NC), c = MEM32(lcp + FO2_LCP_C);
    const uint32_t position = (to - c) / 4;
    MEM32(sp - 4) = bytes;
    MEM32(sp - 8) = from;
    MEM32(sp - 12) = to;
    MEM32(sp - 16) = RECOMP_RETADDR;
    g_esp = sp - 16;
    g_eax = nc - position;
    g_ecx = to;
    g_edx = bytes;
    g_ebx = call->ebx;
    g_esi = lcp;
    g_edi = position;
    g_ebp = nc - 1;
    sub_005FFC40();
    g_esp = sp;
}

static void drop_swap(void *context, uint32_t lcp, int32_t first, int32_t second)
{
    hook_swap(&((DropCall *)context)->swap, lcp, first, second);
}

/* 0x00573EB0 takes the object in esi and the index on the stack. Its frame is
 * the two registers it saves; the calls it makes put their arguments below. */
void __wrap_sub_00573EB0(void)
{
    const uint32_t entry = g_esp, lcp = g_esi, index = MEM32(entry + 4);
    const uint32_t ebx = g_ebx, edi = g_edi, ebp = g_ebp, edx = g_edx;
    const int32_t nc = (int32_t)MEM32(lcp + FO2_LCP_NC);
    const uint32_t nn = MEM32(lcp + FO2_LCP_NN), c = MEM32(lcp + FO2_LCP_C);
    MEM32(entry - 4) = ebx;
    MEM32(entry - 8) = edi;
    int32_t position = 0;
    while (position < nc && MEM32(c + 4 * (uint32_t)position) != index)
        ++position;
    const bool found = position < nc;
    DropCall call = {entry, lcp, index, ebp, (uint32_t)nc,
                     {entry - 8, (uint32_t)nc, lcp, found ? (uint32_t)position : (uint32_t)(nc > 0 ? nc : 0), 0,
                      ebp, true}};
    /* edx holds the count after the first comparison that failed. */
    g_edx = (nc > 0 && !(found && position == 0)) ? (uint32_t)nc : edx;
    const Fo2LcpHooks hooks = {0, drop_remove, drop_move, drop_swap, &call};
    fo2_lcp_move_to_n(guest_base(), lcp, (int32_t)index, &hooks);
    g_eax = nn + 1;
    g_ecx = (uint32_t)nc - 1;
    g_flag_k = FK_INC;
    g_flag_a = nn;
    g_flag_b = 1;
    g_ebx = ebx;
    g_edi = edi;
    g_esi = lcp;
    g_ebp = ebp;
    g_esp = entry + 8;
}

/* 0x00574030, the direction of one step: the object in eax, the array of
 * unknowns, the index and the direction on the stack (ret 0xc). Its frame has
 * 0x38 bytes of locals, which hold offsets between arrays and counters, and
 * its three arguments' slots serve as counters too. The two substitutions are
 * lifted game code, called as the game calls them. */
extern void __wrap_sub_00574030(void);
extern void sub_005B1F40(void);

typedef struct {
    uint32_t sp, esi, ebx, ebp, edi, edx, ecx, after_scale;
} StepCall;

static void hook_step_solve(void *context, uint32_t l, uint32_t b, int32_t n, bool transposed)
{
    const StepCall *call = context;
    MEM32(call->sp - 4) = (uint32_t)n;
    MEM32(call->sp - 8) = b;
    g_ebx = call->ebx;
    g_ebp = call->ebp;
    g_esi = call->esi;
    g_edi = call->edi;
    g_edx = call->edx;
    if (transposed) {
        MEM32(call->sp - 12) = RECOMP_RETADDR;
        g_esp = call->sp - 12;
        g_ecx = l;
        sub_005B1F40();
    } else {
        MEM32(call->sp - 12) = l;
        MEM32(call->sp - 16) = RECOMP_RETADDR;
        g_esp = call->sp - 16;
        g_eax = l;
        g_ecx = call->ecx;
        sub_005B1EA0();
    }
    g_esp = call->sp;
}

static void step_solve_l1(void *context, uint32_t l, uint32_t b, int32_t n)
{
    hook_step_solve(context, l, b, n, false);
}

static void step_solve_l1t(void *context, uint32_t l, uint32_t b, int32_t n)
{
    StepCall *call = context;
    /* Between the calls the game keeps the offset between two arrays in ebx
     * (the scaling loop's last remainder) or the first array's address. */
    call->ebx = call->after_scale;
    hook_step_solve(call, l, b, n, true);
}

static uint32_t float_bits(float value)
{
    uint32_t bits;
    memcpy(&bits, &value, 4);
    return bits;
}

static void flags_set(unsigned kind, uint32_t a, uint32_t b, uint32_t cf)
{
    g_flag_k = kind;
    g_flag_a = a;
    g_flag_b = b;
    g_flag_cf = cf;
}

void __wrap_sub_00574030(void)
{
    const uint32_t entry = g_esp, lcp = g_eax;
    const uint32_t x = MEM32(entry + 4), i = MEM32(entry + 8);
    const int32_t dir = (int32_t)MEM32(entry + 12);
    const uint32_t ebp = g_ebp, ebx = g_ebx, esi = g_esi, edi = g_edi;
    const uint32_t nc = MEM32(lcp + FO2_LCP_NC), nn = MEM32(lcp + FO2_LCP_NN),
                   nub = MEM32(lcp + FO2_LCP_NUB);
    const uint32_t a = MEM32(lcp + FO2_LCP_A), out = MEM32(lcp + FO2_LCP_OUT),
                   q = MEM32(lcp + FO2_LCP_Q), c = MEM32(lcp + FO2_LCP_C),
                   dell = MEM32(lcp + FO2_LCP_DELL), ell = MEM32(lcp + FO2_LCP_ELL),
                   d = MEM32(lcp + FO2_LCP_D), tmp = MEM32(lcp + FO2_LCP_TMP);
    const uint32_t frame = entry - 4;
#define LOCAL(k) MEM32(frame - (k))
#define ARG(k) MEM32(frame + (k))
    const uint32_t row = i << 5, ai = a + row, slot = ai + 4 * nc;
    const bool positive = dir > 0;
    MEM32(frame) = ebp;
    MEM32(entry - 0x40) = ebx;
    MEM32(entry - 0x44) = esi;
    MEM32(entry - 0x48) = edi;
    LOCAL(8) = row;
    LOCAL(0x38) = a;
    uint32_t eax, ecx, edx;
    StepCall call = {entry - 0x48, lcp, 0, frame, nc, 0, ai, dell};
    const Fo2LcpStepHooks hooks = {step_solve_l1, step_solve_l1t, &call};
    const uint32_t groups = nn >= 4 ? (nn - 4) / 4 + 1 : 0;
    if (nc == 0) {
        LOCAL(4) = out;
        fo2_lcp_direction(guest_base(), lcp, x, (int32_t)i, dir, &hooks);
        eax = 9 * i;
        ecx = MEM32(a + 36 * i) ^ (positive ? 0 : 0x80000000u);
        edx = i;
        if (positive) {
            if ((int32_t)nn > 0)
                flags_set(FK_DEC, 1, 1, 0);
            else
                flags_set(FK_TEST, nn, nn, 0);
        } else {
            flags_set(FK_TEST, ecx, ecx, 0);
        }
    } else if (nc == 1 || nc == 2) {
        const uint32_t pair_out = out + 4 * nc;
        LOCAL(4) = out;
        LOCAL(0x1c) = slot;
        if (nc == 2)
            LOCAL(0x20) = pair_out;
        fo2_lcp_direction(guest_base(), lcp, x, (int32_t)i, dir, &hooks);
        const bool remainder = 4 * groups < nn;
        if (nc == 1 && positive) {
            LOCAL(0x24) = nn;
            ARG(0x10) = 0;
            if (nn >= 4) {
                LOCAL(0x20) = slot - pair_out;
                LOCAL(0x18) = 0;
                ARG(8) = slot + 0xc + 0x10 * groups;
                ARG(0x10) = 4 * groups;
            }
        } else if (nc == 1) {
            ARG(8) = 0;
            ARG(0x10) = nn;
            if (nn >= 4) {
                LOCAL(0x20) = slot - pair_out;
                LOCAL(0x24) = 0;
                ARG(8) = 4 * groups;
            }
        } else if (positive) {
            ARG(8) = 0;
            LOCAL(0x14) = nn;
            if (nn >= 4) {
                LOCAL(0x18) = 0;
                ARG(0x10) = slot + 0xc + 0x10 * groups;
                ARG(8) = 4 * groups;
                LOCAL(0x24) = slot - pair_out;
            }
        } else {
            ARG(8) = 0;
            LOCAL(0x18) = nn;
            if (nn >= 4) {
                ARG(0x10) = 0;
                ARG(8) = 4 * groups;
                LOCAL(0x24) = slot - pair_out;
            }
        }
        if (remainder)
            flags_set(FK_DEC, 1, 1, 0);
        else
            flags_set(FK_CMP, 4 * groups, nn, 0);
        eax = out;
        ecx = i;
        edx = (nc == 2 && positive) ? row : 9 * i;
    } else {
        LOCAL(4) = nc;
        LOCAL(0x14) = ell;
        LOCAL(0xc) = d;
        LOCAL(0x18) = nn;
        LOCAL(0x38) = dell;
        const uint32_t pivot = nc >= 4 ? 4 * ((nc - 4) / 4 + 1) : 0;
        call.ebx = dell;
        call.edx = nub >= nc ? nub : 0;
        LOCAL(0x24) = c;
        if (nub > 0) {
            LOCAL(0x1c) = ai - dell;
            LOCAL(0x20) = 0;
        }
        if (nub < nc) {
            LOCAL(0x1c) = dell + 4 * nub;
            LOCAL(0x10) = c - dell;
            LOCAL(0x20) = 0;
        }
        LOCAL(0x10) = 0;
        if (nc >= 4) {
            LOCAL(0x28) = d - dell;
            LOCAL(0x1c) = ell - dell;
            LOCAL(0x20) = tmp - dell;
            LOCAL(0x2c) = d - ell;
            LOCAL(0x30) = tmp - ell;
            LOCAL(0x34) = d - tmp;
            LOCAL(0x10) = pivot;
        }
        if (pivot < nc) {
            LOCAL(0x1c) = ell - dell;
            LOCAL(0x20) = tmp - dell;
            call.after_scale = tmp - dell;
        }
        fo2_lcp_direction(guest_base(), lcp, x, (int32_t)i, dir, &hooks);
        LOCAL(0x1c) = slot;
        LOCAL(0x20) = out + 4 * nc;
        LOCAL(0x24) = 0;
        ARG(0x10) = tmp - c;
        if (nn > 0) {
            LOCAL(0x20) = 0;
            LOCAL(0x34) = a + 32 * (nc + nn - 1);
            /* the last bounded index's sum is left in the slot */
            const float last = fo2_lcp_dot(guest_base(), a + 32 * (nc + nn - 1), q, (int32_t)nc);
            LOCAL(0x24) = float_bits(last);
        }
        const float own = fo2_lcp_dot(guest_base(), ai, q, (int32_t)nc);
        ARG(8) = float_bits(own);
        LOCAL(0x38) = ai;
        ARG(0x10) = q;
        eax = i;
        ecx = a;
        edx = out;
        flags_set(FK_CMP, 2, 2, 0);
    }
    g_eax = eax;
    g_ecx = ecx;
    g_edx = edx;
    g_ebx = ebx;
    g_esi = esi;
    g_edi = edi;
    g_ebp = ebp;
    g_esp = entry + 16;
#undef LOCAL
#undef ARG
}

/* ---- 0x00574A50: the solver ----
 *
 * The solver takes eleven words on the stack (ret 0x2c). Its frame: ebp is
 * entry - 4, 0x40 bytes of locals, then ebx, esi and edi are saved, so the
 * body runs with esp at entry - 0x50 and the calls push their arguments below
 * that. The arguments' slots and the locals serve as counters and temporaries
 * (the slot of the row count holds the index, the one of the right-hand side
 * the reason the step ended, and so on). The solver reaches the helpers above
 * through hooks that give each one the registers and the stack the game does;
 * the slots are written when it is over, from what the events reported. All
 * names below are offsets from the entry stack pointer E: [ebp + k] is
 * E - 4 + k. */
extern void sub_005B2010(void);
extern void sub_005B21D0(void);
extern void sub_005B1F40(void);
extern void sub_00573F50(void);
extern void sub_00573B80(void);
extern void sub_00573C90(void);
extern void sub_00573EB0(void);
extern void sub_00574030(void);
extern void __wrap_sub_00574A50(void);

typedef struct {
    uint32_t value;
    bool set;
} Slot;

typedef struct {
    uint32_t entry, sp, frame;
    uint32_t ebx, esi, edi, ebp; /* the registers at entry */
    Fo2LcpSolveArgs a;
    int32_t total, row_steps, step_row;
    bool stepped, scaled, after_row_solve;
    Fo2LcpStep last;
    Slot s30, s2c, s3c;          /* [ebp - 0x30], [ebp - 0x2c], [ebp - 0x3c] */
} LcpSolve;

static uint32_t lcp_diff(uint32_t a, uint32_t b)
{
    return a - b;
}

static void put_args(const LcpSolve *c, unsigned count, const uint32_t *words)
{
    for (unsigned i = 0; i < count; ++i)
        MEM32(c->sp - 4 * (count - i)) = words[i];
    MEM32(c->sp - 4 * count - 4) = RECOMP_RETADDR;
    g_esp = c->sp - 4 * count - 4;
    g_ebp = c->frame;
}

static void solve_factor(void *context, uint32_t a, uint32_t d, int32_t n)
{
    LcpSolve *c = context;
    const uint32_t words[3] = {a, d, (uint32_t)n};
    if (c->a.nub >= c->a.n) {
        g_eax = c->a.work + FO2_LCP_WORK_OUT;
        g_ecx = (uint32_t)n;
        g_edx = a;
        g_ebx = (uint32_t)n;
        g_esi = c->a.w;
        g_edi = c->a.x;
    } else {
        g_eax = d;
        g_ecx = a;
        g_edx = 0;
        g_ebx = c->a.lcp;
        g_esi = (uint32_t)n;
        g_edi = c->a.x;
    }
    put_args(c, 3, words);
    sub_005B21D0();
    g_esp = c->sp;
}

static void solve_ldlt(void *context, uint32_t l, uint32_t d, uint32_t b, int32_t n)
{
    LcpSolve *c = context;
    const uint32_t words[4] = {l, d, b, (uint32_t)n};
    /* the game pops the arguments of both calls together afterwards, so the
     * second call's arguments lie below the first's */
    LcpSolve second = *c;
    second.sp = c->sp - 12;
    g_eax = l;
    g_ebx = b;
    g_esi = d;
    g_edi = c->a.x;
    put_args(&second, 4, words);
    sub_005B2010();
    g_esp = c->sp;
}

static void solve_l1(void *context, uint32_t l, uint32_t b, int32_t n)
{
    LcpSolve *c = context;
    const uint32_t words[3] = {l, b, (uint32_t)n};
    g_eax = (uint32_t)n;
    g_ecx = c->a.work + FO2_LCP_WORK_P;
    g_edx = l;
    g_ebx = c->a.lcp;
    g_esi = c->a.b + 4u * (uint32_t)n;
    g_edi = b;
    put_args(c, 3, words);
    sub_005B1EA0();
    g_esp = c->sp;
}

static void solve_l1t(void *context, uint32_t l, uint32_t b, int32_t n)
{
    LcpSolve *c = context;
    const uint32_t words[2] = {b, (uint32_t)n};
    g_eax = (uint32_t)n;
    g_ecx = l;
    g_edx = c->a.work + FO2_LCP_WORK_D;
    g_ebx = c->a.lcp;
    g_esi = 8u * (uint32_t)(n / 2);
    g_edi = b;
    put_args(c, 2, words);
    sub_005B1F40();
    g_esp = c->sp;
}

static uint32_t cells(const LcpSolve *c)
{
    return MEM32(c->a.lcp + FO2_LCP_NC) + MEM32(c->a.lcp + FO2_LCP_NN);
}

static void solve_row_hook(void *context, uint32_t lcp, int32_t i)
{
    LcpSolve *c = context;
    g_eax = (uint32_t)i;
    g_ecx = lcp;
    g_edx = lcp_diff(c->a.lo, c->a.w);
    g_ebx = lcp;
    g_esi = (uint32_t)i;
    g_edi = cells(c);
    put_args(c, 0, 0);
    sub_00573F50();
    g_esp = c->sp;
    c->after_row_solve = true;
}

static void add_to_c_hook(void *context, uint32_t lcp, int32_t i)
{
    LcpSolve *c = context;
    const uint32_t words[1] = {lcp};
    g_eax = (uint32_t)i;
    g_ebx = lcp;
    if (!c->after_row_solve) {
        g_ecx = lcp_diff(c->a.work + FO2_LCP_WORK_OUT, c->a.w);
        g_edx = 0;
        g_esi = c->a.w + 4u * (uint32_t)i;
        g_edi = (uint32_t)i;
    }
    c->after_row_solve = false;
    put_args(c, 1, words);
    sub_00573B80();
    g_esp = c->sp;
}

static void move_to_c_hook(void *context, uint32_t lcp, int32_t j)
{
    LcpSolve *c = context;
    const uint32_t words[1] = {(uint32_t)j};
    g_eax = (uint32_t)j;
    g_ecx = lcp_diff(c->a.work + FO2_LCP_WORK_OUT, c->a.w);
    g_edx = c->a.w;
    g_ebx = lcp;
    g_esi = lcp;
    g_edi = (uint32_t)c->last.row;
    put_args(c, 1, words);
    sub_00573C90();
    g_esp = c->sp;
}

static void move_to_n_hook(void *context, uint32_t lcp, int32_t j)
{
    LcpSolve *c = context;
    const uint32_t words[1] = {(uint32_t)j};
    g_eax = (uint32_t)j;
    g_ecx = c->a.x;
    g_edx = c->a.work + FO2_LCP_WORK_STATE;
    g_ebx = lcp;
    g_esi = lcp;
    g_edi = (uint32_t)c->last.row;
    put_args(c, 1, words);
    sub_00573EB0();
    g_esp = c->sp;
}

static void direction_hook(void *context, uint32_t lcp, uint32_t q, int32_t i, int32_t dir)
{
    LcpSolve *c = context;
    const uint32_t words[3] = {q, (uint32_t)i, (uint32_t)dir};
    ++c->total;
    c->row_steps = c->step_row == i ? c->row_steps + 1 : 1;
    c->step_row = i;
    g_eax = lcp;
    g_ecx = q;
    g_edx = (uint32_t)c->total;
    g_ebx = lcp;
    g_esi = c->a.w + 4u * (uint32_t)i;
    g_edi = (uint32_t)dir;
    put_args(c, 3, words);
    sub_00574030();
    g_esp = c->sp;
}

static void friction_hook(void *context, int32_t row)
{
    LcpSolve *c = context;
    (void)row;
    c->scaled = true;
}

static uint32_t float_bits_of(float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof bits);
    return bits;
}

/* What a step leaves in the three temporaries: the offsets that the loops
 * over the bounded and the clamped indices set up, and the distances they
 * rounded through floats. */
static void step_hook(void *context, const Fo2LcpStep *step)
{
    LcpSolve *c = context;
    const uint32_t lcp = c->a.lcp;
    const int32_t nc = (int32_t)MEM32(lcp + FO2_LCP_NC), nn = (int32_t)MEM32(lcp + FO2_LCP_NN),
                  nub = (int32_t)MEM32(lcp + FO2_LCP_NUB);
    c->last = *step;
    c->stepped = true;
    if (step->own_room_set)
        c->s30 = (Slot){float_bits_of(step->own_room), true};
    if (nn > 0) {
        c->s3c = (Slot){lcp_diff(c->a.hi, c->a.work + FO2_LCP_WORK_OUT), true};
        c->s30 = (Slot){lcp_diff(c->a.lo, c->a.hi), true};
        c->s2c = (Slot){0, true};
    }
    if (nub < nc) {
        c->s30 = (Slot){lcp_diff(c->a.x, c->a.hi), true};
        c->s2c = (Slot){lcp_diff(c->a.hi, c->a.work + FO2_LCP_WORK_Q), true};
        if (step->other_room_set)
            c->s3c = (Slot){float_bits_of(step->other_room), true};
    }
}

static void put_slot(uint32_t address, Slot slot)
{
    if (slot.set)
        MEM32(address) = slot.value;
}

/* Leave the slots and the registers as the game does when the solver returns. */
static void leave_solve(LcpSolve *c, bool ok)
{
    const uint32_t e = c->entry, f = c->frame, work = c->a.work;
    const int32_t n = c->a.n, nub = c->a.nub;
    MEM32(e - 4) = c->ebp;
    MEM32(e - 0x48) = c->ebx;
    MEM32(e - 0x4c) = c->esi;
    MEM32(e - 0x50) = c->edi;
    MEM32(f - 0x20) = work + FO2_LCP_WORK_D;
    MEM32(f - 4) = work + FO2_LCP_WORK_Q;
    MEM32(f - 0x40) = work + FO2_LCP_WORK_COPY;
    MEM32(f - 0xc) = work + FO2_LCP_WORK_STATE;
    MEM32(f - 0x14) = work + FO2_LCP_WORK_P;
    MEM8(f + 0xb) = ok ? 1 : 0;   /* the high byte of the first argument's slot */
    g_ebx = c->ebx;
    g_esi = c->esi;
    g_edi = c->edi;
    g_ebp = c->ebp;
    g_esp = e + 48;
    if (nub >= n) {
        g_eax = 1;
        g_ecx = MEM32(c->a.b + 0x18);
        g_edx = MEM32(c->a.b + 0x1c);
        flags_set(FK_TEST, 0, 0, 0);
        return;
    }
    const uint32_t out = work + FO2_LCP_WORK_OUT, perm = work + FO2_LCP_WORK_P;
    /* The row the loop stopped at: n, or the row that failed. */
    const int32_t stop = ok ? n : c->step_row;
    if (nub > 0)
        MEM32(f - 0x34) = lcp_diff(c->a.a, work);
    MEM32(f - 0x20) = lcp_diff(c->a.lo, c->a.w);
    MEM32(f - 0x1c) = lcp_diff(out, c->a.w);
    MEM32(f - 0x10) = lcp_diff(c->a.hi, c->a.w);
    MEM32(f - 0x38) = lcp_diff(c->a.findex, out);
    MEM32(f - 0x28) = (uint32_t)c->total;
    MEM32(f - 0x24) = c->a.a + 32u * (uint32_t)stop;
    MEM32(f + 0xc) = (uint32_t)stop;
    MEM32(f + 0x30) = c->a.w + 4u * (uint32_t)stop;
    if (c->stepped) {
        MEM32(f - 0x18) = (uint32_t)c->row_steps;
        MEM32(f - 0x34) = c->last.dir > 0 ? 0x3f800000u : 0xbf800000u;
        MEM32(f + 0x1c) = c->last.limit;
        MEM32(f - 8) = c->last.limit >= FO2_LCP_LIMIT_N_JOINS ? (uint32_t)c->last.index : 0;
        put_slot(f - 0x30, c->s30);
        put_slot(f - 0x2c, c->s2c);
        put_slot(f - 0x3c, c->s3c);
    }
    /* the high byte of the slot of nub is a flag: 0 at first, 1 once the bounds were scaled */
    MEM32(f + 0x10) = c->scaled ? (lcp_diff(c->a.findex, c->a.hi) & 0xffffffu) | 0x01000000u
                                : (uint32_t)nub & 0xffffffu;
    /* the unpermuting of x, in groups of four and a rest */
    MEM32(f + 0x28) = (uint32_t)n;
    if (n >= 4) {
        MEM32(f + 0x20) = lcp_diff(work + FO2_LCP_WORK_COPY, perm);
        MEM32(f + 0x18) = 0;
        MEM32(f + 0x10) = 4u * (uint32_t)(n / 4);
    }
    g_eax = (c->a.x & 0xffffff00u) | (ok ? 1u : 0u);
    if (n >= 4 && n % 4 == 0) {
        g_ecx = perm + 4 + 4u * (uint32_t)n;
        g_edx = work + FO2_LCP_WORK_COPY;
        flags_set(FK_CMP, (uint32_t)n, (uint32_t)n, 0);
    } else {
        g_ecx = perm + 4u * (uint32_t)n;
        g_edx = lcp_diff(work + FO2_LCP_WORK_COPY, perm);
        flags_set(FK_DEC, 1, 1, 0);
    }
}

void __wrap_sub_00574A50(void)
{
    const uint32_t entry = g_esp;
    LcpSolve call = {.entry = entry, .sp = entry - 0x50, .frame = entry - 4,
                      .ebx = g_ebx, .esi = g_esi, .edi = g_edi, .ebp = g_ebp, .step_row = -1,
                      .a = {MEM32(entry + 4), (int32_t)MEM32(entry + 8), (int32_t)MEM32(entry + 12),
                            MEM32(entry + 16), MEM32(entry + 20), MEM32(entry + 24), MEM32(entry + 28),
                            MEM32(entry + 32), MEM32(entry + 36), MEM32(entry + 40), MEM32(entry + 44)}};
    const Fo2LcpSolveHooks hooks = {solve_factor, solve_ldlt, solve_l1, solve_l1t, solve_row_hook,
                                    add_to_c_hook, move_to_c_hook, move_to_n_hook, direction_hook,
                                    friction_hook, step_hook, &call};
    const bool ok = fo2_lcp_solve(guest_base(), &call.a, &hooks);
    leave_solve(&call, ok);
}
