//! Interfaces shared by the standalone lifter commands.

pub mod catalog;
pub mod cli;
pub mod cs;
pub mod disasm;
pub mod exe_profile;
pub mod expr;
pub mod jumptable;
pub mod lift;
pub mod lift_patches;
pub mod lw;
pub mod pe;
pub mod prepare;
pub mod py_fmt;
pub mod pyjson;
pub mod reachable;
pub mod reloc_seeds;
pub mod rescue;
pub mod rtti;
pub mod seeds;
pub mod simd;
pub mod sled;
pub mod text_tables;
pub mod vtable;
pub mod writer;

pub type Error = Box<dyn std::error::Error + Send + Sync>;
pub type Result<T> = std::result::Result<T, Error>;
