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

static void check_pairs(void)
{
    /* A -- B -- C. The two links in B's list live on opposite sides
     * of their respective pairs. The pool already holds a spare. */
    typedef struct {
        uint32_t head;
        Fo2SweepProxy a, b, c;
        Fo2SweepPair ab, bc, spare;
    } Scene;
    enum {
        A = offsetof(Scene, a), B = offsetof(Scene, b), C = offsetof(Scene, c),
        AB = offsetof(Scene, ab), BC = offsetof(Scene, bc), SPARE = offsetof(Scene, spare),
        AB0 = offsetof(Scene, ab.links[0]), AB1 = offsetof(Scene, ab.links[1]),
        BC0 = offsetof(Scene, bc.links[0]), BC1 = offsetof(Scene, bc.links[1])
    };
    Scene scene = {
        .head = SPARE,
        .a = {.first_pair = AB0, .pair_count = 1},
        .b = {.first_pair = AB1, .pair_count = 2},
        .c = {.first_pair = BC1, .pair_count = 1},
        .ab.links = {{B, 0, 0}, {A | 1, BC0, 0}},
        .bc.links = {{C, 0, AB1}, {B | 1, 0, 0}},
    };
    Fo2PairStorage storage = {(unsigned char *)&scene, &scene.head};
    assert(!fo2_sweep_remove_pair(storage, A, C).pair && scene.head == SPARE);
    Scene full = scene;
    Fo2PairRemoval removed = fo2_sweep_remove_pair(storage, B, A);
    assert(removed.pair == AB && removed.other == B && removed.opposite_has_next);
    assert(scene.a.first_pair == 0 && scene.a.pair_count == 0);
    assert(scene.b.first_pair == BC0 && scene.b.pair_count == 1 && scene.bc.links[0].prev == 0);
    assert(scene.head == AB && scene.ab.next_free == SPARE);
    assert(!fo2_sweep_remove_pair(storage, B, A).pair);
    assert(fo2_sweep_remove_pair(storage, C, B).pair == BC);
    assert(scene.head == BC && scene.bc.next_free == AB);
    assert(scene.b.first_pair == 0 && scene.c.first_pair == 0);

    scene = full;
    fo2_sweep_clear_pairs(storage, B);
    assert(!scene.a.first_pair && !scene.b.first_pair && !scene.c.first_pair);
    assert(!scene.a.pair_count && !scene.b.pair_count && !scene.c.pair_count);
    assert(scene.head == BC && scene.bc.next_free == AB && scene.ab.next_free == SPARE);
}

int main(void)
{
    check_bounds();
    check_pairs();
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
