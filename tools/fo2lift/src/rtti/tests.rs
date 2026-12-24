use super::*;
use crate::reloc_seeds::synth::*;

/// An image with one class `CWidget` (vtable at 0x402a4 with three slots, one of them an
/// incremental-link thunk) and a derived `CBase`-less hierarchy of one base.
fn image() -> Image {
    let mut b = build();
    // .text bytes: a jmp rel32 thunk at 0x401040 to 0x401080
    put(&mut b, TEXT_RAW + 0x40, &[0xE9]);
    put32(&mut b, TEXT_RAW + 0x41, 0x80 - 0x40 - 5);
    // .rdata at rva 0x2400.. (raw RDATA_RAW + 0x400 would be out of the section); use 0x2200..
    let rd = |rva: u32| rdata(rva);
    let name = b".?AVCWidget@@\0";
    put(&mut b, rd(0x2208), name); // TD at 0x402200: vfptr, spare, name
    let td = BASE + 0x2200;
    let chd = BASE + 0x2240;
    let bca = BASE + 0x2260;
    let bcd = BASE + 0x2270;
    put32(&mut b, rd(0x2240), 0);
    put32(&mut b, rd(0x2248), 1);
    put32(&mut b, rd(0x224c), bca);
    put32(&mut b, rd(0x2260), bcd);
    put32(&mut b, rd(0x2270), td);
    let col = BASE + 0x2280;
    put32(&mut b, rd(0x2280 + 12), td);
    put32(&mut b, rd(0x2280 + 16), chd);
    // vtable: COL word, slots: thunk, plain, plain, then a non-code word
    put32(&mut b, rd(0x22a0), col);
    put32(&mut b, rd(0x22a4), 0x40_1040);
    put32(&mut b, rd(0x22a8), 0x40_1010);
    put32(&mut b, rd(0x22ac), 0x40_1020);
    put32(&mut b, rd(0x22b0), 0);
    Image::parse(b).unwrap()
}

#[test]
fn recovers_the_vtable_and_follows_the_thunk() {
    let r = recover(&image());
    assert_eq!(r.type_descriptors, 1);
    assert_eq!(r.locators, 1);
    assert_eq!(r.vtables, 1);
    assert_eq!(r.classes, 1);
    // 0x401040 is a thunk to 0x401080: the seed is the target
    assert_eq!(r.seeds, [0x40_1010, 0x40_1020, 0x40_1080]);
    assert_eq!(r.owned, 3);
}

#[test]
fn seeds_json_is_indent_one_without_a_newline() {
    assert_eq!(seeds_json(&[]), "[]");
    assert_eq!(
        seeds_json(&[0x40_1010]),
        "[\n {\n  \"address\": 4198416,\n  \"address_hex\": \"0x00401010\",\n  \"note\": \"virtual method from RTTI vtable\"\n }\n]"
    );
}

#[test]
fn an_image_without_rtti_gives_no_seeds() {
    let r = recover(&Image::parse(build()).unwrap());
    assert_eq!((r.type_descriptors, r.vtables, r.seeds.len()), (0, 0, 0));
}

#[test]
fn demangle_and_thousands() {
    assert_eq!(demangle(".?AVCBloodSplats@@"), "CBloodSplats");
    assert_eq!(demangle(".?AUPlainStruct@@"), "PlainStruct");
    assert_eq!(demangle(".?AV?$vector@H@std@@"), "vector@H@std");
    assert_eq!(demangle("?$x"), "x");
    assert_eq!(thousands(0), "0");
    assert_eq!(thousands(1234), "1,234");
    assert_eq!(thousands(1_234_567), "1,234,567");
}

#[test]
fn usage_errors() {
    let os = |v: &[&str]| v.iter().map(OsString::from).collect::<Vec<_>>();
    assert!(matches!(run(&os(&["a"])), Err(CommandError::Usage(_))));
    assert!(matches!(
        run(&os(&["--seeds", "x"])),
        Err(CommandError::Usage(_))
    ));
}
