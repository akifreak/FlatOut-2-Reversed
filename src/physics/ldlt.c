#include "physics/ldlt.h"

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
