"""Prepare the patched runtime shared by the Linux and Windows host builds."""

import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


TREES = ("runtime", "third_party")


def patch_program():
    """GNU patch, preferring the one that ships with Git for Windows.

    On Windows an older patch can come first in PATH (Strawberry Perl's 2.5.9
    asserts on these patches), while Git Bash, which the Windows build uses,
    has a current GNU patch next to git. FO2_PATCH overrides the choice."""
    if os.environ.get("FO2_PATCH"):
        return os.environ["FO2_PATCH"]
    if sys.platform == "win32" and (git := shutil.which("git")):
        for root in Path(git).resolve().parents:
            candidate = root / "usr/bin/patch.exe"
            if candidate.is_file():
                return str(candidate)
    return shutil.which("patch")


def fingerprint(port, patches):
    digest = hashlib.sha256()
    for tree in TREES:
        folder = port / tree
        if not folder.is_dir():
            raise SystemExit(f"Missing {folder}. Initialize the flatout2-portmaster submodule first.")
        for path in sorted(folder.rglob("*")):
            if path.is_file():
                digest.update(path.relative_to(port).as_posix().encode() + b"\0")
                digest.update(hashlib.sha256(path.read_bytes()).digest())
    for path in patches:
        digest.update(path.name.encode() + b"\0")
        digest.update(hashlib.sha256(path.read_bytes()).digest())
    return digest.hexdigest()


def prepare(port, patch_dir, out):
    # Read only the runtime patches. The nested pcrecomp patches belong to lift.sh.
    patches = sorted(patch_dir.glob("*.patch"))
    if not patches:
        raise SystemExit(f"No runtime patches in {patch_dir}")
    key = fingerprint(port, patches)
    stamp = out / ".patched"
    if (stamp.is_file() and stamp.read_bytes() == key.encode()
            and all((out / tree).is_dir() for tree in TREES)):
        return

    program = patch_program()
    if not program:
        raise SystemExit("GNU patch is required to prepare the runtime")
    out.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out.parent) as tmp:
        stage = Path(tmp) / "src"
        for tree in TREES:
            shutil.copytree(port / tree, stage / tree)
        for patch in patches:
            result = subprocess.run([program, "-s", "--batch", "--forward", "-p1",
                                     "-i", str(patch.resolve())], cwd=stage)
            if result.returncode:
                raise SystemExit(f"Failed to apply {patch.name}")

        # A patch can change one header or restore an older upstream version.
        # Keep timestamps for identical files and mark all changed files new.
        for path in stage.rglob("*"):
            if not path.is_file():
                continue
            previous = out / path.relative_to(stage)
            if previous.is_file() and path.read_bytes() == previous.read_bytes():
                shutil.copystat(previous, path)
            else:
                path.touch()
        (stage / ".patched").write_text(key, encoding="ascii")

        previous = Path(tmp) / "previous"
        if out.exists():
            out.rename(previous)
        try:
            stage.rename(out)
        except OSError:
            if previous.exists():
                previous.rename(out)
            raise


if __name__ == "__main__":
    prepare(*(Path(arg) for arg in sys.argv[1:]))
