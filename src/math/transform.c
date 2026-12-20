#include "math/transform.h"

/* Both affine products share the same arithmetic on the first three columns. */
static void multiply_affine_xyz(float out[16], const float left[16], const float right[16])
{
    /* The lift keeps the three dot products in double until each row is complete. */
    for (int row = 0; row < 4; ++row) {
        const int base = 4 * row;
        const double x = left[base];
        const double y = left[base + 1];
        const double z = left[base + 2];
        float result[3];
        for (int col = 0; col < 3; ++col) {
            result[col] = (float)(x * right[col] + y * right[4 + col] + z * right[8 + col]);
        }

        out[base] = result[0];
        out[base + 1] = result[1];
        out[base + 2] = result[2];
    }

    /* 0x0052AAE4 reloads the rounded fourth row before adding translation. */
    const double tx = (double)out[12] + right[12];
    const double ty = (double)out[13] + right[13];
    const double tz = (double)out[14] + right[14];
    out[12] = (float)tx;
    out[13] = (float)ty;
    out[14] = (float)tz;
}

/* 0x0052A9E0. The in-place version leaves the last column untouched. */
void fo2_multiply_affine_in_place(float left[16], const float right[16])
{
    multiply_affine_xyz(left, left, right);
}

/* 0x0052AA70. ECX points to out, the two stack arguments to left and right. */
void fo2_multiply_affine(float out[16], const float left[16], const float right[16])
{
    multiply_affine_xyz(out, left, right);
    out[3] = out[7] = out[11] = 0.0f;
    out[15] = 1.0f;
}

/* 0x0052A850. EAX holds the reference frame, the stack holds out and transform.
 * The inverse of a rigid frame [R, t] uses transpose(R) and -t * transpose(R). */
Fo2RigidInverse fo2_relative_transform(float out[16], const float transform[16],
                                       const float frame[16])
{
    const double x = frame[12], y = frame[13], z = frame[14];
    /* The three dot products add their components in different orders. */
    const Fo2RigidInverse inverse = {.matrix = {
        frame[0], frame[4], frame[8],  0,
        frame[1], frame[5], frame[9],  0,
        frame[2], frame[6], frame[10], 0,
        (float)-(x * frame[0] + y * frame[1] + z * frame[2]),
        (float)-(x * frame[4] + z * frame[6] + y * frame[5]),
        (float)-(y * frame[9] + z * frame[10] + x * frame[8]),
        1
    }};
    fo2_multiply_affine(out, transform, inverse.matrix);
    return inverse;
}

void fo2_transform_point(float out[3], const float transform[16], const float point[3])
{
    /* All three sums stay in x87 registers until the point is complete. */
    const double x = point[0], y = point[1], z = point[2];
    double result[3];
    for (int col = 0; col < 3; ++col)
        result[col] = x * transform[col] + y * transform[4 + col] + z * transform[8 + col]
                      + transform[12 + col];
    for (int col = 0; col < 3; ++col)
        out[col] = (float)result[col];
}
