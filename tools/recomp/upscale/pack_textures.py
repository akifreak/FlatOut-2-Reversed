#!/usr/bin/env python3
"""Turn the upscaled PNGs into the runtime's texture pack (step 2 of the texture pack).

    build/upscale/venv/bin/python -I tools/recomp/upscale/pack_textures.py [--jobs N]

Reads build/upscale/png (upscale_textures.py) and the original DDS files in build/upscale/orig, and
writes build/upscale/pack:
  <sha1>.dds    BC7 (DX10 header, DXGI_FORMAT_BC7_UNORM), full mip chain, Lanczos per level
  index.txt     "<xxh64 of an original mip level, 16 hex digits> <w>x<h> <file>" per line

The runtime (d3d9_bridge, texture replacement) hashes what the game writes into a texture's top
level and looks it up in index.txt. The key is the original's level 0, 1 and 2, so a texture loaded
with its top levels skipped (the game's texture quality setting) is found as well.
"""
import argparse, json, os, struct, sys
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

import numpy as np
import etcpak
import xxhash
from PIL import Image

ROOT = Path(__file__).resolve().parents[3]
WORK = ROOT / "build/upscale"
DXT_BLOCK = {"DXT1": 8, "DXT2": 16, "DXT3": 16, "DXT4": 16, "DXT5": 16}


def dds_header(w, h, mips):
    flags = 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000 | 0x80000
    pf = struct.pack("<II4s5I", 32, 0x4, b"DX10", 0, 0, 0, 0, 0)
    hdr = struct.pack("<7I", 124, flags, h, w, max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * 16, 0, mips)
    hdr += b"\0" * 44 + pf + struct.pack("<5I", 0x401008, 0, 0, 0, 0)
    dx10 = struct.pack("<5I", 98, 3, 0, 1, 0)   # BC7_UNORM, TEXTURE2D
    return b"DDS " + hdr + dx10


def resize_rgba(im, size):
    """Lanczos per channel group. Pillow resizes RGBA with premultiplied alpha, which turns the colour under
    alpha 0 black; the game draws that colour where the alpha is a mask (the ground's side and road textures:
    alpha near 0 all over, the gravel in the colour), so a mip level made that way came out black."""
    rgb = im.convert("RGB").resize(size, Image.LANCZOS)
    rgb.putalpha(im.getchannel("A").resize(size, Image.LANCZOS))
    return rgb


def has_alpha(png):
    im = Image.open(png)
    return im.mode in ("RGBA", "LA") and im.getchannel("A").getextrema()[0] < 255


def encode(png, dst):
    im = Image.open(png).convert("RGBA")
    w, h = im.size
    levels, out = [], []
    while True:
        levels.append(im)
        if w == 1 and h == 1:
            break
        w, h = max(1, w // 2), max(1, h // 2)
        im = resize_rgba(im, (w, h))
    for lv in levels:
        a = np.asarray(lv)
        bh, bw = -a.shape[0] % 4, -a.shape[1] % 4
        if bh or bw:
            a = np.pad(a, ((0, bh), (0, bw), (0, 0)), mode="edge")
        out.append(etcpak.compress_bc7(np.ascontiguousarray(a).tobytes(), a.shape[1], a.shape[0]))
    tmp = dst.with_suffix(".tmp")
    tmp.write_bytes(dds_header(levels[0].width, levels[0].height, len(levels)) + b"".join(out))
    os.replace(tmp, dst)
    return dst.name


def level_hashes(dds):
    """xxh64 of the first three mip levels of an original DXT DDS (as the game uploads them)."""
    data = dds.read_bytes()
    h, w = struct.unpack_from("<2I", data, 12)
    mips = max(1, struct.unpack_from("<I", data, 28)[0])
    block = DXT_BLOCK[data[84:88].decode("latin1")]
    off, res = 128, []
    for lv in range(min(3, mips)):
        size = max(1, (w + 3) // 4) * max(1, (h + 3) // 4) * block
        if off + size > len(data) or w < 4 or h < 4:
            break
        res.append((xxhash.xxh64_intdigest(data[off:off + size]), w, h))
        off += size
        w, h = max(1, w // 2), max(1, h // 2)
    return res


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--jobs", type=int, default=os.cpu_count())
    ap.add_argument("--redo-alpha", action="store_true",
                    help="encode again every texture with alpha (packs made before the per-channel mip fix)")
    args = ap.parse_args()
    png, pack = WORK / "png", WORK / "pack"
    pack.mkdir(parents=True, exist_ok=True)
    manifest = json.loads((png / "manifest.json").read_text())
    ready = {k: e for k, e in manifest.items() if (png / f"{k}.png").exists()}
    todo = [k for k in ready if not (pack / f"{k}.dds").exists() or (args.redo_alpha and has_alpha(png / f"{k}.png"))]
    print(f"{len(ready)} upscaled, {len(todo)} to encode", flush=True)
    with ProcessPoolExecutor(args.jobs) as ex:
        for n, name in enumerate(ex.map(encode, [png / f"{k}.png" for k in todo], [pack / f"{k}.dds" for k in todo])):
            if n % 50 == 0 or n + 1 == len(todo):
                print(f"[{n + 1}/{len(todo)}] {name}", flush=True)
    lines, seen = [], set()
    for k, e in ready.items():
        for path in e["paths"]:
            for hv, w, h in level_hashes(WORK / "orig" / path):
                if hv not in seen:
                    seen.add(hv)
                    lines.append(f"{hv:016x} {w}x{h} {k}.dds")
    (pack / "index.txt").write_text("".join(l + "\n" for l in sorted(lines)))
    print(f"index.txt: {len(lines)} keys for {len(ready)} textures", flush=True)


if __name__ == "__main__":
    sys.exit(main())
