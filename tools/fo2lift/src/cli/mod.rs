//! Owner: R1c (shared command-line parsing).

use std::ffi::{OsStr, OsString};
use std::path::Path;

pub type CommandResult = std::result::Result<(), CommandError>;
pub type Command = fn(&[OsString]) -> CommandResult;

#[derive(Debug)]
pub enum CommandError {
    Usage(String),
    Failed(crate::Error),
}

impl From<crate::Error> for CommandError {
    fn from(error: crate::Error) -> Self {
        Self::Failed(error)
    }
}

/// Check the positional count after the command has processed its options.
pub fn positionals(_args: &[OsString], _min: usize, _max: usize, _usage: &str) -> CommandResult {
    todo!()
}

/// Convert an argument to a path without requiring UTF-8.
pub fn path(_arg: &OsStr) -> &Path {
    todo!()
}

/// Python `int(text, 0)` constrained to a PE32 address.
pub fn address(_text: &str) -> crate::Result<u32> {
    todo!()
}
