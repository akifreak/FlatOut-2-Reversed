/* Compare math outputs with the actual functions from build/gen.
 * check.py extracts them into a temporary directory, never into src/. */
#include "math/euler.h"
#include "math/interpolation.h"
#include "math/matrix.h"
#include "math/quaternion.h"
#include "math/transform.h"

#define RECOMP_LOCAL_REGS
#define RECOMP_MEM_QUAL
#define NFS_X87_LOCAL
#define NFS_X87_LW
#include "arm64_guest.h"
#include "recomp_funcs.h"
#include "lifted.inc"

/* The lifted code addresses memory by 32-bit offsets. */
enum { STACK = 0x1000, LEFT = 0x2000, RIGHT = 0x2100, OUT = 0x2200 };
static _Alignas(16) unsigned char memory[0x904000];
ptrdiff_t g_mem_base;
RECOMP_TLS RecompCpu g_cpu;

void __wrap_sub_0052A5E0(void);
void __wrap_sub_0052A630(void);
void __wrap_sub_0052A680(void);
void __wrap_sub_005643B0(void);
void __wrap_sub_00565220(void);
void __wrap_sub_0056AA90(void);
void __wrap_sub_0056DD90(void);

/* The lifted asin should never need CRT error handling or mode changes
 * for the finite inner products passed by slerp. Fail if that changes. */
void sub_0060D747(void) { abort(); }
void sub_0060D7A5(void) { abort(); }
void sub_0060D7BC(void) { abort(); }

enum { CASES = 10000 };
static int comparisons;

static void check_values(const char *name, int sample, int address, const float *actual, int count)
{
    float expected[16];
    if (count < 1 || count > 16) abort();
    memcpy(expected, memory + address, count * sizeof(float));
    for (int i = 0; i < count; ++i) {
        if (memcmp(&actual[i], &expected[i], sizeof(float)) != 0) {
            fprintf(stderr, "%s case %d, element [%d,%d]: C %a, lift %a\n",
                    name, sample, i / 4, i % 4, actual[i], expected[i]);
            exit(EXIT_FAILURE);
        }
    }
    ++comparisons;
}

static void check(const char *name, int sample, int address, const float actual[16])
{
    check_values(name, sample, address, actual, 16);
}

static float sample_value(int sample)
{
    /* Deterministic, finite binary32 inputs with varying exponents. Use
     * high bits for the exponent so it varies across rows and cases. */
    static uint32_t state = 0x52A170;
    state = state * 1664525u + 1013904223u;
    if (sample == 0) return 0.0f;
    if (sample == 1) return -0.0f;
    if (sample == 2) return (state >> 31) ? -1.0f : 1.0f;
    const float fraction = (float)((int)((state >> 3) & 0xFFFFFF) - 0x800000) * 0x1p-23f;
    return ldexpf(fraction, (int)(state >> 27) - 24);
}

static void reset_guest(const float left[16], const float right[16])
{
    g_cpu = (RecompCpu){.r_esp = STACK, .r_eax = OUT, .fp_sp = RECOMP_X87_SLOTS / 2};
    memcpy(memory + LEFT, left, 16 * sizeof(float));
    memcpy(memory + RIGHT, right, 16 * sizeof(float));
    memcpy(memory + OUT, right, 16 * sizeof(float));
}

/* Test the actual host replacement as well as the standalone math.
 * The stack, all registers, flags and x87 state must match on return. */
static void check_rotation_adapter(const char *name, int n, void (*lift)(void),
                                   void (*adapter)(void), float angle)
{
    unsigned char before[96], after[96];
    unsigned char *stack = memory + STACK - 32;
    memset(stack, 0x5a, sizeof before);
    memcpy(memory + STACK + 4, &angle, sizeof angle);
    memcpy(before, stack, sizeof before);
    g_ecx = 0x1234;
    g_edx = 0x76543210;
    g_flag_k = FK_CMP;
    g_flag_a = 7;
    g_flag_b = 9;
    g_flag_cf = 1;
    g_fpu_cw = 0x27f;
    g_cpu.st_win[g_fp_sp] = 123.5;
    const RecompCpu entry = g_cpu;
    lift();
    const RecompCpu expected = g_cpu;
    memcpy(after, stack, sizeof after);
    float result[16];
    memcpy(result, memory + OUT, sizeof result);

    g_cpu = entry;
    memcpy(stack, before, sizeof before);
    memset(memory + OUT, 0xa5, sizeof result);
    adapter();
    if (memcmp(&expected, &g_cpu, sizeof expected) || memcmp(after, stack, sizeof after) ||
        memcmp(result, memory + OUT, sizeof result)) {
        fprintf(stderr, "Guest adapter %s differs from lift at case %d\n", name, n);
        exit(EXIT_FAILURE);
    }
}

#include "compare_angles.inc"
#include "compare_basis.inc"
#include "compare_body.inc"
#include "compare_constraints.inc"
#include "compare_conversion.inc"
#include "compare_dynamics.inc"
#include "compare_geometry.inc"
#include "compare_motor.inc"
#include "compare_overlap.inc"
#include "compare_pose.inc"
#include "compare_sweep.inc"
#include "compare_wheel.inc"

static void compare_physics_adapters(int n, const float left[16], const float right[16])
{
    static const struct {
        const char *name;
        void (*lift)(void);
        void (*adapter)(void);
    } cases[] = {
        {"reset motion", sub_005643B0, __wrap_sub_005643B0},
        {"joint", sub_00565220, __wrap_sub_00565220},
        {"inertia", sub_0056AA90, __wrap_sub_0056AA90},
        {"limit motor", sub_0056DD90, __wrap_sub_0056DD90},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        reset_guest(left, right);
        g_ecx = i == 1 ? OUT : LEFT;
        g_edx = 0x76543210;
        g_flag_k = FK_ADD;
        g_flag_a = g_flag_b = g_flag_cf = 1;
        g_cpu.st_win[g_fp_sp] = -12.25;
        g_fpu_cw = 0x27f;
        const RecompCpu entry = g_cpu;
        unsigned char before[0x200], result[0x200], stack[64];
        memset(memory + OUT, n & 255, sizeof before);
        memcpy(before, memory + OUT, sizeof before);
        memcpy(stack, memory + STACK - 32, sizeof stack);
        cases[i].lift();
        const RecompCpu expected = g_cpu;
        memcpy(result, memory + OUT, sizeof result);

        g_cpu = entry;
        memcpy(memory + OUT, before, sizeof before);
        cases[i].adapter();
        if (memcmp(&expected, &g_cpu, sizeof expected) ||
            memcmp(stack, memory + STACK - 32, sizeof stack) ||
            memcmp(result, memory + OUT, sizeof result)) {
            fprintf(stderr, "Guest adapter %s differs at case %d\n", cases[i].name, n);
            exit(EXIT_FAILURE);
        }
    }
}

static void compare_interpolation(int n, const float left[16], const float right[16])
{
    float from[4] = {0, 0, 0, 1}, to[4] = {0, 0, 0, 1}, actual[4];
    if (n > 1) {
        double len_a = 0, len_b = 0;
        for (int i = 0; i < 4; ++i) {
            len_a += (double)left[i] * left[i];
            len_b += (double)right[i] * right[i];
        }
        for (int i = 0; i < 4; ++i) {
            from[i] = (float)(left[i] / sqrt(len_a));
            to[i] = (float)(right[i] / sqrt(len_b));
        }
    }
    if (n % 8 == 0 || n % 8 == 1) {
        for (int i = 0; i < 4; ++i)
            to[i] = n % 8 == 0 ? from[i] : -from[i];
    }
    const float t = (n % 257) / 256.0f;
    reset_guest(left, right);
    g_fpu_cw = 0x27f;
    g_edi = LEFT;
    g_esi = RIGHT;
    g_ebx = OUT;
    memcpy(memory + LEFT, from, sizeof from);
    memcpy(memory + RIGHT, to, sizeof to);
    memcpy(memory + STACK + 4, &t, sizeof t);
    sub_0052AEA0();
    fo2_quat_slerp(actual, from, to, t);
    check_values("slerp", n, OUT, actual, 4);
}

int main(void)
{
    g_mem_base = (ptrdiff_t)memory;
    /* check.py supplies the original .rdata and initialized .data bytes.
     * Constants and lookup tables come from the same image as the lift. */
    if (fread(memory + 0x652000, 1, 0x4c000, stdin) != 0x4c000) {
        fprintf(stderr, "Missing guest constants. Run check.py --lift.\n");
        return EXIT_FAILURE;
    }
    MEM32(0x6A2C38) = 1;  /* CRT fast return for asin */
    for (int n = 0; n < CASES; ++n) {
        float left[16], right[16], out[16];
        for (int i = 0; i < 16; ++i) {
            left[i] = sample_value(n);
            right[i] = sample_value(n);
        }
        compare_angles(n, left, right);
        compare_basis(n, left, right);
        compare_body(n, left, right);
        compare_constraints(n, left, right);
        compare_conversion(n, left, right);
        compare_dynamics(n, left, right);
        compare_geometry(n, left, right);
        compare_motor(n, left, right);
        compare_overlap(n, left, right);
        compare_pose(n, left, right);
        compare_sweep(n, left, right);
        compare_wheel(n, left, right);
        compare_physics_adapters(n, left, right);
        compare_interpolation(n, left, right);

        reset_guest(left, right);
        g_ecx = LEFT;
        sub_0052A170();
        memcpy(out, right, sizeof out);  /* translation must survive */
        fo2_quat_to_matrix(out, left);
        check("quaternion", n, OUT, out);

        reset_guest(left, right);
        memcpy(memory + STACK + 4, left, 3 * sizeof(float));
        sub_0052A6D0();
        fo2_euler_to_matrix(out, left[0], left[1], left[2]);
        check("Euler", n, OUT, out);

        static const struct {
            const char *name;
            void (*lift)(void);
            void (*adapter)(void);
            void (*rotation)(float *, float);
        } axes[] = {
            {"X", sub_0052A5E0, __wrap_sub_0052A5E0, fo2_rotation_x},
            {"Y", sub_0052A630, __wrap_sub_0052A630, fo2_rotation_y},
            {"Z", sub_0052A680, __wrap_sub_0052A680, fo2_rotation_z},
        };
        for (int i = 0; i < 3; ++i) {
            reset_guest(left, right);
            check_rotation_adapter(axes[i].name, n, axes[i].lift, axes[i].adapter, left[i]);
            axes[i].rotation(out, left[i]);
            check(axes[i].name, n, OUT, out);
        }

        for (int same = 0; same <= 1; ++same) {
            reset_guest(left, right);
            g_ecx = LEFT;
            MEM32(STACK + 4) = same ? LEFT : RIGHT;
            sub_0052A250();
            memcpy(out, left, sizeof out);
            fo2_multiply_matrix_in_place(out, same ? out : right);
            check(same ? "matrix (self)" : "matrix", n, LEFT, out);
        }

        /* Verify row-wise writes, including when a result replaces an input. */
        static const struct {
            const char *name;
            int dst, lhs, rhs;
        } layouts[] = {
            {"affine",         OUT,   LEFT,  RIGHT},
            {"affine (left)",  LEFT,  LEFT,  RIGHT},
            {"affine (right)", RIGHT, LEFT,  RIGHT},
            {"affine (both)",  RIGHT, RIGHT, RIGHT},
        };
        for (size_t i = 0; i < sizeof layouts / sizeof layouts[0]; ++i) {
            const int dst = layouts[i].dst;
            reset_guest(left, right);
            g_ecx = dst;
            MEM32(STACK + 4) = layouts[i].lhs;
            MEM32(STACK + 8) = layouts[i].rhs;
            sub_0052AA70();
            memcpy(out, dst == LEFT ? left : right, sizeof out);
            fo2_multiply_affine(out, dst == layouts[i].lhs ? out : left,
                                dst == layouts[i].rhs ? out : right);
            check(layouts[i].name, n, dst, out);
        }
    }
    printf("%d results matched the local lift bit for bit.\n", comparisons);
    printf("%d rotation and physics adapter checks passed.\n", CASES * 7);
    return 0;
}
