#include "math/matrix.h"

#include <math.h>
#include <string.h>

/* 0x0052A5E0, 0x0052A630 and 0x0052A680. The lift evaluates sin and cos
 * in double precision and rounds to float when storing each element. */
void fo2_rotation_x(float out[16], float radians)
{
    const float s = (float)sin(radians);
    const float c = (float)cos(radians);
    const float matrix[16] = {
        1,  0, 0, 0,
        0,  c, s, 0,
        0, -s, c, 0,
        0,  0, 0, 1
    };
    memcpy(out, matrix, sizeof matrix);
}

void fo2_rotation_y(float out[16], float radians)
{
    const float s = (float)sin(radians);
    const float c = (float)cos(radians);
    const float matrix[16] = {
        c, 0, -s, 0,
        0, 1,  0, 0,
        s, 0,  c, 0,
        0, 0,  0, 1
    };
    memcpy(out, matrix, sizeof matrix);
}

void fo2_rotation_z(float out[16], float radians)
{
    const float s = (float)sin(radians);
    const float c = (float)cos(radians);
    const float matrix[16] = {
         c, s, 0, 0,
        -s, c, 0, 0,
         0, 0, 1, 0,
         0, 0, 0, 1
    };
    memcpy(out, matrix, sizeof matrix);
}

/* 0x0052A790. Rodrigues' rotation formula with the cross-product
 * signs reversed relative to the game's single-axis constructors. */
Fo2AxisTerms fo2_axis_angle_to_matrix(float out[16], const float axis[3], float radians)
{
    const double x = axis[0], y = axis[1], z = axis[2];
    const double s = sin(radians), c = cos(radians), t = 1.0 - c;
    const double tx = t * x, tz = t * z;
    const double xy = tx * y;
    /* The lift spills sx and a copy of xy to float, using the rounded
     * copy only in the second row (0x0052A7B9 and 0x0052A7DD). */
    const double sx = (float)(s * x);
    const double sy = s * y, sz = s * z;

    out[0] = (float)(tx * x + c);
    out[1] = (float)(xy - sz);
    out[2] = (float)(tx * z + sy);
    out[3] = 0.0f;
    out[4] = (float)(sz + (float)xy);
    out[5] = (float)(y * y * t + c);
    out[6] = (float)(tz * y - sx);
    out[7] = 0.0f;
    out[8] = (float)(tz * x - sy);
    out[9] = (float)(sx + tz * y);
    out[10] = (float)(tz * z + c);
    out[11] = 0.0f;
    out[12] = out[13] = out[14] = 0.0f;
    out[15] = 1.0f;
    return (Fo2AxisTerms){(float)sx, (float)xy};
}

/* 0x0052A920. Read one complete row before overwriting it. */
void fo2_multiply_matrix(float out[16], const float left[16], const float right[16])
{
    for (int row = 0; row < 4; ++row) {
        const float *input = left + 4 * row;
        const double x = input[0], y = input[1], z = input[2], w = input[3];
        float result[4];
        for (int col = 0; col < 4; ++col) {
            result[col] = (float)(x * right[col]     + y * right[4 + col] +
                                  z * right[8 + col] + w * right[12 + col]);
        }
        memcpy(out + 4 * row, result, sizeof result);
    }
}

/* 0x0052A250. The same row-wise product writes directly to the left input. */
void fo2_multiply_matrix_in_place(float left[16], const float right[16])
{
    fo2_multiply_matrix(left, left, right);
}
