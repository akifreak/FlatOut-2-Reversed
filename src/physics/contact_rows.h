#ifndef FO2_PHYSICS_CONTACT_ROWS_H
#define FO2_PHYSICS_CONTACT_ROWS_H

#include "physics/constraints.h"
#include "physics/mesh.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The contact joint's methods are in the table at 0x0067BC0C: 0x0056F2B0 says
 * how many rows the joint has (3 with friction, else 1), 0x00565220 initialises
 * it and 0x0056F2D0 fills the rows. This is the last one. The constraint
 * builder (0x00572FB0) calls it with the joint in ecx and the block of eleven
 * words (the solver's `info`) on the stack. */

/* What the rows read of a body: the position (+0x30), the linear velocity
 * (+0xD0) and the angular velocity (+0xE0). */
typedef struct {
    float position[3], velocity[3], spin[3];
} Fo2ContactRowBody;

enum {
    FO2_CONTACT_FRICTION = 1,  /* flags bit 0: two friction rows after the normal row */
    FO2_CONTACT_BOUNCE = 2,    /* bit 1: bounce off an approach faster than 0.05 */
    FO2_CONTACT_SOFT = 8       /* bit 3: softness 1e-5 on the normal row */
};

typedef struct {
    uint32_t flags;      /* the byte at +8 of the joint */
    float bounce;        /* +0x3C: scales the approach speed into a target */
    float friction;      /* +0x40: the bound of both friction rows */
} Fo2ContactRowJoint;

/* The block the builder passes: fps and erp are read; the rows, the right-hand
 * side, the softness and the bounds are written. The linear half of a row is
 * the row's first four words, the angular half the next four. The friction
 * indices of rows 1 and 2 are cleared. */
typedef struct {
    Fo2JointRows rows;
    uint32_t *findex;
} Fo2ContactRowSet;

/* The offsets of the contact from each body, which the original leaves in its
 * frame. */
typedef struct {
    float offset_a[3], offset_b[3];
} Fo2ContactRowTerms;

/* 0x0056F2D0: row 0 pushes the bodies apart along the contact normal. Its
 * target is the depth (clamped to 0..0.5) times erp times fps, or, with the
 * bounce bit set and an approach speed beyond 0.05, the bounced speed if that
 * is larger. Its bounds are 0 and infinity. With the friction bit, `basis`
 * (the lifted 0x005B1940) supplies two tangents of the normal for rows 1 and 2,
 * bounded by -friction and +friction. Without a second body (b == NULL)
 * only the first side of every row is written. */
void fo2_contact_rows(const Fo2ContactRowJoint *joint, const Fo2ContactRowBody *a,
                      const Fo2ContactRowBody *b, const Fo2MeshContact *contact,
                      Fo2ContactRowSet *set, Fo2MeshPlaneBasis basis, void *context,
                      Fo2ContactRowTerms *terms);

#ifdef __cplusplus
}
#endif

#endif
