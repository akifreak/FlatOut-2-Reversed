#ifndef FO2_VEHICLE_WHEEL_H
#define FO2_VEHICLE_WHEEL_H

#include "math/euler.h"
#include "physics/dynamics.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The vehicle loop at 0x0043B102 advances by 0x3A0 per tire. The constructor
 * at 0x0044D7B0 embeds the rigid body and points it at the inertia below.
 * The tire methods (vtable 0x0066AA20) receive wheel + 0xF0 in ECX.
 * Guest references remain 32-bit. Unidentified fields retain their offsets. */
typedef struct {
    uint8_t unknown_000[0x40];
    float transform[16]; /* the wheel's pose in vehicle space, copied to its scene node */
    uint8_t unknown_080[0x70];
    uint32_t tire_vtable;          /* 0x0F0: the tire methods' `this` points here */
    uint32_t spin_control_address; /* 0x0F4: Fo2WheelSpinControl, or 0 for a free wheel */
    uint8_t unknown_0f8[0x0c];
    float moment_of_inertia, inverse_moment_of_inertia;
    uint8_t unknown_10c[0x10];
    float angular_speed, unknown_120;
    float unknown_124;
    float tire_torque;       /* 0x128: torque of the tire's longitudinal forces on the wheel */
    float resistance_torque; /* 0x12C: rolling drag, rolling resistance and brake */
    Fo2RigidBody body;
    Fo2BodyInertia inertia;
    uint8_t unknown_2e0[0x10];
    uint32_t detached;
    uint8_t unknown_2f4[0x0c];
    uint32_t vehicle_address, node_address;
    float unknown_308, radius;
    float rolling_radius; /* 0x310: copied from the radius on each tire update */
    float inverse_radius, mass;
    float unknown_31c;
    float brake_torque;  /* 0x320 */
    float slip_speed;    /* 0x324: rolling speed minus ground speed along the tire */
    float lateral_speed; /* 0x328: ground speed across the tire */
    float spin_angle;
    float combined_slip; /* 0x330 */
    uint32_t contact;    /* 0x334: nonzero while the tire touches the ground */
    float unknown_338, tilt_factor;
    int32_t index;       /* 0x340: 0, 1 front; 2, 3 rear */
    float load;          /* 0x344: the normal force on the tire */
    uint32_t tire_dynamics_address; /* 0x348: Fo2TireDynamics of the surface below */
    float normal[3];     /* 0x34C: the ground's normal at the contact */
    float lateral_force, unknown_35c, longitudinal_force;
    float unknown_364, unknown_368;
    float rolling_drag;       /* 0x36C: induced drag and speed-proportional drag */
    float rolling_resistance; /* 0x370: load times the surface's rolling resistance */
    float lateral_force_ratio, longitudinal_force_ratio; /* 0x374: within the friction circle */
    float inverse_pi_radius, ten_over_pi_radius;
    float lateral_slip;  /* 0x384: tangent of the slip angle, relaxed over time */
    float slip_angle;    /* 0x388 */
    float slip_ratio;    /* 0x38C: relaxed, limited to -20 ... 50 */
    float slip_speed_copy, lateral_speed_copy;
    float relaxation;    /* 0x398: 1 without contact */
    float unknown_39c;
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
