#ifndef FO2_PHYSICS_SOLVER_H
#define FO2_PHYSICS_SOLVER_H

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

#ifdef __cplusplus
}
#endif

#endif
