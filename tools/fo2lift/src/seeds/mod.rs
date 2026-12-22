//! Owner: R5 (seed merge and address parsing).

use std::ffi::OsString;

use serde_json::Value;

use crate::cli::CommandResult;

/// Read a catalog seed address from a scalar or from its `address` member.
pub fn address(_seed: &Value) -> crate::Result<u32> {
    todo!()
}

pub fn run(_args: &[OsString]) -> CommandResult {
    todo!()
}
