//! Download release assets into an identity-keyed, locked cache.

use crate::feed::{LAUNCHER_LINUX, LAUNCHER_WINDOWS, REPOSITORY};
use crate::flow::{Asset, CancelToken, Downloader, ErrorKind, FlowError};
use std::fs::{self, OpenOptions};
use std::io::{self, Read, Write};
use std::path::{Path, PathBuf};
use std::sync::{mpsc, Arc, Mutex};
use std::time::Duration;
use ureq::http::{header, HeaderMap};
use ureq::tls::{RootCerts, TlsConfig, TlsProvider};

pub const MAX_ARCHIVE_BYTES: u64 = 2 * 1024 * 1024 * 1024;
pub const MAX_MANIFEST_BYTES: u64 = 8 * 1024 * 1024;
pub const MAX_SUMS_BYTES: u64 = 64 * 1024;
pub(crate) const MAX_LAUNCHER_BYTES: u64 = 512 * 1024 * 1024;

pub(crate) fn http_agent(https_only: bool) -> ureq::Agent {
    let tls = TlsConfig::builder()
        .provider(TlsProvider::NativeTls)
        .root_certs(RootCerts::PlatformVerifier)
        .build();
    let config = ureq::Agent::config_builder()
        .tls_config(tls)
        .https_only(https_only)
        .http_status_as_error(false)
        .max_redirects(5)
        .user_agent(concat!(
            "FlatOut2Recomp-Launcher/",
            env!("CARGO_PKG_VERSION")
        ))
        .timeout_resolve(Some(Duration::from_secs(10)))
        .timeout_connect(Some(Duration::from_secs(15)))
        .timeout_per_read(Some(Duration::from_secs(10)))
        .timeout_per_write(Some(Duration::from_secs(10)))
        .timeout_recv_response(Some(Duration::from_secs(30)))
        .timeout_recv_body(Some(Duration::from_secs(30 * 60)));
    if https_only {
        config.build().into()
    } else {
        // The loopback test seam never consults a proxy.
        config.proxy(None).build().into()
    }
}

pub(crate) fn read_limited(reader: impl Read, limit: u64) -> io::Result<Vec<u8>> {
    let mut bytes = Vec::new();
    reader.take(limit + 1).read_to_end(&mut bytes)?;
    if bytes.len() as u64 > limit {
        return Err(io::Error::other("size limit exceeded"));
    }
    Ok(bytes)
}

#[derive(Clone)]
pub struct KitDownloader {
    agent: ureq::Agent,
    api_base: String,
}

impl Default for KitDownloader {
    fn default() -> Self {
        Self {
            agent: http_agent(true),
            api_base: format!("https://api.github.com/repos/{REPOSITORY}/releases/assets"),
        }
    }
}

impl KitDownloader {
    #[cfg(test)]
    pub(crate) fn for_test(base: &str) -> Self {
        Self {
            agent: http_agent(false),
            api_base: format!("{base}/releases/assets"),
        }
    }

    fn one(
        &self,
        asset: &Asset,
        path: &Path,
        limit: u64,
        cancelled: &dyn Fn() -> bool,
        progress: &mut dyn FnMut(u64, u64),
    ) -> Result<(), String> {
        if asset.size == 0 || asset.size > limit {
            return Err(format!("asset size {} is outside 1..={limit}", asset.size));
        }
        if cancelled() {
            return Err("download cancelled".into());
        }
        match fs::symlink_metadata(path) {
            Ok(_) => crate::kits::require_kind(path, false)?,
            Err(error) if error.kind() == io::ErrorKind::NotFound => {}
            Err(error) => return Err(error.to_string()),
        }
        let mut file = OpenOptions::new()
            .create(true)
            .truncate(false)
            .read(true)
            .write(true)
            .open(path)
            .map_err(|e| e.to_string())?;
        let length = file.metadata().map_err(|e| e.to_string())?.len();
        let offset = if length < asset.size { length } else { 0 };
        // The private fragment binds the listed revision to the cache; it never goes on the wire.
        let url = asset
            .url
            .split_once('#')
            .map_or(asset.url.as_str(), |(url, _)| url);
        let id = url
            .strip_prefix(&self.api_base)
            .and_then(|path| path.strip_prefix('/'))
            .filter(|id| !id.is_empty() && id.bytes().all(|byte| byte.is_ascii_digit()))
            .ok_or("invalid GitHub asset ID URL")?;
        let mut request = self
            .agent
            .get(url)
            .header(header::ACCEPT, "application/octet-stream")
            .header(header::ACCEPT_ENCODING, "identity");
        if offset != 0 {
            request = request.header(header::RANGE, format!("bytes={offset}-"));
        }
        let response = request.call().map_err(|e| e.to_string())?;
        let headers = response.headers();
        let start = match response.status().as_u16() {
            200 if !headers.contains_key(header::CONTENT_RANGE) => 0,
            206 if offset != 0 => {
                let expected = format!("bytes {offset}-{}/{}", asset.size - 1, asset.size);
                if single_header(headers, header::CONTENT_RANGE)? != Some(expected.as_str()) {
                    return Err("invalid Content-Range for the resumed download".into());
                }
                offset
            }
            code => return Err(format!("unexpected HTTP {code} for release asset {id}")),
        };
        if single_header(headers, header::CONTENT_ENCODING)?
            .is_some_and(|value| value != "identity")
        {
            return Err("unexpected Content-Encoding for release asset".into());
        }
        if single_header(headers, header::CONTENT_LENGTH)?
            .is_some_and(|value| value.parse::<u64>() != Ok(asset.size - start))
        {
            return Err("Content-Length does not match the listed asset size".into());
        }
        if start == 0 {
            file.set_len(0).map_err(|e| e.to_string())?;
        }
        use io::{Seek, SeekFrom};
        file.seek(SeekFrom::Start(start))
            .map_err(|e| e.to_string())?;
        let mut body = response.into_body().into_reader();
        let mut total = start;
        progress(total, asset.size);
        let mut buffer = [0; 64 * 1024];
        loop {
            if cancelled() {
                return Err("download cancelled".into());
            }
            let count = body.read(&mut buffer).map_err(|e| e.to_string())?;
            if count == 0 {
                break;
            }
            total += count as u64;
            if total > asset.size {
                file.set_len(start).map_err(|e| e.to_string())?;
                return Err("received more than the listed asset size".into());
            }
            file.write_all(&buffer[..count])
                .map_err(|e| e.to_string())?;
            progress(total, asset.size);
        }
        if total != asset.size {
            return Err(format!("received {total} of {} bytes", asset.size));
        }
        file.sync_all().map_err(|e| e.to_string())
    }

    fn download_file(
        &self,
        asset: &Asset,
        dest: &Path,
        cancel: &CancelToken,
        report: &mut dyn FnMut(u64, u64),
    ) -> Result<(), String> {
        let limit = match asset.name.as_str() {
            "SHA256SUMS" | "SHA256SUMS.minisig" => MAX_SUMS_BYTES,
            "fo2-kit-linux-x64-manifest.json" | "fo2-kit-win-x64-manifest.json" => {
                MAX_MANIFEST_BYTES
            }
            "fo2-kit-linux-x64.tar.zst" | "fo2-kit-win-x64.zip" => MAX_ARCHIVE_BYTES,
            LAUNCHER_LINUX | LAUNCHER_WINDOWS => MAX_LAUNCHER_BYTES,
            _ => return Err("unrecognized kit asset".into()),
        };
        if dest.file_name().and_then(|name| name.to_str()) != Some(&asset.name) {
            return Err("download destination does not match the asset name".into());
        }
        let parent = dest.parent().ok_or("download destination has no parent")?;
        crate::kits::require_kind(parent, true)?;
        let _lock = crate::kits::try_lock(&parent.join(format!("{}.lock", asset.name)))?;
        if dest.symlink_metadata().is_ok() {
            crate::kits::require_kind(dest, false)?;
        }
        // Even direct callers using the same destination after the listing changes cannot mix bytes.
        use sha2::{Digest, Sha256};
        let identity = Sha256::digest(format!("{}:{}", asset.url, asset.size));
        let partial = parent.join(format!("{}.{identity:x}.part", asset.name));
        self.one(asset, &partial, limit, &|| cancel.is_cancelled(), report)?;
        if cancel.is_cancelled() {
            return Err("download cancelled".into());
        }
        fs::rename(partial, dest).map_err(|e| format!("Publish downloaded file: {e}"))
    }
}

impl Downloader for KitDownloader {
    fn download(
        &self,
        asset: &Asset,
        dest: &Path,
        progress: &mut dyn FnMut(u64, Option<u64>),
        cancel: &CancelToken,
    ) -> Result<(), FlowError> {
        let downloader = self.clone();
        let asset = asset.clone();
        let dest = PathBuf::from(dest);
        let unread = Arc::new(Mutex::new(None));
        let update = Arc::clone(&unread);
        let name = asset.name.clone();
        run_cancellable(
            cancel,
            move |cancel| {
                downloader
                    .download_file(&asset, &dest, &cancel, &mut |done, size| {
                        if let Ok(mut slot) = update.lock() {
                            *slot = Some((done, size));
                        }
                    })
                    .map_err(|e| {
                        FlowError::new(ErrorKind::Network, format!("Download {name}: {e}"))
                    })
            },
            &mut || {
                if let Some((done, size)) = unread.lock().ok().and_then(|mut slot| slot.take()) {
                    progress(done, Some(size));
                }
            },
        )
    }
}

/// Keep the synchronous flow responsive during socket calls. A cancelled request
/// can finish its current blocking read, but cannot publish its temporary file.
pub(crate) fn run_cancellable<T: Send + 'static>(
    cancel: &CancelToken,
    job: impl FnOnce(CancelToken) -> Result<T, FlowError> + Send + 'static,
    on_tick: &mut dyn FnMut(),
) -> Result<T, FlowError> {
    if cancel.is_cancelled() {
        return Err(FlowError::cancelled());
    }
    let (send, receive) = mpsc::sync_channel(1);
    let worker_token = cancel.clone();
    std::thread::Builder::new()
        .name("kit-http".into())
        .spawn(move || {
            let _ = send.send(job(worker_token));
        })
        .map_err(|e| FlowError::new(ErrorKind::Network, format!("Start HTTP worker: {e}")))?;
    loop {
        if cancel.is_cancelled() {
            return Err(FlowError::cancelled());
        }
        match receive.recv_timeout(Duration::from_millis(50)) {
            Ok(result) => {
                on_tick();
                return if cancel.is_cancelled() {
                    Err(FlowError::cancelled())
                } else {
                    result
                };
            }
            Err(mpsc::RecvTimeoutError::Timeout) => on_tick(),
            Err(mpsc::RecvTimeoutError::Disconnected) => {
                return Err(FlowError::new(
                    ErrorKind::Network,
                    "HTTP worker stopped unexpectedly",
                ));
            }
        }
    }
}

fn single_header(headers: &HeaderMap, name: header::HeaderName) -> Result<Option<&str>, String> {
    let values = headers.get_all(&name);
    let mut values = values.iter();
    let first = values.next();
    if values.next().is_some() {
        return Err(format!("duplicate {name} header"));
    }
    first
        .map(|value| value.to_str().map_err(|_| format!("invalid {name} header")))
        .transpose()
}

#[cfg(test)]
pub(crate) mod test_server {
    use std::io::{BufRead, BufReader, Write};
    use std::net::{TcpListener, TcpStream};
    use std::thread::{self, JoinHandle};
    use std::time::{Duration, Instant};

    pub fn spawn(steps: Vec<(Vec<String>, String)>) -> (String, JoinHandle<()>) {
        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        let address = listener.local_addr().unwrap();
        let thread = thread::spawn(move || {
            listener.set_nonblocking(true).unwrap();
            for (expects, response) in steps {
                let deadline = Instant::now() + Duration::from_secs(8);
                let mut stream = loop {
                    match listener.accept() {
                        Ok((stream, _)) => break stream,
                        Err(e)
                            if e.kind() == std::io::ErrorKind::WouldBlock
                                && Instant::now() < deadline =>
                        {
                            thread::sleep(Duration::from_millis(5));
                        }
                        Err(e) => {
                            panic!("Local test server timed out waiting for {expects:?}: {e}")
                        }
                    }
                };
                stream.set_nonblocking(false).unwrap();
                let request = read_request(&stream);
                assert!(!request.contains("\nauthorization:"));
                assert!(!request.contains("\ncookie:"));
                for expected in expects {
                    assert!(
                        request.contains(&expected.to_ascii_lowercase()),
                        "{request:?} lacks {expected:?}"
                    );
                }
                stream.write_all(response.as_bytes()).unwrap();
            }
        });
        (format!("http://{address}"), thread)
    }

    pub fn read_request(stream: &TcpStream) -> String {
        stream
            .set_read_timeout(Some(Duration::from_secs(8)))
            .unwrap();
        let mut lines = BufReader::new(stream);
        let mut request = String::new();
        loop {
            let mut line = String::new();
            if lines.read_line(&mut line).unwrap() == 0 || line == "\r\n" {
                break;
            }
            request.push_str(&line.to_ascii_lowercase());
        }
        request
    }

    pub fn reply(status: &str, headers: &str, body: &str) -> String {
        format!(
            "HTTP/1.1 {status}\r\nConnection: close\r\nContent-Length: {}\r\n{headers}\r\n{body}",
            body.len()
        )
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use test_server::{read_request, reply, spawn};

    fn asset(base: &str, revision: &str) -> Asset {
        Asset {
            name: "SHA256SUMS".into(),
            url: format!("{base}/17#{revision}"),
            size: 6,
        }
    }

    fn local(base: &str) -> KitDownloader {
        KitDownloader {
            agent: http_agent(false),
            api_base: base.into(),
        }
    }

    fn call(downloader: &KitDownloader, asset: &Asset, dir: &Path) -> Result<Vec<u8>, FlowError> {
        let dest = dir.join(&asset.name);
        downloader.download(asset, &dest, &mut |_, _| {}, &CancelToken::new())?;
        Ok(fs::read(dest).unwrap())
    }

    const SHORT: &str = "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: 6\r\n\r\nabc";

    #[test]
    fn resumes_after_disconnect_and_requires_the_correct_range() {
        let (base, server) = spawn(vec![
            (
                vec![
                    "GET /17".into(),
                    "User-Agent: FlatOut2Recomp-Launcher/".into(),
                ],
                SHORT.into(),
            ),
            (
                vec!["Range: bytes=3-".into()],
                reply(
                    "206 Partial Content",
                    "Content-Range: bytes 0-2/6\r\n",
                    "def",
                ),
            ),
            (
                vec!["Range: bytes=3-".into()],
                reply(
                    "206 Partial Content",
                    "Content-Range: bytes 3-5/6\r\n",
                    "def",
                ),
            ),
        ]);
        let dir = tempfile::tempdir().unwrap();
        let downloader = local(&base);
        let asset = asset(&base, "rev");
        assert!(call(&downloader, &asset, dir.path()).is_err());
        assert!(call(&downloader, &asset, dir.path())
            .unwrap_err()
            .message
            .contains("Content-Range"));
        assert_eq!(call(&downloader, &asset, dir.path()).unwrap(), b"abcdef");
        server.join().unwrap();
    }

    #[test]
    fn server_ignoring_range_restarts_file() {
        let (base, server) = spawn(vec![
            (vec![], SHORT.into()),
            (
                vec!["Range: bytes=3-".into()],
                reply("200 OK", "", "ghijkl"),
            ),
        ]);
        let dir = tempfile::tempdir().unwrap();
        let downloader = local(&base);
        let asset = asset(&base, "rev");
        assert!(call(&downloader, &asset, dir.path()).is_err());
        assert_eq!(call(&downloader, &asset, dir.path()).unwrap(), b"ghijkl");
        server.join().unwrap();
    }

    #[test]
    fn launcher_download_resumes_and_has_its_own_cap() {
        let (base, server) = spawn(vec![
            (vec!["GET /17".into()], SHORT.into()),
            (
                vec!["Range: bytes=3-".into()],
                reply(
                    "206 Partial Content",
                    "Content-Range: bytes 3-5/6\r\n",
                    "def",
                ),
            ),
        ]);
        let dir = tempfile::tempdir().unwrap();
        let download = local(&base);
        let launcher = Asset {
            name: LAUNCHER_WINDOWS.into(),
            ..asset(&base, "launcher-revision")
        };
        assert!(call(&download, &launcher, dir.path()).is_err());
        assert_eq!(call(&download, &launcher, dir.path()).unwrap(), b"abcdef");
        let oversized = Asset {
            size: MAX_LAUNCHER_BYTES + 1,
            ..launcher
        };
        assert!(call(&download, &oversized, dir.path())
            .unwrap_err()
            .message
            .contains("outside"));
        server.join().unwrap();
    }

    #[test]
    fn changed_asset_identity_does_not_resume_old_bytes() {
        let (base, server) = spawn(vec![
            (vec!["GET /17".into()], SHORT.into()),
            (vec!["GET /18".into()], reply("200 OK", "", "ghijkl")),
            (
                vec!["GET /17".into(), "Range: bytes=3-".into()],
                reply(
                    "206 Partial Content",
                    "Content-Range: bytes 3-5/6\r\n",
                    "def",
                ),
            ),
        ]);
        let dir = tempfile::tempdir().unwrap();
        let downloader = local(&base);
        let original = asset(&base, "rev");
        assert!(call(&downloader, &original, dir.path()).is_err());
        let replacement = Asset {
            url: format!("{base}/18#later"),
            ..original.clone()
        };
        assert_eq!(
            call(&downloader, &replacement, dir.path()).unwrap(),
            b"ghijkl"
        );
        assert_eq!(call(&downloader, &original, dir.path()).unwrap(), b"abcdef");
        server.join().unwrap();
    }

    #[test]
    fn response_size_and_hard_cap_are_independent() {
        let chunks = "HTTP/1.1 200 OK\r\nConnection: close\r\nTransfer-Encoding: chunked\r\n\r\n7\r\nabcdefg\r\n0\r\n\r\n";
        let (base, server) = spawn(vec![
            (vec![], reply("200 OK", "", "abcdefg")),
            (vec![], chunks.into()),
        ]);
        let dir = tempfile::tempdir().unwrap();
        let downloader = local(&base);
        let oversized = Asset {
            size: MAX_SUMS_BYTES + 1,
            ..asset(&base, "rev")
        };
        assert!(call(&downloader, &oversized, dir.path())
            .unwrap_err()
            .message
            .contains("outside"));
        assert!(call(&downloader, &asset(&base, "rev"), dir.path())
            .unwrap_err()
            .message
            .contains("Content-Length"));
        assert!(call(&downloader, &asset(&base, "rev"), dir.path())
            .unwrap_err()
            .message
            .contains("more than the listed asset size"));
        assert!(!dir.path().join("SHA256SUMS").exists());
        server.join().unwrap();
    }

    #[test]
    fn production_agent_rejects_plain_http_and_limits_redirects() {
        let error = http_agent(true)
            .get("http://127.0.0.1:1/")
            .call()
            .unwrap_err();
        assert!(matches!(error, ureq::Error::RequireHttpsOnly(_)));
        let mut steps = Vec::new();
        for id in 17..=22 {
            steps.push((
                vec![format!("GET /{id}")],
                reply("302 Found", &format!("Location: /{}\r\n", id + 1), ""),
            ));
        }
        let (base, server) = spawn(steps);
        let dir = tempfile::tempdir().unwrap();
        assert!(call(&local(&base), &asset(&base, "rev"), dir.path()).is_err());
        server.join().unwrap();
    }

    #[test]
    fn cancellation_returns_during_a_blocked_download() {
        use std::{net::TcpListener, thread, time::Instant};

        let listener = TcpListener::bind("127.0.0.1:0").unwrap();
        let base = format!("http://{}", listener.local_addr().unwrap());
        let (started, receiving) = mpsc::sync_channel(1);
        let (done, release) = mpsc::sync_channel(1);
        let cancel = CancelToken::new();
        let worker_cancel = cancel.clone();
        let server = thread::spawn(move || {
            let (mut stream, _) = listener.accept().unwrap();
            read_request(&stream);
            started.send(()).unwrap();
            release.recv_timeout(Duration::from_secs(5)).unwrap();
            let _ = stream.write_all(reply("200 OK", "", "abcdef").as_bytes());
        });
        let canceller = thread::spawn(move || {
            receiving.recv_timeout(Duration::from_secs(8)).unwrap();
            let start = Instant::now();
            worker_cancel.cancel();
            start
        });
        let dir = tempfile::tempdir().unwrap();
        let dest = dir.path().join("SHA256SUMS");
        let error = local(&base)
            .download(&asset(&base, "rev"), &dest, &mut |_, _| {}, &cancel)
            .unwrap_err();
        assert_eq!(error.kind, ErrorKind::Cancelled);
        assert!(canceller.join().unwrap().elapsed() < Duration::from_millis(250));
        assert!(!dest.exists());
        done.send(()).unwrap();
        server.join().unwrap();
    }
}
