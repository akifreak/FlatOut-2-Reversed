#include "vehicle/wheel.h"

enum { WHEEL = 0x4000, NODE = 0x4400 };

/* Finite floats of varied magnitude, so no NaN payload can differ. */
static void fill_wheel(Fo2Wheel *wheel, int n)
{
    uint32_t state = 0x44D940u + (uint32_t)n * 2654435761u;
    float *f = (float *)wheel;
    for (size_t i = 0; i < sizeof *wheel / sizeof *f; ++i) {
        state = state * 1664525u + 1013904223u;
        /* Exponent from the high bits: the low bits repeat every 16 steps. */
        f[i] = ldexpf((float)((int)((state >> 4) & 0xffffff) - 0x800000) * 0x1p-23f,
                      (int)(state >> 28) - 6);
    }
}

static void check_wheel(const char *name, int n, const Fo2Wheel *wheel)
{
    const unsigned char *expected = memory + WHEEL, *actual = (const unsigned char *)wheel;
    for (size_t i = 0; i < sizeof *wheel; i += 4) {
        if (memcmp(actual + i, expected + i, 4)) {
            float a, e;
            memcpy(&a, actual + i, 4);
            memcpy(&e, expected + i, 4);
            fprintf(stderr, "%s case %d, wheel +0x%zX: C %a, lift %a\n", name, n, i, a, e);
            exit(EXIT_FAILURE);
        }
    }
    ++comparisons;
}

static void compare_wheel(int n, const float left[16], const float right[16])
{
    _Static_assert(sizeof(Fo2Wheel) <= NODE - WHEEL, "wheel overlaps node");
    Fo2Wheel wheel;

    /* 0x0044DBF0: ECX points 0xF0 bytes into the wheel. */
    fill_wheel(&wheel, n);
    reset_guest(left, right);
    memcpy(memory + WHEEL, &wheel, sizeof wheel);
    g_ecx = WHEEL + 0xF0;
    check_adapter("wheel reset", n, sub_0044DBF0, __wrap_sub_0044DBF0, WHEEL, sizeof wheel);
    fo2_wheel_reset(&wheel);
    check_wheel("wheel reset", n, &wheel);

    /* 0x0044D940: the wheel in ESI, mass, moment of inertia and radius on
     * the stack. Positive values as the vehicle supplies them. */
    const float mass = fabsf(left[0]) + 0.5f;
    const float inertia = fabsf(left[1]) + 0.01f;
    const float radius = fabsf(left[2]) + 0.05f;
    fill_wheel(&wheel, n + 1);
    reset_guest(left, right);
    memcpy(memory + WHEEL, &wheel, sizeof wheel);
    memcpy(memory + STACK + 4, &mass, 4);
    memcpy(memory + STACK + 8, &inertia, 4);
    memcpy(memory + STACK + 12, &radius, 4);
    g_esi = WHEEL;
    check_adapter("wheel setup", n, sub_0044D940, __wrap_sub_0044D940, WHEEL, sizeof wheel);
    fo2_wheel_setup(&wheel, mass, inertia, radius);
    check_wheel("wheel setup", n, &wheel);

    /* 0x0044DB20: the wheel in EAX. The node's local transform keeps its
     * translation. A detached wheel or a missing node changes nothing. */
    fill_wheel(&wheel, n + 2);
    wheel.detached = n % 7 == 0;
    wheel.node_address = n % 5 == 0 ? 0 : NODE;
    wheel.tilt_factor = remainderf(left[3], 2);
    wheel.spin_angle = remainderf(left[4], 8);
    float transform[16];
    memcpy(transform, right, sizeof transform);
    reset_guest(left, right);
    memcpy(memory + WHEEL, &wheel, sizeof wheel);
    memcpy(memory + NODE + 0x40, transform, sizeof transform);
    g_eax = WHEEL;
    g_ebp = 0x11223344;
    g_esi = 0x12345678;
    g_ebx = 0x76543210;
    g_ecx = 0xabcdef01;
    g_esp += n % 4 * 4;
    memset(memory + STACK - 256, n & 255, 256);
    check_adapter("wheel rotation", n, sub_0044DB20, __wrap_sub_0044DB20, WHEEL, NODE + 128 - WHEEL);
    fo2_wheel_update_rotation(&wheel, wheel.node_address ? transform : NULL);
    check("wheel rotation", n, NODE + 0x40, transform);
    check_wheel("wheel rotation (wheel)", n, &wheel);

    /* 0x0044DFA0: force callback, the wheel is the second argument. */
    fill_wheel(&wheel, n + 3);
    reset_guest(left, right);
    memcpy(memory + WHEEL, &wheel, sizeof wheel);
    MEM32(STACK + 8) = WHEEL;
    check_adapter("wheel gravity", n, sub_0044DFA0, __wrap_sub_0044DFA0, WHEEL, sizeof wheel);
    fo2_wheel_apply_gravity(&wheel);
    check_wheel("wheel gravity", n, &wheel);
}
