#include "physics/sweep.h"

#include <math.h>
#include <stddef.h>

static float transform_component(const float m[16], const float point[3], int col)
{
    return (float)((double)point[0] * m[col] + (double)point[1] * m[4 + col] +
                   (double)point[2] * m[8 + col] + m[12 + col]);
}

/* 0x0056D6D0. Transform the center and project the three half axes onto
 * each world axis. Each contribution to the half size is rounded first. */
Fo2ProjectedAxes fo2_transform_bounds(float out[6], const float transform[16],
                                      const float center[3], const float half_size[3])
{
    /* Support transforming the box in place, including the half sizes. */
    const float point[3] = {center[0], center[1], center[2]};
    const float size[3] = {half_size[0], half_size[1], half_size[2]};
    Fo2ProjectedAxes axes;
    for (int i = 0; i < 3; ++i) {
        out[i] = transform_component(transform, point, i);
        axes.x[i] = fabsf(size[0] * transform[i]);
        axes.y[i] = fabsf(size[1] * transform[4 + i]);
        axes.z[i] = fabsf(size[2] * transform[8 + i]);
        out[3 + i] = (float)((double)axes.z[i] + axes.y[i] + axes.x[i]);
    }
    return axes;
}

/* 0x0056E210. Spacing is a float constant multiplied in double precision.
 * Only the lookup parameters are rounded to float before reuse. */
void fo2_sweep_reset_markers(Fo2Sweep *grid, float half_span)
{
    fo2_sweep_reset_rounded(grid, half_span, nearbyint);
}

void fo2_sweep_reset_rounded(Fo2Sweep *grid, float half_span, Fo2SweepRound round_value)
{
    const double spacing = (double)half_span * (2.0f / 63.0f);
    int32_t positions[64];
    for (int i = 0; i < 64; ++i)
        positions[i] = (int32_t)round_value((i * spacing - half_span) * 1024.0);
    for (int axis = 0; axis < 2; ++axis) {
        grid->offset[axis] = (float)(half_span + 0.5 * spacing);
        grid->inverse_spacing[axis] = (float)(1.0 / spacing);
        Fo2SweepNode *markers = grid->markers[axis];
        grid->head[axis] = markers;
        for (int i = 0; i < 64; ++i) {
            markers[i] = (Fo2SweepNode){
                .position = positions[i],
                .prev = i ? &markers[i - 1] : NULL,
                .next = i < 63 ? &markers[i + 1] : NULL,
            };
        }
    }
}

/* 0x0056E180. Start with an identity transform and a half span of 768. */
void fo2_sweep_init(Fo2Sweep *grid)
{
    fo2_sweep_init_rounded(grid, nearbyint);
}

void fo2_sweep_init_rounded(Fo2Sweep *grid, Fo2SweepRound round_value)
{
    *grid = (Fo2Sweep){
        .transform = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1},
        .pair_size = 28, .pair_capacity = 2048, .unknown_86c = 1,
    };
    fo2_sweep_reset_rounded(grid, 768, round_value);
}

/* 0x0056E4E0. The marker is only an initial guess for a list traversal. */
Fo2SweepNode *fo2_sweep_marker(Fo2Sweep *grid, int axis, int32_t position)
{
    Fo2MarkerIndex marker = fo2_sweep_marker_index(position, grid->offset[axis],
                                                  grid->inverse_spacing[axis], nearbyint);
    return &grid->markers[axis][marker.index];
}

Fo2MarkerIndex fo2_sweep_marker_index(int32_t position, float offset, float inverse_spacing,
                                      Fo2SweepRound round_value)
{
    const int64_t rounded = (int64_t)round_value((position / 1024.0 + offset) * inverse_spacing);
    /* The game tests the low 32 bits of the stored integer. */
    const int32_t index = (int32_t)rounded;
    return (Fo2MarkerIndex){rounded, index < 0 ? 0 : index > 63 ? 63 : (uint32_t)index};
}

typedef Fo2SweepNode *SweepLink;

static Fo2SweepNode *sweep_node(SweepLink link)
{
    return link;
}

static bool sweep_candidate(SweepLink link, Fo2SweepBox *box)
{
    if (!link->upper || !link->box)
        return false;
    *box = *link->box;
    return true;
}

#include "physics/sweep_list.inc"

Fo2SweepNode *fo2_sweep_find(Fo2Sweep *grid, int axis, Fo2SweepNode *hint, int32_t position)
{
    return sweep_find(grid->head[axis], hint, position).node;
}

void fo2_sweep_insert(Fo2Sweep *grid, int axis, Fo2SweepNode *hint, Fo2SweepNode *node)
{
    sweep_insert(&grid->head[axis], hint, node);
}

void fo2_sweep_remove(Fo2Sweep *grid, int axis, Fo2SweepNode *node)
{
    sweep_remove(&grid->head[axis], node);
}

/* 0x0056E2F0. Extend the search by 16 world units on the right.
 * Do the fixed-point arithmetic modulo 2^32, like the original. */
Fo2SweepRegion fo2_sweep_region(const float transform[16], const float point[3], float radius,
                                Fo2SweepRound round_value)
{
    Fo2SweepRegion region;
    for (int i = 0; i < 3; ++i) {
        region.point[i] = transform_component(transform, point, i);
        region.center[i] = (int32_t)(int64_t)round_value(region.point[i] * 1024.0);
    }
    region.extent = (int32_t)(int64_t)round_value(radius * 1024.0);
    region.start = (int32_t)((uint32_t)region.center[0] - region.extent);
    region.end = (int32_t)((uint32_t)region.center[0] + region.extent + 0x4000);
    return region;
}

bool fo2_sweep_overlaps(const Fo2SweepRegion *region, const Fo2SweepBox *box)
{
    for (int i = 0; i < 3; ++i) {
        const uint32_t delta = (uint32_t)region->center[i] - box->center[i];
        const uint32_t distance = (int32_t)delta < 0 ? 0u - delta : delta;
        if ((int32_t)(distance - box->half_size[i] - region->extent) >= 0)
            return false;
    }
    return true;
}

uint32_t fo2_sweep_query(Fo2Sweep *grid, uint32_t *handles, uint32_t capacity,
                         const float point[3], float radius)
{
    if (!capacity)
        return 0;
    Fo2SweepRegion region = fo2_sweep_region(grid->transform, point, radius, nearbyint);
    Fo2SweepNode *marker = fo2_sweep_marker(grid, 0, region.start);
    Fo2SweepNode *node = fo2_sweep_find(grid, 0, marker, region.start);
    return sweep_collect(node, &region, handles, capacity).count;
}
