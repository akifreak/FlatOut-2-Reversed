#ifndef FO2_PHYSICS_NARROWPHASE_H
#define FO2_PHYSICS_NARROWPHASE_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The narrowphase, 0x005692B0 (ret 4, the world is its only argument).
 *
 * The sweep leaves a list of overlapping pairs of bodies at +0x904 of the
 * world (pointers to records whose +0x04 and +0x10 are tagged pointers to
 * sweep nodes, which hold their body at +0x6C). For every pair the box tests of
 * 0x005691C0 produce up to a few contacts of 0x38 bytes. The contacts that press
 * hard enough become joints of the world, the pressing one of them is remembered
 * for both bodies, and the strongest one is reported through the world's event
 * function. Then the world's bodies are visited once: those that were touched
 * are released, and every other one that asked for it queries the collision mesh
 * for its contacts. Addresses are guest addresses, resolved against `base`.
 *
 * The original keeps its state in one frame on the stack that its callees and
 * callbacks look at. The caller gives that frame: `frame` is the address of
 * the original's esp after its prologue, and 0x330 bytes from there are used
 * (the frame is read and written at the offsets the original uses). */

/* Phase A: the most contacts a pair may produce, from the number of pairs. The
 * flag is bit 0 of the byte at +0x20748 of the world. With it, the limits are
 * 4, 2 and 1 (up to 0x10 pairs, up to 0x20 pairs, more); without it, 8, 4, 2
 * and 1 (up to 0x10, 0x30, 0x60, more). The count is signed. */
int fo2_narrow_pair_limit(int pairs, bool flag);

/* Phase B, the first part of the kernel that runs for every contact of a pair.
 * The contact record (0x38 bytes) comes from 0x00566C40 and holds the point at
 * +0x00, the normal at +0x0C and the depth at +0x30. The kernel fills +0x18
 * with the velocity of the first body at the point, +0x24 with that of the
 * second. `lever` receives the point relative to the body. */
void fo2_narrow_point_velocity(unsigned char *base, uint32_t body, uint32_t contact,
                               uint32_t velocity, uint32_t lever);

/* The speed of the first body along the normal relative to the second, in the
 * order the original sums it (double precision, as the x87 does). */
double fo2_narrow_normal_speed(const unsigned char *base, uint32_t contact);

/* The callees and callbacks. Calls that the original makes through registers
 * or the stack are named with the address of the callee. */
/* The callee-saved registers the original has at a call. The callees save
 * them on the stack, so an adapter that wants the same stack needs them. */
typedef struct {
    uint32_t ebx, esi, edi;
} Fo2NarrowRegs;

typedef struct {
    void *context;
    /* The core updates these before every call when it is not NULL. */
    Fo2NarrowRegs *registers;
    /* 0x005691C0: up to `limit` box contacts of the two bodies, at `contacts`.
     * Returns how many. */
    int (*collide_pair)(void *context, uint32_t world, uint32_t first, uint32_t second,
                        uint32_t contacts, int limit);
    /* 0x0056A6B0: `body` takes over the impact source of `other`. */
    void (*inherit_impact)(void *context, uint32_t body, uint32_t other);
    /* 0x0056F770: the group of a body is dissolved. */
    void (*release_group)(void *context, uint32_t group);
    /* A function pointer of a body (+0x158, +0x154) called with the world's step
     * (+0x20724) and the body's argument (+0x144), cdecl. */
    void (*body_callback)(void *context, uint32_t function, uint32_t step, uint32_t argument);
    /* 0x0056A850: a contact joint for the contact record at `contact`; `other` is
     * the second body, or zero for the track. */
    void (*add_joint)(void *context, uint32_t world, uint32_t body, uint32_t other,
                      uint32_t contact, uint32_t flags);
    /* 0x00436A30: copy a record of 0x38 bytes. */
    void (*copy_record)(void *context, uint32_t to, uint32_t from);
    /* The world's event function (+0x2074C), one argument. */
    void (*event)(void *context, uint32_t function, uint32_t event);
    /* 0x006035E0: resize the block (zero for a new one) to `bytes`, the contents kept. */
    uint32_t (*resize)(void *context, uint32_t block, uint32_t bytes);
    /* 0x00564AA0 and 0x00565DC0: a touched body is let go of. */
    void (*detach_contacts)(void *context, uint32_t body);
    void (*release_body)(void *context, uint32_t body);
    /* 0x00570040 with the arguments the original passes. Returns the contacts. */
    int (*mesh_query)(void *context, uint32_t grid, uint32_t body, uint32_t contacts,
                      uint32_t table, int limit, int flag);
} Fo2NarrowHooks;

void fo2_narrowphase(unsigned char *base, uint32_t world, uint32_t frame,
                     const Fo2NarrowHooks *hooks);

#ifdef __cplusplus
}
#endif

#endif
