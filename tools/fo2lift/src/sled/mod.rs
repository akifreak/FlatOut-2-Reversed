//! Owner: R4c-S2. Ports portmaster's scripts/sled_seeds.py (in place; stretch).
//!
//! `neg r; add r, imm; jmp r` jumps n bytes before `imm`, into a sled of identical one-byte
//! instructions. Every entry of the sled becomes a function, disassembled on its own and
//! appended to the catalog in place.

use std::collections::BTreeSet;
use std::ffi::OsString;
use std::path::Path;

use crate::catalog::{Catalog, CatalogFunction};
use crate::cli::{self, CommandResult};
use crate::cs::{Decode, Decoder, Mode};
use crate::disasm::Disassembler;
use crate::pe::Image;
use crate::pyjson::Style;
use crate::Result;

#[cfg(test)]
mod tests;

const USAGE: &str = "fo2lift sled-seeds <exe> <catalog.json>";

/// py: sled_seeds.py:45-56 / data_pointer_rescue.py:60-70 -- disassemble each address on its own
/// and append the ones that give blocks. Returns how many were added.
pub(crate) fn append_functions(
    dis: &mut Disassembler,
    catalog: &mut Catalog,
    vas: impl IntoIterator<Item = u32>,
) -> Result<usize> {
    let mut added = 0;
    for va in vas {
        let Some(function) = dis
            .disassemble_function(va)?
            .filter(|f| !f.blocks.is_empty())
        else {
            continue;
        };
        catalog.functions.push(CatalogFunction::from(function));
        added += 1;
    }
    // py: `cat["functions"].sort(key=...)` is stable
    catalog.functions.sort_by_key(|f| f.address);
    Ok(added)
}

/// py: `img[i]` on the mapped image (a negative index wraps; past the end is an error).
fn byte_at(img: &[u8], index: i64) -> Result<u8> {
    let i = if index < 0 {
        index + img.len() as i64
    } else {
        index
    };
    usize::try_from(i)
        .ok()
        .and_then(|i| img.get(i))
        .copied()
        .ok_or_else(|| format!("index {index} out of range of the mapped image").into())
}

/// py: sled_seeds.py:28-44 -- the sled entries found in `catalog`'s blocks.
pub fn sled_targets(
    img: &[u8],
    base: u32,
    code: std::ops::Range<u32>,
    catalog: &Catalog,
) -> Result<BTreeSet<u32>> {
    let mut decoder = Decoder::new(Mode::Probe)?;
    let mut targets = BTreeSet::new();
    for f in &catalog.functions {
        for (s, e, _, _) in &f.blocks {
            // py: `img[s - base:e - base]`, clipped like any slice
            let lo = (s.wrapping_sub(base) as usize).min(img.len());
            let hi = (e.wrapping_sub(base) as usize).min(img.len()).max(lo);
            // py: `md.disasm(code, s)` stops at the first undecodable byte
            let mut ins = Vec::new();
            let mut at = lo;
            while at < hi {
                let Decode::Instruction(i) =
                    decoder.decode_one(&img[at..hi], s + (at - lo) as u32)?
                else {
                    break;
                };
                at += usize::from(i.size);
                ins.push(i);
            }
            for w in ins.windows(3) {
                let (a, b, c) = (&w[0], &w[1], &w[2]);
                if a.mnemonic != "neg"
                    || b.mnemonic != "add"
                    || c.mnemonic != "jmp"
                    || !b.op_str.starts_with(&format!("{}, ", a.op_str))
                    || c.op_str != a.op_str
                {
                    continue;
                }
                // py: `int(b.op_str.split(", ")[1], 0)`; a failure is a skip, and a value
                // outside the 32-bit code range fails the range test below anyway
                let Some(end) = b
                    .op_str
                    .split(", ")
                    .nth(1)
                    .and_then(|t| cli::address(t).ok())
                else {
                    continue;
                };
                if !code.contains(&end) {
                    continue;
                }
                let op = byte_at(img, i64::from(end) - 1 - i64::from(base))?;
                let mut va = end;
                while byte_at(img, i64::from(va) - 1 - i64::from(base))? == op && end - va < 64 {
                    va -= 1;
                }
                targets.extend(va..=end);
            }
        }
    }
    Ok(targets)
}

fn generate(exe: &Path, catalog_path: &Path) -> Result<(usize, usize)> {
    let image = Image::open(exe)?;
    let meta = image.metadata();
    let code = meta
        .catalog_code_range()
        .ok_or("image has no catalog code range")?;
    let mapped = image.mapped_view()?;
    let mut catalog: Catalog = crate::seeds::read(catalog_path)?;
    let known: BTreeSet<u32> = catalog.functions.iter().map(|f| f.address).collect();
    let targets = sled_targets(mapped.bytes(), meta.image_base, code, &catalog)?;
    let mut dis = Disassembler::new(image.file_view(), None)?;
    let added = append_functions(&mut dis, &mut catalog, targets.difference(&known).copied())?;
    crate::seeds::write(catalog_path, &catalog, Style::Default)?;
    Ok((targets.len(), added))
}

pub fn run(args: &[OsString]) -> CommandResult {
    cli::positionals(args, 2, 2, USAGE)?;
    let path = cli::path(&args[1]);
    let (sled, added) = generate(cli::path(&args[0]), path)?;
    println!(
        "[*] {sled} sled entries, {added} added to {}",
        path.display()
    );
    Ok(())
}
