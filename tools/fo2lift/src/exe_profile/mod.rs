//! Owner: R4c. Ports portmaster's scripts/make_exe_profile.py.
//! Frozen entry point: `run` (the subcommand table in `main.rs`). Body is a stub until the owner fills it.

use std::ffi::OsString;

use crate::cli::{CommandError, CommandResult};

const USAGE: &str = "fo2lift exe-profile <exe> <out.h>";

pub fn run(_args: &[OsString]) -> CommandResult {
    Err(CommandError::Failed(
        format!("{USAGE}: not implemented yet").into(),
    ))
}
