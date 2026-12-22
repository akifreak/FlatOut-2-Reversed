//! Owner: R1c (Python-compatible number and read-operand formatting).

use crate::cs::{MemoryOperand, Operand};

/// Python `{:X}`, including a sign and optional minimum zero-padded width.
pub fn upper_hex(_value: i128, _width: usize) -> String {
    todo!()
}

pub fn percent_decimal(_value: i128) -> String {
    todo!()
}

pub fn percent_hex(_value: i128) -> String {
    todo!()
}

/// `lift_patches.py:fmt`, not the separate #define formatting rule.
pub fn patch_constant(_value: i128) -> String {
    todo!()
}

/// pcrecomp `Lifter._fmt_read`; memory text comes from the caller's lifter.
pub fn fmt_read(
    _operand: &Operand,
    _patched_imm: Option<&str>,
    _reloc: Option<&dyn Fn(u32) -> Option<u32>>,
    _mem_read: impl FnOnce(&MemoryOperand, u8) -> String,
) -> String {
    todo!()
}
