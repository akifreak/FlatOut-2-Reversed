#include "physics/lcp.h"

#include <string.h>

enum { ROW = 32 };  /* bytes between the rows of A and L */

static uint32_t word(const unsigned char *base, uint32_t address)
{
    uint32_t value;
    memcpy(&value, base + address, sizeof value);
    return value;
}

static void set_word(unsigned char *base, uint32_t address, uint32_t value)
{
    memcpy(base + address, &value, sizeof value);
}

static float real(const unsigned char *base, uint32_t address)
{
    float value;
    memcpy(&value, base + address, sizeof value);
    return value;
}

static void set_real(unsigned char *base, uint32_t address, float value)
{
    memcpy(base + address, &value, sizeof value);
}

static void exchange(unsigned char *base, uint32_t a, uint32_t b)
{
    const uint32_t first = word(base, a), second = word(base, b);
    set_word(base, a, second);
    set_word(base, b, first);
}

/* The entry at row, column of a matrix with rows of 32 bytes. */
static uint32_t at(uint32_t matrix, int32_t row, int32_t column)
{
    return matrix + ROW * (uint32_t)row + 4u * (uint32_t)column;
}

/* The diagonal entry of row i: the rows are 8 floats apart, so it is 9 floats
 * from the one before. */
static uint32_t diagonal(uint32_t matrix, int32_t i)
{
    return matrix + 36u * (uint32_t)i;
}

/* 0x005739C0 */
void fo2_lcp_swap(unsigned char *base, uint32_t lcp, int32_t first, int32_t second)
{
    if (first == second)
        return;
    const uint32_t a = word(base, lcp + FO2_LCP_A);
    if (second < 3) {
        /* The corner of three rows: the pair (0, 1), (0, 2) or (1, 2). */
        switch (first | second) {
        case 1:
            exchange(base, at(a, 0, 0), at(a, 1, 1));
            exchange(base, at(a, 2, 0), at(a, 2, 1));
            break;
        case 2:
            exchange(base, at(a, 1, 0), at(a, 2, 1));
            exchange(base, at(a, 0, 0), at(a, 2, 2));
            break;
        default:
            exchange(base, at(a, 1, 0), at(a, 2, 0));
            exchange(base, at(a, 1, 1), at(a, 2, 2));
            break;
        }
    } else {
        /* The row of the first index up to its diagonal against the row of the
         * second, ... */
        for (int32_t k = 0; k < first; ++k)
            exchange(base, at(a, first, k), at(a, second, k));
        /* ... the column of the first below its diagonal against the row of the
         * second ... */
        for (int32_t k = first + 1; k < second; ++k)
            exchange(base, at(a, second, k), at(a, k, first));
        /* ... the two diagonal entries ... */
        const uint32_t kept = word(base, diagonal(a, first));
        set_word(base, diagonal(a, first), word(base, diagonal(a, second)));
        set_word(base, diagonal(a, second), kept);
        /* ... and the columns of both below the second. */
        const int32_t n = (int32_t)word(base, lcp + FO2_LCP_N);
        for (int32_t k = second + 1; k < n; ++k)
            exchange(base, at(a, k, second), at(a, k, first));
    }
    static const uint8_t arrays[] = {FO2_LCP_X, FO2_LCP_B, FO2_LCP_W, FO2_LCP_LO, FO2_LCP_HI,
                                     FO2_LCP_FINDEX};
    for (unsigned i = 0; i < sizeof arrays; ++i) {
        const uint32_t array = word(base, lcp + arrays[i]);
        exchange(base, array + 4u * (uint32_t)first, array + 4u * (uint32_t)second);
    }
    const uint32_t state = word(base, lcp + FO2_LCP_STATE);
    const unsigned char kept = base[state + (uint32_t)second];
    base[state + (uint32_t)second] = base[state + (uint32_t)first];
    base[state + (uint32_t)first] = kept;
    const uint32_t p = word(base, lcp + FO2_LCP_P);
    exchange(base, p + 4u * (uint32_t)first, p + 4u * (uint32_t)second);
}

/* The new diagonal entry of d: 1 / (A[i][i] - sum), computed in double and
 * rounded once. */
static void set_pivot(unsigned char *base, uint32_t lcp, int32_t i, int32_t nc, double sum)
{
    const double entry = real(base, diagonal(word(base, lcp + FO2_LCP_A), i));
    set_real(base, word(base, lcp + FO2_LCP_D) + 4u * (uint32_t)nc, (float)(1.0 / (entry - sum)));
}

/* The clamped index nC takes its place in C, and C grows. */
static void append_to_c(unsigned char *base, uint32_t lcp, int32_t nc)
{
    set_word(base, word(base, lcp + FO2_LCP_C) + 4u * (uint32_t)nc, (uint32_t)nc);
    set_word(base, lcp + FO2_LCP_NC, (uint32_t)nc + 1);
}

/* 0x00573B80 */
void fo2_lcp_add_to_c(unsigned char *base, uint32_t lcp, int32_t i, const Fo2LcpHooks *hooks)
{
    const int32_t nc = (int32_t)word(base, lcp + FO2_LCP_NC);
    const uint32_t dell = word(base, lcp + FO2_LCP_DELL), ell = word(base, lcp + FO2_LCP_ELL);
    const uint32_t row = word(base, lcp + FO2_LCP_L) + ROW * (uint32_t)nc;
    if (nc == 0) {
        set_pivot(base, lcp, i, 0, 0.0);
    } else if (nc == 1) {
        set_word(base, row, word(base, ell));
        set_pivot(base, lcp, i, nc, (double)real(base, dell) * real(base, ell));
    } else if (nc == 2) {
        set_word(base, row, word(base, ell));
        set_word(base, row + 4, word(base, ell + 4));
        set_pivot(base, lcp, i, nc,
                  (double)real(base, dell + 4) * real(base, ell + 4) +
                      (double)real(base, ell) * real(base, dell));
    } else {
        memmove(base + row, base + ell, 4u * (uint32_t)nc);
        double sum = 0.0;
        for (int32_t j = 0; j < nc; ++j)
            sum += (double)real(base, dell + 4u * (uint32_t)j) * real(base, ell + 4u * (uint32_t)j);
        set_pivot(base, lcp, i, nc, sum);
    }
    hooks->swap(hooks->context, lcp, nc, i);
    append_to_c(base, lcp, nc);
}

/* The row of A for index i in the order of the unknowns: the first nub
 * entries, then the entries picked by C. */
static void gather_row(unsigned char *base, uint32_t lcp, int32_t i, int32_t nc)
{
    const uint32_t row = word(base, lcp + FO2_LCP_A) + ROW * (uint32_t)i;
    const uint32_t dell = word(base, lcp + FO2_LCP_DELL), c = word(base, lcp + FO2_LCP_C);
    const int32_t nub = (int32_t)word(base, lcp + FO2_LCP_NUB);
    for (int32_t j = 0; j < nub; ++j)
        set_word(base, dell + 4u * (uint32_t)j, word(base, row + 4u * (uint32_t)j));
    for (int32_t j = nub; j < nc; ++j)
        set_word(base, dell + 4u * (uint32_t)j,
                 word(base, row + 4u * word(base, c + 4u * (uint32_t)j)));
}

/* 0x00573F50 */
void fo2_lcp_solve_row(unsigned char *base, uint32_t lcp, int32_t i, const Fo2LcpHooks *hooks)
{
    const int32_t nc = (int32_t)word(base, lcp + FO2_LCP_NC);
    if (nc <= 0)
        return;
    gather_row(base, lcp, i, nc);
    const uint32_t dell = word(base, lcp + FO2_LCP_DELL);
    hooks->solve_l1(hooks->context, word(base, lcp + FO2_LCP_L), dell, nc);
    const uint32_t d = word(base, lcp + FO2_LCP_D), ell = word(base, lcp + FO2_LCP_ELL);
    for (int32_t j = 0; j < nc; ++j)
        set_real(base, ell + 4u * (uint32_t)j,
                 (float)((double)real(base, dell + 4u * (uint32_t)j) * real(base, d + 4u * (uint32_t)j)));
}

/* 0x00573C90 */
void fo2_lcp_move_to_c(unsigned char *base, uint32_t lcp, int32_t i, const Fo2LcpHooks *hooks)
{
    const int32_t nc = (int32_t)word(base, lcp + FO2_LCP_NC);
    if (nc <= 0) {
        set_pivot(base, lcp, i, 0, 0.0);
    } else {
        gather_row(base, lcp, i, nc);
        const uint32_t dell = word(base, lcp + FO2_LCP_DELL), ell = word(base, lcp + FO2_LCP_ELL);
        const uint32_t d = word(base, lcp + FO2_LCP_D);
        const uint32_t row = word(base, lcp + FO2_LCP_L) + ROW * (uint32_t)nc;
        hooks->solve_l1(hooks->context, word(base, lcp + FO2_LCP_L), dell, nc);
        double sum = 0.0;
        for (int32_t j = 0; j < nc; ++j) {
            const uint32_t at_j = 4u * (uint32_t)j;
            const double scaled = (double)real(base, d + at_j) * real(base, dell + at_j);
            set_real(base, ell + at_j, (float)scaled);
            set_real(base, row + at_j, (float)scaled);
            sum += scaled * real(base, dell + at_j);
        }
        set_pivot(base, lcp, i, nc, sum);
    }
    hooks->swap(hooks->context, lcp, (int32_t)word(base, lcp + FO2_LCP_NC), i);
    const int32_t nc_now = (int32_t)word(base, lcp + FO2_LCP_NC);
    set_word(base, word(base, lcp + FO2_LCP_C) + 4u * (uint32_t)nc_now, (uint32_t)nc_now);
    set_word(base, lcp + FO2_LCP_NN, word(base, lcp + FO2_LCP_NN) - 1);
    set_word(base, lcp + FO2_LCP_NC, (uint32_t)nc_now + 1);
}

/* 0x00573EB0 */
void fo2_lcp_move_to_n(unsigned char *base, uint32_t lcp, int32_t i, const Fo2LcpHooks *hooks)
{
    int32_t nc = (int32_t)word(base, lcp + FO2_LCP_NC);
    int32_t position = 0;
    uint32_t c = word(base, lcp + FO2_LCP_C);
    while (position < nc && word(base, c + 4u * (uint32_t)position) != (uint32_t)i)
        ++position;
    if (position < nc) {
        hooks->remove(hooks->context, lcp, position);
        nc = (int32_t)word(base, lcp + FO2_LCP_NC);
        c = word(base, lcp + FO2_LCP_C);
        /* The entry that names the last place of C takes the removed one's
         * place, then the entries behind it move up. */
        int32_t holder = 0;
        while (holder < nc && word(base, c + 4u * (uint32_t)holder) != (uint32_t)(nc - 1))
            ++holder;
        if (holder < nc) {
            set_word(base, c + 4u * (uint32_t)holder, word(base, c + 4u * (uint32_t)position));
            if (position < nc - 1)
                hooks->move(hooks->context, c + 4u * (uint32_t)position,
                            c + 4u * (uint32_t)position + 4, 4u * (uint32_t)(nc - position) - 4);
        }
    }
    hooks->swap(hooks->context, lcp, i, nc - 1);
    set_word(base, lcp + FO2_LCP_NC, word(base, lcp + FO2_LCP_NC) - 1);
    set_word(base, lcp + FO2_LCP_NN, word(base, lcp + FO2_LCP_NN) + 1);
}
