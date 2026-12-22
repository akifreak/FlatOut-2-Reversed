# Pinned Python behavior

Append one line per pinned behavior, with the Python file and line and a short description of the behavior. Mark the matching Rust site with `// py: <file>:<line>`.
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
