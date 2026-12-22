#include "physics/triangles.h"

/* Packed bytes at TRIANGLES, unpacked records 0x100 bytes later. */
enum { TRIANGLES = 0x12000, TRIANGLE_OUT = TRIANGLES + 0x100, MAX_TRIANGLES = 12 };

static uint32_t triangle_random(void)
{
    static uint32_t state = 0x69BD28;
    state = state * 1664525u + 1013904223u;
    return state ^ state >> 15;
}

static void compare_triangles(int n, const float left[16], const float right[16])
{
    static const struct {
        const char *name;
        void (*lift)(void);
        void (*adapter)(void);
        Fo2TriangleUnpacker *c;
    } formats[] = {
        {"triangles 0", sub_0056CE10, __wrap_sub_0056CE10, fo2_triangles_wide_each},
        {"triangles 1", sub_0056CFA0, __wrap_sub_0056CFA0, fo2_triangles_wide},
        {"triangles 2", sub_0056D120, __wrap_sub_0056D120, fo2_triangles_byte_each},
        {"triangles 3", sub_0056D1C0, __wrap_sub_0056D1C0, fo2_triangles_byte},
        {"triangles 4", sub_0056D250, __wrap_sub_0056D250, fo2_triangles_11bit},
        {"triangles 5", sub_0056D330, __wrap_sub_0056D330, fo2_triangles_5bit},
    };
    for (size_t f = 0; f < sizeof formats / sizeof formats[0]; ++f) {
        reset_guest(left, right);
        unsigned char packed[0x100];
        _Alignas(16) unsigned char expected[0x100];
        for (size_t i = 0; i < sizeof packed; ++i)
            packed[i] = (unsigned char)triangle_random();
        /* Small counts often, including the wide formats' count of zero. */
        const uint32_t count = n < 3 ? (uint32_t)n : triangle_random() % (MAX_TRIANGLES + 1);
        const uint32_t vertex_base = n % 5 == 0 ? 0xfffffff0u : triangle_random();
        const uint32_t block = triangle_random();
        memcpy(memory + TRIANGLES, packed, sizeof packed);
        memset(memory + TRIANGLE_OUT, n & 255, 0x100);
        memcpy(expected, memory + TRIANGLE_OUT, sizeof expected);
        MEM32(STACK + 4) = TRIANGLE_OUT;
        MEM32(STACK + 8) = TRIANGLES;
        MEM32(STACK + 12) = vertex_base;
        MEM32(STACK + 16) = block;
        MEM32(STACK + 20) = count;
        g_eax = 0x13572468;
        g_ecx = 0x24681357;
        g_edx = 0x11223344;
        g_ebx = 0x55667788;
        g_ebp = 0x99aabbcc;
        g_esi = 0x12340000u + n;
        g_edi = 0xddeeff00;
        g_flag_k = FK_CMP;
        g_flag_a = 3;
        g_flag_b = 5;
        g_flag_cf = 1;
        check_adapter(formats[f].name, n, formats[f].lift, formats[f].adapter, TRIANGLES, 0x200);

        Fo2Triangle *end = formats[f].c((Fo2Triangle *)expected, packed, vertex_base, block, count);
        const uint32_t written = (uint32_t)(end - (Fo2Triangle *)expected);
        if (written != (count ? count : f < 2) || g_eax != TRIANGLE_OUT + 16 * written ||
            memcmp(expected, memory + TRIANGLE_OUT, sizeof expected)) {
            fprintf(stderr, "%s case %d: C and lift differ\n", formats[f].name, n);
            exit(EXIT_FAILURE);
        }
        ++comparisons;
    }
}

/* The lifted callers reach the unpackers through the dispatch table. */
uint32_t g_icall_trace[ICALL_TRACE_SIZE], g_icall_from[ICALL_TRACE_SIZE], g_icall_count;
recomp_func_t recomp_lookup(uint32_t va) { (void)va; return NULL; }
recomp_func_t recomp_lookup_import(uint32_t va) { (void)va; return NULL; }
recomp_func_t recomp_lookup_manual(uint32_t va)
{
    switch (va) {
    case 0x0040CFD0: return sub_0040CFD0;
    case 0x0040CFE0: return sub_0040CFE0;
    case 0x00436A30: return sub_00436A30;
    case 0x006035E0: return sub_006035E0;
    case 0x0056CE10: return sub_0056CE10;
    case 0x0056CFA0: return sub_0056CFA0;
    case 0x0056D120: return sub_0056D120;
    case 0x0056D1C0: return sub_0056D1C0;
    case 0x0056D250: return sub_0056D250;
    case 0x0056D330: return sub_0056D330;
    case 0x00a00000: return joint_describe_stub;
    case 0x00a00010: return joint_fill_stub;
    case 0x00a00020: return queue_callback_stub;
    case 0x00a00030: return col_impact_stub;
    case 0x00a00040: return col_joint_stub;
    case 0x00a00050: return np_callback_pre;
    case 0x00a00060: return np_callback_post;
    case 0x00a00070: return np_callback_world;
    case 0x00a00080: return npc_callback_stub;
    case 0x00a00090: return npc_event_stub;
    case 0x00a000a0: return ws_route_callback;
    case 0x00565F10: return ws_route_00565F10;
    case 0x00564A20: return ws_route_00564A20;
    case 0x005692B0: return ws_route_005692B0;
    case 0x00573780: return ws_route_00573780;
    case 0x0056EA50: return ws_route_0056EA50;
    case 0x00565DC0: return ws_route_00565DC0;
    }
    fprintf(stderr, "Unexpected indirect call to 0x%08x\n", va);
    exit(EXIT_FAILURE);
}

/* A mesh with packed bytes at TRIANGLES, its block pairs, and the output. */
enum { MESH = 0x12200, BLOCKS = 0x12240, BLOCK_OUT = 0x12300, MAX_BLOCKS = 4 };

static void compare_triangle_blocks(int n, const float left[16], const float right[16])
{
    _Alignas(16) unsigned char expected[0x400];
    for (int single = 0; single <= 1; ++single) {
        reset_guest(left, right);
        unsigned char packed[0x200];
        for (size_t i = 0; i < sizeof packed; ++i)
            packed[i] = (unsigned char)triangle_random();
        Fo2TriangleBlock blocks[MAX_BLOCKS + 1];
        for (int i = 0; i <= MAX_BLOCKS; ++i) {
            /* Formats 0-5, packed bytes within the first 0x80, counts up to
             * 16 with the high bits of the count field set at times. */
            blocks[i].format_offset = (triangle_random() % 0x80) << 9 | (triangle_random() % 6) << 6 |
                                      (triangle_random() & 63);
            blocks[i].block = (triangle_random() & ~127u) | triangle_random() % 17 |
                              (n % 7 == 0 ? 0x70 : 0);
        }
        const uint32_t count = n < 2 ? (uint32_t)n : triangle_random() % (MAX_BLOCKS + 1);
        const uint32_t limit = n % 11 == 0 ? 0 : triangle_random() % 24;
        const uint32_t vertex_base = triangle_random();
        memcpy(memory + TRIANGLES, packed, sizeof packed);
        memcpy(memory + BLOCKS, blocks, sizeof blocks);
        memset(memory + MESH, 0x77, 0x40);
        MEM32(MESH + 0x38) = TRIANGLES;
        MEM32(MESH + 0x3c) = vertex_base;
        memset(memory + BLOCK_OUT, n & 255, sizeof expected);
        memcpy(expected, memory + BLOCK_OUT, sizeof expected);
        g_eax = 0x13572468;
        g_edx = 0x11223344;
        g_ebp = 0x99aabbcc;
        g_esi = 0x12340000u + n;
        g_flag_k = FK_CMP;
        g_flag_a = 3;
        g_flag_b = 5;
        g_flag_cf = 1;
        uint32_t written;
        if (single) {
            const uint32_t i = n % MAX_BLOCKS;
            g_ecx = BLOCKS + 8 * i;
            g_edi = MESH;
            g_ebx = limit;
            MEM32(STACK + 4) = BLOCK_OUT;
            check_adapter("triangle block", n, sub_0056D490, __wrap_sub_0056D490, TRIANGLES, 0x700);
            written = fo2_unpack_triangle_block((Fo2Triangle *)expected, &blocks[i], packed, vertex_base, limit);
        } else {
            g_ecx = MESH;
            g_ebx = 0x55667788;
            g_edi = 0xddeeff00;
            MEM32(STACK + 4) = BLOCK_OUT;
            MEM32(STACK + 8) = BLOCKS;
            MEM32(STACK + 12) = count;
            MEM32(STACK + 16) = limit;
            check_adapter("triangle blocks", n, sub_0056D3D0, __wrap_sub_0056D3D0, TRIANGLES, 0x700);
            written = fo2_unpack_triangle_blocks((Fo2Triangle *)expected, blocks, count, packed,
                                                 vertex_base, limit);
        }
        if (g_eax != written || memcmp(expected, memory + BLOCK_OUT, sizeof expected)) {
            fprintf(stderr, "triangle block%s case %d: C and lift differ\n", single ? "" : "s", n);
            exit(EXIT_FAILURE);
        }
        ++comparisons;
    }
}
