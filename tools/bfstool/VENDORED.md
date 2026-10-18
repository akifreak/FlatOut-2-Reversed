# Vendored source — provenance

This directory is a **verbatim copy** of [xNyaDev/bfstool](https://github.com/xNyaDev/bfstool),
vendored rather than submoduled so it can be modified in place.

| | |
|---|---|
| Upstream | https://github.com/xNyaDev/bfstool |
| Commit | `60f3cbc5df3f6bb8b4b58e322809ca3b7c893192` (2025-08-07) |
| Version | 2.0.0 |
| Vendored | 2026-10-18 |
| License | MIT **OR** Apache-2.0, © 2022-2025 xNyaDev |

`LICENSE-MIT` and `LICENSE-APACHE` are upstream's and must be retained. Any redistribution
of this directory, modified or not, carries those terms.

## Why vendored

Upstream v2.0.0 supports `list`, `tree`, `extract`, `decrypt`, `encrypt` — but **no
archive/repack command**. This project needs to write modified `.bed` scripts back into a
`bfs2004b` archive, which requires adding write support.

## Local modifications

None yet — this is currently an unmodified copy. Record every change below as it is made,
so the delta against upstream stays auditable and upstreamable.

| Date | Change | Files |
|---|---|---|
| — | (none yet) | — |

## Upstreaming

Write support is a genuinely useful addition and not specific to this project. If it
works, it belongs upstream as a pull request rather than living only here.
