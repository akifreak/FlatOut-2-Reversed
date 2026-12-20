#include "physics/dynamics.h"
#include "physics/joint_list.h"

#include <assert.h>
#include <math.h>
#include <stddef.h>

static void test_translation(void)
{
    Fo2RigidBody body = {.mass = 2, .inverse_mass = 0.5f};
    fo2_body_init(&body, 0x4000);
    assert(body.joints.prev == 0x4130 && body.joints.next == 0x4130);
    assert(body.orientation[3] == 1 && body.transform[0] == 1);
    assert(body.mass == 2 && body.inverse_mass == 0.5f);

    body.velocity[0] = 1;
    body.force[0] = 8;
    const Fo2BodyInertia inertia = {.diagonal = {1,1,1}, .inverse_diagonal = {1,1,1}};
    fo2_body_step(&body, 0.5f, &inertia);
    /* The force changes velocity from 1 to 3 before advancing position.
     * Drag then removes 0.5 percent of the new velocity. */
    assert(body.transform[12] == 1.5f && body.velocity[0] == 2.985f);
    assert(body.force[0] == 0 && body.torque[0] == 0);
    fo2_body_reset_motion(&body);
    assert(body.transform[12] == 1.5f && body.velocity[0] == 0);
}

static void test_rotation(void)
{
    Fo2RigidBody body = {.mass = 1, .inverse_mass = 1};
    fo2_body_init(&body, 0);
    body.flags = 0;
    body.torque[2] = 1000;
    const Fo2BodyInertia inertia = {.diagonal = {2,3,4}, .inverse_diagonal = {0.5f,1.0f/3,0.25f}};
    fo2_body_step(&body, 0.1f, &inertia);
    /* Torque produces 25 rad/s, clamped to 20. The quaternion increment
     * is 0.1 * 20 / 2, giving a quarter turn after normalization. */
    assert(body.angular_velocity[2] == 19.9f);
    assert(fabsf(body.transform[0]) < 1e-6f && fabsf(body.transform[1] - 1) < 1e-6f);
    assert(body.flags == 0x10 && body.torque[2] == 0);

    fo2_body_reset_motion(&body);
    body.torque[0] = 3;
    fo2_body_step(&body, 0.5f, &inertia);
    /* The rotated body's local Y inertia now governs world X torque. */
    assert(fabsf(body.angular_velocity[0] - 0.4875f) < 1e-6f);
}

static void test_single_contact(void)
{
    typedef struct {
        Fo2RigidBody body;
        Fo2JointNode node;
        Fo2ContactJoint joint;
        Fo2ContactRecord record;
    } Scene;
    Scene scene = {0};
    Fo2JointStorage storage = {(unsigned char *)&scene, 0x1000};
    const uint32_t base = storage.first_address;
    const uint32_t sentinel = base + offsetof(Scene, body.joints);
    const uint32_t node = base + offsetof(Scene, node);
    const uint32_t link = base + offsetof(Scene, joint.joint.links[1]);
    scene.node = (Fo2JointNode){sentinel, sentinel, link};
    scene.body.joints.next = scene.body.joints.prev = node;
    scene.body.joint_count = 1;
    Fo2JointLink *second = &scene.joint.joint.links[1];
    second->joint_address = base + offsetof(Scene, joint);
    second->body_address = 0x2000;
    scene.joint.contact_address = base + offsetof(Scene, record);
    scene.record.normal[0] = 1;
    scene.record.point_b[2] = 5;

    fo2_body_rebuild_joint_chain(storage, base);
    assert(scene.body.first_joint == link && second->next_address == 0);
    fo2_body_detach_contacts(storage, &scene.body);
    assert(scene.record.normal[0] == -1 && scene.record.point_a[2] == 5);
    assert(second->body_address == 0 && scene.joint.joint.links[0].body_address == 0x2000);

    uint32_t free_head = 0x3000;
    assert(fo2_body_remove_joint_link(storage, base, link, &free_head) == node);
    assert(fo2_body_remove_joint_link(storage, base, link, &free_head) == 0);
    assert(free_head == node && scene.node.prev == 0x3000);
    assert(scene.body.joints.prev == sentinel && scene.body.joints.next == sentinel);
    assert(scene.body.joint_count == 0);
}

static void test_clear_node_list(void)
{
    struct {
        Fo2JointNode root;
        uint32_t count;
        Fo2JointNode nodes[2];
    } list = {{0x101c, 0x1010, 7}, 2, {{0x1000, 0x101c, 8}, {0x1010, 0x1000, 9}}};
    Fo2JointStorage storage = {(unsigned char *)&list, 0x1000};
    uint32_t head = 0x2000;
    fo2_clear_node_list(storage, 0x1000, &head);
    assert(list.count == 0 && list.root.prev == 0x1000 && list.root.next == 0x1000);
    assert(list.root.link_address == 7 && head == 0x1010);
    assert(list.nodes[0].prev == 0x101c && list.nodes[1].prev == 0x2000);
    assert(list.nodes[0].link_address == 8 && list.nodes[1].link_address == 9);
    fo2_clear_node_list(storage, 0x1000, &head);
    assert(head == 0x1010 && list.nodes[1].prev == 0x2000);
}

int main(void)
{
    Fo2BodyInertia inertia = {.center = {1, 2, 3}};
    fo2_body_set_inertia(&inertia, (float[]){2, 4, -0.0f});
    assert(inertia.inverse_diagonal[0] == 0.5f && inertia.inverse_diagonal[1] == 0.25f);
    assert(inertia.inverse_diagonal[2] == -INFINITY && inertia.center[2] == 3);
    uint32_t counter = UINT32_MAX;
    assert(fo2_next_body_group(&counter) == UINT32_MAX && counter == 0);
    assert(fo2_next_body_group(&counter) == 1 && counter == 2);
    assert(fo2_next_body_group(&counter) == 2 && counter == 3);
    test_translation();
    test_rotation();
    test_single_contact();
    test_clear_node_list();
    return 0;
}
