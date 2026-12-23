//! Twin of `test_space` in launcher/tests/host_test.cpp.
mod common_detect;
use common_detect::slash;
use fo2launcher_core::space::*;
use std::collections::HashMap;

#[derive(Default)]
struct FakeProbe {
    free: HashMap<String, u64>,
    volume: HashMap<String, String>,
}

impl SpaceProbe for FakeProbe {
    fn free_bytes(&self, path: &str) -> Option<u64> {
        self.free.get(path).copied()
    }
    fn volume_id(&self, path: &str) -> String {
        self.volume.get(path).cloned().unwrap_or_default()
    }
}

#[test]
fn space_format_bytes() {
    assert_eq!(format_bytes(8 * GIB), "8.6 GB");
    assert_eq!(format_bytes(640 * 1000 * 1000), "640 MB");
    assert_eq!(format_bytes(0), "0 MB");
}

#[test]
fn space_two_volumes() {
    let mut p = FakeProbe::default();
    p.free.insert("W".into(), 100 * GIB);
    p.free.insert("I".into(), 100 * GIB);
    p.volume.insert("W".into(), "a".into());
    p.volume.insert("I".into(), "b".into());
    let r = check_free_space("W", "I", 8 * GIB, 4 * GIB, &p);
    assert!(r.ok && r.checked && !r.same_volume);

    p.free.insert("W".into(), 5 * GIB); // work short, install fine
    let r = check_free_space("W", "I", 8 * GIB, 4 * GIB, &p);
    assert!(!r.ok);
    assert!(
        r.message.contains("work folder (W)") && r.message.contains("8.6 GB needed, 5.4 GB free"),
        "{}",
        r.message
    );
    assert!(!r.message.contains("install folder"));

    p.free.insert("I".into(), GIB); // both short: both are named
    let r = check_free_space("W", "I", 8 * GIB, 4 * GIB, &p);
    assert!(!r.ok && r.message.contains("work folder") && r.message.contains("install folder"));
}

#[test]
fn space_one_volume_adds_the_needs() {
    let mut p = FakeProbe::default();
    p.volume.insert("W".into(), "a".into());
    p.volume.insert("I".into(), "a".into());
    p.free.insert("W".into(), 11 * GIB);
    p.free.insert("I".into(), 11 * GIB);
    let r = check_free_space("W", "I", 8 * GIB, 4 * GIB, &p);
    assert!(!r.ok && r.same_volume);
    assert!(r.message.contains("same drive"));
    assert!(r.message.contains("12.9 GB together"));
    assert!(r.message.contains("only 11.8 GB is free"));
    assert!(r.message.contains("Free up about 1.1 GB"));
    assert!(check_free_space("W", "I", 6 * GIB, 4 * GIB, &p).ok); // 10 GiB < 11 GiB
    assert!(check_free_space("W", "I", 7 * GIB, 4 * GIB, &p).ok); // exactly 11 GiB fits
    assert!(!check_free_space("W", "I", 7 * GIB + 1, 4 * GIB, &p).ok); // one byte over
}

#[test]
fn space_unknown_ids_and_unreadable_space() {
    let mut p = FakeProbe::default();
    p.free.insert("W".into(), 100 * GIB);
    p.free.insert("I".into(), 100 * GIB);
    // unknown volume ids count as one volume; unreadable free space does not block
    assert!(check_free_space("W", "I", 8 * GIB, 4 * GIB, &p).same_volume);
    let r = check_free_space("W", "nowhere", 8 * GIB, 4 * GIB, &p);
    assert!(r.ok && !r.checked && r.message.contains("nowhere"));
}

#[test]
fn space_real_probe() {
    // a folder that does not exist yet is measured at its parent; two such folders share a volume
    let tmp = tempfile::tempdir().unwrap();
    let w = slash(&tmp.path().join("not/yet/work"));
    let i = slash(&tmp.path().join("install"));
    let probe = system_space_probe();
    assert!(probe.free_bytes(&w).is_some_and(|b| b > 0));
    assert!(!probe.volume_id(&w).is_empty());
    assert_eq!(probe.volume_id(&w), probe.volume_id(&i));
    let r = check_free_space(&w, &i, 1, 1, probe);
    assert!(r.ok && r.checked && r.same_volume);
    let r = check_free_space(&w, &i, u64::MAX / 4, u64::MAX / 4, probe); // far more than any disk
    assert!(!r.ok);
}
