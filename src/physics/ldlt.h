#ifndef FO2_PHYSICS_LDLT_H
#define FO2_PHYSICS_LDLT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The dense linear algebra of the LCP solver at 0x00574A50: ODE's routines for
 * a matrix L D L^T. L is a unit lower triangular matrix stored in rows of 8
 * floats (the stride is fixed, it is not an argument), its diagonal is not
 * read. d holds the reciprocals of the diagonal of D. All sums are in double
 * (the game keeps them in x87 registers), every result is rounded to float
 * when it is stored.
 *
 * The matrix has room for six rows in the game, so n <= 6 is what the callers
 * use; the routines read and write the rows up to n - 1 with the same stride
 * for 7 and 8 too. */
enum { FO2_LDLT_STRIDE = 8 };

/* 0x005B1EA0: solve L x = b in place, forward substitution. b[0] stays. n < 2
 * does nothing. */
void fo2_ldlt_solve_l1(const float *l, float *b, int32_t n);

/* 0x005B1F40: solve L^T x = b in place, backward substitution (the game passes
 * l in ecx). b[n - 1] stays. n < 2 does nothing. */
void fo2_ldlt_solve_l1t(const float *l, float *b, int32_t n);

/* 0x005B2010: solve L D L^T x = b in place: L^-1, then a product with d
 * (the reciprocals), then L^-T. n must not be negative. */
void fo2_ldlt_solve(const float *l, const float *d, float *b, int32_t n);

#ifdef __cplusplus
}
#endif

#endif
