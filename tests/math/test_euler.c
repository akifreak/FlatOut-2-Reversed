#include "math/euler.h"

#include <assert.h>
#include <math.h>

static void check_rotation(float x, float y, float z, const float expected[9])
{
    float m[16];
    for (int i = 0; i < 16; ++i)
        m[i] = NAN;

    fo2_euler_to_matrix(m, x, y, z);
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col)
            assert(fabsf(m[4 * row + col] - expected[3 * row + col]) < 1e-6f);
        assert(m[4 * row + 3] == 0.0f);
        assert(m[12 + row] == 0.0f);
    }
    assert(m[15] == 1.0f);
}

int main(void)
{
    const float quarter = 1.57079632679f;
    check_rotation(0, 0, 0, (float[]){1,0,0, 0,1,0, 0,0,1});
    check_rotation(quarter, 0, 0, (float[]){1,0,0, 0,0,1, 0,-1,0});
    check_rotation(0, quarter, 0, (float[]){0,0,-1, 0,1,0, 1,0,0});
    check_rotation(0, 0, quarter, (float[]){0,1,0, -1,0,0, 0,0,1});

    /* X then Y maps the Y basis vector to X. Reversing the order gives Z. */
    check_rotation(quarter, quarter, 0, (float[]){0,0,-1, 1,0,0, 0,-1,0});

    /* Each of the two intermediate float stores changes a result by one ULP. */
    float m[16];
    fo2_euler_to_matrix(m, 0.5f, 1.0f, 1.5f);
    assert(m[0] == 0x1.39180ap-5f);
    assert(m[9] == 0x1.67c7ecp-1f);
    return 0;
}
