/* Guest ABI for the tire methods (vtable 0x0066AA20): thiscall with ECX at
 * wheel + 0xF0. The forces (slot 2, 0x0044E0F0) take no arguments, the spin
 * update (slot 3, 0x0044F080) takes the time step and pops it. */
#include "recomp_types.h"
#include "vehicle/tire.h"

#include <math.h>
#include <stddef.h>

enum { TIRE = 0xF0, VEHICLE_BODY = 0x1B0, DT = 0x6D5FB0, INVERSE_DT = 0x6D5FAC };

/* FNSTSW after comparing a value with zero, TOP at `depth` entries. */
static uint32_t status_against_zero(double value, unsigned depth)
{
    const uint32_t c = isnan(value) ? 0x4500 : value < 0 ? 0x100 : value == 0 ? 0x4000 : 0;
    return c | ((0u - depth) & 7) << 11;
}

/* add esp, n: the last flag writer of both methods. */
static void add_flags(uint32_t value, uint32_t increment)
{
    g_flag_k = FK_ADD;
    g_flag_a = value;
    g_flag_b = increment;
    g_flag_cf = value + increment < value;
}

static void store3(uint32_t address, const float v[3])
{
    memcpy((void *)ADDR(address), v, 3 * sizeof *v);
}

void __wrap_sub_0044E0F0(void)
{
    const uint32_t e = g_esp, self = g_ecx, address = self - TIRE;
    Fo2Wheel *wheel = (Fo2Wheel *)ADDR(address);
    const uint32_t body = wheel->vehicle_address + VEHICLE_BODY;
    const uint32_t contact = wheel->contact;
    const uint32_t radius_bits = MEM32(address + offsetof(Fo2Wheel, radius));

    /* sub esp, 0xC0; push ebp, esi, edi. g is the bottom of the locals. */
    const uint32_t g = e - 0xC0;
    MEM32(g - 4) = g_ebp;
    MEM32(g - 8) = g_esi;
    MEM32(g - 12) = g_edi;
    MEM32(g + 0x04) = radius_bits;
    MEM32(g + 0xB0) = body;

    Fo2TireTerms t;
    const Fo2TireDynamics *tire = (const Fo2TireDynamics *)ADDR(wheel->tire_dynamics_address);
    if (fo2_tire_update(wheel, (Fo2RigidBody *)ADDR(body), tire, MEMF(DT), MEMF(INVERSE_DT), &t)) {
        MEM32(g - 16) = g_ebx;
        MEM32(g + 0x00) = g + 0x68;
        MEMF(g + 0x04) = t.lateral_limit;
        MEMF(g + 0x08) = t.longitudinal_force;
        MEMF(g + 0x0C) = t.static_lateral;
        store3(g + 0x10, t.side);
        store3(g + 0x1C, t.static_force);
        store3(g + 0x28, t.arm);
        store3(g + 0x34, t.contact_velocity);
        MEM32(g + 0x40) = g + 0x1C;
        MEMF(g + 0x44) = t.static_longitudinal;
        MEM32(g + 0x48) = body + offsetof(Fo2RigidBody, torque);
        store3(g + 0x4C, t.axle);
        store3(g + 0x58, t.contact);
        MEMF(g + 0x64) = t.relaxation_rate;
        store3(g + 0x68, t.center_arm);
        store3(g + 0x74, t.heading);
        MEM32(g + 0x80) = MEM32(g + 0x84) = 0;
        MEMF(g + 0x88) = wheel->transform[14];
        store3(g + 0x8C, t.center);
        store3(g + 0x98, t.contact_local);
        MEMF(g + 0xA4) = t.slip_angle;
        MEMF(g + 0xA8) = t.forward_speed_abs;
        MEMF(g + 0xAC) = t.lateral_speed;
        MEMF(g + 0xB4) = t.lateral_slip;
        MEMF(g + 0xB8) = t.lateral_friction;
        MEMF(g + 0xBC) = t.longitudinal_friction;
        g_eax = (body + offsetof(Fo2RigidBody, torque)) & 0xffff0000u;
        g_ecx = g + 0x68;
        g_edx = g + 0x1C;
    } else {
        g_eax = contact & 0xffff0000u;
        g_ecx = radius_bits;
    }
    /* Both paths end comparing the angular speed with zero, two deep. */
    g_eax |= status_against_zero(wheel->angular_speed, g_fp_top + 2);
    add_flags(g, 0xC0);
    g_esp = e + 4;
}

void __wrap_sub_0044F080(void)
{
    const uint32_t e = g_esp, self = g_ecx;
    Fo2Wheel *wheel = (Fo2Wheel *)ADDR(self - TIRE);
    const uint32_t speed_bits = MEM32(self - TIRE + offsetof(Fo2Wheel, angular_speed));
    const uint32_t control = wheel->spin_control_address;

    /* sub esp, 8; push ebp, esi; the driven path also pushes ebx, edi. */
    MEM32(e - 4) = speed_bits;
    MEM32(e - 12) = g_ebp;
    MEM32(e - 16) = g_esi;
    const Fo2WheelSpinTerms terms = fo2_wheel_integrate_spin(
        wheel, control ? (Fo2WheelSpinControl *)ADDR(control) : NULL, MEMF(e + 4));
    if (control) {
        MEM32(e - 20) = g_ebx;
        MEM32(e - 24) = g_edi;
        g_ecx = (uint32_t)wheel->index & 1;
    } else {
        MEMF(e - 8) = terms.free_speed;
    }
    g_edx = self;
    /* FCOMP pops before FNSTSW; only the loop's FCOM keeps the angle. */
    g_eax = (speed_bits & 0xffff0000u) |
            status_against_zero(terms.last_angle, g_fp_top + (terms.raised ? 1 : 0));
    add_flags(e - 8, 8);
    g_esp = e + 8;
}
