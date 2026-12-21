/* The helpers of the LCP solver: swap, the three moves between the sets and
 * the preparation of a row. Every helper carries the prefix lcp_, since all
 * these files share one translation unit. */

enum {
    LCP_OBJECT = 0x200000,
    LCP_A = LCP_OBJECT + 0x100,
    LCP_L = LCP_OBJECT + 0x200,
    LCP_D = LCP_OBJECT + 0x300,
    LCP_DELL = LCP_OBJECT + 0x340,
    LCP_ELL = LCP_OBJECT + 0x380,
    LCP_X = LCP_OBJECT + 0x3c0,
    LCP_B = LCP_OBJECT + 0x3e0,
    LCP_W = LCP_OBJECT + 0x400,
    LCP_LO = LCP_OBJECT + 0x420,
    LCP_HI = LCP_OBJECT + 0x440,
    LCP_P = LCP_OBJECT + 0x460,
    LCP_FINDEX = LCP_OBJECT + 0x480,
    LCP_C = LCP_OBJECT + 0x4a0,
    LCP_STATE = LCP_OBJECT + 0x4c0,
    LCP_VECTOR = LCP_OBJECT + 0x4e0, /* 8 floats: the vector of the row removal */
    LCP_WORK = LCP_OBJECT + 0x500,   /* 16 floats: the scratch of 0x005B1A00 */
    LCP_SIZE = 0x600
};

static uint32_t lcp_random(uint32_t *state)
{
    *state = *state * 1664525u + 1013904223u;
    return *state >> 8;
}

static float lcp_value(uint32_t *state)
{
    const float v = (float)((int32_t)(lcp_random(state) % 4001) - 2000) / 512.0f;
    return v;
}

/* A problem of n rows with nc clamped indices and nn at a bound. The
 * permutation, C and the state are consistent with that. */
static void lcp_build(int n, uint32_t *state, int rows, int clamped, int bounded)
{
    memset(memory + LCP_OBJECT, 0, LCP_SIZE);
    MEM32(LCP_OBJECT + 0x00) = lcp_random(state) % 3 % (clamped + 1);
    MEM32(LCP_OBJECT + 0x04) = (uint32_t)clamped;
    MEM32(LCP_OBJECT + 0x08) = (uint32_t)bounded;
    MEM32(LCP_OBJECT + 0x0c) = (uint32_t)rows;
    MEM32(LCP_OBJECT + 0x10) = LCP_A;
    MEM32(LCP_OBJECT + 0x14) = LCP_X;
    MEM32(LCP_OBJECT + 0x18) = LCP_B;
    MEM32(LCP_OBJECT + 0x1c) = LCP_W;
    MEM32(LCP_OBJECT + 0x20) = LCP_LO;
    MEM32(LCP_OBJECT + 0x24) = LCP_HI;
    MEM32(LCP_OBJECT + 0x28) = LCP_P;
    MEM32(LCP_OBJECT + 0x30) = LCP_L;
    MEM32(LCP_OBJECT + 0x34) = LCP_D;
    MEM32(LCP_OBJECT + 0x40) = LCP_DELL;
    MEM32(LCP_OBJECT + 0x44) = LCP_ELL;
    MEM32(LCP_OBJECT + 0x54) = LCP_FINDEX;
    MEM32(LCP_OBJECT + 0x58) = LCP_C;
    MEM32(LCP_OBJECT + 0x5c) = LCP_STATE;
    for (int i = 0; i < 6 * 8; ++i) {
        const float a = lcp_value(state), l = lcp_value(state);
        memcpy(memory + LCP_A + 4 * i, &a, 4);
        memcpy(memory + LCP_L + 4 * i, &l, 4);
    }
    for (int i = 0; i < 6; ++i) {
        const float d = 0.25f + (float)(lcp_random(state) % 64) / 16.0f;
        const float x = lcp_value(state), b = lcp_value(state), w = lcp_value(state),
                    lo = lcp_value(state), hi = lcp_value(state);
        memcpy(memory + LCP_D + 4 * i, &d, 4);
        memcpy(memory + LCP_X + 4 * i, &x, 4);
        memcpy(memory + LCP_B + 4 * i, &b, 4);
        memcpy(memory + LCP_W + 4 * i, &w, 4);
        memcpy(memory + LCP_LO + 4 * i, &lo, 4);
        memcpy(memory + LCP_HI + 4 * i, &hi, 4);
        MEM32(LCP_P + 4 * i) = (uint32_t)(5 - i) ^ (lcp_random(state) & 0x100);
        MEM32(LCP_FINDEX + 4 * i) = lcp_random(state) % 3 ? 0xffffffffu : lcp_random(state) % 6;
        MEM32(LCP_C + 4 * i) = (uint32_t)i;
        memory[LCP_STATE + i] = (unsigned char)lcp_random(state);
    }
    /* the rows of Dell and ell, the leftovers of solve_row */
    for (int i = 0; i < 6; ++i) {
        const float dell = lcp_value(state), ell = lcp_value(state);
        memcpy(memory + LCP_DELL + 4 * i, &dell, 4);
        memcpy(memory + LCP_ELL + 4 * i, &ell, 4);
    }
    /* C holds a permutation of the first nc positions, as it does after moves */
    for (int i = clamped - 1; i > 0; --i) {
        const uint32_t j = lcp_random(state) % (uint32_t)(i + 1);
        const uint32_t t = MEM32(LCP_C + 4 * i);
        MEM32(LCP_C + 4 * i) = MEM32(LCP_C + 4 * j);
        MEM32(LCP_C + 4 * j) = t;
    }
}

/* The state the row removal (0x00575420) reads: a symmetric positive definite
 * matrix A (the lower triangle is the matrix, the upper one other numbers),
 * the factor L and the reciprocal diagonal d of the clamped rows in the order
 * of C (A(C[i], C[j]) in the lower triangle at the larger index), the two work
 * vectors. Entries that the removal does not read stay random. */
static void lcp_consistent(uint32_t *state, int rows, int clamped)
{
    double m[8][8], dd[8], a[8][8], ap[8][8], l[8][8], dp[8];
    for (int i = 0; i < rows; ++i) {
        dd[i] = 0.5 + (double)(lcp_random(state) % 64) / 16.0;
        for (int j = 0; j < rows; ++j)
            m[i][j] = j < i ? (double)((int32_t)(lcp_random(state) % 1025) - 512) / 1024.0 : (j == i);
    }
    for (int i = 0; i < rows; ++i) {
        for (int j = 0; j < rows; ++j) {
            double sum = 0;
            for (int k = 0; k < rows; ++k)
                sum += m[i][k] * dd[k] * m[j][k];
            a[i][j] = sum;
            const float stored = j <= i ? (float)sum : lcp_value(state);
            memcpy(memory + LCP_A + 32 * i + 4 * j, &stored, 4);
        }
    }
    int c[8];
    for (int i = 0; i < clamped; ++i)
        c[i] = (int)MEM32(LCP_C + 4 * i);
    for (int i = 0; i < clamped; ++i)
        for (int j = 0; j < clamped; ++j)
            ap[i][j] = a[c[i]][c[j]];
    for (int j = 0; j < clamped; ++j) {
        dp[j] = ap[j][j];
        for (int k = 0; k < j; ++k)
            dp[j] -= l[j][k] * l[j][k] * dp[k];
        for (int i = j + 1; i < clamped; ++i) {
            double sum = ap[i][j];
            for (int k = 0; k < j; ++k)
                sum -= l[i][k] * l[j][k] * dp[k];
            l[i][j] = sum / dp[j];
        }
    }
    for (int i = 0; i < clamped; ++i) {
        for (int j = 0; j < i; ++j) {
            const float stored = (float)l[i][j];
            memcpy(memory + LCP_L + 32 * i + 4 * j, &stored, 4);
        }
        const float reciprocal = (float)(1.0 / dp[i]);
        memcpy(memory + LCP_D + 4 * i, &reciprocal, 4);
    }
    MEM32(LCP_OBJECT + 0x48) = LCP_VECTOR;
    MEM32(LCP_OBJECT + 0x4c) = LCP_WORK;
    for (int i = 0; i < 8 + 16; ++i) {
        const float v = lcp_value(state);
        memcpy(memory + LCP_VECTOR + 4 * i, &v, 4);
    }
}

static void lcp_registers(uint32_t first, uint32_t second)
{
    g_ebx = 0x13572468;
    g_ebp = 0x76543210;
    g_esi = 0x12345678;
    g_edi = 0x9abcdef0;
    g_ecx = first;
    g_edx = 0x0badf00d;
    g_eax = second;
    g_flag_k = FK_ADD;
    g_flag_a = 0x1111;
    g_flag_b = 0x2222;
    g_flag_cf = 1;
    g_fpu_cw = 0x27f;
    memset(memory + STACK - 896, 0x5a, 896);
}

/* 0x005739C0 */
static void compare_lcp_swap(int n, const float left[16], const float right[16])
{
    uint32_t state = 0x2468ace + (uint32_t)n * 2654435761u;
    reset_guest(left, right);
    const int rows = 3 + (int)(lcp_random(&state) % 4);
    lcp_build(n, &state, rows, (int)(lcp_random(&state) % (unsigned)(rows + 1)), 0);
    int first = (int)(lcp_random(&state) % (unsigned)rows), second = (int)(lcp_random(&state) % (unsigned)rows);
    if (first > second) {
        const int t = first;
        first = second;
        second = t;
    }
    g_esp = STACK;
    MEM32(STACK + 4) = LCP_OBJECT;
    lcp_registers((uint32_t)first, (uint32_t)second);
    check_adapter("lcp swap", n, sub_005739C0, __wrap_sub_005739C0, LCP_OBJECT, LCP_SIZE);
}

/* A problem with an index i beyond the clamped ones, the rows of ell and Dell filled. */
static void lcp_start(int n, const float left[16], const float right[16], uint32_t *state,
                      unsigned *clamped, unsigned *index)
{
    reset_guest(left, right);
    const unsigned rows = 3 + lcp_random(state) % 4;
    *clamped = lcp_random(state) % rows;
    *index = *clamped + lcp_random(state) % (rows - *clamped);
    lcp_build(n, state, (int)rows, (int)*clamped, (int)(rows - *clamped));
    g_esp = STACK;
    MEM32(STACK + 4) = LCP_OBJECT;
    lcp_registers(0x3333, *index);
}

/* The forward substitution sub_005B1EA0 is lifted game code. */

/* 0x00573B80 */
static void compare_lcp_add(int n, const float left[16], const float right[16])
{
    uint32_t state = 0x1d2c3b4 + (uint32_t)n * 2654435761u;
    unsigned clamped, index;
    lcp_start(n, left, right, &state, &clamped, &index);
    check_adapter("lcp add", n, sub_00573B80, __wrap_sub_00573B80, LCP_OBJECT, LCP_SIZE);
}

/* 0x00573F50 */
static void compare_lcp_row(int n, const float left[16], const float right[16])
{
    uint32_t state = 0x3e4d5c6 + (uint32_t)n * 2654435761u;
    unsigned clamped, index;
    lcp_start(n, left, right, &state, &clamped, &index);
    g_ecx = LCP_OBJECT;
    check_adapter("lcp row", n, sub_00573F50, __wrap_sub_00573F50, LCP_OBJECT, LCP_SIZE);
}

/* 0x00573C90 */
static void compare_lcp_move_to_c(int n, const float left[16], const float right[16])
{
    uint32_t state = 0x4f5e6d7 + (uint32_t)n * 2654435761u;
    unsigned clamped, index;
    lcp_start(n, left, right, &state, &clamped, &index);
    g_esi = LCP_OBJECT;
    MEM32(STACK + 4) = index;
    check_adapter("lcp move to c", n, sub_00573C90, __wrap_sub_00573C90, LCP_OBJECT, LCP_SIZE);
}

/* 0x00573EB0, with an index in C, mostly, or one that is not */
static void compare_lcp_move_to_n(int n, const float left[16], const float right[16])
{
    uint32_t state = 0x5a6b7c8 + (uint32_t)n * 2654435761u;
    unsigned clamped, index;
    lcp_start(n, left, right, &state, &clamped, &index);
    const unsigned rows = MEM32(LCP_OBJECT + 0x0c);
    index = clamped && lcp_random(&state) % 8 ? lcp_random(&state) % clamped : index % rows;
    lcp_consistent(&state, (int)rows, (int)clamped);
    g_esi = LCP_OBJECT;
    MEM32(STACK + 4) = index;
    check_adapter("lcp move to n", n, sub_00573EB0, __wrap_sub_00573EB0, LCP_OBJECT, LCP_SIZE);
}

static void compare_lcp(int n, const float left[16], const float right[16])
{
    compare_lcp_swap(n, left, right);
    compare_lcp_add(n, left, right);
    compare_lcp_row(n, left, right);
    compare_lcp_move_to_c(n, left, right);
    compare_lcp_move_to_n(n, left, right);
}
