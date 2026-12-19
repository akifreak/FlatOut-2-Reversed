#include "physics/solver.h"

static void compare_geometry(int n, const float left[16], const float right[16])
{
    float torque[3] = {left[12], left[13], left[14]};
    reset_guest(left, right);
    memcpy(memory + OUT, torque, sizeof torque);
    MEM32(STACK + 4) = OUT;
    MEM32(STACK + 8) = LEFT;
    MEM32(STACK + 12) = RIGHT;
    sub_00572CE0();
    fo2_subtract_gyroscopic_torque(torque, left, right);
    check_values("gyroscopic torque", n, OUT, torque, 3);

    /* Two rows fit in each test buffer. Vary the count and check any
     * untouched tail as well as both cursors, including in-place calls. */
    enum { SRC_CURSOR = OUT + 64, DST_CURSOR = OUT + 68 };
    const int count = n % 3;
    const int in_place = n % 2;
    const int output = in_place ? LEFT : OUT;
    const float inverse_mass = right[12], scale = right[13];
    for (int scaled = 0; scaled <= 1; ++scaled) {
        Fo2ConstraintRow inputs[2], outputs[2];
        memcpy(inputs, left, sizeof inputs);
        memcpy(outputs, right, sizeof outputs);
        const Fo2ConstraintRow *src = inputs;
        Fo2ConstraintRow *base = in_place ? inputs : outputs;
        Fo2ConstraintRow *dst = base;

        reset_guest(left, right);
        MEM32(SRC_CURSOR) = LEFT;
        MEM32(DST_CURSOR) = output;
        g_eax = count;
        if (scaled) {
            g_edx = RIGHT;
            MEM32(STACK + 4) = DST_CURSOR;
            MEM32(STACK + 8) = SRC_CURSOR;
            memcpy(memory + STACK + 12, &inverse_mass, sizeof(float));
            memcpy(memory + STACK + 16, &scale, sizeof(float));
            sub_00572E60();
            fo2_apply_scaled_inverse_mass(&dst, &src, count, inverse_mass, right, scale);
        } else {
            g_esi = SRC_CURSOR;
            g_edi = DST_CURSOR;
            memcpy(memory + STACK + 4, &inverse_mass, sizeof(float));
            MEM32(STACK + 8) = RIGHT;
            sub_00572DA0();
            fo2_apply_inverse_mass(&dst, &src, count, inverse_mass, right);
        }

        if (src != inputs + count || dst != base + count ||
            MEM32(SRC_CURSOR) != LEFT + count * sizeof(*src) ||
            MEM32(DST_CURSOR) != output + count * sizeof(*dst)) {
            fprintf(stderr, "inverse mass cursor mismatch in case %d (scaled=%d)\n", n, scaled);
            exit(EXIT_FAILURE);
        }
        float actual[16];
        memcpy(actual, base, sizeof actual);
        check(scaled ? "scaled inverse mass" : "inverse mass", n, output, actual);
    }
}
