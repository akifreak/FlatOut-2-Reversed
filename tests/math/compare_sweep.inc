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

/* Lay out the 1024 possible overlap graphs on five boxes. Appending
 * edges in lexicographic order keeps each neighbor list sorted. An odd
 * case has a spare record. Otherwise the pool is empty and grows by four
 * records, in a block that lies just after the compared grid. */
enum { BOXES = GRID + 0x900, PAIRS = GRID + 0xc00, END = GRID + 0xe00, BLOCK = END, BLOCK_END = GRID + 0xf00 };

static void build_pairs(int n, uint32_t box[5])
{
    uint32_t tail[5] = {0};
    memset(memory + GRID, 0, BLOCK_END - GRID);
    MEM32(GRID + 0x858) = n & 1 ? END - 32 : 0;
    MEM32(GRID + 0x85c) = 28;
    MEM32(GRID + 0x860) = 4;
    MEM32(GRID + 0x86c) = 1 + (n >> 1 & 1);
    for (unsigned i = 0; i < 5; ++i)
        box[i] = BOXES + 0x80 * i;
    unsigned bit = 0;
    for (unsigned i = 0; i < 5; ++i) {
        for (unsigned j = i + 1; j < 5; ++j, ++bit) {
            if (!(n & (1 << bit))) continue;
            uint32_t pair = PAIRS + bit * 28;
            for (unsigned side = 0; side < 2; ++side) {
                unsigned owner = side ? j : i;
                uint32_t link = pair + 4 + side * 12;
                MEM32(link) = box[side ? i : j] | side;
                MEM32(link + 8) = tail[owner];
                if (tail[owner]) MEM32(tail[owner] + 4) = link;
                else MEM32(box[owner] + 0x58) = link;
                tail[owner] = link;
                ++MEM32(box[owner] + 0x5c);
            }
        }
    }
}

/* Add each ordered pair to each graph, listed or not. The lifted refill
 * (sub_0054D260) grows an empty pool and calls a malloc stand-in that
 * hands out BLOCK. */
static void compare_sweep_add_pair(int n, const float left[16], const float right[16])
{
    if (n >= 1024) return;
    for (unsigned i = 0; i < 5; ++i) {
        for (unsigned j = 0; j < 5; ++j) {
            if (i == j) continue;
            uint32_t box[5];
            build_pairs(n, box);
            reset_guest(left, right);
            g_ebx = 0x13572468;
            g_ebp = 0x76543210;
            g_esi = 0x12345678;
            g_edi = 0x9abcdef0;
            g_edx = 0x0badf00d;
            memset(memory + STACK - 96, 0x5a, 96);
            g_eax = GRID;
            MEM32(STACK + 4) = box[i];
            MEM32(STACK + 8) = box[j];
            check_adapter("add sweep pair", n, sub_0056F090, __wrap_sub_0056F090,
                          GRID, BLOCK_END - GRID);
        }
    }
}

/* Five boxes with endpoints on both axes between two sentinels, random
 * extents, categories and groups, and the pair graph of build_pairs.
 * Spare records fill the pool so that no add needs the refill. */
enum { SENTINELS = GRID + 0x100 };

static uint32_t scene_random(uint32_t *state)
{
    *state = *state * 1664525u + 1013904223u;
    return *state >> 8;
}

static void build_sweep_scene(int n, uint32_t box[5], uint32_t *state)
{
    build_pairs(n, box);
    *state = 0x1234567u + (uint32_t)n * 7919u;
    for (unsigned i = 0; i < 8; ++i)
        MEM32(BLOCK + 32 * i) = i < 7 ? BLOCK + 32 * (i + 1) : 0;
    MEM32(GRID + 0x858) = BLOCK;
    uint32_t order[2][12];
    unsigned count[2] = {0, 0};
    int32_t position[2][12];
    for (unsigned i = 0; i < 5; ++i) {
        MEM32(box[i] + 0x60) = 1u << scene_random(state) % 3;
        MEM32(box[i] + 0x64) = scene_random(state) % 8;
        MEM32(box[i] + 0x68) = scene_random(state) % 3;
        for (unsigned axis = 0; axis < 2; ++axis) {
            const int32_t center = (int32_t)(scene_random(state) % 41) - 20;
            const int32_t half = (int32_t)(scene_random(state) % 6);
            MEM32(box[i] + 0x40 + axis * 16) = (uint32_t)center;
            MEM32(box[i] + 0x44 + axis * 16) = (uint32_t)half;
            for (unsigned upper = 0; upper < 2; ++upper) {
                const uint32_t node = box[i] + axis * 32 + upper * 16;
                const int32_t at = center + (upper ? half : -half);
                MEM32(node) = (uint32_t)at;
                MEM32(node + 12) = box[i] | (upper ? 2 : 1);
                unsigned k = count[axis]++;
                while (k && position[axis][k - 1] > at) {
                    order[axis][k] = order[axis][k - 1];
                    position[axis][k] = position[axis][k - 1];
                    --k;
                }
                order[axis][k] = node;
                position[axis][k] = at;
            }
        }
    }
    for (unsigned axis = 0; axis < 2; ++axis) {
        const uint32_t low = SENTINELS + axis * 0x40, high = low + 16;
        MEM32(low) = (uint32_t)-100000;
        MEM32(high) = 100000;
        uint32_t chain[12];
        chain[0] = low;
        for (unsigned k = 0; k < 10; ++k)
            chain[k + 1] = order[axis][k];
        chain[11] = high;
        for (unsigned k = 0; k < 12; ++k) {
            MEM32(chain[k] + 4) = k ? chain[k - 1] : 0;
            MEM32(chain[k] + 8) = k < 11 ? chain[k + 1] : 0;
        }
        MEM32(GRID + 0x40 + axis * 4) = low;
    }
}

/* Move every endpoint to a new position, up, down and in place. The
 * lifted pair routines run inside both calls. */
static void compare_sweep_moves(int n, const float left[16], const float right[16])
{
    if (n >= 1024) return;
    for (unsigned i = 0; i < 5; ++i) {
        for (unsigned axis = 0; axis < 2; ++axis) {
            for (unsigned upper = 0; upper < 2; ++upper) {
                uint32_t box[5], state;
                build_sweep_scene(n, box, &state);
                state += i * 31 + axis * 7 + upper;
                const uint32_t endpoint = box[i] + axis * 32 + upper * 16;
                int32_t position = (int32_t)(scene_random(&state) % 61) - 30;
                if (!(state & 3)) position = (int32_t)MEM32(endpoint);
                reset_guest(left, right);
                g_ebx = 0x13572468;
                g_ebp = 0x76543210;
                g_esi = 0x12345678;
                g_edi = 0x9abcdef0;
                g_ecx = 0x0c0ffee0;
                g_edx = 0x0badf00d;
                memset(memory + STACK - 160, 0x5a, 160);
                MEM32(STACK + 4) = GRID;
                if (upper) {
                    MEM32(STACK + 8) = endpoint;
                    MEM32(STACK + 12) = (uint32_t)position;
                    MEM32(STACK + 16) = axis;
                    check_adapter("move upper endpoint", n, sub_0056EE30, __wrap_sub_0056EE30,
                                  GRID, BLOCK_END - GRID);
                } else {
                    g_edi = endpoint;
                    MEM32(STACK + 8) = (uint32_t)position;
                    MEM32(STACK + 12) = axis;
                    check_adapter("move lower endpoint", n, sub_0056EC90, __wrap_sub_0056EC90,
                                  GRID, BLOCK_END - GRID);
                }
            }
        }
    }
}

/* Give a box new bounds, near its old ones and far from them, with every
 * rounding mode. The moves inside run the lifted pair routines. */
static void compare_sweep_bounds(int n, const float left[16], const float right[16])
{
    {
        const unsigned i = (unsigned)n % 5;
        uint32_t box[5], state;
        build_sweep_scene(n, box, &state);
        state += (uint32_t)n * 131u;
        float bounds[6];
        for (unsigned k = 0; k < 3; ++k) {
            const int32_t center = (int32_t)MEM32(box[i] + 0x40 + (k == 2 ? 16 : k * 8));
            bounds[k] = ((float)center + (int32_t)(scene_random(&state) % 17) - 8) / 1024.0f;
            bounds[3 + k] = (float)(scene_random(&state) % 7) / 1024.0f + 0.25f / 1024.0f;
        }
        memcpy(memory + LEFT, bounds, sizeof bounds);
        reset_guest(left, right);
        memcpy(memory + LEFT, bounds, sizeof bounds);
        g_fpu_cw = (n % 4) << 10;
        g_eax = LEFT;
        g_ecx = box[i];
        g_ebx = 0x13572468;
        g_ebp = 0x76543210;
        g_esi = 0x12345678;
        g_edi = 0x9abcdef0;
        g_edx = 0x0badf00d;
        memset(memory + STACK - 200, 0x5a, 200);
        MEM32(STACK + 4) = GRID;
        check_adapter("move sweep box", n, sub_0056E8F0, __wrap_sub_0056E8F0,
                      GRID, BLOCK_END - GRID);
    }
}

/* Insert a box into a sweep that holds four others. The lifted game builds
 * that sweep, with its markers and pairs, so that the scan has work to do. */
static void compare_sweep_place(int n, const float left[16], const float right[16])
{
    enum { BOXES5 = GRID + 0x900 };
    uint32_t box[5], state = 0x2468ace + (uint32_t)n * 977u;
    float bounds[5][6];
    memset(memory + GRID, 0, BLOCK_END - GRID);
    reset_guest(left, right);
    g_eax = GRID;
    g_esi = 0x1234abcd;
    g_edi = 0xabcdef01;
    sub_0056E180();
    MEM32(GRID + 0x858) = BLOCK;
    MEM32(GRID + 0x85c) = 28;
    MEM32(GRID + 0x860) = 4;
    MEM32(GRID + 0x86c) = 1;
    for (unsigned i = 0; i < 8; ++i)
        MEM32(BLOCK + 32 * i) = i < 7 ? BLOCK + 32 * (i + 1) : 0;
    for (unsigned i = 0; i < 5; ++i) {
        box[i] = BOXES5 + 0x80 * i;
        MEM32(box[i] + 0x60) = 1u << scene_random(&state) % 3;
        MEM32(box[i] + 0x64) = scene_random(&state) % 8;
        MEM32(box[i] + 0x68) = scene_random(&state) % 3;
        for (unsigned k = 0; k < 3; ++k) {
            bounds[i][k] = (float)((int32_t)(scene_random(&state) % 41) - 20) / 1024.0f;
            bounds[i][3 + k] = (float)(scene_random(&state) % 6) / 1024.0f;
        }
    }
    const unsigned target = (unsigned)n % 5;
    for (unsigned i = 0; i < 5; ++i) {
        if (i == target) continue;
        reset_guest(left, right);
        memcpy(memory + LEFT, bounds[i], sizeof bounds[i]);
        g_eax = LEFT;
        g_esi = box[i];
        MEM32(STACK + 4) = GRID;
        sub_0056E590();
    }
    reset_guest(left, right);
    memcpy(memory + LEFT, bounds[target], sizeof bounds[target]);
    g_fpu_cw = (n % 4) << 10;
    g_eax = LEFT;
    g_esi = box[target];
    g_ebx = 0x13572468;
    g_ebp = 0x76543210;
    g_edi = 0x9abcdef0;
    g_ecx = 0x0c0ffee0;
    g_edx = 0x0badf00d;
    memset(memory + STACK - 200, 0x5a, 200);
    MEM32(STACK + 4) = GRID;
    check_adapter("place sweep box", n, sub_0056E590, __wrap_sub_0056E590,
                  GRID, BLOCK_END - GRID);
}

/* The wrappers that insert and update a body. The body sits behind the four
 * boxes of a lifted sweep; its transform and geometry decide the bounds. */
static void compare_sweep_body(int n, const float left[16], const float right[16], bool update)
{
    enum { BOXES5 = GRID + 0x900, BODY = GRID + 0xf00, GEOMETRY = BODY + 0x100, BODY_END = GRID + 0x1000 };
    uint32_t state = 0x13579bd + (uint32_t)n * 613u;
    float bounds[6];
    memset(memory + GRID, 0, BODY_END - GRID);
    reset_guest(left, right);
    g_eax = GRID;
    sub_0056E180();
    MEM32(GRID + 0x858) = BLOCK;
    MEM32(GRID + 0x85c) = 28;
    MEM32(GRID + 0x860) = 4;
    MEM32(GRID + 0x86c) = 1;
    for (unsigned i = 0; i < 8; ++i)
        MEM32(BLOCK + 32 * i) = i < 7 ? BLOCK + 32 * (i + 1) : 0;
    for (unsigned i = 0; i < 5; ++i) {
        const uint32_t box = i < 4 ? BOXES5 + 0x80 * i : BODY + 0x40;
        MEM32(box + 0x60) = 1u << scene_random(&state) % 3;
        MEM32(box + 0x64) = scene_random(&state) % 8;
        MEM32(box + 0x68) = scene_random(&state) % 3;
        for (unsigned k = 0; k < 3; ++k) {
            bounds[k] = (float)((int32_t)(scene_random(&state) % 41) - 20) / 1024.0f;
            bounds[3 + k] = (float)(scene_random(&state) % 6) / 1024.0f;
        }
        if (i == 4 && !update) break;
        reset_guest(left, right);
        memcpy(memory + LEFT, bounds, sizeof bounds);
        g_eax = LEFT;
        g_esi = box;
        MEM32(STACK + 4) = GRID;
        sub_0056E590();
    }
    float geometry[6];
    for (unsigned k = 0; k < 3; ++k) {
        geometry[k] = (float)((int32_t)(scene_random(&state) % 41) - 20) / 1024.0f;
        geometry[3 + k] = (float)(scene_random(&state) % 6) / 1024.0f;
    }
    memcpy(memory + GRID, n % 2 ? left : right, 64);
    memcpy(memory + BODY, n % 2 ? right : left, 64);
    memcpy(memory + GEOMETRY + 8, geometry, sizeof geometry);
    MEM32(BODY + 0xbc) = GEOMETRY;
    reset_guest(left, right);
    g_fpu_cw = (n % 4) << 10;
    g_esi = update ? BODY : 0x12345678;
    g_eax = BODY;
    g_edi = GRID;
    g_ebx = 0x13572468;
    g_ebp = 0x76543210;
    g_ecx = 0x0c0ffee0;
    g_edx = 0x0badf00d;
    memset(memory + STACK - 300, 0x5a, 300);
    if (update)
        check_adapter("update sweep body", n, sub_0056E8A0, __wrap_sub_0056E8A0,
                      GRID, BODY_END - GRID);
    else
        check_adapter("insert sweep body", n, sub_0056E540, __wrap_sub_0056E540,
                      GRID, BODY_END - GRID);
}

/* The batch update of a list of bodies. Up to four bodies sit in a lifted
 * sweep. Their transforms and geometry give bounds that differ from the
 * stored ones, so endpoints move and pairs come and go. */
static void compare_sweep_list(int n, const float left[16], const float right[16])
{
    enum { BODIES = GRID + 0x1000, LIST = GRID + 0x1900, LIST_END = GRID + 0x1a00 };
    uint32_t state = 0x7bd5a31 + (uint32_t)n * 1213u;
    const unsigned count = (unsigned)n % 5 > 3 ? 4u : (unsigned)n % 5;
    memset(memory + GRID, 0, LIST_END - GRID);
    reset_guest(left, right);
    g_eax = GRID;
    sub_0056E180();
    MEM32(GRID + 0x858) = BLOCK;
    MEM32(GRID + 0x85c) = 28;
    MEM32(GRID + 0x860) = 4;
    MEM32(GRID + 0x86c) = 1;
    for (unsigned i = 0; i < 8; ++i)
        MEM32(BLOCK + 32 * i) = i < 7 ? BLOCK + 32 * (i + 1) : 0;
    memcpy(memory + GRID, n % 2 ? left : right, 64);
    MEM32(LIST) = LIST + 0x20 * count;
    MEM32(LIST + 4) = count ? LIST + 0x20 : LIST;
    MEM32(LIST + 0xc) = count;
    for (unsigned i = 0; i < count; ++i) {
        const uint32_t body = BODIES + 0x200 * i, box = body + 0x40, node = LIST + 0x20 * (i + 1);
        float bounds[6], geometry[6];
        MEM32(node) = i ? node - 0x20 : LIST;
        MEM32(node + 4) = i + 1 < count ? node + 0x20 : LIST;
        MEM32(node + 8) = body;
        MEM32(box + 0x60) = 1u << scene_random(&state) % 3;
        MEM32(box + 0x64) = scene_random(&state) % 8;
        MEM32(box + 0x68) = scene_random(&state) % 3;
        for (unsigned k = 0; k < 3; ++k) {
            bounds[k] = (float)((int32_t)(scene_random(&state) % 41) - 20) / 1024.0f;
            bounds[3 + k] = (float)(scene_random(&state) % 6) / 1024.0f;
            geometry[k] = (float)((int32_t)(scene_random(&state) % 41) - 20) / 1024.0f;
            geometry[3 + k] = (float)(scene_random(&state) % 6) / 1024.0f;
        }
        reset_guest(left, right);
        memcpy(memory + LEFT, bounds, sizeof bounds);
        g_eax = LEFT;
        g_esi = box;
        MEM32(STACK + 4) = GRID;
        sub_0056E590();
        memcpy(memory + body, i % 2 ? left : right, 64);
        memcpy(memory + body + 0x108, geometry, sizeof geometry);
        MEM32(body + 0xbc) = body + 0x100;
    }
    reset_guest(left, right);
    g_fpu_cw = (n % 4) << 10;
    g_ebx = 0x13572468;
    g_ebp = 0x76543210;
    g_esi = 0x12345678;
    g_edi = 0x9abcdef0;
    g_ecx = 0x0c0ffee0;
    g_edx = 0x0badf00d;
    memset(memory + STACK - 600, 0x5a, 600);
    MEM32(STACK + 4) = GRID;
    MEM32(STACK + 8) = LIST;
    check_adapter("update sweep bodies", n, sub_0056EA50, __wrap_sub_0056EA50,
                  GRID, LIST_END - GRID);
}

static void compare_sweep_pairs(int n, const float left[16], const float right[16])
{
    uint32_t box[5];
    compare_sweep_add_pair(n, left, right);
    compare_sweep_moves(n, left, right);
    compare_sweep_bounds(n, left, right);
    compare_sweep_place(n, left, right);
    compare_sweep_body(n, left, right, false);
    compare_sweep_body(n, left, right, true);
    compare_sweep_list(n, left, right);
    build_pairs(n, box);

    reset_guest(left, right);
    g_ebx = 0x13572468;
    g_ebp = 0x76543210;
    g_esi = 0x12345678;
    g_edi = 0x9abcdef0;
    memset(memory + STACK - 24, 0x5a, 24);
    const unsigned i = (unsigned)n % 5, j = (i + 1 + (unsigned)n / 5 % 4) % 5;
    g_eax = box[i];
    g_edx = box[j];
    MEM32(STACK + 4) = GRID;
    check_adapter("remove sweep pair", n, sub_0056F1F0, __wrap_sub_0056F1F0, GRID, BLOCK_END - GRID);

    /* Each axis starts with a lower and upper endpoint. Vary whether
     * unrelated nodes precede and follow the retiring box. */
    for (unsigned axis = 0; axis < 2; ++axis) {
        uint32_t lower = box[i] + axis * 32, upper = lower + 16;
        uint32_t prev = n & (1 << axis) ? GRID + 0x48 + axis * 32 : 0;
        uint32_t next = n & (4 << axis) ? GRID + 0x58 + axis * 32 : 0;
        MEM32(GRID + 0x40 + axis * 4) = prev ? prev : lower;
        if (prev) MEM32(prev + 8) = lower;
        MEM32(lower + 4) = prev;
        MEM32(lower + 8) = upper;
        MEM32(upper + 4) = lower;
        MEM32(upper + 8) = next;
        if (next) MEM32(next + 4) = upper;
    }
    g_esp = STACK;
    g_eax = GRID;
    MEM32(STACK + 4) = box[i];
    check_adapter("remove sweep box", n, sub_0056E7F0, __wrap_sub_0056E7F0, GRID, BLOCK_END - GRID);
}

static void compare_sweep(int n, const float left[16], const float right[16])
{
    compare_sweep_pairs(n, left, right);
    float out[6];
    reset_guest(left, right);
    const uint32_t bounds = n % 2 ? RIGHT : OUT;
    g_ecx = bounds;
    MEM32(STACK + 4) = LEFT;
    MEM32(STACK + 8) = RIGHT;
    MEM32(STACK + 12) = RIGHT + 12;
    check_adapter("bounds", n, sub_0056D6D0, __wrap_sub_0056D6D0, LEFT, OUT + 64 - LEFT);
    fo2_transform_bounds(out, left, right, right + 3);
    check_values("bounds", n, bounds, out, 6);

    Fo2Sweep grid;
    reset_guest(left, right);
    memset(memory + GRID, 0x5a, 0x870);
    g_eax = GRID;
    g_fpu_cw = (n % 4) << 10;
    g_esi = 0x1234abcd;
    g_edi = 0xabcdef01;
    check_adapter("sweep init", n, sub_0056E180, __wrap_sub_0056E180, GRID, 0x870);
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
    if (n % 4) {
        g_fpu_cw = (n % 4) << 10;
        memcpy(memory + STACK + 4, &span, sizeof span);
        check_adapter("sweep rounding", n, sub_0056E210, __wrap_sub_0056E210, GRID, 0x870);
        reset_guest(left, right);
        g_esi = GRID;
    }
    memcpy(memory + STACK + 4, &span, sizeof span);
    g_edi = 0xabcdef01;
    check_adapter("sweep reset", n, sub_0056E210, __wrap_sub_0056E210, GRID, 0x870);
    fo2_sweep_reset_markers(&grid, span);
    check_values("sweep offset", n, GRID + 0x848, grid.offset, 2);
    check_values("sweep spacing", n, GRID + 0x850, grid.inverse_spacing, 2);

    const int axis = n % 2;
    const int32_t pos = (int32_t)nearbyint(left[0] * 1024.0);
    reset_guest(left, right);
    g_eax = axis;
    g_edx = GRID;
    MEM32(STACK + 4) = pos;
    g_edi = 0xabcdef01;
    check_adapter("sweep marker", n, sub_0056E4E0, __wrap_sub_0056E4E0, GRID, 0x870);
    Fo2SweepNode *hint = fo2_sweep_marker(&grid, axis, pos);
    if (g_eax != node_address(&grid, axis, hint)) abort();
    ++comparisons;

    reset_guest(left, right);
    g_eax = n % 5 ? node_address(&grid, axis, hint) : 0;
    g_edx = pos;
    MEM32(STACK + 4) = GRID;
    MEM32(STACK + 8) = axis;
    g_esi = 0x1234abcd;
    check_adapter("sweep find", n, sub_0056E480, __wrap_sub_0056E480,
                  GRID, SWEEP_NODE + 16 - GRID);
    if (g_eax != node_address(&grid, axis, fo2_sweep_find(&grid, axis, n % 5 ? hint : NULL, pos))) abort();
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
    g_eax = n % 5 ? node_address(&grid, axis, hint) : 0;
    MEM32(STACK + 4) = GRID;
    MEM32(STACK + 8) = axis;
    g_esi = 0x1234abcd;
    check_adapter("sweep insert", n, sub_0056EFB0, __wrap_sub_0056EFB0,
                  GRID, SWEEP_NODE + 16 - GRID);
    fo2_sweep_insert(&grid, axis, n % 5 ? hint : NULL, &node);
    check_sweep_list(&grid, axis, n);

    reset_guest(left, right);
    if (n % 3 == 2) {
        memcpy(grid.transform, left, sizeof grid.transform);
        memcpy(memory + GRID, left, sizeof grid.transform);
    }
    const float point[3] = {left[0] - 1.0f, right[1], right[2]};
    const float radius = n % 7 ? 0.5f : 20.25f;
    MEM32(STACK + 4) = GRID;
    MEM32(STACK + 8) = SWEEP_NODE + 16;
    /* The guest writes before checking the limit. Reserve space even
     * for capacity zero and compare that path to a single native slot. */
    MEM32(STACK + 12) = n % 3;
    MEM32(SWEEP_NODE + 16) = 0xabcdef01;
    MEM32(SWEEP_NODE + 20) = 0x12345678;
    memcpy(memory + STACK + 16, point, sizeof point);
    memcpy(memory + STACK + 28, &radius, sizeof radius);
    check_adapter("sweep query", n, sub_0056E2F0, __wrap_sub_0056E2F0,
                  GRID, SWEEP_NODE + 24 - GRID);
    uint32_t handle;
    const uint32_t count = fo2_sweep_query(&grid, &handle, 1, point, radius);
    if (MEM32(SWEEP_NODE + 20) != 0x12345678) abort();
    if (count != g_eax || (count && handle != MEM32(SWEEP_NODE + 16))) {
        fprintf(stderr, "Sweep query %d: C %u, lift %u\n", n, count, g_eax);
        exit(EXIT_FAILURE);
    }
    ++comparisons;

    reset_guest(left, right);
    g_eax = SWEEP_NODE;
    g_edi = GRID;
    g_ebx = axis;
    g_esi = 0x1234abcd;
    check_adapter("sweep remove", n, sub_0056F060, __wrap_sub_0056F060,
                  GRID, SWEEP_NODE + 16 - GRID);
    fo2_sweep_remove(&grid, axis, &node);
    if (node.prev || node.next || MEM32(SWEEP_NODE + 4) || MEM32(SWEEP_NODE + 8)) abort();
    check_sweep_list(&grid, axis, n);
}
