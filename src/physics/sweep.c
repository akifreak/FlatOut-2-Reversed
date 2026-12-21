#include "physics/sweep.h"

#include <math.h>
#include <stddef.h>
#include <stdlib.h>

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
        .pair_size = sizeof(Fo2SweepPair), .pair_capacity = 2048, .unknown_86c = 1,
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

_Static_assert(sizeof(Fo2SweepPair) == 28, "pair pool stride");
_Static_assert(offsetof(Fo2SweepProxy, first_pair) == 0x58, "first pair link");

static Fo2SweepProxy *proxy(Fo2PairStorage storage, uint32_t address)
{
    return (Fo2SweepProxy *)(storage.base + address);
}

static Fo2PairLink *pair_link(Fo2PairStorage storage, uint32_t address)
{
    return (Fo2PairLink *)(storage.base + address);
}

static void unlink_pair(Fo2PairStorage storage, Fo2SweepProxy *box, const Fo2PairLink *link)
{
    if (link->next)
        pair_link(storage, link->next)->prev = link->prev;
    if (link->prev)
        pair_link(storage, link->prev)->next = link->next;
    else
        box->first_pair = link->next;
    --box->pair_count;
}

/* Bit zero tells which of the two links we followed. The other link
 * belongs to the box at the remaining address bits. */
static uint32_t recycle_pair(Fo2PairStorage storage, uint32_t address, bool *opposite_has_next)
{
    const uint32_t tag = pair_link(storage, address)->tagged_other;
    const unsigned side = tag & 1;
    const uint32_t record = address - offsetof(Fo2SweepPair, links) - side * sizeof(Fo2PairLink);
    Fo2SweepPair *pair = (Fo2SweepPair *)(storage.base + record);
    Fo2PairLink *opposite = &pair->links[1 - side];
    if (opposite_has_next)
        *opposite_has_next = opposite->next != 0;
    unlink_pair(storage, proxy(storage, tag & ~1u), opposite);
    pair->next_free = *storage.free_head;
    *storage.free_head = record;
    return record;
}

/* 0x0056F1F0. Equal lengths keep the caller's order. */
Fo2PairRemoval fo2_sweep_remove_pair(Fo2PairStorage storage, uint32_t a, uint32_t b)
{
    Fo2SweepProxy *box = proxy(storage, a);
    Fo2PairRemoval result = {.other = b, .last_other = proxy(storage, b)->pair_count};
    if ((int32_t)box->pair_count > (int32_t)result.last_other) {
        box = proxy(storage, b);
        result.other = a;
    }
    result.link = box->first_pair;
    while (result.link) {
        const Fo2PairLink *link = pair_link(storage, result.link);
        result.last_other = link->tagged_other & ~1u;
        if (result.last_other > result.other)
            break;
        if (result.last_other == result.other) {
            unlink_pair(storage, box, link);
            result.pair = recycle_pair(storage, result.link, &result.opposite_has_next);
            break;
        }
        result.link = link->next;
    }
    return result;
}

static uint32_t partner(Fo2PairStorage storage, uint32_t link)
{
    return pair_link(storage, link)->tagged_other & ~1u;
}

/* Link a new entry behind `after`, or at the head when `after` is zero. */
static void insert_link(Fo2PairStorage storage, Fo2SweepProxy *box, uint32_t after, uint32_t link)
{
    Fo2PairLink *added = pair_link(storage, link);
    uint32_t next = after ? pair_link(storage, after)->next : box->first_pair;
    added->next = next;
    added->prev = after;
    if (next)
        pair_link(storage, next)->prev = link;
    if (after)
        pair_link(storage, after)->next = link;
    else
        box->first_pair = link;
    ++box->pair_count;
}

/* 0x0056F090. Searching the shorter list gives the duplicate check; the
 * second list takes the entry without one, as the lists always agree. */
Fo2PairAddition fo2_sweep_add_pair(Fo2PairStorage storage, uint32_t a, uint32_t b,
                                   Fo2PairRefill refill, void *context)
{
    Fo2PairAddition result = {.fewer = a, .more = b};
    if ((int32_t)proxy(storage, a)->pair_count > (int32_t)proxy(storage, b)->pair_count) {
        result.fewer = b;
        result.more = a;
    }
    Fo2SweepProxy *fewer = proxy(storage, result.fewer), *more = proxy(storage, result.more);

    uint32_t after = 0;
    if (fewer->first_pair) {
        result.first_other = partner(storage, fewer->first_pair);
        if (result.first_other <= result.more) {
            after = fewer->first_pair;
            for (uint32_t next; (next = pair_link(storage, after)->next) != 0; after = next) {
                result.last_other = partner(storage, next);
                result.has_last = true;
                if (result.last_other > result.more)
                    break;
            }
            if (partner(storage, after) == result.more)
                return result;
        }
    }

    result.anchor = after ? after : fewer->first_pair;
    if (!*storage.free_head)
        refill(context, result.fewer, result.more, result.anchor);
    const uint32_t record = *storage.free_head;
    if (!record)
        abort();
    Fo2SweepPair *pair = (Fo2SweepPair *)(storage.base + record);
    *storage.free_head = pair->next_free;
    const uint32_t first = record + offsetof(Fo2SweepPair, links);
    const uint32_t second = first + sizeof(Fo2PairLink);

    insert_link(storage, fewer, after, first);
    uint32_t behind = 0;
    if (more->first_pair && partner(storage, more->first_pair) <= result.fewer) {
        behind = more->first_pair;
        for (uint32_t next; (next = pair_link(storage, behind)->next) != 0 &&
                            partner(storage, next) <= result.fewer; behind = next) {}
    }
    insert_link(storage, more, behind, second);
    pair->next_free = 0;
    pair->links[0].tagged_other = result.more;
    pair->links[1].tagged_other = result.fewer | 1u;
    result.pair = record;
    result.count = more->pair_count;
    return result;
}

static Fo2SweepEndpoint *endpoint_at(Fo2PairStorage storage, uint32_t address)
{
    return (Fo2SweepEndpoint *)(storage.base + address);
}

static uint32_t *list_head(Fo2PairStorage storage, uint32_t grid, uint32_t axis)
{
    return (uint32_t *)(storage.base + grid + 0x40 + axis * 4);
}

/* Boxes whose extents on the other axis are apart cannot pair. */
static bool apart_on_other_axis(Fo2PairStorage storage, uint32_t a, uint32_t b, uint32_t axis)
{
    int32_t (*first)[2] = proxy(storage, a)->bounds + 2 * (axis ^ 1u);
    int32_t (*second)[2] = proxy(storage, b)->bounds + 2 * (axis ^ 1u);
    const uint32_t delta = (uint32_t)(*first)[0] - (uint32_t)(*second)[0];
    const int32_t distance = (int32_t)delta < 0 ? (int32_t)(0u - delta) : (int32_t)delta;
    return distance > (int32_t)((uint32_t)(*first)[1] + (uint32_t)(*second)[1]);
}

static bool may_pair(Fo2PairStorage storage, uint32_t a, uint32_t b, Fo2EndpointMove *move)
{
    const Fo2SweepProxy *first = proxy(storage, a), *second = proxy(storage, b);
    if (first->group && first->group == second->group)
        return false;
    move->mask = (second->category & first->collides_with) | (first->category & second->collides_with);
    move->has_mask = true;
    return move->mask != 0;
}

Fo2EndpointMove fo2_sweep_move_lower(Fo2PairStorage storage, uint32_t grid, uint32_t axis,
                                     uint32_t endpoint, int32_t position, Fo2PairEvents events)
{
    Fo2EndpointMove move = {0};
    Fo2SweepEndpoint *self = endpoint_at(storage, endpoint);
    uint32_t *head = list_head(storage, grid, axis);
    const uint32_t box = self->tagged_box & ~3u;
    if (position < self->position) {
        uint32_t node = self->prev;
        if (!node) {
            self->position = position;
            return move;
        }
        while (endpoint_at(storage, node)->position > position) {
            const uint32_t tag = endpoint_at(storage, node)->tagged_box;
            const uint32_t other = tag & ~3u;
            if ((tag & 2) && !apart_on_other_axis(storage, box, other, axis) &&
                may_pair(storage, box, other, &move))
                events.add(events.context, node, box, other);
            node = endpoint_at(storage, node)->prev;
            if (!node)
                break;
        }
        endpoint_at(storage, self->prev)->next = self->next;
        endpoint_at(storage, self->next)->prev = self->prev;
        move.set = FO2_MOVE_EAX | FO2_MOVE_EDX;
        move.flag_a = move.flag_b = node;
        if (!node) {
            const uint32_t old = *head;
            *head = endpoint;
            self->prev = 0;
            self->next = old;
            endpoint_at(storage, old)->prev = endpoint;
            move.eax = old;
            move.edx = axis;
        } else {
            Fo2SweepEndpoint *before = endpoint_at(storage, node);
            self->prev = node;
            self->next = before->next;
            endpoint_at(storage, before->next)->prev = endpoint;
            move.eax = move.edx = before->next;
            before->next = endpoint;
        }
        self->position = position;
        return move;
    }

    uint32_t node = self->next;
    while (endpoint_at(storage, node)->position < position) {
        const uint32_t tag = endpoint_at(storage, node)->tagged_box;
        const uint32_t other = tag & ~3u;
        if ((tag & 2) && may_pair(storage, box, other, &move) != 0)
            events.remove(events.context, node, box, other);
        node = endpoint_at(storage, node)->next;
    }
    const uint32_t old_prev = self->prev;
    if (old_prev)
        endpoint_at(storage, old_prev)->next = self->next;
    else
        *head = self->next;
    endpoint_at(storage, self->next)->prev = self->prev;
    Fo2SweepEndpoint *after = endpoint_at(storage, node);
    const uint32_t before = after->prev;
    self->prev = before;
    self->next = node;
    move.set = FO2_MOVE_EAX | FO2_MOVE_EDX;
    move.flag_a = move.flag_b = before;
    if (before) {
        endpoint_at(storage, before)->next = endpoint;
        after->prev = endpoint;
        move.eax = before;
        move.edx = old_prev;
    } else {
        *head = endpoint;
        after->prev = endpoint;
        move.eax = axis;
        move.edx = grid;
    }
    self->position = position;
    return move;
}

Fo2EndpointMove fo2_sweep_move_upper(Fo2PairStorage storage, uint32_t axis, uint32_t endpoint,
                                     int32_t position, Fo2PairEvents events)
{
    Fo2EndpointMove move = {0};
    Fo2SweepEndpoint *self = endpoint_at(storage, endpoint);
    const uint32_t box = self->tagged_box & ~3u;
    if (position < self->position) {
        uint32_t node = self->prev;
        while (endpoint_at(storage, node)->position > position) {
            const uint32_t tag = endpoint_at(storage, node)->tagged_box;
            const uint32_t other = tag & ~3u;
            if ((tag & 1) && may_pair(storage, box, other, &move))
                events.remove(events.context, node, box, other);
            node = endpoint_at(storage, node)->prev;
        }
        const uint32_t old_prev = self->prev;
        endpoint_at(storage, old_prev)->next = self->next;
        if (self->next)
            endpoint_at(storage, self->next)->prev = old_prev;
        Fo2SweepEndpoint *before = endpoint_at(storage, node);
        self->prev = node;
        self->next = before->next;
        move.set = FO2_MOVE_EAX | FO2_MOVE_ECX | FO2_MOVE_EDX;
        move.eax = move.edx = before->next;
        move.ecx = old_prev;
        move.flag_a = move.flag_b = move.eax;
        if (before->next)
            endpoint_at(storage, before->next)->prev = endpoint;
        before->next = endpoint;
        self->position = position;
        return move;
    }

    uint32_t node = self->next;
    if (!node) {
        move.set = FO2_MOVE_EAX;
        move.eax = (uint32_t)self->position;
        self->position = position;
        return move;
    }
    while (endpoint_at(storage, node)->next && endpoint_at(storage, node)->position < position) {
        const uint32_t tag = endpoint_at(storage, node)->tagged_box;
        const uint32_t other = tag & ~3u;
        if ((tag & 1) && !apart_on_other_axis(storage, box, other, axis) &&
            may_pair(storage, box, other, &move))
            events.add(events.context, node, box, other);
        node = endpoint_at(storage, node)->next;
    }
    const uint32_t old_prev = self->prev, old_next = self->next;
    endpoint_at(storage, old_prev)->next = old_next;
    endpoint_at(storage, old_next)->prev = old_prev;
    Fo2SweepEndpoint *after = endpoint_at(storage, node);
    move.set = FO2_MOVE_EAX | FO2_MOVE_ECX | FO2_MOVE_EDX;
    move.edx = old_prev;
    move.compare = true;
    move.flag_a = (uint32_t)after->position;
    move.flag_b = (uint32_t)position;
    if (after->position < position) {
        self->prev = node;
        self->next = 0;
        after->next = endpoint;
        move.eax = move.ecx = old_next;
    } else {
        const uint32_t before = after->prev;
        self->prev = before;
        self->next = node;
        move.eax = move.ecx = before;
        endpoint_at(storage, before)->next = endpoint;
        after->prev = endpoint;
    }
    self->position = position;
    return move;
}

void fo2_sweep_store_bounds(Fo2PairStorage storage, uint32_t box, const float bounds[6],
                            Fo2SweepRound round_value)
{
    Fo2SweepProxy *proxy_box = proxy(storage, box);
    for (int i = 0; i < 3; ++i)
        proxy_box->bounds[i][0] = (int32_t)(int64_t)round_value(bounds[i] * 1024.0);
    for (int i = 0; i < 3; ++i)
        proxy_box->bounds[i][1] = (int32_t)(int64_t)round_value(bounds[3 + i] * 1024.0);
}

void fo2_sweep_bound_steps(Fo2PairStorage storage, uint32_t box, int32_t old_center_x,
                           int32_t old_center_z, Fo2EndpointStep steps[4])
{
    const Fo2SweepProxy *proxy_box = proxy(storage, box);
    const int32_t old_center[3] = {old_center_x, 0, old_center_z};
    unsigned count = 0;
    for (unsigned axis = 0; axis < 2; ++axis) {
        const int index = axis ? 2 : 0;
        const int32_t center = proxy_box->bounds[index][0], half = proxy_box->bounds[index][1];
        const Fo2EndpointStep lower = {axis * 0x20u, false, axis, (int32_t)((uint32_t)center - half)};
        const Fo2EndpointStep upper = {axis * 0x20u + 0x10u, true, axis,
                                       (int32_t)((uint32_t)half + center)};
        if (center < old_center[index]) {
            steps[count++] = lower;
            steps[count++] = upper;
        } else {
            steps[count++] = upper;
            steps[count++] = lower;
        }
    }
}

void fo2_sweep_set_bounds(Fo2PairStorage storage, uint32_t box, const float bounds[6],
                          Fo2SweepRound round_value, Fo2EndpointStep steps[4])
{
    const Fo2SweepProxy *proxy_box = proxy(storage, box);
    const int32_t old_x = proxy_box->bounds[0][0], old_z = proxy_box->bounds[2][0];
    fo2_sweep_store_bounds(storage, box, bounds, round_value);
    fo2_sweep_bound_steps(storage, box, old_x, old_z, steps);
}

void fo2_sweep_place_box(Fo2PairStorage storage, uint32_t box, const float bounds[6],
                         Fo2SweepRound round_value, Fo2EndpointStep steps[4])
{
    Fo2SweepProxy *placed = proxy(storage, box);
    for (int i = 0; i < 3; ++i)
        placed->bounds[i][0] = (int32_t)(int64_t)round_value(bounds[i] * 1024.0);
    for (int i = 0; i < 3; ++i)
        placed->bounds[i][1] = (int32_t)(int64_t)round_value(bounds[3 + i] * 1024.0);
    for (unsigned axis = 0; axis < 2; ++axis) {
        const int index = axis ? 2 : 0;
        const int32_t center = placed->bounds[index][0], half = placed->bounds[index][1];
        placed->endpoints[axis][0].position = (int32_t)((uint32_t)center - half);
        placed->endpoints[axis][0].tagged_box = box | 1u;
        placed->endpoints[axis][1].position = (int32_t)((uint32_t)half + center);
        placed->endpoints[axis][1].tagged_box = box | 2u;
        steps[axis * 2] = (Fo2EndpointStep){axis * 0x20u, false, axis,
                                            placed->endpoints[axis][0].position};
        steps[axis * 2 + 1] = (Fo2EndpointStep){axis * 0x20u + 0x10u, true, axis,
                                                placed->endpoints[axis][1].position};
    }
}

static uint32_t absolute(uint32_t value)
{
    return (int32_t)value < 0 ? 0u - value : value;
}

Fo2Scan fo2_sweep_scan_node(Fo2PairStorage storage, uint32_t box, uint32_t own_upper,
                            uint32_t node)
{
    Fo2Scan scan = {.kind = FO2_SCAN_SELF};
    if (node == own_upper)
        return scan;
    scan.tag = endpoint_at(storage, node)->tagged_box;
    scan.kind = FO2_SCAN_MARKER;
    if (!(scan.tag & 3))
        return scan;
    scan.other = scan.tag & ~3u;
    const Fo2SweepProxy *self = proxy(storage, box), *other = proxy(storage, scan.other);
    const uint32_t gap_z = absolute((uint32_t)self->bounds[2][0] - (uint32_t)other->bounds[2][0]) -
                           (uint32_t)other->bounds[2][1] - (uint32_t)self->bounds[2][1];
    scan.gap_x = absolute((uint32_t)self->bounds[0][0] - (uint32_t)other->bounds[0][0]) -
                 (uint32_t)other->bounds[0][1] - (uint32_t)self->bounds[0][1] - 1u;
    scan.half_x = (uint32_t)self->bounds[0][1];
    scan.apart = (gap_z - 1u) & scan.gap_x;
    scan.kind = FO2_SCAN_APART;
    if ((int32_t)scan.apart >= 0)
        return scan;
    scan.kind = FO2_SCAN_GROUP;
    if (self->group && self->group == other->group)
        return scan;
    scan.category = self->category;
    scan.second = other->collides_with & self->category;
    scan.mask = (other->category & self->collides_with) | scan.second;
    scan.kind = scan.mask ? FO2_SCAN_PAIR : FO2_SCAN_NO_MASK;
    return scan;
}

/* Pair teardown in 0x0056E7F0. The retiring box needs no intermediate
 * repairs. Walk its old chain, unlinking only the surviving partners. */
void fo2_sweep_clear_pairs(Fo2PairStorage storage, uint32_t address)
{
    Fo2SweepProxy *box = proxy(storage, address);
    for (uint32_t link = box->first_pair; link; link = pair_link(storage, link)->next)
        recycle_pair(storage, link, NULL);
    box->first_pair = box->pair_count = 0;
}
