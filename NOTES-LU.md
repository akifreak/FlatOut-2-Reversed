# Launcher updates (LU)

The launcher resolves the two existing single-release layouts and the split player/kit layout. The kit cache still uses the player tag. A published `kit-<commit>` must point at that exact commit, and both releases' asset URLs stay pinned to the IDs in their listing.

Launcher updates are opt-in. The selected channel must point at a descendant of the running commit. The launcher fetches `SHA256SUMS` for discovery, then checks the target before fetching the launcher binary. It verifies the binary's hash, format and `--version`, and verifies the staged replacement again before changing the target. An unwritable or unrecognized launcher location gets a link to the repository's release page and the file name. Linux replaces its AppImage beside the running mount; Windows keeps an `.old-*` backup until the next start of the new launcher. Journal recovery retains the previous file and reports its path if rollback cannot complete.

The app implements the banner, dismissal, update status, safe release link, recovery message, and the headless flags. A restart passes `--updated-from`, displays the abbreviated previous commit and suppresses discovery for that start. No GPUI build or check was run in this worktree.

## v0.1.0 compatibility

Ran `cargo test -p fo2launcher-core --locked v010_layout2_compatibility -- --nocapture` in a detached scratch worktree at the **unmodified** `v0.1.0` commit, with one temporary fixture test and the old launcher's own HTTP test server. The scratch worktree was removed.

| Store at startup | Observed old-launcher result |
|---|---|
| Empty | `Resolve → Download`, `Verify`: `Release v0.2.0 is missing asset fo2-kit-linux-x64.tar.zst`. |
| Different commit active | Same failure and message. |
| Same verified commit already active | `Resolve → Activate → CheckGame → Build → Ready`, with `KitReused`, and no download or verification step; a non-writing fixture builder was used. |
| Different commit with pending activation | Repaired the pending activation, restored the pre-activation pointer and removed `active.pending`; then the same `Download` failure. |

The test snapshots all entries and file bytes under `kits/` and `install/` and detects no mutation except that pointer repair. The old launcher may create a download cache directory before discovering the missing archive. By inspection of the v0.1.0 app, an existing install with its game executable and install marker remains playable: starting an install does not clear Play, the early download failure leaves `local.playable` intact, and `finish` re-enables inputs. The app only clears the cached playable executable when the builder reaches the `install` stage. This was a source check, not a v0.1.0 UI run.

## Rule-to-test map

| Rule | Tests |
|---|---|
| Layout 1 with or without launchers; split assets and IDs; missing, draft, mismatched and malformed kit releases; mixed sets; unknown assets and duplicate names | `feed::tests::exact_release_layouts`, `explicit_tag_rejects_mismatch_and_duplicate_assets`, `pages_filters_and_resolves_annotated_stable_tag`, `nightly_fallback_etag_and_rate_limit` |
| Descendant offer, stable downgrade refused, fixed link, same/unknown/diverged/identical commits, malformed or oversized compare body, 404, rate limit | `update::tests::newer_nightly_offers_and_older_stable_does_not`, `same_unknown_or_ambiguous_commits_never_offer` (HTTP fixture; the descendant is genuinely 219 commits ahead, also checked with local `git rev-list` and `git merge-base`) |
| Missing checksum line, bad hash or format, exact version and mismatch, clean AppImage invocation | `update::tests::launcher_checksum_line_is_required_before_offering`, `download_rejects_wrong_checksum_and_matching_checksum_with_wrong_magic`, `version_output_requires_one_launcher_line_with_a_full_commit`, `version_probe_checks_commit_and_cleans_appimage_environment`, `windows_version_probe_rejects_a_different_commit` |
| Capped, resumable downloads, HTTPS/redirect safeguards | `download::tests::launcher_download_resumes_and_has_its_own_cap`, `resumes_after_disconnect_and_requires_the_correct_range`, `production_agent_rejects_plain_http_and_limits_redirects` |
| Unsafe AppImage context and read-only location; no launcher download on link-only path | `update::tests::appimage_target_checks_the_runtime_and_rejects_missing_or_linked_paths`, `read_only_appimage_folder_fails_preflight`, `windows_directory_acl_denies_preflight`; app `cli::tests::link_only_does_not_download_with_an_unsafe_target` |
| Concurrent lock use, stale identity, unrelated `.old`/`.new` files, re-hash once placed beside the target | `update::tests::one_placement_wins_and_unrelated_new_and_old_files_survive`, `placement_rehashes_the_cache_before_any_rename` |
| Journal interruption, running Windows exe, failed second rename and both rollback outcomes | `update::tests::startup_recovers_prepared_and_replaced_journals`, `windows_replaces_a_running_executable_and_cleans_up_on_next_start`, `windows_second_rename_failure_rolls_back_or_keeps_backup` |
| Restart argument stripping, no recursive check, banner suppression during a flow, Not now, progress, stale/link-only/recovery messages | `update::tests::restart_strips_update_flags_and_retains_the_original_channel`; app `tests::updated_from_marks_restart_without_retaining_the_flag`, `view_model::tests::launcher_update_banner_progress_dismissal_and_recovery` |

Core build, Linux tests and Clippy (`--all-targets -- -D warnings`) passed. The core also passed the `x86_64-pc-windows-gnu` check and the full `ci/wine-test.sh` suite with `FO2_TEST_PYTHON`. Wine did not enforce the fixture's directory ACL, so its native ACL assertion is pending the Windows CI job. The app tests were written but not run. Real release/update/restart checks remain in the round close, including packaged AppImage runtime provenance. No new dependencies are needed. The planned signing-key policy remains open.
