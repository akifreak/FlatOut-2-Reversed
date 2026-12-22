//! PE32 reading: headers, sections, imports, exports, base relocations and the mapped image.
//!
//! Every rule that follows pefile 2024.8.26 carries a `// py:` marker. Where pefile only warns
//! and carries on with a partial result (a bad import table, a duplicate relocation entry, ...)
//! this reader refuses, because a partial result cannot be proven equal without the oracle.

use std::ops::Range;

use super::{
    ordlookup, refuse, Export, Import, Layout, Metadata, Relocation, RelocationBlock, Section,
};
use crate::Result;

const DIR_EXPORT: usize = 0;
const DIR_IMPORT: usize = 1;
const DIR_RESOURCE: usize = 2;
const DIR_BOUND_IMPORT: usize = 11;
const DIR_DEBUG: usize = 6;
const DIR_BASERELOC: usize = 5;
const DIR_IAT: usize = 12;
const DIR_DELAY_IMPORT: usize = 13;

// py: pefile.py:95-112 limits
const MAX_IMPORT_SYMBOLS: usize = 0x2000;
const MAX_IMPORT_NAME_LENGTH: usize = 0x200;
const MAX_DLL_LENGTH: usize = 0x200;
const MAX_SYMBOL_NAME_LENGTH: usize = 0x200;
const MAX_SYMBOL_EXPORT_COUNT: usize = 0x2000;
const MAX_REPEATED_SYMBOL: u32 = 120; // py: pefile.py:2899
const MAX_ADDRESS_SPREAD: u32 = 128 * 1024 * 1024; // py: pefile.py:6140
const MAX_REPEATED_ADDRESSES: u32 = 15; // py: pefile.py:6142

pub(super) fn u16le(raw: &[u8], at: usize) -> Result<u16> {
    match raw.get(at..at + 2) {
        Some(b) => Ok(u16::from_le_bytes([b[0], b[1]])),
        None => refuse(format!(
            "file too short for a header field at offset {at:#x}"
        )),
    }
}

pub(super) fn u32le(raw: &[u8], at: usize) -> Result<u32> {
    match raw.get(at..at + 4) {
        Some(b) => Ok(u32::from_le_bytes([b[0], b[1], b[2], b[3]])),
        None => refuse(format!(
            "file too short for a header field at offset {at:#x}"
        )),
    }
}

/// pefile's section lookup and data access, restricted to layouts where it is simple.
pub(super) struct Reader<'a> {
    pub raw: &'a [u8],
    pub sections: &'a [Section],
    pub header_len: usize,
}

impl Reader<'_> {
    /// The section holding `rva`; a section without file data is an error, not a hit.
    pub(super) fn section_for_rva(&self, rva: u32) -> Result<Option<&Section>> {
        // py: pefile.py:1257-1291 contains_rva, 6528 get_section_by_rva
        let rva = u64::from(rva);
        for s in self.sections {
            let start = u64::from(s.virtual_address);
            if start <= rva && rva < start + u64::from(s.effective_size()) {
                if s.raw_size == 0 {
                    return refuse(format!("rva {rva:#x} is in a section without file data"));
                }
                return Ok(Some(s));
            }
        }
        Ok(None)
    }

    /// pefile's `get_offset_from_rva`.
    pub(super) fn offset_from_rva(&self, rva: u32) -> Result<usize> {
        // py: pefile.py:6428 get_offset_from_rva
        match self.section_for_rva(rva)? {
            Some(s) => Ok(s.raw_offset as usize + (rva - s.virtual_address) as usize),
            None if (rva as usize) < self.raw.len() => Ok(rva as usize),
            None => refuse(format!("data at rva {rva:#x} cannot be fetched")),
        }
    }

    /// pefile's `get_data(rva, len)`: clipped at the end of the section's raw data.
    pub(super) fn get_data(&self, rva: u32, len: usize) -> Result<&[u8]> {
        // py: pefile.py:1180 SectionStructure.get_data, 6363 PE.get_data
        match self.section_for_rva(rva)? {
            Some(s) => {
                let start = s.raw_offset as usize + (rva - s.virtual_address) as usize;
                let limit = (s.raw_offset as usize + s.raw_size as usize).min(self.raw.len());
                let end = start.saturating_add(len).min(limit);
                if start >= end {
                    return Ok(&[]);
                }
                Ok(&self.raw[start..end])
            }
            None => {
                let rva = rva as usize;
                if rva < self.header_len {
                    let h = &self.raw[..self.header_len.min(self.raw.len())];
                    return Ok(&h[rva.min(h.len())..rva.saturating_add(len).min(h.len())]);
                }
                if rva < self.raw.len() {
                    return Ok(&self.raw[rva..rva.saturating_add(len).min(self.raw.len())]);
                }
                refuse(format!("data at rva {rva:#x} cannot be fetched"))
            }
        }
    }

    /// pefile's `get_string_at_rva`: up to `max` bytes, cut at the first NUL.
    pub(super) fn string_at(&self, rva: u32, max: usize) -> Result<Vec<u8>> {
        // py: pefile.py:6448 get_string_at_rva, 6465 get_string_from_data
        let bytes: &[u8] = match self.section_for_rva(rva)? {
            Some(_) => self.get_data(rva, max)?,
            None => {
                let start = (rva as usize).min(self.raw.len());
                &self.raw[start..start.saturating_add(max).min(self.raw.len())]
            }
        };
        let end = bytes.iter().position(|&b| b == 0).unwrap_or(bytes.len());
        Ok(bytes[..end].to_vec())
    }
}

fn adjust_ptr(ptr: u32, file_alignment: u32) -> u32 {
    // py: pefile.py:7974 adjust_PointerToRawData
    if file_alignment >= 0x200 {
        ptr & !0x1ff
    } else {
        ptr
    }
}

fn adjust_va(va: u32, section_alignment: u32, file_alignment: u32) -> u32 {
    // py: pefile.py:68 cache_adjust_SectionAlignment
    let align = if section_alignment < 0x1000 {
        file_alignment
    } else {
        section_alignment
    };
    if align != 0 && !va.is_multiple_of(align) {
        align * (va / align)
    } else {
        va
    }
}

pub(super) fn parse(raw: &[u8]) -> Result<(Metadata, Layout)> {
    if raw.len() < 0x40 || &raw[..2] != b"MZ" {
        return refuse("not a PE file (no MZ header)");
    }
    let pe_offset = u32le(raw, 0x3c)? as usize;
    if raw.get(pe_offset..pe_offset + 4) != Some(b"PE\0\0") {
        return refuse("not a PE file (no PE signature)");
    }
    let file = pe_offset + 4;
    let machine = u16le(raw, file)?;
    let number_of_sections = u16le(raw, file + 2)? as usize;
    let timestamp = u32le(raw, file + 4)?;
    let size_of_optional = u16le(raw, file + 16)? as usize;
    let characteristics = u16le(raw, file + 18)?;
    let opt = file + 20;
    if u16le(raw, opt)? != 0x10b {
        return refuse("only PE32 (optional header magic 0x10b) images are supported");
    }
    if machine != 0x14c {
        return refuse(format!(
            "only x86 images are supported (machine {machine:#x})"
        ));
    }
    let entry_point_rva = u32le(raw, opt + 16)?;
    let image_base = u32le(raw, opt + 28)?;
    let section_alignment = u32le(raw, opt + 32)?;
    let file_alignment = u32le(raw, opt + 36)?;
    let size_of_image = u32le(raw, opt + 56)?;
    let size_of_headers = u32le(raw, opt + 60)?;
    let subsystem = u16le(raw, opt + 68)?;
    let dll_characteristics = u16le(raw, opt + 70)?;
    let number_of_dirs = u32le(raw, opt + 92)? as usize;
    if number_of_dirs > 16 || size_of_optional != 96 + 8 * number_of_dirs {
        return refuse("optional header size does not match its data directory count");
    }
    let mut directories = Vec::with_capacity(number_of_dirs);
    for i in 0..number_of_dirs {
        directories.push((
            u32le(raw, opt + 96 + 8 * i)?,
            u32le(raw, opt + 100 + 8 * i)?,
        ));
    }
    if number_of_sections == 0 || number_of_sections > 96 {
        return refuse(format!("{number_of_sections} sections"));
    }
    // The proven layouts: page-aligned sections, sector-aligned raw data, nothing the loader
    // or pefile would trim or reinterpret.
    if section_alignment < 0x1000 || file_alignment < 0x200 {
        return refuse("section alignment below 0x1000 or file alignment below 0x200");
    }

    let table = opt + size_of_optional;
    let table_end = table + 40 * number_of_sections;
    if table_end > raw.len() {
        return refuse("section table past the end of the file");
    }
    let mut sections = Vec::with_capacity(number_of_sections);
    for i in 0..number_of_sections {
        let at = table + 40 * i;
        let mut name = [0u8; 8];
        name.copy_from_slice(&raw[at..at + 8]);
        sections.push(Section {
            name,
            virtual_size: u32le(raw, at + 8)?,
            virtual_address: u32le(raw, at + 12)?,
            raw_size: u32le(raw, at + 16)?,
            raw_offset: u32le(raw, at + 20)?,
            characteristics: u32le(raw, at + 36)?,
        });
    }
    // py: pefile.py:3669 the section list is sorted by VirtualAddress (stable)
    sections.sort_by_key(|s| s.virtual_address);
    for (i, s) in sections.iter().enumerate() {
        if s.virtual_address % section_alignment != 0 {
            return refuse("section virtual address is not section-aligned");
        }
        if s.raw_size > 0 {
            if s.raw_offset % 0x200 != 0 {
                return refuse("section raw offset is not sector-aligned");
            }
            if u64::from(s.raw_offset) + u64::from(s.raw_size) > raw.len() as u64 {
                return refuse("section raw data past the end of the file");
            }
        }
        if let Some(next) = sections.get(i + 1) {
            let end = u64::from(s.virtual_address) + u64::from(s.effective_size());
            if end > u64::from(next.virtual_address) {
                return refuse("overlapping sections");
            }
        }
    }

    // py: pefile.py:3319-3335 self.header
    let lowest = sections
        .iter()
        .filter(|s| s.raw_offset > 0)
        .map(|s| adjust_ptr(s.raw_offset, file_alignment))
        .min();
    let header_len = match lowest {
        Some(l) if (l as usize) >= table_end && l != 0 => l as usize,
        _ => table_end,
    };

    let reader = Reader {
        raw,
        sections: &sections,
        header_len,
    };
    let dir = |i: usize| directories.get(i).copied().unwrap_or((0, 0));
    if dir(DIR_BOUND_IMPORT).0 != 0 || dir(DIR_DELAY_IMPORT).0 != 0 {
        return refuse("bound or delay-load imports");
    }

    let mut protected: Vec<Range<usize>> = Vec::new();
    protected.push(0..table_end);
    let mut imports = Vec::new();
    let mut import_thunks = Vec::new();
    if dir(DIR_IMPORT).0 != 0 {
        parse_imports(
            &reader,
            dir(DIR_IMPORT).0,
            image_base,
            &mut imports,
            &mut import_thunks,
            &mut protected,
        )?;
    }
    let mut exports = Vec::new();
    if dir(DIR_EXPORT).0 != 0 {
        parse_exports(&reader, dir(DIR_EXPORT), &mut exports, &mut protected)?;
    }
    let mut relocations = Vec::new();
    if dir(DIR_BASERELOC).0 != 0 {
        relocations = parse_relocations(&reader, dir(DIR_BASERELOC), size_of_image)?;
    }
    for index in [DIR_RESOURCE, DIR_IAT] {
        let (rva, size) = dir(index);
        if rva != 0 {
            protect_range(&reader, rva, size, &mut protected);
        }
    }
    protect_debug(&reader, dir(DIR_DEBUG), &mut protected);

    let meta = Metadata {
        image_base,
        entry_point_rva,
        machine,
        timestamp,
        characteristics,
        dll_characteristics,
        subsystem,
        section_alignment,
        file_alignment,
        size_of_image,
        size_of_headers,
        sections,
        imports,
        exports,
        relocations,
    };
    let layout = Layout {
        optional_offset: opt,
        directories,
        header_len,
        protected,
        import_thunks,
    };
    Ok((meta, layout))
}

/// Remember the file range of `[rva, rva + size)` (best effort: an unmappable range is skipped).
fn protect_range(reader: &Reader, rva: u32, size: u32, protected: &mut Vec<Range<usize>>) {
    if let Ok(start) = reader.offset_from_rva(rva) {
        protected.push(start..start.saturating_add(size as usize));
    }
}

fn protect_debug(reader: &Reader, (rva, size): (u32, u32), protected: &mut Vec<Range<usize>>) {
    if rva == 0 {
        return;
    }
    protect_range(reader, rva, size, protected);
    if let Ok(entries) = reader.get_data(rva, size as usize) {
        for entry in entries.as_chunks::<28>().0 {
            let size_of_data =
                u32::from_le_bytes([entry[16], entry[17], entry[18], entry[19]]) as usize;
            let pointer = u32::from_le_bytes([entry[24], entry[25], entry[26], entry[27]]) as usize;
            protected.push(pointer..pointer.saturating_add(size_of_data));
        }
    }
}

/// pefile's `get_import_table` for PE32: the `AddressOfData` of each thunk up to the terminator.
fn import_table(
    reader: &Reader,
    rva: u32,
    max_length: i64,
    total: &mut usize,
    ranges: &mut Vec<Range<usize>>,
) -> Result<Vec<u32>> {
    // py: pefile.py:6099 get_import_table
    let mut table = Vec::new();
    let start = rva;
    let mut at = rva;
    let mut repeated = 0u32;
    let mut seen = std::collections::BTreeSet::new();
    let (mut min, mut max) = (None::<u32>, None::<u32>);
    while at != 0 {
        if i64::from(at) >= i64::from(start) + max_length {
            return refuse("import table entries go beyond their bounds");
        }
        if *total > MAX_IMPORT_SYMBOLS {
            return refuse("excessive number of imports");
        }
        *total += 1;
        if repeated >= MAX_REPEATED_ADDRESSES {
            return refuse("import table repeats the same entry");
        }
        if let (Some(lo), Some(hi)) = (min, max) {
            if hi - lo > MAX_ADDRESS_SPREAD {
                return refuse("import table addresses spread over more than 128 MB");
            }
        }
        let data = reader.get_data(at, 4)?;
        if data.len() != 4 {
            return refuse(format!("import table cut short at rva {at:#x}"));
        }
        let value = u32::from_le_bytes([data[0], data[1], data[2], data[3]]);
        if value >= start && value <= at {
            return refuse("import thunk points into its own table");
        }
        if value != 0 {
            if value & 0x8000_0000 != 0 {
                if value & 0x7fff_ffff > 0xffff {
                    return refuse("import by ordinal with an ordinal above 0xffff");
                }
            } else {
                if !seen.insert(value) {
                    repeated += 1;
                }
                min = Some(min.map_or(value, |m| m.min(value)));
                max = Some(max.map_or(value, |m| m.max(value)));
            }
        }
        if value == 0 {
            break;
        }
        at += 4;
        table.push(value);
    }
    if !table.is_empty() {
        if let Ok(offset) = reader.offset_from_rva(start) {
            ranges.push(offset..offset + 4 * (table.len() + 1));
        }
    }
    Ok(table)
}

fn valid_function_name(name: &[u8]) -> bool {
    // py: pefile.py:2316 is_valid_function_name
    name.iter()
        .all(|&c| c.is_ascii_alphanumeric() || b"._?@$()<>".contains(&c))
}

fn valid_dos_filename(name: &[u8]) -> bool {
    // py: pefile.py:2288-2301 is_valid_dos_filename
    name.iter()
        .all(|&c| c.is_ascii_alphanumeric() || b"!#$%&'()-@^_`{}~+,.;=[]:\\/".contains(&c))
}

fn parse_imports(
    reader: &Reader,
    mut rva: u32,
    image_base: u32,
    imports: &mut Vec<Import>,
    thunks: &mut Vec<(usize, u32)>,
    protected: &mut Vec<Range<usize>>,
) -> Result<()> {
    // py: pefile.py:5872 parse_import_directory, 5978 parse_imports
    //
    // The relocated shape (`prepare_module.py`'s output): `relocate_image` has overwritten every
    // lookup-table thunk with `image_base + first_thunk + 4 * idx`. pefile cannot fetch those as
    // hint/name RVAs, so it skips and counts the descriptor, and more than five skipped
    // descriptors end the walk (pefile.py:5917-5932). Only exactly that shape is accepted; any
    // other unreadable table is refused.
    let mut total = 0usize;
    let mut error_count = 0u32;
    let start = rva;
    loop {
        let data = reader.get_data(rva, 20)?;
        if data.len() != 20 {
            return refuse(format!("import descriptor cut short at rva {rva:#x}"));
        }
        let word = |i: usize| {
            u32::from_le_bytes([
                data[4 * i],
                data[4 * i + 1],
                data[4 * i + 2],
                data[4 * i + 3],
            ])
        };
        let (original_first_thunk, name_rva, first_thunk) = (word(0), word(3), word(4));
        if data.iter().all(|&b| b == 0) {
            break;
        }
        let file_offset = reader.offset_from_rva(rva)?;
        rva += 20;
        let mut max_len = reader.raw.len() as i64 - file_offset as i64;
        if rva > original_first_thunk || rva > first_thunk {
            max_len = i64::from(rva)
                .wrapping_sub(i64::from(original_first_thunk))
                .max(i64::from(rva) - i64::from(first_thunk));
        }
        let mut ranges = Vec::new();
        let ilt = import_table(
            reader,
            original_first_thunk,
            max_len,
            &mut total,
            &mut ranges,
        )?;
        let iat = import_table(reader, first_thunk, max_len, &mut total, &mut ranges)?;
        if ilt.is_empty() && iat.is_empty() {
            return refuse("damaged import table (empty lookup and address tables)");
        }
        let table = if ilt.is_empty() { &iat } else { &ilt };
        let mut symbols = Vec::new();
        let mut failed = false;
        for (idx, &entry) in table.iter().enumerate() {
            let (ordinal, name) = if entry & 0x8000_0000 != 0 {
                (Some((entry & 0xffff) as u16), None)
            } else {
                let hint = match reader.get_data(entry & 0x7fff_ffff, 2) {
                    Ok(hint) => hint,
                    Err(_) => {
                        let shape = table.iter().enumerate().all(|(i, &v)| {
                            v == image_base
                                .wrapping_add(first_thunk)
                                .wrapping_add(4 * i as u32)
                        });
                        if !shape {
                            return refuse(
                                "import lookup table entries are neither hint/name RVAs nor \
                                 the VAs of their IAT slots",
                            );
                        }
                        failed = true;
                        break;
                    }
                };
                if hint.len() != 2 {
                    return refuse("import hint/name entry cut short");
                }
                let name = reader.string_at(entry.wrapping_add(2), MAX_IMPORT_NAME_LENGTH)?;
                if !valid_function_name(&name) {
                    return refuse("imported function name with unexpected characters");
                }
                (None, Some(name))
            };
            // py: pefile.py:6061 `if imp_ord or imp_name`: ordinal 0 and empty names are dropped
            if ordinal.is_none_or(|o| o == 0) && name.as_ref().is_none_or(|n| n.is_empty()) {
                continue;
            }
            symbols.push(Import {
                dll: Vec::new(), // filled in below, after the name is read
                name,
                ordinal,
                iat_rva: first_thunk + 4 * idx as u32,
            });
        }
        // py: pefile.py:5917-5932 the error count is checked after every descriptor's parse
        if error_count > 5 {
            break;
        }
        if failed {
            error_count += 1;
            continue;
        }
        let dll = reader.string_at(name_rva, MAX_DLL_LENGTH)?;
        if !valid_dos_filename(&dll) {
            return refuse("import DLL name with unexpected characters");
        }
        if symbols.is_empty() {
            return refuse("import descriptor without imported symbols");
        }
        if dll.is_empty() {
            continue; // py: pefile.py:5934 `if dll:`
        }
        for symbol in &mut symbols {
            symbol.dll = dll.clone();
            if symbol.name.is_none() {
                // py: pefile.py:5935 ordlookup.ordLookup(dll.lower(), ordinal)
                symbol.name =
                    ordlookup::lookup(&dll.to_ascii_lowercase(), symbol.ordinal.unwrap_or(0));
            }
        }
        // py: pefile.py:1587 setting `ImportData.address` rewrites the thunk the symbol was read from
        let table_rva = if ilt.is_empty() {
            first_thunk
        } else {
            original_first_thunk
        };
        for symbol in &symbols {
            let idx = (symbol.iat_rva - first_thunk) / 4;
            thunks.push((reader.offset_from_rva(table_rva + 4 * idx)?, symbol.iat_rva));
        }
        imports.append(&mut symbols);
        protected.append(&mut ranges);
    }
    let end = rva;
    protect_range(reader, start, end - start, protected);
    Ok(())
}

fn valid_export_name(name: &[u8]) -> bool {
    // py: pefile.py:2316 is_valid_function_name(relax_allowed_characters=True)
    name.iter()
        .all(|&c| c.is_ascii_alphanumeric() || b"!\"#$%&'()*+,-./:<>?[\\]^_`{|}~@".contains(&c))
}

fn parse_exports(
    reader: &Reader,
    (rva, size): (u32, u32),
    exports: &mut Vec<Export>,
    protected: &mut Vec<Range<usize>>,
) -> Result<()> {
    // py: pefile.py:5397 parse_export_directory
    let dir = reader.get_data(rva, 40)?;
    if dir.len() != 40 {
        return refuse("export directory cut short");
    }
    protect_range(reader, rva, size.max(40), protected);
    let word = |at: usize| u32::from_le_bytes([dir[at], dir[at + 1], dir[at + 2], dir[at + 3]]);
    let base = word(16);
    let number_of_functions = word(20) as usize;
    let number_of_names = word(24) as usize;
    let (address_of_functions, address_of_names, address_of_ordinals) =
        (word(28), word(32), word(36));
    if dir.iter().all(|&b| b == 0) {
        return Ok(());
    }

    let until_eof = |rva: u32| -> Result<usize> {
        Ok(reader
            .raw
            .len()
            .saturating_sub(reader.offset_from_rva(rva)?))
    };
    // py: pefile.py:5424-5445 the three arrays are read once, clipped at the section's raw data
    let names = reader.get_data(
        address_of_names,
        until_eof(address_of_names)?.min(number_of_names * 4),
    )?;
    let ordinals = reader.get_data(
        address_of_ordinals,
        until_eof(address_of_ordinals)?.min(number_of_names * 4),
    )?;
    let functions = reader.get_data(
        address_of_functions,
        until_eof(address_of_functions)?.min(number_of_functions * 4),
    )?;

    let safety = |rva: u32| -> Result<i64> {
        Ok(match reader.section_for_rva(rva)? {
            Some(s) => {
                let len = (s.raw_size as usize).min(reader.raw.len() - s.raw_offset as usize);
                i64::from(s.virtual_address) + len as i64 - i64::from(rva)
            }
            None => reader.raw.len() as i64,
        })
    };
    let forwarder =
        |address: u32| address >= rva && (address as u64) < u64::from(rva) + u64::from(size);

    let mut named = std::collections::BTreeSet::new();
    let mut counts = std::collections::BTreeMap::<(Vec<u8>, u32), u32>::new();
    let limit = number_of_names.min((safety(address_of_names)? / 4).max(0) as usize);
    for i in 0..limit {
        let Some(ordinal_bytes) = ordinals.get(2 * i..2 * i + 2) else {
            return refuse("export name ordinal table cut short");
        };
        let symbol_ordinal = u16::from_le_bytes([ordinal_bytes[0], ordinal_bytes[1]]) as usize;
        let Some(address_bytes) = functions.get(4 * symbol_ordinal..4 * symbol_ordinal + 4) else {
            return refuse("export ordinal points outside the function table");
        };
        let address = u32::from_le_bytes([
            address_bytes[0],
            address_bytes[1],
            address_bytes[2],
            address_bytes[3],
        ]);
        if address == 0 {
            continue;
        }
        if forwarder(address) {
            return refuse("forwarded export");
        }
        let Some(name_bytes) = names.get(4 * i..4 * i + 4) else {
            return refuse("export name table cut short");
        };
        let name_rva =
            u32::from_le_bytes([name_bytes[0], name_bytes[1], name_bytes[2], name_bytes[3]]);
        let name = reader.string_at(name_rva, MAX_SYMBOL_NAME_LENGTH)?;
        if !valid_export_name(&name) {
            return refuse("export name with unexpected characters");
        }
        reader.offset_from_rva(name_rva)?;
        let count = counts.entry((name.clone(), address)).or_insert(0);
        *count += 1;
        if *count > 10 {
            return refuse("export directory repeats an entry");
        }
        if counts.len() > MAX_SYMBOL_EXPORT_COUNT {
            return refuse("too many exports");
        }
        let ordinal = base.wrapping_add(symbol_ordinal as u32);
        named.insert(ordinal);
        exports.push(Export {
            name: Some(name),
            ordinal,
            rva: address,
        });
    }

    let limit = number_of_functions.min((safety(address_of_functions)? / 4).max(0) as usize);
    let mut counts = std::collections::BTreeMap::<u32, u32>::new();
    for idx in 0..limit {
        let ordinal = base.wrapping_add(idx as u32);
        if named.contains(&ordinal) {
            continue;
        }
        let Some(bytes) = functions.get(4 * idx..4 * idx + 4) else {
            return refuse("export function table cut short");
        };
        let address = u32::from_le_bytes([bytes[0], bytes[1], bytes[2], bytes[3]]);
        if address == 0 {
            continue;
        }
        if forwarder(address) {
            return refuse("forwarded export");
        }
        let count = counts.entry(address).or_insert(0);
        *count += 1;
        if *count > MAX_REPEATED_SYMBOL {
            return refuse("export directory repeats an ordinal entry");
        }
        if counts.len() > MAX_SYMBOL_EXPORT_COUNT {
            return refuse("too many exports");
        }
        exports.push(Export {
            name: None,
            ordinal,
            rva: address,
        });
    }
    Ok(())
}

fn parse_relocations(
    reader: &Reader,
    (rva, size): (u32, u32),
    size_of_image: u32,
) -> Result<Vec<RelocationBlock>> {
    // py: pefile.py:4262-4345 parse_image_base_relocation_list, parse_relocations
    let end = u64::from(rva) + u64::from(size);
    let mut at = rva;
    let mut blocks = Vec::new();
    while u64::from(at) < end {
        let head = reader.get_data(at, 8)?;
        if head.len() != 8 {
            return refuse("base relocation block cut short");
        }
        let page_rva = u32::from_le_bytes([head[0], head[1], head[2], head[3]]);
        let block_size = u32::from_le_bytes([head[4], head[5], head[6], head[7]]);
        if page_rva > size_of_image || block_size > size_of_image {
            return refuse("base relocation block outside the image");
        }
        if block_size < 8 {
            return refuse("base relocation block smaller than its header");
        }
        let payload = (block_size - 8) as usize;
        let data = reader.get_data(at + 8, payload)?;
        if data.len() != payload {
            return refuse("base relocation entries cut short");
        }
        let mut entries = Vec::with_capacity(payload / 2);
        let mut seen = std::collections::BTreeSet::new();
        for pair in data.as_chunks::<2>().0 {
            let word = u16::from_le_bytes([pair[0], pair[1]]);
            let (kind, offset) = (word >> 12, u32::from(word & 0x0fff));
            if !seen.insert((offset, kind)) {
                return refuse("duplicate base relocation entry in one block");
            }
            entries.push(Relocation {
                kind,
                rva: page_rva + offset,
            });
        }
        blocks.push(RelocationBlock {
            page_rva,
            block_size,
            entries,
        });
        at = match at.checked_add(block_size) {
            Some(next) => next,
            None => return refuse("base relocation directory overflows"),
        };
    }
    Ok(blocks)
}

/// pefile's `get_memory_mapped_image()` with its default `max_virtual_address`.
pub(super) fn mapped_image(raw: &[u8], meta: &Metadata, layout: &Layout) -> Vec<u8> {
    // py: pefile.py:6267-6330 get_memory_mapped_image
    let mut mapped = raw[..layout.header_len.min(raw.len())].to_vec();
    for s in &meta.sections {
        if s.virtual_size == 0 && s.raw_size == 0 {
            continue;
        }
        let srd = s.raw_size as usize;
        let prd = adjust_ptr(s.raw_offset, meta.file_alignment) as usize;
        let va = adjust_va(
            s.virtual_address,
            meta.section_alignment,
            meta.file_alignment,
        );
        if srd > raw.len() || prd > raw.len() || srd + prd > raw.len() || va >= 0x1000_0000 {
            continue;
        }
        mapped.resize(va as usize, 0); // pads, or truncates (`mapped_data[:padding_length]`)
        let end = (prd + srd).min(s.raw_offset as usize + srd).min(raw.len());
        if prd < end {
            mapped.extend_from_slice(&raw[prd..end]);
        }
    }
    mapped
}
