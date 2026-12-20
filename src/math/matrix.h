#ifndef FO2_MATH_MATRIX_H
#define FO2_MATH_MATRIX_H

#ifdef __cplusplus
extern "C" {
#endif

/* Row-major 4x4 matrices acting on row vectors. Angles are in radians.
 * Each constructor replaces all 16 entries, including the translation. */
void fo2_rotation_x(float out[16], float radians);
void fo2_rotation_y(float out[16], float radians);
void fo2_rotation_z(float out[16], float radians);

/* Rounded intermediate values retained by the caller. */
typedef struct { float sx, xy; } Fo2AxisTerms;

/* Use a unit axis in a separate buffer. For the same positive axis the
 * angle here has the opposite sign to the X/Y/Z constructors above. */
Fo2AxisTerms fo2_axis_angle_to_matrix(float out[16], const float axis[3], float radians);

/* out = left * right, including the perspective column. The in-place
 * variant writes to left. Keep out separate from right for a normal
 * product. With out == right, later rows read earlier results. */
void fo2_multiply_matrix(float out[16], const float left[16], const float right[16]);
void fo2_multiply_matrix_in_place(float left[16], const float right[16]);

#ifdef __cplusplus
}
#endif

#endif
