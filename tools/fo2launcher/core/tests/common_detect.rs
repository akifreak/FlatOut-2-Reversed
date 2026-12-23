// Shared helpers of the detect_* tests (a module of each test crate; `mod common_detect;`).
#![allow(dead_code)]
use fo2launcher_core::detect::Candidate;
use std::path::{Path, PathBuf};

pub fn fixture(name: &str) -> Vec<u8> {
    let path = Path::new(env!("CARGO_MANIFEST_DIR"))
        .join("tests/fixtures/detect")
        .join(name);
    std::fs::read(&path).unwrap_or_else(|e| panic!("{}: {e}", path.display()))
}

pub fn write(path: &Path, text: &str) {
    std::fs::create_dir_all(path.parent().unwrap()).unwrap();
    std::fs::write(path, text).unwrap();
}

pub fn slash(path: &Path) -> String {
    path.to_string_lossy().replace('\\', "/")
}

/// Whether the list holds a candidate for `path` (same folder, whatever the spelling) with `source`.
pub fn has(list: &[Candidate], path: &Path, source: Option<&str>) -> bool {
    let want = path.canonicalize().unwrap_or_else(|_| path.to_path_buf());
    list.iter().any(|c| {
        PathBuf::from(&c.path)
            .canonicalize()
            .map(|p| p == want)
            .unwrap_or(false)
            && source.is_none_or(|s| c.source == s)
    })
}
