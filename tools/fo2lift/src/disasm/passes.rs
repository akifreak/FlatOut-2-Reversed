use std::collections::{BTreeSet, HashMap, HashSet};
use std::ops::Range;
use std::sync::LazyLock;

use indexmap::IndexMap;
use regex::Regex;

use crate::Result;

use super::{
    is_code, is_conditional, is_return, le_dword, table_entries, AddressSet, Disassembler,
    EntryKind, FileView, Function, Mode, OperandKind, Record, SCAN_WINDOW,
};

type Sizes = IndexMap<u32, u32>;
type Callers = HashMap<u32, Vec<u32>>;

struct Interior {
    range: Range<u32>,
    bits: Vec<u64>,
}

impl Interior {
    fn new(range: Range<u32>) -> Self {
        let bits = vec![0; (range.len()).div_ceil(64)];
        Self { range, bits }
    }

    fn mark(&mut self, start: u32, end: u32) {
        let start = start.saturating_add(1).max(self.range.start);
        let end = end.min(self.range.end);
        if start >= end {
            return;
        }
        let lo = (start - self.range.start) as usize;
        let hi = (end - 1 - self.range.start) as usize;
        let first = lo / 64;
        let last = hi / 64;
        let low_mask = u64::MAX << (lo % 64);
        let high_mask = u64::MAX >> (63 - hi % 64);
        // An instruction occupies at most 15 bytes: at most two words.
        if first == last {
            self.bits[first] |= low_mask & high_mask;
        } else {
            self.bits[first] |= low_mask;
            self.bits[last] |= high_mask;
        }
    }

    fn contains(&self, va: u32) -> bool {
        if !self.range.contains(&va) {
            return false;
        }
        let offset = (va - self.range.start) as usize;
        self.bits[offset / 64] & (1 << (offset % 64)) != 0
    }
}

struct Coverage {
    interior: Interior,
    owner: Vec<u32>,
    outside_owner: HashMap<u32, u32>,
}

impl Coverage {
    fn new(range: Range<u32>) -> Self {
        Self {
            owner: vec![u32::MAX; range.len()],
            interior: Interior::new(range),
            outside_owner: HashMap::new(),
        }
    }

    fn claim(&mut self, va: u32, end: u32, function: u32) {
        // py: disasm32.py:764-773 -- the first owner of a start wins.
        if self.interior.range.contains(&va) && function != u32::MAX {
            let owner = &mut self.owner[(va - self.interior.range.start) as usize];
            if *owner == u32::MAX {
                *owner = function;
            }
        } else {
            self.outside_owner.entry(va).or_insert(function);
        }
        self.interior.mark(va, end);
    }

    fn owner(&self, va: u32) -> Option<u32> {
        if self.interior.range.contains(&va) {
            let owner = self.owner[(va - self.interior.range.start) as usize];
            if owner != u32::MAX {
                return Some(owner);
            }
        }
        self.outside_owner.get(&va).copied()
    }
}

#[derive(Default)]
struct Harvest {
    branches: Vec<u32>,
    immediates: Vec<u32>,
}

impl Harvest {
    fn observe(&mut self, ins: &Record) {
        match ins.mnemonic() {
            "jmp" | "call" => self.branches.extend(ins.target()),
            conditional if is_conditional(conditional) => {}
            _ => self
                .immediates
                .extend(ins.operands.iter().filter_map(|operand| {
                    if let OperandKind::Immediate(target) = operand.kind {
                        Some(target as u32)
                    } else {
                        None
                    }
                })),
        }
    }
}

struct Discovery {
    functions: IndexMap<u32, Function>,
    queue: Vec<u32>,
    queued: HashSet<u32>,
    aliases: HashSet<u32>,
    weak: AddressSet,
    coverage: Coverage,
}

impl Discovery {
    fn add(&mut self, dis: &mut Disassembler<'_>, va: u32) -> Result<Option<Harvest>> {
        let real = dis.past_padding(va);
        if real != va {
            if self.queued.insert(real) {
                self.queue.push(real);
            }
            return Ok(None);
        }
        let mut harvest = Harvest::default();
        // Mark starts as the blocks are built; an empty body never calls
        // this observer and is not inserted into the catalog.
        let decoded = dis.decode_function(va, |address, ins| {
            self.coverage.claim(address, ins.end(address), va);
            harvest.observe(ins);
        })?;
        if let Some((mut function, is_thunk)) = decoded.filter(|(f, _)| !f.blocks.is_empty()) {
            if self.aliases.contains(&va) {
                function.entry_kind = EntryKind::Alias;
            }
            function.is_thunk = is_thunk;
            self.functions.insert(va, function);
            return Ok(Some(harvest));
        }
        Ok(None)
    }

    fn harvest(&mut self, view: &FileView<'_>, round: Vec<(u32, Harvest)>) {
        // py: disasm32.py:811-867 -- all direct branches before any immediate
        // pointer, so a pointer never weakens an entry directly named later.
        for (function, harvest) in &round {
            for &target in &harvest.branches {
                if self.queued.contains(&target) || !is_code(view, target) {
                    continue;
                }
                if let Some(owner) = self.coverage.owner(target) {
                    if owner == *function || self.functions.contains_key(&target) {
                        continue;
                    }
                    self.aliases.insert(target);
                }
                self.queued.insert(target);
                self.queue.push(target);
            }
        }
        for (_, harvest) in round {
            for target in harvest.immediates {
                if self.queued.contains(&target)
                    || self.functions.contains_key(&target)
                    || !is_code(view, target)
                {
                    continue;
                }
                if self.coverage.owner(target).is_some() {
                    self.aliases.insert(target);
                }
                self.weak.insert(target);
                self.queued.insert(target);
                self.queue.push(target);
            }
        }
    }
}

impl Disassembler<'_> {
    pub fn find_functions(
        &mut self,
        range: Range<u32>,
        seeds: &BTreeSet<u32>,
    ) -> Result<IndexMap<u32, Function>> {
        println!(
            "[*] Scanning for call targets in 0x{:08X}-0x{:08X}...",
            range.start, range.end
        );
        let text = self
            .view
            .read_bytes(range.start, range.len())
            .unwrap_or_default();
        let mut candidates = branch_targets(&self.view, text, range.start);
        println!("[*] Found {} potential call targets", candidates.len());
        let prologues = prologue_starts(text, range.start);
        println!("[*] Found {} prologue patterns", prologues.len());
        candidates.extend(prologues);
        candidates.extend(seeds);
        candidates.retain(|va| range.contains(va));
        println!("[*] Total unique function candidates: {}", candidates.len());

        let mut discovery = Discovery {
            functions: IndexMap::new(),
            queue: candidates.iter().copied().collect(),
            queued: candidates,
            aliases: HashSet::new(),
            weak: AddressSet::new(),
            coverage: Coverage::new(range.clone()),
        };
        let mut round_no = 0;
        // py: disasm32.py:781-794,888-898 -- drain recursive rounds, scan
        // data exactly once, then drain the rounds it opened.
        for after_data_scan in [false, true] {
            if after_data_scan {
                let pointers = self.data_code_pointers(&range, &discovery)?;
                if !pointers.is_empty() {
                    println!(
                        "[*] Data scan: {} functions reachable only via data pointers...",
                        pointers.len()
                    );
                }
                discovery.queued.extend(pointers.iter());
                discovery.weak.update(&pointers);
                discovery.queue.extend(pointers.iter());
            }
            while !discovery.queue.is_empty() {
                round_no += 1;
                let mut queue = std::mem::take(&mut discovery.queue);
                queue.sort_unstable();
                let total = queue.len();
                if round_no == 1 {
                    println!("[*] Disassembling {total} initial candidates...");
                } else {
                    println!("[*] Discovery round {round_no}: {total} new jmp/call targets...");
                }
                let mut harvested = Vec::new();
                for (i, va) in queue.into_iter().enumerate() {
                    if round_no == 1 && i > 0 && i % 1000 == 0 {
                        println!("[*] Disassembling function {i}/{total}...");
                    }
                    if !discovery.functions.contains_key(&va) {
                        if let Some(harvest) = discovery.add(self, va)? {
                            harvested.push((va, harvest));
                        }
                    }
                }
                discovery.harvest(&self.view, harvested);
            }
        }
        println!(
            "[*] Successfully disassembled {} functions ({round_no} discovery rounds)",
            discovery.functions.len()
        );
        self.finish_catalog(range, seeds, discovery)
    }

    fn data_code_pointers(
        &mut self,
        range: &Range<u32>,
        discovery: &Discovery,
    ) -> Result<AddressSet> {
        let mut found = AddressSet::new();
        let (mut probed, mut rejected, mut interior) = (0, 0, 0);
        // py: disasm32.py:669-689 -- section-table order, unaligned reads;
        // failed probes are deliberately repeated for later identical values.
        for section in self.view.sections().iter().filter(|s| !s.is_code()) {
            let Some(data) = self
                .view
                .image_base()
                .checked_add(section.virtual_address)
                .and_then(|base| self.view.read_bytes(base, section.raw_size as usize))
            else {
                continue;
            };
            for raw in data.windows(4) {
                let va = le_dword(raw);
                if !range.contains(&va)
                    || discovery.coverage.owner(va).is_some()
                    || discovery.queued.contains(&va)
                    || found.contains(va)
                {
                    continue;
                }
                if discovery.coverage.interior.contains(va) {
                    interior += 1;
                    continue;
                }
                probed += 1;
                if self.probes_as_function_body(va, 4096)? {
                    found.insert(va);
                } else {
                    rejected += 1;
                }
            }
        }
        if probed != 0 || interior != 0 {
            println!("[*] Data scan: probed {probed} pointer targets, rejected {rejected} that do not decode as code and {interior} that land inside an instruction");
        }
        Ok(found)
    }

    fn finish_catalog(
        &mut self,
        range: Range<u32>,
        seeds: &BTreeSet<u32>,
        mut discovery: Discovery,
    ) -> Result<IndexMap<u32, Function>> {
        let mut sizes: Sizes = discovery
            .functions
            .iter()
            .map(|(&va, f)| (va, f.size))
            .collect();
        let mut callers = Callers::new();
        for (&va, func) in &discovery.functions {
            for &target in &func.calls_to {
                callers.entry(target).or_default().push(va);
            }
        }
        let weak = discovery
            .weak
            .intersection(&AddressSet::from_dict(sizes.keys().copied()));
        self.drop_mid_instruction_entries(&mut sizes, &range, &callers, &weak, &HashSet::new())?;
        discovery.functions.retain(|va, _| sizes.contains_key(va));

        // py: disasm32.py:914-928 -- the callers map for padding and aliases
        // remains the original one, even for calls from a dropped body.
        let before = discovery.functions.len();
        discovery.functions.retain(|va, _| {
            callers.contains_key(va)
                || seeds.contains(va)
                || self.view.read_bytes(*va, 1) != Some(&[0xcc])
        });
        let dropped = before - discovery.functions.len();
        if dropped > 0 {
            println!("[*] Dropped {dropped} entries that start in int3 padding");
        }
        let protected = callers.keys().chain(seeds).copied().collect();
        let inner = self.interior_starts(&discovery.functions, &protected, &discovery.weak)?;
        let eh: HashSet<_> = eh_entries(&self.view, &range)
            .into_iter()
            .filter(|&va| {
                !seeds.contains(&va)
                    && discovery
                        .functions
                        .get(&va)
                        .is_some_and(|f| f.entry_kind == EntryKind::Start)
            })
            .collect();
        for va in inner.union(&eh) {
            discovery.functions[va].entry_kind = EntryKind::Alias;
        }
        if !inner.is_empty() {
            println!(
                "[*] {} scan candidates are labels inside another body: aliases",
                inner.len()
            );
        }
        let eh_only = eh.difference(&inner).count();
        if eh_only > 0 {
            println!("[*] {eh_only} C++ EH stubs and funclets: aliases of the function that installs them");
        }
        let moved = clamp_extents(&mut discovery.functions, range.end);
        if moved > 0 {
            println!("[*] Clamped {moved} function extents to the next function start");
        }

        sizes = discovery
            .functions
            .iter()
            .map(|(&va, f)| (va, f.size))
            .collect();
        let added =
            self.close_dispatch_targets(&mut sizes, &range, &discovery.coverage.interior)?;
        for va in added {
            discovery.aliases.insert(va);
            if discovery.add(self, va)?.is_some() {
                let f = &mut discovery.functions[&va];
                f.size = sizes[&va];
                f.end = va + f.size;
            }
        }
        Ok(discovery.functions)
    }

    fn interior_starts(
        &mut self,
        functions: &IndexMap<u32, Function>,
        protected: &HashSet<u32>,
        weak: &AddressSet,
    ) -> Result<HashSet<u32>> {
        let arms: HashSet<_> = functions
            .iter()
            .filter_map(|(&va, f)| {
                (f.entry_kind == EntryKind::Start && !protected.contains(&va)).then_some(va)
            })
            .collect();
        let candidates: HashSet<_> = arms
            .iter()
            .copied()
            .filter(|&va| !weak.contains(va))
            .collect();
        let mut inner = HashSet::new();
        let mut spans = Vec::new();
        for (&va, function) in functions {
            inner.extend(
                function
                    .jump_targets
                    .iter()
                    .copied()
                    .filter(|&t| t != va && arms.contains(&t)),
            );
            if candidates.is_empty() {
                continue;
            }
            spans.clear();
            for block in function.blocks.values() {
                // Replay the original window, silently: this is a walk over
                // the recorded body, not another discovery window.
                self.windows.scan(
                    &self.view,
                    block.start,
                    SCAN_WINDOW,
                    Mode::Detail,
                    false,
                    |address, ins| {
                        if address >= block.end {
                            return false;
                        }
                        let mnemonic = ins.mnemonic();
                        let conditional = is_conditional(mnemonic);
                        let fallthrough = !conditional
                            && !is_return(mnemonic)
                            && !matches!(mnemonic, "jmp" | "call" | "int3");
                        spans.push((address, ins.end(address), fallthrough));
                        if conditional {
                            // py: disasm32.py:1026-1029 -- inspect text, not the operand list.
                            if let Some(t) = text_target(&ins.op_str)
                                .filter(|&t| t != va && candidates.contains(&t))
                            {
                                inner.insert(t);
                            }
                        }
                        ins.end(address) < block.end
                    },
                )?;
            }
            mark_fallthroughs(&mut spans, va, &candidates, &mut inner);
        }
        Ok(inner)
    }

    fn walk_body(
        &mut self,
        start: u32,
        range: &Range<u32>,
        mut observe: impl FnMut(u32, u32) -> bool,
    ) -> Result<bool> {
        let mut pending = vec![start];
        let mut seen = HashSet::new();
        let mut count = 0;
        let view = &self.view;
        let in_reach = |va| va >= start && va < range.end && va - start < 0x10000;
        // py: disasm32.py:1137-1183 -- the 8192-instruction cap is tested
        // between windows, not during the currently yielding window.
        while let Some(mut va) = pending.pop() {
            while count < 8192 && va <= range.end && seen.insert(va) {
                let requested = SCAN_WINDOW.min((range.end - va) as usize);
                let mut advanced = false;
                let mut stopped = false;
                let mut found = false;
                self.windows
                    .scan(view, va, requested, Mode::Probe, true, |address, ins| {
                        advanced = true;
                        count += 1;
                        va = ins.end(address);
                        if !observe(address, va) {
                            found = true;
                            return false;
                        }
                        let mnemonic = trailing_mnemonic(ins);
                        if is_return(mnemonic) || matches!(mnemonic, "iret" | "iretd") {
                            stopped = true;
                            return false;
                        }
                        if mnemonic.starts_with('j') {
                            let op = ins.op_str.trim();
                            let target = text_target(op);
                            if mnemonic == "jmp" && target.is_none() {
                                if let Some(table) = table_address(op) {
                                    pending.extend(
                                        table_entries(view, table, |v| range.contains(&v))
                                            .into_iter()
                                            .filter(|t| in_reach(*t) && !seen.contains(t)),
                                    );
                                }
                            }
                            if let Some(t) = target.filter(|t| in_reach(*t) && !seen.contains(t)) {
                                pending.push(t);
                            }
                            if mnemonic == "jmp" {
                                stopped = true;
                                return false;
                            }
                        }
                        !seen.contains(&va)
                    })?;
                if found {
                    return Ok(true);
                }
                if !advanced || stopped {
                    break;
                }
            }
        }
        Ok(false)
    }

    fn interior_marks(
        &mut self,
        sizes: &Sizes,
        range: &Range<u32>,
        skip: impl Fn(u32) -> bool,
    ) -> Result<Interior> {
        let mut marks = Interior::new(range.clone());
        for (&va, &size) in sizes {
            if size > 0 && !skip(va) {
                self.walk_body(va, range, |start, end| {
                    marks.mark(start, end);
                    true
                })?;
            }
        }
        Ok(marks)
    }

    fn drop_mid_instruction_entries(
        &mut self,
        sizes: &mut Sizes,
        range: &Range<u32>,
        callers: &Callers,
        weak: &AddressSet,
        static_keep: &HashSet<u32>,
    ) -> Result<usize> {
        let mut gone = HashSet::new();
        for _ in 0..4 {
            let mut keep = static_keep.clone();
            keep.extend(callers.iter().filter_map(|(&va, callers)| {
                callers.iter().any(|c| sizes.contains_key(c)).then_some(va)
            }));
            let mut evict = BTreeSet::new();
            // py: disasm32.py:1191-1221 -- weak-body probes happen in set
            // order; surviving bodies walk in dict order; delete sorted.
            let active_weak = weak
                .copy()
                .intersection(&AddressSet::from_dict(sizes.keys().copied()));
            for va in active_weak.iter() {
                if !keep.contains(&va)
                    && sizes[&va] > 0
                    && self.walk_body(va, range, |start, end| {
                        !(start.saturating_add(1)..end)
                            .any(|k| keep.contains(&k) && sizes.contains_key(&k))
                    })?
                {
                    evict.insert(va);
                }
            }
            let first_marks = self.interior_marks(sizes, range, |va| evict.contains(&va))?;
            let first: HashSet<_> = sizes
                .keys()
                .copied()
                .filter(|&va| first_marks.contains(va) && !keep.contains(&va))
                .collect();
            let second_marks = self.interior_marks(sizes, range, |va| {
                evict.contains(&va) || first.contains(&va)
            })?;
            evict.extend(first.into_iter().filter(|&va| second_marks.contains(va)));
            if evict.is_empty() {
                break;
            }
            sizes.retain(|va, _| !evict.contains(va));
            println!(
                "[*] Dropped {} entries that are not instruction boundaries",
                evict.len()
            );
            gone.extend(evict);
        }
        if !gone.is_empty() {
            let mut starts: Vec<_> = sizes.keys().copied().collect();
            starts.sort_unstable();
            for (&va, size) in sizes {
                if gone.contains(&va.saturating_add(*size)) {
                    *size = next_start(&starts, va, range.end).saturating_sub(va);
                }
            }
        }
        Ok(gone.len())
    }

    fn close_dispatch_targets(
        &mut self,
        sizes: &mut Sizes,
        range: &Range<u32>,
        inside: &Interior,
    ) -> Result<BTreeSet<u32>> {
        let mut added = BTreeSet::new();
        let view = &self.view;
        for _ in 0..3 {
            let mut wanted = BTreeSet::new();
            for (&va, &size) in sizes.iter() {
                if size == 0 {
                    continue;
                }
                let extent = va..va + size;
                self.windows
                    .scan(view, va, size as usize, Mode::Detail, true, |_, ins| {
                        let mnemonic = trailing_mnemonic(ins);
                        if !matches!(mnemonic, "jmp" | "call") && !is_conditional(mnemonic) {
                            return true;
                        }
                        let mut add = |t| {
                            if range.contains(&t)
                                && !extent.contains(&t)
                                && !sizes.contains_key(&t)
                                && !inside.contains(t)
                            {
                                wanted.insert(t);
                            }
                        };
                        if ins.mnemonic() == "jmp" {
                            if let Some(table) = table_address(&ins.op_str) {
                                for target in table_entries(view, table, |v| range.contains(&v)) {
                                    add(target);
                                }
                            }
                        }
                        for op in &ins.operands {
                            if let OperandKind::Immediate(target) = op.kind {
                                add(target as u32);
                            }
                        }
                        true
                    })?;
            }
            if wanted.is_empty() {
                break;
            }
            let mut starts: Vec<_> = sizes.keys().copied().collect();
            starts.sort_unstable();
            // py: disasm32.py:1316-1321 -- the next-start snapshot predates
            // the entire round, and insertions follow sorted target order.
            for &va in &wanted {
                sizes.insert(va, next_start(&starts, va, range.end) - va);
            }
            println!(
                "[*] Added {} branch targets that had no dispatchable body",
                wanted.len()
            );
            added.extend(wanted);
        }
        Ok(added)
    }
}

pub(super) fn branch_targets(view: &FileView<'_>, text: &[u8], start: u32) -> HashSet<u32> {
    let mut targets = HashSet::new();
    let mut offset = 0;
    // py: disasm32.py:621-630 -- exclude the last valid five-byte start.
    while offset < text.len().saturating_sub(5) {
        if matches!(text[offset], 0xe8 | 0xe9) {
            let target = start
                .wrapping_add(offset as u32 + 5)
                .wrapping_add(le_dword(&text[offset + 1..offset + 5]));
            if is_code(view, target) {
                targets.insert(target);
            }
            offset += 5;
        } else {
            offset += 1;
        }
    }
    targets
}

pub(super) fn prologue_starts(text: &[u8], start: u32) -> HashSet<u32> {
    // py: disasm32.py:75-79 -- advance one byte, and rewind the hot-patch prefix.
    text.windows(3)
        .enumerate()
        .filter(|(_, bytes)| *bytes == b"\x55\x8b\xec")
        .map(|(i, _)| {
            start
                + if i >= 2 && &text[i - 2..i] == b"\x8b\xff" {
                    i - 2
                } else {
                    i
                } as u32
        })
        .collect()
}

pub(super) fn eh_entries(view: &FileView<'_>, range: &Range<u32>) -> HashSet<u32> {
    let text = view
        .read_bytes(range.start, range.len())
        .unwrap_or_default();
    let dword = |va: u64| {
        u32::try_from(va)
            .ok()
            .and_then(|va| view.read_bytes(va, 4))
            .filter(|data| data.len() == 4)
            .map_or(0, le_dword)
    };
    let mut entries = HashSet::new();
    let mut offset = 0;
    while offset + 6 <= text.len() {
        if text[offset] != 0xb8 || text[offset + 5] != 0xe9 {
            offset += 1;
            continue;
        }
        let fi = u64::from(le_dword(&text[offset + 1..offset + 5]));
        let stub = range.start + offset as u32;
        // py: disasm32.py:971-974 -- consume the whole match even with bad magic.
        offset += 6;
        if !matches!(dword(fi), 0x19930520..=0x19930522) {
            continue;
        }
        entries.insert(stub);
        let unwind = u64::from(dword(fi + 8));
        let tries = u64::from(dword(fi + 16));
        let actions = (0..u64::from(dword(fi + 4).min(4096))).map(|k| dword(unwind + 8 * k + 4));
        entries.extend(actions.filter(|va| range.contains(va)));
        for t in 0..u64::from(dword(fi + 12).min(256)) {
            let catches = u64::from(dword(tries + 20 * t + 16));
            let handlers = (0..u64::from(dword(tries + 20 * t + 12).min(64)))
                .map(|c| dword(catches + 16 * c + 12));
            entries.extend(handlers.filter(|va| range.contains(va)));
        }
    }
    entries
}

fn mark_fallthroughs(
    spans: &mut [(u32, u32, bool)],
    va: u32,
    candidates: &HashSet<u32>,
    inner: &mut HashSet<u32>,
) {
    // py: disasm32.py:1020-1024 -- stable sort, including overlapping blocks.
    spans.sort_by_key(|&(start, _, _)| start);
    for pair in spans.windows(2) {
        let (_, end, falls) = pair[0];
        let (next, _, _) = pair[1];
        if falls && end == next && next != va && candidates.contains(&next) {
            inner.insert(next);
        }
    }
}

fn trailing_mnemonic(ins: &Record) -> &str {
    // py: disasm32.py:1158,1293 -- e.g. "rep ret" ends a probe body.
    ins.mnemonic()
        .split_ascii_whitespace()
        .next_back()
        .unwrap_or("")
}

fn text_target(text: &str) -> Option<u32> {
    u32::from_str_radix(text.strip_prefix("0x")?, 16).ok()
}

fn table_address(text: &str) -> Option<u32> {
    // py: disasm32.py:217 -- unlike the detail CFG test, the probe and
    // dispatch passes require an absolute table expression.
    static TABLE_JMP: LazyLock<Regex> = LazyLock::new(|| {
        Regex::new(r"dword ptr \[\w+\*4 \+ (0x[0-9a-f]+)\]\z").expect("fixed table pattern")
    });
    text_target(TABLE_JMP.captures(text)?.get(1)?.as_str())
}

fn next_start(starts: &[u32], va: u32, end: u32) -> u32 {
    starts
        .get(starts.partition_point(|&start| start <= va))
        .copied()
        .unwrap_or(end)
}

pub(super) fn clamp_extents(functions: &mut IndexMap<u32, Function>, end: u32) -> usize {
    let mut starts: Vec<_> = functions
        .iter()
        .filter_map(|(&va, f)| (f.entry_kind == EntryKind::Start).then_some(va))
        .collect();
    starts.sort_unstable();
    let mut moved = 0;
    // py: disasm32.py:1362-1381 -- alias entries are clamped but do not
    // impose clamp limits, and the original block ranges are retained.
    for (&va, f) in functions {
        let size = next_start(&starts, va, end).saturating_sub(va);
        if f.size > size {
            f.size = size;
            f.end = va + size;
            moved += 1;
        }
    }
    moved
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::disasm::tests::section;

    fn prune(
        blob: &[u8],
        entries: &[(u32, u32)],
        keep: &[u32],
        weak: &[u32],
        callers: Callers,
    ) -> (usize, Sizes) {
        let range = 0x1000..0x1000 + blob.len() as u32;
        let sections = [section(0x1000, 0, blob.len(), true)];
        let mut d = Disassembler::new(FileView::new(blob, 0, &sections), None).unwrap();
        let mut sizes: Sizes = entries.iter().copied().collect();
        let mut weak_set = AddressSet::new();
        for &va in weak {
            weak_set.insert(va);
        }
        let count = d
            .drop_mid_instruction_entries(
                &mut sizes,
                &range,
                &callers,
                &weak_set,
                &keep.iter().copied().collect(),
            )
            .unwrap();
        (count, sizes)
    }

    #[test]
    fn drops_only_unprotected_mid_instruction_entries() {
        // py: disasm32.py:1527-1583
        let blob = b"\xd9\x05\x48\x08\x8e\x00\xd9\x1d\xc4\x35\x95\x00\xc3";
        let pair = [(0x1000, 13), (0x1002, 11)];
        let check = |entries: &[_], keep: &[_], weak: &[_], callers, expected: &[u32]| {
            let (count, sizes) = prune(blob, entries, keep, weak, callers);
            assert_eq!(count, entries.len() - expected.len());
            assert_eq!(sizes.keys().copied().collect::<Vec<_>>(), expected);
        };
        check(&pair, &[], &[], Callers::new(), &[0x1000]);
        check(&pair, &[0x1002], &[], Callers::new(), &[0x1000, 0x1002]);
        check(
            &[(0x1000, 13), (0x1002, 11), (0x1008, 5)],
            &[],
            &[],
            Callers::from([(0x1002, vec![0x1008])]),
            &[0x1000],
        );
        check(
            &pair,
            &[],
            &[],
            Callers::from([(0x1002, vec![0x1000])]),
            &[0x1000, 0x1002],
        );
        check(&pair, &[0x1002], &[0x1000], Callers::new(), &[0x1002]);
        check(&pair, &[], &[0x1000], Callers::new(), &[0x1000]);
        check(
            &[(0x1000, 13), (0x1006, 7)],
            &[],
            &[],
            Callers::new(),
            &[0x1000, 0x1006],
        );
        let (count, reopened) = prune(blob, &[(0x1000, 2), (0x1002, 11)], &[], &[], Callers::new());
        assert_eq!(count, 1);
        assert_eq!(reopened, Sizes::from([(0x1000, 13)]));
    }

    fn switch_blob() -> Vec<u8> {
        let mut blob = b"\xff\x24\x85\x10\x10\x00\x00".to_vec();
        blob.extend([0xcc; 9]);
        blob.extend(b"\x18\x10\x00\x00\x18\x10\x00\x00\xc7\x45\xe8\xff\xff\xff\xff\xc3");
        blob
    }

    #[test]
    fn interior_walk_takes_branches_but_dropped_bodies_do_not_mark() {
        // py: disasm32.py:1595-1609,1661-1670,1694-1706
        let early = b"\x85\xc0\x75\x02\xc3\x90\xd9\x05\x48\x08\x8e\x00\xc3";
        let (count, sizes) = prune(
            early,
            &[(0x1000, 13), (0x1009, 4)],
            &[],
            &[],
            Callers::new(),
        );
        assert_eq!(count, 1);
        assert_eq!(sizes.keys().copied().collect::<Vec<_>>(), [0x1000]);

        let thunks = b"\xe9\x00\x00\x81\xc1\xe9\x00\x00\x00\x00\xc3";
        let (_, sizes) = prune(
            thunks,
            &[(0x1000, 5), (0x1003, 6), (0x1005, 5)],
            &[],
            &[],
            Callers::new(),
        );
        assert_eq!(sizes.keys().copied().collect::<Vec<_>>(), [0x1000, 0x1005]);

        let (count, sizes) = prune(
            &switch_blob(),
            &[(0x1000, 30), (0x101e, 2)],
            &[],
            &[],
            Callers::new(),
        );
        assert_eq!(count, 1);
        assert_eq!(sizes.keys().copied().collect::<Vec<_>>(), [0x1000]);
    }

    fn close(blob: &[u8], sizes: &mut Sizes, mark: Option<u32>) -> BTreeSet<u32> {
        let range = 0x1000..0x1000 + blob.len() as u32;
        let sections = [section(0x1000, 0, blob.len(), true)];
        let mut d = Disassembler::new(FileView::new(blob, 0, &sections), None).unwrap();
        let mut inside = Interior::new(range.clone());
        if let Some(va) = mark {
            inside.mark(va - 1, va + 1);
        }
        d.close_dispatch_targets(sizes, &range, &inside).unwrap()
    }

    #[test]
    fn dispatch_closure_fills_external_branches_and_switch_arms() {
        // py: disasm32.py:1613-1629,1708-1721
        let blob = b"\x74\x02\x33\xc0\xc3\x8b\x45\x18\xc3";
        let mut sizes = Sizes::from([(0x1000, 4), (0x1005, 4)]);
        assert_eq!(close(blob, &mut sizes, None), BTreeSet::from([0x1004]));
        assert_eq!(sizes[&0x1004], 1);
        assert!(close(blob, &mut Sizes::from([(0x1000, 9)]), None).is_empty());
        let switch = switch_blob();
        assert_eq!(
            close(&switch, &mut Sizes::from([(0x1000, 7)]), None),
            BTreeSet::from([0x1018])
        );
        assert!(close(&switch, &mut Sizes::from([(0x1000, 7)]), Some(0x1018)).is_empty());
    }

    #[test]
    fn alias_evidence_distinguishes_fallthrough_calls_jumps_and_weak_switch_arms() {
        // py: disasm32.py:1631-1656 -- synthetic equivalent of the demo CFG.
        let mut blob = vec![0xcc; 0x40];
        blob[..0x11].copy_from_slice(
            b"\x64\xa1\x00\x00\x00\x00\x55\x77\x07\xe8\x22\x00\x00\x00\xeb\x10\xc3",
        );
        blob[0x20] = 0xc3;
        blob[0x30] = 0xc3;
        let sections = [section(0x1000, 0, blob.len(), true)];
        let mut d = Disassembler::new(FileView::new(&blob, 0, &sections), None).unwrap();
        let mut fns = IndexMap::new();
        for va in [0x1000, 0x1006, 0x1010, 0x1020, 0x100e] {
            fns.insert(va, d.disassemble_function(va).unwrap().unwrap());
        }
        let none = HashSet::new();
        let protected = HashSet::from([0x1006]);
        let both = HashSet::from([0x1006, 0x1010]);
        let label = HashSet::from([0x1010]);
        let mut weak = AddressSet::new();
        assert_eq!(d.interior_starts(&fns, &none, &weak).unwrap(), both);
        assert_eq!(d.interior_starts(&fns, &protected, &weak).unwrap(), label);
        weak.insert(0x1006);
        assert_eq!(d.interior_starts(&fns, &none, &weak).unwrap(), label);
        fns[&0x1000].jump_targets.insert(0x1006);
        assert_eq!(d.interior_starts(&fns, &none, &weak).unwrap(), both);
        assert_eq!(d.interior_starts(&fns, &protected, &weak).unwrap(), label);
    }

    #[test]
    fn owner_array_and_interior_are_independent() {
        let mut coverage = Coverage::new(0x1000..0x1100);
        coverage.claim(0x1001, 0x1006, 0x1000);
        coverage.claim(0x1001, 0x1002, 0x1001);
        coverage.claim(0x1002, 0x1003, 0x1002);
        coverage.claim(0x1100, 0x1102, 0x1000);
        assert_eq!(coverage.owner(0x1001), Some(0x1000));
        assert_eq!(coverage.owner(0x1002), Some(0x1002));
        assert!(coverage.interior.contains(0x1002));
        assert!(!coverage.interior.contains(0x1006));
        assert_eq!(coverage.owner(0x1100), Some(0x1000));

        coverage.claim(0x103e, 0x1044, 0x1000);
        assert!(!coverage.interior.contains(0x103e));
        assert!((0x103f..0x1044).all(|va| coverage.interior.contains(va)));
        assert!(!coverage.interior.contains(0x1044));
    }

    #[test]
    fn interior_probe_stops_at_prefixed_ret() {
        let blob = b"\xf3\xc3\x90\xc3";
        let sections = [section(0x1000, 0, blob.len(), true)];
        let mut d = Disassembler::new(FileView::new(blob, 0, &sections), None).unwrap();
        let mut visited = Vec::new();
        d.walk_body(0x1000, &(0x1000..0x1004), |start, end| {
            visited.push((start, end));
            true
        })
        .unwrap();
        assert_eq!(visited, [(0x1000, 0x1002)]);
    }
}
