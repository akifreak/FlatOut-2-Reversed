//! Stand-in for `simd::handles` until R7 implements it (py: simd32.py:86-132). R7 replaces it
//! with `crate::simd::handles`; the mnemonic set below is `simd32.ALL`.

use crate::cs::{Instruction, OperandKind};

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
    "unpcklpd", "unpcklps", "xorpd", "xorps"
];

fn is_xmm(insn: &Instruction) -> bool {
    insn.operands.iter().any(|op| matches!(op.kind, OperandKind::Register(122..=129)))
}

// py: simd32.py:30-35
fn is_cmp_predicate(m: &str) -> bool {
    let Some(rest) = m.strip_prefix("cmp") else { return false };
    ["eq", "lt", "le", "unord", "neq", "nlt", "nle", "ord"].iter().any(|pred| {
        rest.strip_prefix(pred).is_some_and(|tail| matches!(tail, "ss" | "sd" | "ps" | "pd"))
    })
}

// py: simd32.py:91-93,117-132
pub(super) fn handles(insn: &Instruction) -> bool {
    let m = insn.mnemonic.as_str();
    if m.starts_with("rep ") || m.starts_with("repne ") {
        return false;
    }
    if matches!(m, "movsd" | "cmpsd") || is_cmp_predicate(m) {
        return is_xmm(insn);
    }
    m.starts_with("pf") || matches!(m, "pi2fd" | "pi2fw" | "pf2id" | "pf2iw" | "pavgusb" | "pmulhrw" | "pswapd" | "femms")
        || ALL.contains(&m)
}
