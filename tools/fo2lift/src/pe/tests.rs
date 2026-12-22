//! Synthetic PE32 buffers only: nothing here comes from the game.

use super::*;

const BASE: u32 = 0x40_0000;

fn put(buf: &mut [u8], at: usize, bytes: &[u8]) {
    buf[at..at + bytes.len()].copy_from_slice(bytes);
}

fn put32(buf: &mut [u8], at: usize, value: u32) {
    put(buf, at, &value.to_le_bytes());
}

fn put16(buf: &mut [u8], at: usize, value: u16) {
    put(buf, at, &value.to_le_bytes());
}

/// Offsets: headers 0..0x400; .text rva 0x1000 raw 0x400; .rdata 0x2000 raw 0x600;
/// .data 0x3000 raw 0xa00; .reloc 0x4000 raw 0xc00.
fn rdata(rva: u32) -> usize {
    0x600 + (rva - 0x2000) as usize
}

fn build() -> Vec<u8> {
    let mut b = vec![0u8; 0xe00];
    put(&mut b, 0, b"MZ");
    put32(&mut b, 0x3c, 0x80);
    put(&mut b, 0x80, b"PE\0\0");
    put16(&mut b, 0x84, 0x14c);
    put16(&mut b, 0x86, 4); // sections
    put32(&mut b, 0x88, 0x1234_5678);
    put16(&mut b, 0x94, 224);
    put16(&mut b, 0x96, 0x2102);
    let opt = 0x98;
    put16(&mut b, opt, 0x10b);
    put32(&mut b, opt + 16, 0x1000); // entry point
    put32(&mut b, opt + 28, BASE);
    put32(&mut b, opt + 32, 0x1000);
    put32(&mut b, opt + 36, 0x200);
    put32(&mut b, opt + 56, 0x5000);
    put32(&mut b, opt + 60, 0x400);
    put16(&mut b, opt + 68, 2);
    put16(&mut b, opt + 70, 0x8140);
    put32(&mut b, opt + 92, 16);
    let dir = |b: &mut Vec<u8>, i: usize, rva: u32, size: u32| {
        put32(b, opt + 96 + 8 * i, rva);
        put32(b, opt + 100 + 8 * i, size);
    };
    dir(&mut b, 0, 0x2100, 0x60);
    dir(&mut b, 1, 0x2000, 0x3c);
    dir(&mut b, 5, 0x4000, 0x28);
    dir(&mut b, 9, 0x2200, 24);
    dir(&mut b, 10, 0x2240, 0x48);
    let sec =
        |b: &mut Vec<u8>, i: usize, name: &[u8], vs: u32, va: u32, rs: u32, ro: u32, ch: u32| {
            let at = 0x178 + 40 * i;
            put(b, at, name);
            put32(b, at + 8, vs);
            put32(b, at + 12, va);
            put32(b, at + 16, rs);
            put32(b, at + 20, ro);
            put32(b, at + 36, ch);
        };
    sec(
        &mut b,
        0,
        b".text",
        0x100,
        0x1000,
        0x200,
        0x400,
        0x6000_0020,
    );
    sec(
        &mut b,
        1,
        b".rdata",
        0x400,
        0x2000,
        0x400,
        0x600,
        0x4000_0040,
    );
    sec(
        &mut b,
        2,
        b".data",
        0x100,
        0x3000,
        0x200,
        0xa00,
        0xc000_0040,
    );
    sec(
        &mut b,
        3,
        b".reloc",
        0x28,
        0x4000,
        0x200,
        0xc00,
        0x4200_0040,
    );
    for i in 0..0x100 {
        b[0x400 + i] = i as u8; // code bytes
    }
    // imports: kernel32!ExitProcess by name, WS2_32 ordinal 115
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
    // exports: Alpha (ordinal 5), Beta (ordinal 7), unnamed ordinal 6
    let e = rdata(0x2100);
    put32(&mut b, e + 12, 0x21c0);
    put32(&mut b, e + 16, 5);
    put32(&mut b, e + 20, 3);
    put32(&mut b, e + 24, 2);
    put32(&mut b, e + 28, 0x2180);
    put32(&mut b, e + 32, 0x2190);
    put32(&mut b, e + 36, 0x2198);
    for (i, f) in [0x1010u32, 0x1020, 0x1030].into_iter().enumerate() {
        put32(&mut b, rdata(0x2180) + 4 * i, f);
    }
    put32(&mut b, rdata(0x2190), 0x21b0);
    put32(&mut b, rdata(0x2190) + 4, 0x21b8);
    put16(&mut b, rdata(0x2198), 0);
    put16(&mut b, rdata(0x2198) + 2, 2);
    put(&mut b, rdata(0x21b0), b"Alpha\0");
    put(&mut b, rdata(0x21b8), b"Beta\0");
    put(&mut b, rdata(0x21c0), b"t.dll\0");
    // TLS and load config hold VAs, each with a base relocation
    for (i, v) in [0x40_3010u32, 0x40_3020, 0x40_3030, 0x40_3040]
        .into_iter()
        .enumerate()
    {
        put32(&mut b, rdata(0x2200) + 4 * i, v);
    }
    let lc = rdata(0x2240);
    put32(&mut b, lc, 0x48);
    put32(&mut b, lc + 0x3c, 0x40_3050);
    put32(&mut b, lc + 0x40, 0x40_3060);
    put32(&mut b, lc + 0x44, 3);
    put32(&mut b, rdata(0x2300), 0x40_1010); // an ordinary relocated pointer
    put32(&mut b, 0xa00, 0x40_1010);
    put32(&mut b, 0xa04, 0x40_1020);
    put32(&mut b, 0xa08, 0x40_2000);
    // relocations
    let r = 0xc00;
    put32(&mut b, r, 0x2000);
    put32(&mut b, r + 4, 24);
    let page0 = [0x200u16, 0x204, 0x208, 0x20c, 0x27c, 0x280, 0x300];
    for (i, o) in page0.iter().enumerate() {
        put16(&mut b, r + 8 + 2 * i, 0x3000 | o);
    }
    put16(&mut b, r + 8 + 14, 0); // ABSOLUTE padding
    put32(&mut b, r + 24, 0x3000);
    put32(&mut b, r + 28, 16);
    for (i, o) in [0u16, 4, 8, 0].iter().enumerate() {
        put16(&mut b, r + 32 + 2 * i, if i == 3 { 0 } else { 0x3000 | o });
    }
    b
}

fn reloc_entry_at(b: &mut [u8], index: usize, word: u16) {
    put16(b, 0xc00 + 8 + 2 * index, word);
}

#[test]
fn parses_metadata() {
    let image = Image::parse(build()).unwrap();
    let m = image.metadata();
    assert_eq!(
        (m.image_base, m.entry_point_rva, m.machine),
        (BASE, 0x1000, 0x14c)
    );
    assert_eq!(
        (
            m.timestamp,
            m.characteristics,
            m.subsystem,
            m.dll_characteristics
        ),
        (0x1234_5678, 0x2102, 2, 0x8140)
    );
    assert_eq!(
        (
            m.section_alignment,
            m.file_alignment,
            m.size_of_image,
            m.size_of_headers
        ),
        (0x1000, 0x200, 0x5000, 0x400)
    );
    assert_eq!(m.sections.len(), 4);
    assert_eq!(m.sections[0].trimmed_name(), b".text");
    assert!(m.sections[0].is_code() && !m.sections[1].is_code());
    assert_eq!(
        m.imports,
        vec![
            Import {
                dll: b"kernel32.dll".to_vec(),
                name: Some(b"ExitProcess".to_vec()),
                ordinal: None,
                iat_rva: 0x20a0
            },
            Import {
                dll: b"WS2_32.dll".to_vec(),
                name: Some(b"WSAStartup".to_vec()),
                ordinal: Some(115),
                iat_rva: 0x20b0
            },
        ]
    );
    assert_eq!(
        m.exports,
        vec![
            Export {
                name: Some(b"Alpha".to_vec()),
                ordinal: 5,
                rva: 0x1010
            },
            Export {
                name: Some(b"Beta".to_vec()),
                ordinal: 7,
                rva: 0x1030
            },
            Export {
                name: None,
                ordinal: 6,
                rva: 0x1020
            },
        ]
    );
    assert_eq!(m.relocations.len(), 2);
    assert_eq!(
        (
            m.relocations[0].page_rva,
            m.relocations[0].block_size,
            m.relocations[0].entries.len()
        ),
        (0x2000, 24, 8)
    );
    assert_eq!(
        m.relocations[0].entries[7],
        Relocation {
            kind: 0,
            rva: 0x2000
        }
    );
    assert_eq!(
        m.relocations[0].entries[4],
        Relocation {
            kind: 3,
            rva: 0x227c
        }
    );
    assert_eq!(m.relocations[1].entries.len(), 4);
    let iat = m.iat_map();
    assert_eq!(
        iat[&(BASE + 0x20a0)],
        ("kernel32.dll".to_string(), "ExitProcess".to_string())
    );
    assert_eq!(
        iat[&(BASE + 0x20b0)],
        ("WS2_32.dll".to_string(), "WSAStartup".to_string())
    );
}

#[test]
fn ordinal_import_without_a_table_keeps_the_ordinal_name() {
    let mut b = build();
    put(&mut b, rdata(0x20e0), b"OTHER.dll\0\0");
    let image = Image::parse(b).unwrap();
    assert_eq!(image.metadata().imports[1].name, None);
    assert_eq!(
        image.metadata().iat_map()[&(BASE + 0x20b0)].1,
        "ordinal_115"
    );
    // A known DLL with an unknown ordinal gets pefile's `ord<N>`.
    let mut b = build();
    put32(&mut b, rdata(0x2090), 0x8000_7777);
    put32(&mut b, rdata(0x20b0), 0x8000_7777);
    let image = Image::parse(b).unwrap();
    assert_eq!(
        image.metadata().imports[1].name.as_deref(),
        Some(&b"ord30583"[..])
    );
}

#[test]
fn file_view_translates_only_the_start() {
    let raw = build();
    let image = Image::parse(raw.clone()).unwrap();
    let view = image.file_view();
    // code ranges are the raw size, not the virtual size
    assert_eq!(
        view.code_section_bounds(BASE + 0x1000),
        Some(BASE + 0x1000..BASE + 0x1200)
    );
    assert_eq!(
        view.code_section_bounds(BASE + 0x11ff),
        Some(BASE + 0x1000..BASE + 0x1200)
    );
    assert_eq!(view.code_section_bounds(BASE + 0x1200), None);
    assert_eq!(view.code_section_bounds(BASE + 0x2000), None);
    assert_eq!(view.file_offset(BASE + 0x1000), Some(0x400));
    assert_eq!(view.file_offset(BASE + 0x2010), Some(0x610)); // data fallback
    assert_eq!(view.file_offset(BASE + 0x5000), None);
    assert_eq!(view.file_offset(BASE - 1), None);
    // a window is contiguous raw bytes: it runs across the section end into the next one
    let across = view.read_bytes(BASE + 0x11f8, 16).unwrap();
    assert_eq!(across, &raw[0x5f8..0x608]);
    // clipped at the end of the file only, possibly empty
    assert_eq!(view.read_bytes(BASE + 0x4000 + 0x1f8, 16).unwrap().len(), 8);
    assert_eq!(view.read_bytes(BASE + 0x4000 + 0x1ff, 16).unwrap().len(), 1);
    let last = view.read_bytes(BASE + 0x41f8, 16).unwrap();
    assert_eq!(last, &raw[0xdf8..0xe00]);
    assert_eq!(view.raw_bytes().len(), 0xe00);
}

#[test]
fn bind_sections_are_not_code_ranges() {
    let sections = vec![
        Section {
            name: *b".bind\0\0\0",
            virtual_address: 0x1000,
            virtual_size: 0x100,
            raw_offset: 0x200,
            raw_size: 0x100,
            characteristics: 0x6000_0020,
        },
        Section {
            name: *b".text\0\0\0",
            virtual_address: 0x2000,
            virtual_size: 0x10,
            raw_offset: 0x300,
            raw_size: 0x100,
            characteristics: 0x2000_0000,
        },
    ];
    let raw = vec![0u8; 0x400];
    let view = FileView::new(&raw, BASE, &sections);
    assert_eq!(view.code_section_bounds(BASE + 0x1000), None);
    assert_eq!(view.file_offset(BASE + 0x1010), Some(0x210)); // still readable as data
    assert_eq!(
        view.code_section_bounds(BASE + 0x20ff),
        Some(BASE + 0x2000..BASE + 0x2100)
    );
    assert_eq!(
        view.read_bytes(BASE + 0x20ff, 8).unwrap(),
        &raw[0x3ff..0x400]
    );
    // a start inside the section whose raw offset is past the end of the file: empty, not None
    let tiny = vec![0u8; 0x100];
    let view = FileView::new(&tiny, BASE, &sections);
    assert_eq!(view.read_bytes(BASE + 0x2000, 8), Some(&[][..]));
}

#[test]
fn mapped_view_matches_the_pefile_layout() {
    let raw = build();
    let image = Image::parse(raw.clone()).unwrap();
    let mapped = image.mapped_view().unwrap();
    let bytes = mapped.bytes();
    assert_eq!(bytes.len(), 0x4200);
    assert_eq!(&bytes[..0x400], &raw[..0x400]); // the header, up to the first section's raw data
    assert!(bytes[0x400..0x1000].iter().all(|&b| b == 0)); // zero-filled gap
    assert_eq!(&bytes[0x1000..0x1200], &raw[0x400..0x600]);
    assert!(bytes[0x1200..0x2000].iter().all(|&b| b == 0));
    assert_eq!(&bytes[0x2000..0x2400], &raw[0x600..0xa00]);
    assert_eq!(&bytes[0x4000..0x4200], &raw[0xc00..0xe00]);
    assert_eq!(mapped.read_rva(0x4200, 4), Some(&[][..]));
    assert_eq!(mapped.read_rva(0x4201, 4), None);
    assert_eq!(mapped.read_rva(0x41fe, 8).unwrap().len(), 2);
    assert_eq!(
        mapped.read_bytes(BASE + 0x1000, 3).unwrap(),
        &raw[0x400..0x403]
    );
    assert_eq!(mapped.read_bytes(BASE - 1, 3), None);
    assert_eq!(mapped.image_base(), BASE);
}

fn section(name: &[u8], va: u32, vs: u32, rs: u32, ch: u32) -> Section {
    let mut n = [0u8; 8];
    n[..name.len()].copy_from_slice(name);
    Section {
        name: n,
        virtual_address: va,
        virtual_size: vs,
        raw_offset: 0x400,
        raw_size: rs,
        characteristics: ch,
    }
}

fn meta(sections: Vec<Section>, entry: u32) -> Metadata {
    Metadata {
        image_base: BASE,
        entry_point_rva: entry,
        machine: 0x14c,
        timestamp: 0,
        characteristics: 0,
        dll_characteristics: 0,
        subsystem: 0,
        section_alignment: 0x1000,
        file_alignment: 0x200,
        size_of_image: 0,
        size_of_headers: 0,
        sections,
        imports: vec![],
        exports: vec![],
        relocations: vec![],
    }
}

#[test]
fn catalog_code_range_is_the_run_holding_the_entry_point() {
    let code = 0x6000_0020;
    let data = 0xc000_0040;
    // NFSU2's shape: .text, data, a late executable section; the entry point is in .text
    let m = meta(
        vec![
            section(b".text", 0x1000, 0x382000, 0x382000, code),
            section(b".rdata", 0x383000, 0x65000, 0x65000, data),
            section(b"", 0x530000, 0x2000, 0x2000, code),
        ],
        0x35bcc7,
    );
    assert_eq!(m.catalog_code_range(), Some(BASE + 0x1000..BASE + 0x383000));
    // two adjacent code sections form one run; effective size is max(virtual, raw)
    let m = meta(
        vec![
            section(b".text", 0x1000, 0x100, 0x2000, code),
            section(b".text2", 0x3000, 0x2000, 0x10, code),
            section(b".bind", 0x5000, 0x1000, 0x1000, code),
            section(b".data", 0x6000, 0x1000, 0x1000, data),
        ],
        0x1000,
    );
    assert_eq!(m.catalog_code_range(), Some(BASE + 0x1000..BASE + 0x5000));
    // entry point in no run: the largest run, the first of equals
    let m = meta(
        vec![
            section(b".a", 0x1000, 0x1000, 0x1000, code),
            section(b".d", 0x2000, 0x1000, 0x1000, data),
            section(b".b", 0x3000, 0x1000, 0x1000, code),
        ],
        0x9000,
    );
    assert_eq!(m.catalog_code_range(), Some(BASE + 0x1000..BASE + 0x2000));
    // .rsrc and .reloc never count as code; no code at all gives None
    let m = meta(
        vec![section(b".rsrc", 0x1000, 0x1000, 0x1000, code)],
        0x1000,
    );
    assert_eq!(m.catalog_code_range(), None);
}

#[test]
fn relocation_rewrites_dwords_and_pefile_repacked_structures() {
    let raw = build();
    let image = Image::parse(raw.clone()).unwrap();
    let new_base = 0xa0_0000;
    let out = relocate::relocate(&image, new_base).unwrap();
    let diff = new_base - BASE;
    let at =
        |buf: &[u8], i: usize| u32::from_le_bytes([buf[i], buf[i + 1], buf[i + 2], buf[i + 3]]);
    assert_eq!(at(&out, 0xa00), 0x40_1010 + diff);
    assert_eq!(at(&out, 0xa04), 0x40_1020 + diff);
    assert_eq!(at(&out, 0xa08), 0x40_2000 + diff);
    assert_eq!(at(&out, rdata(0x2300)), 0x40_1010 + diff);
    for i in 0..4 {
        assert_eq!(
            at(&out, rdata(0x2200) + 4 * i),
            at(&raw, rdata(0x2200) + 4 * i) + diff
        );
    }
    assert_eq!(at(&out, rdata(0x2240) + 0x3c), 0x40_3050 + diff);
    assert_eq!(at(&out, rdata(0x2240) + 0x40), 0x40_3060 + diff);
    assert_eq!(at(&out, rdata(0x2240) + 0x44), 3); // the handler count is not an address
    assert_eq!(at(&out, 0x98 + 28), new_base);
    // pefile's `ImportData.address` setter: each lookup-table thunk now holds the VA of its IAT slot
    assert_eq!(at(&out, rdata(0x2080)), new_base + 0x20a0);
    assert_eq!(at(&out, rdata(0x2090)), new_base + 0x20b0);
    assert_eq!(at(&out, rdata(0x20a0)), at(&raw, rdata(0x20a0)));
    // everything else is untouched
    let touched: Vec<usize> = (0..raw.len()).filter(|&i| raw[i] != out[i]).collect();
    assert!(touched.iter().all(|&i| {
        (0xa00..0xa0c).contains(&i)
            || (rdata(0x2080)..rdata(0x2084)).contains(&i)
            || (rdata(0x2090)..rdata(0x2094)).contains(&i)
            || (rdata(0x2200)..rdata(0x2200) + 16).contains(&i)
            || (rdata(0x2300)..rdata(0x2300) + 4).contains(&i)
            || (rdata(0x2240) + 0x3c..rdata(0x2240) + 0x44).contains(&i)
            || (0x98 + 28..0x98 + 32).contains(&i)
    }));
}

#[test]
fn relocate_write_reopen_returns_the_new_file() {
    let dir = std::env::temp_dir().join(format!("fo2lift-pe-test-{}", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    let (src, dst) = (dir.join("src.dll"), dir.join("dst.dll"));
    std::fs::write(&src, build()).unwrap();
    let image = relocate_write_reopen(&src, 0xa0_0000, &dst).unwrap();
    assert_eq!(image.metadata().image_base, 0xa0_0000);
    assert_eq!(image.raw(), std::fs::read(&dst).unwrap());
    assert_eq!(std::fs::read(&src).unwrap(), build());
    // the relocated file's lookup tables hold VAs, which pefile skips on re-parse
    assert_eq!(image.metadata().imports.len(), 0);
    assert_eq!(image.metadata().exports.len(), 3);
    let same = relocate_write_reopen(&src, 0xa0_0000, &src).unwrap_err();
    assert!(same.to_string().contains("overwrite"), "{same}");
    std::fs::remove_dir_all(&dir).unwrap();
}

#[track_caller]
fn refusal(raw: Vec<u8>, base: Option<u32>) -> String {
    let result = Image::parse(raw).and_then(|image| match base {
        Some(base) => relocate::relocate(&image, base).map(|_| ()),
        None => Ok(()),
    });
    let Err(error) = result else {
        panic!("expected a refusal")
    };
    assert!(error.downcast_ref::<Unsupported>().is_some(), "{error}");
    error.to_string()
}

#[test]
fn refuses_outside_the_proven_feature_set() {
    let mut b = build();
    put16(&mut b, 0x98, 0x20b);
    assert!(refusal(b, None).contains("PE32"));

    let mut b = build();
    put16(&mut b, 0x84, 0x8664);
    assert!(refusal(b, None).contains("x86"));

    assert!(refusal(vec![0; 16], None).contains("MZ"));

    let mut b = build();
    reloc_entry_at(&mut b, 0, 0xa200); // type 10 (DIR64)
    assert!(refusal(b, Some(0xa0_0000)).contains("type 10"));

    let mut b = build();
    reloc_entry_at(&mut b, 0, 0x1200); // type 1 (HIGH)
    assert!(refusal(b, Some(0xa0_0000)).contains("type 1"));

    // a relocated dword inside the import thunks pefile re-packs
    let mut b = build();
    reloc_entry_at(&mut b, 0, 0x3000 | 0x0a0);
    assert!(refusal(b, Some(0xa0_0000)).contains("re-packs"));

    // inside the headers
    let mut b = build();
    reloc_entry_at(&mut b, 0, 0x3000 | 0x040);
    put32(&mut b, 0xc00, 0x0);
    assert!(refusal(b, Some(0xa0_0000)).contains("rel"));

    // a base that pushes a TLS address outside 32 bits (pefile cannot re-pack it)
    let mut b = build();
    put32(&mut b, rdata(0x2200), 0x1000);
    assert!(refusal(b, Some(0x20_0000)).contains("32 bits"));

    // thunk values that a re-parse could read as hint/name RVAs
    assert!(refusal(build(), Some(0x1000)).contains("import thunk"));
    assert!(refusal(build(), Some(0x9000_0000)).contains("import thunk"));

    // a duplicate entry in one block (pefile would stop reading the block)
    let mut b = build();
    reloc_entry_at(&mut b, 1, 0x3200);
    assert!(refusal(b, None).contains("duplicate"));

    // a forwarded export
    let mut b = build();
    put32(&mut b, rdata(0x2180), 0x2110);
    assert!(refusal(b, None).contains("forwarded"));

    // an unknown load config size
    let mut b = build();
    put32(&mut b, rdata(0x2240), 0x5c);
    assert!(refusal(b, Some(0xa0_0000)).contains("load config"));

    // bound imports
    let mut b = build();
    put32(&mut b, 0x98 + 96 + 8 * 11, 0x2000);
    assert!(refusal(b, None).contains("bound"));

    // sections that are not sector-aligned
    let mut b = build();
    put32(&mut b, 0x178 + 20, 0x401);
    assert!(refusal(b, None).contains("sector"));
}

#[test]
fn a_file_without_relocation_directory_only_gets_the_new_base() {
    let mut b = build();
    put32(&mut b, 0x98 + 100 + 8 * 5, 0); // directory size 0
    let image = Image::parse(b.clone()).unwrap();
    let out = relocate::relocate(&image, 0xa0_0000).unwrap();
    let changed: Vec<usize> = (0..b.len()).filter(|&i| b[i] != out[i]).collect();
    assert!(changed.iter().all(|&i| (0x98 + 28..0x98 + 32).contains(&i)));
}

/// Developer check against real images: `FO2LIFT_PE_REAL=<image> FO2LIFT_PE_DUMP=<out> cargo test
/// -- --ignored real_image_dump`. Writes the metadata as text plus digests (names as hex, nothing
/// else from the image); `NOTES-R1b.md` describes the matching pefile dump it is diffed against.
#[test]
#[ignore]
fn real_image_dump() {
    use sha2::{Digest, Sha256};
    use std::fmt::Write;
    let (Ok(path), Ok(out)) = (
        std::env::var("FO2LIFT_PE_REAL"),
        std::env::var("FO2LIFT_PE_DUMP"),
    ) else {
        return;
    };
    let hex = |b: &[u8]| b.iter().map(|x| format!("{x:02x}")).collect::<String>();
    let opt = |b: &Option<Vec<u8>>| b.as_ref().map_or("-".to_string(), |b| hex(b));
    let image = Image::open(Path::new(&path)).unwrap();
    let m = image.metadata();
    let mut t = String::new();
    writeln!(
        t,
        "base={:#x} entry={:#x} machine={:#x} ts={:#x} ch={:#x} dllch={:#x} sub={:#x}",
        m.image_base,
        m.entry_point_rva,
        m.machine,
        m.timestamp,
        m.characteristics,
        m.dll_characteristics,
        m.subsystem
    )
    .unwrap();
    writeln!(
        t,
        "salign={:#x} falign={:#x} soi={:#x} soh={:#x}",
        m.section_alignment, m.file_alignment, m.size_of_image, m.size_of_headers
    )
    .unwrap();
    for s in &m.sections {
        writeln!(
            t,
            "section {} {:#x} {:#x} {:#x} {:#x} {:#x}",
            hex(s.trimmed_name()),
            s.virtual_address,
            s.virtual_size,
            s.raw_offset,
            s.raw_size,
            s.characteristics
        )
        .unwrap();
    }
    for i in &m.imports {
        writeln!(
            t,
            "import {} {} {} {:#x}",
            hex(&i.dll),
            opt(&i.name),
            i.ordinal.map_or("-".to_string(), |o| o.to_string()),
            i.iat_rva
        )
        .unwrap();
    }
    for e in &m.exports {
        writeln!(t, "export {} {} {:#x}", opt(&e.name), e.ordinal, e.rva).unwrap();
    }
    for b in &m.relocations {
        let entries: Vec<String> = b
            .entries
            .iter()
            .map(|e| format!("{}:{:#x}", e.kind, e.rva))
            .collect();
        writeln!(
            t,
            "reloc {:#x} {} {}",
            b.page_rva,
            b.block_size,
            entries.join(",")
        )
        .unwrap();
    }
    let range = m
        .catalog_code_range()
        .map_or("-".to_string(), |r| format!("{:#x}-{:#x}", r.start, r.end));
    writeln!(t, "range {range}").unwrap();
    let mapped = image.mapped_view().unwrap();
    writeln!(
        t,
        "mapped {} {:x}",
        mapped.bytes().len(),
        Sha256::digest(mapped.bytes())
    )
    .unwrap();
    let view = image.file_view();
    let mut hasher = Sha256::new();
    let mut count = 0u64;
    let end = u64::from(m.image_base) + u64::from(m.size_of_image) + 0x3000;
    let mut va = u64::from(m.image_base).saturating_sub(0x100);
    while va < end {
        let v = va as u32;
        let bounds = view
            .code_section_bounds(v)
            .map_or("-".to_string(), |r| format!("{:#x}-{:#x}", r.start, r.end));
        let bytes = view
            .read_bytes(v, 16)
            .map_or("-".to_string(), |b| format!("{:x}", Sha256::digest(b)));
        hasher.update(format!("{v:x} {bounds} {bytes}\n"));
        count += 1;
        va += 0x37;
    }
    writeln!(t, "fileview {count} {:x}", hasher.finalize()).unwrap();
    std::fs::write(out, t).unwrap();
}

/// Developer check: `FO2LIFT_PE_REAL=<dll> FO2LIFT_PE_BASE=<base> FO2LIFT_PE_DUMP=<out>` writes the
/// relocated copy to `<out>`; compare it with `prepare_module.py`'s output byte for byte.
#[test]
#[ignore]
fn real_relocate() {
    let (Ok(path), Ok(out), Ok(base)) = (
        std::env::var("FO2LIFT_PE_REAL"),
        std::env::var("FO2LIFT_PE_DUMP"),
        std::env::var("FO2LIFT_PE_BASE"),
    ) else {
        return;
    };
    let base = u32::from_str_radix(base.trim_start_matches("0x"), 16).unwrap();
    let image = relocate_write_reopen(Path::new(&path), base, Path::new(&out)).unwrap();
    assert_eq!(image.metadata().image_base, base);
}

#[test]
fn open_accepts_the_relocated_shape_and_still_refuses_malformed_files() {
    let dir = std::env::temp_dir().join(format!("fo2lift-pe-open-{}", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    // prepare-module's output shape: relocated by pefile's rules, then opened with `Image::open`
    let relocated = relocate::relocate(&Image::parse(build()).unwrap(), 0xa0_0000).unwrap();
    let path = dir.join("relocated.dll");
    std::fs::write(&path, &relocated).unwrap();
    let image = Image::open(&path).unwrap();
    assert_eq!(image.metadata().image_base, 0xa0_0000);
    assert!(image.metadata().imports.is_empty());
    assert_eq!(image.metadata().exports.len(), 3);
    assert_eq!(image.metadata().relocations.len(), 2);
    assert_eq!(
        Image::parse(relocated.clone()).unwrap().metadata(),
        image.metadata()
    );

    // an unreadable lookup table that is not the relocated shape stays refused
    let mut broken = relocated.clone();
    put32(&mut broken, rdata(0x2080), 0x00a0_20a4);
    assert!(refusal(broken, None).contains("neither"));
    let mut broken = relocated.clone();
    put32(&mut broken, rdata(0x2090), 0x7fff_0000);
    assert!(refusal(broken, None).contains("neither"));
    // other damage is refused as before
    assert!(refusal(relocated[..0x300].to_vec(), None).contains("past the end"));
    let mut broken = relocated;
    put16(&mut broken, 0x98, 0x20b);
    assert!(refusal(broken, None).contains("PE32"));
    std::fs::remove_dir_all(&dir).unwrap();
}
