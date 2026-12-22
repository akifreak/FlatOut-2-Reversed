# NOTES-WS: the world step (0x0056C850), for `src/README.md`

## Rows for the tables (the integrator keeps the counts)

| Address | C name | File |
| --- | --- | --- |
| `0x0056C850` | `fo2_world_step` (adapter `__wrap_sub_0056C850`, `tools/recomp/world_step_guest.c`) | `src/physics/world_step.c` |
| (a helper of its P5, no address of its own) | `fo2_body_is_slow` | `src/physics/world_step.c` |

`world_step.c`: 1 function, `0x0056C850`: The world step: contact scan, body callbacks, narrowphase, islands, sweep, queue, resting bodies.
(readable_targets.sh has one new entry, `sub_0056C850`; the tracked count goes from 140 to 141.)

## Prose

### The world step (`0x0056C850`)

`0x0056C850` (`fo2_world_step`, ret 8: the world and the time step as a float) is the last function of the physics
that was lifted and not readable. One call is one step of the world. It runs seven phases:

- P0: the contact count (`+0xF714`) and the joint count (`+0x20720`) are zeroed; the contact scan `0x00565F10` runs.
- P1: for every body of the world's circular list (`+0x8DC`; nodes of `{previous, next, body}`; `+0x8E0` the first) the
  chain of joints is rebuilt (`0x00564A20`), the mark at `+0xEC` is cleared, and the function at `+0x14C`, when there is
  one, is called with the time step and the word at `+0x144` (cdecl).
- P2: the narrowphase `0x005692B0`; then the two island vectors (`+0x8EC` bodies, `+0x8F8` joints) are emptied (their
  end goes back to their begin).
- P3: every body without a mark seeds an island. The bodies still to visit are on a stack of 512 words in the frame;
  a body is marked when it is taken off (the seed) or put on (the others). A popped body goes into the body vector,
  adds its state to the island's OR, and each link of its chain (`+0xFC`: `{joint, other body, next, previous}`) whose
  joint has no one at `+0x0C` marks the joint, appends it to the joint vector and pushes the other body (when there is
  one and it has no mark). With bit 1 of the byte at `+0x20748` an island is solved by `0x00573780` only when one of its
  bodies has the bit `0x80` and its bodies then lose `0x20000`; the other islands are held (`0x20000` set, the force
  at `+0xF0` and the torque at `+0x100` cleared). Without the bit every island is solved. The vectors are emptied after
  every island.
- P4: the sweep is updated (`0x0056EA50`, the list's sentinel as the second argument). Every body loses the bits `0x30`;
  one with something at `+0x150` that is not queued gets `0x1000` and goes into the queue vector at `+0x8D0`.
- P5: the first vector is emptied. A body with `0x4` or `0x10000` that has not `0x20000` counts: when its linear
  velocity squared (`+0xD0`) is not above 0.0225 (the float at `0x0067E19C`) and its angular velocity squared (`+0xE0`)
  not above 1.44 (`0x0067E198`), the word at `+0x114` goes up, else it is cleared; the word at `+0x116` goes up in
  both cases. Without `0x10000` it joins the first vector when `+0x114` is above 12 or `+0x116` above 2000 (signed
  16-bit words, so they stop at 0x7FFF and a wrapped counter does not count; NaN is not above a limit, so a NaN body
  counts as slow). With bit 2 of `+0x20748` every body loses `0x20000`.
- P6: the bodies of the first vector are released (`0x00565DC0`, eax the body, edi the world). The vector's length is
  read again after every release.

The vectors grow through the allocator `0x006035E0` (old block, size in bytes) exactly when they are full: to three
halves of the length, but at least four words, and the old words move with it. The same code is at four sites (the body
vector, the joint vector, the queue, the body vector in P5); the readable code has one function for it.

Notes from the reconstruction:

- **The stack of 512 words.** The original has no bound. Its stack starts at `esp + 0x24` of the frame and the slot
  after the 512th is the return address, then the world argument. This is 512 and not 508 (WM's map): `0x24 + 4 * 512
  = 0x824`, the return address. The readable code stops pushing at 512 (nothing then is lost for a world the original
  survives; an island of more bodies on the stack at once made the original write over its own arguments). The
  comparison has stars and chains of exactly 508 bodies (an island's stack peaks at 507 for a star).
- **The runtime's hook.** The lifted function starts with `RECOMP_HOOK(0x0056C850)` (the race stamp for `fo2InRace`, and
  `FO2_PHYSICS_HALF`: skip every other step, or run with 0.02 by writing `[esp+8]`). A call that reaches the adapter
  would bypass it, so `__wrap_sub_0056C850` calls `recomp_hook(0x0056C850)` first, returns at once (`esp + 12`) when
  `g_recomp_skip_function` is set, and reads the time step after the hook. `tests/adapters/link.c` and the comparison
  define `recomp_hook` and `g_recomp_skip_function` (the comparison's hook skips or rewrites the time step in 6 % of the
  cases).
- **The allocator's exit registers do not matter.** The step does not read `edx` or `ecx` as the allocator left them:
  at each of the four sites the registers are loaded again or computed (`edx = eax + edi * 4`, `ecx = [esp+0x20] + eax`)
  before the first read. Only `eax` (the new block) is used. (WM's remark that the step reads the new end from edx or
  ecx is not right; the harness's allocator mode 6 and 48 are enough.)
- **eax, ecx, edx and the flags on return** are not reproduced. The only caller (`0x00472847`) loads `eax` and `edx`
  before it reads them and does not read `ecx` or the flags. The comparison leaves them out, compares `esp ebx esi edi
  ebp`, the x87 stack and control word, the allocator's calls, and every byte of the regions.
- **Calls through the dispatch.** The adapter calls every callee with `call_guest(address)`: the game's dispatch reaches
  the readable versions (`0x00565F10`, `0x00564A20`, `0x005692B0`, `0x00573780`, `0x0056EA50`, `0x00565DC0`) and the
  lifted allocator and callbacks; in the comparison the dispatcher in `compare_triangles.inc` reaches stand-ins or the
  readable adapters. The arguments are where the original has them (the frame is 0x814 bytes plus four pushes; the
  callee's frames follow), so that the narrowphase and the sweep put their frames at the same addresses.

### The comparison

`compare_worldstep.inc` (prefix `ws_`) runs the lifted step and the adapter from one snapshot on a private stack (the
stack's top is `0x780000`; the dead stack is filled with the word 3 and left out of the comparison). 10,000 cases:

- three in four with stand-ins for the six callees (`ws_stub_*`): they log their arguments into a hash and change the
  world where the step can see it (the visited bits of joints, flags, the vectors, counters). check.py rewrites the
  lifted step's calls of those callees into `ws_lift_*` (a small, fixed clause, as for `0x00566C40`); the adapter's calls
  come through the dispatcher (`ws_route_*`). Worlds have 0 to 508 bodies (stars, chains, rings, random graphs, track
  joints, joints to bodies that are not in the list), flags with every bit the step reads, vectors with no block, full,
  with room, speeds around both limits (including NaN and infinity), counters around 12, 2000 and the 16-bit wrap, the
  three bits of `+0x20748`, queues that are full, and some shrinking release stand-ins (the vector read again);
- one in four with the real callees: the lifted functions on the lift's side and the readable ones on the adapter's. These
  worlds have one to four bodies in a sweep placed by the lifted code (eight meters apart, so there are no pairs), a
  rigid body each (mass, inertia, velocity, force), up to four joints with their rings of attachments and the chain
  built by `0x00564A20`, the node pool at `0x0069D2FC`, and the constants of the solver. Before each real callee the stack
  below it is filled with the word 3 (the callee-saved registers differ between the lifted step and the adapter, and the
  callees push them; a stale word a callee reads is then the same);
- a replay of the whole guest memory in about 260 cases (what a callee writes or reads outside the regions: this is
  what showed a fixture that had a joint without a first body, whose body at address 0 got written).

Coverage: all 85 labels of the lifted function are reached (a build with a counter after every label, in `/tmp`, not
committed). A mutation in each phase of the readable code fails the comparison (the 2000 limit, the growth, the freeze
test, the order of the solver's vectors, the P5 test of `0x10000`).

`WS_VERBOSE=1` lists the first 40 differing bytes; `WS_REAL_MASK=<bits>` (bit 0 the scan, then the chain, narrowphase,
solver, sweep, release) makes only those callees real in the real cases, for bisecting.

### Gaps

- The real cases have at most four bodies and no pairs: the scan and the narrowphase run on empty pair lists (they are
  compared with the lift on their own, `0x00565F10` and `0x005692B0`). A world with pairs would need the whole contact
  path (surface table, joint pool, mesh) inside this comparison.
- The body callbacks `+0x14C` are a stand-in in the comparison (as `+0x150`, `+0x154` and `+0x158` are for the other
  functions): their real targets are not mapped (WM's list of unresolved edges).
- The 512-slot guard (above) is the only difference from the original, and only where the original breaks.
- The race count of `0x0056C850`: the integrator's counts build.
