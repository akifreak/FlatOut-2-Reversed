# R1b: PE module (`tools/fo2lift/src/pe/`)

Status: `FileView`, `MappedView`, imports, exports, relocations, `catalog_code_range`, `iat_map`,
`relocate_write_reopen` implemented by hand (no PE crate). Against the real images (`assets/FlatOut2/`)
the metadata dump, the mapped-image hash, the `FileView` window digest and the relocated DLL are
identical to pefile 2024.8.26 / pcrecomp / `prepare_module.py`. The R0 oracle's PE experiment
(`/tmp/opencode/ref-r4/pe-experiment`) did not exist yet; the comparison was made directly against
pefile on the real files (counts and hashes only).

## What was compared (local, nothing derived from the game is committed)

`FlatOut2.exe` and `d3dx9_30.dll`: header fields, section table, 242/177 imports (28 ordinal imports
of the exe get their `ws2_32` names from pefile's ordlookup), 332 exports of the DLL, all relocation
blocks including ABSOLUTE entries (640 / 524 blocks), `catalog_code_range`, mapped-image SHA-256, and
the SHA-256 of 16-byte `read_bytes` windows plus `code_section_bounds` at every 0x37th VA across the
image: identical text dump from Rust (`real_image_dump`, ignored test) and pefile/pcrecomp logic
(`/tmp/opencode/r1b/pydump.py`).

`relocate_write_reopen` for bases 0x00A00000, 0x10000000 and 0x07000000: the written DLL is
byte-identical to `prepare_module.py`'s output, and the reopened metadata equals pefile's parse of
that file (`real_relocate` ignored test).

## pefile behaviour that matters

- **`relocate_image` trashes the import lookup tables.** `ImportData.__setattr__` for `address`
  (pefile.py:1587) writes `new VA of the IAT slot` into the thunk the symbol was read from (the ILT,
  or the IAT when the ILT is empty). 177 thunks of the DLL differ from the original for this reason,
  not because of a relocation. The relocated file's ILT holds VAs, so pefile's reopen skips every
  import descriptor; `relocate_write_reopen` therefore returns an `Image` with no imports (the exports,
  sections, relocations and views are normal). `Image::parse` stays strict; the reopen uses a private
  `parse_relocated` that skips descriptors as pefile does.
- TLS and load-config fields are adjusted in the parsed structure and re-packed over the relocated
  bytes; the DLL's load config has `Size` 0x48 while its data directory says 0x40 (pefile cuts the
  struct at `Size`), which only matters for `SecurityCookie` and `SEHandlerTable`.
- pefile sorts sections by VirtualAddress; `Metadata::sections` is in that order.

## The proven feature set (anything else is refused with `pe::Unsupported`)

PE32, x86 image; optional header size `96 + 8 * NumberOfRvaAndSizes`; `SectionAlignment >= 0x1000`,
`FileAlignment >= 0x200`; sections VA-aligned, non-overlapping, raw data sector-aligned and inside the
file; no bound or delay-load imports; imports/exports/relocations that pefile reads without a warning
(names with unexpected characters, truncated tables, forwarded exports, duplicate relocation entries,
block sizes < 8 are refused where pefile would warn and keep a partial result). For relocation:
only ABSOLUTE and HIGHLOW entries, each HIGHLOW dword inside a section's raw data and outside every
structure pefile re-packs (headers, import/export/resource/debug directories, IAT), load config `Size`
0x40/0x44/0x48, no 32-bit overflow in the TLS/load-config/import-thunk values, and a new base for
which every thunk value is >= max(file size, SizeOfImage) and < 2 GB (so the reopened file's import
descriptors fail to read the same way pefile's do).

Unmodified structures are assumed to re-pack to their original bytes (true for both real images).

## Decisions and gaps

- `Metadata::imports[].name` holds the name after pefile's ordlookup and `ordinal` keeps the ordinal
  (pefile's attributes); `iat_map` uses the name, else `ordinal_N`, as pcrecomp does.
- Forwarded exports are refused (no `forwarder` field in `Export`); the real DLL has none.
- `code_section_bounds` saturates its end at `u32::MAX` (a section past the 32-bit space).
- Added to the frozen API: `Image::raw()`, `Section::trimmed_name()`, `pe::Unsupported` (the refusal
  type, downcastable from the `Result` error); `Layout` and `parse_relocated` are crate-private.
- `src/pe/ordlookup.rs` is generated data from pefile's `ordlookup` package (MIT, Copyright (c)
  2004-2024 Ero Carrera): **the integrator should list the pefile licence in the notices** (R1c's
  `NOTICES-crates.md` covers crates only).
- Two ignored developer tests (`real_image_dump`, `real_relocate`) read a real image from
  `FO2LIFT_PE_REAL` and write to `FO2LIFT_PE_DUMP`; they run only on request and print/commit nothing.
- Not learnable here: whether the Steam and GOG DLLs are the same file (one install).
- Seen in the DLL, handled: a security directory with a 6864-byte overlay (copied verbatim), resource
  and debug directories, load config, IAT directory, no TLS. In the exe: TLS (not relocated by this
  path), 28 ordinal imports, 306 ABSOLUTE padding entries.

## Follow-up: `Image::open` reads the relocated shape

- `Image::open` / `Image::parse` (frozen signatures) now accept `prepare_module.py`'s output. There is
  no separate opener: `parse_relocated` is gone and `relocate_write_reopen` uses `Image::parse` too.
- Rule: when a descriptor's hint/name RVA cannot be fetched (pefile's `PEFormatError`), the lookup table
  must be exactly the relocated shape, every entry `image_base + first_thunk + 4 * idx`. Then the
  descriptor is skipped and counted as pefile does (more than five end the walk); the file's
  `metadata().imports` are empty. Any other unreadable table is refused ("neither hint/name RVAs nor
  the VAs of their IAT slots"). Strictness elsewhere is unchanged.
- Checked: the real DLL relocated by `prepare_module.py` (base 0xA00000) opens, its metadata dump equals
  pefile's, and the Rust-written file is still byte-identical to Python's. Test:
  `open_accepts_the_relocated_shape_and_still_refuses_malformed_files` (synthetic relocated PE, two
  tampered lookup tables, a truncated file, PE32+).
- `tools/fo2lift/NOTICES-pefile.md` holds the pefile MIT text; `tests/notices.rs` gained
  `pefile_notice_covers_the_ordinal_tables` (text, copyright line, file name, and that the generated
  tables still carry their provenance header). `notices.py` covers crates only and needed no change.
- Consequence for R5: `prepare-module`'s second open of the analysis DLL yields no imports (as pefile);
  the catalog's IAT map for the DLL is therefore empty, as in Python.
