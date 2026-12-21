#include "physics/collide.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned char memory[0x40000];

static void check(int condition, const char *what)
{
    if (!condition) {
        fprintf(stderr, "test_collide: %s\n", what);
        exit(EXIT_FAILURE);
    }
}

static uint32_t get(uint32_t address)
{
    uint32_t value;
    memcpy(&value, memory + address, sizeof value);
    return value;
}

static void put(uint32_t address, uint32_t value)
{
    memcpy(memory + address, &value, sizeof value);
}

static unsigned visits, reports;
static uint32_t reported_source, reported_body, reported_argument;

static void visit(void *context, const Fo2ImpactVisit *v)
{
    (void)context;
    (void)v;
    ++visits;
}

static void report(void *context, uint32_t source, uint32_t body, uint32_t argument)
{
    (void)context;
    ++reports;
    reported_source = source;
    reported_body = body;
    reported_argument = argument;
}

static void test_impact(void)
{
    enum { BODY = 0x1000, OTHER = 0x1400, SOURCE = 0x1800, MEMBER = 0x2000, GROUP = 0x2800 };
    const Fo2ImpactHooks hooks = {visit, report, NULL};
    memset(memory, 0, sizeof memory);
    put(OTHER + 0x12C, SOURCE);
    put(SOURCE + 0x144, 77);
    put(BODY + 0xB8, 0x800 | 0x41);
    put(BODY + 0x128, 5);
    fo2_body_inherit_impact_source(memory, BODY, OTHER, &hooks);
    check(visits == 1 && reports == 1, "a single pending body is reported once");
    check(reported_source == SOURCE && reported_body == BODY && reported_argument == 77,
          "the source gets the body and its argument");
    check(get(BODY + 0xB8) == 0x41 && get(BODY + 0x12C) == SOURCE, "bit cleared, source taken over");

    put(BODY + 0xB0, GROUP);
    put(GROUP + 4, MEMBER);
    put(MEMBER + 0xB8, 0x800);
    put(MEMBER + 0x128, 0);
    visits = reports = 0;
    fo2_body_inherit_impact_source(memory, BODY, OTHER, &hooks);
    check(visits == 1 && reports == 0 && get(MEMBER + 0x12C) == SOURCE,
          "a member without a record takes the source and reports nothing");
    check(get(MEMBER + 0xB8) == 0x800, "the bit of that member stays");
}

static void init(void *context, uint32_t record, uint32_t method)
{
    (void)context;
    (void)record;
    check(method == 0x1234, "the method comes from the table at +8");
}

static void test_joint(void)
{
    static unsigned char big[0x30000];
    memset(big, 0, sizeof big);
    const uint32_t world = 0x2000;
    uint32_t count = 3;
    memcpy(big + world + 0x20720, &count, sizeof count);
    const uint32_t record = world + 0xF720 + 3 * 0x44;
    const uint32_t table = 0x400, geometry = 0x700, surfaces = 0x900;
    memcpy(big + record, &table, sizeof table);
    const uint32_t method = 0x1234;
    memcpy(big + table + 8, &method, sizeof method);
    memcpy(big + world + 0xF71C, &surfaces, sizeof surfaces);
    float f = 2.0f;
    memcpy(big + surfaces + 20 + 4, &f, sizeof f);
    f = 3.0f;
    memcpy(big + surfaces + 20 + 8, &f, sizeof f);
    const uint32_t index = 1;
    memcpy(big + geometry + 0x34, &index, sizeof index);
    f = 0.5f;
    memcpy(big + 0x300 + 0x118, &f, sizeof f);
    const Fo2ContactJoint joint = fo2_add_contact_joint(big, world, 0x300, 0, geometry, 8, init, NULL);
    check(joint.path == FO2_JOINT_TRACK && joint.record == record, "a track contact");
    float friction, second;
    memcpy(&friction, big + record + 0x3C, sizeof friction);
    memcpy(&second, big + record + 0x40, sizeof second);
    check(friction == 1.5f && second == 2.5f, "surface friction and scaled second value");
    memcpy(&count, big + world + 0x20720, sizeof count);
    check(count == 4, "the pool count grows");
    uint32_t head;
    memcpy(&head, big + 0x300 + 0xFC, sizeof head);
    check(head == record + 0x24, "the body's list starts at the new node");
    count = FO2_CONTACT_POOL;
    memcpy(big + world + 0x20720, &count, sizeof count);
    check(fo2_add_contact_joint(big, world, 0x300, 0, geometry, 0, init, NULL).path ==
          FO2_JOINT_POOL_FULL, "a full pool adds nothing");
}

static void test_growth(void)
{
    Fo2RecordGrowth g = fo2_record_vector_growth(1000, 1000);
    check(g.used == 0 && g.wanted == 2, "an empty vector asks for two");
    g = fo2_record_vector_growth(1000, 1036);
    check(g.used == 1 && g.wanted == 2, "one record asks for two");
    g = fo2_record_vector_growth(1000, 1000 + 36 * 10);
    check(g.used == 10 && g.wanted == 15, "ten records ask for fifteen");
    g = fo2_record_vector_growth(1000, 1000 + 36 * 11);
    check(g.wanted == 16, "eleven records ask for sixteen (rounded down)");
    g = fo2_record_vector_growth(2000, 1000);
    check((int32_t)g.used == -27, "a negative size divides towards zero");
}

int main(void)
{
    test_impact();
    test_joint();
    test_growth();
    puts("test_collide passed");
    return 0;
}
