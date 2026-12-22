use std::ffi::{c_char, c_int, c_void, CStr};
use std::mem::{align_of, offset_of, size_of, MaybeUninit};
use std::ptr::{self, NonNull};

use super::{Decode, DecodeStop, Instruction, MemoryOperand, Mode, Operand, OperandKind};
use crate::{Error, Result};

#[repr(C)]
struct RawOperand {
    value: i64,
    scale: i32,
    reg: u16,
    segment: u16,
    base: u16,
    index: u16,
    kind: u8,
    size: u8,
}

#[repr(C)]
struct RawInstruction {
    operands: [RawOperand; 8],
    address: u32,
    size: u8,
    operand_count: u8,
    bytes: [u8; 15],
    mnemonic: [u8; 32],
    op_str: [u8; 160],
}

extern "C" {
    fn fo2_cs_open(detail: c_int, out: *mut *mut c_void) -> c_int;
    fn fo2_cs_close(decoder: *mut c_void);
    fn fo2_cs_decode(
        decoder: *mut c_void,
        bytes: *const u8,
        size: usize,
        address: u32,
        out: *mut RawInstruction,
    ) -> c_int;
    fn fo2_cs_error(status: c_int) -> *const c_char;
    fn fo2_cs_version(major: *mut c_int, minor: *mut c_int, patch: *mut c_int);
    fn fo2_cs_layout(count: *mut usize) -> *const usize;
}

pub(super) fn check_layout() -> Result<()> {
    let expected = [
        size_of::<RawOperand>(),
        align_of::<RawOperand>(),
        offset_of!(RawOperand, value),
        offset_of!(RawOperand, scale),
        offset_of!(RawOperand, reg),
        offset_of!(RawOperand, segment),
        offset_of!(RawOperand, base),
        offset_of!(RawOperand, index),
        offset_of!(RawOperand, kind),
        offset_of!(RawOperand, size),
        size_of::<RawInstruction>(),
        align_of::<RawInstruction>(),
        offset_of!(RawInstruction, operands),
        offset_of!(RawInstruction, address),
        offset_of!(RawInstruction, size),
        offset_of!(RawInstruction, operand_count),
        offset_of!(RawInstruction, bytes),
        offset_of!(RawInstruction, mnemonic),
        offset_of!(RawInstruction, op_str),
    ];
    let mut count = 0;
    // SAFETY: count is writable; the shim returns a static array of that many size_t values.
    let native = unsafe {
        let layout = fo2_cs_layout(&mut count);
        std::slice::from_raw_parts(layout, count)
    };
    if native != expected {
        return Err("Capstone shim record layout does not match Rust".into());
    }
    Ok(())
}

pub(super) fn version() -> (u32, u32, u32) {
    let (mut major, mut minor, mut patch) = (0, 0, 0);
    // SAFETY: all three pointers refer to separate writable C ints.
    unsafe { fo2_cs_version(&mut major, &mut minor, &mut patch) };
    (major as u32, minor as u32, patch as u32)
}

fn text(bytes: &[u8]) -> Result<String> {
    let end = bytes
        .iter()
        .position(|&byte| byte == 0)
        .ok_or("Capstone returned unterminated text")?;
    Ok(std::str::from_utf8(&bytes[..end])?.to_owned())
}

fn native_error(operation: &str, status: c_int) -> Error {
    // SAFETY: for error codes the shim returns Capstone's static C string.
    let description = unsafe { CStr::from_ptr(fo2_cs_error(status)) };
    format!("Capstone {operation}: {}", description.to_string_lossy()).into()
}

impl TryFrom<RawInstruction> for Instruction {
    type Error = Error;

    fn try_from(raw: RawInstruction) -> Result<Self> {
        let mut operands = Vec::with_capacity(usize::from(raw.operand_count));
        for op in &raw.operands[..usize::from(raw.operand_count)] {
            let kind = match op.kind {
                0 => OperandKind::Invalid,
                1 => OperandKind::Register(op.reg),
                2 => OperandKind::Immediate(op.value),
                3 => OperandKind::Memory(MemoryOperand {
                    segment: op.segment,
                    base: op.base,
                    index: op.index,
                    scale: op.scale,
                    disp: op.value,
                }),
                _ => return Err("Capstone shim returned an unknown operand kind".into()),
            };
            operands.push(Operand {
                size: op.size,
                kind,
            });
        }
        Ok(Instruction {
            address: raw.address,
            size: raw.size,
            bytes: raw.bytes,
            mnemonic: text(&raw.mnemonic)?,
            op_str: text(&raw.op_str)?,
            operands,
        })
    }
}

pub(super) struct NativeDecoder(NonNull<c_void>);

impl NativeDecoder {
    pub(super) fn new(mode: Mode) -> Result<Self> {
        check_layout()?;
        let mut handle = ptr::null_mut();
        // SAFETY: handle is writable; the shim transfers ownership on success.
        let status = unsafe { fo2_cs_open(c_int::from(mode == Mode::Detail), &mut handle) };
        if status != 0 {
            return Err(native_error("open", status));
        }
        Ok(Self(
            NonNull::new(handle).ok_or("Capstone returned no decoder")?,
        ))
    }

    pub(super) fn decode_one(&mut self, bytes: &[u8], address: u32) -> Result<Decode> {
        if bytes.is_empty() {
            return Ok(Decode::Stop(DecodeStop::Exhausted));
        }
        let mut raw = MaybeUninit::uninit();
        // SAFETY: the handle is live and uniquely borrowed, bytes holds the full input,
        // and raw has the C shim's checked size, alignment and offsets.
        let status = unsafe {
            fo2_cs_decode(
                self.0.as_ptr(),
                bytes.as_ptr(),
                bytes.len(),
                address,
                raw.as_mut_ptr(),
            )
        };
        match status {
            // SAFETY: success means every field of raw was initialized.
            0 => Ok(Decode::Instruction(
                unsafe { raw.assume_init() }.try_into()?,
            )),
            -1 => Ok(Decode::Stop(DecodeStop::Undecodable {
                remaining: bytes.len(),
            })),
            -2 => Err("Capstone returned a malformed decode record".into()),
            error => Err(native_error("decode", error)),
        }
    }
}

impl Drop for NativeDecoder {
    fn drop(&mut self) {
        // SAFETY: this handle is owned by self and is freed exactly once.
        unsafe { fo2_cs_close(self.0.as_ptr()) };
    }
}
