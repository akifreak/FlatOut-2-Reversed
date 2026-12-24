//! Owner: R7 (interface frozen by R6's checkpoint 1, `LIFTER.md`). Ports pcrecomp's `simd32`.

use crate::cs::{Instruction, MemoryOperand, Operand, OperandKind};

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


const XMM_FIRST: u16 = 122;
const XMM_LAST: u16 = 153;
const MM_FIRST: u16 = 98;
const MM_LAST: u16 = 105;

const ALL: &[&str] = &[
    "addpd", "addps", "addsd", "addss", "andnpd", "andnps", "andpd", "andps", "comisd", "comiss",
    "cvtdq2pd", "cvtdq2ps", "cvtpd2dq", "cvtpd2pi", "cvtpd2ps", "cvtpi2pd", "cvtpi2ps", "cvtps2dq",
    "cvtps2pd", "cvtps2pi", "cvtsd2si", "cvtsd2ss", "cvtsi2sd", "cvtsi2ss", "cvtss2sd", "cvtss2si",
    "cvttpd2dq", "cvttpd2pi", "cvttps2dq", "cvttps2pi", "cvttsd2si", "cvttss2si", "divpd", "divps",
    "divsd", "divss", "emms", "femms", "ldmxcsr", "lfence", "maskmovq", "maxpd", "maxps", "maxsd",
    "maxss", "mfence", "minpd", "minps", "minsd", "minss", "movapd", "movaps", "movd", "movdq2q",
    "movdqa", "movdqu", "movhlps", "movhpd", "movhps", "movlhps", "movlpd", "movlps", "movmskpd",
    "movmskps", "movntdq", "movntpd", "movntps", "movntq", "movq", "movq2dq", "movsd", "movss",
    "movupd", "movups", "mulpd", "mulps", "mulsd", "mulss", "orpd", "orps", "packssdw", "packsswb",
    "packuswb", "paddb", "paddd", "paddq", "paddsb", "paddsw", "paddusb", "paddusw", "paddw", "pand",
    "pandn", "pavgb", "pavgw", "pcmpeqb", "pcmpeqd", "pcmpeqw", "pcmpgtb", "pcmpgtd", "pcmpgtw",
    "pextrw", "pinsrw", "pmaddwd", "pmaxsw", "pmaxub", "pminsw", "pminub", "pmovmskb", "pmulhuw",
    "pmulhw", "pmullw", "por", "prefetch", "prefetchnta", "prefetcht0", "prefetcht1", "prefetcht2",
    "prefetchw", "psadbw", "pshufd", "pshufhw", "pshuflw", "pshufw", "pslld", "pslldq", "psllq",
    "psllw", "psrad", "psraw", "psrld", "psrldq", "psrlq", "psrlw", "psubb", "psubd", "psubq", "psubsb",
    "psubsw", "psubusb", "psubusw", "psubw", "pswapd", "punpckhbw", "punpckhdq", "punpckhqdq",
    "punpckhwd", "punpcklbw", "punpckldq", "punpcklqdq", "punpcklwd", "pxor", "rcpps", "rcpss",
    "rsqrtps", "rsqrtss", "sfence", "shufpd", "shufps", "sqrtpd", "sqrtps", "sqrtsd", "sqrtss",
    "stmxcsr", "subpd", "subps", "subsd", "subss", "ucomisd", "ucomiss", "unpckhpd", "unpckhps",
    "unpcklpd", "unpcklps", "xorpd", "xorps",
];

const NOOPS: &[&str] = &[
    "emms", "femms", "sfence", "lfence", "mfence", "prefetchnta", "prefetcht0", "prefetcht1",
    "prefetcht2", "prefetch", "prefetchw",
];

// py: simd32.py:30-35
/// `(predicate text, C expression)`; the regex's alternation order.
const CMP_PRED: &[(&str, &str)] = &[
    ("eq", "(_a == _b)"),
    ("lt", "(_a < _b)"),
    ("le", "(_a <= _b)"),
    ("unord", "(_a != _a || _b != _b)"),
    ("neq", "!(_a == _b)"),
    ("nlt", "!(_a < _b)"),
    ("nle", "!(_a <= _b)"),
    ("ord", "!(_a != _a || _b != _b)"),
];

/// `_CMP_RE.match(m)`: the predicate's C expression and the width suffix.
fn cmp_match(m: &str) -> Option<(&'static str, &str)> {
    let rest = m.strip_prefix("cmp")?;
    for (name, expr) in CMP_PRED {
        if let Some(w) = rest.strip_prefix(name) {
            if matches!(w, "ss" | "sd" | "ps" | "pd") {
                return Some((expr, w));
            }
        }
    }
    None
}

// py: simd32.py:91-93
fn is_3dnow(m: &str) -> bool {
    m.starts_with("pf")
        || matches!(m, "pi2fd" | "pi2fw" | "pf2id" | "pf2iw" | "pavgusb" | "pmulhrw" | "pswapd")
}

fn is_x(op: &Operand) -> bool {
    matches!(op.kind, OperandKind::Register(XMM_FIRST..=XMM_LAST))
}

fn is_m(op: &Operand) -> bool {
    matches!(op.kind, OperandKind::Register(MM_FIRST..=MM_LAST))
}

fn is_reg(op: &Operand) -> bool {
    matches!(op.kind, OperandKind::Register(_))
}

fn is_mem(op: &Operand) -> bool {
    matches!(op.kind, OperandKind::Memory(_))
}

fn is_imm(op: &Operand) -> bool {
    matches!(op.kind, OperandKind::Immediate(_))
}

// py: lift32.py:785-787; simd32.py:117-132
/// Whether Python dispatches this decoded instruction to the SIMD emitter.
/// Use the original mnemonic and Capstone operand register IDs.
pub fn handles(insn: &Instruction) -> bool {
    let m = insn.mnemonic.as_str();
    if m.starts_with("rep ") || m.starts_with("repne ") {
        return false;
    }
    let any_x = insn.operands.iter().any(is_x);
    if matches!(m, "movsd" | "cmpsd") || cmp_match(m).is_some() {
        return any_x;
    }
    if is_3dnow(m) || m == "femms" {
        return true;
    }
    ALL.contains(&m)
}

fn idx(op: &Operand) -> u16 {
    match op.kind {
        OperandKind::Register(id @ XMM_FIRST..=XMM_LAST) => id - XMM_FIRST,
        OperandKind::Register(id @ MM_FIRST..=MM_LAST) => id - MM_FIRST,
        _ => panic!("simd: register index of a non-vector operand"),
    }
}

fn imm(op: &Operand) -> i64 {
    match op.kind {
        OperandKind::Immediate(v) => v,
        // Capstone's operand union overlays the register id.
        OperandKind::Register(id) => i64::from(id),
        _ => 0,
    }
}

fn op_type(op: &Operand) -> u8 {
    match op.kind {
        OperandKind::Invalid => 0,
        OperandKind::Register(_) => 1,
        OperandKind::Immediate(_) => 2,
        OperandKind::Memory(_) => 3,
    }
}

fn addr(c: &dyn Context, op: &Operand) -> String {
    match &op.kind {
        OperandKind::Memory(mem) => c.fmt_mem_addr(mem),
        _ => panic!("simd: memory address of a non-memory operand"),
    }
}

/// py: `width`
fn width(op: &Operand) -> u32 {
    if is_x(op) {
        128
    } else if is_m(op) {
        64
    } else {
        u32::from(op.size) * 8
    }
}

type R = Result<String, String>;

/// py: `vread`; `w` of `None` or `Some(0)` falls back to the operand size.
fn vread(c: &dyn Context, op: &Operand, w: Option<u32>) -> R {
    if is_x(op) {
        return Ok(format!("g_xmm[{}]", idx(op)));
    }
    if is_m(op) {
        return Ok(format!("v128_q(g_mm[{}])", idx(op)));
    }
    if is_mem(op) {
        let w = w.filter(|w| *w != 0).unwrap_or(u32::from(op.size) * 8);
        let a = addr(c, op);
        match w {
            128 => return Ok(format!("rdv128({a})")),
            64 => return Ok(format!("v128_q(rdm64({a}))")),
            32 => return Ok(format!("v128_d(rdm32({a}))")),
            _ => {}
        }
    }
    Err(format!("vread {}", op_type(op)))
}

fn vwrite(c: &dyn Context, op: &Operand, expr: &str) -> R {
    if is_x(op) {
        return Ok(format!("g_xmm[{}] = {expr};", idx(op)));
    }
    if is_m(op) {
        return Ok(format!("g_mm[{}] = ({expr}).u64[0];", idx(op)));
    }
    if is_mem(op) {
        let a = addr(c, op);
        match op.size {
            16 => return Ok(format!("wrv128({a}, {expr});")),
            8 => return Ok(format!("wrm64({a}, ({expr}).u64[0]);")),
            4 => return Ok(format!("wrm32({a}, ({expr}).u32[0]);")),
            _ => {}
        }
    }
    Err("vwrite".into())
}

fn ss(c: &dyn Context, op: &Operand) -> String {
    if is_x(op) { format!("g_xmm[{}].f32[0]", idx(op)) } else { format!("rdmf32({})", addr(c, op)) }
}

fn sd(c: &dyn Context, op: &Operand) -> String {
    if is_x(op) { format!("g_xmm[{}].f64[0]", idx(op)) } else { format!("rdmf64({})", addr(c, op)) }
}

fn gpr_write(c: &dyn Context, op: &Operand, v: &str) -> String {
    format!("{};", c.fmt_write(op, v))
}

/// `(kind, bits, signedness)` of `PINT`.
fn pint(m: &str) -> Option<(&'static str, u32, char)> {
    let wbits = |w: &str| match w {
        "b" => Some(8),
        "w" => Some(16),
        "d" => Some(32),
        "q" => Some(64),
        _ => None,
    };
    if let Some(w) = m.strip_prefix("padd").filter(|w| w.len() == 1) {
        return wbits(w).map(|b| ("wrap+", b, 'u'));
    }
    if let Some(w) = m.strip_prefix("psub").filter(|w| w.len() == 1) {
        return wbits(w).map(|b| ("wrap-", b, 'u'));
    }
    let bw = |w: &str| match w {
        "b" => Some(8),
        "w" => Some(16),
        _ => None,
    };
    if let Some(w) = m.strip_prefix("padds") {
        return bw(w).map(|b| ("sat+", b, 'i'));
    }
    if let Some(w) = m.strip_prefix("psubs") {
        return bw(w).map(|b| ("sat-", b, 'i'));
    }
    if let Some(w) = m.strip_prefix("paddus") {
        return bw(w).map(|b| ("sat+", b, 'u'));
    }
    if let Some(w) = m.strip_prefix("psubus") {
        return bw(w).map(|b| ("sat-", b, 'u'));
    }
    let bwd = |w: &str| match w {
        "b" => Some(8),
        "w" => Some(16),
        "d" => Some(32),
        _ => None,
    };
    if let Some(w) = m.strip_prefix("pcmpeq") {
        return bwd(w).map(|b| ("cmpeq", b, 'u'));
    }
    if let Some(w) = m.strip_prefix("pcmpgt") {
        return bwd(w).map(|b| ("cmpgt", b, 'i'));
    }
    Some(match m {
        "pmullw" => ("mullo", 16, 'i'),
        "pmulhw" => ("mulhi", 16, 'i'),
        "pmulhuw" => ("mulhi", 16, 'u'),
        "pmaxsw" => ("max", 16, 'i'),
        "pminsw" => ("min", 16, 'i'),
        "pmaxub" => ("max", 8, 'u'),
        "pminub" => ("min", 8, 'u'),
        "pavgb" => ("avg", 8, 'u'),
        "pavgw" => ("avg", 16, 'u'),
        _ => return None,
    })
}

/// `(operator, bits, arithmetic)` of `SHIFT`.
fn shift(m: &str) -> Option<(&'static str, u32, bool)> {
    Some(match m {
        "psllw" => ("<<", 16, false),
        "pslld" => ("<<", 32, false),
        "psllq" => ("<<", 64, false),
        "psrlw" => (">>", 16, false),
        "psrld" => (">>", 32, false),
        "psrlq" => (">>", 64, false),
        "psraw" => (">>", 16, true),
        "psrad" => (">>", 32, true),
        _ => return None,
    })
}

fn pack(m: &str) -> Option<(u32, u32, char)> {
    Some(match m {
        "packsswb" => (16, 8, 'i'),
        "packuswb" => (16, 8, 'u'),
        "packssdw" => (32, 16, 'i'),
        _ => return None,
    })
}

/// `(lane bits, high half)` of `PUNPCK`.
fn punpck(m: &str) -> Option<(u32, bool)> {
    let rest = m.strip_prefix("punpck")?;
    let (hi, w) = if let Some(w) = rest.strip_prefix('l') {
        (false, w)
    } else {
        (true, rest.strip_prefix('h')?)
    };
    let bits = match w {
        "bw" => 8,
        "wd" => 16,
        "dq" => 32,
        "qdq" => 64,
        _ => return None,
    };
    Some((bits, hi))
}

fn logic(m: &str) -> Option<&'static str> {
    Some(match m {
        "pand" | "andps" | "andpd" => "&",
        "por" | "orps" | "orpd" => "|",
        "pxor" | "xorps" | "xorpd" => "^",
        "pandn" | "andnps" | "andnpd" => "andn",
        _ => return None,
    })
}

fn arith_op(m: &str) -> Option<(char, &str)> {
    let (stem, w) = m.split_at(m.len().checked_sub(2)?);
    if !matches!(w, "ps" | "pd" | "ss" | "sd") {
        return None;
    }
    let op = match stem {
        "add" => '+',
        "sub" => '-',
        "mul" => '*',
        "div" => '/',
        _ => return None,
    };
    Some((op, w))
}

fn join<I: IntoIterator<Item = String>>(it: I) -> String {
    it.into_iter().collect::<Vec<_>>().join(" ")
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
    insn: &Instruction,
    context: &mut dyn Context,
    lines: &mut Vec<String>,
) -> Result<(), String> {
    let out = emit_lines(insn, context)?;
    lines.extend(out);
    Ok(())
}

fn need(ops: &[Operand], i: usize) -> &Operand {
    ops.get(i).unwrap_or_else(|| panic!("simd: missing operand {i}"))
}

fn emit_lines(insn: &Instruction, context: &mut dyn Context) -> Result<Vec<String>, String> {
    let m = insn.mnemonic.as_str();
    let ops = &insn.operands[..];
    if is_3dnow(m) {
        return Ok(vec![format!(
            "RECOMP_UNIMPL(0x{:08X}u, \"3dnow {m} {}\");",
            insn.address, insn.op_str
        )]);
    }
    if NOOPS.contains(&m) {
        return Ok(vec![format!("/* {m} */")]);
    }
    // The comi family writes lifter state before formatting.
    if matches!(m, "ucomiss" | "comiss" | "ucomisd" | "comisd") {
        context.record_eflags_write();
    }
    let c: &dyn Context = &*context;
    let d = || need(ops, 0);
    let s = || need(ops, 1);
    let one = |x: String| Ok(vec![x]);

    if m == "stmxcsr" {
        return one(format!("MEM32({}) = g_mxcsr;", addr(c, d())));
    }
    if m == "ldmxcsr" {
        return one(format!("g_mxcsr = MEM32({});", addr(c, d())));
    }

    // ---- moves ----
    if matches!(
        m,
        "movaps" | "movups" | "movapd" | "movupd" | "movdqa" | "movdqu" | "movntps" | "movntpd" | "movntdq"
    ) {
        let v = vread(c, s(), Some(128))?;
        return one(vwrite(c, d(), &v)?);
    }
    if m == "movss" || m == "movsd" {
        let wide = m == "movsd";
        let (d, s) = (d(), s());
        let rd = |op: &Operand| if wide { sd(c, op) } else { ss(c, op) };
        if is_x(d) && is_x(s) {
            return one(if wide {
                format!("g_xmm[{}].u64[0] = g_xmm[{}].u64[0];", idx(d), idx(s))
            } else {
                format!("{} = {};", rd(d), rd(s))
            });
        }
        if is_x(d) {
            return one(if wide {
                format!("g_xmm[{}] = v128_q(rdm64({}));", idx(d), addr(c, s))
            } else {
                format!("g_xmm[{}] = v128_d(rdm32({}));", idx(d), addr(c, s))
            });
        }
        return one(if wide {
            format!("wrm64({}, g_xmm[{}].u64[0]);", addr(c, d), idx(s))
        } else {
            format!("wrm32({}, g_xmm[{}].u32[0]);", addr(c, d), idx(s))
        });
    }
    if m == "movd" {
        let (d, s) = (d(), s());
        if is_x(d) || is_m(d) {
            let v = if is_reg(s) { c.fmt_read(s) } else { format!("rdm32({})", addr(c, s)) };
            return one(if is_x(d) {
                format!("g_xmm[{}] = v128_d((uint32_t)({v}));", idx(d))
            } else {
                format!("g_mm[{}] = (uint64_t)(uint32_t)({v});", idx(d))
            });
        }
        let src = if is_x(s) {
            format!("g_xmm[{}].u32[0]", idx(s))
        } else {
            format!("(uint32_t)g_mm[{}]", idx(s))
        };
        if is_mem(d) {
            return one(format!("wrm32({}, {src});", addr(c, d)));
        }
        return one(gpr_write(c, d, &src));
    }
    if m == "movq" || m == "movntq" {
        let (d, s) = (d(), s());
        let src = if is_x(s) {
            format!("g_xmm[{}].u64[0]", idx(s))
        } else if is_m(s) {
            format!("g_mm[{}]", idx(s))
        } else {
            format!("rdm64({})", addr(c, s))
        };
        if is_x(d) {
            return one(format!("g_xmm[{}] = v128_q({src});", idx(d)));
        }
        if is_m(d) {
            return one(format!("g_mm[{}] = {src};", idx(d)));
        }
        return one(format!("wrm64({}, {src});", addr(c, d)));
    }
    if m == "movq2dq" {
        return one(format!("g_xmm[{}] = v128_q(g_mm[{}]);", idx(d()), idx(s())));
    }
    if m == "movdq2q" {
        return one(format!("g_mm[{}] = g_xmm[{}].u64[0];", idx(d()), idx(s())));
    }
    if matches!(m, "movlps" | "movlpd" | "movhps" | "movhpd") {
        let lane = if m.as_bytes()[3] == b'h' { 1 } else { 0 };
        let (d, s) = (d(), s());
        if is_x(d) {
            return one(format!("g_xmm[{}].u64[{lane}] = rdm64({});", idx(d), addr(c, s)));
        }
        return one(format!("wrm64({}, g_xmm[{}].u64[{lane}]);", addr(c, d), idx(s)));
    }
    if m == "movhlps" {
        return one(format!("g_xmm[{}].u64[0] = g_xmm[{}].u64[1];", idx(d()), idx(s())));
    }
    if m == "movlhps" {
        return one(format!("g_xmm[{}].u64[1] = g_xmm[{}].u64[0];", idx(d()), idx(s())));
    }
    if matches!(m, "pmovmskb" | "movmskps" | "movmskpd") {
        let (d, s) = (d(), s());
        let (lane, bits) = match m {
            "pmovmskb" => ("u8", 8),
            "movmskps" => ("u32", 32),
            _ => ("u64", 64),
        };
        let n = width(s) / bits;
        let expr = (0..n)
            .map(|i| format!("((uint32_t)((_s.{lane}[{i}] >> {}) & 1u) << {i})", bits - 1))
            .collect::<Vec<_>>()
            .join(" | ");
        let v = vread(c, s, None)?;
        return one(format!("{{ V128 _s = {v}; {} }}", gpr_write(c, d, &expr)));
    }
    if m == "pextrw" {
        let (d, s) = (d(), s());
        let i = imm(need(ops, 2)) & if is_x(s) { 7 } else { 3 };
        let v = vread(c, s, None)?;
        let w = gpr_write(c, d, &format!("(uint32_t)_s.u16[{i}]"));
        return one(format!("{{ V128 _s = {v}; {w} }}"));
    }
    if m == "pinsrw" {
        let (d, s) = (d(), s());
        let i = imm(need(ops, 2)) & if is_x(d) { 7 } else { 3 };
        let v = if is_reg(s) { c.fmt_read(s) } else { format!("MEM16({})", addr(c, s)) };
        let r = vread(c, d, None)?;
        let w = vwrite(c, d, "_d")?;
        return one(format!("{{ V128 _d = {r}; _d.u16[{i}] = (uint16_t)({v}); {w} }}"));
    }

    // ---- logic ----
    if let Some(op) = logic(m) {
        let (d, s) = (d(), s());
        let body = if op == "andn" {
            "_d.u64[0] = ~_d.u64[0] & _s.u64[0]; _d.u64[1] = ~_d.u64[1] & _s.u64[1];".to_string()
        } else {
            format!("_d.u64[0] {op}= _s.u64[0]; _d.u64[1] {op}= _s.u64[1];")
        };
        let rs = vread(c, s, Some(width(d)))?;
        let rd = vread(c, d, None)?;
        let w = vwrite(c, d, "_d")?;
        return one(format!("{{ V128 _s = {rs}; V128 _d = {rd}; {body} {w} }}"));
    }

    // ---- packed integer ----
    if let Some((kind, bits, sg)) = pint(m) {
        let (d, s) = (d(), s());
        let w = width(d);
        let n = w / bits;
        let t = format!("{sg}{bits}");
        let ut = format!("uint{bits}_t");
        let sat = format!("simd_sat_{sg}{bits}");
        let mut parts = Vec::new();
        for i in 0..n {
            let (a, b) = (format!("_d.{t}[{i}]"), format!("_s.{t}[{i}]"));
            let r = format!("_r.u{bits}[{i}]");
            parts.push(match kind {
                "wrap+" => format!("{r} = ({ut})(_d.u{bits}[{i}] + _s.u{bits}[{i}]);"),
                "wrap-" => format!("{r} = ({ut})(_d.u{bits}[{i}] - _s.u{bits}[{i}]);"),
                "sat+" => format!("{r} = ({ut}){sat}((int32_t){a} + (int32_t){b});"),
                "sat-" => format!("{r} = ({ut}){sat}((int32_t){a} - (int32_t){b});"),
                "cmpeq" => format!("{r} = ({a} == {b}) ? ({ut})~({ut})0 : 0;"),
                "cmpgt" => format!("{r} = ({a} > {b}) ? ({ut})~({ut})0 : 0;"),
                "mullo" => format!("{r} = ({ut})((int32_t){a} * (int32_t){b});"),
                "mulhi" => {
                    let ct = if sg == 'i' { "int32_t" } else { "uint32_t" };
                    format!("{r} = ({ut})((({ct}){a} * ({ct}){b}) >> 16);")
                }
                "max" => format!("{r} = ({ut})({a} > {b} ? {a} : {b});"),
                "min" => format!("{r} = ({ut})({a} < {b} ? {a} : {b});"),
                _ => format!("{r} = ({ut})(((uint32_t){a} + (uint32_t){b} + 1u) >> 1);"),
            });
        }
        let rs = vread(c, s, Some(w))?;
        let rd = vread(c, d, None)?;
        let wr = vwrite(c, d, "_r")?;
        return one(format!("{{ V128 _s = {rs}; V128 _d = {rd}; V128 _r = _d; {} {wr} }}", parts.join(" ")));
    }
    if m == "pmaddwd" {
        let (d, s) = (d(), s());
        let w = width(d);
        let parts = join((0..w / 32).map(|i| {
            format!(
                "_r.i32[{i}] = (int32_t)((int32_t)_d.i16[{}] * _s.i16[{}] + (int32_t)_d.i16[{}] * _s.i16[{}]);",
                2 * i, 2 * i, 2 * i + 1, 2 * i + 1
            )
        }));
        let rs = vread(c, s, Some(w))?;
        let rd = vread(c, d, None)?;
        let wr = vwrite(c, d, "_r")?;
        return one(format!("{{ V128 _s = {rs}; V128 _d = {rd}; V128 _r = _d; {parts} {wr} }}"));
    }
    if m == "psadbw" {
        let (d, s) = (d(), s());
        let w = width(d);
        let parts = join((0..w / 64).map(|g| {
            let sm = (0..8)
                .map(|i| format!("(uint32_t)abs((int)_d.u8[{0}] - (int)_s.u8[{0}])", g * 8 + i))
                .collect::<Vec<_>>()
                .join(" + ");
            format!("_r.u64[{g}] = (uint64_t)({sm});")
        }));
        let rs = vread(c, s, Some(w))?;
        let rd = vread(c, d, None)?;
        let wr = vwrite(c, d, "_r")?;
        return one(format!("{{ V128 _s = {rs}; V128 _d = {rd}; V128 _r = _d; {parts} {wr} }}"));
    }
    if let Some((sbits, dbits, sg)) = pack(m) {
        let (d, s) = (d(), s());
        let w = width(d);
        let half = w / sbits;
        let sat = format!("simd_sat_{sg}{dbits}");
        let mut parts = Vec::new();
        for j in 0..half {
            parts.push(format!("_r.u{dbits}[{j}] = (uint{dbits}_t){sat}((int32_t)_d.i{sbits}[{j}]);"));
        }
        for j in 0..half {
            parts.push(format!("_r.u{dbits}[{}] = (uint{dbits}_t){sat}((int32_t)_s.i{sbits}[{j}]);", half + j));
        }
        let rs = vread(c, s, Some(w))?;
        let rd = vread(c, d, None)?;
        let wr = vwrite(c, d, "_r")?;
        return one(format!("{{ V128 _s = {rs}; V128 _d = {rd}; V128 _r = _d; {} {wr} }}", parts.join(" ")));
    }
    if let Some((bits, hi)) = punpck(m) {
        let (d, s) = (d(), s());
        let w = width(d);
        let n = w / bits;
        let base = if hi { n / 2 } else { 0 };
        let parts = join((0..n / 2).map(|i| {
            format!(
                "_r.u{bits}[{}] = _d.u{bits}[{}]; _r.u{bits}[{}] = _s.u{bits}[{}];",
                2 * i, base + i, 2 * i + 1, base + i
            )
        }));
        let rs = vread(c, s, Some(w))?;
        let rd = vread(c, d, None)?;
        let wr = vwrite(c, d, "_r")?;
        return one(format!("{{ V128 _s = {rs}; V128 _d = {rd}; V128 _r = _d; {parts} {wr} }}"));
    }
    if let Some((op, bits, arith)) = shift(m) {
        let (d, s) = (d(), s());
        let w = width(d);
        let n = w / bits;
        let cnt = if is_imm(s) {
            format!("uint64_t _n = {}u;", imm(s) & 0xFF)
        } else {
            format!("uint64_t _n = ({}).u64[0];", vread(c, s, Some(w))?)
        };
        let body = if arith {
            format!(
                "for (_i = 0; _i < {n}; _i++) _d.i{bits}[_i] = (int{bits}_t)(_d.i{bits}[_i] >> (_n > {0}u ? {0}u : (unsigned)_n));",
                bits - 1
            )
        } else {
            format!(
                "for (_i = 0; _i < {n}; _i++) _d.u{bits}[_i] = _n > {}u ? 0 : (uint{bits}_t)(_d.u{bits}[_i] {op} (unsigned)_n);",
                bits - 1
            )
        };
        let rd = vread(c, d, None)?;
        let wr = vwrite(c, d, "_d")?;
        return one(format!("{{ {cnt} int _i; V128 _d = {rd}; {body} {wr} }}"));
    }
    if m == "pslldq" || m == "psrldq" {
        let (d, s) = (d(), s());
        let k = (imm(s) & 0xFF).min(16);
        let pick = if m == "pslldq" {
            format!("(_i >= {k}) ? _d.u8[_i - {k}] : 0")
        } else {
            format!("(_i + {k} < 16) ? _d.u8[_i + {k}] : 0")
        };
        let rd = vread(c, d, None)?;
        let wr = vwrite(c, d, "_t")?;
        return one(format!(
            "{{ V128 _d = {rd}, _t; int _i; for (_i = 0; _i < 16; _i++) _t.u8[_i] = {pick}; {wr} }}"
        ));
    }

    // ---- shuffles ----
    if matches!(m, "shufps" | "shufpd" | "pshufd" | "pshuflw" | "pshufhw" | "pshufw") {
        let (d, s) = (d(), s());
        let im = imm(need(ops, 2)) & 0xFF;
        let body = match m {
            "shufpd" => format!("_r.u64[0] = _d.u64[{}]; _r.u64[1] = _s.u64[{}];", im & 1, (im >> 1) & 1),
            "shufps" => join((0..4).map(|i| {
                format!("_r.u32[{i}] = {}.u32[{}];", if i < 2 { "_d" } else { "_s" }, (im >> (2 * i)) & 3)
            })),
            "pshufd" => join((0..4).map(|i| format!("_r.u32[{i}] = _s.u32[{}];", (im >> (2 * i)) & 3))),
            "pshufw" => join((0..4).map(|i| format!("_r.u16[{i}] = _s.u16[{}];", (im >> (2 * i)) & 3))),
            _ => {
                let b = if m == "pshufhw" { 4 } else { 0 };
                let keep = if b != 0 { 0 } else { 1 };
                format!("_r.u64[{keep}] = _s.u64[{keep}]; ")
                    + &join((0..4).map(|i| {
                        format!("_r.u16[{}] = _s.u16[{}];", b + i, b + ((im >> (2 * i)) & 3))
                    }))
            }
        };
        let rs = vread(c, s, Some(width(d)))?;
        let rd = vread(c, d, None)?;
        let wr = vwrite(c, d, "_r")?;
        return one(format!("{{ V128 _s = {rs}; V128 _d = {rd}; V128 _r = _d; {body} {wr} }}"));
    }
    if matches!(m, "unpcklps" | "unpckhps" | "unpcklpd" | "unpckhpd") {
        let (d, s) = (d(), s());
        let lo = m.as_bytes()[5] == b'l';
        let body = if m.ends_with("pd") {
            let k = if lo { 0 } else { 1 };
            format!("_r.u64[0] = _d.u64[{k}]; _r.u64[1] = _s.u64[{k}];")
        } else {
            let (a, b) = if lo { (0, 1) } else { (2, 3) };
            format!(
                "_r.u32[0] = _d.u32[{a}]; _r.u32[1] = _s.u32[{a}]; _r.u32[2] = _d.u32[{b}]; _r.u32[3] = _s.u32[{b}];"
            )
        };
        let rs = vread(c, s, Some(128))?;
        let rd = vread(c, d, None)?;
        let wr = vwrite(c, d, "_r")?;
        return one(format!("{{ V128 _s = {rs}; V128 _d = {rd}; V128 _r; {body} {wr} }}"));
    }

    // ---- float arithmetic ----
    if let Some((op, w)) = arith_op(m) {
        let (d, s) = (d(), s());
        if w == "ss" || w == "sd" {
            let rd = |o: &Operand| if w == "sd" { sd(c, o) } else { ss(c, o) };
            let ct = if w == "sd" { "double" } else { "float" };
            return one(format!("{{ {ct} _b = {}; {} = ({ct})({} {op} _b); }}", rd(s), rd(d), rd(d)));
        }
        let (lane, n) = if w == "pd" { ("f64", 2) } else { ("f32", 4) };
        let body = join((0..n).map(|i| format!("_d.{lane}[{i}] = _d.{lane}[{i}] {op} _s.{lane}[{i}];")));
        let rs = vread(c, s, Some(128))?;
        let rd = vread(c, d, None)?;
        let wr = vwrite(c, d, "_d")?;
        return one(format!("{{ V128 _s = {rs}; V128 _d = {rd}; {body} {wr} }}"));
    }
    if matches!(m, "sqrtss" | "sqrtsd" | "rcpss" | "rsqrtss") {
        let (d, s) = (d(), s());
        let rd = |o: &Operand| if m == "sqrtsd" { sd(c, o) } else { ss(c, o) };
        let f = match m {
            "sqrtss" => "sqrtf(_b)",
            "sqrtsd" => "sqrt(_b)",
            "rcpss" => "1.0f / _b",
            _ => "1.0f / sqrtf(_b)",
        };
        let ct = if m == "sqrtsd" { "double" } else { "float" };
        return one(format!("{{ {ct} _b = {}; {} = {f}; }}", rd(s), rd(d)));
    }
    if matches!(m, "sqrtps" | "sqrtpd" | "rcpps" | "rsqrtps") {
        let (d, s) = (d(), s());
        let (lane, n) = if m == "sqrtpd" { ("f64", 2) } else { ("f32", 4) };
        let body = join((0..n).map(|i| {
            let f = match m {
                "sqrtps" => format!("sqrtf(_s.f32[{i}])"),
                "sqrtpd" => format!("sqrt(_s.f64[{i}])"),
                "rcpps" => format!("1.0f / _s.f32[{i}]"),
                _ => format!("1.0f / sqrtf(_s.f32[{i}])"),
            };
            format!("_d.{lane}[{i}] = {f};")
        }));
        let rs = vread(c, s, Some(128))?;
        let rd = vread(c, d, None)?;
        let wr = vwrite(c, d, "_d")?;
        return one(format!("{{ V128 _s = {rs}; V128 _d = {rd}; {body} {wr} }}"));
    }
    if matches!(m, "minps" | "maxps" | "minpd" | "maxpd" | "minss" | "maxss" | "minsd" | "maxsd") {
        let (d, s) = (d(), s());
        let cmp = if m.starts_with("min") { "<" } else { ">" };
        let w = &m[m.len() - 2..];
        if w == "ss" || w == "sd" {
            let rd = |o: &Operand| if w == "sd" { sd(c, o) } else { ss(c, o) };
            let ct = if w == "sd" { "double" } else { "float" };
            return one(format!(
                "{{ {ct} _a = {}, _b = {}; {} = (_a {cmp} _b) ? _a : _b; }}",
                rd(d), rd(s), rd(d)
            ));
        }
        let (lane, n) = if w == "pd" { ("f64", 2) } else { ("f32", 4) };
        let body = join((0..n).map(|i| {
            format!("_d.{lane}[{i}] = (_d.{lane}[{i}] {cmp} _s.{lane}[{i}]) ? _d.{lane}[{i}] : _s.{lane}[{i}];")
        }));
        let rs = vread(c, s, Some(128))?;
        let rd = vread(c, d, None)?;
        let wr = vwrite(c, d, "_d")?;
        return one(format!("{{ V128 _s = {rs}; V128 _d = {rd}; {body} {wr} }}"));
    }

    // ---- compares ----
    if matches!(m, "ucomiss" | "comiss" | "ucomisd" | "comisd") {
        let (d, s) = (d(), s());
        let rd = |o: &Operand| if m.ends_with("sd") { sd(c, o) } else { ss(c, o) };
        return one(format!(
            "_flag_a = simd_comi_eflags((double)({}), (double)({})); _flag_b = 0; _flag_k = FK_EFLAGS; _cf = _flag_a & 1u;",
            rd(d), rd(s)
        ));
    }
    if let Some((p, w)) = cmp_match(m) {
        let (d, s) = (d(), s());
        if w == "ss" || w == "sd" {
            let rd = |o: &Operand| if w == "sd" { sd(c, o) } else { ss(c, o) };
            let (ct, lane, ones) =
                if w == "sd" { ("double", "u64", "~(uint64_t)0") } else { ("float", "u32", "0xFFFFFFFFu") };
            return one(format!(
                "{{ {ct} _a = {}, _b = {}; g_xmm[{}].{lane}[0] = {p} ? {ones} : 0; }}",
                rd(d), rd(s), idx(d)
            ));
        }
        let (ct, lane, il, n, ones) = if w == "pd" {
            ("double", "f64", "u64", 2, "~(uint64_t)0")
        } else {
            ("float", "f32", "u32", 4, "0xFFFFFFFFu")
        };
        let body = join((0..n).map(|i| {
            format!("{{ {ct} _a = _d.{lane}[{i}], _b = _s.{lane}[{i}]; _r.{il}[{i}] = {p} ? {ones} : 0; }}")
        }));
        let rs = vread(c, s, Some(128))?;
        let rd = vread(c, d, None)?;
        let wr = vwrite(c, d, "_r")?;
        return one(format!("{{ V128 _s = {rs}; V128 _d = {rd}; V128 _r; {body} {wr} }}"));
    }

    // ---- conversions ----
    if m == "cvtsi2ss" || m == "cvtsi2sd" {
        let (d, s) = (d(), s());
        let v = if is_reg(s) { c.fmt_read(s) } else { format!("rdm32({})", addr(c, s)) };
        let wide = m.ends_with("sd");
        let tgt = if wide { sd(c, d) } else { ss(c, d) };
        let ct = if wide { "double" } else { "float" };
        return one(format!("{tgt} = ({ct})(int32_t)({v});"));
    }
    if matches!(m, "cvttss2si" | "cvttsd2si" | "cvtss2si" | "cvtsd2si") {
        let (d, s) = (d(), s());
        let src = if m.contains("sd2") { sd(c, s) } else { ss(c, s) };
        let f = if m.starts_with("cvtt") { "simd_cvtt_i32" } else { "simd_cvt_i32" };
        return one(gpr_write(c, d, &format!("(uint32_t){f}((double)({src}))")));
    }
    if m == "cvtss2sd" {
        return one(format!("{{ float _b = {}; g_xmm[{}].f64[0] = (double)_b; }}", ss(c, s()), idx(d())));
    }
    if m == "cvtsd2ss" {
        return one(format!("{{ double _b = {}; g_xmm[{}].f32[0] = (float)_b; }}", sd(c, s()), idx(d())));
    }
    if matches!(m, "cvtdq2ps" | "cvtps2dq" | "cvttps2dq") {
        let (d, s) = (d(), s());
        let body = if m == "cvtdq2ps" {
            join((0..4).map(|i| format!("_d.f32[{i}] = (float)_s.i32[{i}];")))
        } else {
            let f = if m == "cvttps2dq" { "simd_cvtt_i32" } else { "simd_cvt_i32" };
            join((0..4).map(|i| format!("_d.i32[{i}] = {f}((double)_s.f32[{i}]);")))
        };
        let rs = vread(c, s, Some(128))?;
        let x = idx(d);
        return one(format!("{{ V128 _s = {rs}; V128 _d = g_xmm[{x}]; {body} g_xmm[{x}] = _d; }}"));
    }
    if m == "cvtps2pd" || m == "cvtdq2pd" {
        let (d, s) = (d(), s());
        let src = if is_mem(s) { vread(c, s, Some(64))? } else { vread(c, s, None)? };
        let l = if m == "cvtps2pd" { "f32" } else { "i32" };
        return one(format!(
            "{{ V128 _s = {src}; V128 _d; _d.f64[0] = _s.{l}[0]; _d.f64[1] = _s.{l}[1]; g_xmm[{}] = _d; }}",
            idx(d)
        ));
    }
    if matches!(m, "cvtpd2ps" | "cvtpd2dq" | "cvttpd2dq") {
        let (d, s) = (d(), s());
        let body = if m == "cvtpd2ps" {
            "_d.f32[0] = (float)_s.f64[0]; _d.f32[1] = (float)_s.f64[1];".to_string()
        } else {
            let f = if m.starts_with("cvtt") { "simd_cvtt_i32" } else { "simd_cvt_i32" };
            format!("_d.i32[0] = {f}(_s.f64[0]); _d.i32[1] = {f}(_s.f64[1]);")
        };
        let rs = vread(c, s, Some(128))?;
        return one(format!("{{ V128 _s = {rs}; V128 _d; {body} _d.u64[1] = 0; g_xmm[{}] = _d; }}", idx(d)));
    }
    if m == "cvtpi2ps" {
        let (d, s) = (d(), s());
        let rs = vread(c, s, Some(64))?;
        let x = idx(d);
        return one(format!(
            "{{ V128 _s = {rs}; g_xmm[{x}].f32[0] = (float)_s.i32[0]; g_xmm[{x}].f32[1] = (float)_s.i32[1]; }}"
        ));
    }
    if m == "cvtpi2pd" {
        let (d, s) = (d(), s());
        let rs = vread(c, s, Some(64))?;
        let x = idx(d);
        return one(format!("{{ V128 _s = {rs}; g_xmm[{x}].f64[0] = _s.i32[0]; g_xmm[{x}].f64[1] = _s.i32[1]; }}"));
    }
    if m == "cvtps2pi" || m == "cvttps2pi" {
        let (d, s) = (d(), s());
        let f = if m.starts_with("cvtt") { "simd_cvtt_i32" } else { "simd_cvt_i32" };
        let src = if is_mem(s) { vread(c, s, Some(64))? } else { vread(c, s, None)? };
        return one(format!(
            "{{ V128 _s = {src}; V128 _d; _d.i32[0] = {f}((double)_s.f32[0]); _d.i32[1] = {f}((double)_s.f32[1]); g_mm[{}] = _d.u64[0]; }}",
            idx(d)
        ));
    }
    if m == "cvtpd2pi" || m == "cvttpd2pi" {
        let (d, s) = (d(), s());
        let f = if m.starts_with("cvtt") { "simd_cvtt_i32" } else { "simd_cvt_i32" };
        let rs = vread(c, s, Some(128))?;
        return one(format!(
            "{{ V128 _s = {rs}; V128 _d; _d.i32[0] = {f}(_s.f64[0]); _d.i32[1] = {f}(_s.f64[1]); g_mm[{}] = _d.u64[0]; }}",
            idx(d)
        ));
    }
    if m == "maskmovq" {
        let (d, s) = (d(), s());
        let rs = vread(c, d, None)?;
        let rk = vread(c, s, None)?;
        return one(format!(
            "{{ V128 _s = {rs}, _k = {rk}; int _i; for (_i = 0; _i < 8; _i++) if (_k.u8[_i] & 0x80) MEM8(edi + _i) = _s.u8[_i]; }}"
        ));
    }
    Err(m.to_string())
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::cs::{Decode, Decoder, Mode};

    struct Ctx(u32);
    impl Context for Ctx {
        fn fmt_mem_addr(&self, mem: &MemoryOperand) -> String { format!("{}", mem.disp) }
        fn fmt_read(&self, _: &Operand) -> String { "r".into() }
        fn fmt_write(&self, _: &Operand, v: &str) -> String { format!("w = {v}") }
        fn record_eflags_write(&mut self) { self.0 += 1; }
    }

    fn decode(bytes: &[u8]) -> Instruction {
        let mut d = Decoder::new(Mode::Detail).unwrap();
        match d.decode_one(bytes, 0x401000).unwrap() {
            Decode::Instruction(i) => i,
            Decode::Stop(_) => panic!("no instruction"),
        }
    }

    #[test]
    fn string_movsd_is_not_simd_but_movss_is() {
        assert!(!handles(&decode(&[0xA5]))); // movsd dword ptr [edi], [esi]
        assert!(handles(&decode(&[0xF3, 0x0F, 0x10, 0xC1]))); // movss xmm0, xmm1
    }

    #[test]
    fn emits_addps_and_records_comiss_state() {
        let mut ctx = Ctx(0);
        let mut lines = Vec::new();
        emit(&decode(&[0x0F, 0x58, 0xC1]), &mut ctx, &mut lines).unwrap();
        assert_eq!(
            lines,
            ["{ V128 _s = g_xmm[1]; V128 _d = g_xmm[0]; _d.f32[0] = _d.f32[0] + _s.f32[0]; _d.f32[1] = _d.f32[1] + _s.f32[1]; _d.f32[2] = _d.f32[2] + _s.f32[2]; _d.f32[3] = _d.f32[3] + _s.f32[3]; g_xmm[0] = _d; }"]
        );
        emit(&decode(&[0x0F, 0x2F, 0xC1]), &mut ctx, &mut lines).unwrap();
        assert_eq!(ctx.0, 1);
    }

    #[test]
    fn unsupported_operand_is_the_python_message() {
        // A mnemonic in no emission branch raises `NotImplementedError(m)` in Python.
        let mut ctx = Ctx(0);
        let mut lines = Vec::new();
        let mut insn = decode(&[0x0F, 0x58, 0xC1]);
        insn.mnemonic = "pswapd_x".into();
        assert_eq!(emit(&insn, &mut ctx, &mut lines), Err("pswapd_x".into()));
        assert!(lines.is_empty());
    }
}
