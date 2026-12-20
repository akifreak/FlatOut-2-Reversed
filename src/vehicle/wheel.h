#ifndef FO2_VEHICLE_WHEEL_H
#define FO2_VEHICLE_WHEEL_H

#include "math/euler.h"
#include "physics/dynamics.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The vehicle loop at 0x0043B102 advances by 0x3A0 per tire. The constructor
 * at 0x0044D7B0 embeds the rigid body and points it at the inertia below.
 * Guest references remain 32-bit. Unidentified fields retain their offsets. */
typedef struct {
    uint8_t unknown_000[0x40];
    float transform[16]; /* the wheel's pose in vehicle space, copied to its scene node */
    uint8_t unknown_080[0x84];
    float moment_of_inertia, inverse_moment_of_inertia;
    uint8_t unknown_10c[0x10];
    float angular_speed, unknown_120;
    uint8_t unknown_124[0x0c];
    Fo2RigidBody body;
    Fo2BodyInertia inertia;
    uint8_t unknown_2e0[0x10];
    uint32_t detached;
    uint8_t unknown_2f4[0x0c];
    uint32_t vehicle_address, node_address;
    float unknown_308, radius, unknown_310, inverse_radius, mass;
    float unknown_31c[4], spin_angle, unknown_330, unknown_334;
    float unknown_338, tilt_factor, unknown_340, unknown_344;
    float unknown_348[4], unknown_358[3], unknown_364[3], unknown_370;
    uint8_t unknown_374[8];
    float inverse_pi_radius, ten_over_pi_radius;
    float unknown_384[5], unknown_398[2];
} Fo2Wheel;

/* Reset only the dynamic fields touched by the wheel's reset method. */
void fo2_wheel_reset(Fo2Wheel *wheel);

/* Configure the attached wheel and its separate rigid body for detachment.
 * The vehicle supplies positive mass, moment of inertia and tire radius. */
void fo2_wheel_setup(Fo2Wheel *wheel, float mass, float moment_of_inertia, float radius);

typedef struct {
    float tilt[16], spin[16];
    Fo2EulerTerms terms;
} Fo2WheelRotation;

/* Pass the node's local transform at node_address + 0x40, or NULL if absent.
 * The rotation update preserves its translation. */
Fo2WheelRotation fo2_wheel_update_rotation(const Fo2Wheel *wheel, float *local_transform);
void fo2_wheel_apply_gravity(Fo2Wheel *wheel);

#ifdef __cplusplus
}
#endif

#endif
