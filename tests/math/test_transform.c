#include "math/transform.h"

#include <assert.h>
#include <string.h>

static void check_matrix(const float actual[16], const float expected[16])
{
    for (int i = 0; i < 16; ++i)
        assert(actual[i] == expected[i]);
}

static void test_composition(void)
{
    /* A quarter turn and a translation, followed by scaling and translation.
     * The last column contains deliberately invalid values in both inputs. */
    const float left[16] = {
         0, 1, 0, 9,
        -1, 0, 0, 9,
         0, 0, 1, 9,
         2, 3, 4, 9,
    };
    const float right[16] = {
        2, 0, 0, 8,
        0, 3, 0, 8,
        0, 0, 4, 8,
        5, 6, 7, 8,
    };
    const float expected[16] = {
         0,  3,  0, 0,
        -2,  0,  0, 0,
         0,  0,  4, 0,
         9, 15, 23, 1,
    };
    float out[16];
    fo2_multiply_affine(out, left, right);
    check_matrix(out, expected);

    memcpy(out, left, sizeof out);
    fo2_multiply_affine(out, out, right);
    check_matrix(out, expected);

    /* The second row now uses the new first row. The translation adds
     * the new fourth row to itself because it has overwritten right. */
    const float overwritten[16] = {
        0,  3,  0, 0,
        0, -3,  0, 0,
        0,  0,  4, 0,
        0, -6, 32, 1,
    };
    memcpy(out, right, sizeof out);
    fo2_multiply_affine(out, left, out);
    check_matrix(out, overwritten);
}

static void test_rounding(void)
{
    /* The first column sums x + y + z. Row 0 needs double intermediates,
     * row 1 needs left-to-right addition, and the translation loses the
     * low bit on store before the final cancellation. */
    const float left[16] = {
        0x1p24f,        1, -0x1p24f, 0,
        0x1p54f, -0x1p54f,        1, 0,
              0,        0,        1, 0,
        0x1p24f,        1,        0, 1,
    };
    const float right[16] = {
               1, 0, 0, 0,
               1, 0, 0, 0,
               1, 0, 0, 0,
        -0x1p24f, 0, 0, 1,
    };
    const float expected[16] = {
        1, 0, 0, 0,
        1, 0, 0, 0,
        1, 0, 0, 0,
        0, 0, 0, 1,
    };
    float out[16];
    fo2_multiply_affine(out, left, right);
    check_matrix(out, expected);
}

int main(void)
{
    test_composition();
    test_rounding();
    return 0;
}
