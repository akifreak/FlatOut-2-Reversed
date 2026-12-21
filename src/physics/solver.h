#ifndef FO2_PHYSICS_SOLVER_H
#define FO2_PHYSICS_SOLVER_H

#include "physics/dynamics.h"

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

#ifdef __cplusplus
}
#endif

#endif
