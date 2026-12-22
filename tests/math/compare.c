/* Compare math outputs with the actual functions from build/gen.
 * check.py extracts them into a temporary directory, never into src/. */
#include "math/euler.h"
#include "math/interpolation.h"
#include "math/matrix.h"
#include "math/quaternion.h"
#include "math/transform.h"
#include <stdbool.h>

#define RECOMP_LOCAL_REGS
#define RECOMP_MEM_QUAL
#define NFS_X87_LOCAL
#define NFS_X87_LW
#include "arm64_guest.h"
#include "recomp_funcs.h"
static unsigned observed_code;
static float observed_normal[3], observed_depth;

static void observe_box_axis(unsigned code, uint32_t frame)
{
    observed_code = code;
    observed_depth = -MEMF(frame + 0x18);
    memcpy(observed_normal, (const void *)ADDR(frame + 0x30), sizeof observed_normal);
}

/* The lifted LCP solver records its eleven arguments on entry. Each run of a case
 * adds one record per call; the cases compare the records of the lift and of
 * the readable code. */
enum { OBSERVED_SOLVES = 64 };
static uint32_t observed_solver_args[OBSERVED_SOLVES][11];
static unsigned observed_solver_calls;
static uint32_t observed_solver_esp;

static void observe_lcp_solver(uint32_t esp)
{
    observed_solver_esp = esp;
    if (observed_solver_calls < OBSERVED_SOLVES)
        memcpy(observed_solver_args[observed_solver_calls], (const void *)ADDR(esp + 4), sizeof observed_solver_args[0]);
    ++observed_solver_calls;
}

#include "lifted.inc"

/* The lifted code addresses memory by 32-bit offsets. */
enum { STACK = 0x1000, STACK_BELOW = 2176, LEFT = 0x2000, RIGHT = 0x2100, OUT = 0x2200 };
static _Alignas(16) unsigned char memory[0x904000];
ptrdiff_t g_mem_base;
RECOMP_TLS RecompCpu g_cpu;

#define ADAPTER(name) void __wrap_##name(void);
#include "adapters.inc"
#undef ADAPTER

static struct {
    const char *name;
    void (*reference)(void);
    void (*adapter)(void);
    int checks;
} targets[] = {
#define ADAPTER(name) {#name, name, __wrap_##name, 0},
#include "adapters.inc"
#undef ADAPTER
};

/* The lifted asin should never need CRT error handling or mode changes
 * for the finite inner products passed by slerp. Fail if that changes. */
void sub_0060D747(void) { abort(); }
void sub_0060D7A5(void) { abort(); }
void sub_0060D7BC(void) { abort(); }

/* The sweep's record pool grows through malloc. A fixed block keeps both
 * runs of a comparison identical. */
void sub_006035CE(void) { g_eax = 0x10e00; g_esp += 4; }
void sub_0054CC00(void) { abort(); }
/* The virtual methods of a joint are lifted game code. Stand-ins describe the
 * joint and fill its rows from a seed in the joint. The solver of its system is the
 * lifted one. */
static void joint_describe_stub(void)
{
    const uint32_t info = MEM32(g_esp + 4);
    MEM32(info) = MEM32(g_ecx + 0x44);
    MEM32(info + 4) = MEM32(g_ecx + 0x48);
    g_eax = MEM32(g_ecx + 0x44);
    g_esp += 8;
}

static void joint_fill_stub(void)
{
    const uint32_t params = MEM32(g_esp + 4), joint = g_ecx;
    const uint32_t rows = MEM32(joint + 0x44);
    uint32_t state = MEM32(joint + 0x4c);
    for (uint32_t i = 0; i < rows; ++i) {
        for (uint32_t side = 0; side < 4; ++side)
            for (uint32_t k = 0; k < 3; ++k) {
                state = state * 1664525u + 1013904223u;
                const float value = (float)((int32_t)(state >> 20) - 2048) / 1024.0f;
                memcpy(memory + MEM32(params + 8 + 4 * side) + 32 * i + 4 * k, &value, 4);
            }
        state = state * 1664525u + 1013904223u;
        const float rhs = (float)((int32_t)(state >> 20) - 2048) / 256.0f;
        memcpy(memory + MEM32(params + 0x18) + 4 * i, &rhs, 4);
        if (state & 0x100000) {
            const float cfm = (float)(state >> 24) / 1024.0f;
            memcpy(memory + MEM32(params + 0x1c) + 4 * i, &cfm, 4);
        }
    }
    g_eax = rows;
    g_esp += 8;
}


/* The CRT's memmove jumps through tables in the code section, which the harness does not load. */
void sub_005FFC40(void) { const uint32_t to = MEM32(g_esp + 4), from = MEM32(g_esp + 8), size = MEM32(g_esp + 12); memmove(memory + to, memory + from, size); g_eax = to; g_ecx = size + 1; g_edx = from; g_esp += 4; }

/* The queue of bodies grows through realloc; hand out a fixed block.
 * Mode 0 (the default) hands out one block. Mode n > 0 hands out up to n
 * distinct blocks of alloc_stride bytes from alloc_base, copies the new size
 * from the old block (when there is one), clobbers eax, ecx and edx and logs
 * every call (old block, size). It stops the test when
 * the n blocks are used. A case sets the mode and resets the cursor before
 * every run. */
static uint32_t alloc_mode, alloc_cursor, alloc_base, alloc_stride, alloc_calls;
static uint32_t alloc_log[64][2];

void sub_006035E0(void) {
    if (alloc_mode) {
        const uint32_t old = MEM32(g_esp + 4), size = MEM32(g_esp + 8);
        if (alloc_cursor >= alloc_mode || size > alloc_stride) {
            fprintf(stderr, "Allocator: call %u asks for %u bytes with %u of %u blocks used\n",
                    alloc_calls, size, alloc_cursor, alloc_mode);
            for (uint32_t i = 0; i < alloc_calls && i < 64; ++i)
                fprintf(stderr, "  call %u: block 0x%x, %u bytes\n", i, alloc_log[i][0], alloc_log[i][1]);
            exit(EXIT_FAILURE);
        }
        const uint32_t block = alloc_base + alloc_stride * alloc_cursor++;
        if (old)
            memmove(memory + block, memory + old, size);
        if (alloc_calls < 64) {
            alloc_log[alloc_calls][0] = old;
            alloc_log[alloc_calls][1] = size;
        }
        ++alloc_calls;
        g_eax = block;
        g_ecx = 0x5a5a0001u ^ size;
        g_edx = 0x5a5a0002u ^ old;
        g_esp += 4;
        return;
    }
    memcpy(memory + 0x11400, memory + MEM32(g_esp + 4), 32);
    g_eax = 0x11400;
    g_esp += 4;
}

/* The CRT's free walks the heap, which the harness does not have. A stub folds
 * the pointers into a word of the guest memory (0x121380) and leaves marked
 * registers behind. */
void sub_006023ED(void) {
    const uint32_t block = MEM32(g_esp + 4);
    MEM32(0x121380) = MEM32(0x121380) * 31u + block;
    g_eax = block ^ 0x5555;
    g_ecx = 0x1c;
    g_edx = 0x2d;
    g_esp += 4;
}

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

static void compare_bytes(const char *name, int n, const char *region,
                          const void *reference, const void *actual, size_t size)
{
    if (!memcmp(reference, actual, size))
        return;
    const unsigned char *expected = reference, *got = actual;
    for (size_t i = 0; i < size; ++i) {
        if (expected[i] == got[i])
            continue;
        fprintf(stderr, "%s case %d, %s+0x%zx: lift %02x, adapter %02x\n",
                name, n, region, i, expected[i], got[i]);
        exit(EXIT_FAILURE);
    }
}

static void mesh_compare_cpu(const char *name, int n, const RecompCpu *expected, bool depth);

/* Replay an entry from the same CPU, stack, object and free-list state.
 * Leave the verified result in memory for the standalone C comparison. */
/* A second region that a case wants compared, as the object is: the LCP solver's
 * own object lies outside the world's compared range. A case sets it and clears
 * it afterwards. */
static uint32_t check_extra_address;
static size_t check_extra_size;
/* A range of the stack [low, high) that a case does not compare. */
static uint32_t check_ignore_low, check_ignore_high;

static void check_adapter(const char *name, int n, void (*lift)(void), void (*adapter)(void),
                          uint32_t object, size_t size)
{
    enum { FREE_HEAD = 0x69d2fc, STACK_BYTES = STACK_BELOW + 64 };
    unsigned char *stack = memory + STACK - STACK_BELOW;
    unsigned char before[0x4000], after[0x4000], saved[STACK_BYTES], expected_stack[STACK_BYTES];
    unsigned char extra_before[0x100], extra_after[0x100];
    if (size > sizeof before || check_extra_size > sizeof extra_before) abort();
    const RecompCpu entry = g_cpu;
    unsigned char pool[0x18];
    memcpy(pool, memory + FREE_HEAD, sizeof pool);
    memcpy(before, memory + object, size);
    memcpy(saved, stack, sizeof saved);
    memcpy(extra_before, memory + check_extra_address, check_extra_size);
    lift();
    const RecompCpu expected = g_cpu;
    unsigned char expected_pool[0x18];
    memcpy(expected_pool, memory + FREE_HEAD, sizeof expected_pool);
    memcpy(after, memory + object, size);
    memcpy(expected_stack, stack, sizeof saved);
    memcpy(extra_after, memory + check_extra_address, check_extra_size);

    g_cpu = entry;
    memcpy(memory + check_extra_address, extra_before, check_extra_size);
    memcpy(memory + FREE_HEAD, pool, sizeof pool);
    memcpy(memory + object, before, size);
    memcpy(stack, saved, sizeof saved);
    adapter();
    if (lift == sub_00570910 || lift == sub_00571080 || lift == sub_0056F7D0 ||
        lift == sub_0056F2D0)
        mesh_compare_cpu(name, n, &expected, lift == sub_00570910);
    else
        compare_bytes(name, n, "CPU", &expected, &g_cpu, sizeof expected);
    compare_bytes(name, n, "free list", expected_pool, memory + FREE_HEAD, sizeof expected_pool);
    if (check_ignore_high > check_ignore_low)
        memcpy(stack + (check_ignore_low - (STACK - STACK_BELOW)),
               expected_stack + (check_ignore_low - (STACK - STACK_BELOW)), check_ignore_high - check_ignore_low);
    compare_bytes(name, n, "stack", expected_stack, stack, sizeof saved);
    compare_bytes(name, n, "object", after, memory + object, size);
    compare_bytes(name, n, "second region", extra_after, memory + check_extra_address, check_extra_size);

    for (size_t i = 0; i < sizeof targets / sizeof targets[0]; ++i) {
        if (targets[i].adapter == adapter && targets[i].reference == lift) {
            ++targets[i].checks;
            return;
        }
    }
    fprintf(stderr, "Unregistered adapter/reference pair for %s\n", name);
    exit(EXIT_FAILURE);
}

/* Test the actual host replacement as well as the standalone math.
 * The stack, all registers, flags and x87 state must match on return. */
static void check_rotation_adapter(const char *name, int n, void (*lift)(void),
                                   void (*adapter)(void), float angle)
{
    memset(memory + STACK - 32, 0x5a, 96);
    memcpy(memory + STACK + 4, &angle, sizeof angle);
    g_ecx = 0x1234;
    g_edx = 0x76543210;
    g_flag_k = FK_CMP;
    g_flag_a = 7;
    g_flag_b = 9;
    g_flag_cf = 1;
    g_fpu_cw = 0x27f;
    g_cpu.st_win[g_fp_sp] = 123.5;
    memset(memory + OUT, 0xa5, 64);
    check_adapter(name, n, lift, adapter, OUT, 64);
}

static void check_product(const char *name, int n, void (*lift)(void), void (*adapter)(void))
{
    g_ebp = 0x12340000u + n;
    g_ebx = 0x55667788;
    g_esi = 0x98765432;
    g_edi = 0x2468ace0;
    memset(memory + STACK - 16, n & 255, 16);
    check_adapter(name, n, lift, adapter, LEFT, OUT + 64 - LEFT);
}

#include "compare_angles.inc"
#include "compare_basis.inc"
#include "compare_body.inc"
#include "compare_camera.inc"
#include "compare_collide.inc"
#include "compare_constraints.inc"
#include "compare_contactrows.inc"
#include "compare_contacts.inc"
#include "compare_conversion.inc"
#include "compare_dynamics.inc"
#include "compare_geometry.inc"
#include "compare_lcp.inc"
#include "compare_lcpcore.inc"
#include "compare_lcpsolve.inc"
#include "compare_ldlt.inc"
#include "compare_mesh.inc"
#include "compare_meshcol.inc"
#include "compare_narrow.inc"
#include "compare_narrowphase.inc"
#include "compare_motor.inc"
#include "compare_overlap.inc"
#include "compare_player.inc"
#include "compare_pose.inc"
#include "compare_ray.inc"
#include "compare_solver.inc"
#include "compare_sweep.inc"
#include "compare_world.inc"
#include "compare_worldstep.inc"
#include "compare_tire.inc"
#include "compare_triangles.inc"
#include "compare_vehicle.inc"
#include "compare_wheel.inc"

static void compare_physics_adapters(int n, const float left[16], const float right[16])
{
    static const struct {
        const char *name;
        void (*lift)(void);
        void (*adapter)(void);
        uint32_t ecx;
    } cases[] = {
        {"body init", sub_00564240, __wrap_sub_00564240, OUT},
        {"reset motion", sub_005643B0, __wrap_sub_005643B0, LEFT},
        {"joint", sub_00565220, __wrap_sub_00565220, OUT},
        {"hinge", sub_00565250, __wrap_sub_00565250, OUT},
        {"inertia", sub_0056AA90, __wrap_sub_0056AA90, LEFT},
        {"limit motor", sub_0056DD90, __wrap_sub_0056DD90, LEFT},
    };
    for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        reset_guest(left, right);
        g_ecx = cases[i].ecx;
        if (g_ecx == OUT) g_eax = RIGHT;  /* Distinguish the two possible object registers. */
        g_esi = 0x12340000u + n;
        g_edi = 0x87654321;
        g_ebx = 0x15467892;
        g_edx = 0x76543210;
        g_flag_k = FK_ADD;
        g_flag_a = g_flag_b = g_flag_cf = 1;
        g_cpu.st_win[g_fp_sp] = -12.25;
        g_fpu_cw = 0x27f;
        memset(memory + OUT, n & 255, 0x200);
        memset(memory + STACK - 32, ~n & 255, 64);
        check_adapter(cases[i].name, n, cases[i].lift, cases[i].adapter, OUT, 0x200);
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
    g_fp_top = n % 8;
    g_eax = 0x1234abcd;
    check_adapter("slerp", n, sub_0052AEA0, __wrap_sub_0052AEA0, LEFT, OUT + 64 - LEFT);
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
        compare_camera(n, left, right);
        compare_collide(n, left, right);
        compare_constraints(n, left, right);
        compare_contacts(n, left, right);
        compare_contact_rows(n, left, right);
        compare_clip(n, left, right);
        compare_conversion(n, left, right);
        compare_dynamics(n, left, right);
        compare_geometry(n, left, right);
        compare_lcp(n, left, right);
        compare_lcpcore(n, left, right);
        compare_lcpsolve(n, left, right);
        compare_ldlt(n, left, right);
        compare_mesh_depth(n, left, right);
        compare_mesh_contact(n, left, right);
        compare_mesh_reduce(n, left, right);
        compare_mesh_query(n, left, right);
        compare_narrow(n, left, right);
        compare_narrowphase(n);
        compare_motor(n, left, right);
        compare_overlap(n, left, right);
        compare_player(n, left, right);
        compare_pose(n, left, right);
        compare_ray(n, left, right);
        compare_cell_box(n, left, right);
        compare_triangle_box(n, left, right);
        compare_solver(n, left, right);
        compare_sweep(n, left, right);
        compare_world(n, left, right);
        compare_worldstep(n);
        compare_tire(n, left, right);
        compare_triangles(n, left, right);
        compare_triangle_blocks(n, left, right);
        compare_vehicle(n, left, right);
        compare_wheel(n, left, right);
        compare_physics_adapters(n, left, right);
        compare_interpolation(n, left, right);

        reset_guest(left, right);
        g_ecx = LEFT;
        check_product("quaternion", n, sub_0052A170, __wrap_sub_0052A170);
        memcpy(out, right, sizeof out);  /* translation must survive */
        fo2_quat_to_matrix(out, left);
        check("quaternion", n, OUT, out);

        reset_guest(left, right);
        memcpy(memory + STACK + 4, left, 3 * sizeof(float));
        check_product("Euler", n, sub_0052A6D0, __wrap_sub_0052A6D0);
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
            check_product("matrix in place", n, sub_0052A250, __wrap_sub_0052A250);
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
            check_product("affine", n, sub_0052AA70, __wrap_sub_0052AA70);
            memcpy(out, dst == LEFT ? left : right, sizeof out);
            fo2_multiply_affine(out, dst == layouts[i].lhs ? out : left,
                                dst == layouts[i].rhs ? out : right);
            check(layouts[i].name, n, dst, out);
        }
    }
    int adapter_checks = 0;
    for (size_t i = 0; i < sizeof targets / sizeof targets[0]; ++i) {
        if (targets[i].checks < CASES) {
            fprintf(stderr, "%s only ran %d adapter checks\n", targets[i].name, targets[i].checks);
            return EXIT_FAILURE;
        }
        adapter_checks += targets[i].checks;
    }
    printf("%d results matched the local lift bit for bit.\n", comparisons);
    printf("%d guest adapter checks passed.\n", adapter_checks);
    return 0;
}
