# BFS archives and the game scripts

## Container format

FlatOut 2 uses **bfs2004b** (FlatOut 1 uses bfs2004a). Both share the magic `bfs1` and
version `0x20040505` — a date, 2004-05-05 — so the version dword does **not** distinguish
them. The difference is the layout: 2004a stores plain filenames, **2004b Huffman-codes
the filename table**, which is why `strings` finds nothing readable in the header.

Header (16 bytes):

| Offset | Field |
|---|---|
| `0x00` | magic `bfs1` |
| `0x04` | version `0x20040505` |
| `0x08` | `header_end` (data start) |
| `0x0C` | `file_count` |

Then: hash table (`hash_size` = `0x3E5` = 997, constant), metadata header, Huffman-coded
name table, file headers. File data is zlib-compressed with a CRC-32/JAMCRC.

### Tooling

[xNyaDev/bfstool](https://github.com/xNyaDev/bfstool) handles it. Build and use:

```sh
git clone --depth 1 https://github.com/xNyaDev/bfstool.git && cd bfstool
cargo build --release            # ~12s
./target/release/bfstool-cli list    -f bfs2004b patch1.bfs
./target/release/bfstool-cli extract -f bfs2004b patch1.bfs out/
```

Format must be passed explicitly (`-f bfs2004b`); there is no auto-detection.

| Archive | Files |
|---|---|
| `patch1.bfs` | 167 — **the entire menu/script system**, v1.2 patch overrides |
| `fo2a.bfs` | 6,349 |
| `fo2b.bfs` | 14 |
| `fo2c.bfs` | 24 |

## `.bed` files are plain-text Lua

Not bytecode. Plain Lua source with Bugbear's original header comments, authors and
timestamps intact:

```lua
--// MultiPlayerCreateGame.bed
--// Copyright (c) 2004 Bugbear Entertainment ltd.
--// Created on 9.6.2004 19:12:09
--// Authors: Pasi Matilainen (pasi.matilainen@bugbear.fi)
```

This matches the 47 `Lua_*` functions in the exe. The menu system, garage, cup manager,
save flow and **session setup** are all script-driven.

## The player limit lives in script

### Command-line host path — `multiplayermenu.bed:118`

```lua
function CreateSessionFromCommandLine(backmenu)
    ...
    Network:CreateLanSession()          -- or CreateGameSpySession / CreateXBoxLiveSession
    info = Session:GetInfo()
    ...
    if PS2 then
        info.MaxPublicSlots = 6
    else
        info.MaxPublicSlots = 8         -- <<< the session capacity, plain Lua
        info.MaxPrivateSlots = 0
    end
    ...
    Session:CreateSession()
end
```

`JoinSessionFromCommandLine()` follows immediately — the script counterpart of the native
`SessionClass_JoinSessionFromCommandLine` @ `0x4f4270`.

### Menu-driven path — `lancreategame.bed:124`

```lua
{
    LIVECREATE_PLAYERS,
    {L"2", L"3", L"4", L"5", L"6", L"7", L"8"},   -- labels
    {2, 3, 4, 5, 6, 7, 8},                         -- values
    7,                                              -- default = 8
    true,
    function()OnNumPlayersChanged()end
},
```

With a confirming comment at `lancreategame.bed:493`: `-- Players is 2-8, Reserved is 0-8`.
And at `:342`: `info.MaxPublicSlots = GetSelectedItemValue(Players) - GetSelectedItemValue(Reserved)`.

## This resolves the `-num_players` ambiguity

Two different limits, which I had conflated:

| Layer | What it controls |
|---|---|
| `-num_players` (native, `FUN_004f4120`) | how many players the CLI host **waits for** before starting, with a 60 s timeout |
| `info.MaxPublicSlots` (Lua) | the actual **session capacity** |

So `-num_players 16` alone cannot exceed 8 — the script caps the session at 8 regardless.
Raising the limit means editing the Lua.

## Open question — deployment

`bfstool` v2 has `list`, `tree`, `extract`, `decrypt`, `encrypt` — **no repack/archive
command**. Modified scripts therefore cannot be written back into a `.bfs` with it.
Options not yet tested:

- Loose-file override (does the engine read `data/scripts/*.bed` from disk if present?)
- [Sewer56's FlatOut2 Mod Loader](https://github.com/Sewer56/FlatOut2.Utils.ModLoader),
  referenced in bfstool's source for its custom-compression flag
- An older bfstool release, or writing a packer

## Still unverified beyond the script change

- Whether `SessionClass_CreateSession` clamps `MaxPublicSlots` natively
- Track starting-grid spawn point count (per-track data)
- Network packet layout for >8 players
- Lobby/HUD/scoreboard slot layouts
