#include "math/quaternion.h"

#include <math.h>

/* QuatToMatrix, 0x0052A170. The guest passes out in EAX and q in ECX. */
Fo2QuaternionTerms fo2_quat_to_matrix(float out[16], const float q[4])
{
    const double x = q[0];
    out[15] = 1.0f;  /* Written before reading y, z and w in the guest. */
    const double y = q[1], z = q[2], w = q[3];
    const double twice_x = x + x;
    const double twice_y = y + y;
    const double twice_z = (float)(z + z);

    /* Each float cast models a spill to a 32-bit stack slot. The other
     * products (yy, yz, zz) stay in the lift's double-precision x87 stack.
     * For example, xy means 2*x*y throughout. */
    const double xx = (float)(twice_x * x);
    const double xy = (float)(twice_y * x);
    const double xz = (float)(twice_z * x);
    const double yy = twice_y * y;
    const double yz = twice_z * y;
    const double zz = twice_z * z;
    const double xw = (float)(twice_x * w);
    const double yw = (float)(twice_y * w);
    const double zw = (float)(twice_z * w);

    out[0] = (float)(1.0 - yy - zz);
    out[1] = (float)(xy + zw);
    out[2] = (float)(xz - yw);
    out[3] = 0.0f;

    /* At 0x0052A211 the game saves a float copy for the third row
     * while keeping the unrounded difference for the second row. */
    const double one_minus_xx = 1.0 - xx;
    out[4] = (float)(xy - zw);
    out[5] = (float)(one_minus_xx - zz);
    out[6] = (float)(xw + yz);
    out[7] = 0.0f;

    out[8]  = (float)(xz + yw);
    out[9]  = (float)(yz - xw);
    out[10] = (float)((float)one_minus_xx - yy);
    out[11] = 0.0f;
    return (Fo2QuaternionTerms){(float)twice_z, (float)xy, (float)one_minus_xx,
                                (float)xz, (float)yw, (float)xw, (float)xx};
}

/* 0x0052AD00. ECX points to the matrix, the stack argument to out. */
int fo2_matrix_to_quat(float out[4], const float matrix[16])
{
    const double trace = (double)matrix[5] + matrix[0] + matrix[10];
    if (trace > 0.0) {
        const double twice_w = sqrt(trace + 1.0);
        const double scale = 0.5 / twice_w;
        out[3] = (float)(0.5 * twice_w);
        out[0] = (float)(((double)matrix[6] - matrix[9]) * scale);
        out[1] = (float)(((double)matrix[8] - matrix[2]) * scale);
        out[2] = (float)(((double)matrix[1] - matrix[4]) * scale);
        return 3;
    }

    /* Near a half turn w can vanish. Use the largest diagonal entry
     * instead, keeping the first axis on ties. The table at 0x69DDDC
     * cycles through the remaining axes in X, Y, Z order. */
    int i = matrix[5] > matrix[0] ? 1 : 0;
    if (matrix[10] > matrix[5 * i])
        i = 2;
    const int j = (i + 1) % 3;
    const int k = (j + 1) % 3;
    const double twice_i = sqrt((double)matrix[5 * i] - matrix[5 * j] - matrix[5 * k] + 1.0);
    if (twice_i < 1e-4f) {
        out[0] = out[1] = out[2] = 0.0f;
        out[3] = 1.0f;
        return -1;
    }

    const double scale = 0.5 / twice_i;
    out[i] = (float)(0.5 * twice_i);
    out[3] = (float)(((double)matrix[4 * j + k] - matrix[4 * k + j]) * scale);
    out[j] = (float)(((double)matrix[4 * j + i] + matrix[4 * i + j]) * scale);
    out[k] = (float)(((double)matrix[4 * k + i] + matrix[4 * i + k]) * scale);
    return i;
}

/* 0x0052AE30. ECX points to out, EAX to the axis. The angle is on the stack. */
float fo2_axis_angle_to_quat(float out[4], const float axis[3], float radians)
{
    const double half_angle = 0.5 * radians;
    out[3] = (float)cos(half_angle);

    /* The game computes sine via a phase shift by binary32 pi/2
     * (0x67DCB8). Even a zero angle thus leaves a small residue. */
    const double half_pi = 0x1.921fb6p+0f;
    const double sine = cos(half_angle - half_pi);
    const double x = axis[0], y = axis[1], z = axis[2];
    const double length = sqrt(x * x + y * y + z * z);

    /* The lift skips division for zero length, then spills to float. */
    const double scale = (float)(length == 0.0 ? sine : sine / length);
    for (int i = 0; i < 3; ++i)
        out[i] = (float)(scale * axis[i]);
    return (float)scale;
}
