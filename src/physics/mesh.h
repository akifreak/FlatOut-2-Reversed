#ifndef FO2_PHYSICS_MESH_H
#define FO2_PHYSICS_MESH_H

#include <stdbool.h>
#include <stdint.h>

/* Intermediate values that the original leaves in its stack frame. */
typedef struct {
    float direction[2];
    float length;
    float triangle[2];
    float box_max_corner[2];
    float box_projection_min;
    float box_projection_max;
    float depth;
    uint32_t status;
    bool tested, eax_from_projection;
} Fo2MeshEdgeAxis;

typedef struct {
    float triangle_min[3], triangle_max[3];
    float bounds_depth, box_span_depth;
    float normal[3], normal_length, plane_projection, box_projection_min;
    float plane_depth, plane_margin;
    bool plane_margin_stored;
    Fo2MeshEdgeAxis edge[3][3];
} Fo2MeshDepthTerms;

double fo2_triangle_box_depth(const float a[3], const float b[3], const float c[3],
                             const float lower[3], const float upper[3], uint32_t edge_mask,
                             float edge_epsilon, Fo2MeshDepthTerms *terms);

typedef struct {
    float position[3];
    uint32_t padding;
} Fo2MeshClipVertex;

/* Two banks of 16 vertices and outcodes. An intersection replaces just XYZ;
 * a surviving vertex also copies the padding from its input slot. */
typedef struct {
    Fo2MeshClipVertex *vertex[2];
    uint32_t *outcode[2];
} Fo2MeshClipBuffers;

typedef struct {
    unsigned input_count, output_count, outcode, last_masked_code;
    bool crossed, last_crossed;
    float intersection[3];
} Fo2MeshClipPass;

typedef enum {
    FO2_MESH_PLANE_REJECT, FO2_MESH_OUTCODE_REJECT, FO2_MESH_EMPTY,
    FO2_MESH_MOVING_AWAY, FO2_MESH_CONTACT
} Fo2MeshContactResult;

typedef struct {
    float local_triangle[3][3];
    float support_corner[3], normal[3], original_edge[2], original_normal[3];
    unsigned initial_outcode, last_outcode, clipped_count, clipped_outcode;
    Fo2MeshClipPass passes[6];
    float point_local[3], point_world[3], offset[3], velocity[3], unit_normal[3];
} Fo2MeshContactTerms;

Fo2MeshContactResult fo2_mesh_box_contact(const float triangle[3][4],
                                         const float world_to_box[16],
                                         const float box_to_world[16],
                                         const float half[3], const float center[3],
                                         const float velocity[3], const float spin[3],
                                         Fo2MeshClipBuffers *buffers, Fo2MeshContactTerms *terms);

/* One contact record of the mesh collision (0x38 bytes). */
typedef struct {
    float position[3], normal[3], velocity[3], local_position[3], depth;
    uint32_t tag;
} Fo2MeshContact;

/* Two unit vectors perpendicular to a unit direction: the lifted 0x005B1940. */
typedef void (*Fo2MeshPlaneBasis)(void *context, const float direction[3],
                                  float first[3], float second[3]);

/* Values the original leaves in its frame and registers (see NOTES.md). */
typedef struct {
    unsigned deepest;
    float deepest_depth, centroid_yz[2];
    bool reduced;
    float direction[3], scratch, basis[2][3];
    float min_p, max_p, min_q;
    unsigned extreme[4], list[5], list_count;
} Fo2MeshReduceTerms;

/* 0x0056F7D0: keep the deepest contact and the extremes along two axes
 * perpendicular to the mean normal (limit >= 5), or only the deepest. */
unsigned fo2_mesh_reduce_contacts(const Fo2MeshContact *contacts, Fo2MeshContact *out,
                                  uint32_t limit, uint32_t count, float epsilon,
                                  Fo2MeshPlaneBasis plane_basis, void *context,
                                  Fo2MeshReduceTerms *terms);

#endif
