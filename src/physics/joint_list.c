#include "physics/joint_list.h"

#include <stddef.h>
#include <string.h>

_Static_assert(offsetof(Fo2Joint, links[1]) == 0x24, "second link");
_Static_assert(offsetof(Fo2ContactJoint, contact_address) == 0x38, "contact data");
_Static_assert(offsetof(Fo2ContactRecord, point_b) == 0x24, "second point");

static void *resolve(Fo2JointStorage storage, uint32_t address)
{
    return storage.base + (address - storage.first_address);
}

/* 0x00564A20. Rebuild the singly linked solver chain in reverse order.
 * The attachment nodes and their circular list stay intact. */
void fo2_body_rebuild_joint_chain(Fo2JointStorage storage, uint32_t body_address)
{
    Fo2RigidBody *body = resolve(storage, body_address);
    const uint32_t sentinel = body_address + offsetof(Fo2RigidBody, joints);
    body->first_joint = 0;
    for (uint32_t cursor = body->joints.next; cursor != sentinel; ) {
        const Fo2JointNode *node = resolve(storage, cursor);
        Fo2JointLink *link = resolve(storage, node->link_address);
        Fo2Joint *joint = resolve(storage, link->joint_address);
        link->next_address = body->first_joint;
        link->prev_address = 0;
        joint->unknown_0c = 0;
        body->first_joint = node->link_address;
        cursor = node->next;
    }
}

/* 0x00564A60. The free list at 0x69D2FC uses the node's prev field. */
uint32_t fo2_body_remove_joint_link(Fo2JointStorage storage, uint32_t body_address,
                                    uint32_t link_address, uint32_t *free_head)
{
    Fo2RigidBody *body = resolve(storage, body_address);
    const uint32_t sentinel = body_address + offsetof(Fo2RigidBody, joints);
    for (uint32_t cursor = body->joints.next; cursor != sentinel; ) {
        Fo2JointNode *node = resolve(storage, cursor);
        if (node->link_address == link_address) {
            Fo2JointNode *prev = resolve(storage, node->prev);
            Fo2JointNode *next = resolve(storage, node->next);
            prev->next = node->next;
            next->prev = node->prev;
            node->prev = *free_head;
            *free_head = cursor;
            --body->joint_count;
            return cursor;
        }
        cursor = node->next;
    }
    return 0;
}

/* 0x005661F0. Walk backwards so that the original first node ends up
 * at the front of the free list. Only the prev field is reused. */
void fo2_clear_node_list(Fo2JointStorage storage, uint32_t sentinel, uint32_t *free_head)
{
    Fo2JointNode *root = resolve(storage, sentinel);
    uint32_t cursor = root->prev;
    while (cursor != sentinel) {
        Fo2JointNode *node = resolve(storage, cursor);
        const uint32_t previous = node->prev;
        node->prev = *free_head;
        *free_head = cursor;
        cursor = previous;
    }
    uint32_t *count = resolve(storage, sentinel + sizeof *root);
    *count = 0;
    root->prev = root->next = sentinel;
}

/* 0x00564AA0. When visiting the second link, transfer the first link's
 * neighbors to it and reverse the contact before clearing the second body. */
Fo2DetachedContacts fo2_body_detach_contacts(Fo2JointStorage storage, const Fo2RigidBody *body)
{
    Fo2DetachedContacts result = {0};
    for (uint32_t cursor = body->first_joint; cursor; ) {
        Fo2JointLink *link = resolve(storage, cursor);
        const uint32_t current = cursor;
        cursor = link->next_address;
        if (!link->body_address)
            continue;
        Fo2Joint *joint = resolve(storage, link->joint_address);
        result.last_joint = link->joint_address;
        if (joint->type != 0)
            continue;

        Fo2JointLink *first = &joint->links[0], *second = &joint->links[1];
        if (link == second) {
            result.last_reversed = link->joint_address;
            second->next_address = first->next_address;
            second->prev_address = first->prev_address;
            if (second->next_address) {
                Fo2JointLink *next = resolve(storage, second->next_address);
                next->prev_address = current;
            }
            if (second->prev_address) {
                Fo2JointLink *prev = resolve(storage, second->prev_address);
                prev->next_address = current;
            }
            Fo2ContactJoint *contact = (Fo2ContactJoint *)joint;
            Fo2ContactRecord *record = resolve(storage, contact->contact_address);
            for (int i = 0; i < 3; ++i)
                record->normal[i] = -record->normal[i];
            memcpy(record->point_a, record->point_b, sizeof record->point_a);
            first->body_address = second->body_address;
        }
        second->body_address = 0;
    }
    return result;
}
