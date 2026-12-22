#ifndef FO2_PHYSICS_WORLD_STEP_H
#define FO2_PHYSICS_WORLD_STEP_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The world step, 0x0056C850 (ret 8: the world and the time step, a float).
 *
 * One step of the physics: the contacts are found, the bodies' own callbacks
 * run, the narrowphase turns the overlaps into contact joints, and the bodies
 * that the joints connect are solved together, island by island. Afterwards
 * the sweep learns the new places of the bodies, the bodies that wait for a
 * callback are queued, and the bodies that have rested for long enough leave
 * the world.
 *
 *   P0  the counts of contacts (+0xF714) and of joints (+0x20720) are zeroed
 *       and the contact scan (0x00565F10) runs.
 *   P1  every body of the world's list (the circular list at +0x8DC: nodes of
 *       {previous, next, body}) rebuilds its chain of joints (0x00564A20),
 *       gets its mark at +0xEC cleared and, when it has a function at +0x14C,
 *       calls it with the time step and the word at +0x144.
 *   P2  the narrowphase (0x005692B0), then the two vectors of the islands
 *       (bodies at +0x8EC, joints at +0x8F8: begin, end, end of the
 *       allocation) are emptied.
 *   P3  every body that has no mark starts an island. The marks spread over
 *       the chains of joints (+0xFC: records of {joint, other body, next,
 *       previous}); a joint that is visited gets a one at +0x0C. The island's
 *       bodies and joints go into the two vectors. With bit 1 of the byte at
 *       +0x20748 an island is only solved when one of its bodies has the bit
 *       0x80; the others are frozen (bit 0x20000 set, force and torque
 *       cleared). Without the bit every island is solved (0x00573780), and
 *       with it the solved bodies lose the bit 0x20000. The vectors are
 *       emptied after every island.
 *   P4  the sweep is updated (0x0056EA50) and every body loses the bits 0x30;
 *       one that has something at +0x150 and is not yet queued is appended
 *       to the queue at +0x8D0 and gets the bit 0x1000.
 *   P5  bodies that move slowly count the steps (+0x114) and all counters
 *       advance (+0x116). A body that has been slow for more than 12 steps or
 *       counted more than 2000 steps goes into the first vector. With bit 2
 *       of the byte at +0x20748 the bit 0x20000 goes from every body.
 *   P6  the bodies of the first vector are released (0x00565DC0).
 *
 * The vectors grow by one half when they are full (at least to four words)
 * through the game's allocator (0x006035E0, old block and size in bytes).
 * The original keeps the bodies of an island on a stack of 512 words in its
 * frame, without a limit; the word after the last is the return address.
 * This code stops pushing at 512 (an island that the original cannot
 * survive).
 *
 * Addresses are guest addresses, resolved against `base`. `step` is the
 * float's bits: it is not interpreted. */
typedef struct {
    void *context;
    /* 0x00565F10 */
    void (*scan_contacts)(void *context, uint32_t world);
    /* 0x00564A20 */
    void (*rebuild_joint_chain)(void *context, uint32_t body);
    /* The function at +0x14C of a body, cdecl, with the step and the word at +0x144. */
    void (*body_callback)(void *context, uint32_t function, uint32_t step, uint32_t argument);
    /* 0x005692B0 */
    void (*narrowphase)(void *context, uint32_t world);
    /* 0x006035E0: a block of `bytes` bytes holding what `block` held (zero: new). */
    uint32_t (*resize)(void *context, uint32_t block, uint32_t bytes);
    /* 0x00573780: the vectors (their addresses) of the island's bodies and joints. */
    void (*solve)(void *context, uint32_t world, uint32_t bodies, uint32_t joints);
    /* 0x0056EA50: the world's list of bodies, given by its sentinel. */
    void (*update_sweep)(void *context, uint32_t world, uint32_t sentinel);
    /* 0x00565DC0 */
    void (*release_body)(void *context, uint32_t world, uint32_t body);
} Fo2WorldStepHooks;

enum { FO2_WORLD_STEP_WORKLIST = 512 };

void fo2_world_step(unsigned char *base, uint32_t world, uint32_t step,
                    const Fo2WorldStepHooks *hooks);

/* The speeds under which a body counts as resting (P5), as squares: the
 * linear velocity at +0xD0 (0.0225, from 0x0067E19C) and the angular
 * velocity at +0xE0 (1.44, from 0x0067E198). The sums are done in double
 * precision, as the x87 does. A NaN is not above either limit. */
bool fo2_body_is_slow(float vx, float vy, float vz, float wx, float wy, float wz);

#ifdef __cplusplus
}
#endif

#endif
