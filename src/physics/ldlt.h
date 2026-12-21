#ifndef FO2_PHYSICS_LDLT_H
#define FO2_PHYSICS_LDLT_H

#include <stdint.h>

#include "physics/lcp.h"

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

/* The game's frames keep floats in stack slots that the arithmetic rounds
 * through, and leave them behind. A caller that has to show the same stack
 * (the adapter) passes a trace; the factorization then records what it wrote
 * to which word. Bit k of a mask says that word k was written. */
typedef struct {
    /* the loop's temporaries, at +0x10 to +0x24 of its frame: p1, l2, z22, p2,
     * z21, z11 */
    uint32_t loop[6];
    /* the scratch of the head solve of a row pair (0x005B20E0): words at +0 to
     * +0x14 of its frame */
    uint32_t pair[6];
    /* the scratch of the head solve of a single row (0x005B2080): +0, +4 */
    uint32_t single[2];
    unsigned loop_written, pair_written, single_written;
} Fo2LdltTrace;

/* 0x005B21D0: factor the symmetric matrix a (n rows of 8 floats, the lower
 * triangle is read) in place into L D L^T. The strictly lower triangle of a
 * becomes L, d[i] the reciprocal of D[i]; the diagonal of a stays. The rows
 * go two at a time, a last single row if n is odd. n < 1 does nothing.
 *
 * The first columns of a row pair or row are solved by two routines of the
 * game that only handle the head: the first two columns for the rows 2 and
 * 3, and four columns for row 4 and 5. For the rows 6 and 7 they also stop
 * after two columns, so the result is wrong for n > 6; the game's matrices
 * have six rows. The C function reproduces that. */
void fo2_ldlt_factor(float *a, float *d, int32_t n, Fo2LdltTrace *trace);

/* The object of the LCP solver (see lcp.h) has two more fields that the
 * removal of a row uses: a vector for the new column, and the scratch of the
 * game's 0x005B1A00. */
enum {
    FO2_LDLT_VECTOR = 0x48,  /* float *: the vector a of n floats */
    FO2_LDLT_WORK = 0x4c     /* float *: two rows of 8 floats of scratch for 0x005B1A00 */
};

/* The routines the removal calls: 0x005B1A00 (ODE's dLDLTAddTL: add a rank one
 * term a a^T to the factorization of the lower right block of l, n rows) and
 * a move of memory (0x005FFC40). Both stay lifted. */
typedef struct {
    void (*add_term)(void *context, uint32_t l, uint32_t d, uint32_t a, int32_t n, uint32_t work);
    void (*move)(void *context, uint32_t to, uint32_t from, uint32_t bytes);
    void *context;
} Fo2LdltHooks;

/* What the removal leaves in the frame of the game besides the results. */
typedef struct {
    uint32_t last_dot; /* the last sum of a row of L against t, as a float */
} Fo2LdltRemoveTrace;

/* 0x00575420 (ODE's dLDLTRemove): remove row and column r from the
 * factorization of the clamped set. Row r of L, entry r of d and the column r
 * of L leave and the rest moves up. The new factorization of the lower right
 * block (rows r + 1 and up) is not the old one cut out: the removed row
 * changes it by a rank one term, which 0x005B1A00 adds. The entries of A come
 * through the permutation C: A(C[i], C[j]) is the entry in the lower triangle
 * at (max, min). The last row is not touched at all (the removal then only
 * shortens the set). The game takes the object and r on the stack, callee
 * pops. */
void fo2_ldlt_remove_row(unsigned char *base, uint32_t lcp, int32_t r, const Fo2LdltHooks *hooks,
                         Fo2LdltRemoveTrace *trace);

#ifdef __cplusplus
}
#endif

#endif
