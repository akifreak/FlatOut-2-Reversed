//! Owner: R5 (catalog command and output schema).

use std::ffi::OsString;
use std::fs::File;
use std::io::{BufWriter, Write};
use std::path::Path;
use std::time::Instant;

use serde::{Deserialize, Serialize};
use serde_json::Value;

use crate::cli::{self, CommandError, CommandResult};
use crate::disasm::{Disassembler, EntryKind, Function};
use crate::pe::Image;
use crate::pyjson::Style;
use crate::{seeds, Result};

/// JSON tuple [start, end, successors, is_exit_as_integer].
pub type CatalogBlock = (u32, u32, Vec<u32>, u8);

#[derive(Clone, Debug, Eq, PartialEq, Deserialize, Serialize)]
pub struct CatalogFunction {
    pub address: u32,
    pub end: u32,
    pub size: u32,
    pub entry_kind: EntryKind,
    pub is_thunk: bool,
    pub jump_targets: Vec<u32>,
    pub calls_to: Vec<u32>,
    pub blocks: Vec<CatalogBlock>,
}

#[derive(Clone, Debug, Eq, PartialEq, Deserialize, Serialize)]
pub struct Catalog {
    pub exe: String,
    pub image_base: u32,
    pub code_start: u32,
    pub code_end: u32,
    pub functions: Vec<CatalogFunction>,
}

impl From<Function> for CatalogFunction {
    fn from(function: Function) -> Self {
        Self {
            address: function.address,
            end: function.end,
            size: function.size,
            entry_kind: function.entry_kind,
            is_thunk: function.is_thunk,
            jump_targets: function.jump_targets.into_iter().collect(),
            calls_to: function.calls_to.into_iter().collect(),
            blocks: function
                .blocks
                .into_values()
                .map(|mut block| {
                    block.successors.sort_unstable();
                    block.successors.dedup();
                    (
                        block.start,
                        block.end,
                        block.successors,
                        u8::from(block.is_exit),
                    )
                })
                .collect(),
        }
    }
}

fn rescue_prologue(raw: &[u8], base: u32, va: u32) -> bool {
    // py: run_lift.py:64-70 -- intentionally index the raw file by RVA;
    // FileView's VA translation is only used for the subsequent decode.
    let Some(offset) = va.checked_sub(base).map(|rva| rva as usize) else {
        return false;
    };
    let head = raw.get(offset..).unwrap_or_default();
    [
        b"\x55\x8b\xec".as_slice(),
        b"\x8b\xff\x55",
        b"\x6a\xff\x68",
        b"\x83\xec",
        b"\x81\xec",
    ]
    .iter()
    .any(|prefix| head.starts_with(prefix))
}

fn build(exe: &Path, seeds_path: &Path, output: &Path, trace: Option<&Path>) -> Result<()> {
    let image = Image::open(exe)?;
    let meta = image.metadata();
    let base = meta.image_base;
    let range = meta
        .catalog_code_range()
        .ok_or("image has no catalog code range")?;
    let mut seeds = seeds::read::<Vec<Value>>(seeds_path)?
        .iter()
        .map(seeds::address)
        .collect::<Result<std::collections::BTreeSet<_>>>()?;
    seeds.insert(
        base.checked_add(meta.entry_point_rva)
            .ok_or("entry point outside PE32 address space")?,
    );
    let mut trace = trace.map(File::create).transpose()?.map(BufWriter::new);
    let view = image.file_view();
    let raw = view.raw_bytes();
    let name = exe
        .file_name()
        .and_then(|name| name.to_str())
        .ok_or("catalog image filename must be UTF-8")?;
    let mut dis = Disassembler::new(view, trace.as_mut().map(|w| w as &mut dyn Write))?;
    let started = Instant::now();
    let mut functions = dis.find_functions(range.clone(), &seeds)?;
    println!(
        "[*] {} functions in {:.0}s",
        functions.len(),
        started.elapsed().as_secs_f64()
    );
    let mut rescued = 0;
    for seed in seeds.into_iter().filter(|va| range.contains(va)) {
        if !functions.contains_key(&seed) && rescue_prologue(raw, base, seed) {
            if let Some(function) = dis
                .disassemble_function(seed)?
                .filter(|f| !f.blocks.is_empty())
            {
                functions.insert(seed, function);
                rescued += 1;
            }
        }
    }
    if rescued != 0 {
        println!("[*] {rescued} dropped seeds with a function prologue decoded on their own");
    }
    if let Some(mut trace) = trace {
        trace.flush()?;
    }
    let mut functions: Vec<_> = functions.into_values().map(CatalogFunction::from).collect();
    functions.sort_unstable_by_key(|function| function.address);
    let catalog = Catalog {
        exe: name.to_owned(),
        image_base: base,
        code_start: range.start,
        code_end: range.end,
        functions,
    };
    seeds::write(output, &catalog, Style::Default)?;
    println!("[*] wrote {}", output.display());
    Ok(())
}

pub fn run(args: &[OsString]) -> CommandResult {
    const USAGE: &str =
        "usage: fo2lift catalog <image> <seeds.json> <catalog.json> [--window-trace <path>]";
    match args {
        [image, seeds, output] => {
            build(cli::path(image), cli::path(seeds), cli::path(output), None)?
        }
        [image, seeds, output, flag, trace] if flag == "--window-trace" => {
            build(
                cli::path(image),
                cli::path(seeds),
                cli::path(output),
                Some(cli::path(trace)),
            )?;
        }
        _ => return Err(CommandError::Usage(USAGE.to_owned())),
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn rescue_reads_raw_rva_and_allows_short_prologue_at_eof() {
        let raw = b"\x55\x8b\xec\x00\x83\xec";
        assert!(rescue_prologue(raw, 0x1000, 0x1000));
        assert!(rescue_prologue(raw, 0x1000, 0x1004));
        assert!(!rescue_prologue(raw, 0x1000, 0x1001));
        assert!(!rescue_prologue(raw, 0x1000, 0x0fff));
    }
}
