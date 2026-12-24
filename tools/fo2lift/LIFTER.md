# Lifter contract

References below are to the patched `build/pcrecomp/tools/lift/{lift32,simd32}.py`
and `external/flatout2-portmaster/scripts/run_lift.py`. The `lift` command in
[INTERFACES.md](INTERFACES.md) uses the raw writer outputs, before lift patches,
lw and developer name injection.

## Python state

`run_lift.py:128–164` creates one `Lifter` per image. It rebuilds each function
from the mapped image and its catalog blocks, in catalog order; the rebuild
retains Capstone operands and bytes and maps `repz ret`/`rep ret` to `ret`
(`:94–112,199–224`). Overrides and exclusions bypass the lifter.

| `Lifter` member | Initialization, lifetime and use |
|---|---|
| `iat_map` | Import slot to DLL/name, `lift32.py:246`; direct-call resolution at `:1460–1463`. |
| `func_names` | Known call names, `:247,1464–1465`; the writer passes `{}`. |
| `lifted` | All catalog VAs (not just the current unit). An absent set trusts every target; with a set, unknown direct calls become `RECOMP_ICALL` (`:248–252,1466–1473`). |
| `precise_sbb` | Constructor option, defaults false (`:238–241,253`); the special SBB carry path reads it at `:1310–1319`. |
| `precise_carry` | Constructor option, defaults false; the writer passes true. ADC and SBB use `recomp_carry` when set (`:254–260,1279,1301`). |
| `reloc` | Optional static-address remapping callback (`:261–265,330–331,379–380`); the writer leaves it unset. |
| `patch_sites` | Runtime dword rewrite sites, empty for this writer (`:266–269,765–774`). |
| `hook_sites` | Addresses where a hook is emitted before the instruction (`:270–274,2149–2150`), supplied from config by the writer; no hooks with the DLL prefix. |
| `_patched_imm`, `_patched_disp` | Start as `None` (`:275–276`); cleared for every instruction before SIMD dispatch. If the start of its trailing dword (`address + size - 4`) is a configured patch site, a matching immediate takes priority over a matching memory displacement (`:765–774`). The formatters read the resulting expression or `(placeholder, expression)` (`:327–328,376–377`). |
| `_labels`, `_jump_targets` | Start as `None` (`:277–278`); `lift_function` replaces both sets on entry (`:2203–2206`). Labels distinguish local branches/tails and the possible computed-jump arms are their intersection (`:1500,1523,2145–2148,2173–2179,2211–2213`). |
| `_flag_state` | `None` or `(setter_mnemonic, operands_str)` (`:279`). Scalar handlers capture a setter/operand pair or invalidate it; `_make_condition` consumes it (`:563–739`). In `lift_function`, reset on the first block and at every block start except the conditional fallthrough described below (`:2230–2236`). |
| `_flag_seq` | Starts at zero (`:280`). `_flag_capture` increments it (`:554`), as do explicit flag writers at `:1220,1453,1723,1833,2029` and SIMD. `lift_instruction` compares it only within one instruction; `lift_function` does not reset it (`:743–750,2230–2236`). |
| `_flag_width` | Created/updated by `_flag_capture` (`:555`), read with default 32 for parity (`:637`). It is not cleared at block or function entry; parity only consults it with a matching live setter. |
| `_insn_flag_width` | Reset to 32 at the start of **each instruction** (`:744`), narrowed only by `_flag_capture` (`:556`). If the sequence changed and the flag state is live, the outer instruction wrapper appends `_flag_k`, using `FK_NARROW` if this width is below 32 (`:743–750`). |
| `_fp_depth` | Initialized to zero at `:281`; no reads or subsequent writes. The emitted x87 state is runtime state, not lifter state (`:2188–2194`). |
| `_simd` | One `SimdEmitter(self)` per lifter (`:282–287`); its `L` is the back-reference (`simd32.py:96–98`). The only lazy SIMD class state is `_md`, the x86-32 Capstone register-name lookup handle (`:100–105`); module-level `XMM_BASE` (`:28`) is unused. |

`lift_function` uses function-local `lines`, `name`, ascending `sorted_addrs`,
`targeted`, `prev_end`, and `prev_was_jcc` (`lift32.py:2183–2249`). `targeted`
collects explicit hexadecimal operands of `j*` and `loop*` instructions
(`:2219–2228`). Preserve flags at a block start only when the previous
block ended in a `j*` other than `jmp`, that instruction's end is the current
start, and the current start is not targeted (`:2230–2240`). The block output
buffer and statement count are local to `lift_basic_block` (`:2137–2165`).
The global registers, FPU stack, and emitted flags/carry/compare locals are
C runtime state (`:2188–2200`).

## SIMD dispatch and effects

`lift32.py:785–787`, after patch-site preparation, passes the original
instruction record (including the original mnemonic, regardless of scalar
`lock` normalization):

```python
        # MMX / SSE / SSE2 (and the 3DNow! that is refused): see simd32.py.
        if self._simd.handles(insn):
            return self._simd.emit(insn) + [f"/* 0x{insn.address:08X}: {insn.mnemonic} {insn.op_str} */"]
```

`simd32.py:117–132`, with `_CMP_RE` at `:30–35`, `ALL`/`AMBIG` at
`:86–88` and `_is3dnow` at `:91–93`:

```python
    def handles(self, insn):
        m = insn.mnemonic
        if m.startswith("rep ") or m.startswith("repne "):
            return False
        ops = insn.operands or []
        anyx = any(self.is_x(o) for o in ops)
        anym = any(self.is_m(o) for o in ops)
        if m in AMBIG:
            return anyx
        if _CMP_RE.match(m):
            return anyx
        if _is3dnow(m) or m in ("femms",):
            return True
        # Everything else in the set is SIMD whatever its operands look like:
        # `cvttss2si eax, [mem]` has no xmm operand at all.
        return m in ALL
```

Only `ucomiss`, `comiss`, `ucomisd`, and `comisd` write lifter state.
`simd32.py:432–435` sets `L._flag_state = ('eflags', '_flag_a, _flag_b')`
and increments `L._flag_seq`, before formatting the operands. It does not
change either width. It emits `_flag_a`, `_flag_b`, `_flag_k = FK_EFLAGS`,
and `_cf`; `lift_instruction` then also appends its own `_flag_k` assignment.
The other access to lifter state is through `_fmt_mem_addr`, `_fmt_read`,
and `_fmt_write` (`simd32.py:135–136,188–192`); the SIMD scalar write adds its
own semicolon.

`simd32.py:195–199` catches only `NotImplementedError`, and emits the
exception's `str()` verbatim in
`RECOMP_UNIMPL(0x{insn.address:08X}u, "{insn.mnemonic} {insn.op_str} ({e})");`.
The explicit source messages are `vread {op.type}` (decimal Capstone operand
type), `vwrite`, and the mnemonic (`:161,176,496`). 3DNow! is an ordinary
successful emission with its own `"3dnow {m} {insn.op_str}"` diagnostic
(`:208–209`). A new unexpected Rust failure is an error. The set of messages
actually used by the pinned modules is verified against the raw oracle in
R7, after H1b.

## Unit record grammar

`run_lift.py:190–194` writes the banner, defines/includes and a blank line
before the body. `body = "\n\n".join(chunk)` adds exactly two LF bytes between
records, and no LF after the last record. Chunks follow catalog order, 400 at
a time (`:128,199,239–245`). The parser also recognizes the pcrecomp frame
comments `/* Functions {i} to {j} */` and
`/* Address range: 0x{start:08X} - 0x{end:08X} */`
(`build/pcrecomp/tools/lift/translator.py:109–110`); `run_lift.py` itself
does not emit these two comments.

One-line definitions have a required preceding comment belonging to the
record. These are the writer's three format strings (`run_lift.py:202–209,225–228`):

```python
code = (f"/* OVERRIDE: {overrides[a]} */\n"
        f"void sub_{a:08X}(void) {{ recomp_func_t _f = recomp_lookup_manual(0x{a:08X}u);"
        f" if (_f) {{ _f(); return; }} RECOMP_UNIMPL(0x{a:08X}u, \"override missing\"); }}")
code = (f"/* EXCLUDED: {excluded[a]} */\n"
        f"void sub_{a:08X}(void) {{ RECOMP_UNIMPL(0x{a:08X}u, \"excluded: not code\"); }}")
code = (f"/* LIFT FAILED: {ex!r} */\n"
        f"void sub_{a:08X}(void) {{ RECOMP_UNIMPL(0x{a:08X}u, \"lift failed\"); }}")
```

Multi-line definitions are returned by `lifter.lift_function(f)`
(`run_lift.py:212–213`), using the name `f"sub_{fd['address']:08X}"` (`:96–98`).
Opening and closing lines are `lines.append(f"void {name}(void) {{")` and
`lines.append("}")` (`lift32.py:2188,2245`). The closing line is at column
zero, unlike the indented C body. Either shape can also have the writer's
optional `code = f"/* {names[a]} */\n" + code` (`run_lift.py:237–238`),
part of the record when present; H1 does not pass `--names`.
