/* Guest ABI boundary for the three axis constructors. --wrap redirects
 * references from the callers and the guest dispatch table at link time. */
#include "recomp_types.h"
#include "math/matrix.h"

static void rotation(void (*construct)(float *, float), int sets_edx)
{
    float angle, matrix[16];
    memcpy(&angle, (const void *)ADDR(g_esp + 4), sizeof angle);
    construct(matrix, angle);
    memcpy((void *)ADDR(g_eax), matrix, sizeof matrix);

    /* xor ecx,ecx is the final flag writer. Only Y and Z materialize
     * the 1.0f constant in EDX. ret 4 consumes the return PC and angle. */
    g_ecx = 0;
    g_flag_k = FK_TEST;
    g_flag_a = g_flag_b = g_flag_cf = 0;
    if (sets_edx)
        g_edx = 0x3f800000u;
    g_esp += 8;
}

void __wrap_sub_0052A5E0(void) { rotation(fo2_rotation_x, 0); }
void __wrap_sub_0052A630(void) { rotation(fo2_rotation_y, 1); }
void __wrap_sub_0052A680(void) { rotation(fo2_rotation_z, 1); }
