#include "physics/solver.h"

#include <math.h>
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

static double sum_of_squares(const float v[3])
{
    return ((double)v[2] * v[2] + (double)v[1] * v[1]) + (double)v[0] * v[0];
}

static int compare_doubles(double a, double b)
{
    return a < b ? -1 : a > b ? 1 : a == b ? 0 : 2;
}

/* The row of a body's velocity: the linear part is v / h + M^-1 f, the
 * angular part w / h + I^-1 t. The torque is rotated by the inverse inertia
 * and stored as a float before the rest is added. */
static void velocity_row(unsigned char *base, uint32_t body, uint32_t slot, float fps, uint32_t row)
{
    float *out = (float *)(base + row);
    const float *velocity = (const float *)(base + body + 0xd0);
    const float *force = (const float *)(base + body + 0xf0);
    const float *omega = (const float *)(base + body + 0xe0);
    const float *torque = (const float *)(base + body + 0x100);
    const float *inverse = (const float *)(base + slot);
    const double inverse_mass = guest_float(base, body + 0xdc);
    for (int k = 0; k < 3; ++k)
        out[k] = (float)((double)fps * velocity[k] + inverse_mass * force[k]);
    out[3] = 0.0f;
    for (int k = 0; k < 3; ++k) {
        const float *line = inverse + 4 * k;
        out[4 + k] = (float)(((double)torque[0] * line[0] + (double)torque[1] * line[1]) +
                             (double)torque[2] * line[2]);
    }
    for (int k = 0; k < 3; ++k)
        out[4 + k] = (float)((double)fps * omega[k] + out[4 + k]);
    out[7] = 0.0f;
}

static void add_impulse_size(unsigned char *base, uint32_t world, uint32_t body, uint32_t applied)
{
    const double size = sqrt(sum_of_squares((const float *)(base + applied)));
    float accumulated = guest_float(base, body + 0x110);
    accumulated = (float)(size * guest_float(base, world + 0x20724) + accumulated);
    memcpy(base + body + 0x110, &accumulated, sizeof accumulated);
}

static uint32_t float_bits(float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof bits);
    return bits;
}

Fo2JointOutcome fo2_joint_solve(unsigned char *base, uint32_t world, uint32_t joint,
                                uint32_t bodies, uint32_t slots, Fo2JointFrame frame,
                                const Fo2JointHooks *hooks)
{
    Fo2JointOutcome outcome = {0};
    const uint32_t q = frame.scratch;
    const uint32_t matrix = q + 0x180, c = q + 0x240, cfm = q + 0x260, lo = q + 0x280,
                   hi = q + 0x2a0, velocity = q + 0x2c0, rhs = q + 0x300, findex = q + 0x320,
                   weighted = q + 0x340;

    hooks->describe(hooks->context, joint, frame.info);
    const int32_t rows = (int32_t)guest_word(base, frame.info);
    const uint32_t nub = guest_word(base, frame.info + 4);
    const uint32_t flags = guest_word(base, joint + 8);
    memset(base + q, 0, 0x180);
    const float fps = guest_float(base, world + 0x20728);
    for (int32_t i = 0; i < rows; ++i) {
        const uint32_t at = 4u * (uint32_t)i;
        set_guest_word(base, cfm + at, guest_word(base, world + 0x20738));
        set_guest_word(base, c + at, 0);
        set_guest_word(base, lo + at, guest_word(base, 0x698c18));
        set_guest_word(base, hi + at, guest_word(base, 0x698c14));
        set_guest_word(base, findex + at, 0xffffffffu);
    }

    const uint32_t rows_size = 32u * (uint32_t)rows;
    const uint32_t block[11] = {guest_word(base, world + 0x20728), guest_word(base, world + 0x2073c),
                                q, q + 0x10, q + rows_size, q + rows_size + 0x10,
                                c, cfm, lo, hi, findex};
    for (unsigned i = 0; i < 11; ++i)
        set_guest_word(base, frame.params + 4 * i, block[i]);
    hooks->fill(hooks->context, joint, frame.params);

    const uint32_t first = guest_word(base, bodies), second = guest_word(base, bodies + 4);
    outcome.second = second != 0;
    const float scale = guest_float(base, joint + 0x10);

    /* The rows of each body, weighted with its inverse mass and inertia. */
    Fo2ConstraintRow *to = (Fo2ConstraintRow *)(base + weighted);
    const Fo2ConstraintRow *from = (const Fo2ConstraintRow *)(base + q);
    const uint32_t bodies_list[2] = {first, second};
    for (unsigned side = 0; side < (second ? 2u : 1u); ++side) {
        const float inverse_mass = guest_float(base, bodies_list[side] + 0xdc);
        const float *inertia = (const float *)(base + guest_word(base, slots + 4 * side));
        if (flags & (0x10u << side))
            fo2_apply_scaled_inverse_mass(&to, &from, rows, inverse_mass, inertia, scale);
        else
            fo2_apply_inverse_mass(&to, &from, rows, inverse_mass, inertia);
        if (side == 0) {
            memset(base + matrix, 0, 0xc0);
            fo2_set_constraint_matrix((Fo2SolverMatrixRow *)(base + matrix),
                                      (const Fo2ConstraintRow *)(base + weighted),
                                      (const Fo2ConstraintRow *)(base + q), rows);
        } else {
            fo2_add_constraint_matrix((Fo2SolverMatrixRow *)(base + matrix),
                                      (const Fo2ConstraintRow *)(base + weighted + rows_size),
                                      (const Fo2ConstraintRow *)(base + q + rows_size), rows);
        }
    }

    float *diagonal = (float *)(base + matrix);
    const float *softness = (const float *)(base + cfm);
    for (int32_t i = 0; i < rows; ++i)
        diagonal[9 * i] = (float)((double)fps * softness[i] + diagonal[9 * i]);

    velocity_row(base, first, guest_word(base, slots), fps, velocity);
    if (second)
        velocity_row(base, second, guest_word(base, slots + 4), fps, velocity + 0x20);
    if (second)
        fo2_constraint_rhs_pair((float *)(base + rhs), (const Fo2ConstraintRow *)(base + q),
                                (const float *)(base + c), fps, rows,
                                (const Fo2ConstraintRow *)(base + velocity),
                                (const Fo2ConstraintRow *)(base + q + rows_size));
    else
        fo2_constraint_rhs((float *)(base + rhs), (const float *)(base + c), fps, rows,
                           (const Fo2ConstraintRow *)(base + q),
                           (const Fo2ConstraintRow *)(base + velocity));

    const uint32_t arguments[11] = {world + 0x870, (uint32_t)rows, nub, matrix, c, rhs, velocity,
                                    lo, hi, findex, weighted};
    hooks->solve(hooks->context, arguments);

    /* lambda is in c now. */
    float first_scale = (flags & 0x10) ? scale : 1.0f;
    hooks->impulse(hooks->context, first, frame.applied, q, c, first_scale, rows, false);
    outcome.first_flags = guest_word(base, first + 0xb8);
    outcome.local = float_bits(first_scale);
    if (outcome.first_flags & 0x40000)
        add_impulse_size(base, world, first, frame.applied);
    if (second) {
        const float second_scale = (flags & 0x20) ? scale : 1.0f;
        hooks->impulse(hooks->context, second, frame.applied + 0x20, q + rows_size, c, second_scale,
                       rows, true);
        outcome.second_flags = guest_word(base, second + 0xb8);
        outcome.local = float_bits(second_scale);
        if (outcome.second_flags & 0x40000)
            add_impulse_size(base, world, second, frame.applied + 0x20);
    }

    /* The impulse of the joint against its limit. */
    const uint32_t limit = guest_word(base, joint + 0x34);
    outcome.limit = limit;
    if (!limit)
        return outcome;
    const uint32_t limit_flags = guest_word(base, limit);
    outcome.limit_flags = limit_flags;
    const float *linear[2] = {(const float *)(base + frame.applied),
                              (const float *)(base + frame.applied + 0x20)};
    bool broken = false;
    for (unsigned part = 0; part < 2 && !broken; ++part) {
        if (!(limit_flags & (4u << part)))
            continue;
        const float bound = guest_float(base, limit + 4 + 4 * part);
        const float square = (float)((double)bound * bound);
        outcome.local = float_bits(square);
        for (unsigned side = 0; side < (second ? 2u : 1u) && !broken; ++side) {
            const float *vector = linear[side] + 4 * part;
            const int result = compare_doubles(sum_of_squares(vector), square);
            outcome.compares[outcome.compare_count++] = result;
            broken = result == 1;
        }
    }
    if (!broken)
        return outcome;
    outcome.broke = true;
    set_guest_word(base, joint + 8, guest_word(base, joint + 8) & ~4u);
    const uint32_t now = limit_flags | 1u;
    set_guest_word(base, limit, now);
    if (now & 2u) {
        hooks->unlink(hooks->context, first, joint + 0x24);
        if (second)
            hooks->unlink(hooks->context, second, joint + 0x14);
    }
    if (guest_word(base, limit) & 0x10u) {
        set_guest_word(base, first + 0xb8, guest_word(base, first + 0xb8) | 2u);
        if (second)
            set_guest_word(base, second + 0xb8, guest_word(base, second + 0xb8) | 2u);
    }
    return outcome;
}
