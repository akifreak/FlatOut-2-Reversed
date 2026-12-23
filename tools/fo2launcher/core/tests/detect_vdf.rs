//! Twin of `test_vdf` in launcher/tests/host_test.cpp.
mod common_detect;
use common_detect::fixture;
use fo2launcher_core::vdf::*;

#[test]
fn vdf_modern_and_old_formats() {
    let paths = steam_library_paths(&fixture("libraryfolders_modern.vdf"));
    assert_eq!(paths, ["/home/u/.local/share/Steam", "D:\\SteamLibrary"]);
    let paths = steam_library_paths(&fixture("libraryfolders_old.vdf"));
    assert_eq!(paths, ["E:\\Games\\Steam", "/mnt/games"]);
    // Case does not matter for keys; unquoted tokens, CRLF and tabs are fine.
    let paths = steam_library_paths(&fixture("libraryfolders_unquoted_crlf.vdf"));
    assert_eq!(paths, ["/unquoted/path"]);
}

#[test]
fn vdf_malformed_input_never_crashes() {
    assert!(steam_library_paths(b"").is_empty());
    assert!(steam_library_paths(b"not a vdf file at all").is_empty());
    assert!(steam_library_paths(b"\0\x01\xff garbage \"").is_empty());
    // cut off, unterminated, stray braces: whatever was readable is kept
    assert_eq!(
        steam_library_paths(b"\"libraryfolders\" { \"0\" { \"path\" \"/a\"").len(),
        1
    );
    assert_eq!(
        steam_library_paths(b"\"libraryfolders\" { \"0\" { \"path\" \"/unterminated").len(),
        1
    );
    assert_eq!(
        steam_library_paths(b"} } \"libraryfolders\" { \"0\" { \"path\" \"/b\" } }").len(),
        1
    );
    // wrong shape
    assert!(
        steam_library_paths(b"\"libraryfolders\" { \"0\" { \"path\" { \"x\" \"y\" } } }")
            .is_empty()
    );
}

#[test]
fn vdf_depth_limit_and_tree_shape() {
    let deep = "\"k\" {".repeat(5000);
    let (_, ok) = parse_vdf(&deep);
    assert!(!ok); // depth limit, no stack overflow
    let (root, ok) = parse_vdf("\"a\" \"b\" \"c\" { \"d\" \"e\" }");
    assert!(ok);
    assert_eq!(root.children.len(), 2);
    assert_eq!(root.find("A").unwrap().value, "b");
    assert_eq!(root.find("c").unwrap().find("d").unwrap().value, "e");
}

#[test]
fn vdf_appmanifest_install_dir() {
    assert_eq!(
        steam_install_dir(&fixture("appmanifest_2990.acf")),
        "FlatOut 2"
    );
    assert_eq!(
        steam_install_dir(b"\"AppState\" { \"appid\" \"2990\" }"),
        ""
    );
    assert_eq!(steam_install_dir(b"garbage"), "");
    assert_eq!(STEAM_APP_ID, "2990");
}
