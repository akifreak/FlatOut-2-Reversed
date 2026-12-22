//! Fixtures from `fixtures/lw/`: synthetic C that `analyze.py`/`annotate.py` (portmaster) processed;
//! cyclic calls, label merges, duplicate call sites. Expected files were written by the Python scripts.

use std::ffi::OsString;
use std::fs;

use super::analyze::analyze_source;
use super::*;

const SOURCE: &str = include_str!("../../fixtures/lw/recomp_0000.c");
const INFO: &str = include_str!("../../fixtures/lw/info.json");
const ANNOTATED: &str = include_str!("../../fixtures/lw/annotated.c");
const HEADER: &str = include_str!("../../fixtures/lw/nfs_lw.h");
const PASSES: &str = include_str!("../../fixtures/lw/passes.json");

fn args(items: &[&std::path::Path]) -> Vec<OsString> {
    items.iter().map(|p| p.as_os_str().to_owned()).collect()
}

fn temp(name: &str) -> PathBuf {
    let dir = std::env::temp_dir().join(format!("fo2lift-lw-{name}-{}", std::process::id()));
    let _ = fs::remove_dir_all(&dir);
    fs::create_dir_all(&dir).unwrap();
    dir
}

#[test]
fn analyze_matches_python() {
    let (info, passes) = analyze_source(SOURCE);
    let list: Vec<_> = info.into_iter().collect();
    let mut out = Vec::new();
    struct Map<'a>(&'a [(String, Info)]);
    impl Serialize for Map<'_> {
        fn serialize<S: Serializer>(&self, s: S) -> Result<S::Ok, S::Error> {
            s.collect_map(self.0.iter().map(|(k, v)| (k, v)))
        }
    }
    pyjson::to_writer(&mut out, &Map(&list), Style::Default).unwrap();
    assert_eq!(String::from_utf8(out).unwrap(), INFO);
    let dir = temp("passes");
    write_passes(&dir.join("p.json"), &passes).unwrap();
    assert_eq!(fs::read_to_string(dir.join("p.json")).unwrap(), PASSES);
}

#[test]
fn cyclic_and_merge_cases() {
    let (info, _) = analyze_source(SOURCE);
    // sub_00401000 and sub_00401100 call each other: the first never gets a delta.
    assert_eq!(info["sub_00401000"].delta, None);
    assert_eq!(info["sub_00401000"].why, "range");
    assert_eq!(info["sub_00401100"].why, "bad:RECOMP_UNIMPL");
    assert_eq!(info["sub_00401200"].why, "merge");
    assert_eq!(info["sub_00401700"].why, "goto outside");
    assert_eq!(
        info["sub_00401800"].cgs,
        vec![
            ("sub_00401900".to_owned(), 0),
            ("sub_00401900".to_owned(), 1)
        ]
    );
}

#[test]
fn commands_round_trip() {
    let dir = temp("cmds");
    fs::write(dir.join("recomp_0000.c"), SOURCE).unwrap();
    let info = dir.join("info.json");
    let passes = dir.join("passes.json");
    let digest_flag: OsString = "--pass-digests".into();
    let mut a: Vec<OsString> = vec!["analyze".into()];
    a.extend(args(&[&dir, &info]));
    a.push(digest_flag);
    a.push(passes.clone().into_os_string());
    run(&a).unwrap();
    assert_eq!(fs::read_to_string(&info).unwrap(), INFO);
    assert_eq!(fs::read_to_string(&passes).unwrap(), PASSES);

    let mut a: Vec<OsString> = vec!["apply".into()];
    a.extend(args(&[&dir, &info]));
    run(&a).unwrap();
    assert_eq!(
        fs::read_to_string(dir.join("recomp_0000.c")).unwrap(),
        ANNOTATED
    );

    let header = dir.join("nfs_lw.h");
    let mut a: Vec<OsString> = vec!["header".into()];
    a.extend(args(&[&dir, &info, &header]));
    run(&a).unwrap();
    assert_eq!(fs::read_to_string(&header).unwrap(), HEADER);

    let mut a: Vec<OsString> = vec!["strip".into()];
    a.extend(args(&[&dir]));
    run(&a).unwrap();
    assert_eq!(
        fs::read_to_string(dir.join("recomp_0000.c")).unwrap(),
        SOURCE
    );
    let _ = fs::remove_dir_all(&dir);
}

#[test]
fn usage_errors() {
    assert!(matches!(run(&[]), Err(CommandError::Usage(_))));
    assert!(matches!(run(&["nope".into()]), Err(CommandError::Usage(_))));
    assert!(matches!(
        run(&["strip".into()]),
        Err(CommandError::Usage(_))
    ));
}

#[test]
fn unit_name_glob() {
    assert!(matches_unit("recomp_0000.c"));
    assert!(matches_unit("d3dx_recomp_0012.c"));
    assert!(!matches_unit("recomp_dispatch.c"));
    assert!(!matches_unit(".recomp_0000.c"));
    assert!(!matches_unit("recomp_0000.h"));
    assert!(!matches_unit("recomp_.c"));
}

#[test]
fn apply_rejects_count_mismatch() {
    let info: IndexMap<String, Info> = serde_json::from_str::<serde_json::Map<String, serde_json::Value>>(
        r#"{"sub_00401400": {"fp": true, "lw": true, "delta": 2, "k": 0, "icd": [1], "cgs": [], "why": "ok"}}"#,
    )
    .unwrap()
    .into_iter()
    .map(|(k, v)| (k, serde_json::from_value(v).unwrap()))
    .collect();
    assert!(annotate::apply_text(SOURCE, &info).is_err());
}
