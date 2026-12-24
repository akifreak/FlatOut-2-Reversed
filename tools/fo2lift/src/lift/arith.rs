//! Integer arithmetic, logic, shifts, compares and carry arithmetic (py: lift32.py:891-1330).

use crate::cs::{Instruction, Operand, OperandKind};

use super::{op_bits, Lifter};

#[derive(Clone, Copy, PartialEq)]
enum Shift {
    Left,
    Right,
    Arith,
}

const FLAGS: &str = "_flag_a, _flag_b";

fn same_register(a: &Operand, b: &Operand) -> bool {
    matches!((a.kind, b.kind), (OperandKind::Register(x), OperandKind::Register(y)) if x == y)
}

impl Lifter<'_> {
    // py: lift32.py:554-561
    pub(super) fn flag_capture(&mut self, a: &str, b: &str, width: u8) -> String {
        self.flag_seq += 1;
        self.flag_width = width;
        self.insn_flag_width = width;
        if width >= 32 {
            return format!("_flag_a = (uint32_t)({a}); _flag_b = (uint32_t)({b});");
        }
        let sh = 32 - width;
        format!("_flag_a = (uint32_t)({a}) << {sh}; _flag_b = (uint32_t)({b}) << {sh};")
    }

    // py: lift32.py:331-345
    fn shift_count(&self, op: &Operand) -> (String, Option<i64>) {
        if let OperandKind::Immediate(imm) = op.kind {
            let n = imm & 31;
            return (format!("{n}u"), Some(n));
        }
        (format!("(({}) & 31)", self.read(op)), None)
    }

    // py: lift32.py:347-383
    fn shift_out_cf(a: &str, count: &str, n: Option<i64>, width: i64, kind: Shift) -> String {
        let top = width - 1;
        if n == Some(0) {
            return "_cf".into();
        }
        if let Some(n) = n {
            return match kind {
                Shift::Left if n <= width => format!("((({a}) >> {}) & 1u)", width - n),
                Shift::Left => "0u".into(),
                Shift::Right if n <= width => format!("((({a}) >> {}) & 1u)", n - 1),
                Shift::Right => "0u".into(),
                Shift::Arith => format!("((({a}) >> {}) & 1u)", if n <= width { n - 1 } else { top }),
            };
        }
        match kind {
            Shift::Left => format!("(({count}) <= {width} ? ((({a}) >> ({width} - ({count}))) & 1u) : 0u)"),
            Shift::Right => format!("(({count}) <= {width} ? ((({a}) >> (({count}) - 1)) & 1u) : 0u)"),
            Shift::Arith => format!(
                "(({count}) <= {width} ? ((({a}) >> (({count}) - 1)) & 1u) : ((({a}) >> {top}) & 1u))"),
        }
    }

    // py: lift32.py:385-411
    fn shift_flags(res: &str, count: &str, width: i64) -> String {
        let aligned = if width >= 32 { res.to_owned() } else {
            format!("((uint32_t)({res}) << {})", 32 - width)
        };
        format!("if ({count}) {{ _flag_a = recomp_flags_pack({aligned}, _cf, 0, 0); \
                 _flag_b = 0; _flag_k = FK_EFLAGS; }}")
    }

    // py: lift32.py:891-1330
    pub(super) fn arithmetic(&mut self, insn: &Instruction, m: &str, comment: &str) -> Option<Vec<String>> {
        let ops = insn.operands.as_slice();
        let mut lines = Vec::new();
        match m {
            "add" | "sub" => {
                if let [dst, src] = ops {
                    let (a, b) = (self.read(dst), self.read(src));
                    lines.push(self.flag_capture(&a, &b, op_bits(dst)));
                    if m == "add" {
                        lines.push("_cf = (uint32_t)((uint32_t)(_flag_a + _flag_b) < (uint32_t)_flag_a);".into());
                        lines.push(format!("{}; {comment}", self.write(dst, &format!("{a} + {b}"))));
                    } else {
                        lines.push("_cf = (uint32_t)CMP_B(_flag_a, _flag_b);".into());
                        lines.push(format!("{}; {comment}", self.write(dst, &format!("{a} - {b}"))));
                    }
                    self.flag_state = Some((if m == "add" { "add" } else { "sub" }, FLAGS));
                }
            }
            "inc" | "dec" => {
                if let [dst] = ops {
                    let a = self.read(dst);
                    lines.push(self.flag_capture(&a, "1", op_bits(dst)));
                    let sign = if m == "inc" { '+' } else { '-' };
                    lines.push(format!("{}; {comment}", self.write(dst, &format!("{a} {sign} 1"))));
                    self.flag_state = Some((if m == "inc" { "inc" } else { "dec" }, FLAGS));
                }
            }
            "neg" => {
                if let [dst] = ops {
                    let a = self.read(dst);
                    lines.push(self.flag_capture("0", &a, op_bits(dst)));
                    lines.push(format!("_cf = ({a}) != 0;"));
                    lines.push(format!("{}; {comment}", self.write(dst, &format!("(uint32_t)(-(int32_t){a})"))));
                    self.flag_state = Some(("sub", FLAGS));
                }
            }
            "not" => {
                if let [dst] = ops {
                    let a = self.read(dst);
                    lines.push(format!("{}; {comment}", self.write(dst, &format!("~{a}"))));
                }
            }
            "mul" | "imul" if ops.len() == 1 => {
                let a = self.read(&ops[0]);
                let w = ops[0].size;
                let mul = m == "mul";
                match (w, mul) {
                    (1, true) => {
                        lines.push(format!("{{ uint32_t _r = (uint32_t)LO8(eax) * (uint8_t)({a}); {comment}"));
                        lines.push("  SET_LO16(eax, _r); uint32_t _ov = (_r >> 8) != 0;".into());
                    }
                    (1, false) => {
                        lines.push(format!("{{ int32_t _r = (int32_t)(int8_t)LO8(eax) * (int8_t)({a}); {comment}"));
                        lines.push("  SET_LO16(eax, (uint16_t)_r); uint32_t _ov = _r != (int8_t)_r;".into());
                    }
                    (2, true) => {
                        lines.push(format!("{{ uint32_t _r = (uint32_t)LO16(eax) * (uint16_t)({a}); {comment}"));
                        lines.push("  SET_LO16(eax, _r); SET_LO16(edx, _r >> 16); uint32_t _ov = (_r >> 16) != 0;".into());
                    }
                    (2, false) => {
                        lines.push(format!("{{ int32_t _r = (int32_t)(int16_t)LO16(eax) * (int16_t)({a}); {comment}"));
                        lines.push("  SET_LO16(eax, (uint16_t)_r); SET_LO16(edx, (uint16_t)(_r >> 16)); uint32_t _ov = _r != (int16_t)_r;".into());
                    }
                    (_, true) => {
                        lines.push(format!("{{ uint64_t _r = (uint64_t)eax * (uint32_t)({a}); {comment}"));
                        lines.push("  eax = (uint32_t)_r; edx = (uint32_t)(_r >> 32); uint32_t _ov = edx != 0;".into());
                    }
                    (_, false) => {
                        lines.push(format!("{{ int64_t _r = (int64_t)(int32_t)eax * (int32_t)({a}); {comment}"));
                        lines.push("  eax = (uint32_t)_r; edx = (uint32_t)(_r >> 32); uint32_t _ov = _r != (int32_t)_r;".into());
                    }
                }
                lines.push("  _flag_k = FK_EFLAGS; _flag_a = _ov ? 0x801u : 0u; _flag_b = 0; _cf = _ov; }".into());
                self.flag_state = None;
            }
            "imul" => match ops {
                [dst, a, b] => {
                    let (b, c) = (self.read(a), self.read(b));
                    lines.push(format!("{}; {comment}",
                        self.write(dst, &format!("(uint32_t)((int32_t){b} * (int32_t){c})"))));
                }
                [dst, src] => {
                    let (a, b) = (self.read(dst), self.read(src));
                    lines.push(format!("{}; {comment}",
                        self.write(dst, &format!("(uint32_t)((int32_t){a} * (int32_t){b})"))));
                }
                _ => {}
            },
            "div" | "idiv" => {
                if let [op] = ops {
                    let divisor = self.read(op);
                    let div = m == "div";
                    match (op.size, div) {
                        (1, true) => {
                            lines.push(format!("{{ uint32_t _n = LO16(eax), _d = (uint8_t)({divisor}); {comment}"));
                            lines.push("  SET_LO16(eax, _d ? ((_n % _d) << 8) | ((_n / _d) & 0xFFu) : 0u); }".into());
                        }
                        (1, false) => {
                            lines.push(format!("{{ int32_t _n = (int16_t)LO16(eax), _d = (int8_t)({divisor}); {comment}"));
                            lines.push("  SET_LO16(eax, _d ? (((uint32_t)(_n % _d) & 0xFFu) << 8) | ((uint32_t)(_n / _d) & 0xFFu) : 0u); }".into());
                        }
                        (2, true) => {
                            lines.push(format!("{{ uint32_t _n = (LO16(edx) << 16) | LO16(eax), _d = (uint16_t)({divisor}); {comment}"));
                            lines.push("  SET_LO16(eax, _d ? _n / _d : 0u); SET_LO16(edx, _d ? _n % _d : 0u); }".into());
                        }
                        (2, false) => {
                            lines.push(format!("{{ int32_t _n = (int32_t)((LO16(edx) << 16) | LO16(eax)), _d = (int16_t)({divisor}); {comment}"));
                            lines.push("  int _ok = _d && !(_d == -1 && _n == INT32_MIN);".into());
                            lines.push("  SET_LO16(eax, _ok ? (uint32_t)(_n / _d) : 0u); SET_LO16(edx, _ok ? (uint32_t)(_n % _d) : 0u); }".into());
                        }
                        (_, true) => {
                            lines.push(format!("{{ uint64_t _dividend = ((uint64_t)edx << 32) | eax; uint32_t _dv = (uint32_t){divisor}; {comment}"));
                            lines.push("  if (_dv) { eax = (uint32_t)(_dividend / _dv); edx = (uint32_t)(_dividend % _dv); }".into());
                            lines.push("  else { eax = 0; edx = 0; } }".into());
                        }
                        (_, false) => {
                            lines.push(format!("{{ int64_t _dividend = ((int64_t)(int32_t)edx << 32) | eax; int32_t _dv = (int32_t){divisor}; {comment}"));
                            lines.push("  if (_dv && !(_dv == -1 && _dividend == INT64_MIN)) { eax = (uint32_t)((int32_t)(_dividend / _dv)); edx = (uint32_t)((int32_t)(_dividend % _dv)); }".into());
                            lines.push("  else { eax = 0; edx = 0; } }".into());
                        }
                    }
                }
            }
            "and" | "or" | "xor" => {
                if let [dst, src] = ops {
                    let (a, b) = (self.read(dst), self.read(src));
                    let width = op_bits(dst);
                    let (capture, value) = match m {
                        "and" => ((a.clone(), b.clone()), format!("{a} & {b}")),
                        "or" => ((format!("({a} | {b})"), format!("({a} | {b})")), format!("{a} | {b}")),
                        _ if same_register(dst, src) => (("0".into(), "0".into()), "0".into()),
                        _ => ((format!("({a} ^ {b})"), format!("({a} ^ {b})")), format!("{a} ^ {b}")),
                    };
                    lines.push(self.flag_capture(&capture.0, &capture.1, width));
                    lines.push(format!("{}; {comment}", self.write(dst, &value)));
                    lines.push("_cf = 0;".into());
                    self.flag_state = Some((match m { "and" => "and", "or" => "or", _ => "xor" }, FLAGS));
                }
            }
            "shl" | "sal" | "shr" | "sar" => {
                if let [dst, count] = ops {
                    let a = self.read(dst);
                    let (b, bn) = self.shift_count(count);
                    let w = i64::from(op_bits(dst));
                    let (kind, res, value) = match m {
                        "shl" | "sal" => (Shift::Left, format!("({a} << {b})"), format!("{a} << {b}")),
                        "shr" => (Shift::Right, format!("({a} >> {b})"), format!("{a} >> {b}")),
                        _ => (Shift::Arith, format!("((uint32_t)((int32_t){a} >> {b}))"),
                              format!("(uint32_t)((int32_t){a} >> {b})")),
                    };
                    lines.push(format!("if ({b}) _cf = {}; {comment}", Self::shift_out_cf(&a, &b, bn, w, kind)));
                    lines.push(Self::shift_flags(&res, &b, w));
                    if kind == Shift::Arith {
                        lines.push(format!("{};", self.write(dst, &value)));
                    } else {
                        lines.push(format!("{}; {comment}", self.write(dst, &value)));
                    }
                    self.flag_state = None;
                }
            }
            "shrd" | "shld" => {
                if let [dst, src, count] = ops {
                    let d = self.read(dst);
                    let s = self.read(src);
                    let (c, cn) = self.shift_count(count);
                    let w = i64::from(op_bits(dst));
                    let live = match cn {
                        None => format!("({c}) && ({c}) < {w}"),
                        Some(n) => (if 0 < n && n < w { "1" } else { "0" }).into(),
                    };
                    if live == "0" {
                        lines.push(format!("/* {m} by {c}: undefined, dst held */ {comment}"));
                        self.flag_state = None;
                        return Some(lines);
                    }
                    let (expr, kind) = if m == "shrd" {
                        (format!("(({live}) ? ((({d}) >> ({c})) | ((uint32_t)({s}) << ({w} - ({c})))) : ({d}))"), Shift::Right)
                    } else {
                        (format!("(({live}) ? ((({d}) << ({c})) | ((uint32_t)({s}) >> ({w} - ({c})))) : ({d}))"), Shift::Left)
                    };
                    lines.push(format!("if ({live}) _cf = {}; {comment}", Self::shift_out_cf(&d, &c, cn, w, kind)));
                    lines.push(Self::shift_flags(&expr, &live, w));
                    lines.push(format!("{};", self.write(dst, &expr)));
                    self.flag_state = None;
                }
            }
            "rol" | "ror" | "rcl" | "rcr" => {
                if let [dst, count] = ops {
                    let a = self.read(dst);
                    let b = self.read(count);
                    let w = u32::from(op_bits(dst));
                    let wr = self.write(dst, "_rv");
                    let mask = if w == 32 { "0xFFFFFFFFu".to_owned() } else { format!("{}u", (1u64 << w) - 1) };
                    let modulo = if matches!(m, "rcl" | "rcr") { w + 1 } else { w };
                    let top = w - 1;
                    let step = match m {
                        "rcr" => format!("uint32_t _rb = _rv & 1u; _rv = ((_rv >> 1) | (_cf << {top})) & {mask}; _cf = _rb;"),
                        "rcl" => format!("uint32_t _rb = (_rv >> {top}) & 1u; _rv = ((_rv << 1) | _cf) & {mask}; _cf = _rb;"),
                        "ror" => format!("uint32_t _rb = _rv & 1u; _rv = ((_rv >> 1) | (_rb << {top})) & {mask}; _cf = _rb;"),
                        _ => format!("uint32_t _rb = (_rv >> {top}) & 1u; _rv = ((_rv << 1) | _rb) & {mask}; _cf = _rb;"),
                    };
                    lines.push(format!(
                        "{{ uint32_t _rv = ({a}) & {mask}, _rn = (({b}) & 31) % {modulo}u; \
                         for (uint32_t _i=0;_i<_rn;_i++){{ {step} }} \
                         if (_rn) {{ _flag_a = recomp_eflags_setcf(_flag_k, _flag_a, _flag_b, _cf, _df); \
                         _flag_b = 0; _flag_k = FK_EFLAGS; }} {wr}; }} {comment}"));
                    self.flag_state = None;
                }
            }
            "cmp" => {
                if let [a_op, b_op] = ops {
                    let (a, b) = (self.read(a_op), self.read(b_op));
                    lines.push(format!("/* cmp {a}, {b} */ {comment}"));
                    lines.push(self.flag_capture(&a, &b, op_bits(a_op)));
                    lines.push("_cf = (uint32_t)CMP_B(_flag_a, _flag_b);".into());
                    self.flag_state = Some(("cmp", FLAGS));
                }
                self.flag_seq += 1;
            }
            "test" => {
                if let [a_op, b_op] = ops {
                    let (a, b) = (self.read(a_op), self.read(b_op));
                    lines.push(format!("/* test {a}, {b} */ {comment}"));
                    lines.push(self.flag_capture(&a, &b, op_bits(a_op)));
                    lines.push("_cf = 0;".into());
                    self.flag_state = Some(("test", FLAGS));
                }
            }
            "bt" | "bts" | "btr" | "btc" => {
                if let [dst, src] = ops {
                    let (a, idx, target): (String, String, Option<String>);
                    if let (OperandKind::Memory(mem), OperandKind::Register(_)) = (dst.kind, src.kind) {
                        let off = self.read(src);
                        let base = self.mem_addr(&mem);
                        let addr = format!("(({base}) + (uint32_t)(((int32_t)({off}) >> 5) * 4))");
                        a = format!("MEM32({addr})");
                        idx = format!("(({off}) & 31)");
                        target = Some(addr);
                    } else {
                        a = self.read(dst);
                        idx = format!("(({}) & 31)", self.read(src));
                        target = None;
                    }
                    lines.push(format!("/* {m} {a}, {idx} */ {comment}"));
                    lines.push(self.flag_capture(&a, &idx, 32));
                    self.flag_state = Some(("bt", FLAGS));
                    if m != "bt" {
                        let op = match m { "bts" => "|", "btr" => "& ~", _ => "^" };
                        let value = format!("_flag_a {op} (1u << _flag_b)");
                        let write = match target {
                            Some(addr) => format!("MEM32({addr}) = {value}"),
                            None => self.write(dst, &value),
                        };
                        lines.push(format!("{write}; {comment}"));
                    }
                }
            }
            "adc" => {
                if let [dst, src] = ops {
                    let (a, b) = (self.read(dst), self.read(src));
                    lines.push(format!("{{ uint32_t _aa = {a}, _ab = {b}, _ac = recomp_carry(_flag_k, _flag_a, _flag_b, _cf); {comment}"));
                    lines.push(format!("  {};", self.write(dst, "_aa + _ab + _ac")));
                    lines.push("  _flag_a = recomp_flags_adc(_aa, _ab, _ac); _flag_b = 0;".into());
                    lines.push("  _flag_k = FK_EFLAGS; _cf = _flag_a & 1u; }".into());
                    self.flag_state = None;
                }
            }
            "sbb" => {
                if let [dst, src] = ops {
                    let (a, b) = (self.read(dst), self.read(src));
                    let value = if same_register(dst, src) { "_sc ? 0xFFFFFFFFu : 0" } else { "_sa - _sb - _sc" };
                    lines.push(format!("{{ uint32_t _sa = {a}, _sb = {b}, _sc = recomp_carry(_flag_k, _flag_a, _flag_b, _cf); {comment}"));
                    lines.push(format!("  {};", self.write(dst, value)));
                    lines.push("  _flag_a = recomp_flags_sbb(_sa, _sb, _sc); _flag_b = 0;".into());
                    lines.push("  _flag_k = FK_EFLAGS; _cf = _flag_a & 1u; }".into());
                    self.flag_state = None;
                }
            }
            _ => return None,
        }
        Some(lines)
    }
}
