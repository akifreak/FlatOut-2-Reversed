# NR: the narrowphase `0x005692B0`

Files: `src/physics/narrowphase.c/.h` (`fo2_narrowphase`, `fo2_narrow_pair_limit`, the kernel helpers),
`tools/recomp/narrowphase_guest.c` (`__wrap_sub_005692B0`), `tests/math/compare_narrowphase.inc` (`npc_`),
`tests/math/test_narrowphase.c`.

## For `src/README.md` (the integrator moves it)

`0x005692B0` (`fo2_narrowphase`) takes the world. A pair limit (phase A: 8/4/2/1 contacts, or 4/2/1 when bit 0 of
`+0x20748` is set, by the number of pairs) is passed to the box tests of `0x005691C0` for each pair of `+0x904`.
For every contact the kernel gives both bodies' velocity at the point (`spin x lever + velocity`, at contact
`+0x18` and `+0x24`) and the speed along the normal. A body with bit `0x40` (watch) whose other body's point speed,
scaled by the weights (`+0x10C`) and its factor (`+0xDC`), passes its threshold (`+0x120`) gets the threshold reset
(`+0x124`), takes the other's impact source (`0x0056A6B0`), dissolves its group (`0x0056F770`), ends the watch and
calls `+0x158`. A contact with |speed| > 0.01 may become the pressing contact (the most negative speed, below -0.01),
the strongest one (event, `+0x6C` of the frame) and, while the world has fewer than 0x400, a contact joint
(`0x0056A850`). The pressing contact goes, in each body's frame, to the vector at `+0x140` of each body that asks
(bit `0x100`; bit `0x4000` needs the other's tag at `+0x128` to be 1000), with the shares `{0,2}`, `{2,0}` or
`{r, 2-r}`, `r = 2 * second_speed / |speed|`, and the impulse `-(w1*w2/(w1+w2)) * speed`. The world's event
function (`+0x2074C`) gets the strongest contact when its value reaches `+0x20750` and a body has bit `0x400`.
Phase C gathers the watched bodies of the list at `+0x8DC`, in a vector at `+0x8EC`, and releases them
(`0x00564AA0`, `0x00565DC0`). Phase D visits each body: bit `0x800` is cleared; a body in motion (bit 2, not
`0x20000`, fewer than 0x3F8 contacts) asks the mesh (`0x00570040`, up to 5 contacts, 1 with more than 0x50 bodies
or 5 with bit `0x01000000`), every contact becomes a joint against the track, then the body keeps the contacts in
its frame (bit `0x2000`; vector full stops the loop), or only looks for the strongest (shape id at `+0x11C`); the
strongest goes to the event function and to the world's list at `+0x20754` (0x24-byte records); `+0x154` runs last.

## Findings

- The original's frame is used as storage: `fo2_narrowphase` takes `frame` (esp after the prologue) and reads and
  writes the slots at the original's offsets (`NF_*`), because the callbacks and callees see the contact buffer
  (`+0x170`), the strongest-contact event (`+0x6C`, 0x20 bytes) and the mesh event (`+0x38`, 0x24 bytes).
- Unreachable code in the lift (the same comparison guards it twice): the growth call `0x00436A90` at `0x00569AA8`
  and `0x00569CBC`, the in-line growth at `0x0056A2B0`, the call of `0x0056AA50` at `0x0056A608`. Omitted;
  `sub_00436A90` is named in the `.inc` only so that the lift links.
- Stale stack words: the first twelve bytes of the mesh event (`+0x38`) and the strongest event's unwritten fields
  are read by the event function and keep whatever the stack held. Reproduced because the frame is the stack.
- Constants: `0x0067DB6C` = 0.0, `0x0067DC2C` = 2.0, `0x0067DBB4` = 0.01, best speed starts at -0.01.
- Float sums keep the original's order (`fo2_narrow_normal_speed` etc.); the unrolled scan of the mesh contacts
  sums the third and fourth contact of each four in the other order (z, y, x); that is `consider_event`.
- Callee-saved registers matter for the stack: the callees push ebx/esi/edi, so the core reports them per call
  (`Fo2NarrowRegs`) and the adapter loads them.

## Comparison status

`compare_narrowphase.inc` runs the lift and the adapter on random worlds (every 8th case, 1250 worlds, three kinds:
box pairs; box pairs with callbacks and event function; plus a mesh body with the grid of `compare_meshcol.inc`) and
compares the whole region (world, bodies, frame, stack residue), esp, ebx, esi, edi, ebp. Not compared: eax, ecx,
edx, the flags and the x87 scratch: the caller (`0x0056C8C7`) overwrites eax, ecx, edx and the flags before it reads
them, as for `0x00570040`. Below the frame the dead frame of the mesh query is not compared in the mesh cases.
`compare.c` got no stub change; `compare_triangles.inc`'s dispatch table got four lines (0x00436A30, 0x006035E0 and
the two callback stubs). `readable_targets.sh` was not touched: the stub replacement is the integrator's step.

## Gaps

- np_run (NH) was not on main; the comparison is my own loop. Swap it in when np_run exists. The allocator path
  (`0x006035E0` through `resize`) is covered only when the watched-body vector grows, with the stub of compare.c.
- No `0x2000`-with-copy-flag (`0x400000`) case: bit `0x400000` is never set in the fixtures.
- eax/ecx/edx/flags/x87 residue not replayed.
