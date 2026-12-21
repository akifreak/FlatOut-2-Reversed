#include "physics/mesh.h"

#include <math.h>

/* Pick the minimum and maximum the way the x87 comparisons do. In particular
 * the second operand wins ties, including between +0 and -0. */
static double lesser(double a, double b)
{
    return a < b ? a : b;
}

static double greater(double a, double b)
{
    return a > b ? a : b;
}

static double dot(const float a[3], const float b[3])
{
    return ((double)a[2] * b[2] + (double)a[1] * b[1]) + (double)a[0] * b[0];
}

static double edge_depth(double depth, const float triangle[3][2], const float box[2][2],
                         unsigned index, float epsilon, Fo2MeshEdgeAxis *edge)
{
    const unsigned next = (index + 1) % 3, opposite = (index + 2) % 3;
    const double dx = (double)triangle[index][0] - triangle[next][0];
    const float x = edge->direction[0] = (float)dx;
    const float y = edge->direction[1] = (float)((double)triangle[next][1] - triangle[index][1]);
    const double squared = dx * x + (double)y * y;
    edge->length = (float)squared;
    edge->status = squared < epsilon ? 0x100u : squared == epsilon ? 0x4000u :
                   isnan(squared) ? 0x4500u : 0;
    if (!(squared > epsilon))
        return depth;

    const unsigned sx = (unsigned)!!signbit(y), sy = (unsigned)!!signbit(x);
    const double box_min = (double)x * box[sy][1] + (double)y * box[sx][0];
    edge->box_max_corner[0] = box[1 - sx][0];
    edge->box_max_corner[1] = box[1 - sy][1];
    const float box_max = (float)((double)x * edge->box_max_corner[1] +
                                 (double)y * edge->box_max_corner[0]);
    edge->eax_from_projection = !(box_min < box_max);
    edge->box_projection_min = (float)lesser(box_min, box_max);
    const double box_hi = greater(box_min, box_max);
    const float p = edge->triangle[0] = (float)((double)y * triangle[next][0] +
                                                (double)x * triangle[next][1]);
    const float q = edge->triangle[1] = (float)((double)x * triangle[opposite][1] +
                                                (double)y * triangle[opposite][0]);
    const float gap = (float)(greater(p, q) - edge->box_projection_min);
    const double other_gap = box_hi - lesser(p, q);
    edge->box_projection_max = box_max;
    edge->length = (float)sqrt(edge->length);
    edge->depth = (float)(lesser(other_gap, gap) / edge->length);
    edge->tested = true;
    /* JNP after testing C0 and C2 takes only the ordered less-than case. */
    if (depth < edge->depth)
        edge->status = 0x100u;
    else if (depth == edge->depth)
        edge->status = 0x4000u;
    else if (isnan(depth) || isnan(edge->depth))
        edge->status = 0x4500u;
    return depth < edge->depth ? depth : edge->depth;
}

/* 0x00570910: signed minimum overlap along the box face, triangle normal
 * and edge-cross-box axes. The caller has already put the triangle in the
 * box's frame. All depths are in units of distance. */
double fo2_triangle_box_depth(const float a[3], const float b[3], const float c[3],
                             const float lower[3], const float upper[3], uint32_t edge_mask,
                             float edge_epsilon, Fo2MeshDepthTerms *terms)
{
    Fo2MeshDepthTerms t = {0};
    double ab[3];
    float ac[2];
    float box_min[3], box_max[3];
    for (unsigned i = 0; i < 3; ++i) {
        t.triangle_min[i] = (float)lesser(a[i], lesser(b[i], c[i]));
        t.triangle_max[i] = (float)greater(a[i], greater(b[i], c[i]));
        box_min[i] = (float)lesser(lower[i], upper[i]);
        box_max[i] = (float)greater(lower[i], upper[i]);
        t.box_span_depth = (float)((double)box_max[i] - t.triangle_min[i]);
        const double above_lower = (double)t.triangle_max[i] - box_min[i];
        const double overlap = lesser(above_lower, t.box_span_depth);
        if (i == 0 || !(t.bounds_depth < overlap))
            t.bounds_depth = (float)overlap;
        ab[i] = (double)b[i] - a[i];
    }

    ac[0] = (float)((double)c[0] - a[0]);
    ac[1] = (float)((double)c[1] - a[1]);
    const double acz = (double)c[2] - a[2];
    t.normal[0] = (float)(acz * ab[1] - ac[1] * ab[2]);
    t.normal[1] = (float)(ac[0] * ab[2] - acz * ab[0]);
    t.normal[2] = (float)(ac[1] * ab[0] - ac[0] * ab[1]);
    float far[3], near[3];
    for (unsigned i = 0; i < 3; ++i) {
        const bool negative = signbit(t.normal[i]);
        near[i] = negative ? upper[i] : lower[i];
        far[i] = negative ? lower[i] : upper[i];
    }
    const double lo = dot(near, t.normal);
    const float hi = (float)dot(far, t.normal);
    const float plane = t.plane_projection = (float)dot(a, t.normal);
    t.box_projection_min = (float)lesser(lo, hi);
    t.normal_length = (float)sqrt(dot(t.normal, t.normal));
    const double gap = (double)plane - t.box_projection_min;
    double normal_gap = gap;
    if (!(plane < t.box_projection_min)) {
        const double other_gap = greater(lo, hi) - plane;
        if (other_gap >= 0.0) {
            t.plane_margin_stored = true;
            t.plane_margin = (float)gap;
            normal_gap = gap < other_gap ? t.plane_margin : other_gap;
        } else {
            normal_gap = other_gap;
        }
    }
    t.plane_depth = (float)(normal_gap / t.normal_length);
    double depth = t.bounds_depth < t.plane_depth ? t.bounds_depth : t.plane_depth;

    const float *const vertex[] = {a, b, c};
    for (unsigned axis = 0; axis < 3; ++axis) {
        const unsigned u = axis == 0 ? 1 : 0, v = axis == 2 ? 1 : 2;
        const float triangle[3][2] = {{vertex[0][u], vertex[0][v]},
                                      {vertex[1][u], vertex[1][v]},
                                      {vertex[2][u], vertex[2][v]}};
        const float box[2][2] = {{lower[u], lower[v]}, {upper[u], upper[v]}};
        for (unsigned edge = 0; edge < 3; ++edge) {
            if (!(edge_mask & (1u << edge)))
                depth = edge_depth(depth, triangle, box, edge, edge_epsilon, &t.edge[axis][edge]);
        }
    }
    *terms = t;
    return depth;
}
