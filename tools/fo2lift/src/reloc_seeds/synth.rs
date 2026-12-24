//! Synthetic PE32 images for the R4c tests: nothing here comes from the game.
//!
//! Layout: headers 0..0x400; `.text` rva 0x1000 raw 0x400 (0x200 raw, 0x100 virtual);
//! `.rdata` rva 0x2000 raw 0x600; `.data` rva 0x3000 raw 0xa00; `.reloc` rva 0x4000 raw 0xc00.

pub const BASE: u32 = 0x40_0000;
pub const TEXT_RAW: usize = 0x400;
pub const RDATA_RAW: usize = 0x600;
pub const DATA_RAW: usize = 0xa00;
pub const RELOC_RAW: usize = 0xc00;

pub fn put(buf: &mut [u8], at: usize, bytes: &[u8]) {
    buf[at..at + bytes.len()].copy_from_slice(bytes);
}

pub fn put32(buf: &mut [u8], at: usize, value: u32) {
    put(buf, at, &value.to_le_bytes());
}

pub fn put16(buf: &mut [u8], at: usize, value: u16) {
    put(buf, at, &value.to_le_bytes());
}

/// Raw offset of an `.rdata` RVA.
pub fn rdata(rva: u32) -> usize {
    RDATA_RAW + (rva - 0x2000) as usize
}

/// A PE32 with the four sections, `kernel32!ExitProcess` plus `WS2_32` ordinal 115 imported,
/// and no relocations (`.reloc` is a section of zeros, the directory is absent).
pub fn build() -> Vec<u8> {
    let mut b = vec![0u8; 0xe00];
    put(&mut b, 0, b"MZ");
    put32(&mut b, 0x3c, 0x80);
    put(&mut b, 0x80, b"PE\0\0");
    put16(&mut b, 0x84, 0x14c);
    put16(&mut b, 0x86, 4);
    put32(&mut b, 0x88, 0x1234_5678);
    put16(&mut b, 0x94, 224);
    put16(&mut b, 0x96, 0x2102);
    let opt = 0x98;
    put16(&mut b, opt, 0x10b);
    put32(&mut b, opt + 16, 0x1000);
    put32(&mut b, opt + 28, BASE);
    put32(&mut b, opt + 32, 0x1000);
    put32(&mut b, opt + 36, 0x200);
    put32(&mut b, opt + 56, 0x5000);
    put32(&mut b, opt + 60, 0x400);
    put16(&mut b, opt + 68, 2);
    put16(&mut b, opt + 70, 0x8140);
    put32(&mut b, opt + 92, 16);
    // import directory
    put32(&mut b, opt + 96 + 8, 0x2000);
    put32(&mut b, opt + 100 + 8, 0x28);
    type Header<'a> = (&'a [u8], u32, u32, u32, u32, u32);
    let sections: [Header; 4] = [
        (b".text", 0x100, 0x1000, 0x200, 0x400, 0x6000_0020),
        (b".rdata", 0x400, 0x2000, 0x400, 0x600, 0x4000_0040),
        (b".data", 0x100, 0x3000, 0x200, 0xa00, 0xc000_0040),
        (b".reloc", 0x28, 0x4000, 0x200, 0xc00, 0x4200_0040),
    ];
    for (i, (name, vs, va, rs, ro, ch)) in sections.into_iter().enumerate() {
        let at = 0x178 + 40 * i;
        put(&mut b, at, name);
        put32(&mut b, at + 8, vs);
        put32(&mut b, at + 12, va);
        put32(&mut b, at + 16, rs);
        put32(&mut b, at + 20, ro);
        put32(&mut b, at + 36, ch);
    }
    for i in 0..0x100 {
        b[TEXT_RAW + i] = i as u8;
    }
    let d = rdata(0x2000);
    put32(&mut b, d, 0x2080);
    put32(&mut b, d + 12, 0x20c0);
    put32(&mut b, d + 16, 0x20a0);
    put32(&mut b, d + 20, 0x2090);
    put32(&mut b, d + 32, 0x20e0);
    put32(&mut b, d + 36, 0x20b0);
    for (table, value) in [
        (0x2080, 0x20d0),
        (0x20a0, 0x20d0),
        (0x2090, 0x8000_0073),
        (0x20b0, 0x8000_0073),
    ] {
        put32(&mut b, rdata(table), value);
    }
    put(&mut b, rdata(0x20c0), b"kernel32.dll\0");
    put(&mut b, rdata(0x20d0), b"\0\0ExitProcess\0");
    put(&mut b, rdata(0x20e0), b"WS2_32.dll\0");
    b
}

/// Add a base-relocation block for `page_rva` holding `entries` (`type << 12 | offset`).
pub fn with_relocs(mut b: Vec<u8>, page_rva: u32, entries: &[u16]) -> Vec<u8> {
    let size = 8 + 2 * entries.len() as u32;
    put32(&mut b, RELOC_RAW, page_rva);
    put32(&mut b, RELOC_RAW + 4, size);
    for (i, e) in entries.iter().enumerate() {
        put16(&mut b, RELOC_RAW + 8 + 2 * i, *e);
    }
    put32(&mut b, 0x98 + 96 + 8 * 5, 0x4000);
    put32(&mut b, 0x98 + 100 + 8 * 5, size);
    b
}
