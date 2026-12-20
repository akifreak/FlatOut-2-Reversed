#include "vehicle/tire.h"

#include <math.h>
#include <stddef.h>

_Static_assert(sizeof(Fo2TireDynamics) == 0x58, "tire dynamics stride");
_Static_assert(offsetof(Fo2WheelSpinControl, acceleration) == 0x54, "spin control");

/* The game's single-precision constants, widened as the x87 loads them. */
static const double half_pi = 1.57079637f;
static const double two_pi = 6.28318548f;
/* 9.81 / 1000 as the game stores it, one unit above the nearest float. */
static const double spin_drag = 0x1.41744p-7f;

/* Row vectors: p times the rotation, plus the translation for a point. The
 * x87 sums the three products in order and rounds once on the store. */
static void rotate(float out[3], const float v[3], const float m[16])
{
    for (int i = 0; i < 3; ++i)
        out[i] = (float)((double)v[0] * m[i] + (double)v[1] * m[4 + i] + (double)v[2] * m[8 + i]);
}

static void transform_point(float out[3], const float p[3], const float m[16])
{
    for (int i = 0; i < 3; ++i)
        out[i] = (float)((double)p[0] * m[i] + (double)p[1] * m[4 + i] + (double)p[2] * m[8 + i] +
                         m[12 + i]);
}

static double cross_x(const float a[3], const float b[3]) { return (double)a[1] * b[2] - (double)a[2] * b[1]; }
static double cross_y(const float a[3], const float b[3]) { return (double)a[2] * b[0] - (double)a[0] * b[2]; }
static double cross_z(const float a[3], const float b[3]) { return (double)a[0] * b[1] - (double)a[1] * b[0]; }

static void cross(float out[3], const float a[3], const float b[3])
{
    const float x = (float)cross_x(a, b), y = (float)cross_y(a, b), z = (float)cross_z(a, b);
    out[0] = x;
    out[1] = y;
    out[2] = z;
}

/* torque += arm x force, each component added before it is rounded. */
static void add_moment(float torque[3], const float arm[3], const float force[3])
{
    const double x = cross_x(arm, force), y = cross_y(arm, force), z = cross_z(arm, force);
    torque[0] = (float)(x + torque[0]);
    torque[1] = (float)(y + torque[1]);
    torque[2] = (float)(z + torque[2]);
}

/* The squared length sums x, z, then y. */
static double length_squared(const float v[3])
{
    return (double)v[0] * v[0] + (double)v[2] * v[2] + (double)v[1] * v[1];
}

/* Normalize v into out unless it is too short; then keep out as it is. */
static int normalize(float out[3], const float v[3])
{
    const double length2 = length_squared(v);
    if (length2 < 1e-4f)
        return 0;
    const double scale = 1.0 / sqrt(length2);
    for (int i = 0; i < 3; ++i)
        out[i] = (float)(v[i] * scale);
    return 1;
}

/* The dot products run from z down to x. */
static double dot(const float a[3], const float b[3])
{
    return (double)a[2] * b[2] + (double)a[1] * b[1] + (double)a[0] * b[0];
}

/* Torque that resists the spin: rolling drag on the radius and, against the
 * direction of rotation, rolling resistance and brake. */
static void resist_spin(Fo2Wheel *wheel, double rolling_drag, double resistance)
{
    const double drag = -(rolling_drag * wheel->rolling_radius);
    wheel->resistance_torque = (float)drag;
    const double brake = resistance * wheel->rolling_radius + wheel->brake_torque;
    wheel->resistance_torque = (float)(wheel->angular_speed < 0 ? brake + drag : drag - brake);
}

/* A curve of the form sin(c * atan(b - e * atan(b))) as the game writes it,
 * with the sine as a cosine shifted by a quarter turn. */
static double magic_curve(double b, double steep, double flat, double shape)
{
    const double inner = steep * b - atan2(b, 1.0) * flat;
    return cos(atan2(inner, 1.0) * shape - half_pi);
}

int fo2_tire_update(Fo2Wheel *wheel, Fo2RigidBody *body, const Fo2TireDynamics *tire,
                    float dt, float inverse_dt, Fo2TireTerms *terms)
{
    const float radius = wheel->radius;
    wheel->rolling_radius = radius;
    wheel->slip_angle = wheel->slip_speed_copy = wheel->lateral_speed_copy = 0;

    if (!wheel->contact || !(wheel->load > 0.01f)) {
        wheel->rolling_resistance = wheel->slip_ratio = 0;
        wheel->longitudinal_force = wheel->unknown_35c = wheel->lateral_force = 0;
        wheel->rolling_drag = wheel->unknown_368 = wheel->unknown_364 = 0;
        wheel->lateral_slip = wheel->tire_torque = 0;
        wheel->relaxation = 1;
        /* The x87 goes on with the unrounded drag. */
        const double drag = (double)wheel->mass * wheel->angular_speed * spin_drag + wheel->rolling_drag;
        wheel->rolling_drag = (float)drag;
        resist_spin(wheel, drag, wheel->rolling_resistance);
        wheel->lateral_force_ratio = wheel->longitudinal_force_ratio = 0;
        return 0;
    }

    /* Where the tire touches the ground and how fast the body moves there. */
    const float *pose = body->transform;
    Fo2TireTerms t;
    t.contact_local[0] = wheel->transform[12];
    t.contact_local[1] = (float)((double)wheel->transform[13] - radius);
    t.contact_local[2] = wheel->transform[14];
    transform_point(t.contact, t.contact_local, pose);
    float arm[3], spin[3];
    for (int i = 0; i < 3; ++i)
        arm[i] = (float)((double)t.contact[i] - pose[12 + i]);
    cross(spin, body->angular_velocity, arm);
    for (int i = 0; i < 3; ++i)
        t.contact_velocity[i] = (float)((double)spin[i] + body->velocity[i]);

    /* Along the tire: the axle crossed with the ground normal, else the
     * wheel's heading. Across it: the normal crossed with the heading, else
     * the wheel's Y axis. */
    rotate(t.axle, wheel->transform, pose);
    rotate(t.heading, wheel->transform + 8, pose);
    float forward[3], line[3];
    cross(line, t.axle, wheel->normal);
    if (!normalize(forward, line))
        for (int i = 0; i < 3; ++i)
            forward[i] = t.heading[i];
    cross(line, wheel->normal, t.heading);
    if (!normalize(t.side, line))
        rotate(t.side, wheel->transform + 4, pose);

    /* The camber: the sine of the angle between the axle and the ground,
     * negative when the axle points up out of the ground. */
    double tilt = fabs(dot(t.axle, t.side));
    if (tilt >= 1)
        tilt = 1;
    double camber = sqrt(1.0 - tilt * tilt);
    if (dot(t.axle, wheel->normal) > 0)
        camber = -camber;

    /* Stiffness and friction depend on the load in kilonewtons. */
    const double k = wheel->load * (double)0.001f;
    const double k2 = k * k;
    const float z_stiffness = (float)(k2 * tire->z_stiffness[0] + k * tire->z_stiffness[1]);
    const double half_peak = atan2(k / tire->x_stiffness[1], 1.0);
    const float x_stiffness = (float)(cos(half_peak + half_peak - half_pi) * tire->x_stiffness[0]);
    const float camber_stiffness =
        (float)(k2 * tire->camber_stiffness[0] + k * tire->camber_stiffness[1]);
    t.longitudinal_friction = (float)(k * tire->z_friction[1] + tire->z_friction[0]);
    t.lateral_friction = (float)(k * tire->x_friction[1] + tire->x_friction[0]);
    const float stiffness_ratio = (float)((double)t.longitudinal_friction * x_stiffness /
                                          ((double)t.lateral_friction * z_stiffness));
    const double inverse_lateral_grip = 1.0 / ((double)t.lateral_friction * wheel->load);
    t.lateral_speed = (float)dot(t.contact_velocity, t.side);
    const float forward_speed = (float)dot(t.contact_velocity, forward);

    /* A free wheel without brake rolls with the ground. */
    if (!wheel->spin_control_address && wheel->brake_torque <= 0.01f)
        wheel->angular_speed = (float)(forward_speed / (double)wheel->rolling_radius);
    wheel->lateral_speed = wheel->lateral_speed_copy = t.lateral_speed;

    /* Slip ratio: at speed the slip over the ground speed; slowly it
     * relaxes towards that over a distance tied to the tire's circumference,
     * damped where it changes sign and limited. */
    const double slip = (double)wheel->rolling_radius * wheel->angular_speed - forward_speed;
    const float slip_f = (float)slip;
    wheel->slip_speed = slip_f;
    t.forward_speed_abs = fabsf(forward_speed);
    double relaxation = (double)t.forward_speed_abs * wheel->ten_over_pi_radius * dt;
    relaxation += relaxation;
    const float relaxation_f = (float)relaxation;
    if (relaxation >= 1) {
        wheel->slip_ratio = (float)(slip / t.forward_speed_abs);
    } else {
        const float old = wheel->slip_ratio;
        const float next = (float)(((double)slip_f - (double)t.forward_speed_abs * old) *
                                   wheel->ten_over_pi_radius * dt + old);
        wheel->slip_ratio = next;
        if ((slip < 0 && next >= 0) || (slip >= 0 && next < 0))
            wheel->slip_ratio = (float)(next * (double)-0.3f);
        if ((double)old * wheel->slip_ratio < 0)
            wheel->slip_ratio = (float)(wheel->slip_ratio * (double)0.3f);
        if (wheel->slip_ratio > 50)
            wheel->slip_ratio = 50;
        else if (wheel->slip_ratio < -20)
            wheel->slip_ratio = -20;
    }
    wheel->relaxation = relaxation_f;
    wheel->slip_speed_copy = slip_f;
    const float longitudinal = (float)((double)z_stiffness * wheel->slip_ratio /
                                       ((double)t.longitudinal_friction * wheel->load));

    /* Slip angle: the same relaxation across the tire. */
    double lateral;
    t.relaxation_rate = wheel->inverse_pi_radius;
    if (relaxation_f < 1) {
        t.relaxation_rate = (float)((40.0f - relaxation_f * (double)39.0f) * t.relaxation_rate);
        lateral = ((double)t.lateral_speed - (double)t.forward_speed_abs * wheel->lateral_slip) *
                  t.relaxation_rate * dt + wheel->lateral_slip;
    } else {
        lateral = (double)t.lateral_speed / t.forward_speed_abs;
    }
    wheel->lateral_slip = (float)lateral;
    t.lateral_slip = wheel->lateral_slip;
    const double angle = atan2(t.lateral_slip, 1.0);
    t.slip_angle = (float)angle;
    wheel->slip_angle = (float)angle;
    const float lateral_load = (float)((double)t.lateral_slip * inverse_lateral_grip * x_stiffness);

    /* Camber stiffens or softens the tire against the slip. */
    const double camber_term = inverse_lateral_grip * camber_stiffness * camber;
    const double camber_factor = t.slip_angle >= 0 ? 1.0 - camber_term : camber_term + 1.0;
    const double lateral_norm = !(camber_factor < 1e-4f) ? lateral_load / camber_factor
                                                          : lateral_load * (double)10000.0f;
    const double combined2 = (double)longitudinal * longitudinal;

    /* A second lateral force from the pneumatic trail and offset. */
    double trail = magic_curve(fabs((double)lateral_load) * tire->pneumatic_offset * 0.852f,
                               3.75f, 2.75f, 2.3f) * 0.51f;
    if (trail < 0)
        trail = 0;
    if (lateral_load < 0)
        trail = -trail;
    if (wheel->index >= 2)
        trail = -trail;
    const float trail_force =
        (float)((double)tire->pneumatic_trail * wheel->load * trail * t.lateral_friction);

    /* The combined slip and the friction circle. */
    const float combined = (float)sqrt(lateral_norm * lateral_norm + combined2);
    wheel->combined_slip = combined;
    double blend = 1;
    if (!(combined > (float)two_pi)) {
        const double half = stiffness_ratio * (double)0.5f;
        blend = (half + 0.5f) - (0.5f - (double)(float)half) * cos(combined * (double)0.5f);
    }
    const float grip = (float)magic_curve(combined * (double)0.714f, 1.2f, 0.2f, 1.4f);
    double size = sqrt(blend * blend * t.lateral_slip * t.lateral_slip +
                       (double)wheel->slip_ratio * wheel->slip_ratio);
    if (size < 0.001f)
        size = 0.001f;
    const double ratio_x = wheel->slip_ratio / size * grip;
    const float rest = (float)((double)grip * grip - ratio_x * ratio_x);
    double ratio_y = signbit(rest) ? 0.0 : sqrt(rest);
    if (t.slip_angle >= 0)
        ratio_y = -ratio_y;
    wheel->lateral_force_ratio = (float)ratio_y;
    wheel->longitudinal_force_ratio = (float)ratio_x;

    float force_x = (float)(ratio_x * wheel->load * t.longitudinal_friction);
    double force_y = ratio_y * wheel->load * t.lateral_friction +
                     (double)trail_force * wheel->inverse_radius;

    /* Drag from the lateral force, against the spin, plus a part that grows
     * with the spin and the wheel's mass. */
    const double drag = fabs(cos(t.slip_angle - half_pi) * force_y) * tire->induced_drag;
    wheel->rolling_drag = (float)(signbit(wheel->angular_speed) ? -drag : drag);
    wheel->unknown_364 = wheel->unknown_368 = 0;
    wheel->rolling_drag = (float)((double)wheel->mass * wheel->angular_speed * spin_drag +
                                  wheel->rolling_drag);

    /* Near standstill the tire also damps the speed at the contact. */
    if (fabsf(t.lateral_speed) <= 0.15f)
        force_y = sqrt((double)t.relaxation_rate * wheel->load * x_stiffness * 0.101936795f) *
                  t.lateral_speed * -0.3f + force_y;
    if (t.forward_speed_abs <= 0.15f)
        force_x = (float)(sqrt((double)wheel->load * wheel->ten_over_pi_radius * z_stiffness *
                               0.101936795f) * forward_speed * -0.3f + force_x);
    wheel->lateral_force = (float)force_y;
    wheel->unknown_35c = 0;
    wheel->longitudinal_force = force_x;
    t.longitudinal_force = force_x;

    float force[3];
    for (int i = 0; i < 3; ++i)
        force[i] = (float)(t.side[i] * force_y + (double)forward[i] * force_x);
    for (int i = 0; i < 3; ++i)
        body->force[i] = (float)((double)force[i] + body->force[i]);
    for (int i = 0; i < 3; ++i)
        t.arm[i] = (float)((double)t.contact[i] - pose[12 + i]);
    add_moment(body->torque, t.arm, force);

    /* Static friction, applied below the wheel's center: the force the
     * tire may still hold, limited by what stops the lateral motion in one
     * step. */
    const double static_lateral = (double)wheel->load * wheel->lateral_force_ratio;
    t.static_lateral = (float)static_lateral;
    const double static_boost = static_lateral * tire->friction_boost;
    t.static_longitudinal =
        (float)((double)wheel->load * wheel->longitudinal_force_ratio * tire->friction_boost);
    t.lateral_limit = fabsf((float)((double)wheel->load * wheel->lateral_speed_copy * inverse_dt));
    double hold = static_boost;
    if ((double)t.static_lateral + static_boost > t.lateral_limit)
        hold = t.static_lateral > t.lateral_limit ? 0.0
                                                  : (double)t.lateral_limit - t.static_lateral;
    for (int i = 0; i < 3; ++i)
        t.static_force[i] = (float)(t.side[i] * hold + (double)t.static_longitudinal * forward[i]);
    const float below_center[3] = {0, 0, wheel->transform[14]};
    transform_point(t.center, below_center, pose);
    for (int i = 0; i < 3; ++i)
        body->force[i] = (float)((double)t.static_force[i] + body->force[i]);
    for (int i = 0; i < 3; ++i)
        t.center_arm[i] = (float)((double)t.center[i] - pose[12 + i]);
    add_moment(body->torque, t.center_arm, t.static_force);

    /* The torques on the wheel itself. */
    const double resistance = (double)wheel->load * tire->rolling_resistance;
    wheel->rolling_resistance = (float)resistance;
    wheel->tire_torque = (float)((-(double)force_x - t.static_longitudinal) * wheel->rolling_radius);
    resist_spin(wheel, wheel->rolling_drag, resistance);
    if (terms)
        *terms = t;
    return 1;
}

Fo2WheelSpinTerms fo2_wheel_integrate_spin(Fo2Wheel *wheel, Fo2WheelSpinControl *control,
                                           float dt)
{
    Fo2WheelSpinTerms terms = {0};
    const float before = wheel->angular_speed;
    if (!control) {
        /* A free wheel: the tire's torque accelerates it, the resistance
         * brakes it to zero at most. It never crosses zero in one step. */
        const double step = (double)dt * wheel->inverse_moment_of_inertia;
        const float speed = (float)(step * wheel->tire_torque + wheel->angular_speed);
        wheel->angular_speed = terms.free_speed = speed;
        const double resistance = fabs((double)wheel->resistance_torque) * step;
        if (resistance > fabsf(speed))
            wheel->angular_speed = 0;
        else
            wheel->angular_speed = (float)(speed < 0 ? speed + resistance : speed - resistance);
        if (before >= 0 && wheel->angular_speed < 0) {
            wheel->angular_speed = -1e-4f;
            wheel->slip_ratio = 0;
        } else if (before <= 0 && wheel->angular_speed > 0) {
            wheel->angular_speed = 1e-4f;
            wheel->slip_ratio = 0;
        }
    } else {
        const int side = wheel->index & 1;
        const uint32_t bit = 1u << side;
        if (!(control->stopped_sides & bit)) {
            const double speed = (double)dt * control->acceleration[side] + wheel->angular_speed;
            wheel->angular_speed = (float)speed;
            if ((before > 0 && speed < 0) || (before < 0 && speed > 0)) {
                if (control->mode == 1)
                    control->stopped_sides |= bit;
                wheel->angular_speed = 0;
            }
        }
    }

    /* Turn the wheel and keep the angle within one turn. */
    double angle = (double)dt * wheel->angular_speed + wheel->spin_angle;
    wheel->spin_angle = (float)angle;
    if (angle > two_pi) {
        angle = wheel->spin_angle;
        do
            angle -= two_pi;
        while (angle > two_pi);
        wheel->spin_angle = (float)angle;
    }
    angle = wheel->spin_angle;
    if (angle < 0) {
        terms.raised = 1;
        do
            angle += two_pi;
        while (angle < 0);
        wheel->spin_angle = (float)angle;
    }
    terms.last_angle = angle;
    return terms;
}
