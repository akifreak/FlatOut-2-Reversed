"""Prepare the guest units that share a translation unit with a C replacement."""

from pathlib import Path
import re
import sys
import tempfile


def stage_units(gen, cache, staging, symbols):
    # Linker --wrap only redirects undefined references. Drop the definitions
    # before optimization so even inlined calls cannot bypass the adapter.
    pattern = re.compile(rb"^void (sub_[0-9A-F]{8})\(void\) \{\r?\n", re.MULTILINE)
    missing = set(symbols)
    stale = set(cache.glob("recomp_[0-9]*.c"))
    for path in gen.glob("recomp_[0-9]*.c"):
        data = path.read_bytes()
        copy = cache / path.name
        parts = []
        start = 0
        for match in pattern.finditer(data):
            name = match[1]
            if name not in symbols:
                continue
            if name not in missing:
                raise SystemExit(f"Duplicate adapter target {name!r} in {path}")
            missing.remove(name)
            parts.append(data[start:match.start()])
            # Generated functions always have an unindented closing brace.
            start = data.index(b"\n}", match.end() - 1) + 2
        if not parts:
            continue
        stale.discard(copy)
        parts.append(data[start:])
        result = b"".join(parts)
        if not copy.exists() or copy.read_bytes() != result:
            (staging / path.name).write_bytes(result)
    if missing:
        raise SystemExit(f"Missing adapter targets in lift: {sorted(missing)}")
    return stale


def prepare(gen, objects, symbols):
    cache = objects / "readable"
    cache.mkdir(exist_ok=True)
    # Validate all units before changing any compiler inputs. Stage on the
    # same filesystem so each replacement is atomic even on Windows.
    with tempfile.TemporaryDirectory(dir=cache) as work:
        staging = Path(work)
        stale = stage_units(gen, cache, staging, symbols)
        for source in staging.iterdir():
            # A previous object can have a newer timestamp than its new input.
            (objects / source.with_suffix(".o").name).unlink(missing_ok=True)
            source.replace(cache / source.name)
        for copy in stale:
            # The last adapter moved, was disabled or the entire unit disappeared.
            (objects / copy.with_suffix(".o").name).unlink(missing_ok=True)
            copy.unlink()


if __name__ == "__main__":
    prepare(Path(sys.argv[1]), Path(sys.argv[2]), {s.encode() for s in sys.argv[3:]})
