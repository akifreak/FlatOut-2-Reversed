//! Owner: R5 (lazy file-view disassembly, function discovery and window traces).

use serde::{Deserialize, Serialize};
use std::collections::{BTreeMap, BTreeSet, HashSet};
use std::io::Write;

use crate::cs::{Mode, OperandKind};
use crate::pe::FileView;
use crate::Result;

mod passes;
mod pyset;
#[cfg(test)]
mod tests;
mod window;

use pyset::AddressSet;
use window::{DecoderWindows, Record};

const SCAN_WINDOW: usize = 8192;
const MASM_FILL: &[&[u8]] = &[
    b"\x8d\xa4\x24\x00\x00\x00\x00",
    b"\x8d\x9b\x00\x00\x00\x00",
    b"\x8d\x64\x24\x00",
    b"\x8d\x49\x00",
];

#[derive(Clone, Copy, Debug, Eq, PartialEq, Deserialize, Serialize)]
#[serde(rename_all = "lowercase")]
pub enum EntryKind {
    Start,
    Alias,
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Block {
    pub start: u32,
    pub end: u32,
    pub successors: Vec<u32>,
    pub is_exit: bool,
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Function {
    pub address: u32,
    pub end: u32,
    pub size: u32,
    pub entry_kind: EntryKind,
    pub is_thunk: bool,
    pub jump_targets: BTreeSet<u32>,
    pub calls_to: BTreeSet<u32>,
    pub blocks: BTreeMap<u32, Block>,
}

#[derive(Clone, Debug, Eq, PartialEq, Serialize)]
pub struct WindowTrace {
    pub va: u32,
    pub requested: usize,
    pub available: Option<usize>,
    pub mode: crate::cs::Mode,
    pub sizes: Vec<u8>,
}

pub struct Disassembler<'a> {
    view: FileView<'a>,
    windows: DecoderWindows<'a>,
}

impl<'a> Disassembler<'a> {
    pub fn new(view: FileView<'a>, trace: Option<&'a mut dyn Write>) -> Result<Self> {
        let windows = DecoderWindows::new(&view, trace)?;
        Ok(Self { view, windows })
    }

    pub fn disassemble_function(&mut self, start: u32) -> Result<Option<Function>> {
        self.decode_function(start, |_, _| {})
            .map(|function| function.map(|(function, _)| function))
    }

    /// Two passes over the CFG. Only the block ranges and edges survive.
    fn decode_function(
        &mut self,
        start: u32,
        mut observe: impl FnMut(u32, &Record),
    ) -> Result<Option<(Function, bool)>> {
        let view = &self.view;
        if !is_code(view, start) {
            return Ok(None);
        }
        let mut function = Function {
            address: start,
            end: 0,
            size: 0,
            entry_kind: EntryKind::Start,
            is_thunk: false,
            jump_targets: BTreeSet::new(),
            calls_to: BTreeSet::new(),
            blocks: BTreeMap::new(),
        };
        let mut visited = HashSet::new();
        let mut work = vec![start];
        let mut leaders = BTreeSet::from([start]);
        let mut arms = AddressSet::new();
        while let Some(va) = work.pop() {
            if !is_code(view, va) || !visited.insert(va) {
                continue;
            }
            let mut last_end = None;
            let reached_end = scan_detail(&mut self.windows, view, va, |address, ins| {
                let end = ins.end(address);
                last_end = Some(end);
                let target = ins.target();
                if ins.mnemonic() == "call" {
                    if let Some(target) = target.filter(|&t| t != 0 && is_code(view, t)) {
                        function.calls_to.insert(target);
                    }
                    return true;
                }
                let conditional = is_conditional(ins.mnemonic());
                if conditional || ins.mnemonic() == "jmp" {
                    let mut add = |leader| {
                        leaders.insert(leader);
                        if !visited.contains(&leader) {
                            work.push(leader);
                        }
                    };
                    // py: disasm32.py:483-518 -- zero is false, but it is
                    // still an immediate and must not trigger table discovery.
                    if let Some(target) = target.filter(|&t| t != 0 && is_code(view, t)) {
                        if target.abs_diff(start) < 0x100000 {
                            add(target);
                        }
                    } else if !conditional && target.is_none() {
                        if let Some(OperandKind::Memory(memory)) = ins.first_operand() {
                            if memory.scale == 4 && memory.index != 0 {
                                for arm in
                                    table_entries(view, memory.disp as u32, |t| is_code(view, t))
                                {
                                    arms.insert(arm);
                                }
                            }
                        }
                        // py: disasm32.py:512-521 -- append in Python's set order to the LIFO worklist.
                        for arm in arms.iter() {
                            add(arm);
                        }
                    }
                    if conditional {
                        add(end);
                    }
                    return false;
                }
                !is_return(ins.mnemonic()) && ins.mnemonic() != "int3"
            })?;
            if reached_end {
                if let Some(end) = last_end.filter(|end| !visited.contains(end)) {
                    leaders.insert(end);
                    work.push(end);
                }
            }
        }
        function.jump_targets.extend(arms.iter());

        let mut instruction_count = 0;
        let mut first_is_jump = false;
        for &leader in &leaders {
            if !is_code(view, leader) {
                continue;
            }
            let mut block = Block {
                start: leader,
                end: leader,
                successors: Vec::new(),
                is_exit: false,
            };
            scan_detail(&mut self.windows, view, leader, |address, ins| {
                if address != leader && leaders.contains(&address) {
                    block.successors.push(address);
                    return false;
                }
                if instruction_count == 0 {
                    first_is_jump = ins.mnemonic() == "jmp";
                }
                instruction_count += 1;
                observe(address, ins);
                block.end = ins.end(address);
                let mnemonic = ins.mnemonic();
                if is_return(mnemonic) || mnemonic == "int3" {
                    block.is_exit = true;
                    return false;
                }
                let conditional = is_conditional(mnemonic);
                if conditional || mnemonic == "jmp" {
                    if let Some(target) = ins.target().filter(|&t| t != 0) {
                        block.successors.push(target);
                    }
                    if conditional {
                        block.successors.push(block.end);
                    }
                    return false;
                }
                true
            })?;
            if block.end != leader {
                function.end = function.end.max(block.end);
                function.blocks.insert(leader, block);
            }
        }
        function.size = function.end.saturating_sub(start);
        Ok(Some((function, instruction_count == 1 && first_is_jump)))
    }

    pub(crate) fn probes_as_function_body(&mut self, va: u32, window: usize) -> Result<bool> {
        // py: disasm32.py:342-373
        let Some(bounds) = self.view.code_section_bounds(va) else {
            return Ok(false);
        };
        let requested = window.min((bounds.end - va) as usize);
        let mut consumed = 0;
        let complete = self.windows.scan(
            &self.view,
            va,
            requested,
            Mode::Probe,
            true,
            |address, ins| {
                consumed = (ins.end(address) - va) as usize;
                !is_return(ins.mnemonic()) && ins.mnemonic() != "jmp"
            },
        )?;
        if !complete {
            return Ok(true);
        }
        Ok(self
            .view
            .read_bytes(va, requested)
            .is_some_and(|bytes| !bytes.is_empty())
            && consumed + 15 >= requested
            && va + (requested as u32) < bounds.end)
    }

    fn past_padding(&self, va: u32) -> u32 {
        // py: disasm32.py:288-313
        if va & 15 == 0 {
            return va;
        }
        let Some(next) = va.checked_add(15).map(|aligned| aligned & !15) else {
            return va;
        };
        let end = (next - va) as usize;
        let Some(pad) = self
            .view
            .read_bytes(va, end + 8)
            .filter(|data| data.len() == end + 8)
        else {
            return va;
        };
        let mut lea = va
            .checked_sub(7)
            .filter(|&before| before >= self.view.image_base())
            .and_then(|before| self.view.read_bytes(before, 7))
            .is_some_and(|behind| MASM_FILL.iter().any(|fill| behind.ends_with(fill)));
        let mut masm = lea;
        let mut p = 0;
        while p < end {
            if matches!(pad[p], 0x90 | 0xcc) {
                p += 1;
                lea = false;
            } else if let Some(fill) = MASM_FILL.iter().find(|fill| pad[p..].starts_with(fill)) {
                p += fill.len();
                lea = true;
                masm = true;
            } else if lea && pad[p..].starts_with(b"\x8b\xff") {
                p += 2;
                lea = false;
            } else {
                return va;
            }
        }
        if p != end
            || matches!(pad[end], 0x90 | 0xcc)
            || MASM_FILL.iter().any(|fill| pad[end..].starts_with(fill))
            || (masm && !pad[end..].starts_with(b"\x55\x8b\xec"))
        {
            return va;
        }
        next
    }
}

fn scan_detail(
    windows: &mut DecoderWindows<'_>,
    view: &FileView<'_>,
    va: u32,
    consume: impl FnMut(u32, &Record) -> bool,
) -> Result<bool> {
    windows.scan(view, va, SCAN_WINDOW, Mode::Detail, true, consume)
}

fn is_code(view: &FileView<'_>, va: u32) -> bool {
    view.code_section_bounds(va).is_some()
}

fn is_return(mnemonic: &str) -> bool {
    // py: disasm32.py:35 -- do not rewrite prefixed returns during
    // discovery (run_lift.py:105-107 does that when rebuilding for lifting).
    matches!(mnemonic, "ret" | "retn" | "retf")
}

fn is_conditional(mnemonic: &str) -> bool {
    matches!(
        mnemonic,
        "je" | "jne"
            | "jz"
            | "jnz"
            | "ja"
            | "jae"
            | "jb"
            | "jbe"
            | "jg"
            | "jge"
            | "jl"
            | "jle"
            | "js"
            | "jns"
            | "jo"
            | "jno"
            | "jp"
            | "jnp"
            | "jcxz"
            | "jecxz"
            | "loop"
            | "loope"
            | "loopz"
            | "loopne"
            | "loopnz"
    )
}

fn le_dword(bytes: &[u8]) -> u32 {
    u32::from_le_bytes(bytes.try_into().expect("four bytes"))
}

fn table_entries(view: &FileView<'_>, table: u32, is_target: impl Fn(u32) -> bool) -> Vec<u32> {
    // py: disasm32.py:192-212 -- four misses before the first hit, two afterwards.
    let mut entries = Vec::new();
    let mut misses = 0;
    for offset in (0..256 * 4).step_by(4) {
        let Some(bytes) = table
            .checked_add(offset)
            .and_then(|va| view.read_bytes(va, 4))
            .filter(|data| data.len() == 4)
        else {
            break;
        };
        let target = le_dword(bytes);
        if is_target(target) {
            entries.push(target);
            misses = 0;
        } else {
            misses += 1;
            if misses == if entries.is_empty() { 4 } else { 2 } {
                break;
            }
        }
    }
    entries
}
