#include "camera/path.h"

/* A path object, its key vector triple, up to MAX_KEYS keys and the output. */
enum { PATH = 0x13000, PATH_VECTOR = 0x13040, PATH_KEYS = 0x13100, MAX_KEYS = 6,
       PATH_OUT = 0x13200, PATH_END = 0x13210 };
/* The camera manager with its frame matrix and followed player's vehicle. */
enum { MANAGER_POINTER = 0x8E8424, MANAGER = 0x13300, FRAME = 0x13400, PLAYER = 0x13480,
       VEHICLE = 0x14000, VEHICLE_ORIGIN = VEHICLE + 0x1C78 };

static void check_path_vector(const char *name, int n, const float actual[3])
{
    for (int i = 0; i < 3; ++i) {
        if (memcmp(&actual[i], memory + PATH_OUT + 4 * i, 4)) {
            float expected;
            memcpy(&expected, memory + PATH_OUT + 4 * i, 4);
            fprintf(stderr, "%s case %d, [%d]: C %a, lift %a\n", name, n, i, actual[i], expected);
            exit(EXIT_FAILURE);
        }
    }
    ++comparisons;
}

/* Fill the guest path. Returns the key count; the segment index is chosen
 * so that every combination of missing neighbours occurs. */
static uint32_t setup_path(int n, const float left[16], const float right[16], uint32_t keys_field)
{
    const uint32_t count = 1 + (uint32_t)n % MAX_KEYS;
    const uint32_t index = (uint32_t)(n / MAX_KEYS) % count;
    float keys[MAX_KEYS][3];
    for (uint32_t k = 0; k < count; ++k)
        for (int i = 0; i < 3; ++i)
            keys[k][i] = (k + i) % 2 ? left[(3 * k + i) % 16] : right[(3 * k + i + 5) % 16];
    /* Mostly 0..1 as the game steps it, sometimes the raw sample. */
    const float t = n % 11 ? fabsf(remainderf(left[15], 1)) : right[15];
    memset(memory + PATH, 0xcd, PATH_END - PATH);
    memcpy(memory + PATH_KEYS, keys, count * sizeof keys[0]);
    MEM32(PATH + 4) = index;
    MEMF(PATH + 8) = t;
    MEM32(PATH + keys_field) = PATH_VECTOR;
    MEM32(PATH_VECTOR) = PATH_KEYS;
    MEM32(PATH_VECTOR + 4) = MEM32(PATH_VECTOR + 8) = PATH_KEYS + count * sizeof keys[0];
    return count;
}

static void compare_camera(int n, const float left[16], const float right[16])
{
    static const struct {
        const char *name;
        void (*lift)(void);
        void (*adapter)(void);
        uint32_t keys_field;
    } points[] = {
        {"path point (+0x24)", sub_004CFC90, __wrap_sub_004CFC90, 0x24},
        {"path point (+0x20)", sub_004D0630, __wrap_sub_004D0630, 0x20},
    };
    for (size_t i = 0; i < sizeof points / sizeof points[0]; ++i) {
        reset_guest(left, right);
        const uint32_t count = setup_path(n, left, right, points[i].keys_field);
        g_ecx = PATH;
        g_ebx = 0x13572468;
        g_ebp = 0x2468ace0u + n;
        g_esi = 0x55aa55aa;
        g_edi = 0x87654321;
        g_edx = 0xfeedface;
        g_esp += 4 * (n % 4);
        memset(memory + g_esp - 0x80, n & 255, 0x80);
        MEM32(g_esp + 4) = PATH_OUT;
        check_adapter(points[i].name, n, points[i].lift, points[i].adapter, PATH, PATH_END - PATH);
        float out[3];
        fo2_path_point(out, (const float (*)[3])(memory + PATH_KEYS), count,
                       MEM32(PATH + 4), MEMF(PATH + 8));
        check_path_vector(points[i].name, n, out);
    }

    /* 0x004D0ED0: the same path layout with one float per key, in degrees. */
    reset_guest(left, right);
    const uint32_t count = 1 + (uint32_t)n % MAX_KEYS;
    const uint32_t index = (uint32_t)(n / MAX_KEYS) % count;
    memset(memory + PATH, 0xcd, PATH_END - PATH);
    for (uint32_t k = 0; k < count; ++k)
        MEMF(PATH_KEYS + 4 * k) = k % 2 ? left[k] * 90 : right[k + 3] * 90;
    MEM32(PATH + 4) = index;
    MEMF(PATH + 8) = n % 11 ? fabsf(remainderf(right[15], 1)) : left[15];
    MEM32(PATH + 0x20) = PATH_VECTOR;
    MEM32(PATH_VECTOR) = PATH_KEYS;
    MEM32(PATH_VECTOR + 4) = MEM32(PATH_VECTOR + 8) = PATH_KEYS + 4 * count;
    g_ecx = PATH;
    g_ebx = 0x31415926;
    g_ebp = 0x27182818u + n;
    g_esi = 0xa5a5a5a5;
    g_edi = 0x10203040;
    g_eax = 0xffffffff;
    g_esp += 4 * (n % 4);
    g_fp_top = n % 8;
    g_cpu.st_win[g_fp_sp] = 7.5;
    memset(memory + g_esp - 0x40, ~n & 255, 0x40);
    check_adapter("path FOV", n, sub_004D0ED0, __wrap_sub_004D0ED0, PATH, PATH_END - PATH);
    const double fov = fo2_path_fov((const float *)(memory + PATH_KEYS), count, index,
                                    MEMF(PATH + 8), NULL);
    if (memcmp(&fov, &g_cpu.st_win[g_fp_sp], sizeof fov)) {
        fprintf(stderr, "path FOV case %d: C %a, lift %a\n", n, fov, g_cpu.st_win[g_fp_sp]);
        exit(EXIT_FAILURE);
    }
    ++comparisons;

    /* 0x004D04E0 and 0x004D0070: the current key moved into the manager's frame. */
    float frame[16], origin[3];
    fo2_euler_to_matrix(frame, left[3], right[4], left[5]);
    for (int i = 0; i < 3; ++i) {
        frame[12 + i] = right[i] * 100;
        origin[i] = left[6 + i] * 50;
    }
    static const struct {
        const char *name;
        void (*lift)(void);
        void (*adapter)(void);
    } frames[] = {
        {"path key in frame", sub_004D04E0, __wrap_sub_004D04E0},
        {"path offset key in frame", sub_004D0070, __wrap_sub_004D0070},
    };
    for (size_t i = 0; i < sizeof frames / sizeof frames[0]; ++i) {
        reset_guest(left, right);
        setup_path(n, right, left, 0x24);
        MEM32(MANAGER_POINTER) = MANAGER;
        MEM32(MANAGER + 0x5c) = FRAME;
        MEM32(MANAGER + 0x54) = PLAYER;
        MEM32(PLAYER + 0x33c) = VEHICLE;
        memcpy(memory + FRAME, frame, sizeof frame);
        memcpy(memory + VEHICLE_ORIGIN, origin, sizeof origin);
        g_ecx = PATH;
        g_ebx = 0x0badf00d;
        g_esi = 0x12345678u + n;
        g_edi = 0x9abcdef0;
        g_ebp = 0x1029384u;
        g_esp += 4 * (n % 4);
        memset(memory + g_esp - 0x40, n & 255, 0x40);
        MEM32(g_esp + 4) = PATH_OUT;
        check_adapter(frames[i].name, n, frames[i].lift, frames[i].adapter, PATH, PATH_END - PATH);
        const float *key = (const float *)(memory + PATH_KEYS) + 3 * MEM32(PATH + 4);
        float out[3], moved[3];
        if (i == 0)
            fo2_path_key_in_frame(out, key, frame);
        else
            fo2_path_offset_key_in_frame(out, moved, key, origin, frame);
        check_path_vector(frames[i].name, n, out);
    }

    /* 0x004CF710 and 0x004D0950: the curve through keys moved by a frame. */
    static const struct {
        const char *name;
        void (*lift)(void);
        void (*adapter)(void);
        uint32_t frame_field, keys_field;
    } curves[] = {
        {"path point in frame (+0x5C, +0x24)", sub_004CF710, __wrap_sub_004CF710, 0x5c, 0x24},
        {"path point in frame (+0x58, +0x20)", sub_004D0950, __wrap_sub_004D0950, 0x58, 0x20},
    };
    for (size_t i = 0; i < sizeof curves / sizeof curves[0]; ++i) {
        reset_guest(left, right);
        const uint32_t keys = setup_path(n + 1, left, right, curves[i].keys_field);
        MEM32(MANAGER_POINTER) = MANAGER;
        MEM32(MANAGER + curves[i].frame_field) = FRAME;
        memcpy(memory + FRAME, frame, sizeof frame);
        g_ecx = PATH;
        g_ebx = 0x600df00d;
        g_esi = 0x76543210u - n;
        g_edi = 0x0f1e2d3c;
        g_ebp = 0x4b5a6978;
        g_edx = 0x11111111;
        g_esp += 4 * (n % 4);
        memset(memory + g_esp - 0x80, ~n & 255, 0x80);
        MEM32(g_esp + 4) = PATH_OUT;
        check_adapter(curves[i].name, n, curves[i].lift, curves[i].adapter, PATH, PATH_END - PATH);
        float out[3];
        fo2_path_point_in_frame(out, (const float (*)[3])(memory + PATH_KEYS), keys,
                                MEM32(PATH + 4), MEMF(PATH + 8), frame);
        check_path_vector(curves[i].name, n, out);
    }
}
