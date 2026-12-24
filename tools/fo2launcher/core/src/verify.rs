//! Strict checksums and manifest verification for downloaded kits and reuse.

use crate::download::{read_limited, MAX_ARCHIVE_BYTES, MAX_MANIFEST_BYTES, MAX_SUMS_BYTES};
use crate::extract::{checked_name, unpack};
use crate::feed::{commit_sha, lowercase_hex};
use crate::flow::{Asset, CancelToken, ErrorKind, FlowError, KitId, KitVerifier, Release, Staging};
use crate::kits::require_kind;
use crate::sig::TrustedKey;
use serde::{de, Deserialize, Deserializer};
use sha2::{Digest, Sha256};
use std::collections::{BTreeMap, HashSet};
use std::fs::{self, File};
use std::io::{Read, Seek};
use std::path::Path;

const MAX_FILES: usize = 100_000;

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum KitPlatform {
    Linux,
    Windows,
}

impl KitPlatform {
    pub fn running() -> Self {
        if cfg!(windows) {
            Self::Windows
        } else {
            Self::Linux
        }
    }

    pub fn from_name(name: &str) -> Result<Self, String> {
        match name {
            "linux-x64" => Ok(Self::Linux),
            "win-x64" => Ok(Self::Windows),
            _ => Err(format!("Unsupported kit platform {name:?}")),
        }
    }

    pub fn name(self) -> &'static str {
        match self {
            Self::Linux => "linux-x64",
            Self::Windows => "win-x64",
        }
    }

    pub fn archive_name(self) -> &'static str {
        match self {
            Self::Linux => "fo2-kit-linux-x64.tar.zst",
            Self::Windows => "fo2-kit-win-x64.zip",
        }
    }

    pub fn manifest_name(self) -> &'static str {
        match self {
            Self::Linux => "fo2-kit-linux-x64-manifest.json",
            Self::Windows => "fo2-kit-win-x64-manifest.json",
        }
    }
}

#[derive(Deserialize)]
#[serde(deny_unknown_fields)]
struct Manifest {
    kit_version: u32,
    git_commit: String,
    platform: String,
    dry_run: bool,
    #[serde(deserialize_with = "unique_files")]
    files: BTreeMap<String, String>,
}

fn unique_files<'de, D: Deserializer<'de>>(de: D) -> Result<BTreeMap<String, String>, D::Error> {
    struct UniqueFiles;
    impl<'de> de::Visitor<'de> for UniqueFiles {
        type Value = BTreeMap<String, String>;
        fn expecting(&self, out: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
            out.write_str("a map of distinct kit paths to SHA-256 digests")
        }
        fn visit_map<A: de::MapAccess<'de>>(self, mut map: A) -> Result<Self::Value, A::Error> {
            let mut files = BTreeMap::new();
            while let Some((name, digest)) = map.next_entry::<String, String>()? {
                if files.len() == MAX_FILES {
                    return Err(de::Error::custom("manifest file count exceeds the limit"));
                }
                if files.insert(name.clone(), digest).is_some() {
                    return Err(de::Error::custom(format!(
                        "duplicate manifest path {name:?}"
                    )));
                }
            }
            Ok(files)
        }
    }
    de.deserialize_map(UniqueFiles)
}

fn digest_ok(value: &str) -> bool {
    value.len() == 64 && lowercase_hex(value)
}

fn parse_manifest(bytes: &[u8], id: &KitId) -> Result<Manifest, String> {
    let manifest: Manifest =
        serde_json::from_slice(bytes).map_err(|e| format!("Kit manifest JSON: {e}"))?;
    if manifest.kit_version != 1 {
        return Err(format!("Unsupported kit_version {}", manifest.kit_version));
    }
    if manifest.platform != id.platform {
        return Err(format!(
            "Kit platform {:?} does not match {:?}",
            manifest.platform, id.platform
        ));
    }
    if manifest.dry_run {
        return Err("Kit manifest is a dry run".into());
    }
    if !commit_sha(&manifest.git_commit) || manifest.git_commit != id.git_commit {
        return Err("Kit manifest git_commit does not match the release tag".into());
    }
    if manifest.files.contains_key("manifest.json") {
        return Err("Kit manifest must not list itself".into());
    }
    for (name, digest) in &manifest.files {
        checked_name(name.as_bytes(), false).map_err(|e| format!("Kit manifest path: {e}"))?;
        if !digest_ok(digest) {
            return Err(format!("Invalid SHA-256 for manifest file {name:?}"));
        }
    }
    Ok(manifest)
}

fn read_file(path: &Path, max: u64) -> Result<Vec<u8>, String> {
    require_kind(path, false)?;
    let file = File::open(path).map_err(|e| format!("Open {}: {e}", path.display()))?;
    read_limited(file, max).map_err(|e| format!("Read {}: {e}", path.display()))
}

pub(crate) fn parse_sums(bytes: &[u8]) -> Result<BTreeMap<&str, &str>, String> {
    let text = std::str::from_utf8(bytes).map_err(|_| "SHA256SUMS is not UTF-8")?;
    let mut entries = BTreeMap::new();
    for (index, line) in text.lines().enumerate() {
        let invalid = || format!("Invalid SHA256SUMS line {}", index + 1);
        let (digest, name) = line.split_once("  ").ok_or_else(invalid)?;
        if !digest_ok(digest)
            || name.contains('/')
            || name.chars().any(char::is_whitespace)
            || checked_name(name.as_bytes(), false).is_err()
        {
            return Err(invalid());
        }
        if entries.insert(name, digest).is_some() {
            return Err(format!("Duplicate SHA256SUMS entry {name:?}"));
        }
    }
    if entries.is_empty() {
        return Err("SHA256SUMS has no entries".into());
    }
    Ok(entries)
}

pub(crate) fn launcher_magic(file: &mut File) -> std::io::Result<()> {
    use std::io::{Seek, SeekFrom};
    let invalid = || std::io::Error::other("Invalid launcher file format");
    file.rewind()?;
    if cfg!(windows) {
        let mut dos = [0; 64];
        file.read_exact(&mut dos)?;
        if &dos[..2] != b"MZ" {
            return Err(invalid());
        }
        let offset = u32::from_le_bytes(dos[60..64].try_into().unwrap());
        file.seek(SeekFrom::Start(u64::from(offset)))?;
        let mut pe = [0; 6];
        file.read_exact(&mut pe)?;
        if &pe != b"PE\0\0\x64\x86" {
            return Err(invalid());
        }
    } else {
        let mut elf = [0; 11];
        file.read_exact(&mut elf)?;
        if &elf[..4] != b"\x7fELF" || &elf[8..] != b"AI\x02" {
            return Err(invalid());
        }
    }
    Ok(())
}

fn check_cancel(cancel: &CancelToken) -> Result<(), String> {
    if cancel.is_cancelled() {
        Err("Kit verification cancelled".into())
    } else {
        Ok(())
    }
}

fn hash_file(reader: &mut File, max: u64, cancel: &CancelToken) -> Result<String, String> {
    let mut digest = Sha256::new();
    let mut remaining = max;
    let mut buffer = [0; 64 * 1024];
    loop {
        check_cancel(cancel)?;
        let count = reader.read(&mut buffer).map_err(|e| e.to_string())?;
        if count == 0 {
            break;
        }
        remaining = remaining
            .checked_sub(count as u64)
            .ok_or("file exceeds the size limit")?;
        digest.update(&buffer[..count]);
    }
    Ok(format!("{:x}", digest.finalize()))
}

fn check_tree(root: &Path, manifest: &Manifest, cancel: &CancelToken) -> Result<(), String> {
    require_kind(root, true)?;
    let mut seen = HashSet::new();
    let mut paths = 0;
    let mut total = 0u64;
    let mut directories = vec![root.to_path_buf()];
    while let Some(dir) = directories.pop() {
        for item in
            fs::read_dir(&dir).map_err(|e| format!("Read kit directory {}: {e}", dir.display()))?
        {
            check_cancel(cancel)?;
            paths += 1;
            if paths > MAX_FILES + 1 {
                return Err("Kit payload path count exceeds the limit".into());
            }
            let item = item.map_err(|e| format!("Read kit directory entry: {e}"))?;
            let path = item.path();
            if item.file_type().map_err(|e| e.to_string())?.is_dir() {
                require_kind(&path, true)?;
                directories.push(path);
                continue;
            }
            require_kind(&path, false)?;
            let relative = path.strip_prefix(root).map_err(|e| e.to_string())?;
            let name = relative
                .to_str()
                .ok_or("Kit payload filename is not UTF-8")?
                .replace(std::path::MAIN_SEPARATOR, "/");
            if name == "manifest.json" {
                continue;
            }
            let expected = manifest
                .files
                .get(&name)
                .ok_or_else(|| format!("Unlisted kit file {name:?}"))?;
            seen.insert(name.clone());
            let mut file = File::open(&path).map_err(|e| format!("Open kit file {name:?}: {e}"))?;
            let size = file.metadata().map_err(|e| e.to_string())?.len();
            total = total
                .checked_add(size)
                .filter(|total| *total <= 4 * 1024 * 1024 * 1024)
                .ok_or("Kit payload total exceeds the limit")?;
            if hash_file(&mut file, size.min(512 * 1024 * 1024), cancel)
                .map_err(|e| format!("Read kit file {name:?}: {e}"))?
                != *expected
            {
                return Err(format!("SHA-256 mismatch for kit file {name:?}"));
            }
        }
    }
    if let Some(name) = manifest.files.keys().find(|name| !seen.contains(*name)) {
        return Err(format!("Missing kit file {name:?}"));
    }
    Ok(())
}

pub(crate) fn checked_installed(
    root: &Path,
    id: &KitId,
    cancel: &CancelToken,
    expected_manifest: Option<&str>,
) -> Result<String, String> {
    require_kind(root, true)?;
    let bytes = read_file(&root.join("manifest.json"), MAX_MANIFEST_BYTES)?;
    let digest = format!("{:x}", Sha256::digest(&bytes));
    if expected_manifest.is_some_and(|expected| expected != digest) {
        return Err("Installed kit manifest differs from the verified manifest".into());
    }
    let manifest = parse_manifest(&bytes, id)?;
    check_tree(root, &manifest, cancel)?;
    Ok(digest)
}

/// Verifies kits against the release's `SHA256SUMS`, which must carry a valid signature from `key` first.
#[derive(Default)]
pub struct ArchiveKitVerifier {
    key: TrustedKey,
}

impl ArchiveKitVerifier {
    /// A verifier that trusts `key` instead of the compiled-in release key (tests).
    pub fn with_key(key: TrustedKey) -> Self {
        Self { key }
    }

    fn check(
        &self,
        id: &KitId,
        downloads: &Path,
        staging: &Staging,
        cancel: &CancelToken,
    ) -> Result<(), String> {
        let platform = KitPlatform::from_name(&id.platform)?;
        for file in [downloads, &staging.path] {
            require_kind(file, true)?;
        }
        let sums = read_file(&downloads.join("SHA256SUMS"), MAX_SUMS_BYTES)?;
        // The signature comes first: no hash from SHA256SUMS is looked at before it verifies.
        let signature = read_file(&downloads.join("SHA256SUMS.minisig"), MAX_SUMS_BYTES)
            .map_err(|e| format!("SHA256SUMS.minisig: {e}"))?;
        self.key.verify_sums(&sums, &signature)?;
        let sums = parse_sums(&sums)?;
        let expected = |name| {
            sums.get(name)
                .ok_or_else(|| format!("SHA256SUMS is missing {name}"))
        };
        let external = read_file(
            &downloads.join(platform.manifest_name()),
            MAX_MANIFEST_BYTES,
        )?;
        if format!("{:x}", Sha256::digest(&external)) != *expected(platform.manifest_name())? {
            return Err("SHA-256 mismatch for external kit manifest".into());
        }
        let manifest = parse_manifest(&external, id)?;
        let archive = downloads.join(platform.archive_name());
        require_kind(&archive, false)?;
        let mut file = File::open(archive).map_err(|e| format!("Open kit archive: {e}"))?;
        let len = file.metadata().map_err(|e| e.to_string())?.len();
        if len == 0 || len > MAX_ARCHIVE_BYTES {
            return Err("Kit archive size exceeds the hard limit or is zero".into());
        }
        if hash_file(&mut file, MAX_ARCHIVE_BYTES, cancel)
            .map_err(|e| format!("Hash kit archive: {e}"))?
            != *expected(platform.archive_name())?
        {
            return Err("SHA-256 mismatch for kit archive".into());
        }
        file.rewind()
            .map_err(|e| format!("Rewind kit archive: {e}"))?;
        unpack(file, platform, &staging.path, &|| cancel.is_cancelled())?;
        let internal = read_file(&staging.path.join("manifest.json"), MAX_MANIFEST_BYTES)?;
        if internal != external {
            return Err(
                "Kit archive manifest is not byte-identical to the external manifest".into(),
            );
        }
        check_tree(&staging.path, &manifest, cancel)
    }
}

impl KitVerifier for ArchiveKitVerifier {
    fn needed_assets(&self, release: &Release, id: &KitId) -> Result<Vec<Asset>, FlowError> {
        let verify = |message| FlowError::new(ErrorKind::Verify, message);
        let platform = KitPlatform::from_name(&id.platform).map_err(verify)?;
        let mut names = HashSet::new();
        for asset in &release.assets {
            if !names.insert(&asset.name) {
                return Err(verify(format!("Duplicate release asset {:?}", asset.name)));
            }
        }
        [
            platform.archive_name(),
            platform.manifest_name(),
            "SHA256SUMS",
            "SHA256SUMS.minisig",
        ]
        .into_iter()
        .map(|name| {
            release
                .assets
                .iter()
                .find(|asset| asset.name == name)
                .cloned()
                .ok_or_else(|| verify(format!("Release {} is missing asset {name}", release.tag)))
        })
        .collect()
    }

    fn verify_and_extract(
        &self,
        release: &Release,
        id: &KitId,
        downloads: &Path,
        staging: &Staging,
        cancel: &CancelToken,
    ) -> Result<(), FlowError> {
        self.needed_assets(release, id)?;
        if !commit_sha(&release.git_commit) || release.git_commit != id.git_commit {
            return Err(FlowError::new(
                ErrorKind::Verify,
                "Kit identity does not match the resolved release",
            ));
        }
        self.check(id, downloads, staging, cancel).map_err(|e| {
            if cancel.is_cancelled() {
                FlowError::cancelled()
            } else {
                FlowError::new(ErrorKind::Verify, e)
            }
        })
    }
}
