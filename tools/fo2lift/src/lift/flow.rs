use crate::cs::{Instruction, OperandKind};
use crate::py_fmt;

use super::{branch_target, Lifter};

struct Condition {
    cmp: &'static str,
    test: Option<&'static str>,
    code: &'static str,
}

// py: lift32.py:90-131
fn condition(suffix: &str) -> Option<Condition> {
    let (cmp, test, code) = match suffix {
        "e" | "z" => ("CMP_EQ", Some("TEST_Z"), "CC_E"),
        "ne" | "nz" => ("CMP_NE", Some("TEST_NZ"), "CC_NE"),
        "a" => ("CMP_A", None, "CC_A"),
        "ae" => ("CMP_AE", None, "CC_AE"),
        "b" => ("CMP_B", None, "CC_B"),
        "be" => ("CMP_BE", None, "CC_BE"),
        "g" => ("CMP_G", None, "CC_G"),
        "ge" => ("CMP_GE", None, "CC_GE"),
        "l" => ("CMP_L", Some("TEST_S"), "CC_L"),
        "le" => ("CMP_LE", None, "CC_LE"),
        "s" => ("CMP_S", Some("TEST_S"), "CC_S"),
        "ns" => ("CMP_NS", Some("TEST_NS"), "CC_NS"),
        "o" => ("CMP_O", None, "CC_O"),
        "no" => ("CMP_NO", None, "CC_NO"),
        "p" => ("CMP_P", None, "CC_P"),
        "np" => ("CMP_NP", None, "CC_NP"),
        _ => return None,
    };
    Some(Condition { cmp, test, code })
}

impl Lifter<'_> {
    // py: lift32.py:1456-1528,2013-2024
    pub(super) fn flow(&mut self, insn: &Instruction, m: &str, comment: &str) -> Option<Vec<String>> {
        let target = branch_target(insn).filter(|&address| address != 0);
        let operand = insn.operands.first();
        let mut lines = Vec::new();
        match m {
            "call" => {
                if let Some(target) = target {
                    if let Some((dll, name)) = self.iat.get(&target) {
                        lines.push(format!("/* call [{dll}]{name} */"));
                        lines.push(format!("RECOMP_ICALL(0x{target:08X}u); {comment}"));
                    } else if self.lifted.contains(&target) {
                        lines.push(format!("RECOMP_CALL(sub_{target:08X}); {comment}"));
                    } else {
                        lines.push(format!("RECOMP_ICALL(0x{target:08X}u); {comment} /* not lifted */"));
                    }
                } else if let Some(expr) = self.indirect(insn) {
                    lines.push(format!("RECOMP_ICALL({expr}); {comment}"));
                } else {
                    lines.push(format!("RECOMP_ICALL(0); /* unresolved */ {comment}"));
                }
                lines.push("RECOMP_FLAGS_IN();".into());
                self.flag_state = None;
            }
            "ret" | "retn" => {
                let cleanup = match operand.map(|op| op.kind) {
                    Some(OperandKind::Immediate(n)) => 4 + i128::from(n),
                    _ => 4,
                };
                lines.push(format!("RECOMP_FLAGS_OUT(); esp += {cleanup}; return; {comment}"));
            }
            "retf" => lines.push(format!("return; /* far return */ {comment}")),
            "jmp" => {
                if let Some(target) = target {
                    if self.labels.contains(&target) {
                        lines.push(format!("goto L_{target:08X}; {comment}"));
                    } else {
                        lines.push(format!("RECOMP_ITAIL(0x{target:08X}u); return; {comment}"));
                    }
                } else if let Some(expr) = self.indirect(insn) {
                    return Some(self.computed_jump(&expr, comment));
                } else {
                    lines.push(format!("RECOMP_ITAIL(0); return; /* unresolved */ {comment}"));
                }
            }
            "jecxz" | "jcxz" | "loop" | "loope" | "loopne" => {
                if let Some(OperandKind::Immediate(t)) = operand.map(|op| op.kind) {
                    let t = py_fmt::upper_hex(i128::from(t), 8);
                    let cond = match m {
                        "jecxz" => "ecx == 0",
                        "jcxz" => "LO16(ecx) == 0",
                        "loop" => "--ecx != 0",
                        _ => "--ecx != 0 && _cf == 0",
                    };
                    lines.push(format!("if ({cond}) goto L_{t}; {comment}"));
                }
            }
            _ => {
                let (kind, suffix) = ["j", "set", "cmov"].into_iter().find_map(|kind| {
                    m.strip_prefix(kind).filter(|suffix| condition(suffix).is_some()).map(|suffix| (kind, suffix))
                })?;
                let cond = self.make_condition(suffix, m);
                match (kind, insn.operands.as_slice()) {
                    ("j", _) => lines.push(match target {
                        Some(target) if !self.labels.contains(&target) =>
                            format!("if ({cond}) {{ RECOMP_ITAIL(0x{target:08X}u); return; }} {comment}"),
                        Some(target) => format!("if ({cond}) goto L_{target:08X}; {comment}"),
                        None => format!("if ({cond}) {{ /* indirect jcc */ }} {comment}"),
                    }),
                    ("set", [dst]) =>
                        lines.push(format!("{}; {comment}", self.write(dst, &format!("({cond}) ? 1 : 0")))),
                    ("cmov", [dst, src]) => lines.push(format!(
                        "if ({cond}) {{ {}; }} {comment}", self.write(dst, &self.read(src)))),
                    _ => {}
                }
            }
        }
        Some(lines)
    }

    fn indirect(&self, insn: &Instruction) -> Option<String> {
        let op = insn.operands.first()?;
        match op.kind {
            OperandKind::Memory(mem) => Some(format!("MEM32({})", self.mem_addr(&mem))),
            OperandKind::Register(_) => Some(self.read(op)),
            _ => None,
        }
    }

    // py: lift32.py:2167-2181
    fn computed_jump(&self, expr: &str, comment: &str) -> Vec<String> {
        let mut arms = self.jump_targets.intersection(&self.labels).peekable();
        if arms.peek().is_none() {
            return vec![format!("RECOMP_ITAIL({expr}); return; {comment}")];
        }
        let mut lines = vec![format!("{{ uint32_t _jt = {expr}; {comment}"), "switch (_jt) {".into()];
        lines.extend(arms.map(|label| format!("case 0x{label:08X}u: goto L_{label:08X};")));
        lines.push("default: RECOMP_ITAIL(_jt); return;".into());
        lines.push("} }".into());
        lines
    }

    // py: lift32.py:563-739
    pub(super) fn make_condition(&self, suffix: &str, mnemonic: &str) -> String {
        let Some(Condition { cmp, test, code }) = condition(suffix) else {
            return format!("/* unknown condition: {mnemonic} */ _cf");
        };
        let jform = format!("j{suffix}");
        let Some((setter, ops)) = self.flag_state else {
            return format!("recomp_cond_cf(_flag_k, _flag_a, _flag_b, {code}, _cf)");
        };
        if matches!(setter, "inc" | "dec") && matches!(jform.as_str(), "jb" | "jae" | "ja" | "jbe") {
            let zf = if setter == "dec" { format!("CMP_EQ({ops})") }
                else { format!("recomp_cond(_flag_k, {ops}, CC_E)") };
            return match jform.as_str() {
                "jb" => "(_cf != 0)".into(),
                "jae" => "(_cf == 0)".into(),
                "ja" => format!("(_cf == 0 && !{zf})"),
                _ => format!("(_cf != 0 || {zf})"),
            };
        }
        if matches!(jform.as_str(), "jp" | "jnp") {
            let mut parts = ops.split(',').map(str::trim);
            let fa = parts.next().unwrap_or("");
            let res = parts.next().and_then(|fb| match setter {
                "cmp" | "sub" | "dec" => Some(format!("({fa} - {fb})")),
                "add" | "inc" => Some(format!("({fa} + {fb})")),
                "test" | "and" | "or" | "xor" => Some(format!("({fa} & {fb})")),
                _ => None,
            });
            if let Some(res) = res {
                let w = self.flag_width;
                let pf = format!("RECOMP_PF({res}, {})", 32u8.saturating_sub(w));
                return if jform == "jp" { pf } else { format!("(!{pf})") };
            }
        }
        if setter == "eflags" {
            if matches!(jform.as_str(), "jp" | "jnp") {
                let pf = "((_flag_a >> 2) & 1u)";
                return if jform == "jp" { pf.into() } else { format!("(!{pf})") };
            }
            return format!("recomp_cond(FK_EFLAGS, _flag_a, 0, {code})");
        }
        match setter {
            "cmp" => format!("{cmp}({ops})"),
            "test" | "and" => match jform.as_str() {
                "jbe" => format!("TEST_Z({ops})"),
                "ja" => format!("TEST_NZ({ops})"),
                "jb" => "0".into(),
                "jae" => "1".into(),
                "jg" => format!("TEST_G({ops})"),
                "jle" => format!("TEST_LE({ops})"),
                "jge" => format!("TEST_NS({ops})"),
                "jl" => format!("TEST_S({ops})"),
                _ => format!("{}({ops})", test.unwrap_or(cmp)),
            },
            "sub" => format!("/* sub result */ {cmp}({ops})"),
            "or" | "xor" => format!("/* {setter} result */ {}({ops})", test.unwrap_or(cmp)),
            "dec" => format!("/* dec result */ {cmp}({ops})"),
            "add" | "inc" => format!("/* {setter} result */ recomp_cond(_flag_k, {ops}, {code})"),
            "fcom" => fpu_condition(&jform, ops),
            "bt" if cmp == "CMP_B" => format!("BT_CF({ops})"),
            "bt" if cmp == "CMP_AE" => format!("(!BT_CF({ops}))"),
            "bt" => format!("/* bt */ {cmp}({ops})"),
            _ => format!("/* flag from {setter} */ {cmp}({ops})"),
        }
    }
}

// py: lift32.py:700-722
fn fpu_condition(jcc: &str, ops: &str) -> String {
    let op = match jcc {
        "jb" | "jl" => "<",
        "jbe" | "jle" => "<=",
        "ja" | "jg" => ">",
        "jae" | "jge" => ">=",
        "je" | "jz" => "==",
        "jne" | "jnz" => "!=",
        _ => return format!("/* fcom: unmapped {jcc} */ ({ops} != 0)"),
    };
    if matches!(jcc, "jb" | "jbe" | "je" | "jz") {
        format!("({ops} {op} 0 || {ops} == 2)")
    } else if matches!(jcc, "ja" | "jae" | "jne" | "jnz") {
        format!("({ops} {op} 0 && {ops} != 2)")
    } else {
        format!("({ops} {op} 0)")
    }
}
