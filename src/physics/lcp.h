#ifndef FO2_PHYSICS_LCP_H
#define FO2_PHYSICS_LCP_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The helpers of the LCP solver at 0x00574A50. The solver is a port of ODE's
 * dLCP: the problem A x = b + w with bounds lo <= x <= hi, solved by
 * pivoting. Its working object keeps the indices in one permutation. The
 * first nC of them are the clamped ones (C, their rows are factored into
 * L and d as L D L^T), the next nN are at a bound (N). The routines move one
 * index at a time between the sets. The rows of A and L are 32 bytes apart
 * (nskip is 8), A has six rows of it.
 *
 * Offsets of the object, in bytes: */
enum {
    FO2_LCP_NUB = 0x00,    /* int: the leading rows that have no bounds */
    FO2_LCP_NC = 0x04,     /* int: the size of C */
    FO2_LCP_NN = 0x08,     /* int: the size of N */
    FO2_LCP_N = 0x0c,      /* int: the number of rows */
    FO2_LCP_A = 0x10,      /* float *: the matrix, 8 floats per row */
    FO2_LCP_X = 0x14,      /* float *: the unknowns */
    FO2_LCP_B = 0x18,      /* float *: the right-hand side */
    FO2_LCP_W = 0x1c,      /* float *: the slack */
    FO2_LCP_LO = 0x20,     /* float *: the lower bounds */
    FO2_LCP_HI = 0x24,     /* float *: the upper bounds */
    FO2_LCP_P = 0x28,      /* int *: swapped like the others. The solver (0x00574A50) sets this
                            * field to the friction indices that the caller passed, and
                            * 0x54 to the permutation, 0 .. n - 1 at first. The swap treats
                            * both alike, so the names only matter to a reader. */
    FO2_LCP_L = 0x30,      /* float *: the unit lower factor, 8 floats per row */
    FO2_LCP_D = 0x34,      /* float *: the reciprocals of the diagonal of D */
    FO2_LCP_TMP = 0x2c,    /* float *: scratch for L^-T times ell */
    FO2_LCP_Q = 0x38,      /* float *: the step's unknowns in the order of C */
    FO2_LCP_OUT = 0x3c,    /* float *: the step's change of the slack, one entry per index */
    FO2_LCP_DELL = 0x40,   /* float *: a row of A in the order of C, then L^-1 times it */
    FO2_LCP_ELL = 0x44,    /* float *: Dell scaled by d */
    FO2_LCP_FINDEX = 0x54, /* int *: the friction indices */
    FO2_LCP_C = 0x58,      /* int *: the clamped indices: C[i] = i at first, then moved */
    FO2_LCP_STATE = 0x5c   /* bytes: the state of each index */
};

/* The routines of the game they call: the forward substitution (0x005B1EA0),
 * the removal of a row from the factor (0x00575420), a move of memory
 * (0x005FFC40) and the swap of two indices (0x005739C0). The swap is part of
 * this file; a caller that wants the game's registers and stack around it
 * routes it through here too. */
typedef struct {
    /* b = L^-1 b for the unit lower matrix l, in place, n entries */
    void (*solve_l1)(void *context, uint32_t l, uint32_t b, int32_t n);
    void (*remove)(void *context, uint32_t lcp, int32_t index);
    void (*move)(void *context, uint32_t to, uint32_t from, uint32_t bytes);
    void (*swap)(void *context, uint32_t lcp, int32_t first, int32_t second);
    void *context;
} Fo2LcpHooks;

/* 0x005739C0: swap the indices first and second in the whole problem. In A
 * the rows and columns of both are exchanged (only the lower triangle is
 * kept, so one row, one column and the two diagonal entries move), and so are
 * the entries of x, b, w, lo, hi, findex, p and state. Both indices below 3
 * are special: the game then exchanges the entries of a fixed 3x3 corner and
 * leaves the rows from the third on alone. */
void fo2_lcp_swap(unsigned char *base, uint32_t lcp, int32_t first, int32_t second);

/* 0x00573B80: move index i from N into C after fo2_lcp_solve_row prepared
 * ell and Dell for it (the sums of 0 to 2 terms are separate special cases in
 * the game). The new row of L is ell, and the new entry of d is
 * 1 / (A[i][i] - ell . Dell). Then i is swapped to place nC and nC grows. */
void fo2_lcp_add_to_c(unsigned char *base, uint32_t lcp, int32_t i, const Fo2LcpHooks *hooks);

/* 0x00573F50: for index i, copy the row of A in the order of C (the first
 * nub entries as they are, then the entries of C) to Dell, solve it with
 * L, and set ell = Dell * d. Does nothing when C is empty. */
void fo2_lcp_solve_row(unsigned char *base, uint32_t lcp, int32_t i, const Fo2LcpHooks *hooks);

/* 0x00573C90: move index i from the set N into C in one go: the work of
 * fo2_lcp_solve_row and fo2_lcp_add_to_c together. In the sum, ell is not
 * the rounded float but the double product d * Dell. nN shrinks. */
void fo2_lcp_move_to_c(unsigned char *base, uint32_t lcp, int32_t i, const Fo2LcpHooks *hooks);

/* 0x00573EB0: move index i out of C into N. If i is in C at position j, the
 * row j is removed from the factorization, the entry of C that names the last
 * position (nC - 1) takes over C[j], the entries behind j move up by one and
 * nC shrinks. In any case i is swapped with the last position of C and the
 * index moves to N. */
void fo2_lcp_move_to_n(unsigned char *base, uint32_t lcp, int32_t i, const Fo2LcpHooks *hooks);

/* The two substitutions of the factor that 0x00574030 calls: b = L^-1 b
 * (0x005B1EA0, the arguments on the stack) and b = L^-T b (0x005B1F40, the
 * matrix in ecx, the other two on the stack). */
typedef struct {
    void (*solve_l1)(void *context, uint32_t l, uint32_t b, int32_t n);
    void (*solve_l1t)(void *context, uint32_t l, uint32_t b, int32_t n);
    void *context;
} Fo2LcpStepHooks;

/* 0x00574030: the direction of one step of the pivoting for index i, in the
 * direction dir (positive or not). With C the clamped indices, the unknowns
 * a[C[k]] (k < nC) are the solution of the factored system for the row i of A,
 * negated for a positive dir. The change of the slack goes to the OUT array:
 * for the bounded indices nC + j it is the product of their row of A with the
 * unknowns q, plus or minus the entry of the row of i, and for i itself the
 * sum of its row up to nC with q, plus or minus its diagonal entry.
 * Sizes 0 to 2 of C are separate special cases; the one of 2 starts its sums
 * at row 1 of A instead of row nC, as the game does (see NOTES.md). */
void fo2_lcp_direction(unsigned char *base, uint32_t lcp, uint32_t a, int32_t i, int32_t dir,
                       const Fo2LcpStepHooks *hooks);

/* The sum of n products of two float arrays at the guest addresses first
 * and second, in the order and with the roundings 0x00574030 uses (the
 * first product alone for an odd n, the rest in pairs, the result rounded
 * to float). */
float fo2_lcp_dot(const unsigned char *base, uint32_t first, uint32_t second, int32_t n);

/* The solver itself, 0x00574A50 (ODE's dSolveLCP). It takes eleven words on
 * the stack (it pops them, ret 0x2c) and returns al = 1 when it solved the
 * system, 0 when it gave up (x and w are then zero). The arrays x, b, w, lo,
 * hi and findex have room for 8 floats or words, A for 8 rows of 8 floats, the
 * work block for FO2_LCP_WORK_SIZE bytes: the solver is made for up to 8 rows,
 * the caller (0x00572FB0) gives at most 6. */
typedef struct {
    uint32_t lcp;       /* world + 0x870: the object the helpers above work on */
    int32_t n, nub;     /* rows, and the leading rows that have no bounds */
    uint32_t a;         /* the matrix, lower triangle read, 8 floats per row */
    uint32_t x;         /* the result */
    uint32_t b;         /* the right-hand side */
    uint32_t w;         /* the slack; first the diagonal of D of the unbounded rows */
    uint32_t lo, hi;    /* the bounds, +-infinity for none */
    uint32_t findex;    /* the friction index of each row or -1 */
    uint32_t work;      /* the block of FO2_LCP_WORK_SIZE bytes */
} Fo2LcpSolveArgs;

/* The arrays of the work block, in bytes from its start. The object's fields
 * point into it: 0x30 to the factor L (8 rows of 8 floats), 0x34 to d and so
 * on (the solver sets them). Q and OUT are the step's unknowns and its change
 * of the slack (the object has OUT at 0x2c and 0x3c, Q at 0x38). */
enum {
    FO2_LCP_WORK_L = 0x000,
    FO2_LCP_WORK_D = 0x100,
    FO2_LCP_WORK_Q = 0x120,
    FO2_LCP_WORK_OUT = 0x140,
    FO2_LCP_WORK_DELL = 0x160,
    FO2_LCP_WORK_ELL = 0x180,
    FO2_LCP_WORK_P = 0x1a0,
    FO2_LCP_WORK_C = 0x1c0,
    FO2_LCP_WORK_COPY = 0x1e0,
    FO2_LCP_WORK_SCRATCH = 0x200,  /* two rows of 8 floats for the factor's row removal */
    FO2_LCP_WORK_SCRATCH_END = 0x220,
    FO2_LCP_WORK_STATE = 0x240,
    FO2_LCP_WORK_SIZE = 0x248,
    FO2_LCP_MAX_ROWS = 8
};
/* Object fields the solver sets besides the ones above. */
enum {
    FO2_LCP_ARG_FINDEX = 0x28,   /* the caller's friction indices (FO2_LCP_P is this field) */
    FO2_LCP_PERMUTATION = 0x54   /* the permutation (FO2_LCP_FINDEX is this field) */
};

/* What stopped a pivoting step of one index i. */
enum {
    FO2_LCP_LIMIT_JOINS = 1,        /* i's slack reached 0: i joins C */
    FO2_LCP_LIMIT_LOWER = 2,        /* i reached its lower bound */
    FO2_LCP_LIMIT_UPPER = 3,        /* i reached its upper bound */
    FO2_LCP_LIMIT_N_JOINS = 4,      /* the slack of an index at a bound reached 0: it joins C */
    FO2_LCP_LIMIT_C_LOWER = 5,      /* a clamped index reached its lower bound: it moves to N */
    FO2_LCP_LIMIT_C_UPPER = 6       /* a clamped index reached its upper bound */
};

/* One pivoting step, as the solver found it. The adapter keeps the game's
 * frame slots from it. The rooms are the floats the game rounds the distance
 * to a bound through. */
typedef struct {
    int32_t row, dir;            /* the index i, and +1 or -1 */
    uint32_t limit;              /* FO2_LCP_LIMIT_* */
    int32_t index;               /* the index that limits (0 when it is i) */
    bool own_room_set, other_room_set;
    float own_room;              /* i's distance to its bound (the last one computed) */
    float other_room;            /* the distance of the last clamped index looked at */
    double length;               /* the step */
} Fo2LcpStep;

/* The routines the solver calls: the factorization and the solves of
 * ldlt.h, and the object's routines above. Each one takes the registers and
 * stack of the game around it, which only the adapter knows. The two events
 * are optional. */
typedef struct {
    void (*factor)(void *context, uint32_t a, uint32_t d, int32_t n);                   /* 0x005B21D0 */
    void (*solve)(void *context, uint32_t l, uint32_t d, uint32_t b, int32_t n);        /* 0x005B2010 */
    void (*solve_l1)(void *context, uint32_t l, uint32_t b, int32_t n);                 /* 0x005B1EA0 */
    void (*solve_l1t)(void *context, uint32_t l, uint32_t b, int32_t n);                /* 0x005B1F40 */
    void (*solve_row)(void *context, uint32_t lcp, int32_t i);                          /* 0x00573F50 */
    void (*add_to_c)(void *context, uint32_t lcp, int32_t i);                           /* 0x00573B80 */
    void (*move_to_c)(void *context, uint32_t lcp, int32_t i);                          /* 0x00573C90 */
    void (*move_to_n)(void *context, uint32_t lcp, int32_t i);                          /* 0x00573EB0 */
    void (*direction)(void *context, uint32_t lcp, uint32_t q, int32_t i, int32_t dir); /* 0x00574030 */
    void (*friction)(void *context, int32_t row);   /* the bounds of the rows from `row` on were scaled */
    void (*step)(void *context, const Fo2LcpStep *step);
    void *context;
} Fo2LcpSolveHooks;

/* 0x00574A50. The guest memory is at base. */
bool fo2_lcp_solve(unsigned char *base, const Fo2LcpSolveArgs *args, const Fo2LcpSolveHooks *hooks);

#ifdef __cplusplus
}
#endif

#endif
