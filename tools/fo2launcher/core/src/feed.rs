//! Anonymous GitHub release discovery and tag resolution.

use crate::download::{http_agent, read_limited, run_cancellable};
use crate::flow::{Asset, CancelToken, ErrorKind, FeedSource, FlowError, Release, ReleaseRequest};
use serde::{de::DeserializeOwned, Deserialize, Serialize};
use sha2::{Digest, Sha256};
use std::collections::{HashMap, HashSet};
use std::sync::{Arc, Mutex};
use ureq::http::header;

pub const REPOSITORY: &str = "akifreak/FlatOut-2-Reversed";
const API: &str = "https://api.github.com";
const PAGE_LIMIT: usize = 100;
const RESPONSE_LIMIT: u64 = 4 * 1024 * 1024;
const CACHE_LIMIT: usize = 12;
pub(crate) const LAUNCHER_LINUX: &str = "FlatOut2Recomp-Launcher-x86_64.AppImage";
pub(crate) const LAUNCHER_WINDOWS: &str = "FlatOut2Recomp-Launcher-x86_64.exe";
/// The kit release's assets besides the FFmpeg source archive (`ffmpeg-<ver>.tar.xz`): 10 + 1 = 11 assets.
const KIT_FILES: [&str; 10] = [
    "SHA256SUMS",
    "SHA256SUMS.minisig",
    "fo2-kit-linux-x64.tar.zst",
    "fo2-kit-win-x64.zip",
    "fo2-kit-linux-x64-manifest.json",
    "fo2-kit-win-x64-manifest.json",
    "fo2-kit-linux-x64-LICENSES.txt",
    "fo2-kit-win-x64-LICENSES.txt",
    "ffmpeg-linux-x64-config.txt",
    "ffmpeg-win-x64-config.txt",
];

#[derive(Clone, Debug, Deserialize, Eq, PartialEq, Serialize)]
struct ApiAsset {
    id: u64,
    name: String,
    size: u64,
    updated_at: String,
    browser_download_url: String,
}

#[derive(Deserialize)]
struct ApiRelease {
    id: u64,
    tag_name: String,
    draft: bool,
    prerelease: bool,
    published_at: Option<String>,
    #[serde(default)]
    html_url: String,
    assets: Vec<ApiAsset>,
}

impl ApiRelease {
    fn published(&self) -> bool {
        !self.draft
            && self
                .published_at
                .as_ref()
                .is_some_and(|date| !date.is_empty())
    }

    /// A published, non-prerelease `vX.Y.Z` release (drafts, prereleases and every other tag pattern, such as the
    /// old `nightly-…` tags, are not releases for the launcher).
    fn is_stable(&self) -> bool {
        self.published() && !self.prerelease && is_release_tag(&self.tag_name)
    }

    fn asset_names(&self) -> Result<HashSet<&str>, FlowError> {
        let mut names = HashSet::new();
        let mut ids = HashSet::new();
        for asset in &self.assets {
            if asset.id == 0 || !names.insert(asset.name.as_str()) || !ids.insert(asset.id) {
                return Err(FlowError::new(
                    ErrorKind::Verify,
                    format!(
                        "Release {} has duplicate assets or an invalid asset ID",
                        self.tag_name
                    ),
                ));
            }
        }
        Ok(names)
    }

    fn pinned_assets(&self, base: &str) -> Vec<Asset> {
        self.assets
            .iter()
            .map(|asset| {
                // Asset IDs remain pinned if the release name is replaced after listing.
                let revision = Sha256::digest(
                    serde_json::to_vec(&(self.id, asset))
                        .expect("asset metadata serializes to JSON"),
                );
                Asset {
                    name: asset.name.clone(),
                    url: format!("{base}/releases/assets/{}#{revision:x}", asset.id),
                    size: asset.size,
                }
            })
            .collect()
    }
}

/// The player release carries exactly the two launchers.
fn player_layout(names: &HashSet<&str>) -> bool {
    names.len() == 2 && names.contains(LAUNCHER_LINUX) && names.contains(LAUNCHER_WINDOWS)
}

fn ffmpeg_source(name: &str) -> bool {
    name.strip_prefix("ffmpeg-")
        .and_then(|name| name.strip_suffix(".tar.xz"))
        .is_some_and(|version| {
            !version.is_empty()
                && version
                    .bytes()
                    .all(|b| b.is_ascii_alphanumeric() || b"._+-".contains(&b))
        })
}

/// The kit release carries exactly the 11 assets of release layout 2.
fn kit_layout(names: &HashSet<&str>) -> bool {
    names.len() == KIT_FILES.len() + 1
        && KIT_FILES.iter().all(|name| names.contains(name))
        && names.iter().any(|name| ffmpeg_source(name))
}

fn network(message: impl Into<String>) -> FlowError {
    FlowError::new(ErrorKind::Network, message)
}

/// `^v[0-9]+\.[0-9]+\.[0-9]+$`
pub(crate) fn is_release_tag(tag: &str) -> bool {
    tag.strip_prefix('v').is_some_and(|version| {
        let parts: Vec<_> = version.split('.').collect();
        parts.len() == 3 && parts.iter().all(|part| digits(part))
    })
}

fn digits(value: &str) -> bool {
    !value.is_empty() && value.bytes().all(|b| b.is_ascii_digit())
}

pub(crate) fn lowercase_hex(value: &str) -> bool {
    value
        .bytes()
        .all(|b| b.is_ascii_digit() || (b'a'..=b'f').contains(&b))
}

pub(crate) fn commit_sha(value: &str) -> bool {
    value.len() == 40 && lowercase_hex(value)
}

#[derive(Deserialize)]
struct ApiObject {
    #[serde(rename = "type")]
    kind: String,
    sha: String,
}

#[derive(Deserialize)]
struct ApiReference {
    object: ApiObject,
}

struct CachedResponse {
    etag: String,
    body: Vec<u8>,
    next: bool,
}

#[derive(Clone)]
pub struct GitHubFeed {
    agent: ureq::Agent,
    base: String,
    cache: Arc<Mutex<HashMap<String, CachedResponse>>>,
}

impl Default for GitHubFeed {
    fn default() -> Self {
        Self {
            agent: http_agent(true),
            base: format!("{API}/repos/{REPOSITORY}"),
            cache: Arc::default(),
        }
    }
}

impl GitHubFeed {
    pub(crate) fn compare(
        &self,
        own: &str,
        candidate: &str,
        cancel: &CancelToken,
    ) -> Result<Option<String>, String> {
        #[derive(Deserialize)]
        struct Comparison {
            status: Option<String>,
        }
        if !commit_sha(own) || !commit_sha(candidate) {
            return Ok(None);
        }
        let route = format!("/compare/{own}...{candidate}");
        match self.get_limited::<Comparison>(&route, cancel, 1024 * 1024) {
            Ok((comparison, _)) => Ok(comparison.status),
            Err(error)
                if error.ends_with("HTTP 404")
                    || error.starts_with("Invalid GitHub JSON")
                    || error.starts_with("Invalid cached GitHub JSON")
                    || error.ends_with("size limit exceeded") =>
            {
                Ok(None)
            }
            Err(error) => Err(error),
        }
    }

    #[cfg(test)]
    pub(crate) fn for_test(base: String) -> Self {
        Self {
            base,
            agent: http_agent(false),
            cache: Arc::default(),
        }
    }

    /// The newest published `vX.Y.Z` release, or the one named; its kit is `kit-<commit>` (release layout 2).
    fn resolve_release(
        &self,
        explicit_tag: Option<&str>,
        cancel: &CancelToken,
    ) -> Result<Release, FlowError> {
        let release = if let Some(tag) = explicit_tag {
            if !is_release_tag(tag) {
                return Err(network("Invalid release tag (expected vX.Y.Z)"));
            }
            let (release, _): (ApiRelease, _) = self
                .get(&format!("/releases/tags/{tag}"), cancel)
                .map_err(|error| {
                    if error.ends_with("HTTP 404") {
                        FlowError::new(ErrorKind::Other, error)
                    } else {
                        network(error)
                    }
                })?;
            if release.tag_name != tag || !release.is_stable() {
                return Err(network(format!("Release {tag} is not a published release")));
            }
            if !player_layout(&release.asset_names()?) {
                return Err(unknown_layout(tag));
            }
            release
        } else {
            self.latest(cancel).map_err(network)?
        };
        let commit = self
            .tag_commit(&release.tag_name, cancel)
            .map_err(network)?;
        let player_assets = release.pinned_assets(&self.base);
        let kit_tag = format!("kit-{commit}");
        let kit = self.resolve_kit(&kit_tag, &commit, &release.tag_name, cancel)?;
        Ok(Release {
            tag: release.tag_name,
            git_commit: commit,
            assets: kit.pinned_assets(&self.base),
            kit_release: kit_tag,
            launcher_assets: player_assets,
            page_url: release.html_url,
        })
    }

    fn resolve_kit(
        &self,
        tag: &str,
        commit: &str,
        player_tag: &str,
        cancel: &CancelToken,
    ) -> Result<ApiRelease, FlowError> {
        let (kit, _): (ApiRelease, _) = self
            .get(&format!("/releases/tags/{tag}"), cancel)
            .map_err(|error| {
                if error.ends_with("HTTP 404") {
                    FlowError::new(
                        ErrorKind::Other,
                        format!("the kit for {player_tag} is not published yet"),
                    )
                } else {
                    network(error)
                }
            })?;
        if kit.tag_name != tag
            || !kit.published()
            || !kit.prerelease
            || !kit_layout(&kit.asset_names()?)
        {
            return Err(unknown_layout(tag));
        }
        let actual = self.tag_commit(tag, cancel).map_err(network)?;
        if actual != commit {
            return Err(FlowError::new(
                ErrorKind::Verify,
                format!("Kit tag {tag} points to {actual}, expected {commit}"),
            ));
        }
        Ok(kit)
    }

    /// The newest published `vX.Y.Z` release whose asset set is the two launchers; anything else (nightlies,
    /// layout-1 releases, drafts, prereleases) is ignored.
    fn latest(&self, cancel: &CancelToken) -> Result<ApiRelease, String> {
        let mut best: Option<ApiRelease> = None;
        for page in 1..=PAGE_LIMIT {
            let (releases, next): (Vec<ApiRelease>, _) =
                self.get(&format!("/releases?per_page=30&page={page}"), cancel)?;
            for release in releases {
                if !release.is_stable()
                    || !release
                        .asset_names()
                        .is_ok_and(|names| player_layout(&names))
                {
                    continue;
                }
                // GitHub emits UTC timestamps in a fixed ISO 8601 format.
                if best.as_ref().is_none_or(|current| {
                    (&release.published_at, release.id) > (&current.published_at, current.id)
                }) {
                    best = Some(release);
                }
            }
            if !next {
                return best.ok_or_else(|| "No published release".into());
            }
        }
        Err("GitHub release listing exceeded the page limit".into())
    }

    fn tag_commit(&self, tag: &str, cancel: &CancelToken) -> Result<String, String> {
        let (reference, _): (ApiReference, _) =
            self.get(&format!("/git/ref/tags/{tag}"), cancel)?;
        let mut object = reference.object;
        let mut seen = HashSet::new();
        for _ in 0..8 {
            if !commit_sha(&object.sha) || !seen.insert(object.sha.clone()) {
                return Err(format!("Invalid or repeated Git object in tag {tag}"));
            }
            match object.kind.as_str() {
                "commit" => return Ok(object.sha),
                "tag" => {
                    let (tag_object, _): (ApiReference, _) =
                        self.get(&format!("/git/tags/{}", object.sha), cancel)?;
                    object = tag_object.object;
                }
                _ => return Err(format!("Release tag {tag} does not name a commit")),
            }
        }
        Err(format!("Too many annotated tags in {tag}"))
    }

    fn get<T: DeserializeOwned>(
        &self,
        route: &str,
        cancel: &CancelToken,
    ) -> Result<(T, bool), String> {
        self.get_limited(route, cancel, RESPONSE_LIMIT)
    }

    fn get_limited<T: DeserializeOwned>(
        &self,
        route: &str,
        cancel: &CancelToken,
        limit: u64,
    ) -> Result<(T, bool), String> {
        if cancel.is_cancelled() {
            return Err("Kit discovery cancelled".into());
        }
        let url = format!("{}{route}", self.base);
        let mut request = self
            .agent
            .get(&url)
            .header(header::ACCEPT, "application/vnd.github+json");
        {
            let cache = self.cache.lock().map_err(|_| "GitHub cache unavailable")?;
            if let Some(cached) = cache.get(route) {
                request = request.header(header::IF_NONE_MATCH, &cached.etag);
            }
        }
        let response = request
            .call()
            .map_err(|e| format!("GitHub request for {route}: {e}"))?;
        let status = response.status().as_u16();
        let headers = response.headers();
        if status == 304 {
            let cache = self.cache.lock().map_err(|_| "GitHub cache unavailable")?;
            let cached = cache
                .get(route)
                .ok_or("GitHub sent 304 without a cached response")?;
            let parsed = serde_json::from_slice(&cached.body)
                .map_err(|e| format!("Invalid cached GitHub JSON for {route}: {e}"))?;
            return Ok((parsed, cached.next));
        }
        let text = |name| headers.get(name).and_then(|value| value.to_str().ok());
        if status == 429 || (status == 403 && text("x-ratelimit-remaining") == Some("0")) {
            let reset = text("x-ratelimit-reset").filter(|value| digits(value));
            let retry = text("retry-after").filter(|value| digits(value));
            let when = match (reset, retry) {
                (Some(reset), _) => format!("; resets at Unix time {reset} (UTC)"),
                (_, Some(retry)) => format!("; retry after {retry} seconds"),
                _ => String::new(),
            };
            return Err(format!("GitHub API rate limit reached{when}"));
        }
        if status != 200 {
            return Err(format!("GitHub request for {route}: HTTP {status}"));
        }
        // The link only signals another page. The next URL is built from our fixed origin.
        let next = headers
            .get_all(header::LINK)
            .iter()
            .filter_map(|v| v.to_str().ok())
            .any(|value| value.split(',').any(|link| link.contains("rel=\"next\"")));
        let etag = text("etag").map(str::to_owned);
        let body = read_limited(response.into_body().into_reader(), limit)
            .map_err(|e| format!("GitHub response for {route}: {e}"))?;
        let parsed = serde_json::from_slice(&body)
            .map_err(|e| format!("Invalid GitHub JSON for {route}: {e}"))?;
        let mut cache = self.cache.lock().map_err(|_| "GitHub cache unavailable")?;
        cache.remove(route);
        if let Some(etag) = etag {
            if cache.len() == CACHE_LIMIT {
                cache.clear();
            }
            cache.insert(route.into(), CachedResponse { etag, body, next });
        }
        Ok((parsed, next))
    }
}

impl FeedSource for GitHubFeed {
    fn resolve(
        &self,
        request: &ReleaseRequest,
        cancel: &CancelToken,
    ) -> Result<Release, FlowError> {
        if let Some(tag) = &request.tag {
            if !is_release_tag(tag) {
                return Err(FlowError::new(
                    ErrorKind::Other,
                    "Invalid release tag (expected vX.Y.Z)",
                ));
            }
        }
        let feed = self.clone();
        let request = request.clone();
        run_cancellable(
            cancel,
            move |cancel| feed.resolve_release(request.tag.as_deref(), &cancel),
            &mut || {},
        )
    }
}

fn unknown_layout(tag: &str) -> FlowError {
    FlowError::new(
        ErrorKind::Verify,
        format!("Release {tag} has an unknown layout"),
    )
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::download::test_server::{reply, spawn};
    use serde_json::{json, Value};

    const SHA: &str = "abcdef0123456789abcdef0123456789abcdef01";
    const TAG_SHA: &str = "0444444444444444444444444444444444444444";
    const CURRENT: Option<&str> = Some("2026-12-23T09:00:00Z");
    const OLDER: Option<&str> = Some("2026-10-23T09:00:00Z");

    fn kit_names() -> Vec<&'static str> {
        KIT_FILES
            .into_iter()
            .chain(["ffmpeg-8.1.4.tar.xz"])
            .collect()
    }

    fn player_names() -> Vec<&'static str> {
        vec![LAUNCHER_WINDOWS, LAUNCHER_LINUX]
    }

    fn release_with(
        id: u64,
        tag: &str,
        prerelease: bool,
        draft: bool,
        published: Option<&str>,
        names: Vec<&'static str>,
    ) -> Value {
        json!({
            "id": id, "tag_name": tag, "prerelease": prerelease, "draft": draft,
            "published_at": published,
            "assets": assets(id, names)
        })
    }

    /// A player release as the launcher expects it: the two launchers.
    fn release(
        id: u64,
        tag: &str,
        prerelease: bool,
        draft: bool,
        published: Option<&str>,
    ) -> Value {
        release_with(id, tag, prerelease, draft, published, player_names())
    }

    fn kit(id: u64, draft: bool) -> Value {
        release_with(id, &format!("kit-{SHA}"), true, draft, CURRENT, kit_names())
    }

    fn assets(id: u64, names: impl IntoIterator<Item = &'static str>) -> Vec<Value> {
        names
            .into_iter()
            .enumerate()
            .map(|(index, name)| {
                json!({
                        "id": id + 100 + index as u64, "name": name, "size": 6,
                        "updated_at": "2026-12-23T09:00:00Z",
                        "browser_download_url": "https://github.com/download"
                })
            })
            .collect()
    }

    fn fixture(releases: Value, headers: &str) -> String {
        reply("200 OK", headers, &releases.to_string())
    }

    fn object(kind: &str, sha: &str) -> String {
        fixture(json!({"object": {"type": kind, "sha": sha}}), "")
    }

    fn feed_for(base: String) -> GitHubFeed {
        GitHubFeed {
            base,
            agent: http_agent(false),
            cache: Arc::default(),
        }
    }

    fn request(tag: &str) -> ReleaseRequest {
        ReleaseRequest {
            tag: Some(tag.into()),
        }
    }

    /// The requests that follow the player tag's own release lookup: its ref, then the kit release and its ref.
    fn kit_steps(tag: &str, kit_release: String, kit_sha: &str) -> Vec<(Vec<String>, String)> {
        vec![
            (vec![format!("/git/ref/tags/{tag}")], object("commit", SHA)),
            (vec![format!("/releases/tags/kit-{SHA}")], kit_release),
            (
                vec![format!("/git/ref/tags/kit-{SHA}")],
                object("commit", kit_sha),
            ),
        ]
    }

    #[test]
    fn tag_pattern_is_vxyz_only() {
        for tag in ["v0.2.0", "v10.20.30"] {
            assert!(is_release_tag(tag), "{tag}");
        }
        for tag in [
            "0.2.0",
            "v0.2",
            "v0.2.0.1",
            "v0.2.0-rc.1",
            "v0.2.x",
            "v.1.2",
            "nightly-20261223-abcdef012345",
            "kit-abcdef0123456789abcdef0123456789abcdef01",
            "",
        ] {
            assert!(!is_release_tag(tag), "{tag}");
        }
    }

    #[test]
    fn pages_filters_and_resolves_annotated_stable_tag() {
        // Ignored: a newer nightly, a draft, prereleases, an unpublished release, a non-matching tag, and a newer
        // layout-1 release (the kit files in the player release).
        let layout1 = release_with(19, "v0.3.0", false, false, CURRENT, kit_names());
        let (base, server) = spawn(vec![
            (
                vec!["page=1".into()],
                fixture(
                    json!([
                        release(11, "nightly-20261223-abcdef012345", true, false, CURRENT),
                        release(12, "v9.9.9", false, true, CURRENT),
                        release(13, "v8.8.8", true, false, CURRENT),
                        release(14, "v7.7.7", false, false, None),
                        release(15, "v6.6.6-rc.1", false, false, CURRENT),
                        layout1,
                        release(16, "v0.1.0", false, false, OLDER),
                    ]),
                    "Link: <https://ignored.invalid/page/2>; rel=\"next\"\r\n",
                ),
            ),
            (
                vec!["page=2".into()],
                fixture(
                    json!([
                        release(10, "v0.2.0", false, false, CURRENT),
                        release(17, "v0.1.1", false, false, OLDER),
                        release(18, &format!("kit-{SHA}"), true, false, CURRENT)
                    ]),
                    "",
                ),
            ),
            (
                vec!["GET /git/ref/tags/v0.2.0".into()],
                object("tag", TAG_SHA),
            ),
            (
                vec![format!("GET /git/tags/{TAG_SHA}")],
                object("commit", SHA),
            ),
            (
                vec![format!("/releases/tags/kit-{SHA}")],
                fixture(kit(30, false), ""),
            ),
            (
                vec![format!("/git/ref/tags/kit-{SHA}")],
                object("commit", SHA),
            ),
        ]);
        let result = feed_for(base)
            .resolve(&ReleaseRequest::default(), &CancelToken::new())
            .unwrap();
        assert_eq!(result.tag, "v0.2.0");
        assert_eq!(result.git_commit, SHA);
        assert_eq!(result.kit_release, format!("kit-{SHA}"));
        assert_eq!(result.assets.len(), 11);
        assert!(result.assets[0].url.contains("/releases/assets/130#"));
        assert_eq!(result.launcher_assets.len(), 2);
        assert!(result.launcher_assets[0]
            .url
            .contains("/releases/assets/110#"));
        server.join().unwrap();
    }

    #[test]
    fn only_nightlies_and_layout_1_releases_means_no_release() {
        let (base, server) = spawn(vec![(
            vec![],
            fixture(
                json!([
                    release(11, "nightly-20261223-abcdef012345", true, false, CURRENT),
                    release_with(12, "v0.1.0", false, false, OLDER, kit_names()),
                ]),
                "",
            ),
        )]);
        let error = feed_for(base)
            .resolve(&ReleaseRequest::default(), &CancelToken::new())
            .unwrap_err();
        assert_eq!(error.kind, ErrorKind::Network);
        assert!(error.message.contains("No published release"));
        server.join().unwrap();
    }

    #[test]
    fn etag_and_rate_limit() {
        let list = || {
            fixture(
                json!([release(11, "v0.2.0", false, false, CURRENT)]),
                "ETag: \"releases-1\"\r\n",
            )
        };
        let mut steps = vec![(vec![], list())];
        steps.extend(kit_steps("v0.2.0", fixture(kit(30, false), ""), SHA));
        steps.push((
            vec!["If-None-Match: \"releases-1\"".into()],
            reply("304 Not Modified", "", ""),
        ));
        steps.extend(kit_steps("v0.2.0", fixture(kit(30, false), ""), SHA));
        steps.push((
            vec!["If-None-Match: \"releases-1\"".into()],
            reply(
                "403 Forbidden",
                "X-RateLimit-Remaining: 0\r\nX-RateLimit-Reset: 1798016400\r\n",
                "",
            ),
        ));
        let (base, server) = spawn(steps);
        let feed = feed_for(base);
        let cancel = CancelToken::new();
        let result = feed.resolve(&ReleaseRequest::default(), &cancel).unwrap();
        assert_eq!(
            feed.resolve(&ReleaseRequest::default(), &cancel).unwrap(),
            result
        );
        let error = feed
            .resolve(&ReleaseRequest::default(), &cancel)
            .unwrap_err();
        assert_eq!(error.kind, ErrorKind::Network);
        assert!(error.message.contains("1798016400"));
        server.join().unwrap();
    }

    #[test]
    fn explicit_tag_rejects_wrong_patterns_layouts_and_duplicates() {
        // Patterns that need no request at all: nightly tags, a kit tag, anything but vX.Y.Z.
        let (base, server) = spawn(vec![]);
        let feed = feed_for(base);
        let cancel = CancelToken::new();
        for tag in ["nightly-20261223-abcdef012345", "kit-abc", "0.2.0", "v0.2"] {
            assert_eq!(
                feed.resolve(&request(tag), &cancel).unwrap_err().kind,
                ErrorKind::Other,
                "{tag}"
            );
        }
        server.join().unwrap();

        let mut duplicate = release(11, "v0.2.0", false, false, CURRENT);
        let assets = duplicate["assets"].as_array_mut().unwrap();
        assets.push(assets[0].clone());
        let (base2, server) = spawn(vec![
            (
                vec!["GET /releases/tags/v0.1.0".into()],
                // a layout-1 release: the kit files in the player release
                fixture(
                    release_with(12, "v0.1.0", false, false, OLDER, kit_names()),
                    "",
                ),
            ),
            (
                vec!["GET /releases/tags/v0.2.0".into()],
                fixture(duplicate, ""),
            ),
            (
                vec!["GET /releases/tags/v0.3.0".into()],
                fixture(release(13, "v0.3.0", true, false, CURRENT), ""),
            ),
            (
                vec!["GET /releases/tags/v0.4.0".into()],
                fixture(release(14, "v0.4.0", false, true, CURRENT), ""),
            ),
        ]);
        let feed = feed_for(base2);
        let error = feed.resolve(&request("v0.1.0"), &cancel).unwrap_err();
        assert_eq!(error.kind, ErrorKind::Verify);
        assert!(error.message.contains("unknown layout"));
        assert!(feed
            .resolve(&request("v0.2.0"), &cancel)
            .unwrap_err()
            .message
            .contains("duplicate assets"));
        for tag in ["v0.3.0", "v0.4.0"] {
            assert!(feed
                .resolve(&request(tag), &cancel)
                .unwrap_err()
                .message
                .contains("not a published release"));
        }
        server.join().unwrap();
    }

    #[test]
    fn exact_kit_release_layout() {
        let tag = "v0.2.0";
        let player = release(1, tag, false, false, CURRENT);
        let cancel = CancelToken::new();
        let run = |player: &Value, suffix: Vec<(Vec<String>, String)>| {
            let mut steps = vec![(
                vec![format!("/releases/tags/{tag}")],
                fixture(player.clone(), ""),
            )];
            steps.extend(suffix);
            let (base, server) = spawn(steps);
            let result = feed_for(base).resolve(&request(tag), &cancel);
            server.join().unwrap();
            result
        };
        let good = run(&player, kit_steps(tag, fixture(kit(30, false), ""), SHA)).unwrap();
        assert_eq!(good.assets.len(), 11);
        assert!(good
            .assets
            .iter()
            .any(|asset| asset.name == "SHA256SUMS.minisig"));
        // the player release must be exactly the two launchers
        let mut extra = player.clone();
        extra["assets"] = json!(assets(1, [LAUNCHER_WINDOWS, LAUNCHER_LINUX, "SHA256SUMS"]));
        assert_eq!(run(&extra, vec![]).unwrap_err().kind, ErrorKind::Verify);
        // 404 for the kit release
        let mut steps = kit_steps(tag, reply("404 Not Found", "", ""), SHA);
        steps.truncate(2);
        let error = run(&player, steps).unwrap_err();
        assert_eq!(error.kind, ErrorKind::Other);
        assert_eq!(error.message, "the kit for v0.2.0 is not published yet");
        // the kit tag points at another commit
        assert_eq!(
            run(
                &player,
                kit_steps(tag, fixture(kit(30, false), ""), TAG_SHA)
            )
            .unwrap_err()
            .kind,
            ErrorKind::Verify
        );
        // a draft kit release
        let mut steps = kit_steps(tag, fixture(kit(30, true), ""), SHA);
        steps.truncate(2);
        assert_eq!(run(&player, steps).unwrap_err().kind, ErrorKind::Verify);
        // a kit release without the signature (10 assets), with an extra asset, or without the FFmpeg source
        for names in [
            kit_names()
                .into_iter()
                .filter(|name| *name != "SHA256SUMS.minisig")
                .collect::<Vec<_>>(),
            kit_names().into_iter().chain(["unknown.txt"]).collect(),
            kit_names()
                .into_iter()
                .filter(|name| !name.starts_with("ffmpeg-8"))
                .chain(["notffmpeg.txt"])
                .collect(),
        ] {
            let broken = release_with(30, &format!("kit-{SHA}"), true, false, CURRENT, names);
            let mut steps = kit_steps(tag, fixture(broken, ""), SHA);
            steps.truncate(2);
            assert_eq!(run(&player, steps).unwrap_err().kind, ErrorKind::Verify);
        }
    }
}
