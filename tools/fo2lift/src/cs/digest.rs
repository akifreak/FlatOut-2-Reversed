use std::ffi::OsString;
use std::fmt;
use std::io::{self, BufWriter, Write};
use std::ops::Range;
use std::path::Path;

use sha2::{Digest, Sha256};

use super::{encode_decode, Decode, Decoder, Mode};
use crate::cli::{CommandError, CommandResult};
use crate::pe::{FileView, Image};
use crate::Result;

const WINDOW: usize = 16;
const USAGE: &str = "usage: fo2lift decode-digest <image> --file-view|--mapped";

pub fn decode_digest(args: &[OsString]) -> CommandResult {
    let [path, flag] = args else {
        return Err(CommandError::Usage(USAGE.into()));
    };
    if (flag != "--file-view" && flag != "--mapped") || path == "--file-view" || path == "--mapped"
    {
        return Err(CommandError::Usage(USAGE.into()));
    }

    let image = Image::open(Path::new(path))?;
    let file = image.file_view();
    let ranges = code_ranges(&file)?;
    let mut stdout = BufWriter::new(io::stdout().lock());
    if flag == "--mapped" {
        let mapped = image.mapped_view()?;
        write_digests(&mut stdout, ranges, |va| {
            Ok((
                va - file.image_base(),
                mapped.read_bytes(va, WINDOW).unwrap_or_default(),
            ))
        })?;
    } else {
        // py: disasm32.py:390-408
        write_digests(&mut stdout, ranges, |va| {
            let offset = file.file_offset(va).ok_or("missing code file offset")?;
            Ok((
                u32::try_from(offset)?,
                file.read_bytes(va, WINDOW).unwrap_or_default(),
            ))
        })?;
    }
    stdout.flush().map_err(crate::Error::from)?;
    Ok(())
}

fn code_ranges(file: &FileView<'_>) -> Result<Vec<Range<u32>>> {
    let mut ranges = Vec::new();
    // py: disasm32.py:244-254
    for section in file.sections() {
        if !section.is_code() || &section.name == b".bind\0\0\0" || section.raw_size == 0 {
            continue;
        }
        let start = file
            .image_base()
            .checked_add(section.virtual_address)
            .ok_or("code section start exceeds PE32 VA range")?;
        let end = start
            .checked_add(section.raw_size)
            .ok_or("code section end exceeds PE32 VA range")?;
        ranges.push(start..end);
    }

    ranges.sort_unstable_by_key(|range| range.start);
    let mut union: Vec<Range<u32>> = Vec::with_capacity(ranges.len());
    for range in ranges {
        if let Some(previous) = union.last_mut() {
            if range.start <= previous.end {
                previous.end = previous.end.max(range.end);
                continue;
            }
        }
        union.push(range);
    }
    Ok(union)
}

#[derive(Default)]
struct Sizes([Option<u8>; WINDOW]);

impl fmt::Display for Sizes {
    fn fmt(&self, out: &mut fmt::Formatter<'_>) -> fmt::Result {
        for (index, size) in self.0.iter().enumerate() {
            if index != 0 {
                out.write_str(",")?;
            }
            match size {
                Some(size) => write!(out, "{size}")?,
                None => out.write_str("-")?,
            }
        }
        Ok(())
    }
}

fn write_digests<'a>(
    out: &mut impl Write,
    ranges: impl IntoIterator<Item = Range<u32>>,
    read: impl Fn(u32) -> Result<(u32, &'a [u8])>,
) -> Result<()> {
    let mut decoders = [Decoder::new(Mode::Detail)?, Decoder::new(Mode::Probe)?];
    let mut record = Vec::new();
    for va in ranges.into_iter().flatten() {
        let (offset, data) = read(va)?;
        let mut sizes = [Sizes::default(), Sizes::default()];
        record.clear();
        record.extend_from_slice(&offset.to_le_bytes());
        record.extend_from_slice(&va.to_le_bytes());
        record.push(data.len() as u8);
        for (tag, (decoder, sizes)) in decoders.iter_mut().zip(&mut sizes).enumerate() {
            record.push(tag as u8);
            for length in 1..=data.len() {
                let decoded = decoder.decode_one(&data[..length], va)?;
                sizes.0[length - 1] = Some(match &decoded {
                    Decode::Instruction(insn) => insn.size,
                    Decode::Stop(_) => 0,
                });
                record.push(length as u8);
                encode_decode(&decoded, &mut record);
            }
        }
        let digest = Sha256::digest(&record);
        let [detail, probe] = sizes;
        writeln!(
            out,
            "{offset:08x}\t{va:08x}\t{}\t{digest:x}\t{detail}\t{probe}",
            data.len()
        )?;
    }
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn synthetic_selftest() {
        crate::cs::selftest(&[]).unwrap();
    }

    #[test]
    fn digest_of_raw_windows_matches_python() {
        const BASE: u32 = 0x401000;
        let raw = [
            0x64, 0x83, 0x44, 0x88, 0xfc, 0xff, 0xe8, 0xfa, 0xff, 0xff, 0xff, 0xf3, 0xc3, 0x89,
            0xd8, 0x0f,
        ];
        let mut rows = Vec::new();
        // A test-only raw reader, including one translated offset at EOF.
        write_digests(
            &mut rows,
            std::iter::once(BASE..BASE + raw.len() as u32 + 1),
            |va| {
                let offset = va - BASE;
                let remaining = &raw[offset as usize..];
                Ok((offset, &remaining[..remaining.len().min(WINDOW)]))
            },
        )
        .unwrap();
        assert_eq!(
            format!("{:x}", Sha256::digest(rows)),
            "dbbd76e014f201214087fcf0d39012dcc80198a29195cfc8e3245e18f5d7838a"
        );
    }
}
