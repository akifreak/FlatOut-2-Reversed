#include "physics/lcp.h"

#include <stdbool.h>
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
static void gather_row_of(unsigned char *base, uint32_t lcp, uint32_t row, int32_t nc)
{
    const uint32_t dell = word(base, lcp + FO2_LCP_DELL), c = word(base, lcp + FO2_LCP_C);
    const int32_t nub = (int32_t)word(base, lcp + FO2_LCP_NUB);
    for (int32_t j = 0; j < nub; ++j)
        set_word(base, dell + 4u * (uint32_t)j, word(base, row + 4u * (uint32_t)j));
    for (int32_t j = nub; j < nc; ++j)
        set_word(base, dell + 4u * (uint32_t)j,
                 word(base, row + 4u * word(base, c + 4u * (uint32_t)j)));
}

static void gather_row(unsigned char *base, uint32_t lcp, int32_t i, int32_t nc)
{
    gather_row_of(base, lcp, word(base, lcp + FO2_LCP_A) + ROW * (uint32_t)i, nc);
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

/* The sign of a float in memory, flipped or not. */
static uint32_t signed_word(uint32_t bits, bool negate)
{
    return negate ? bits ^ 0x80000000u : bits;
}

/* 0x00574030's sum of nc products of two float arrays, as the game forms it: pairs of
 * products added after the running sum, the first product alone when the count
 * is odd, a zero start when it is even. The result is rounded to float. */
float fo2_lcp_dot(const unsigned char *base, uint32_t first, uint32_t second, int32_t nc)
{
    double sum = 0.0;
    int32_t k = 0;
    if (nc & 1) {
        sum = (double)real(base, first) * real(base, second);
        k = 1;
    }
    for (; k < nc; k += 2) {
        const double p = (double)real(base, first + 4u * (uint32_t)k) * real(base, second + 4u * (uint32_t)k);
        const double r = (double)real(base, first + 4u * (uint32_t)k + 4) *
                         real(base, second + 4u * (uint32_t)k + 4);
        sum = (sum + p) + r;
    }
    return (float)sum;
}

/* The slack of the bounded indices and of i itself for a step whose unknowns
 * are in q, for the general size of C. */
static void slack_of_step(unsigned char *base, uint32_t lcp, int32_t i, int32_t nc, bool positive)
{
    const uint32_t a = word(base, lcp + FO2_LCP_A), q = word(base, lcp + FO2_LCP_Q),
                   out = word(base, lcp + FO2_LCP_OUT);
    const int32_t nn = (int32_t)word(base, lcp + FO2_LCP_NN);
    const uint32_t row = a + ROW * (uint32_t)i;
    for (int32_t j = 0; j < nn; ++j) {
        const uint32_t own = at(a, nc + j, 0);
        const double sum = fo2_lcp_dot(base, own, q, nc);
        const double entry = real(base, row + 4u * (uint32_t)(nc + j));
        set_real(base, out + 4u * (uint32_t)(nc + j), (float)(positive ? sum + entry : sum - entry));
    }
    const double sum = fo2_lcp_dot(base, row, q, nc);
    const double diag = real(base, diagonal(a, i));
    set_real(base, out + 4u * (uint32_t)i, (float)(positive ? sum + diag : sum - diag));
}

void fo2_lcp_direction(unsigned char *base, uint32_t lcp, uint32_t x, int32_t i, int32_t dir,
                       const Fo2LcpStepHooks *hooks)
{
    const int32_t nc = (int32_t)word(base, lcp + FO2_LCP_NC);
    const int32_t nn = (int32_t)word(base, lcp + FO2_LCP_NN);
    const uint32_t a = word(base, lcp + FO2_LCP_A), out = word(base, lcp + FO2_LCP_OUT),
                   q = word(base, lcp + FO2_LCP_Q), c = word(base, lcp + FO2_LCP_C);
    const uint32_t row = a + ROW * (uint32_t)i;
    const bool positive = dir > 0;
    if (nc == 0) {
        /* Nothing is clamped: the slack is the row of i itself, signed. */
        for (int32_t j = 0; j < nn; ++j)
            set_word(base, out + 4u * (uint32_t)j, signed_word(word(base, row + 4u * (uint32_t)j), !positive));
        set_word(base, out + 4u * (uint32_t)i, signed_word(word(base, diagonal(a, i)), !positive));
        return;
    }
    const uint32_t dell = word(base, lcp + FO2_LCP_DELL), ell = word(base, lcp + FO2_LCP_ELL),
                   d = word(base, lcp + FO2_LCP_D), tmp = word(base, lcp + FO2_LCP_TMP),
                   l = word(base, lcp + FO2_LCP_L);
    if (nc == 1) {
        const uint32_t at_c = word(base, c);
        set_word(base, dell, word(base, row + 4u * at_c));
        const double scaled = (double)real(base, row + 4u * at_c) * real(base, d);
        set_real(base, ell, (float)scaled);
        set_real(base, x + 4u * at_c, (float)(positive ? -scaled : scaled));
        const double q0 = real(base, q);
        for (int32_t j = 0; j < nn; ++j) {
            const double sum = (double)real(base, at(a, 1 + j, 0)) * q0;
            const double entry = real(base, row + 4u * (uint32_t)(1 + j));
            set_real(base, out + 4u * (uint32_t)(1 + j), (float)(positive ? sum + entry : sum - entry));
        }
        const double sum = (double)real(base, row) * q0, diag = real(base, diagonal(a, i));
        set_real(base, out + 4u * (uint32_t)i, (float)(positive ? sum + diag : sum - diag));
        return;
    }
    if (nc == 2) {
        const uint32_t c0 = word(base, c), c1 = word(base, c + 4);
        set_word(base, dell, word(base, row + 4u * c0));
        const double second = real(base, row + 4u * c1);
        const double l10 = real(base, l + ROW);
        set_real(base, dell + 4, (float)(second - (double)real(base, dell) * l10));
        const double e0 = (double)real(base, dell) * real(base, d);
        set_real(base, ell, (float)e0);
        set_real(base, tmp, (float)e0);
        const double e1 = (double)real(base, d + 4) * real(base, dell + 4);
        set_real(base, ell + 4, (float)e1);
        set_real(base, tmp + 4, (float)e1);
        /* The game subtracts the product from the same value, not from e0. */
        set_real(base, tmp + 4, (float)(e1 - e1 * l10));
        set_word(base, x + 4u * c0, signed_word(word(base, tmp), positive));
        set_word(base, x + 4u * c1, signed_word(word(base, tmp + 4), positive));
        const double q0 = real(base, q), q1 = real(base, q + 4);
        for (int32_t j = 0; j < nn; ++j) {
            const uint32_t own = at(a, 1 + j, 0);
            const double entry = real(base, row + 4u * (uint32_t)(2 + j));
            const double r = positive ? (double)real(base, own) * q0 + entry
                                      : ((double)real(base, own + 4) * q1 + (double)real(base, own) * q0) - entry;
            set_real(base, out + 4u * (uint32_t)(2 + j), (float)r);
        }
        const double x0 = (double)real(base, row) * q0, x1 = (double)real(base, row + 4) * q1,
                     diag = real(base, diagonal(a, i));
        set_real(base, out + 4u * (uint32_t)i, (float)(positive ? x0 + (x1 + diag) : (x1 + x0) - diag));
        return;
    }
    /* The general case: the row of i in the order of C, solved with L, scaled
     * by d, then solved with L^T. */
    gather_row_of(base, lcp, row, nc);
    hooks->solve_l1(hooks->context, l, dell, nc);
    for (int32_t j = 0; j < nc; ++j) {
        const uint32_t at_j = 4u * (uint32_t)j;
        const float scaled = (float)((double)real(base, d + at_j) * real(base, dell + at_j));
        set_real(base, ell + at_j, scaled);
        set_real(base, tmp + at_j, scaled);
    }
    hooks->solve_l1t(hooks->context, l, tmp, nc);
    for (int32_t j = 0; j < nc; ++j)
        set_word(base, x + 4u * word(base, c + 4u * (uint32_t)j),
                 signed_word(word(base, tmp + 4u * (uint32_t)j), positive));
    slack_of_step(base, lcp, i, nc, positive);
}
