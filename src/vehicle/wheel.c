#include "vehicle/wheel.h"
#include "math/basis.h"
#include "math/euler.h"
#include "math/matrix.h"

#include <stddef.h>
#include <string.h>

_Static_assert(offsetof(Fo2Wheel, transform) == 0x40, "wheel transform");
_Static_assert(offsetof(Fo2Wheel, body) == 0x130, "wheel rigid body");
_Static_assert(offsetof(Fo2Wheel, inertia) == 0x2A0, "wheel inertia");
_Static_assert(offsetof(Fo2Wheel, spin_angle) == 0x32C, "wheel spin angle");
_Static_assert(sizeof(Fo2Wheel) == 0x3A0, "wheel array stride");

/* 0x0044DBF0. The constructor at 0x0044D857 passes wheel + 0xF0. */
void fo2_wheel_reset(Fo2Wheel *wheel)
{
    wheel->angular_speed = wheel->unknown_120 = 0;
    wheel->unknown_31c = wheel->brake_torque = wheel->slip_speed = wheel->lateral_speed = 0;
    wheel->spin_angle = wheel->load = 0;
    wheel->contact = 0;
    wheel->tire_dynamics_address = 0;
    wheel->normal[0] = wheel->normal[2] = 0;
    wheel->normal[1] = 1;
    wheel->lateral_force = wheel->unknown_35c = wheel->longitudinal_force = 0;
    wheel->unknown_364 = wheel->unknown_368 = wheel->rolling_drag = 0;
    wheel->rolling_resistance = 0;
    wheel->lateral_slip = wheel->slip_angle = wheel->slip_ratio = 0;
    wheel->slip_speed_copy = wheel->lateral_speed_copy = 0;
    wheel->relaxation = wheel->unknown_39c = 1;
}

/* 0x0044D940. The tire property reads at 0x00455888 and 0x0045589C
 * identify the first two arguments as mass and moment of inertia. */
void fo2_wheel_setup(Fo2Wheel *wheel, float mass, float moment_of_inertia, float radius)
{
    wheel->mass = mass;
    wheel->moment_of_inertia = moment_of_inertia;
    wheel->inverse_moment_of_inertia = (float)(1.0 / moment_of_inertia);
    wheel->radius = radius;
    wheel->inverse_radius = (float)(1.0 / radius);

    /* The game uses a single-precision pi but keeps the reciprocal in
     * double precision until both cached factors have been computed. */
    const double pi = 3.14159274f;
    const double inverse_pi_radius = 1.0 / (radius * pi);
    wheel->inverse_pi_radius = (float)inverse_pi_radius;
    wheel->ten_over_pi_radius = (float)(10.0 * inverse_pi_radius);

    wheel->body.mass = mass;
    wheel->body.inverse_mass = (float)(1.0 / mass);
    wheel->body.unknown_98[2] = 0x18;
    wheel->body.unknown_98[3] = 0x1C;
    memset(wheel->inertia.center, 0, sizeof wheel->inertia.center);
    wheel->inertia.half_extents[0] = 0.1f;
    wheel->inertia.half_extents[1] = wheel->inertia.half_extents[2] = radius;

    /* Unit-mass inertia around the axle uses an inner radius of r/2.
     * The transverse axes use the game's fixed half-width term at 0x67DF3C. */
    const double inner = radius * 0.5;
    const double radius_squared = (double)radius * radius;
    const float axle = (float)((inner * inner + radius_squared) * 0.5);
    const float transverse = (float)(radius_squared * (1.0f / 3.0f) + 0.00333333365f);
    const float diagonal[3] = {axle, transverse, transverse};
    fo2_body_set_inertia(&wheel->inertia, diagonal);
}

/* 0x0044DB20. A detached wheel takes its orientation from its rigid body. */
Fo2WheelRotation fo2_wheel_update_rotation(const Fo2Wheel *wheel, float *local_transform)
{
    if (wheel->detached)
        return (Fo2WheelRotation){0};

    const float five_degrees = 0.0872664675f;
    const float angle = (float)((1.0 - wheel->tilt_factor) * five_degrees);
    Fo2WheelRotation rotation;
    fo2_axis_angle_to_matrix(rotation.tilt, (float[]){0, 0, 1}, angle);
    rotation.terms = fo2_euler_to_matrix(rotation.spin, wheel->spin_angle, 0, 0);
    if (local_transform)
        fo2_multiply_basis(local_transform, rotation.tilt, rotation.spin);
    return rotation;
}

/* 0x0044DFA0. Force callback installed by 0x0044D8BF. */
void fo2_wheel_apply_gravity(Fo2Wheel *wheel)
{
    const double gravity = -9.81f;
    wheel->body.force[1] = (float)(wheel->body.mass * gravity + wheel->body.force[1]);
}
