#include "physics/sweep.h"

#include <assert.h>
#include <stddef.h>

static void check_bounds(void)
{
    const float matrix[16] = {0,2,0,0, -3,0,0,0, 0,0,-1,0, 10,20,30,1};
    float bounds[6] = {1,2,3, 4,5,6};
    fo2_transform_bounds(bounds, matrix, bounds, bounds + 3);
    assert(bounds[0] == 4 && bounds[1] == 22 && bounds[2] == 27);
    assert(bounds[3] == 15 && bounds[4] == 8 && bounds[5] == 6);
}

int main(void)
{
    check_bounds();
    Fo2Sweep grid;
    fo2_sweep_init(&grid);
    assert(fo2_sweep_marker(&grid, 1, -1000000) == &grid.markers[1][0]);
    assert(fo2_sweep_marker(&grid, 0, 1000000) == &grid.markers[0][63]);

    Fo2SweepBox a = {{0, 0, 0}, {1024, 1024, 1024}, 11};
    Fo2SweepBox b = {{1024, 0, 0}, {1024, 1024, 1024}, 22};
    Fo2SweepNode start = {.position = -1024, .box = &a};
    Fo2SweepNode end_a = {.position = 1024, .box = &a, .upper = true};
    Fo2SweepNode end_b = {.position = 2048, .box = &b, .upper = true};
    fo2_sweep_insert(&grid, 0, NULL, &start);
    fo2_sweep_insert(&grid, 0, &start, &end_a);
    fo2_sweep_insert(&grid, 0, &start, &end_b);
    assert(end_a.next == &end_b && end_b.prev == &end_a);

    const float origin[3] = {0};
    uint32_t hits[2] = {0};
    assert(fo2_sweep_query(&grid, hits, 2, origin, 0.5f) == 2);
    assert(hits[0] == 11 && hits[1] == 22);
    assert(fo2_sweep_query(&grid, hits, 1, origin, 0.5f) == 1);
    assert(fo2_sweep_query(&grid, NULL, 0, origin, 0.5f) == 0);
    grid.transform[13] = 1.5f;  /* Exact contact is excluded. */
    assert(fo2_sweep_query(&grid, hits, 2, origin, 0.5f) == 0);
    grid.transform[13] = 0;
    fo2_sweep_remove(&grid, 0, &end_a);
    assert(start.next == &end_b && end_b.prev == &start);
    assert(fo2_sweep_query(&grid, hits, 2, origin, 0.5f) == 1 && hits[0] == 22);
    return 0;
}
