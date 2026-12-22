//! `relocate_write_reopen`: pefile's `relocate_image(base)`, `ImageBase = base`, `write()`.
//!
//! Proven feature set (checked against the real DLL, see NOTES-R1b.md): PE32, relocation types
//! ABSOLUTE and HIGHLOW only, every HIGHLOW target inside a section's raw data and outside every
//! structure pefile re-packs on `write()` (headers, import/export/resource/debug directories),
//! except the TLS and load-config directories, whose pefile fix-ups are reproduced exactly.

use std::ops::Range;
use std::path::Path;

use super::{refuse, Image};
use crate::Result;

const TLS_DIR: usize = 9;
const LOAD_CONFIG_DIR: usize = 10;
const RELOC_DIR: usize = 5;

/// Offsets of the 32-bit address fields pefile adjusts in the PE32 load config directory.
// py: pefile.py:7633-7727 (the fields up to SEHandlerTable; the later ones need a larger Size)
const LOAD_CONFIG_ADDRESS_FIELDS: [usize; 4] = [0x20, 0x38, 0x3c, 0x40];

/// Write a relocated copy and return the metadata and views of that reopened file.
pub fn relocate_write_reopen(src: &Path, base: u32, dst: &Path) -> Result<Image> {
    if let (Ok(a), Ok(b)) = (src.canonicalize(), dst.canonicalize()) {
        if a == b {
            return refuse("the relocated copy must not overwrite its source");
        }
    }
    let image = Image::open(src)?;
    let out = relocate(&image, base).map_err(|e| format!("{}: {e}", src.display()))?;
    std::fs::write(dst, &out).map_err(|e| format!("{}: {e}", dst.display()))?;
    let raw = std::fs::read(dst).map_err(|e| format!("{}: {e}", dst.display()))?;
    Image::parse_relocated(raw).map_err(|e| format!("{}: {e}", dst.display()).into())
}

fn overlaps(protected: &[Range<usize>], start: usize, len: usize) -> bool {
    protected
        .iter()
        .any(|r| start < r.end && r.start < start + len)
}

fn read32(data: &[u8], at: usize) -> u32 {
    u32::from_le_bytes([data[at], data[at + 1], data[at + 2], data[at + 3]])
}

/// The relocated file bytes for `base`.
pub(super) fn relocate(image: &Image, base: u32) -> Result<Vec<u8>> {
    let meta = image.metadata();
    let layout = image.layout();
    let raw = image.raw();
    let mut out = raw.to_vec();
    let diff = i64::from(base) - i64::from(meta.image_base);
    let dir = |i: usize| layout.directories.get(i).copied().unwrap_or((0, 0));

    // py: pefile.py:7516 `len(DATA_DIRECTORY) >= 6 and DATA_DIRECTORY[5].Size`
    if layout.directories.len() >= 6 && dir(RELOC_DIR).1 != 0 {
        let sections = &meta.sections;
        let (tls, load_config) = (dir(TLS_DIR), dir(LOAD_CONFIG_DIR));
        let mut handled: Vec<Range<usize>> = Vec::new();
        let locate = |rva: u32| -> Result<usize> {
            for s in sections {
                let start = u64::from(s.virtual_address);
                if start <= u64::from(rva) && u64::from(rva) < start + u64::from(s.effective_size())
                {
                    let offset = s.raw_offset as usize + (rva - s.virtual_address) as usize;
                    if s.raw_size == 0 || offset + 4 > (s.raw_offset + s.raw_size) as usize {
                        return refuse(format!(
                            "relocation target {rva:#x} is outside the section's file data"
                        ));
                    }
                    return Ok(offset);
                }
            }
            refuse(format!(
                "relocation target {rva:#x} is outside every section"
            ))
        };
        // The two directories pefile re-packs from adjusted values.
        let tls_at = if tls.0 != 0 {
            Some((locate(tls.0)?, 24usize))
        } else {
            None
        };
        let lc_at = if load_config.0 != 0 {
            let at = locate(load_config.0)?;
            let size = read32(raw, at) as usize;
            // py: pefile.py:4036-4045 the struct is cut where the field sizes add up to its Size
            if !matches!(size, 0x40 | 0x44 | 0x48) {
                return refuse(format!("load config directory of size {size:#x}"));
            }
            Some((at, size))
        } else {
            None
        };
        handled.extend(tls_at.map(|(at, len)| at..at + len));
        handled.extend(lc_at.map(|(at, len)| at..at + len));

        for block in &meta.relocations {
            for entry in &block.entries {
                match entry.kind {
                    0 => {} // py: pefile.py:7544 IMAGE_REL_BASED_ABSOLUTE: padding
                    3 => {
                        let at = locate(entry.rva)?;
                        let in_handled = overlaps(&handled, at, 4);
                        if !in_handled && overlaps(&layout.protected, at, 4) {
                            return refuse(format!(
                                "relocation at {:#x} lies inside a structure pefile re-packs on write",
                                entry.rva
                            ));
                        }
                        // py: pefile.py:7576 HIGHLOW: dword + difference, masked to 32 bits
                        let value = (i64::from(read32(&out, at)) + diff) as u32;
                        out[at..at + 4].copy_from_slice(&value.to_le_bytes());
                    }
                    other => return refuse(format!("base relocation type {other}")),
                }
            }
        }

        // py: pefile.py:7611-7630 the TLS fix-up; write() re-packs the struct, so a value outside
        // 32 bits makes pefile fail.
        let adjust = |out: &mut Vec<u8>, at: usize, what: &str| -> Result<()> {
            let value = i64::from(read32(raw, at)) + diff;
            if !(0..=i64::from(u32::MAX)).contains(&value) {
                return refuse(format!("{what} would leave 32 bits at base {base:#x}"));
            }
            out[at..at + 4].copy_from_slice(&(value as u32).to_le_bytes());
            Ok(())
        };
        if let Some((at, len)) = tls_at {
            out[at..at + len].copy_from_slice(&raw[at..at + len]);
            for field in [0, 4, 8, 12] {
                adjust(&mut out, at + field, "a TLS directory address")?;
            }
        }
        // py: pefile.py:7632-7727 the load config fix-up, only for non-zero fields
        if let Some((at, len)) = lc_at {
            out[at..at + len].copy_from_slice(&raw[at..at + len]);
            for field in LOAD_CONFIG_ADDRESS_FIELDS {
                if field + 4 <= len && read32(raw, at + field) != 0 {
                    adjust(&mut out, at + field, "a load config address")?;
                }
            }
        }

        // py: pefile.py:7592-7596 `func.address += relocation_difference` for every import.
        // ImportData.__setattr__ (pefile.py:1587) stores the new VA in the thunk the symbol was
        // read from, so the lookup table now holds VAs. Only proven where pefile then cannot read
        // them as hint/name RVAs (so a re-parse skips the descriptor the same way).
        let readable_below = u64::from(meta.size_of_image).max(raw.len() as u64);
        for &(offset, iat_rva) in &layout.import_thunks {
            let value = i64::from(base) + i64::from(iat_rva);
            if value < readable_below as i64 || value >= 0x8000_0000 {
                return refuse(format!(
                    "base {base:#x} would put import thunk values inside the image or past 2 GB"
                ));
            }
            out[offset..offset + 4].copy_from_slice(&(value as u32).to_le_bytes());
        }
    }
    // py: prepare_module.py:20 `pe.OPTIONAL_HEADER.ImageBase = base`
    let at = layout.optional_offset + 28;
    out[at..at + 4].copy_from_slice(&base.to_le_bytes());
    Ok(out)
}
