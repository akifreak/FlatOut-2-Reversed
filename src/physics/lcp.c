#include "physics/lcp.h"

#include <stdbool.h>
#include <math.h>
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

/* ---- 0x00574A50: the solver ---- */

typedef struct {
    unsigned char *base;
    const Fo2LcpSolveArgs *args;
    const Fo2LcpSolveHooks *hooks;
    uint32_t lcp, d, q, out, p, c, copy, state;
} Solver;

static uint32_t item(uint32_t array, int32_t index)
{
    return array + 4u * (uint32_t)index;
}

/* The floats of an array in the guest's memory. */
static float element(const Solver *s, uint32_t array, int32_t index)
{
    return real(s->base, item(array, index));
}

static uint32_t element_bits(const Solver *s, uint32_t array, int32_t index)
{
    return word(s->base, item(array, index));
}

static int32_t field(const Solver *s, uint32_t offset)
{
    return (int32_t)word(s->base, s->lcp + offset);
}

/* True for +0 and -0. */
static bool is_zero(uint32_t bits)
{
    return (bits & 0x7fffffffu) == 0;
}

/* The pointers of the object that lead into the work block. */
static void describe_work(Solver *s)
{
    unsigned char *base = s->base;
    const uint32_t lcp = s->lcp, work = s->args->work;
    set_word(base, lcp + 0x30, work);
    set_word(base, lcp + 0x34, s->d);
    set_word(base, lcp + 0x38, s->q);
    set_word(base, lcp + 0x3c, s->out);
    set_word(base, lcp + 0x40, work + FO2_LCP_WORK_DELL);
    set_word(base, lcp + 0x44, work + FO2_LCP_WORK_ELL);
    set_word(base, lcp + 0x48, s->copy);
    set_word(base, lcp + 0x4c, work + FO2_LCP_WORK_SCRATCH);
    set_word(base, lcp + 0x50, work + FO2_LCP_WORK_SCRATCH_END);
    set_word(base, lcp + FO2_LCP_PERMUTATION, s->p);
    set_word(base, lcp + 0x58, s->c);
    set_word(base, lcp + 0x5c, s->state);
}

/* The slack of the index i for the unknowns x: the row of A against x for the
 * clamped and bounded indices, as the game sums them (groups of four added in
 * turn, then the rest), minus b. */
static void slack_of(Solver *s, int32_t i)
{
    const Fo2LcpSolveArgs *args = s->args;
    const int32_t count = field(s, FO2_LCP_NC) + field(s, FO2_LCP_NN);
    const uint32_t row = args->a + 32u * (uint32_t)i;
    double sum = 0.0;
    int32_t k = 0;
    for (; k + 4 <= count; k += 4)
        for (int32_t m = k; m < k + 4; ++m)
            sum += (double)element(s, row, m) * element(s, args->x, m);
    for (; k < count; ++k)
        sum += (double)element(s, args->x, k) * element(s, row, k);
    set_real(s->base, item(args->w, i), (float)(sum - element(s, args->b, i)));
}

/* A friction row's bounds follow the unknown of the row it points to, taken
 * in the order of the caller. The game does it for every row from i on in one
 * go, also for rows without a friction index (those read the float before the
 * out array). */
static void scale_bounds(Solver *s, int32_t i)
{
    const Fo2LcpSolveArgs *args = s->args;
    for (int32_t k = 0; k < args->n; ++k)
        set_word(s->base, item(s->out, (int32_t)word(s->base, item(s->p, k))), element_bits(s, args->x, k));
    for (int32_t j = i; j < args->n; ++j) {
        const int32_t source = (int32_t)element_bits(s, args->findex, j);
        const float factor = element(s, s->out, source);
        if (factor == 0.0f) {
            set_word(s->base, item(args->hi, j), 0);
            set_word(s->base, item(args->lo, j), 0);
        } else {
            const float bound = (float)fabs((double)factor * element(s, args->hi, j));
            set_real(s->base, item(args->hi, j), bound);
            set_real(s->base, item(args->lo, j), -bound);
        }
    }
}

/* The longest step of the index i in the direction dir that keeps every
 * index inside its bounds, and what stops it. */
static Fo2LcpStep find_step(Solver *s, int32_t i, int32_t dir)
{
    const Fo2LcpSolveArgs *args = s->args;
    const int32_t nc = field(s, FO2_LCP_NC), nn = field(s, FO2_LCP_NN), nub = field(s, FO2_LCP_NUB);
    Fo2LcpStep step = {.row = i, .dir = dir, .limit = FO2_LCP_LIMIT_JOINS};
    double length = (-1.0 / (double)element(s, s->out, i)) * (double)element(s, args->w, i);
    /* i against its own bound */
    if (dir > 0) {
        if ((int32_t)element_bits(s, args->hi, i) < 0x7f800000) {
            const double room = (double)element(s, args->hi, i) - element(s, args->x, i);
            step.own_room = (float)room;
            step.own_room_set = true;
            if (room < length) {
                step.limit = FO2_LCP_LIMIT_UPPER;
                length = (double)step.own_room;
            }
        }
    } else if (element(s, args->lo, i) > -INFINITY) {
        const double room = (double)element(s, args->x, i) - element(s, args->lo, i);
        step.own_room = (float)room;
        step.own_room_set = true;
        if (room < length) {
            step.limit = FO2_LCP_LIMIT_LOWER;
            length = (double)step.own_room;
        }
    }
    /* the indices at a bound, whose slack would turn */
    for (int32_t j = nc; j < nc + nn; ++j) {
        if (is_zero((element_bits(s, args->lo, j) | element_bits(s, args->hi, j))))
            continue;
        const double change = (double)element(s, s->out, j), slack = -(double)element(s, args->w, j);
        if (s->base[s->state + (uint32_t)j] == 0) {
            if (element_bits(s, s->out, j) <= 0x80000000u || !(length * change < slack))
                continue;
        } else if ((int32_t)element_bits(s, s->out, j) <= 0 || !(length * change > slack)) {
            continue;
        }
        step.limit = FO2_LCP_LIMIT_N_JOINS;
        step.index = j;
        length = (-1.0 / change) * (double)element(s, args->w, j);
    }
    /* the clamped indices that would leave their bounds */
    for (int32_t j = nub; j < nc; ++j) {
        const double move = (double)element(s, s->q, j);
        if (element_bits(s, s->q, j) > 0x80000000u) {
            if (!(element(s, args->lo, j) > -INFINITY))
                continue;
            const double room = (double)element(s, args->lo, j) - element(s, args->x, j);
            step.other_room = (float)room;
            step.other_room_set = true;
            if (room > length * move) {
                step.limit = FO2_LCP_LIMIT_C_LOWER;
                step.index = j;
                length = (double)step.other_room / move;
            }
        } else if ((int32_t)element_bits(s, s->q, j) > 0 && element(s, args->hi, j) < INFINITY) {
            const double room = (double)element(s, args->hi, j) - element(s, args->x, j);
            step.other_room = (float)room;
            step.other_room_set = true;
            if (room < length * move) {
                step.limit = FO2_LCP_LIMIT_C_UPPER;
                step.index = j;
                length = (double)step.other_room / move;
            }
        }
    }
    step.length = length;
    return step;
}

/* x += length * q for the clamped indices, x[i] and the slack of the bounded
 * indices and of i follow. */
static void take_step(Solver *s, const Fo2LcpStep *step)
{
    const Fo2LcpSolveArgs *args = s->args;
    const int32_t nc = field(s, FO2_LCP_NC), nn = field(s, FO2_LCP_NN), i = step->row;
    const double length = step->length;
    for (int32_t k = 0; k < nc; ++k)
        set_real(s->base, item(args->x, k), (float)(length * element(s, s->q, k) + element(s, args->x, k)));
    set_real(s->base, item(args->x, i), (float)((double)(float)step->dir * length + element(s, args->x, i)));
    for (int32_t k = nc; k < nc + nn; ++k)
        set_real(s->base, item(args->w, k), (float)(length * element(s, s->out, k) + element(s, args->w, k)));
    set_real(s->base, item(args->w, i), (float)(length * element(s, s->out, i) + element(s, args->w, i)));
}

/* What the limit asks for after the step. Returns true when i still has to
 * move on (a clamped or bounded index changed place instead). */
static bool apply_limit(Solver *s, const Fo2LcpStep *step)
{
    const Fo2LcpSolveArgs *args = s->args;
    const int32_t i = step->row, j = step->index;
    unsigned char *base = s->base;
    switch (step->limit) {
    case FO2_LCP_LIMIT_JOINS:
        set_word(base, item(args->w, i), 0);
        s->hooks->add_to_c(s->hooks->context, s->lcp, i);
        return false;
    case FO2_LCP_LIMIT_LOWER:
        set_word(base, item(args->x, i), element_bits(s, args->lo, i));
        base[s->state + (uint32_t)i] = 0;
        set_word(base, s->lcp + FO2_LCP_NN, word(base, s->lcp + FO2_LCP_NN) + 1);
        return false;
    case FO2_LCP_LIMIT_UPPER:
        set_word(base, item(args->x, i), element_bits(s, args->hi, i));
        base[s->state + (uint32_t)i] = 1;
        set_word(base, s->lcp + FO2_LCP_NN, word(base, s->lcp + FO2_LCP_NN) + 1);
        return false;
    case FO2_LCP_LIMIT_N_JOINS:
        set_word(base, item(args->w, j), 0);
        s->hooks->move_to_c(s->hooks->context, s->lcp, j);
        return true;
    case FO2_LCP_LIMIT_C_LOWER:
        set_word(base, item(args->x, j), element_bits(s, args->lo, j));
        base[s->state + (uint32_t)j] = 0;
        break;
    default:
        set_word(base, item(args->x, j), element_bits(s, args->hi, j));
        base[s->state + (uint32_t)j] = 1;
        break;
    }
    s->hooks->move_to_n(s->hooks->context, s->lcp, j);
    return true;
}

/* The pivoting for the row i, whose slack is not zero: steps until i is
 * clamped, or stays at a bound. False when it gets nowhere. */
static bool pivot(Solver *s, int32_t i, int32_t *steps)
{
    const Fo2LcpSolveArgs *args = s->args;
    int32_t row_steps = 0;
    bool again;
    do {
        ++*steps;
        ++row_steps;
        const int32_t dir = (int32_t)element_bits(s, args->w, i) > 0 ? -1 : 1;
        s->hooks->direction(s->hooks->context, s->lcp, s->q, i, dir);
        const Fo2LcpStep step = find_step(s, i, dir);
        if (s->hooks->step)
            s->hooks->step(s->hooks->context, &step);
        /* no way forward: the step is not positive (a NaN passes) or the row
         * needs more than two steps per index */
        if (step.length <= 0.0 || row_steps > 2 * args->n)
            return false;
        take_step(s, &step);
        again = apply_limit(s, &step);
    } while (again);
    return true;
}

bool fo2_lcp_solve(unsigned char *base, const Fo2LcpSolveArgs *args, const Fo2LcpSolveHooks *hooks)
{
    const uint32_t work = args->work;
    Solver s = {.base = base, .args = args, .hooks = hooks, .lcp = args->lcp,
                .d = work + FO2_LCP_WORK_D, .q = work + FO2_LCP_WORK_Q, .out = work + FO2_LCP_WORK_OUT,
                .p = work + FO2_LCP_WORK_P, .c = work + FO2_LCP_WORK_C, .copy = work + FO2_LCP_WORK_COPY,
                .state = work + FO2_LCP_WORK_STATE};
    const int32_t n = args->n, nub = args->nub;
    void *const context = hooks->context;
    describe_work(&s);
    /* no bounds at all: factor, solve, and done */
    if (nub >= n) {
        hooks->factor(context, args->a, args->w, n);
        hooks->solve(context, args->a, args->w, args->b, n);
        memmove(base + args->x, base + args->b, 8 * 4);
        memset(base + args->w, 0, 8 * 4);
        return true;
    }
    set_word(base, s.lcp + FO2_LCP_N, (uint32_t)n);
    set_word(base, s.lcp + FO2_LCP_NUB, (uint32_t)nub);
    set_word(base, s.lcp + FO2_LCP_NC, 0);
    set_word(base, s.lcp + FO2_LCP_NN, 0);
    set_word(base, s.lcp + FO2_LCP_A, args->a);
    set_word(base, s.lcp + FO2_LCP_B, args->b);
    set_word(base, s.lcp + FO2_LCP_LO, args->lo);
    set_word(base, s.lcp + FO2_LCP_HI, args->hi);
    set_word(base, s.lcp + FO2_LCP_W, args->w);
    set_word(base, s.lcp + FO2_LCP_ARG_FINDEX, args->findex);
    set_word(base, s.lcp + 0x2c, s.out);
    set_word(base, s.lcp + FO2_LCP_X, args->x);
    memset(base + args->x, 0, 8 * 4);
    for (int32_t k = 0; k < n; ++k)
        set_word(base, item(s.p, k), (uint32_t)k);
    /* the unbounded rows first: x = L^-T D^-1 L^-1 b */
    if (nub > 0) {
        for (int32_t k = 0; k < nub; ++k)
            memmove(base + work + 32u * (uint32_t)k, base + args->a + 32u * (uint32_t)k, 4u * (uint32_t)(k + 1));
        hooks->factor(context, work, s.d, nub);
        memset(base + args->w, 0, 4u * (uint32_t)nub);
        memmove(base + args->x, base + args->b, 4u * (uint32_t)nub);
        for (int32_t k = 0; k < nub; ++k)
            set_word(base, item(s.c, k), (uint32_t)k);
        hooks->solve_l1(context, work, args->x, nub);
        for (int32_t k = 0; k < nub; ++k)
            set_real(base, item(args->x, k), (float)((double)element(&s, args->x, k) * element(&s, s.d, k)));
        hooks->solve_l1t(context, work, args->x, nub);
        set_word(base, s.lcp + FO2_LCP_NC, (uint32_t)nub);
    }
    bool solved = true, scaled = false;
    int32_t steps = 0;
    for (int32_t i = nub; i < n && solved; ++i) {
        if (!scaled && (int32_t)element_bits(&s, args->findex, i) >= 0) {
            scale_bounds(&s, i);
            if (hooks->friction)
                hooks->friction(context, i);
            scaled = true;
        }
        slack_of(&s, i);
        const uint32_t slack = element_bits(&s, args->w, i);
        if (is_zero(element_bits(&s, args->lo, i)) && slack <= 0x80000000u) {
            /* at the lower bound 0 and still pushed up: i joins N */
            s.base[s.state + (uint32_t)i] = 0;
            set_word(base, s.lcp + FO2_LCP_NN, word(base, s.lcp + FO2_LCP_NN) + 1);
        } else if (is_zero(element_bits(&s, args->hi, i)) && (int32_t)slack <= 0) {
            s.base[s.state + (uint32_t)i] = 1;
            set_word(base, s.lcp + FO2_LCP_NN, word(base, s.lcp + FO2_LCP_NN) + 1);
        } else if (is_zero(slack)) {
            hooks->solve_row(context, s.lcp, i);
            hooks->add_to_c(context, s.lcp, i);
        } else {
            solved = pivot(&s, i, &steps);
        }
    }
    if (!solved) {
        memset(base + args->x, 0, 4u * (uint32_t)n);
        memset(base + args->w, 0, 4u * (uint32_t)n);
    }
    /* back to the order of the caller */
    memmove(base + s.copy, base + args->x, 8 * 4);
    for (int32_t k = 0; k < n; ++k)
        set_word(base, item(args->x, (int32_t)word(base, item(s.p, k))), word(base, item(s.copy, k)));
    return solved;
}
