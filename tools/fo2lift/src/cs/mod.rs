//! Owner: R1a (Capstone shim, decode records and digest command).

use std::ffi::OsString;

use serde::Serialize;

use crate::cli::CommandResult;
use crate::Result;

mod digest;
mod ffi;

pub use digest::decode_digest;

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
    native: ffi::NativeDecoder,
}

impl Decoder {
    pub fn new(mode: Mode) -> Result<Self> {
        // py: disasm32.py:235-242
        Ok(Self {
            native: ffi::NativeDecoder::new(mode)?,
        })
    }

    /// Decode at most one instruction, without consuming any bytes on a stop.
    pub fn decode_one(&mut self, bytes: &[u8], address: u32) -> Result<Decode> {
        // py: disasm32.py:431-439
        self.native.decode_one(bytes, address)
    }
}

/// Append the canonical first-instruction record (including stops).
pub fn encode_decode(decoded: &Decode, out: &mut Vec<u8>) {
    let insn = match decoded {
        Decode::Stop(DecodeStop::Exhausted) => {
            out.push(0);
            return;
        }
        Decode::Stop(DecodeStop::Undecodable { remaining }) => {
            out.push(2);
            out.extend_from_slice(&(*remaining as u64).to_le_bytes());
            return;
        }
        Decode::Instruction(insn) => insn,
    };
    out.push(1);
    out.extend_from_slice(&insn.address.to_le_bytes());
    out.push(insn.size);
    out.extend_from_slice(&insn.bytes[..usize::from(insn.size)]);
    for text in [&insn.mnemonic, &insn.op_str] {
        out.extend_from_slice(&(text.len() as u16).to_le_bytes());
        out.extend_from_slice(text.as_bytes());
    }
    out.push(insn.operands.len() as u8);
    for op in &insn.operands {
        match op.kind {
            OperandKind::Invalid => out.extend_from_slice(&[0, op.size]),
            OperandKind::Register(reg) => {
                out.extend_from_slice(&[1, op.size]);
                out.extend_from_slice(&reg.to_le_bytes());
            }
            OperandKind::Immediate(value) => {
                out.extend_from_slice(&[2, op.size]);
                out.extend_from_slice(&value.to_le_bytes());
            }
            OperandKind::Memory(mem) => {
                out.extend_from_slice(&[3, op.size]);
                for reg in [mem.segment, mem.base, mem.index] {
                    out.extend_from_slice(&reg.to_le_bytes());
                }
                out.extend_from_slice(&mem.scale.to_le_bytes());
                out.extend_from_slice(&mem.disp.to_le_bytes());
            }
        }
    }
}

/// The native library version, if a Capstone build is linked.
pub fn version() -> Option<(u32, u32, u32)> {
    Some(ffi::version())
}

pub fn selftest(args: &[OsString]) -> CommandResult {
    if !args.is_empty() {
        return Err(crate::cli::CommandError::Usage(
            "usage: fo2lift selftest".into(),
        ));
    }
    check_synthetic_decode()?;
    Ok(())
}

fn check_synthetic_decode() -> Result<()> {
    const ADDRESS: u32 = 0x401000;
    const CODE: &[u8] = &[0x64, 0x83, 0x44, 0x88, 0xfc, 0xff, 0x0f];
    let mut expected = Instruction {
        address: ADDRESS,
        size: 6,
        bytes: [0; 15],
        mnemonic: "add".into(),
        op_str: "dword ptr fs:[eax + ecx*4 - 4], -1".into(),
        operands: vec![
            Operand {
                size: 4,
                kind: OperandKind::Memory(MemoryOperand {
                    segment: 32, // fs
                    base: 19,    // eax
                    index: 22,   // ecx
                    scale: 4,
                    disp: -4,
                }),
            },
            Operand {
                size: 4,
                kind: OperandKind::Immediate(-1),
            },
        ],
    };
    expected.bytes[..6].copy_from_slice(&CODE[..6]);
    for mode in [Mode::Detail, Mode::Probe] {
        // Creating a decoder checks the native shim layout.
        let mut decoder = Decoder::new(mode)?;
        if mode == Mode::Probe {
            expected.operands.clear();
        }
        let wanted = Decode::Instruction(expected.clone());
        if decoder.decode_one(CODE, ADDRESS)? != wanted
            || decoder.decode_one(&CODE[..5], ADDRESS)?
                != Decode::Stop(DecodeStop::Undecodable { remaining: 5 })
            || decoder.decode_one(&[], ADDRESS)? != Decode::Stop(DecodeStop::Exhausted)
            || decoder.decode_one(CODE, ADDRESS)? != wanted
        {
            return Err(format!("Capstone selftest: unexpected {mode:?} decode").into());
        }
    }
    Ok(())
}
