//! Twin of `test_windows_logic` in launcher/tests/host_test.cpp: the Windows rules with a fake registry.
mod common_detect;
use common_detect::{has, slash, write};
use fo2launcher_core::detect::*;
use std::collections::HashMap;

#[derive(Default)]
struct FakeRegistry {
    values: HashMap<String, String>, // "<hive>|<key>|<value>"
    keys: HashMap<String, Vec<String>>,
}

fn name(h: Hive, key: &str, value: &str) -> String {
    format!(
        "{}|{key}|{value}",
        if h == Hive::CurrentUser { "U" } else { "M" }
    )
}

impl Registry for FakeRegistry {
    fn read_string(&self, h: Hive, key: &str, value: &str) -> Option<String> {
        self.values.get(&name(h, key, value)).cloned()
    }
    fn subkeys(&self, h: Hive, key: &str) -> Vec<String> {
        self.keys
            .get(&name(h, key, ""))
            .cloned()
            .unwrap_or_default()
    }
}

#[test]
fn windows_logic_with_a_fake_registry() {
    let tmp = tempfile::tempdir().unwrap();
    let t = tmp.path();
    let steam = t.join("Steam");
    write(
        &steam.join("steamapps/libraryfolders.vdf"),
        &format!(
            "\"libraryfolders\" {{ \"0\" {{ \"path\" \"{}\" }} \"1\" {{ \"path\" \"{}\" }} }}",
            slash(&steam),
            slash(&t.join("D Lib"))
        ),
    );
    write(&steam.join("steamapps/common/FlatOut 2/FlatOut2.exe"), "x");
    write(
        &t.join("D Lib/steamapps/appmanifest_2990.acf"),
        "\"AppState\" { \"installdir\" \"FlatOut2Custom\" }",
    );
    write(
        &t.join("D Lib/steamapps/common/FlatOut2Custom/FlatOut2.exe"),
        "x",
    );
    write(&t.join("GOG/one/FlatOut2.exe"), "x");
    write(&t.join("GOG/two/Other.exe"), "x");
    write(&t.join("PF/GOG Galaxy/Games/FlatOut 2/FlatOut2.exe"), "x");
    write(
        &t.join("PF/Steam/steamapps/common/FlatOut 2/FlatOut2.exe"),
        "x",
    );

    let mut reg = FakeRegistry::default();
    reg.values.insert(
        name(Hive::CurrentUser, "Software\\Valve\\Steam", "SteamPath"),
        slash(&steam),
    );
    let games = "SOFTWARE\\WOW6432Node\\GOG.com\\Games";
    reg.keys.insert(
        name(Hive::LocalMachine, games, ""),
        vec!["1207658930".into(), "1207658931".into(), "9999".into()],
    );
    reg.values.insert(
        name(Hive::LocalMachine, &format!("{games}\\1207658930"), "path"),
        slash(&t.join("GOG/one")),
    );
    // no FlatOut2.exe: not a candidate
    reg.values.insert(
        name(Hive::LocalMachine, &format!("{games}\\1207658931"), "path"),
        slash(&t.join("GOG/two")),
    );
    // 9999 has no path value at all

    let env = DetectEnv {
        windows: true,
        registry: Some(&reg),
        windows_program_dirs: vec![slash(&t.join("PF"))],
        ..DetectEnv::default()
    };
    let found = detect_games(&env);
    assert!(has(
        &found,
        &steam.join("steamapps/common/FlatOut 2"),
        Some("Steam")
    ));
    assert!(has(
        &found,
        &t.join("D Lib/steamapps/common/FlatOut2Custom"),
        Some("Steam")
    ));
    assert!(has(&found, &t.join("GOG/one"), Some("GOG")));
    assert!(has(
        &found,
        &t.join("PF/GOG Galaxy/Games/FlatOut 2"),
        Some("GOG")
    ));
    assert!(has(
        &found,
        &t.join("PF/Steam/steamapps/common/FlatOut 2"),
        Some("Steam")
    ));
    assert!(!has(&found, &t.join("GOG/two"), None));
    assert_eq!(found.len(), 5, "{found:#?}");

    // The HKLM fallback for Steam, and an empty registry with no program folders
    let mut reg2 = FakeRegistry::default();
    reg2.values.insert(
        name(
            Hive::LocalMachine,
            "SOFTWARE\\WOW6432Node\\Valve\\Steam",
            "InstallPath",
        ),
        slash(&steam),
    );
    let mut env2 = DetectEnv {
        windows: true,
        registry: Some(&reg2),
        ..DetectEnv::default()
    };
    assert_eq!(detect_games(&env2).len(), 2); // both libraries of that Steam's list
    let empty = FakeRegistry::default();
    env2.registry = Some(&empty);
    assert!(detect_games(&env2).is_empty());
    env2.registry = None;
    assert!(detect_games(&env2).is_empty());
}

#[test]
fn empty_registry_holds_nothing() {
    assert!(make_system_registry()
        .subkeys(Hive::CurrentUser, "Software\\fo2recomp_no_such_key")
        .is_empty());
    assert!(make_system_registry()
        .read_string(Hive::CurrentUser, "Software\\fo2recomp_no_such_key", "x")
        .is_none());
}

// The real Windows registry class (the C++ `test_real_registry`): a key this test creates and deletes needs a
// registry writer, which std does not have. The windows job covers the read paths through `empty_registry_holds_nothing`
// and the detection above; see NOTES-L1a.md.
