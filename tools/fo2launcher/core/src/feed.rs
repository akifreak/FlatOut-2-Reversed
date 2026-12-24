//! Anonymous GitHub release discovery and tag resolution.

use crate::download::{http_agent, read_limited, run_cancellable};
use crate::flow::{
    Asset, CancelToken, Channel, ErrorKind, FeedSource, FlowError, Release, ReleaseRequest,
};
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
const KIT_FILES: [&str; 9] = [
    "SHA256SUMS",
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

    fn channel(&self) -> Option<Channel> {
        if !self.published() {
            return None;
        }
        match (self.prerelease, tag_channel(&self.tag_name)) {
            (true, Some(Channel::Nightly)) => Some(Channel::Nightly),
            (false, Some(Channel::Stable)) => Some(Channel::Stable),
            _ => None,
        }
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

fn launcher_pair(names: &HashSet<&str>) -> bool {
    names.contains(LAUNCHER_LINUX) && names.contains(LAUNCHER_WINDOWS)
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

fn kit_layout(names: &HashSet<&str>, launchers: bool) -> bool {
    names.len() == KIT_FILES.len() + 1 + if launchers { 2 } else { 0 }
        && KIT_FILES.iter().all(|name| names.contains(name))
        && names.iter().any(|name| ffmpeg_source(name))
        && (!launchers || launcher_pair(names))
}

fn network(message: impl Into<String>) -> FlowError {
    FlowError::new(ErrorKind::Network, message)
}

pub(crate) fn tag_channel(tag: &str) -> Option<Channel> {
    if let Some(version) = tag.strip_prefix('v') {
        let parts: Vec<_> = version.split('.').collect();
        return (parts.len() == 3 && parts.iter().all(|part| digits(part)))
            .then_some(Channel::Stable);
    }
    let (date, sha) = tag.strip_prefix("nightly-")?.split_once('-')?;
    (date.len() == 8 && digits(date) && (7..=40).contains(&sha.len()) && lowercase_hex(sha))
        .then_some(Channel::Nightly)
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

    /// With no requested channel, prefer stable and use nightly if no stable exists.
    fn resolve_release(
        &self,
        channel: Option<Channel>,
        explicit_tag: Option<&str>,
        cancel: &CancelToken,
    ) -> Result<Release, FlowError> {
        let release = if let Some(tag) = explicit_tag {
            let tag_kind = tag_channel(tag).ok_or_else(|| network("Invalid release tag"))?;
            if channel.is_some_and(|channel| channel != tag_kind) {
                return Err(network("Release tag does not match the selected channel"));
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
            if release.tag_name != tag || release.channel() != Some(tag_kind) {
                return Err(network(format!(
                    "Release {tag} is not published on that channel"
                )));
            }
            release
        } else {
            self.latest(channel, cancel).map_err(network)?
        };
        let picked = release
            .channel()
            .ok_or_else(|| network("Release is not published"))?;
        let names = release.asset_names()?;
        let commit = self
            .tag_commit(&release.tag_name, cancel)
            .map_err(network)?;
        if picked == Channel::Nightly {
            let (_, prefix) = release
                .tag_name
                .rsplit_once('-')
                .ok_or_else(|| network("Invalid nightly tag"))?;
            if !commit.starts_with(prefix) {
                return Err(network(format!(
                    "Nightly tag {} does not match commit {commit}",
                    release.tag_name
                )));
            }
        }
        let player_assets = release.pinned_assets(&self.base);
        let launcher_assets = player_assets
            .iter()
            .filter(|asset| matches!(asset.name.as_str(), LAUNCHER_LINUX | LAUNCHER_WINDOWS))
            .cloned()
            .collect();
        let (assets, kit_release) = if names.len() == 2 && launcher_pair(&names) {
            if picked == Channel::Nightly
                && !release
                    .tag_name
                    .rsplit_once('-')
                    .is_some_and(|(_, sha)| sha.len() == 12)
            {
                return Err(unknown_layout(&release.tag_name));
            }
            let kit_tag = format!("kit-{commit}");
            let kit = self.resolve_kit(&kit_tag, &commit, &release.tag_name, cancel)?;
            (kit.pinned_assets(&self.base), Some(kit_tag))
        } else if kit_layout(&names, false) || kit_layout(&names, true) {
            (player_assets, None)
        } else {
            return Err(unknown_layout(&release.tag_name));
        };
        Ok(Release {
            tag: release.tag_name,
            git_commit: commit,
            channel: picked,
            assets,
            kit_release,
            launcher_assets,
            page_url: release.html_url,
            fell_back: channel.is_none() && explicit_tag.is_none() && picked == Channel::Nightly,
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
            || !kit_layout(&kit.asset_names()?, false)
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

    fn latest(&self, channel: Option<Channel>, cancel: &CancelToken) -> Result<ApiRelease, String> {
        let (mut stable, mut nightly): (Option<ApiRelease>, Option<ApiRelease>) = (None, None);
        for page in 1..=PAGE_LIMIT {
            let (releases, next): (Vec<ApiRelease>, _) =
                self.get(&format!("/releases?per_page=30&page={page}"), cancel)?;
            for release in releases {
                let best = match release.channel() {
                    Some(Channel::Stable) => &mut stable,
                    Some(Channel::Nightly) => &mut nightly,
                    None => continue,
                };
                // GitHub emits UTC timestamps in a fixed ISO 8601 format.
                if best.as_ref().is_none_or(|current| {
                    (&release.published_at, release.id) > (&current.published_at, current.id)
                }) {
                    *best = Some(release);
                }
            }
            if !next {
                return match channel {
                    Some(Channel::Stable) => stable,
                    Some(Channel::Nightly) => nightly,
                    None => stable.or(nightly),
                }
                .ok_or_else(|| "No published kit release on the selected channel".into());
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
            let channel = tag_channel(tag)
                .ok_or_else(|| FlowError::new(ErrorKind::Other, "Invalid release tag"))?;
            if request.channel.is_some_and(|wanted| wanted != channel) {
                return Err(FlowError::new(
                    ErrorKind::Other,
                    "Release tag does not match the selected channel",
                ));
            }
        }
        let feed = self.clone();
        let request = request.clone();
        run_cancellable(
            cancel,
            move |cancel| feed.resolve_release(request.channel, request.tag.as_deref(), &cancel),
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
    const NIGHTLY: &str = "nightly-20261223-abcdef0";

    fn release(
        id: u64,
        tag: &str,
        prerelease: bool,
        draft: bool,
        published: Option<&str>,
    ) -> Value {
        json!({
            "id": id, "tag_name": tag, "prerelease": prerelease, "draft": draft,
            "published_at": published,
            "assets": assets(id, KIT_FILES.into_iter().chain(["ffmpeg-8.1.4.tar.xz"]))
        })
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

    fn feed(base: String) -> GitHubFeed {
        GitHubFeed {
            base,
            agent: http_agent(false),
            cache: Arc::default(),
        }
    }

    fn default_request() -> ReleaseRequest {
        ReleaseRequest {
            channel: None,
            tag: None,
        }
    }

    #[test]
    fn pages_filters_and_resolves_annotated_stable_tag() {
        let current = Some("2026-12-23T09:00:00Z");
        let older = Some("2026-10-23T09:00:00Z");
        let (base, server) = spawn(vec![
            (
                vec!["page=1".into()],
                fixture(
                    json!([
                        release(11, NIGHTLY, true, false, current),
                        release(12, "v9.9.9", false, true, current),
                        release(13, "v8.8.8", true, false, current),
                        release(14, "v7.7.7", false, false, None),
                        release(15, "v6.6.6-rc.1", false, false, current),
                        release(16, "v0.1.0", false, false, older),
                    ]),
                    "Link: <https://ignored.invalid/page/2>; rel=\"next\"\r\n",
                ),
            ),
            (
                vec!["page=2".into()],
                fixture(
                    json!([
                        release(10, "v0.2.0", false, false, current),
                        release(17, "v0.1.1", false, false, older),
                        release(18, &format!("kit-{SHA}"), true, false, current)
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
        ]);
        let result = feed(base)
            .resolve(&default_request(), &CancelToken::new())
            .unwrap();
        assert_eq!(result.channel, Channel::Stable);
        assert_eq!(result.tag, "v0.2.0");
        assert_eq!(result.git_commit, SHA);
        assert!(!result.fell_back);
        assert!(result.assets[0].url.contains("/releases/assets/110#"));
        server.join().unwrap();
    }

    #[test]
    fn nightly_fallback_etag_and_rate_limit() {
        let published = Some("2026-12-23T09:00:00Z");
        let mut releases = json!([release(11, NIGHTLY, true, false, published)]);
        releases.as_array_mut().unwrap().extend([
            release(
                16,
                "nightly-20261222-abcdef1",
                true,
                false,
                Some("2026-12-22T09:00:00Z"),
            ),
            release(13, "nightly-20261223-abcdef1", false, false, published),
            release(14, "nightly-2026-abcdef0", true, false, published),
        ]);
        let (base, server) = spawn(vec![
            (vec![], fixture(releases, "ETag: \"releases-1\"\r\n")),
            (
                vec![format!("GET /git/ref/tags/{NIGHTLY}")],
                object("commit", SHA),
            ),
            (
                vec!["If-None-Match: \"releases-1\"".into()],
                reply("304 Not Modified", "", ""),
            ),
            (
                vec![format!("GET /git/ref/tags/{NIGHTLY}")],
                object("commit", SHA),
            ),
            (
                vec!["If-None-Match: \"releases-1\"".into()],
                reply(
                    "403 Forbidden",
                    "X-RateLimit-Remaining: 0\r\nX-RateLimit-Reset: 1798016400\r\n",
                    "",
                ),
            ),
        ]);
        let feed = feed(base);
        let cancel = CancelToken::new();
        let result = feed.resolve(&default_request(), &cancel).unwrap();
        assert!(result.fell_back);
        assert_eq!(result.channel, Channel::Nightly);
        assert_eq!(feed.resolve(&default_request(), &cancel).unwrap(), result);
        let error = feed.resolve(&default_request(), &cancel).unwrap_err();
        assert_eq!(error.kind, ErrorKind::Network);
        assert!(error.message.contains("1798016400"));
        server.join().unwrap();
    }

    #[test]
    fn explicit_tag_rejects_mismatch_and_duplicate_assets() {
        let published = Some("2026-12-23T09:00:00Z");
        let mut duplicate = release(11, "v0.2.0", false, false, published);
        let assets = duplicate["assets"].as_array_mut().unwrap();
        assets.push(assets[0].clone());
        let (base, server) = spawn(vec![
            (
                vec![format!("GET /releases/tags/{NIGHTLY}")],
                fixture(release(11, NIGHTLY, true, false, published), ""),
            ),
            (vec![], object("commit", TAG_SHA)),
            (
                vec!["GET /releases/tags/v0.2.0".into()],
                fixture(duplicate, ""),
            ),
        ]);
        let feed = feed(base);
        let cancel = CancelToken::new();
        let request = |channel, tag: &str| ReleaseRequest {
            channel: Some(channel),
            tag: Some(tag.into()),
        };
        assert_eq!(
            feed.resolve(&request(Channel::Stable, NIGHTLY), &cancel)
                .unwrap_err()
                .kind,
            ErrorKind::Other
        );
        assert!(feed
            .resolve(&request(Channel::Nightly, NIGHTLY), &cancel)
            .unwrap_err()
            .message
            .contains("does not match commit"));
        assert!(feed
            .resolve(&request(Channel::Stable, "v0.2.0"), &cancel)
            .unwrap_err()
            .message
            .contains("duplicate assets"));
        server.join().unwrap();
    }

    #[test]
    fn exact_release_layouts() {
        let date = Some("2026-12-24T00:00:00Z");
        let tag = "v0.2.0";
        let kit_tag = format!("kit-{SHA}");
        let combined =
            KIT_FILES
                .into_iter()
                .chain(["ffmpeg-8.1.4.tar.xz", LAUNCHER_LINUX, LAUNCHER_WINDOWS]);
        let mut player = release(1, tag, false, false, date);
        let mut kit = release(30, &kit_tag, true, false, date);
        player["assets"] = json!(assets(1, combined.clone()));
        let request = ReleaseRequest {
            channel: Some(Channel::Stable),
            tag: Some(tag.into()),
        };
        let cancel = CancelToken::new();
        let run = |player: &Value, suffix: Vec<(Vec<String>, String)>| {
            let mut steps = vec![
                (
                    vec![format!("/releases/tags/{tag}")],
                    fixture(player.clone(), ""),
                ),
                (vec![format!("/git/ref/tags/{tag}")], object("commit", SHA)),
            ];
            steps.extend(suffix);
            let (base, server) = spawn(steps);
            let result = feed(base).resolve(&request, &cancel);
            server.join().unwrap();
            result
        };
        let old = run(&player, vec![]).unwrap();
        assert_eq!(old.assets.len(), 12);
        assert_eq!(old.launcher_assets.len(), 2);
        assert!(old.kit_release.is_none());
        for invalid in [
            assets(
                1,
                KIT_FILES
                    .into_iter()
                    .filter(|name| !name.ends_with("linux-x64-manifest.json"))
                    .chain(["ffmpeg-8.1.4.tar.xz"]),
            ),
            assets(1, combined.chain(["unknown.txt"])),
            assets(1, [LAUNCHER_WINDOWS, LAUNCHER_LINUX, "SHA256SUMS"]),
        ] {
            player["assets"] = json!(invalid);
            assert_eq!(run(&player, vec![]).unwrap_err().kind, ErrorKind::Verify);
        }
        player["assets"] = json!(assets(1, [LAUNCHER_WINDOWS, LAUNCHER_LINUX]));
        let kit_reply = |response| (vec![format!("/releases/tags/{kit_tag}")], response);
        let reference = |sha| {
            (
                vec![format!("/git/ref/tags/{kit_tag}")],
                object("commit", sha),
            )
        };
        let new = run(
            &player,
            vec![kit_reply(fixture(kit.clone(), "")), reference(SHA)],
        )
        .unwrap();
        assert_eq!(new.kit_release.as_deref(), Some(kit_tag.as_str()));
        assert_eq!(new.assets.len(), 10);
        assert!(new.assets[0].url.contains("/releases/assets/130#"));
        assert!(new.launcher_assets[0].url.contains("/releases/assets/101#"));
        let error = run(&player, vec![kit_reply(reply("404 Not Found", "", ""))]).unwrap_err();
        assert_eq!(error.kind, ErrorKind::Other);
        assert_eq!(error.message, "the kit for v0.2.0 is not published yet");
        assert_eq!(
            run(
                &player,
                vec![kit_reply(fixture(kit.clone(), "")), reference(TAG_SHA)]
            )
            .unwrap_err()
            .kind,
            ErrorKind::Verify
        );
        kit["draft"] = json!(true);
        assert_eq!(
            run(&player, vec![kit_reply(fixture(kit.clone(), ""))])
                .unwrap_err()
                .kind,
            ErrorKind::Verify
        );
        kit["draft"] = json!(false);
        kit["assets"].as_array_mut().unwrap().pop();
        assert_eq!(
            run(&player, vec![kit_reply(fixture(kit, ""))])
                .unwrap_err()
                .kind,
            ErrorKind::Verify
        );
    }
}
