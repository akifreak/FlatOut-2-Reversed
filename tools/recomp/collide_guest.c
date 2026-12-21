/* Helpers of the narrowphase: the impact source of a body, the pool of contact
 * joints and the growth of the vector of contact records. The adapters leave
 * the registers, flags, saved registers on the stack and x87 temporaries that
 * the lifted code leaves, path by path. */
#include "recomp_types.h"
#include "physics/collide.h"
#include <stdbool.h>

extern void __wrap_sub_00566220(void);

static unsigned char *guest_base(void)
{
    return (unsigned char *)ADDR(0);
}

static void flags_test(uint32_t a, uint32_t b)
{
    g_flag_k = FK_TEST;
    g_flag_a = a;
    g_flag_b = b;
    g_flag_cf = 0;
}

static void flags_test_high(uint32_t value, uint32_t mask)
{
    g_flag_k = FK_NARROW(FK_TEST, 24);
    g_flag_a = (uint32_t)(uint8_t)(value >> 8) << 24;
    g_flag_b = mask << 24;
    g_flag_cf = 0;
}

static void flags_cmp(uint32_t a, uint32_t b)
{
    g_flag_k = FK_CMP;
    g_flag_a = a;
    g_flag_b = b;
    g_flag_cf = a < b;
}

static void flags_add_esp(void)
{
    g_flag_k = FK_ADD;
    g_flag_a = g_esp;
    g_flag_b = 8;
    g_flag_cf = g_flag_a + g_flag_b < g_flag_a;
}

static void call_guest(uint32_t address)
{
    g_cpu.icall_va = address;
    recomp_func_t function = recomp_lookup_manual(address);
    if (!function)
        function = recomp_lookup(address);
    if (!function)
        function = recomp_lookup_import(address);
    if (function)
        function();
    else
        g_eax = 0;
}

/* The lifted 0x0056A850 keeps its x87 temporaries in a local stack: nothing
 * reaches the shared window, and only the depth shows in the status word. */
static uint32_t x87_status(int depth, int comparison)
{
    const uint32_t bits = comparison == 2 ? 0x4500u : comparison < 0 ? 0x0100u :
                          comparison == 0 ? 0x4000u : 0u;
    return bits | (((uint32_t)-(g_fp_top + depth) & 7u) << 11);
}

/* 0x0056A6B0: the body in eax, the one that hit it in ecx. */
typedef struct {
    uint32_t top, source;
    bool single;
} ImpactFrame;

static void impact_visit(void *context, const Fo2ImpactVisit *visit)
{
    const ImpactFrame *frame = context;
    if (visit->single) {
        g_ecx = visit->flags_read;
        if (visit->stage == FO2_IMPACT_NOT_PENDING) {
            flags_test_high(g_ecx, 8);
            return;
        }
        g_edx = visit->record;
        if (visit->stage == FO2_IMPACT_NO_RECORD) {
            flags_test(g_edx, g_edx);
            return;
        }
        g_ecx = visit->flags_after;
        flags_test(frame->source, frame->source);
        return;
    }
    g_esi = visit->body;
    g_eax = visit->flags_read;
    flags_test_high(g_eax, 8);
    if (visit->stage == FO2_IMPACT_NOT_PENDING)
        return;
    g_ecx = visit->record;
    flags_test(g_ecx, g_ecx);
    if (visit->stage == FO2_IMPACT_NO_RECORD)
        return;
    g_eax = visit->flags_after;
    flags_test(frame->source, frame->source);
}

static void impact_report(void *context, uint32_t source, uint32_t body, uint32_t argument)
{
    const ImpactFrame *frame = context;
    const uint32_t top = frame->top;
    if (!frame->single) {
        /* In a group, edx holds the argument and the body is pushed from esi. */
        g_edx = argument;
        MEM32(top - 12) = argument;
        MEM32(top - 16) = body;
        MEM32(top - 20) = RECOMP_RETADDR;
        g_esp = top - 20;
    } else {
        g_ecx = argument;
        MEM32(top - 8) = argument;
        MEM32(top - 12) = body;
        MEM32(top - 16) = RECOMP_RETADDR;
        g_esp = top - 16;
    }
    call_guest(MEM32(source + 0x15C));
    flags_add_esp();
}

void __wrap_sub_0056A6B0(void)
{
    const uint32_t top = g_esp, body = g_eax, other = g_ecx, edi = g_edi, esi = g_esi;
    const uint32_t source = MEM32(other + 0x12C), group = MEM32(body + 0xB0);
    ImpactFrame frame = {top, source, !group};
    const Fo2ImpactHooks hooks = {impact_visit, impact_report, &frame};
    MEM32(top - 4) = edi;
    g_edi = source;
    g_ecx = group;
    if (group) {
        MEM32(top - 8) = esi;
        g_esi = MEM32(group + 4);
        flags_test(g_esi, g_esi);
    }
    fo2_body_inherit_impact_source(guest_base(), body, other, &hooks);
    if (group) {
        g_esi = esi;
        flags_test(0, 0);
    }
    g_edi = edi;
    g_esp = top + 4;
}

/* 0x0056A850: the world, the first body, the geometry and the flags on the
 * stack (ret 0x10), the second body in edi. */
typedef struct {
    uint32_t top;
} JointFrame;

static void joint_init(void *context, uint32_t record, uint32_t method)
{
    const uint32_t top = ((const JointFrame *)context)->top;
    g_ecx = record;
    g_edx = MEM32(record);
    MEM32(top - 16) = RECOMP_RETADDR;
    g_esp = top - 16;
    g_flag_k = FK_INC;
    call_guest(method);
}

void __wrap_sub_0056A850(void)
{
    const uint32_t top = g_esp, ebx = g_ebx, ebp = g_ebp, esi = g_esi, other = g_edi;
    const uint32_t world = MEM32(top + 4), body = MEM32(top + 8);
    const uint32_t geometry = MEM32(top + 12), flags = MEM32(top + 16);
    const uint32_t count = MEM32(world + 0x20720);
    JointFrame frame = {top};
    MEM32(top - 4) = ebx;
    MEM32(top - 8) = ebp;
    g_ebx = world;
    g_ebp = body;
    if ((int32_t)count >= (int32_t)FO2_CONTACT_POOL) {
        g_eax = count;
        flags_cmp(count, FO2_CONTACT_POOL);
        g_ebx = ebx;
        g_ebp = ebp;
        g_esp = top + 20;
        return;
    }
    MEM32(top - 12) = esi;
    g_eax = count + 1u;
    g_flag_cf = 1;
    g_flag_a = count;
    g_flag_b = 1;
    g_esi = world + count * 0x44u + 0xF720u;
    const Fo2ContactJoint joint = fo2_add_contact_joint(guest_base(), world, body, other, geometry,
                                                        flags, joint_init, &frame);
    const uint32_t record = joint.record;
    const uint32_t surfaces = MEM32(world + 0xF71C);
    g_esi = esi;
    g_ebx = ebx;
    g_ebp = ebp;
    g_esp = top + 20;
    g_edx = 0;
    switch (joint.path) {
    case FO2_JOINT_TRACK: {
        const uint32_t five = joint.geometry_index * 5u;
        const uint32_t carry = (five >> 30) & 1u;
        g_ecx = joint.scaled ? surfaces : MEM32(surfaces + five * 4u + 4u);
        g_eax = five << 2;
        g_edx = surfaces;
        g_flag_k = FK_EFLAGS;
        g_flag_a = recomp_flags_pack(g_eax, carry, 0, 0);
        g_flag_b = 0;
        g_flag_cf = carry;
        return;
    }
    case FO2_JOINT_SAME_CLASS:
        g_eax = joint.second_class;
        g_ecx = joint.first_class;
        flags_cmp(joint.first_class, joint.second_class);
        return;
    case FO2_JOINT_CLASS_FIRST_SOFT:
    case FO2_JOINT_CLASS_SECOND_SOFT:
        g_eax = MEM32(record + 8);
        g_ecx = joint.first_class;
        flags_test(g_eax, g_eax);
        return;
    default:
        break;
    }
    const uint32_t common = joint.first_class & joint.second_class;
    const bool first_soft = joint.first_class & 0x200000u;
    g_ecx = joint.first_class;
    const uint32_t blocker = MEM32((first_soft ? other : body) + 0x13C);
    if (blocker) {
        g_eax = common;
        flags_cmp(blocker, 0);
        return;
    }
    const double product = joint.product;
    const int comparison = product < 50.0 ? -1 : product > 50.0 ? 1 : product == 50.0 ? 0 : 2;
    g_eax = (common & 0xFFFF0000u) | x87_status(1, comparison);
    flags_test_high(g_eax, 5);
    if (joint.path == FO2_JOINT_DEFAULT_PARAMETER)
        return;
    g_eax = MEM32(record + 8);
    flags_test(g_eax, g_eax);
}

/* 0x0056AA50: the vector in eax. */
void __wrap_sub_0056AA50(void)
{
    const uint32_t top = g_esp, vector = g_eax, esi = g_esi;
    const Fo2RecordGrowth growth = fo2_record_vector_growth(MEM32(vector), MEM32(vector + 4));
    MEM32(top - 4) = esi;
    g_esi = vector;
    g_ecx = growth.bytes;
    g_edx = growth.quotient;
    g_eax = growth.wanted;
    MEM32(top - 8) = RECOMP_RETADDR;
    g_esp = top - 8;
    __wrap_sub_00566220();
    g_esi = esi;
    g_esp = top + 4;
}
