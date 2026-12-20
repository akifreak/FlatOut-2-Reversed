#ifndef FO2_PHYSICS_JOINT_LIST_H
#define FO2_PHYSICS_JOINT_LIST_H

#include "physics/dynamics.h"
#include "physics/hinge.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The records share a guest address space. base points to the object at
 * first_address. All links must refer to valid aligned records in it. */
typedef struct {
    unsigned char *base;
    uint32_t first_address;
} Fo2JointStorage;

/* Prefixes accessed by the type-zero joint path. Field names for the
 * contact geometry follow the observed reversal of the normal and points. */
typedef struct {
    Fo2Joint joint;
    uint32_t contact_address;
} Fo2ContactJoint;

typedef struct {
    float unknown_00[3], normal[3], point_a[3], point_b[3];
} Fo2ContactRecord;

/* Convert the circular list of attachments into a reverse solver chain. */
void fo2_body_rebuild_joint_chain(Fo2JointStorage storage, uint32_t body_address);

/* Release every node of a circular list to the shared pool. The sentinel
 * is followed immediately by the 32-bit count. No payloads are destroyed. */
void fo2_clear_node_list(Fo2JointStorage storage, uint32_t sentinel, uint32_t *free_head);

/* Remove the first matching attachment and return its node to the pool.
 * Return the removed node address, or zero when no match was found. */
uint32_t fo2_body_remove_joint_link(Fo2JointStorage storage, uint32_t body_address,
                                    uint32_t link_address, uint32_t *free_head);

/* Addresses of the last attached joint visited and the last contact
 * reversed during detachment. Zero denotes an empty result. */
typedef struct {
    uint32_t last_joint, last_reversed;
} Fo2DetachedContacts;

/* Convert type-zero contacts to one-body contacts. */
Fo2DetachedContacts fo2_body_detach_contacts(Fo2JointStorage storage, const Fo2RigidBody *body);

#ifdef __cplusplus
}
#endif

#endif
