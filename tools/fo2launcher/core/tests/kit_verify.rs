use fo2launcher_core::flow::{Asset, CancelToken, KitId, KitVerifier, Release, Staging};
use fo2launcher_core::sig::TrustedKey;
use fo2launcher_core::verify::{ArchiveKitVerifier, KitPlatform};
use serde_json::{json, Value};
use sha2::{Digest, Sha256};
use std::io::{Cursor, Write};
use std::path::Path;
use std::{fs, path::PathBuf};

mod common_sig;
use common_sig::TestKey;

const SHA: &str = "abcdef0123456789abcdef0123456789abcdef01";

fn digest(bytes: &[u8]) -> String {
    format!("{:x}", Sha256::digest(bytes))
}

fn release(platform: KitPlatform, sha: &str) -> (KitId, Release) {
    (
        KitId {
            git_commit: sha.into(),
            platform: platform.name().into(),
        },
        Release {
            tag: "v0.2.0".into(),
            git_commit: sha.into(),
            kit_release: format!("kit-{sha}"),
            launcher_assets: Vec::new(),
            page_url: String::new(),
            assets: [
                platform.archive_name(),
                platform.manifest_name(),
                "SHA256SUMS",
                "SHA256SUMS.minisig",
            ]
            .into_iter()
            .map(|name| Asset {
                name: name.into(),
                url: String::new(),
                size: 0,
            })
            .collect(),
        },
    )
}

fn manifest(platform: KitPlatform) -> Value {
    json!({
        "kit_version": 1, "platform": platform.name(), "git_commit": SHA, "dry_run": false,
        "files": {"a/b": digest(b"data")},
    })
}

fn archive(platform: KitPlatform, files: &[(&str, &[u8])]) -> Vec<u8> {
    if platform == KitPlatform::Windows {
        let mut zip = zip::ZipWriter::new(Cursor::new(Vec::new()));
        for (name, data) in files {
            zip.start_file(
                *name,
                zip::write::SimpleFileOptions::default()
                    .compression_method(zip::CompressionMethod::Deflated),
            )
            .unwrap();
            zip.write_all(data).unwrap();
        }
        zip.finish().unwrap().into_inner()
    } else {
        let mut tar = tar::Builder::new(Vec::new());
        for (name, data) in files {
            let mut header = tar::Header::new_ustar();
            header.set_mode(0o644);
            header.set_size(data.len() as u64);
            tar.append_data(&mut header, *name, *data).unwrap();
        }
        let tar = tar.into_inner().unwrap();
        ruzstd::encoding::compress_to_vec(
            tar.as_slice(),
            ruzstd::encoding::CompressionLevel::Fastest,
        )
    }
}

fn files(directory: &Path, platform: KitPlatform, external: &[u8], payload: &[(&str, &[u8])]) {
    let archive_name = platform.archive_name();
    let manifest_name = platform.manifest_name();
    let archive = archive(platform, payload);
    fs::write(directory.join(archive_name), &archive).unwrap();
    fs::write(directory.join(manifest_name), external).unwrap();
    put_sums(
        directory,
        &format!(
            "{}  {archive_name}\n{}  {manifest_name}\n",
            digest(&archive),
            digest(external)
        ),
    );
}

/// Write `SHA256SUMS` and a valid `SHA256SUMS.minisig` over exactly those bytes (the trusted test key).
fn put_sums(directory: &Path, sums: &str) {
    fs::write(directory.join("SHA256SUMS"), sums).unwrap();
    fs::write(
        directory.join("SHA256SUMS.minisig"),
        TestKey::new(1).sign(sums.as_bytes()),
    )
    .unwrap();
}

fn verifier() -> ArchiveKitVerifier {
    ArchiveKitVerifier::with_key(TrustedKey::parse(&TestKey::new(1).public_file()).unwrap())
}

fn verify(dir: &Path, platform: KitPlatform, sha: &str, staging: &Path) -> Result<(), String> {
    let (id, release) = release(platform, sha);
    verifier()
        .verify_and_extract(
            &release,
            &id,
            dir,
            &Staging {
                path: staging.into(),
            },
            &CancelToken::new(),
        )
        .map_err(|e| e.message)
}

#[test]
fn verifies_synthetic_linux_tar_zst_and_windows_deflate_zip() {
    for platform in [KitPlatform::Linux, KitPlatform::Windows] {
        let downloads = tempfile::tempdir().unwrap();
        let output = tempfile::tempdir().unwrap();
        let manifest = serde_json::to_vec(&manifest(platform)).unwrap();
        files(
            downloads.path(),
            platform,
            &manifest,
            &[("a/b", b"data"), ("manifest.json", &manifest)],
        );
        verify(downloads.path(), platform, SHA, output.path()).unwrap();
        assert_eq!(fs::read(output.path().join("a/b")).unwrap(), b"data");
    }
}

#[test]
fn checksum_lines_names_and_both_download_hashes_are_strict() {
    let downloads = tempfile::tempdir().unwrap();
    let output = tempfile::tempdir().unwrap();
    let p = KitPlatform::Windows;
    let m = serde_json::to_vec(&manifest(p)).unwrap();
    files(
        downloads.path(),
        p,
        &m,
        &[("a/b", b"data"), ("manifest.json", &m)],
    );
    let sums = fs::read_to_string(downloads.path().join("SHA256SUMS")).unwrap();
    for bad in [
        "bad".into(),
        sums.to_uppercase(),
        format!("{sums}{sums}"),
        format!("{sums}\n"),
    ] {
        put_sums(downloads.path(), &bad);
        assert!(verify(downloads.path(), p, SHA, output.path())
            .unwrap_err()
            .contains("SHA256SUMS"));
    }
    put_sums(downloads.path(), sums.lines().nth(1).unwrap());
    assert!(verify(downloads.path(), p, SHA, output.path())
        .unwrap_err()
        .contains("missing"));
    put_sums(downloads.path(), &sums);
    fs::write(downloads.path().join(p.archive_name()), b"wrong archive").unwrap();
    assert!(verify(downloads.path(), p, SHA, output.path())
        .unwrap_err()
        .contains("kit archive"));
    fs::write(downloads.path().join(p.manifest_name()), b"wrong manifest").unwrap();
    assert!(verify(downloads.path(), p, SHA, output.path())
        .unwrap_err()
        .contains("external kit manifest"));
    assert_eq!(fs::read_dir(output.path()).unwrap().count(), 0);

    let (id, mut release) = release(p, SHA);
    release.assets.push(release.assets[0].clone());
    assert!(verifier()
        .needed_assets(&release, &id)
        .unwrap_err()
        .message
        .contains("Duplicate"));
    release.assets.truncate(1);
    assert!(verifier()
        .needed_assets(&release, &id)
        .unwrap_err()
        .message
        .contains("missing"));
}

#[test]
fn needed_assets_include_the_signature() {
    let (id, release) = release(KitPlatform::Linux, SHA);
    let names: Vec<_> = verifier()
        .needed_assets(&release, &id)
        .unwrap()
        .into_iter()
        .map(|asset| asset.name)
        .collect();
    assert!(names.contains(&"SHA256SUMS.minisig".to_string()));
    let mut unsigned = release.clone();
    unsigned
        .assets
        .retain(|asset| asset.name != "SHA256SUMS.minisig");
    assert!(verifier()
        .needed_assets(&unsigned, &id)
        .unwrap_err()
        .message
        .contains("SHA256SUMS.minisig"));
}

#[test]
fn a_missing_wrong_or_stale_signature_fails_before_any_hash_is_used() {
    let p = KitPlatform::Linux;
    let m = serde_json::to_vec(&manifest(p)).unwrap();
    let payload: &[(&str, &[u8])] = &[("a/b", b"data"), ("manifest.json", &m)];
    let setup = || {
        let downloads = tempfile::tempdir().unwrap();
        files(downloads.path(), p, &m, payload);
        downloads
    };
    let output = tempfile::tempdir().unwrap();
    // good
    verify(setup().path(), p, SHA, output.path()).unwrap();
    let output = tempfile::tempdir().unwrap();
    // missing .minisig
    let downloads = setup();
    fs::remove_file(downloads.path().join("SHA256SUMS.minisig")).unwrap();
    let error = verify(downloads.path(), p, SHA, output.path()).unwrap_err();
    assert!(error.contains("SHA256SUMS.minisig"), "{error}");
    // signed by the wrong key
    let downloads = setup();
    let sums = fs::read(downloads.path().join("SHA256SUMS")).unwrap();
    fs::write(
        downloads.path().join("SHA256SUMS.minisig"),
        TestKey::new(2).sign(&sums),
    )
    .unwrap();
    let error = verify(downloads.path(), p, SHA, output.path()).unwrap_err();
    assert!(error.contains("signature"), "{error}");
    // sums changed after signing (even a harmless trailing newline, or a different hash)
    for tamper in [b"\n".to_vec(), Vec::new()] {
        let downloads = setup();
        let path = downloads.path().join("SHA256SUMS");
        let mut sums = fs::read(&path).unwrap();
        if tamper.is_empty() {
            sums[0] = if sums[0] == b'0' { b'1' } else { b'0' };
        } else {
            sums.extend(tamper);
        }
        fs::write(&path, sums).unwrap();
        let error = verify(downloads.path(), p, SHA, output.path()).unwrap_err();
        assert!(error.contains("signature"), "{error}");
    }
    // an empty or garbage signature file
    for body in [&b""[..], b"garbage"] {
        let downloads = setup();
        fs::write(downloads.path().join("SHA256SUMS.minisig"), body).unwrap();
        assert!(verify(downloads.path(), p, SHA, output.path()).is_err());
    }
    // the production verifier rejects a test-key signature
    let downloads = setup();
    let (id, release) = release(p, SHA);
    let error = ArchiveKitVerifier::default()
        .verify_and_extract(
            &release,
            &id,
            downloads.path(),
            &Staging {
                path: output.path().into(),
            },
            &CancelToken::new(),
        )
        .unwrap_err();
    assert!(error.message.contains("signature"), "{}", error.message);
    assert_eq!(fs::read_dir(output.path()).unwrap().count(), 0);
}

#[test]
fn manifest_version_platform_commit_dry_run_and_unique_paths_checked() {
    let p = KitPlatform::Windows;
    for (field, invalid, expected) in [
        ("kit_version", json!(2), "kit_version"),
        ("platform", json!("linux-x64"), "platform"),
        ("dry_run", json!(true), "dry run"),
        ("git_commit", json!("ABCDEF0"), "git_commit"),
        (
            "git_commit",
            json!("0000000000000000000000000000000000000000"),
            "git_commit",
        ),
        ("files", json!({"../x": digest(b"data")}), "manifest path"),
        (
            "files",
            json!({"manifest.json": digest(b"data")}),
            "must not list itself",
        ),
    ] {
        let downloads = tempfile::tempdir().unwrap();
        let output = tempfile::tempdir().unwrap();
        let mut bad = manifest(p);
        bad[field] = invalid;
        let bytes = serde_json::to_vec(&bad).unwrap();
        files(downloads.path(), p, &bytes, &[("manifest.json", &bytes)]);
        assert!(verify(downloads.path(), p, SHA, output.path())
            .unwrap_err()
            .contains(expected));
    }
    let downloads = tempfile::tempdir().unwrap();
    let output = tempfile::tempdir().unwrap();
    let digest = digest(b"data");
    let bad = format!(
        r#"{{"kit_version":1,"git_commit":"{SHA}","platform":"win-x64","dry_run":false,"files":{{"a/b":"{digest}","a/b":"{digest}"}}}}"#
    );
    files(
        downloads.path(),
        p,
        bad.as_bytes(),
        &[("manifest.json", bad.as_bytes())],
    );
    assert!(verify(downloads.path(), p, SHA, output.path())
        .unwrap_err()
        .contains("duplicate manifest path"));
}

#[test]
fn payload_matches_external_manifest_byte_for_byte_and_has_only_hashed_files() {
    let p = KitPlatform::Linux;
    let m = serde_json::to_vec(&manifest(p)).unwrap();
    let mut different = m.clone();
    different.push(b'\n');
    type Payload<'a> = (&'a [(&'a str, &'a [u8])], &'a str);
    let cases: [Payload<'_>; 4] = [
        (
            &[("a/b", b"data"), ("manifest.json", &different)],
            "byte-identical",
        ),
        (
            &[("a/b", b"wrong"), ("manifest.json", &m)],
            "SHA-256 mismatch",
        ),
        (&[("manifest.json", &m)], "Missing kit file"),
        (
            &[("a/b", b"data"), ("extra", b"no"), ("manifest.json", &m)],
            "Unlisted kit file",
        ),
    ];
    for (payload, expected) in cases {
        let downloads = tempfile::tempdir().unwrap();
        let output = tempfile::tempdir().unwrap();
        files(downloads.path(), p, &m, payload);
        assert!(verify(downloads.path(), p, SHA, output.path())
            .unwrap_err()
            .contains(expected));
    }
}

#[test]
fn real_downloaded_kit_tar_zst_and_zip() {
    let Some(downloads) = std::env::var_os("FO2_REAL_KIT_DIR").map(PathBuf::from) else {
        eprintln!("FO2_REAL_KIT_DIR unset; published kit not tested");
        return;
    };
    let linux = KitPlatform::Linux;
    let expected = std::env::var("FO2_REAL_KIT_COMMIT").unwrap_or_else(|_| {
        let manifest: Value =
            serde_json::from_slice(&fs::read(downloads.join(linux.manifest_name())).unwrap())
                .unwrap();
        manifest["git_commit"].as_str().unwrap().to_owned()
    });
    for platform in [linux, KitPlatform::Windows] {
        let output = tempfile::tempdir().unwrap();
        // a published kit carries the real signature: the production key
        let (id, release) = release(platform, &expected);
        ArchiveKitVerifier::default()
            .verify_and_extract(
                &release,
                &id,
                &downloads,
                &Staging {
                    path: output.path().into(),
                },
                &CancelToken::new(),
            )
            .unwrap();
        assert!(output.path().join("tools/release/fo2build.py").is_file());
    }
}
