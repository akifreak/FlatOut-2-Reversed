#ifndef FO2_PHYSICS_OVERLAP_H
#define FO2_PHYSICS_OVERLAP_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* The separating-axis test can stop at any face or edge pair. Keep the
 * last projection on each axis and the radius that decided the result. */
typedef struct {
    float magnitude[3][3], delta[3], distance[3], radius;
    int tested;
} Fo2BoxProjections;

bool fo2_test_box_axes(const float a[6], const float b[6], const float relative[16],
                       Fo2BoxProjections *projections);

/* Bounds hold a local center followed by nonnegative half extents (XYZ).
 * Transforms are rigid, row-major, with translation at indices 12..14.
 * Touching boxes count as overlapping. */
bool fo2_oriented_boxes_overlap(const float a[6], const float transform_a[16],
                                const float b[6], const float transform_b[16]);

/* Values the cell box test leaves in its stack frame. */
typedef struct {
    float twice_center[3]; /* first + last corner, in metres */
    float size[3];         /* last - first corner */
    float offset[3];       /* the frame's position minus twice_center */
    float rotated[3];      /* offset turned by the frame's rotation */
    float reach[3];        /* size turned by the second matrix, plus its translation */
    float margin[3];       /* reach - |rotated|; the test needs all three >= 0 */
} Fo2CellBoxAxes;

/* 0x00562BB0: the face axes of a separating-axis test between the box of
 * grid cells first..last (cell_size wide, corners at first and last) and an
 * oriented box. The callers pass the box's rotation with its doubled center
 * as translation, and the absolute values of that rotation with the doubled
 * half extents as translation, so both sides are doubled. Fails when any
 * margin is negative; NaN passes. */
bool fo2_cell_box_within_axes(const int32_t first[3], const int32_t last[3], const float cell_size[3],
                              const float frame[16], const float reach_frame[16],
                              Fo2CellBoxAxes *axes);

#ifdef __cplusplus
}
#endif

#endif
