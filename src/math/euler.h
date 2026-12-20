#ifndef FO2_MATH_EULER_H
#define FO2_MATH_EULER_H

#ifdef __cplusplus
extern "C" {
#endif

/* Rounded intermediate values retained by the caller. */
typedef struct { float cos_y, sin_y_cos_x; } Fo2EulerTerms;

/* Build a row-major 4x4 rotation matrix. Angles are in radians.
 * A row vector v transforms as v * Rx(x) * Ry(y) * Rz(z). */
Fo2EulerTerms fo2_euler_to_matrix(float out[16], float x, float y, float z);

#ifdef __cplusplus
}
#endif

#endif
