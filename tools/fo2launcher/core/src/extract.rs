//! Structured inspection and bounded, regular-file-only extraction into staging.

use crate::kits::require_kind;
use crate::verify::KitPlatform;
use icu_casemap::CaseMapper;
use icu_normalizer::DecomposingNormalizer;
use std::collections::{hash_map::Entry, HashMap};
use std::fs::{self, File, OpenOptions};
use std::io::{Read, Seek, SeekFrom, Write};
use std::path::Path;
use zip::unstable::read::ZipIterable;

const MAX_PATH_BYTES: usize = 1024;
const MAX_PAX_BYTES: u64 = 16 * 1024;
const MAX_ZIP_DIRECTORY: u64 = 64 * 1024 * 1024;

#[derive(Clone, Copy)]
struct Limits {
    entry: u64,
    total: u64,
    count: usize,
    ratio: u64,
}

const LIMITS: Limits = Limits {
    entry: 512 * 1024 * 1024,
    total: 4 * 1024 * 1024 * 1024,
    count: 100_000,
    ratio: 1_000,
};

pub(crate) fn unpack(
    file: File,
    platform: KitPlatform,
    root: &Path,
    cancelled: &dyn Fn() -> bool,
) -> Result<(), String> {
    unpack_with_limits(file, platform, root, cancelled, LIMITS)
}

fn unpack_with_limits(
    file: File,
    platform: KitPlatform,
    root: &Path,
    cancelled: &dyn Fn() -> bool,
    limits: Limits,
) -> Result<(), String> {
    require_kind(root, true)?;
    if fs::read_dir(root)
        .map_err(|e| e.to_string())?
        .next()
        .is_some()
    {
        return Err("Kit staging directory is not empty".into());
    }
    let mut extraction = Extraction {
        root,
        cancelled,
        limits,
        paths: HashMap::new(),
        count: 0,
        total: 0,
    };
    match platform {
        KitPlatform::Linux => extraction.tar(file),
        KitPlatform::Windows => extraction.zip(file),
    }
}

pub(crate) fn checked_name(raw: &[u8], directory: bool) -> Result<&str, String> {
    let name = std::str::from_utf8(raw).map_err(|_| "Archive path is not UTF-8")?;
    let value = if directory {
        name.strip_suffix('/').unwrap_or(name)
    } else {
        name
    };
    if value.len() > MAX_PATH_BYTES || value.split('/').count() > 64 {
        return Err("Archive path is too long".into());
    }
    for part in value.split('/') {
        if part.is_empty()
            || part.ends_with(['.', ' '])
            || part.chars().any(|c| {
                c.is_control() || matches!(c, '\\' | ':' | '<' | '>' | '"' | '|' | '?' | '*')
            })
        {
            return Err(format!("Unsafe archive path {name:?}"));
        }
        let stem = part
            .split('.')
            .next()
            .unwrap_or_default()
            .trim_end_matches(' ')
            .to_ascii_uppercase();
        let reserved = matches!(
            stem.as_str(),
            "CON" | "NUL" | "PRN" | "AUX" | "CONIN$" | "CONOUT$"
        ) || (stem.starts_with("COM") || stem.starts_with("LPT"))
            && matches!(
                &stem[3..],
                "1" | "2" | "3" | "4" | "5" | "6" | "7" | "8" | "9" | "¹" | "²" | "³"
            );
        if reserved || part.len() > 255 {
            return Err(format!(
                "Reserved or oversized archive path component in {name:?}"
            ));
        }
    }
    Ok(value)
}

#[derive(Clone, Copy, Eq, PartialEq)]
enum Kind {
    Directory,
    File,
}

struct Seen {
    original: String,
    kind: Kind,
    explicit: bool,
}

struct Extraction<'a> {
    root: &'a Path,
    cancelled: &'a dyn Fn() -> bool,
    limits: Limits,
    paths: HashMap<String, Seen>,
    count: usize,
    total: u64,
}

impl Extraction<'_> {
    fn check_cancelled(&self) -> Result<(), String> {
        if (self.cancelled)() {
            Err("Kit extraction cancelled".into())
        } else {
            Ok(())
        }
    }

    fn count_entry(&mut self) -> Result<(), String> {
        self.check_cancelled()?;
        self.count += 1;
        if self.count > self.limits.count {
            return Err("Archive entry count exceeds the limit".into());
        }
        Ok(())
    }

    fn register(&mut self, name: &str, kind: Kind, explicit: bool) -> Result<bool, String> {
        let nfd = DecomposingNormalizer::new_nfd();
        let normalized = nfd.normalize(name);
        let folded = CaseMapper::new().fold_string(&normalized);
        let key = nfd.normalize(&folded).into_owned();
        match self.paths.entry(key) {
            Entry::Vacant(slot) => {
                slot.insert(Seen {
                    original: name.into(),
                    kind,
                    explicit,
                });
                if self.paths.len() > self.limits.count {
                    return Err("Archive path count exceeds the limit".into());
                }
                Ok(true)
            }
            Entry::Occupied(mut slot) => {
                let seen = slot.get_mut();
                if seen.original != name || seen.kind != kind || (seen.explicit && explicit) {
                    return Err(format!(
                        "Duplicate, colliding or conflicting archive path {name:?}"
                    ));
                }
                seen.explicit |= explicit;
                Ok(false)
            }
        }
    }

    fn write_entry(
        &mut self,
        raw: &[u8],
        kind: Kind,
        size: u64,
        executable: bool,
        mut reader: impl Read,
    ) -> Result<(), String> {
        let name = checked_name(raw, kind == Kind::Directory)?;
        if size > self.limits.entry || (kind == Kind::Directory && size != 0) {
            return Err(format!("Invalid or oversized archive entry {name:?}"));
        }
        self.total = self
            .total
            .checked_add(size)
            .filter(|total| *total <= self.limits.total)
            .ok_or("Archive uncompressed total exceeds the limit")?;
        for (index, _) in name.match_indices('/') {
            self.directory(&name[..index], false)?;
        }
        if kind == Kind::Directory {
            return self.directory(name, true);
        }
        self.register(name, kind, true)?;
        let dest = self.root.join(name);
        let mut file = OpenOptions::new()
            .write(true)
            .create_new(true)
            .open(&dest)
            .map_err(|e| format!("Create kit file {name:?}: {e}"))?;
        let mut remaining = size;
        let mut buffer = [0; 64 * 1024];
        loop {
            self.check_cancelled()?;
            let count = reader
                .read(&mut buffer)
                .map_err(|e| format!("Read kit entry {name:?}: {e}"))?;
            if count == 0 {
                break;
            }
            remaining = remaining
                .checked_sub(count as u64)
                .ok_or_else(|| format!("Archive entry {name:?} exceeds its declared size"))?;
            file.write_all(&buffer[..count])
                .map_err(|e| format!("Write kit file {name:?}: {e}"))?;
        }
        if remaining != 0 {
            return Err(format!("Archive entry {name:?} is shorter than declared"));
        }
        #[cfg(unix)]
        {
            use std::os::unix::fs::PermissionsExt;
            file.set_permissions(fs::Permissions::from_mode(if executable {
                0o755
            } else {
                0o644
            }))
            .map_err(|e| format!("Set permissions on kit file {name:?}: {e}"))?;
        }
        #[cfg(not(unix))]
        let _ = executable;
        Ok(())
    }

    fn directory(&mut self, name: &str, explicit: bool) -> Result<(), String> {
        let path = self.root.join(name);
        if self.register(name, Kind::Directory, explicit)? {
            fs::create_dir(&path).map_err(|e| format!("Create kit directory {name:?}: {e}"))?;
        } else {
            require_kind(&path, true)?;
        }
        Ok(())
    }

    fn zip(&mut self, file: File) -> Result<(), String> {
        let fail = |e| format!("ZIP archive: {e}");
        let archive_size = file.metadata().map_err(|e| e.to_string())?.len();
        let mut local = file.try_clone().map_err(|e| e.to_string())?;
        {
            let mut directory =
                ZipIterable::try_new(&mut local, Default::default()).map_err(fail)?;
            if directory.len() > self.limits.count {
                return Err("ZIP archive entry count exceeds the limit".into());
            }
            if let Some(first) = directory.files().map_err(fail)?.next() {
                let first = first.map_err(fail)?;
                if archive_size.saturating_sub(first.central_header_start()) > MAX_ZIP_DIRECTORY {
                    return Err("ZIP central directory exceeds the size limit".into());
                }
            } else {
                return Err("ZIP archive has no entries".into());
            }
        }
        let mut archive = zip::ZipArchive::new(file).map_err(fail)?;
        archive.validate_header_consistency().map_err(fail)?;
        for index in 0..archive.len() {
            self.count_entry()?;
            let metadata = archive.by_index_data(index).map_err(fail)?;
            check_zip_local(&mut local, metadata.header_start(), metadata.name_raw())?;
            let mut entry = archive.by_index(index).map_err(fail)?;
            let mode = entry.unix_mode().unwrap_or(0);
            if entry.encrypted()
                || !matches!(
                    entry.compression(),
                    zip::CompressionMethod::Stored | zip::CompressionMethod::Deflated
                )
                || entry.external_attributes() & 0x400 != 0
                || entry.extra_data_fields().any(|field| {
                    !matches!(
                        field,
                        zip::ExtraField::Zip64ExtendedInformation(_)
                            | zip::ExtraField::ExtendedTimestamp(_)
                    )
                })
            {
                return Err("ZIP entry has unsupported encryption, compression or metadata (links and special entries are forbidden)".into());
            }
            let kind = match (mode & 0o170000, entry.is_dir(), entry.is_symlink()) {
                (0 | 0o040000, true, false) => Kind::Directory,
                (0 | 0o100000, false, false) => Kind::File,
                _ => return Err("ZIP link, special file or inconsistent entry type".into()),
            };
            if entry.size() > entry.compressed_size().saturating_mul(self.limits.ratio) {
                return Err("ZIP entry compression ratio exceeds the limit".into());
            }
            let name = entry.name_raw().to_vec();
            self.write_entry(&name, kind, entry.size(), mode & 0o111 != 0, &mut entry)?;
        }
        Ok(())
    }

    fn tar(&mut self, file: File) -> Result<(), String> {
        let compressed_size = file.metadata().map_err(|e| e.to_string())?.len();
        let budget = self
            .limits
            .total
            .min(compressed_size.saturating_mul(self.limits.ratio));
        let decoder = ruzstd::decoding::StreamingDecoder::new(file)
            .map_err(|e| format!("Zstandard frame: {e}"))?;
        let mut archive = tar::Archive::new(decoder.take(budget + 1));
        let mut pax_name = None;
        let mut pending_pax = false;
        for entry in archive
            .entries()
            .map_err(|e| format!("TAR archive: {e}"))?
            .raw(true)
        {
            self.count_entry()?;
            let mut entry = entry.map_err(|e| format!("TAR entry: {e}"))?;
            let entry_type = entry.header().entry_type();
            if entry_type.is_pax_local_extensions() {
                if pending_pax || entry.size() > MAX_PAX_BYTES || entry.size() > self.limits.entry {
                    return Err("Duplicate or oversized TAR PAX metadata".into());
                }
                pending_pax = true;
                if let Some(fields) = entry
                    .pax_extensions()
                    .map_err(|e| format!("TAR PAX metadata: {e}"))?
                {
                    for field in fields {
                        let field = field.map_err(|e| format!("TAR PAX field: {e}"))?;
                        match field.key_bytes() {
                            b"path" if pax_name.is_none() => {
                                pax_name = Some(field.value_bytes().to_vec())
                            }
                            b"mtime" | b"atime" | b"ctime" | b"uid" | b"gid" | b"uname"
                            | b"gname" => {}
                            _ => {
                                return Err("Unsupported, duplicate or unsafe TAR PAX field".into())
                            }
                        }
                    }
                }
                continue;
            }
            let kind = if entry_type.is_file() {
                Kind::File
            } else if entry_type.is_dir() {
                Kind::Directory
            } else {
                return Err(format!(
                    "TAR links and special entries are forbidden ({entry_type:?})"
                ));
            };
            let name = pax_name
                .take()
                .unwrap_or_else(|| entry.path_bytes().into_owned());
            pending_pax = false;
            let size = entry.size();
            let mode = entry
                .header()
                .mode()
                .map_err(|e| format!("Invalid TAR mode: {e}"))?;
            self.write_entry(&name, kind, size, mode & 0o111 != 0, &mut entry)?;
        }
        if pending_pax {
            return Err("TAR PAX metadata has no following entry".into());
        }
        let mut reader = archive.into_inner();
        let mut zeros = 0;
        let mut buffer = [0; 8192];
        loop {
            self.check_cancelled()?;
            let count = reader
                .read(&mut buffer)
                .map_err(|e| format!("Read TAR terminator: {e}"))?;
            if reader.limit() == 0 {
                return Err("TAR uncompressed total or compression ratio exceeds the limit".into());
            }
            if buffer[..count].iter().any(|&byte| byte != 0) {
                return Err("Unexpected data after TAR end marker".into());
            }
            if count == 0 {
                break;
            }
            zeros += count;
        }
        if zeros < 512 {
            return Err("TAR end marker is truncated".into());
        }
        let decoder = reader.into_inner();
        if decoder.decoder.get_checksum_from_data() != decoder.decoder.get_calculated_checksum()
            && decoder.decoder.get_checksum_from_data().is_some()
        {
            return Err("Zstandard frame checksum mismatch".into());
        }
        if decoder
            .into_inner()
            .read(&mut [0])
            .map_err(|e| e.to_string())?
            != 0
        {
            return Err("Unexpected data after Zstandard frame".into());
        }
        Ok(())
    }
}

fn check_zip_local(file: &mut File, offset: u64, expected_name: &[u8]) -> Result<(), String> {
    use zip::unstable::format::blocks::ZipLocalEntryBlock;

    let read = |e| format!("ZIP local header: {e}");
    file.seek(SeekFrom::Start(offset)).map_err(read)?;
    let header = ZipLocalEntryBlock::parse(file).map_err(|e| format!("ZIP local header: {e}"))?;
    let mut name = vec![0; usize::from(header.file_name_length)];
    file.read_exact(&mut name).map_err(read)?;
    if name != expected_name {
        return Err("ZIP local and central entry names differ".into());
    }
    let mut extra = vec![0; usize::from(header.extra_field_length)];
    file.read_exact(&mut extra).map_err(read)?;
    let mut fields = extra.as_slice();
    while !fields.is_empty() {
        let [lo, hi, len_lo, len_hi, remainder @ ..] = fields else {
            return Err("Truncated ZIP local extra field".into());
        };
        let id = u16::from_le_bytes([*lo, *hi]);
        let length = usize::from(u16::from_le_bytes([*len_lo, *len_hi]));
        if !matches!(id, 0x0001 | 0x5455) {
            return Err(
                "ZIP local extra field is unsupported (links and special entries are forbidden)"
                    .into(),
            );
        }
        fields = remainder
            .get(length..)
            .ok_or("Truncated ZIP local extra field data")?;
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::io::Cursor;

    fn tar(entries: &[(&[u8], tar::EntryType, u32, &[u8])]) -> Vec<u8> {
        let mut writer = tar::Builder::new(Vec::new());
        for &(name, kind, mode, data) in entries {
            let mut header = tar::Header::new_ustar();
            header.as_mut_bytes()[..name.len()].copy_from_slice(name);
            header.set_entry_type(kind);
            header.set_size(data.len() as u64);
            header.set_mode(mode);
            header.set_cksum();
            writer.append(&header, data).unwrap();
        }
        let tar = writer.into_inner().unwrap();
        ruzstd::encoding::compress_to_vec(
            tar.as_slice(),
            ruzstd::encoding::CompressionLevel::Fastest,
        )
    }

    fn zip(entries: &[(&str, &[u8])], deflate: bool) -> Vec<u8> {
        let mut writer = zip::ZipWriter::new(Cursor::new(Vec::new()));
        for &(name, data) in entries {
            let options = zip::write::SimpleFileOptions::default().compression_method(if deflate {
                zip::CompressionMethod::Deflated
            } else {
                zip::CompressionMethod::Stored
            });
            writer.start_file(name, options).unwrap();
            writer.write_all(data).unwrap();
        }
        writer.finish().unwrap().into_inner()
    }

    fn run(
        platform: KitPlatform,
        archive: &[u8],
        limits: Limits,
    ) -> Result<tempfile::TempDir, String> {
        let mut file = tempfile::tempfile().unwrap();
        file.write_all(archive).unwrap();
        file.rewind().unwrap();
        let output = tempfile::tempdir().unwrap();
        unpack_with_limits(file, platform, output.path(), &|| false, limits)?;
        Ok(output)
    }

    #[test]
    fn tar_rejects_nonportable_paths_and_path_aliases() {
        let file = tar::EntryType::Regular;
        let bad_names: &[&[u8]] = &[
            b"/absolute",
            b"../parent",
            b"a/../parent",
            b"a/./alias",
            b"a//alias",
            b"C:/drive",
            b"\\\\server\\share",
            b"file:stream",
            b"d/NUL.txt",
            b"COM1",
            "LPT¹".as_bytes(),
            b"CON .txt",
            b"a/trailing.",
            b"a/trailing ",
            b"a/COM2/b",
            b"a\\separator",
            b"x\xff",
            b"file?name",
            b"safe/",
        ];
        for name in bad_names {
            let bytes = tar(&[(name, file, 0o644, b"data")]);
            let error = run(KitPlatform::Linux, &bytes, LIMITS).unwrap_err();
            assert!(
                error.contains("archive path") || error.contains("not UTF-8"),
                "{name:?}: {error}"
            );
        }
    }

    #[test]
    fn tar_rejects_file_dir_duplicate_casefold_and_unicode_collisions() {
        let file = tar::EntryType::Regular;
        let dir = tar::EntryType::Directory;
        let pairs = [
            ("dup", file, "dup", file),
            ("dir/", dir, "dir", file),
            ("dir", file, "dir/child", file),
            ("Parent/one", file, "parent/two", file),
            ("Straße", file, "STRASSE", file),
            ("café", file, "cafe\u{301}", file),
        ];
        for (one, first, two, second) in pairs {
            let bytes = tar(&[
                (one.as_bytes(), first, 0o644, b""),
                (two.as_bytes(), second, 0o644, b""),
            ]);
            let error = run(KitPlatform::Linux, &bytes, LIMITS).unwrap_err();
            assert!(error.contains("colliding"), "{one:?} / {two:?}: {error}");
        }
    }

    #[test]
    fn tar_rejects_symlink_hardlink_devices_fifo_and_unknown_types() {
        for kind in [
            tar::EntryType::Symlink,
            tar::EntryType::Link,
            tar::EntryType::Fifo,
            tar::EntryType::Char,
            tar::EntryType::Block,
            tar::EntryType::GNUSparse,
            tar::EntryType::new(b'X'),
        ] {
            let bytes = tar(&[(b"x", kind, 0o644, b"")]);
            assert!(run(KitPlatform::Linux, &bytes, LIMITS)
                .unwrap_err()
                .contains("links and special"));
        }
    }

    #[test]
    fn zip_rejects_duplicate_names_paths_and_nonregular_unix_modes() {
        let mut duplicate = zip(&[("a", b"first"), ("b", b"second")], false);
        for index in 0..duplicate.len() - 47 {
            if &duplicate[index..index + 4] == b"PK\x03\x04" && duplicate[index + 30] == b'b' {
                duplicate[index + 30] = b'a';
            }
            if &duplicate[index..index + 4] == b"PK\x01\x02" && duplicate[index + 46] == b'b' {
                duplicate[index + 46] = b'a';
            }
        }
        assert!(run(KitPlatform::Windows, &duplicate, LIMITS)
            .unwrap_err()
            .contains("duplicate"));
        let colliding = zip(&[("a/One", b"1"), ("A/Two", b"2")], true);
        assert!(run(KitPlatform::Windows, &colliding, LIMITS)
            .unwrap_err()
            .contains("colliding"));
        let bad_path = zip(&[("a/../b", b"1")], false);
        assert!(run(KitPlatform::Windows, &bad_path, LIMITS)
            .unwrap_err()
            .contains("Unsafe"));
        for kind in [0o120000u32, 0o020000, 0o060000, 0o010000, 0o140000] {
            let mut bytes = zip(&[("special", b"content")], false);
            let central = bytes
                .windows(4)
                .position(|bytes| bytes == b"PK\x01\x02")
                .unwrap();
            bytes[central + 5] = 3; // Unix creator.
            bytes[central + 38..central + 42]
                .copy_from_slice(&((kind | 0o644) << 16).to_le_bytes());
            assert!(run(KitPlatform::Windows, &bytes, LIMITS)
                .unwrap_err()
                .contains("special"));
        }
    }

    #[test]
    fn zip_rejects_unsupported_link_extra_fields_in_local_headers() {
        // Add an empty PKWARE Unix extra field to the local header only.
        let mut bytes = zip(&[("link", b"data")], false);
        bytes[28..30].copy_from_slice(&4u16.to_le_bytes());
        bytes.splice(34..34, [0x0d, 0, 0, 0]);
        let end = bytes
            .windows(4)
            .position(|bytes| bytes == b"PK\x05\x06")
            .unwrap();
        let central = bytes
            .windows(4)
            .position(|bytes| bytes == b"PK\x01\x02")
            .unwrap();
        bytes[end + 16..end + 20].copy_from_slice(&(central as u32).to_le_bytes());
        assert!(run(KitPlatform::Windows, &bytes, LIMITS)
            .unwrap_err()
            .contains("links"));
    }

    #[test]
    fn archive_entry_total_count_and_compression_ratio_limits() {
        let data = [0; 2048];
        let bytes = zip(&[("first", &data), ("second", &data)], true);
        for (limits, check) in [
            (
                Limits {
                    entry: 2047,
                    ..LIMITS
                },
                "oversized",
            ),
            (
                Limits {
                    total: 4095,
                    ..LIMITS
                },
                "uncompressed total",
            ),
            (Limits { count: 1, ..LIMITS }, "entry count"),
            (Limits { ratio: 1, ..LIMITS }, "compression ratio"),
        ] {
            assert!(run(KitPlatform::Windows, &bytes, limits)
                .unwrap_err()
                .contains(check));
        }
        let tar = tar(&[(b"first", tar::EntryType::Regular, 0o644, &data)]);
        assert!(run(KitPlatform::Linux, &tar, Limits { ratio: 1, ..LIMITS }).is_err());
    }

    #[test]
    fn bounded_pax_paths_and_zstandard_tail_are_checked() {
        let file = tar::EntryType::Regular;
        let pax = tar::EntryType::XHeader;
        let bad = tar(&[
            (b"PaxHeader", pax, 0o644, b"13 path=../x\n"),
            (b"x", file, 0o644, b"data"),
        ]);
        assert!(run(KitPlatform::Linux, &bad, LIMITS).is_err());
        let good = tar(&[
            (b"PaxHeader", pax, 0o644, b"12 path=a/b\n"),
            (b"x", file, 0o644, b"data"),
        ]);
        assert_eq!(
            fs::read(
                run(KitPlatform::Linux, &good, LIMITS)
                    .unwrap()
                    .path()
                    .join("a/b")
            )
            .unwrap(),
            b"data"
        );
        let mut tail = good;
        tail.extend_from_slice(b"trailing");
        assert!(run(KitPlatform::Linux, &tail, LIMITS)
            .unwrap_err()
            .contains("after Zstandard frame"));
    }

    #[cfg(unix)]
    #[test]
    fn archive_modes_are_only_0755_or_0644() {
        use std::os::unix::fs::PermissionsExt;
        let file = tar::EntryType::Regular;
        let bytes = tar(&[(b"exec", file, 0o7777, b"x"), (b"plain", file, 0o666, b"x")]);
        let root = run(KitPlatform::Linux, &bytes, LIMITS).unwrap();
        for (name, expected) in [("exec", 0o755), ("plain", 0o644)] {
            assert_eq!(
                fs::metadata(root.path().join(name))
                    .unwrap()
                    .permissions()
                    .mode()
                    & 0o7777,
                expected
            );
        }
    }
}
