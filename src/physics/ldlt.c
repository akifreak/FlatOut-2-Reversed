#include "physics/ldlt.h"

#include <string.h>

enum { S = FO2_LDLT_STRIDE };

/* 0x005B1EA0 */
void fo2_ldlt_solve_l1(const float *l, float *b, int32_t n)
{
    for (int32_t i = 1; i < n; ++i) {
        double sum = 0.0;
        for (int32_t j = 0; j < i; ++j)
            sum += (double)b[j] * (double)l[S * i + j];
        b[i] = (float)((double)b[i] - sum);
    }
}

/* 0x005B1F40 */
void fo2_ldlt_solve_l1t(const float *l, float *b, int32_t n)
{
    for (int32_t i = n - 2; i >= 0; --i) {
        double sum = 0.0;
        for (int32_t j = n - 1; j > i; --j)
            sum += (double)b[j] * (double)l[S * j + i];
        b[i] = (float)((double)b[i] - sum);
    }
}

/* 0x005B2010 */
void fo2_ldlt_solve(const float *l, const float *d, float *b, int32_t n)
{
    fo2_ldlt_solve_l1(l, b, n);
    for (int32_t i = 0; i < n; ++i)
        b[i] = (float)((double)b[i] * (double)d[i]);
    fo2_ldlt_solve_l1t(l, b, n);
}

static void note(uint32_t *words, unsigned *written, unsigned slot, float value)
{
    memcpy(&words[slot], &value, sizeof value);
    *written |= 1u << slot;
}

/* 0x005B20E0: the head of the solve for the row pair r (rows i and i + 1 of
 * the matrix l itself): the entries in column 1 and, only when i is 4, those in
 * the columns 2 and 3. Nothing for i < 2. The game stores some entries as
 * floats and keeps others in registers as doubles; the code below does the
 * same. */
static void solve_head_pair(float *r, const float *l, int32_t i, Fo2LdltTrace *trace)
{
    if (i < 2)
        return;
    uint32_t *words = trace->pair;
    unsigned *written = &trace->pair_written;
    const double l10 = l[S];
    const float u1 = (float)((double)r[1] - l10 * (double)r[0]);
    r[1] = u1;
    note(words, written, 3, u1);
    const float v1 = (float)((double)r[S + 1] - l10 * (double)r[S]);
    r[S + 1] = v1;
    note(words, written, 4, v1);
    if (i != 4)
        return;
    const float l20 = l[2 * S], l21 = l[2 * S + 1];
    const float l30 = l[3 * S], l31 = l[3 * S + 1], l32 = l[3 * S + 2];
    const float p1 = (float)((double)r[0] * (double)l20);
    const float p2 = (float)((double)r[S] * (double)l20);
    const double q1 = (double)l30 * (double)r[0];
    const double q2 = (double)l30 * (double)r[S];
    const double x2 = (double)r[2] - ((double)u1 * (double)l21 + (double)p1);
    r[2] = (float)x2;
    const float y2 = (float)((double)r[S + 2] - ((double)v1 * (double)l21 + (double)p2));
    r[S + 2] = y2;
    r[3] = (float)(((double)r[3] - ((double)l31 * (double)u1 + q1)) - (double)l32 * x2);
    r[S + 3] = (float)(((double)r[S + 3] - ((double)l31 * (double)v1 + q2)) - (double)l32 * (double)y2);
    /* what stays in the frame: l31, v1, y2, l32, v1 (from above), p1 */
    note(words, written, 0, l31);
    note(words, written, 1, v1);
    note(words, written, 2, y2);
    note(words, written, 3, l32);
    note(words, written, 5, p1);
}

/* 0x005B2080: the same for the single row r. The entries of the first
 * column products stay in doubles here, only the product for column 3 is
 * rounded to float. */
static void solve_head_single(float *r, const float *l, int32_t i, Fo2LdltTrace *trace)
{
    if (i < 2)
        return;
    const double u1 = (double)r[1] - (double)l[S] * (double)r[0];
    r[1] = (float)u1;
    if (i != 4)
        return;
    const double p0 = (double)r[0] * (double)l[2 * S];
    const float p3 = (float)((double)r[0] * (double)l[3 * S]);
    const float w = (float)u1;
    const double x2 = (double)r[2] - (u1 * (double)l[2 * S + 1] + p0);
    r[2] = (float)x2;
    r[3] = (float)(((double)r[3] - ((double)w * (double)l[3 * S + 1] + (double)p3)) -
                   x2 * (double)l[3 * S + 2]);
    note(trace->single, &trace->single_written, 0, w);
    note(trace->single, &trace->single_written, 1, p3);
}

/* 0x005B21D0 */
void fo2_ldlt_factor(float *a, float *d, int32_t n, Fo2LdltTrace *trace)
{
    Fo2LdltTrace scratch;
    memset(&scratch, 0, sizeof scratch);
    if (!trace)
        trace = &scratch;
    unsigned *written = &trace->loop_written;
    uint32_t *words = trace->loop;
    enum { P1, L2, Z22, P2, Z21, Z11 };

    int32_t i = 0;
    for (; i <= n - 2; i += 2) {
        float *r = a + S * i, *s = r + S;
        solve_head_pair(r, a, i, trace);
        /* the sums of the two rows: z11 of the first row, z21 between them, z22
         * of the second. Some stay in a float, where the game stores them. */
        double z11 = 0.0, z21 = 0.0;
        float z22 = 0.0f, z21_float = 0.0f, z11_float = 0.0f;
        note(words, written, Z21, z21_float);
        note(words, written, Z22, z22);
        int32_t j = 0;
        float p1[4], p2[4], l1[4], l2[4];
        for (int32_t block = 0; block < i / 4; ++block, j += 4) {
            for (int c = 0; c < 4; ++c) {
                l1[c] = r[j + c];
                l2[c] = s[j + c];
                p1[c] = (float)((double)d[j + c] * (double)l1[c]);
                p2[c] = (float)((double)d[j + c] * (double)l2[c]);
                r[j + c] = p1[c];
                s[j + c] = p2[c];
            }
            /* column 0 of the block */
            z11 += (double)p1[0] * (double)l1[0];
            const double w1 = (double)p1[0] * (double)l2[0] + (double)z21_float;
            z22 = (float)((double)p2[0] * (double)l2[0] + (double)z22);
            /* column 1: z11 goes to a float */
            z11_float = (float)((double)p1[1] * (double)l1[1] + z11);
            const double v = (double)p1[1] * (double)l2[1] + w1;
            const double wb = (double)p2[1] * (double)l2[1] + (double)z22;
            /* column 2 */
            z11_float = (float)((double)p1[2] * (double)l1[2] + (double)z11_float);
            z21_float = (float)((double)p1[2] * (double)l2[2] + v);
            z22 = (float)((double)p2[2] * (double)l2[2] + wb);
            /* column 3 */
            z11 = (double)l1[3] * (double)p1[3] + (double)z11_float;
            z21 = (double)p1[3] * (double)l2[3] + (double)z21_float;
            z21_float = (float)z21;
            z22 = (float)((double)p2[3] * (double)l2[3] + (double)z22);
            note(words, written, P1, p1[3]);
            note(words, written, L2, l2[3]);
            note(words, written, P2, p2[3]);
            note(words, written, Z11, z11_float);
            note(words, written, Z21, z21_float);
            note(words, written, Z22, z22);
        }
        for (int32_t c = 0; c < i % 4; ++c, ++j) {
            const float m1 = r[j], m2 = s[j];
            const float q1 = (float)((double)d[j] * (double)m1);
            const float q2 = (float)((double)d[j] * (double)m2);
            r[j] = q1;
            s[j] = q2;
            z11 += (double)q1 * (double)m1;
            z21 += (double)q1 * (double)m2;
            z22 = (float)((double)q2 * (double)m2 + (double)z22);
            note(words, written, P1, q1);
            note(words, written, L2, m2);
            note(words, written, P2, q2);
            note(words, written, Z22, z22);
        }
        /* the diagonal 2 x 2 block of the two rows */
        const float l21 = (float)((double)s[i] - z21);
        z22 = (float)((double)s[i + 1] - (double)z22);
        const double inverse = 1.0 / ((double)r[i] - z11);
        d[i] = (float)inverse;
        const double scaled = inverse * (double)l21;
        d[i + 1] = (float)(1.0 / ((double)z22 - (double)l21 * scaled));
        s[i] = (float)scaled;
        note(words, written, Z21, l21);
        note(words, written, Z22, z22);
    }
    if (n & 1) {
        /* a last single row */
        float *r = a + S * i;
        solve_head_single(r, a, i, trace);
        double z = 0.0;
        for (int32_t j = 0; j < i; j += 2) {
            const double p0 = (double)r[j] * (double)d[j];
            const double p1 = (double)r[j + 1] * (double)d[j + 1];
            const double a0 = r[j], a1 = r[j + 1];
            r[j] = (float)p0;
            r[j + 1] = (float)p1;
            z += p0 * a0;
            z += p1 * a1;
        }
        d[i] = (float)(1.0 / ((double)r[i] - z));
    }
}

static uint32_t word(const unsigned char *base, uint32_t address)
{
    uint32_t value;
    memcpy(&value, base + address, sizeof value);
    return value;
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

/* The entry of A for the indices i and j: the lower triangle, rows of 8. */
static uint32_t entry(uint32_t a, int32_t i, int32_t j)
{
    const int32_t low = i < j ? i : j, high = i < j ? j : i;
    return a + 4u * (uint32_t)(low + S * high);
}

/* 0x00575420 */
void fo2_ldlt_remove_row(unsigned char *base, uint32_t lcp, int32_t r, const Fo2LdltHooks *hooks,
                         Fo2LdltRemoveTrace *trace)
{
    const int32_t n = (int32_t)word(base, lcp + FO2_LCP_NC);
    if (r == n - 1)
        return;
    const uint32_t matrix = word(base, lcp + FO2_LCP_A), l = word(base, lcp + FO2_LCP_L),
                   d = word(base, lcp + FO2_LCP_D), c = word(base, lcp + FO2_LCP_C),
                   a = word(base, lcp + FO2_LDLT_VECTOR), work = word(base, lcp + FO2_LDLT_WORK);
    const uint32_t row = 4u * S;  /* bytes between the rows of L */
    const int32_t first = r;      /* the lower right block starts here */
    if (r == 0) {
        /* The new column is -A(C[i], C[0]), and the term starts at 1. */
        for (int32_t i = 0; i < n; ++i)
            set_real(base, a + 4u * (uint32_t)i,
                     -real(base, entry(matrix, (int32_t)word(base, c + 4u * (uint32_t)i),
                                       (int32_t)word(base, c))));
        set_real(base, a, (float)((double)real(base, a) + 1.0));
        hooks->add_term(hooks->context, l, d, a, n, work);
    } else {
        /* t = L[r] / d for the first r entries (d holds reciprocals, so this
         * is a product with D). */
        for (int32_t i = 0; i < r; ++i)
            set_real(base, work + 4u * (uint32_t)i,
                     (float)((double)real(base, l + row * (uint32_t)r + 4u * (uint32_t)i) /
                             (double)real(base, d + 4u * (uint32_t)i)));
        const int32_t rest = n - r;
        for (int32_t i = 0; i < rest; ++i) {
            /* the dot product of row r + i with t: an odd count starts with the
             * first product alone, the others add two at a time */
            const uint32_t line = l + row * (uint32_t)(r + i);
            double sum = 0.0;
            int32_t k = 0;
            if (r & 1) {
                sum = (double)real(base, line) * (double)real(base, work);
                k = 1;
            }
            for (; k < r; k += 2) {
                sum += (double)real(base, line + 4u * (uint32_t)k) * (double)real(base, work + 4u * (uint32_t)k);
                sum += (double)real(base, line + 4u * (uint32_t)(k + 1)) *
                       (double)real(base, work + 4u * (uint32_t)(k + 1));
            }
            const float dot = (float)sum;
            const int32_t index = (int32_t)word(base, c + 4u * (uint32_t)(r + i));
            set_real(base, a + 4u * (uint32_t)i,
                     (float)((double)dot - (double)real(base, entry(matrix, index, (int32_t)word(base, c + 4u * (uint32_t)r)))));
            if (trace)
                memcpy(&trace->last_dot, &dot, sizeof dot);
        }
        set_real(base, a, (float)((double)real(base, a) + 1.0));
        hooks->add_term(hooks->context, l + row * (uint32_t)first + 4u * (uint32_t)first,
                        d + 4u * (uint32_t)first, a, rest, work);
    }
    /* Cut row and column r out of L: the columns right of r in the rows above
     * move left by one, the rows below move up, and the block moves diagonally. */
    const uint32_t tail = 4u * (uint32_t)(n - r - 1);
    for (int32_t i = 0; i < r; ++i)
        hooks->move(hooks->context, l + row * (uint32_t)i + 4u * (uint32_t)r,
                    l + row * (uint32_t)i + 4u * (uint32_t)(r + 1), tail);
    for (int32_t i = r; i < n - 1; ++i)
        memmove(base + l + row * (uint32_t)i, base + l + row * (uint32_t)(i + 1), 4u * (uint32_t)r);
    for (int32_t i = r; i < n - 1; ++i)
        memmove(base + l + row * (uint32_t)i + 4u * (uint32_t)r,
                base + l + row * (uint32_t)(i + 1) + 4u * (uint32_t)(r + 1), tail);
    hooks->move(hooks->context, d + 4u * (uint32_t)r, d + 4u * (uint32_t)(r + 1), tail);
}
