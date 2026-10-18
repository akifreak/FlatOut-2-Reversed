#!/usr/bin/env bash
# Rebuild patch1.bfs with a raised multiplayer player limit.
#
#   ./tools/make-player-mod.sh <path-to-patch1.bfs> <out.bfs> [max-players]
#
# Defaults to 16 players. The original archive is never modified.
set -euo pipefail

SRC="${1:?usage: make-player-mod.sh <patch1.bfs> <out.bfs> [max-players]}"
OUT="${2:?usage: make-player-mod.sh <patch1.bfs> <out.bfs> [max-players]}"
MAXP="${3:-16}"

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BFSTOOL="$ROOT/tools/bfstool/target/release/bfstool-cli"

if [[ ! -x "$BFSTOOL" ]]; then
    echo "building bfstool..."
    (cd "$ROOT/tools/bfstool" && cargo build --release)
fi

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

echo "==> extracting $SRC"
"$BFSTOOL" extract -f bfs2004b "$SRC" "$WORK/files" >/dev/null

echo "==> patching scripts for $MAXP players"
python3 - "$WORK/files/data/scripts" "$MAXP" <<'PYEOF'
import sys, pathlib
scripts, maxp = pathlib.Path(sys.argv[1]), int(sys.argv[2])

labels     = ", ".join(f'L"{i}"' for i in range(2, maxp + 1))
values     = ", ".join(str(i)    for i in range(2, maxp + 1))
res_labels = ", ".join(f'L"{i}"' for i in range(0, maxp + 1))

OLD_LABELS = '{L"2", L"3", L"4", L"5", L"6", L"7", L"8"}'
OLD_VALUES = '{2, 3, 4, 5, 6, 7, 8}'
OLD_RESERVED = '{L"0", L"1", L"2", L"3", L"4", L"5", L"6", L"7", L"8"}'

total = 0
# The player dropdown appears on every create/options screen.
for name in ("lancreategame.bed", "multiplayercreategame.bed",
             "lobbychangeoptions.bed", "lobbysessiondetails.bed"):
    path = scripts / name
    text = path.read_text(newline='')
    count = text.count(OLD_LABELS) + text.count(OLD_VALUES)
    text = text.replace(OLD_LABELS, "{" + labels + "}")
    text = text.replace(OLD_VALUES, "{" + values + "}")
    if name == "lancreategame.bed":
        count += text.count(OLD_RESERVED)
        text = text.replace(OLD_RESERVED, "{" + res_labels + "}")
    path.write_text(text, newline='')
    print(f"    {name}: {count} edits")
    total += count

# The command-line host path (-host) hardcodes its capacity instead.
path = scripts / "multiplayermenu.bed"
text = path.read_text(newline='')
assert "info.MaxPublicSlots = 8" in text, "expected capacity assignment not found"
text = text.replace("info.MaxPublicSlots = 8", f"info.MaxPublicSlots = {maxp}")
path.write_text(text, newline='')
print(f"    multiplayermenu.bed: 1 edit (8 -> {maxp})")
print(f"    total: {total + 1}")
PYEOF

echo "==> repacking to $OUT"
"$BFSTOOL" archive -f bfs2004b "$WORK/files" "$OUT"

echo
echo "Done. To install:"
echo "  cp \"$SRC\" \"$SRC.orig\"      # back up first"
echo "  cp \"$OUT\" \"$SRC\""
echo "To roll back:"
echo "  cp \"$SRC.orig\" \"$SRC\""
