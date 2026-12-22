//! Owner: R1c (Python-compatible number and read-operand formatting).

use crate::cs::{MemoryOperand, Operand, OperandKind};

fn signed(value: i128, body: impl FnOnce(u128) -> String, width: usize) -> String {
    let sign = if value < 0 { "-" } else { "" };
    let mut digits = body(value.unsigned_abs());
    // py: format spec `0N` pads with zeros after the sign, to a total width N that includes the sign
    let total = width.saturating_sub(sign.len());
    if digits.len() < total {
        digits = format!("{}{digits}", "0".repeat(total - digits.len()));
    }
    format!("{sign}{digits}")
}

/// Python `{:X}`, including a sign and optional minimum zero-padded width (`{:0<width>X}`).
pub fn upper_hex(value: i128, width: usize) -> String {
    signed(value, |m| format!("{m:X}"), width)
}

/// Python `"%d" % value`.
pub fn percent_decimal(value: i128) -> String {
    value.to_string()
}

/// Python `"%x" % value` (lowercase, `-ff` for negative numbers).
pub fn percent_hex(value: i128) -> String {
    signed(value, |m| format!("{m:x}"), 0)
}

/// `lift_patches.py:fmt`, not the separate #define formatting rule.
pub fn patch_constant(value: i128) -> String {
    // py: tools/recomp/lift_patches.py:fmt: `0x{v:08X}u if v >= 0x10000 else str(v)`
    if value >= 0x10000 {
        format!("0x{}u", upper_hex(value, 8))
    } else {
        value.to_string()
    }
}

// Capstone 5.0.x X86 register ids as the lifter's tables use them.
// py: external/pcrecomp/tools/lift/lift32.py:67-83 (REG_NAMES_*), :153-173 (reg_name)
const REG_32: [(u16, &str); 8] = [
    (19, "eax"),
    (22, "ecx"),
    (24, "edx"),
    (21, "ebx"),
    (30, "esp"),
    (20, "ebp"),
    (29, "esi"),
    (23, "edi"),
];
const REG_16: [(u16, &str); 8] = [
    (3, "eax"),
    (12, "ecx"),
    (18, "edx"),
    (8, "ebx"),
    (47, "esp"),
    (6, "ebp"),
    (45, "esi"),
    (14, "edi"),
];
const REG_8L: [(u16, &str); 4] = [(2, "eax"), (10, "ecx"), (16, "edx"), (5, "ebx")];
const REG_8H: [(u16, &str); 4] = [(1, "eax"), (9, "ecx"), (13, "edx"), (4, "ebx")];
const REG_ST0: u16 = 114;
const SEGMENTS: [(u16, &str); 6] = [
    (11, "_seg_cs"),
    (17, "_seg_ds"),
    (28, "_seg_es"),
    (32, "_seg_fs"),
    (33, "_seg_gs"),
    (49, "_seg_ss"),
];

fn lookup(table: &[(u16, &'static str)], id: u16) -> Option<&'static str> {
    table
        .iter()
        .find(|(key, _)| *key == id)
        .map(|(_, name)| *name)
}

/// pcrecomp `reg_name`: the C name of a Capstone register id.
pub fn reg_name(id: u16) -> String {
    if let Some(name) = lookup(&REG_32, id).or_else(|| lookup(&REG_16, id)) {
        return name.to_owned();
    }
    if let Some(name) = lookup(&REG_8L, id).or_else(|| lookup(&REG_8H, id)) {
        return name.to_owned();
    }
    if (REG_ST0..REG_ST0 + 8).contains(&id) {
        return format!("_st[{}]", id - REG_ST0);
    }
    if let Some(name) = lookup(&SEGMENTS, id) {
        return name.to_owned();
    }
    format!("0 /* unknown reg {id} */")
}

/// pcrecomp `Lifter._fmt_read`; memory text comes from the caller's lifter.
pub fn fmt_read(
    operand: &Operand,
    patched_imm: Option<&str>,
    reloc: Option<&dyn Fn(u32) -> Option<u32>>,
    mem_read: impl FnOnce(&MemoryOperand, u8) -> String,
) -> String {
    match &operand.kind {
        // py: lift32.py:300-310
        OperandKind::Register(id) => {
            if let Some(name) = lookup(&REG_32, *id) {
                name.to_owned()
            } else if let Some(name) = lookup(&REG_16, *id) {
                format!("LO16({name})")
            } else if let Some(name) = lookup(&REG_8L, *id) {
                format!("LO8({name})")
            } else if let Some(name) = lookup(&REG_8H, *id) {
                format!("HI8({name})")
            } else {
                reg_name(*id)
            }
        }
        // py: lift32.py:311-322
        OperandKind::Immediate(imm) => {
            // `if self._patched_imm:` is falsy for an empty string too
            if let Some(text) = patched_imm.filter(|text| !text.is_empty()) {
                return text.to_owned();
            }
            let mut val = u64::from(*imm as u32);
            if val > 0xFFFF {
                if let Some(reloc) = reloc {
                    // `self.reloc(val) or val`: None and 0 both keep val
                    val = match reloc(val as u32) {
                        Some(moved) if moved != 0 => u64::from(moved),
                        _ => val,
                    };
                }
            }
            if val > 0xFFFF {
                format!("0x{val:08X}u")
            } else if val > 9 {
                format!("0x{val:X}u")
            } else {
                val.to_string()
            }
        }
        // py: lift32.py:323-324
        OperandKind::Memory(mem) => mem_read(mem, operand.size),
        // py: lift32.py:325
        OperandKind::Invalid => "???".to_owned(),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::Value;

    fn num(v: &Value) -> i128 {
        v.as_str().unwrap().parse().unwrap()
    }

    #[test]
    fn numbers_match_python() {
        let cases: Value =
            serde_json::from_str(include_str!("../../fixtures/py_fmt.json")).unwrap();
        let numbers = cases["numbers"].as_array().unwrap();
        assert!(numbers.len() > 50);
        for case in numbers {
            let v = num(&case["v"]);
            assert_eq!(upper_hex(v, 0), case["X"].as_str().unwrap(), "{v}");
            assert_eq!(upper_hex(v, 8), case["X8"].as_str().unwrap(), "{v}");
            assert_eq!(upper_hex(v, 3), case["X3"].as_str().unwrap(), "{v}");
            assert_eq!(percent_decimal(v), case["d"].as_str().unwrap(), "{v}");
            assert_eq!(percent_hex(v), case["x"].as_str().unwrap(), "{v}");
            assert_eq!(patch_constant(v), case["patch"].as_str().unwrap(), "{v}");
        }
    }

    fn operand(case: &Value) -> Operand {
        let size = case["size"].as_u64().unwrap() as u8;
        let kind = match case["kind"].as_str().unwrap() {
            "reg" => OperandKind::Register(case["reg"].as_u64().unwrap() as u16),
            "imm" => OperandKind::Immediate(case["imm"].as_i64().unwrap()),
            "mem" => OperandKind::Memory(MemoryOperand {
                segment: case["segment"].as_u64().unwrap() as u16,
                base: case["base"].as_u64().unwrap() as u16,
                index: case["index"].as_u64().unwrap() as u16,
                scale: case["scale"].as_i64().unwrap() as i32,
                disp: case["disp"].as_i64().unwrap(),
            }),
            _ => OperandKind::Invalid,
        };
        Operand { size, kind }
    }

    #[test]
    fn fmt_read_matches_python() {
        let cases: Value =
            serde_json::from_str(include_str!("../../fixtures/py_fmt.json")).unwrap();
        let reads = cases["fmt_read"].as_array().unwrap();
        assert!(reads.len() > 50);
        for case in reads {
            let op = operand(&case["op"]);
            let patched = case["patched_imm"].as_str();
            let table: Vec<(u32, u32)> = case["reloc"]
                .as_array()
                .map(|rows| {
                    rows.iter()
                        .map(|row| {
                            (
                                row[0].as_u64().unwrap() as u32,
                                row[1].as_u64().unwrap() as u32,
                            )
                        })
                        .collect()
                })
                .unwrap_or_default();
            let lookup = |va: u32| table.iter().find(|(k, _)| *k == va).map(|(_, v)| *v);
            let reloc: Option<&dyn Fn(u32) -> Option<u32>> = if case["reloc"].is_null() {
                None
            } else {
                Some(&lookup)
            };
            let got = fmt_read(&op, patched, reloc, |mem, size| {
                format!(
                    "MEM(seg={},base={},index={},scale={},disp={},size={size})",
                    mem.segment, mem.base, mem.index, mem.scale, mem.disp
                )
            });
            assert_eq!(got, case["expected"].as_str().unwrap(), "{case}");
        }
    }
}
