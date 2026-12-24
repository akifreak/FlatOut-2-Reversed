#!/usr/bin/env python3
"""Assemble one game-free kit from a checkout and prepared dependency stages."""

import argparse
import hashlib
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile

from check_kit import check_archive, check_path, forbidden, matches, patterns


ROOT = Path(__file__).resolve().parents[2]
PLATFORMS = {
    "linux-x64": {
        "deps/dxvk/include/dxvk/d3d9.h", "deps/dxvk/lib/libdxvk_d3d9.so",
        "deps/dxvk/lib/libdxvk_d3d9.so.0",
        "deps/ffmpeg/lib/libavcodec.so.62", "deps/ffmpeg/lib/libavutil.so.60",
        "deps/sdl3/lib/libSDL3.so", "deps/sdl3/lib/libSDL3.so.0",
        "tools/bfstool/target/release/bfstool-cli", "tools/cmake/bin/cmake", "tools/ninja/ninja",
    },
    "win-x64": {
        "deps/dxvk/bin/d3d9.dll", "deps/dxvk/bin/dxgi.dll",
        "deps/ffmpeg/bin/avcodec-62.dll", "deps/ffmpeg/bin/avutil-60.dll",
        "deps/sdl3/lib/libSDL3.dll.a", "deps/sdl3/bin/SDL3.dll",
        "tools/bfstool/target/windows/release/bfstool-cli.exe",
        "tools/cmake/bin/cmake.exe", "tools/ninja/ninja.exe",
        "tools/llvm-mingw/bin/clang.exe", "tools/python/python.exe",
        "tools/python/capstone/lib/capstone.dll", "tools/python/pefile.py",
        "tools/python/ordlookup/__init__.py", "tools/python/ordlookup/oleaut32.py",
        "tools/python/ordlookup/ws2_32.py", "tools/python/ordlookup/wsock32.py",
    },
}
COMMON_DEPS = {"deps/ffmpeg/include/libavcodec/avcodec.h",
               "deps/ffmpeg/include/libavutil/avutil.h", "deps/sdl3/include/SDL3/SDL.h",
               "deps/vulkan/include/vulkan/vulkan.h"}
NOTICES = {
    "FlatOut2Recomp": "LICENSE",
    "FlatOut2 Portmaster": "external/flatout2-portmaster/LICENSE",
    "Portmaster third-party and NFSU2 attribution": "external/flatout2-portmaster/THIRD_PARTY_NOTICES.md",
    "Vorbis lookup data (header copyright 1994–2007 Xiph.Org; libvorbis 1.2.0 COPYING)":
        "tools/release/licences/vorbis.txt",
    "Mozilla Public License 2.0 (tools/recomp/lift-patches.txt, address map after FlatOut2AILimitAdjuster)":
        "tools/release/licences/MPL-2.0.txt",
    "pcrecomp": "external/pcrecomp/LICENSE",
    "bfstool (MIT option)": "tools/bfstool/LICENSE-MIT",
    "bfstool (Apache-2.0 option)": "tools/bfstool/LICENSE-APACHE",
    "DXVK": "external/dxvk/LICENSE",
    "Dear ImGui": "external/imgui/LICENSE.txt",
    "Pad icons": "tools/recomp/data/pad_icons_src/LICENSE.txt",
}


def git(repo, *args):
    return subprocess.check_output(["git", "-C", str(repo), *args])


def tracked(repo):
    return git(repo, "ls-files", "-z").decode().rstrip("\0").split("\0")


def copy_file(source, dest):
    if source.is_symlink() or not source.is_file():
        raise ValueError(f"expected regular file: {source}")
    dest.parent.mkdir(parents=True, exist_ok=True)
    shutil.copy2(source, dest)


def selected(repo, prefix, out, allowed, extra=()):
    for path in tracked(repo):
        relative = f"{prefix}{path}"
        if not forbidden(relative) and (
            path in extra or any(matches(relative.split("/"), pattern) for pattern in allowed)
        ):
            copy_file(repo / path, out / path)


def patches(source, directory):
    inputs = sorted(directory.glob("*.patch"))
    if not inputs:
        raise ValueError(f"no patches in {directory}")
    for patch in inputs:
        subprocess.run(["patch", "--quiet", "--batch", "--forward", "--fuzz=0",
                        "--no-backup-if-mismatch", "-p1", "-i", str(patch)], cwd=source, check=True)


def sources(kit, work, allowed):
    selected(ROOT, "", kit, allowed)
    for required in ("tools/release/fo2build.py", "tools/recomp/dll_catalog.py"):
        if not (kit / required).is_file():
            raise ValueError(f"{required} is required for a kit")
    for name in ("flatout2-portmaster", "pcrecomp", "imgui", "dxvk"):
        relative = f"external/{name}"
        repo = ROOT / relative
        expected = git(ROOT, "rev-parse", f"HEAD:{relative}")
        if git(repo, "rev-parse", "HEAD") != expected:
            raise ValueError(f"{relative} must be initialized at its pinned checkout")
        # DXVK ships as a binary from the dependency stage.
        if name != "dxvk":
            extra = ("tools/lift/difftest.py",) if name == "pcrecomp" else ()
            selected(repo, f"{relative}/", work / name, allowed, extra)

    tools = ROOT / "tools/recomp"
    portmaster = work / "flatout2-portmaster"
    patches(portmaster, tools / "patches")
    patches(work / "pcrecomp", tools / "patches/pcrecomp")
    for name in ("hooks.txt", "skippable.txt"):
        with (portmaster / "config" / name).open("ab") as output:
            output.write(f"\n# tools/recomp/{name}\n".encode() + (tools / name).read_bytes())

    for name in ("flatout2-portmaster", "pcrecomp", "imgui"):
        for path in (work / name).rglob("*"):
            if not path.is_file():
                continue
            relative = f"external/{name}/{path.relative_to(work / name).as_posix()}"
            if any(matches(relative.split("/"), pattern) for pattern in allowed):
                check_path(relative, allowed)
                copy_file(path, kit / relative)


def dependencies(stage, platform, kit, allowed):
    payload = stage / "payload"
    files = set()
    for path in sorted(payload.rglob("*")):
        if path.is_dir() and not path.is_symlink():
            continue
        relative = path.relative_to(payload).as_posix()
        check_path(relative, allowed)
        if not relative.startswith(("deps/", "tools/bfstool/target/", "tools/cmake/",
                                    "tools/ninja/", "tools/llvm-mingw/", "tools/python/")):
            raise ValueError(f"dependency stage cannot supply project files: {relative}")
        copy_file(path, kit / relative)
        files.add(relative)
    missing = (COMMON_DEPS | PLATFORMS[platform]) - files
    if missing:
        raise ValueError(f"dependency stage is missing: {', '.join(sorted(missing))}")
    unexpected = files.intersection(PLATFORMS["linux-x64" if platform == "win-x64" else "win-x64"])
    if unexpected:
        raise ValueError(f"dependency stage contains files for another platform: {', '.join(sorted(unexpected))}")


def write_notices(kit, stage):
    notices = {name: ROOT / path for name, path in NOTICES.items()}
    if stage:
        upstream = stage / "notices"
        required = ["SDL3", "FFmpeg", "CMake", "Ninja", "Vulkan-Headers", "DejaVu"]
        if (kit / "tools/python").exists():
            required += ["Python", "capstone", "pefile", "llvm-mingw"]
        for name in required:
            notices[name] = upstream / f"{name}.txt"
        notices.update({path.stem: path for path in sorted(upstream.glob("*.txt"))
                        if path not in notices.values()})
    with (kit / "LICENSES.txt").open("w", encoding="utf-8", newline="\n") as output:
        output.write("FlatOut 2 Recomp kit — licence and attribution notices\n"
                     "FlatOut 2 belongs to its rights holders and is not distributed with this kit.\n"
                     "DXVK, pcrecomp and the Portmaster runtime include FlatOut2Recomp patches applied in CI.\n"
                     "The VP3-only FFmpeg libraries are shared and replaceable. Exact source and build "
                     "configuration accompany the release (the kit-<commit> release).\n"
                     "The lift-patch address map credits Chloe's FlatOut2AILimitAdjuster (MPL-2.0):\n"
                     "https://github.com/gaycoderprincess/FlatOut2AILimitAdjuster\n"
                     "tools/recomp/lift-patches.txt is treated as covered by MPL-2.0 and ships in this kit as "
                     "editable text; its source is that file itself, also in the repository's tools/recomp/.\n")
        if not stage:
            output.write("\nLocal dry run: CI dependencies and their distribution notices are absent.\n")
        for name, path in notices.items():
            text = path.read_text(encoding="utf-8")
            if not text.strip():
                raise ValueError(f"empty licence notice: {path}")
            output.write(f"\n===== {name} =====\n\n{text.rstrip()}\n")


def pack(kit, files, archive):
    if archive.suffix == ".zip":
        with zipfile.ZipFile(archive, "w", compression=zipfile.ZIP_DEFLATED) as output:
            for name in files:
                output.write(kit / name, name)
        return
    tar = archive.with_suffix("")
    with tarfile.open(tar, "w") as output:
        for name in files:
            output.add(kit / name, arcname=name, recursive=False)
    subprocess.run(["zstd", "-q", str(tar), "-o", str(archive)], check=True)


def make_kit(platform, out, stage):
    dry_run = stage is None
    out.mkdir(parents=True, exist_ok=True)
    basename = f"fo2-kit-{platform}"
    suffix = ".zip" if platform == "win-x64" else ".tar.zst"
    allowed = patterns()
    with tempfile.TemporaryDirectory(prefix=".kit-", dir=out) as directory:
        work = Path(directory)
        kit = work / "kit"
        sources(kit, work / "source", allowed)
        if stage:
            dependencies(stage, platform, kit, allowed)
        write_notices(kit, stage)
        files = sorted(path.relative_to(kit).as_posix() for path in kit.rglob("*") if path.is_file())
        manifest = {
            "kit_version": 1,
            "git_commit": git(ROOT, "rev-parse", "HEAD").decode().strip(),
            "platform": platform,
            "dry_run": dry_run,
            "files": {},
        }
        for name in files:
            check_path(name, allowed)
            with (kit / name).open("rb") as stream:
                manifest["files"][name] = hashlib.file_digest(stream, "sha256").hexdigest()
        manifest_path = kit / "manifest.json"
        manifest_path.write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
        archive = work / (basename + suffix)
        pack(kit, sorted([*files, "manifest.json"]), archive)
        print("\n".join(check_archive(archive)))
        shutil.copyfile(manifest_path, out / (basename + "-manifest.json"))
        shutil.copyfile(kit / "LICENSES.txt", out / (basename + "-LICENSES.txt"))
        archive.replace(out / archive.name)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("platform", choices=PLATFORMS)
    parser.add_argument("--out", type=Path, required=True)
    mode = parser.add_mutually_exclusive_group(required=True)
    mode.add_argument("--dry-run", action="store_true", help="offline source-only kit")
    mode.add_argument("--stage", type=Path, help="directory with prepared payload/ and notices/")
    args = parser.parse_args()
    try:
        make_kit(args.platform, args.out.resolve(), args.stage.resolve() if args.stage else None)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        parser.exit(1, f"{error}\n")


if __name__ == "__main__":
    main()
