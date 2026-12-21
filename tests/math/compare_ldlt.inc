/* The LDLT routines of the LCP solver: forward and backward substitution with
 * a unit lower matrix (rows of 8 floats) and the factorization. Every helper
 * carries the prefix ldlt_, since all these files share one translation unit. */

enum {
    LDLT_BASE = 0x300000,
    LDLT_L = LDLT_BASE,           /* 8 rows of 8 floats */
    LDLT_D = LDLT_BASE + 0x100,   /* 8 floats */
    LDLT_B = LDLT_BASE + 0x140,   /* 8 floats */
    LDLT_SIZE = 0x200
};

static uint32_t ldlt_random(uint32_t *state)
{
    *state = *state * 1664525u + 1013904223u;
    return *state >> 8;
}

/* Finite values with full 24-bit mantissas and varied exponents, some exact
 * integers and some zeros. The products and sums then round in double now and
 * then, and the order of a sum shows; the integers make sums cancel exactly. */
static float ldlt_value(uint32_t *state)
{
    const uint32_t kind = ldlt_random(state) % 16;
    if (kind == 0)
        return 0.0f;
    if (kind < 4)
        return (float)((int32_t)(ldlt_random(state) % 9) - 4);
    const float mantissa = (float)(0x800000u + (ldlt_random(state) & 0x7fffffu)) / 8388608.0f;
    const float signed_mantissa = ldlt_random(state) & 1 ? -mantissa : mantissa;
    /* Now and then a large exponent, so that big terms swallow or cancel small ones. */
    const int spread = ldlt_random(state) % 8 ? 41 : 81;
    return ldexpf(signed_mantissa, (int)(ldlt_random(state) % (uint32_t)spread) - spread / 2);
}

static void ldlt_put(uint32_t address, float value)
{
    memcpy(memory + address, &value, sizeof value);
}

static void ldlt_registers(void)
{
    g_ebx = 0x13572468;
    g_ebp = 0x76543210;
    g_esi = 0x12345678;
    g_edi = 0x9abcdef0;
    g_ecx = 0x0c0ffee0;
    g_edx = 0x0badf00d;
    g_eax = 0x0defaced;
    g_flag_k = FK_ADD;
    g_flag_a = 0x1111;
    g_flag_b = 0x2222;
    g_flag_cf = 1;
    g_fpu_cw = 0x27f;
    for (int i = 0; i < 1200; ++i)
        memory[STACK - 1200 + i] = (unsigned char)(0x80 + i * 7);
}

/* A random L, d and b. The diagonal of L is not used by the routines but is
 * filled, so that a read of it shows. */
static void ldlt_fill(uint32_t *state, bool reciprocals)
{
    memset(memory + LDLT_BASE, 0, LDLT_SIZE);
    for (int i = 0; i < 64; ++i)
        ldlt_put(LDLT_L + 4 * (uint32_t)i, ldlt_value(state));
    const bool cancel = ldlt_random(state) % 3 == 0;
    if (cancel) {
        /* Entries of 1 and -1 pass b through to the sums: terms of 2^30 against
         * terms of 2^-8 swallow each other or cancel, and then the order of the
         * sums decides what is left. */
        for (int i = 0; i < 64; ++i)
            ldlt_put(LDLT_L + 4 * (uint32_t)i, ldlt_random(state) % 5 ? (ldlt_random(state) & 1 ? 1.0f : -1.0f) : 0.0f);
    }
    for (int i = 0; i < 8; ++i) {
        float d = ldlt_value(state);
        if (reciprocals && ldlt_random(state) % 4)
            d = (float)(1 + ldlt_random(state) % 64) / 16.0f;
        ldlt_put(LDLT_D + 4 * (uint32_t)i, d);
        ldlt_put(LDLT_B + 4 * (uint32_t)i, ldlt_value(state));
        if (cancel) {
            const float m = ldlt_value(state);
            ldlt_put(LDLT_B + 4 * (uint32_t)i, ldlt_random(state) % 3 ? ldexpf(m, 30) : ldexpf(m, -8));
        }
    }
}

/* The size of a case: every size from 0 to 8 (and -1 for the routines that
 * accept it), so every remainder of the unrolling by four and by two shows. */
static int ldlt_size(int n, bool negative)
{
    const int count = negative ? 10 : 9;
    return n % count - (negative ? 1 : 0);
}

/* 0x005B1EA0 */
static void ldlt_case_solve_l1(int n, const float left[16], const float right[16])
{
    uint32_t state = 0x6a7b8c9 + (uint32_t)n * 2654435761u;
    reset_guest(left, right);
    ldlt_fill(&state, false);
    ldlt_registers();
    g_esp = STACK;
    MEM32(STACK + 4) = LDLT_L;
    MEM32(STACK + 8) = LDLT_B;
    MEM32(STACK + 12) = (uint32_t)ldlt_size(n, true);
    check_adapter("ldlt solve l1", n, sub_005B1EA0, __wrap_sub_005B1EA0, LDLT_BASE, LDLT_SIZE);
}

/* 0x005B1F40 takes l in ecx. */
static void ldlt_case_solve_l1t(int n, const float left[16], const float right[16])
{
    uint32_t state = 0x7b8c9da + (uint32_t)n * 2654435761u;
    reset_guest(left, right);
    ldlt_fill(&state, false);
    ldlt_registers();
    g_esp = STACK;
    g_ecx = LDLT_L;
    MEM32(STACK + 4) = LDLT_B;
    MEM32(STACK + 8) = (uint32_t)ldlt_size(n, true);
    check_adapter("ldlt solve l1t", n, sub_005B1F40, __wrap_sub_005B1F40, LDLT_BASE, LDLT_SIZE);
}

/* 0x005B2010 */
static void ldlt_case_solve(int n, const float left[16], const float right[16])
{
    uint32_t state = 0x8c9daeb + (uint32_t)n * 2654435761u;
    reset_guest(left, right);
    ldlt_fill(&state, true);
    ldlt_registers();
    g_esp = STACK;
    MEM32(STACK + 4) = LDLT_L;
    MEM32(STACK + 8) = LDLT_D;
    MEM32(STACK + 12) = LDLT_B;
    MEM32(STACK + 16) = (uint32_t)ldlt_size(n, false);
    check_adapter("ldlt solve", n, sub_005B2010, __wrap_sub_005B2010, LDLT_BASE, LDLT_SIZE);
}

/* A symmetric positive definite matrix in the lower triangle of 8 rows, the
 * upper triangle filled with other values: A = M D M^T for a unit lower M, in
 * double and rounded to float. Modes: 0 well conditioned, 1 a near-singular
 * pivot (a tiny entry of D, or a zero one), 2 any numbers, 3 integers. */
static void ldlt_matrix(uint32_t *state, int mode)
{
    memset(memory + LDLT_BASE, 0, LDLT_SIZE);
    double m[8][8], dd[8];
    for (int i = 0; i < 8; ++i) {
        dd[i] = 0.25 + (double)(ldlt_random(state) % 64) / 16.0;
        for (int j = 0; j < 8; ++j)
            m[i][j] = j < i ? (double)((int32_t)(ldlt_random(state) % 2001) - 1000) / 1024.0 : (j == i);
    }
    if (mode == 1)
        dd[ldlt_random(state) % 8] = ldlt_random(state) % 3 ? 0x1p-20 : 0.0;
    if (mode == 3) {
        for (int i = 0; i < 8; ++i) {
            dd[i] = (double)(1 + ldlt_random(state) % 4);
            for (int j = 0; j < i; ++j)
                m[i][j] = (double)((int32_t)(ldlt_random(state) % 5) - 2);
        }
    }
    for (int i = 0; i < 8; ++i) {
        for (int j = 0; j < 8; ++j) {
            double sum = 0;
            for (int k = 0; k < 8; ++k)
                sum += m[i][k] * dd[k] * m[j][k];
            float value = (float)sum;
            if (mode == 2)
                value = ldlt_value(state);
            /* the upper triangle is not read */
            ldlt_put(LDLT_L + 4 * (uint32_t)(8 * i + j), j <= i ? value : ldlt_value(state));
        }
        ldlt_put(LDLT_D + 4 * (uint32_t)i, ldlt_value(state));
    }
}

/* 0x005B21D0 calls the lifted head solves sub_005B20E0 (a row pair) and sub_005B2080
 * (a single row); extraction is not recursive, so they are named here. */
static void ldlt_case_factor(int n, const float left[16], const float right[16])
{
    uint32_t state = 0x9daebfc + (uint32_t)n * 2654435761u;
    reset_guest(left, right);
    ldlt_matrix(&state, (n / 9) % 4);
    ldlt_registers();
    g_esp = STACK;
    MEM32(STACK + 4) = LDLT_L;
    MEM32(STACK + 8) = LDLT_D;
    MEM32(STACK + 12) = (uint32_t)ldlt_size(n, false);
    check_adapter("ldlt factor", n, sub_005B21D0, __wrap_sub_005B21D0, LDLT_BASE, LDLT_SIZE);
}

/* 0x00575420 removes row r from the factor of n2 clamped rows. It calls the
 * lifted sub_005B1A00 (the rank one update) and the memmove stand-in
 * sub_005FFC40, and the object of the LCP solver is the one of the helpers in
 * compare_lcp.inc, now with a consistent matrix, factor and permutation. Every
 * pair (n2, r) with r < n2 up to 8 rows comes round: r = n2 - 1 returns early,
 * r = 0 builds its vector from the permutation, r above 0 solves against the
 * row of L, in blocks of four from r = 4 and n2 = 4. */
static void ldlt_case_remove(int n, const float left[16], const float right[16])
{
    uint32_t state = 0xaebfc0d + (uint32_t)n * 2654435761u;
    int pair = n % 36, n2 = 1;
    while (pair >= n2) {
        pair -= n2;
        ++n2;
    }
    const int r = pair;
    reset_guest(left, right);
    const int rows = n2 + (int)(ldlt_random(&state) % (unsigned)(9 - n2));
    lcp_build(n, &state, rows < 6 ? rows : 6, n2 < 6 ? n2 : 6, 0);
    MEM32(LCP_OBJECT + 0x04) = (uint32_t)n2;
    MEM32(LCP_OBJECT + 0x0c) = (uint32_t)rows;
    for (int i = 0; i < 8; ++i)
        MEM32(LCP_C + 4 * i) = (uint32_t)i;
    for (int i = n2 - 1; i > 0; --i) {
        const uint32_t j = ldlt_random(&state) % (uint32_t)(i + 1);
        const uint32_t t = MEM32(LCP_C + 4 * i);
        MEM32(LCP_C + 4 * i) = MEM32(LCP_C + 4 * j);
        MEM32(LCP_C + 4 * j) = t;
    }
    lcp_consistent(&state, rows, n2);
    ldlt_registers();
    g_esp = STACK;
    MEM32(STACK + 4) = LCP_OBJECT;
    MEM32(STACK + 8) = (uint32_t)r;
    check_adapter("ldlt remove", n, sub_00575420, __wrap_sub_00575420, LCP_OBJECT, LCP_SIZE);
}

static void compare_ldlt(int n, const float left[16], const float right[16])
{
    ldlt_case_remove(n, left, right);
    ldlt_case_factor(n, left, right);
    ldlt_case_solve_l1(n, left, right);
    ldlt_case_solve_l1t(n, left, right);
    ldlt_case_solve(n, left, right);
}
