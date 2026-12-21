#include "physics/sweep.h"

#include <assert.h>
#include <math.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

static void check_bounds(void)
{
    const float matrix[16] = {0,2,0,0, -3,0,0,0, 0,0,-1,0, 10,20,30,1};
    float bounds[6] = {1,2,3, 4,5,6};
    fo2_transform_bounds(bounds, matrix, bounds, bounds + 3);
    assert(bounds[0] == 4 && bounds[1] == 22 && bounds[2] == 27);
    assert(bounds[3] == 15 && bounds[4] == 8 && bounds[5] == 6);
}

static void no_refill(void *context, uint32_t fewer, uint32_t more, uint32_t anchor)
{
    (void)context; (void)fewer; (void)more; (void)anchor;
    abort();
}

typedef struct { uint32_t *head; uint32_t record; int calls; } Refill;

static void provide(void *context, uint32_t fewer, uint32_t more, uint32_t anchor)
{
    (void)fewer; (void)more; (void)anchor;
    Refill *refill = context;
    *refill->head = refill->record;
    ++refill->calls;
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

    /* Adding the pair again restores the lists. The spare record is not reused
     * as the pool's head is now the one that held AB. */
    scene = full;
    assert(fo2_sweep_remove_pair(storage, A, B).pair == AB);
    Fo2PairAddition added = fo2_sweep_add_pair(storage, B, A, no_refill, NULL);
    assert(added.pair == AB && added.fewer == A && added.more == B && added.count == 2);
    assert(scene.head == SPARE && scene.a.first_pair == AB0 && scene.b.first_pair == AB1);
    assert(scene.ab.links[0].tagged_other == B && scene.ab.links[1].tagged_other == (A | 1));
    assert(scene.ab.links[1].next == BC0 && scene.bc.links[0].prev == AB1);
    assert(scene.a.pair_count == 1 && scene.b.pair_count == 2 && scene.ab.next_free == 0);
    /* Already listed, from both sides, and with the first side listed second. */
    added = fo2_sweep_add_pair(storage, A, B, no_refill, NULL);
    assert(!added.pair && added.more == B && added.first_other == B && !added.has_last);
    added = fo2_sweep_add_pair(storage, C, B, no_refill, NULL);
    assert(!added.pair && added.fewer == C && added.first_other == B);
    assert(scene.head == SPARE && scene.b.pair_count == 2);
    /* Removing and adding a pair at the end of B's list recycles its record. */
    fo2_sweep_remove_pair(storage, B, C);
    assert(scene.head == BC);
    added = fo2_sweep_add_pair(storage, B, C, no_refill, NULL);
    assert(added.pair == BC && scene.head == SPARE && scene.b.pair_count == 2);
    assert(!added.has_last && added.fewer == C && added.anchor == 0);
    /* An empty pool calls the refill once, which here provides AB. */
    fo2_sweep_remove_pair(storage, A, B);
    scene.head = 0;
    scene.ab.next_free = 0;
    Refill refill = {&scene.head, AB, 0};
    added = fo2_sweep_add_pair(storage, A, B, provide, &refill);
    assert(added.pair == AB && refill.calls == 1 && added.anchor == 0 && scene.head == 0);
    assert(scene.a.first_pair == AB0 && scene.b.first_pair == AB1);

    scene = full;
    fo2_sweep_clear_pairs(storage, B);
    assert(!scene.a.first_pair && !scene.b.first_pair && !scene.c.first_pair);
    assert(!scene.a.pair_count && !scene.b.pair_count && !scene.c.pair_count);
    assert(scene.head == BC && scene.bc.next_free == AB && scene.ab.next_free == SPARE);
}

typedef struct { int adds, removes; uint32_t node, box, other; } Events;

static void saw_add(void *context, uint32_t node, uint32_t box, uint32_t other)
{
    Events *events = context;
    ++events->adds; events->node = node; events->box = box; events->other = other;
}

static void saw_remove(void *context, uint32_t node, uint32_t box, uint32_t other)
{
    Events *events = context;
    ++events->removes; events->node = node; events->box = box; events->other = other;
}

/* Two boxes on the X axis. A's lower endpoint passes B's upper one and back. */
static void check_moves(void)
{
    enum { GRID = 0x100, A = 0x200, B = 0x300, LOW = 0x400, HIGH = 0x410 };
    static _Alignas(16) unsigned char arena[0x800];
    memset(arena, 0, sizeof arena);
    Fo2PairStorage storage = {arena, NULL};
    Fo2SweepEndpoint *low = (Fo2SweepEndpoint *)(arena + LOW), *high = (Fo2SweepEndpoint *)(arena + HIGH);
    Fo2SweepProxy *a = (Fo2SweepProxy *)(arena + A), *b = (Fo2SweepProxy *)(arena + B);
    const int32_t at[] = {0, 5, 10, 20};
    const uint32_t tag[] = {B | 1, B | 2, A | 1, A | 2};
    Fo2SweepEndpoint *nodes[] = {&b->endpoints[0][0], &b->endpoints[0][1],
                                 &a->endpoints[0][0], &a->endpoints[0][1]};
    low->position = -100;
    high->position = 100;
    for (int i = 0; i < 4; ++i) {
        nodes[i]->position = at[i];
        nodes[i]->tagged_box = tag[i];
    }
    const uint32_t chain[] = {LOW, B, B + 16, A, A + 16, HIGH};
    for (int i = 0; i < 6; ++i) {
        Fo2SweepEndpoint *node = (Fo2SweepEndpoint *)(arena + chain[i]);
        node->prev = i ? chain[i - 1] : 0;
        node->next = i < 5 ? chain[i + 1] : 0;
    }
    *(uint32_t *)(arena + GRID + 0x40) = LOW;
    a->category = b->category = 1;
    a->collides_with = b->collides_with = 1;
    a->bounds[2][1] = b->bounds[2][1] = 3;
    Events events = {0};
    const Fo2PairEvents hooks = {saw_add, saw_remove, &events};
    Fo2EndpointMove move = fo2_sweep_move_lower(storage, GRID, 0, A, 3, hooks);
    assert(events.adds == 1 && events.removes == 0 && events.node == B + 16);
    assert(events.box == A && events.other == B && move.has_mask && move.mask == 1);
    assert(a->endpoints[0][0].position == 3 && a->endpoints[0][0].prev == B);
    assert(a->endpoints[0][0].next == B + 16 && b->endpoints[0][1].prev == A);
    /* Moving back up passes B's upper endpoint again and drops the pair. */
    events = (Events){0};
    move = fo2_sweep_move_lower(storage, GRID, 0, A, 10, hooks);
    assert(events.adds == 0 && events.removes == 1 && events.node == B + 16 && events.other == B);
    assert(a->endpoints[0][0].prev == B + 16 && a->endpoints[0][0].next == A + 16);
    /* Boxes that are apart on the other axis do not pair. */
    b->bounds[2][0] = 100;
    events = (Events){0};
    move = fo2_sweep_move_lower(storage, GRID, 0, A, 3, hooks);
    assert(events.adds == 0 && !move.has_mask);
    fo2_sweep_move_lower(storage, GRID, 0, A, 10, hooks);
    /* Groups keep boxes from pairing. */
    a->group = b->group = 7;
    b->bounds[2][0] = 0;
    events = (Events){0};
    move = fo2_sweep_move_upper(storage, 0, A + 16, 4, hooks);
    assert(events.adds == 0 && events.removes == 0 && !move.has_mask);
}

static double nearest(double value) { return nearbyint(value); }

static void check_set_bounds(void)
{
    static _Alignas(16) unsigned char arena[0x200];
    Fo2PairStorage storage = {arena, NULL};
    Fo2SweepProxy *box = (Fo2SweepProxy *)(arena + 0x80);
    box->bounds[0][0] = 100;
    box->bounds[2][0] = -100;
    const float bounds[6] = {0.5f, 1.0f, -0.25f, 0.125f, 0.5f, 0.0625f};
    Fo2EndpointStep steps[4];
    fo2_sweep_set_bounds(storage, 0x80, bounds, nearest, steps);
    assert(box->bounds[0][0] == 512 && box->bounds[0][1] == 128 && box->bounds[1][0] == 1024);
    assert(box->bounds[2][0] == -256 && box->bounds[2][1] == 64 && box->bounds[1][1] == 512);
    /* X moved up: the upper endpoint goes first. Z moved down: the lower one. */
    assert(steps[0].upper && steps[0].position == 640 && steps[0].endpoint == 0x10);
    assert(!steps[1].upper && steps[1].position == 384 && steps[1].axis == 0);
    assert(!steps[2].upper && steps[2].position == -320 && steps[2].endpoint == 0x20);
    assert(steps[3].upper && steps[3].position == -192 && steps[3].endpoint == 0x30);
}

static void check_scan(void)
{
    static _Alignas(16) unsigned char arena[0x400];
    Fo2PairStorage storage = {arena, NULL};
    enum { A = 0x100, B = 0x200, NODE = 0x300 };
    Fo2SweepProxy *a = (Fo2SweepProxy *)(arena + A), *b = (Fo2SweepProxy *)(arena + B);
    Fo2SweepEndpoint *node = (Fo2SweepEndpoint *)(arena + NODE);
    a->category = 1; a->collides_with = 2;
    b->category = 2; b->collides_with = 0;
    for (int i = 0; i < 3; ++i) {
        a->bounds[i][1] = b->bounds[i][1] = 4;
        b->bounds[i][0] = 10;   /* gap 10 - 8 = 2 on every axis */
    }
    assert(fo2_sweep_scan_node(storage, A, A + 0x10, A + 0x10).kind == FO2_SCAN_SELF);
    node->tagged_box = 0;
    assert(fo2_sweep_scan_node(storage, A, A + 0x10, NODE).kind == FO2_SCAN_MARKER);
    node->tagged_box = B | 2;
    assert(fo2_sweep_scan_node(storage, A, A + 0x10, NODE).kind == FO2_SCAN_APART);
    b->bounds[0][0] = b->bounds[2][0] = 7;   /* gap -1 */
    assert(fo2_sweep_scan_node(storage, A, A + 0x10, NODE).kind == FO2_SCAN_PAIR);
    assert(fo2_sweep_scan_node(storage, A, A + 0x10, NODE).mask == 2);
    a->group = b->group = 3;
    assert(fo2_sweep_scan_node(storage, A, A + 0x10, NODE).kind == FO2_SCAN_GROUP);
    a->group = 0;
    b->category = 4;
    assert(fo2_sweep_scan_node(storage, A, A + 0x10, NODE).kind == FO2_SCAN_NO_MASK);
}

int main(void)
{
    check_scan();
    check_set_bounds();
    check_moves();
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
