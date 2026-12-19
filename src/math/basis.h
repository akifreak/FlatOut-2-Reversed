#ifndef FO2_MATH_BASIS_H
#define FO2_MATH_BASIS_H

#ifdef __cplusplus
extern "C" {
#endif

/* The basis is the upper-left 3x3 block of a row-major 4x4 transform.
 * All four operations preserve the entire destination translation row.
 * The game writes one row at a time. If an input overlaps the destination,
 * later rows can therefore read earlier results. */

/* left = left * right. The fourth column is preserved as well. */
void fo2_multiply_basis_in_place(float left[16], const float right[16]);

/* These three variants set out[3], out[7] and out[11] to zero. */
void fo2_multiply_basis(float out[16], const float left[16], const float right[16]);
void fo2_multiply_basis_transpose_right(float out[16], const float left[16], const float right[16]);
void fo2_multiply_basis_transpose_left(float out[16], const float left[16], const float right[16]);

#ifdef __cplusplus
}
#endif

#endif
