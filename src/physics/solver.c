#include "physics/solver.h"

#include <string.h>

#include "math/basis.h"

_Static_assert(sizeof(Fo2ConstraintRow) == 32, "constraint rows must be 32 bytes");

/* 0x00572CE0. The call at 0x005738C9 supplies body offsets +0x100
 * and +0xE0. The formula identifies them as torque and angular velocity. */
Fo2AngularMomentum fo2_subtract_gyroscopic_torque(float torque[3], const float omega[3],
                                                 const float inertia[16])
{
    const double x = omega[0], y = omega[1], z = omega[2];

    /* Angular momentum L = I * omega is stored as three floats before
     * computing the gyroscopic term omega cross L. */
    Fo2AngularMomentum result;
    float *momentum = result.vector;
    for (int i = 0; i < 3; ++i) {
        const float *row = inertia + 4 * i;
        momentum[i] = (float)(x * row[0] + y * row[1] + z * row[2]);
    }

    torque[0] = (float)(torque[0] - (y * momentum[2] - z * momentum[1]));
    torque[1] = (float)(torque[1] - (z * momentum[0] - x * momentum[2]));
    torque[2] = (float)(torque[2] - (x * momentum[1] - y * momentum[0]));
    return result;
}

/* 0x00572DA0. EDI and ESI point to the output and input cursors.
 * Each row is multiplied by the body's block-diagonal inverse mass matrix. */
void fo2_apply_inverse_mass(Fo2ConstraintRow **dst, const Fo2ConstraintRow **src,
                            int count, float inverse_mass, const float inverse_inertia[16])
{
    for (int i = 0; i < count; ++i) {
        const Fo2ConstraintRow *in = *src;
        Fo2ConstraintRow *out = *dst;
        const double x = in->angular[0], y = in->angular[1], z = in->angular[2];
        for (int col = 0; col < 3; ++col) {
            out->linear[col] = (float)((double)inverse_mass * in->linear[col]);
            out->angular[col] = (float)(x * inverse_inertia[col] + y * inverse_inertia[4 + col]
                                      + z * inverse_inertia[8 + col]);
        }
        out->linear_pad = out->angular_pad = 0.0f;
        ++(*src);
        ++(*dst);
    }
}

/* 0x00572E60. EDX points to the unscaled inverse inertia. The scaled
 * tensor and scalar are rounded to float once, before the row loop. */
Fo2ScaledMass fo2_apply_scaled_inverse_mass(Fo2ConstraintRow **dst, const Fo2ConstraintRow **src,
                                           int count, float inverse_mass,
                                           const float inverse_inertia[16], float scale)
{
    Fo2ScaledMass scaled;
    memcpy(scaled.inertia, inverse_inertia, sizeof scaled.inertia);
    for (int row = 0; row < 3; ++row) {
        for (int col = 0; col < 3; ++col) {
            const int index = 4 * row + col;
            scaled.inertia[index] = (float)((double)inverse_inertia[index] * scale);
        }
    }
    scaled.inverse_mass = (float)((double)inverse_mass * scale);
    fo2_apply_inverse_mass(dst, src, count, scaled.inverse_mass, scaled.inertia);
    return scaled;
}

_Static_assert(sizeof(Fo2SolverMatrixRow) == 32, "matrix rows must be 32 bytes");

/* Six products, summed in order and rounded once by the caller. */
static double row_dot(const Fo2ConstraintRow *a, const Fo2ConstraintRow *b)
{
    double sum = (double)a->linear[0] * b->linear[0];
    sum += (double)a->linear[1] * b->linear[1];
    sum += (double)a->linear[2] * b->linear[2];
    sum += (double)a->angular[0] * b->angular[0];
    sum += (double)a->angular[1] * b->angular[1];
    sum += (double)a->angular[2] * b->angular[2];
    return sum;
}

/* 0x005720A0. ECX holds left; the matrix, right and count are stack
 * arguments in that order. */
void fo2_set_constraint_matrix(Fo2SolverMatrixRow *matrix, const Fo2ConstraintRow *left,
                               const Fo2ConstraintRow *right, int count)
{
    for (int i = 0; i < count; ++i) {
        for (int j = i; j < count; ++j) {
            const float value = (float)row_dot(&right[j], &left[i]);
            matrix[j][i] = value;
            matrix[i][j] = value;
        }
    }
}

/* 0x00572250. Like 0x005720A0, but adds to both halves. The upper half is
 * updated first, so each diagonal entry receives the value twice. */
void fo2_add_constraint_matrix(Fo2SolverMatrixRow *matrix, const Fo2ConstraintRow *left,
                               const Fo2ConstraintRow *right, int count)
{
    for (int i = 0; i < count; ++i) {
        for (int j = i; j < count; ++j) {
            const double value = row_dot(&right[j], &left[i]);
            matrix[i][j] = (float)(matrix[i][j] + value);
            matrix[j][i] = (float)(matrix[j][i] + value);
        }
    }
}

/* Subtract the six products of one row, in order. */
static double subtract_row(double value, const Fo2ConstraintRow *row, const Fo2ConstraintRow *velocity)
{
    value -= (double)row->linear[0] * velocity->linear[0];
    value -= (double)row->linear[1] * velocity->linear[1];
    value -= (double)row->linear[2] * velocity->linear[2];
    value -= (double)row->angular[0] * velocity->angular[0];
    value -= (double)row->angular[1] * velocity->angular[1];
    value -= (double)row->angular[2] * velocity->angular[2];
    return value;
}

/* 0x00572420. EAX holds rows and ECX the velocity; out, bias, scale and
 * count are stack arguments. */
void fo2_constraint_rhs(float *out, const float *bias, float scale, int count,
                        const Fo2ConstraintRow *rows, const Fo2ConstraintRow *velocity)
{
    for (int i = 0; i < count; ++i)
        out[i] = (float)subtract_row((double)scale * bias[i], &rows[i], velocity);
}

/* 0x005725B0. EAX holds the velocity pair and EDX the second body's rows;
 * out, rows_a, bias, scale and count are stack arguments. */
void fo2_constraint_rhs_pair(float *out, const Fo2ConstraintRow *rows_a, const float *bias, float scale,
                             int count, const Fo2ConstraintRow velocity[2],
                             const Fo2ConstraintRow *rows_b)
{
    for (int i = 0; i < count; ++i) {
        const double value = subtract_row((double)scale * bias[i], &rows_a[i], &velocity[0]);
        out[i] = (float)subtract_row(value, &rows_b[i], &velocity[1]);
    }
}

typedef struct {
    double x; /* kept on the x87 stack */
    float y, z;
    float block_x; /* x in a float local in the middle of each block */
} ImpulseSum;

/* One half (linear or angular) of sum(lambda[i] * rows[i]), with the
 * roundings of the exe's loop unrolled by four: x stays on the x87 stack
 * except in the middle of each block, y and z go through float locals. */
static ImpulseSum impulse_sum(const Fo2ConstraintRow *rows, const float *lambda, int count, int angular)
{
    ImpulseSum s = {0.0, 0.0f, 0.0f, 0.0f};
#define AXIS(i) (angular ? rows[i].angular : rows[i].linear)
    int i = 0;
    for (; i + 4 <= count; i += 4) {
        const float *r0 = AXIS(i), *r1 = AXIS(i + 1), *r2 = AXIS(i + 2), *r3 = AXIS(i + 3);
        const double l0 = lambda[i], l1 = lambda[i + 1], l2 = lambda[i + 2], l3 = lambda[i + 3];
        s.x += l0 * r0[0];
        double y = s.y + l0 * r0[1];
        s.z = (float)(s.z + l0 * r0[2]);

        float x = (float)(s.x + l1 * r1[0]);
        y += l1 * r1[1];
        const double z = s.z + l1 * r1[2];

        x = (float)(x + l2 * r2[0]);
        s.y = (float)(y + l2 * r2[1]);
        s.z = (float)(z + l2 * r2[2]);

        s.block_x = x;
        s.x = x + l3 * r3[0];
        s.y = (float)(s.y + l3 * r3[1]);
        s.z = (float)(s.z + l3 * r3[2]);
    }
    for (; i < count; ++i) {
        const float *r = AXIS(i);
        const double l = lambda[i];
        s.x += l * r[0];
        s.y = (float)(s.y + l * r[1]);
        s.z = (float)(s.z + l * r[2]);
    }
#undef AXIS
    return s;
}

/* 0x00572850. EDI holds count; body, applied, rows, lambda and scale are
 * stack arguments. The force's x adds the unrounded product, all other
 * components add the rounded values stored in applied. */
float fo2_apply_constraint_impulse(Fo2RigidBody *body, Fo2ConstraintRow *applied,
                                  const Fo2ConstraintRow *rows, const float *lambda, float scale,
                                  int count)
{
    const ImpulseSum linear = impulse_sum(rows, lambda, count, 0);
    const double force_x = linear.x * scale;
    const float pad = (float)((double)scale * 0.0);
    applied->linear[0] = (float)force_x;
    applied->linear[1] = (float)((double)linear.y * scale);
    applied->linear[2] = (float)((double)linear.z * scale);
    applied->linear_pad = pad;

    const ImpulseSum angular = impulse_sum(rows, lambda, count, 1);
    applied->angular[0] = (float)(angular.x * scale);
    applied->angular[1] = (float)((double)angular.y * scale);
    applied->angular[2] = (float)((double)angular.z * scale);
    applied->angular_pad = pad;

    body->force[0] = (float)(force_x + body->force[0]);
    body->force[1] = (float)((double)body->force[1] + applied->linear[1]);
    body->force[2] = (float)((double)body->force[2] + applied->linear[2]);
    for (int k = 0; k < 3; ++k)
        body->torque[k] = (float)((double)body->torque[k] + applied->angular[k]);
    return linear.block_x;
}

void fo2_scale_basis_rows(float out[16], const float basis[16], const float diagonal[3])
{
    for (int row = 0; row < 3; ++row)
        for (int column = 0; column < 3; ++column)
            out[row * 4 + column] = diagonal[row] * basis[row * 4 + column];
}

void fo2_world_inertia(float out[16], const float basis[16], const float diagonal[3])
{
    float scaled[16] = {0};
    fo2_scale_basis_rows(scaled, basis, diagonal);
    fo2_multiply_basis_transpose_left(out, basis, scaled);
}

static uint32_t guest_word(const unsigned char *base, uint32_t address)
{
    uint32_t value;
    memcpy(&value, base + address, sizeof value);
    return value;
}

static void set_guest_word(unsigned char *base, uint32_t address, uint32_t value)
{
    memcpy(base + address, &value, sizeof value);
}

static float guest_float(const unsigned char *base, uint32_t address)
{
    float value;
    memcpy(&value, base + address, sizeof value);
    return value;
}

void fo2_solver_step(unsigned char *base, uint32_t world, uint32_t bodies, int32_t body_count,
                     uint32_t joints, int32_t joint_count, uint32_t array,
                     const Fo2StepHooks *hooks)
{
    set_guest_word(base, world + 0x20730, guest_word(base, world + 0x20724));
    set_guest_word(base, world + 0x20734, guest_word(base, world + 0x20728));

    for (int32_t i = 0; i < body_count; ++i) {
        const uint32_t body = guest_word(base, bodies + 4u * (uint32_t)i);
        const uint32_t geometry = guest_word(base, body + 0xbc);
        set_guest_word(base, body + 0xec, (uint32_t)i);
        const float mass = guest_float(base, body + 0x10c);
        const float inverse_mass = guest_float(base, body + 0xdc);
        float scaled[8];
        for (uint32_t k = 0; k < 4; ++k) {
            scaled[k] = guest_float(base, geometry + 0x20 + 4 * k) * mass;
            scaled[4 + k] = guest_float(base, geometry + 0x30 + 4 * k) * inverse_mass;
        }
        hooks->prepare(hooks->context, (uint32_t)i, body, scaled, array + 0x40u * (uint32_t)i);
    }

    uint32_t slots[2] = {0, joints};
    for (int32_t j = 0; j < joint_count; ++j) {
        const uint32_t cursor = joints + 4u * (uint32_t)j;
        const uint32_t joint = guest_word(base, cursor);
        if (!(guest_word(base, joint + 8) & 4u)) {
            hooks->joint(hooks->context, cursor, joint, NULL, NULL);
            continue;
        }
        const uint32_t pair[2] = {guest_word(base, joint + 0x18), guest_word(base, joint + 0x28)};
        slots[0] = array + 0x40u * guest_word(base, pair[0] + 0xec);
        if (pair[1])
            slots[1] = array + 0x40u * guest_word(base, pair[1] + 0xec);
        hooks->joint(hooks->context, cursor, joint, pair, slots);
    }

    for (int32_t i = 0; i < body_count; ++i) {
        const uint32_t body = guest_word(base, bodies + 4u * (uint32_t)i);
        hooks->advance(hooks->context, body, array + 0x40u * (uint32_t)i);
        set_guest_word(base, body + 0xec, 1);
    }
}
