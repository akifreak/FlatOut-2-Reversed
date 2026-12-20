#ifndef FO2_VEHICLE_TIRE_H
#define FO2_VEHICLE_TIRE_H

#include "vehicle/wheel.h"

#ifdef __cplusplus
extern "C" {
#endif

/* One record per surface, read from Data.Physics.TireDynamics by the loop at
 * 0x0043ABA2 (vehicle + 0x1E5C, 0x58 bytes each). Z runs along the tire,
 * X across it. The loader keeps only some components of the stiffness
 * vectors and fixes the camber stiffness at 50 and 6.4. */
typedef struct {
    float rolling_resistance; /* RollingResistance */
    float induced_drag;       /* InducedDragCoeff */
    float pneumatic_trail;    /* PneumaticTrail */
    float pneumatic_offset;   /* PneumaticOffset */
    float z_stiffness[3];     /* ZStiffness: load squared and load terms */
    float x_stiffness[3];     /* XStiffness: peak and the load of half the peak */
    float camber_stiffness[2];
    float z_friction[2];      /* ZFriction: constant and load terms */
    float x_friction[2];      /* XFriction */
    float friction_boost;     /* FrictionBoost: the share of static friction */
    float slide_understeer, slide_control, understeer, slow_down, anti_spin;
} Fo2TireDynamics;

/* What the tire update leaves in its stack frame. */
typedef struct {
    float contact_local[3];    /* the contact point in vehicle space */
    float contact[3];          /* ... and in the world */
    float contact_velocity[3]; /* the body's velocity at the contact */
    float axle[3], heading[3]; /* the wheel's X and Z axes in the world */
    float side[3];             /* across the tire, in the ground plane */
    float arm[3];              /* contact minus body position */
    float static_force[3];
    float center[3];           /* the point below the wheel's center, in the world */
    float center_arm[3];
    float longitudinal_friction, lateral_friction;
    float forward_speed_abs, lateral_speed, lateral_slip, slip_angle;
    float relaxation_rate;
    float static_lateral, static_longitudinal, lateral_limit;
    float longitudinal_force;
} Fo2TireTerms;

/* 0x0044E0F0: the tire's forces for one physics step. Adds the forces and
 * torques of the tire to the vehicle's body and leaves the torques on the
 * wheel for the spin update. `tire` may be NULL while the wheel has no
 * contact. Returns nonzero when the wheel touched the ground. */
int fo2_tire_update(Fo2Wheel *wheel, Fo2RigidBody *body, const Fo2TireDynamics *tire,
                    float dt, float inverse_dt, Fo2TireTerms *terms);

/* What drives a wheel that does not roll freely (wheel->spin_control_address). */
typedef struct {
    uint8_t unknown_00[0x44];
    uint32_t stopped_sides; /* bit 0 for even wheel indices, bit 1 for odd */
    int32_t mode;           /* 1: a side that crosses zero speed stays stopped */
    uint8_t unknown_4c[8];
    float acceleration[2];  /* per side */
} Fo2WheelSpinControl;

typedef struct {
    float free_speed;  /* a free wheel's speed before the resistance */
    double last_angle; /* the last angle compared with zero while wrapping */
    int raised;        /* the angle was negative and went up by whole turns */
} Fo2WheelSpinTerms;

/* 0x0044F080: integrate the wheel's angular speed and spin angle over dt.
 * `control` is NULL for a free wheel. The angle ends within [0, 2 pi]. */
Fo2WheelSpinTerms fo2_wheel_integrate_spin(Fo2Wheel *wheel, Fo2WheelSpinControl *control,
                                           float dt);

#ifdef __cplusplus
}
#endif

#endif
