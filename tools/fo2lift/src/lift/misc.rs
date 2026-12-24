//! String instructions and the miscellaneous scalar group (py: lift32.py:1331-1455,1960-2085).

use crate::cs::{Instruction, OperandKind};

use super::Lifter;

const PREFIXES: [u8; 11] = [0x26, 0x2E, 0x36, 0x3E, 0x64, 0x65, 0x66, 0x67, 0xF0, 0xF2, 0xF3];

fn opcode(insn: &Instruction) -> u8 {
    insn.bytes[..usize::from(insn.size)].iter().copied()
        .find(|b| !PREFIXES.contains(b)).unwrap_or(0)
}

impl Lifter<'_> {
    pub(super) fn strings(&mut self, insn: &Instruction, m: &str, comment: &str) -> Option<Vec<String>> {
        let base = m.split_whitespace().last().unwrap_or("");
        let op = opcode(insn);
        let mut lines = Vec::new();
        if matches!(base, "movsb" | "movsd" | "movsw" | "stosb" | "stosw" | "stosd" | "lodsb" | "lodsw" | "lodsd")
            && insn.size > 0 && matches!(op, 0xA4 | 0xA5 | 0xAA | 0xAB | 0xAC | 0xAD)
        {
            let bytes = &insn.bytes[..usize::from(insn.size)];
            let rep = m.contains(' ') || bytes.iter().take(4).any(|b| matches!(b, 0xF2 | 0xF3));
            let esz: u32 = match base { "movsb" | "stosb" | "lodsb" => 1, "movsw" | "stosw" | "lodsw" => 2, _ => 4 };
            if base.starts_with("movs") {
                if rep {
                    lines.push(format!(
                        "{{ uint32_t _n = ecx, _b = _n * {esz}u; {comment} \
                         if (_df > 0) {{ memmove((void*)ADDR(edi), (void*)ADDR(esi), _b); esi += _b; edi += _b; }} \
                         else {{ memmove((void*)ADDR(edi - _b + {esz}u), (void*)ADDR(esi - _b + {esz}u), _b); \
                         esi -= _b; edi -= _b; }} ecx = 0; }}"));
                } else {
                    lines.push(match esz {
                        1 => format!("MEM8(edi) = MEM8(esi); esi += _df; edi += _df; {comment}"),
                        2 => format!("MEM16(edi) = MEM16(esi); esi += _df * 2; edi += _df * 2; {comment}"),
                        _ => format!("MEM32(edi) = MEM32(esi); esi += _df * 4; edi += _df * 4; {comment}"),
                    });
                }
            } else if base.starts_with("stos") {
                if rep {
                    let fill = |addr: &str| match esz {
                        1 => format!("memset((void*)ADDR({addr}), LO8(eax), _n)"),
                        2 => format!("MEMSET16((void*)ADDR({addr}), (uint16_t)LO16(eax), _n)"),
                        _ => format!("MEMSET32((void*)ADDR({addr}), eax, _n)"),
                    };
                    lines.push(format!(
                        "{{ uint32_t _n = ecx, _b = _n * {esz}u; {comment} \
                         if (_df > 0) {{ {}; edi += _b; }} \
                         else {{ {}; edi -= _b; }} ecx = 0; }}",
                        fill("edi"), fill(&format!("edi - _b + {esz}u"))));
                } else {
                    lines.push(match esz {
                        1 => format!("MEM8(edi) = LO8(eax); edi += _df; {comment}"),
                        2 => format!("MEM16(edi) = (uint16_t)LO16(eax); edi += _df * 2; {comment}"),
                        _ => format!("MEM32(edi) = eax; edi += _df * 4; {comment}"),
                    });
                }
            } else {
                lines.push(match esz {
                    1 => format!("SET_LO8(eax, MEM8(esi)); esi += _df; {comment}"),
                    2 => format!("SET_LO16(eax, MEM16(esi)); esi += _df * 2; {comment}"),
                    _ => format!("eax = MEM32(esi); esi += _df * 4; {comment}"),
                });
            }
            return Some(lines);
        }
        if matches!(base, "cmpsb" | "cmpsw" | "cmpsd" | "scasb" | "scasw" | "scasd")
            && matches!(op, 0xA6 | 0xA7 | 0xAE | 0xAF)
        {
            let parts: Vec<_> = m.split_whitespace().collect();
            let rep = if parts.len() > 1 { parts[0] } else { "" };
            let size = match base.as_bytes()[base.len() - 1] { b'b' => 1, b'w' => 2, _ => 4 };
            let mem = match size { 1 => "MEM8", 2 => "MEM16", _ => "MEM32" };
            let step = if size == 1 { "_df".to_owned() } else { format!("(_df * {size})") };
            let load = if base.starts_with("cmps") {
                format!("_a = {mem}(esi); _b = {mem}(edi); esi += {step}; edi += {step};")
            } else {
                let acc = match size { 1 => "LO8(eax)", 2 => "LO16(eax)", _ => "eax" };
                format!("_a = {acc}; _b = {mem}(edi); edi += {step};")
            };
            let stop = match rep {
                "rep" | "repe" | "repz" => Some("_a != _b"),
                "repne" | "repnz" => Some("_a == _b"),
                _ => None,
            };
            match stop {
                None => {
                    lines.push(format!("{{ uint32_t _a, _b; {load} _flag_a = _a; _flag_b = _b; \
                                        _cf = (uint32_t)CMP_B(_a, _b); }} {comment}"));
                    self.flag_state = Some(("cmp", "_flag_a, _flag_b"));
                }
                Some(stop) => {
                    lines.push(format!("if (ecx) {{ uint32_t _a = 0, _b = 0; \
                                        while (ecx) {{ {load} ecx--; if ({stop}) break; }} \
                                        _flag_a = _a; _flag_b = _b; \
                                        _cf = (uint32_t)CMP_B(_a, _b); _flag_k = FK_CMP; }} {comment}"));
                    self.flag_state = None;
                }
            }
            self.flag_seq += 1;
            return Some(lines);
        }
        None
    }

    pub(super) fn misc(&mut self, insn: &Instruction, m: &str, comment: &str) -> Option<Vec<String>> {
        let ops = insn.operands.as_slice();
        let mut lines = Vec::new();
        match m {
            "lahf" => lines.push(format!(
                "SET_HI8(eax, (recomp_eflags(_flag_k, _flag_a, _flag_b, _cf, _df) & 0xD5u) | 2u); {comment}")),
            "sahf" => {
                lines.push(format!("_flag_a = (eax >> 8) & 0xD5u; _flag_b = 0; \
                                    _cf = _flag_a & 1u; _flag_k = FK_EFLAGS; {comment}"));
                self.flag_state = Some(("eflags", "_flag_a, _flag_b"));
                self.flag_seq += 1;
            }
            "xlatb" | "xlat" => lines.push(format!("SET_LO8(eax, MEM8(ebx + LO8(eax))); {comment}")),
            "cdq" => lines.push(format!("edx = ((int32_t)eax < 0) ? 0xFFFFFFFFu : 0; {comment}")),
            "cwde" => lines.push(format!("eax = (uint32_t)(int32_t)(int16_t)LO16(eax); {comment}")),
            "cwd" => lines.push(format!("edx = ((int16_t)LO16(eax) < 0) ? 0xFFFFu : 0; {comment}")),
            "cbw" => lines.push(format!("SET_LO16(eax, (uint16_t)(int16_t)(int8_t)LO8(eax)); {comment}")),
            "cld" => lines.push(format!("_df = 1; {comment}")),
            "std" => lines.push(format!("_df = -1; {comment}")),
            "clc" | "stc" | "cmc" => {
                let set_cf = match m {
                    "cmc" => "_cf = !(recomp_eflags(_flag_k, _flag_a, _flag_b, _cf, _df) & 1u);",
                    "clc" => "_cf = 0;",
                    _ => "_cf = 1;",
                };
                lines.push(format!(
                    "{{ {set_cf} _flag_a = recomp_eflags_setcf(_flag_k, _flag_a, _flag_b, _cf, _df); \
                     _flag_b = 0; _flag_k = FK_EFLAGS; }} {comment}"));
                self.flag_state = None;
            }
            "leave" => lines.push(format!("esp = ebp; ebp = POP32_VAL(esp); {comment}")),
            "enter" => {
                if ops.len() >= 2 {
                    let size = self.read(&ops[0]);
                    lines.push(format!("PUSH32(esp, ebp); ebp = esp; esp -= {size}; {comment}"));
                }
            }
            "cpuid" => lines.push(format!("CPUID(eax, ebx, ecx, edx); {comment}")),
            "rdtsc" => lines.push(format!(
                "{{ uint64_t _t = __rdtsc(); eax = (uint32_t)_t; edx = (uint32_t)(_t >> 32); }} {comment}")),
            "scasd" => {
                lines.push(format!("_flag_a = eax; _flag_b = MEM32(edi); _flag_k = FK_CMP; edi += _df * 4; {comment}"));
                self.flag_state = Some(("cmp", "_flag_a, _flag_b"));
                self.flag_seq += 1;
            }
            "les" | "lds" | "lfs" | "lgs" | "lss" => {
                if let [dst, src, ..] = ops {
                    if let OperandKind::Memory(mem) = src.kind {
                        let addr = self.mem_addr(&mem);
                        lines.push(format!("{}; _seg_{} = MEM16({addr} + 4); {comment}",
                            self.write(dst, &format!("MEM32({addr})")), &m[1..]));
                    }
                }
            }
            "out" | "outsb" | "outsd" | "in" => lines.push(format!("/* {m}: no port I/O under Win32 */ {comment}")),
            "wait" | "fwait" => lines.push(format!("/* fwait */ {comment}")),
            "fninit" | "finit" => lines.push(format!("/* finit */ {comment}")),
            "nop" => lines.push(format!("/* nop */ {comment}")),
            m if m.starts_with("nop") => lines.push(format!("/* nop */ {comment}")),
            "int3" => lines.push(format!("/* int3 breakpoint */ return; {comment}")),
            _ => return None,
        }
        Some(lines)
    }
}
