# fo2lift interfaces

The public Rust signatures live in `src/<module>/mod.rs`. PE addresses are
32-bit VAs unless named RVA or offset; ranges are half-open. The round-4
comparison formats below are for local use with the Python oracle.

## Decode and truncation

`cs::Decoder` is an x86-32 Intel-syntax decoder with skipdata off. `Detail` uses
Capstone detail and preserves operands in order; `Probe` disables detail and
returns an empty operand list. Both preserve the native mnemonic, operand text
and instruction bytes, before caller-specific rewrites (such as `rep ret`)
or narrowing an immediate to a VA. The address passed to Capstone is the VA
of the first byte supplied; relative operands and their text depend on it.
`Instruction` owns its data. Only `bytes[..size]` holds instruction bytes;
the rest of the byte array is zero.

`decode_one` returns `Exhausted` for an empty slice and
`Undecodable { remaining: bytes.len() }` when Capstone cannot decode the
first instruction of a nonempty slice. A short slice is passed as-is.
Capstone does not distinguish an invalid encoding from an incomplete one.
A short-window stop is observable as `Undecodable` on the short slice and a
valid record on a longer slice for the same start. For the function-body
probe, independently apply `disasm32.py:342-373`: clip the request to the
code section end, stop on a terminating mnemonic, otherwise accept only
when the consumed bytes are within 15 bytes of the requested end and the
request did not reach the section end. Empty input fails that probe.

### Binary decode record

Use the fields in this order; integers wider than one byte are little
endian, signed fields are two's complement, and there is no padding:

| Record | Fields |
|---|---|
| Exhausted | tag `0` (`u8`) |
| Instruction | tag `1` (`u8`), address (`u32`), size (`u8`), exactly `size` instruction bytes, mnemonic, operand text, operand count (`u8`), operands |
| Undecodable | tag `2` (`u8`), remaining (`u64`) |

Mnemonic and operand text are each `u16` byte length followed by UTF-8 bytes
without a NUL. Each operand has kind (`u8`) then size in bytes (`u8`) followed
by the kind payload:

| Kind | Value | Payload |
|---|---:|---|
| Invalid | 0 | none |
| Register | 1 | raw Capstone register ID (`u16`) |
| Immediate | 2 | raw Capstone immediate (`i64`) |
| Memory | 3 | segment, base, index (raw `u16` IDs, zero when absent), scale (`i32`), displacement (`i64`) |

`cs::encode_decode` appends one such record. The binary shim layout is
private to `cs`; a native struct's padding and byte order never enter the
comparison format.

### Per-offset digests

`decode-digest` produces one row per VA in the union of pcrecomp's raw code
section ranges (`FileView::code_section_bounds`), in increasing VA order.
The offset shown is the start translation in the selected view: file
offset for `--file-view`, RVA for `--mapped`. Both use the same start VAs.
Read up to 16 contiguous bytes at each VA, through that view, including
across a section boundary. `available` is the actual number of bytes read,
zero for an empty or unmapped slice.

For each mode, in order `Detail`, `Probe`, independently decode the first
instruction for each prefix length from 1 through `available`. The digest
is SHA-256 of `offset:u32, va:u32, available:u8` followed by, for each mode
in that order, the mode tag (`Detail=0`, `Probe=1`, `u8`) followed by the
length (`u8`) and decode record for every attempted length in ascending
order. There is one SHA-256 per row; the hash covers instruction identity
at short lengths as well as stops. Rows on stdout are tab-separated, LF
terminated, with no header:

```text
<offset as 8 lowercase hex digits>	<VA as 8 lowercase hex digits>	<available as decimal>	<SHA-256 as lowercase hex>	<detail sizes>	<probe sizes>
```

Each sizes field has 16 comma-separated entries for lengths 1 through 16:
decimal instruction size on success, `0` for an attempted decode that
stopped, `-` for an unavailable length. A size appearing at a longer
length after a shorter stop is the truncation witness for that offset and
mode. Do not silently classify every short stop as truncation.

## Catalog window trace

The trace is an LF-terminated stream of JSON objects, one per logical
window in the order the catalog starts consuming the windows. The keys
are, in order, `va`, `requested`, `available`, `mode`, `sizes`. Addresses
and lengths are decimal JSON integers; use `pyjson::Style::Default`.
`requested` is the read size
after any caller clipping; `available` is the contiguous slice length
or `null` for an unmapped read. `mode` is `"detail"` or `"probe"`.
`sizes` is the ordered sequence of instructions actually yielded to that
caller, including the last one if it triggers a break. A read with no
instructions has an empty list. Include detail recursion and dispatch
closure, body probes, and the detail-free interior walk
(`disasm32.py:1079,1147-1157`); window batching inside `decode()` is not a
new logical window. No row is emitted for a path that rejects a candidate
before requesting a decode window, or for non-decoding data reads.

For example, a short slice whose caller stops after the first instruction:

```json
{"va": 4096, "requested": 16, "available": 3, "mode": "detail", "sizes": [1]}
```

Keep the trace in Python pass and traversal order, including repeated
windows; do not sort or deduplicate it. A cache hit emits the same logical
record as a fresh decode. Key by VA, separate the modes, and cache only a
window and instruction inside the same raw code section. The remaining
window must contain the entire cached instruction. In particular, do
not reuse a failure derived from a deliberately shortened input for a
longer input. Decode cross-section and data-start windows uncached.

## PE views

- `pe::Image::open(path)` or `parse(raw)` owns the PE32 file bytes.
  `metadata()` exposes the numeric headers, ordered sections, imports,
  exports and relocation blocks (including ABSOLUTE entries). Names
  retain their original bytes; an eight-byte section name is compared
  after trimming trailing NULs. IAT RVAs and export/relocation RVAs
  are relative to the image base. `iat_map()` uses slot VAs and Python's
  `ordinal_N` fallback. Its strings follow the pcrecomp ASCII decoding
  with replacement. Other callers can use the raw names and decode as
  their own scripts do.
- `FileView::new(raw, image_base, sections)` can also borrow synthetic
  inputs. `code_section_bounds(va)` finds the first matching section
  in section-table order with `characteristics & 0x20000020 != 0`, excluding
  `.bind`, using `raw_size` for the bound. `file_offset(va)` tries those
  code ranges first, then all sections in section-table order using
  `raw_size`. Translate only the **start** of a slice:
  `raw_offset + (va - image_base - virtual_address)`. `read_bytes(va, n)`
  returns `None` when the start cannot be translated, otherwise a
  contiguous raw slice clipped only at EOF (possibly empty). There is
  no whole-window section limit, remapping, or zero-fill. `raw_bytes()`
  allows the raw-by-RVA seed rescue in `run_lift.py:69`.
- `Metadata::catalog_code_range` implements the patched `pe_analyze.py`
  sweep range: ignore `.bind`, `.rsrc`, and `.reloc` as code, select the
  run containing the entry point (or the largest run), and use
  `max(virtual_size, raw_size)` for a section's effective end. This is
  distinct from code membership for `FileView` and the executable
  `virtual_size` checks in portmaster's DLL scripts.
- `Image::mapped_view()` supplies `MappedView::bytes()` with pefile's
  `get_memory_mapped_image()` layout, indexed directly by RVA, with
  PE headers and zero-filled gaps as pefile includes them. Reads via
  `read_rva` / `read_bytes` return a contiguous slice clipped at the
  mapped buffer end, with `None` for a start outside the buffer
  (at the end gives an empty slice). Callers reproducing script-specific
  Python slice/index behavior can access the underlying bytes.
- `relocate_write_reopen(src, base, dst)` uses the source layout,
  reproduces pefile's `relocate_image`, sets `ImageBase`, writes with
  parsed-structure repacking, then parses the file at `dst` and returns
  that fresh `Image`. The source is not overwritten. The proven feature
  set comes from R0's PE experiment; refuse unsupported features with a
  diagnostic. The input need not have the same file hash as the oracle.

## JSON and integer formatting

`pyjson::Style::Default` uses Python `json.dump` separators `", "` and
`": "` with no indentation. It is used by catalog, seed merge, jump-table
seeds, reachable filter and lw analyze. `Style::IndentOne` uses one
space per nesting level and LF, comma followed by newline between items,
and `": "` between keys and values; empty containers stay on one line.
It is used for prepare-module's seeds and later for lift statistics.
Neither style appends a newline. Both use `ensure_ascii=True` with
lowercase `\u` escapes and surrogate pairs when needed, and retain
insertion order for object keys. Catalog blocks serialize as
`[start, end, successors, is_exit_as_integer]`.

`py_fmt` covers Python sign/magnitude formatting for `{:X}`, `%d` and `%x`,
as well as the lift-patch constant format (decimal below `0x10000`,
otherwise zero-padded hex with at least eight digits and a `u` suffix).
`fmt_read` follows `lift32.py:298-325`, with register, immediate and
memory cases; the memory callback owns lifter-specific address formatting.
`expr::eval` supports integer literals, names, unary `+`/`-`, binary
`+ - * //`, and parentheses. `//` floors toward negative infinity.
Literals and intermediates must fit signed 128-bit integers; unsupported
syntax, overflow, unknown names and division by zero are errors.

## Command line

Each command receives the OS arguments after its own name. Use OS paths
without lossy conversion; keywords and values such as addresses are text.
Keep the scripts' positional argument order and documented options.
Argument count, option and malformed command-line address errors are
usage errors. Outputs and progress follow the corresponding Python
command's channels; diagnostics go to stderr. Rust text files use LF.

| Command | Arguments |
|---|---|
| `--version` | none |
| `selftest` | none |
| `decode-digest` | `<image> --file-view\|--mapped` (exactly one view flag) |
| `merge-seeds` | `<lift-dir>` |
| `catalog` | `<image> <seeds.json> <catalog.json> [--window-trace <path>]` |
| `jump-table-seeds` | `<image> <catalog.json> <out.json>` |
| `prepare-module` | `<original.dll> <base> <analysis.dll> <seeds.json>` |
| `reachable-filter` | `<exe> <analysis.dll> <catalog.json> <out.json>` |
| `lift-patches` | `[--dry-run] <patch-list> <gen-dir> [<header-out>]` |
| `lw` | `strip <gen-dir>`; `analyze <gen-dir> <info.json>`; `apply <gen-dir> <info.json>`; `header <gen-dir> <info.json> <out.h>` |

`--window-trace` writes the optional developer trace separately from
catalog stdout and the catalog JSON. The `prepare-module` base uses
Python `int(text, 0)` constrained to a PE32 address. `merge-seeds` prints
the merged count; `reachable-filter` discovers `jumptable_seeds.json`
next to its input catalog. For `lift-patches`, `--dry-run` is the leading
option, and the optional header path is ignored in that mode.

Exit codes: `0` for success, `1` for failed work (I/O, malformed input
files, unsupported features or a failed self-test), and `2` for usage
errors. `fo2lift --version` prints a single line:

```text
fo2lift <crate-version> (git <commit>; capstone <major.minor.patch>)
```

The commit is the full Git SHA captured at build time (`unknown` when
building without Git metadata). The Capstone version is the linked pin;
the skeleton reports `unavailable` until R1a links it. `selftest` is a
runtime check of the native shim layout and a fixed synthetic decode;
the skeleton returns exit 1 until the shim is present.

`main.rs`'s subcommand table and `PINNED.md` are append-only registries.

## Round-1 (run 2) commands: frozen signatures

Each row's arguments follow the Python script's own argument parsing. `--config` of `lift` is the one documented deviation:
`run_lift.py` finds its config beside its scripts directory, the binary cannot (the builder will pass it in S4).

| Command | Arguments | Python | Owner |
|---|---|---|---|
| `reloc-seeds` | `<exe> <out.json>` | portmaster `scripts/reloc_seeds.py` | R4c |
| `exe-profile` | `<exe> <out.h>` | portmaster `scripts/make_exe_profile.py` | R4c |
| `text-tables` | `<exe> <gen-dir> <out.h>` | portmaster `scripts/make_text_tables.py` | R4c |
| `rtti` | `<exe> --seeds <out.json>` | pcrecomp `tools/cpp/rtti.py` | R4c |
| `vtable-scan` | `<exe> --seeds <out.json>` | pcrecomp `tools/cpp/vtable_scan.py` | R4c stretch |
| `sled-seeds` | `<exe> <catalog.json>` (in place) | portmaster `scripts/sled_seeds.py` | R4c stretch |
| `data-pointer-rescue` | `<exe> <catalog.json>` (in place) | portmaster `scripts/data_pointer_rescue.py` | R4c stretch |
| `lift` | `<image> <catalog.json> <gen-dir> [--prefix <p>] --config <dir>` | portmaster `scripts/run_lift.py lift` | R6 |

The module `simd` (R7) has no command: R6's checkpoint 1 freezes its interface in `LIFTER.md` and `src/simd/mod.rs`.
