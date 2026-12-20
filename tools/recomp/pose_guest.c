/* Guest calling conventions for joint coordinates and stops. */
#include "recomp_types.h"
#include "physics/body.h"
#include "physics/constraints.h"
#include "physics/dynamics.h"
#include "physics/hinge.h"

static float *vector_at(uint32_t address)
{
    return address ? (float *)ADDR(address) : NULL;
}

static void test_register(uint32_t value)
{
    g_flag_k = FK_TEST;
    g_flag_a = g_flag_b = value;
    g_flag_cf = 0;
}

static void add_flags(uint32_t value, uint32_t increment)
{
    g_flag_k = FK_ADD;
    g_flag_a = value;
    g_flag_b = increment;
    g_flag_cf = value + increment < value;
}

/* TEST AH after FNSTSW. TOP encodes the x87 depth at the comparison. */
static void test_status(uint32_t status, unsigned depth, uint32_t mask)
{
    status |= ((0u - depth) & 7) << 11;
    g_flag_k = FK_NARROW(FK_TEST, 24);
    g_flag_a = status << 16;
    g_flag_b = mask << 24;
    g_flag_cf = 0;
}

void __wrap_sub_00564ED0(void)
{
    const double angle = fo2_joint_axis_angle(vector_at(g_eax), vector_at(g_ecx));
    fp_push_impl(g_st, &g_fp_top, angle);
    /* Positive results wrapped at pi before the final sign change. */
    const uint32_t comparison = isnan(angle) ? 0x4500 : angle > 0 ? 0 :
                                angle == -0x1.921fb6p+1f ? 0x4000 : 0x100;
    test_status(comparison, g_fp_top, 0x41);
    g_eax = (g_eax & 0xffff0000u) | (g_flag_a >> 16);
    g_esp += 4;
}

void __wrap_sub_0056DDD0(void)
{
    Fo2LimitMotor *motor = (Fo2LimitMotor *)ADDR(g_ecx);
    const float angle = *vector_at(g_esp + 4);
    g_eax = fo2_limit_motor_test(motor, angle);
    g_edx = motor->active_limit;
    if (g_edx == FO2_LIMIT_LOWER)
        test_status(angle == motor->lower ? 0x4000 : 0x100, g_fp_top + 1, 0x41);
    else if (g_edx == FO2_LIMIT_UPPER)
        test_status(angle == motor->upper ? 0x4000 : 0, g_fp_top, 1);
    else
        test_register(0);
    g_esp += 8;
}

void __wrap_sub_005653F0(void)
{
    Fo2Hinge *hinge = (Fo2Hinge *)ADDR(g_edx);
    g_eax = hinge->joint.links[0].body_address;
    test_register(g_eax);
    if (g_eax) {
        g_ecx = hinge->joint.links[1].body_address;
        test_register(g_ecx);
        const Fo2RigidBody *a = (const Fo2RigidBody *)ADDR(g_eax);
        const Fo2RigidBody *b = (const Fo2RigidBody *)ADDR(g_ecx);
        fo2_hinge_store_relative_rotation(&hinge->pose, a->orientation,
                                          g_ecx ? b->orientation : NULL);
        if (!g_ecx)
            g_eax = MEM32(g_eax + offsetof(Fo2RigidBody, orientation[3]));
    }
    g_esp += 4;
}

static void anchors(uint32_t joint_address, uint32_t out, uint32_t sp, int hinge)
{
    const Fo2Joint *joint = (const Fo2Joint *)ADDR(joint_address);
    const uint32_t a = joint->links[0].body_address, b = joint->links[1].body_address;
    const uint32_t frame = ((sp - 4) & ~15u) - 48;
    MEM32(sp - 4) = g_ebp;
    MEM32(frame) = g_edi;
    g_eax = a;
    test_register(a);
    if (!a)
        return;

    float point[3];
    memcpy(point, vector_at(g_ecx), sizeof point);
    memcpy((void *)ADDR(frame + 32), point, sizeof point);
    /* Only the last body's offset remains in the temporary. */
    const float *body = vector_at(b ? b : a);
    for (int i = 0; i < 3; ++i)
        vector_at(frame + 16)[i] = point[i] - body[12+i];
    if (hinge)
        fo2_hinge_set_anchor((Fo2HingePose *)ADDR(out), vector_at(a), vector_at(b), point);
    else
        fo2_joint_local_anchors(vector_at(out), vector_at(a), vector_at(b), point);
    if (b) {
        *vector_at(frame + 28) = -body[15];
        MEM32(frame + 4) = g_edx = b;
        MEM32(frame + 8) = g_eax = out + 16;
        MEM32(frame + 12) = g_ecx = frame + 16;
        add_flags(out, 16);
    } else {
        MEM32(frame + 4) = a;
        MEM32(frame + 8) = frame + 16;
        g_edx = MEM32(frame + 32);
        g_eax = MEM32(frame + 36);
        g_ecx = MEM32(frame + 40);
        test_register(0);
    }
}

void __wrap_sub_00564F40(void)
{
    anchors(g_esi, MEM32(g_esp + 4), g_esp, 0);
    g_esp += 8;
}

void __wrap_sub_00565270(void)
{
    const uint32_t out = g_eax + offsetof(Fo2Hinge, pose);
    MEM32(g_esp - 4) = g_esi;
    MEM32(g_esp - 8) = out;
    MEM32(g_esp - 12) = RECOMP_RETADDR;
    anchors(g_eax, out, g_esp - 12, 1);
    g_esp += 4;
}

void __wrap_sub_00565280(void)
{
    const uint32_t address = g_ecx;
    Fo2Hinge *hinge = (Fo2Hinge *)ADDR(address);
    const uint32_t a = hinge->joint.links[0].body_address, b = hinge->joint.links[1].body_address;
    const uint32_t frame = ((g_esp - 4) & ~15u) - 32;
    MEM32(g_esp - 4) = g_ebp;
    MEM32(frame) = g_esi;
    const Fo2JointAxis axis = fo2_hinge_set_axis(&hinge->pose, vector_at(a), vector_at(b),
                                                 vector_at(g_eax));
    memcpy((void *)ADDR(frame + 16), axis.unit, sizeof axis.unit);
    MEM32(frame + 28) = 0;
    if (b) {
        MEM32(frame + 4) = g_ecx = frame + 16;
        MEM32(frame + 8) = g_edx = b;
        MEM32(frame + 12) = g_eax = address + offsetof(Fo2Hinge, pose.axis_b);
        add_flags(address, offsetof(Fo2Hinge, pose.axis_b));
    } else {
        MEM32(frame + 4) = address + offsetof(Fo2Hinge, pose.axis_a);
        MEM32(frame + 8) = a;
        MEM32(frame + 12) = frame + 16;
        g_eax = MEM32(frame + 20);
        g_ecx = MEM32(frame + 24);
        g_edx = 0;
        test_register(0);
    }
    g_esp += 4;
}

void __wrap_sub_005650C0(void)
{
    const Fo2Joint *joint = (const Fo2Joint *)ADDR(g_edi);
    const uint32_t a = joint->links[0].body_address, b = joint->links[1].body_address;
    const uint32_t first = MEM32(g_esp + 4), second = MEM32(g_esp + 8);
    const uint32_t frame = g_esp - 24;
    MEM32(frame) = g_ebx;
    g_eax = a;
    if (a) {
        const Fo2JointAxis axis = fo2_joint_local_axes(vector_at(first), vector_at(second),
                                                      vector_at(a), vector_at(b), vector_at(g_esi));
        memcpy((void *)ADDR(frame + 12), axis.unit, sizeof axis.unit);
        g_ecx = first;
        if (first) {
            MEM32(frame + 4) = g_edx = a;
            MEM32(frame + 8) = g_ecx = frame + 12;
            g_eax = first;
        } else {
            *vector_at(frame + 4) = axis.inverse_length;
        }
        if (second && b) {
            MEM32(frame + 8) = g_ecx = frame + 12;
            MEM32(g_esp + 4) = g_edx = b;
            g_eax = second;
        } else if (second) {
            g_edx = MEM32(second);
            g_eax = MEM32(second + 4);
            g_ecx = MEM32(second + 8);
        }
    }
    add_flags(frame + 4, 20);
    g_esp += 12;
}

void __wrap_sub_00565530(void)
{
    Fo2Hinge *hinge = (Fo2Hinge *)ADDR(g_ecx);
    const uint32_t a = hinge->joint.links[0].body_address, b = hinge->joint.links[1].body_address;
    const uint32_t out = MEM32(g_esp + 4);
    const uint32_t orientation = offsetof(Fo2RigidBody, orientation);
    const Fo2HingeMeasurement result = fo2_measure_hinge(
        hinge, vector_at(a + orientation), b ? vector_at(b + orientation) : NULL);
    memcpy((void *)ADDR(out), &result.rows, sizeof result.rows);
    memcpy((void *)ADDR(g_esp - 16), result.delta, sizeof result.delta);
    /* The nested angle call leaves its unrounded result in the popped slot. */
    g_st_win[g_fp_sp - 1] = result.angle;
    g_st_i64_win[g_fp_sp - 1] = 0;
    MEM32(g_esp - 24) = g_esi;
    MEM32(g_esp - 32) = RECOMP_RETADDR;
    MEM32(g_esp - 28) = MEM32(g_esp - 20) = MEM32(g_ecx + offsetof(Fo2Hinge, angle));
    g_edx = hinge->motor.active_limit;
    g_eax = g_edx ? 6 : out;
    g_ecx = g_edx ? out : g_ecx + offsetof(Fo2Hinge, motor);
    add_flags(g_esp - 20, 20);
    g_esp += 8;
}

void __wrap_sub_00564B40(void)
{
    const uint32_t frame = ((g_esp - 4) & ~15u) - 48;
    MEM32(g_esp - 4) = g_ebp;
    MEM32(frame) = g_edi;
    float p[3], q[3];
    const Fo2PlaneProjection projection = fo2_plane_space(p, q, vector_at(g_ecx));
    uint32_t bits;
    memcpy(&bits, &projection.length_squared, sizeof bits);
    g_flag_k = FK_CMP;
    g_flag_a = 0x5f3759dfu;
    g_flag_b = bits >> 1;
    g_flag_cf = g_flag_a < g_flag_b;
    if (projection.use_yz) {
        *vector_at(frame + 4) = projection.scale;
        *vector_at(frame + 8) = projection.length_squared;
    } else {
        MEM32(frame + 4) = g_flag_a - g_flag_b;
        *vector_at(frame + 8) = projection.scale;
        *vector_at(frame + 12) = projection.length_squared;
    }
    /* Two components in each result go through the stack. The guest also
     * copies the existing fourth words, even though the solver ignores them. */
    memcpy((void *)ADDR(frame + 16), p, 8);
    memcpy((void *)ADDR(frame + 36), q + 1, 8);
    memcpy((void *)ADDR(g_esi), p, sizeof p);
    memcpy((void *)ADDR(g_edx), q, sizeof q);
    MEM32(g_esi + 12) = MEM32(frame + 28);
    MEM32(g_edx + 12) = g_eax = MEM32(frame + 44);
    g_ecx = MEM32(frame + 40);
    g_esp += 4;
}
