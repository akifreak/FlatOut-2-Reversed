/* The helpers of the LCP solver. The object comes in a register or on the
 * stack, the indices in eax and ecx. Their lifted code keeps counters and
 * temporaries in the stack slots of the arguments; the adapters leave the same
 * values there. */
#include "recomp_types.h"
#include "physics/lcp.h"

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
