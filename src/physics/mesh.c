#include "physics/mesh.h"

#include <math.h>
#include <string.h>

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

static void triangle_normal(float normal[3], float ac_xy[2],
                            const float a[3], const float b[3], const float c[3])
{
    const double abx = (double)b[0] - a[0], aby = (double)b[1] - a[1], abz = (double)b[2] - a[2];
    const float acx = ac_xy[0] = (float)((double)c[0] - a[0]);
    const float acy = ac_xy[1] = (float)((double)c[1] - a[1]);
    const double acz = (double)c[2] - a[2];
    normal[0] = (float)(acz*aby - acy*abz);
    normal[1] = (float)(acx*abz - acz*abx);
    normal[2] = (float)(acy*abx - acx*aby);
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
    }
    triangle_normal(t.normal, ac, a, b, c);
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

static void transform_point(float dst[3], const float p[3], const float matrix[16])
{
    for (unsigned i = 0; i < 3; ++i)
        dst[i] = (float)((((double)p[0] * matrix[i] + (double)p[1] * matrix[4+i]) +
                         (double)p[2] * matrix[8+i]) + matrix[12+i]);
}

static unsigned box_outcode(const float p[3], const float half[3])
{
    unsigned code = 0;
    for (unsigned i = 0; i < 3; ++i) {
        if (p[i] > half[i])
            code |= 1u << i;
        else if (p[i] < -half[i])
            code |= 8u << i;
    }
    return code;
}

static void clip_box_face(Fo2MeshClipPass *pass, const Fo2MeshClipBuffers *buffers,
                          unsigned input, unsigned side, unsigned count, const float half[3])
{
    const unsigned axis = side % 3, mask = 1u << side;
    const float boundary = side < 3 ? half[axis] : -half[axis];
    const Fo2MeshClipVertex *src = buffers->vertex[input];
    Fo2MeshClipVertex *dst = buffers->vertex[1-input];
    const uint32_t *codes = buffers->outcode[input];
    uint32_t *out = buffers->outcode[1-input];
    pass->input_count = count;
    unsigned size = 0, combined = 0;
    for (unsigned i = 0; i < count; ++i) {
        const unsigned j = (i + 1) % count;
        const bool from_outside = (codes[i] & mask) != 0, to_outside = (codes[j] & mask) != 0;
        pass->last_masked_code = codes[i] & mask;
        pass->last_crossed = from_outside != to_outside;
        if (from_outside != to_outside) {
            const float *from = src[i].position, *to = src[j].position;
            const double fraction = ((double)boundary - from[axis]) / ((double)to[axis] - from[axis]);
            for (unsigned k = 0; k < 3; ++k)
                pass->intersection[k] = dst[size].position[k] =
                    (float)(((double)to[k] - from[k])*fraction + from[k]);
            pass->crossed = true;
            out[size] = 0x40u | box_outcode(dst[size].position, half);
            combined |= out[size++];
        }
        if (!to_outside) {
            dst[size] = src[j];
            out[size++] = codes[j];
            combined |= codes[j];
        }
    }
    pass->outcode = combined;
    pass->output_count = size;
}

static void polygon_average(float point[3], const Fo2MeshClipVertex *polygon, unsigned count)
{
    double x = 0.0;
    float y = 0.0f, z = 0.0f;
    /* The unrolled four-point sum spills each component at different points. */
    const unsigned grouped = count & ~3u;
    for (unsigned i = 0; i < grouped; i += 4) {
        x = (float)((x + polygon[i].position[0]) + polygon[i+1].position[0]);
        x = (float)(x + polygon[i+2].position[0]);
        x += polygon[i+3].position[0];
        const double y01 = ((double)y + polygon[i].position[1]) + polygon[i+1].position[1];
        y = (float)(y01 + polygon[i+2].position[1]);
        y = (float)((double)y + polygon[i+3].position[1]);
        z = (float)((double)z + polygon[i].position[2]);
        z = (float)(((double)z + polygon[i+1].position[2]) + polygon[i+2].position[2]);
        z = (float)((double)z + polygon[i+3].position[2]);
    }
    for (unsigned i = grouped; i < count; ++i) {
        x += polygon[i].position[0];
        y = (float)((double)y + polygon[i].position[1]);
        z = (float)((double)z + polygon[i].position[2]);
    }
    const double inverse = 1.0 / count;
    point[0] = (float)(x*inverse);
    point[1] = (float)(y*inverse);
    point[2] = (float)(z*inverse);
}

/* 0x00571080: clip a triangle in the box's frame, then form one contact at
 * the average of the surviving vertices if the body is moving into the face. */
Fo2MeshContactResult fo2_mesh_box_contact(const float triangle[3][4],
                                         const float world_to_box[16],
                                         const float box_to_world[16],
                                         const float half[3], const float center[3],
                                         const float velocity[3], const float spin[3],
                                         Fo2MeshClipBuffers *buffers, Fo2MeshContactTerms *terms)
{
    *terms = (Fo2MeshContactTerms){0};
    Fo2MeshClipVertex *box = buffers->vertex[0];
    for (unsigned i = 0; i < 3; ++i) {
        transform_point(box[i].position, triangle[i], world_to_box);
        for (unsigned j = 0; j < 3; ++j)
            terms->local_triangle[i][j] = box[i].position[j];
    }

    float ac[2];
    triangle_normal(terms->normal, ac, box[0].position, box[1].position, box[2].position);
    for (unsigned i = 0; i < 3; ++i)
        terms->support_corner[i] = signbit(terms->normal[i]) ? -half[i] : half[i];
    const double plane = dot(box[0].position, terms->normal);
    const double radius = dot(terms->support_corner, terms->normal);
    if (-radius > plane || radius < plane)
        return FO2_MESH_PLANE_REJECT;

    unsigned outside = 0, common = 0x3f;
    for (unsigned i = 0; i < 3; ++i) {
        const unsigned code = buffers->outcode[0][i] = box_outcode(box[i].position, half);
        outside |= code;
        common &= code;
    }
    terms->initial_outcode = outside;
    terms->last_outcode = buffers->outcode[0][2];
    if (common)
        return FO2_MESH_OUTCODE_REJECT;

    unsigned input = 0, count = 3;
    for (unsigned side = 0; side < 6; ++side) {
        if (outside & (1u << side)) {
            Fo2MeshClipPass *pass = &terms->passes[side];
            clip_box_face(pass, buffers, input, side, count, half);
            count = pass->output_count;
            outside = pass->outcode;
            input = 1-input;
        }
    }
    terms->clipped_count = count;
    terms->clipped_outcode = outside;
    if (!count)
        return FO2_MESH_EMPTY;

    triangle_normal(terms->original_normal, terms->original_edge, triangle[0], triangle[1], triangle[2]);
    polygon_average(terms->point_local, buffers->vertex[input], count);
    transform_point(terms->point_world, terms->point_local, box_to_world);
    for (unsigned i = 0; i < 3; ++i)
        terms->offset[i] = (float)((double)terms->point_world[i] - center[i]);
    for (unsigned i = 0; i < 3; ++i) {
        const unsigned j = (i + 1) % 3, k = (i + 2) % 3;
        terms->velocity[i] = (float)(((double)spin[j] * terms->offset[k] -
                                      (double)spin[k] * terms->offset[j]) + velocity[i]);
    }
    if (dot(terms->velocity, terms->original_normal) >= 0.0)
        return FO2_MESH_MOVING_AWAY;

    const double inverse = 1.0 / sqrt(dot(terms->original_normal, terms->original_normal));
    for (unsigned i = 0; i < 3; ++i)
        terms->unit_normal[i] = (float)((double)terms->original_normal[i] * inverse);
    return FO2_MESH_CONTACT;
}

typedef struct {
    float min_p, max_p, min_q;
    double max_q;
    unsigned index[4];
    float scratch;
} MeshExtremes;

/* The three products are summed in an order that depends on where the
 * original unrolled the contact. */
static double ordered_dot(const float a[3], const float b[3], const unsigned order[3])
{
    return ((double)a[order[0]] * b[order[0]] + (double)a[order[1]] * b[order[1]]) +
           (double)a[order[2]] * b[order[2]];
}

static void visit_contact(MeshExtremes *e, float basis[2][3], const Fo2MeshContact *contact,
                          unsigned index, const unsigned order[3])
{
    const double p = ordered_dot(basis[0], contact->position, order);
    const float q = e->scratch = (float)ordered_dot(basis[1], contact->position, order);
    /* The first comparison sees the unrounded sum; JP skips it for NaN. */
    if (p < e->min_p) {
        e->min_p = (float)p;
        e->index[0] = index;
    } else if (p > e->max_p) {
        e->max_p = (float)p;
        e->index[1] = index;
    }
    if (q < e->min_q) {
        e->min_q = q;
        e->index[2] = index;
    } else if (q > e->max_q) {
        e->max_q = q;
        e->index[3] = index;
    }
}

/* 0x0056F7D0: reduce a contact list to at most five. The deepest contact
 * always stays. With limit >= 5 the contacts with the least and greatest
 * coordinate along two axes perpendicular to the mean normal stay too. The
 * lift unrolls both scans by four, so the products below are summed in the
 * order of each unrolled slot. */
unsigned fo2_mesh_reduce_contacts(const Fo2MeshContact *contacts, Fo2MeshContact *out,
                                  uint32_t limit, uint32_t count, float epsilon,
                                  Fo2MeshPlaneBasis plane_basis, void *context,
                                  Fo2MeshReduceTerms *terms)
{
    static const unsigned yzx[3] = {1, 2, 0}, xyz[3] = {0, 1, 2}, zxy[3] = {2, 0, 1},
                          xzy[3] = {0, 2, 1};
    *terms = (Fo2MeshReduceTerms){0};

    /* Mean normal: x stays in an x87 register, so it is never rounded. */
    double x = 0.0;
    float y = 0.0f, z = 0.0f, best = -1.0f;
    unsigned deepest = 0, i = 0;
#define ACCUMULATE(k) do { \
        const Fo2MeshContact *c_ = &contacts[(k)]; \
        x += c_->normal[0]; \
        y = (float)((double)y + c_->normal[1]); \
        z = (float)((double)z + c_->normal[2]); \
        if (c_->depth > best) { best = c_->depth; deepest = (k); } \
    } while (0)
    if ((int32_t)count >= 4) {
        do {
            ACCUMULATE(i);
            ACCUMULATE(i + 1);
            ACCUMULATE(i + 2);
            ACCUMULATE(i + 3);
            i += 4;
        } while (i < count - 3);
    }
    for (; i < count; ++i)
        ACCUMULATE(i);
#undef ACCUMULATE
    terms->deepest = deepest;
    terms->deepest_depth = best;
    terms->centroid_yz[0] = y;
    terms->centroid_yz[1] = z;
    if (limit < 5) {
        out[0] = contacts[deepest];
        return 1;
    }
    terms->reduced = true;

    double length_squared = ((double)y * y + (double)z * z) + x * x;
    if (length_squared <= epsilon) {
        x = contacts[deepest].normal[0];
        y = contacts[deepest].normal[1];
        z = contacts[deepest].normal[2];
        length_squared = ((double)y * y + (double)z * z) + x * x;
    }
    const double inverse = 1.0 / sqrt(length_squared);
    const float inverse_float = terms->scratch = (float)inverse;
    terms->direction[0] = (float)(inverse * x);
    terms->direction[1] = (float)((double)y * inverse_float);
    terms->direction[2] = (float)((double)z * inverse_float);
    plane_basis(context, terms->direction, terms->basis[0], terms->basis[1]);

    MeshExtremes e = {0};
    const float *first = contacts[0].position;
    e.min_p = e.max_p = (float)ordered_dot(terms->basis[0], first, yzx);
    const double q0 = ordered_dot(terms->basis[1], first, yzx);
    e.min_q = (float)q0;
    e.max_q = q0;
    e.scratch = terms->scratch;
    unsigned next = 1;
    if ((int32_t)(count - 1) >= 4) {
        do {
            visit_contact(&e, terms->basis, &contacts[next], next, yzx);
            visit_contact(&e, terms->basis, &contacts[next + 1], next + 1, xyz);
            visit_contact(&e, terms->basis, &contacts[next + 2], next + 2, xyz);
            visit_contact(&e, terms->basis, &contacts[next + 3], next + 3, zxy);
            next += 4;
        } while (next < count - 3);
    }
    for (; next < count; ++next)
        visit_contact(&e, terms->basis, &contacts[next], next, xzy);
    terms->scratch = e.scratch;
    terms->min_p = e.min_p;
    terms->max_p = e.max_p;
    terms->min_q = e.min_q;
    memcpy(terms->extreme, e.index, sizeof e.index);

    /* The deepest contact first, then each extreme not listed yet. */
    unsigned size = 0;
    terms->list[size++] = deepest;
    for (unsigned k = 0; k < 4; ++k) {
        unsigned seen = 0;
        while (seen < size && terms->list[seen] != e.index[k])
            ++seen;
        if (seen == size && e.index[k] != 0xffffffffu)
            terms->list[size++] = e.index[k];
    }
    terms->list_count = size;
    for (unsigned k = 0; k < size; ++k)
        out[k] = contacts[terms->list[k]];
    return size;
}
