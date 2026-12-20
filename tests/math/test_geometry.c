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

static void test_system(void)
{
    const Fo2ConstraintRow left[2] = {{{1, 2, 0}, 0, {0, 0, 1}, 0}, {{0, 1, 0}, 0, {2, 0, 0}, 0}};
    const Fo2ConstraintRow right[2] = {{{3, 0, 0}, 0, {0, 0, 4}, 0}, {{1, 1, 1}, 0, {1, 1, 1}, 0}};
    Fo2SolverMatrixRow matrix[2];
    for (int i = 0; i < 16; ++i)
        matrix[i / 8][i % 8] = -1;
    fo2_set_constraint_matrix(matrix, left, right, 2);
    assert(matrix[0][0] == 7 && matrix[0][1] == 4 && matrix[1][0] == 4 && matrix[1][1] == 3);
    assert(matrix[0][2] == -1 && matrix[1][7] == -1);
    /* The diagonal receives the added value twice. */
    fo2_add_constraint_matrix(matrix, left, right, 2);
    assert(matrix[0][0] == 21 && matrix[0][1] == 8 && matrix[1][0] == 8 && matrix[1][1] == 9);

    const Fo2ConstraintRow velocity[2] = {{{1, 1, 1}, 0, {1, 1, 1}, 0}, {{1, 0, 0}, 0, {0, 0, 1}, 0}};
    const float bias[2] = {10, 20};
    float out[3] = {-1, -1, -1};
    fo2_constraint_rhs(out, bias, 2, 2, left, &velocity[0]);
    assert(out[0] == 16 && out[1] == 37 && out[2] == -1);
    fo2_constraint_rhs_pair(out, left, bias, 2, 2, velocity, right);
    assert(out[0] == 9 && out[1] == 35 && out[2] == -1);

    Fo2RigidBody body = {0};
    body.force[0] = body.force[1] = body.force[2] = 1;
    Fo2ConstraintRow applied;
    const float lambda[5] = {1, 2, 1, 1, 1};
    fo2_apply_constraint_impulse(&body, &applied, left, lambda, 0.5f, 2);
    check_vector(applied.linear, 0.5f, 2, 0);
    check_vector(applied.angular, 2, 0, 0.5f);
    assert(applied.linear_pad == 0 && applied.angular_pad == 0);
    check_vector(body.force, 1.5f, 3, 1);
    check_vector(body.torque, 2, 0, 0.5f);

    /* Five rows: one block of four and one single row. */
    const Fo2ConstraintRow ones[5] = {velocity[0], velocity[0], velocity[0], velocity[0], velocity[0]};
    const float unit[5] = {1, 1, 1, 1, 1};
    body = (Fo2RigidBody){0};
    fo2_apply_constraint_impulse(&body, &applied, ones, unit, 1, 5);
    check_vector(body.force, 5, 5, 5);
    check_vector(body.torque, 5, 5, 5);
}

/* At 2^24 a float rounds an increment of one away. These cases distinguish
 * the solver's float stores from the calculations it keeps in double. */
static void test_rounding(void)
{
    const float large = 0x1p24f;
    const Fo2ConstraintRow unit = {{1, 1, 1}, 0, {1, 1, 1}, 0};

    /* The two diagonal additions round separately. */
    Fo2SolverMatrixRow matrix[1] = {{large}};
    const Fo2ConstraintRow axis = {.linear = {1, 0, 0}};
    fo2_add_constraint_matrix(matrix, &axis, &axis, 1);
    assert(matrix[0][0] == large);

    /* No float store between the two bodies: (large + 1) - large. */
    const Fo2ConstraintRow velocity[2] = {{.linear = {-1, 0, 0}}, {.linear = {large, 0, 0}}};
    float out;
    fo2_constraint_rhs_pair(&out, &axis, &large, 1, 1, velocity, &axis);
    assert(out == 1);

    /* The fourth row adds one after the block's last float store for x.
     * Only force.x retains that bit when the initial force cancels large. */
    const Fo2ConstraintRow rows[4] = {unit, unit, unit, unit};
    const float lambda[4] = {large - 2, 1, 1, 1};
    Fo2RigidBody body = {.force = {-large, -large, -large}, .torque = {-large, -large, -large}};
    Fo2ConstraintRow applied;
    const float block_x = fo2_apply_constraint_impulse(&body, &applied, rows, lambda, 1, 4);
    assert(block_x == large);
    check_vector(applied.linear, large, large, large);
    check_vector(applied.angular, large, large, large);
    check_vector(body.force, 1, 0, 0);
    check_vector(body.torque, 0, 0, 0);
}

int main(void)
{
    test_rounding();
    test_system();
    test_gyroscopic_torque();
    test_rows();
    test_scaling_order();
    return 0;
}
