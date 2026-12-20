#ifndef FO2_MATH_CONVERSION_H
#define FO2_MATH_CONVERSION_H

#ifdef __cplusplus
extern "C" {
#endif

/* Full row-major 4x4 product, including the perspective column. A temporary
 * matrix allows out to replace either or both operands. */
void fo2_multiply_matrix_buffered(float out[16], const float left[16], const float right[16]);

/* Invert a nonsingular affine transform [R 0; t 1]. The last column is
 * copied verbatim. Use distinct buffers or call the in-place wrapper. */
void fo2_invert_affine(float out[16], const float in[16]);
void fo2_invert_affine_in_place(float matrix[16]);

/* Restore a right-handed orientation from the first two basis rows.
 * These must be linearly independent. Translation and column 3 survive.
 * Returns the rounded Z component removed from the second row. */
float fo2_orthonormalize_matrix(float matrix[16]);

#ifdef __cplusplus
}
#endif

#endif
