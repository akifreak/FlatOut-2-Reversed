//! Owner: R7 (interface frozen by R6's checkpoint 1, `LIFTER.md`). Ports pcrecomp's `simd32`.

use crate::cs::{Instruction, MemoryOperand, Operand};

/// The SIMD emitter's view of R6's lifter state for the current instruction.
pub trait Context {
    // py: simd32.py:135-136,188-192
    /// Format using the same relocation and patched-operand state as scalar emission.
    fn fmt_mem_addr(&self, mem: &MemoryOperand) -> String;
    fn fmt_read(&self, operand: &Operand) -> String;
    /// Format an assignment without a trailing semicolon.
    fn fmt_write(&self, operand: &Operand, value: &str) -> String;

    // py: simd32.py:430-435
    /// Set `_flag_state` to `('eflags', '_flag_a, _flag_b')` and increment
    /// `_flag_seq`. Both the persistent and per-instruction widths stay intact.
    fn record_eflags_write(&mut self);
}

// py: lift32.py:785-787; simd32.py:117-132
/// Whether Python dispatches this decoded instruction to the SIMD emitter.
/// Use the original mnemonic and Capstone operand register IDs.
pub fn handles(_insn: &Instruction) -> bool {
    todo!("R7 SIMD dispatch predicate")
}

// py: simd32.py:161,176,195-199,496
/// Append unindented C lines without newlines, the instruction address comment,
/// or the outer lifter's flag-kind update. The caller adds the latter two.
///
/// `Err` is precisely the Python `str(NotImplementedError)` (e.g. `vread 1`,
/// `vwrite`, or the mnemonic). Leave the buffer unchanged on `Err`; the caller
/// inserts Python's `RECOMP_UNIMPL` line. State writes before such an error are
/// retained. An unexpected translation failure is separate from this fallback.
pub fn emit(
    _insn: &Instruction,
    _context: &mut dyn Context,
    lines: &mut Vec<String>,
) -> Result<(), String> {
    lines.push("/* SIMD emission pending */".into());
    Ok(())
}
