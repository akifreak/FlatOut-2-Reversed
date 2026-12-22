# R5w: developer lift route

Build the binary separately, then select the Rust tools in `lift.sh`:

```sh
cargo build --locked --release --manifest-path tools/fo2lift/Cargo.toml
FO2_LIFTER=rust tools/recomp/lift.sh
```

`FO2LIFT` overrides the executable path. The default route remains Python.
Rust handles seed merging, catalog discovery, jump-table seeds, DLL
preparation and reachability, lift patches, and the four x87 window steps.
The lift core and the other seed, rescue, naming and header steps still
run in Python. `FO2_DLL_CATALOG=full` explicitly selects the original
uncached Python DLL catalog and reachable filter, even with the Rust
route selected for the other steps.

The EXE and DLL catalog stamps distinguish the routes. Rust stamps also
record the executable's SHA-256 and `--version`; a changed identity clears
the old catalog and its dependent lift and x87 completion markers. The
DLL preparation stamp is separate, so changing only the DLL catalog
algorithm keeps the relocated image. A change of preparer route or Rust
binary rebuilds it. Existing Python-only stamps remain valid.

Cold Rust-route lift in a private scratch build: **79 s**, **3,503,272 KiB
peak aggregate RSS** (3.34 GiB), within the 600 s timeout and 8 GiB
cgroup cap. Both core lifts reported zero failures. The 65 generated
files and three headers matched `ref-r4` using the oracle's comparison
rule (normalize the two recorded durations only). This used the
unnamed reference, so it did not need the optional Ghidra export.

Switching back to the default Python route in that same scratch build
took **757 s** at **5,205,668 KiB peak aggregate RSS** (4.96 GiB).
Both catalogs and lifts, DLL preparation, and the x87 window regenerated;
the six independent inputs (original binaries, EXE seed scans and the
patched pcrecomp checkout stamp) retained their timestamps and inodes.
All 68 outputs matched the same oracle again. The scratch build was
deleted and the worktree's original build links were restored.

The nine game-free recomp tests and the existing release DLL-mode stamp
test passed, including missing binaries, legacy stamps, fingerprint
changes, and separation of the DLL catalog and preparation keys.
