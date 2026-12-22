use std::collections::{HashMap, HashSet};
use std::io::Write;
use std::rc::Rc;

use crate::cs::{Decode, Decoder, Instruction, Mode, Operand, OperandKind};
use crate::pe::FileView;
use crate::pyjson::{self, Style};
use crate::Result;

use super::WindowTrace;

const MAX_INSTRUCTION: usize = 15;

pub(super) struct Record {
    size: u8,
    mnemonic: Rc<str>,
    pub(super) op_str: Box<str>,
    pub(super) operands: Box<[Operand]>,
}

impl Record {
    pub(super) fn end(&self, address: u32) -> u32 {
        address.saturating_add(u32::from(self.size))
    }

    pub(super) fn mnemonic(&self) -> &str {
        &self.mnemonic
    }

    pub(super) fn first_operand(&self) -> Option<OperandKind> {
        self.operands.first().map(|operand| operand.kind)
    }

    pub(super) fn target(&self) -> Option<u32> {
        match self.first_operand()? {
            OperandKind::Immediate(target) => Some(target as u32),
            _ => None,
        }
    }

    fn pack(instruction: Instruction, names: &mut HashSet<Rc<str>>) -> Self {
        let mnemonic = if let Some(name) = names.get(instruction.mnemonic.as_str()) {
            Rc::clone(name)
        } else {
            let name: Rc<str> = Rc::from(instruction.mnemonic);
            names.insert(Rc::clone(&name));
            name
        };
        Self {
            size: instruction.size,
            mnemonic,
            op_str: instruction.op_str.into_boxed_str(),
            operands: instruction.operands.into_boxed_slice(),
        }
    }
}

struct ModeCache {
    decoder: Decoder,
    records: HashMap<u32, Option<Record>>,
}

impl ModeCache {
    fn new(mode: Mode) -> Result<Self> {
        Ok(Self {
            decoder: Decoder::new(mode)?,
            records: HashMap::new(),
        })
    }

    fn instruction<'a>(
        &'a mut self,
        names: &mut HashSet<Rc<str>>,
        bytes: &[u8],
        va: u32,
        in_section: bool,
        scratch: &'a mut Option<Record>,
    ) -> Result<Option<&'a Record>> {
        // py: dll_catalog.py:106-133 -- cache only an in-section window.
        // A short suffix may reuse a complete entry, but may not populate
        // the cache (a stop there says nothing about a longer window).
        if in_section {
            match self.records.entry(va) {
                std::collections::hash_map::Entry::Occupied(entry) => {
                    let cached = entry.into_mut();
                    if bytes.len() >= MAX_INSTRUCTION
                        || cached
                            .as_ref()
                            .is_some_and(|record| usize::from(record.size) <= bytes.len())
                    {
                        return Ok(cached.as_ref());
                    }
                }
                std::collections::hash_map::Entry::Vacant(entry)
                    if bytes.len() >= MAX_INSTRUCTION =>
                {
                    let record = decode(&mut self.decoder, names, &bytes[..MAX_INSTRUCTION], va)?;
                    return Ok(entry.insert(record).as_ref());
                }
                _ => {}
            }
        }
        *scratch = decode(&mut self.decoder, names, bytes, va)?;
        Ok(scratch.as_ref())
    }
}

fn decode(
    decoder: &mut Decoder,
    names: &mut HashSet<Rc<str>>,
    bytes: &[u8],
    va: u32,
) -> Result<Option<Record>> {
    Ok(match decoder.decode_one(bytes, va)? {
        Decode::Instruction(instruction) => Some(Record::pack(instruction, names)),
        Decode::Stop(_) => None,
    })
}

pub(super) struct DecoderWindows<'a> {
    detail: ModeCache,
    probe: ModeCache,
    names: HashSet<Rc<str>>,
    trace: Option<&'a mut dyn Write>,
    sizes: Vec<u8>,
    overlapping_sections: bool,
}

impl<'a> DecoderWindows<'a> {
    pub(super) fn new(view: &FileView<'_>, trace: Option<&'a mut dyn Write>) -> Result<Self> {
        let mut ranges: Vec<_> = view
            .sections()
            .iter()
            .filter(|s| s.is_code() && &s.name != b".bind\0\0\0" && s.raw_size > 0)
            .map(|s| {
                (
                    u64::from(s.virtual_address),
                    u64::from(s.virtual_address) + u64::from(s.raw_size),
                )
            })
            .collect();
        ranges.sort_unstable();
        let overlapping_sections = ranges.windows(2).any(|w| w[0].1 > w[1].0);
        Ok(Self {
            detail: ModeCache::new(Mode::Detail)?,
            probe: ModeCache::new(Mode::Probe)?,
            names: HashSet::new(),
            trace,
            sizes: Vec::new(),
            overlapping_sections,
        })
    }

    /// Translate the start exactly once, then decode the contiguous slice
    /// until Capstone stops or the callback returns false.
    pub(super) fn scan(
        &mut self,
        view: &FileView<'_>,
        va: u32,
        requested: usize,
        mode: Mode,
        traced: bool,
        mut consume: impl FnMut(u32, &Record) -> bool,
    ) -> Result<bool> {
        // py: disasm32.py:397-408,427-431
        let available = view.read_bytes(va, requested);
        let bytes = available.unwrap_or_default();
        let in_section = !self.overlapping_sections
            && bytes.len() == requested
            && view
                .code_section_bounds(va)
                .is_some_and(|range| requested <= (range.end - va) as usize);
        let state = match mode {
            Mode::Detail => &mut self.detail,
            Mode::Probe => &mut self.probe,
        };
        let traced = traced && self.trace.is_some();
        let mut off = 0;
        let mut exhausted = true;
        let mut scratch = None;
        while off < bytes.len() {
            let address = va
                .checked_add(u32::try_from(off)?)
                .ok_or("decode outside PE32 address space")?;
            let Some(ins) = state.instruction(
                &mut self.names,
                &bytes[off..],
                address,
                in_section,
                &mut scratch,
            )?
            else {
                break;
            };
            if traced {
                self.sizes.push(ins.size);
            }
            off += usize::from(ins.size);
            if !consume(address, ins) {
                exhausted = false;
                break;
            }
        }
        if let Some(trace) = self.trace.as_mut().filter(|_| traced) {
            let row = WindowTrace {
                va,
                requested,
                available: available.map(<[u8]>::len),
                mode,
                sizes: std::mem::take(&mut self.sizes),
            };
            pyjson::to_writer(&mut **trace, &row, Style::Default)?;
            trace.write_all(b"\n")?;
            self.sizes = row.sizes;
            self.sizes.clear();
        }
        Ok(exhausted)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::disasm::tests::section;

    #[test]
    fn traces_cached_stops_and_cross_section_reads_in_window_order() {
        let mut raw = vec![0x90; 32];
        raw[..5].copy_from_slice(b"\xe8\x02\x00\x00\x00");
        raw[15..17].copy_from_slice(b"\xeb\x00");
        raw[17] = 0xc0;
        let sections = [section(0x1000, 0, 16, true), section(0x3000, 16, 16, false)];
        let view = FileView::new(&raw, 0, &sections);
        let mut trace = Vec::new();
        let mut windows = DecoderWindows::new(&view, Some(&mut trace)).unwrap();
        let one = |_: u32, _: &Record| false;
        // A short stop must not leave a negative entry in the cache.
        assert!(windows
            .scan(&view, 0x1000, 4, Mode::Detail, true, one)
            .unwrap());
        assert!(windows.detail.records.is_empty());
        assert!(!windows
            .scan(&view, 0x1000, 15, Mode::Detail, true, one)
            .unwrap());
        assert!(windows.detail.records.contains_key(&0x1000));
        assert!(windows
            .scan(&view, 0x1000, 4, Mode::Detail, true, one)
            .unwrap());
        assert!(!windows
            .scan(&view, 0x1000, 5, Mode::Detail, true, |va, ins| {
                assert_eq!(ins.target(), Some(va + 7));
                false
            })
            .unwrap());
        assert!(!windows
            .scan(&view, 0x1000, 15, Mode::Probe, true, |_, ins| {
                assert!(ins.operands.is_empty());
                false
            })
            .unwrap());
        assert!(windows.probe.records.contains_key(&0x1000));
        assert!(!windows
            .scan(&view, 0x100f, 16, Mode::Detail, true, one)
            .unwrap());
        assert!(!windows.detail.records.contains_key(&0x100f));
        assert!(!windows
            .scan(&view, 0x3000, 16, Mode::Detail, true, one)
            .unwrap());
        assert!(!windows.detail.records.contains_key(&0x3000));
        assert!(windows
            .scan(&view, 0x2000, 16, Mode::Detail, true, one)
            .unwrap());
        drop(windows);
        assert_eq!(
            String::from_utf8(trace).unwrap(),
            concat!(
                "{\"va\": 4096, \"requested\": 4, \"available\": 4, \"mode\": \"detail\", \"sizes\": []}\n",
                "{\"va\": 4096, \"requested\": 15, \"available\": 15, \"mode\": \"detail\", \"sizes\": [5]}\n",
                "{\"va\": 4096, \"requested\": 4, \"available\": 4, \"mode\": \"detail\", \"sizes\": []}\n",
                "{\"va\": 4096, \"requested\": 5, \"available\": 5, \"mode\": \"detail\", \"sizes\": [5]}\n",
                "{\"va\": 4096, \"requested\": 15, \"available\": 15, \"mode\": \"probe\", \"sizes\": [5]}\n",
                "{\"va\": 4111, \"requested\": 16, \"available\": 16, \"mode\": \"detail\", \"sizes\": [2]}\n",
                "{\"va\": 12288, \"requested\": 16, \"available\": 16, \"mode\": \"detail\", \"sizes\": [2]}\n",
                "{\"va\": 8192, \"requested\": 16, \"available\": null, \"mode\": \"detail\", \"sizes\": []}\n",
            )
        );
    }
}
