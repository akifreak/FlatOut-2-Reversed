#include "math/quaternion.h"

#include <assert.h>
#include <math.h>

static void check_matrix(const float basis[9], const float expected[4])
{
    float m[16] = {
        basis[0], basis[1], basis[2], 0,
        basis[3], basis[4], basis[5], 0,
        basis[6], basis[7], basis[8], 0,
        17, 18, 19, 1,
    };
    float q[4];
    fo2_matrix_to_quat(q, m);
    for (int i = 0; i < 4; ++i)
        assert(q[i] == expected[i]);
}

int main(void)
{
    /* A quarter turn uses the positive trace branch. */
    const float s = 0x1.6a09e6p-1f;
    check_matrix((float[]){0,1,0, -1,0,0, 0,0,1}, (float[]){0,0,s,s});

    /* Each half turn requires a different dominant diagonal element. */
    check_matrix((float[]){1,0,0, 0,-1,0, 0,0,-1}, (float[]){1,0,0,0});
    check_matrix((float[]){-1,0,0, 0,1,0, 0,0,-1}, (float[]){0,1,0,0});
    check_matrix((float[]){-1,0,0, 0,-1,0, 0,0,1}, (float[]){0,0,1,0});

    /* A zero trace and three equal diagonal elements select positive X. */
    check_matrix((float[]){0,0,-1, -1,0,0, 0,1,0}, (float[]){0.5f,-0.5f,-0.5f,-0.5f});

    float q[4];
    fo2_axis_angle_to_quat(q, (float[]){3,4,0}, 0x1.921fb6p+1f);
    assert(q[0] == 0.6f && q[1] == 0.8f && q[2] == 0 && fabsf(q[3]) < 1e-7f);
    fo2_axis_angle_to_quat(q, (float[]){1,0,0}, 0.0f);
    assert(q[0] < -4.37e-8f && q[0] > -4.38e-8f && q[3] == 1.0f);
    fo2_axis_angle_to_quat(q, (float[]){0,0,0}, 0x1.921fb6p+0f);
    assert(q[0] == 0 && q[1] == 0 && q[2] == 0 && q[3] == s);
    return 0;
}
