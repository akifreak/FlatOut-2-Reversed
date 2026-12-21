/* The helpers of the LCP solver. The object comes in a register or on the
 * stack, the indices in eax and ecx. Their lifted code keeps counters and
 * temporaries in the stack slots of the arguments; the adapters leave the same
 * values there. */
#include "recomp_types.h"
#include "physics/lcp.h"
#include <stdbool.h>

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
