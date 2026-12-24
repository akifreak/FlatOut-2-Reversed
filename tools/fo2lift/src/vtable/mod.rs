//! Owner: R4c-S2. Ports pcrecomp's tools/cpp/vtable_scan.py (the --seeds mode; stretch).
//!
//! Finds vtable-shaped runs (three or more consecutive code pointers) in the exe's data
//! sections and seeds their slots that decode as a function body.

use std::collections::{BTreeMap, BTreeSet};
use std::ffi::OsString;
use std::path::Path;

use serde::Serialize;

use crate::cli::{self, CommandError, CommandResult};
use crate::disasm::Disassembler;
use crate::pe::{FileView, Image};
use crate::pyjson::{self, Style};
use crate::Result;

#[cfg(test)]
mod tests;

const USAGE: &str = "fo2lift vtable-scan <exe> --seeds <out.json>";
// py: vtable_scan.py:52
const MIN_VTABLE_ENTRIES: usize = 3;
// py: vtable_scan.py:72
const SKIP_SECTIONS: &[&str] = &[
    ".rsrc", ".idata", ".edata", ".reloc", ".tls", ".00cfg", ".pdata", ".didat", ".debug",
];

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Vtable {
    pub address: u32,
    pub entries: Vec<u32>,
    pub section: String,
}

/// py: `Disassembler.is_code_address`: inside a raw code range (`.bind` excluded).
fn is_code_address(view: &FileView, va: u32) -> bool {
    view.code_section_bounds(va).is_some()
}

/// py: vtable_scan.py:79 `find_vtables` with `include_code=False`.
pub fn find_vtables(view: &FileView) -> Vec<Vtable> {
    let data = view.raw_bytes();
    let mut out = Vec::new();
    for s in view.sections() {
        let name = String::from_utf8_lossy(s.trimmed_name()).to_lowercase();
        if s.is_code() || SKIP_SECTIONS.contains(&name.as_str()) {
            continue;
        }
        // py: vtable_scan.py:97-100 -- `min(raw_size, len(data) - raw_offset)`
        let size = i64::from(s.raw_size).min(data.len() as i64 - i64::from(s.raw_offset));
        if size <= 4 {
            continue;
        }
        let start = s.raw_offset as usize;
        let blob = &data[start..start + size as usize];
        let va = view.image_base().wrapping_add(s.virtual_address);
        let word = |at: usize| u32::from_le_bytes(blob[at..at + 4].try_into().unwrap());
        let mut i = 0;
        while i + 4 < blob.len() {
            if !is_code_address(view, word(i)) {
                i += 4;
                continue;
            }
            let mut entries = Vec::new();
            let mut j = i;
            while j + 4 < blob.len() {
                let w = word(j);
                if !is_code_address(view, w) {
                    break;
                }
                entries.push(w);
                j += 4;
            }
            if entries.len() >= MIN_VTABLE_ENTRIES {
                out.push(Vtable {
                    address: va.wrapping_add(i as u32),
                    entries,
                    section: String::from_utf8_lossy(s.trimmed_name()).into_owned(),
                });
                i = j;
            } else {
                i += 4;
            }
        }
    }
    out
}

/// py: vtable_scan.py:118 `filter_vtables` -- drop filler, stub tables and adjacent tables.
pub fn filter_vtables(vtables: Vec<Vtable>) -> Vec<Vtable> {
    vtables
        .into_iter()
        .filter(|vt| {
            let e = &vt.entries;
            if e.iter().collect::<BTreeSet<_>>().len() == 1 {
                return false;
            }
            if e.len() >= 4 {
                let diffs: Vec<i64> = e
                    .windows(2)
                    .map(|p| i64::from(p[1]) - i64::from(p[0]))
                    .collect();
                if diffs.iter().collect::<BTreeSet<_>>().len() == 1 && diffs[0] <= 16 {
                    return false;
                }
            }
            if e.len() >= 6 {
                let near = e
                    .windows(2)
                    .filter(|p| (i64::from(p[1]) - i64::from(p[0])).abs() <= 8)
                    .count();
                // py: `near > len(e) * 0.8`
                if near as f64 > e.len() as f64 * 0.8 {
                    return false;
                }
            }
            true
        })
        .collect()
}

/// py: vtable_scan.py:145 `scan` -- the vtables and the sorted, probe-gated methods.
pub fn scan(image: &Image) -> Result<(Vec<Vtable>, Vec<u32>)> {
    let view = image.file_view();
    let vts = filter_vtables(find_vtables(&view));
    let seen: BTreeSet<u32> = vts.iter().flat_map(|v| v.entries.iter().copied()).collect();
    let mut dis = Disassembler::new(image.file_view(), None)?;
    let mut methods = Vec::new();
    for m in seen {
        if dis.probes_as_function_body(m, 4096)? {
            methods.push(m);
        }
    }
    Ok((vts, methods))
}

#[derive(Serialize)]
struct Seed {
    address: u32,
    address_hex: String,
    note: &'static str,
}

/// The `--seeds` document, as `json.dump(doc, f, indent=1)` writes it.
pub fn seeds_json(methods: &[u32]) -> String {
    let doc: Vec<Seed> = methods
        .iter()
        .map(|&address| Seed {
            address,
            address_hex: format!("0x{address:08X}"),
            note: "method from a vtable-shaped run of code pointers",
        })
        .collect();
    pyjson::to_string(&doc, Style::IndentOne).expect("seed rows serialise")
}

/// Python's `f"{n:,}"`.
fn thousands(n: usize) -> String {
    let digits = n.to_string();
    let mut out = String::new();
    for (i, c) in digits.chars().enumerate() {
        if i > 0 && (digits.len() - i).is_multiple_of(3) {
            out.push(',');
        }
        out.push(c);
    }
    out
}

pub fn run(args: &[OsString]) -> CommandResult {
    // py: vtable_scan.py:158-175
    let (seeds_path, rest) = cli::take_option(args, "--seeds")?;
    cli::positionals(&rest, 1, 1, USAGE)?;
    let seeds_path = seeds_path.ok_or_else(|| CommandError::Usage(format!("usage: {USAGE}")))?;
    let exe = cli::path(&rest[0]);
    let image = Image::open(exe)?;
    let (vts, methods) = scan(&image)?;
    let mut by_sec: BTreeMap<&str, usize> = BTreeMap::new();
    for vt in &vts {
        *by_sec.entry(vt.section.as_str()).or_default() += 1;
    }
    let base = exe
        .file_name()
        .map_or_else(String::new, |n| n.to_string_lossy().into_owned());
    println!("[*] {base}");
    let sections = if by_sec.is_empty() {
        String::new()
    } else {
        let parts: Vec<String> = by_sec
            .iter()
            .map(|(n, c)| format!("{n}: {}", thousands(*c)))
            .collect();
        format!("({})", parts.join(", "))
    };
    println!(
        "[*] vtable candidates : {}  {sections}",
        thousands(vts.len())
    );
    println!("[*] distinct methods  : {}", thousands(methods.len()));
    if !vts.is_empty() {
        let mut sizes: Vec<usize> = vts.iter().map(|v| v.entries.len()).collect();
        sizes.sort_unstable();
        println!(
            "[*] slots per vtable  : min {}, median {}, max {}",
            sizes[0],
            sizes[sizes.len() / 2],
            sizes[sizes.len() - 1]
        );
    } else {
        println!("[*] No vtable-shaped runs found. If this is a C++ binary, try --include-code: the linker may have merged .rdata into .text.");
    }
    let path = Path::new(&seeds_path);
    std::fs::write(path, seeds_json(&methods))
        .map_err(|e| crate::Error::from(format!("{}: {e}", path.display())))?;
    println!(
        "[*] wrote {} ({} seeds)",
        path.display(),
        thousands(methods.len())
    );
    Ok(())
}
