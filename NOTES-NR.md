
## Open: strict comparison with np_run (NP_STRICT=1)

`compare_narrow.inc` runs `__wrap_sub_005692B0` against the lift with eax/ecx/edx/flags ignored when `NP_STRICT=1`.
- CPU: the only difference was `icall_va`: the lift's calls of 0x00436A30 and 0x006035E0 are direct and do not set
  it. The adapter now sets it only for indirect calls. After that the CPU state (registers, x87 window) matches.
- Memory: "one pair" case 251 differs in the last mesh contact record. Isolated A/B in the hook (same memory and CPU,
  lifted 0x00570040 vs `__wrap_sub_00570040`): the readable mesh query returns 6 raw contacts before the reduction,
  the lift 7 (one with tag 0x1c is missing between the 5th and 6th); the reduction (lifted in both) then keeps
  different contacts. So the divergence is in `fo2_mesh_query` / its adapter under NH's mesh fixture (92 triangles
  from 9 leaves, limit 5), not in the narrowphase: with the lifted 0x00570040 in the hook the strict run is clean.
