use std::ffi::OsString;

use super::*;
use crate::reloc_seeds::synth::*;

/// Relocations: .data page 0x3000 (type 3 unless noted) and .text page 0x1000.
fn exe() -> Vec<u8> {
    let mut b = build();
    // .text bytes before the targets
    b[TEXT_RAW + 0x3f] = 0xCC; // padding before 0x401040
    b[TEXT_RAW + 0xbf] = 0xC3; // ret before 0x4010c0
    b[TEXT_RAW + 0xcf] = 0x10; // not a function start before 0x4010d0
                               // data pointers
    put32(&mut b, DATA_RAW, 0x40_1040); // wanted (held in data)
    put32(&mut b, DATA_RAW + 4, 0x40_1080); // already a function
    put32(&mut b, DATA_RAW + 8, 0x40_2000); // not code
    put32(&mut b, DATA_RAW + 12, 0x40_1020); // HIGH entry below: ignored
    put32(&mut b, DATA_RAW + 0x10, 0x40_10a0); // jump table entries
    put32(&mut b, DATA_RAW + 0x14, 0x40_10b0);
    // pointers held in .text
    put32(&mut b, TEXT_RAW + 0xf0, 0x40_10c0); // after a ret: wanted
    put32(&mut b, TEXT_RAW + 0xf4, 0x40_10d0); // after plain code: no
    let data_page: [u16; 7] = [0x3000, 0x3004, 0x3008, 0x1000 | 0x00c, 0x3010, 0x3014, 0];
    let text_page: [u16; 2] = [0x3000 | 0xf0, 0x3000 | 0xf4];
    let mut at = RELOC_RAW;
    for (page, entries) in [(0x3000u32, &data_page[..]), (0x1000, &text_page[..])] {
        let size = 8 + 2 * entries.len() as u32;
        put32(&mut b, at, page);
        put32(&mut b, at + 4, size);
        for (i, e) in entries.iter().enumerate() {
            put16(&mut b, at + 8 + 2 * i, *e);
        }
        at += size as usize;
    }
    put32(&mut b, 0x98 + 96 + 8 * 5, 0x4000);
    put32(&mut b, 0x98 + 100 + 8 * 5, (at - RELOC_RAW) as u32);
    b
}

type Parts = (crate::pe::MappedView, Vec<(u32, u16)>, Vec<(i64, i64)>);

fn pe_of(image: &Image) -> Parts {
    let meta = image.metadata();
    let relocs = meta
        .relocations
        .iter()
        .flat_map(|b| b.entries.iter().map(|e| (e.rva, e.kind)))
        .collect();
    let code = meta
        .sections
        .iter()
        .filter(|s| s.characteristics & 0x2000_0000 != 0)
        .map(|s| {
            (
                i64::from(s.virtual_address),
                i64::from(s.virtual_address + s.virtual_size),
            )
        })
        .collect();
    (image.mapped_view().unwrap(), relocs, code)
}

#[test]
fn wanted_follows_the_script_rules() {
    let image = Image::parse(exe()).unwrap();
    let (mapped, relocs, code) = pe_of(&image);
    let pe = Pe {
        img: mapped.bytes(),
        base: BASE,
        relocs,
        code,
    };
    let known = HashSet::from([0x40_1080]);
    let tables = BTreeSet::from([0x3010]);
    let got = wanted(&pe, &known, &tables).unwrap();
    assert_eq!(got.into_iter().collect::<Vec<_>>(), [0x40_1040, 0x40_10c0]);
    // without the jump table seeds its two entries are wanted as well
    let got = wanted(&pe, &known, &BTreeSet::new()).unwrap();
    assert_eq!(got.len(), 4);
}

#[test]
fn jump_table_sources_become_rvas() {
    let dir = std::env::temp_dir().join(format!("fo2lift-resc-t-{}", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    std::fs::write(
        dir.join("j.json"),
        r#"[{"address": 1, "source": "jump table 00403010 via 004063fe"}, {"address": 2, "source": "jump table 0x403010 via 1"}]"#,
    )
    .unwrap();
    assert_eq!(
        read_tables(&dir.join("j.json"), BASE).unwrap(),
        BTreeSet::from([0x3010])
    );
    assert!(read_tables(&dir.join("none.json"), BASE)
        .unwrap()
        .is_empty());
    std::fs::remove_dir_all(&dir).unwrap();
}

#[test]
fn run_appends_in_place_and_reads_the_neighbouring_jump_table_file() {
    let dir = std::env::temp_dir().join(format!("fo2lift-resc-{}", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    std::fs::write(dir.join("t.exe"), exe()).unwrap();
    std::fs::write(
        dir.join("jumptable_seeds.json"),
        r#"[{"address": 1, "source": "jump table 00403010 via 004063fe"}]"#,
    )
    .unwrap();
    let empty = crate::catalog::Catalog {
        exe: "t.exe".to_owned(),
        image_base: BASE,
        code_start: 0x40_1000,
        code_end: 0x40_1200,
        functions: vec![],
    };
    crate::seeds::write(&dir.join("c.json"), &empty, Style::Default).unwrap();
    run(&[
        OsString::from(dir.join("t.exe")),
        OsString::from(dir.join("c.json")),
    ])
    .unwrap();
    let out: crate::catalog::Catalog = crate::seeds::read(&dir.join("c.json")).unwrap();
    assert!(out
        .functions
        .windows(2)
        .all(|p| p[0].address < p[1].address));
    assert!(out
        .functions
        .iter()
        .all(|f| [0x40_1040, 0x40_1080, 0x40_10c0].contains(&f.address)));
    std::fs::remove_dir_all(&dir).unwrap();
}
