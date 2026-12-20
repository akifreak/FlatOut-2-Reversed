#include "math/conversion.h"

#include <math.h>
#include <string.h>

/* 0x00529F30. Each dot product uses the addition order of its x87
 * instructions. In particular the first row differs from the other three. */
void fo2_multiply_matrix_buffered(float out[16], const float left[16], const float right[16])
{
    float product[16];
    for (int row = 0; row < 4; ++row) {
        const float *v = left + 4 * row;
        const double x = v[0], y = v[1], z = v[2], w = v[3];
        float *r = product + 4 * row;
        if (row == 0) {
            r[0] = (float)(x * right[0] + w * right[12] + y * right[4] + z * right[8]);
            r[1] = (float)(z * right[9] + y * right[5] + w * right[13] + x * right[1]);
            r[2] = (float)(w * right[14] + x * right[2] + z * right[10] + y * right[6]);
            r[3] = (float)(z * right[11] + x * right[3] + w * right[15] + y * right[7]);
        } else {
            r[0] = (float)(w * right[12] + x * right[0] + z * right[8] + y * right[4]);
            r[1] = (float)(x * right[1] + w * right[13] + y * right[5] + z * right[9]);
            r[2] = (float)(z * right[10] + y * right[6] + x * right[2] + w * right[14]);
            r[3] = (float)(x * right[3] + w * right[15] + z * right[11] + y * right[7]);
        }
    }
    memcpy(out, product, sizeof product);
}

/* 0x0052A330. Invert the linear part R by its adjugate and determinant.
 * As in the game, a singular input reaches the reciprocal unguarded. */
void fo2_invert_affine(float out[16], const float in[16])
{
    const double a = in[0], b = in[1], c = in[2];
    const double d = in[4], e = in[5], f = in[6];
    const double g = in[8], h = in[9], i = in[10];
    const double tx = in[12], ty = in[13], tz = in[14];
    const double det = g*f*b + i*e*a + d*c*h - g*c*e - i*d*b - f*a*h;
    const double scale = 1.0 / det;

    /* Only the first column stays in double precision for -t * inverse(R).
     * The other two columns are reloaded from 32-bit stack slots. */
    const double inv00 = (i*e - f*h) * scale;
    const double inv10 = (g*f - i*d) * scale;
    const double inv20 = (d*h - g*e) * scale;

    out[0]  = (float)inv00;
    out[1]  = (float)((c*h - i*b) * scale);
    out[2]  = (float)((f*b - c*e) * scale);
    out[3]  = in[3];
    out[4]  = (float)inv10;
    out[5]  = (float)((i*a - g*c) * scale);
    out[6]  = (float)((d*c - f*a) * scale);
    out[7]  = in[7];
    out[8]  = (float)inv20;
    out[9]  = (float)((g*b - a*h) * scale);
    out[10] = (float)((e*a - d*b) * scale);
    out[11] = in[11];
    out[12] = (float)-(tx * inv00  + tz * inv20   + ty * inv10);
    out[13] = (float)-(tx * out[1] + tz * out[9]  + ty * out[5]);
    out[14] = (float)-(tx * out[2] + tz * out[10] + ty * out[6]);
    out[15] = in[15];
}

/* 0x0052A300. The original delegates to 0x0052A330 with a stack buffer. */
void fo2_invert_affine_in_place(float matrix[16])
{
    float inverse[16];
    fo2_invert_affine(inverse, matrix);
    memcpy(matrix, inverse, sizeof inverse);
}

static double inverse_length(const float v[3])
{
    const double x = v[0], y = v[1], z = v[2];
    return 1.0 / sqrt(x*x + y*y + z*z);
}

/* 0x0052A4B0. Gram-Schmidt on the first two rows, then a cross product. */
float fo2_orthonormalize_matrix(float matrix[16])
{
    float *first = matrix, *second = matrix + 4, *third = matrix + 8;
    const double scale = inverse_length(first);
    const double x = scale * first[0];
    const double y = (float)(scale * first[1]);
    const double z = (float)(scale * first[2]);
    first[0] = (float)x;
    first[1] = (float)y;
    first[2] = (float)z;

    /* Remove the component parallel to the first row. The lift keeps x
     * in the x87 stack but spills the dot product and the Z correction. */
    const double dot = (float)(z * second[2] + y * second[1] + x * second[0]);
    second[0] = (float)(second[0] - x * dot);
    second[1] = (float)(second[1] - y * dot);
    const float correction = (float)(z * dot);
    second[2] = second[2] - correction;
    const double second_scale = inverse_length(second);
    for (int j = 0; j < 3; ++j)
        second[j] = (float)(second_scale * second[j]);

    for (int j = 0; j < 3; ++j) {
        const int next = (j + 1) % 3, last = (j + 2) % 3;
        third[j] = (float)((double)first[next] * second[last] -
                           (double)first[last] * second[next]);
    }
    return correction;
}
