#include "physics/solver.h"

#include <assert.h>

static void check_vector(const float v[3], float x, float y, float z)
{
    assert(v[0] == x && v[1] == y && v[2] == z);
}

static void test_gyroscopic_torque(void)
{
    const float inertia[16] = {2,0,0,9, 0,3,0,9, 0,0,5,9, 9,9,9,9};
    float torque[3] = {20, -6, 9};
    /* L = (2,6,15), omega cross L = (12,-9,2). */
    const Fo2AngularMomentum momentum =
        fo2_subtract_gyroscopic_torque(torque, (float[]){1,2,3}, inertia);
    check_vector(momentum.vector, 2, 6, 15);
    check_vector(torque, 8, 3, 7);

    /* Rotation about a principal axis leaves torque unchanged. */
    fo2_subtract_gyroscopic_torque(torque, (float[]){0,0,3}, inertia);
    check_vector(torque, 8, 3, 7);
}

static void test_rows(void)
{
    /* An asymmetric test matrix distinguishes row and column products. */
    const float matrix[16] = {1,2,3,0, 4,5,6,0, 7,8,9,0, 0,0,0,1};
    Fo2ConstraintRow rows[2] = {
        {{2,4,6}, 9, {1,2,3}, 9},
        {{-8,0,4}, 9, {-2,1,1}, 9},
    };
    const Fo2ConstraintRow *src = rows;
    Fo2ConstraintRow *dst = rows;
    fo2_apply_inverse_mass(&dst, &src, 0, 0.5f, matrix);
    assert(src == rows && dst == rows);
    fo2_apply_inverse_mass(&dst, &src, 2, 0.5f, matrix);
    assert(src == rows + 2 && dst == rows + 2);
    check_vector(rows[0].linear, 1, 2, 3);
    check_vector(rows[0].angular, 30, 36, 42);
    check_vector(rows[1].linear, -4, 0, 2);
    check_vector(rows[1].angular, 9, 9, 9);
    for (int i = 0; i < 2; ++i)
        assert(rows[i].linear_pad == 0 && rows[i].angular_pad == 0);
}

static void test_scaling_order(void)
{
    /* Scaling the finished row instead changes the result by one ULP. */
    const float matrix[16] = {1.1f};
    const Fo2ConstraintRow input = {{1.6f,0,0}, 0, {1.6f,0,0}, 0};
    Fo2ConstraintRow output;
    const Fo2ConstraintRow *src = &input;
    Fo2ConstraintRow *dst = &output;
    const Fo2ScaledMass scaled = fo2_apply_scaled_inverse_mass(&dst, &src, 1, 1.1f, matrix, 1.3f);
    assert(scaled.inverse_mass == 1.1f * 1.3f);
    assert(scaled.inertia[0] == scaled.inverse_mass);
    check_vector(output.linear, 0x1.24dd2ep+1f, 0, 0);
    check_vector(output.angular, 0x1.24dd2ep+1f, 0, 0);
}

int main(void)
{
    test_gyroscopic_torque();
    test_rows();
    test_scaling_order();
    return 0;
}
