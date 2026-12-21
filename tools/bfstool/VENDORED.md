# Vendored source — provenance

A copy of [xNyaDev/bfstool](https://github.com/xNyaDev/bfstool) with write support added, vendored rather than
submoduled because of that.

| | |
|---|---|
| Upstream | https://github.com/xNyaDev/bfstool |
| Commit | `60f3cbc5df3f6bb8b4b58e322809ca3b7c893192` (2025-08-07) |
| Version | 2.0.0 |
| License | MIT **OR** Apache-2.0, © 2022-2025 xNyaDev |

`LICENSE-MIT` and `LICENSE-APACHE` are upstream's and stay with this directory. Left out of the copy: upstream's
`.idea/` and `.github/`.

## Why vendored

Upstream v2.0.0 has `list`, `tree`, `extract`, `decrypt` and `encrypt`, but no command that writes an archive. The
runtime's own archive (`tools/recomp/data/make_recomp_archive.py`) needs one.

## Local modifications

| Change | Files |
|---|---|
| `archive` command (aliases `a`, `pack`): builds a `bfs2004b` archive from a directory | `src/bin/cli/archive.rs`, `src/bin/cli/main.rs` |
| `bfs2004b` writer | `src/formats/bfs2004b/writer.rs`, `src/formats/bfs2004b.rs` |
| Preserve root-level filenames when reading a `bfs2004b` archive | `src/formats/bfs2004b.rs` |
| `extract --only <name>`: extract chosen files only | `src/bin/cli/extract.rs` |
| Link the Windows resource archive through rustc on MinGW | `build.rs` |

## Upstreaming

Write support is not specific to this project. It belongs upstream as a pull request.
