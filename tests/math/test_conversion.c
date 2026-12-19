#include "math/conversion.h"

#include <assert.h>
#include <math.h>
#include <string.h>

static void check_matrix(const float actual[16], const float expected[16])
{
    for (int i = 0; i < 16; ++i)
        assert(actual[i] == expected[i]);
}

static void test_product(void)
{
    float m[16] = {
        1, 2, 0, 0,
        0, 1, 0, 3,
        0, 0, 1, 0,
        4, 0, 0, 1
    };
    fo2_multiply_matrix_buffered(m, m, m);
    check_matrix(m, (float[]){
         1, 4, 0, 6,
        12, 1, 0, 6,
         0, 0, 1, 0,
         8, 8, 0, 1
    });

    /* Each of the first two rows produces the same four terms for
     * column zero. Only the first row loses 1 to cancellation. */
    const float left[16] = {1,1,1,1, 1,1,1,1};
    const float right[16] = { [0] = 0x1p60f, [4] = 1, [8] = -0x1p60f };
    fo2_multiply_matrix_buffered(m, left, right);
    assert(m[0] == 0 && m[4] == 1);
}

static void test_inverse(void)
{
    /* Scale, shear, reflection and translation. */
    const float original[16] = {
        2, 1,  0,    0,
        0, 1,  0,    0,
        0, 0, -0.5f, 0,
        6, 4, -3,    1
    };
    float m[16];
    fo2_invert_affine(m, original);
    check_matrix(m, (float[]){
        0.5f, -0.5f,  0, 0,
        0,     1,     0, 0,
        0,     0,    -2, 0,
       -3,    -1,    -6, 1
    });
    fo2_invert_affine_in_place(m);
    check_matrix(m, original);

    /* The implementation also preserves nonstandard last columns. */
    float input[16];
    memcpy(input, original, sizeof input);
    input[3] = 5;
    input[7] = 6;
    input[11] = 7;
    input[15] = 8;
    fo2_invert_affine(m, input);
    assert(m[3] == 5 && m[7] == 6 && m[11] == 7 && m[15] == 8);
}

static void test_orthonormalize(void)
{
    float m[16] = {
        0, 2, 0, 5,
        0, 3, 4, 6,
       -9, 0, 0, 7,
        1, 2, 3, 1
    };
    fo2_orthonormalize_matrix(m);
    check_matrix(m, (float[]){
        0, 1, 0, 5,
        0, 0, 1, 6,
        1, 0, 0, 7,
        1, 2, 3, 1
    });

    float skew[16] = {3,4,5,0, -2,1,7,0};
    fo2_orthonormalize_matrix(skew);
    for (int row = 0; row < 3; ++row) {
        for (int other = 0; other <= row; ++other) {
            double dot = 0;
            for (int k = 0; k < 3; ++k)
                dot += (double)skew[4*row + k] * skew[4*other + k];
            assert(fabs(dot - (row == other)) < 1e-6);
        }
    }
}

int main(void)
{
    test_product();
    test_inverse();
    test_orthonormalize();
    return 0;
}
