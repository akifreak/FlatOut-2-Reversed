#ifndef FO2_PHYSICS_RAY_H
#define FO2_PHYSICS_RAY_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Values the game leaves in its stack frame and registers. */
typedef struct {
    float half_size[3];   /* the box's half extents */
    float offset[3];      /* the ray's origin relative to the box's center */
    float twice_center_x; /* the box's x center, doubled */
    float center_y, center_z;
    float last;           /* the last |offset| tested, or the z slab's entry distance */
    float distance;       /* the entry distance into the box so far */
    int inside;           /* 1 while the origin lay within every slab tested */
    int y_slab;           /* 1 when the y slab decided the entry distance */
    int z_tested;         /* 1 when the origin lay outside the z slab */
} Fo2RayBoxTerms;

/* 0x0056AAD0: does a ray hit the box around the grid cells first..last,
 * widened by one cell on every side? The grid's cells are cell_size wide.
 * inverse_abs_direction holds 1 / |direction| per axis. Only the direction
 * matters, not the length: the ray has no end. An origin inside the box
 * counts as a hit. */
bool fo2_ray_hits_cell_box(const int32_t first[3], const int32_t last[3], const float cell_size[3],
                           const float origin[3], const float direction[3],
                           const float inverse_abs_direction[3], Fo2RayBoxTerms *terms);

#ifdef __cplusplus
}
#endif

#endif
