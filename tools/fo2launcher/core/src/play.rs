//! Play: the install's exe, working directory `<out>`, no arguments, the launcher's environment.
//! Owner: L1b (port of `launch_game` in `launcher/src/paths.cpp`).

use std::path::{Path, PathBuf};
use std::process::{Command, Stdio};

use crate::flow::{ErrorKind, FlowError};

/// `fo2.x86_64` on Linux, `FlatOut2.exe` on Windows.
pub fn game_exe_name() -> &'static str {
    if cfg!(windows) {
        "FlatOut2.exe"
    } else {
        "fo2.x86_64"
    }
}

/// `<out>/<game exe>`.
pub fn game_exe_path(out: &Path) -> PathBuf {
    out.join(game_exe_name())
}

/// Start the installed game detached: working directory `out`, no arguments, the launcher's environment.
/// `exe_name` replaces the platform's name (tests). The error is a plain sentence.
pub fn launch_game(out: &Path, exe_name: Option<&str>) -> Result<(), FlowError> {
    let exe = out.join(exe_name.unwrap_or(game_exe_name()));
    if out.as_os_str().is_empty() || !exe.is_file() {
        return Err(FlowError::new(
            ErrorKind::Game,
            format!(
                "The game is not installed yet: {} does not exist.",
                exe.display()
            ),
        ));
    }
    let mut command = Command::new(&exe);
    command
        .current_dir(out)
        .stdin(Stdio::null())
        .stdout(Stdio::null())
        .stderr(Stdio::null());
    #[cfg(unix)]
    {
        use std::os::unix::process::CommandExt;
        command.process_group(0); // the launcher's Ctrl+C is not the game's
    }
    #[cfg(windows)]
    {
        use std::os::windows::process::CommandExt;
        command.creation_flags(0x0000_0008 | 0x0000_0200); // DETACHED_PROCESS | CREATE_NEW_PROCESS_GROUP
    }
    let mut child = command
        .spawn()
        .map_err(|e| FlowError::new(ErrorKind::Game, format!("Cannot start the game: {e}")))?;
    // Reap it when it ends, so it never lingers as a zombie while the launcher is open.
    std::thread::spawn(move || {
        let _ = child.wait();
    });
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn missing_game_is_a_plain_error() {
        let dir = tempfile::tempdir().unwrap();
        let err = launch_game(dir.path(), None).unwrap_err();
        assert_eq!(err.kind, ErrorKind::Game);
        assert!(err.message.contains("not installed"));
        assert!(game_exe_path(Path::new("x"))
            .to_string_lossy()
            .contains(game_exe_name()));
    }

    #[cfg(unix)]
    #[test]
    fn starts_in_out_without_arguments() {
        use std::os::unix::fs::PermissionsExt;
        let dir = tempfile::Builder::new()
            .prefix("spiele mit leerzeichen ö")
            .tempdir()
            .unwrap();
        let exe = dir.path().join("fake-game.sh");
        std::fs::write(&exe, "#!/bin/sh\n{ pwd; echo \"args=$#\"; } > record.txt\n").unwrap();
        std::fs::set_permissions(&exe, std::fs::Permissions::from_mode(0o755)).unwrap();
        launch_game(dir.path(), Some("fake-game.sh")).unwrap();
        let record = dir.path().join("record.txt");
        for _ in 0..400 {
            if std::fs::read_to_string(&record).is_ok_and(|t| t.lines().count() == 2) {
                break;
            }
            std::thread::sleep(std::time::Duration::from_millis(10));
        }
        let text = std::fs::read_to_string(&record).unwrap();
        let mut lines = text.lines();
        let cwd = std::fs::canonicalize(lines.next().unwrap()).unwrap();
        assert_eq!(cwd, std::fs::canonicalize(dir.path()).unwrap());
        assert_eq!(lines.next(), Some("args=0"));
    }
}
