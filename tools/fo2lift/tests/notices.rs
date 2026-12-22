//! `NOTICES-crates.md` lists exactly the registry crates of `Cargo.lock`, each with a licence text and a
//! licence from the allowed set. Regenerate with `python3 tools/fo2lift/notices.py`.
use std::collections::BTreeSet;

fn lock_crates() -> BTreeSet<String> {
    let lock = include_str!("../Cargo.lock");
    let mut out = BTreeSet::new();
    for block in lock.split("[[package]]").skip(1) {
        let field = |key: &str| {
            block.lines().find_map(|line| {
                line.strip_prefix(key)?
                    .strip_prefix(" = \"")?
                    .strip_suffix('"')
            })
        };
        // the workspace crate has no `source`
        if field("source").is_some() {
            out.insert(format!(
                "{} {}",
                field("name").unwrap(),
                field("version").unwrap()
            ));
        }
    }
    out
}

fn allowed(term: &str) -> bool {
    let term = term.trim().trim_matches(|c| c == '(' || c == ')').trim();
    let term = term.split(" WITH ").next().unwrap();
    matches!(
        term,
        "MIT" | "MIT-0" | "Apache-2.0" | "Zlib" | "Unicode-3.0" | "Unicode-DFS-2016"
    ) || (term.starts_with("BSD-") && term.ends_with("-Clause"))
}

#[test]
fn notices_match_the_lock() {
    let notices = include_str!("../NOTICES-crates.md");
    let listed: BTreeSet<String> = notices
        .lines()
        .filter_map(|line| line.strip_prefix("## "))
        .map(str::to_owned)
        .collect();
    let lock = lock_crates();
    assert!(lock.len() > 20);
    assert_eq!(
        listed, lock,
        "NOTICES-crates.md and Cargo.lock disagree: run `python3 tools/fo2lift/notices.py`"
    );
}

#[test]
fn every_crate_has_an_allowed_licence_and_a_text() {
    let notices = include_str!("../NOTICES-crates.md");
    for section in notices.split("\n## ").skip(1) {
        let title = section.lines().next().unwrap();
        let licence = section
            .lines()
            .find_map(|line| line.strip_prefix("Licence: "))
            .unwrap_or_else(|| panic!("{title}: no licence line"));
        let ok = licence
            .replace('/', " OR ")
            .split(" OR ")
            .any(|alt| alt.split(" AND ").all(allowed));
        assert!(
            ok,
            "{title}: licence {licence:?} is outside the allowed set"
        );
        assert!(section.contains("```text"), "{title}: no licence text");
    }
}

#[test]
fn pefile_notice_covers_the_ordinal_tables() {
    let notice = include_str!("../NOTICES-pefile.md");
    assert!(notice.contains("The MIT License (MIT)"));
    assert!(notice.contains("Copyright (c) 2004-2024 Ero Carrera"));
    assert!(notice.contains("src/pe/ordlookup.rs"));
    // the generated tables say where they come from, and the notice must keep matching it
    let tables = include_str!("../src/pe/ordlookup.rs");
    assert!(tables.contains("pefile 2024.8.26") && tables.contains("Ero Carrera"));
}
