#!/usr/bin/env python3
"""List a release archive and validate its paths, file types and manifest."""

import argparse
from fnmatch import fnmatchcase
import hashlib
import json
from pathlib import Path
import re
import stat
import subprocess
import tarfile
import zipfile


PAD_ICONS = "tools/recomp/data/fo2recomp/fo2recomp.bfs"
PAD_SHA256 = "5faf69fe15d5292a7c26d910705c88556e3eff20e3f1e2216695ac065c2d8206"
FORBIDDEN_PARTS = {
    "build", "assets", "flatout-2-decomp", "ghidra", "flatout2.exe", "d3dx9_30.dll",
    "nfs_lw.h", "fo2_lift_patches.h", "fo2_exe_profile.h", "fo2_text_tables.h",
    "catalog.json", "catalog_reachable.json", "functions.tsv",
}
GENERATED_NAME = re.compile(r"(?:.*_)?recomp_(?:\d+|dispatch|imports|funcs|variant)\.[ch]")
GENERATED_MARKERS = (b"/* AUTO-GENERATED from ", b"/* AUTO-GENERATED. DO NOT EDIT.",
                     b"/* AUTO-GENERATED: IAT slot")
RESERVED = re.compile(r"(?:con|prn|aux|nul|com[1-9¹²³]|lpt[1-9¹²³])(?:\..*)?", re.I)


def patterns():
    return [tuple(line.split("/")) for line in
            Path(__file__).with_name("allowlist.txt").read_text().splitlines()
            if line and not line.startswith("#")]


def matches(parts, pattern):
    if not pattern:
        return not parts
    head, *rest = pattern
    if head == "**":
        return any(matches(parts[index:], rest) for index in range(len(parts) + 1))
    return bool(parts and fnmatchcase(parts[0], head) and matches(parts[1:], rest))


def forbidden(path):
    parts = path.split("/")
    lower = [part.casefold() for part in parts]
    return (any(part in FORBIDDEN_PARTS for part in lower)
            or GENERATED_NAME.fullmatch(lower[-1])
            or (lower[-1].endswith(".bfs") and path != PAD_ICONS))


def check_path(path, allowed):
    parts = path.split("/")
    if any(not part or part in {".", ".."} or part.endswith((".", " "))
           or RESERVED.fullmatch(part) for part in parts) or any(
               ord(char) < 32 or ord(char) == 127 or char in '\\:<>|?*"' for char in path):
        raise ValueError(f"unsafe archive path: {path!r}")
    if forbidden(path) or not any(matches(parts, pattern) for pattern in allowed):
        raise ValueError(f"off-allowlist: {path!r}")


def read_member(name, stream):
    first = stream.read(8192)
    if name.lower().endswith((".c", ".h")) and first.lstrip().startswith(GENERATED_MARKERS):
        raise ValueError(f"generated lift source: {name!r}")
    digest = hashlib.sha256(first)
    for block in iter(lambda: stream.read(1024 * 1024), b""):
        digest.update(block)
    value = digest.hexdigest()
    if name == PAD_ICONS and value != PAD_SHA256:
        raise ValueError("pad-icons BFS does not match the checked-in CC0 archive")
    return value


def archive_members(path):
    if path.suffix == ".zip":
        with zipfile.ZipFile(path) as archive:
            for entry in archive.infolist():
                mode = stat.S_IFMT(entry.external_attr >> 16)
                if (entry.is_dir() or mode not in (0, stat.S_IFREG)
                        or entry.external_attr & 0x10 or entry.orig_filename != entry.filename):
                    raise ValueError(f"non-regular ZIP entry: {entry.orig_filename!r}")
                with archive.open(entry) as stream:
                    yield entry.filename, stream
    elif path.name.endswith(".tar.zst"):
        with subprocess.Popen(["zstd", "-qdc", "--", str(path)], stdout=subprocess.PIPE) as zstd:
            try:
                with tarfile.open(fileobj=zstd.stdout, mode="r|") as archive:
                    for entry in archive:
                        if not entry.isreg() or entry.issparse():
                            raise ValueError(f"non-regular tar entry: {entry.name!r}")
                        with archive.extractfile(entry) as stream:
                            yield entry.name, stream
                # Read to EOF to validate the zstd stream even after the tar end marker.
                for _ in iter(lambda: zstd.stdout.read(1024 * 1024), b""):
                    pass
                if zstd.wait():
                    raise ValueError("zstd decompression failed")
            finally:
                if zstd.poll() is None:
                    zstd.kill()
    else:
        raise ValueError("expected .zip or .tar.zst")


def check_archive(path):
    allowed = patterns()
    files = {}
    seen = set()
    prefixes = {}
    manifest = None
    with_members = archive_members(path)
    try:
        for name, stream in with_members:
            check_path(name, allowed)
            folded = name.casefold()
            if folded in seen:
                raise ValueError(f"duplicate archive path: {name!r}")
            seen.add(folded)
            parts = name.split("/")
            for index in range(1, len(parts)):
                prefix = "/".join(parts[:index])
                if prefixes.setdefault(prefix.casefold(), prefix) != prefix:
                    raise ValueError(f"inconsistent directory case: {name!r}")
            if name == "manifest.json":
                data = stream.read(16 * 1024 * 1024 + 1)
                if len(data) > 16 * 1024 * 1024:
                    raise ValueError("manifest is too large")
                manifest = json.loads(data)
            else:
                files[name] = read_member(name, stream)
    finally:
        with_members.close()
    if seen.intersection(prefixes):
        raise ValueError("a path is both a file and a directory")
    if (not isinstance(manifest, dict) or manifest.get("files") != files
            or type(manifest.get("kit_version")) is not int or manifest["kit_version"] != 1
            or not re.fullmatch(r"[a-f0-9]{40}", str(manifest.get("git_commit")))
            or manifest.get("platform") not in {"linux-x64", "win-x64"}
            or type(manifest.get("dry_run")) is not bool):
        raise ValueError("invalid manifest or manifest does not match archive files")
    return sorted(["manifest.json", *files])


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("archive", type=Path)
    args = parser.parse_args()
    try:
        print("\n".join(check_archive(args.archive)))
    except (OSError, ValueError, tarfile.TarError, zipfile.BadZipFile, RuntimeError) as error:
        parser.exit(1, f"{args.archive}: {error}\n")


if __name__ == "__main__":
    main()
