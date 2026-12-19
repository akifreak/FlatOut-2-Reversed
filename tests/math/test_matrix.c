#include "math/matrix.h"
#include "math/euler.h"

#include <assert.h>
#include <math.h>

static void check_matrix(const float actual[16], const float expected[16])
{
    for (int i = 0; i < 16; ++i)
        assert(fabsf(actual[i] - expected[i]) < 2e-6f);
}

int main(void)
{
    const float quarter_turn = 1.570796327f;
    float m[16], next[16], combined[16];
    fo2_rotation_x(m, quarter_turn);
    check_matrix(m, (float[16]){1,0,0,0, 0,0,1,0, 0,-1,0,0, 0,0,0,1});
    fo2_rotation_y(m, quarter_turn);
    check_matrix(m, (float[16]){0,0,-1,0, 0,1,0,0, 1,0,0,0, 0,0,0,1});
    fo2_rotation_z(m, quarter_turn);
    check_matrix(m, (float[16]){0,1,0,0, -1,0,0,0, 0,0,1,0, 0,0,0,1});

    /* A perspective column makes an accidental affine multiply visible. */
    float left[16] = {1,0,0,0, 0,1,0,0, 0,0,1,0, 2,3,4,1};
    const float right[16] = {2,0,0,0, 0,3,0,0, 0,0,4,1, 0,0,-1,0};
    fo2_multiply_matrix_in_place(left, right);
    check_matrix(left, (float[16]){2,0,0,0, 0,3,0,0, 0,0,4,1, 4,9,15,4});

    /* The combined routine rounds at different points from three separate
     * rotations. Check the rotation order with a tolerance here. */
    fo2_rotation_x(m, 0.4f);
    fo2_rotation_y(next, -1.3f);
    fo2_multiply_matrix_in_place(m, next);
    fo2_rotation_z(next, 2.2f);
    fo2_multiply_matrix_in_place(m, next);
    fo2_euler_to_matrix(combined, 0.4f, -1.3f, 2.2f);
    check_matrix(m, combined);
    return 0;
}
