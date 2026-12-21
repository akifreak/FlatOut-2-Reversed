#ifndef FO2_PHYSICS_MESH_COLLIDE_H
#define FO2_PHYSICS_MESH_COLLIDE_H

#include <stdbool.h>
#include <stdint.h>

#include "physics/triangles.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The arguments of 0x00570040 (the first, at ebp + 8, is never read). Every
 * address is a guest address, resolved against `base`.
 *
 * grid (a collision mesh):
 *   +0x00 float[3]   cells per unit of length, per axis
 *   +0x0C float[3]   length of one unit of a packed vertex coordinate
 *   +0x18 int32[3]   first cell of the grid, +0x24 int32[3] last cell
 *   +0x34 root of the tree of cells, +0x38 packed triangle bytes and
 *   +0x3C base of the vertex table (both for 0x0056D3D0)
 * body: a rigid body. The matrix at +0x00 (rows of 16 bytes, translation at
 *   +0x30) is the box's transform. +0xBC points to a shape whose local center
 *   is at +0x08 and whose half extents are at +0x14 (floats).
 * contacts: where the contact records of 0x38 bytes go.
 * table: records of 20 bytes per triangle tag; bit 0 of the byte at +0x0C
 *   says whether triangles with that tag are tested at all.
 * limit: the most contacts 0x0056F7D0 keeps when there are more than three.
 * depth_from_box: passed on to 0x00571080, which then takes the depth from
 *   the triangle-box test (0x00570910) instead of the point's coordinates. */
typedef struct {
    uint32_t grid, body, contacts, table, limit, depth_from_box;
} Fo2MeshQuery;

enum {
    FO2_MESH_QUERY_STACK = 46,       /* pending subtrees */
    FO2_MESH_QUERY_LEAVES = 256,     /* leaves one query collects */
    FO2_MESH_QUERY_TRIANGLES = 0x100, /* triangles unpacked from them */
    FO2_MESH_QUERY_CONTACTS = 32,    /* contacts before the loop stops */
    FO2_MESH_CONTACT_BYTES = 0x38
};

/* What the callees read and write. The original keeps these in its frame; the
 * callees take their addresses, so a caller places this structure in guest
 * memory. The members the original leaves unwritten stay as they were. */
typedef struct {
    float bounds[6];        /* the shape's world bounds: center, half extents */
    int32_t low[3], high[3]; /* the cells of the range being tested */
    float cell_size[4];     /* half a unit of vertex coordinates, per axis, and 0 */
    float frame[16];        /* the box's axes, its center as translation */
    float reach[16];        /* their absolute values, the half extents as translation */
    float box_to_world[16], world_to_box[16];
    float half[4];          /* the half extents and 1 */
    float triangle[3][4];   /* the vertices, in world units */
    uint32_t leaves[FO2_MESH_QUERY_LEAVES + 1][2]; /* one spare, a copy of the last */
    Fo2Triangle triangles[FO2_MESH_QUERY_TRIANGLES + 16];
    unsigned char kept[FO2_MESH_QUERY_CONTACTS * FO2_MESH_CONTACT_BYTES];
} Fo2MeshQueryFrame;

/* The callees. Each hook gets the frame; the guest addresses of its members
 * are the frame's address plus the members' offsets. */
typedef struct {
    void *context;
    /* 0x0056D6D0: bounds of the shape moved by the body's transform. */
    void (*transform_bounds)(void *context, Fo2MeshQueryFrame *frame, uint32_t transform,
                             uint32_t center, uint32_t half);
    /* 0x00562BB0: the cells low..high against the box (frame, reach). */
    bool (*cell_box_within_axes)(void *context, Fo2MeshQueryFrame *frame);
    /* 0x0056D3D0: unpack the first `count` leaves into frame->triangles. */
    uint32_t (*unpack_triangles)(void *context, Fo2MeshQueryFrame *frame, uint32_t grid,
                                 uint32_t count);
    /* 0x00571080: the contact of frame->triangle with the box, written to
     * `out`. Returns the number of contacts written (0 or 1). */
    uint32_t (*triangle_contact)(void *context, Fo2MeshQueryFrame *frame, const Fo2MeshQuery *query,
                                 const Fo2Triangle *record, uint32_t out);
    /* 0x0056F7D0: choose among `count` contacts at `contacts` the ones to keep.
     * Writes them to frame->kept and returns how many. */
    uint32_t (*reduce_contacts)(void *context, Fo2MeshQueryFrame *frame, uint32_t contacts,
                                uint32_t limit, uint32_t count);
} Fo2MeshQueryHooks;

typedef struct {
    uint32_t count;       /* the contacts now at query->contacts, or 0 */
    uint32_t contacts_end; /* where the next record would go (the argument slot is updated to it) */
} Fo2MeshQueryResult;

/* 0x00570040: the contacts between a rigid box and the triangles of a
 * collision mesh. The box's bounds give a range of cells. A tree of those
 * cells (nodes of 8 bytes) is searched for the leaves that touch the box; the
 * triangles of those are unpacked and each enabled one makes at most one
 * contact, until 32 are found. More than three are reduced by 0x0056F7D0. */
Fo2MeshQueryResult fo2_mesh_query(unsigned char *base, const Fo2MeshQuery *query,
                                  Fo2MeshQueryFrame *frame, const Fo2MeshQueryHooks *hooks);

#ifdef __cplusplus
}
#endif

#endif
