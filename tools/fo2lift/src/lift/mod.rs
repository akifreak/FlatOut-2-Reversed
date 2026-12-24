//! Owner: R6. Ports portmaster's scripts/run_lift.py lift and pcrecomp's lift32 (the writer is src/writer).
//! Frozen entry point: `run` (the subcommand table in `main.rs`). Body is a stub until the owner fills it.

use std::ffi::OsString;

use crate::cli::{CommandError, CommandResult};

const USAGE: &str = "fo2lift lift <image> <catalog.json> <gen-dir> [--prefix <p>] --config <dir>";

pub fn run(_args: &[OsString]) -> CommandResult {
    Err(CommandError::Failed(
        format!("{USAGE}: not implemented yet").into(),
    ))
}
