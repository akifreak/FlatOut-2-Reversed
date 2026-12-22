/* Exercise the link boundary without loading a game image. The runtime
 * normally provides the guest CPU, memory base and the lifted asin call. */
#include "recomp_types.h"

RECOMP_TLS RecompCpu g_cpu;
ptrdiff_t g_mem_base;

void sub_0064F050(void)
{
    abort();
}

/* The refill of the sweep's record pool is lifted game code too. */
void sub_0054C7A0(void)
{
    abort();
}

void sub_006042B0(void)
{
    abort();
}

recomp_func_t recomp_lookup_manual(uint32_t address)
{
    (void)address;
    return 0;
}

recomp_func_t recomp_lookup(uint32_t address)
{
    (void)address;
    return 0;
}

recomp_func_t recomp_lookup_import(uint32_t address)
{
    (void)address;
    return 0;
}

void sub_00574A50(void)
{
    abort();
}

void sub_005B1EA0(void)
{
    abort();
}

void sub_005B1F40(void)
{
    abort();
}

void sub_00575420(void)
{
    abort();
}

void sub_005B1A00(void)
{
    abort();
}

void sub_005FFC40(void)
{
    abort();
}

void sub_00572FB0(void)
{
    abort();
}

void sub_0054D260(void)
{
    abort();
}

void sub_006035E0(void)
{
    abort();
}

void sub_006023ED(void)
{
    abort();
}

void sub_0054D440(void)
{
    abort();
}

void sub_0056D6D0(void)
{
    abort();
}

void sub_00562BB0(void)
{
    abort();
}

void sub_0056D3D0(void)
{
    abort();
}

void sub_00571080(void)
{
    abort();
}

void sub_0056F7D0(void)
{
    abort();
}

#define ADAPTER(name) extern void __wrap_##name(void);
#include "adapters.inc"
#undef ADAPTER

/* Keep every relocation in optimized builds, including with section GC. */
#define ADAPTER(name) __wrap_##name,
static void (*volatile adapters[])(void) = {
#include "adapters.inc"
};
#undef ADAPTER

int main(void)
{
    for (size_t i = 0; i < sizeof adapters / sizeof adapters[0]; ++i) {
        if (!adapters[i])
            return 1;
    }
    return 0;
}

void sub_005B2010(void)
{
    abort();
}

void sub_005B21D0(void)
{
    abort();
}

void sub_00573F50(void)
{
    abort();
}

void sub_00573B80(void)
{
    abort();
}

void sub_00573C90(void)
{
    abort();
}

void sub_00573EB0(void)
{
    abort();
}

void sub_00574030(void)
{
    abort();
}

void sub_005B1940(void)
{
    abort();
}

void sub_0056F2D0(void)
{
    abort();
}

/* The runtime's hook of the world step's entry. */
uint32_t g_recomp_skip_function;

void recomp_hook(uint32_t va)
{
    (void)va;
}
