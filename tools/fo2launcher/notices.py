#!/usr/bin/env python3
"""Generate or check the launcher notices using locked Linux and MSVC target trees."""

import argparse
import hashlib
import json
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
OUT = HERE / "NOTICES-crates.md"
UPSTREAM = HERE / "app/src/upstream-licenses.json"
TARGETS = {"Linux": "x86_64-unknown-linux-gnu", "Windows": "x86_64-pc-windows-msvc"}
ALLOWED = {
    "MIT", "Apache-2.0", "BSD-2-Clause", "BSD-3-Clause", "Zlib", "Unicode-3.0",
    "ISC", "CC0-1.0", "MPL-2.0",
}
LICENSE_PREFIXES = ("LICENSE", "LICENCE", "COPYING", "COPYRIGHT", "NOTICE", "UNLICENSE")


def allowed_branch(expression):
    """Evaluate parenthesized SPDX expressions (including Cargo's historical '/' for OR)."""
    tokens = iter(re.findall(r"[()]|[^\s()]+", expression.replace("/", " OR ")))
    current = next(tokens, None)

    def consume():
        nonlocal current
        token, current = current, next(tokens, None)
        return token

    def atom():
        term = consume()
        if term == "(":
            choices = either()
            if consume() != ")":
                raise ValueError(f"unclosed SPDX group: {expression!r}")
            return choices
        if term in (None, ")", "AND", "OR", "WITH"):
            raise ValueError(f"expected a licence ID: {expression!r}")
        if current == "WITH":
            consume()
            exception = consume()
            if exception in (None, "(", ")", "AND", "OR", "WITH"):
                raise ValueError(f"expected an SPDX exception ID: {expression!r}")
            term += " WITH " + exception
        return [{term}]

    def both():
        choices = atom()
        while current == "AND":
            consume()
            choices = [left | right for right in atom() for left in choices]
        return choices

    def either():
        choices = both()
        while current == "OR":
            consume()
            choices.extend(both())
        return choices

    choices = either()
    if current is not None:
        raise ValueError(f"unexpected SPDX token: {expression!r}")
    return next((" AND ".join(sorted(choice)) for choice in choices if choice <= ALLOWED), None)


def cargo(*args):
    return subprocess.check_output(["cargo", *args], cwd=HERE, text=True, encoding="utf-8")


def target_packages(target):
    metadata = json.loads(cargo("metadata", "--locked", "--format-version", "1",
                                "--filter-platform", target))
    # Metadata also reports target-conditional packages activated while constructing the
    # workspace graph. Tree filters those edges for the target and dependency kinds in use.
    tree = cargo("tree", "--locked", "--target", target, "--edges", "normal,build,dev",
                 "--prefix", "none", "--format", "{p}", "--charset", "ascii")
    selected = set(re.findall(r"^([\w-]+) v(\S+)(?: |$)", tree, re.MULTILINE))
    packages_by_id = {p["id"]: p for p in metadata["packages"]}
    packages = {(p["name"], p["version"]): p for p in packages_by_id.values()}
    if not selected or not selected <= packages.keys():
        raise ValueError(f"Cargo tree and metadata disagree for {target}: {selected - packages.keys()}")

    # A cross-target tree builds proc macros and build scripts for the current
    # host. Include the build-side closure from filtered metadata too so
    # native MSVC build tools (such as embed-resource's vswhom) are noticed.
    nodes = {node["id"]: node for node in metadata["resolve"]["nodes"]}
    pending = [
        edge["pkg"]
        for key in selected
        for edge in nodes[packages[key]["id"]]["deps"]
        if any(kind["kind"] == "build" for kind in edge["dep_kinds"])
    ]
    seen = set()
    while pending:
        package_id = pending.pop()
        if package_id in seen:
            continue
        seen.add(package_id)
        package = packages_by_id[package_id]
        selected.add((package["name"], package["version"]))
        pending.extend(
            edge["pkg"] for edge in nodes[package_id]["deps"]
            if any(kind["kind"] != "dev" for kind in edge["dep_kinds"])
        )
    return {key: packages[key] for key in selected if packages[key]["source"] is not None}


def license_texts(package, upstream):
    directory = Path(package["manifest_path"]).parent
    names = {path.name for path in directory.iterdir()
             if path.is_file() and path.name.upper().startswith(LICENSE_PREFIXES)}
    if package["license_file"]:
        names.add(package["license_file"])
    if (package["name"], package["version"]) == ("freetype-sys", "0.20.1"):
        names.add("freetype2/docs/FTL.TXT")
    if (package["name"], package["version"]) == ("wayland-protocols-plasma", "0.3.12"):
        names.add("plasma-wayland-protocols/COPYING.LIB")
    if names:
        return [(name, (directory / name).read_text(encoding="utf-8", errors="replace").strip("\n"))
                for name in sorted(names)]
    return upstream.get((package["name"], package["version"]), [])


def render():
    upstream = {(name, version): texts for name, version, texts in
                json.loads(UPSTREAM.read_text(encoding="utf-8"))}
    trees = {name: target_packages(target) for name, target in TARGETS.items()}
    packages = {key: value for tree in trees.values() for key, value in tree.items()}
    digest = hashlib.sha256((HERE / "Cargo.lock").read_text(encoding="utf-8").encode()).hexdigest()
    lines = [
        "# Third-party crates of FlatOut2Recomp Launcher", "",
        "Generated by `tools/fo2launcher/notices.py`. Covers the workspace's normal,",
        "build and dev dependencies selected for x86-64 GNU/Linux or Windows MSVC,",
        "including the build-side closure for native and cross compilation.",
        "Build and test dependencies may not be present in the shipped executables.", "",
        f"Cargo.lock SHA-256: `{digest}`", "",
        "The bundled FreeType fallback is available under the FreeType licence (FTL),",
        "selected here. The KDE Wayland protocol XML is LGPL-2.1-or-later. The",
        "Wayland `blur.xml` authors: © 2015 Martin Gräßlin and Marco Martin. The",
        "Wayland scanner reads the XML at build time to generate client request",
        "and interface definitions for the KDE blur protocol; the XML itself is",
        "not embedded as a resource. See the entries below for source and terms.", "",
        "Windows uses Microsoft's static CRT, subject to the applicable Microsoft",
        "toolchain terms. See [Microsoft's distribution documentation]"
        "(https://learn.microsoft.com/en-us/cpp/windows/redistributing-visual-cpp-files)",
        "and `SPIKE.md` for the status of the redistribution review.", "",
    ]
    problems = []
    texts = {}
    for (name, version), package in sorted(packages.items()):
        label = f"{name} {version}"
        expression = package["license"]
        branch = allowed_branch(expression) if expression else None
        if not branch:
            problems.append(f"{label}: outside the allowed set: {expression!r}")
        files = license_texts(package, upstream)
        if not files:
            problems.append(f"{label}: no licence text in the crate or pinned upstream notices")
        platforms = ", ".join(platform for platform, tree in trees.items() if (name, version) in tree)
        lines += [
            f"## {label}", "",
            f"Source: [published crate](https://crates.io/crates/{name}/{version}); targets: {platforms}.",
            f"Declared licence: `{expression}`. Allowed branch: `{branch}`.", "",
        ]
        for filename, body in files:
            text_number = texts.setdefault(body, len(texts) + 1)
            lines.append(f"- `{filename}` ([text {text_number}](#licence-text-{text_number}))")
        lines.append("")

    for body, index in texts.items():
        # A longer fence also handles notices that are Markdown containing code fences.
        fence = "`" * max(3, 1 + max(map(len, re.findall(r"`+", body)), default=0))
        lines += [f"### Licence text {index}", "", f"{fence}text",
                  "\n".join(line.rstrip() for line in body.split("\n")), fence, ""]
    # The Linux AppImage embeds the type-2 runtime; its notices (and the libfuse LGPL source statement) ship in every
    # copy of this file so that each artifact carries them. Written by tools/release/appimage (see NOTES-L4).
    runtime = (HERE.parent / "release" / "appimage" / "runtime-notices.md").read_text(encoding="utf-8")
    lines += ["# The AppImage runtime (Linux AppImage only)", "", runtime.rstrip("\n"), ""]
    return "\n".join(lines), problems, len(packages)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true", help="fail if the checked-in notices are stale")
    args = parser.parse_args()
    try:
        text, problems, count = render()
        if problems:
            sys.exit("notices: " + "\nnotices: ".join(problems))
        if args.check:
            if not OUT.exists() or OUT.read_text(encoding="utf-8") != text:
                sys.exit("notices: regenerate NOTICES-crates.md with notices.py")
        else:
            OUT.write_text(text, encoding="utf-8", newline="\n")
        print(f"notices: {count} registry crate versions")
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(f"notices: {error}")


if __name__ == "__main__":
    main()
