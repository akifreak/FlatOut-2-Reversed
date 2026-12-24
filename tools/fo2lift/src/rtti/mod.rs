//! Owner: R4c. Ports pcrecomp's tools/cpp/rtti.py (the `--seeds` route).
//!
//! Recovers MSVC RTTI (type descriptors, complete object locators, vtables) from the exe and
//! writes the virtual-method addresses as catalog seeds. Only file-backed bytes are addressable.

use std::collections::{BTreeSet, HashMap, HashSet};
use std::ffi::OsString;
use std::path::Path;

use indexmap::IndexMap;
use regex::bytes::Regex;
use serde::Serialize;

use crate::cli::{self, CommandError, CommandResult};
use crate::pe::Image;
use crate::pyjson::{self, Style};
use crate::Result;

#[cfg(test)]
mod tests;

const USAGE: &str = "fo2lift rtti <exe> --seeds <out.json>";

/// py: rtti.py:75 `Image` -- a raw-bounded view over the file bytes.
pub struct Raw<'a> {
    d: &'a [u8],
    /// `(va, raw_offset, raw_size, is_code)` in section-table order, as VAs of any width.
    secs: Vec<(i64, i64, i64, bool)>,
    code: Vec<(i64, i64)>,
}

impl<'a> Raw<'a> {
    pub fn new(image: &'a Image) -> Self {
        let meta = image.metadata();
        // py: rtti.py:86-91 -- the PE section list of `analyze_pe`
        let secs: Vec<_> = meta
            .sections
            .iter()
            .map(|s| {
                (
                    i64::from(meta.image_base) + i64::from(s.virtual_address),
                    i64::from(s.raw_offset),
                    i64::from(s.raw_size),
                    s.is_code(),
                )
            })
            .collect();
        let code = secs
            .iter()
            .filter(|s| s.3)
            .map(|&(v, _, rs, _)| (v, v + rs))
            .collect();
        Self {
            d: image.raw(),
            secs,
            code,
        }
    }

    /// py: rtti.py:93 `raw`
    fn raw(&self, va: i64) -> Option<i64> {
        self.secs
            .iter()
            .find(|&&(v, _, rs, _)| v <= va && va < v + rs)
            .map(|&(v, r, _, _)| r + (va - v))
    }

    /// py: rtti.py:99 `u32`
    fn u32(&self, va: i64) -> Option<u32> {
        let r = self.raw(va)?;
        if r < 0 || r + 4 > self.d.len() as i64 {
            return None;
        }
        let r = r as usize;
        Some(u32::from_le_bytes(self.d[r..r + 4].try_into().unwrap()))
    }

    /// py: rtti.py:105 `is_code`
    fn is_code(&self, va: i64) -> bool {
        self.code.iter().any(|&(lo, hi)| lo <= va && va < hi)
    }

    /// py: rtti.py:108 `follow_thunk` -- a bare `jmp rel32`, taken one hop when it lands in code.
    fn follow_thunk(&self, va: i64) -> Option<i64> {
        let b = self.raw(va)?;
        if b < 0 || b + 5 > self.d.len() as i64 || self.d[b as usize] != 0xE9 {
            return None;
        }
        let b = b as usize;
        let rel = i32::from_le_bytes(self.d[b + 1..b + 5].try_into().unwrap());
        let target = (va + 5 + i64::from(rel)) & 0xFFFF_FFFF;
        self.is_code(target).then_some(target)
    }

    /// Python's `img.d[r:r + rs]` for a section.
    fn section_bytes(&self, r: i64, rs: i64) -> &[u8] {
        let len = self.d.len() as i64;
        let start = r.clamp(0, len) as usize;
        let end = (r + rs).clamp(0, len) as usize;
        &self.d[start..end.max(start)]
    }

    /// The scan limit shared by the locator and vtable scans: `min(rs, len(d) - r)`.
    fn limit(&self, r: i64, rs: i64) -> i64 {
        rs.min(self.d.len() as i64 - r)
    }
}

/// py: rtti.py:131 `type_descriptors` -- `{typedescriptor_va: decorated_name}`.
fn type_descriptors(img: &Raw) -> HashMap<i64, String> {
    // py: rtti.py:68 TD_NAME
    let td_name = Regex::new(r"(?-u)\.\?A[VU][A-Za-z0-9_@?$]{2,250}@@\x00").unwrap();
    let mut out = HashMap::new();
    for &(v, r, rs, _) in &img.secs {
        for m in td_name.find_iter(img.section_bytes(r, rs)) {
            let name: String = m.as_bytes()[..m.len() - 1]
                .iter()
                .map(|&b| char::from(b))
                .collect();
            out.insert(v + m.start() as i64 - 8, name);
        }
    }
    out
}

/// A complete object locator: decorated name, subobject offset, class hierarchy descriptor VA.
struct Col {
    name: String,
    pcd: u32,
}

/// py: rtti.py:141 `locators` -- in discovery order; a repeated VA keeps its first position.
fn locators(img: &Raw, td: &HashMap<i64, String>) -> IndexMap<i64, Col> {
    let mut out = IndexMap::new();
    for &(v, r, rs, _) in &img.secs {
        let limit = img.limit(r, rs);
        let mut off = 0;
        while off < (limit - 20).max(0) {
            let at = (r + off) as usize;
            let word = |i: usize| {
                u32::from_le_bytes(img.d[at + 4 * i..at + 4 * i + 4].try_into().unwrap())
            };
            let (sig, ptd, pcd) = (word(0), word(3), word(4));
            // py: rtti.py:147-152 -- sig is 0 for 32-bit MSVC RTTI
            if sig == 0 && td.contains_key(&i64::from(ptd)) && img.raw(i64::from(pcd)).is_some() {
                out.insert(
                    v + off,
                    Col {
                        name: td[&i64::from(ptd)].clone(),
                        pcd,
                    },
                );
            }
            off += 4;
        }
    }
    out
}

/// py: rtti.py:155 `hierarchy` -- `{decorated_name: [base names]}`.
fn hierarchy(
    img: &Raw,
    td: &HashMap<i64, String>,
    cols: &IndexMap<i64, Col>,
) -> IndexMap<String, Vec<String>> {
    let mut out: IndexMap<String, Vec<String>> = IndexMap::new();
    for col in cols.values() {
        if out.contains_key(&col.name) {
            continue;
        }
        let pcd = i64::from(col.pcd);
        let n = img.u32(pcd + 8);
        let pba = img.u32(pcd + 12);
        let (Some(n), Some(pba)) = (n, pba) else {
            continue;
        };
        if n == 0 || n >= 200 || img.raw(i64::from(pba)).is_none() {
            continue;
        }
        let mut bases = Vec::new();
        let mut complete = true;
        for i in 0..i64::from(n) {
            let Some(b) = img.u32(i64::from(pba) + i * 4) else {
                complete = false;
                break;
            };
            if img.raw(i64::from(b)).is_none() {
                complete = false;
                break;
            }
            match img.u32(i64::from(b)).and_then(|p| td.get(&i64::from(p))) {
                Some(name) => bases.push(name.clone()),
                None => {
                    complete = false;
                    break;
                }
            }
        }
        if complete {
            out.insert(col.name.clone(), bases);
        }
    }
    out
}

/// One vtable: its decorated class name and the slots (virtual method VAs).
struct Vtable {
    name: String,
    methods: Vec<u32>,
}

/// py: rtti.py:178 `vtables` -- every section, code included; one entry per COL reference.
fn vtables(img: &Raw, cols: &IndexMap<i64, Col>) -> Vec<Vtable> {
    let mut out = Vec::new();
    for &(v, r, rs, _) in &img.secs {
        let limit = img.limit(r, rs);
        let mut off = 0;
        while off < (limit - 4).max(0) {
            let at = (r + off) as usize;
            let w = u32::from_le_bytes(img.d[at..at + 4].try_into().unwrap());
            if let Some(col) = cols.get(&i64::from(w)) {
                let start = v + off + 4;
                let mut methods = Vec::new();
                // py: rtti.py:206 -- `img.u32(...) or 0` makes a missing word the null address
                while let Some(m) = img
                    .u32(start + 4 * methods.len() as i64)
                    .filter(|&m| img.is_code(i64::from(m)))
                {
                    methods.push(m);
                }
                if !methods.is_empty() {
                    out.push(Vtable {
                        name: col.name.clone(),
                        methods,
                    });
                }
            }
            off += 4;
        }
    }
    out
}

/// py: rtti.py:30 `demangle`
fn demangle(name: &str) -> String {
    let mut name = name;
    if (name.starts_with(".?AV") || name.starts_with(".?AU")) && name.ends_with("@@") {
        name = &name[4..name.len() - 2];
    }
    if let Some(rest) = name.strip_prefix("?$") {
        name = rest;
    }
    name.to_owned()
}

/// Everything the script recovers that its `--seeds` run reports.
pub struct Recovery {
    pub type_descriptors: usize,
    pub locators: usize,
    pub vtables: usize,
    pub classes: usize,
    /// py: `seeds(result)` -- sorted virtual-method addresses, thunks followed.
    pub seeds: Vec<u32>,
    pub owned: usize,
}

/// py: rtti.py:217 `recover` plus the counts `main` prints.
pub fn recover(image: &Image) -> Recovery {
    let img = Raw::new(image);
    let td = type_descriptors(&img);
    let cols = locators(&img, &td);
    let vts = vtables(&img, &cols);
    let hier = hierarchy(&img, &td, &cols);

    // py: rtti.py:224-232 -- first hop of every distinct slot
    let mut thunks: HashMap<u32, u32> = HashMap::new();
    for m in vts.iter().flat_map(|v| &v.methods) {
        if !thunks.contains_key(m) {
            if let Some(t) = img.follow_thunk(i64::from(*m)) {
                thunks.insert(*m, t as u32);
            }
        }
    }
    let resolve = |m: u32| thunks.get(&m).copied().unwrap_or(m);

    // py: rtti.py:253 `seeds`
    let seeds: Vec<u32> = vts
        .iter()
        .flat_map(|v| v.methods.iter().map(|&m| resolve(m)))
        .collect::<BTreeSet<_>>()
        .into_iter()
        .collect();

    // py: rtti.py:287 `owning_class` (only the count is reported)
    let ancestors: HashMap<String, HashSet<String>> = hier
        .iter()
        .map(|(k, v)| (demangle(k), v.iter().map(|b| demangle(b)).collect()))
        .collect();
    let mut by_class: HashMap<u32, BTreeSet<String>> = HashMap::new();
    for v in &vts {
        for &m in &v.methods {
            by_class
                .entry(resolve(m))
                .or_default()
                .insert(demangle(&v.name));
        }
    }
    let owned = by_class
        .values()
        .filter(|classes| {
            classes.len() == 1
                || classes
                    .iter()
                    .filter(|c| {
                        classes
                            .iter()
                            .all(|o| ancestors.get(o).is_some_and(|set| set.contains(*c)))
                    })
                    .count()
                    == 1
        })
        .count();
    let classes: BTreeSet<String> = vts.iter().map(|v| demangle(&v.name)).collect();
    Recovery {
        type_descriptors: td.len(),
        locators: cols.len(),
        vtables: vts.len(),
        classes: classes.len(),
        seeds,
        owned,
    }
}

#[derive(Serialize)]
struct Seed {
    address: u32,
    address_hex: String,
    note: &'static str,
}

/// The `--seeds` document, as `json.dump(doc, f, indent=1)` writes it.
pub fn seeds_json(seeds: &[u32]) -> String {
    let doc: Vec<Seed> = seeds
        .iter()
        .map(|&address| Seed {
            address,
            address_hex: format!("0x{address:08X}"),
            note: "virtual method from RTTI vtable",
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
    // py: rtti.py:314-325 -- argparse: the exe is positional, `--seeds` takes a value
    let (seeds_path, rest) = cli::take_option(args, "--seeds")?;
    cli::positionals(&rest, 1, 1, USAGE)?;
    let seeds_path = seeds_path.ok_or_else(|| CommandError::Usage(format!("usage: {USAGE}")))?;
    let exe = cli::path(&rest[0]);
    let image = Image::open(exe)?;
    let r = recover(&image);

    let base = exe
        .file_name()
        .map_or_else(String::new, |n| n.to_string_lossy().into_owned());
    println!("[*] {base}");
    println!("[*] type descriptors : {}", thousands(r.type_descriptors));
    println!("[*] complete object locators : {}", thousands(r.locators));
    println!("[*] vtables          : {}", thousands(r.vtables));
    println!("[*] classes          : {}", thousands(r.classes));
    println!(
        "[*] virtual methods  : {}  ({} attributable to one class)",
        thousands(r.seeds.len()),
        thousands(r.owned)
    );
    if r.type_descriptors == 0 {
        println!(
            "[*] No RTTI. This binary is C, or was built with RTTI off. That is a normal result."
        );
    }
    write_seeds(cli::path(&seeds_path), &r.seeds)?;
    println!(
        "[*] wrote {} ({} seeds)",
        Path::new(&seeds_path).display(),
        thousands(r.seeds.len())
    );
    Ok(())
}

fn write_seeds(path: &Path, seeds: &[u32]) -> Result<()> {
    std::fs::write(path, seeds_json(seeds)).map_err(|e| format!("{}: {e}", path.display()).into())
}
