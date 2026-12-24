//! Owner: R4c. Ports portmaster's scripts/reloc_seeds.py.
//!
//! Every base-relocated (HIGHLOW) pointer that lands in an executable section's virtual range.

use std::collections::BTreeSet;
use std::ffi::OsString;
use std::path::Path;

use serde::Serialize;

use crate::cli::{self, CommandResult};
use crate::pe::Image;
use crate::pyjson::Style;
use crate::Result;

#[cfg(test)]
pub(crate) mod synth;
#[cfg(test)]
mod tests;

const USAGE: &str = "fo2lift reloc-seeds <exe> <out.json>";

#[derive(Serialize)]
struct Seed {
    address: u32,
    note: &'static str,
}

/// The sorted, unique relocated code pointers of `image`.
pub fn relocated_code_pointers(image: &Image) -> Result<BTreeSet<u32>> {
    let meta = image.metadata();
    let base = u64::from(meta.image_base);
    // py: reloc_seeds.py:9-10 -- the IMAGE_SCN_MEM_EXECUTE flag only, and virtual_size
    // (not raw_size) bounds the range; the ranges stay unbounded integers.
    let code: Vec<(u64, u64)> = meta
        .sections
        .iter()
        .filter(|s| s.characteristics & 0x2000_0000 != 0)
        .map(|s| {
            let lo = base + u64::from(s.virtual_address);
            (lo, lo + u64::from(s.virtual_size))
        })
        .collect();
    let mapped = image.mapped_view()?;
    let bytes = mapped.bytes();
    let mut seeds = BTreeSet::new();
    for block in &meta.relocations {
        for entry in &block.entries {
            // py: reloc_seeds.py:15-16 -- type 3 is IMAGE_REL_BASED_HIGHLOW
            if entry.kind != 3 {
                continue;
            }
            // py: reloc_seeds.py:17 -- a slice past the end of the buffer is short, not an error
            let start = (entry.rva as usize).min(bytes.len());
            let end = (entry.rva as usize + 4).min(bytes.len());
            let value = bytes[start..end]
                .iter()
                .rev()
                .fold(0u64, |acc, b| acc << 8 | u64::from(*b));
            if code.iter().any(|&(lo, hi)| lo <= value && value < hi) {
                seeds.insert(value as u32);
            }
        }
    }
    Ok(seeds)
}

fn generate(exe: &Path, out: &Path) -> Result<usize> {
    let image = Image::open(exe)?;
    let seeds = relocated_code_pointers(&image)?;
    let rows: Vec<Seed> = seeds
        .iter()
        .map(|&address| Seed {
            address,
            note: "relocated code pointer",
        })
        .collect();
    // py: reloc_seeds.py:21 -- plain json.dump: default separators, no trailing newline
    crate::pyjson::to_writer(
        &mut std::io::BufWriter::new(std::fs::File::create(out)?),
        &rows,
        Style::Default,
    )?;
    Ok(seeds.len())
}

pub fn run(args: &[OsString]) -> CommandResult {
    cli::positionals(args, 2, 2, USAGE)?;
    let out = cli::path(&args[1]);
    let count = generate(cli::path(&args[0]), out)?;
    println!("[*] {count} relocated code pointers -> {}", out.display());
    Ok(())
}
