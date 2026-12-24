use super::*;
use crate::reloc_seeds::synth::*;

fn vt(entries: &[u32]) -> Vtable {
    Vtable {
        address: 0,
        entries: entries.to_vec(),
        section: ".rdata".to_owned(),
    }
}

#[test]
fn filters_match_the_script() {
    let t = 0x40_1000;
    let kept = filter_vtables(vec![
        vt(&[t + 0x10, t + 0x140, t + 0x80, t + 0x300]), // real
        vt(&[t + 0x10; 4]),                              // filler
        vt(&[t + 0x10, t + 0x20, t + 0x30, t + 0x40, t + 0x50]), // stride 16
        vt(&(0..7).map(|k| t + 0x20 + 4 * k).collect::<Vec<_>>()), // adjacent
        vt(&[t + 0x10, t + 0x20, t + 0x30]),             // stride 16 but only three
    ]);
    assert_eq!(kept.len(), 2);
    assert_eq!(kept[0].entries[1], t + 0x140);
    assert_eq!(kept[1].entries.len(), 3);
}

#[test]
fn finds_runs_in_data_sections_only() {
    let mut b = build();
    // .data (raw 0xa00, 0x200 long): a run of four code pointers at 0x403010, a pair, a run
    // that leaves through a zero.
    for (i, v) in [0x40_1010u32, 0x40_1040, 0x40_1020, 0x40_1080, 0]
        .iter()
        .enumerate()
    {
        put32(&mut b, DATA_RAW + 0x10 + 4 * i, *v);
    }
    put32(&mut b, DATA_RAW + 0x40, 0x40_1010);
    put32(&mut b, DATA_RAW + 0x44, 0x40_1020);
    // .text itself holds code-looking words: skipped because it is a code section
    put32(&mut b, TEXT_RAW, 0x40_1010);
    put32(&mut b, TEXT_RAW + 4, 0x40_1020);
    put32(&mut b, TEXT_RAW + 8, 0x40_1030);
    let image = Image::parse(b).unwrap();
    let found = find_vtables(&image.file_view());
    assert_eq!(found.len(), 1);
    assert_eq!(found[0].address, 0x40_3010);
    assert_eq!(found[0].section, ".data");
    assert_eq!(found[0].entries.len(), 4);
}

#[test]
fn skipped_sections_are_not_scanned() {
    let mut b = build();
    // the section header name of .data becomes .rsrc
    put(&mut b, 0x178 + 40 * 2, b".rsrc\0\0\0");
    for (i, v) in [0x40_1010u32, 0x40_1040, 0x40_1020].iter().enumerate() {
        put32(&mut b, DATA_RAW + 4 * i, *v);
    }
    let image = Image::parse(b).unwrap();
    assert!(find_vtables(&image.file_view()).is_empty());
}

#[test]
fn seeds_json_shape_and_probe_gate() {
    assert_eq!(seeds_json(&[]), "[]");
    assert!(seeds_json(&[0x40_1010])
        .contains("\"note\": \"method from a vtable-shaped run of code pointers\""));
    // the synthetic .text counts 0,1,2.. so a decode stays valid for a while; the probe gate runs
    let mut b = build();
    for (i, v) in [0x40_1010u32, 0x40_1040, 0x40_1020].iter().enumerate() {
        put32(&mut b, DATA_RAW + 4 * i, *v);
    }
    let (vts, methods) = scan(&Image::parse(b).unwrap()).unwrap();
    assert_eq!(vts.len(), 1);
    assert!(methods.windows(2).all(|p| p[0] < p[1]));
    assert!(methods.iter().all(|m| vts[0].entries.contains(m)));
}
