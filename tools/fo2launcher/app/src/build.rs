use std::process::Command;

fn git(args: &[&str]) -> Option<String> {
    let output = Command::new("git").args(args).output().ok()?;
    output.status.success().then(|| {
        String::from_utf8_lossy(&output.stdout)
            .trim_end()
            .to_owned()
    })
}

fn main() {
    println!("cargo:rerun-if-env-changed=FO2LAUNCHER_GIT_COMMIT");
    let commit = std::env::var("FO2LAUNCHER_GIT_COMMIT")
        .ok()
        .or_else(|| {
            for name in ["HEAD", "packed-refs"] {
                if let Some(path) =
                    git(&["rev-parse", "--path-format=absolute", "--git-path", name])
                {
                    if std::path::Path::new(&path).is_file() {
                        println!("cargo:rerun-if-changed={path}");
                    }
                }
            }
            if let Some(reference) = git(&["symbolic-ref", "-q", "HEAD"]) {
                if let Some(path) = git(&[
                    "rev-parse",
                    "--path-format=absolute",
                    "--git-path",
                    &reference,
                ]) {
                    // This ref can be packed. Watching its path also detects a new loose ref.
                    println!("cargo:rerun-if-changed={path}");
                }
            }
            git(&["rev-parse", "HEAD"])
        })
        .unwrap_or_else(|| "unknown".into());
    assert!(
        commit == "unknown"
            || (commit.len() == 40 && commit.bytes().all(|b| b.is_ascii_hexdigit())),
        "Expected FO2LAUNCHER_GIT_COMMIT to be a full Git commit"
    );
    println!("cargo:rustc-env=FO2LAUNCHER_GIT_COMMIT={commit}");
}
