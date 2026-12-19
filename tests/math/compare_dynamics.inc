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
        Fo2RigidBody body;
        Fo2JointNode nodes[3];
        Fo2ContactJoint joints[3];
        Fo2JointLink neighbors[2];
        Fo2ContactRecord record;
    } Scene;
    Scene scene = {0};
    Fo2JointStorage storage = {(unsigned char *)&scene, RIGID_BODY};
    uint32_t sentinel = RIGID_BODY + offsetof(Scene, body.joints);
    uint32_t first = RIGID_BODY + offsetof(Scene, nodes);
    scene.body.joints.next = n ? first : sentinel;
    scene.body.joints.prev = n ? first + 2 * sizeof(Fo2JointNode) : sentinel;
    scene.body.joint_count = n ? 3 : 0;
    for (int i = 0; i < 3; ++i) {
        uint32_t joint = RIGID_BODY + offsetof(Scene, joints) + i * sizeof(Fo2ContactJoint);
        Fo2JointNode *node = &scene.nodes[i];
        node->prev = i ? first + (i-1) * sizeof *node : sentinel;
        node->next = i < 2 ? first + (i+1) * sizeof *node : sentinel;
        node->link_address = joint + offsetof(Fo2Joint, links) + (i == 0 ? sizeof(Fo2JointLink) : 0);
        Fo2Joint *entry = &scene.joints[i].joint;
        entry->type = i == 1 ? 2 : 0;
        entry->unknown_0c = 42;
        entry->links[0].joint_address = entry->links[1].joint_address = joint;
        entry->links[0].body_address = i == 0 ? RIGHT : RIGID_BODY;
        entry->links[1].body_address = i == 0 ? RIGID_BODY : RIGHT;
    }
    if (n != 5) {
        scene.joints[0].joint.links[0].next_address = RIGID_BODY + offsetof(Scene, neighbors[0]);
        scene.joints[0].joint.links[0].prev_address = RIGID_BODY + offsetof(Scene, neighbors[1]);
    }
    if (n == 6)
        scene.joints[0].joint.links[1].body_address = 0;
    scene.joints[0].contact_address = RIGID_BODY + offsetof(Scene, record);
    memcpy(scene.record.normal, left, sizeof scene.record.normal);
    memcpy(scene.record.point_b, right, sizeof scene.record.point_b);

    reset_guest(left, right);
    memcpy(memory + RIGID_BODY, &scene, sizeof scene);
    g_ebx = RIGID_BODY;
    sub_00564A20();
    fo2_body_rebuild_joint_chain(storage, RIGID_BODY);
    check_body_state("joint chain", n, &scene, sizeof scene);

    reset_guest(left, right);
    g_eax = RIGID_BODY;
    sub_00564AA0();
    fo2_body_detach_contacts(storage, &scene.body);
    check_body_state("contact detach", n, &scene, sizeof scene);

    reset_guest(left, right);
    const uint32_t target = n < 3 ? scene.nodes[n].link_address :
                            n == 3 ? scene.nodes[0].link_address : 0;
    uint32_t free_head = MEM32(0x69D2FC);
    const uint32_t saved = free_head;
    g_ecx = RIGID_BODY;
    g_edx = target;
    sub_00564A60();
    fo2_body_remove_joint_link(storage, RIGID_BODY, target, &free_head);
    check_body_state("joint removal", n, &scene, sizeof scene);
    if (free_head != MEM32(0x69D2FC)) {
        fprintf(stderr, "joint removal case %d: different free list\n", n);
        exit(EXIT_FAILURE);
    }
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
    if (n < 7)
        compare_joint_list(n, left, right);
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
    sub_00564640();
    Fo2RigidBody direct = body;
    fo2_body_integrate(&direct, dt, right);
    check_body_state("integrate", n, &direct, sizeof direct);

    reset_guest(left, right);
    memcpy(memory + RIGID_BODY, &body, sizeof body);
    memcpy(memory + INERTIA, &inertia, sizeof inertia);
    memcpy(memory + STACK + 4, &dt, sizeof dt);
    g_eax = RIGID_BODY;
    sub_00564410();
    fo2_body_step(&body, dt, &inertia);
    check_body_state("body step", n, &body, sizeof body);
}
