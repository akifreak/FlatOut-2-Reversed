//! Owner: R4c-S2. Ports portmaster's scripts/sled_seeds.py (in place; stretch).
//! Frozen entry point: `run` (the subcommand table in `main.rs`). Body is a stub until the owner fills it.

use std::ffi::OsString;

use crate::cli::{CommandError, CommandResult};

const USAGE: &str = "fo2lift sled-seeds <exe> <catalog.json>";

pub fn run(_args: &[OsString]) -> CommandResult {
    Err(CommandError::Failed(
        format!("{USAGE}: not implemented yet").into(),
    ))
}
