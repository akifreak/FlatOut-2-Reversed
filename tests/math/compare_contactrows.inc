/* 0x0056F2D0 fills the rows of a contact joint. The lifted functions the
 * cases reach: sub_0056F2D0 and its only lifted callee sub_005B1940 (two
 * vectors perpendicular to the normal), which the adapter calls through a hook. */
static uint32_t crow_random(uint32_t *state)
{
    *state = *state * 1664525u + 1013904223u;
    return *state >> 8;
}

static float crow_unit(uint32_t *state)
{
    return (float)((int)(crow_random(state) & 0xffff) - 0x8000) / 32768.0f;
}

static void compare_contact_rows(int n, const float left[16], const float right[16])
{
    enum { JOINT = 0x4000, BODY_A = 0x4200, BODY_B = 0x4400, CONTACT = 0x4600, INFO = 0x4800,
           ROWS_A = 0x5000, ROWS_B = 0x5100, RHS = 0x5200, CFM = 0x5240, LO = 0x5280,
           HI = 0x52c0, FINDEX = 0x5300, SIZE = 0x1400 };
    (void)left;
    reset_guest(left, right);
    uint32_t state = 0x7f4a7c15u * (uint32_t)(n + 1);
    memset(memory + JOINT, 0xa5, SIZE);
    const unsigned mode = (unsigned)n % 16;
    const unsigned variant = (unsigned)n / 16;
    const bool friction = mode & 1, bounce = mode & 2, soft = mode & 4, second = mode & 8;
    const float depths[] = {-0.2f, 0.0f, -0.0f, 0.3f, 0.5f, 0.7f, 100.0f, 0.25f};
    const float scale = (variant % 5 == 0) ? 0.01f : 1.0f;  /* slow bodies stay under the bounce threshold */

    memset(memory + JOINT, 0xa5, 0x80);
    MEM32(JOINT + 8) = 0xa5a5a500u | (friction ? 1u : 0u) | (bounce ? 2u : 0u) | (soft ? 8u : 0u);
    MEM32(JOINT + 0x18) = BODY_A;
    MEM32(JOINT + 0x28) = second ? BODY_B : 0;
    MEM32(JOINT + 0x38) = CONTACT;
    MEMF(JOINT + 0x3c) = (crow_unit(&state) + 1.0f) * (variant % 3 ? 0.5f : 1.5f);
    MEMF(JOINT + 0x40) = (variant % 7 == 3) ? 0.0f : (crow_unit(&state) + 1.0f) * 0.5f;
    for (unsigned side = 0; side < 2; ++side) {
        const uint32_t body = side ? BODY_B : BODY_A;
        for (unsigned i = 0; i < 3; ++i) {
            MEMF(body + 0x30 + 4*i) = 3.0f * crow_unit(&state);
            MEMF(body + 0xd0 + 4*i) = 4.0f * scale * crow_unit(&state);
            MEMF(body + 0xe0 + 4*i) = 2.0f * scale * crow_unit(&state);
        }
    }
    float normal[3] = {crow_unit(&state), crow_unit(&state), crow_unit(&state)};
    const float length = sqrtf(normal[0]*normal[0] + normal[1]*normal[1] + normal[2]*normal[2]);
    for (unsigned i = 0; i < 3; ++i)
        normal[i] = length > 0.0f ? normal[i] / length : (i == 2 ? 1.0f : 0.0f);
    switch (variant % 9) {
    case 1: normal[0] = 1.0f; normal[1] = normal[2] = 0.0f; break;
    case 2: normal[2] = 1.0f; normal[0] = normal[1] = 0.0f; break;
    case 3: normal[1] = -1.0f; normal[0] = normal[2] = 0.0f; break;
    case 4: normal[2] = -0.0f; normal[0] = 0.0f; normal[1] = 1.0f; break;
    default: break;
    }
    for (unsigned i = 0; i < 3; ++i) {
        MEMF(CONTACT + 4*i) = 3.0f * crow_unit(&state);
        MEMF(CONTACT + 0xc + 4*i) = normal[i];
    }
    MEMF(CONTACT + 0x30) = (variant % 4 == 0) ? depths[(variant / 4) % 8] : 0.6f * crow_unit(&state);
    if (variant % 11 == 5)
        memcpy(memory + CONTACT, memory + BODY_A + 0x30, 12);  /* contact on the body: zero offsets */

    MEMF(INFO) = 60.0f * (1.0f + crow_unit(&state));
    MEMF(INFO + 4) = 0.2f * (1.0f + crow_unit(&state));
    MEM32(INFO + 8) = ROWS_A;
    MEM32(INFO + 0xc) = ROWS_A + 16;
    MEM32(INFO + 0x10) = ROWS_B;
    MEM32(INFO + 0x14) = ROWS_B + 16;
    MEM32(INFO + 0x18) = RHS;
    MEM32(INFO + 0x1c) = CFM;
    MEM32(INFO + 0x20) = LO;
    MEM32(INFO + 0x24) = HI;
    MEM32(INFO + 0x28) = FINDEX;
    memset(memory + FINDEX, 0x77, 16);

    memset(memory + STACK - STACK_BELOW, n & 255, STACK_BELOW);
    const uint32_t entry = g_esp = STACK + 4u*(unsigned)(n % 4);
    MEM32(entry + 4) = INFO;
    g_ecx = JOINT;
    g_eax = 0x13572468;
    g_edx = 0x35792468;
    g_ebx = 0xfedcba98;
    g_ebp = 0xdead0000u + (uint32_t)n;
    g_esi = 0x76543210;
    g_edi = 0x24681357;
    g_fpu_cw = 0x27f;
    g_fp_top = n % 2;
    if (g_fp_top)
        g_st[0] = 1.25;
    check_adapter("contact rows", n, sub_0056F2D0, __wrap_sub_0056F2D0, JOINT, SIZE);
}
