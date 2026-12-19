/* The lifted callers keep 32-bit addresses even in the 64-bit executable.
 * All four entries finish with flags from clearing a register using xor. */
#include "recomp_types.h"
#include "physics/dynamics.h"
#include "physics/hinge.h"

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

void __wrap_sub_0056DD90(void)
{
    fo2_limit_motor_init((Fo2LimitMotor *)ADDR(g_eax));
    g_ecx = 0;
    g_edx = 0x3727c5acu;  /* float bits of the motor softness */
    return_after_xor();
}
