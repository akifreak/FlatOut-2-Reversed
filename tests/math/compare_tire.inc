#include "math/euler.h"
#include "vehicle/tire.h"

/* A wheel, its vehicle's body, the surface's tire record and a spin control
 * in one compared region. The time step lives in .bss. */
enum { TIRE_WHEEL = 0x20000, TIRE_VEHICLE = 0x20400, TIRE_DYNAMICS = 0x20800,
       TIRE_CONTROL = 0x20900, TIRE_END = 0x20A00, TIRE_DT = 0x6D5FB0, TIRE_INVERSE_DT = 0x6D5FAC };

static uint32_t tire_state;

static uint32_t tire_next(void)
{
    tire_state = tire_state * 1664525u + 1013904223u;
    return tire_state;
}

/* Uniform in [lo, hi). */
static float tire_uniform(float lo, float hi)
{
    return lo + (hi - lo) * (float)(tire_next() >> 8) * 0x1p-24f;
}

/* Signed, with a magnitude between 10^lo and 10^hi. */
static float tire_magnitude(float lo, float hi)
{
    const float value = powf(10.0f, tire_uniform(lo, hi));
    return tire_next() >> 31 ? -value : value;
}

/* Finite values of varied magnitude; the exponent comes from the high bits. */
static void tire_fill(uint32_t from, uint32_t to)
{
    for (uint32_t i = from; i < to; i += 4) {
        const uint32_t s = tire_next();
        MEMF(i) = ldexpf((float)((int)((s >> 5) & 0xffffff) - 0x800000) * 0x1p-23f,
                         (int)(s >> 29) - 3);
    }
}

static void tire_vector(float v[3], float lo, float hi)
{
    for (int i = 0; i < 3; ++i)
        v[i] = tire_magnitude(lo, hi);
}

static struct {
    int no_contact, contact, relaxed, direct, forward_fallback, side_fallback;
    int slow_lateral, slow_forward, hold_zero, ratio_limited;
    int free_spin, controlled, stopped, wrapped_down, wrapped_up, crossed, relaxation_edge;
} tire_cover;

/* Choose the wheel's relaxation factor so that the doubled relaxation lands
 * just below 1 and rounds to 1.0f: only the double decides the branch. */
static void tire_relaxation_edge(Fo2Wheel *wheel, float dt)
{
    static unsigned char scratch[TIRE_END - TIRE_WHEEL];
    memcpy(scratch, memory + TIRE_WHEEL, sizeof scratch);
    Fo2TireTerms terms;
    if (!fo2_tire_update((Fo2Wheel *)scratch, (Fo2RigidBody *)(scratch + (TIRE_VEHICLE + 0x1B0 - TIRE_WHEEL)),
                         (const Fo2TireDynamics *)(scratch + (TIRE_DYNAMICS - TIRE_WHEEL)), dt, 1 / dt,
                         &terms) || !(terms.forward_speed_abs > 0))
        return;
    float k = nextafterf(nextafterf((float)(1.0 / (2.0 * terms.forward_speed_abs * dt)), INFINITY), INFINITY);
    for (int i = 0; i < 16; ++i, k = nextafterf(k, 0)) {
        double relaxation = (double)terms.forward_speed_abs * k * dt;
        relaxation += relaxation;
        if (relaxation < 1 && (float)relaxation == 1) {
            wheel->ten_over_pi_radius = k;
            ++tire_cover.relaxation_edge;
            return;
        }
    }
}

/* A driving situation: a rotated body, a steered wheel, a nearly level
 * ground and the parameters the loader would produce. */
static void tire_plausible(Fo2Wheel *wheel, Fo2RigidBody *body, Fo2TireDynamics *tire, int n)
{
    float m[16];
    fo2_euler_to_matrix(m, tire_uniform(-0.3f, 0.3f), tire_uniform(-3.2f, 3.2f), tire_uniform(-0.3f, 0.3f));
    m[12] = tire_uniform(-500, 500);
    m[13] = tire_uniform(-50, 50);
    m[14] = tire_uniform(-500, 500);
    memcpy(body->transform, m, sizeof m);
    /* Every fourth situation nearly at rest, where static friction holds. */
    const float slow = n % 8 == 0 ? -4 : 0;
    tire_vector(body->velocity, -3 + slow, 2 + slow);
    tire_vector(body->angular_velocity, -3 + slow, 0.5f + slow);

    fo2_euler_to_matrix(wheel->transform, 0, tire_uniform(-0.6f, 0.6f), tire_uniform(-0.1f, 0.1f));
    wheel->transform[12] = tire_uniform(-1, 1);
    wheel->transform[13] = tire_uniform(-0.5f, 0.5f);
    wheel->transform[14] = tire_uniform(-2, 2);
    wheel->radius = tire_uniform(0.25f, 0.45f);
    wheel->inverse_radius = 1 / wheel->radius;
    wheel->inverse_pi_radius = 1 / (wheel->radius * 3.14159274f);
    wheel->ten_over_pi_radius = 10 * wheel->inverse_pi_radius;
    wheel->mass = tire_uniform(10, 30);
    wheel->angular_speed = n % 17 == 0 ? 0 : tire_magnitude(-3, 2.5f);
    wheel->brake_torque = n % 3 ? 0 : tire_uniform(0, 3000);
    wheel->load = n % 13 == 0 ? tire_uniform(-0.02f, 0.02f) : tire_uniform(0, 12000);
    wheel->contact = n % 11 == 0 ? 0 : 1 + (tire_next() >> 16) * 0x10000u;
    wheel->index = n % 4;
    wheel->slip_ratio = tire_uniform(-25, 55);
    wheel->lateral_slip = tire_magnitude(-3, 1);

    /* The ground normal: up, tilted a little, or now and then along the
     * wheel's axle or heading so that a direction falls back. */
    float axle[3], heading[3];
    for (int i = 0; i < 3; ++i) {
        axle[i] = wheel->transform[0] * m[i] + wheel->transform[1] * m[4 + i] + wheel->transform[2] * m[8 + i];
        heading[i] = wheel->transform[8] * m[i] + wheel->transform[9] * m[4 + i] + wheel->transform[10] * m[8 + i];
    }
    if (n % 23 == 0) {
        memcpy(wheel->normal, axle, sizeof axle);
    } else if (n % 29 == 0) {
        memcpy(wheel->normal, heading, sizeof heading);
    } else {
        float normal[3] = {tire_uniform(-0.2f, 0.2f), 1, tire_uniform(-0.2f, 0.2f)};
        const float length = sqrtf(normal[0] * normal[0] + 1 + normal[2] * normal[2]);
        for (int i = 0; i < 3; ++i)
            wheel->normal[i] = normal[i] / length;
    }

    tire->rolling_resistance = tire_uniform(0, 0.05f);
    tire->induced_drag = tire_uniform(0, 0.5f);
    tire->pneumatic_trail = tire_uniform(0, 0.5f);
    tire->pneumatic_offset = tire_uniform(0, 3);
    tire->z_stiffness[0] = n % 5 ? 0 : tire_uniform(-1, 1);
    tire->z_stiffness[1] = tire_uniform(5, 40);
    tire->x_stiffness[0] = tire_uniform(5, 40);
    tire->x_stiffness[1] = tire_uniform(1, 8);
    tire->camber_stiffness[0] = 50;
    tire->camber_stiffness[1] = 6.4f;
    tire->z_friction[0] = tire_uniform(0.8f, 1.6f);
    tire->z_friction[1] = tire_uniform(-0.08f, 0);
    tire->x_friction[0] = tire_uniform(0.8f, 1.6f);
    tire->x_friction[1] = tire_uniform(-0.08f, 0);
    tire->friction_boost = tire_uniform(0, 1);
}

static void tire_compare_region(const char *name, int n, const unsigned char *copy)
{
    for (size_t i = 0; i < TIRE_END - TIRE_WHEEL; ++i) {
        if (copy[i] != memory[TIRE_WHEEL + i]) {
            fprintf(stderr, "%s case %d, +0x%zx: C %02x, lift %02x\n", name, n, i, copy[i],
                    memory[TIRE_WHEEL + i]);
            exit(EXIT_FAILURE);
        }
    }
    ++comparisons;
}

static void tire_registers(int n)
{
    g_eax = 0xabcdef01;
    g_ecx = TIRE_WHEEL + 0xF0;
    g_edx = 0x55555555;
    g_ebx = 0x13579bdf;
    g_esi = 0x2468ace0;
    g_edi = 0xfedcba98;
    g_ebp = 0x31415927u + n;
    g_esp += 4 * (n % 4);
    g_fp_top = n % 8;
    memset(memory + g_esp - 0x100, n & 255, 0x100);
}

static void compare_tire(int n, const float left[16], const float right[16])
{
    _Static_assert(TIRE_WHEEL + sizeof(Fo2Wheel) <= TIRE_VEHICLE, "wheel overlaps the vehicle");
    _Static_assert(TIRE_VEHICLE + 0x1B0 + sizeof(Fo2RigidBody) <= TIRE_DYNAMICS, "body overlaps");
    _Static_assert(TIRE_DYNAMICS + sizeof(Fo2TireDynamics) <= TIRE_CONTROL, "record overlaps");
    _Static_assert(TIRE_CONTROL + sizeof(Fo2WheelSpinControl) <= TIRE_END, "control overlaps");
    static unsigned char copy[TIRE_END - TIRE_WHEEL];
    Fo2Wheel *wheel = (Fo2Wheel *)(memory + TIRE_WHEEL);
    Fo2RigidBody *body = (Fo2RigidBody *)(memory + TIRE_VEHICLE + 0x1B0);
    Fo2TireDynamics *tire = (Fo2TireDynamics *)(memory + TIRE_DYNAMICS);
    Fo2WheelSpinControl *control = (Fo2WheelSpinControl *)(memory + TIRE_CONTROL);

    /* 0x0044E0F0: the forces. Odd cases take any finite values. */
    tire_state = 0x44E0F0u + (uint32_t)n * 2654435761u;
    reset_guest(left, right);
    tire_fill(TIRE_WHEEL, TIRE_END);
    if (n % 2 == 0)
        tire_plausible(wheel, body, tire, n);
    else
        wheel->contact = n % 7 != 1;
    wheel->vehicle_address = TIRE_VEHICLE;
    wheel->tire_dynamics_address = TIRE_DYNAMICS;
    wheel->spin_control_address = n % 3 == 0 ? TIRE_CONTROL : 0;
    wheel->index = (int32_t)(tire_next() >> 29) - 2;
    const float dt = n % 4 ? 0.01f : tire_uniform(0.001f, 0.05f);
    MEMF(TIRE_DT) = dt;
    MEMF(TIRE_INVERSE_DT) = 1 / dt;
    if (n % 62 == 0)
        tire_relaxation_edge(wheel, dt);
    tire_registers(n);
    memcpy(copy, memory + TIRE_WHEEL, sizeof copy);
    check_adapter("tire forces", n, sub_0044E0F0, __wrap_sub_0044E0F0, TIRE_WHEEL,
                  TIRE_END - TIRE_WHEEL);

    Fo2Wheel *mine = (Fo2Wheel *)copy;
    Fo2TireTerms terms;
    const int touched = fo2_tire_update(mine, (Fo2RigidBody *)(copy + (TIRE_VEHICLE + 0x1B0 - TIRE_WHEEL)),
                                        (const Fo2TireDynamics *)(copy + (TIRE_DYNAMICS - TIRE_WHEEL)),
                                        dt, 1 / dt, &terms);
    tire_compare_region("tire forces", n, copy);
    if (!touched) {
        ++tire_cover.no_contact;
    } else {
        ++tire_cover.contact;
        tire_cover.relaxed += mine->relaxation < 1;
        tire_cover.direct += mine->relaxation >= 1;
        tire_cover.slow_lateral += fabsf(terms.lateral_speed) <= 0.15f;
        tire_cover.slow_forward += terms.forward_speed_abs <= 0.15f;
        tire_cover.hold_zero += terms.static_lateral > terms.lateral_limit;
        tire_cover.ratio_limited += mine->slip_ratio == 50 || mine->slip_ratio == -20;
        tire_cover.forward_fallback += n % 23 == 0 && n % 2 == 0;
        tire_cover.side_fallback += n % 29 == 0 && n % 2 == 0;
    }

    /* 0x0044F080: the spin, the time step on the stack. */
    tire_state = 0x44F080u + (uint32_t)n * 2654435761u;
    reset_guest(left, right);
    tire_fill(TIRE_WHEEL, TIRE_END);
    wheel->spin_control_address = n % 3 == 0 ? TIRE_CONTROL : 0;
    wheel->index = (int32_t)(tire_next() >> 29) - 2;
    wheel->angular_speed = n % 9 == 0 ? 0 : tire_magnitude(-3, 2.5f);
    wheel->spin_angle = n % 6 == 0 ? tire_uniform(-7, 14) : tire_uniform(-1, 7);
    if (n % 2 == 0) {
        wheel->inverse_moment_of_inertia = tire_uniform(0.2f, 5);
        wheel->tire_torque = tire_magnitude(-1, 3.5f);
        wheel->resistance_torque = tire_magnitude(-1, 3.5f);
    }
    control->stopped_sides = tire_next() >> 30;
    control->mode = (int32_t)(tire_next() >> 31);
    control->acceleration[0] = tire_magnitude(-1, 3);
    control->acceleration[1] = tire_magnitude(-1, 3);
    float step = n % 4 ? 0.01f : tire_uniform(0.001f, 0.2f);
    if (n % 41 == 0) {
        /* A driven wheel whose speed falls to -2^-155: zero as a float,
         * but the game compares the double and stops the wheel. 9273 times
         * 3705353 is 2^35 + 1. */
        wheel->spin_control_address = TIRE_CONTROL;
        wheel->index = 2;
        control->stopped_sides = 0;
        control->acceleration[0] = -3705353 * 0x1p-142f;
        wheel->angular_speed = 0x1p-120f;
        step = 9273 * 0x1p-13f;
    } else if (n % 41 == 1) {
        /* An angle a little above two pi that rounds to it. */
        wheel->spin_control_address = 0;
        wheel->angular_speed = 1e-9f;
        wheel->tire_torque = wheel->resistance_torque = 0;
        wheel->spin_angle = 6.28318548f;
        step = 0.01f;
    }
    tire_registers(n);
    MEMF(g_esp + 4) = step;
    memcpy(copy, memory + TIRE_WHEEL, sizeof copy);
    check_adapter("wheel spin", n, sub_0044F080, __wrap_sub_0044F080, TIRE_WHEEL,
                  TIRE_END - TIRE_WHEEL);

    mine = (Fo2Wheel *)copy;
    const float before = mine->angular_speed, angle = mine->spin_angle;
    Fo2WheelSpinControl *mine_control = (Fo2WheelSpinControl *)(copy + (TIRE_CONTROL - TIRE_WHEEL));
    const uint32_t stopped = mine_control->stopped_sides;
    const Fo2WheelSpinTerms spin = fo2_wheel_integrate_spin(
        mine, mine->spin_control_address ? mine_control : NULL, step);
    tire_compare_region("wheel spin", n, copy);
    tire_cover.free_spin += !mine->spin_control_address;
    tire_cover.controlled += mine->spin_control_address && !(stopped & (1u << (mine->index & 1)));
    tire_cover.stopped += mine_control->stopped_sides != stopped;
    tire_cover.wrapped_up += spin.raised;
    tire_cover.wrapped_down += angle + step * before > 6.3f;
    tire_cover.crossed += !mine->spin_control_address &&
        (mine->angular_speed == 1e-4f || mine->angular_speed == -1e-4f);

    if (n == CASES - 1) {
        const int *counts = (const int *)&tire_cover;
        for (size_t i = 0; i < sizeof tire_cover / sizeof *counts; ++i) {
            if (counts[i] < 5) {
                fprintf(stderr, "tire coverage: branch %zu taken %d times\n", i, counts[i]);
                exit(EXIT_FAILURE);
            }
        }
    }
}
