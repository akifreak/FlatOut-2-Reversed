#include "physics/solver.h"

#include <string.h>

_Static_assert(sizeof(Fo2ConstraintRow) == 32, "constraint rows must be 32 bytes");

/* 0x00572CE0. The call at 0x005738C9 supplies body offsets +0x100
 * and +0xE0. The formula identifies them as torque and angular velocity. */
Fo2AngularMomentum fo2_subtract_gyroscopic_torque(float torque[3], const float omega[3],
                                                 const float inertia[16])
{
    const double x = omega[0], y = omega[1], z = omega[2];

    /* Angular momentum L = I * omega is stored as three floats before
     * computing the gyroscopic term omega cross L. */
    Fo2AngularMomentum result;
    float *momentum = result.vector;
    for (int i = 0; i < 3; ++i) {
        const float *row = inertia + 4 * i;
        momentum[i] = (float)(x * row[0] + y * row[1] + z * row[2]);
    }

    torque[0] = (float)(torque[0] - (y * momentum[2] - z * momentum[1]));
    torque[1] = (float)(torque[1] - (z * momentum[0] - x * momentum[2]));
    torque[2] = (float)(torque[2] - (x * momentum[1] - y * momentum[0]));
    return result;
}

/* 0x00572DA0. EDI and ESI point to the output and input cursors.
 * Each row is multiplied by the body's block-diagonal inverse mass matrix. */
void fo2_apply_inverse_mass(Fo2ConstraintRow **dst, const Fo2ConstraintRow **src,
                            int count, float inverse_mass, const float inverse_inertia[16])
{
    for (int i = 0; i < count; ++i) {
        const Fo2ConstraintRow *in = *src;
        Fo2ConstraintRow *out = *dst;
        const double x = in->angular[0], y = in->angular[1], z = in->angular[2];
        for (int col = 0; col < 3; ++col) {
            out->linear[col] = (float)((double)inverse_mass * in->linear[col]);
            out->angular[col] = (float)(x * inverse_inertia[col] + y * inverse_inertia[4 + col]
                                      + z * inverse_inertia[8 + col]);
        }
        out->linear_pad = out->angular_pad = 0.0f;
        ++(*src);
        ++(*dst);
    }
}

/* 0x00572E60. EDX points to the unscaled inverse inertia. The scaled
 * tensor and scalar are rounded to float once, before the row loop. */
Fo2ScaledMass fo2_apply_scaled_inverse_mass(Fo2ConstraintRow **dst, const Fo2ConstraintRow **src,
                                           int count, float inverse_mass,
                                           const float inverse_inertia[16], float scale)
{
    Fo2ScaledMass scaled;
    memcpy(scaled.inertia, inverse_inertia, sizeof scaled.inertia);
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            const int index = 4 * row + col;
            scaled.inertia[index] = (float)((double)inverse_inertia[index] * scale);
        }
    }
    scaled.inverse_mass = (float)((double)inverse_mass * scale);
    fo2_apply_inverse_mass(dst, src, count, scaled.inverse_mass, scaled.inertia);
    return scaled;
}
