//! Owner: R1a (Capstone shim, decode records and digest command).

use std::ffi::OsString;

use serde::Serialize;

use crate::cli::CommandResult;
use crate::Result;

#[derive(Clone, Copy, Debug, Eq, PartialEq, Serialize)]
#[serde(rename_all = "lowercase")]
pub enum Mode {
    Detail,
    Probe,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct MemoryOperand {
    pub segment: u16,
    pub base: u16,
    pub index: u16,
    pub scale: i32,
    pub disp: i64,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum OperandKind {
    Invalid,
    Register(u16),
    Immediate(i64),
    Memory(MemoryOperand),
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Operand {
    pub size: u8,
    pub kind: OperandKind,
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Instruction {
    pub address: u32,
    pub size: u8,
    pub bytes: [u8; 15],
    pub mnemonic: String,
    pub op_str: String,
    pub operands: Vec<Operand>,
}

/// A stop with bytes remaining; Capstone cannot tell invalid from incomplete.
#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum DecodeStop {
    Exhausted,
    Undecodable { remaining: usize },
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub enum Decode {
    Instruction(Instruction),
    Stop(DecodeStop),
}

pub struct Decoder {
    _private: (),
}

impl Decoder {
    pub fn new(_mode: Mode) -> Result<Self> {
        todo!()
    }

    /// Decode at most one instruction, without consuming any bytes on a stop.
    pub fn decode_one(&mut self, _bytes: &[u8], _address: u32) -> Result<Decode> {
        todo!()
    }
}

/// Append the canonical first-instruction record (including stops).
pub fn encode_decode(_decoded: &Decode, _out: &mut Vec<u8>) {
    todo!()
}

/// The native library version, if a Capstone build is linked.
pub fn version() -> Option<(u32, u32, u32)> {
    None
}

pub fn decode_digest(_args: &[OsString]) -> CommandResult {
    todo!()
}

pub fn selftest(_args: &[OsString]) -> CommandResult {
    Err(crate::cli::CommandError::Failed(
        "Capstone is not linked in the crate skeleton".into(),
    ))
}
