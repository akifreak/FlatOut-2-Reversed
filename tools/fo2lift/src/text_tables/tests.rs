use super::*;
use crate::reloc_seeds::synth;

fn lines(text: &str) -> Vec<String> {
    text.split('\n').map(str::to_owned).collect()
}

#[test]
fn dword_and_index_tables_from_synthetic_units() {
    // a mapped image over base 0x400000 whose .text (virtual 0x401000) holds the tables
    let mut img = vec![0u8; 0x2000];
    // dword table at 0x401100: three case targets, then a miss, then another miss
    for (i, v) in [0x40_1200u32, 0x40_1210, 0x40_1220].into_iter().enumerate() {
        img[0x1100 + 4 * i..0x1100 + 4 * i + 4].copy_from_slice(&v.to_le_bytes());
    }
    // one code word right before the table: entry -1 close to the table is accepted
    img[0x10fc..0x1100].copy_from_slice(&0x40_1180u32.to_le_bytes());
    // index table at 0x401400, bound `cmp ..., 5` -> 6 bytes
    img[0x1400..0x1406].copy_from_slice(&[0, 1, 2, 1, 0, 2]);
    let unit = lines(
        "void f(void) {\n\
         uint32_t _jt = MEM32(eax * 4 + 0x401100);\n\
         switch (x) {\n\
         case 0x401200u: a();\n\
         case 0x401210u: b();\n\
         default: break;\n\
         case 0x401220u: late();\n\
         }\n\
         /* cmp eax, 5u */\n\
         uint8_t b = MEM8(ecx + 0x401400);\n\
         uint32_t _jt = MEM32(eax * 4 + 0x700000);\n\
         }",
    );
    let out = render_header(&img, 0x40_0000, &[("t.c".to_owned(), unit)]).unwrap();
    // the 0x401100 table has cases {401200, 401210}; entry 2 is within 0x2000 of the table
    // and in .text, so it is kept as well; entry -1 too.
    assert_eq!(out.dword_tables, 1); // 0x700000 is outside the .text range
    assert_eq!(out.index_tables, 1);
    assert_eq!(
        out.notes,
        ["skipped: no case in the table at 00700000"][..0]
    );
    let text = out.header;
    assert!(text.contains("    {0x004010fcu, 16, 0},\n"), "{text}");
    assert!(text.contains("    {0x00401400u, 6, 16},\n"), "{text}");
    assert!(text.contains("    0x80, 0x11, 0x40, 0x00, 0x00, 0x12, 0x40, 0x00, 0x10, 0x12, 0x40, 0x00, 0x20, 0x12, 0x40, 0x00, 0x00, 0x01, 0x02, 0x01, 0x00, 0x02,\n"), "{text}");
    assert!(text.ends_with("};\n}  // namespace fo2exe\n"));
}

#[test]
fn an_index_table_without_a_bound_is_an_error() {
    let unit = lines("x = MEM8(eax + 0x401400);");
    let error = render_header(&[0; 16], 0x40_0000, &[("a/recomp_0000.c".to_owned(), unit)])
        .err()
        .unwrap()
        .to_string();
    assert_eq!(
        error,
        "no bound for the index table at 00401400 (a/recomp_0000.c:1)"
    );
}

#[test]
fn units_are_read_sorted_with_universal_newlines() {
    let dir = std::env::temp_dir().join(format!("fo2lift-tt-{}", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    std::fs::write(dir.join("recomp_0001.c"), "a\r\nb\rc").unwrap();
    std::fs::write(dir.join("recomp_0000.c"), "z").unwrap();
    std::fs::write(dir.join("recomp_funcs.h"), "ignored").unwrap();
    std::fs::write(dir.join("other.c"), "ignored").unwrap();
    let units = read_units(&dir).unwrap();
    let names: Vec<_> = units
        .iter()
        .map(|(n, _)| n.rsplit('/').next().unwrap())
        .collect();
    assert_eq!(names, ["recomp_0000.c", "recomp_0001.c"]);
    assert_eq!(units[1].1, ["a", "b", "c"]);
    std::fs::remove_dir_all(&dir).unwrap();
}

#[test]
fn run_writes_the_header_for_a_synthetic_exe() {
    let dir = std::env::temp_dir().join(format!("fo2lift-tt-run-{}", std::process::id()));
    let gen = dir.join("gen");
    std::fs::create_dir_all(&gen).unwrap();
    std::fs::write(gen.join("recomp_0000.c"), "nothing here\n").unwrap();
    std::fs::write(dir.join("t.exe"), build_exe()).unwrap();
    run(&[
        OsString::from(dir.join("t.exe")),
        OsString::from(&gen),
        OsString::from(dir.join("o.h")),
    ])
    .unwrap();
    let text = std::fs::read_to_string(dir.join("o.h")).unwrap();
    assert!(text.contains(
        "constexpr TextTable kTextTables[] = {\n};\nconstexpr uint8_t kTextTableBytes[] = {\n};"
    ));
    std::fs::remove_dir_all(&dir).unwrap();
}

fn build_exe() -> Vec<u8> {
    synth::build()
}
