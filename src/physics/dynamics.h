#ifndef FO2_PHYSICS_DYNAMICS_H
#define FO2_PHYSICS_DYNAMICS_H

#include "math/quaternion.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Circular list of body attachments. Its sentinel is embedded in the body. */
typedef struct {
    uint32_t prev, next, link_address;
} Fo2JointNode;

/* The loop at 0x0057C443 advances by 0x170 bytes. Guest addresses are 32-bit.
 * The last row of the transform holds the body's world position. */
typedef struct {
    float transform[16];
    uint8_t unknown_40[0x58];
    uint32_t unknown_98[4];
    uint32_t group_id; /* 0xA8: shared by the vehicle and its associated bodies */
    uint32_t self_address, unknown_b0[2];
    uint32_t flags, inertia_address;
    float orientation[4];
    float velocity[3], inverse_mass;
    float angular_velocity[3];
    uint32_t unknown_ec;
    float force[3];
    uint32_t first_joint;
    float torque[3], mass;
    uint32_t unknown_110;
    uint16_t unknown_114, unknown_116;
    float unknown_118, unknown_11c, unknown_120, unknown_124;
    uint32_t unknown_128[2];
    Fo2JointNode joints;
    uint32_t joint_count;
    uint32_t unknown_140[2], unknown_148, unknown_14c[6];
    float unknown_164, unknown_168;
    uint32_t unknown_16c;
} Fo2RigidBody;

/* Body-local diagonal tensors at body->inertia_address. The mass and its
 * reciprocal are applied separately to these unit-mass coefficients. */
typedef struct {
    uint8_t unknown_00[8];
    float center[3], half_extents[3];
    float diagonal[3], padding_2c;
    float inverse_diagonal[3], padding_3c;
} Fo2BodyInertia;

/* Issue a nonzero group ID, advancing the caller's 32-bit counter. */
uint32_t fo2_next_body_group(uint32_t *counter);

void fo2_body_set_inertia(Fo2BodyInertia *out, const float diagonal[3]);

/* Only fields written by the original constructor are initialized. */
void fo2_body_init(Fo2RigidBody *body, uint32_t guest_address);
void fo2_body_reset_motion(Fo2RigidBody *body);

/* Integrate using a precomputed inverse world tensor, consuming the
 * accumulated forces and torques. The orientation must be nonzero. */
void fo2_body_integrate(Fo2RigidBody *body, float dt, const float inverse_inertia[16]);

typedef struct {
    float linear_delta[3], torque_impulse[3], spin_delta[3];
    float spin[3], lower_bounded[3];
    float dx, dy, dw;
    Fo2QuaternionTerms rotation;
} Fo2Integration;

/* Per-axis minima followed by maxima, from the active simulation. */
Fo2Integration fo2_body_integrate_limits(Fo2RigidBody *body, float dt,
                                         const float inverse_inertia[16], const float limits[6]);

/* The aligned working space is reused for both world tensors. */
typedef struct {
    float momentum[3], padding_0c;
    float inverse_diagonal[3], padding_1c;
    float scaled[16], world[16], inverse[16];
} Fo2BodyTensors;

void fo2_body_prepare_step(Fo2RigidBody *body, const Fo2BodyInertia *inertia,
                           Fo2BodyTensors *tensors);

/* Construct the world tensors from the orientation, account for gyroscopic
 * torque and integrate. Pass the resolved inertia from body->inertia_address. */
void fo2_body_step(Fo2RigidBody *body, float dt, const Fo2BodyInertia *inertia);

#ifdef __cplusplus
}
#endif

#endif
