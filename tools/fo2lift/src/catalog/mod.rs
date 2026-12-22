//! Owner: R5 (catalog command and output schema).

use std::ffi::OsString;

use serde::Serialize;

use crate::cli::CommandResult;
use crate::disasm::EntryKind;

/// JSON tuple [start, end, successors, is_exit_as_integer].
pub type CatalogBlock = (u32, u32, Vec<u32>, u8);

#[derive(Clone, Debug, Eq, PartialEq, Serialize)]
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

#[derive(Clone, Debug, Eq, PartialEq, Serialize)]
pub struct Catalog {
    pub exe: String,
    pub image_base: u32,
    pub code_start: u32,
    pub code_end: u32,
    pub functions: Vec<CatalogFunction>,
}

pub fn run(_args: &[OsString]) -> CommandResult {
    todo!()
}
