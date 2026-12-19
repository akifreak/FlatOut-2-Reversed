#include "math/basis.h"

enum product {
    IN_PLACE,
    NORMAL,
    TRANSPOSE_RIGHT,
    TRANSPOSE_LEFT
};

static void multiply(float out[16], const float left[16], const float right[16], enum product mode)
{
    for (int row = 0; row < 3; ++row) {
        float result[3];
        for (int col = 0; col < 3; ++col) {
            /* Transposing either operand swaps its row and column indices. */
            double terms[3];
            for (int k = 0; k < 3; ++k) {
                const double a = left[mode == TRANSPOSE_LEFT ? 4 * k + row : 4 * row + k];
                const double b = right[mode == TRANSPOSE_RIGHT ? 4 * col + k : 4 * k + col];
                terms[k] = a * b;
            }
            result[col] = (float)(terms[0] + terms[1] + terms[2]);
        }

        /* All three products finish before the first store of each row. */
        for (int col = 0; col < 3; ++col)
            out[4 * row + col] = result[col];
        if (mode != IN_PLACE)
            out[4 * row + 3] = 0.0f;
    }
}

/* 0x0052AB10. ECX is both destination and left operand. */
void fo2_multiply_basis_in_place(float left[16], const float right[16])
{
    multiply(left, left, right, IN_PLACE);
}

/* 0x0052AB80. ECX is the destination. Both operands are stack arguments. */
void fo2_multiply_basis(float out[16], const float left[16], const float right[16])
{
    multiply(out, left, right, NORMAL);
}

/* 0x0052AC00. Dot each left row with each right row. */
void fo2_multiply_basis_transpose_right(float out[16], const float left[16], const float right[16])
{
    multiply(out, left, right, TRANSPOSE_RIGHT);
}

/* 0x0052AC80. Dot each left column with each right column. */
void fo2_multiply_basis_transpose_left(float out[16], const float left[16], const float right[16])
{
    multiply(out, left, right, TRANSPOSE_LEFT);
}
