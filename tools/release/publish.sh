#!/usr/bin/env bash
# Sign and publish a release that the dispatch workflow drafted. FOR THE MAINTAINER ONLY: it runs locally with the
# maintainer's own `gh` login and secret key. The loop (agents, CI) never runs it; nothing else ever undrafts a release.
#
#   tools/release/publish.sh <version X.Y.Z>
#
# Environment: FO2_RELEASE_REPO=owner/name (default: from the origin remote), FO2_MINISIGN_KEY=<secret key file>
# (default ~/.minisign/fo2recomp.key), FO2_MINISIGN_PUB (default tools/release/minisign.pub: the key the launcher trusts).
# Test hook: FO2_PUBLISH_RUN=<program> replaces `env` in the published AppImage's run (`<program> -i PATH=.. HOME=.. LANG=.. <AppImage> --check-update ...`).
#
# What it does, in order. It prints this, asks once for "yes", and stops at the first error (nothing is rolled back:
# a published release is never deleted by this script, and every step before the first undraft is harmless):
#   1. finds the two drafts: the player draft vX.Y.Z and the kit draft kit-<its target commit>; both must be drafts
#   2. downloads both drafts' assets into fresh directories; release_check.sh (no signature yet) checks the two sets
#   3. signs SHA256SUMS with `minisign -S` (you type the key password) and verifies the signature with the public key
#   4. uploads SHA256SUMS.minisig to the kit draft (never overwrites), downloads the draft again and runs
#      release_check.sh --require-signature on both drafts
#   5. publishes the kit release (prerelease, never latest) and checks it through the public endpoint (assets, digest,
#      tag commit, signature)
#   6. publishes the player release (not a prerelease, latest) and checks it through the public endpoint (assets, hashes,
#      tag commit, `releases/latest`)
#   7. downloads the published AppImage and runs `--check-update` on it: it must print `update: none (same commit)`
#      (the launcher cannot see drafts, so this can only be checked here; Linux only)
# Exit codes: 0 done and checked; 1 a step failed (the message says which and what is public by then); 2 usage.
set -euo pipefail
here=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
root=$(cd -- "$here/../.." && pwd)
# shellcheck source=tools/release/release_lib.sh
source "$here/release_lib.sh"
# shellcheck source=tools/release/sums_check.sh
source "$here/sums_check.sh"
# shellcheck source=tools/release/gate_lib.sh
source "$here/gate_lib.sh"

[[ $# -eq 1 && $1 =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || { echo "usage: $0 <version X.Y.Z>" >&2; exit 2; }
version=$1
tag=v$version
for tool in gh jq minisign sha256sum tar zstd unzip cmp od mktemp; do
    command -v "$tool" > /dev/null || { echo "publish: needs $tool" >&2; exit 2; }
done
key=${FO2_MINISIGN_KEY:-$HOME/.minisign/fo2recomp.key}
[[ -f $key ]] || { echo "publish: no secret key file at $key (FO2_MINISIGN_KEY)" >&2; exit 2; }
pub=${FO2_MINISIGN_PUB:-$here/minisign.pub}
[[ -f $pub ]] || { echo "publish: no public key file at $pub" >&2; exit 2; }
export FO2_MINISIGN_PUB=$pub
slug=${FO2_RELEASE_REPO:-}
if [[ -z $slug ]]; then
    slug=$(git -C "$root" remote get-url origin 2> /dev/null | sed -n 's#.*github\.com[:/]\(.*[^/]\)\(\.git\)\?$#\1#p' | sed 's/\.git$//')
fi
[[ $slug =~ ^[A-Za-z0-9._-]+/[A-Za-z0-9._-]+$ ]] || { echo "publish: no GitHub repository (set FO2_RELEASE_REPO=owner/name)" >&2; exit 2; }
export GH_REPO=$slug

die() { echo "publish: STOP: $*" >&2; exit 1; }
gh auth status > /dev/null 2>&1 || die "gh is not logged in (gh auth login)"

work=$(mktemp -d "${TMPDIR:-/tmp}/fo2-publish.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT

# ---- 1. the two drafts
releases=$(rl_releases) || die "the release list could not be read"
player_id=$(rl_release_id "$releases" "$tag" true) || die "there is no single draft $tag (published already, missing, or ambiguous)"
[[ $(rl_release_state "$releases" "$tag") == draft ]] || die "$tag is not only a draft"
player=$(rl_api "repos/$GH_REPO/releases/$player_id") || die "the draft $tag could not be read"
commit=$(jq -r '.target_commitish' <<< "$player")
[[ $commit =~ ^[0-9a-f]{40}$ ]] || die "the draft $tag does not target a full commit"
kit_tag=kit-$commit
kit_id=$(rl_release_id "$releases" "$kit_tag" true) || die "there is no single draft $kit_tag"
[[ $(rl_release_state "$releases" "$kit_tag") == draft ]] || die "$kit_tag is not only a draft"
for t in "$tag" "$kit_tag"; do
    [[ $(rl_tag_commit "$t") == absent ]] || die "the Git tag $t already exists"
done
jq -e '.prerelease == false' <<< "$player" > /dev/null || die "the draft $tag is a prerelease: it would not become latest"

cat << EOF2
This will publish FlatOut2Recomp $version from commit $commit in $GH_REPO:
  1. download the drafts $tag and $kit_tag and check them (hashes, sets, manifests)
  2. sign SHA256SUMS with $key (you type the key password) and verify it against $(basename "$pub")
  3. upload SHA256SUMS.minisig to $kit_tag, check both drafts again with the signature
  4. publish $kit_tag (prerelease, not latest) and check it through the public endpoint
  5. publish $tag (latest) and check it through the public endpoint
  6. run the published AppImage's --check-update (must say: update: none (same commit))
Every step stops on the first error. Published releases are never deleted by this script.
EOF2
read -r -p 'Type "yes" to go on: ' answer || die "no answer"
[[ $answer == yes ]] || die "not confirmed"

# ---- 2. download and check the drafts
fetch() {   # <release id> <dest> <expected-name>...: from the draft by id (the asset list must be exactly these)
    local id=$1 dest=$2
    shift 2
    rl_fetch_assets "$(rl_api "repos/$GH_REPO/releases/$id")" "$dest" "$@"
}
kit_names() {   # <release json>: the kit release's names without the signature (the FFmpeg archive's name carries a version)
    jq -r '.assets[].name' <<< "$1" | grep -v '^SHA256SUMS\.minisig$' || true
}
kit_release=$(rl_api "repos/$GH_REPO/releases/$kit_id") || die "the draft $kit_tag could not be read"
mapfile -t kit_assets < <(kit_names "$kit_release")
echo "== downloading the drafts"
fetch "$player_id" "$work/player" "${SUMS_LAUNCHERS[@]}" || die "the player draft's assets are not exactly the two launchers"
fetch "$kit_id" "$work/kit" "${kit_assets[@]}" || die "the kit draft's assets could not be downloaded"
bash "$here/release_check.sh" "$work/player" "$work/kit" "$tag" "$commit" || die "release_check.sh refused the drafts (no signature yet)"
[[ ! -e $work/kit/SHA256SUMS.minisig ]] || die "the kit draft is signed already"

# ---- 3. sign
echo "== signing SHA256SUMS (minisign asks for the key password)"
minisign -S -s "$key" -m "$work/kit/SHA256SUMS" -x "$work/SHA256SUMS.minisig" -t "FlatOut2Recomp $version $commit" || die "signing failed"
minisign -V -p "$pub" -m "$work/kit/SHA256SUMS" -x "$work/SHA256SUMS.minisig" -q || die "the signature does not verify against $pub: wrong secret key? Nothing was uploaded"

# ---- 4. upload (no --clobber), check the drafts with the signature
echo "== uploading the signature"
gh release upload "$kit_tag" "$work/SHA256SUMS.minisig" || die "the upload of SHA256SUMS.minisig failed"
rm -rf -- "$work/kit2"
fetch "$kit_id" "$work/kit2" "${kit_assets[@]}" SHA256SUMS.minisig || die "the kit draft does not hold exactly its eleven assets after the upload"
cmp "$work/kit2/SHA256SUMS.minisig" "$work/SHA256SUMS.minisig" || die "the uploaded signature differs from the local one"
cmp "$work/kit2/SHA256SUMS" "$work/kit/SHA256SUMS" || die "the kit draft's SHA256SUMS changed"
bash "$here/release_check.sh" "$work/player" "$work/kit2" "$tag" "$commit" --require-signature || die "release_check.sh --require-signature refused the drafts"

# ---- 5. the kit release
patch() { gh api -X PATCH "repos/$GH_REPO/releases/$1" "${@:2}" > /dev/null; }
echo "== publishing $kit_tag"
patch "$kit_id" -F draft=false -F prerelease=true -f make_latest=false || die "publishing $kit_tag failed (nothing else is public)"
pub_kit=$(rl_api "repos/$GH_REPO/releases/tags/$kit_tag") || die "$kit_tag is not visible through the public endpoint ($kit_tag may be public now; $tag is not)"
jq -e '.draft == false and .prerelease == true' <<< "$pub_kit" > /dev/null || die "$kit_tag is not a published prerelease ($tag is not public)"
[[ $(rl_tag_commit "$kit_tag") == "$commit" ]] || die "$kit_tag does not dereference to $commit ($tag is not public)"
rm -rf -- "$work/kit3"
rl_fetch_assets "$pub_kit" "$work/kit3" "${kit_assets[@]}" SHA256SUMS.minisig || die "the published $kit_tag does not hold exactly its eleven assets ($tag is not public)"
bash "$here/release_check.sh" "$work/player" "$work/kit3" "$tag" "$commit" --require-signature || die "the published $kit_tag fails release_check.sh --require-signature ($tag is not public)"

# ---- 6. the player release
echo "== publishing $tag"
patch "$player_id" -F draft=false -F prerelease=false -f make_latest=true || die "publishing $tag failed ($kit_tag is public)"
pub_player=$(rl_api "repos/$GH_REPO/releases/tags/$tag") || die "$tag is not visible through the public endpoint"
jq -e '.draft == false and .prerelease == false' <<< "$pub_player" > /dev/null || die "$tag is not a published stable release"
[[ $(rl_tag_commit "$tag") == "$commit" ]] || die "$tag does not dereference to $commit"
rm -rf -- "$work/player2"
rl_fetch_assets "$pub_player" "$work/player2" "${SUMS_LAUNCHERS[@]}" || die "the published $tag is not exactly the two launchers"
sums_check_dir "$work/kit3/SHA256SUMS" "$work/player2" "${SUMS_LAUNCHERS[@]}" || die "the published launchers do not match SHA256SUMS"
latest=$(rl_api "repos/$GH_REPO/releases/latest") || die "releases/latest could not be read"
[[ $(jq -r '.tag_name' <<< "$latest") == "$tag" ]] || die "$tag is published but is not the latest release"

# ---- 7. the launcher's update check on the published AppImage
if [[ $(uname -s) == Linux ]]; then
    echo "== the published AppImage's --check-update"
    appimage=$work/player2/FlatOut2Recomp-Launcher-x86_64.AppImage
    chmod +x -- "$appimage"
    launch=("$appimage")
    gate_fuse_usable || launch+=(--appimage-extract-and-run)
    mkdir "$work/home" "$work/data"
    # shellcheck disable=SC2086
    gate_update_check ${FO2_PUBLISH_RUN:-env} -i "PATH=/usr/bin:/bin" "HOME=$work/home" LANG=C.UTF-8 "${launch[@]}" --check-update --data-dir "$work/data" \
        || die "the published launcher's update check failed: $tag IS PUBLIC; look at the launcher before announcing it"
else
    echo "== the AppImage's --check-update is Linux only: skipped"
fi
echo "publish: done: $tag and $kit_tag are public, signed and checked (commit $commit)."
