#ifndef FO2_PHYSICS_WORLD_H
#define FO2_PHYSICS_WORLD_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Bits of the word at +0xB8 of a rigid body that the world reads. Others are
 * not understood yet. */
enum {
    FO2_BODY_ACTIVE = 0x1,         /* cleared when the body leaves the world */
    FO2_BODY_MOVED = 0x30,         /* two bits: the sweep needs the new bounds */
    FO2_BODY_IN_SWEEP = 0x200,
    FO2_BODY_QUEUED = 0x1000       /* already in the world's list of bodies at +0x8D0 */
};

#define FO2_BODY_RELEASE_MASK 0xFFFDFFBEu

/* 0x00565C40: the body joins the sweep unless it is in already. Both moved
 * bits are set at once. Return true when the caller must insert it. */
bool fo2_body_enter_sweep(uint32_t *flags);

/* 0x00565E30: a moved body updates its place in the sweep, and the moved bits
 * are cleared first. Return true when the caller must update it. */
bool fo2_body_leave_motion(uint32_t *flags);

/* Both then queue a body that has something attached at +0x150 once. The
 * queue is a vector of body pointers, so the caller grows it when full. */
bool fo2_body_enqueue(uint32_t *flags, uint32_t attachment);

/* 0x00565D50: a body takes part in the world once. The caller then links a node
 * for it in the world's circular list of bodies at +0x8DC, a sentinel that holds
 * the last node, the first node and the count at +0xC. */
bool fo2_body_join_flags(uint32_t *flags);

typedef struct {
    uint32_t old_last;  /* what the sentinel held before the new node */
    uint32_t count;
} Fo2BodyLink;

/* Node layout: previous, next, body. The new node becomes the last. */
Fo2BodyLink fo2_world_link_body(unsigned char *base, uint32_t sentinel, uint32_t node,
                                uint32_t body);

/* 0x00565DC0: flags of a body that leaves the world. */
uint32_t fo2_body_release_flags(uint32_t flags);

/* Bodies that touch are chained into a group: a header holds the count and the
 * first body, and each body holds the header at +0xB0 and the next body at +0xB4.
 * 0x0056F750 puts a body at the front. */
void fo2_group_push(unsigned char *base, uint32_t group, uint32_t body);

/* 0x0056F770: walk the chain of a sentinel and forget the header of every body,
 * and clear bit 0x40 of its state. Return the number of bodies visited. */
uint32_t fo2_group_release(unsigned char *base, uint32_t group);

/* 0x0056F7A0: point every body of the chain at the header. */
void fo2_group_adopt(unsigned char *base, uint32_t group);

/* 0x0056F2B0: the first word of a record is 3 when bit 0 of the byte at +8 of
 * the object is set and 1 otherwise; the second is cleared. */
void fo2_pair_mode(uint32_t record[2], uint8_t object_byte);

/* 0x00565F10: find the touching bodies of the world. Each pair of boxes that
 * overlap in the sweep is a record shared by the chains of both bodies; the
 * record's first word marks it as seen for the length of the scan. The routine
 * walks the world's bodies and their chains, tests every unseen pair and hands
 * the hits to the hooks. A body that a hit wakes, together with its group, is
 * joined to the world's list afterwards. The two lists live on the stack of
 * the game, 2048 and 4092 words. */
typedef struct {
    bool (*overlap)(void *context, uint32_t body, uint32_t other);
    void (*push_contact)(void *context, uint32_t record, uint32_t other);
    void (*join)(void *context, uint32_t body);
    void *context;
} Fo2ContactHooks;

enum { FO2_CONTACT_JOIN_CAPACITY = 2048, FO2_CONTACT_MARK_CAPACITY = 4092 };

typedef struct {
    uint32_t marked, joined;   /* the lengths of the two lists */
    uint32_t first_marked;     /* what the game leaves in edx */
} Fo2ContactScan;

Fo2ContactScan fo2_world_scan_contacts(unsigned char *base, uint32_t world,
                                       const Fo2ContactHooks *hooks,
                                       uint32_t marked[FO2_CONTACT_MARK_CAPACITY],
                                       uint32_t joined[FO2_CONTACT_JOIN_CAPACITY]);

#ifdef __cplusplus
}
#endif

#endif
