//! Owner: R1b (PE32 parsing, views and relocation).
//!
//! The parser reads what pefile 2024.8.26 and pcrecomp read for the lifter and nothing else.
//! Anything outside the proven feature set (see `NOTES-R1b.md`) is refused with a plain message
//! ([`Unsupported`]) instead of being half-read the way pefile does after a warning.

use std::collections::BTreeMap;
use std::fmt;
use std::ops::Range;
use std::path::Path;

use crate::Result;

mod ordlookup;
mod parse;
mod relocate;

pub use relocate::relocate_write_reopen;

/// The refusal for a PE outside the proven feature set.
#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Unsupported(pub String);

impl fmt::Display for Unsupported {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "unsupported PE: {}", self.0)
    }
}

impl std::error::Error for Unsupported {}

pub(crate) fn refuse<T>(message: impl Into<String>) -> Result<T> {
    Err(Box::new(Unsupported(message.into())))
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Section {
    pub name: [u8; 8],
    pub virtual_address: u32,
    pub virtual_size: u32,
    pub raw_offset: u32,
    pub raw_size: u32,
    pub characteristics: u32,
}

impl Section {
    /// IMAGE_SCN_CNT_CODE | IMAGE_SCN_MEM_EXECUTE.
    pub fn is_code(&self) -> bool {
        // py: external/pcrecomp/tools/pe/pe_analyze.py:45 Section.is_code
        self.characteristics & 0x2000_0020 != 0
    }

    /// `max(virtual_size, raw_size)`.
    pub fn effective_size(&self) -> u32 {
        // py: external/pcrecomp/tools/pe/pe_analyze.py:74 Section.effective_size
        self.virtual_size.max(self.raw_size)
    }

    /// The name without trailing NULs, as pcrecomp's `Name.rstrip(b"\0")`.
    pub fn trimmed_name(&self) -> &[u8] {
        let end = self.name.iter().rposition(|&b| b != 0).map_or(0, |i| i + 1);
        &self.name[..end]
    }
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Import {
    pub dll: Vec<u8>,
    pub name: Option<Vec<u8>>,
    pub ordinal: Option<u16>,
    pub iat_rva: u32,
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Export {
    pub name: Option<Vec<u8>>,
    pub ordinal: u32,
    pub rva: u32,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Relocation {
    pub kind: u16,
    pub rva: u32,
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct RelocationBlock {
    pub page_rva: u32,
    pub block_size: u32,
    pub entries: Vec<Relocation>,
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Metadata {
    pub image_base: u32,
    pub entry_point_rva: u32,
    pub machine: u16,
    pub timestamp: u32,
    pub characteristics: u16,
    pub dll_characteristics: u16,
    pub subsystem: u16,
    pub section_alignment: u32,
    pub file_alignment: u32,
    pub size_of_image: u32,
    pub size_of_headers: u32,
    pub sections: Vec<Section>,
    pub imports: Vec<Import>,
    pub exports: Vec<Export>,
    pub relocations: Vec<RelocationBlock>,
}

/// Python's `bytes.decode("ascii", errors="replace")`: every byte >= 0x80 becomes U+FFFD.
fn ascii_replace(bytes: &[u8]) -> String {
    bytes
        .iter()
        .map(|&b| if b < 0x80 { b as char } else { '\u{fffd}' })
        .collect()
}

impl Metadata {
    /// Patched pcrecomp catalog sweep range, distinct from raw code membership.
    ///
    /// Returns VAs. `None` when there is no code section outside `.bind`, `.rsrc` and `.reloc`.
    pub fn catalog_code_range(&self) -> Option<Range<u32>> {
        // py: tools/recomp/patches/pcrecomp/0001-pe_analyze-a-code-range-is-the-adjacent-code-section.patch
        //     `_code_range`; code sections as in pe_analyze.py:285
        let is_code_section = |s: &Section| {
            s.is_code() && !matches!(s.trimmed_name(), b".bind" | b".rsrc" | b".reloc")
        };
        let mut ordered: Vec<&Section> = self.sections.iter().collect();
        ordered.sort_by_key(|s| s.virtual_address); // stable, as Python's sorted()
        let mut runs: Vec<Vec<&Section>> = Vec::new();
        let mut current: Vec<&Section> = Vec::new();
        for s in ordered {
            if is_code_section(s) {
                current.push(s);
            } else if !current.is_empty() {
                runs.push(std::mem::take(&mut current));
            }
        }
        if !current.is_empty() {
            runs.push(current);
        }
        let end_of = |s: &Section| u64::from(s.virtual_address) + u64::from(s.effective_size());
        let entry = u64::from(self.entry_point_rva);
        let mut pick: Option<&Vec<&Section>> = None;
        for run in &runs {
            let first = run[0];
            let last = run[run.len() - 1];
            if u64::from(first.virtual_address) <= entry && entry < end_of(last) {
                pick = Some(run); // the last matching run wins, as in Python
            }
        }
        if pick.is_none() {
            // Python's max(): the first run of the greatest span.
            for run in &runs {
                let span =
                    |r: &Vec<&Section>| end_of(r[r.len() - 1]) - u64::from(r[0].virtual_address);
                if pick.is_none_or(|best| span(run) > span(best)) {
                    pick = Some(run);
                }
            }
        }
        let run = pick?;
        let base = u64::from(self.image_base);
        let start = base + u64::from(run[0].virtual_address);
        let end = base + end_of(run[run.len() - 1]);
        Some(start.min(u64::from(u32::MAX)) as u32..end.min(u64::from(u32::MAX)) as u32)
    }

    /// IAT slot VA -> (DLL, function name), as in pcrecomp.
    pub fn iat_map(&self) -> BTreeMap<u32, (String, String)> {
        // py: external/pcrecomp/tools/pe/pe_analyze.py:529 build_iat_map; names decoded ascii/replace
        let mut map = BTreeMap::new();
        for import in &self.imports {
            let va = self.image_base.wrapping_add(import.iat_rva);
            let name = match (&import.name, import.ordinal) {
                (Some(n), _) if !n.is_empty() => ascii_replace(n),
                (_, Some(o)) => format!("ordinal_{o}"),
                _ => "ordinal_None".to_string(),
            };
            map.insert(va, (ascii_replace(&import.dll), name));
        }
        map
    }
}

/// Facts about the file layout that the views and the relocator need beyond [`Metadata`].
#[derive(Clone, Debug)]
pub(crate) struct Layout {
    /// File offset of the optional header.
    pub(crate) optional_offset: usize,
    /// `(rva, size)` of the data directories that exist.
    pub(crate) directories: Vec<(u32, u32)>,
    /// Length of the header part of the mapped image (pefile's `self.header`).
    pub(crate) header_len: usize,
    /// File ranges holding structures that pefile re-packs on `write()`.
    pub(crate) protected: Vec<Range<usize>>,
    /// `(file offset of the lookup-table thunk, IAT RVA)` of every parsed import. pefile's
    /// `relocate_image` overwrites each thunk with the new VA of its IAT slot.
    pub(crate) import_thunks: Vec<(usize, u32)>,
}

#[derive(Debug)]
pub struct Image {
    raw: Vec<u8>,
    meta: Metadata,
    layout: Layout,
}

impl Image {
    pub fn open(path: &Path) -> Result<Self> {
        let raw = std::fs::read(path).map_err(|e| format!("{}: {e}", path.display()))?;
        Self::parse(raw).map_err(|e| format!("{}: {e}", path.display()).into())
    }

    pub fn parse(raw: Vec<u8>) -> Result<Self> {
        let (meta, layout) = parse::parse(&raw, false)?;
        Ok(Image { raw, meta, layout })
    }

    /// Parse a file written by [`relocate_write_reopen`]: its import lookup tables hold VAs
    /// (pefile's `relocate_image` quirk), which pefile skips with a warning, so they are
    /// read as pefile reads them.
    pub(crate) fn parse_relocated(raw: Vec<u8>) -> Result<Self> {
        let (meta, layout) = parse::parse(&raw, true)?;
        Ok(Image { raw, meta, layout })
    }

    pub fn metadata(&self) -> &Metadata {
        &self.meta
    }

    /// The file bytes.
    pub fn raw(&self) -> &[u8] {
        &self.raw
    }

    pub fn file_view(&self) -> FileView<'_> {
        FileView::new(&self.raw, self.meta.image_base, &self.meta.sections)
    }

    pub fn mapped_view(&self) -> Result<MappedView> {
        Ok(MappedView {
            image_base: self.meta.image_base,
            data: parse::mapped_image(&self.raw, &self.meta, &self.layout),
        })
    }

    pub(crate) fn layout(&self) -> &Layout {
        &self.layout
    }
}

pub struct FileView<'a> {
    raw: &'a [u8],
    image_base: u32,
    sections: &'a [Section],
}

impl<'a> FileView<'a> {
    /// May also be constructed from synthetic sections and a raw byte slice.
    pub fn new(raw: &'a [u8], image_base: u32, sections: &'a [Section]) -> Self {
        FileView {
            raw,
            image_base,
            sections,
        }
    }

    pub fn raw_bytes(&self) -> &'a [u8] {
        self.raw
    }

    pub fn image_base(&self) -> u32 {
        self.image_base
    }

    pub fn sections(&self) -> &'a [Section] {
        self.sections
    }

    /// The raw code section holding `va`, as VAs `[start, start + raw_size)`.
    ///
    /// The end saturates at `u32::MAX` for a section that would run past the 32-bit space.
    pub fn code_section_bounds(&self, va: u32) -> Option<Range<u32>> {
        // py: external/pcrecomp/tools/disasm/disasm32.py:249-256 code_section_bounds
        let va = i64::from(va);
        for s in self.sections {
            if s.is_code() && s.trimmed_name() != b".bind" {
                let start = i64::from(self.image_base) + i64::from(s.virtual_address);
                let end = start + i64::from(s.raw_size);
                if start <= va && va < end {
                    return Some(start as u32..end.min(i64::from(u32::MAX)) as u32);
                }
            }
        }
        None
    }

    /// The offset of the slice start only; nothing about the rest of the window is checked.
    pub fn file_offset(&self, va: u32) -> Option<usize> {
        // py: external/pcrecomp/tools/disasm/disasm32.py:390-408 _va_to_offset, read_bytes
        let va_i = i64::from(va);
        for s in self.sections {
            if s.is_code() && s.trimmed_name() != b".bind" {
                let start = i64::from(self.image_base) + i64::from(s.virtual_address);
                if start <= va_i && va_i < start + i64::from(s.raw_size) {
                    return Some((i64::from(s.raw_offset) + (va_i - start)) as usize);
                }
            }
        }
        let rva = va_i - i64::from(self.image_base);
        for s in self.sections {
            let start = i64::from(s.virtual_address);
            if start <= rva && rva < start + i64::from(s.raw_size) {
                return Some((i64::from(s.raw_offset) + (rva - start)) as usize);
            }
        }
        None
    }

    /// `None` when the start does not translate; otherwise up to `len` contiguous raw bytes,
    /// clipped only at the end of the file (possibly empty).
    pub fn read_bytes(&self, va: u32, len: usize) -> Option<&'a [u8]> {
        let offset = self.file_offset(va)?;
        let start = offset.min(self.raw.len());
        let end = offset.saturating_add(len).min(self.raw.len());
        Some(&self.raw[start..end])
    }
}

/// pefile's `get_memory_mapped_image()`.
pub struct MappedView {
    image_base: u32,
    data: Vec<u8>,
}

impl MappedView {
    pub fn image_base(&self) -> u32 {
        self.image_base
    }

    pub fn bytes(&self) -> &[u8] {
        &self.data
    }

    /// Up to `len` bytes at `rva`, clipped at the end of the buffer. `None` past the end;
    /// exactly at the end the slice is empty.
    pub fn read_rva(&self, rva: u32, len: usize) -> Option<&[u8]> {
        let start = rva as usize;
        if start > self.data.len() {
            return None;
        }
        let end = start.saturating_add(len).min(self.data.len());
        Some(&self.data[start..end])
    }

    pub fn read_bytes(&self, va: u32, len: usize) -> Option<&[u8]> {
        self.read_rva(va.checked_sub(self.image_base)?, len)
    }
}

#[cfg(test)]
mod tests;
