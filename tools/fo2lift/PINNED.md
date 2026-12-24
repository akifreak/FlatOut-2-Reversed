# Pinned Python behavior

Append one line per pinned behavior, with the Python file and line and a short description of the behavior. Mark the matching Rust site with `// py: <file>:<line>`.
- `Lib/json/encoder.py` (`json.dump`): default separators `", "`/`": "`; `indent=1` uses `","` + newline and one space per level; empty containers stay `[]`/`{}` (`pyjson`)
- `Lib/json/encoder.py` (`ESCAPE_ASCII`, `ESCAPE_DCT`): `ensure_ascii` escapes every char outside ` `..`~` (so DEL as `\u007f`), lowercase `\uXXXX`, surrogate pairs above U+FFFF; `/` is not escaped (`pyjson`)
- `Objects/floatobject.c` (`repr(float)`): shortest round-trip digits, scientific below 1e-4 or from 1e16, exponent at least two digits (`1e-05`, `1e+16`), `.0` added to integral floats (`pyjson::float_repr`); non-finite floats are written as `null` by serde_json (Python writes `NaN`/`Infinity`): a known gap, no output contains one
- `tools/recomp/lift_patches.py:fmt` (line 41): `0x{v:08X}u` from `0x10000` up, else decimal; a negative value stays decimal (`py_fmt::patch_constant`)
- `Lib/string.Formatter` (`{:X}`, `{:08X}`) and `%d`/`%x`: sign, then magnitude; `0N` pads with zeros after the sign to a total width that includes it; `%x` of `-255` is `-ff` (`py_fmt`)
- `external/pcrecomp/tools/lift/lift32.py:298-325` (`_fmt_read`): register by id (`LO16`/`LO8`/`HI8` wrappers), immediate (`_patched_imm` if truthy, so `""` is ignored; `imm & 0xFFFFFFFF`; `reloc(val) or val` only above 0xFFFF, so 0 keeps the value; `0x%08Xu` above 0xFFFF, `0x%Xu` above 9, else decimal), memory through the caller, anything else `???`
- `external/pcrecomp/tools/lift/lift32.py:153-173` (`reg_name`): ST0 is Capstone 5.0 id 114 (the source comment says 224), segment registers `_seg_*`, unknown ids `0 /* unknown reg N */` (`py_fmt::reg_name`)
- `tools/recomp/lift_patches.py:36` (`eval`): `//` floors toward negative infinity, `ZeroDivisionError` is an error; the Rust subset takes literals (`0x`/`0o`/`0b`, `_`, no leading zeros), names from the constants, unary `+`/`-`, `+ - * //`, parentheses; anything else, and any literal or intermediate outside i128, is an error (`expr`)
- Python `int(text, 0)` (`prepare_module.py` base argument): optional sign, `0x`/`0o`/`0b`, single `_` between digits or after the prefix, no leading zeros in a non-zero decimal, surrounding ASCII whitespace; Unicode digits are refused (a gap); the address must then fit `0..=0xFFFFFFFF` (`cli::address`)

- `disasm32.py:235-242`: x86-32 decoders have independent detail and detail-free probe modes.
- `disasm32.py:431-439`: retain the VA, bytes, mnemonic, operand text and native operand order before lifter rewrites.
- `disasm32.py:244-254`: code membership uses raw section size and excludes `.bind`.
- `disasm32.py:390-408`: translate a file window's start once and read a contiguous slice.
- `external/pcrecomp/tools/disasm/disasm32.py:249-256` code ranges: sections with `characteristics & 0x20000020`, not `.bind`, bounded by `raw_size`.
- `external/pcrecomp/tools/disasm/disasm32.py:390-408` `_va_to_offset`/`read_bytes`: code ranges first, then every section by `raw_size`; only the start is translated, the slice is clipped at EOF only.
- `external/pcrecomp/tools/pe/pe_analyze.py:529` IAT map: slot VA = base + IAT RVA; name or `ordinal_N`; strings are ASCII decoded with replacement.
- `tools/recomp/patches/pcrecomp/0001-*.patch` `_code_range`: runs of adjacent code sections, the last run holding the entry point wins, else the first largest run.
- `.venv/.../pefile.py:6267` `get_memory_mapped_image`: header, zero padding or truncation to each section's aligned VA, sections skipped when `SizeOfRawData + PointerToRawData` exceeds the file or the VA is >= 0x10000000.
- `.venv/.../pefile.py:3669` sections are sorted by VirtualAddress (stable).
- `.venv/.../pefile.py:5872-6060` imports: ILT (or IAT when the ILT is empty), ordinal flag, `ordinal 0`/empty names dropped, `ordlookup` names for ws2_32/wsock32/oleaut32 (unknown ordinal in a known DLL gives `ord<N>`).
- `.venv/.../pefile.py:5397-5640` exports: named exports first in name order, then unnamed by function index; no forwarders supported.
- `.venv/.../pefile.py:4262-4345` base relocation blocks keep ABSOLUTE entries; a duplicate (offset, type) in a block makes pefile stop reading the block (refused here).
- `.venv/.../pefile.py:7498-7660` `relocate_image`: HIGHLOW adds the difference mod 2^32, ABSOLUTE is skipped, TLS and load-config address fields are adjusted in the parsed structure, and each parsed import's thunk is overwritten with the new VA of its IAT slot (`ImportData.__setattr__`, `:1587`).
- `.venv/.../pefile.py:3495` `write()` re-packs every parsed structure over the modified bytes; a value that does not fit 32 bits makes pefile fail (refused here).
- `external/flatout2-portmaster/scripts/prepare_module.py:20-22` `relocate_image(base)`, `ImageBase = base`, `write`, then the file is parsed again (its lookup tables now hold VAs, so pefile skips every import descriptor, `pefile.py:5917-5932`).

- `merge_seeds.py:7-15`: fixed seed file order; first original object for each literal address wins.
- `run_lift.py:53-55`: accept scalar and object seeds, with textual addresses parsed using `int(text, 0)`.
- `disasm32.py:397-408,427-431`: translate the start only, then slice contiguous raw bytes including across sections.
- `dll_catalog.py:106-133`: only cache in-section windows by VA and decoder mode; a truncated failure never primes the cache.
- `disasm32.py:192-212,217`: table scans allow four leading misses and two trailing misses; the text-based passes require an absolute table expression.
- `disasm32.py:288-313`: redirect only complete alignment padding, including the MASM fillers and hot-patch exceptions.
- `disasm32.py:342-373`: probe with detail off and a clipped window; accept a return or tail jump, or a full-window stop within 15 bytes before the section end.
- `disasm32.py:483-518`: zero immediate targets are false in CFG recursion but do not trigger indirect jump-table discovery.
- `disasm32.py:512-521`: iterate accumulated switch arms in the oracle's integer set order before pushing them onto a LIFO worklist.
- `disasm32.py:621-630`: scan rel32 opcodes only before `len - 5` and skip the full instruction on a hit.
- `disasm32.py:75-79`: prologue matches may overlap; rewind preceding `mov edi, edi` for hot-patched starts.
- `disasm32.py:764-794,888-898`: sorted discovery rounds, first owner per instruction start, a single data scan after draining the first queue.
- `disasm32.py:669-689`: scan unaligned data pointers in section and byte order; failed probes can repeat.
- `disasm32.py:811-867`: round-wide direct targets precede code-immediate pointers, which are weak evidence.
- `disasm32.py:914-928`: int3 padding and alias classification use the original callers, including callers dropped from the catalog.
- `disasm32.py:971-974`: EH stub regex consumes nonoverlapping shapes even when a shape's FuncInfo has invalid magic.
- `disasm32.py:1020-1029`: sort instructions stably for fallthrough evidence and read conditional targets from operand text.
- `disasm32.py:35,1158,1293; run_lift.py:105-107`: CFG discovery keeps the raw mnemonic; later catalog scans inspect its last word, and lift rebuild maps `rep(z) ret` to `ret`.
- `disasm32.py:1137-1183`: the interior walk evaluates its instruction cap between windows and stops the current window at a visited offset.
- `disasm32.py:1191-1221`: weak candidates probe in oracle set order, bodies walk in insertion order, and deletion preserves the order of survivors.
- `disasm32.py:1362-1381`: clamp against the next start, ignoring aliases as limits and leaving original blocks intact.
- `disasm32.py:1316-1321`: close dispatch targets in sorted rounds, snapshotting starts before the round's insertions.
- `run_lift.py:64-70`: test for a rescued seed's prologue at raw offset `VA - image_base`.
- `jump_table_seeds.py:30-52`: sorted unique blocks, forward then backward, retaining first provenance.
- `prepare_module.py:38-45; reachable_filter.py:51-58`: match prologues based on preceding padding or returns; reachable filtering uses Python's negative indexes for look-behind.
- `reachable_filter.py:80-94,106-137`: relocated data tables follow consecutive slots; exact entries take priority over block holders; own block starts do not add reachability; output is sorted.
- `tools/recomp/lift_patches.py:94-156` scope of an annotated instruction (previous annotated line + 1 up to next annotated line - 1, cut at `void sub_`/`L_`/`}` lines and, below it, blank lines) and `code_*` helpers: `/* */` comments are never changed; `at` needs exactly one hit per copy, `re` counts instructions over all lifted copies (`lift_patches`)
- `tools/recomp/lift_patches.py:175-204` `re` bookkeeping: per-VA `[copies seen, changed]` across files, the "applied already" fallback, `done`/`partial` error check; `\1`/`\g<n>` Python replacement templates are parsed by hand, the pattern is Rust `regex` (`lift_patches`)

- `external/flatout2-portmaster/scripts/lw/analyze.py:12-14,38-71`: the BAD/FP tests see the raw function body, comments included; statements are cut at `/*`; `guess_icall` stops at a label, call, ITAIL, RETURN or jump (`lw`)
- `analyze.py:72-109`: LIFO `work.pop()`, a repeated statement with another depth sets `merge`, a last `err` wins, unknown ITAIL targets are `unknown`, a guessed direct call is recorded once per statement (`lw`)
- `analyze.py:110-122`: at most 20 passes, Gauss-Seidel updates, a later `None` never clears a known delta; stderr counter repr in insertion order (`lw`)
- `annotate.py:21-62`: `strip`, then `apply` replaces the `n`-th `RECOMP_ICALL(` with the n-th `icd`, and the first remaining `RECOMP_CALL(f)` per `cgs` entry (duplicates in order); count mismatches fail; `header` scans both `RECOMP_CALL` regexes over all units, sorted names, `k` defaults to 8 (`lw`)
- `*recomp_[0-9]*.c` glob, `sorted()`, text mode: UTF-8 with universal newlines in, LF out (`lw`)

- `lift32.py:785-787; simd32.py:117-132`: SIMD dispatch uses the original instruction, after scalar patch-site setup; only a true `handles` result calls `emit`, followed by the original instruction comment.
- `simd32.py:135-136,188-192`: SIMD reuses scalar memory addressing and operand formatting; it adds the scalar assignment's semicolon.
- `simd32.py:430-435; lift32.py:743-750`: SIMD COMI changes the setter and sequence only, before formatting the operands; its inline flag-kind store does not suppress the outer wrapper's store.
- `simd32.py:161,176,195-199,496`: only `NotImplementedError` becomes the SIMD fallback; use its bare message verbatim.
