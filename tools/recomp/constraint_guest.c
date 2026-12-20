/* Translate the solver's 32-bit array addresses into native row views. */
#include "recomp_types.h"
#include "physics/constraints.h"

static Fo2JointRows joint_rows(uint32_t info)
{
    const uint32_t first = MEM32(info + 12), second = MEM32(info + 20);
    return (Fo2JointRows){
        .fps = *(float *)ADDR(info), .erp = *(float *)ADDR(info + 4),
        .first = (Fo2ConstraintRow *)ADDR(first - 16),
        .second = second ? (Fo2ConstraintRow *)ADDR(second - 16) : NULL,
        .rhs = (float *)ADDR(MEM32(info + 24)), .cfm = (float *)ADDR(MEM32(info + 28)),
        .lo = (float *)ADDR(MEM32(info + 32)), .hi = (float *)ADDR(MEM32(info + 36))
    };
}

static uint32_t joint_frame(uint32_t size)
{
    const uint32_t frame = ((g_esp - 4) & ~15u) - size;
    MEM32(g_esp - 4) = g_ebp;
    MEM32(frame + 8) = g_ebx;
    MEM32(frame + 4) = g_esi;
    MEM32(frame) = g_edi;
    return frame;
}

void __wrap_sub_00564CC0(void)
{
    const uint32_t frame = joint_frame(64);
    const uint32_t first = MEM32(g_ecx + 0x18), second = MEM32(g_ecx + 0x28);
    const uint32_t anchors = MEM32(g_esp + 4);
    Fo2JointRows rows = joint_rows(g_eax);
    const Fo2AnchorOffsets offsets = fo2_anchor_constraints(
        &rows, (const float *)ADDR(anchors), (const float *)ADDR(first),
        second ? (const float *)ADDR(second) : NULL);
    *(float *)ADDR(frame + 16) = offsets.correction;
    memcpy((void *)ADDR(frame + 32), offsets.first, sizeof offsets.first);
    g_eax = second;
    if (second) {
        MEM32(frame + 20) = frame + 48;
        MEM32(frame + 24) = second;
        MEM32(frame + 28) = anchors + 16;
        memcpy((void *)ADDR(frame + 48), offsets.second, sizeof offsets.second);
        g_ecx = first;
        g_edx = second;
        g_flag_k = FK_ADD;
        g_flag_a = anchors;
        g_flag_b = 16;
        g_flag_cf = anchors + 16 < anchors;
    } else {
        MEM32(frame + 20) = first;
        g_ecx = 0x3f800000u;
        g_edx = MEM32(frame + 40);
        g_flag_k = FK_TEST;
        g_flag_a = g_flag_b = g_flag_cf = 0;
    }
    g_esp += 8;
}

static Fo2MotorBody motor_body(uint32_t address)
{
    Fo2MotorBody body;
    memcpy(body.angular_velocity, (const void *)ADDR(address + 0xe0), sizeof body.angular_velocity);
    memcpy(body.torque, (const void *)ADDR(address + 0x100), sizeof body.torque);
    return body;
}

void __wrap_sub_0056DE30(void)
{
    const uint32_t sp = g_esp, info = g_ecx;
    const uint32_t joint = MEM32(sp + 8);
    g_edx = MEM32(sp + 4);
    const Fo2LimitMotor *motor = (const Fo2LimitMotor *)ADDR(g_edx);
    const bool powered = motor->max_force > 0;
    MEM32(sp - 28) = g_ebp;
    MEM32(sp - 32) = g_esi;
    float axis[3];
    memcpy(axis, (const void *)ADDR(g_eax), sizeof axis);
    memcpy((void *)ADDR(sp - 24), axis, sizeof axis);
    MEM32(sp + 4) = powered;
    g_eax = 0;
    if (powered || motor->active_limit) {
        MEM32(sp - 36) = g_ebx;
        const uint32_t first = MEM32(joint + 0x18), second = MEM32(joint + 0x28);
        Fo2MotorBody a = motor_body(first), b;
        if (second)
            b = motor_body(second);
        Fo2JointRows rows = joint_rows(info);
        Fo2MotorResult result = fo2_build_motor_row(&rows, g_edi, motor, axis, &a,
                                                    second ? &b : NULL);
        g_eax = result.added;
        if (result.torque_applied) {
            memcpy((void *)ADDR(first + 0x100), a.torque, sizeof a.torque);
            if (second) {
                memcpy((void *)ADDR(second + 0x100), b.torque, sizeof b.torque);
                *(float *)ADDR(sp - 12) = result.torque_delta[0];
            }
            *(float *)ADDR(sp - 8) = result.torque_delta[1];
            *(float *)ADDR(sp - 4) = result.torque_delta[2];
        }
        if (!motor->active_limit) {
            g_edx = MEM32(g_edx + 12);
            g_ecx = MEM32(info + 36);
        } else if (motor->lower == motor->upper) {
            g_edx = MEM32(info + 32);
        } else {
            g_ecx = MEM32(info + 36);
            if (result.tested_rebound) {
                *(float *)ADDR(sp + 8) = result.correction;
                if (motor->active_limit == FO2_LIMIT_LOWER)
                    g_ecx = MEM32(sp + 8);
                else
                    g_edx = MEM32(sp + 8);
            }
        }
    }
    g_flag_k = FK_ADD;
    g_flag_a = sp - 24;
    g_flag_b = 24;
    g_flag_cf = sp < 24;
    g_esp += 12;
}

extern void __wrap_sub_00564B40(void);

void __wrap_sub_005657C0(void)
{
    const uint32_t sp = g_esp, hinge = g_ecx, info = MEM32(sp + 4);
    const uint32_t frame = joint_frame(96);
    g_ebp = sp - 4;
    g_ebx = info;
    g_edi = hinge;

    /* Rows 0..2 constrain the anchors. */
    g_esp = frame - 8;
    MEM32(frame - 8) = RECOMP_RETADDR;
    MEM32(frame - 4) = hinge + 0x40;
    *(float *)ADDR(info + 4) = 0.35f;
    g_eax = info;
    __wrap_sub_00564CC0();

    /* Rows 3 and 4 constrain tilt around the two perpendiculars. */
    const uint32_t first = MEM32(hinge + 0x18), second = MEM32(hinge + 0x28);
    float *axis = (float *)ADDR(frame + 48), *other = (float *)ADDR(frame + 32);
    fo2_world_vector(axis, (const float *)ADDR(first), (const float *)ADDR(hinge + 0x60));
    MEM32(frame + 20) = frame + 48;
    MEM32(frame + 24) = first;
    MEM32(frame + 28) = hinge + 0x60;
    g_esi = frame + 64;
    g_edx = frame + 80;
    g_ecx = frame + 48;
    g_esp = frame - 4;
    MEM32(frame - 4) = RECOMP_RETADDR;
    __wrap_sub_00564B40();
    if (second) {
        MEM32(frame + 20) = hinge + 0x70;
        MEM32(frame + 24) = second;
        MEM32(frame + 28) = frame + 32;
        fo2_world_vector(other, (const float *)ADDR(second), (const float *)ADDR(hinge + 0x70));
    } else {
        memcpy(other, (const void *)ADDR(hinge + 0x70), 16);
    }
    Fo2JointRows rows = joint_rows(info);
    if (!second)
        rows.second = NULL;
    fo2_hinge_align_rows(&rows, axis, other, (float *)ADDR(frame + 64), (float *)ADDR(frame + 80));
    *(float *)ADDR(info + 4) = rows.erp;

    /* Optional motor row. */
    g_esp = frame - 12;
    MEM32(frame - 4) = hinge;
    MEM32(frame - 8) = hinge + 0x90;
    MEM32(frame - 12) = RECOMP_RETADDR;
    g_edi = 5;
    g_ecx = info;
    g_eax = frame + 48;
    __wrap_sub_0056DE30();
    g_edi = MEM32(frame);
    g_esi = MEM32(frame + 4);
    g_ebx = MEM32(frame + 8);
    g_ebp = MEM32(sp - 4);
    g_esp = sp + 8;
}
