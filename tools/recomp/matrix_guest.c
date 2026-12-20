/* Matrix products write one row at a time. Pass the original addresses so
 * overlapping operands see exactly the writes made by earlier rows. */
#include "recomp_types.h"
#include "math/basis.h"
#include "math/conversion.h"
#include "math/matrix.h"
#include "math/transform.h"

static void finish_rows(uint32_t end)
{
    /* The last DEC sees one row left. It preserves carry from advancing
     * the output by 16 bytes, including when the address wraps to zero. */
    g_flag_k = FK_DEC;
    g_flag_a = g_flag_b = 1;
    g_flag_cf = end < 16;
}

static void in_place(void (*multiply)(float *, const float *), uint32_t rows)
{
    MEM32(g_esp - 4) = g_ebp;
    MEM32(g_esp - 8) = g_ecx;
    g_edx = MEM32(g_esp + 4);
    multiply((float *)ADDR(g_ecx), (const float *)ADDR(g_edx));
    g_eax = 0;
    g_ecx += rows * 16;
    finish_rows(g_ecx);
    g_esp += 8;
}

static void product(void (*multiply)(float *, const float *, const float *),
                    uint32_t rows, uint32_t left_stride)
{
    MEM32(g_esp - 4) = g_ebp;
    MEM32(g_esp - 8) = g_ecx;
    MEM32(g_esp - 12) = g_ebx;
    g_eax = g_ecx;
    g_ecx = MEM32(g_esp + 4);
    g_edx = MEM32(g_esp + 8);
    multiply((float *)ADDR(g_eax), (const float *)ADDR(g_ecx), (const float *)ADDR(g_edx));
    g_ecx += rows * left_stride;
    g_eax += rows * 16;
    finish_rows(g_eax);
    g_esp += 12;
}

void __wrap_sub_0052A250(void) { in_place(fo2_multiply_matrix_in_place, 4); }
void __wrap_sub_0052A920(void) { product(fo2_multiply_matrix, 4, 16); }
void __wrap_sub_0052A9E0(void) { in_place(fo2_multiply_affine_in_place, 4); }
void __wrap_sub_0052AA70(void) { product(fo2_multiply_affine, 4, 16); }
void __wrap_sub_0052AB10(void) { in_place(fo2_multiply_basis_in_place, 3); }
void __wrap_sub_0052AB80(void) { product(fo2_multiply_basis, 3, 16); }
void __wrap_sub_0052AC00(void) { product(fo2_multiply_basis_transpose_right, 3, 16); }
void __wrap_sub_0052AC80(void) { product(fo2_multiply_basis_transpose_left, 3, 4); }

/* The buffered product and the in-place inverse use an aligned 4x4
 * temporary directly above two saved registers and eight unused bytes. */
static uint32_t matrix_frame(void)
{
    const uint32_t frame = ((g_esp - 4) & ~15u) - 0x50;
    MEM32(g_esp - 4) = g_ebp;
    MEM32(frame + 4) = g_esi;
    MEM32(frame) = g_edi;
    return frame;
}

void __wrap_sub_00529F30(void)
{
    const uint32_t frame = matrix_frame();
    g_edx = MEM32(g_esp + 4);
    fo2_multiply_matrix_buffered((float *)ADDR(g_eax), (const float *)ADDR(g_edx),
                                 (const float *)ADDR(g_ecx));
    memcpy((void *)ADDR(frame + 16), (const void *)ADDR(g_eax), 64);
    g_ecx = 0;
    g_flag_k = FK_CMP;
    g_flag_a = frame + 0x50;
    g_flag_b = 0x48;
    g_flag_cf = g_flag_a < g_flag_b;
    g_esp += 8;
}

static void finish_frame(uint32_t frame)
{
    g_flag_k = FK_ADD;
    g_flag_a = frame;
    g_flag_b = 24;
    g_flag_cf = frame + 24 < frame;
}

static void inverse_result(uint32_t out, uint32_t frame)
{
    /* The translation uses the Y and Z columns in X, Z, Y order. */
    const int indices[] = {1, 9, 5, 2, 10, 6};
    for (int i = 0; i < 6; ++i)
        MEM32(frame + 4*i) = MEM32(out + 4*indices[i]);
    g_edx = MEM32(out + 44);
    g_eax = MEM32(out + 60);
    finish_frame(frame);
}

void __wrap_sub_0052A330(void)
{
    fo2_invert_affine((float *)ADDR(g_ecx), (const float *)ADDR(g_eax));
    inverse_result(g_ecx, g_esp - 24);
    g_esp += 4;
}

void __wrap_sub_0052A300(void)
{
    const uint32_t frame = matrix_frame();
    MEM32(frame - 4) = RECOMP_RETADDR;
    fo2_invert_affine_in_place((float *)ADDR(g_eax));
    memcpy((void *)ADDR(frame + 16), (const void *)ADDR(g_eax), 64);
    inverse_result(g_eax, frame - 4 - 24);
    g_ecx = 0;
    g_esp += 4;
}

void __wrap_sub_0052A4B0(void)
{
    g_ecx = MEM32(g_esp + 4);
    const float correction = fo2_orthonormalize_matrix((float *)ADDR(g_ecx));
    g_edx = g_ecx + 16;
    g_eax = g_ecx + 32;
    MEM32(g_esp - 24) = MEM32(g_ecx + 4);
    MEM32(g_esp - 20) = g_edx;
    MEM32(g_esp - 16) = g_eax;
    memcpy((void *)ADDR(g_esp - 4), &correction, sizeof correction);
    finish_frame(g_esp - 24);
    g_esp += 8;
}

void __wrap_sub_0052A850(void)
{
    const uint32_t inverse = ((g_esp - 4) & ~15u) - 64;
    const uint32_t dst = MEM32(g_esp + 4), src = MEM32(g_esp + 8);
    const Fo2RigidInverse frame = fo2_relative_transform(
        (float *)ADDR(dst), (const float *)ADDR(src), (const float *)ADDR(g_eax));
    memcpy((void *)ADDR(inverse), frame.matrix, sizeof frame.matrix);

    /* Reproduce the aligned temporary and the nested affine product call. */
    MEM32(g_esp - 4) = g_ebp;
    MEM32(inverse - 4) = inverse;
    MEM32(inverse - 8) = src;
    MEM32(inverse - 12) = RECOMP_RETADDR;
    MEM32(inverse - 16) = g_esp - 4;
    MEM32(inverse - 20) = dst;
    MEM32(inverse - 24) = g_ebx;
    g_eax = dst + 64;
    g_ecx = src + 64;
    g_edx = inverse;
    finish_rows(g_eax);
    g_esp += 12;
}
