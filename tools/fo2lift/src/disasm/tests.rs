use super::*;
use crate::pe::Section;
use passes::{branch_targets, clamp_extents, eh_entries, prologue_starts};

pub(super) fn section(va: u32, offset: usize, len: usize, code: bool) -> Section {
    Section {
        name: if code {
            *b".text\0\0\0"
        } else {
            *b".rdata\0\0"
        },
        virtual_address: va,
        virtual_size: len as u32,
        raw_size: len as u32,
        raw_offset: offset as u32,
        characteristics: if code { 0x20000020 } else { 0x40000040 },
    }
}

fn with_code(code: &[u8], f: impl FnOnce(&mut Disassembler<'_>)) {
    let sections = [section(0x1000, 0, code.len(), true)];
    let mut dis = Disassembler::new(FileView::new(code, 0, &sections), None).unwrap();
    f(&mut dis);
}

#[test]
fn past_padding_matches_nops_int3_masm_and_hotpatch() {
    // py: disasm32.py:1460-1492
    let mut normal = b"\xc3".to_vec();
    normal.extend([0x90; 15]);
    normal.extend(b"\x55\x8b\xec\xc3");
    normal.resize(0x200, 0x90);
    with_code(&normal, |dis| {
        for (start, want) in [
            (0x100e, 0x1010),
            (0x1001, 0x1010),
            (0x1010, 0x1010),
            (0x1000, 0x1000),
            (0x1015, 0x1015),
        ] {
            assert_eq!(dis.past_padding(start), want);
        }
    });

    let mut masm =
        b"\xc3\x8d\xa4\x24\x00\x00\x00\x00\x8d\x9b\x00\x00\x00\x00\x8b\xff\x55\x8b\xec\xc3\xc3"
            .to_vec();
    masm.extend([0xcc; 13]);
    masm.extend(b"\x8b\xff\x55\x8b\xec\xc3");
    masm.resize(0x200, 0x90);
    with_code(&masm, |dis| {
        for (start, want) in [
            (0x100e, 0x1010),
            (0x1001, 0x1010),
            (0x1008, 0x1010),
            (0x1022, 0x1022),
            (0x1015, 0x1015),
        ] {
            assert_eq!(dis.past_padding(start), want);
        }
    });
    for (after, want) in [
        (b"\x00\x10\x40\x00".repeat(8), 0x100d),
        (b"\x8b\x4c\x24\x40\xc3".to_vec(), 0x100d),
        (b"\x55\x8b\xec\xc3".to_vec(), 0x1010),
    ] {
        let mut blob = b"\x8b\xc1".repeat(5);
        blob.extend(b"\xc2\x1c\x00\x8d\x49\x00");
        blob.extend(after);
        blob.resize(0x200, 0);
        with_code(&blob, |dis| assert_eq!(dis.past_padding(0x100d), want));
    }
}

#[test]
fn prologue_scan_rewinds_a_hotpatch_prefix_and_keeps_adjacent_matches() {
    // py: disasm32.py:1494-1497
    for bytes in [
        b"\x90\x55\x8b\xec\xc3".as_slice(),
        b"\x90\x8b\xff\x55\x8b\xec\xc3",
    ] {
        assert_eq!(prologue_starts(bytes, 0x1000), HashSet::from([0x1001]));
    }
    assert_eq!(
        prologue_starts(b"\x55\x8b\xec\x55\x8b\xec", 0x1000),
        HashSet::from([0x1000, 0x1003])
    );
}

#[test]
fn body_probe_rejects_junk_and_section_end_but_accepts_window_end() {
    // py: disasm32.py:1443-1454,1499-1525
    let mut code = b"\x55\x8b\xec\x33\xc0\xc3\x8b\x44\x24\x04\xe9\x00\x00\x00\x00".to_vec();
    code.extend(b"\x0f\xff".repeat(4));
    code.resize(0x200, 0x90);
    with_code(&code, |dis| {
        for (va, window, accepted) in [
            (0x1000, 4096, true),
            (0x1006, 4096, true),
            (0x100f, 4096, false),
            (0x9000, 4096, false),
            (0x11f0, 4096, false),
            (0x1100, 16, true),
            (0x1006, 6, true),
        ] {
            assert_eq!(dis.probes_as_function_body(va, window).unwrap(), accepted);
        }
    });
}

#[test]
fn linear_scan_excludes_final_five_bytes_but_zero_is_a_raw_target() {
    let text = b"\xe8\xfb\xff\xff\xff\x90";
    let sections = [section(0, 0, text.len(), true)];
    let view = FileView::new(text, 0, &sections);
    assert!(branch_targets(&view, &text[..5], 0).is_empty());
    assert_eq!(branch_targets(&view, text, 0), HashSet::from([0]));

    let code = b"\xc3\xe8\xfa\xff\xff\xff\xeb\xf8";
    let sections = [section(0, 0, code.len(), true)];
    let mut dis = Disassembler::new(FileView::new(code, 0, &sections), None).unwrap();
    let function = dis.disassemble_function(1).unwrap().unwrap();
    assert!(function.calls_to.is_empty());
    assert!(function.blocks[&1].successors.is_empty());
    assert!(function.jump_targets.is_empty());
}

#[test]
fn eh_stubs_and_funclets_require_magic_and_scan_nonoverlapping_shapes() {
    // py: disasm32.py:1674-1689
    let mut code = vec![0; 0x2104 - 0x1000];
    let mut put = |va: usize, bytes: &[u8]| {
        let offset = va - 0x1000;
        code[offset..offset + bytes.len()].copy_from_slice(bytes);
    };
    put(0x1000, b"\xb8\x00\x20\x00\x00\xe9\x00\x00\x00\x00");
    put(0x100a, b"\xb8\x00\x21\x00\x00\xe9\x00\x00\x00\x00");
    put(
        0x2000,
        b"\x20\x05\x93\x19\x01\x00\x00\x00\x40\x20\x00\x00\x01\x00\x00\x00\x60\x20\x00\x00",
    );
    put(0x2040, b"\xff\xff\xff\xff\x80\x10\x00\x00");
    put(
        0x2060,
        b"\x00\x00\x00\x00\x00\x00\x00\x00\x01\x00\x00\x00\x01\x00\x00\x00\x80\x20\x00\x00",
    );
    put(0x208c, b"\x90\x10\x00\x00");
    put(0x2100, b"\x78\x56\x34\x12");
    with_code(&code, |dis| {
        assert_eq!(
            eh_entries(&dis.view, &(0x1000..0x1100)),
            HashSet::from([0x1000, 0x1080, 0x1090])
        );
    });

    // The second shape starts in the first match's immediate. Even though
    // the outer shape has no magic, Python's regex consumes it first.
    let code = *b"\xb8\xb8\x00\xf0\x00\xe9\xe9\x20\x05\x93\x19";
    assert_eq!(le_dword(&code[2..6]), 0xe900f000);
    let data = b"\x20\x05\x93\x19";
    let sections = [
        section(0x1000, 0, 7, true),
        section(0xe900f000, 7, data.len(), false),
    ];
    let view = FileView::new(&code, 0, &sections);
    assert!(eh_entries(&view, &(0x1000..0x1007)).is_empty());
    assert_eq!(
        eh_entries(&view, &(0x1001..0x1007)),
        HashSet::from([0x1001])
    );
}

#[test]
fn clamp_uses_next_start_and_does_not_change_blocks() {
    // py: disasm32.py:1727-1743
    let function = |address, end, entry_kind| Function {
        address,
        end,
        size: end - address,
        entry_kind,
        is_thunk: false,
        jump_targets: BTreeSet::new(),
        calls_to: BTreeSet::new(),
        blocks: BTreeMap::from([(
            address,
            Block {
                start: address,
                end,
                successors: vec![],
                is_exit: true,
            },
        )]),
    };
    let mut functions: indexmap::IndexMap<_, _> = [
        function(0x1000, 0x9000, EntryKind::Start),
        function(0x1200, 0x1300, EntryKind::Start),
        function(0x1250, 0x1280, EntryKind::Alias),
        function(0x2000, 0x2010, EntryKind::Start),
    ]
    .into_iter()
    .map(|f| (f.address, f))
    .collect();
    assert_eq!(clamp_extents(&mut functions, 0x9000), 1);
    assert_eq!(functions[&0x1000].size, 0x200);
    assert_eq!(functions[&0x1000].blocks[&0x1000].end, 0x9000);
    assert_eq!(functions[&0x1200].size, 0x100);
    assert_eq!(functions[&0x1250].size, 0x30);
    functions[&0x1000].size = 0x8000;
    functions.retain(|va, _| *va <= 0x1200);
    assert_eq!(clamp_extents(&mut functions, 0x9000), 1);
    assert_eq!(
        functions.values().map(|f| f.size).collect::<Vec<_>>(),
        [0x200, 0x100]
    );
}

#[test]
fn straight_line_continues_across_windows_and_stops_at_invalid_bytes() {
    // py: disasm32.py:1747-1762
    let mut straight = vec![0x90; 0x20];
    straight.extend(b"\xc7\x80\x00\x01\x00\x00\x20\x10\x00\x00".repeat(1300));
    straight.push(0xc3);
    let end = 0x1000 + straight.len() as u32;
    straight.resize(0x4000, 0x90);
    with_code(&straight, |dis| {
        let mut count = 0;
        let (f, _) = dis
            .decode_function(0x1000, |_, _| count += 1)
            .unwrap()
            .unwrap();
        assert_eq!(f.end, end);
        assert_eq!(count, 0x20 + 1300 + 1);
    });
    let mut code = vec![0x90; 200];
    code.extend(b"\x8b\x44\x24\x04\xc3".repeat(60));
    code.extend(b"\xff\xff\xc3");
    with_code(&code, |dis| {
        let mut got = Vec::new();
        dis.windows
            .scan(
                &dis.view,
                0x1000,
                code.len(),
                Mode::Probe,
                true,
                |va, ins| {
                    got.push((va, ins.end(va) - va));
                    true
                },
            )
            .unwrap();
        let expected = (0..200)
            .map(|i| (0x1000 + i, 1))
            .chain((0..60).flat_map(|i| [(0x10c8 + i * 5, 4), (0x10cc + i * 5, 1)]))
            .collect::<Vec<_>>();
        assert_eq!(got, expected);
        assert_eq!(got.len(), 320);
    });
}

#[test]
fn prefixed_ret_is_only_a_terminator_for_the_trailing_mnemonic_walk() {
    with_code(b"\xf3\xc3\x90\xc3", |dis| {
        let function = dis.disassemble_function(0x1000).unwrap().unwrap();
        assert_eq!(function.end, 0x1004);
    });
}
