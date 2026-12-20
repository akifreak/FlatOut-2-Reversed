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
