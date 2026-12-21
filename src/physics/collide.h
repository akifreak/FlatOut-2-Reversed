#ifndef FO2_PHYSICS_COLLIDE_H
#define FO2_PHYSICS_COLLIDE_H

#include <stdbool.h>
#include <stdint.h>

#include "physics/world.h"

/* Helpers of the narrowphase (0x005692B0). Addresses are guest addresses and
 * `base` is where guest address 0 lives, as in world.h. */

/* 0x0056A6B0: a body passes on what hit it.
 *
 * A body keeps the body that hit it last at +0x12C (call it the impact
 * source). A body that is hit by another takes over the other's impact source,
 * and so does every body of its group. A body with bit 0x800 set at +0xB8 and
 * a nonzero word at +0x128 has an impact it has not reported yet. The bit is
 * cleared and the source is told, through the function pointer at +0x15C of
 * the source, with the body and the word at +0x144 of the source. A body
 * without a source clears the bit and tells nobody. */
typedef enum {
    FO2_IMPACT_NOT_PENDING,    /* bit 0x800 is clear */
    FO2_IMPACT_NO_RECORD,      /* the bit is set, +0x128 is zero */
    FO2_IMPACT_NO_SOURCE,      /* the bit is cleared, there is nobody to tell */
    FO2_IMPACT_REPORTED
} Fo2ImpactStage;

typedef struct {
    uint32_t body;
    uint32_t flags_read;      /* +0xB8 before the bit was cleared */
    uint32_t flags_after;     /* what the routine holds afterwards (cleared bit) */
    uint32_t record;          /* +0x128, read only from the bit onwards */
    bool single;              /* the body has no group */
    Fo2ImpactStage stage;
} Fo2ImpactVisit;

typedef struct {
    /* Called once per body, in order, before the report of that body. */
    void (*visit)(void *context, const Fo2ImpactVisit *visit);
    /* The call through the pointer at +0x15C of `source`. */
    void (*report)(void *context, uint32_t source, uint32_t body, uint32_t argument);
    void *context;
} Fo2ImpactHooks;

void fo2_body_inherit_impact_source(unsigned char *base, uint32_t body, uint32_t other,
                                    const Fo2ImpactHooks *hooks);

/* 0x0056A850: the world's pool of contact joints.
 *
 * A world holds 0x400 records of 0x44 bytes from +0xF720, and the number in
 * use at +0x20720. A new record is initialised through the method at +8 of its
 * table, then it joins the lists of joints of both bodies (each body keeps the
 * head of its list at +0xFC; a record has one node of four words per body,
 * `{unused, other body, next, previous}`, at +0x14 for the second body and at
 * +0x24 for the first). Without a second body the contact is against the
 * track. The friction of the contact (+0x3C), a second value (+0x40) and an
 * optional parameter (+0x10, with the bits 0x10 and 0x20 of +8 saying whose)
 * come from the surface table at +0xF71C of the world (five words per entry,
 * indexed by the word at +0x34 of the geometry) or, for two bodies, from their
 * classes (bits 0x200000 and 0x800000 of +0xB8). */
typedef enum {
    FO2_JOINT_POOL_FULL,
    FO2_JOINT_TRACK,            /* no second body */
    FO2_JOINT_SAME_CLASS,
    FO2_JOINT_CLASS_FIRST_SOFT, /* both soft, the first one also 0x800000 */
    FO2_JOINT_CLASS_SECOND_SOFT,/* both soft, the second one is 0x800000 */
    FO2_JOINT_FIRST_PARAMETER,  /* parameter of the first body, bit 0x10 */
    FO2_JOINT_SECOND_PARAMETER, /* parameter of the second body, bit 0x20 */
    FO2_JOINT_DEFAULT_PARAMETER /* 1.0, no bit */
} Fo2JointPath;

typedef struct {
    Fo2JointPath path;
    uint32_t used;            /* the count read from the world */
    uint32_t record;          /* its address */
    uint32_t method;          /* the initialiser that was called */
    uint32_t first_class, second_class;  /* +0xB8 & 0xA00000 of the two bodies */
    uint32_t geometry_index;  /* five-word entries of the surface table */
    bool scaled;              /* bit 3 of the flags selected the scaled entry */
    bool compared;            /* the product was compared with 50.0 */
    double product;           /* the x87 value compared with 50.0 */
    float parameter;
} Fo2ContactJoint;

#define FO2_CONTACT_POOL 0x400u

/* `init` runs the initialiser of the new record. */
Fo2ContactJoint fo2_add_contact_joint(unsigned char *base, uint32_t world, uint32_t body,
                                      uint32_t other, uint32_t geometry, uint32_t flags,
                                      void (*init)(void *context, uint32_t record, uint32_t method),
                                      void *context);

/* 0x0056AA50: a vector of 36-byte contact records grows to one and a half
 * times what it holds, and to room for two when it holds one or none. The
 * reservation itself is 0x00566220. */
typedef struct {
    uint32_t bytes;           /* end minus begin */
    uint32_t used;            /* records, rounded towards zero, as a word */
    uint32_t wanted;          /* records asked for */
    uint32_t quotient;        /* what the division by multiplication leaves in edx
                               * before it corrects the sign */
} Fo2RecordGrowth;

Fo2RecordGrowth fo2_record_vector_growth(uint32_t begin, uint32_t end);

#endif
