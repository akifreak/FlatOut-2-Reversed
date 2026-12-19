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
void fo2_transform_bounds(float out[6], const float transform[16],
                          const float center[3], const float half_size[3])
{
    /* Support transforming the box in place, including the half sizes. */
    const float point[3] = {center[0], center[1], center[2]};
    const float size[3] = {half_size[0], half_size[1], half_size[2]};
    for (int i = 0; i < 3; ++i) {
        out[i] = transform_component(transform, point, i);
        const float x = fabsf(size[0] * transform[i]);
        const float y = fabsf(size[1] * transform[4 + i]);
        const float z = fabsf(size[2] * transform[8 + i]);
        out[3 + i] = (float)((double)z + y + x);
    }
}

/* 0x0056E210. Spacing is a float constant multiplied in double precision.
 * Only the lookup parameters are rounded to float before reuse. */
void fo2_sweep_reset_markers(Fo2Sweep *grid, float half_span)
{
    const double spacing = (double)half_span * (2.0f / 63.0f);
    for (int axis = 0; axis < 2; ++axis) {
        grid->offset[axis] = (float)(half_span + 0.5 * spacing);
        grid->inverse_spacing[axis] = (float)(1.0 / spacing);
        Fo2SweepNode *markers = grid->markers[axis];
        grid->head[axis] = markers;
        for (int i = 0; i < 64; ++i) {
            markers[i] = (Fo2SweepNode){
                .position = (int32_t)nearbyint((i * spacing - half_span) * 1024.0),
                .prev = i ? &markers[i - 1] : NULL,
                .next = i < 63 ? &markers[i + 1] : NULL,
            };
        }
    }
}

/* 0x0056E180. Start with an identity transform and a half span of 768. */
void fo2_sweep_init(Fo2Sweep *grid)
{
    *grid = (Fo2Sweep){
        .transform = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1},
        .pair_size = 28, .pair_capacity = 2048, .unknown_86c = 1,
    };
    fo2_sweep_reset_markers(grid, 768);
}

/* 0x0056E4E0. The marker is only an initial guess for a list traversal. */
Fo2SweepNode *fo2_sweep_marker(Fo2Sweep *grid, int axis, int32_t position)
{
    const double index = nearbyint((position / 1024.0 + grid->offset[axis]) *
                                   grid->inverse_spacing[axis]);
    return &grid->markers[axis][index < 0 ? 0 : index > 63 ? 63 : (int)index];
}

/* 0x0056E480. Stop at the first node that reaches or crosses the target
 * in the chosen direction. This can be either neighbor of the insertion. */
Fo2SweepNode *fo2_sweep_find(Fo2Sweep *grid, int axis, Fo2SweepNode *hint, int32_t position)
{
    if (!grid->head[axis])
        return NULL;
    Fo2SweepNode *node = hint ? hint : grid->head[axis];
    if (node->position > position) {
        while (node->prev && node->position > position)
            node = node->prev;
    } else {
        while (node->next && node->position < position)
            node = node->next;
    }
    return node;
}

/* 0x0056EFB0. Equal coordinates insert before the existing node. */
void fo2_sweep_insert(Fo2Sweep *grid, int axis, Fo2SweepNode *hint, Fo2SweepNode *node)
{
    Fo2SweepNode *near = fo2_sweep_find(grid, axis, hint, node->position);
    if (near && near->position < node->position) {
        node->prev = near;
        node->next = near->next;
    } else {
        node->prev = near ? near->prev : NULL;
        node->next = near;
    }
    if (node->prev)
        node->prev->next = node;
    else
        grid->head[axis] = node;
    if (node->next)
        node->next->prev = node;
}

/* 0x0056F060. The endpoint must be linked into the specified axis. */
void fo2_sweep_remove(Fo2Sweep *grid, int axis, Fo2SweepNode *node)
{
    if (node->prev)
        node->prev->next = node->next;
    else
        grid->head[axis] = node->next;
    if (node->next)
        node->next->prev = node->prev;
    node->prev = node->next = NULL;
}

/* 0x0056E2F0. Only the upper endpoint of each X interval is a candidate.
 * The original extends its search by 0x4000 (16 world units) on the right. */
uint32_t fo2_sweep_query(Fo2Sweep *grid, uint32_t *handles, uint32_t capacity,
                         const float point[3], float radius)
{
    if (!capacity)
        return 0;
    int32_t center[3];
    for (int i = 0; i < 3; ++i)
        center[i] = (int32_t)nearbyint(transform_component(grid->transform, point, i) * 1024.0);
    const int32_t extent = (int32_t)nearbyint(radius * 1024.0);
    const int32_t start = center[0] - extent;
    const int32_t end = center[0] + extent + 0x4000;
    Fo2SweepNode *marker = fo2_sweep_marker(grid, 0, start);
    Fo2SweepNode *node = fo2_sweep_find(grid, 0, marker, start);
    uint32_t count = 0;
    for (; node && node->position <= end; node = node->next) {
        if (!node->upper || !node->box)
            continue;
        const Fo2SweepBox *box = node->box;
        bool overlap = true;
        for (int i = 0; i < 3; ++i) {
            const int64_t delta = (int64_t)center[i] - box->center[i];
            const int64_t reach = (int64_t)extent + box->half_size[i];
            if (delta <= -reach || delta >= reach)
                overlap = false;
        }
        if (overlap) {
            handles[count++] = box->handle;
            if (count == capacity)
                break;
        }
    }
    return count;
}
