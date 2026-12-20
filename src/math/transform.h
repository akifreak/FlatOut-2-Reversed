#ifndef FO2_MATH_TRANSFORM_H
#define FO2_MATH_TRANSFORM_H

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Compose two affine transforms. A row vector is transformed by left,
 * then by right. Each matrix is stored as four rows of four floats.
 * The last row holds the translation at indices 12..14. Both input
 * matrices have an implicit last column (0, 0, 0, 1).
 *
 * out may replace left. For the mathematical product keep out separate
 * from right. With out == right the game reuses rows it has already
 * overwritten, and this function deliberately reproduces that behavior.
 */
void fo2_multiply_affine(float out[16], const float left[16], const float right[16]);

/* As above with out == left, except that left's last column is preserved. */
void fo2_multiply_affine_in_place(float left[16], const float right[16]);

typedef struct { float matrix[16]; } Fo2RigidInverse;

/* Express a transform in the coordinates of a rigid reference frame.
 * out = transform * inverse(frame). The frame's basis must be orthonormal.
 * Returns the inverse frame used for the product. */
Fo2RigidInverse fo2_relative_transform(float out[16], const float transform[16],
                                       const float frame[16]);

/* Move a point by an affine transform: out = (point, 1) * transform.
 * Inlined by the game wherever a point changes frame; out may be point. */
void fo2_transform_point(float out[3], const float transform[16], const float point[3]);

#ifdef __cplusplus
}
#endif

#endif
