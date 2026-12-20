#include "math/euler.h"

#include <math.h>

/* 0x0052A6D0 (WheelMatrix). The caller at 0x004361AA passes three consecutive
 * angles, while 0x00486525 and 0x004869A9 rotate about Z and X alone. */
Fo2EulerTerms fo2_euler_to_matrix(float out[16], float x, float y, float z)
{
    const double sin_x = sin(x);
    const double cos_x = cos(x);
    const double sin_y = sin(y);
    const double cos_z = cos(z);
    const double sin_z = sin(z);

    /* Two x87 intermediates spill to float at 0x0052A703 and 0x0052A71B.
     * Widen them again for the remaining arithmetic, as in the lift. */
    const double cos_y = (float)cos(y);
    const double sin_y_cos_x = (float)(sin_y * cos_x);
    const double sin_y_sin_x = sin_y * sin_x;

    out[0] = (float)(cos_z * cos_y);
    out[1] = (float)(sin_z * cos_y);
    out[2] = (float)-sin_y;
    out[3] = 0.0f;

    out[4] = (float)(sin_y_sin_x * cos_z - sin_z * cos_x);
    out[5] = (float)(sin_y_sin_x * sin_z + cos_z * cos_x);
    out[6] = (float)(cos_y * sin_x);
    out[7] = 0.0f;

    out[8] = (float)(sin_y_cos_x * cos_z + sin_z * sin_x);
    out[9] = (float)(sin_y_cos_x * sin_z - cos_z * sin_x);
    out[10] = (float)(cos_y * cos_x);
    out[11] = 0.0f;

    out[12] = out[13] = out[14] = 0.0f;
    out[15] = 1.0f;
    return (Fo2EulerTerms){(float)cos_y, (float)sin_y_cos_x};
}
