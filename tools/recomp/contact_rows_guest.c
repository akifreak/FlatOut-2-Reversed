/* The contact joint's rows (0x0056F2D0), slot 1 of the joint table at
 * 0x0067BC0C. The constraint builder reaches it through a call [edx+4]. */
#include "recomp_types.h"
#include "physics/contact_rows.h"

extern void sub_005B1940(void);

static void read_body(Fo2ContactRowBody *body, uint32_t address)
{
    memcpy(body->position, (const void *)ADDR(address + 0x30), sizeof body->position);
    memcpy(body->velocity, (const void *)ADDR(address + 0xd0), sizeof body->velocity);
    memcpy(body->spin, (const void *)ADDR(address + 0xe0), sizeof body->spin);
}

/* The lifted 0x005B1940 takes the direction in ecx and the two vectors' places
 * in esi (first) and edx (second), here in the frame at +0x3C and +0x30. */
static void tangent_hook(void *context, const float direction[3], float first[3], float second[3])
{
    const uint32_t f = *(const uint32_t *)context;
    g_ecx = (uint32_t)((uintptr_t)direction - (uintptr_t)g_mem_base);
    g_edx = f + 0x30;
    g_esi = f + 0x3c;
    MEM32(f - 4) = RECOMP_RETADDR;
    g_esp = f - 4;
    sub_005B1940();
    g_esp = f;
    memcpy(first, (const void *)ADDR(f + 0x3c), 12);
    memcpy(second, (const void *)ADDR(f + 0x30), 12);
}

/* The joint in ecx, the block of eleven words on the stack (ret 4). The frame
 * is 0x38 bytes under four saved registers; the original leaves the guest
 * addresses it worked with in three of its slots. */
void __wrap_sub_0056F2D0(void)
{
    const uint32_t entry = g_esp, f = entry - 0x48;
    const uint32_t joint = g_ecx, info = MEM32(entry + 4);
    const uint32_t ebx = g_ebx, ebp = g_ebp, esi = g_esi, edi = g_edi;
    const uint32_t body_a = MEM32(joint + 0x18), body_b = MEM32(joint + 0x28);
    const uint32_t contact = MEM32(joint + 0x38);
    const uint32_t flags = MEM8(joint + 8);
    const uint32_t linear_a = MEM32(info + 8), angular_a = MEM32(info + 0xc);
    const uint32_t linear_b = MEM32(info + 0x10), angular_b = MEM32(info + 0x14);
    const uint32_t lo = MEM32(info + 0x20), hi = MEM32(info + 0x24);

    MEM32(f) = g_edi;
    MEM32(f + 4) = g_esi;
    MEM32(f + 8) = g_ebp;
    MEM32(f + 0xc) = g_ebx;

    Fo2ContactRowBody a, b;
    read_body(&a, body_a);
    if (body_b)
        read_body(&b, body_b);
    const Fo2ContactRowJoint params = {
        .flags = flags, .bounce = MEMF(joint + 0x3c), .friction = MEMF(joint + 0x40)};
    Fo2ContactRowSet set = {
        .rows = {
            .fps = MEMF(info), .erp = MEMF(info + 4),
            .first = (Fo2ConstraintRow *)ADDR(linear_a),
            .second = body_b ? (Fo2ConstraintRow *)ADDR(linear_b) : NULL,
            .rhs = (float *)ADDR(MEM32(info + 0x18)), .cfm = (float *)ADDR(MEM32(info + 0x1c)),
            .lo = (float *)ADDR(lo), .hi = (float *)ADDR(hi)},
        .findex = (uint32_t *)ADDR(MEM32(info + 0x28))};
    Fo2ContactRowTerms terms;
    uint32_t frame = f;
    fo2_contact_rows(&params, &a, body_b ? &b : NULL, (const Fo2MeshContact *)ADDR(contact), &set,
                     tangent_hook, &frame, &terms);

    /* The words the original leaves in its frame: the two vectors from the
     * bodies to the contact and the last pair of operands of a cross product. */
    memcpy((void *)ADDR(f + 0x24), terms.offset_a, sizeof terms.offset_a);
    uint32_t slot10 = contact + 0xc, slot14 = f + 0x24, slot4c = angular_a;
    if (body_b) {
        memcpy((void *)ADDR(f + 0x18), terms.offset_b, sizeof terms.offset_b);
        slot10 = f + 0x18;
        slot14 = linear_b;
        slot4c = angular_b;
    }
    slot4c = MEM32(contact + 0x30);
    if (flags & FO2_CONTACT_FRICTION) {
        slot10 = f + 0x24;
        slot14 = f + 0x30;
        slot4c = angular_a + 0x40;
        g_edx = f + 0x30;
        if (body_b) {
            slot10 = f + 0x18;
            slot14 = linear_b + 0x40;
            slot4c = angular_b + 0x40;
            g_edx = linear_b + 0x40;
        }
        g_ecx = lo;
    } else {
        g_edx = lo;
        g_ecx = MEM32(0x698c14);
    }
    MEM32(f + 0x10) = slot10;
    MEM32(f + 0x14) = slot14;
    MEM32(f + 0x4c) = slot4c;
    g_eax = hi;
    g_ebx = ebx;
    g_ebp = ebp;
    g_esi = esi;
    g_edi = edi;
    g_esp = entry + 8;
    g_flag_k = FK_ADD;
    g_flag_a = entry - 0x38;
    g_flag_b = 0x38;
    g_flag_cf = g_flag_a > UINT32_MAX - g_flag_b;
}
