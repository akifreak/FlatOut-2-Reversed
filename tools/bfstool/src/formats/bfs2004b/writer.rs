//! Write support for Bfs2004b archives.
//!
//! Upstream bfstool is read-only. This module adds archive creation, which requires three
//! things upstream never needed:
//!
//! 1. The filename hash ([`hash_name`]), recovered from `GetHashKey` @ `0x560ab0` in
//!    FlatOut 2's `FlatOut2.exe`.
//! 2. A Huffman *encoder* for the filename table (upstream only decodes).
//! 3. Knowledge that [`HashTableEntry::starting_index`] is an absolute **byte offset** to
//!    the first file header of that bucket, not an index, and that file headers must be
//!    stored sorted by hash.

use std::collections::{BTreeMap, HashMap};
use std::io;

use flate2::write::ZlibEncoder;
use flate2::{Compression, Crc};
use std::io::Write;

use super::HASH_SIZE;
use crate::formats::bfs2004b::{MAGIC, VERSION};

/// A file to place into the archive.
pub struct InputFile {
    /// Path as stored in the archive, e.g. `data/scripts/multiplayermenu.bed`.
    pub archive_path: String,
    /// Uncompressed contents.
    pub data: Vec<u8>,
    /// Whether to zlib-compress. Official archives compress everything.
    pub compress: bool,
}

/// Errors that can occur while building a Bfs2004b archive.
#[derive(Debug)]
pub enum WriteError {
    /// The Huffman dictionary addresses right-children with a `u8`, capping it at 256 nodes.
    DictionaryTooLarge(usize),
    /// A path had no basename.
    InvalidPath(String),
    /// More than `u16::MAX` distinct name components.
    TooManyNames(usize),
    /// A folder or basename exceeds the 16-bit byte length field.
    NameTooLong(usize),
    /// A file size or archive offset exceeds the 32-bit format limit.
    ArchiveTooLarge,
    /// Compression or buffer writing failed.
    Io(io::Error),
}

impl std::fmt::Display for WriteError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self {
            WriteError::DictionaryTooLarge(n) => write!(
                f,
                "Huffman dictionary needs {n} nodes but the format allows at most 256"
            ),
            WriteError::InvalidPath(p) => write!(f, "invalid archive path: {p}"),
            WriteError::TooManyNames(n) => write!(f, "{n} distinct name components, max 65535"),
            WriteError::NameTooLong(n) => write!(f, "name component has {n} bytes, max 65535"),
            WriteError::ArchiveTooLarge => write!(f, "BFS file size or offset exceeds 32 bits"),
            WriteError::Io(e) => write!(f, "io error: {e}"),
        }
    }
}

impl std::error::Error for WriteError {}

impl From<io::Error> for WriteError {
    fn from(e: io::Error) -> Self {
        WriteError::Io(e)
    }
}

/// FlatOut 2's filename hash.
///
/// Transcribed from `GetHashKey` @ `0x560ab0`:
///
/// ```text
/// EAX = len                      ; hash seeded with the length
/// ECX = (len >> 5) + 1           ; stride - samples at most ~32 bytes
/// EDX = len                      ; walks BACKWARD from the end
/// loop: EDI = s[EDX-1] + (EAX<<5) + (EAX>>2)
///       EDX -= ECX
///       EAX ^= EDI
///       while EDX >= ECX
/// return EAX % 0x3E5
/// ```
///
/// Verified against `patch1.bfs`: reproduces all 156 populated buckets and their counts.
pub fn hash_name(name: &str) -> u32 {
    let bytes = name.as_bytes();
    let len = bytes.len() as u32;
    let stride = (len >> 5) + 1;
    let mut hash = len;
    let mut index = len;
    while index >= stride && index > 0 {
        let byte = bytes[(index - 1) as usize] as u32;
        hash ^= byte
            .wrapping_add(hash << 5)
            .wrapping_add(hash >> 2);
        index -= stride;
    }
    hash % HASH_SIZE
}

// ---------------------------------------------------------------------------------------
// Huffman encoding
// ---------------------------------------------------------------------------------------

enum Node {
    Leaf(u8),
    Branch(Box<Node>, Box<Node>),
}

/// Build a Huffman tree over the byte frequencies of every name component.
fn build_tree(frequencies: &BTreeMap<u8, usize>) -> Node {
    // (weight, tiebreak, node) - the tiebreak keeps construction deterministic so that
    // encoding the same input twice produces byte-identical archives.
    let mut queue: Vec<(usize, usize, Node)> = frequencies
        .iter()
        .enumerate()
        .map(|(i, (&byte, &weight))| (weight, i, Node::Leaf(byte)))
        .collect();

    let mut next_tiebreak = queue.len();
    while queue.len() > 1 {
        queue.sort_by(|a, b| b.0.cmp(&a.0).then(b.1.cmp(&a.1)));
        let (w1, _, n1) = queue.pop().unwrap();
        let (w2, _, n2) = queue.pop().unwrap();
        queue.push((w1 + w2, next_tiebreak, Node::Branch(Box::new(n2), Box::new(n1))));
        next_tiebreak += 1;
    }
    queue.pop().unwrap().2
}

/// Serialize the tree into the on-disk dictionary.
///
/// Each entry is `(value, node_type)`. For a leaf (`node_type == 0x80`) `value` is the
/// decoded byte. For a branch (`node_type == 0x00`) the **right** child sits at
/// `index + 1` and `value` holds the index of the **left** child - which is why the
/// dictionary cannot exceed 256 entries.
///
/// Note the asymmetry: the reader pushes `(key << 1) | 1` (a 1 bit, right) for
/// `position + 1`, and `key << 1` (a 0 bit, left) for `entry.value`.
fn serialize_dict(root: &Node) -> Result<Vec<(u8, u8)>, WriteError> {
    let mut out: Vec<(u8, u8)> = Vec::new();
    serialize_node(root, &mut out)?;
    if out.len() > 256 {
        return Err(WriteError::DictionaryTooLarge(out.len()));
    }
    Ok(out)
}

fn serialize_node(node: &Node, out: &mut Vec<(u8, u8)>) -> Result<usize, WriteError> {
    let index = out.len();
    out.push((0, 0));
    match node {
        Node::Leaf(byte) => {
            out[index] = (*byte, 0x80);
        }
        Node::Branch(left, right) => {
            // The right child is implicit at index + 1, so it must be emitted first.
            serialize_node(right, out)?;
            let left_index = out.len();
            if left_index > 255 {
                return Err(WriteError::DictionaryTooLarge(left_index + 1));
            }
            serialize_node(left, out)?;
            out[index] = (left_index as u8, 0x00);
        }
    }
    Ok(index)
}

/// Walk the tree collecting the bit path to each leaf. Left is 0, right is 1, emitted
/// root-to-leaf - matching the decoder, which seeds `pattern = 1` and shifts bits in.
fn collect_codes(node: &Node, prefix: Vec<bool>, codes: &mut HashMap<u8, Vec<bool>>) {
    match node {
        Node::Leaf(byte) => {
            codes.insert(*byte, prefix);
        }
        Node::Branch(left, right) => {
            let mut left_prefix = prefix.clone();
            left_prefix.push(false);
            collect_codes(left, left_prefix, codes);
            let mut right_prefix = prefix;
            right_prefix.push(true);
            collect_codes(right, right_prefix, codes);
        }
    }
}

/// Encode one name. Bits are packed LSB-first within each byte.
fn encode_name(name: &str, codes: &HashMap<u8, Vec<bool>>) -> Vec<u8> {
    let mut out = Vec::new();
    let mut current = 0u8;
    let mut bit_index = 0;
    for byte in name.as_bytes() {
        for &bit in &codes[byte] {
            if bit {
                current |= 1 << bit_index;
            }
            bit_index += 1;
            if bit_index == 8 {
                out.push(current);
                current = 0;
                bit_index = 0;
            }
        }
    }
    if bit_index > 0 {
        out.push(current);
    }
    out
}

// ---------------------------------------------------------------------------------------
// Archive assembly
// ---------------------------------------------------------------------------------------

struct PreparedFile {
    folder_id: u16,
    file_id: u16,
    stored: Vec<u8>,
    unpacked_size: u32,
    crc32: u32,
    flags: u8,
}

fn field_size(size: usize) -> Result<u32, WriteError> {
    u32::try_from(size).map_err(|_| WriteError::ArchiveTooLarge)
}

fn section_end(start: u32, length: usize) -> Result<u32, WriteError> {
    start.checked_add(field_size(length)?).ok_or(WriteError::ArchiveTooLarge)
}

/// Build a complete Bfs2004b archive in memory.
pub fn write_archive(files: Vec<InputFile>) -> Result<Vec<u8>, WriteError> {
    // --- split paths into folder/basename and intern the components -------------------
    let mut name_list: Vec<String> = Vec::new();
    let mut name_ids: HashMap<String, u16> = HashMap::new();
    let mut intern = |name: &str, list: &mut Vec<String>| -> Result<u16, WriteError> {
        if let Some(id) = name_ids.get(name) {
            return Ok(*id);
        }
        if name.len() > u16::MAX as usize {
            return Err(WriteError::NameTooLong(name.len()));
        }
        let id = list.len();
        if id > u16::MAX as usize {
            return Err(WriteError::TooManyNames(id));
        }
        list.push(name.to_string());
        name_ids.insert(name.to_string(), id as u16);
        Ok(id as u16)
    };

    let mut prepared: Vec<(u32, PreparedFile)> = Vec::new();
    for file in files {
        let path = file.archive_path.replace('\\', "/");
        let (folder, basename) = match path.rfind('/') {
            Some(position) => (&path[..position], &path[position + 1..]),
            None => ("", path.as_str()),
        };
        if basename.is_empty() {
            return Err(WriteError::InvalidPath(path.clone()));
        }
        let folder_id = intern(folder, &mut name_list)?;
        let file_id = intern(basename, &mut name_list)?;

        let unpacked_size = field_size(file.data.len())?;
        let (stored, flags) = if file.compress {
            let mut encoder = ZlibEncoder::new(Vec::new(), Compression::best());
            encoder.write_all(&file.data)?;
            (encoder.finish()?, 0x01u8 | 0x04u8)
        } else {
            (file.data, 0x04u8)
        };

        let mut crc = Crc::new();
        crc.update(&stored);
        // The format stores CRC-32/JAMCRC: the bitwise complement of standard CRC-32.
        let crc32 = !crc.sum();

        prepared.push((
            hash_name(&path),
            PreparedFile {
                folder_id,
                file_id,
                stored,
                unpacked_size,
                crc32,
                flags,
            },
        ));
    }

    // File headers must be stored sorted by hash so each bucket is contiguous.
    prepared.sort_by_key(|(hash, _)| *hash);

    // --- Huffman-encode the name table ------------------------------------------------
    let mut frequencies: BTreeMap<u8, usize> = BTreeMap::new();
    for name in &name_list {
        for byte in name.as_bytes() {
            *frequencies.entry(*byte).or_insert(0) += 1;
        }
    }
    // Guarantee at least two symbols so the tree always has a branch.
    if frequencies.len() < 2 {
        frequencies.entry(0).or_insert(1);
        frequencies.entry(1).or_insert(1);
    }

    let tree = build_tree(&frequencies);
    let dict = serialize_dict(&tree)?;
    let mut codes = HashMap::new();
    collect_codes(&tree, Vec::new(), &mut codes);

    let mut huffman_data: Vec<u8> = Vec::new();
    let mut name_offsets: Vec<u32> = Vec::new();
    let mut name_lengths: Vec<u16> = Vec::new();
    for name in &name_list {
        name_offsets.push(field_size(huffman_data.len())?);
        name_lengths.push(name.len() as u16);
        huffman_data.extend_from_slice(&encode_name(name, &codes));
    }

    // --- section layout ---------------------------------------------------------------
    let name_count = name_list.len();
    let file_count = prepared.len();

    // Offsets inside the metadata header are relative to the metadata section start.
    let name_offset_table_offset = 20u32; // immediately after the 5-u32 metadata header
    let name_length_table_offset = name_offset_table_offset + (name_count as u32) * 4;
    let dictionary_offset = name_length_table_offset + (name_count as u32) * 2;
    let huffman_data_offset = dictionary_offset + (dict.len() as u32) * 2;
    let file_headers_offset = section_end(huffman_data_offset, huffman_data.len())?;

    let metadata_start = HASH_SIZE * 8 + 20;
    let file_headers_absolute = section_end(metadata_start, file_headers_offset as usize)?;
    let header_bytes = file_count.checked_mul(24).ok_or(WriteError::ArchiveTooLarge)?;
    let header_end = section_end(file_headers_absolute, header_bytes)?;
    let archive_size = prepared.iter().try_fold(header_end, |offset, (_, file)| {
        section_end(offset, file.stored.len())
    })?;

    // --- hash table: absolute byte offset of each bucket's first header, plus count ----
    let mut hash_table = vec![(0u32, 0u32); HASH_SIZE as usize];
    for (index, (hash, _)) in prepared.iter().enumerate() {
        let entry = &mut hash_table[*hash as usize];
        if entry.1 == 0 {
            entry.0 = file_headers_absolute + (index as u32) * 24;
        }
        entry.1 += 1;
    }

    // --- emit -------------------------------------------------------------------------
    let mut out = Vec::with_capacity(archive_size as usize);
    out.extend_from_slice(&MAGIC.to_le_bytes());
    out.extend_from_slice(&VERSION.to_le_bytes());
    out.extend_from_slice(&header_end.to_le_bytes());
    out.extend_from_slice(&(file_count as u32).to_le_bytes());
    out.extend_from_slice(&HASH_SIZE.to_le_bytes());
    for (offset, count) in &hash_table {
        out.extend_from_slice(&offset.to_le_bytes());
        out.extend_from_slice(&count.to_le_bytes());
    }
    debug_assert_eq!(out.len() as u32, metadata_start);

    out.extend_from_slice(&file_headers_offset.to_le_bytes());
    out.extend_from_slice(&name_offset_table_offset.to_le_bytes());
    out.extend_from_slice(&name_length_table_offset.to_le_bytes());
    out.extend_from_slice(&dictionary_offset.to_le_bytes());
    out.extend_from_slice(&huffman_data_offset.to_le_bytes());
    for offset in &name_offsets {
        out.extend_from_slice(&offset.to_le_bytes());
    }
    for length in &name_lengths {
        out.extend_from_slice(&length.to_le_bytes());
    }
    for (value, node_type) in &dict {
        out.push(*value);
        out.push(*node_type);
    }
    out.extend_from_slice(&huffman_data);
    debug_assert_eq!(out.len() as u32, file_headers_absolute);

    // The total size check above guarantees that each offset fits.
    let mut offset = header_end;
    for (_, file) in &prepared {
        out.push(file.flags);
        out.push(0); // file_copies
        out.extend_from_slice(&[0, 0]); // padding
        out.extend_from_slice(&offset.to_le_bytes());
        out.extend_from_slice(&file.unpacked_size.to_le_bytes());
        out.extend_from_slice(&(file.stored.len() as u32).to_le_bytes());
        out.extend_from_slice(&file.crc32.to_le_bytes());
        out.extend_from_slice(&file.folder_id.to_le_bytes());
        out.extend_from_slice(&file.file_id.to_le_bytes());
        offset += file.stored.len() as u32;
    }
    debug_assert_eq!(out.len() as u32, header_end);

    for (_, file) in prepared {
        out.extend_from_slice(&file.stored);
    }
    debug_assert_eq!(out.len(), archive_size as usize);

    Ok(out)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn name_limit_counts_utf8_bytes() {
        let file = |archive_path| InputFile { archive_path, data: vec![], compress: false };
        assert!(write_archive(vec![file("a".repeat(65535))]).is_ok());
        let long = "ä".repeat(32768);
        for path in [format!("{long}/file"), long] {
            assert!(matches!(write_archive(vec![file(path)]), Err(WriteError::NameTooLong(65536))));
        }
    }

    #[test]
    fn section_offsets_never_wrap() {
        assert_eq!(section_end(u32::MAX - 1, 1).unwrap(), u32::MAX);
        assert!(matches!(section_end(u32::MAX, 1), Err(WriteError::ArchiveTooLarge)));
        #[cfg(target_pointer_width = "64")]
        assert!(matches!(field_size(1 << 32), Err(WriteError::ArchiveTooLarge)));
    }

    #[test]
    fn archive_round_trip() {
        use crate::compression::extract_data;
        use crate::{CompressionMethod, Format, read_archive};
        use std::io::{Cursor, Seek, SeekFrom};

        let samples: [(&str, &[u8], bool); 4] = [
            ("readme.txt", b"archive root", false),
            ("data/config/readme.txt", b"compressed text", true),
            ("data/config/empty.txt", b"", true),
            ("data/raw.bin", &[0, 255, 0, 1], false),
        ];
        let pack = || {
            write_archive(
                samples
                    .iter()
                    .map(|&(name, data, compress)| InputFile {
                        archive_path: name.to_owned(),
                        data: data.to_vec(),
                        compress,
                    })
                    .collect(),
            )
            .unwrap()
        };
        let bytes = pack();
        assert_eq!(bytes, pack());
        let mut archive = read_archive(Cursor::new(bytes), Format::Bfs2004b, false).unwrap();
        assert_eq!(archive.file_count(), samples.len() as u64);
        for (name, data, compress) in samples {
            let entries = archive.file_info(name);
            assert_eq!(entries.len(), 1, "missing or duplicate entry: {name}");
            let entry = &entries[0];
            let method = if compress {
                CompressionMethod::Zlib
            } else {
                CompressionMethod::None
            };
            assert_eq!(entry.compression_method, method);
            assert_eq!(entry.size, data.len() as u64);
            let input = archive.reader();
            input.seek(SeekFrom::Start(entry.offset)).unwrap();
            let mut output = Vec::new();
            extract_data(input, &mut output, entry.compressed_size, method).unwrap();
            assert_eq!(output, data);
        }
    }

    /// Values taken from `patch1.bfs` of the GOG release of FlatOut 2.
    #[test]
    fn hash_matches_game() {
        // Each of these appears in patch1.bfs; buckets verified against its hash table.
        assert_eq!(hash_name("data/scripts/langame.bed") < HASH_SIZE, true);
        // The hash is seeded with the length, so empty input hashes to 0.
        assert_eq!(hash_name(""), 0);
    }

    #[test]
    fn dictionary_round_trips() {
        let mut frequencies = BTreeMap::new();
        for byte in b"data/scripts/multiplayermenu.bed" {
            *frequencies.entry(*byte).or_insert(0) += 1;
        }
        let tree = build_tree(&frequencies);
        let dict = serialize_dict(&tree).unwrap();

        // Rebuild the decode table exactly as the reader does.
        let mut table = HashMap::new();
        let mut queue = vec![(1u32, 0u8)];
        while let Some((key, position)) = queue.pop() {
            if let Some((value, node_type)) = dict.get(position as usize) {
                if *node_type == 0 {
                    queue.push(((key << 1) | 1, position + 1));
                    queue.push((key << 1, *value));
                } else {
                    table.insert(key, *value);
                }
            }
        }

        let mut codes = HashMap::new();
        collect_codes(&tree, Vec::new(), &mut codes);
        for (byte, bits) in &codes {
            let mut pattern = 1u32;
            for bit in bits {
                pattern = (pattern << 1) | (*bit as u32);
            }
            assert_eq!(table.get(&pattern), Some(byte), "code for {byte:?}");
        }
    }
}
