#ifndef FO2_MATH_INTERPOLATION_H
#define FO2_MATH_INTERPOLATION_H

#ifdef __cplusplus
extern "C" {
#endif

/* Interpolate two unit quaternions in x,y,z,w order. The signs matter.
 * The caller chooses the arc by choosing the sign of the second input.
 * t is normally in [0,1]. It is not clamped. Use a separate output buffer. */
void fo2_quat_slerp(float out[4], const float from[4], const float to[4], float t);

/* The runtime supplies its own asin to preserve the x87 call state.
 * Only the spherical path computes angle and scale. */
#define FO2_SLERP_THRESHOLD 0.0001f
typedef struct {
    double dot;
    float angle, scale;
} Fo2SlerpTerms;

Fo2SlerpTerms fo2_quat_slerp_with_asin(float out[4], const float from[4], const float to[4],
                                      float t, double (*asin_fn)(double));

#ifdef __cplusplus
}
#endif

#endif
