#include "physics/dynamics.h"

#include "math/basis.h"
#include "math/quaternion.h"
#include "physics/body.h"
#include "physics/solver.h"

#include <math.h>
#include <stddef.h>
#include <string.h>

_Static_assert(offsetof(Fo2RigidBody, group_id) == 0xa8, "body group");
_Static_assert(offsetof(Fo2RigidBody, flags) == 0xb8, "body flags");
_Static_assert(offsetof(Fo2RigidBody, orientation) == 0xc0, "body quaternion");
_Static_assert(offsetof(Fo2RigidBody, inverse_mass) == 0xdc, "inverse mass");
_Static_assert(offsetof(Fo2RigidBody, first_joint) == 0xfc, "first joint");
_Static_assert(offsetof(Fo2RigidBody, mass) == 0x10c, "mass");
_Static_assert(offsetof(Fo2RigidBody, joints) == 0x130, "joint list");
_Static_assert(sizeof(Fo2RigidBody) == 0x170, "rigid body stride");
_Static_assert(offsetof(Fo2BodyInertia, center) == 8, "bounds");
_Static_assert(offsetof(Fo2BodyInertia, inverse_diagonal) == 0x30, "inverse inertia");
_Static_assert(sizeof(Fo2BodyInertia) == 0x40, "inertia data");

/* 0x00565C20. 0x0042E41E stores the result in the car's body.
 * The loop at 0x004251D0 passes it on at a stride of 0x170 bytes. */
uint32_t fo2_next_body_group(uint32_t *counter)
{
    const uint32_t id = *counter ? *counter : 1;
    *counter = id + 1u;
    return id;
}

/* 0x0056AA90. The wheel setup at 0x0044DA2B supplies the three diagonal
 * moments. The body step reads both padded vectors at +0x20 and +0x30. */
void fo2_body_set_inertia(Fo2BodyInertia *out, const float diagonal[3])
{
    for (int i = 0; i < 3; ++i) {
        out->diagonal[i] = diagonal[i];
        out->inverse_diagonal[i] = (float)(1.0 / diagonal[i]);
    }
    out->padding_2c = out->padding_3c = 0;
}

/* 0x00564240. Several fields, including both mass values, are left
 * untouched until the caller supplies the physical properties. */
void fo2_body_init(Fo2RigidBody *body, uint32_t guest_address)
{
    body->joints.prev = body->joints.next = guest_address + offsetof(Fo2RigidBody, joints);
    body->joint_count = 0;
    body->first_joint = 0;
    body->flags = 0x80000032u;
    body->self_address = guest_address;
    body->inertia_address = 0;

    memset(body->transform, 0, sizeof body->transform);
    for (int i = 0; i < 4; ++i)
        body->transform[5*i] = 1.0f;
    fo2_matrix_to_quat(body->orientation, body->transform);
    fo2_body_reset_motion(body);

    memset(body->unknown_98, 0, sizeof body->unknown_98);
    body->group_id = 0;
    memset(body->unknown_b0, 0, sizeof body->unknown_b0);
    body->unknown_110 = 0;
    body->unknown_118 = 0.3f;
    body->unknown_11c = 0;
    body->unknown_120 = body->unknown_124 = body->unknown_164 = 1.25f;
    memset(body->unknown_128, 0, sizeof body->unknown_128);
    memset(body->unknown_140, 0, sizeof body->unknown_140);
    memset(body->unknown_14c, 0, sizeof body->unknown_14c);
    body->unknown_168 = 0.2f;
}

/* 0x005643B0. The fourth slots hold unrelated data, including inverse mass. */
void fo2_body_reset_motion(Fo2RigidBody *body)
{
    memset(body->velocity, 0, sizeof body->velocity);
    memset(body->angular_velocity, 0, sizeof body->angular_velocity);
    memset(body->force, 0, sizeof body->force);
    memset(body->torque, 0, sizeof body->torque);
    body->unknown_114 = body->unknown_116 = 0;
}

/* Advance q by dt/2 * (omega, 0) * q. Only the Z increment stays on
 * the x87 stack until addition, the other three pass through floats. */
static void advance_orientation(float q[4], const float omega[3], double half_dt,
                                Fo2Integration *step)
{
    const double x = omega[0], y = omega[1], z = omega[2];
    const float dx = (float)((y*q[2] + x*q[3] - z*q[1]) * half_dt);
    const float dy = (float)((y*q[3] - x*q[2] + z*q[0]) * half_dt);
    const double dz = (x*q[1] - y*q[0] + z*q[3]) * half_dt;
    const float dw = (float)((-x*q[0] - y*q[1] - z*q[2]) * half_dt);
    step->dx = dx;
    step->dy = dy;
    step->dw = dw;
    q[0] += dx;
    q[1] += dy;
    q[2] = (float)(dz + q[2]);
    q[3] += dw;

    const double a = q[0], b = q[1], c = q[2], d = q[3];
    const double scale = 1.0 / sqrt(a*a + b*b + c*c + d*d);
    for (int i = 0; i < 4; ++i)
        q[i] = (float)(scale * q[i]);
}

/* 0x00564640. Semi-implicit Euler. The angular limits in the original
 * data at 0x69D36C and 0x69D378 apply to each component separately. */
void fo2_body_integrate(Fo2RigidBody *body, float dt, const float inverse_inertia[16])
{
    static const float limits[6] = {-20, -20, -20, 20, 20, 20};
    fo2_body_integrate_limits(body, dt, inverse_inertia, limits);
}

Fo2Integration fo2_body_integrate_limits(Fo2RigidBody *body, float dt,
                                         const float inverse_inertia[16], const float limits[6])
{
    Fo2Integration step;
    const double impulse_scale = (double)dt * body->inverse_mass;
    for (int i = 0; i < 3; ++i) {
        step.linear_delta[i] = (float)(impulse_scale * body->force[i]);
        body->velocity[i] += step.linear_delta[i];
        step.torque_impulse[i] = dt * body->torque[i];
        body->force[i] = body->torque[i] = 0;
    }

    fo2_body_local_vector(step.spin_delta, inverse_inertia, step.torque_impulse);
    for (int i = 0; i < 3; ++i) {
        const float spin = body->angular_velocity[i] + step.spin_delta[i];
        const float bounded = spin > limits[i] ? spin : limits[i];
        step.spin[i] = spin;
        step.lower_bounded[i] = bounded;
        body->angular_velocity[i] = bounded < limits[i+3] ? bounded : limits[i+3];
        body->transform[12+i] = (float)((double)dt * body->velocity[i] + body->transform[12+i]);
    }
    advance_orientation(body->orientation, body->angular_velocity, 0.5 * dt, &step);
    step.rotation = fo2_quat_to_matrix(body->transform, body->orientation);
    body->flags |= 0x10;

    /* Velocity damping is applied after moving the body. */
    const double drag = (double)dt * 0.01f;
    const double angular_drag = (double)dt * 0.05f;
    for (int i = 0; i < 3; ++i) {
        const double v = body->velocity[i], w = body->angular_velocity[i];
        body->velocity[i] = (float)(v - drag * v);
        body->angular_velocity[i] = (float)(w - angular_drag * w);
    }
    return step;
}

/* R^T * diag(scale * coefficients) * R, with row-vector transforms. */
static void world_tensor(float out[16], float scaled[16], const float rotation[16],
                         double scale, const float coefficients[3], int keep_first_double)
{
    for (int row = 0; row < 3; ++row) {
        double weight = scale * coefficients[row];
        if (row != 0 || !keep_first_double)
            weight = (float)weight;
        for (int col = 0; col < 3; ++col) {
            int i = 4*row + col;
            scaled[i] = (float)(weight * rotation[i]);
        }
    }
    fo2_multiply_basis_transpose_left(out, rotation, scaled);
}

/* 0x00564410. Only the first mass-scaled coefficient remains unrounded. */
void fo2_body_step(Fo2RigidBody *body, float dt, const Fo2BodyInertia *inertia)
{
    Fo2BodyTensors tensors;
    fo2_body_prepare_step(body, inertia, &tensors);
    fo2_body_integrate(body, dt, tensors.inverse);
}

void fo2_body_prepare_step(Fo2RigidBody *body, const Fo2BodyInertia *inertia,
                           Fo2BodyTensors *tensors)
{
    world_tensor(tensors->world, tensors->scaled, body->transform, body->mass,
                 inertia->diagonal, 1);
    for (int i = 0; i < 3; ++i)
        tensors->inverse_diagonal[i] = body->inverse_mass * inertia->inverse_diagonal[i];
    world_tensor(tensors->inverse, tensors->scaled, body->transform, 1.0,
                 tensors->inverse_diagonal, 0);
    Fo2AngularMomentum momentum = fo2_subtract_gyroscopic_torque(
        body->torque, body->angular_velocity, tensors->world);
    memcpy(tensors->momentum, momentum.vector, sizeof momentum.vector);
}
