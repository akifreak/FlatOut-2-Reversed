//! Owner: R4c-S2. Ports portmaster's scripts/data_pointer_rescue.py (in place; stretch).
//!
//! Every base-relocated pointer that targets code and is not yet a function start is
//! disassembled on its own and appended to the catalog; pointers held in `.text` count only when
//! the target follows padding, a `ret` or the end of a table, and jump-table entries
//! (`jumptable_seeds.json` next to the catalog) are case labels and are left out.

use std::collections::{BTreeSet, HashSet};
use std::ffi::OsString;
use std::path::Path;

use serde_json::Value;

use crate::catalog::Catalog;
use crate::cli::{self, CommandResult};
use crate::disasm::Disassembler;
use crate::pe::Image;
use crate::pyjson::Style;
use crate::sled::append_functions;
use crate::Result;

#[cfg(test)]
mod tests;

const USAGE: &str = "fo2lift data-pointer-rescue <exe> <catalog.json>";

/// The inputs of the scan that come from the PE.
pub struct Pe<'a> {
    /// The mapped image, indexed by RVA.
    pub img: &'a [u8],
    pub base: u32,
    /// `(rva, kind)` of every base relocation, in file order.
    pub relocs: Vec<(u32, u16)>,
    /// Executable sections as RVA ranges `[va, va + virtual_size)`.
    pub code: Vec<(i64, i64)>,
}

impl Pe<'_> {
    fn in_code_rva(&self, rva: i64) -> bool {
        self.code.iter().any(|&(lo, hi)| lo <= rva && rva < hi)
    }

    /// py: `int.from_bytes(img[p:p + 4], "little")` -- a short slice reads the bytes present.
    fn word(&self, p: u32) -> i64 {
        let start = (p as usize).min(self.img.len());
        let end = (p as usize + 4).min(self.img.len());
        self.img[start..end]
            .iter()
            .rev()
            .fold(0i64, |acc, b| acc << 8 | i64::from(*b))
    }

    /// py: `img[i]` with Python's negative wrap; past the end is an error.
    fn byte(&self, index: i64) -> Result<u8> {
        let i = if index < 0 {
            index + self.img.len() as i64
        } else {
            index
        };
        usize::try_from(i)
            .ok()
            .and_then(|i| self.img.get(i))
            .copied()
            .ok_or_else(|| format!("index {index} out of range of the mapped image").into())
    }
}

/// py: data_pointer_rescue.py:21-33 -- RVAs of the dwords of the jump tables.
fn table_entries(pe: &Pe, reloc_rvas: &HashSet<u32>, tables: &BTreeSet<i64>) -> HashSet<u32> {
    let mut in_table = HashSet::new();
    for &t in tables {
        let Ok(mut p) = u32::try_from(t) else {
            continue;
        };
        while reloc_rvas.contains(&p) && pe.in_code_rva(pe.word(p) - i64::from(pe.base)) {
            in_table.insert(p);
            p += 4;
        }
    }
    in_table
}

/// py: data_pointer_rescue.py:34-41 `starts_code`
fn starts_code(pe: &Pe, reloc_rvas: &HashSet<u32>, rva: i64) -> Result<bool> {
    if u32::try_from(rva).is_ok_and(|r| reloc_rvas.contains(&r)) || pe.byte(rva)? == 0 {
        return Ok(false);
    }
    Ok(matches!(pe.byte(rva - 1)?, 0xCC | 0x90 | 0xC3)
        || pe.byte(rva - 3)? == 0xC2
        || u32::try_from(rva - 4).is_ok_and(|r| reloc_rvas.contains(&r)))
}

/// The data-held code pointers that are not functions yet (py: `wanted`).
pub fn wanted(
    pe: &Pe,
    known: &HashSet<u32>,
    jump_table_rvas: &BTreeSet<i64>,
) -> Result<BTreeSet<u32>> {
    let reloc_rvas: HashSet<u32> = pe.relocs.iter().filter(|r| r.1 == 3).map(|r| r.0).collect();
    let in_table = table_entries(pe, &reloc_rvas, jump_table_rvas);
    let base = i64::from(pe.base);
    let mut wanted = BTreeSet::new();
    for &(rva, kind) in &pe.relocs {
        if kind != 3 || in_table.contains(&rva) {
            continue;
        }
        let value = pe.word(rva);
        if pe.in_code_rva(value - base)
            && !known.contains(&(value as u32))
            && (!pe.in_code_rva(i64::from(rva)) || starts_code(pe, &reloc_rvas, value - base)?)
        {
            wanted.insert(value as u32);
        }
    }
    Ok(wanted)
}

/// py: data_pointer_rescue.py:24-27 -- `int(source.split()[2], 16) - base` of each seed.
fn read_tables(path: &Path, base: u32) -> Result<BTreeSet<i64>> {
    if !path.exists() {
        return Ok(BTreeSet::new());
    }
    let seeds: Vec<Value> = crate::seeds::read(path)?;
    seeds
        .iter()
        .map(|s| {
            let source = s["source"]
                .as_str()
                .ok_or("jump-table seed without a source")?;
            let table = source
                .split_whitespace()
                .nth(2)
                .ok_or("short jump-table source")?;
            let table = table.trim_start_matches("0x").trim_start_matches("0X");
            Ok(i64::from_str_radix(table, 16)? - i64::from(base))
        })
        .collect()
}

fn generate(exe: &Path, catalog_path: &Path) -> Result<(usize, usize)> {
    let image = Image::open(exe)?;
    let meta = image.metadata();
    let mapped = image.mapped_view()?;
    let pe = Pe {
        img: mapped.bytes(),
        base: meta.image_base,
        relocs: meta
            .relocations
            .iter()
            .flat_map(|b| b.entries.iter().map(|e| (e.rva, e.kind)))
            .collect(),
        // py: data_pointer_rescue.py:21 -- IMAGE_SCN_MEM_EXECUTE, `Misc_VirtualSize`
        code: meta
            .sections
            .iter()
            .filter(|s| s.characteristics & 0x2000_0000 != 0)
            .map(|s| {
                (
                    i64::from(s.virtual_address),
                    i64::from(s.virtual_address) + i64::from(s.virtual_size),
                )
            })
            .collect(),
    };
    let mut catalog: Catalog = crate::seeds::read(catalog_path)?;
    let known: HashSet<u32> = catalog.functions.iter().map(|f| f.address).collect();
    let jt_path = catalog_path.parent().map_or_else(
        || Path::new("jumptable_seeds.json").to_owned(),
        |d| d.join("jumptable_seeds.json"),
    );
    let tables = read_tables(&jt_path, meta.image_base)?;
    let wanted = wanted(&pe, &known, &tables)?;
    let mut dis = Disassembler::new(image.file_view(), None)?;
    let added = append_functions(&mut dis, &mut catalog, wanted.iter().copied())?;
    crate::seeds::write(catalog_path, &catalog, Style::Default)?;
    Ok((wanted.len(), added))
}

pub fn run(args: &[OsString]) -> CommandResult {
    cli::positionals(args, 2, 2, USAGE)?;
    let path = cli::path(&args[1]);
    let (wanted, added) = generate(cli::path(&args[0]), path)?;
    println!(
        "[*] {wanted} data-held code pointers not yet functions, {added} added to {}",
        path.display()
    );
    Ok(())
}
