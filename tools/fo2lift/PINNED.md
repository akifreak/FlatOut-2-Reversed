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
