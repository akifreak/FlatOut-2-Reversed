# NOTES-LS: the launcher reads only layout 2 and checks signatures

## What changed (tools/fo2launcher)
- `core/src/sig.rs` (new): `TrustedKey` (`production()` = `include_str!("../../../release/minisign.pub")`, `parse(text)` for
  tests), `verify_sums(sums_bytes, minisig_bytes)`. Uses `minisign-verify =0.3.2` (MIT, zero dependencies). The committed
  public key is a **minisign 2 SLH-DSA key** (`SL…`), which 0.2.x cannot read; 0.3.x reads SLH-DSA and Ed25519. Legacy
  (non-prehashed) signatures are refused; the trusted comment is not used.
- `feed.rs`: only published, non-prerelease `vX.Y.Z` releases whose assets are exactly the two launchers; kit =
  `kit-<commit>` with exactly 11 assets (incl. `SHA256SUMS.minisig`), published prerelease, tag at the same commit.
  Nightlies, drafts, prereleases and layout-1 releases are ignored when listing and `Verify`/`Other` errors when named.
- `flow.rs`: `Channel`, `fell_back`, `ReleaseRequest.channel` and `Event::Resolved.channel` are gone; `Release.kit_release`
  is a `String`. `--channel` anywhere (headless install, `--check-update`, `--self-update`, plain start) is a usage error that says
  "--channel was removed". The UI has no channel buttons ("2. Release": optional tag, last resolved version).
- `verify.rs`: `ArchiveKitVerifier { key }` (`Default` = production key, `with_key` for tests). `needed_assets` adds
  `SHA256SUMS.minisig`; `check` verifies the signature over the downloaded `SHA256SUMS` before `parse_sums`.
- `update.rs`: the self-update fetches `SHA256SUMS` + `SHA256SUMS.minisig` and verifies before reading the launcher's hash
  (`check_with` takes the key); failure is `Unavailable` ("SHA256SUMS signature check failed …").
- `download.rs`: `SHA256SUMS.minisig` is a known asset (64 KiB cap, SLH-DSA signatures are ~8 KB).
- The v0.1.0 compatibility notes are removed from NOTES-LU.md (there was never compatibility code in the tree).
- `core/Cargo.toml`: `minisign-verify = "=0.3.2"`, dev-dependency `ed25519-compact = "=2.8.0"` (default features off; MIT,
  used only to sign in tests). `Cargo.lock` and `NOTICES-crates.md` regenerated (`notices.py --check` passes; the notices
  list the dev crate too, the generator does not separate it).

## Tests
Test keys are generated at test time: `core/tests/common_sig.rs` (shared by the unit tests through `#[path]` and by the
integration tests) has a deterministic Ed25519 test key, a small BLAKE2b-512 and the minisign `ED` file format. The key is
passed in (`ArchiveKitVerifier::with_key`, `update::check_with`), no global override. One committed *public* fixture
(`core/tests/fixtures/sig/`) was made with the real `minisign -G -W` / `-S` (SLH-DSA, throwaway key) so the production
algorithm is exercised too.

## For the release workflow (RD) and publish.sh
- Sign with `minisign -S -x SHA256SUMS.minisig -m SHA256SUMS`: minisign 2's default name is `SHA256SUMS.minisig2`, but
  the asset must be named `SHA256SUMS.minisig`.
- The kit release must have exactly: 8 kit files (2 archives, 2 manifests, 2 LICENSES, 2 FFmpeg configs) + `ffmpeg-<ver>.tar.xz`
  + `SHA256SUMS` + `SHA256SUMS.minisig` = 11. The player release exactly the two launchers.
- The signature is checked by the launcher on the **downloaded bytes** of `SHA256SUMS`: it must be uploaded unchanged.

## Doc drafts (the integrator moves them)
- docs/launcher.md: remove "Channel" (step 3) and the `--channel` sentences; the update banner follows the newest published
  `vX.Y.Z`; "the launcher accepts a kit or an update only when `SHA256SUMS.minisig` verifies against the key compiled in".
