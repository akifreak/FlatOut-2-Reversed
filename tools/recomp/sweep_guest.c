/* Translate native search markers to the two 32-bit guest lists. */
#include "recomp_types.h"
#include "physics/sweep.h"
#include "physics/overlap.h"

static double round_position(double value)
{
    return fp_round_cw(value, g_fpu_cw);
}

static uint32_t marker_address(uint32_t grid, uint32_t axis, uint32_t index)
{
    return grid + 0x48 + (axis * 64 + index) * 16;
}

static void store_markers(uint32_t address, const Fo2Sweep *grid, uint32_t sp)
{
    for (uint32_t axis = 0; axis < 2; ++axis) {
        MEM32(address + 0x40 + axis * 4) = marker_address(address, axis, 0);
        for (uint32_t i = 0; i < 64; ++i) {
            uint32_t node = marker_address(address, axis, i);
            MEM32(node) = grid->markers[axis][i].position;
            MEM32(node + 4) = i ? node - 16 : 0;
            MEM32(node + 8) = i < 63 ? node + 16 : 0;
            MEM32(node + 12) = 0;
        }
    }
    memcpy((void *)ADDR(address + 0x848), grid->offset, sizeof grid->offset);
    memcpy((void *)ADDR(address + 0x850), grid->inverse_spacing, sizeof grid->inverse_spacing);
    MEM32(sp - 12) = g_edi;
    MEM32(sp - 8) = 64;
    MEM32(sp - 4) = grid->markers[0][63].position < 0 ? UINT32_MAX : 0;
    g_eax = marker_address(address, 0, 0);
    g_ecx = marker_address(address, 1, 0);
    g_edx = marker_address(address, 1, 62);
    g_flag_k = FK_ADD;
    g_flag_a = sp - 8;
    g_flag_b = 8;
    g_flag_cf = sp < 8;
}

void __wrap_sub_0056E180(void)
{
    Fo2Sweep grid;
    fo2_sweep_init_rounded(&grid, round_position);
    const uint32_t address = g_eax;
    memcpy((void *)ADDR(address), grid.transform, sizeof grid.transform);
    const uint32_t pool[] = {grid.free_pair, grid.pair_size, grid.pair_capacity,
                             grid.unknown_864, grid.unknown_868, grid.unknown_86c};
    memcpy((void *)ADDR(address + 0x858), pool, sizeof pool);
    MEM32(g_esp - 4) = g_esi;
    *(float *)ADDR(g_esp - 8) = 768;
    MEM32(g_esp - 12) = RECOMP_RETADDR;
    store_markers(address, &grid, g_esp - 12);
    g_eax = address;
    g_esp += 4;
}

void __wrap_sub_0056E210(void)
{
    Fo2Sweep grid;
    fo2_sweep_reset_rounded(&grid, *(float *)ADDR(g_esp + 4), round_position);
    store_markers(g_esi, &grid, g_esp);
    g_esp += 8;
}

void __wrap_sub_0056E4E0(void)
{
    const uint32_t axis_data = g_edx + 4 * g_eax;
    const Fo2MarkerIndex marker = fo2_sweep_marker_index(
        (int32_t)MEM32(g_esp + 4), *(float *)ADDR(axis_data + 0x848),
        *(float *)ADDR(axis_data + 0x850), round_position);
    MEM64(g_esp - 8) = (uint64_t)marker.rounded;
    g_ecx = marker.index;
    g_eax = marker_address(g_edx, g_eax, marker.index);
    g_flag_k = FK_ADD;
    g_flag_a = g_esp - 8;
    g_flag_b = 8;
    g_flag_cf = g_esp < 8;
    g_esp += 8;
}

typedef uint32_t SweepLink;
typedef Fo2SweepEndpoint GuestSweepNode;

static GuestSweepNode *sweep_node(SweepLink link)
{
    return (GuestSweepNode *)ADDR(link);
}

static bool sweep_candidate(SweepLink link, Fo2SweepBox *box)
{
    const uint32_t tag = sweep_node(link)->tagged_box;
    if (!(tag & 2))
        return false;
    const uint32_t address = tag & ~3u;
    for (int i = 0; i < 3; ++i) {
        box->center[i] = MEM32(address + 0x40 + i * 8);
        box->half_size[i] = MEM32(address + 0x44 + i * 8);
    }
    box->handle = MEM32(address + 0x6c);
    return true;
}

#include "physics/sweep_list.inc"

static SweepLink *axis_head(uint32_t grid, uint32_t axis)
{
    return (SweepLink *)ADDR(grid + 0x40 + axis * 4);
}

void __wrap_sub_0056E480(void)
{
    MEM32(g_esp - 4) = g_esi;
    SweepLink head = *axis_head(MEM32(g_esp + 4), MEM32(g_esp + 8));
    SweepSearch result = sweep_find(head, g_eax, (int32_t)g_edx);
    g_eax = result.node;
    g_ecx = result.neighbor;
    g_flag_k = g_ecx ? FK_CMP : FK_TEST;
    g_flag_a = g_ecx ? MEM32(g_eax) : 0;
    g_flag_b = g_ecx ? g_edx : 0;
    g_flag_cf = g_flag_a < g_flag_b;
    g_esp += 12;
}

void __wrap_sub_0056EFB0(void)
{
    MEM32(g_esp - 4) = g_ebx;
    MEM32(g_esp - 8) = g_ebp;
    SweepLink *head = axis_head(MEM32(g_esp + 4), MEM32(g_esp + 8));
    SweepSearch result = sweep_insert(head, g_eax, g_ecx);
    if (result.node) {
        MEM32(g_esp - 12) = g_esi;
        g_eax = result.node;
    }
    g_edx = result.neighbor;
    g_flag_k = FK_TEST;
    g_flag_a = g_flag_b = g_edx;
    g_flag_cf = 0;
    g_esp += 12;
}

void __wrap_sub_0056F060(void)
{
    MEM32(g_esp - 4) = g_esi;
    g_edx = sweep_node(g_eax)->prev;
    g_ecx = sweep_node(g_eax)->next;
    sweep_remove(axis_head(g_edi, g_ebx), g_eax);
    g_flag_k = FK_CMP;
    g_flag_a = g_ecx;
    g_flag_b = g_flag_cf = 0;
    g_esp += 4;
}

void __wrap_sub_0056E2F0(void)
{
    const uint32_t sp = g_esp;
    const uint32_t grid = MEM32(sp + 4), output = MEM32(sp + 8), capacity = MEM32(sp + 12);
    const Fo2SweepRegion region = fo2_sweep_region((const float *)ADDR(grid),
        (const float *)ADDR(sp + 16), *(float *)ADDR(sp + 28), round_position);
    MEM32(sp - 52) = g_ebx;
    MEM32(sp - 56) = g_ebp;
    MEM32(sp - 60) = g_esi;
    MEM32(sp - 64) = g_edi;
    MEM32(sp - 48) = sp - 36;
    MEM64(sp - 44) = (uint64_t)(int64_t)region.extent;
    memcpy((void *)ADDR(sp - 36), region.point, sizeof region.point);
    MEM32(sp - 16) = region.center[1];
    MEM32(sp - 8) = region.center[2];

    /* The two calls share the axis argument. The second saves the
     * extent in ESI over the high word of the first call's local. */
    g_esp = sp - 76;
    MEM32(sp - 68) = 0;
    MEM32(sp - 72) = region.start;
    MEM32(sp - 76) = RECOMP_RETADDR;
    g_eax = 0;
    g_edx = grid;
    __wrap_sub_0056E4E0();
    g_esp = sp - 76;
    MEM32(sp - 72) = grid;
    g_edx = region.start;
    g_esi = region.extent;
    __wrap_sub_0056E480();
    g_esi = MEM32(sp - 60);

    /* The guest checks capacity after writing the first hit. */
    SweepHits hits = sweep_collect(g_eax, &region, (uint32_t *)ADDR(output), capacity);
    if (hits.candidate) {
        uint32_t box = sweep_node(hits.candidate)->tagged_box & ~3u;
        uint32_t delta = (uint32_t)region.center[0] - MEM32(box + 0x40);
        g_edx = (int32_t)delta < 0 ? UINT32_MAX : 0;
        if (hits.candidate_hit)
            g_edx = output;
    }
    if (hits.last) {
        const GuestSweepNode *last = sweep_node(hits.last);
        g_ecx = last->tagged_box;
        if (last->position > region.end)
            g_ecx = last->position;
        else if (g_ecx & 2)
            g_ecx = hits.candidate_hit ? capacity : g_ecx & ~3u;
    }
    MEM32(sp + 4) = g_eax = hits.count;
    g_flag_k = FK_ADD;
    g_flag_a = sp - 48;
    g_flag_b = 48;
    g_flag_cf = sp < 48;
    g_esp = sp + 32;
}

extern void __wrap_sub_0052A850(void);

void __wrap_sub_0056D830(void)
{
    const uint32_t sp = g_esp, frame = ((sp - 4) & ~15u) - 0xa0;
    MEM32(sp - 4) = g_ebp;
    g_ebp = sp - 4;
    MEM32(frame - 4) = g_eax;
    MEM32(frame - 8) = frame + 0x60;
    MEM32(frame - 12) = RECOMP_RETADDR;
    g_esp = frame - 12;
    g_eax = MEM32(sp + 4);
    __wrap_sub_0052A850();

    Fo2BoxProjections projections;
    const bool overlap = fo2_test_box_axes((const float *)ADDR(g_esi), (const float *)ADDR(g_edi),
                                           (const float *)ADDR(frame + 0x60), &projections);
    for (int i = 0; i < 3; ++i)
        memcpy((void *)ADDR(frame + 0x20 + 16 * i), projections.magnitude[i], 12);

    /* Each group of three axes uses EDX, EAX, ECX in that order. */
    const int tested = projections.tested;
    const uint32_t slots[] = {24, 20, 28};
    uint32_t *registers[] = {&g_edx, &g_eax, &g_ecx};
    g_eax = 0x30;
    for (int i = 0; i < 3 && i < tested; ++i) {
        *(float *)ADDR(frame + slots[i]) = projections.delta[i];
        uint32_t bits;
        memcpy(&bits, &projections.distance[i], sizeof bits);
        *registers[i] = bits & 0x7fffffffu;
    }
    if (tested <= 3) {
        *(float *)ADDR(frame + 12) = projections.radius;
    } else {
        *(float *)ADDR(frame + 12) = projections.distance[(tested - 1) % 3];
        *(float *)ADDR(frame + 16) = projections.radius;
    }
    if (tested == 15) {
        g_flag_k = FK_CMP;
        g_flag_a = g_ecx;
        g_flag_b = MEM32(frame + 16);
        g_flag_cf = g_flag_a < g_flag_b;
    } else {
        g_flag_k = FK_NARROW(FK_TEST, 24);
        g_flag_a = g_flag_b = g_flag_cf = 0;
    }
    g_eax = (g_eax & ~255u) | overlap;
    g_ebp = MEM32(sp - 4);
    g_esp = sp + 8;
}

/* 0x00562BB0: the first cell in ESI, the last in EDX, the cell size in EAX;
 * the frame and the reach frame on the stack, popped by the caller. */
void __wrap_sub_00562BB0(void)
{
    const uint32_t e = g_esp, f = ((e - 4) & ~15u) - 0x50;
    Fo2CellBoxAxes t;
    const bool within = fo2_cell_box_within_axes(
        (const int32_t *)ADDR(g_esi), (const int32_t *)ADDR(g_edx), (const float *)ADDR(g_eax),
        (const float *)ADDR(MEM32(e + 4)), (const float *)ADDR(MEM32(e + 8)), &t);

    /* push ebp; mov ebp, esp; and esp, -16; sub esp, 0x50. */
    MEM32(e - 4) = g_ebp;
    MEM32(f + 0x08) = f + 0x20;
    MEM32(f + 0x0C) = f + 0x40;
    MEMF(f + 0x10) = t.rotated[0];
    MEMF(f + 0x14) = fabsf(t.rotated[1]);
    MEMF(f + 0x18) = fabsf(t.rotated[2]);
    for (int i = 0; i < 3; ++i) {
        MEMF(f + 0x20 + 4 * i) = t.size[i];
        MEMF(f + 0x40 + 4 * i) = t.reach[i];
    }
    MEM32(f + 0x2C) = 0;
    MEMF(f + 0x30) = t.offset[0];
    MEMF(f + 0x34) = t.margin[1];
    MEMF(f + 0x38) = t.margin[2];

    g_ecx = f + 0x20;
    g_edx = MEM32(e + 8);
    g_eax = within;
    g_flag_k = FK_TEST;
    g_flag_a = g_flag_b = g_flag_cf = 0;
    if (within) {
        /* mov eax, 1 keeps the flags of TEST AH, 5 after the last FCOMP. */
        const float m = t.margin[2];
        const uint32_t status = (isnan(m) ? 0x4500u : m == 0 ? 0x4000u : 0) |
                                ((0u - (uint32_t)g_fp_top) & 7) << 11;
        g_flag_k = FK_NARROW(FK_TEST, 24);
        g_flag_a = status << 16;
        g_flag_b = 5u << 24;
    }
    g_esp = e + 4;
}

/* 0x00562DA0: the triangle in ECX, the box's world bounds at EDI (max) and
 * on the stack (min, popped by the caller), the matrix into the box's frame
 * in EDX, the half extents in ESI. The answer is in AL. */
void __wrap_sub_00562DA0(void)
{
    const uint32_t e = g_esp, f = e - 0x3C;
    const float *triangle = (const float *)ADDR(g_ecx);
    Fo2TriangleBoxTerms t;
    const bool touch = fo2_triangle_may_touch_box(triangle, (const float *)ADDR(MEM32(e + 4)),
                                                  (const float *)ADDR(g_edi), (const float *)ADDR(g_edx),
                                                  (const float *)ADDR(g_esi), &t);

    /* sub esp, 0x38; push ebx. Each axis leaves its inputs and extent in
     * the frame; later axes overwrite earlier ones. */
    MEM32(f) = g_ebx;
    for (int i = 0; i < 3 && i < t.axes; ++i) {
        MEMF(f + 0x0C) = triangle[i];
        MEMF(i ? f + 0x10 : f + 0x04) = triangle[4 + i];
        MEMF(i ? f + 0x14 : f + 0x08) = triangle[8 + i];
        MEMF(i ? f + 0x04 : f + 0x14) = t.high[i];
        MEMF(i ? f + 0x08 : f + 0x10) = t.low[i];
    }
    for (int j = 0; j < 3 && 3 + j < t.axes; ++j) {
        MEMF(f + 0x30 + 4 * j) = t.in_box[j][0];
        MEMF(f + 0x24 + 4 * j) = t.in_box[j][1];
        MEMF(f + 0x18 + 4 * j) = t.in_box[j][2];
        MEMF(f + 0x08) = t.high[3 + j];
        MEMF(f + 0x04) = t.low[3 + j];
    }

    /* EAX: the high half from the last vertex coordinate moved through it,
     * AH the last FNSTSW, AL the answer. */
    const int axis = t.axes < 3 ? t.axes - 1 : 2;
    uint32_t moved;
    memcpy(&moved, &triangle[8 + axis], 4);
    const float a = t.compared[0], b = t.compared[1];
    const uint32_t status = (isnan(a) || isnan(b) ? 0x4500u : a < b ? 0x100u : a == b ? 0x4000u : 0) |
                            ((0u - (uint32_t)g_fp_top) & 7) << 11;
    g_eax = (moved & 0xffff0000u) | (status & 0xff00u) | touch;
    g_flag_k = FK_ADD;
    g_flag_a = e - 0x38;
    g_flag_b = 0x38;
    g_flag_cf = g_flag_a + 0x38 < g_flag_a;
    g_esp = e + 4;
}

static Fo2PairStorage pair_storage(uint32_t grid)
{
    return (Fo2PairStorage){(unsigned char *)ADDR(0), (uint32_t *)ADDR(grid + 0x858)};
}

extern void sub_0054D260(void);

typedef struct { uint32_t grid, sp; } PairRefill;

/* The lifted refill runs with the registers and stack of the original call. */
static void refill_pairs(void *context, uint32_t fewer, uint32_t more, uint32_t anchor)
{
    const PairRefill *refill = context;
    const uint32_t caller = g_cur_func;
    g_esi = refill->grid + 0x858;
    g_ebx = fewer;
    g_ebp = more;
    g_edi = anchor;
    g_esp = refill->sp - 20;
    MEM32(g_esp) = RECOMP_RETADDR;
    sub_0054D260();
    g_cur_func = caller;
}

/* 0x0056F090, with the grid in eax and the two boxes on the stack. */
void __wrap_sub_0056F090(void)
{
    const uint32_t sp = g_esp, grid = g_eax;
    const uint32_t ebx = g_ebx, ebp = g_ebp, esi = g_esi, edi = g_edi, edx = g_edx;
    MEM32(sp - 4) = ebx;
    MEM32(sp - 8) = ebp;
    MEM32(sp - 12) = esi;
    MEM32(sp - 16) = edi;
    PairRefill refill = {grid, sp};
    const Fo2PairAddition r = fo2_sweep_add_pair(pair_storage(grid), MEM32(sp + 4), MEM32(sp + 8),
                                                 refill_pairs, &refill);
    if (r.pair) {
        g_eax = r.count;
        g_ecx = r.pair;
        g_edx = r.pair + 0x10;
        g_flag_k = FK_TEST;
        g_flag_a = g_flag_b = r.fewer | 1u;
    } else {
        g_eax = r.more;
        g_ecx = r.first_other;
        g_edx = r.has_last ? r.last_other : edx;
        g_flag_k = FK_CMP;
        g_flag_a = g_flag_b = r.more;
    }
    g_flag_cf = 0;
    g_ebx = ebx;
    g_ebp = ebp;
    g_esi = esi;
    g_edi = edi;
    g_esp = sp + 12;
}

void __wrap_sub_0056F1F0(void);

typedef struct {
    uint32_t grid, endpoint, sp, position;
} EndpointMove;

static uint32_t category(uint32_t box)
{
    return MEM32(box + 0x60);
}

/* Run a nested pair routine with the registers and the stack of its call site. */
static void call_add_pair(uint32_t sp, uint32_t grid, uint32_t box, uint32_t other)
{
    MEM32(sp - 20) = other;
    MEM32(sp - 24) = box;
    MEM32(sp - 28) = RECOMP_RETADDR;
    g_esp = sp - 28;
    g_eax = grid;
    __wrap_sub_0056F090();
}

static void call_remove_pair(uint32_t sp, uint32_t grid, uint32_t box, uint32_t other)
{
    MEM32(sp - 20) = grid;
    MEM32(sp - 24) = RECOMP_RETADDR;
    g_esp = sp - 24;
    g_eax = box;
    g_edx = other;
    __wrap_sub_0056F1F0();
}

static void lower_add(void *context, uint32_t node, uint32_t box, uint32_t other)
{
    const EndpointMove *move = context;
    g_ebx = box;
    g_esi = other;
    g_ebp = node;
    g_edi = move->endpoint;
    g_edx = category(box);
    call_add_pair(move->sp, move->grid, box, other);
}

static void lower_remove(void *context, uint32_t node, uint32_t box, uint32_t other)
{
    const EndpointMove *move = context;
    g_ebx = node;
    g_esi = box;
    g_edi = move->endpoint;
    g_ebp = MEM32(other + 0x64) & MEM32(box + 0x60);
    call_remove_pair(move->sp, move->grid, box, other);
}

static void upper_add(void *context, uint32_t node, uint32_t box, uint32_t other)
{
    const EndpointMove *move = context;
    g_ebx = move->endpoint;
    g_ebp = node;
    g_edi = box;
    g_esi = other;
    g_edx = category(box);
    call_add_pair(move->sp, move->grid, box, other);
}

static void upper_remove(void *context, uint32_t node, uint32_t box, uint32_t other)
{
    const EndpointMove *move = context;
    g_ebx = move->endpoint;
    g_ebp = node;
    g_esi = move->position;
    g_edi = box;
    call_remove_pair(move->sp, move->grid, box, other);
}

static void finish_move(const Fo2EndpointMove *move)
{
    if (move->set & FO2_MOVE_EAX) g_eax = move->eax;
    if (move->set & FO2_MOVE_ECX) g_ecx = move->ecx;
    if (move->set & FO2_MOVE_EDX) g_edx = move->edx;
    g_flag_k = move->compare ? FK_CMP : FK_TEST;
    g_flag_a = move->flag_a;
    g_flag_b = move->compare ? move->flag_b : move->flag_a;
    g_flag_cf = move->compare && (uint32_t)move->flag_a < (uint32_t)move->flag_b;
}

/* The lower endpoint arrives in edi. Three arguments: grid, position, axis. */
void __wrap_sub_0056EC90(void)
{
    const uint32_t sp = g_esp;
    const uint32_t eax = g_eax, ecx = g_ecx, ebx = g_ebx, ebp = g_ebp, edx = g_edx;
    const uint32_t esi = g_esi, edi = g_edi;
    EndpointMove state = {MEM32(sp + 4), edi, sp, MEM32(sp + 8)};
    MEM32(sp - 4) = ecx;
    MEM32(sp - 8) = ebx;
    MEM32(sp - 12) = ebp;
    MEM32(sp - 16) = esi;
    const Fo2PairEvents events = {lower_add, lower_remove, &state};
    const Fo2EndpointMove move = fo2_sweep_move_lower(pair_storage(state.grid), state.grid,
                                                      MEM32(sp + 12), edi, state.position, events);
    if (move.has_mask)
        MEM32(sp - 4) = move.mask;
    g_eax = eax;
    g_edx = edx;
    finish_move(&move);
    g_ecx = MEM32(sp - 4);
    g_ebx = ebx;
    g_ebp = ebp;
    g_esi = esi;
    g_edi = edi;
    g_esp = sp + 16;
}

/* Four arguments: grid, the upper endpoint, position, axis. */
void __wrap_sub_0056EE30(void)
{
    const uint32_t sp = g_esp;
    const uint32_t ebx = g_ebx, ebp = g_ebp, esi = g_esi, edi = g_edi;
    EndpointMove state = {MEM32(sp + 4), MEM32(sp + 8), sp, MEM32(sp + 12)};
    MEM32(sp - 4) = ebx;
    MEM32(sp - 8) = ebp;
    MEM32(sp - 12) = esi;
    MEM32(sp - 16) = edi;
    const bool down = (int32_t)state.position < (int32_t)MEM32(state.endpoint);
    const Fo2PairEvents events = {upper_add, upper_remove, &state};
    const Fo2EndpointMove move = fo2_sweep_move_upper(pair_storage(state.grid), MEM32(sp + 16),
                                                      state.endpoint, state.position, events);
    if (move.has_mask)
        MEM32(sp + (down ? 12 : 8)) = move.mask;
    finish_move(&move);
    g_ebx = ebx;
    g_ebp = ebp;
    g_esi = esi;
    g_edi = edi;
    g_esp = sp + 20;
}

/* Both nested moves run with the stack of the calls in 0x0056E8F0. The axis
 * argument was pushed before the branch and is shared by both calls. */
static void move_lower(uint32_t top, uint32_t grid, uint32_t position, uint32_t axis, uint32_t edi)
{
    MEM32(top - 0x34) = axis;
    MEM32(top - 0x38) = position;
    MEM32(top - 0x3c) = grid;
    MEM32(top - 0x40) = RECOMP_RETADDR;
    g_esp = top - 0x40;
    g_edi = edi;
    __wrap_sub_0056EC90();
}

static void move_upper(uint32_t top, uint32_t grid, uint32_t endpoint, uint32_t position,
                       uint32_t axis)
{
    MEM32(top - 0x34) = axis;
    MEM32(top - 0x38) = position;
    MEM32(top - 0x3c) = endpoint;
    MEM32(top - 0x40) = grid;
    MEM32(top - 0x44) = RECOMP_RETADDR;
    g_esp = top - 0x44;
    __wrap_sub_0056EE30();
}

/* Bounds in eax, the box in ecx and the sweep's grid on the stack. */
void __wrap_sub_0056E8F0(void)
{
    const uint32_t top = g_esp, bounds = g_eax, box = g_ecx, grid = MEM32(top + 4);
    const uint32_t ebx = g_ebx, ebp = g_ebp, esi = g_esi, edi = g_edi;
    const uint32_t body = box + 0x40;
    uint32_t old[6];
    memcpy(old, (void *)ADDR(body), sizeof old);
    MEM32(top - 0x24) = ebx;
    MEM32(top - 0x28) = ebp;
    MEM32(top - 0x2c) = esi;
    MEM32(top - 0x30) = edi;
    memcpy((void *)ADDR(top - 0x18), old, sizeof old);
    const float *in = (const float *)ADDR(bounds);
    MEM64(top - 0x20) = (uint64_t)(int64_t)round_position(in[5] * 1024.0);

    Fo2EndpointStep steps[4];
    fo2_sweep_set_bounds(pair_storage(grid), box, in, round_position, steps);
    const uint32_t cx = MEM32(body), hx = MEM32(box + 0x44), cz = MEM32(box + 0x50),
                   hz = MEM32(box + 0x54);
    g_ebx = body;
    g_esi = box;
    g_ebp = grid;
    g_eax = hz;
    g_ecx = cx;
    g_edx = hx;
    g_edi = MEM32(box + 0x4c);

    if (!steps[0].upper) {
        g_ecx = cx - hx;
        move_lower(top, grid, g_ecx, 0, box);
        g_ecx = hx + cx;
        g_edx = box + 0x10;
        g_edi = cx;
        move_upper(top, grid, box + 0x10, g_ecx, 0);
    } else {
        g_edx = hx + cx;
        g_eax = box + 0x10;
        move_upper(top, grid, box + 0x10, g_edx, 0);
        g_edi = box;
        g_ecx = cx - hx;
        move_lower(top, grid, g_ecx, 0, box);
    }
    const uint32_t edi_after_x = g_edi;
    g_eax = cz;
    if (!steps[2].upper) {
        g_eax = cz - hz;
        move_lower(top, grid, g_eax, 1, box + 0x20);
        g_edx = hz + cz;
        g_ebx = cz;
        g_esi = box + 0x30;
        move_upper(top, grid, box + 0x30, g_edx, 1);
    } else {
        g_ecx = hz + cz;
        g_edx = box + 0x30;
        g_edi = edi_after_x;
        move_upper(top, grid, box + 0x30, g_ecx, 1);
        g_eax = cz - hz;
        g_edx = hz;
        move_lower(top, grid, g_eax, 1, box + 0x20);
    }
    g_ebx = ebx;
    g_ebp = ebp;
    g_esi = esi;
    g_edi = edi;
    g_flag_k = FK_ADD;
    g_flag_a = top - 0x20;
    g_flag_b = 0x20;
    g_flag_cf = 0;
    g_esp = top + 8;
}

/* The frame of 0x0056E590 has its calls at fixed depths below the entry. */
typedef struct {
    uint32_t top, grid, box;
} Placement;

static void marker_call(const Placement *p, uint32_t axis, uint32_t position)
{
    MEM32(p->top - 0x20) = position;
    MEM32(p->top - 0x24) = RECOMP_RETADDR;
    g_esp = p->top - 0x24;
    g_eax = axis;
    g_edx = p->grid;
    __wrap_sub_0056E4E0();
}

static void insert_call(const Placement *p, uint32_t axis)
{
    MEM32(p->top - 0x1c) = axis;
    MEM32(p->top - 0x20) = p->grid;
    MEM32(p->top - 0x24) = RECOMP_RETADDR;
    g_esp = p->top - 0x24;
    __wrap_sub_0056EFB0();
}

/* Replay the registers of one examined endpoint, then the pair call. */
static void scan_registers(const Placement *p, const Fo2Scan *scan, uint32_t node, uint32_t own_upper)
{
    g_eax = own_upper;
    if (scan->kind == FO2_SCAN_SELF)
        return;
    g_ecx = scan->tag;
    if (scan->kind == FO2_SCAN_MARKER)
        return;
    g_ecx = scan->other;
    g_eax = scan->gap_x;
    g_edx = scan->half_x;
    g_ebp = scan->apart;
    if (scan->kind == FO2_SCAN_APART)
        return;
    g_eax = MEM32(p->box + 0x68);
    if (scan->kind == FO2_SCAN_GROUP)
        return;
    g_eax = scan->mask;
    g_edx = scan->second;
    g_ebp = scan->category;
    MEM32(p->top - 8) = scan->mask;
    if (scan->kind == FO2_SCAN_NO_MASK)
        return;
    MEM32(p->top - 0x1c) = scan->other;
    MEM32(p->top - 0x20) = p->box;
    MEM32(p->top - 0x24) = RECOMP_RETADDR;
    g_esp = p->top - 0x24;
    g_eax = p->grid;
    g_edi = node;
    __wrap_sub_0056F090();
}

static void scan_axis(const Placement *p, uint32_t axis, uint32_t own_upper, uint32_t first)
{
    const uint32_t box = p->box;
    const int32_t limit = (int32_t)(MEM32(own_upper) + 0x2000u);
    MEM32(p->top + 4) = (uint32_t)limit;
    uint32_t node = first;
    while (node) {
        if ((int32_t)MEM32(node) > limit)
            break;
        const Fo2Scan scan = fo2_sweep_scan_node(pair_storage(p->grid), box, own_upper, node);
        g_edi = node;
        scan_registers(p, &scan, node, own_upper);
        node = MEM32(node + 8);
        g_edi = node;
        if (node) {
            if (axis)
                g_eax = (uint32_t)limit;
            else
                g_ebp = (uint32_t)limit;
        }
    }
}

/* Bounds in eax and the box in esi. The sweep's grid is the argument. */
void __wrap_sub_0056E590(void)
{
    const uint32_t top = g_esp, bounds = g_eax, box = g_esi, grid = MEM32(top + 4);
    const uint32_t ebx = g_ebx, ebp = g_ebp, edi = g_edi;
    const Placement p = {top, grid, box};
    MEM32(top - 0x10) = ebx;
    MEM32(top - 0x14) = ebp;
    MEM32(top - 0x18) = edi;
    const float *in = (const float *)ADDR(bounds);
    Fo2EndpointStep steps[4];
    fo2_sweep_place_box(pair_storage(grid), box, in, round_position, steps);
    const uint64_t last = (uint64_t)(int64_t)round_position(in[5] * 1024.0);
    const uint32_t cx = MEM32(box + 0x40), hx = MEM32(box + 0x44), cz = MEM32(box + 0x50),
                   hz = MEM32(box + 0x54);
    MEM64(top - 8) = last;
    MEM32(top - 0xc) = hz;
    MEM32(top - 8) = cx - hx;
    MEM32(top + 4) = cz;
    MEM32(top - 0x1c) = 0;

    g_ebx = grid;
    g_ebp = cz - hz;
    g_edi = box + 0x20;
    g_ecx = cx - hx;
    marker_call(&p, 0, cx - hx);
    g_ecx = box;
    insert_call(&p, 0);
    g_ebp = box + 0x10;
    g_ecx = box + 0x10;
    g_eax = box;
    insert_call(&p, 0);
    g_edx = MEM32(box + 0x20);
    marker_call(&p, 1, g_edx);
    g_ecx = box + 0x20;
    insert_call(&p, 1);
    g_ecx = box + 0x30;
    g_eax = box + 0x20;
    insert_call(&p, 1);

    g_ebp = MEM32(box + 0x10) + 0x2000u;
    g_edi = MEM32(box + 8);
    scan_axis(&p, 0, box + 0x10, g_edi);
    g_eax = MEM32(box + 0x30) + 0x2000u;
    g_edi = MEM32(box + 0x28);
    scan_axis(&p, 1, box + 0x30, g_edi);

    g_ebx = ebx;
    g_ebp = ebp;
    g_edi = edi;
    g_flag_k = FK_ADD;
    g_flag_a = top - 0xc;
    g_flag_b = 0xc;
    g_flag_cf = 0;
    g_esp = top + 8;
}

extern void __wrap_sub_0052AA70(void);
extern void __wrap_sub_0056D6D0(void);
extern void __wrap_sub_0056E590(void);

/* The wrappers around the sweep's insert and update. The body (its transform
 * first, the box at +0x40 and a pointer to its geometry at +0xBC) and the
 * sweep's grid, whose first 64 bytes are its own transform, arrive in
 * registers. Both build the body's bounds in the grid's frame: the product of
 * the two transforms applied to the geometry's center and half extents. */
static void body_bounds(uint32_t top, uint32_t frame, uint32_t body, uint32_t grid)
{
    g_ebp = top - 4;
    MEM32(frame - 0x64) = grid;
    MEM32(frame - 0x68) = body;
    MEM32(frame - 0x6c) = RECOMP_RETADDR;
    g_esp = frame - 0x6c;
    g_ecx = frame - 0x40;
    __wrap_sub_0052AA70();
    const uint32_t geometry = MEM32(body + 0xbc);
    g_eax = geometry + 8;
    g_ecx = geometry + 0x14;
    g_edx = frame - 0x40;
    MEM32(frame - 0x64) = g_ecx;
    MEM32(frame - 0x68) = g_eax;
    MEM32(frame - 0x6c) = g_edx;
    MEM32(frame - 0x70) = RECOMP_RETADDR;
    g_esp = frame - 0x70;
    g_ecx = frame - 0x58;
    __wrap_sub_0056D6D0();
}

void __wrap_sub_0056E8A0(void)
{
    const uint32_t top = g_esp, ebp = g_ebp, body = g_esi, grid = g_edi;
    const uint32_t frame = (top - 4) & ~15u;
    MEM32(top - 4) = ebp;
    body_bounds(top, frame, body, grid);
    g_ecx = body + 0x40;
    MEM32(frame - 0x64) = grid;
    MEM32(frame - 0x68) = RECOMP_RETADDR;
    g_esp = frame - 0x68;
    g_eax = frame - 0x58;
    __wrap_sub_0056E8F0();
    g_ebp = ebp;
    g_esp = top + 4;
}

void __wrap_sub_0056E540(void)
{
    const uint32_t top = g_esp, ebp = g_ebp, esi = g_esi, body = g_eax, grid = g_edi;
    const uint32_t frame = (top - 4) & ~15u;
    MEM32(top - 4) = ebp;
    MEM32(frame - 0x60) = esi;
    g_esi = body;
    body_bounds(top, frame, body, grid);
    g_esi = body + 0x40;
    MEM32(frame - 0x64) = grid;
    MEM32(frame - 0x68) = RECOMP_RETADDR;
    g_esp = frame - 0x68;
    g_eax = frame - 0x58;
    __wrap_sub_0056E590();
    g_esi = esi;
    g_ebp = ebp;
    g_esp = top + 4;
}

extern void sub_006042B0(void);

/* 0x0056EA50: every body of a list takes bounds from its transform, then its
 * endpoints follow. The old centers wait in a block on the stack, two words
 * per body, behind the frame that the function aligns to 16 bytes. */
void __wrap_sub_0056EA50(void)
{
    const uint32_t top = g_esp;
    const uint32_t ebx = g_ebx, ebp = g_ebp, esi = g_esi, edi = g_edi;
    const uint32_t frame = top - 4, aligned = (top - 12) & ~15u;
    const uint32_t grid = MEM32(top + 4), list = MEM32(top + 8);
    MEM32(top - 4) = ebx;
    MEM32(aligned) = ebp;
    MEM32(aligned + 4) = MEM32(top);
    MEM32(aligned - 0x7c) = esi;
    MEM32(aligned - 0x80) = edi;
    g_ebx = frame;
    g_ebp = aligned;
    g_esi = list;
    g_eax = ((MEM32(list + 0xc) << 3) + 3) & ~3u;
    MEM32(aligned - 0x84) = RECOMP_RETADDR;
    g_esp = aligned - 0x84;
    sub_006042B0();
    const uint32_t q = g_esp;
    MEM32(aligned - 4) = q;
    g_edi = MEM32(list + 4);
    g_eax = q;

    uint32_t pointer = q;
    for (uint32_t node = MEM32(list + 4); node != list; node = MEM32(node + 4)) {
        const uint32_t body = MEM32(node + 8);
        MEM32(pointer) = MEM32(body + 0x80);
        MEM32(pointer + 4) = MEM32(body + 0x90);
        pointer += 8;
        MEM32(aligned - 8) = pointer;
        g_esi = body;
        g_edi = node;
        g_ecx = aligned - 0x70;
        MEM32(q - 4) = grid;
        MEM32(q - 8) = body;
        MEM32(q - 12) = RECOMP_RETADDR;
        g_esp = q - 12;
        __wrap_sub_0052AA70();
        const uint32_t geometry = MEM32(body + 0xbc);
        g_eax = geometry + 8;
        g_ecx = geometry + 0x14;
        g_edx = aligned - 0x70;
        MEM32(q - 4) = g_ecx;
        MEM32(q - 8) = g_eax;
        MEM32(q - 12) = g_edx;
        MEM32(q - 16) = RECOMP_RETADDR;
        g_esp = q - 16;
        g_ecx = aligned - 0x28;
        __wrap_sub_0056D6D0();
        const float *bounds = (const float *)ADDR(aligned - 0x28);
        fo2_sweep_store_bounds(pair_storage(grid), body + 0x40, bounds, round_position);
        MEM64(aligned - 0x10) = (uint64_t)(int64_t)round_position(bounds[5] * 1024.0);
        g_eax = list;
        g_ecx = MEM32(body + 0x8c);
        g_edx = MEM32(body + 0x94);
        g_edi = MEM32(node + 4);
        g_flag_k = FK_CMP;
        g_flag_a = g_edi;
        g_flag_b = list;
        g_flag_cf = g_edi < list;
    }
    if (MEM32(list + 4) != list)
        g_eax = q;
    g_esi = list;
    g_esp = q;
    uint32_t node = MEM32(list + 4);
    g_ecx = node;
    MEM32(aligned - 8) = node;
    g_flag_k = FK_CMP;
    g_flag_a = node;
    g_flag_b = list;
    g_flag_cf = node < list;
    pointer = q;
    while (node != list) {
        const uint32_t body = MEM32(node + 8), box = body + 0x40;
        const int32_t old_x = (int32_t)MEM32(pointer), old_z = (int32_t)MEM32(pointer + 4);
        Fo2EndpointStep steps[4];
        fo2_sweep_bound_steps(pair_storage(grid), box, old_x, old_z, steps);
        const uint32_t cx = MEM32(box + 0x40), hx = MEM32(box + 0x44), cz = MEM32(box + 0x50),
                       hz = MEM32(box + 0x54);
        const uint32_t axis_top = q + 0x30;
        g_esi = box;
        g_ebx = frame;
        g_ebp = aligned;
        g_eax = cx;
        if (!steps[0].upper) {
            g_eax = cx - hx;
            g_edx = grid;
            g_ecx = pointer;
            move_lower(axis_top, grid, g_eax, 0, box);
            g_ecx = cx;
            g_eax = hx + cx;
            g_edx = grid;
            g_ecx = box + 0x10;
            move_upper(axis_top, grid, box + 0x10, g_eax, 0);
        } else {
            g_ecx = hx + cx;
            g_edi = grid;
            g_edx = box + 0x10;
            move_upper(axis_top, grid, box + 0x10, g_ecx, 0);
            g_eax = cx - hx;
            g_edx = hx;
            move_lower(axis_top, grid, g_eax, 0, box);
        }
        g_ecx = pointer;
        g_eax = cz;
        if (!steps[2].upper) {
            g_edi = hz;
            g_edx = grid;
            g_eax = cz - hz;
            g_ecx = pointer;
            move_lower(axis_top, grid, g_eax, 1, box + 0x20);
            g_eax = hz + cz;
            g_edi = cz;
            g_ecx = grid;
            g_esi = box + 0x30;
            move_upper(axis_top, grid, box + 0x30, g_eax, 1);
        } else {
            g_edx = hz + cz;
            g_ecx = grid;
            g_eax = box + 0x30;
            move_upper(axis_top, grid, box + 0x30, g_edx, 1);
            g_edx = cz - hz;
            g_eax = grid;
            move_lower(axis_top, grid, g_edx, 1, box + 0x20);
        }
        const uint32_t next = MEM32(node + 4);
        pointer += 8;
        g_eax = next;
        g_ecx = list;
        g_edx = pointer;
        g_flag_k = FK_CMP;
        g_flag_a = next;
        g_flag_b = list;
        g_flag_cf = next < list;
        MEM32(aligned - 4) = pointer;
        MEM32(aligned - 8) = next;
        node = next;
    }
    g_ebx = ebx;
    g_ebp = ebp;
    g_esi = esi;
    g_edi = edi;
    g_esp = top + 12;
}

void __wrap_sub_0056F1F0(void)
{
    const uint32_t sp = g_esp;
    MEM32(sp - 4) = g_ebx;
    MEM32(sp - 8) = g_edi;
    Fo2PairStorage storage = pair_storage(MEM32(sp + 4));
    const uint32_t old_head = *storage.free_head;
    const Fo2PairRemoval r = fo2_sweep_remove_pair(storage, g_eax, g_edx);
    g_edx = r.other;
    g_flag_cf = 0;
    if (r.pair) {
        MEM32(sp - 12) = g_esi;
        if (r.opposite_has_next)
            MEM32(sp - 16) = g_ebp;
        g_eax = old_head;
        g_ecx = r.pair;
        g_flag_k = FK_DEC;
        g_flag_a = MEM32(r.other + 0x5c) + 1u;
        g_flag_b = 1;
    } else {
        g_eax = r.link;
        g_ecx = r.last_other;
        g_flag_k = r.link ? FK_CMP : FK_TEST;
        g_flag_a = r.link ? r.last_other : 0;
        g_flag_b = r.link ? r.other : 0;
    }
    g_esp += 8;
}

void __wrap_sub_0056E7F0(void)
{
    const uint32_t sp = g_esp, box = MEM32(sp + 4);
    Fo2PairStorage storage = pair_storage(g_eax);
    MEM32(sp - 4) = g_ebx;
    MEM32(sp - 8) = g_ebp;
    MEM32(sp - 12) = g_edi;
    MEM32(sp - 16) = RECOMP_RETADDR;
    MEM32(sp - 20) = g_esi;
    for (unsigned i = 0; i < 4; ++i) {
        const uint32_t endpoint = box + i * sizeof(Fo2SweepEndpoint);
        g_ecx = sweep_node(endpoint)->next;
        sweep_remove(axis_head(g_eax, i / 2), endpoint);
    }
    const bool had_pairs = MEM32(box + 0x58) != 0;
    fo2_sweep_clear_pairs(storage, box);
    if (had_pairs) {
        MEM32(sp - 16) = g_esi;
        g_ecx = MEM32(*storage.free_head);
        g_flag_k = FK_TEST;
    } else {
        g_flag_k = FK_CMP;
    }
    g_eax = g_edx = 0;
    g_flag_a = g_flag_b = g_flag_cf = 0;
    g_esp += 8;
}
