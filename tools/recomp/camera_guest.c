/* Guest ABI for the camera paths. The methods are thiscall: the path object
 * in ECX, the output vector on the stack, popped by RET 4. */
#include "recomp_types.h"
#include "camera/path.h"

static uint32_t bits(float value)
{
    uint32_t word;
    memcpy(&word, &value, sizeof word);
    return word;
}

static void put_vector(uint32_t address, const float v[3])
{
    memcpy((void *)ADDR(address), v, 3 * sizeof *v);
}

/* The keys are a std::vector of float[3], reached through a pointer to
 * its (begin, end, capacity) triple. MSVC divides the byte size by 12
 * with a signed multiply. */
static uint32_t key_count(uint32_t vector)
{
    return (uint32_t)((int32_t)(MEM32(vector + 4) - MEM32(vector)) / 12);
}

/* ADD ESP, frame before RET n: the last flag writer of these methods. */
static void return_after_add(uint32_t e, uint32_t frame, uint32_t popped)
{
    g_flag_k = FK_ADD;
    g_flag_a = e - frame;
    g_flag_b = frame;
    g_flag_cf = e < frame;
    g_esp = e + 4 + popped;
}

/* 0x004CFC90 and 0x004D0630 differ only in the field that holds the keys. */
static void path_point(uint32_t keys_field)
{
    const uint32_t e = g_esp, path = g_ecx, out = MEM32(e + 4);
    const uint32_t vector = MEM32(path + keys_field), begin = MEM32(vector);
    const uint32_t index = MEM32(path + 4), t_bits = MEM32(path + 8);
    const float (*keys)[3] = (const float (*)[3])ADDR(begin);
    float result[3];
    const Fo2PathTerms terms = fo2_path_point(result, keys, key_count(vector), index, MEMF(path + 8));
    const Fo2PathSegment *s = &terms.segment;
    const float *key = keys[index];

    MEM32(e - 0x68) = g_ebx;
    MEM32(e - 0x6c) = g_ebp;
    MEM32(e - 0x70) = g_esi;
    MEM32(e - 0x74) = g_edi;
    MEM8(e - 0x34) = s->has_before;
    MEM8(e - 0x32) = MEM8(e - 0x31) = 0;
    MEMF(e - 0x50) = key[0];
    MEMF(e - 0x48) = key[2];
    MEM32(e - 0x64) = t_bits;
    /* Each loaded neighbour passes its Z through the same scratch slot. */
    if (s->has_before) {
        put_vector(e - 0x30, s->before);
        MEMF(e - 0x3c) = s->before[2];
    }
    if (s->has_next) {
        put_vector(e - 0x18, s->next);
        MEMF(e - 0x3c) = s->next[2];
    }
    if (s->has_after) {
        MEMF(e - 0x3c) = s->after[2];
        MEMF(e - 0x0c) = s->after[0];
        MEMF(e - 0x04) = s->after[2];
    }

    g_eax = out;
    if (!s->has_next) {
        g_ecx = bits(key[2]);
        g_edx = t_bits;
    } else {
        g_edx = t_bits;
        if (!s->has_before) {
            put_vector(e - 0x30, s->before);
            g_edx = bits(s->before[2]);
        }
        if (!s->has_after) {
            MEMF(e - 0x0c) = s->after[0];
            MEMF(e - 0x04) = s->after[2];
        }
        MEMF(e - 0x40) = terms.t2;
        MEMF(e - 0x3c) = terms.t3;
        MEMF(e - 0x5c) = terms.half_before[0];
        MEMF(e - 0x60) = terms.half_after[0];
        MEMF(e - 0x54) = terms.half_before[1];
        MEMF(e - 0x58) = terms.half_after[1];
        g_ecx = ((s->has_after ? bits(s->after[2]) : begin) & ~0xffu) | s->has_before;
    }
    put_vector(out, result);
    return_after_add(e, 0x64, 4);
}

void __wrap_sub_004CFC90(void) { path_point(0x24); }
void __wrap_sub_004D0630(void) { path_point(0x20); }

/* 0x004D0ED0: the field of view along a path, returned in ST(0). The keys
 * are floats (degrees). The stack argument is ignored but popped. */
void __wrap_sub_004D0ED0(void)
{
    const uint32_t e = g_esp, path = g_ecx;
    const uint32_t vector = MEM32(path + 0x20), begin = MEM32(vector);
    const uint32_t count = (uint32_t)((int32_t)(MEM32(vector + 4) - begin) >> 2);
    const uint32_t index = MEM32(path + 4), t_bits = MEM32(path + 8);
    Fo2PathFovTerms terms;
    const double fov = fo2_path_fov((const float *)ADDR(begin), count, index, MEMF(path + 8), &terms);

    MEM32(e - 0x1c) = g_esi;
    MEM32(e - 0x20) = g_edi;
    MEM32(e - 0x24) = g_ebx;
    MEM32(e - 0x28) = g_ebp;
    MEM8(e - 0x14) = terms.has_before;
    MEM8(e - 0x11) = 0;
    MEM32(e - 0x18) = t_bits;
    /* Mirrored neighbours are only written once the segment has a next key. */
    if (terms.has_before || terms.has_next)
        MEMF(e - 0x10) = terms.before;
    if (terms.has_next) {
        MEMF(e - 0x08) = terms.next;
        MEMF(e - 0x04) = terms.after;
    } else if (terms.has_after) {
        MEMF(e - 0x04) = terms.after;
    }
    g_eax = ((index + 2) & ~0xffu) | terms.has_after;
    g_ecx = terms.has_next ? terms.has_before : 0;
    g_edx = t_bits;
    fp_push_impl(g_st, &g_fp_top, fov);
    return_after_add(e, 0x18, 4);
}

/* The camera manager (pointer at 0x008E8424) holds the frame matrix at +0x5C
 * and the followed player at +0x54. */
enum { CAMERA_MANAGER = 0x008E8424 };

static const float *path_key(uint32_t path, uint32_t keys_field)
{
    const uint32_t begin = MEM32(MEM32(path + keys_field));
    return (const float *)ADDR(begin + 12 * MEM32(path + 4));
}

/* 0x004D04E0: both helpers copy the key to a local, move it in place
 * through pointers kept on the stack, and copy the result out. */
void __wrap_sub_004D04E0(void)
{
    const uint32_t e = g_esp, out = MEM32(e + 4), frame = MEM32(MEM32(CAMERA_MANAGER) + 0x5c);
    const float *key = path_key(g_ecx, 0x24);
    float moved[3];
    fo2_path_key_in_frame(moved, key, (const float *)ADDR(frame));
    MEM32(e - 0x20) = frame;
    MEMF(e - 0x04) = key[2];
    put_vector(e - 0x18, moved);
    MEM32(e - 0x1c) = MEM32(e - 0x24) = e - 0x18;
    put_vector(out, moved);
    g_eax = out;
    g_ecx = bits(moved[1]);
    g_edx = bits(moved[2]);
    return_after_add(e, 0x24, 4);
}

/* 0x004D0070 */
void __wrap_sub_004D0070(void)
{
    const uint32_t e = g_esp, out = MEM32(e + 4), manager = MEM32(CAMERA_MANAGER);
    const uint32_t frame = MEM32(manager + 0x5c);
    const uint32_t vehicle = MEM32(MEM32(manager + 0x54) + 0x33c);
    const float *key = path_key(g_ecx, 0x24);
    float sum[3], moved[3];
    fo2_path_offset_key_in_frame(moved, sum, key, (const float *)ADDR(vehicle + 0x1c78),
                                 (const float *)ADDR(frame));
    MEM32(e - 0x20) = frame;
    put_vector(e - 0x18, sum);
    MEM32(e - 0x1c) = e - 0x18;
    MEM32(e - 0x24) = e - 0x0c;
    put_vector(e - 0x0c, moved);
    put_vector(out, moved);
    g_eax = out;
    g_ecx = bits(moved[2]);
    g_edx = bits(moved[1]);
    return_after_add(e, 0x24, 4);
}

/* 0x004CF710 and 0x004D0950: each key is copied to a local at e - 0x40,
 * moved into a second local at e - 0x4C through pointers kept on the stack,
 * then copied to its neighbour slot. The two methods differ in the
 * manager's frame and the key field. */
static void path_point_in_frame(uint32_t frame_field, uint32_t keys_field)
{
    const uint32_t e = g_esp, path = g_ecx, out = MEM32(e + 4);
    const uint32_t frame = MEM32(MEM32(CAMERA_MANAGER) + frame_field);
    const uint32_t vector = MEM32(path + keys_field), begin = MEM32(vector);
    const uint32_t index = MEM32(path + 4), t_bits = MEM32(path + 8);
    const float (*keys)[3] = (const float (*)[3])ADDR(begin);
    float result[3];
    const Fo2PathTerms terms = fo2_path_point_in_frame(
        result, keys, key_count(vector), index, MEMF(path + 8), (const float *)ADDR(frame));
    const Fo2PathSegment *s = &terms.segment;

    MEM32(e - 0x64) = g_ebx;
    MEM32(e - 0x68) = g_ebp;
    MEM32(e - 0x6c) = g_esi;
    MEM32(e - 0x70) = g_edi;
    MEM8(e - 0x34) = s->has_before;
    MEM8(e - 0x31) = 0;
    MEM32(e - 0x54) = e - 0x40;
    MEM32(e - 0x50) = e - 0x4c;
    const uint32_t last = index + s->has_next + s->has_after;
    put_vector(e - 0x40, keys[last]);
    put_vector(e - 0x4c, s->has_after ? s->after : s->has_next ? s->next : s->key);
    if (s->has_before)
        put_vector(e - 0x30, s->before);
    put_vector(e - 0x24, s->key);
    if (s->has_next)
        put_vector(e - 0x18, s->next);
    if (s->has_after)
        put_vector(e - 0x0c, s->after);
    MEM32(e - 0x60) = t_bits;

    g_eax = out;
    if (!s->has_next) {
        g_edx = bits(s->key[1]);
        g_ecx = bits(s->key[2]);
    } else {
        /* Without an after key, EDX still holds the count division. */
        const int64_t product = (int64_t)0x2aaaaaab * (int32_t)(MEM32(vector + 4) - begin);
        g_edx = s->has_after ? bits(s->after[1]) : (uint32_t)((int32_t)(product >> 32) >> 1);
        if (!s->has_before) {
            /* The mirrored before.y stays in a register; X and Z are stored. */
            MEMF(e - 0x3c) = terms.doubled_before[0];
            MEMF(e - 0x38) = s->before[2];
            MEMF(e - 0x30) = s->before[0];
            MEMF(e - 0x28) = s->before[2];
            g_edx = bits(s->before[2]);
        }
        if (!s->has_after) {
            MEMF(e - 0x3c) = terms.doubled_after[0];
            MEMF(e - 0x38) = s->after[2];
            put_vector(e - 0x0c, s->after);
        }
        MEMF(e - 0x5c) = terms.half_after[0];
        MEMF(e - 0x58) = terms.half_before[0];
        MEMF(e - 0x54) = terms.half_after[1];
        MEMF(e - 0x50) = terms.half_before[1];
        g_ecx = (t_bits & ~0xffu) | s->has_before;
    }
    put_vector(out, result);
    return_after_add(e, 0x60, 4);
}

void __wrap_sub_004CF710(void) { path_point_in_frame(0x5c, 0x24); }
void __wrap_sub_004D0950(void) { path_point_in_frame(0x58, 0x20); }
