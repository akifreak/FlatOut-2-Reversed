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

/* 0x00565DC0: flags of a body that leaves the world. */
uint32_t fo2_body_release_flags(uint32_t flags);

#ifdef __cplusplus
}
#endif

#endif
