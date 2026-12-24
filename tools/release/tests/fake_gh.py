#!/usr/bin/env python3
"""A fake `gh` for tools/release/tests/test_promote_workflow.py: the few commands the release workflows use, on a small
GitHub model kept in the JSON file $FAKE_GH_STATE. Every call is appended to $FAKE_GH_LOG (one line, the arguments).
Nothing here touches a network.

State: {"releases": [...], "tags": {name: {"type", "sha"}}, "tag_objects": {sha: {"object": {...}, "message": ...}},
"next_id", "clock", "latest", "fail": [substrings], "corrupt": [tags whose first uploaded asset is altered], "heads": {branch: commit}, "hooks": [a third party adds a Git tag after N matching calls], "malformed": ["releases", "releases-shape", "refs"] (answers that are cut off or of the wrong shape), "runs": [...], "jobs": {run id: [...]}}.
A release: id, tag_name, draft, prerelease, target_commitish, published_at, assets [{id, name, data(b64)}].
`fail`: every call whose argument line contains one of these substrings fails with HTTP 500 (a `delete:<tag>` entry
makes `gh release delete <tag>` fail), so a test can say "the API broke here"."""

import base64
import json
import os
import subprocess
import sys

STATE = os.environ["FAKE_GH_STATE"]
LOG = os.environ["FAKE_GH_LOG"]


def load():
    with open(STATE) as f:
        return json.load(f)


def save(state):
    tmp = STATE + ".tmp"
    with open(tmp, "w") as f:
        json.dump(state, f)
    os.replace(tmp, STATE)


def die(code, message, body=None, stdout=None):
    if body is not None:
        print(json.dumps(body))
    sys.stderr.write(f"gh: {message}\n")
    sys.exit(code)


def not_found():
    die(1, "Not Found (HTTP 404)", {"message": "Not Found"})


def now(state):
    state["clock"] = state.get("clock", 0) + 1
    t = state["clock"]
    return f"2026-12-24T12:{t // 60 % 60:02d}:{t % 60:02d}Z"


def public(rel):
    return {k: v for k, v in rel.items() if k != "assets"} | {
        "assets": [{"id": a["id"], "name": a["name"], "size": len(base64.b64decode(a["data"]))} for a in rel["assets"]]}


def create_tag(state, rel):
    if rel["tag_name"] not in state["tags"]:
        state["tags"][rel["tag_name"]] = {"type": "commit", "sha": rel["target_commitish"]}


def emit(value, args, wrap_pages):
    if wrap_pages and "--slurp" in args:
        value = [value]
    text = json.dumps(value)
    if "--jq" in args:
        out = subprocess.run(["jq", "-r", args[args.index("--jq") + 1]], input=text, capture_output=True, text=True)
        sys.stdout.write(out.stdout)
        sys.stderr.write(out.stderr)
        sys.exit(out.returncode)
    print(text)


def api(state, args):
    method, fields, path = "GET", {}, None
    i = 0
    while i < len(args):
        a = args[i]
        if a in ("-X", "--method"):
            method = args[i + 1]
            i += 2
        elif a in ("-F", "-f", "--field", "--raw-field"):
            k, _, v = args[i + 1].partition("=")
            fields[k] = {"true": True, "false": False}.get(v, v) if a in ("-F", "--field") else v
            i += 2
        elif a in ("-H", "--jq"):
            i += 2
        elif a.startswith("-"):
            i += 1
        else:
            path = a
            i += 1
    path = path.split("?")[0]
    parts = path.split("/")
    assert parts[0] == "repos", path
    rest = "/".join(parts[3:])
    wrap = "--paginate" in args
    if method == "PATCH" and rest.startswith("releases/"):
        rid = int(rest.split("/")[1])
        rel = next((r for r in state["releases"] if r["id"] == rid), None)
        if rel is None:
            not_found()
        was_draft = rel["draft"]
        for key in ("draft", "prerelease"):
            if key in fields:
                rel[key] = fields[key]
        if was_draft and not rel["draft"]:
            create_tag(state, rel)
            rel["published_at"] = now(state)
        if fields.get("make_latest") == "true" and not rel["draft"] and not rel["prerelease"]:
            state["latest"] = rel["tag_name"]
        save(state)
        print(json.dumps(public(rel)))
        return
    assert method == "GET", method
    if rest == "releases" and "releases" in state.get("malformed", []):
        print('[[{"id": 1, "tag_name": "kit-')   # a page cut off in the middle
    elif rest == "releases" and "releases-shape" in state.get("malformed", []):
        print(json.dumps([[{"id": 1}]]))   # well-formed JSON, but not a release
    elif rest.startswith("git/matching-refs/") and "refs" in state.get("malformed", []):
        print('{"message": "not a list"}')
    elif rest == "releases":
        emit([public(r) for r in state["releases"]], args, wrap)
    elif rest == "releases/latest":
        rel = next((r for r in state["releases"] if r["tag_name"] == state.get("latest") and not r["draft"]), None)
        if rel is None:
            not_found()
        print(json.dumps(public(rel)))
    elif rest.startswith("releases/tags/"):
        tag = rest[len("releases/tags/"):]
        rel = next((r for r in state["releases"] if r["tag_name"] == tag and not r["draft"]), None)
        if rel is None:
            not_found()
        emit(public(rel), args, False)
    elif rest.startswith("releases/assets/"):
        aid = int(rest.rsplit("/", 1)[1])
        for r in state["releases"]:
            for a in r["assets"]:
                if a["id"] == aid:
                    sys.stdout.buffer.write(base64.b64decode(a["data"]))
                    return
        not_found()
    elif rest.startswith("releases/"):
        rid = int(rest.split("/")[1])
        rel = next((r for r in state["releases"] if r["id"] == rid), None)
        if rel is None:
            not_found()
        emit(public(rel), args, False)
    elif rest.startswith("git/ref/tags/"):
        name = rest[len("git/ref/tags/"):]
        if name not in state["tags"]:
            not_found()
        emit({"ref": f"refs/tags/{name}", "object": state["tags"][name]}, args, False)
    elif rest.startswith("git/ref/heads/"):
        name = rest[len("git/ref/heads/"):]
        if name not in state.get("heads", {}):
            not_found()
        emit({"ref": f"refs/heads/{name}", "object": {"type": "commit", "sha": state["heads"][name]}}, args, False)
    elif rest.startswith("git/tags/"):
        obj = state["tag_objects"].get(rest[len("git/tags/"):])
        if obj is None:
            not_found()
        emit(obj, args, False)
    elif rest.startswith("git/matching-refs/tags/"):
        prefix = rest[len("git/matching-refs/tags/"):]
        emit([{"ref": f"refs/tags/{n}", "object": o} for n, o in sorted(state["tags"].items()) if n.startswith(prefix)],
             args, wrap)
    elif rest.startswith("actions/workflows/release.yml/runs"):
        emit({"workflow_runs": state.get("runs", [])}, args, False)
    elif rest.startswith("actions/runs/") and rest.endswith("/jobs"):
        emit({"jobs": state.get("jobs", {}).get(rest.split("/")[2], [])}, args, False)
    else:
        die(1, f"unsupported request {path} (HTTP 501)", {"message": "unsupported"})


def release(state, args):
    sub, rest = args[0], args[1:]
    if sub == "create":
        positional, opts, i = [], {}, 0
        while i < len(rest):
            a = rest[i]
            if a in ("--target", "--title", "--notes"):
                opts[a] = rest[i + 1]
                i += 2
            elif a.startswith("--latest"):
                opts["--latest"] = a != "--latest=false"
                i += 1
            elif a.startswith("--"):
                opts[a] = True
                i += 1
            else:
                positional.append(a)
                i += 1
        tag, files = positional[0], positional[1:]
        if any(r["tag_name"] == tag for r in state["releases"]):
            die(1, f"Validation Failed: tag_name already exists (HTTP 422)", {"message": "Validation Failed"})
        if "--verify-tag" in opts and tag not in state["tags"]:
            die(1, "tag does not exist (HTTP 422)", {"message": "Validation Failed"})
        state["next_id"] = state.get("next_id", 1000) + 1
        rel = {"id": state["next_id"], "tag_name": tag, "draft": bool(opts.get("--draft")),
               "prerelease": bool(opts.get("--prerelease")), "target_commitish": opts.get("--target", "main"),
               "published_at": None, "body": opts.get("--notes", ""), "name": opts.get("--title", tag), "assets": []}
        for name in files:
            state["next_id"] += 1
            with open(name, "rb") as f:
                data = f.read()
            if tag in state.get("corrupt", []) and not rel["assets"]:
                data = bytes([data[0] ^ 1]) + data[1:]   # the upload "went wrong": the first asset differs
            rel["assets"].append({"id": state["next_id"], "name": os.path.basename(name),
                                  "data": base64.b64encode(data).decode()})
        if not rel["draft"]:
            create_tag(state, rel)
            rel["published_at"] = now(state)
            if opts.get("--latest") is True:
                state["latest"] = tag
        state["releases"].append(rel)
        save(state)
    elif sub == "upload":
        tag = rest[0]
        rel = next((r for r in state["releases"] if r["tag_name"] == tag), None)
        if rel is None:
            die(1, "release not found", None)
        for name in [a for a in rest[1:] if not a.startswith("--")]:
            base = os.path.basename(name)
            if any(a["name"] == base for a in rel["assets"]) and "--clobber" not in rest:
                die(1, f"Validation Failed: asset under the same name already exists: {base} (HTTP 422)", None)
            state["next_id"] = state.get("next_id", 1000) + 1
            with open(name, "rb") as f:
                data = f.read()
            rel["assets"].append({"id": state["next_id"], "name": base, "data": base64.b64encode(data).decode()})
        save(state)
    elif sub == "delete":
        tag = rest[0]
        rel = next((r for r in state["releases"] if r["tag_name"] == tag), None)
        if rel is None:
            die(1, "release not found", None)
        state["releases"].remove(rel)
        if "--cleanup-tag" in rest:
            state["tags"].pop(tag, None)
        save(state)
    elif sub == "download":
        tag, dest = rest[0], rest[rest.index("--dir") + 1]
        rel = next((r for r in state["releases"] if r["tag_name"] == tag), None)
        if rel is None:
            die(1, "release not found", None)
        for a in rel["assets"]:
            with open(os.path.join(dest, a["name"]), "wb") as f:
                f.write(base64.b64decode(a["data"]))
    else:
        die(1, f"unsupported gh release {sub}", None)


def main():
    args = sys.argv[1:]
    line = " ".join(args)
    with open(LOG, "a") as f:
        f.write(line + "\n")
    state = load()
    for hook in state.get("hooks", []):   # {"match", "after", "add_tag": [name, commit], "seen"}: a change by a third party
        if hook["match"] in line:
            hook["seen"] = hook.get("seen", 0) + 1
            if hook["seen"] > hook["after"]:
                if "add_tag" in hook:
                    state["tags"][hook["add_tag"][0]] = {"type": "commit", "sha": hook["add_tag"][1]}
                if "delete_release" in hook:
                    state["releases"] = [r for r in state["releases"] if r["tag_name"] != hook["delete_release"]]
    save(state)
    for needle in state.get("fail", []):
        if needle.startswith("delete:"):
            if args[:2] == ["release", "delete"] and args[2] == needle[7:]:
                die(1, "HTTP 500", {"message": "boom"})
        elif needle in line:
            die(1, "Server Error (HTTP 500)", {"message": "Server Error"})
    if args[0] == "api":
        api(state, args[1:])
    elif args[0] == "release":
        release(state, args[1:])
    elif args[:2] == ["auth", "status"]:
        sys.exit(0 if "no-auth" not in state.get("malformed", []) else 1)
    else:
        die(1, f"unsupported gh command {args[0]}", None)


if __name__ == "__main__":
    main()
