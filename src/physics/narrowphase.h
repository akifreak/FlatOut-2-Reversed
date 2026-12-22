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
 * world. For every pair the box tests of 0x005691C0 produce up to a few contact
 * records of 0x38 bytes. The strongest approach of a pair, the contact that
 * presses hardest and the contacts that are kept as joints are chosen here.
 * Then the world's bodies are visited once: the ones that were touched are
 * released, and every body that is not at rest asks the collision mesh for its
 * contacts. Addresses are guest addresses, resolved against `base`. */

/* The most contacts a pair may produce, from the number of pairs. The flag is
 * bit 0 of the byte at +0x20748 of the world. With it, the limits are
 * 4, 2 and 1 (up to 0x10 pairs, up to 0x20 pairs, more); without it, 8, 4, 2
 * and 1 (up to 0x10, 0x30, 0x60, more). The count is signed. */
int fo2_narrow_pair_limit(int pairs, bool flag);

#ifdef __cplusplus
}
#endif

#endif
