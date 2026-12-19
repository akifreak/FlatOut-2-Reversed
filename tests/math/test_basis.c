#include "math/basis.h"

#include <assert.h>
#include <string.h>

static void check_basis(const float out[16], const float expected[9], int in_place)
{
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col)
            assert(out[4 * row + col] == expected[3 * row + col]);
        assert(out[4 * row + 3] == (in_place ? 10 + row : 0));
    }
    for (int i = 12; i < 16; ++i)
        assert(out[i] == (in_place ? i + 1 : -i));
}

int main(void)
{
    const float left[16] = {
         1,  2,  3, 10,
         4,  5,  6, 11,
         7,  8,  9, 12,
        13, 14, 15, 16,
    };
    const float right[16] = {
        3, 1, 2, 8,
        5, 4, 0, 8,
        6, 7, 8, 8,
        2, 3, 4, 1,
    };
    const float product[9] = {31,30,26, 73,66,56, 115,102,86};
    float out[16];
    memcpy(out, left, sizeof out);
    fo2_multiply_basis_in_place(out, right);
    check_basis(out, product, 1);

    for (int i = 0; i < 16; ++i)
        out[i] = -i;
    fo2_multiply_basis(out, left, right);
    check_basis(out, product, 0);

    fo2_multiply_basis_transpose_right(out, left, right);
    check_basis(out, (float[]){11,13,44, 29,40,107, 47,67,170}, 0);

    fo2_multiply_basis_transpose_left(out, left, right);
    check_basis(out, (float[]){65,66,58, 79,78,68, 93,90,78}, 0);
    return 0;
}
