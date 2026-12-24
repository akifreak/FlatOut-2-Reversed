use super::*;
use crate::reloc_seeds::synth::*;

#[test]
fn fnv_known_values() {
    assert_eq!(fnv(b""), 0xcbf2_9ce4_8422_2325);
    assert_eq!(fnv(b"a"), 0xaf63_dc4c_8601_ec8c);
    assert_eq!(fnv(b"foobar"), 0x8594_4171_f739_67e8);
}

#[test]
fn profile_text_for_a_synthetic_image() {
    let image = Image::parse(build()).unwrap();
    let (text, pages, imports) = render(&image);
    assert_eq!((pages, imports), (3, 2));
    let lines: Vec<&str> = text.split('\n').collect();
    assert_eq!(lines.last(), Some(&""));
    assert_eq!(
        lines[5],
        "constexpr uint32_t kTimeDateStamp = 0x12345678u, kEntryRva = 0x00001000u, kSizeOfImage = 0x00005000u;"
    );
    // .text: raw 0x200 bytes, zero-padded to one page; .reloc is skipped
    let raw = image.raw();
    let mut text_page = raw[0x400..0x600].to_vec();
    text_page.resize(0x1000, 0);
    assert_eq!(
        lines[8],
        format!(
            "    {{0x00401000u, 0x{:016x}ull, 2}},  // .text",
            fnv(&text_page)
        )
    );
    assert!(lines[9].contains("ull, 1},  // .rdata"));
    assert!(lines[10].contains("ull, 1},  // .data"));
    assert_eq!(lines[11], "};");
    assert_eq!(lines[13], "constexpr Import kImports[] = {");
    assert_eq!(
        lines[14],
        "    {0x004020a0u, \"kernel32.dll\", \"ExitProcess\"},"
    );
    assert_eq!(
        lines[15],
        "    {0x004020b0u, \"ws2_32.dll\", \"WSAStartup\"},"
    );
    assert_eq!(lines[16], "};");
    assert_eq!(lines[17], "}  // namespace fo2exe");
}
