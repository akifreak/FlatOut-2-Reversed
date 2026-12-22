# NH: the harness for the narrowphase `0x005692B0`

Everything below is read from the lift (`build/gen`, the asm in its comments) or measured by running it through
`tests/math/compare_narrow.inc`. "Measured" means the 600 cases of the self-check. `NP_VERBOSE=1` on the `compare`
binary prints the numbers; `NP_PROBE=1` runs every case a second time with another stack pattern and lists the bytes
that differ (the stale-stack reads below).

## What is in the branch

- `tests/math/compare.c`: the allocator mode of `sub_006035E0` (default 0 = the old stub, bit-identical: `check.py
  --lift` gave the same 1,220,008 results and 1,598,460 adapter checks before any case existed), the include and one
  call `compare_narrow(n, ...)`.
- `tests/math/compare_narrow.inc` (prefix `np_`): the runner, the fixtures, the stand-ins, the self-check.
- `tests/math/compare_triangles.inc` (integrator's file, three lines): the dispatcher entries
  `0x00A00050 np_callback_pre`, `0x00A00060 np_callback_post`, `0x00A00070 np_callback_world`. Take them or put them
  in by hand; nothing else in the branch touches that file.
- Runtime: the 600 cases add about 3 s to `check.py --lift` (13.5 s in all) and 25 s to `--sanitize` (35 s in all).

## The runner for NR

```c
NpCase c = {.name = "...", .n = n, .cls = n % NP_CLASSES, .ignore = 0};
np_run(&c, __wrap_sub_005692B0);      /* NR's adapter; sub_005692B0 itself for the self-check */
```

`np_run` builds the case from `(n, cls)` alone (its own random stream, seeded from both; nothing else in `compare.c`
is consumed), fills the dead stack, snapshots the whole guest memory (9.4 MB) and the CPU, runs the lifted
`sub_005692B0` with the allocator in mode 6, saves the result, restores the snapshot, runs `second` with the allocator
reset, and compares:

- the CPU (`RecompCpu` as a whole: registers, lazy flags, x87 control word and stack from ST(0) on; popped x87 slots
  are zeroed first). `ignore` leaves out `NP_IGNORE_EAX|ECX|EDX|FLAGS` for a comparison that knows the caller does
  not read them. Nothing is ignored by default;
- the **whole** guest memory except the dead stack `[NP_STACK_LOW, entry_esp)`. This covers every region of the
  function (world, bodies, pairs, nodes, vectors, pool, heap blocks, the callback log, `0x0069D2FC`) without a list;
- the allocator: number of calls, the cursor, `(old, size)` of every call;
- the callback calls (they are in the log in guest memory, so they are part of the memory comparison) and the effects
  of the register helpers (they show in memory and in the CPU).

It leaves the shared guest memory and the CPU as it found them (other tests run in the same process). It aborts when
the stack gets within 0x1800 bytes of its bottom, and when the allocator runs out of blocks.

The case is built by `np_build(&c)`; `NpCase` gives back `entry_esp`, `bodies`, `pairs`, `nodes`, `append` afterwards.
A caller that wants other fixtures builds its own state and calls `np_run_with_pattern` the same way (set `g_esp`,
registers and memory, then `np_run_with_pattern(c, second, pattern)` after replacing `np_build`; the simplest way is a
new class in `np_build`).

### Fixture classes (`n % 5`; 120 cases each)

| class | content |
|---|---|
| 0 no pairs | 2 bodies, empty pair vector; the list of bodies is empty or random (30 %), so phases C and D run on random bodies |
| 1 one pair | 2..10 bodies, one pair of boxes; the bodies take part in the world's list at random |
| 2 many pairs | the first 26 cases: 0x0F, 0x10, 0x11, 0x1F, 0x20, 0x21, 0x2F, 0x30, 0x31, 0x5F, 0x60, 0x61, 0x70 pairs each with bit 0 of `+0x20748` set and clear (both sides of every selector limit); the rest 1..9 pairs |
| 3 mesh bodies | every body is in the list; body 0 and half the others have bit 2 of `+0xB8` (the mesh pass), over a random mesh (tree, packed triangles, table of 64 tags) |
| 4 everything | as 3, with random pair counts (15 % at a selector edge), listed bodies and flags |

All classes randomise: the 32 flag bits of both bodies (except `0x20000`, cleared, and `0x1000000`, cleared 60 %), the
callbacks (each of the three present or null), the contact count at start (also `0x3F0..0x401`, `0x3F8..0x3FA`,
`0x3FF`, `0x400`), the pool count (`0x3F0..0x401`), room in every vector (full or not), the groups (a header
`{1, body}` at `+0xB0`), `+0x128` (`0x3E8` and others), `+0x120`/`+0x124` (the threshold), `+0x20750`.
Ties in the maximum search come from pairs repeated in the vector (up to 6 distinct pairs, the rest repeats).
The post callback appends 0, 1 or 2 contacts (25 % of the cases).

### Self-check (coverage)

Every class runs the lifted function twice and compares as above (the second run is also a determinism check of the
harness: allocator reset, log, stack, memory). At the last case the test fails unless: the three callbacks were
called, the allocator was used, the post callback appended contacts, the free list head moved (phase C released nodes),
and every class ran and (except class 0) added contacts. Measured: 600 runs, 3780 contacts added, callbacks
153/543/1375 (pre/post/world), 229 allocations.

**Label coverage** (a build in `/tmp`, not committed: the extracted function with a counter after every `L_` label):
**141 of 150 labels reached**, so every phase of N's map is reached: A (all selector branches, both flag values), B
(per-pair loop, the kernel, the best-contact block `0x005697D9-0x00569D5C` in 1850 passes, the callbacks), C, D (the
`0x2000` path and the other, 0x570040, the unrolled maximum search). Not reached, with the reason:

| label | what | why |
|---|---|---|
| `00569AA8`, `00569CBC` | `call 0x00436A90` (grow the body's vector, phase B) | the same vector is checked at `0x0056990B`/`0x00569AD5` first and phase B is skipped when end == capacity; growth needs end == capacity: dead |
| `0056A273 0056A295 0056A29C 0056A2A1 0056A2B0` | grow the body's vector (phase D, inline copy of the same code incl. `0x006035E0`) | the loop head `0x0056A0A0` leaves the loop when end == capacity: dead |
| `0056A608` | `call 0x0056AA50` (grow the world's vector of 0x24-byte records) | `0x0056A5FE` leaves when begin... the test is on `[+0x20758]` and `[+0x2075C]` and the growth is entered only when they are equal: dead |
| `0056A449` | the first of four unrolled maximum searches in a trip is not above the best | a trip needs 4 contacts, the second trip 8; the mesh pass keeps at most 5 (`limit` 5 or 1), so the first element always starts at best = 0 and wins unless its term is 0 or NaN; not reached in 600 cases, reachable only with a zero term |

So the three growth sites of N's map that go through `0x006035E0` inside the narrowphase and its helpers
(`0x0056AA50` one more) are **dead**; the only live caller is `0x00569DEA` (below).

## Contracts

### Entry and frame

- `ret 4`: `[esp] = return address`, `[esp+4] = world`. After the return `esp = entry + 8`. All other registers
  are free on entry. Frame: `push ebp; mov ebp, esp; and esp, -16; sub esp, 0x324`, saves `ebx esi edi`; the function
  is stdcall in effect (the callee pops the world).
- Callee-saved registers `ebx esi edi ebp` come back unchanged; `eax ecx edx` and the flags are whatever the last
  operation left (not read by the callers known so far: that is for the world step's map to confirm).
- The guard `esp & 0xFFFFFFF0` aligns the frame: entry `esp` is tested at four alignments (`entry = top - 0x40 + 4*(n % 4)`).

### Stack depth (measured)

Deepest stack from the entry `esp` down: **10216 bytes (0x27E8)** with the mesh pass (class 3 and 4; the mesh query
`0x00570040` has a frame of 0x1FD4 and calls the lifted triangle code); **1616 bytes** on the pair path alone.
`STACK_BELOW` is 2176, the ceiling in the plan is 3584: both too small, so the runner has a **private stack**:
`[0x564000, 0x57F000)` with the entry 0x40 bytes below the top; it aborts within 0x1800 bytes of the bottom (about
100 KB of room). `STACK` does not move.

### Stack words the function reads before it writes (stale reads)

The probe (`NP_PROBE=1`: the same case with the dead stack filled with 5 instead of 3) shows which results depend on
stale stack words. The runner fills the dead stack with the word **3** (a valid surface index) before every run, so
that the stale words are the same in the lift and in any other implementation that leaves the same words unwritten:

1. `contact+0x34` (the tag/surface index) of every contact from the box pair `0x005691C0`: the collider writes
   `+0x00` (position), `+0x0C` (normal) and `+0x30` (depth) only, the kernel writes `+0x18..+0x2F`, and `+0x34` is
   copied unwritten into the world's array (3195 differences in 600 cases). `0x0056A850` then takes the word as an
   index into the table of surfaces (`world +0xF71C`, 20-byte entries). A word that is not a small index reads far
   outside the table. NR must reproduce the pattern word (stack words are initialised to 3 by `np_run`) or write 3.
2. The record that the world callback gets at the phase D site (`0x0056A5E5`): `+0x00..+0x0B` is written by the callback
   (the stand-in fills it), and `+0x0C..+0x17` (the best contact's position) is **unwritten when no contact improved
   on the best value of 0** (type word `+0x1E` stays 0): the stale words go to the callback and into the world's vector
   of 0x24-byte records at `+0x20754` (differences in `world +0x20758..` records, 17 cases).
3. Contacts of the mesh pass: `+0x18..+0x2F` of some records from `0x00570040` are stale in 35 of 600 cases (the
   mesh contact writer `0x00571080` leaves them as they were); the copies in the world's array carry them.
4. Log entries of the stand-ins record these words (the hash of the world callback record), which is where the probe
   sees 1 and 2 in the log (`0x560048` and so on).

### Allocator `0x006035E0` (`realloc(old, size)`, cdecl, `ret` pops only the return address in the stub)

All the sites of N's map except one are dead (see above). The live site: `0x00569DEA`, the queue of bodies
(`world +0x8EC` begin, `+0x8F0` end, `+0x8F4` capacity end, pointers of 4 bytes): reached when end == capacity, with
`n = (end - begin) / 4` and `size = 4 * (n < 4 ? 4 : n * 3 / 2)`; `old` is the old begin (null for a fresh queue).
Measured sizes: **16** (null old: 170, non-null: 37), **24** (20), **36** (2). After the call the narrowphase
reloads `ecx` from `[ebp+8]` and sets `[+0x8EC] = eax`, `[+0x8F0] = eax + 4*n`, `[+0x8F4] = eax + size` (so `eax`, the
new block, is used; `ecx`/`edx` are not).
The mode of the stub: `alloc_mode = n` hands out `n` distinct blocks at `alloc_base + k * alloc_stride` (the case uses
6 blocks of 0x8000 at `0x580000`, nothing else in `tests/math` uses `0x500000-0x62FFFF`), copies `size` bytes
from `old` when `old != 0` (`memmove`; the copy is of the **new** size, `size` bytes: it reads past the end of a smaller old
block, which is deterministic in both runs and is compared), sets `eax = block`, `ecx = 0x5A5A0001 ^ size`,
`edx = 0x5A5A0002 ^ old`, pops the return address. Exhaustion, or `size > alloc_stride`, aborts with the log. Mode 0 is
the old stub byte for byte. The log (`alloc_log[call] = {old, size}`, `alloc_calls`, `alloc_cursor`) is compared by
`np_run`. The caller's address is not recorded: `g_cur_func` is not maintained in this build.

### Callbacks (all indirect calls: `RECOMP_ICALL_LW(0, reg)`)

All are cdecl; the caller removes the arguments; `eax ecx edx` are dead afterwards in every site (the stand-ins
return marked values there); `ebx esi edi ebp` must survive.

| site | pointer | arguments | what the code does around it |
|---|---|---|---|
| `0x005695F9` (A) and `0x00569689` (B) | body `+0x158` | `[esp+4] = world +0x20724`, `[esp+8] = body +0x144` | after the impact test of the side (threshold at `+0x120`, `+0x124` copied to `+0x120`), after `0x0056A6B0` and `0x0056F770`; nothing is reloaded |
| `0x0056A679` | body `+0x154` | the same two | at the end of the body in the mesh pass; **the count at `world +0xF714` and the end of the array are reloaded** (`0x0056A67B`: the callback may append contacts at `world +0x914 + 0x38 * count`) |
| `0x00569D54` (B) | world `+0x2074C` | `[esp+4] = pointer to a 0x1C-byte record on the stack` | record: `+0x00..0x0B` and `+0x0C..0x17` copies of the best contact's data, `+0x18` the value, `+0x1C` word = tag of `ebx` (`+0x11C`), `+0x1E` word = tag of `edi`; after it `esi` is reloaded, nothing read back |
| `0x0056A5E5` (D) | world `+0x2074C` | `[esp+4] = pointer to a 0x24-byte record` | record: `+0x00..0x0B` **not written by the function (the callback fills it)**, `+0x0C` position of the best, `+0x18` value (float), `+0x1C` word = `body +0x11C`, `+0x1E` word 0/2, `+0x20` = the body. After the call the 36 bytes are copied to the end of the vector at `+0x20754` (begin, end `+0x20758`, capacity end `+0x2075C`) if end != capacity; so the callback writes the first three words of that record |

Both world-callback sites are only entered when the pointer is non-null, `world +0x20750` (float) is not above the
best value (`fcomp ... test ah, 1`), and bit `0x400` of either body's `+0xB8` is set (site B) / the vector has room (D).
The stand-ins (`np_callback_*`, in `compare_narrow.inc`):

- pre/post (`0x00A00050`, `0x00A00060`): log `{id, a, b, count}` in the log at `0x560000`; the post stand-in appends
  `[0x560004]` (0, 1 or 2) contacts to the world given as `a` (the case sets `world +0x20724 = world`, a harness
  convention: the real meaning of that word is not known); eax/ecx/edx marked.
- world (`0x00A00070`): hashes words `+0x0C..+0x1F` of the record, writes the hash into `+0x00..+0x0B`, logs it.

The three calls of the impact source `0x0056A6B0` (`body +0x15C`, `0x00A00030`) and of the joint initialiser
(`0x00A00040`) go through the older stand-ins in `compare_collide.inc`.

### Register-argument helpers (lifted, `build/gen/recomp_0002.c`)

- `0x00436A90`, called with **`esi` = vector** `{begin, end, capacity end}` of 0x38-byte records, when end == capacity:
  `n = (end - begin) / 0x38`, new capacity `n < 2 ? 2 : n * 3 / 2` records; `realloc(begin, newbytes)`; sets `begin`,
  `end = begin + n*0x38`, `capacity end = begin + newbytes`; preserves `ebx edi` (pushed), clobbers `eax ecx edx` and
  the flags; plain `ret`. Dead in the narrowphase (the guards above).
- `0x00436A30`, called with **`ecx` = source record, `eax` = destination**: copies 0x38 bytes (ten words, two 16-bit
  words, two words); clobbers `edx` and leaves `ecx = [source+0x34]`; `eax` unchanged; flags unchanged; plain `ret`.
  Used at `0x00569AC1` and `0x00569CCE` after the vector's end pointer has been advanced (`eax` = the old end, tested
  for null first). The caller reloads `eax`, `ecx` afterwards.
- Calling conventions of the readable callees as the lift uses them: `0x005691C0(world, buffer, limit)` with
  `esi = A`, `edi = B`, `ret 0xC`; `0x0056A6B0` with `eax = body`, `ecx = other`; `0x0056F770` with `eax = group header`;
  `0x0056A850(world, body, record, flags)` with `edi = other body`, `ret 0x10`; `0x00564AA0` with `eax = body`;
  `0x00565DC0` with `eax = body`, **`edi = world`** (it takes `body +0x160`, the body's node in the world's list, and
  unlinks it; bit 0 of `+0xB8` is the "in the world" bit that guards it, so a body with that bit needs a valid
  `+0x160`); `0x00570040` with seven stack words (the first ignored; grid, body, out, table, limit, flag), `ret 0x1C`.

### Records

- **Contact record (0x38 bytes, on the stack at `esp+0x170`, up to 8; in the world at `+0x914`, count at `+0xF714`,
  at most 0x400, array end `0x914 + 0x400*0x38 = 0xE914`).** Checked against `src/physics/contacts.c` and
  `tools/recomp/contacts_guest.c` (`store_vector(out + 56*i)`, normal at `+12`, depth at `+48`):
  `+0x00` position (3 floats), `+0x0C` normal, `+0x18` velocity of the contact point on A (`v + omega x r`, the
  kernel writes it from body `+0xD0` and `+0xE0`), `+0x24` the same for B, `+0x30` depth (the collider), `+0x34` the
  tag (the mesh writes it; the box pair does not, see "stale reads"). The mesh contacts of `0x00570040` and the
  `0x0056A850` argument are the same layout (`FO2_MESH_CONTACT_BYTES = 0x38`).
- **The other 0x38-byte record**, the entry of the body's vector at `+0x140` (begin/end/capacity at `body +0x3C0` in the
  harness, any address in the game), built at `esp+0xD0` and `esp+0x138` and copied by `0x00436A30`:
  `+0x00` the contact point relative to the body, in the body's frame (3 floats), `+0x0C` the normal in the body's
  frame, `+0x18` the relative velocity `(vA - vB)` (world), `+0x24` a float, `-(mB*mA/(mA+mB)) * (vrel . n)` (`+0x10C` of
  the bodies), `+0x28` the value `[esp+0x68]` (0.0, 2.0, or `2 * (...)`), `+0x2C` word 0, `+0x2E` word not written
  here (the pool copy takes it from the stack), `+0x30` body, `+0x34` the other body.
- **The mesh pass record**, entered into the same vector at `0x0056A2E3`: fields from the stack at `esp+0x6C..0xA0`:
  `+0x2C` word = `[contact+0x34] `, `+0x2E` word = `table[tag*20 + 0x10] & (0 or -1 from bit 0x400 of +0xB8)`,
  `+0x30` the body, `+0x34` zero.

### Constants (read from the image, `build/lift/FlatOut2.exe`)

| address | value | use |
|---|---|---|
| `0x0067DB6C` | `0.0f` | the compare of the normal's z-term and of its negative in the kernel (`0x0056987A`, `0x005698B0`): picks the blend `0`, `2`, or `2 * (term / |relative speed|)` |
| `0x0067DC2C` | `2.0f` | `2.0 - blend` at `0x005698DF` (the second weight) |
| `0x0067DBB4` | `0.01f` | the smallest `|relative normal speed|` that makes a contact a candidate for the best-contact block (`0x00569692`); the initial signed best at `[esp+0x64]` is `-0.01f` (`0xBC23D70A`) |

### Regions (read or written)

The comparison covers all of the guest memory, so it does not depend on this list; for the notes the union of the
bytes written in the 600 cases (outside the dead stack):

- world `+0x8DC..0x8E3` (the sentinel's links), `+0x8E8` (count), `+0x8EC..0x8F7` (the queue's begin/end/cap);
  `+0x914..` (the contact array, up to `+0xE914`), `+0xF714` (count); the pool of joints `+0xF720 + 0x44*k` and its count
  `+0x20720`; `+0x20758` (end of the world's vector) and the records in its storage;
- bodies: `+0xB0` (group header cleared), `+0xB8` (flags), `+0xD0..0x10C` (motion reset by `0x005643B0`, joint list
  head `+0xFC`), `+0x114`, `+0x120..0x124`, `+0x160` (cleared on release), and the end pointer of the vector at `+0x140`;
  the storage of those vectors; the pair structs (`+0` cleared) and the list nodes;
- the callback log, the heap blocks, **one global**: the free-list head `0x0069D2FC` (the nodes of `0x00565DC0` go
  onto it).

Read: pair vector `+0x904/+0x908`, `+0x20748` (bit 0), `+0x20724`, `+0x2074C`, `+0x20750`, `+0xF714`, `+0xF718`
(mesh grid), `+0xF71C` (table of tags/surfaces, 20-byte entries), body `+0x00..0x3F` (matrix), `+0x30`, `+0xB0`,
`+0xB8`, `+0xBC` (shape; `+0x4`, `+0x8` center, `+0x14` half), `+0xD0..0xE8`, `+0xDC`, `+0x10C`, `+0x114`,
`+0x11C`, `+0x120`, `+0x124`, `+0x128` (`0x3E8` is compared), `+0x140`, `+0x144`, `+0x154`, `+0x158`, `+0x160`
(through `0x00565DC0`); the group chain (`+0xB0`, `+0xB4`) through `0x0056F770`.

## What the dispatcher needs

`compare_triangles.inc`, `recomp_lookup_manual`: `0x00A00050 -> np_callback_pre`, `0x00A00060 -> np_callback_post`,
`0x00A00070 -> np_callback_world` (already in this branch). The extraction needs no change: `sub_005692B0`,
`sub_00436A90`, `sub_00436A30` are named in `compare_narrow.inc` and the rest of the callee tree is named in the
other `.inc` files (every readable target and the mesh query's callees).

## Gaps

- Coverage is 141 of 150 labels; the nine others are dead or need a zero term (table above).
- `eax ecx edx` and the flags on return are compared. If NR's adapter cannot reproduce them and the world step does
  not read them, set `ignore` after the world step's map confirms it.
- The stale reads above are reproducible only with the stack pattern `3`; an adapter that does not use a stack frame
  must write the pattern words at those places.
- The fixtures use boxes only (the narrowphase has no shape switch); the mesh is random (a tree of leaves, not a real
  track mesh). The pair vector holds at most 6 distinct pairs.
- Only the lifted function was run: nothing was compared with NR's code (it does not exist yet).
