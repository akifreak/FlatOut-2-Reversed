//! Twin of `test_linux_roots` in launcher/tests/host_test.cpp: fixture trees under a temporary fake home.
mod common_detect;
use common_detect::{has, slash, write};
use fo2launcher_core::detect::*;

fn env_for(home: &std::path::Path) -> DetectEnv<'static> {
    DetectEnv {
        home: slash(home),
        ..DetectEnv::default()
    }
}

#[test]
fn linux_roots_find_each_folder_once() {
    let tmp = tempfile::tempdir().unwrap();
    let home = tmp.path().join("home");
    std::fs::create_dir_all(&home).unwrap();
    // Steam: the default library has the game under the default name; a second library (spaces and an umlaut in its
    // path) holds it under an installdir from its manifest.
    let steam = home.join(".local/share/Steam");
    let second = tmp.path().join("Zweite Bibliothek \u{e4}");
    write(
        &steam.join("steamapps/libraryfolders.vdf"),
        &format!(
            "\"libraryfolders\"\n{{\n\"0\" {{ \"path\" \"{}\" }}\n\"1\" {{ \"path\" \"{}\" }}\n\"2\" {{ \"path\" \"{}\" }}\n}}\n",
            slash(&steam),
            slash(&second),
            slash(&tmp.path().join("gone"))
        ),
    );
    write(&steam.join("steamapps/common/FlatOut 2/FlatOut2.exe"), "x");
    write(
        &second.join("steamapps/appmanifest_2990.acf"),
        "\"AppState\" { \"appid\" \"2990\" \"installdir\" \"FO2 Moved\" }",
    );
    write(&second.join("steamapps/common/FO2 Moved/FlatOut2.exe"), "x");
    #[cfg(unix)]
    {
        std::fs::create_dir_all(home.join(".steam")).unwrap();
        // the usual link: one folder, listed once
        std::os::unix::fs::symlink(&steam, home.join(".steam/steam")).unwrap();
    }
    // GOG, Heroic, Lutris, Wine
    write(&home.join("GOG Games/FlatOut 2/FlatOut2.exe"), "x");
    write(&home.join("GOG Games/Other Game/Other.exe"), "x");
    write(&home.join("GOG Games/Nested/game/FlatOut2.exe"), "x");
    write(&home.join("Games/Heroic/FlatOut 2/FlatOut2.exe"), "x");
    write(
        &home.join("Games/flatout2-lutris/drive_c/GOG Games/FlatOut 2/FlatOut2.exe"),
        "x",
    );
    write(&home.join("Games/plain-folder/FlatOut2.exe"), "x");
    write(
        &home.join(".wine/drive_c/Program Files (x86)/GOG Galaxy/Games/FlatOut 2/FlatOut2.exe"),
        "x",
    );
    write(
        &home.join(
            "Games/Heroic/Prefixes/default/FlatOut 2/drive_c/GOG Games/FlatOut 2/FlatOut2.exe",
        ),
        "x",
    );
    // not candidates: a folder without the exe, a file where a folder belongs
    std::fs::create_dir_all(home.join("GOG Games/Empty")).unwrap();
    write(&home.join("Games/not-a-folder"), "x");

    let found = detect_games(&env_for(&home));
    assert!(has(
        &found,
        &steam.join("steamapps/common/FlatOut 2"),
        Some("Steam")
    ));
    assert!(has(
        &found,
        &second.join("steamapps/common/FO2 Moved"),
        Some("Steam")
    ));
    assert!(has(&found, &home.join("GOG Games/FlatOut 2"), Some("GOG")));
    assert!(has(
        &found,
        &home.join("GOG Games/Nested/game"),
        Some("GOG")
    ));
    assert!(has(
        &found,
        &home.join("Games/Heroic/FlatOut 2"),
        Some("Heroic")
    ));
    assert!(has(
        &found,
        &home.join("Games/plain-folder"),
        Some("Lutris")
    ));
    assert!(has(
        &found,
        &home.join("Games/flatout2-lutris/drive_c/GOG Games/FlatOut 2"),
        Some("Wine (GOG)")
    ));
    assert!(has(
        &found,
        &home.join(".wine/drive_c/Program Files (x86)/GOG Galaxy/Games/FlatOut 2"),
        Some("Wine (GOG Galaxy)")
    ));
    assert!(has(
        &found,
        &home.join("Games/Heroic/Prefixes/default/FlatOut 2/drive_c/GOG Games/FlatOut 2"),
        Some("Wine (GOG)")
    ));
    assert!(!has(&found, &home.join("GOG Games/Empty"), None));
    assert!(!has(&found, &home.join("GOG Games/Other Game"), None));
    assert_eq!(found.len(), 9, "{found:#?}"); // exactly these: each folder once, even through the symlink
    assert_eq!(found[0].source, "Steam");
}

#[test]
fn linux_xdg_data_home_elsewhere() {
    let tmp = tempfile::tempdir().unwrap();
    write(
        &tmp.path()
            .join("data/Steam/steamapps/common/FlatOut 2/FlatOut2.exe"),
        "x",
    );
    let env = DetectEnv {
        home: slash(&tmp.path().join("empty-home")),
        xdg_data_home: slash(&tmp.path().join("data")),
        ..DetectEnv::default()
    };
    let found = detect_games(&env);
    assert_eq!(found.len(), 1);
    assert!(has(
        &found,
        &tmp.path().join("data/Steam/steamapps/common/FlatOut 2"),
        Some("Steam")
    ));
}

#[test]
fn linux_flatpak_steam_and_installdir_escape() {
    // a manifest whose installdir tries to leave common/: the default name is used instead
    let tmp = tempfile::tempdir().unwrap();
    let flat = tmp
        .path()
        .join(".var/app/com.valvesoftware.Steam/.local/share/Steam");
    write(
        &flat.join("steamapps/appmanifest_2990.acf"),
        "\"AppState\" { \"installdir\" \"../../escape\" }",
    );
    write(&flat.join("steamapps/common/FlatOut 2/FlatOut2.exe"), "x");
    write(&flat.join("escape/FlatOut2.exe"), "x");
    let found = detect_games(&env_for(tmp.path()));
    assert_eq!(found.len(), 1, "{found:#?}");
    assert!(has(
        &found,
        &flat.join("steamapps/common/FlatOut 2"),
        Some("Steam")
    ));
}

#[test]
fn linux_nothing_there_no_home_unreadable_list() {
    let tmp = tempfile::tempdir().unwrap();
    let mut none = env_for(tmp.path());
    assert!(detect_games(&none).is_empty());
    none.home.clear();
    assert!(detect_games(&none).is_empty());
    write(
        &tmp.path()
            .join(".local/share/Steam/steamapps/libraryfolders.vdf"),
        "x",
    );
    std::fs::write(
        tmp.path()
            .join(".local/share/Steam/steamapps/libraryfolders.vdf"),
        b"\xff\xfe\0\0 junk",
    )
    .unwrap();
    none.home = slash(tmp.path());
    assert!(detect_games(&none).is_empty());
}
