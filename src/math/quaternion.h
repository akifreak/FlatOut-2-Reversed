#ifndef FO2_MATH_QUATERNION_H
#define FO2_MATH_QUATERNION_H

#ifdef __cplusplus
extern "C" {
#endif

/* Rounded intermediate values retained by the caller. */
typedef struct { float twice_z, xy, one_minus_xx, xz, yw, xw, xx; } Fo2QuaternionTerms;

/* Update a row-major 4x4 transform from a quaternion (x, y, z, w).
 * The first three rows hold the rotated basis vectors. Translation
 * in out[12..14] is preserved. The caller supplies a unit quaternion
 * for a pure rotation, as this function does no normalization.
 */
Fo2QuaternionTerms fo2_quat_to_matrix(float out[16], const float q[4]);

/* Extract (x, y, z, w) from the rotation in a row-major 4x4 matrix.
 * The sign is chosen so w, or the largest component near a half turn,
 * is positive. Only the upper-left 3x3 block is read.
 * Returns the selected component (0..3), or -1 for the identity fallback. */
int fo2_matrix_to_quat(float out[4], const float matrix[16]);

/* Rotate about a nonzero axis in radians. The axis need not be normalized.
 * A zero axis leaves xyz at zero and w at the cosine of half the angle.
 * Returns the scale applied to the three axis components. */
float fo2_axis_angle_to_quat(float out[4], const float axis[3], float radians);

#ifdef __cplusplus
}
#endif

#endif
