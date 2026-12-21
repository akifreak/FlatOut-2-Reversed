#ifndef FO2_PHYSICS_SOLVER_H
#define FO2_PHYSICS_SOLVER_H

#include "physics/dynamics.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The solver stores each linear/angular pair in two padded 16-byte slots. */
typedef struct {
    float linear[3];
    float linear_pad;
    float angular[3];
    float angular_pad;
} Fo2ConstraintRow;

/* The guest also stores the rounded intermediate values on its stack. */
typedef struct { float vector[3]; } Fo2AngularMomentum;
typedef struct { float inertia[16], inverse_mass; } Fo2ScaledMass;

/* Inertia tensors occupy the upper 3x3 of a row-major 4x4 matrix. */
Fo2AngularMomentum fo2_subtract_gyroscopic_torque(float torque[3], const float omega[3],
                                                 const float inertia[16]);

/* Process count consecutive Jacobian rows, advancing both cursors.
 * The scaled variant applies the scale to the inverse mass and inverse
 * inertia before transforming any rows. Input and output can coincide. */
void fo2_apply_inverse_mass(Fo2ConstraintRow **dst, const Fo2ConstraintRow **src,
                            int count, float inverse_mass, const float inverse_inertia[16]);
Fo2ScaledMass fo2_apply_scaled_inverse_mass(Fo2ConstraintRow **dst, const Fo2ConstraintRow **src,
                                           int count, float inverse_mass,
                                           const float inverse_inertia[16], float scale);

/* The solver's system matrix has up to six rows of eight floats. */
typedef float Fo2SolverMatrixRow[8];

/* 0x005720A0 sets and 0x00572250 adds matrix[i][j] = matrix[j][i] =
 * left[i] . right[j] for j >= i. The solver passes the rows weighted by
 * the inverse mass as left and the plain Jacobian rows as right. */
void fo2_set_constraint_matrix(Fo2SolverMatrixRow *matrix, const Fo2ConstraintRow *left,
                               const Fo2ConstraintRow *right, int count);
void fo2_add_constraint_matrix(Fo2SolverMatrixRow *matrix, const Fo2ConstraintRow *left,
                               const Fo2ConstraintRow *right, int count);

/* out[i] = scale * bias[i] - rows[i] . velocity, for one or two bodies.
 * The second form takes both bodies' velocities as one pair of rows. */
void fo2_constraint_rhs(float *out, const float *bias, float scale, int count,
                        const Fo2ConstraintRow *rows, const Fo2ConstraintRow *velocity);
void fo2_constraint_rhs_pair(float *out, const Fo2ConstraintRow *rows_a, const float *bias, float scale,
                             int count, const Fo2ConstraintRow velocity[2],
                             const Fo2ConstraintRow *rows_b);

/* Add scale * sum(lambda[i] * rows[i]) to the body's force and torque and
 * store the added values in applied. The guest keeps the force's x in a
 * float local during the last block of four rows; that value is returned. */
float fo2_apply_constraint_impulse(Fo2RigidBody *body, Fo2ConstraintRow *applied,
                                  const Fo2ConstraintRow *rows, const float *lambda, float scale,
                                  int count);

/* 0x00572C10: a body's inertia in world space is Bᵀ·diag(d)·B for the body's
 * rotation basis B (rows 16 bytes apart). The routine scales the rows of B by
 * the diagonal, for the inertia and again for its inverse, and has the basis
 * product of 0x0052AC80 finish each. This is the scaling alone: it fills only
 * the three floats of each row and leaves the rest of out untouched. */
void fo2_scale_basis_rows(float out[16], const float basis[16], const float diagonal[3]);

/* Both steps in one: out = Bᵀ·diag(d)·B. */
void fo2_world_inertia(float out[16], const float basis[16], const float diagonal[3]);

/* 0x00573780: one step of the solver for a world. It takes the bodies and the
 * joints as two vectors of guest addresses. Each body gets its index at +0xEC,
 * and its inertia and the inverse are scaled by the mass and its reciprocal
 * (scaled[0..3] = diagonal * mass, scaled[4..7] = inverse diagonal * inverse
 * mass; the body's geometry holds both four floats apart at +0x20). The
 * scaled values go to the hooks, which build the inertia in world space and
 * subtract the gyroscopic torque. The inverse lands in a 0x40-byte slot of
 * the array that the caller keeps. Every joint with bit 2 of its byte at +8
 * set is solved against the slots of its bodies at +0x18 and +0x28. Without a
 * second body the pair keeps the slot it held before, at first the address of
 * the joint vector. At last each body is integrated and its index becomes 1.
 * The world's words at +0x20724 and +0x20728 are copied to +0x20730 and
 * +0x20734 first. */
typedef struct {
    void (*prepare)(void *context, uint32_t index, uint32_t body, const float scaled[8],
                    uint32_t slot);
    /* bodies and slots are null for a joint that is skipped */
    void (*joint)(void *context, uint32_t cursor, uint32_t joint, const uint32_t bodies[2],
                  const uint32_t slots[2]);
    void (*advance)(void *context, uint32_t body, uint32_t slot);
    void *context;
} Fo2StepHooks;

void fo2_solver_step(unsigned char *base, uint32_t world, uint32_t bodies, int32_t body_count,
                     uint32_t joints, int32_t joint_count, uint32_t array,
                     const Fo2StepHooks *hooks);

/* 0x00572FB0: the constraint of one joint between two bodies. It follows the
 * layout of ODE's joints: the joint reports how many rows it has and how many
 * of them are bounded by nothing (the "describe" call, a virtual method), then
 * fills the Jacobian rows of both bodies, the right-hand side c, the softness,
 * the bounds and the friction indices (the "fill" call, another one) from a
 * block of eleven words: the inverse step and the error reduction of the
 * world, the rows of the first body and of the second (linear part, angular
 * part), c, cfm, lo, hi and findex. The routine weights the rows with the
 * inverse mass and the inverse inertia of each body, builds the system
 * J M^-1 J^T + cfm / h, adds the right-hand side
 * c / h - J (v / h + M^-1 f) and hands the system to the solver at 0x00574A50,
 * which stays lifted. The result lambda is applied to both bodies. A joint
 * with a limit object at +0x34 breaks when the impulse exceeds the limit
 * (bit 4 for the force, bit 8 for the torque, at +4 and +8 of the object):
 * bit 4 of the joint's flags is cleared, bit 0 of the limit's is set, and
 * with bit 1 the joint is unlinked from its bodies, with bit 4 they are
 * flagged. Of a second body, the routine only notices that it exists.
 *
 * The routine works on a block of the stack of 0x5A0 bytes: the Jacobian
 * rows from 0 on (6 rows of 32 bytes for each body), then c, cfm, lo, hi,
 * findex, the velocity rows, the right-hand side and the inverse-mass rows. */
typedef struct {
    uint32_t scratch;   /* the block of 0x5A0 bytes */
    uint32_t applied;   /* two rows of 32 bytes, the impulse on each body */
    uint32_t params;    /* the block of eleven words */
    uint32_t info;      /* the two words: rows and bounded rows */
} Fo2JointFrame;

typedef struct {
    void (*describe)(void *context, uint32_t joint, uint32_t info);
    void (*fill)(void *context, uint32_t joint, uint32_t params);
    /* world + 0x870, rows, nub, A, lambda, rhs, work, lo, hi, findex, work2 */
    void (*solve)(void *context, const uint32_t arguments[11]);
    void (*impulse)(void *context, uint32_t body, uint32_t applied, uint32_t rows, uint32_t lambda,
                    float scale, int32_t count, bool second);
    void (*unlink)(void *context, uint32_t body, uint32_t link);
    void *context;
} Fo2JointHooks;

typedef struct {
    bool second;                    /* the joint has a second body */
    uint32_t first_flags, second_flags;  /* the states of the bodies after the impulse */
    uint32_t limit, limit_flags;    /* the limit object and its flags before it broke */
    int compares[4];                /* the comparisons of the impulse with a limit, in order: -1, 0, 1 or 2 */
    int compare_count;
    bool broke;
    uint32_t local;                 /* what the game leaves in its scratch float */
} Fo2JointOutcome;

Fo2JointOutcome fo2_joint_solve(unsigned char *base, uint32_t world, uint32_t joint,
                                uint32_t bodies, uint32_t slots, Fo2JointFrame frame,
                                const Fo2JointHooks *hooks);

#ifdef __cplusplus
}
#endif

#endif
