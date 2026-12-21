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

#endif
