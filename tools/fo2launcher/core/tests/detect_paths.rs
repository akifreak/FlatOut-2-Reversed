//! paths.cpp has no case in host_test.cpp (it is exercised through the runner and GUI tests); these are the new twins
//! for its pure parts, against a fake environment and a fake home.
mod common_detect;
use common_detect::{slash, write};
use fo2launcher_core::paths::*;
use std::collections::HashMap;

fn fake_env(pairs: &[(&str, &str)]) -> impl Fn(&str) -> Option<String> {
    let map: HashMap<String, String> = pairs
        .iter()
        .map(|(k, v)| (k.to_string(), v.to_string()))
        .collect();
    move |name| map.get(name).cloned()
}

#[test]
fn dirs_linux_xdg_and_fallbacks() {
    let env = fake_env(&[("HOME", "/home/u")]);
    let d = Dirs::from_env(&env, false);
    assert_eq!(d.config, "/home/u/.config/fo2recomp");
    assert_eq!(d.data, "/home/u/.local/share/fo2recomp");
    assert_eq!(d.cache, "/home/u/.cache/fo2recomp");
    assert_eq!(d.downloads_dir(), "/home/u/.cache/fo2recomp/downloads");
    assert_eq!(d.kits_dir(), "/home/u/.local/share/fo2recomp/kits");
    let env = fake_env(&[
        ("HOME", "/h"),
        ("XDG_CONFIG_HOME", "/c"),
        ("XDG_DATA_HOME", "/d"),
        ("XDG_CACHE_HOME", "/k"),
    ]);
    let d = Dirs::from_env(&env, false);
    assert_eq!(
        (d.config.as_str(), d.data.as_str(), d.cache.as_str()),
        ("/c/fo2recomp", "/d/fo2recomp", "/k/fo2recomp")
    );
}

#[test]
fn dirs_windows_layout_and_data_dir_root() {
    let env = fake_env(&[
        ("USERPROFILE", "C:/Users/u"),
        ("APPDATA", "C:/Users/u/AppData/Roaming"),
        ("LOCALAPPDATA", "C:/Users/u/AppData/Local"),
    ]);
    let d = Dirs::from_env(&env, true);
    assert_eq!(d.config, "C:/Users/u/AppData/Roaming/fo2recomp");
    assert_eq!(d.data, "C:/Users/u/AppData/Local/fo2recomp");
    assert_eq!(d.work_dir(), "C:/Users/u/AppData/Local/fo2recomp/work");
    assert!(d
        .downloads_dir()
        .starts_with("C:/Users/u/AppData/Local/fo2recomp/"));
    let r = Dirs::under_root("/r");
    assert_eq!(
        (r.config.as_str(), r.data.as_str(), r.cache.as_str()),
        ("/r/config", "/r/data", "/r/cache")
    );
}

#[test]
fn builder_and_kit_discovery() {
    let tmp = tempfile::tempdir().unwrap();
    let kit = tmp.path().join("kit dir \u{e4}");
    write(&kit.join("tools/release/fo2build.py"), "x");
    std::fs::create_dir_all(kit.join("a/b")).unwrap();
    let builder = slash(&kit.join("tools/release/fo2build.py"));
    assert_eq!(find_builder(&slash(&kit.join("a/b"))), builder);
    assert_eq!(find_builder(&slash(&kit)), builder);
    assert_eq!(find_builder(&slash(&tmp.path().join("nowhere"))), "");
    assert_eq!(kit_of_builder(&builder), slash(&kit));
    assert_eq!(kit_of_builder("/x/fo2build.py"), "");
    assert_eq!(kit_of_builder(""), "");
    assert_eq!(default_interpreter(&builder, false), "python3");
    assert_eq!(default_interpreter(&builder, true), "python"); // no kit python
    write(&kit.join("tools/python/python.exe"), "x");
    assert_eq!(
        default_interpreter(&builder, true),
        slash(&kit.join("tools/python/python.exe"))
    );
}

#[test]
fn settings_round_trip() {
    let tmp = tempfile::tempdir().unwrap();
    let dirs = Dirs::under_root(&slash(tmp.path()));
    let mut s = Settings {
        game: "/g \u{e4}".into(),
        work: "/w".into(),
        out: "/o".into(),
        builder: "/b".into(),
        interpreter: "py".into(),
        jobs: 4,
        stop_file: "not saved".into(),
    };
    assert!(save_settings(&dirs, &s));
    let mut back = Settings::default();
    load_settings(&dirs, &mut back);
    s.stop_file.clear();
    assert_eq!(back, s);
    // missing file or empty value keeps what is there
    let mut keep = Settings {
        game: "keep".into(),
        ..Settings::default()
    };
    load_settings(
        &Dirs::under_root(&slash(&tmp.path().join("none"))),
        &mut keep,
    );
    assert_eq!(keep.game, "keep");
    std::fs::write(
        dirs.settings_file(),
        "game=\r\nwork=/w2\r\njobs=abc\r\nnonsense\r\n",
    )
    .unwrap();
    let mut keep = Settings {
        game: "keep".into(),
        jobs: 9,
        ..Settings::default()
    };
    load_settings(&dirs, &mut keep);
    assert_eq!(
        (keep.game.as_str(), keep.work.as_str(), keep.jobs),
        ("keep", "/w2", 0)
    );
}

#[test]
fn argv_and_args() {
    let s = Settings {
        game: "g h".into(),
        out: "o".into(),
        work: "w".into(),
        builder: "b.py".into(),
        interpreter: "python3".into(),
        jobs: 0,
        stop_file: String::new(),
    };
    assert_eq!(check_args(&s), ["--game", "g h", "--check-game"]);
    assert_eq!(
        build_args(&s),
        ["--game", "g h", "--out", "o", "--work", "w"]
    );
    let s2 = Settings {
        jobs: 3,
        stop_file: "s".into(),
        ..s.clone()
    };
    assert_eq!(build_args(&s2)[6..], ["--jobs", "3", "--stop-file", "s"]);
    assert_eq!(
        builder_argv(&s, &check_args(&s)),
        ["python3", "-I", "b.py", "--game", "g h", "--check-game"]
    );
}

#[test]
fn stop_file_is_unique_and_absent() {
    let tmp = tempfile::tempdir().unwrap();
    let work = slash(&tmp.path().join("work"));
    let a = new_stop_file(&work).unwrap();
    assert!(a.starts_with(&format!("{work}/state/stop-{}-", std::process::id())));
    assert!(!std::path::Path::new(&a).exists());
    std::fs::write(&a, "").unwrap();
    let b = new_stop_file(&work).unwrap();
    assert_ne!(a, b);
    // a file where the folder belongs
    write(&tmp.path().join("blocked"), "x");
    assert!(new_stop_file(&slash(&tmp.path().join("blocked")))
        .unwrap_err()
        .contains("Cannot create the folder"));
}

#[test]
fn plausible_and_overlap() {
    let tmp = tempfile::tempdir().unwrap();
    let g = tmp.path().join("game");
    write(&g.join("FlatOut2.exe"), "x");
    assert!(game_folder_plausible(&slash(&g)));
    assert!(!game_folder_plausible(&slash(&tmp.path().join("nope"))));
    assert!(!game_folder_plausible(""));
    let (g, inner, other) = (
        slash(&g),
        slash(&tmp.path().join("game/work")),
        slash(&tmp.path().join("other")),
    );
    assert!(paths_overlap(&g, &g));
    assert!(paths_overlap(&g, &inner) && paths_overlap(&inner, &g));
    assert!(!paths_overlap(&g, &other));
    assert!(!paths_overlap(&g, &slash(&tmp.path().join("game2")))); // a name prefix is not an overlap
    assert!(!paths_overlap("", &g));
}

#[cfg(unix)]
#[test]
fn launch_game_runs_in_out_dir() {
    use std::os::unix::fs::PermissionsExt;
    let tmp = tempfile::tempdir().unwrap();
    let out = tmp.path().join("out dir");
    write(&out.join("fake.sh"), "#!/bin/sh\npwd > cwd.txt\n");
    std::fs::set_permissions(out.join("fake.sh"), std::fs::Permissions::from_mode(0o755)).unwrap();
    assert!(launch_game(&slash(&out), Some("missing"))
        .unwrap_err()
        .contains("not installed"));
    launch_game(&slash(&out), Some("fake.sh")).unwrap();
    for _ in 0..100 {
        if out.join("cwd.txt").exists() && std::fs::metadata(out.join("cwd.txt")).unwrap().len() > 0
        {
            break;
        }
        std::thread::sleep(std::time::Duration::from_millis(50));
    }
    let cwd = std::fs::read_to_string(out.join("cwd.txt")).unwrap();
    assert_eq!(
        std::path::Path::new(cwd.trim()).canonicalize().unwrap(),
        out.canonicalize().unwrap()
    );
    assert!(game_exe_path(&slash(&out)).ends_with("/fo2.x86_64"));
}
