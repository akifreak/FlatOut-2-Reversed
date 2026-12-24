# NOTES-R4c: reloc-seeds, exe-profile, text-tables, rtti

Status: checkpoints 1-7 done; each subcommand prints IDENTICAL against `ref-r5`.

## Runner lines (repeat from the worktree root; the exe is read-only, `cargo build --release --locked` in tools/fo2lift first)

```sh
export FO2_ORACLE_REF=/home/lukas/fo2-oracle/ref-r5 FO2_ORACLE_WORK=/home/lukas/fo2-oracle/work
C=$FO2_ORACLE_WORK/candidate-r4c; EXE=/home/lukas/Projekte/FlatOut2Recomp/assets/FlatOut2/FlatOut2.exe
F=tools/fo2lift/target/release/fo2lift
mkdir -p $C/{exe-reloc-seeds,exe-profile,text-tables,exe-rtti}; cp $FO2_ORACLE_REF/pins.json $C/
$F reloc-seeds $EXE $C/exe-reloc-seeds/reloc_seeds.json
$F exe-profile $EXE $C/exe-profile/fo2_exe_profile.h
$F text-tables $EXE $FO2_ORACLE_REF/gen $C/text-tables/fo2_text_tables.h
$F rtti $EXE --seeds $C/exe-rtti/rtti_seeds.json
for s in reloc-seeds exe-profile text-tables rtti; do bash tools/fo2lift/oracle/compare.sh $s $C; done
```

Each run takes under a second. `text-tables` reads the final `ref-r5/gen` (as the builder runs it after lw).

## Notes for src/README.md (integrator)

- `rtti` ports only the `--seeds` route (`-o`, `--names`, `-v`, `--selftest` are not reachable through the frozen
  row). It still computes the hierarchy and the owner count, because the script prints the count on stdout; its
  stdout matches the Python's byte for byte on the real exe (checked once by hand, not compared by the oracle).
- `exe-profile`: an import whose pefile name is empty prints `#<ordinal>`; the `pe` module resolves ordinal imports
  of known DLLs by name first (WS2_32 115 -> `WSAStartup`), as pefile does.
- Test helper: `reloc_seeds::synth` (`#[cfg(test)]`, `pub(crate)`) builds the synthetic PE the four modules' tests
  share; no game data.
- The worktree needed `git submodule update --init --reference <main>/external/capstone external/capstone` before
  cargo would build (the capstone submodule was not initialised there).

## Stretch runner lines (S2)

```sh
mkdir -p $C/{exe-vtable-scan,exe-sled-seeds,exe-data-pointer-rescue} $FO2_ORACLE_WORK/r4c-scratch
$F vtable-scan $EXE --seeds $C/exe-vtable-scan/vtable_seeds.json
cp $FO2_ORACLE_REF/exe-catalog.pass2/catalog.json $C/exe-sled-seeds/catalog.json    # pass2 = the last pass in ref-r5
$F sled-seeds $EXE $C/exe-sled-seeds/catalog.json
# data-pointer-rescue reads jumptable_seeds.json beside the catalog: run it in a scratch dir, then copy the catalog
S=$FO2_ORACLE_WORK/r4c-scratch
cp $FO2_ORACLE_REF/exe-sled-seeds/catalog.json $S/catalog.json
cp $FO2_ORACLE_REF/exe-jump-table-seeds.pass2/jumptable_seeds.json $S/
$F data-pointer-rescue $EXE $S/catalog.json && cp $S/catalog.json $C/exe-data-pointer-rescue/catalog.json
for s in vtable-scan sled-seeds data-pointer-rescue; do bash tools/fo2lift/oracle/compare.sh $s $C; done
```

Counts: vtable-scan 210 candidates, 1879 seeds (the Python run by hand prints the same); sled-seeds 26 entries, 24
added; data-pointer-rescue 15 wanted, 15 added.

Notes for the integrator:
- `disasm::Disassembler::probes_as_function_body` went from private to `pub(crate)` (one word, R5's file) so
  `vtable-scan` can reuse the probe; nothing else in `disasm` changed.
- `sled::append_functions` is shared by `sled-seeds` and `data-pointer-rescue`.
- The rows `vtable-scan` and the two in-place commands take no options beyond the frozen ones (`--include-code`,
  `--no-probe`, `-o` of the Python are not reachable).
