//! Owner: R5 (module preparation and relocated-pointer seeds).

use std::collections::BTreeSet;
use std::ffi::OsString;
use std::ops::Range;
use std::path::Path;

use serde::Serialize;

use crate::cli::{self, CommandError, CommandResult};
use crate::pe::{self, Image, Metadata};
use crate::pyjson::Style;
use crate::{seeds, Result};

const FRAMED: &[&[u8]] = &[b"\x55\x8b\xec", b"\x8b\xff\x55"];
const PROLOGUES: &[&[u8]] = &[
    b"\x55\x8b\xec",
    b"\x8b\xff\x55",
    b"\x6a\xff\x68",
    b"\x83\xec",
    b"\x81\xec",
    b"\x56",
    b"\x57",
    b"\x53",
    b"\x8b\x44\x24",
    b"\x8b\x4c\x24",
    b"\x8b\x54\x24",
    b"\x6a",
    b"\x68",
    b"\x33\xc0",
    b"\xb8",
];

pub(super) fn executable_ranges(meta: &Metadata) -> Result<Vec<Range<u32>>> {
    meta.sections
        .iter()
        .filter(|s| s.characteristics & 0x20000000 != 0)
        .map(|s| {
            let lo = meta
                .image_base
                .checked_add(s.virtual_address)
                .ok_or("section starts outside PE32 address space")?;
            let hi = lo
                .checked_add(s.virtual_size)
                .ok_or("section ends outside PE32 address space")?;
            Ok(lo..hi)
        })
        .collect()
}

pub(super) fn looks_like_function(bytes: &[u8], rva: i64, wrapping_indexes: bool) -> bool {
    let head = crate::jumptable::python_slice(bytes, rva, rva + 3);
    let at = |i| {
        let index = if i < 0 && wrapping_indexes {
            bytes.len() as i64 + i
        } else {
            i
        };
        usize::try_from(index)
            .ok()
            .and_then(|index| bytes.get(index))
            .copied()
    };
    // py: prepare_module.py:38-45; reachable_filter.py:51-58 -- the
    // latter omits the nonnegative guards on its look-behind indexes.
    let before = at(rva - 1);
    if matches!(before, Some(0xcc | 0x90 | 0xc3)) {
        return before != Some(0xc3) || PROLOGUES.iter().any(|p| head.starts_with(p));
    }
    let prefixes = if at(rva - 3) == Some(0xc2) {
        PROLOGUES
    } else {
        FRAMED
    };
    prefixes.iter().any(|p| head.starts_with(p))
}

pub(super) fn dword(bytes: &[u8], rva: i64) -> u32 {
    let data = crate::jumptable::python_slice(bytes, rva, rva + 4);
    let mut word = [0; 4];
    word[..data.len()].copy_from_slice(data);
    u32::from_le_bytes(word)
}

#[derive(Serialize)]
struct Seed {
    address: u32,
    note: String,
}

fn prepare(src: &Path, base: u32, dst: &Path, seeds_path: &Path) -> Result<()> {
    let old = Image::open(src)?.metadata().image_base;
    let image = pe::relocate_write_reopen(src, base, dst)?;
    let meta = image.metadata();
    let code = executable_ranges(meta)?;
    let at_base = |rva| {
        base.checked_add(rva)
            .ok_or("seed outside PE32 address space")
    };
    let mut entries = vec![Seed {
        address: at_base(meta.entry_point_rva)?,
        note: "entry".to_owned(),
    }];
    for export in &meta.exports {
        let note = match export.name.as_deref().filter(|name| !name.is_empty()) {
            Some(name) => format!("export {}", std::str::from_utf8(name)?),
            None => format!("export #{}", export.ordinal),
        };
        entries.push(Seed {
            address: at_base(export.rva)?,
            note,
        });
    }
    let mapped = image.mapped_view()?;
    let mut pointers = BTreeSet::new();
    for relocation in meta
        .relocations
        .iter()
        .flat_map(|b| &b.entries)
        .filter(|r| r.kind == 3)
    {
        let value = dword(mapped.bytes(), i64::from(relocation.rva));
        if code.iter().any(|range| range.contains(&value))
            && looks_like_function(mapped.bytes(), i64::from(value - base), false)
        {
            pointers.insert(value);
        }
    }
    entries.extend(pointers.iter().copied().map(|address| Seed {
        address,
        note: "relocated code pointer".to_owned(),
    }));
    seeds::write(seeds_path, &entries, Style::IndentOne)?;
    println!(
        "[*] {}: base {old:#x} -> {base:#x}, {} seeds ({} code pointers) -> {}",
        src.display(),
        entries.len(),
        pointers.len(),
        dst.display()
    );
    Ok(())
}

pub fn run(args: &[OsString]) -> CommandResult {
    cli::positionals(
        args,
        4,
        4,
        "usage: fo2lift prepare-module <original.dll> <base> <analysis.dll> <seeds.json>",
    )?;
    let text = args[1]
        .to_str()
        .ok_or_else(|| CommandError::Usage("base must be a PE32 address".to_owned()))?;
    let base = cli::address(text).map_err(|error| CommandError::Usage(error.to_string()))?;
    prepare(
        cli::path(&args[0]),
        base,
        cli::path(&args[2]),
        cli::path(&args[3]),
    )?;
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn pointer_seed_prologues_depend_on_preceding_padding_and_returns() {
        assert!(looks_like_function(b"\x90\x00\x00\x00", 1, false));
        assert!(looks_like_function(b"\xcc\x00\x00\x00", 1, false));
        assert!(!looks_like_function(b"\xc3\x00\x00\x00", 1, false));
        assert!(looks_like_function(b"\xc3\x56\x90\x90", 1, false));
        assert!(looks_like_function(b"\xc2\x00\x00\x56", 3, false));
        assert!(!looks_like_function(b"\xc2\x00\x00\x00", 3, false));
        assert!(!looks_like_function(b"\x56\x00\x00\x90", 0, false));
        assert!(looks_like_function(b"\x56\x00\x00\x90", 0, true));
        assert!(looks_like_function(b"\x55\x8b\xec", 0, false));
        assert!(looks_like_function(b"\x8b\xff\x55", 0, false));
    }
}
