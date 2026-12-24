use std::ffi::OsString;

use super::*;
use crate::reloc_seeds::synth::*;

fn exe() -> Vec<u8> {
    let mut b = build();
    // neg ecx; add ecx, 0x401050; jmp ecx
    put(
        &mut b,
        TEXT_RAW,
        &[0xf7, 0xd9, 0x81, 0xc1, 0x50, 0x10, 0x40, 0x00, 0xff, 0xe1],
    );
    // a sled of movsd before 0x401050, then ret
    for i in 0x40..0x50 {
        b[TEXT_RAW + i] = 0xa5;
    }
    b[TEXT_RAW + 0x50] = 0xc3;
    b
}

fn catalog() -> Catalog {
    Catalog {
        exe: "t.exe".to_owned(),
        image_base: BASE,
        code_start: 0x40_1000,
        code_end: 0x40_1200,
        functions: vec![CatalogFunction {
            address: 0x40_1000,
            end: 0x40_100a,
            size: 10,
            entry_kind: crate::disasm::EntryKind::Start,
            is_thunk: false,
            jump_targets: vec![],
            calls_to: vec![],
            blocks: vec![(0x40_1000, 0x40_100a, vec![], 1)],
        }],
    }
}

#[test]
fn finds_the_sled_before_the_add_immediate() {
    let image = Image::parse(exe()).unwrap();
    let mapped = image.mapped_view().unwrap();
    let meta = image.metadata();
    let targets = sled_targets(
        mapped.bytes(),
        meta.image_base,
        meta.catalog_code_range().unwrap(),
        &catalog(),
    )
    .unwrap();
    // 0x401040..=0x401050
    assert_eq!(targets.len(), 17);
    assert_eq!(targets.first(), Some(&0x40_1040));
    assert_eq!(targets.last(), Some(&0x40_1050));
}

#[test]
fn run_appends_sorted_functions_in_place() {
    let dir = std::env::temp_dir().join(format!("fo2lift-sled-{}", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    std::fs::write(dir.join("t.exe"), exe()).unwrap();
    crate::seeds::write(&dir.join("c.json"), &catalog(), Style::Default).unwrap();
    run(&[
        OsString::from(dir.join("t.exe")),
        OsString::from(dir.join("c.json")),
    ])
    .unwrap();
    let out: Catalog = crate::seeds::read(&dir.join("c.json")).unwrap();
    assert!(out.functions.len() > 1);
    assert!(out
        .functions
        .windows(2)
        .all(|p| p[0].address < p[1].address));
    assert_eq!(out.functions[0].address, 0x40_1000);
    assert!(out.functions.iter().any(|f| f.address == 0x40_1048));
    // a second run adds nothing and rewrites the same bytes
    let first = std::fs::read(dir.join("c.json")).unwrap();
    run(&[
        OsString::from(dir.join("t.exe")),
        OsString::from(dir.join("c.json")),
    ])
    .unwrap();
    assert_eq!(std::fs::read(dir.join("c.json")).unwrap(), first);
    std::fs::remove_dir_all(&dir).unwrap();
}

#[test]
fn other_triples_and_unparsable_immediates_are_skipped() {
    let mut b = exe();
    // neg ecx; add ecx, [eax]; jmp ecx -- no immediate
    put(&mut b, TEXT_RAW, &[0xf7, 0xd9, 0x03, 0x08, 0xff, 0xe1]);
    let image = Image::parse(b).unwrap();
    let mapped = image.mapped_view().unwrap();
    let meta = image.metadata();
    let targets = sled_targets(
        mapped.bytes(),
        meta.image_base,
        meta.catalog_code_range().unwrap(),
        &catalog(),
    )
    .unwrap();
    assert!(targets.is_empty());
}
