//! Owner: R4c. Ports portmaster's scripts/make_text_tables.py.
//!
//! The switch tables that the lifted code reads in the exe's `.text`: the dword tables
//! (`_jt = MEM32(x * 4 + 0xTABLE)`) with their `case` targets, and the byte index tables
//! (`MEM8(x + 0xTABLE)`) with their `cmp` bound, found by scanning the final `recomp_*.c` units.

use std::collections::BTreeSet;
use std::ffi::OsString;
use std::fmt::Write as _;
use std::path::Path;

use indexmap::IndexMap;
use regex::Regex;

use crate::cli::{self, CommandResult};
use crate::pe::Image;
use crate::Result;

#[cfg(test)]
mod tests;

const USAGE: &str = "fo2lift text-tables <exe> <gen-dir> <out.h>";
// py: make_text_tables.py:25
const TEXT_LO: i64 = 0x40_1000;
const TEXT_HI: i64 = 0x65_2000;

/// What the script prints, besides the header, and the counts of its summary line.
pub struct Output {
    pub header: String,
    pub notes: Vec<String>,
    pub dword_tables: usize,
    pub index_tables: usize,
    pub regions: usize,
    pub bytes: usize,
}

struct Patterns {
    jt: Regex,
    case: Regex,
    byte: Regex,
    cmp: Regex,
}

impl Patterns {
    fn new() -> Self {
        // py: make_text_tables.py:26-29 (Python `\w` and `\d` are Unicode, as the regex crate's)
        Self {
            jt: Regex::new(r"_jt = MEM32\(\w+ \* 4 \+ 0x([0-9A-F]+)\)").unwrap(),
            case: Regex::new(r"case 0x([0-9A-F]+)u:").unwrap(),
            byte: Regex::new(r"MEM8\(\w+ \+ 0x([0-9A-F]+)\)").unwrap(),
            cmp: Regex::new(r"/\* cmp [^,]+, (0x[0-9a-fA-F]+|\d+)u? \*/").unwrap(),
        }
    }
}

/// py: `int(text, 0)` for what the `cmp` pattern can capture.
fn int_base0(text: &str) -> Result<u128> {
    if let Some(hex) = text.strip_prefix("0x") {
        return Ok(u128::from_str_radix(hex, 16)?);
    }
    if text.len() > 1 && text.starts_with('0') && text.bytes().any(|b| b != b'0') {
        return Err(format!("invalid literal for int() with base 0: '{text}'").into());
    }
    Ok(text.parse()?)
}

/// py: text-mode read, `encoding='utf-8', errors='replace'`: universal newlines in.
fn read_lines(path: &Path) -> Result<Vec<String>> {
    let bytes = std::fs::read(path).map_err(|e| format!("{}: {e}", path.display()))?;
    let text = String::from_utf8_lossy(&bytes)
        .replace("\r\n", "\n")
        .replace('\r', "\n");
    Ok(text.split('\n').map(str::to_owned).collect())
}

fn rd32(img: &[u8], base: i64, va: i64) -> i64 {
    // py: make_text_tables.py:35 -- `img[va - base:va - base + 4]`, short or empty at the end
    let start = ((va - base).max(0) as usize).min(img.len());
    let end = ((va - base + 4).max(0) as usize).min(img.len());
    img[start..end]
        .iter()
        .rev()
        .fold(0i64, |acc, b| acc << 8 | i64::from(*b))
}

/// The scan result: dword tables (insertion order) and byte index tables.
#[derive(Default)]
struct Scan {
    targets: IndexMap<i64, BTreeSet<i64>>,
    byte_sizes: IndexMap<i64, i64>,
}

fn scan_unit(patterns: &Patterns, name: &str, lines: &[String], scan: &mut Scan) -> Result<()> {
    for (i, line) in lines.iter().enumerate() {
        // py: make_text_tables.py:41-52 -- both patterns are tried on every line
        if let Some(m) = patterns.jt.captures(line) {
            let t = i64::from_str_radix(&m[1], 16)?;
            if (TEXT_LO..TEXT_HI).contains(&t) {
                let cases = scan.targets.entry(t).or_default();
                for follow in &lines[i + 1..lines.len().min(i + 400)] {
                    if let Some(c) = patterns.case.captures(follow) {
                        cases.insert(i64::from_str_radix(&c[1], 16)?);
                    } else if follow.contains("default:") {
                        break;
                    }
                }
            }
        }
        if let Some(m) = patterns.byte.captures(line) {
            let t = i64::from_str_radix(&m[1], 16)?;
            if (TEXT_LO..TEXT_HI).contains(&t) {
                // py: make_text_tables.py:57-61 -- the nearest `cmp` within 16 lines above
                let mut size = None;
                for back in lines[i.saturating_sub(16)..i].iter().rev() {
                    if let Some(c) = patterns.cmp.captures(back) {
                        size = Some(int_base0(&c[1])? + 1);
                        break;
                    }
                }
                match size {
                    Some(size) if size <= 1024 => {
                        let size = size as i64;
                        let slot = scan.byte_sizes.entry(t).or_insert(0);
                        *slot = (*slot).max(size);
                    }
                    _ => {
                        return Err(format!(
                            "no bound for the index table at {t:08x} ({name}:{})",
                            i + 1
                        )
                        .into())
                    }
                }
            }
        }
    }
    Ok(())
}

/// Compute the header from the mapped image bytes, the image base and the generated units.
pub fn render_header(img: &[u8], base: u32, units: &[(String, Vec<String>)]) -> Result<Output> {
    let base = i64::from(base);
    let patterns = Patterns::new();
    let mut scan = Scan::default();
    for (name, lines) in units {
        scan_unit(&patterns, name, lines, &mut scan)?;
    }
    let mut notes = Vec::new();

    // py: make_text_tables.py:68-73
    let entry = |t: i64, i: i64, cases: &BTreeSet<i64>| {
        let v = rd32(img, base, t + 4 * i);
        cases.contains(&v) || ((TEXT_LO..TEXT_HI).contains(&v) && (v - t).abs() < 0x2000)
    };

    let mut regions: Vec<(i64, i64)> = Vec::new();
    for (&t, cases) in &scan.targets {
        // py: make_text_tables.py:77-85 -- entries up to the last valid one
        let (mut last, mut misses) = (-1i64, 0);
        for i in 0..1024 {
            if entry(t, i, cases) {
                last = i;
                misses = 0;
            } else {
                misses += 1;
                if (last >= 0 && misses >= 2) || (last < 0 && i >= 3) {
                    break;
                }
            }
        }
        let n = last + 1;
        // py: make_text_tables.py:88-95 -- negative indices too
        let (mut first, mut misses) = (0i64, 0);
        for i in (-63..=-1).rev() {
            if entry(t, i, cases) {
                first = i;
                misses = 0;
            } else {
                misses += 1;
                if misses >= 2 {
                    break;
                }
            }
        }
        if n == 0 && first == 0 {
            notes.push(format!("skipped: no case in the table at {t:08x}"));
            continue;
        }
        regions.push((t + 4 * first, 4 * (n.max(0) - first)));
    }
    regions.extend(scan.byte_sizes.iter().map(|(&t, &n)| (t, n)));
    regions.sort();
    let mut merged: Vec<(i64, i64)> = Vec::new();
    for (va, n) in regions {
        match merged.last_mut() {
            Some(prev) if va <= prev.0 + prev.1 => prev.1 = prev.1.max(va + n - prev.0),
            _ => merged.push((va, n)),
        }
    }
    let mut blob = Vec::new();
    for &(va, n) in &merged {
        let start = ((va - base).max(0) as usize).min(img.len());
        let end = ((va - base + n).max(0) as usize).min(img.len());
        blob.extend_from_slice(&img[start..end.max(start)]);
    }

    // py: make_text_tables.py:112-131
    let mut out = String::new();
    out.push_str(
        "// Generated by scripts/make_text_tables.py from the lifted FlatOut2.exe: do not edit.\n",
    );
    out.push_str(
        "// The switch tables the lifted code reads in .text (code addresses and indices only).\n",
    );
    out.push_str("#pragma once\n#include <cstdint>\nnamespace fo2exe {\n");
    out.push_str(
        "struct TextTable { uint32_t va, size, offset; };\nconstexpr TextTable kTextTables[] = {\n",
    );
    let mut off = 0;
    for &(va, n) in &merged {
        let _ = writeln!(out, "    {{0x{va:08x}u, {n}, {off}}},");
        off += n;
    }
    out.push_str("};\nconstexpr uint8_t kTextTableBytes[] = {\n");
    for row in blob.chunks(24) {
        let cells: Vec<String> = row.iter().map(|b| format!("0x{b:02x}")).collect();
        let _ = writeln!(out, "    {},", cells.join(", "));
    }
    out.push_str("};\n}  // namespace fo2exe\n");
    Ok(Output {
        header: out,
        notes,
        dword_tables: scan.targets.len(),
        index_tables: scan.byte_sizes.len(),
        regions: merged.len(),
        bytes: blob.len(),
    })
}

fn read_units(gen: &Path) -> Result<Vec<(String, Vec<String>)>> {
    // py: make_text_tables.py:39 -- `sorted(glob.glob(join(gen, 'recomp_*.c')))`
    let mut names = Vec::new();
    for entry in std::fs::read_dir(gen).map_err(|e| format!("{}: {e}", gen.display()))? {
        let name = entry?.file_name();
        let bytes = name.as_encoded_bytes();
        if bytes.starts_with(b"recomp_") && bytes.ends_with(b".c") {
            names.push(name);
        }
    }
    names.sort();
    names
        .into_iter()
        .map(|name| {
            let path = gen.join(&name);
            let lines = read_lines(&path)?;
            Ok((path.display().to_string(), lines))
        })
        .collect()
}

fn generate(exe: &Path, gen: &Path, out: &Path) -> Result<Output> {
    let image = Image::open(exe)?;
    let mapped = image.mapped_view()?;
    let units = read_units(gen)?;
    let result = render_header(mapped.bytes(), image.metadata().image_base, &units)?;
    std::fs::write(out, &result.header)?;
    Ok(result)
}

pub fn run(args: &[OsString]) -> CommandResult {
    cli::positionals(args, 3, 3, USAGE)?;
    let out = cli::path(&args[2]);
    let result = generate(cli::path(&args[0]), cli::path(&args[1]), out)?;
    for note in &result.notes {
        println!("{note}");
    }
    println!(
        "{} dword tables, {} index tables -> {} regions, {} bytes -> {}",
        result.dword_tables,
        result.index_tables,
        result.regions,
        result.bytes,
        out.display()
    );
    Ok(())
}
