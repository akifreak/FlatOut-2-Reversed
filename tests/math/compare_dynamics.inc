#include "physics/dynamics.h"
#include "physics/joint_list.h"

#include <stddef.h>

enum { RIGID_BODY = 0x4500, INERTIA = 0x4700 };

static void check_body_state(const char *name, int n, const void *record, size_t size)
{
    const unsigned char *actual = record;
    for (size_t i = 0; i < size; ++i) {
        if (actual[i] != memory[RIGID_BODY + i]) {
            fprintf(stderr, "%s case %d, body+0x%zx: C %02x, lift %02x\n",
                    name, n, i, actual[i], memory[RIGID_BODY + i]);
            exit(EXIT_FAILURE);
        }
    }
    ++comparisons;
}

/* Three attachments: a contact visited from B, a hinge and a contact
 * visited from A. Exercise both sentinel links and both contact neighbors. */
static void compare_joint_list(int n, const float left[16], const float right[16])
{
    typedef struct {
        Fo2JointNode low_nodes[3];
        Fo2RigidBody body;
        Fo2JointNode nodes[3];
        Fo2ContactJoint joints[3];
        Fo2JointLink neighbors[2];
        Fo2ContactRecord record;
    } Scene;
    Scene scene = {0};
    Fo2JointStorage storage = {(unsigned char *)&scene, RIGID_BODY};
    uint32_t sentinel = RIGID_BODY + offsetof(Scene, body.joints);
    const uint32_t body = RIGID_BODY + offsetof(Scene, body);
    /* Place nodes on either side of the sentinel to test carry after DEC. */
    Fo2JointNode *nodes = n & 1 ? scene.low_nodes : scene.nodes;
    uint32_t first = RIGID_BODY + (uint32_t)((unsigned char *)nodes - storage.base);
    scene.body.joints.next = n ? first : sentinel;
    scene.body.joints.prev = n ? first + 2 * sizeof(Fo2JointNode) : sentinel;
    scene.body.joint_count = n ? 3 : 0;
    for (int i = 0; i < 3; ++i) {
        uint32_t joint = RIGID_BODY + offsetof(Scene, joints) + i * sizeof(Fo2ContactJoint);
        Fo2JointNode *node = &nodes[i];
        node->prev = i ? first + (i-1) * sizeof *node : sentinel;
        node->next = i < 2 ? first + (i+1) * sizeof *node : sentinel;
        node->link_address = joint + offsetof(Fo2Joint, links) + (i == 0 ? sizeof(Fo2JointLink) : 0);
        Fo2Joint *entry = &scene.joints[i].joint;
        entry->type = i == 1 ? 2 : 0;
        entry->unknown_0c = 42;
        entry->links[0].joint_address = entry->links[1].joint_address = joint;
        entry->links[0].body_address = i == 0 ? RIGHT : body;
        entry->links[1].body_address = i == 0 ? body : RIGHT;
    }
    if (n % 7 != 5) {
        scene.joints[0].joint.links[0].next_address = RIGID_BODY + offsetof(Scene, neighbors[0]);
        scene.joints[0].joint.links[0].prev_address = RIGID_BODY + offsetof(Scene, neighbors[1]);
    }
    if (n % 7 == 6)
        scene.joints[0].joint.links[1].body_address = 0;
    if (n % 11 == 0)
        scene.joints[1].joint.links[0].body_address = 0;
    if (n % 13 == 0)
        scene.joints[2].joint.links[0].body_address = 0;
    scene.joints[0].contact_address = RIGID_BODY + offsetof(Scene, record);
    memcpy(scene.record.normal, left, sizeof scene.record.normal);
    memcpy(scene.record.point_b, right, sizeof scene.record.point_b);

    reset_guest(left, right);
    memcpy(memory + RIGID_BODY, &scene, sizeof scene);
    g_ebx = body;
    g_esi = 0x12345678;
    g_edi = 0xabcdef01;
    g_edx = 0x76543210;
    check_adapter("joint chain", n, sub_00564A20, __wrap_sub_00564A20, RIGID_BODY, sizeof scene);
    fo2_body_rebuild_joint_chain(storage, body);
    check_body_state("joint chain", n, &scene, sizeof scene);

    reset_guest(left, right);
    g_eax = body;
    g_ebx = 0x12345678;
    g_esi = 0xabcdef01;
    g_edi = 0xdeadbeef;
    g_edx = 0x76543210;
    check_adapter("contact detach", n, sub_00564AA0, __wrap_sub_00564AA0,
                  RIGID_BODY, sizeof scene);
    fo2_body_detach_contacts(storage, &scene.body);
    check_body_state("contact detach", n, &scene, sizeof scene);

    reset_guest(left, right);
    const uint32_t target = n % 4 < 3 ? nodes[n % 4].link_address : 0;
    const uint32_t saved = MEM32(0x69D2FC);
    uint32_t free_head = n * 16u;
    MEM32(0x69D2FC) = free_head;
    g_ecx = body;
    g_esi = 0xfedcba98;
    g_edx = target;
    check_adapter("joint removal", n, sub_00564A60, __wrap_sub_00564A60, RIGID_BODY, sizeof scene);
    fo2_body_remove_joint_link(storage, body, target, &free_head);
    check_body_state("joint removal", n, &scene, sizeof scene);
    if (free_head != MEM32(0x69D2FC)) {
        fprintf(stderr, "joint removal case %d: different free list\n", n);
        exit(EXIT_FAILURE);
    }
    /* Clear what remains, including the empty sentinel in case zero. */
    reset_guest(left, right);
    g_ecx = 0x12345678;
    g_esi = 0xabcdef01;
    g_edx = sentinel;
    check_adapter("clear node list", n, sub_005661F0, __wrap_sub_005661F0, RIGID_BODY, sizeof scene);
    fo2_clear_node_list(storage, sentinel, &free_head);
    check_body_state("clear node list", n, &scene, sizeof scene);
    compare_bytes("clear node list", n, "free list", &free_head, memory + 0x69D2FC, sizeof free_head);
    MEM32(0x69D2FC) = saved;
}

static void compare_dynamics(int n, const float left[16], const float right[16])
{
    Fo2BodyInertia coefficients;
    reset_guest(left, right);
    g_ecx = LEFT;
    sub_0056AA90();
    memcpy(&coefficients, right, sizeof coefficients);
    fo2_body_set_inertia(&coefficients, left);
    if (memcmp(&coefficients, memory + OUT, sizeof coefficients)) {
        fprintf(stderr, "Inertia mismatch at case %d\n", n);
        exit(EXIT_FAILURE);
    }
    ++comparisons;
    compare_joint_list(n, left, right);

    enum { GROUP_COUNTER = 0x8DA754 };
    const uint32_t saved = MEM32(GROUP_COUNTER);
    uint32_t counter = n < 2 ? 0u - (uint32_t)n : (uint32_t)n * 2654435761u;
    reset_guest(left, right);
    MEM32(GROUP_COUNTER) = counter;
    check_adapter("body group", n, sub_00565C20, __wrap_sub_00565C20, GROUP_COUNTER, sizeof counter);
    const uint32_t id = fo2_next_body_group(&counter);
    compare_bytes("body group", n, "ID", &g_eax, &id, sizeof id);
    compare_bytes("body group", n, "counter", memory + GROUP_COUNTER, &counter, sizeof counter);
    ++comparisons;
    MEM32(GROUP_COUNTER) = saved;
    Fo2RigidBody body;
    /* A nonzero pattern detects incidental writes to unrelated fields. */
    memset(&body, 0x5a, sizeof body);
    if (n == 0) {
        reset_guest(left, right);
        memcpy(memory + RIGID_BODY, &body, sizeof body);
        g_ecx = RIGID_BODY;
        sub_00564240();
        fo2_body_init(&body, RIGID_BODY);
        check_body_state("body init", n, &body, sizeof body);

        memset(&body, 0xa5, sizeof body);
        reset_guest(left, right);
        memcpy(memory + RIGID_BODY, &body, sizeof body);
        g_eax = RIGID_BODY;
        sub_005643B0();
        fo2_body_reset_motion(&body);
        check_body_state("reset motion", n, &body, sizeof body);
    }

    Fo2BodyInertia inertia = {0};
    body.inertia_address = INERTIA;
    body.mass = 0.1f + fabsf(left[11]);
    body.inverse_mass = 1.0f / body.mass;
    for (int i = 0; i < 3; ++i) {
        inertia.diagonal[i] = 0.25f + fabsf(right[12+i]);
        inertia.inverse_diagonal[i] = 1.0f / inertia.diagonal[i];
        body.velocity[i] = left[4+i];
        body.angular_velocity[i] = left[7+i];
        body.force[i] = right[i];
        body.torque[i] = right[4+i];
    }
    memcpy(body.transform, left, sizeof body.transform);
    memcpy(body.orientation, right + 8, sizeof body.orientation);
    body.orientation[3] = 1.0f;
    const float dt = (n % 97) * 0.001f;

    reset_guest(left, right);
    memcpy(memory + RIGID_BODY, &body, sizeof body);
    memcpy(memory + STACK + 4, &dt, sizeof dt);
    MEM32(STACK + 8) = RIGHT;
    g_esi = RIGID_BODY;
    check_adapter("integrate", n, sub_00564640, __wrap_sub_00564640, RIGID_BODY, sizeof body);
    Fo2RigidBody direct = body;
    fo2_body_integrate(&direct, dt, right);
    check_body_state("integrate", n, &direct, sizeof direct);

    reset_guest(left, right);
    memcpy(memory + RIGID_BODY, &body, sizeof body);
    memcpy(memory + INERTIA, &inertia, sizeof inertia);
    g_eax = RIGID_BODY;
    g_esp += 4 * (n % 4);
    memcpy(memory + g_esp + 4, &dt, sizeof dt);
    g_esi = 0xabcdef01;
    g_edi = 0x1234abcd;
    g_ebp = 0xfedcba98;
    check_adapter("body step", n, sub_00564410, __wrap_sub_00564410,
                  RIGID_BODY, INERTIA + sizeof inertia - RIGID_BODY);
    fo2_body_step(&body, dt, &inertia);
    check_body_state("body step", n, &body, sizeof body);
}
