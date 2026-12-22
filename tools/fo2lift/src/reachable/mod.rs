//! Owner: R5 (reachable catalog filter).

use std::collections::{BTreeMap, HashMap, HashSet};
use std::ffi::OsString;
use std::ops::Range;
use std::path::Path;

use serde::Deserialize;
use serde_json::Value;

use crate::catalog::CatalogFunction;
use crate::cli::{self, CommandResult};
use crate::pe::Image;
use crate::prepare::{dword, executable_ranges, looks_like_function};
use crate::pyjson::Style;
use crate::{seeds, Result};

struct Edges<'a> {
    base: u32,
    image: &'a [u8],
    executable: Vec<Range<u32>>,
    relocs: Vec<u32>,
    data_relocs: HashSet<u32>,
    cases: BTreeMap<u32, HashSet<u32>>,
}

impl Edges<'_> {
    fn in_code(&self, va: u32) -> bool {
        self.executable.iter().any(|r| r.contains(&va))
    }

    fn word(&self, va: u32) -> u32 {
        dword(self.image, i64::from(va) - i64::from(self.base))
    }

    fn looks_like_entry(&self, va: u32) -> bool {
        looks_like_function(self.image, i64::from(va) - i64::from(self.base), true)
    }

    fn pointer_targets(
        &self,
        value: u32,
        catalog: &HashMap<u32, &CatalogFunction>,
        targets: &mut HashSet<u32>,
    ) {
        let mut add = |t| {
            if catalog.contains_key(&t) && self.looks_like_entry(t) {
                targets.insert(t);
            }
        };
        // py: reachable_filter.py:80-94 -- a text pointer is exact; a
        // data pointer can start a consecutive run of relocated slots.
        if self.in_code(value) {
            add(value);
        } else {
            let mut slot = value;
            while self.data_relocs.contains(&slot) {
                add(self.word(slot));
                let Some(next) = slot.checked_add(4) else {
                    break;
                };
                slot = next;
            }
        }
    }

    fn reachable(&self, functions: &[CatalogFunction], roots: HashSet<u32>) -> HashSet<u32> {
        let by_addr: HashMap<_, _> = functions.iter().map(|f| (f.address, f)).collect();
        let mut pages: HashMap<u32, Vec<(u32, u32, u32)>> = HashMap::new();
        for f in functions {
            for &(start, end, _, _) in &f.blocks {
                if end > start {
                    for page in (start >> 12)..=((end - 1) >> 12) {
                        pages.entry(page).or_default().push((start, end, f.address));
                    }
                }
            }
        }
        let mut kept = HashSet::new();
        let mut holders = HashMap::new();
        let mut todo: Vec<_> = roots
            .into_iter()
            .filter(|r| by_addr.contains_key(r))
            .collect();
        // py: reachable_filter.py:106-132 -- only an exact entry wins over
        // the page-indexed owners, and a branch to our own block is ignored.
        while let Some(va) = todo.pop() {
            if !kept.insert(va) {
                continue;
            }
            let f = by_addr[&va];
            let own: HashSet<_> = f.blocks.iter().map(|block| block.0).collect();
            let mut next: HashSet<_> = f.calls_to.iter().chain(&f.jump_targets).copied().collect();
            for (start, end, successors, _) in &f.blocks {
                next.extend(successors);
                let i = self.relocs.partition_point(|r| r < start);
                for &slot in self.relocs[i..].iter().take_while(|r| *r < end) {
                    self.pointer_targets(self.word(slot), &by_addr, &mut next);
                }
                if start < end {
                    for (_, cases) in self.cases.range(*start..*end) {
                        next.extend(cases);
                    }
                }
            }
            for target in next
                .into_iter()
                .filter(|t| !own.contains(t) && !kept.contains(t))
            {
                if by_addr.contains_key(&target) {
                    todo.push(target);
                } else {
                    let owners = holders.entry(target).or_insert_with(|| {
                        pages
                            .get(&(target >> 12))
                            .into_iter()
                            .flatten()
                            .filter_map(|&(start, end, owner)| {
                                (start <= target && target < end).then_some(owner)
                            })
                            .collect::<HashSet<_>>()
                    });
                    todo.extend(owners.iter().copied());
                }
            }
        }
        kept
    }
}

fn cases(catalog: &Path) -> Result<BTreeMap<u32, HashSet<u32>>> {
    let path = catalog.with_file_name("jumptable_seeds.json");
    let mut cases = BTreeMap::<_, HashSet<_>>::new();
    if path.try_exists()? {
        for seed in seeds::read::<Vec<Value>>(&path)? {
            let (_, site) = seed["source"]
                .as_str()
                .and_then(|source| source.rsplit_once(" via "))
                .ok_or("jump-table seed is missing its dispatch site")?;
            cases
                .entry(u32::from_str_radix(site, 16)?)
                .or_default()
                .insert(seeds::address(&seed)?);
        }
    }
    Ok(cases)
}

fn filter(exe: &Path, module: &Path, catalog: &Path, output: &Path) -> Result<()> {
    let image = Image::open(module)?;
    let meta = image.metadata();
    let base = meta.image_base;
    let mapped = image.mapped_view()?;
    let name = module
        .file_name()
        .and_then(std::ffi::OsStr::to_str)
        .ok_or("module filename must be UTF-8")?
        .rsplit('\\')
        .next()
        .unwrap_or("")
        .to_lowercase();
    let at_base = |rva| {
        base.checked_add(rva)
            .ok_or("address outside PE32 address space")
    };
    let mut relocs = meta
        .relocations
        .iter()
        .flat_map(|b| &b.entries)
        .filter(|r| r.kind == 3)
        .map(|r| at_base(r.rva))
        .collect::<std::result::Result<Vec<_>, _>>()?;
    relocs.sort_unstable();
    let mut edges = Edges {
        base,
        image: mapped.bytes(),
        executable: executable_ranges(meta)?,
        relocs,
        data_relocs: HashSet::new(),
        cases: cases(catalog)?,
    };
    edges.data_relocs = edges
        .relocs
        .iter()
        .copied()
        .filter(|&va| !edges.in_code(va))
        .collect();

    let exe = Image::open(exe)?;
    let mut names = HashSet::new();
    let mut ordinals = HashSet::new();
    for import in &exe.metadata().imports {
        if std::str::from_utf8(&import.dll)?.to_lowercase() != name {
            continue;
        }
        if let Some(symbol) = import.name.as_deref().filter(|name| !name.is_empty()) {
            names.insert(std::str::from_utf8(symbol)?);
        } else if let Some(ordinal) = import.ordinal {
            ordinals.insert(u32::from(ordinal));
        }
    }
    let mut roots = HashSet::from([at_base(meta.entry_point_rva)?]);
    for export in &meta.exports {
        let by_name = match export.name.as_deref().filter(|name| !name.is_empty()) {
            Some(symbol) => names.contains(std::str::from_utf8(symbol)?),
            None => false,
        };
        if by_name || ordinals.contains(&export.ordinal) {
            roots.insert(at_base(export.rva)?);
        }
    }
    let mut doc: Value = seeds::read(catalog)?;
    let raw = doc["functions"]
        .as_array_mut()
        .ok_or("catalog has no functions array")?;
    let mut entries = std::mem::take(raw)
        .into_iter()
        .map(|value| Ok((CatalogFunction::deserialize(&value)?, value)))
        .collect::<Result<Vec<_>>>()?;
    entries.sort_by_key(|(f, _)| f.address);
    let (functions, values): (Vec<_>, Vec<_>) = entries.into_iter().unzip();
    let addresses: HashSet<_> = functions.iter().map(|f| f.address).collect();
    // py: reachable_filter.py:72-77 -- text relocations also name roots.
    roots.extend(
        edges
            .relocs
            .iter()
            .map(|&r| edges.word(r))
            .filter(|&t| addresses.contains(&t) && edges.looks_like_entry(t)),
    );
    println!(
        "[*] {} imports from {name}, {} roots",
        names.len() + ordinals.len(),
        roots.len()
    );
    let kept = edges.reachable(&functions, roots);
    let mut size = 0u64;
    for (f, value) in functions.iter().zip(values) {
        if kept.contains(&f.address) {
            size += u64::from(f.size);
            raw.push(value);
        }
    }
    // py: reachable_filter.py:134-137 -- emit the original objects, sorted
    // by address, preserving unknown fields and key order.
    seeds::write(output, &doc, Style::Default)?;
    let size = size.to_string();
    let comma_size = size
        .char_indices()
        .fold(String::new(), |mut output, (i, digit)| {
            if i > 0 && (size.len() - i).is_multiple_of(3) {
                output.push(',');
            }
            output.push(digit);
            output
        });
    println!(
        "[*] kept {} of {} functions ({comma_size} bytes of code) -> {}",
        kept.len(),
        functions.len(),
        output.display()
    );
    Ok(())
}

pub fn run(args: &[OsString]) -> CommandResult {
    cli::positionals(
        args,
        4,
        4,
        "usage: fo2lift reachable-filter <exe> <analysis.dll> <catalog.json> <out.json>",
    )?;
    filter(
        cli::path(&args[0]),
        cli::path(&args[1]),
        cli::path(&args[2]),
        cli::path(&args[3]),
    )?;
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::disasm::EntryKind;

    #[test]
    fn closure_follows_tables_case_sites_and_holders_but_not_own_blocks() {
        let entry = |address, blocks| CatalogFunction {
            address,
            end: address + 4,
            size: 4,
            entry_kind: EntryKind::Start,
            is_thunk: false,
            jump_targets: Vec::new(),
            calls_to: Vec::new(),
            blocks,
        };
        let functions = [
            entry(
                0x1010,
                vec![
                    (0x1010, 0x1018, vec![0x1016, 0x1045], 0),
                    (0x1016, 0x1017, vec![], 1),
                ],
            ),
            entry(0x1016, vec![]),
            entry(0x1030, vec![]),
            entry(0x1040, vec![(0x1040, 0x104a, vec![], 1)]),
            entry(0x1050, vec![]),
            entry(0x1060, vec![]),
            entry(0x1070, vec![]),
        ];
        let mut raw = vec![0u8; 0x100];
        raw[0x10..0x14].copy_from_slice(&0x10c0u32.to_le_bytes());
        raw[0xc0..0xc4].copy_from_slice(&0x1050u32.to_le_bytes());
        raw[0xc4..0xc8].copy_from_slice(&0x1060u32.to_le_bytes());
        raw[0xc8..0xcc].copy_from_slice(&0x1070u32.to_le_bytes());
        raw[0x4f] = 0xcc;
        raw[0x5f] = 0x90;
        raw[0x6f] = 0x90;
        let edges = Edges {
            base: 0x1000,
            image: &raw,
            executable: std::iter::once(0x1010..0x1080).collect(),
            relocs: vec![0x1010, 0x10c0, 0x10c4, 0x10c8],
            data_relocs: HashSet::from([0x10c0, 0x10c4]),
            cases: BTreeMap::from([(0x1014, HashSet::from([0x1030]))]),
        };
        assert_eq!(
            edges.reachable(&functions, HashSet::from([0x1010])),
            HashSet::from([0x1010, 0x1030, 0x1040, 0x1050, 0x1060]),
        );
    }
}
