# Pinned Python behavior

Append one line per pinned behavior, with the Python file and line and a short description of the behavior. Mark the matching Rust site with `// py: <file>:<line>`.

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
