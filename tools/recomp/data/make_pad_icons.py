#!/usr/bin/env python3
"""Build the pad button icons the runtime gives the game's help bars (guest_runtime.cpp, "Button icons").

    python3 -I tools/recomp/data/make_pad_icons.py      (needs Pillow, and tools/bfstool: built with cargo when missing)

In:  tools/recomp/data/pad_icons_src/*.png   (256x256, from "Xelu's Free Controller & Key Prompts" by Nicolae
                                              Berbece, thoseawesomeguys.com/prompts, CC0)
Out: tools/recomp/data/fo2recomp/fo2recomp.bfs, an archive in the game's own format (bfs2004b), holding
       data/fo2recomp/pad_icons.dds   DXT5 atlas, 4x4 cells of 128 px, full mip chain
       data/fo2recomp/pad_icons.bed   the sprite table in the game's own format (as data/menu/control_keys.bed),
                                      read by LoadUITexture (0x4B6500)
The game finds no loose files once its archives are open: the runtime adds this archive to them (guest_runtime.cpp,
fo2AddRecompArchive).

The .bed gives each sprite in "units": the game draws a sprite that many units of its 640x480 screen tall, and
samples the texture at units / pad_icons_size. A cell is CELL_UNITS units (the PC key icons are 24-29, the console
versions' buttons 17), whatever its pixel size.
"""
import io
import struct
import subprocess
import tempfile
from pathlib import Path
from PIL import Image

HERE = Path(__file__).resolve().parent
SRC = HERE / "pad_icons_src"
OUT = HERE / "fo2recomp"
ROOT = HERE.parents[2]
BFSTOOL = ROOT / "tools/bfstool/target/release/bfstool-cli"
CELL = 128          # pixels per cell
GRID = 4            # cells per row and column
CELL_UNITS = 22     # units per cell
LAYOUT = [          # row by row; the runtime looks the sprites up by these names
    ["xbox_a", "xbox_b", "xbox_y", "xbox_x"],
    ["xbox_rb", "xbox_dpad_left", "xbox_dpad_right", None],
    ["ps_cross", "ps_circle", "ps_triangle", "ps_square"],
    ["ps_r1", "ps_dpad_left", "ps_dpad_right", None],
]


def atlas() -> Image.Image:
    sheet = Image.new("RGBa", (CELL * GRID, CELL * GRID), (0, 0, 0, 0))
    for row, names in enumerate(LAYOUT):
        for col, name in enumerate(names):
            if not name:
                continue
            icon = Image.open(SRC / f"{name}.png").convert("RGBA").convert("RGBa")   # premultiplied for scaling
            icon = icon.resize((CELL, CELL), Image.LANCZOS)
            sheet.paste(icon, (col * CELL, row * CELL))
    return sheet


def dds(levels: list[Image.Image]) -> bytes:
    """DXT5 with the full mip chain: the game's loader takes the DXT formats its own textures have (DXT1/3/5), an
    uncompressed A8R8G8B8 file gives a sprite without texture. Pillow encodes each level; its header is dropped."""
    body = b""
    for level in levels:
        out = io.BytesIO()
        level.convert("RGBA").save(out, "DDS", pixel_format="DXT5")
        body += out.getvalue()[128:]
    w, h = levels[0].size
    flags = 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000 | 0x80000   # caps, height, width, pixel format, mip count, linear size
    pixel_format = struct.pack("<II4sIIIII", 32, 0x4, b"DXT5", 0, 0, 0, 0, 0)
    header = struct.pack("<4sIIIIIII", b"DDS ", 124, flags, h, w, max(1, w // 4) * max(1, h // 4) * 16, 0, len(levels))
    header += b"\0" * 44 + pixel_format + struct.pack("<IIIII", 0x1000 | 0x400000 | 0x8, 0, 0, 0, 0)
    return header + body


def main() -> None:
    sheet = atlas()
    levels = [sheet]
    while levels[-1].size[0] > 1:
        size = max(1, levels[-1].size[0] // 2)
        levels.append(levels[-1].resize((size, size), Image.BOX))
    units = CELL_UNITS * GRID
    lines = ["-- Pad button icons of the recompiled FlatOut 2 (tools/recomp/data/make_pad_icons.py).",
             "-- Art: Xelu's Free Controller & Key Prompts (Nicolae Berbece, thoseawesomeguys.com/prompts), CC0.",
             f"pad_icons_size = {{ {units}, {units} }}", "pad_icons = {"]
    for row, names in enumerate(LAYOUT):
        for col, name in enumerate(names):
            if name:
                lines.append(f"\t{name} = {{ {col * CELL_UNITS}, {row * CELL_UNITS}, {CELL_UNITS}, {CELL_UNITS} }},")
    lines.append("}")
    if not BFSTOOL.exists():
        subprocess.run(["cargo", "build", "--release"], cwd=ROOT / "tools/bfstool", check=True)
    OUT.mkdir(exist_ok=True)
    archive = OUT / "fo2recomp.bfs"
    with tempfile.TemporaryDirectory() as stage:
        files = Path(stage) / "data/fo2recomp"
        files.mkdir(parents=True)
        (files / "pad_icons.dds").write_bytes(dds(levels))
        (files / "pad_icons.bed").write_text("\n".join(lines) + "\n")
        archive.unlink(missing_ok=True)
        subprocess.run([BFSTOOL, "archive", "-f", "bfs2004b", stage, archive], check=True, stdout=subprocess.DEVNULL)
    print(f"{archive}: {sheet.size[0]}x{sheet.size[1]} atlas, {len(levels)} levels, {archive.stat().st_size} bytes")


if __name__ == "__main__":
    main()
