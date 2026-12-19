#include "math/interpolation.h"

#include <math.h>

/* 0x0052AEA0. The game uses cos(angle - pi/2) for the sine terms.
 * Its single-precision pi/2 also affects the weights at t = 0 and 1. */
void fo2_quat_slerp(float out[4], const float from[4], const float to[4], float t)
{
    const double half_pi = 0x1.921fb6p+0f;
    const double threshold = 0.0001f;
    const double dot = (double)from[2] * to[2] + (double)from[1] * to[1]
                     + (double)from[3] * to[3] + (double)from[0] * to[0];
    const double cosine = (float)dot;
    double a, b;

    if (1.0 + dot <= threshold) {
        /* Nearly antipodal. The guest pairs the components of the second
         * quaternion into two perpendicular vectors instead of dividing
         * by a vanishing sine. Keep its exact signs and input choice. */
        const double pi = 2.0 * half_pi;
        a = cos((1.0 - t) * pi - half_pi);
        b = cos(t * pi - half_pi);
        out[0] = (float)(a * from[0] - b * to[1]);
        out[1] = (float)(a * from[1] + b * to[0]);
        out[2] = (float)(a * from[2] - b * to[3]);
        out[3] = (float)(a * from[3] + b * to[2]);
        return;
    }

    if (1.0 - cosine <= threshold) {
        /* Nearly parallel. Both weights are linear. */
        a = 1.0 - t;
        b = t;
    } else {
        /* The guest CRT computes asin via sqrt and fpatan (0x0064F088).
         * The angle is saved as a float, but the reciprocal uses the
         * unrounded angle still on the x87 stack. */
        const double sine = sqrt((1.0 + cosine) * (1.0 - cosine));
        const double angle = half_pi - atan2(cosine, sine);
        const double rounded_angle = (float)angle;
        const double scale = (float)(1.0 / cos(angle - half_pi));
        a = cos((1.0 - t) * rounded_angle - half_pi) * scale;
        b = cos((double)t * rounded_angle - half_pi) * scale;
    }
    for (int i = 0; i < 4; ++i)
        out[i] = (float)(a * from[i] + b * to[i]);
}
