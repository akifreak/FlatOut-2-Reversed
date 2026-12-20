/* The lifted callers keep 32-bit addresses even in the 64-bit executable. */
#include "recomp_types.h"
#include "physics/dynamics.h"
#include "physics/hinge.h"
#include "physics/joint_list.h"
#include "physics/sweep.h"
#include "vehicle/wheel.h"

static void return_after_xor(void)
{
    g_flag_k = FK_TEST;
    g_flag_a = g_flag_b = g_flag_cf = 0;
    g_esp += 4;
}

void __wrap_sub_005643B0(void)
{
    fo2_body_reset_motion((Fo2RigidBody *)ADDR(g_eax));
    g_ecx = 0;
    return_after_xor();
}

void __wrap_sub_00565220(void)
{
    fo2_joint_init((Fo2Joint *)ADDR(g_ecx), g_ecx);
    g_eax = 0;
    return_after_xor();
}

void __wrap_sub_0056AA90(void)
{
    fo2_body_set_inertia((Fo2BodyInertia *)ADDR(g_eax), (const float *)ADDR(g_ecx));
    g_edx = 0;
    return_after_xor();
}

static void return_after_motor_init(void)
{
    g_ecx = 0;
    g_edx = 0x3727c5acu;  /* float bits of the motor softness */
    return_after_xor();
}

void __wrap_sub_0056DD90(void)
{
    fo2_limit_motor_init((Fo2LimitMotor *)ADDR(g_eax));
    return_after_motor_init();
}

void __wrap_sub_00565250(void)
{
    /* The constructor saves ESI and reuses the same return slot for both calls. */
    MEM32(g_esp - 4) = g_esi;
    MEM32(g_esp - 8) = RECOMP_RETADDR;
    fo2_hinge_init((Fo2Hinge *)ADDR(g_ecx), g_ecx);
    g_eax = g_ecx + offsetof(Fo2Hinge, motor);
    return_after_motor_init();
}

void __wrap_sub_0044DBF0(void)
{
    /* ECX points at the wheel's subobject, not the beginning of the wheel. */
    fo2_wheel_reset((Fo2Wheel *)ADDR(g_ecx - 0xf0));
    g_eax = 0;
    g_edx = 0x3f800000u;
    return_after_xor();
}

void __wrap_sub_0044DFA0(void)
{
    g_eax = MEM32(g_esp + 8);
    const uint32_t force = g_eax + offsetof(Fo2Wheel, body.force);
    g_ecx = MEM32(force);
    g_edx = MEM32(force + 8);
    fo2_wheel_apply_gravity((Fo2Wheel *)ADDR(g_eax));
    g_flag_k = FK_NONE;
    g_flag_a = g_flag_b = g_flag_cf = 0;
    g_esp += 4;
}

static Fo2JointStorage joint_storage(void)
{
    return (Fo2JointStorage){(unsigned char *)ADDR(0), 0};
}

void __wrap_sub_00564A20(void)
{
    MEM32(g_esp - 4) = g_esi;
    MEM32(g_esp - 8) = g_edi;
    Fo2RigidBody *body = (Fo2RigidBody *)ADDR(g_ebx);
    fo2_body_rebuild_joint_chain(joint_storage(), g_ebx);
    if (body->first_joint)
        g_eax = g_edx = body->first_joint;
    g_ecx = g_ebx + offsetof(Fo2RigidBody, joints);
    g_flag_k = FK_CMP;
    g_flag_a = g_flag_b = g_ecx;
    g_flag_cf = 0;
    g_esp += 4;
}

void __wrap_sub_00565C20(void)
{
    enum { GROUP_COUNTER = 0x8da754 };
    uint32_t counter = MEM32(GROUP_COUNTER);
    /* TEST sees the old counter even when the following MOV skips zero. */
    g_flag_a = g_flag_b = counter;
    g_flag_k = FK_TEST;
    g_flag_cf = 0;
    g_eax = fo2_next_body_group(&counter);
    MEM32(GROUP_COUNTER) = g_ecx = counter;
    g_esp += 4;
}

enum { FREE_HEAD = 0x69d2fc };

void __wrap_sub_005661F0(void)
{
    const int nonempty = MEM32(g_edx) != g_edx;
    uint32_t head = MEM32(FREE_HEAD);
    fo2_clear_node_list(joint_storage(), g_edx, &head);
    if (nonempty) {
        MEM32(g_esp - 4) = g_esi;
        MEM32(FREE_HEAD) = g_ecx = head;
    }
    g_eax = g_edx;
    g_flag_k = FK_CMP;
    g_flag_a = g_flag_b = g_edx;
    g_flag_cf = 0;
    g_esp += 4;
}

void __wrap_sub_00564A60(void)
{
    MEM32(g_esp - 4) = g_esi;
    uint32_t head = MEM32(FREE_HEAD);
    const uint32_t previous = head;
    const uint32_t removed = fo2_body_remove_joint_link(joint_storage(), g_ecx, g_edx, &head);
    const Fo2RigidBody *body = (const Fo2RigidBody *)ADDR(g_ecx);
    g_ecx += offsetof(Fo2RigidBody, joints);
    if (removed) {
        MEM32(FREE_HEAD) = head;
        g_eax = removed;
        g_edx = previous;
        g_flag_k = FK_DEC;
        g_flag_a = body->joint_count + 1u;
        g_flag_b = 1;
        /* DEC preserves carry from the node/sentinel comparison. */
        g_flag_cf = removed < g_ecx;
    } else {
        g_eax = g_ecx;
        g_flag_k = FK_CMP;
        g_flag_a = g_flag_b = g_ecx;
        g_flag_cf = 0;
    }
    g_esp += 4;
}

void __wrap_sub_00564240(void)
{
    /* The motion reset reuses the quaternion output argument's stack slot. */
    MEM32(g_esp - 4) = g_esi;
    MEM32(g_esp - 8) = g_edi;
    MEM32(g_esp - 12) = MEM32(g_esp - 16) = RECOMP_RETADDR;
    MEM32(g_esp - 20) = g_ebx;
    fo2_body_init((Fo2RigidBody *)ADDR(g_ecx), g_ecx);
    g_eax = g_ecx;
    g_ecx = 0;
    return_after_xor();
}

void __wrap_sub_0044D940(void)
{
    Fo2Wheel *wheel = (Fo2Wheel *)ADDR(g_esi);
    float args[3];
    memcpy(args, (const void *)ADDR(g_esp + 4), sizeof args);
    fo2_wheel_setup(wheel, args[0], args[1], args[2]);
    memcpy((void *)ADDR(g_esp - 12), wheel->inertia.diagonal, sizeof args);
    MEM32(g_esp - 16) = RECOMP_RETADDR;
    g_eax = g_esi + offsetof(Fo2Wheel, inertia);
    g_ecx = g_esp - 12;
    g_edx = 0;
    g_flag_k = FK_ADD;
    g_flag_a = g_esp - 12;
    g_flag_b = 12;
    g_flag_cf = g_esp < 12;
    g_esp += 16;
}

void __wrap_sub_0044DB20(void)
{
    const Fo2Wheel *wheel = (const Fo2Wheel *)ADDR(g_eax);
    const uint32_t frame = ((g_esp - 4) & ~15u) - 0x90;
    MEM32(g_esp - 4) = g_ebp;
    MEM32(frame) = g_esi;
    g_eax = wheel->detached;
    g_edx = 0;
    g_flag_k = FK_CMP;
    g_flag_a = g_eax;
    g_flag_b = g_flag_cf = 0;
    if (!wheel->detached) {
        const uint32_t node = wheel->node_address;
        float *local = node ? (float *)ADDR(node + 0x40) : NULL;
        const Fo2WheelRotation rotation = fo2_wheel_update_rotation(wheel, local);
        const uint32_t tilt = frame + 16, spin = frame + 80;
        MEM32(frame + 4) = MEM32(frame + 8) = 0;
        MEM32(frame + 12) = 0x3f800000u;
        memcpy((void *)ADDR(tilt), rotation.tilt, sizeof rotation.tilt);
        memcpy((void *)ADDR(spin), rotation.spin, sizeof rotation.spin);
        MEM32(frame - 16) = RECOMP_RETADDR;
        if (node) {
            /* The basis multiplication reuses the Euler argument slots. */
            MEM32(frame - 4) = spin;
            MEM32(frame - 8) = tilt;
            MEM32(frame - 12) = RECOMP_RETADDR;
            MEM32(frame - 16) = g_esp - 4;
            MEM32(frame - 20) = node + 0x40;
            MEM32(frame - 24) = g_ebx;
            g_eax = node + 0x40 + 48;
            g_ecx = tilt + 48;
            g_edx = spin;
            g_flag_k = FK_DEC;
            g_flag_a = g_flag_b = 1;
            g_flag_cf = g_eax < 16;
        } else {
            memcpy((void *)ADDR(frame - 12), &rotation.terms, sizeof rotation.terms);
            MEM32(frame - 4) = 0;
            g_eax = spin;
            g_ecx = 0;
        }
    }
    g_esp += 4;
}

void __wrap_sub_0056D6D0(void)
{
    MEM32(g_esp - 44) = g_esi;
    MEM32(g_esp - 48) = g_edi;
    MEM32(g_esp - 40) = g_ecx;
    const Fo2ProjectedAxes axes = fo2_transform_bounds(
        (float *)ADDR(g_ecx), (const float *)ADDR(MEM32(g_esp + 4)),
        (const float *)ADDR(MEM32(g_esp + 8)), (const float *)ADDR(MEM32(g_esp + 12)));
    memcpy((void *)ADDR(g_esp - 12), axes.x, sizeof axes.x);
    memcpy((void *)ADDR(g_esp - 24), axes.y, sizeof axes.y);
    memcpy((void *)ADDR(g_esp - 36), axes.z, sizeof axes.z);
    g_eax = MEM32(g_esp - 28);
    g_ecx = MEM32(g_esp - 32);
    g_edx = 0x7fffffffu;
    g_flag_k = FK_ADD;
    g_flag_a = g_esp - 40;
    g_flag_b = 40;
    g_flag_cf = g_esp < 40;
    g_esp += 16;
}

void __wrap_sub_00564AA0(void)
{
    const Fo2RigidBody *body = (const Fo2RigidBody *)ADDR(g_eax);
    if (body->first_joint) {
        MEM32(g_esp - 16) = g_ebx;
        MEM32(g_esp - 20) = g_esi;
        MEM32(g_esp - 24) = g_edi;
    }
    const Fo2DetachedContacts result = fo2_body_detach_contacts(joint_storage(), body);
    if (result.last_joint) {
        g_eax = result.last_joint;
        g_edx = ((const Fo2Joint *)ADDR(g_eax))->type;
    }
    if (result.last_reversed) {
        const Fo2ContactJoint *joint = (const Fo2ContactJoint *)ADDR(result.last_reversed);
        const Fo2ContactRecord *record = (const Fo2ContactRecord *)ADDR(joint->contact_address);
        *(float *)ADDR(g_esp - 4) = record->normal[2];
        if (result.last_joint == result.last_reversed)
            memcpy(&g_edx, &record->point_b[2], sizeof g_edx);
    }
    g_ecx = 0;
    g_flag_k = FK_ADD;
    g_flag_a = g_esp - 12;
    g_flag_b = 12;
    g_flag_cf = g_esp < 12;
    g_esp += 4;
}

void __wrap_sub_00564640(void)
{
    Fo2RigidBody *body = (Fo2RigidBody *)ADDR(g_esi);
    const float *limits = (const float *)ADDR(0x69d36c);
    const uint32_t inverse = MEM32(g_esp + 8);
    const Fo2Integration step = fo2_body_integrate_limits(body, *(float *)ADDR(g_esp + 4),
                                                         (const float *)ADDR(inverse), limits);
    const uint32_t base = g_esp - 48;
    *(float *)ADDR(g_esp + 8) = step.lower_bounded[0];
    *(float *)ADDR(base) = step.lower_bounded[1];
    MEM32(base + 4) = base + 8;
    memcpy((void *)ADDR(base + 8), step.torque_impulse, sizeof step.torque_impulse);
    memcpy((void *)ADDR(base + 20), step.linear_delta, sizeof step.linear_delta);
    *(float *)ADDR(base + 32) = step.dx;
    *(float *)ADDR(base + 36) = step.dy;
    *(float *)ADDR(base + 40) = step.spin_delta[2];
    *(float *)ADDR(base + 44) = step.dw;
    MEM32(base - 4) = RECOMP_RETADDR;
    memcpy((void *)ADDR(base - 32), &step.rotation, sizeof step.rotation);
    g_eax = body->flags;
    g_ecx = 0;
    g_edx = step.spin[0] > limits[0] ? MEM32(g_esp + 8) : inverse;
    if (!(step.spin[1] > limits[1]))
        g_edx = MEM32(base);
    g_flag_k = FK_ADD;
    g_flag_a = base;
    g_flag_b = 48;
    g_flag_cf = g_esp < 48;
    g_esp += 12;
}

void __wrap_sub_00564410(void)
{
    const uint32_t sp = g_esp;
    const uint32_t frame = ((sp - 4) & ~15u) - 0x100;
    MEM32(sp - 4) = g_ebp;
    MEM32(frame + 4) = g_esi;
    MEM32(frame) = g_edi;
    g_esi = g_eax;
    Fo2RigidBody *body = (Fo2RigidBody *)ADDR(g_esi);
    Fo2BodyTensors *tensors = (Fo2BodyTensors *)ADDR(frame + 0x20);
    _Static_assert(offsetof(Fo2BodyTensors, inverse) == 0xa0, "inverse tensor offset");
    fo2_body_prepare_step(body, (const Fo2BodyInertia *)ADDR(body->inertia_address), tensors);
    MEM32(frame + 0x14) = frame + 0x20;
    MEM32(frame + 0x18) = g_esi + offsetof(Fo2RigidBody, angular_velocity);
    MEM32(frame + 0x1c) = g_esi + offsetof(Fo2RigidBody, torque);
    MEM32(frame - 4) = frame + 0xc0;
    MEM32(frame - 8) = MEM32(sp + 4);
    MEM32(frame - 12) = RECOMP_RETADDR;
    g_esp = frame - 12;
    __wrap_sub_00564640();
    g_esi = MEM32(frame + 4);
    g_esp = sp + 8;
}
