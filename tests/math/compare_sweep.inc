#include "physics/sweep.h"

/* The lifted lists hold 32-bit addresses. Convert native pointers back
 * to marker or endpoint addresses only at the comparison boundary. */
enum { GRID = 0x10000, SWEEP_BOX = 0x11000, SWEEP_NODE = 0x11100 };

static uint32_t node_address(const Fo2Sweep *grid, int axis, const Fo2SweepNode *node)
{
    if (!node) return 0;
    if (node->box) return SWEEP_NODE;
    return GRID + 0x48 + axis * 0x400 + 16 * (node - grid->markers[axis]);
}

static void check_sweep_list(const Fo2Sweep *grid, int axis, int n)
{
    uint32_t addr = MEM32(GRID + 0x40 + axis * 4);
    int count = 0;
    for (const Fo2SweepNode *p = grid->head[axis]; p; p = p->next) {
        if (++count > 65 || addr != node_address(grid, axis, p) ||
            MEM32(addr) != (uint32_t)p->position ||
            MEM32(addr + 4) != node_address(grid, axis, p->prev) ||
            MEM32(addr + 8) != node_address(grid, axis, p->next) ||
            MEM32(addr + 12) != (p->box ? SWEEP_BOX + 2 : 0)) {
            fprintf(stderr, "Sweep list %d, case %d, node %d differs\n", axis, n, count);
            exit(EXIT_FAILURE);
        }
        addr = MEM32(addr + 8);
    }
    if (addr || count < 64) abort();
    ++comparisons;
}

static void compare_sweep(int n, const float left[16], const float right[16])
{
    float out[6];
    reset_guest(left, right);
    g_ecx = OUT;
    MEM32(STACK + 4) = LEFT;
    MEM32(STACK + 8) = RIGHT;
    MEM32(STACK + 12) = RIGHT + 12;
    sub_0056D6D0();
    fo2_transform_bounds(out, left, right, right + 3);
    check_values("bounds", n, OUT, out, 6);

    Fo2Sweep grid;
    reset_guest(left, right);
    memset(memory + GRID, 0x5a, 0x870);
    g_eax = GRID;
    sub_0056E180();
    fo2_sweep_init(&grid);
    if (!n) {
        check("sweep transform", n, GRID, grid.transform);
        check_sweep_list(&grid, 0, n);
        check_sweep_list(&grid, 1, n);
        const uint32_t pool[] = {grid.free_pair, grid.pair_size, grid.pair_capacity,
                                 grid.unknown_864, grid.unknown_868, grid.unknown_86c};
        if (memcmp(memory + GRID + 0x858, pool, sizeof pool)) abort();
    }

    const float span = 1.0f + fabsf(left[1]) * 8.0f;
    reset_guest(left, right);
    g_esi = GRID;
    memcpy(memory + STACK + 4, &span, sizeof span);
    sub_0056E210();
    fo2_sweep_reset_markers(&grid, span);
    check_values("sweep offset", n, GRID + 0x848, grid.offset, 2);
    check_values("sweep spacing", n, GRID + 0x850, grid.inverse_spacing, 2);

    const int axis = n % 2;
    const int32_t pos = (int32_t)nearbyint(left[0] * 1024.0);
    reset_guest(left, right);
    g_eax = axis;
    g_edx = GRID;
    MEM32(STACK + 4) = pos;
    sub_0056E4E0();
    Fo2SweepNode *hint = fo2_sweep_marker(&grid, axis, pos);
    if (g_eax != node_address(&grid, axis, hint)) abort();
    ++comparisons;

    reset_guest(left, right);
    g_eax = node_address(&grid, axis, hint);
    g_edx = pos;
    MEM32(STACK + 4) = GRID;
    MEM32(STACK + 8) = axis;
    sub_0056E480();
    if (g_eax != node_address(&grid, axis, fo2_sweep_find(&grid, axis, hint, pos))) abort();
    ++comparisons;

    const Fo2SweepBox box = {{pos - 1024, 0, 0}, {1024, 1024, 1024}, 42};
    Fo2SweepNode node = {.position = pos, .box = &box, .upper = true};
    reset_guest(left, right);
    MEM32(SWEEP_NODE) = pos;
    MEM32(SWEEP_NODE + 12) = SWEEP_BOX | 2;
    for (int i = 0; i < 3; ++i) {
        MEM32(SWEEP_BOX + 0x40 + 8*i) = box.center[i];
        MEM32(SWEEP_BOX + 0x44 + 8*i) = box.half_size[i];
    }
    MEM32(SWEEP_BOX + 0x6c) = box.handle;
    g_ecx = SWEEP_NODE;
    g_eax = node_address(&grid, axis, hint);
    MEM32(STACK + 4) = GRID;
    MEM32(STACK + 8) = axis;
    sub_0056EFB0();
    fo2_sweep_insert(&grid, axis, hint, &node);
    check_sweep_list(&grid, axis, n);

    reset_guest(left, right);
    const float point[3] = {left[0] - 1.0f, right[1], right[2]};
    const float radius = 0.5f;
    MEM32(STACK + 4) = GRID;
    MEM32(STACK + 8) = OUT;
    MEM32(STACK + 12) = 1;
    memcpy(memory + STACK + 16, point, sizeof point);
    memcpy(memory + STACK + 28, &radius, sizeof radius);
    sub_0056E2F0();
    uint32_t handle;
    const uint32_t count = fo2_sweep_query(&grid, &handle, 1, point, radius);
    if (count != g_eax || (count && handle != MEM32(OUT))) {
        fprintf(stderr, "Sweep query %d: C %u, lift %u\n", n, count, g_eax);
        exit(EXIT_FAILURE);
    }
    ++comparisons;

    reset_guest(left, right);
    g_eax = SWEEP_NODE;
    g_edi = GRID;
    g_ebx = axis;
    sub_0056F060();
    fo2_sweep_remove(&grid, axis, &node);
    if (node.prev || node.next || MEM32(SWEEP_NODE + 4) || MEM32(SWEEP_NODE + 8)) abort();
    check_sweep_list(&grid, axis, n);
}
