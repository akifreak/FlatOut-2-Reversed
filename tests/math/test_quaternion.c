#include "math/quaternion.h"

#include <assert.h>

static void check_rotation(const float q[4], const float expected[9])
{
    float m[16] = {
        99, 99, 99, 99,
        99, 99, 99, 99,
        99, 99, 99, 99,
        12, -3,  7, 99
    };
    fo2_quat_to_matrix(m, q);
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col)
            assert(m[4 * row + col] == expected[3 * row + col]);
        assert(m[4 * row + 3] == 0.0f);
    }
    assert(m[12] == 12 && m[13] == -3 && m[14] == 7 && m[15] == 1);
}

int main(void)
{
    check_rotation((float[]){0, 0, 0, 1},
                   (float[]){1, 0, 0,  0, 1, 0,  0, 0, 1});

    /* A third of a turn around (1,1,1) maps X to Y, Y to Z and Z to X. */
    check_rotation((float[]){0.5f, 0.5f, 0.5f, 0.5f},
                   (float[]){0, 1, 0,  0, 0, 1,  1, 0, 0});

    /* Unequal components expose axis swaps and accidental normalization. */
    check_rotation((float[]){1, 2, 3, 4},
                   (float[]){-25, 28, -10,  -20, -19, 20,  22, 4, -9});

    /* A quarter turn about X spills 2*x*x, whereas Z keeps 2*z*z
     * at double precision. This leaves two different diagonal residues. */
    const float s = 0x1.6a09e6p-1f;  /* sqrt(0.5), rounded to float */
    float m[16] = {0};
    fo2_quat_to_matrix(m, (float[]){s, 0, 0, s});
    assert(m[5] == 0x1p-24f);
    fo2_quat_to_matrix(m, (float[]){0, 0, s, s});
    assert(m[5] == 0x1.26055cp-25f);

    /* With y == z, the saved float copy of 1 - 2*x*x accounts for
     * the one-ULP difference between these diagonal entries. */
    fo2_quat_to_matrix(m, (float[]){0.1f, 0.1f, 0.1f, 0.0f});
    assert(m[5] == 0x1.eb851ep-1f);
    assert(m[10] == 0x1.eb8520p-1f);
    return 0;
}
