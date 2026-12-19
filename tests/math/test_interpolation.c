#include "math/interpolation.h"

#include <assert.h>
#include <math.h>

int main(void)
{
    const float identity[4] = {0, 0, 0, 1};
    const float half_turn[4] = {0, 0, 1, 0};
    float q[4];
    fo2_quat_slerp(q, identity, half_turn, 0.5f);
    assert(q[0] == 0 && q[1] == 0);
    assert(fabsf(q[2] - sqrtf(0.5f)) < 1e-6f && q[2] == q[3]);

    const float nearby[4] = {0.01f, 0, 0, 0.99995f};
    fo2_quat_slerp(q, identity, nearby, 0.25f);
    assert(q[0] == 0.0025f && q[3] == (float)(0.75 + 0.25 * nearby[3]));

    /* With opposite signs the original takes its perpendicular branch.
     * At t = 1/2 both weights are one. There is no final normalization. */
    fo2_quat_slerp(q, identity, (float[4]){0, 0, 0, -1}, 0.5f);
    assert(q[0] == 0 && q[1] == 0 && q[2] == 1 && q[3] == 1);
    return 0;
}
