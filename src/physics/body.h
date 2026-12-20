#ifndef FO2_PHYSICS_BODY_H
#define FO2_PHYSICS_BODY_H

#ifdef __cplusplus
extern "C" {
#endif

/* Bodies are represented by their row-major 4x4 world transforms.
 * The first three rows are the body's unit axes in world space. */
void fo2_body_local_vector(float out[3], const float body[16], const float vector[3]);
typedef struct {
    float unit[3], inverse_length;
} Fo2JointAxis;

Fo2JointAxis fo2_normalize_joint_axis(const float axis[3]);

/* A joint stores two XYZ anchors, four floats apart. With no body B the
 * second anchor remains in world space and its fourth float becomes zero.
 * With no body A the routine leaves both anchors untouched. */
void fo2_joint_local_anchors(float out[8], const float *body_a, const float *body_b,
                             const float point[3]);

/* Convert a nonzero world axis to unit directions in each body's frame.
 * Either output may be null. With no body B the second output keeps
 * the original length. With no body A neither output changes. */
Fo2JointAxis fo2_joint_local_axes(float *axis_a, float *axis_b, const float *body_a,
                          const float *body_b, const float axis[3]);

/* Signed joint rotation in radians. The reference axis selects the
 * sign of the rotation represented by the relative quaternion (x,y,z,w). */
double fo2_joint_axis_angle(const float quat[4], const float axis[3]);

#ifdef __cplusplus
}
#endif

#endif
