use std::ffi::OsString;

use super::synth::*;
use super::*;

#[test]
fn only_highlow_entries_pointing_into_executable_sections_are_seeds() {
    let mut b = build();
    put32(&mut b, DATA_RAW, 0x40_1040);
    put32(&mut b, DATA_RAW + 4, 0x40_1010);
    put32(&mut b, DATA_RAW + 8, 0x40_2000); // .rdata: not code
    put32(&mut b, DATA_RAW + 12, 0x40_1010); // duplicate
    put32(&mut b, DATA_RAW + 16, 0x40_1020); // HIGH entry: ignored
    put32(&mut b, DATA_RAW + 20, 0x40_1100); // one past the virtual size
    let b = with_relocs(
        b,
        0x3000,
        &[0x3000, 0x3004, 0x3008, 0x300c, 0x1010, 0x3014, 0x0000],
    );
    let image = Image::parse(b).unwrap();
    let seeds = relocated_code_pointers(&image).unwrap();
    assert_eq!(
        seeds.into_iter().collect::<Vec<_>>(),
        [0x40_1010, 0x40_1040]
    );
}

#[test]
fn json_is_the_plain_dump_without_a_newline() {
    let dir = std::env::temp_dir().join(format!("fo2lift-reloc-{}", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    let mut b = build();
    put32(&mut b, DATA_RAW, 0x40_1040);
    let b = with_relocs(b, 0x3000, &[0x3000]);
    let exe = dir.join("t.exe");
    std::fs::write(&exe, b).unwrap();
    let out = dir.join("seeds.json");
    run(&[OsString::from(&exe), OsString::from(&out)]).unwrap();
    assert_eq!(
        std::fs::read_to_string(&out).unwrap(),
        r#"[{"address": 4198464, "note": "relocated code pointer"}]"#
    );
    std::fs::remove_dir_all(&dir).unwrap();
}

#[test]
fn an_image_without_relocations_gives_an_empty_list() {
    let image = Image::parse(build()).unwrap();
    assert!(relocated_code_pointers(&image).unwrap().is_empty());
}
