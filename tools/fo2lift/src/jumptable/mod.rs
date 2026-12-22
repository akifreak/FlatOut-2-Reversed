//! Owner: R5 (jump-table seed command).

use std::collections::{BTreeMap, BTreeSet, HashSet};
use std::ffi::OsString;
use std::path::Path;

use serde::Serialize;

use crate::catalog::Catalog;
use crate::cli::{self, CommandResult};
use crate::cs::{Decode, Decoder, Mode, OperandKind};
use crate::pe::Image;
use crate::pyjson::Style;
use crate::{seeds, Result};

#[derive(Debug, Eq, PartialEq, Serialize)]
struct Seed {
    address: u32,
    source: String,
}

fn collect(
    bytes: &[u8],
    base: u32,
    text: std::ops::Range<u32>,
    blocks: BTreeSet<(u32, u32)>,
) -> Result<(usize, Vec<Seed>)> {
    let mut decoder = Decoder::new(Mode::Detail)?;
    let mut tables = HashSet::new();
    let mut seeds = BTreeMap::new();
    // py: jump_table_seeds.py:30-52 -- unique blocks in sorted order; keep
    // the first instruction's provenance for each table and each target.
    for (start, end) in blocks {
        let code = python_slice(
            bytes,
            i64::from(start) - i64::from(base),
            i64::from(end) - i64::from(base),
        );
        let mut offset = 0;
        while offset < code.len() {
            let address = start
                .checked_add(u32::try_from(offset)?)
                .ok_or("jump-table scan outside PE32 address space")?;
            let Decode::Instruction(ins) = decoder.decode_one(&code[offset..], address)? else {
                break;
            };
            offset += usize::from(ins.size);
            let [op] = ins.operands.as_slice() else {
                continue;
            };
            let OperandKind::Memory(memory) = op.kind else {
                continue;
            };
            if ins.mnemonic != "jmp" || memory.scale != 4 || memory.index == 0 || memory.base != 0 {
                continue;
            }
            let table = memory.disp as u32;
            let Some(rva) = table
                .checked_sub(base)
                .filter(|&rva| (rva as usize) < bytes.len())
            else {
                continue;
            };
            if !tables.insert(table) {
                continue;
            }
            for step in [4, -4] {
                let mut off = i64::from(rva) + step.min(0);
                while off >= 0 && off + 4 <= bytes.len() as i64 {
                    let off_usize = off as usize;
                    let target = u32::from_le_bytes(bytes[off_usize..off_usize + 4].try_into()?);
                    if !text.contains(&target) {
                        break;
                    }
                    seeds
                        .entry(target)
                        .or_insert_with(|| format!("jump table {table:08x} via {address:08x}"));
                    off += step;
                }
            }
        }
    }
    Ok((
        tables.len(),
        seeds
            .into_iter()
            .map(|(address, source)| Seed { address, source })
            .collect(),
    ))
}

pub(super) fn python_slice(bytes: &[u8], start: i64, end: i64) -> &[u8] {
    let len = bytes.len() as i64;
    let index = |i: i64| (if i < 0 { len + i } else { i }).clamp(0, len) as usize;
    let start = index(start);
    &bytes[start..index(end).max(start)]
}

fn generate(image: &Path, catalog: &Path, out: &Path) -> Result<()> {
    let image = Image::open(image)?;
    let mapped = image.mapped_view()?;
    let base = mapped.image_base();
    let text = image
        .metadata()
        .sections
        .iter()
        .find(|s| &s.name == b".text\0\0\0")
        .ok_or("image has no .text section")?;
    let lo = base
        .checked_add(text.virtual_address)
        .ok_or(".text starts outside PE32 address space")?;
    let hi = lo
        .checked_add(text.virtual_size)
        .ok_or(".text ends outside PE32 address space")?;
    let catalog: Catalog = seeds::read(catalog)?;
    let blocks = catalog
        .functions
        .into_iter()
        .flat_map(|f| f.blocks)
        .map(|(s, e, _, _)| (s, e))
        .collect();
    let (tables, doc) = collect(mapped.bytes(), base, lo..hi, blocks)?;
    seeds::write(out, &doc, Style::Default)?;
    println!(
        "[*] {tables} jump tables, {} targets -> {}",
        doc.len(),
        out.display()
    );
    Ok(())
}

pub fn run(args: &[OsString]) -> CommandResult {
    cli::positionals(
        args,
        3,
        3,
        "usage: fo2lift jump-table-seeds <image> <catalog.json> <out.json>",
    )?;
    generate(
        cli::path(&args[0]),
        cli::path(&args[1]),
        cli::path(&args[2]),
    )?;
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn sorted_blocks_and_bidirectional_tables_preserve_first_provenance() {
        let mut image = [0; 0x40];
        image[..7].copy_from_slice(b"\xff\x24\x85\x24\x10\x00\x00");
        image[8..15].copy_from_slice(b"\xff\x24\x85\x34\x10\x00\x00");
        image[0x20..0x24].copy_from_slice(&0x1014u32.to_le_bytes());
        image[0x24..0x28].copy_from_slice(&0x1018u32.to_le_bytes());
        image[0x34..0x38].copy_from_slice(&0x1018u32.to_le_bytes());
        let (tables, seeds) = collect(
            &image,
            0x1000,
            0x1000..0x1020,
            BTreeSet::from([(0x1008, 0x100f), (0x1000, 0x1007)]),
        )
        .unwrap();
        assert_eq!(tables, 2);
        assert_eq!(
            seeds,
            [
                Seed {
                    address: 0x1014,
                    source: "jump table 00001024 via 00001000".to_owned()
                },
                Seed {
                    address: 0x1018,
                    source: "jump table 00001024 via 00001000".to_owned()
                },
            ]
        );
    }
}
