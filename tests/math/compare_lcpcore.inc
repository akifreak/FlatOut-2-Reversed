/* The direction of one step of the LCP solver (0x00574030), against the lift.
 * The two substitutions it calls, sub_005B1EA0 and sub_005B1F40, are lifted
 * game code that the adapter reaches through hooks. Every helper here carries
 * the prefix lcpc_, since all these files share one translation unit. */

enum {
    LCPC_OBJECT = 0x220000,
    LCPC_A = LCPC_OBJECT + 0x100,
    LCPC_L = LCPC_OBJECT + 0x200,
    LCPC_D = LCPC_OBJECT + 0x300,
    LCPC_DELL = LCPC_OBJECT + 0x340,
    LCPC_ELL = LCPC_OBJECT + 0x380,
    LCPC_TMP = LCPC_OBJECT + 0x3c0,
    LCPC_Q = LCPC_OBJECT + 0x400,
    LCPC_OUT = LCPC_OBJECT + 0x440,
    LCPC_C = LCPC_OBJECT + 0x480,
    LCPC_X = LCPC_OBJECT + 0x4c0,
    LCPC_SIZE = 0x600
};

static uint32_t lcpc_random(uint32_t *state)
{
    *state = *state * 1664525u + 1013904223u;
    return *state >> 8;
}

/* A float of either sign with all 24 bits of the mantissa and an exponent
 * from -3 to 2, so that sums of products round differently in different
 * orders, sometimes one of a coarse grid or a larger one. */
static float lcpc_value(uint32_t *state)
{
    const uint32_t mantissa = lcpc_random(state) & 0x7fffff;
    float v = (float)(0x800000 | mantissa) * 0x1p-23f * ldexpf(1.0f, (int)(lcpc_random(state) % 6) - 3);
    if (lcpc_random(state) % 4 == 0)
        v = (float)((int32_t)(lcpc_random(state) % 4001) - 2000) / 512.0f;
    if (lcpc_random(state) % 32 == 0)
        v *= 64.0f;
    return lcpc_random(state) % 2 ? v : -v;
}

static void lcpc_store(uint32_t address, float value)
{
    memcpy(memory + address, &value, 4);
}

static float lcpc_load(uint32_t address)
{
    float value;
    memcpy(&value, memory + address, 4);
    return value;
}

/* A step of a problem with n rows: nc clamped indices (the first nub of them
 * unbounded), nn at a bound, and the index i behind them. A is symmetric and
 * positive definite; L and d hold its factor for the rows of C, in the order of
 * C. The remaining arrays hold values a step would leave, or anything. */
static void lcpc_build(uint32_t *state, int n, int nc, int nn, int nub)
{
    memset(memory + LCPC_OBJECT, 0, LCPC_SIZE);
    MEM32(LCPC_OBJECT + 0x00) = (uint32_t)nub;
    MEM32(LCPC_OBJECT + 0x04) = (uint32_t)nc;
    MEM32(LCPC_OBJECT + 0x08) = (uint32_t)nn;
    MEM32(LCPC_OBJECT + 0x0c) = (uint32_t)n;
    MEM32(LCPC_OBJECT + 0x10) = LCPC_A;
    MEM32(LCPC_OBJECT + 0x2c) = LCPC_TMP;
    MEM32(LCPC_OBJECT + 0x30) = LCPC_L;
    MEM32(LCPC_OBJECT + 0x34) = LCPC_D;
    MEM32(LCPC_OBJECT + 0x38) = LCPC_Q;
    MEM32(LCPC_OBJECT + 0x3c) = LCPC_OUT;
    MEM32(LCPC_OBJECT + 0x40) = LCPC_DELL;
    MEM32(LCPC_OBJECT + 0x44) = LCPC_ELL;
    MEM32(LCPC_OBJECT + 0x58) = LCPC_C;
    double b[8][8], a[8][8];
    for (int r = 0; r < 8; ++r)
        for (int c = 0; c < 8; ++c)
            b[r][c] = (double)lcpc_value(state) / 4.0;
    for (int r = 0; r < 8; ++r)
        for (int c = 0; c < 8; ++c) {
            double sum = r == c ? 1.0 : 0.0;
            for (int k = 0; k < 8; ++k)
                sum += b[r][k] * b[c][k];
            a[r][c] = (double)(float)sum;
        }
    for (int r = 0; r < 8; ++r)
        for (int c = 0; c < 8; ++c)
            lcpc_store(LCPC_A + 32 * (uint32_t)r + 4 * (uint32_t)c, (float)a[r][c]);
    /* C: the unbounded ones keep their place, the others are in any order */
    for (int j = 0; j < 8; ++j)
        MEM32(LCPC_C + 4 * (uint32_t)j) = (uint32_t)j;
    for (int j = nc - 1; j > nub; --j) {
        const uint32_t k = (uint32_t)nub + lcpc_random(state) % (uint32_t)(j - nub + 1);
        const uint32_t t = MEM32(LCPC_C + 4 * (uint32_t)j);
        MEM32(LCPC_C + 4 * (uint32_t)j) = MEM32(LCPC_C + 4 * k);
        MEM32(LCPC_C + 4 * k) = t;
    }
    /* L D L^T = A(C, C) */
    double l[8][8], d[8];
    for (int j = 0; j < nc; ++j) {
        for (int k = 0; k <= j; ++k) {
            double sum = a[MEM32(LCPC_C + 4 * (uint32_t)j)][MEM32(LCPC_C + 4 * (uint32_t)k)];
            for (int m = 0; m < k; ++m)
                sum -= l[j][m] * l[k][m] * d[m];
            if (k == j)
                d[j] = sum;
            else
                l[j][k] = sum / d[k];
        }
        lcpc_store(LCPC_D + 4 * (uint32_t)j, (float)(1.0 / d[j]));
        for (int k = 0; k < j; ++k)
            lcpc_store(LCPC_L + 32 * (uint32_t)j + 4 * (uint32_t)k, (float)l[j][k]);
        lcpc_store(LCPC_L + 32 * (uint32_t)j + 4 * (uint32_t)j, lcpc_value(state));
    }
    for (int j = 0; j < 8; ++j) {
        lcpc_store(LCPC_DELL + 4 * (uint32_t)j, lcpc_value(state));
        lcpc_store(LCPC_ELL + 4 * (uint32_t)j, lcpc_value(state));
        lcpc_store(LCPC_TMP + 4 * (uint32_t)j, lcpc_value(state));
        lcpc_store(LCPC_Q + 4 * (uint32_t)j, lcpc_value(state));
        lcpc_store(LCPC_OUT + 4 * (uint32_t)j, lcpc_value(state));
        lcpc_store(LCPC_X + 4 * (uint32_t)j, lcpc_value(state));
    }
}

static void lcpc_registers(void)
{
    g_ebx = 0x13572468;
    g_ebp = 0x76543210;
    g_esi = 0x12345678;
    g_edi = 0x9abcdef0;
    g_ecx = 0x2468ace0;
    g_edx = 0x0badf00d;
    g_eax = LCPC_OBJECT;
    g_flag_k = FK_ADD;
    g_flag_a = 0x1111;
    g_flag_b = 0x2222;
    g_flag_cf = 1;
    g_fpu_cw = 0x27f;
    memset(memory + STACK - 1000, 0x5a, 1000);
}

/* 0x00574030 */
static void compare_lcpcore(int n, const float left[16], const float right[16])
{
    uint32_t state = 0x1a2b3c4 + (uint32_t)n * 2654435761u;
    reset_guest(left, right);
    /* the sizes cycle through every case of the game's code */
    const int nc = n % 10 < 8 ? n % 10 : (int)(lcpc_random(&state) % 8);
    const int rows = nc + 1 + (int)(lcpc_random(&state) % (unsigned)(8 - nc));
    const int nn = (int)(lcpc_random(&state) % (unsigned)(rows - nc));
    const int index = nc + nn + (int)(lcpc_random(&state) % (unsigned)(rows - nc - nn));
    const int nub = (int)(lcpc_random(&state) % 4) ? 0 : (int)(lcpc_random(&state) % (unsigned)(nc + 1));
    lcpc_build(&state, rows, nc, nn, nub);
    static const int32_t directions[] = {1, -1, 1, -1, 0, 7, -3};
    g_esp = STACK;
    MEM32(STACK + 4) = LCPC_X;
    MEM32(STACK + 8) = (uint32_t)index;
    MEM32(STACK + 12) = (uint32_t)directions[lcpc_random(&state) % 7];
    lcpc_registers();
    check_adapter("lcp direction", n, sub_00574030, __wrap_sub_00574030, LCPC_OBJECT, LCPC_SIZE);
}
