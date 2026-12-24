//! x87 instructions (py: lift32.py:1530-1958,2019-2082,2088-2160).

use crate::cs::{Instruction, Operand, OperandKind};

use super::Lifter;

const ST0: i64 = 114;

fn st_index(op: &Operand) -> i64 {
    match op.kind {
        OperandKind::Register(id) => i64::from(id) - ST0,
        _ => 0,
    }
}

fn last_st(ops: &[Operand]) -> i64 {
    ops.last().map_or(1, st_index)
}

const STATUS_WORD: &str = "(((_fpu_cmp >= 0x10000) ? (uint32_t)(_fpu_cmp & 0x4700) : \
_fpu_cmp == 2 ? 0x4500u : _fpu_cmp < 0 ? 0x0100u : \
_fpu_cmp == 0 ? 0x4000u : 0x0000u) | ((((uint32_t)-_fp_top) & 7u) << 11))";

fn fcmov_jcc(m: &str) -> Option<&'static str> {
    Some(match m {
        "fcmovb" => "b",
        "fcmovnb" => "ae",
        "fcmove" => "e",
        "fcmovne" => "ne",
        "fcmovbe" => "be",
        "fcmovnbe" => "a",
        "fcmovu" => "p",
        "fcmovnu" => "np",
        _ => return None,
    })
}

impl Lifter<'_> {
    // py: lift32.py:2086-2101
    fn fpu_src(&self, ops: &[Operand]) -> String {
        let Some(op) = (if ops.len() == 1 { ops.first() } else { ops.get(1) }) else {
            return "_st[1]".into();
        };
        match op.kind {
            OperandKind::Memory(mem) => {
                let addr = self.mem_addr(&mem);
                match op.size {
                    4 => format!("(double)*(float*)ADDR({addr})"),
                    8 => format!("*(double*)ADDR({addr})"),
                    _ => format!("(double)MEM32({addr})"),
                }
            }
            OperandKind::Register(_) => format!("_st[{}]", st_index(op)),
            _ => "_st[1]".into(),
        }
    }

    // py: lift32.py:2103-2118
    fn fpu_popdst(ops: &[Operand]) -> String {
        let mut i = 1;
        if let Some(op @ Operand { kind: OperandKind::Register(id), .. }) = ops.first() {
            if (ST0..ST0 + 8).contains(&i64::from(*id)) {
                i = st_index(op);
            }
        }
        format!("_st[{}]", if i != 0 { i - 1 } else { 0 })
    }

    // py: lift32.py:2120-2127
    fn fpu_dst(ops: &[Operand]) -> String {
        if ops.len() >= 2 && matches!(ops[0].kind, OperandKind::Register(_)) {
            return format!("_st[{}]", st_index(&ops[0]));
        }
        "_st[0]".into()
    }

    pub(super) fn fpu(&mut self, insn: &Instruction, m: &str, comment: &str) -> Option<Vec<String>> {
        let ops = insn.operands.as_slice();
        let mut lines = Vec::new();
        let first_mem = ops.first().and_then(|op| match op.kind {
            OperandKind::Memory(mem) => Some((op.size, self.mem_addr(&mem))),
            _ => None,
        });
        match m {
            "fld" => {
                if let Some(op) = ops.first() {
                    lines.push(match &first_mem {
                        Some((4, _)) => {
                            let OperandKind::Memory(mem) = op.kind else { unreachable!() };
                            format!("fp_push(*(float*)&MEM32({})); {comment}", self.mem_addr(&mem))
                        }
                        Some((8, addr)) => format!("fp_push(*(double*)ADDR({addr})); {comment}"),
                        Some((_, addr)) => format!("fp_push(fp_ld80((const uint8_t*)ADDR({addr}))); {comment}"),
                        None => format!("fp_push(_st[{}]); {comment}", st_index(op)),
                    });
                }
            }
            "fild" => {
                if let Some((size, addr)) = &first_mem {
                    lines.push(match size {
                        2 => format!("fp_push((double)(int16_t)MEM16({addr})); {comment}"),
                        4 => format!("fp_push((double)(int32_t)MEM32({addr})); {comment}"),
                        _ => format!("fp_push_i64((int64_t)MEM64({addr})); {comment}"),
                    });
                }
            }
            "fstp" => {
                if let Some(op) = ops.first() {
                    match &first_mem {
                        Some((4, addr)) => lines.push(format!("{{ float _v = (float)fp_pop(); *(float*)ADDR({addr}) = _v; }} {comment}")),
                        Some((8, addr)) => lines.push(format!("{{ double _v = fp_pop(); *(double*)ADDR({addr}) = _v; }} {comment}")),
                        Some((_, addr)) => lines.push(format!("fp_st80((uint8_t*)ADDR({addr}), fp_pop()); {comment}")),
                        None => {
                            let i = st_index(op);
                            lines.push(format!("{{ _st[{i}] = _st[0]; g_st_i64[{i}] = g_st_i64[0]; fp_pop(); }} {comment}"));
                        }
                    }
                }
            }
            "fst" => match &first_mem {
                Some((4, addr)) => lines.push(format!("{{ float _v = (float)_st[0]; *(float*)ADDR({addr}) = _v; }} {comment}")),
                Some((8, addr)) => lines.push(format!("*(double*)ADDR({addr}) = _st[0]; {comment}")),
                _ => {}
            },
            "fistp" | "fist" => {
                if let Some((size, addr)) = &first_mem {
                    let src = if m == "fistp" { "fp_pop()" } else { "_st[0]" };
                    lines.push(match size {
                        2 => format!("MEM16({addr}) = (int16_t)fp_to_int({src}); {comment}"),
                        4 => format!("MEM32({addr}) = (uint32_t)(int32_t)fp_to_int({src}); {comment}"),
                        _ => {
                            let pop = if m == "fistp" { " (void)fp_pop();" } else { "" };
                            format!("{{ int64_t _q = fp_st0_to_i64(_st[0], g_st_i64[0], _fpu_cw);{pop} \
                                     MEM64({addr}) = (uint64_t)_q; }} {comment}")
                        }
                    });
                }
            }
            "fadd" | "fsub" | "fmul" | "fdiv" => {
                let op = match m { "fadd" => "+=", "fsub" => "-=", "fmul" => "*=", _ => "/=" };
                if ops.is_empty() {
                    lines.push(format!("_st[0] {op} _st[1]; {comment}"));
                } else {
                    lines.push(format!("{} {op} {}; {comment}", Self::fpu_dst(ops), self.fpu_src(ops)));
                }
            }
            "faddp" => lines.push(format!("{{ double _v = fp_pop(); {} += _v; }} {comment}", Self::fpu_popdst(ops))),
            "fmulp" => lines.push(format!("{{ double _v = fp_pop(); {} *= _v; }} {comment}", Self::fpu_popdst(ops))),
            "fsubp" => lines.push(format!("{{ double _v = fp_pop(); {} -= _v; }} {comment}", Self::fpu_popdst(ops))),
            "fsubr" | "fdivr" => {
                if !ops.is_empty() {
                    let op = if m == "fsubr" { '-' } else { '/' };
                    let (d, s) = (Self::fpu_dst(ops), self.fpu_src(ops));
                    lines.push(format!("{d} = {s} {op} {d}; {comment}"));
                }
            }
            "fsubrp" => {
                let d = Self::fpu_popdst(ops);
                lines.push(format!("{{ double _v = fp_pop(); {d} = _v - {d}; }} {comment}"));
            }
            "fdivp" => {
                let d = Self::fpu_popdst(ops);
                lines.push(format!("{{ double _v = fp_pop(); {d} = _v == 0.0 ? {d} : {d} / _v; }} {comment}"));
            }
            "fdivrp" => {
                let d = Self::fpu_popdst(ops);
                lines.push(format!("{{ double _v = fp_pop(); {d} = {d} == 0.0 ? _v : _v / {d}; }} {comment}"));
            }
            "fchs" => lines.push(format!("_st[0] = -_st[0]; {comment}")),
            "fabs" => lines.push(format!("_st[0] = fabs(_st[0]); {comment}")),
            "fimul" | "fiadd" | "fisub" | "fisubr" | "fidiv" | "fidivr" => {
                if let Some((size, addr)) = &first_mem {
                    let src = if *size == 2 { format!("(double)(int16_t)MEM16({addr})") }
                        else { format!("(double)(int32_t)MEM32({addr})") };
                    lines.push(match m {
                        "fimul" => format!("_st[0] = _st[0] * {src}; {comment}"),
                        "fiadd" => format!("_st[0] = _st[0] + {src}; {comment}"),
                        "fisub" => format!("_st[0] = _st[0] - {src}; {comment}"),
                        "fidiv" => format!("_st[0] = _st[0] / {src}; {comment}"),
                        "fisubr" => format!("_st[0] = {src} - _st[0]; {comment}"),
                        _ => format!("_st[0] = {src} / _st[0]; {comment}"),
                    });
                }
            }
            "fsqrt" => lines.push(format!("_st[0] = sqrt(_st[0]); {comment}")),
            "fxch" => {
                let i = if ops.is_empty() { 1 } else { last_st(ops) };
                lines.push(format!("fp_xch({i}); {comment}"));
            }
            "fincstp" => lines.push(format!("(void)fp_pop(); {comment}")),
            "fdecstp" => lines.push(format!("fp_push(0.0); {comment}")),
            "ffree" | "ffreep" => lines.push(format!("/* {m} (no-op in fixed-window FPU stack) */ {comment}")),
            "fcomi" | "fucomi" | "fcomip" | "fucomip" => {
                let i = last_st(ops);
                lines.push(format!("_fpu_cmp = FPU_CMP(_st[0], _st[{i}]); {comment}"));
                if matches!(m, "fcomip" | "fucomip") {
                    lines.push("fp_pop();".into());
                }
                lines.push("_flag_a = (uint32_t)_fpu_cmp; _flag_b = 0;".into());
                self.flag_state = Some(("fcom", "_fpu_cmp"));
                self.flag_seq += 1;
            }
            "fcompp" | "fucompp" => {
                lines.push(format!("_fpu_cmp = FPU_CMP(_st[0], _st[1]); {comment}"));
                lines.push("fp_pop(); fp_pop();".into());
            }
            "fcom" | "fcomp" | "fucom" | "fucomp" => {
                if ops.is_empty() {
                    lines.push(format!("_fpu_cmp = FPU_CMP(_st[0], _st[1]); {comment}"));
                } else {
                    lines.push(format!("_fpu_cmp = FPU_CMP(_st[0], {}); {comment}", self.fpu_src(ops)));
                }
                if matches!(m, "fcomp" | "fucomp") {
                    lines.push("fp_pop();".into());
                }
            }
            "fnstsw" | "fstsw" => match &first_mem {
                Some((_, addr)) => lines.push(format!("MEM16({addr}) = (uint16_t){STATUS_WORD}; {comment}")),
                None => lines.push(format!("eax = (eax & 0xFFFF0000u) | {STATUS_WORD}; {comment}")),
            },
            "fnstenv" | "fstenv" => {
                let addr = first_mem.as_ref().map(|(_, a)| a.clone())?;
                lines.push(format!(
                    "{{ uint32_t _e = {addr}; MEM32(_e) = 0xFFFF0000u | _fpu_cw; \
                     MEM32(_e + 4) = 0xFFFF0000u | {STATUS_WORD}; MEM32(_e + 8) = 0xFFFFFFFFu; \
                     MEM32(_e + 12) = 0; MEM32(_e + 16) = 0; MEM32(_e + 20) = 0; \
                     MEM32(_e + 24) = 0xFFFF0000u; }} {comment}"));
                lines.push("_fpu_cw |= 0x3Fu;".into());
            }
            "fldenv" => {
                let addr = first_mem.as_ref().map(|(_, a)| a.clone())?;
                lines.push(format!("_fpu_cw = MEM16({addr}); {comment}"));
            }
            "fxam" => lines.push(format!(
                "{{ double _v = _st[0]; uint32_t _c = \
                 isnan(_v) ? 0x0100u : isinf(_v) ? 0x0500u : _v == 0.0 ? 0x4000u : \
                 (fabs(_v) < 2.2250738585072014e-308) ? 0x4400u : 0x0400u; \
                 if (signbit(_v)) _c |= 0x0200u; _fpu_cmp = (int)(0x10000u | _c); }} {comment}")),
            "ftst" => lines.push(format!("_fpu_cmp = FPU_CMP(_st[0], 0.0); {comment}")),
            "fldl2e" => lines.push(format!("fp_push(1.4426950408889634); /* log2(e) */ {comment}")),
            "fldl2t" => lines.push(format!("fp_push(3.321928094887362); /* log2(10) */ {comment}")),
            "fldln2" => lines.push(format!("fp_push(0.6931471805599453); /* ln(2) */ {comment}")),
            "fldlg2" => lines.push(format!("fp_push(0.30102999566398120); /* log10(2) */ {comment}")),
            "fyl2x" => lines.push(format!("{{ double _x = fp_pop(); _st[0] *= log(_x) / 0.6931471805599453; }} {comment}")),
            "fyl2xp1" => lines.push(format!("{{ double _x = fp_pop(); _st[0] *= log(_x + 1.0) / 0.6931471805599453; }} {comment}")),
            "f2xm1" => lines.push(format!("_st[0] = pow(2.0, _st[0]) - 1.0; {comment}")),
            "fptan" => lines.push(format!("_st[0] = tan(_st[0]); fp_push(1.0); _fpu_cmp = 1; {comment}")),
            "fpatan" => lines.push(format!("{{ double _x = fp_pop(); _st[0] = atan2(_st[0], _x); }} {comment}")),
            "fprem" | "fprem1" => lines.push(format!("_st[0] = fmod(_st[0], _st[1]); _fpu_cmp = 1; {comment}")),
            "fscale" => lines.push(format!("_st[0] *= pow(2.0, (double)(int)_st[1]); {comment}")),
            "fnclex" | "fclex" => lines.push(format!("/* fclex: no exception state modelled */ {comment}")),
            "fnsave" | "fsave" | "frstor" =>
                lines.push(format!("/* {m}: FPU state is not a memory image here */ {comment}")),
            "fld1" => lines.push(format!("fp_push(1.0); {comment}")),
            "fldz" => lines.push(format!("fp_push(0.0); {comment}")),
            "fldpi" => lines.push(format!("fp_push(3.14159265358979323846); {comment}")),
            "fsin" => lines.push(format!("_st[0] = sin(_st[0]); _fpu_cmp = 1; {comment}")),
            "fcos" => lines.push(format!("_st[0] = cos(_st[0]); _fpu_cmp = 1; {comment}")),
            "fsincos" => lines.push(format!(
                "{{ double _a = _st[0]; _st[0] = cos(_a); fp_push(sin(_a)); }} _fpu_cmp = 1; {comment}")),
            "frndint" => lines.push(format!("_st[0] = fp_round_cw(_st[0], _fpu_cw); /* frndint */ {comment}")),
            "fnstcw" | "fstcw" => {
                if let Some((_, addr)) = &first_mem {
                    lines.push(format!("MEM16({addr}) = _fpu_cw; {comment}"));
                }
            }
            "fldcw" => {
                if let Some((_, addr)) = &first_mem {
                    lines.push(format!("_fpu_cw = MEM16({addr}); {comment}"));
                }
            }
            _ => {
                let suffix = fcmov_jcc(m)?;
                let i = if ops.is_empty() { 1 } else { last_st(ops) };
                let cond = self.make_condition(suffix, &format!("j{suffix}"));
                lines.push(format!("if ({cond}) _st[0] = _st[{i}]; {comment}"));
            }
        }
        Some(lines)
    }
}
