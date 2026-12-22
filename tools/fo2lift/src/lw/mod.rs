//! Owner: R4b (x87 window analysis and annotation).
//!
//! Ports portmaster's `scripts/lw/annotate.py` (`strip`, `apply`, `header`) and `scripts/lw/analyze.py`
//! (`analyze`). One command, `lw <strip|analyze|apply|header> ...`.

use std::collections::{BTreeMap, HashMap};
use std::ffi::OsString;
use std::fs;
use std::io::Write;
use std::path::{Path, PathBuf};

use indexmap::IndexMap;
use regex::Regex;
use serde::ser::{Serialize, Serializer};
use sha2::{Digest, Sha256};

use crate::cli::{self, CommandError, CommandResult};
use crate::pyjson::{self, Style};

mod analyze;
mod annotate;

const USAGE: &str =
    "fo2lift lw strip <gen-dir> | analyze <gen-dir> <info.json> [--pass-digests <passes.json>] \
                     | apply <gen-dir> <info.json> | header <gen-dir> <info.json> <out.h>";

pub fn run(args: &[OsString]) -> CommandResult {
    let Some((mode, rest)) = args.split_first() else {
        return Err(CommandError::Usage(format!("usage: {USAGE}")));
    };
    match mode.to_str() {
        Some("strip") => {
            cli::positionals(rest, 1, 1, USAGE)?;
            annotate::strip(cli::path(&rest[0]))?;
        }
        Some("analyze") => {
            let (digests, rest) = cli::take_option(rest, "--pass-digests")?;
            cli::positionals(&rest, 2, 2, USAGE)?;
            analyze::run(
                cli::path(&rest[0]),
                cli::path(&rest[1]),
                digests.as_deref().map(Path::new),
            )?;
        }
        Some("apply") => {
            cli::positionals(rest, 2, 2, USAGE)?;
            annotate::apply(cli::path(&rest[0]), cli::path(&rest[1]))?;
        }
        Some("header") => {
            cli::positionals(rest, 3, 3, USAGE)?;
            annotate::header(
                cli::path(&rest[0]),
                cli::path(&rest[1]),
                cli::path(&rest[2]),
            )?;
        }
        _ => return Err(CommandError::Usage(format!("usage: {USAGE}"))),
    }
    Ok(())
}

/// One entry of `nfs_lw_info.json`, in the key order `analyze.py` writes.
#[derive(Clone, Debug, Eq, PartialEq, serde::Serialize, serde::Deserialize)]
pub struct Info {
    pub fp: bool,
    pub lw: bool,
    pub delta: Option<i64>,
    #[serde(default)]
    pub k: Option<i64>,
    pub icd: Vec<i64>,
    pub cgs: Vec<(String, i64)>,
    pub why: String,
}

/// `json.load(open(info))` into the dict `annotate.py` reads.
fn read_info(path: &Path) -> crate::Result<IndexMap<String, Info>> {
    let text = fs::read_to_string(path)?;
    let value: serde_json::Value = serde_json::from_str(&text)?;
    let serde_json::Value::Object(map) = value else {
        return Err("info.json is not an object".into());
    };
    let mut out = IndexMap::new();
    for (name, entry) in map {
        out.insert(name, serde_json::from_value(entry)?);
    }
    Ok(out)
}

/// `json.dump(info, f)`: default separators, no trailing newline.
fn write_info(path: &Path, info: &[(String, Info)]) -> crate::Result<()> {
    struct Map<'a>(&'a [(String, Info)]);
    impl Serialize for Map<'_> {
        fn serialize<S: Serializer>(&self, serializer: S) -> Result<S::Ok, S::Error> {
            serializer.collect_map(self.0.iter().map(|(name, entry)| (name, entry)))
        }
    }
    let mut file = fs::File::create(path)?;
    pyjson::to_writer(&mut file, &Map(info), Style::Default)?;
    Ok(())
}

/// `glob.glob(gen + '/*recomp_[0-9]*.c')`, sorted as `sorted()` sorts the full paths.
fn glob_units(gen: &Path) -> crate::Result<Vec<PathBuf>> {
    let mut names = Vec::new();
    for entry in fs::read_dir(gen)? {
        let entry = entry?;
        let Ok(name) = entry.file_name().into_string() else {
            continue;
        };
        if matches_unit(&name) && entry.path().is_file() {
            names.push(name);
        }
    }
    names.sort();
    Ok(names.into_iter().map(|name| gen.join(name)).collect())
}

/// py: fnmatch of `*recomp_[0-9]*.c` (no leading dot; `*` matches anything).
fn matches_unit(name: &str) -> bool {
    let bytes = name.as_bytes();
    if name.starts_with('.') || !name.ends_with(".c") {
        return false;
    }
    let end = bytes.len() - 2;
    name.match_indices("recomp_")
        .any(|(i, _)| i + 8 <= end && bytes[i + 7].is_ascii_digit())
}

/// py: `open(f).read()`: UTF-8, universal newlines.
fn read_text(path: &Path) -> crate::Result<String> {
    let bytes = fs::read(path)?;
    let text = String::from_utf8(bytes)
        .map_err(|e| format!("{}: not valid UTF-8: {e}", path.display()))?;
    if text.contains('\r') {
        Ok(text.replace("\r\n", "\n").replace('\r', "\n"))
    } else {
        Ok(text)
    }
}

/// py: `str.strip()` (Unicode whitespace as `str.isspace`).
fn py_strip(text: &str) -> &str {
    text.trim_matches(|c: char| c.is_whitespace() || matches!(c, '\x1c'..='\x1f'))
}

/// py: `FUNC.finditer`: starts of `void sub_XXXXXXXX(void) {` at line beginnings.
fn func_regex() -> Regex {
    Regex::new(r"(?m)^void (sub_[0-9A-F]{8})\(void\) \{").expect("static regex")
}

fn hex_digest(data: &[u8]) -> String {
    use std::fmt::Write as _;
    let mut out = String::new();
    for byte in Sha256::digest(data) {
        let _ = write!(out, "{byte:02x}");
    }
    out
}

/// One analysis pass for `passes.json` (`json.dumps(passes, indent=2) + "\n"`).
pub(crate) struct PassRecord {
    pub pass: usize,
    pub known: usize,
    pub changed: usize,
    pub sha256: String,
}

pub(crate) fn write_passes(path: &Path, passes: &[PassRecord]) -> crate::Result<()> {
    let mut out = String::from("[");
    for (i, p) in passes.iter().enumerate() {
        out.push_str(if i == 0 { "\n" } else { ",\n" });
        out.push_str(&format!(
            "  {{\n    \"pass\": {},\n    \"known\": {},\n    \"changed\": {},\n    \"sha256\": \"{}\"\n  }}",
            p.pass, p.known, p.changed, p.sha256
        ));
    }
    out.push_str(if passes.is_empty() { "]\n" } else { "\n]\n" });
    let mut file = fs::File::create(path)?;
    file.write_all(out.as_bytes())?;
    Ok(())
}

/// SHA-256 of the delta map as `json.dumps(deltas, sort_keys=True, separators=(",", ":"))`.
pub(crate) fn delta_digest(deltas: &HashMap<String, i64>) -> String {
    let sorted: BTreeMap<_, _> = deltas.iter().collect();
    let mut text = String::from("{");
    for (i, (name, delta)) in sorted.into_iter().enumerate() {
        if i > 0 {
            text.push(',');
        }
        text.push_str(&format!("\"{name}\":{delta}"));
    }
    text.push('}');
    hex_digest(text.as_bytes())
}

#[cfg(test)]
mod tests;
