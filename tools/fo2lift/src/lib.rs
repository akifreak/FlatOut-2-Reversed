//! Interfaces shared by the standalone lifter commands.

pub mod catalog;
pub mod cli;
pub mod cs;
pub mod disasm;
pub mod expr;
pub mod jumptable;
pub mod lift_patches;
pub mod lw;
pub mod pe;
pub mod prepare;
pub mod py_fmt;
pub mod pyjson;
pub mod reachable;
pub mod seeds;

pub type Error = Box<dyn std::error::Error + Send + Sync>;
pub type Result<T> = std::result::Result<T, Error>;
