#!/usr/bin/env python3
"""Upscale FlatOut 2's DDS textures 4x with an AI model (step 1 of the texture pack).

    build/upscale/venv/bin/python -I tools/recomp/upscale/upscale_textures.py [--only SUBSTR] [--limit N]

Reads the textures extracted from data.bfs (build/upscale/orig, see "HD texture pack" in docs/recomp-build.md),
writes one lossless PNG per distinct texture to build/upscale/png/<sha1 of the DDS data>.png and
build/upscale/png/manifest.json (sha1 -> original paths, size, format, model). Step 2
(pack_textures.py) turns the PNGs into the runtime's replacement DDS files.

The model is 4x-PBRify_UpscalerV4 (DAT2, CC0, made for DXT textures of 2000s games). Of the models
tried (4xTextureDAT2_otf, 4x-UltraSharpV2, 4xNomos2_hq_dat2) it keeps the originals' grime best, and
it also beat Nomos2 on the menus and the HUD. Lightmaps, shadow maps, fonts and the effect textures
stay as they are (classify()). Every texture is upscaled as a tile of the plane (wrap padding), so
the tiling ones have no seams. Cutouts (1-bit alpha, partly transparent: leaves, fences) stay the
original: the models turn foliage into blobs. Other alpha is resized with Lanczos. Where the colour
under alpha 0 is one flat fill, it is replaced from the neighbours first so edges get no dark
fringe; where it is real colour (the alpha is a mask: car paint reflection, ground blend) it stays.
Runs again where it stopped: a PNG that exists is skipped.
"""
import argparse, hashlib, json, os, struct, sys, time
from pathlib import Path

import numpy as np
import torch
from PIL import Image
from spandrel import ModelLoader

ROOT = Path(__file__).resolve().parents[3]
WORK = ROOT / "build/upscale"
MODELS = {
    "texture": WORK / "models/4x-PBRify_UpscalerV4.pth",
}
TILE, PAD, BATCH = 256, 16, 2
MAX_EDGE = 4096   # 2048 textures: the model's 8192 result is scaled down to 4096


def classify(rel):
    p = rel.lower().split("/")
    name = p[-1]
    if "lighting" in p or name.startswith(("lightmap", "shadowmap")):
        return None
    if p[1] == "global" and p[2] in ("fonts", "water", "particles", "flares", "atmosphere", "filters"):
        return None
    return "texture"


def dds_info(data):
    if data[:4] != b"DDS ":
        return None
    h, w = struct.unpack_from("<2I", data, 12)
    flags, fourcc = struct.unpack_from("<I4s", data, 80)
    caps2 = struct.unpack_from("<I", data, 112)[0]
    if not flags & 4 or caps2 & 0x200 or caps2 & 0x200000:
        return None  # only 2D DXT textures
    return w, h, fourcc.decode("latin1")


def bleed(rgb, alpha):
    """Fill colour under alpha == 0 from opaque neighbours (a few dilation passes, then the mean)."""
    known = alpha > 0
    if known.all() or not known.any():
        return rgb
    if rgb[~known].std() > 3 / 255:
        # Real colour under alpha 0: the alpha is a mask (the ground textures' blend/specular
        # channel), not transparency, so the colour is texture data and stays.
        return rgb
    rgb = rgb.copy()
    for _ in range(16):
        if known.all():
            break
        acc = np.zeros_like(rgb)
        cnt = np.zeros(known.shape, np.float32)
        for dy, dx in ((-1, 0), (1, 0), (0, -1), (0, 1), (-1, -1), (1, 1), (-1, 1), (1, -1)):
            k = np.roll(known, (dy, dx), (0, 1))
            acc += np.roll(rgb, (dy, dx), (0, 1)) * k[..., None]
            cnt += k
        new = ~known & (cnt > 0)
        rgb[new] = acc[new] / cnt[new][:, None]
        known = known | new
    rgb[~known] = rgb[known].mean(0)
    return rgb


class Upscaler:
    def __init__(self, path, dev):
        self.m = ModelLoader().load_from_file(str(path)).to(dev).eval()
        self.m.model.to(torch.bfloat16)   # fp16 gives NaN with DAT; bf16 is 2x fp32 on RDNA4
        self.dev, self.s = dev, self.m.scale

    @torch.inference_mode()
    def __call__(self, rgb):
        h, w, _ = rgb.shape
        th, tw = min(TILE, h), min(TILE, w)   # small textures: one tile of their own size
        ph, pw = -h % th, -w % tw
        src = np.pad(rgb, ((PAD, PAD + ph), (PAD, PAD + pw), (0, 0)), mode="wrap")
        t = torch.from_numpy(src).permute(2, 0, 1).to(self.dev, torch.bfloat16)
        s = self.s
        out = torch.empty((3, (h + ph) * s, (w + pw) * s), device=self.dev, dtype=torch.bfloat16)
        coords = [(y, x) for y in range(0, h + ph, th) for x in range(0, w + pw, tw)]
        for i in range(0, len(coords), BATCH):
            cs = coords[i:i + BATCH]
            batch = torch.stack([t[:, y:y + th + 2 * PAD, x:x + tw + 2 * PAD] for y, x in cs])
            r = self.m(batch)
            for (y, x), ri in zip(cs, r):
                out[:, y * s:(y + th) * s, x * s:(x + tw) * s] = ri[:, PAD * s:(PAD + th) * s, PAD * s:(PAD + tw) * s]
        return out[:, :h * s, :w * s].float().clamp(0, 1).permute(1, 2, 0).cpu().numpy()


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--only", help="only paths containing this")
    ap.add_argument("--limit", type=int, default=0)
    args = ap.parse_args()

    orig, out = WORK / "orig", WORK / "png"
    out.mkdir(parents=True, exist_ok=True)
    man_path = out / "manifest.json"
    manifest = json.loads(man_path.read_text()) if man_path.exists() else {}

    jobs = {}
    for f in sorted(orig.rglob("*")):
        if f.suffix.lower() != ".dds":
            continue
        rel = f.relative_to(orig).as_posix()
        data = f.read_bytes()
        info = dds_info(data)
        kind = classify(rel)
        if not info or not kind or (args.only and args.only not in rel):
            continue
        key = hashlib.sha1(data[128:]).hexdigest()
        e = manifest.setdefault(key, {"paths": [], "w": info[0], "h": info[1], "format": info[2], "model": kind})
        if rel not in e["paths"]:
            e["paths"].append(rel)
        jobs.setdefault(key, f)
    todo = [(k, f) for k, f in jobs.items() if manifest[k]["model"] != "keep" and not (out / f"{k}.png").exists()]
    todo.sort(key=lambda kf: (manifest[kf[0]]["model"], manifest[kf[0]]["w"] * manifest[kf[0]]["h"]))
    if args.limit:
        todo = todo[:args.limit]
    total = sum(manifest[k]["w"] * manifest[k]["h"] for k, _ in todo)
    print(f"{len(jobs)} textures, {len(todo)} to do, {total / 1e6:.0f} Mpx", flush=True)
    man_path.write_text(json.dumps(manifest, indent=1))

    dev = torch.device("cuda:0")
    if os.environ.get("FO2_UPSCALE_VRAM"):   # GiB: share the GPU with other work (e.g. game test runs)
        torch.cuda.set_per_process_memory_fraction(float(os.environ["FO2_UPSCALE_VRAM"]) * 2**30 / torch.cuda.get_device_properties(dev).total_memory, dev)
    ups, done, t0 = {}, 0, time.time()
    for n, (key, f) in enumerate(todo):
        e = manifest[key]
        up = ups.get(e["model"]) or ups.setdefault(e["model"], Upscaler(MODELS[e["model"]], dev))
        im = np.asarray(Image.open(f).convert("RGBA")).astype(np.float32) / 255
        alpha = im[..., 3]
        if np.isin(alpha, (0, 1)).all() and (alpha == 0).mean() > 0.05:
            # A cutout (leaves, fences, wire): the models turn foliage into blobs, and a
            # Lanczos copy adds nothing over the GPU's own filtering, so it stays the original.
            e["model"] = "keep"
            man_path.write_text(json.dumps(manifest, indent=1))
            continue
        rgb = bleed(im[..., :3], alpha)
        res = up(rgb)
        H, W = res.shape[:2]
        img = Image.fromarray((res * 255 + .5).astype(np.uint8), "RGB")
        if alpha.min() < 1:
            a8 = (alpha * 255 + .5).astype(np.uint8)
            binary = np.isin(a8, (0, 255)).all()
            a = Image.fromarray(a8, "L").resize((W, H), Image.LANCZOS)
            if binary:
                a = a.point(lambda v: 255 if v >= 128 else 0)
            img.putalpha(a)
        if max(W, H) > MAX_EDGE:
            k = MAX_EDGE / max(W, H)
            size = (round(W * k), round(H * k))
            if img.mode == "RGBA":   # per channel: Pillow's RGBA resize premultiplies, the colour under alpha 0 went black
                a = img.getchannel("A").resize(size, Image.LANCZOS)
                img = img.convert("RGB").resize(size, Image.LANCZOS)
                img.putalpha(a)
            else:
                img = img.resize(size, Image.LANCZOS)
        tmp = out / f"{key}.tmp.png"
        img.save(tmp, compress_level=1)
        os.replace(tmp, out / f"{key}.png")
        done += e["w"] * e["h"]
        dt = time.time() - t0
        eta = (total - done) / (done / dt) if done else 0
        print(f"[{n + 1}/{len(todo)}] {e['paths'][0]} {e['w']}x{e['h']} {e['model']}"
              f"  {done / dt / 1e6:.3f} Mpx/s, {eta / 60:.0f} min left", flush=True)


if __name__ == "__main__":
    sys.exit(main())
