#ifndef FO2_PHYSICS_CONSTRAINTS_H
#define FO2_PHYSICS_CONSTRAINTS_H

#include "physics/hinge.h"
#include "physics/motor.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Find two approximately unit vectors perpendicular to the unit normal.
 * The second follows the orientation of normal cross first. */
void fo2_plane_space(float first[3], float second[3], const float normal[3]);

/* The first three rows constrain the relative motion of the two anchors.
 * The caller zeroes both arrays of Jacobian rows before assembly. */
void fo2_anchor_constraints(Fo2JointRows *rows, const float anchors[8],
                            const float body_a[16], const float *body_b);

typedef struct {
    int total;
    int unbounded;
} Fo2RowCount;

/* Update the angle and limit state from the current orientations before
 * assembling the Jacobian. A missing second body attaches to the world. */
Fo2RowCount fo2_hinge_row_count(Fo2Hinge *hinge, const float quat_a[4], const float *quat_b);

/* Assemble five constraint rows, plus one if a motor or stop is active.
 * Body matrices and motion records refer to the same two bodies.
 * Pass NULL for both body_b and motion_b when attaching to the world. */
void fo2_hinge_constraints(Fo2JointRows *rows, const Fo2Hinge *hinge,
                           const float body_a[16], const float *body_b,
                           Fo2MotorBody *motion_a, Fo2MotorBody *motion_b);

#ifdef __cplusplus
}
#endif

#endif
