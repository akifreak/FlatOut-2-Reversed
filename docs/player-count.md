# Player Count — findings

Goal: raise the multiplayer player limit above 8.

**Headline: a command-line path parses a player count with no upper bound.**
Whether it is *the* session capacity limit is not yet established — see the revision note.

> **Revision (after importing the FlatOut-2-decomp Ghidra database).**
> `FUN_004f4120` ends at `0x4f426f` and `SessionClass_JoinSessionFromCommandLine`
> begins at `0x4f4270` — directly adjacent. So this function belongs to the
> command-line session flow, not a general admission path. Combined with its
> `elapsed < 60000` condition, it reads more naturally as a *wait-for-players*
> predicate for a CLI-driven host ("keep accepting until N joined or 60s elapse")
> than as the authoritative session capacity. Real capacity may be enforced in
> `SessionClass_*`. The observations below still hold; the interpretation is open.

## The join gate — `FUN_004f4120` @ `0x4f4120`

336 bytes, verified against raw instructions (the decompiler dropped two blocks here,
so the assembly is authoritative). Reconstructed:

```c
bool CanPlayerJoin(Session *s)          // __stdcall, RET 0x4
{
    int hostIdx = cmdline_lookup("-host");         // 0x675038, len 5
    int numIdx  = cmdline_lookup("-num_players");  // 0x67558c, len 12

    if (hostIdx == -1)                  return false;   // 0x4f41de
    if (cmdline[hostIdx].value == NULL) return false;   // 0x4f41f0

    int maxPlayers = 8;                                 // 0x4f41f5  MOV ESI, 0x8
    if (numIdx != -1 && cmdline[numIdx].value != NULL) {
        maxPlayers = atol(cmdline[numIdx].value);       // 0x4f4208  CALL 0x600452
        if (maxPlayers <= 0) maxPlayers = 8;            // 0x4f4216  MOV ESI, 0x8
    }

    Session *list = GetPlayerList();                    // 0x4f4222  CALL 0x50dc70
    int current = (list->end - list->begin) / 12;       // 0x4f423a  IMUL 0x2aaaaaab, SAR 1

    return current < maxPlayers                         // 0x4f424c  JNC reject
        && s->field_0xaa0 < 60000;                      // 0x4f4258  JGE reject (0xea60)
}
```

### Why this is the good case

1. **`-num_players` is parsed with `atol` and the only validation is `> 0`.**
   There is no upper clamp. `-num_players 16` yields `maxPlayers = 16`.
2. **The player list is dynamically sized, not a fixed array.** The count is computed as
   a pointer difference over 12-byte elements (`(end - begin) / 12`, confirmed by the
   `0x2aaaaaab` magic-division idiom). A `std::vector`-like container, so it grows.
   Fixed `Player[8]` arrays are what usually make this mod impossible — not the case here.
3. **`-host` gates the whole path.** An undocumented host/dedicated-server mode.

### First experiment — cheaper than any further analysis

```
FlatOut2.exe -host -num_players 16
```

If the lobby accepts more than 8 joins, the gate is already doing what you want and the
remaining work is wherever it breaks downstream.

## Expected remaining walls

This is one gate. Each of these may carry its own hardcoded 8 and needs separate checking:

- **Track starting grid positions** — the likeliest hard limit, and it lives in track data
  inside the `.bfs` archives, not the exe. 8 grid slots means player 9 has nowhere to spawn.
  Check this before investing anywhere else.
- **Network packet layout** — if player state is a fixed-width array or an 8-bit bitmask
  per packet, the wire format caps out regardless of the gate.
- **Lobby / HUD / scoreboard UI** — fixed slot layouts; cosmetic but visible.
- **Script-exposed accessors** — `GetNumPlayers`, `GetNumCurrentPlayers`,
  `GetNumLocalPlayers`, `GetPlayersList`, `RegisteredPlayers` appear as script-binding
  names (`.rdata` ~`0x675170`–`0x6757dc`), so some lobby logic is data-driven and may be
  changeable without touching the exe.

## Unrelated but blocking for multiplayer

`numplayers < maxplayers and gamever='` @ `0x6776f0` is a **GameSpy master-server query
filter**. GameSpy shut down in 2014, so matchmaking needs direct IP or a community master
server revival independent of the player-count work.

## Patch sites, if ever needed

Only relevant if you want to change the *default* rather than pass the flag:

| VA | Bytes | Meaning |
|---|---|---|
| `0x4f41f5` | `BE 08 00 00 00` | `MOV ESI, 8` — default max |
| `0x4f4216` | `BE 08 00 00 00` | `MOV ESI, 8` — fallback when `atol` <= 0 |


## Named functions from the decomp database

`external/FlatOut-2-decomp/FlatOut2.exe.gzf` is a Ghidra database for the **same GOG
binary** (SHA-256 `612c6c45…`, their `EXEC_PATH` is `C:/GOG Games/FlatOut 2/FlatOut2.exe`).
7,818 functions, 2,204 named, 1,641 user-defined.

Regenerate the name list (not committed here — the repo carries no LICENSE file):

```sh
GHIDRA_INSTALL_DIR=/opt/ghidra /opt/ghidra/support/analyzeHeadless /tmp/gproj P \
  -import external/FlatOut-2-decomp/FlatOut2.exe.gzf -noanalysis \
  -scriptPath <dir> -postScript DumpAll.java /tmp/names.tsv
```

### Confirmed against my own analysis

| Address | Their name | Note |
|---|---|---|
| `0x520ed0` | `WinMain` | matches |
| `0x520cf0` | `LaunchWindow` | I called it init+run |
| `0x5211c0` | `FreeALotOfMemory` | matches "shutdown" |
| `0x450ba0` | `CreateSetupWindow` | explains the silent non-setup exit |
| `0x451480` | `RunMessageLoop` | the pump Ghidra left unclaimed for us |
| `0x600452` | `_atol` | confirms the `-num_players` parse |

`0x4f4120`, `0x50dc70`, `0x551220` and both callers (`0x4f3560`, `0x517bb0`) are
**unnamed** in their database — that region is unannotated.

### Highest-value targets for the remaining limits

| Address | Name |
|---|---|
| `0x4f1950` | `SessionClass_GetNumPlayers` |
| `0x4f0020` | `SessionClass_CreateSession` |
| `0x4f1760` | `SessionClass_JoinSession` |
| `0x4f4270` | `SessionClass_JoinSessionFromCommandLine` |
| `0x4f1ea0` | `SessionClass_DeletePlayer` |
| `0x470bb0` | `PlayerHost_GetNumPlayers` |
| `0x4e23e0` | `Network_CreateLanSession` |
| `0x45da40` | `CreateAllPlayers` |

## The game embeds Lua

47 `Lua_*` functions plus real runtime entry points (`lua_pcall` @ `0x5b52d0`,
`lua_load` @ `0x5b53b0`, `Lua_LoadFile` @ `0x523f70`, `Lua_OpenLib` @ `0x524a80`).
Menus, the garage, cup management and save flow are all script-bound
(`Lua_PushGarage`, `Lua_PushCupManager`, `Lua_PushSettings`).

**This may be the easier lever entirely.** If lobby and session setup are driven by Lua
scripts shipped in the `.bfs` archives, raising the player count could be a script edit
rather than a binary patch. Worth checking before any further disassembly.

---

# RESOLVED — the limit is 15, and it was never 8

Confirmed empirically against the running game.

## Result

**8 was only a script-side default. The engine imposes no 8-player limit.**
The real ceiling is **15**, because `MaxPublicSlots` is stored in a **4-bit field**.

| Created with | Lobby reports | Why |
|---|---|---|
| 9 | 9 | fits in 4 bits |
| 15 | 15 | `0b1111`, the maximum |
| 16 | 0 | `0b10000` truncates to `0` |
| 17 | 1 | `0b10001` truncates to `1` |

16 and 17 wrapping to 0 and 1 is what proves the width — a clamp would have produced
8 in both cases, and a wider field would have accepted them.

## How it was found

Static analysis could not settle it: `Session:CreateSession()` at `0x4f0020` is only a
Lua binding stub that dispatches through `(*vtbl + 8)`, and `MaxPublicSlots` is referenced
solely from a property-name table at `0x698880`. Both dead ends for following the value.

So the answer came from instrumenting the game instead. The lobby sets its dropdown via
`SetSelectedItem(Players, info.MaxPublicSlots + info.MaxPrivateSlots - 1)`, which renders
`NO_TEXT` when the index falls outside the list. Widening the list to 2..64 and replacing
that call with a bucketing snippet turned the UI into a readout of the stored value:

```lua
local __p = info.MaxPublicSlots
local __i
if __p == nil then __i = 1                      -- displays "2"  => nil
else
    local __n = __p + (info.MaxPrivateSlots or 0)
    __i = __n - 1
    if __i < 1 then __i = 2                     -- displays "3"  => sum <= 1
    elseif __i > 63 then __i = 63 end           -- displays "64" => sum >= 64
end
SetSelectedItem(Players, __i)
```

Creating a 16-player game displayed `3`, i.e. the field held 0 — not 8. That ruled out
clamping and pointed straight at truncation, which the 9/15/16/17 sweep then confirmed.

## The mod

`tools/make-player-mod.sh <patch1.bfs> <out.bfs> [max]` — defaults to 15 and refuses
anything higher. It edits five scripts:

| File | Change |
|---|---|
| `multiplayermenu.bed:156` | `MaxPublicSlots = 8` -> `15` (the `-host` path) |
| `lancreategame.bed` | Players `{2..8}` -> `{2..15}`, Reserved `{0..8}` -> `{0..15}` |
| `multiplayercreategame.bed` | Players `{2..8}` -> `{2..15}` |
| `lobbychangeoptions.bed` | Players `{2..8}` -> `{2..15}` |
| `lobbysessiondetails.bed` | Players `{2..8}` -> `{2..15}` |

Verified in-game: the create screen offers up to 15 and the lobby reports the chosen
count back correctly.

## Still unverified

Everything above concerns the **session**. Whether 15 cars actually spawn and race is a
separate question:

- **Track starting-grid spawn points** (per-track data in `fo2a.bfs`) - the most likely
  remaining wall
- Network packet layout with more than 8 peers
- Lobby/HUD/scoreboard slot layouts above 8

Needs real clients joining to test.

---

# The actual hard limit: 8 cars per race

`CreateAllPlayers` @ `0x45da40` is where it ends.

```asm
0x45da4c: LEA EAX, [EBP + 0x628]   ; slot array, inline in the race struct
0x45dc4a: ADD ECX, 0x44            ; stride 68 bytes per slot
0x45dc4d: CMP ESI, 0x8             ; hard bound
0x45dc58: JL  0x0045da60
```

A **fixed, inline 8-slot array** at struct offset `0x628`, spanning `0x628`-`0x848`.
The switch inside handles three slot kinds - case 1 local player, case 4 AI, and
**case 2 network player** (`malloc(0x740)` then `CALL 0x4e2c00`, in the networking
cluster). So this one loop builds the grid for multiplayer too.

## Why the loop bound cannot simply be patched

Bumping `CMP ESI, 0x8` to `0x10` would walk slots 9-16 across `0x848`-`0xA68`, which
overlaps fields this very function uses:

| Offset | Use |
|---|---|
| `0x9b8` | pointer to the race's player container |
| `0x9bc` / `0x9c0` / `0x9c4` | begin / end / capacity of the player vector |

Iterating past slot 8 would overwrite those pointers with player data. Raising the real
limit means relocating the array and fixing every offset that references it - genuine
binary surgery, not a one-byte patch.

## Two different structures, two different limits

This is why the earlier findings looked contradictory:

| Structure | Kind | Limit |
|---|---|---|
| Session player list (`0x820`/`0x824`) | dynamic vector, grows | 15 (4-bit `MaxPublicSlots`) |
| Race slot array (`0x628`) | **fixed inline array** | **8** |

The lobby genuinely holds 15. Only 8 ever reach the grid.

## Where that leaves the mod

| Layer | Status |
|---|---|
| Script player-count caps | defeated - lobby offers and holds 15 |
| Track starting grids | extended to 16 slots, loader honours patch additions |
| **Race slot array** | **hard 8, structural** |

The shipped mod is still correct and useful - it just cannot be verified past 8 racers
without relocating that array.
