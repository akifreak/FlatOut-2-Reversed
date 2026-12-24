#!/usr/bin/env bash
# Refuse a release dispatch that cannot become a draft. Run by release.yml's `preflight` job (before any build) and by the
# draft job (right before its first write); needs gh, jq, GH_REPO and GITHUB_SHA, and GITHUB_REF for the branch.
#
#   tools/release/draft_check.sh <version X.Y.Z>
#
# Refuses (exit 1) when: the version is not X.Y.Z; the run is not on refs/heads/main; GITHUB_SHA is not main's head;
# the Git tag or a release (draft or published) named vX.Y.Z or kit-<GITHUB_SHA> exists. An API error or an answer that
# does not look right is a refusal, never "absent" (release_lib.sh). Exit 2: usage.
set -uo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
# shellcheck source=tools/release/release_lib.sh
source "$here/release_lib.sh"

[[ $# -eq 1 ]] || { echo "usage: $0 <version X.Y.Z>" >&2; exit 2; }
version=$1
refuse() { echo "::error::draft refused: $*" >&2; exit 1; }
[[ $version =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || refuse "the version '$version' is not X.Y.Z"
: "${GH_REPO:?GH_REPO is not set}" "${GITHUB_SHA:?GITHUB_SHA is not set}"
[[ $GITHUB_SHA =~ ^[0-9a-f]{40}$ ]] || refuse "GITHUB_SHA is not a full commit"
[[ ${GITHUB_REF:-refs/heads/main} == refs/heads/main ]] || refuse "the workflow was dispatched from ${GITHUB_REF}, not from main"

head_ref=$(rl_api "repos/$GH_REPO/git/ref/heads/main") || refuse "main's head could not be read"
head=$(jq -r '.object.sha // empty' <<< "$head_ref")
[[ $head =~ ^[0-9a-f]{40}$ ]] || refuse "main's head could not be read"
[[ $head == "$GITHUB_SHA" ]] || refuse "commit ${GITHUB_SHA:0:12} is not main's head (${head:0:12}): dispatch from the head of main"

releases=$(rl_releases) || refuse "the release list could not be read"
for tag in "v$version" "kit-$GITHUB_SHA"; do
    state=$(rl_release_state "$releases" "$tag")
    [[ $state == absent ]] || refuse "a release $tag already exists ($state)"
    commit=$(rl_tag_commit "$tag") || refuse "the Git tag $tag could not be looked up cleanly"
    [[ $commit == absent ]] || refuse "the Git tag $tag already exists (at ${commit:0:12})"
done
echo "draft_check: ok: v$version and kit-$GITHUB_SHA are free, $GITHUB_SHA is main's head"
