# recomp_types.h / recomp_simd.h

Based on the NFSU2 port, [manuelpllull/nfsu2-recompiled-r36s](https://github.com/manuelpllull/nfsu2-recompiled-r36s)
(MIT), `ports/r36s/sdk/include/recomp32/`, commit `50a2fe4b8037719c8ce577fbb4a471d5f2084d6b`.

The FlatOut 2 runtime (`external/flatout2-portmaster`) needs this extended header: `RecompCpu` / `RECOMP_TLS_STRUCT`,
the x87 window (`RECOMP_X87_WINDOW`, `RECOMP_X87_SLOTS`), `V128`. pcrecomp's own `runtime/recomp32/recomp_types.h`
has none of it. Upstream's copy never reached its repository: its `.gitignore` pattern `recomp_*.h`, meant for the
lifted output, matches it too. Its `sdk/include/recomp32/*.orig-nfsu2` files are byte-identical to the NFSU2 port's,
so this is the closest available version; FlatOut 2-specific edits upstream may have made are unknown.

`tools/recomp/build.sh` puts this directory first on every include path. The force-included `arm64_guest.h`
pulls it in before any lifted source, and its include guard keeps pcrecomp's copy out.

Local change in `recomp_types.h` (2026-12-20). GCC and Clang now use the byte-aligned guest memory
types on x86 hosts as well. A 32-bit guest stack may hold a 64-bit integer at a four-byte boundary.
The store at `0x0056E26E` in the marker reset is one example. UBSan reported it through `MEM64`
when running `python3 tests/math/check.py --lift --sanitize`. The two host builds recompile guest
objects when this header changes.
