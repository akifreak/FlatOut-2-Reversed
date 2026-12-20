#include "vehicle/tire.h"

#include <assert.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

static void identity(float m[16])
{
    memset(m, 0, 16 * sizeof *m);
    m[0] = m[5] = m[10] = m[15] = 1;
}

/* A wheel of radius 0.3 at the vehicle's origin, upright on level ground. */
static void setup(Fo2Wheel *wheel, Fo2RigidBody *body, Fo2TireDynamics *tire)
{
    memset(wheel, 0, sizeof *wheel);
    memset(body, 0, sizeof *body);
    memset(tire, 0, sizeof *tire);
    identity(wheel->transform);
    wheel->transform[13] = 0.3f;
    identity(body->transform);
    fo2_wheel_setup(wheel, 20, 1, 0.3f);
    fo2_wheel_reset(wheel);
    wheel->contact = 1;
    wheel->load = 4000;
    tire->rolling_resistance = 0.01f;
    tire->induced_drag = 0.1f;
    tire->z_stiffness[1] = 20000;
    tire->x_stiffness[0] = 20000;
    tire->x_stiffness[1] = 4;
    tire->camber_stiffness[0] = 50;
    tire->camber_stiffness[1] = 6.4f;
    tire->z_friction[0] = tire->x_friction[0] = 1.2f;
    tire->friction_boost = 0.5f;
}

int main(void)
{
    Fo2Wheel *wheel = malloc(sizeof *wheel);
    Fo2RigidBody body;
    Fo2TireDynamics tire;
    Fo2TireTerms terms;

    /* In the air the tire only resists the spin: 20 kg at 10 rad/s give a
     * drag of 20 * 10 * 0.00981 = 1.962 on the radius of 0.3. */
    setup(wheel, &body, &tire);
    wheel->contact = 0;
    wheel->angular_speed = 10;
    assert(!fo2_tire_update(wheel, &body, NULL, 0.01f, 100, NULL));
    assert(fabsf(wheel->rolling_drag - 1.962f) < 1e-5f);
    assert(fabsf(wheel->resistance_torque + 0.5886f) < 1e-5f);
    assert(wheel->relaxation == 1 && wheel->tire_torque == 0);

    /* Rolling straight ahead at the ground's speed: no slip, next to no force. */
    setup(wheel, &body, &tire);
    body.velocity[2] = 10;
    wheel->angular_speed = 10 / 0.3f;
    assert(fo2_tire_update(wheel, &body, &tire, 0.01f, 100, &terms));
    assert(terms.forward_speed_abs == 10 && terms.lateral_speed == 0);
    assert(fabsf(wheel->slip_ratio) < 1e-5f && wheel->slip_angle == 0);
    assert(fabsf(body.force[2]) < 1 && fabsf(body.force[0]) < 1);

    /* A locked wheel at 10 m/s slides: the force pushes back against the
     * motion and turns the wheel forward again. */
    setup(wheel, &body, &tire);
    body.velocity[2] = 10;
    wheel->brake_torque = 1000;
    assert(fo2_tire_update(wheel, &body, &tire, 0.01f, 100, &terms));
    assert(wheel->slip_ratio == -1);
    assert(body.force[2] < -1000);
    assert(wheel->tire_torque > 0);

    /* Sliding sideways: the lateral force opposes the lateral motion. */
    setup(wheel, &body, &tire);
    body.velocity[0] = 2;
    body.velocity[2] = 10;
    wheel->angular_speed = 10 / 0.3f;
    assert(fo2_tire_update(wheel, &body, &tire, 0.01f, 100, &terms));
    assert(terms.lateral_speed == 2 && wheel->slip_angle > 0.19f && wheel->slip_angle < 0.2f);
    assert(body.force[0] < -1000);

    /* The spin: the angle stays within one turn. */
    setup(wheel, &body, &tire);
    wheel->angular_speed = 10;
    wheel->spin_angle = 6.2f;
    fo2_wheel_integrate_spin(wheel, NULL, 0.01f);
    assert(fabsf(wheel->spin_angle - (6.3f - 6.28318548f)) < 1e-5f);

    /* Resistance brakes a free wheel to a stop but never past zero. */
    wheel->angular_speed = 0.5f;
    wheel->resistance_torque = -100;
    wheel->tire_torque = 0;
    fo2_wheel_integrate_spin(wheel, NULL, 0.01f);
    assert(wheel->angular_speed == 0);

    /* A driven side that crosses zero stops and, in mode 1, stays stopped. */
    Fo2WheelSpinControl control;
    memset(&control, 0, sizeof control);
    control.mode = 1;
    control.acceleration[1] = -100;
    wheel->index = 1;
    wheel->angular_speed = 0.5f;
    fo2_wheel_integrate_spin(wheel, &control, 0.01f);
    assert(wheel->angular_speed == 0 && control.stopped_sides == 2);
    free(wheel);
    return 0;
}
