# L2: kit discovery, download, verification and activation

The crate request was approved in `e7b9906`. The kit modules implement L1b's frozen
`FeedSource`, `Downloader`, `KitVerifier` and `KitStore`. L3 can use
`kits::run_kit_flow` with a `GitHubFeed`, a fresh `DiskKitStore` for each run, and
the runner. Reuse the feed across runs to keep its ETags. The wrapper finalizes
the store before `Finished`; callers that assemble the lower-level `Flow`
directly must call `DiskKitStore::finish` with its terminal state.

The download cache is scoped to the tag and to the resolved asset identities.
Partials for a changed release or asset are never resumed into the new download.
The store keeps one previous kit pointer. It never removes an installed kit
directory, including one no longer named by either pointer.

## Rule → test

All HTTP fixtures use `std::net::TcpListener` on TCP loopback, with canned
responses. Unit tests are in the relevant modules unless a test file is given.

| Rule | Test |
|---|---|
| Anonymous GitHub feed, pagination, newest published stable, skip drafts and malformed or wrong-channel tags, annotated stable tag resolves to its exact commit | `pages_filters_and_resolves_annotated_stable_tag` |
| Newest matching nightly, automatic fallback, ETag/304, rate-limit reset | `nightly_fallback_etag_and_rate_limit` |
| Explicit channel/tag mismatch, nightly short tag must prefix the resolved commit, duplicate release assets rejected | `explicit_tag_rejects_mismatch_and_duplicate_assets` |
| Generic User-Agent, exact Range resume, invalid Content-Range refused without discarding the partial | `resumes_after_disconnect_and_requires_the_correct_range` |
| Server ignores Range: start at zero | `server_ignoring_range_restarts_file` |
| Changed asset identity: do not mix in the old partial | `changed_asset_identity_does_not_resume_old_bytes` |
| HTTPS-only agent on production routes and a five-redirect limit | `production_agent_rejects_plain_http_and_limits_redirects`. ureq checks HTTPS on each redirected URI as well as on the initial URI. |
| Independent hard download cap, listed asset size enforcement, unsuccessful download does not publish its destination | `response_size_and_hard_cap_are_independent` |
| Cancel during a blocked HTTP response | `cancellation_returns_during_a_blocked_download` |
| Strict SHA256SUMS syntax and unique keys, both hashes, missing assets and duplicate asset names | `kit_verify::checksum_lines_names_and_both_download_hashes_are_strict` |
| TAR files, directories, symlinks, hard links, devices, FIFOs, sparse and unknown entries | `tar_rejects_symlink_hardlink_devices_fifo_and_unknown_types`, `tar_rejects_file_dir_duplicate_casefold_and_unicode_collisions`, `kit_verify::verifies_synthetic_linux_tar_zst_and_windows_deflate_zip` |
| ZIP raw paths, duplicate names, Unix link/special mode, local-only link metadata | `zip_rejects_duplicate_names_paths_and_nonregular_unix_modes`, `zip_rejects_unsupported_link_extra_fields_in_local_headers` |
| Absolute paths and `..`; drive letters, UNC, ADS, reserved Windows names, trailing dot/space, dot and repeated separators, invalid UTF-8 | `tar_rejects_nonportable_paths_and_path_aliases` |
| Duplicate names, case fold and Unicode normalization collisions, parent and file/directory conflicts | `tar_rejects_file_dir_duplicate_casefold_and_unicode_collisions`, `zip_rejects_duplicate_names_paths_and_nonregular_unix_modes` |
| Per-entry size, total size, entry count and compression ratio bounds | `archive_entry_total_count_and_compression_ratio_limits` |
| TAR local PAX path metadata, single bounded Zstandard frame and no uninspected tail | `bounded_pax_paths_and_zstandard_tail_are_checked` |
| Apply only `0755` and `0644`; no setuid, setgid, sticky or world-write bits on files | `archive_modes_are_only_0755_or_0644` (Unix permissions; not a Windows rule) |
| Version 1, exact platform and commit, no dry run, no duplicates or unsafe manifest paths | `kit_verify::manifest_version_platform_commit_dry_run_and_unique_paths_checked` |
| Byte-identical embedded manifest, no missing/unlisted/changed files | `kit_verify::payload_matches_external_manifest_byte_for_byte_and_has_only_hashed_files` |
| Exclusive staging on the kit filesystem; unowned staging never deleted | `kit_store::failed_first_activation_and_unowned_staging` |
| Staging replaced with a symlink or junction: do not follow or delete it | `kit_store::symlink_planted_at_staging_path_is_never_followed_or_removed` |
| Store lock contended between two processes and released when the old owner dies | `kit_store::two_processes_race_for_the_store_lock` |
| Idempotent existing kit, rollback on failure/cancel, previous kit retained, corrupted cached kit refused | `kit_store::idempotent_activation_and_rollback_keep_verified_directories` |
| Process killed after the real `active.tmp` write and before its rename, repair active and clear pending on reopen | `killed_between_pointer_renames_repairs_active_and_clears_the_journal` |
| Real Windows ZIP and Linux TAR.ZST, including extracted `tools/release/fo2build.py` | `kit_verify::real_downloaded_kit_tar_zst_and_zip` (opt-in) |

## Published kit check

The integration test needs a directory containing `SHA256SUMS`, both archives,
and both external manifests. Set `FO2_REAL_KIT_COMMIT` to the tag's resolved
40-character commit for an independent identity comparison. Without it, the
test checks both packages against the commit declared by the Linux manifest.

From `tools/fo2launcher`:

```sh
FO2_REAL_KIT_DIR=/path/to/nightly FO2_REAL_KIT_COMMIT=<commit> \
  cargo test --locked -p fo2launcher-core --test kit_verify real_downloaded_kit_tar_zst_and_zip
```

For Wine, set `FO2_REAL_KIT_DIR` to the Wine path and run
`bash ci/wine-test.sh --test kit_verify real_downloaded_kit_tar_zst_and_zip`.
The published assets were not fetched in L2.
