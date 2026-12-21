#include "physics/collide.h"

#include <string.h>

enum {
    BODY_JOINTS = 0xFC, BODY_GROUP = 0xB0, BODY_NEXT = 0xB4, BODY_STATE = 0xB8,
    BODY_IMPACT_RECORD = 0x128, BODY_IMPACT_SOURCE = 0x12C, BODY_IMPACT_ARGUMENT = 0x144,
    BODY_IMPACT_CALLBACK = 0x15C, BODY_IMPACT_PENDING = 0x800
};

static uint32_t word(const unsigned char *base, uint32_t address)
{
    uint32_t value;
    memcpy(&value, base + address, sizeof value);
    return value;
}

static void set_word(unsigned char *base, uint32_t address, uint32_t value)
{
    memcpy(base + address, &value, sizeof value);
}

static float real(const unsigned char *base, uint32_t address)
{
    float value;
    memcpy(&value, base + address, sizeof value);
    return value;
}

static void set_real(unsigned char *base, uint32_t address, float value)
{
    memcpy(base + address, &value, sizeof value);
}

static void inherit_one(unsigned char *base, uint32_t body, uint32_t source, bool single,
                        const Fo2ImpactHooks *hooks)
{
    Fo2ImpactVisit visit = {body, word(base, body + BODY_STATE), 0, 0, single,
                            FO2_IMPACT_NOT_PENDING};
    set_word(base, body + BODY_IMPACT_SOURCE, source);
    visit.flags_after = visit.flags_read;
    if (visit.flags_read & BODY_IMPACT_PENDING) {
        visit.record = word(base, body + BODY_IMPACT_RECORD);
        visit.stage = FO2_IMPACT_NO_RECORD;
        if (visit.record) {
            visit.flags_after = visit.flags_read & ~(uint32_t)BODY_IMPACT_PENDING;
            set_word(base, body + BODY_STATE, visit.flags_after);
            visit.stage = source ? FO2_IMPACT_REPORTED : FO2_IMPACT_NO_SOURCE;
        }
    }
    hooks->visit(hooks->context, &visit);
    if (visit.stage == FO2_IMPACT_REPORTED)
        hooks->report(hooks->context, source, body, word(base, source + BODY_IMPACT_ARGUMENT));
}

void fo2_body_inherit_impact_source(unsigned char *base, uint32_t body, uint32_t other,
                                    const Fo2ImpactHooks *hooks)
{
    const uint32_t source = word(base, other + BODY_IMPACT_SOURCE);
    const uint32_t group = word(base, body + BODY_GROUP);
    if (!group) {
        inherit_one(base, body, source, true, hooks);
        return;
    }
    set_word(base, body + BODY_IMPACT_SOURCE, source);
    for (uint32_t member = word(base, group + 4); member; member = word(base, member + BODY_NEXT))
        inherit_one(base, member, source, false, hooks);
}

enum {
    POOL_RECORDS = 0xF720, POOL_SURFACES = 0xF71C, POOL_COUNT = 0x20720, WORLD_PARAMETER = 0x910,
    RECORD_SIZE = 0x44, SURFACE_SIZE = 20,
    CLASS_MASK = 0xA00000, CLASS_SOFT = 0x200000, CLASS_FIRST = 0x800000
};

Fo2ContactJoint fo2_add_contact_joint(unsigned char *base, uint32_t world, uint32_t body,
                                      uint32_t other, uint32_t geometry, uint32_t flags,
                                      void (*init)(void *context, uint32_t record, uint32_t method),
                                      void *context)
{
    Fo2ContactJoint joint = {FO2_JOINT_POOL_FULL, word(base, world + POOL_COUNT), 0, 0, 0, 0, 0,
                             false, false, 0.0, 0.0f};
    if ((int32_t)joint.used >= (int32_t)FO2_CONTACT_POOL)
        return joint;
    const uint32_t record = joint.record = world + joint.used * RECORD_SIZE + POOL_RECORDS;
    set_word(base, world + POOL_COUNT, joint.used + 1u);
    joint.method = word(base, word(base, record) + 8);
    init(context, record, joint.method);

    set_word(base, record + 8, flags | 7u);
    set_word(base, record + 0xC, 0);
    set_word(base, record + 0x18, body);
    set_word(base, record + 0x28, other);
    set_word(base, record + 0x38, geometry);
    set_word(base, record + 0x30, 0);
    const uint32_t body_head = word(base, body + BODY_JOINTS);
    set_word(base, record + 0x2C, body_head);
    if (body_head)
        set_word(base, body_head + 0xC, record + 0x24);
    set_word(base, body + BODY_JOINTS, record + 0x24);

    if (!other) {
        joint.path = FO2_JOINT_TRACK;
        joint.geometry_index = word(base, geometry + 0x34);
        const uint32_t entry = joint.geometry_index * (uint32_t)SURFACE_SIZE;
        joint.scaled = flags & 8u;
        if (joint.scaled)
            set_real(base, record + 0x40,
                     (float)((double)real(base, word(base, world + POOL_SURFACES) + entry + 4) * 1.25));
        else
            set_word(base, record + 0x40, word(base, word(base, world + POOL_SURFACES) + entry + 4));
        set_real(base, record + 0x3C,
                 (float)((double)real(base, word(base, world + POOL_SURFACES) + entry + 8) *
                         real(base, body + 0x118)));
        return joint;
    }

    set_word(base, record + 0x20, 0);
    const uint32_t other_head = word(base, other + BODY_JOINTS);
    set_word(base, record + 0x1C, other_head);
    if (other_head)
        set_word(base, other_head + 0xC, record + 0x14);
    set_word(base, other + BODY_JOINTS, record + 0x14);

    joint.first_class = word(base, body + BODY_STATE) & CLASS_MASK;
    joint.second_class = word(base, other + BODY_STATE) & CLASS_MASK;
    set_word(base, record + 0x40, 0x3F333333u);
    if (joint.first_class == joint.second_class) {
        joint.path = FO2_JOINT_SAME_CLASS;
        set_real(base, record + 0x3C,
                 (float)(((double)real(base, body + 0x118) + real(base, other + 0x118)) * 0.5));
        return joint;
    }

    joint.path = FO2_JOINT_DEFAULT_PARAMETER;
    joint.parameter = 1.0f;
    if ((joint.first_class & joint.second_class) & CLASS_SOFT) {
        joint.parameter = real(base, world + WORLD_PARAMETER);
        if (joint.first_class & CLASS_FIRST) {
            joint.path = FO2_JOINT_CLASS_FIRST_SOFT;
            set_word(base, record + 8, word(base, record + 8) | 0x10u);
        } else {
            joint.path = FO2_JOINT_CLASS_SECOND_SOFT;
            set_word(base, record + 8, word(base, record + 8) | 0x20u);
        }
    } else if (joint.first_class & CLASS_SOFT) {
        if (!word(base, other + 0x13C)) {
            joint.compared = true;
            joint.product = (double)real(base, body + 0x10C) * real(base, other + 0xDC);
            if (joint.product < 50.0) {
                joint.path = FO2_JOINT_FIRST_PARAMETER;
                joint.parameter = real(base, body + 0x168);
                set_word(base, record + 8, word(base, record + 8) | 0x10u);
            }
        }
    } else if (!word(base, body + 0x13C)) {
        joint.compared = true;
        joint.product = (double)real(base, other + 0x10C) * real(base, body + 0xDC);
        if (joint.product < 50.0) {
            joint.path = FO2_JOINT_SECOND_PARAMETER;
            joint.parameter = real(base, other + 0x168);
            set_word(base, record + 8, word(base, record + 8) | 0x20u);
        }
    }
    set_real(base, record + 0x10, joint.parameter);
    set_word(base, record + 0x3C, 0x3F400000u);
    return joint;
}

Fo2RecordGrowth fo2_record_vector_growth(uint32_t begin, uint32_t end)
{
    Fo2RecordGrowth growth = {end - begin, 0, 0, 0};
    /* The game divides by 36 with a multiplication by 0x38E38E39 (2^35 / 36,
     * rounded up). The result is the signed quotient, rounded towards zero. */
    const int64_t product = (int64_t)(int32_t)0x38E38E39 * (int32_t)growth.bytes;
    const int32_t high = (int32_t)(product >> 32);
    growth.quotient = (uint32_t)(high >> 3);
    growth.used = growth.quotient + (growth.quotient >> 31);
    growth.wanted = growth.used > 1u ? (growth.used * 3u) >> 1 : 2u;
    return growth;
}
