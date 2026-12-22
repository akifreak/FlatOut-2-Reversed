//! Exit codes of the binary (0 / 1 / 2), through the real process.
use std::process::Command;

fn run(args: &[&str]) -> (i32, String, String) {
    let out = Command::new(env!("CARGO_BIN_EXE_fo2lift"))
        .args(args)
        .output()
        .unwrap();
    (
        out.status.code().unwrap(),
        String::from_utf8_lossy(&out.stdout).into_owned(),
        String::from_utf8_lossy(&out.stderr).into_owned(),
    )
}

#[test]
fn version_is_one_line() {
    let (code, out, _) = run(&["--version"]);
    assert_eq!(code, 0);
    assert!(
        out.starts_with("fo2lift ") && out.ends_with(")\n") && out.lines().count() == 1,
        "{out}"
    );
    assert!(out.contains("; capstone "));
}

#[test]
fn usage_errors_exit_2() {
    assert_eq!(run(&[]).0, 2);
    assert_eq!(run(&["no-such-command"]).0, 2);
    assert_eq!(run(&["--version", "extra"]).0, 2);
    assert_eq!(run(&["selftest", "extra"]).0, 2);
}
