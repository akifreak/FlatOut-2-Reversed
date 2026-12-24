//! Owner: R6. Ports portmaster's scripts/run_lift.py lift and pcrecomp's lift32 (the writer is src/writer).
//! Rebuilds and emits one function at a time, in catalog order.

use std::collections::{BTreeMap, BTreeSet, HashSet};
use std::ffi::OsString;
use std::fs;
use std::io::ErrorKind;
use std::path::Path;
use std::sync::LazyLock;

use indexmap::IndexMap;
use regex::Regex;

use crate::catalog::{Catalog, CatalogFunction};
use crate::cli::{self, CommandError, CommandResult};
use crate::cs::{Decode, Decoder, Instruction, Mode, Operand, OperandKind};
use crate::pe::{Image, MappedView};
use crate::writer::{self, FunctionText, Imports};
use crate::Result;

mod arith;
mod flow;
mod fpu;
mod misc;
mod operands;
mod simd_dispatch;

const USAGE: &str = "fo2lift lift <image> <catalog.json> <gen-dir> [--prefix <p>] --config <dir>";
static RETURN: LazyLock<Regex> = LazyLock::new(|| Regex::new(r"\breturn;").unwrap());

pub fn run(args: &[OsString]) -> CommandResult {
    let (config, args) = cli::take_option(args, "--config")?;
    let (prefix, args) = cli::take_option(&args, "--prefix")?;
    cli::positionals(&args, 3, 3, USAGE)?;
    let config = config.ok_or_else(|| CommandError::Usage(format!("usage: {USAGE}")))?;
    let prefix = prefix.as_deref().map_or(Some(""), |prefix| prefix.to_str())
        .filter(|prefix| !prefix.contains(['/', '\\', ':', '"', '\n', '\r', '\0']))
        .ok_or_else(|| CommandError::Usage("invalid lift prefix".into()))?;
    lift_module(cli::path(&args[0]), cli::path(&args[1]), cli::path(&args[2]),
                cli::path(&config), prefix)?;
    Ok(())
}

fn lift_module(image: &Path, catalog: &Path, out: &Path, config: &Path, prefix: &str) -> Result<()> {
    if !config.is_dir() {
        return Err("lift config directory does not exist".into());
    }
    let module = image.file_name().and_then(|name| name.to_str()).ok_or("invalid image basename")?;
    let image = Image::open(image)?;
    let iat = image.metadata().iat_map();
    let image = image.mapped_view()?;
    let catalog: Catalog = serde_json::from_slice(&fs::read(catalog)?)?;
    let lifted: HashSet<_> = catalog.functions.iter().map(|f| f.address).collect();
    if lifted.len() != catalog.functions.len() {
        return Err("duplicate function address in catalog".into());
    }
    let config = Config::read(config, prefix)?;
    let mut decoder = Decoder::new(Mode::Detail)?;
    let mut lifter = Lifter::new(&iat, &lifted, &config);
    writer::write_lift(out, prefix, module, &catalog.functions, &iat, |function| {
        config.emit(&mut decoder, &image, &mut lifter, function)
    })
}

#[derive(Default)]
struct Config {
    overrides: IndexMap<u32, String>,
    excluded: IndexMap<u32, String>,
    hooks: IndexMap<u32, String>,
    skippable: IndexMap<u32, i64>,
    call_rewrites: Vec<(String, String)>,
}

// py: run_lift.py:115-125
fn va_list(dir: &Path, name: &str) -> Result<IndexMap<u32, String>> {
    let content = match fs::read_to_string(dir.join(name)) {
        Ok(content) => content,
        Err(error) if error.kind() == ErrorKind::NotFound => return Ok(IndexMap::new()),
        Err(error) => return Err(error.into()),
    };
    let mut entries = IndexMap::new();
    for (line, text) in content.lines().enumerate() {
        let text = text.split('#').next().unwrap().trim();
        if text.is_empty() {
            continue;
        }
        let (address, reason) = text.split_once(' ').unwrap_or((text, ""));
        let address = address.trim();
        let address = address.strip_prefix("0x").or_else(|| address.strip_prefix("0X"))
            .unwrap_or(address);
        let address = u32::from_str_radix(&address.replace('_', ""), 16)
            .map_err(|error| format!("{name}:{}: invalid address ({error})", line + 1))?;
        let reason = reason.trim();
        entries.insert(address, if reason.is_empty() { name } else { reason }.into());
    }
    Ok(entries)
}

impl Config {
    // py: run_lift.py:143-160
    fn read(path: &Path, prefix: &str) -> Result<Self> {
        if !prefix.is_empty() {
            return Ok(Self::default());
        }
        let mut config = Self {
            overrides: va_list(path, "overrides.txt")?,
            excluded: va_list(path, "exclude.txt")?,
            hooks: va_list(path, "hooks.txt")?,
            ..Self::default()
        };
        for (addr, reason) in va_list(path, "skippable.txt")? {
            let bytes = reason.split_whitespace().next().unwrap().parse()?;
            config.skippable.insert(addr, bytes);
        }
        for (addr, reason) in va_list(path, "setjmp.txt")? {
            let new = match reason.split_whitespace().next() {
                Some("setjmp") => format!("RECOMP_SETJMP_CALL(sub_{addr:08X});"),
                Some("longjmp") => "RECOMP_CALL(as2_longjmp);".into(),
                _ => continue,
            };
            config.call_rewrites.push((format!("RECOMP_CALL(sub_{addr:08X});"), new));
        }
        Ok(config)
    }

    // py: run_lift.py:199-224
    fn emit(&self, decoder: &mut Decoder, image: &MappedView, lifter: &mut Lifter<'_>,
            function: &CatalogFunction) -> Result<FunctionText> {
        let a = function.address;
        if let Some(reason) = self.overrides.get(&a) {
            let mut record = FunctionText::new(format!(
                "/* OVERRIDE: {reason} */\nvoid sub_{a:08X}(void) {{ recomp_func_t _f = recomp_lookup_manual(0x{a:08X}u);\
                 \x20if (_f) {{ _f(); return; }} RECOMP_UNIMPL(0x{a:08X}u, \"override missing\"); }}",
            ));
            record.overridden = true;
            return Ok(record);
        }
        if let Some(reason) = self.excluded.get(&a) {
            let mut record = FunctionText::new(format!(
                "/* EXCLUDED: {reason} */\nvoid sub_{a:08X}(void) {{ RECOMP_UNIMPL(0x{a:08X}u, \"excluded: not code\"); }}",
            ));
            record.excluded = true;
            return Ok(record);
        }
        let blocks = rebuild(decoder, image, function)?;
        let mut record = FunctionText::new(lifter.lift_function(function, &blocks));
        for (old, new) in &self.call_rewrites {
            if record.text.contains(old) {
                record.text = record.text.replace(old, new);
                record.setjmp_rewrites += 1;
            }
        }
        if let Some(bytes) = self.skippable.get(&a) {
            let hook = format!("RECOMP_HOOK(0x{a:08X}u);");
            if !record.text.contains(&hook) {
                return Err("skippable function without its hook".into());
            }
            let replacement = format!(
                "{hook} {{ extern uint32_t g_recomp_skip_function; if (g_recomp_skip_function) {{ \
                 g_recomp_skip_function = 0; RECOMP_FLAGS_OUT(); esp += {bytes}; RECOMP_RETURN(); }} }}",
            );
            record.text = record.text.replacen(&hook, &replacement, 1);
        }
        Ok(record)
    }
}

type Blocks = BTreeMap<u32, Vec<Instruction>>;

// py: run_lift.py:94-112
fn rebuild(decoder: &mut Decoder, image: &MappedView, function: &CatalogFunction) -> Result<Blocks> {
    let mut blocks = BTreeMap::new();
    for (start, end, _, _) in &function.blocks {
        let len = end.checked_sub(*start).ok_or("inverted catalog block")?;
        let mut bytes = image.read_bytes(*start, len as usize).unwrap_or_default();
        let mut address = *start;
        let mut instructions = Vec::new();
        while let Decode::Instruction(mut instruction) = decoder.decode_one(bytes, address)? {
            if matches!(instruction.mnemonic.as_str(), "repz ret" | "rep ret") {
                instruction.mnemonic = "ret".into();
            }
            bytes = &bytes[usize::from(instruction.size)..];
            address = address.wrapping_add(u32::from(instruction.size));
            instructions.push(instruction);
        }
        blocks.insert(*start, instructions);
    }
    Ok(blocks)
}

struct Lifter<'a> {
    iat: &'a Imports,
    lifted: &'a HashSet<u32>,
    config: &'a Config,
    labels: BTreeSet<u32>,
    jump_targets: BTreeSet<u32>,
    flag_state: Option<(&'static str, &'static str)>,
    flag_seq: u64,
    flag_width: u8,
    insn_flag_width: u8,
}

fn branch_target(instruction: &Instruction) -> Option<u32> {
    // py: disasm32.py:120-126
    match instruction.operands.first()?.kind {
        OperandKind::Immediate(target) => Some(target as u32),
        _ => None,
    }
}

fn op_bits(op: &Operand) -> u8 {
    if op.size == 0 { 32 } else { op.size.saturating_mul(8) }
}

impl<'a> Lifter<'a> {
    fn new(iat: &'a Imports, lifted: &'a HashSet<u32>, config: &'a Config) -> Self {
        Self {
            iat, lifted, config, labels: BTreeSet::new(), jump_targets: BTreeSet::new(),
            flag_state: None, flag_seq: 0, flag_width: 32, insn_flag_width: 32,
        }
    }

    // py: lift32.py:2183-2249
    fn lift_function(&mut self, function: &CatalogFunction, blocks: &Blocks) -> String {
        let address = function.address;
        let mut lines = vec![
            format!("void sub_{address:08X}(void) {{"),
            "    int _fpu_cmp = 0;".into(),
            "    uint32_t _cf = 0;  /* carry flag */".into(),
            "    int _df = 1;  /* direction flag (1=forward, -1=backward) */".into(),
            "    uint32_t _flag_a = 0, _flag_b = 0;  /* flag-operand snapshots */".into(),
            "    uint32_t _flag_k = FK_NONE;  /* which instruction wrote them */".into(),
            "    /* _st[8]/_fp_top/_fpu_cw are GLOBAL (shared x87 stack) */".into(),
            "    RECOMP_REGS_LOCALS".into(),
            format!("    RECOMP_ENTER(0x{address:08X}u);"),
            String::new(),
        ];
        self.labels = blocks.keys().copied().collect();
        self.jump_targets = function.jump_targets.iter().copied().collect();
        if blocks.first_key_value().is_some_and(|(&first, _)| first != address) && self.labels.contains(&address) {
            lines.push(format!("    goto L_{address:08X};"));
            lines.push(String::new());
        }
        let targeted: HashSet<_> = blocks.values().flatten().filter(|insn| {
            insn.mnemonic.starts_with('j') || insn.mnemonic.starts_with("loop")
        }).filter_map(|insn| {
            u32::from_str_radix(insn.op_str.trim().strip_prefix("0x")?, 16).ok()
        }).collect();
        let mut previous = None;
        for (&start, instructions) in blocks {
            if previous != Some(start) || targeted.contains(&start) {
                self.flag_state = None;
            }
            previous = instructions.last().filter(|insn| {
                insn.mnemonic.starts_with('j') && insn.mnemonic != "jmp"
            }).and_then(|insn| insn.address.checked_add(u32::from(insn.size)));
            self.lift_block(start, instructions, &mut lines);
            lines.push(String::new());
        }
        lines.push("}".into());
        RETURN.replace_all(&lines.join("\n"), "RECOMP_RETURN();").into_owned()
    }

    // py: lift32.py:2132-2165
    fn lift_block(&mut self, start: u32, instructions: &[Instruction], lines: &mut Vec<String>) {
        lines.push(format!("L_{start:08X}:"));
        let mut emitted = false;
        for insn in instructions {
            let address = insn.address;
            if (insn.mnemonic.starts_with('j') || insn.mnemonic.starts_with("loop"))
                && branch_target(insn).is_some_and(|target| target <= address && self.labels.contains(&target))
            {
                lines.push("    RECOMP_BACKEDGE();".into());
            }
            if self.config.hooks.contains_key(&address) {
                lines.push(format!("    RECOMP_HOOK(0x{address:08X}u);"));
            }
            for text in self.lift_instruction(insn) {
                emitted |= !text.trim_start().starts_with("/*");
                lines.push(format!("    {text}"));
            }
        }
        if !emitted {
            lines.push("    ;".into());
        }
    }

    // py: lift32.py:741-751
    fn lift_instruction(&mut self, insn: &Instruction) -> Vec<String> {
        let before = self.flag_seq;
        self.insn_flag_width = 32;
        let mut lines = self.emit(insn);
        if self.flag_seq != before {
            if let Some((setter, _)) = self.flag_state {
                let kind = match setter {
                    "dec" => "FK_DEC",
                    "inc" => "FK_INC",
                    "add" => "FK_ADD",
                    "and" | "or" | "xor" | "test" => "FK_TEST",
                    "bt" | "bts" | "btr" | "btc" => "FK_BT",
                    "fcom" => "FK_FCOM",
                    "eflags" => "FK_EFLAGS",
                    _ => "FK_CMP",
                };
                let kind = if self.insn_flag_width < 32 {
                    format!("FK_NARROW({kind}, {})", 32 - self.insn_flag_width)
                } else {
                    kind.into()
                };
                lines.push(format!("_flag_k = {kind};"));
            }
        }
        lines
    }

    fn emit(&mut self, insn: &Instruction) -> Vec<String> {
        let Instruction { address, mnemonic, op_str, .. } = insn;
        let comment = format!("/* 0x{address:08X}: {mnemonic} {op_str} */");
        // py: lift32.py:780-790
        let m = if let Some(unlocked) = mnemonic.strip_prefix("lock") {
            let unlocked = unlocked.trim();
            if unlocked.is_empty() { op_str.split_whitespace().next().unwrap_or("") } else { unlocked }
        } else {
            mnemonic
        };
        if simd_dispatch::handles(insn) {
            let mut lines = Vec::new();
            if let Err(message) = crate::simd::emit(insn, self, &mut lines) {
                lines.push(format!("RECOMP_UNIMPL(0x{address:08X}u, \"{mnemonic} {op_str} ({message})\");"));
            }
            lines.push(comment);
            return lines;
        }
        if let Some(lines) = self.move_data(insn, m, &comment) {
            return lines;
        }
        if let Some(lines) = self.arithmetic(insn, m, &comment) {
            return lines;
        }
        if let Some(lines) = self.strings(insn, m, &comment) {
            return lines;
        }
        if let Some(lines) = self.flow(insn, m, &comment) {
            return lines;
        }
        if let Some(lines) = self.fpu(insn, m, &comment) {
            return lines;
        }
        if let Some(lines) = self.misc(insn, m, &comment) {
            return lines;
        }
        // py: lift32.py:2079-2085
        let text = format!("{mnemonic} {op_str}").replace('"', "'");
        vec![format!("RECOMP_UNIMPL(0x{address:08X}u, \"{text}\"); {comment}")]
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn lift(bytes: &[u8]) -> String {
        let mut decoder = Decoder::new(Mode::Detail).unwrap();
        let mut blocks = Blocks::new();
        let mut address = 0x401000;
        let (mut rest, mut instructions) = (bytes, Vec::new());
        while let Decode::Instruction(insn) = decoder.decode_one(rest, address).unwrap() {
            rest = &rest[usize::from(insn.size)..];
            address += u32::from(insn.size);
            instructions.push(insn);
        }
        blocks.insert(0x401000, instructions);
        let function = CatalogFunction {
            address: 0x401000, end: address, size: bytes.len() as u32,
            entry_kind: crate::disasm::EntryKind::Start, is_thunk: false,
            jump_targets: vec![], calls_to: vec![], blocks: vec![],
        };
        let (iat, lifted, config) = (Imports::new(), HashSet::new(), Config::default());
        Lifter::new(&iat, &lifted, &config).lift_function(&function, &blocks)
    }

    #[test]
    fn compare_and_branch_pair_statically() {
        // cmp eax, 5; jne 0x401000
        let text = lift(&[0x83, 0xF8, 0x05, 0x75, 0xFB]);
        assert!(text.contains("_flag_a = (uint32_t)(eax); _flag_b = (uint32_t)(5);"), "{text}");
        assert!(text.contains("_cf = (uint32_t)CMP_B(_flag_a, _flag_b);"), "{text}");
        assert!(text.contains("if (CMP_NE(_flag_a, _flag_b)) goto L_00401000; "), "{text}");
        assert!(text.contains("RECOMP_BACKEDGE();"), "{text}");
        assert!(text.contains("_flag_k = FK_CMP;"), "{text}");
    }

    #[test]
    fn narrow_operand_is_left_aligned_and_marks_the_kind() {
        // add ax, cx; ret
        let text = lift(&[0x66, 0x01, 0xC8, 0xC3]);
        assert!(text.contains("_flag_a = (uint32_t)(LO16(eax)) << 16;"), "{text}");
        assert!(text.contains("_flag_k = FK_NARROW(FK_ADD, 16);"), "{text}");
        assert!(text.contains("RECOMP_RETURN(); /* 0x00401003: ret  */"), "{text}");
    }
}
