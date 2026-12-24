#!/usr/bin/env bash
# Helpers that release.yml's publish job and promote.yml's jobs share. Sourced, never run. They need `gh`, `jq` and
# GH_REPO (owner/name) in the environment. The workflow rehearsal (tools/release/tests/test_promote_workflow.py) runs the
# same code against a fake `gh`.
#
# The rule behind all of them: an API error or an answer that does not look right is NEVER taken as "absent". A function
# either returns a clear answer or fails (return 1), and the caller stops red without creating or deleting anything.

# rl_api <gh api arguments...>: prints the body. Returns 0 on success, 4 for a genuine 404 ("Not Found" in both the
# error text and the body), 1 for anything else (the error text goes to stderr).
rl_api() {
    local err out rc
    err=$(mktemp) || return 1
    rc=0
    out=$(gh api "$@" 2> "$err") || rc=$?
    if ((rc == 0)); then
        printf '%s\n' "$out"
        rm -f -- "$err"
        return 0
    fi
    if grep -q 'HTTP 404' "$err" && [[ $(jq -r '.message // empty' <<< "$out" 2> /dev/null) == "Not Found" ]]; then
        rm -f -- "$err"
        return 4
    fi
    cat -- "$err" >&2
    rm -f -- "$err"
    return 1
}

# rl_releases: every release of the repository, drafts included, as one flat JSON array. Fails on an API error, on a
# page that is not an array of release objects, and prints nothing then.
rl_releases() {
    local pages
    pages=$(gh api --paginate --slurp "repos/$GH_REPO/releases?per_page=100") || return 1
    jq -ce 'if type == "array" and all(.[]; type == "array")
               and all(.[][]; type == "object" and (.tag_name | type == "string") and (.id | type == "number")
                                and (.draft | type == "boolean") and (.prerelease | type == "boolean"))
            then (add // []) else error("malformed release pages") end' <<< "$pages"
}

# rl_release_state <releases json> <tag>: absent | draft | published | multiple
rl_release_state() {
    jq -r --arg t "$2" '[.[] | select(.tag_name == $t)]
        | if length == 0 then "absent" elif length > 1 then "multiple"
          elif .[0].draft then "draft" else "published" end' <<< "$1"
}

# rl_release_id <releases json> <tag> <true|false>: the id of the one release with this tag and draft flag.
rl_release_id() {
    local id
    id=$(jq -r --arg t "$2" --argjson d "$3" '[.[] | select(.tag_name == $t and .draft == $d)]
        | if length == 1 then .[0].id else empty end' <<< "$1")
    [[ $id =~ ^[0-9]+$ ]] || return 1
    printf '%s\n' "$id"
}

# rl_tag_commit <tag>: prints "absent" or the 40-hex commit the Git tag dereferences to (an annotated tag is followed
# once). Fails when the lookup or the answer is in doubt.
rl_tag_commit() {
    local ref rc type sha obj
    rc=0
    ref=$(rl_api "repos/$GH_REPO/git/ref/tags/$1") || rc=$?
    if ((rc == 4)); then
        echo absent
        return 0
    fi
    ((rc == 0)) || return 1
    type=$(jq -r '.object.type' <<< "$ref") sha=$(jq -r '.object.sha' <<< "$ref")
    if [[ $type == tag ]]; then
        [[ $sha =~ ^[0-9a-f]{40}$ ]] || return 1
        obj=$(rl_api "repos/$GH_REPO/git/tags/$sha") || return 1
        type=$(jq -r '.object.type' <<< "$obj") sha=$(jq -r '.object.sha' <<< "$obj")
    fi
    [[ $type == commit && $sha =~ ^[0-9a-f]{40}$ ]] || return 1
    printf '%s\n' "$sha"
}

# rl_download_asset <asset id> <destination file>
rl_download_asset() {
    gh api -H 'Accept: application/octet-stream' "repos/$GH_REPO/releases/assets/$1" > "$2"
}

# rl_fetch_assets <release json> <destination dir> <expected name>...: the release's asset names are exactly the expected
# ones (each once, plain names); every asset is downloaded by id into the new directory.
rl_fetch_assets() {
    local release=$1 dest=$2 aid name got want
    shift 2
    got=$(jq -r '.assets[].name' <<< "$release" | LC_ALL=C sort)
    want=$(printf '%s\n' "$@" | LC_ALL=C sort)
    [[ $got == "$want" ]] || { echo "the release's assets are not exactly the expected $# files" >&2; return 1; }
    mkdir -- "$dest" || return 1
    while IFS=$'\t' read -r aid name; do
        [[ $name =~ ^[A-Za-z0-9._+-]+$ && $aid =~ ^[0-9]+$ ]] || { echo "odd asset in the release" >&2; return 1; }
        rl_download_asset "$aid" "$dest/$name" || return 1
    done < <(jq -r '.assets[] | [.id, .name] | @tsv' <<< "$release")
}

# rl_protected_commits: one commit per line that no kit release may lose: every v* Git tag (dereferenced, whether or not a
# release exists for it) and every nightly-* release's tag (a draft has no tag: its target commit). Fails closed.
rl_protected_commits() {
    local pages refs name sha type obj releases tag state
    pages=$(gh api --paginate --slurp "repos/$GH_REPO/git/matching-refs/tags/v") || return 1
    refs=$(jq -ce 'if type == "array" and all(.[]; type == "array")
                      and all(.[][]; type == "object" and (.ref | type == "string") and (.object | type == "object"))
                   then (add // []) else error("malformed refs") end' <<< "$pages") || return 1
    while IFS=$'\t' read -r name type sha; do
        [[ $name =~ ^refs/tags/v ]] || return 1
        if [[ $type == tag ]]; then
            [[ $sha =~ ^[0-9a-f]{40}$ ]] || return 1
            obj=$(rl_api "repos/$GH_REPO/git/tags/$sha") || return 1
            type=$(jq -r '.object.type' <<< "$obj") sha=$(jq -r '.object.sha' <<< "$obj")
        fi
        [[ $type == commit && $sha =~ ^[0-9a-f]{40}$ ]] || return 1
        echo "$sha"
    done < <(jq -r '.[] | [.ref, .object.type, .object.sha] | @tsv' <<< "$refs")
    releases=$(rl_releases) || return 1
    while IFS=$'\t' read -r tag state sha; do
        if [[ $state == draft ]]; then
            [[ $sha =~ ^[0-9a-f]{40}$ ]] || return 1
            echo "$sha"
        else
            rl_tag_commit "$tag" | { read -r c && [[ $c =~ ^[0-9a-f]{40}$ ]] && echo "$c"; } || return 1
        fi
    done < <(jq -r '.[] | select(.tag_name | startswith("nightly-"))
                    | [.tag_name, (if .draft then "draft" else "published" end), (.target_commitish // "")] | @tsv' <<< "$releases")
}

# rl_kit_candidates <releases json> <protected commits (lines)> <max age seconds>: the kit-<40 hex> published prereleases
# older than the age whose tag dereferences to exactly their suffix and whose commit is not protected; one tag per line.
rl_kit_candidates() {
    local releases=$1 protected=$2 age=$3 tag c
    while IFS= read -r tag; do
        [[ $tag =~ ^kit-([0-9a-f]{40})$ ]] || continue
        c=$(rl_tag_commit "$tag") || return 1
        [[ $c == "${BASH_REMATCH[1]}" ]] || continue
        grep -qxF -- "$c" <<< "$protected" && continue
        echo "$tag"
    done < <(jq -r --argjson age "$age" '.[] | select(.prerelease and (.draft | not) and (.published_at != null)
                and ((.published_at | fromdateiso8601) < (now - $age))) | .tag_name' <<< "$releases")
}
