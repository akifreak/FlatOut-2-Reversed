#!/usr/bin/env python3
"""Inventory the source and prepared PEs and group every changed file byte."""

import argparse
from collections import Counter
import hashlib
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
from common import MAIN, REF, sha256, write_json

import pefile


def portable(value):
    if isinstance(value, bytes):
        return value.hex()
    if isinstance(value, dict):
        return {key: portable(item) for key, item in value.items()}
    if isinstance(value, (tuple, list)):
        return [portable(item) for item in value]
    return value


def relocations(pe):
    return [
        {"header": block.struct.dump_dict(),
         "types": dict(Counter(entry.type for entry in block.entries)),
         "entries": [{"rva": entry.rva, "type": entry.type, "structure": entry.struct.dump_dict()}
                     for entry in block.entries]}
        for block in getattr(pe, "DIRECTORY_ENTRY_BASERELOC", [])
    ]


def metadata(path, pe):
    mapped = pe.get_memory_mapped_image()
    return portable({
        "sha256": sha256(path),
        "mapped_sha256": hashlib.sha256(mapped).hexdigest(),
        "mapped_size": len(mapped),
        "headers": [header.dump_dict() for header in (pe.DOS_HEADER, pe.NT_HEADERS, pe.FILE_HEADER, pe.OPTIONAL_HEADER)],
        "directories": [d.dump_dict() for d in pe.OPTIONAL_HEADER.DATA_DIRECTORY],
        "sections": [section.dump_dict() for section in pe.sections],
        "iat": [{"dll": module.dll, "descriptor": module.struct.dump_dict(),
                 "imports": [{"name": i.name, "ordinal": i.ordinal, "hint": i.hint, "address": i.address,
                              "thunk_rva": i.thunk_rva, "thunk_offset": i.thunk_offset,
                              "bound": i.bound, "import_by_ordinal": i.import_by_ordinal}
                             for i in module.imports]}
                for module in getattr(pe, "DIRECTORY_ENTRY_IMPORT", [])],
        "exports": [{"name": entry.name, "ordinal": entry.ordinal, "rva": entry.address,
                     "forwarder": entry.forwarder}
                    for entry in getattr(getattr(pe, "DIRECTORY_ENTRY_EXPORT", None), "symbols", [])],
        "relocations": relocations(pe),
    })


def changed_bytes(original, prepared, pe):
    groups = {}
    for block in getattr(pe, "DIRECTORY_ENTRY_BASERELOC", []):
        for entry in block.entries:
            if entry.type != pefile.RELOCATION_TYPE["IMAGE_REL_BASED_HIGHLOW"]:
                continue
            start = pe.get_offset_from_rva(entry.rva)
            for offset in range(start, start + 4):
                groups[offset] = ("relocated_dword", start, entry.rva)
    headers = [pe.DOS_HEADER, pe.NT_HEADERS, pe.FILE_HEADER, pe.OPTIONAL_HEADER,
               *pe.OPTIONAL_HEADER.DATA_DIRECTORY, *pe.sections]
    for header in headers:
        fields = {}
        for field in header.dump_dict():
            if field != "Structure":
                start = header.get_field_absolute_offset(field)
                fields.setdefault(start, []).append(field)
        starts = sorted(fields)
        for start, end in zip(starts, starts[1:] + [header.get_file_offset() + header.sizeof()]):
            for offset in range(start, end):
                groups.setdefault(offset, ("header_field", start, header.name, *fields[start]))

    changes = {}
    for offset in range(max(len(original), len(prepared))):
        old, new = original[offset:offset + 1], prepared[offset:offset + 1]
        if old != new:
            key = groups.get(offset, ("other", offset))
            changes.setdefault(key, []).append([offset, old.hex(), new.hex()])
    return [{"group": key, "bytes": changes[key]} for key in sorted(changes)]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--game", type=Path, default=MAIN / "assets/FlatOut2")
    parser.add_argument("--ref", type=Path, default=REF)
    args = parser.parse_args()
    if not args.ref.resolve().is_relative_to(Path("/tmp/opencode")):
        parser.error("output must be inside /tmp/opencode")
    dll = args.game / "d3dx9_30.dll"
    relocated = args.ref / "dll-prepare-module" / dll.name
    result = args.ref / "pe-experiment"
    result.mkdir()
    for label, path in (("exe", args.game / "FlatOut2.exe"), ("dll-original", dll), ("dll-relocated", relocated)):
        with pefile.PE(str(path)) as pe:
            info = metadata(path, pe)
            write_json(result / f"{label}.json", info)
            print(f"{label}: {info['sha256']} mapped {info['mapped_sha256']}", flush=True)
    with pefile.PE(str(dll)) as pe:
        changes = changed_bytes(dll.read_bytes(), relocated.read_bytes(), pe)
    write_json(result / "dll-changes.json", changes)
    counts = Counter()
    for group in changes:
        counts[group["group"][0]] += len(group["bytes"])
    print(f"dll-changes: {sum(counts.values())} differing bytes {dict(counts)}", flush=True)


if __name__ == "__main__":
    main()
