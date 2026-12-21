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


/* 0x00566220: make room for `count` records of 36 bytes in a vector of three
 * words (begin, end, capacity end). When the room is smaller than that, the
 * block is reallocated with the same number of used bytes. The block changes
 * only the three words; the caller's allocator moves the data. */
typedef uint32_t (*Fo2Reallocate)(void *context, uint32_t old_block, uint32_t bytes);

typedef struct {
    bool grown;
    uint32_t bytes;      /* count * 36 */
    uint32_t room;       /* capacity in bytes before the call */
    uint32_t old_begin;
    uint32_t used;       /* bytes between begin and end before the call */
    uint32_t new_begin;  /* only if grown */
} Fo2VectorReserve;

Fo2VectorReserve fo2_vector_reserve_records(unsigned char *base, uint32_t vector, uint32_t count,
                                            Fo2Reallocate reallocate, void *context);

/* 0x00565EA0: run the callback that every queued body has at +0x150, with the
 * world's time step (+0x20724) and the argument at +0x144 of the body, clear
 * the queued bit of the body (0x1000) after it, and empty the queue. The end
 * of the queue is read once, before the callbacks. */
typedef void (*Fo2QueueCallback)(void *context, uint32_t body, uint32_t step, uint32_t argument,
                                 uint32_t cursor, uint32_t end);

void fo2_world_run_queue(unsigned char *base, uint32_t world, Fo2QueueCallback callback,
                         void *context);

/* 0x00565CB0: a body leaves the world: when it is in the sweep, it is released
 * (0x00565DC0) and removed from the sweep (0x0056E7F0, with the sweep's box at
 * +0x40), the bit 0x200 goes, and when it is queued, the bit 0x1000 goes and its slot
 * leaves the queue by moving the slots behind it forward. A body that is not
 * in the queue takes the last slot's place only in the count: the end of the
 * queue always moves back by one slot. */
typedef struct {
    void (*release)(void *context, uint32_t body);
    void (*leave_sweep)(void *context, uint32_t body);
    void (*move)(void *context, uint32_t destination, uint32_t source, uint32_t bytes);
    void *context;
} Fo2RemoveHooks;

typedef struct {
    bool in_sweep;         /* false: nothing happened */
    uint32_t flags;        /* the body's state after the bit 0x200 went */
    bool queued;
    uint32_t position;     /* the slot found, or the end of the queue */
    uint32_t last_a, last_b;   /* the operands of the last comparison of the search */
    uint32_t old_end;
    uint32_t slots;        /* slots from the position to the end */
    bool moved;
} Fo2BodyRemoval;

Fo2BodyRemoval fo2_world_remove_body(unsigned char *base, uint32_t world, uint32_t body,
                                     const Fo2RemoveHooks *hooks);

/* 0x00565A10: construct the world. The sweep is initialised first (0x0056E180).
 * The world then owns four blocks of 0x1000 bytes, each behind three words
 * (begin, end, end of the allocation): the queue of bodies (+0x8D0), then, after
 * the empty circular list of bodies at +0x8DC, the vectors at +0x8EC, +0x8F8
 * and +0x904 (the contacts). Each block comes from the allocator in this order.
 * 0x400 objects of 0x44 bytes from +0xF720 get the word 0x0067BC0C. The vector
 * of records at +0x20754 is emptied and gets room for 0x18 of them (0x00566220).
 * The rest are constants: the time steps and tolerances at +0x20738..+0x20744,
 * 1.0f at +0x910, and zeros. */
typedef struct {
    void (*init_sweep)(void *context, uint32_t world);
    uint32_t (*allocate)(void *context, uint32_t bytes);
    void (*reserve_records)(void *context, uint32_t vector, uint32_t count);
    void *context;
} Fo2WorldHooks;

enum { FO2_WORLD_BLOCK_BYTES = 0x1000, FO2_WORLD_OBJECTS = 0x400, FO2_WORLD_OBJECT_BYTES = 0x44 };

void fo2_world_create(unsigned char *base, uint32_t world, const Fo2WorldHooks *hooks);

/* 0x00565B90: destroy the world. The block of the vector at +0x20754 is freed
 * after its address is copied to +0x20758, the 0x400 objects ending at
 * +0x20720 get the word 0x0066A064 of the base class (the loop counts down from
 * the end), the blocks of the contacts (+0x904, +0x8F8, +0x8EC) are freed, the circular
 * list at +0x8DC is cleared, the block of the queue (+0x8D0) is freed and the
 * sweep's pool at +0x858 is released (0x0054D440). */
typedef struct {
    void (*release)(void *context, uint32_t block);
    void (*clear_list)(void *context, uint32_t sentinel);
    void (*release_pool)(void *context, uint32_t pool);
    void *context;
} Fo2WorldDestroyHooks;

void fo2_world_destroy(unsigned char *base, uint32_t world, const Fo2WorldDestroyHooks *hooks);

#ifdef __cplusplus
}
#endif

#endif
