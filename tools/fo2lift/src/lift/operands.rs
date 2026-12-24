use crate::cs::{Instruction, MemoryOperand, Operand, OperandKind};
use crate::{py_fmt, simd};

use super::{op_bits, Lifter};

impl Lifter<'_> {
    // py: lift32.py:313-340,400-411
    pub(super) fn read(&self, op: &Operand) -> String {
        py_fmt::fmt_read(op, None, None, |mem, size| {
            let addr = self.mem_addr(mem);
            let width = match size { 1 => 8, 2 => 16, 8 => 64, _ => 32 };
            format!("MEM{width}({addr})")
        })
    }

    // py: lift32.py:342-363,413-424
    pub(super) fn write(&self, op: &Operand, value: &str) -> String {
        match op.kind {
            OperandKind::Register(id) => {
                let name = py_fmt::reg_name(id);
                match id {
                    19 | 22 | 24 | 21 | 30 | 20 | 29 | 23 | 114..=121 => format!("{name} = {value}"),
                    3 | 12 | 18 | 8 | 47 | 6 | 45 | 14 => format!("SET_LO16({name}, {value})"),
                    2 | 10 | 16 | 5 => format!("SET_LO8({name}, {value})"),
                    1 | 9 | 13 | 4 => format!("SET_HI8({name}, {value})"),
                    // This is the Python write table, which differs from its read table.
                    11 | 17 | 28 | 49 => format!("(void)({value}) /* seg reg write */"),
                    _ => format!("(void)({value}) /* unknown reg {id} */"),
                }
            }
            OperandKind::Memory(mem) => {
                let addr = self.mem_addr(&mem);
                match op.size {
                    1 => format!("MEM8({addr}) = (uint8_t)({value})"),
                    2 => format!("MEM16({addr}) = (uint16_t)({value})"),
                    8 => format!("MEM64({addr}) = {value}"),
                    _ => format!("MEM32({addr}) = {value}"),
                }
            }
            _ => format!("??? = {value}"),
        }
    }

    // py: lift32.py:365-398
    pub(super) fn mem_addr(&self, mem: &MemoryOperand) -> String {
        let mut parts = Vec::new();
        if mem.base != 0 {
            parts.push(py_fmt::reg_name(mem.base));
        }
        if mem.index != 0 {
            let index = py_fmt::reg_name(mem.index);
            parts.push(if mem.scale > 1 { format!("{index} * {}", mem.scale) } else { index });
        }
        if mem.disp > 0 {
            parts.push(format!("0x{:X}", mem.disp));
        } else if mem.disp < 0 {
            parts.push(format!("(-0x{:X})", mem.disp.unsigned_abs()));
        }
        let addr = if parts.is_empty() { "0".into() } else { parts.join(" + ") };
        match mem.segment {
            32 => format!("FS_BASE + ({addr})"),
            33 => format!("GS_BASE + ({addr})"),
            _ => addr,
        }
    }

    // py: lift32.py:793-885
    pub(super) fn move_data(&mut self, insn: &Instruction, m: &str, comment: &str) -> Option<Vec<String>> {
        let ops = insn.operands.as_slice();
        let mut lines = Vec::new();
        match m {
            "mov" | "movzx" | "movsx" | "lea" | "xchg" => {
                if let [dst, src] = ops {
                    let value = self.read(src);
                    let value = match m {
                        "lea" => match src.kind {
                            OperandKind::Memory(mem) => self.mem_addr(&mem),
                            _ => return Some(lines),
                        },
                        "movzx" => format!("(uint32_t){value}"),
                        "movsx" if src.size == 1 => format!("(int32_t)(int8_t){value}"),
                        "movsx" => format!("(int32_t)(int16_t){value}"),
                        "xchg" => {
                            return Some(vec![
                                format!("{{ uint32_t _tmp = {}; {comment}", self.read(dst)),
                                format!("  {};", self.write(dst, &value)),
                                format!("  {}; }}", self.write(src, "_tmp")),
                            ]);
                        }
                        _ => value,
                    };
                    lines.push(format!("{}; {comment}", self.write(dst, &value)));
                }
            }
            "bswap" | "push" | "pop" => {
                if let [op] = ops {
                    let bits = stack_bits(insn, op);
                    let read = self.read(op);
                    let statement = match m {
                        "bswap" => self.write(op, &format!("BSWAP32({read})")),
                        "push" if bits == 16 => format!("PUSH16(esp, {read})"),
                        "push" => format!("PUSH32(esp, {read})"),
                        _ if bits == 16 => self.write(op, "POP16_VAL(esp)"),
                        _ => match op.kind {
                            OperandKind::Register(id) => format!("{} = POP32_VAL(esp)", py_fmt::reg_name(id)),
                            _ => format!("POP32(esp, {read})"),
                        },
                    };
                    lines.push(format!("{statement}; {comment}"));
                }
            }
            "pushad" | "pushal" => lines.push(format!("PUSHAD(); {comment}")),
            "popad" | "popal" => lines.push(format!("POPAD(); {comment}")),
            "pushfd" => lines.push(format!("PUSH32(esp, recomp_eflags(_flag_k, _flag_a, _flag_b, _cf, _df)); {comment}")),
            "popfd" => {
                lines.push(format!("{{ uint32_t _fl = POP32_VAL(esp); {comment}"));
                lines.push("  _flag_k = FK_EFLAGS; _flag_a = _fl; _flag_b = 0;".into());
                lines.push("  _cf = _fl & 1u; _df = (_fl & 0x400u) ? -1 : 1; }".into());
                self.flag_state = None;
            }
            _ => return None,
        }
        Some(lines)
    }
}

// py: lift32.py:147-154
fn stack_bits(insn: &Instruction, op: &Operand) -> u8 {
    if matches!(op.kind, OperandKind::Register(11 | 17 | 28 | 32 | 33 | 49)) {
        let prefixes = &insn.bytes[..usize::from(insn.size).saturating_sub(1)];
        return if prefixes.contains(&0x66) { 16 } else { 32 };
    }
    op_bits(op)
}

impl simd::Context for Lifter<'_> {
    fn fmt_mem_addr(&self, mem: &MemoryOperand) -> String { self.mem_addr(mem) }
    fn fmt_read(&self, operand: &Operand) -> String { self.read(operand) }
    fn fmt_write(&self, operand: &Operand, value: &str) -> String { self.write(operand, value) }

    fn record_eflags_write(&mut self) {
        self.flag_state = Some(("eflags", "_flag_a, _flag_b"));
        self.flag_seq += 1;
    }
}
