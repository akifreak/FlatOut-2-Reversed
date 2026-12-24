mod cli;
mod view_model;
mod window;

use std::io::{self, Write};
use std::path::Path;
use std::process::ExitCode;

use fo2launcher_core::{
    flow::Channel,
    paths::{self, Dirs},
    update,
};

const NAME: &str = "FlatOut2Recomp-Launcher";
const NOTICES: &str = include_str!("../../NOTICES-crates.md");
const OWN_COMMIT: &str = env!("FO2LAUNCHER_GIT_COMMIT");

fn main() -> ExitCode {
    let args = std::env::args_os().skip(1);
    let args: Result<Vec<_>, _> = args.map(|arg| arg.into_string()).collect();
    let Ok(args) = args else {
        eprintln!("Launcher arguments must be valid Unicode.");
        return ExitCode::FAILURE;
    };
    match run(&args) {
        Ok(code) => code,
        Err(message) => {
            eprintln!("{message}");
            ExitCode::FAILURE
        }
    }
}

/// `--check-update` and `--self-update` take the same `--data-dir <dir>` as `--headless-install` (tests and the gate
/// keep every file under one root); it is removed from the arguments here.
fn update_data_dir(args: Vec<String>) -> Result<(Vec<String>, Option<String>), String> {
    if !matches!(
        args.first().map(String::as_str),
        Some("--check-update" | "--self-update")
    ) {
        return Ok((args, None));
    }
    let mut kept = Vec::with_capacity(args.len());
    let mut root = None;
    let mut options = args.into_iter();
    while let Some(flag) = options.next() {
        if flag == "--data-dir" && root.is_none() {
            root = Some(
                options
                    .next()
                    .filter(|value| !value.starts_with('-'))
                    .ok_or("--data-dir requires a folder")?,
            );
        } else {
            kept.push(flag);
        }
    }
    Ok((kept, root))
}

fn run(args: &[String]) -> Result<ExitCode, String> {
    let (args, updated_from) = updated_from(args)?;
    let (args, root) = update_data_dir(args)?;
    let dirs = match root {
        Some(root) => {
            let root = std::path::absolute(root).map_err(|error| error.to_string())?;
            Dirs::under_root(&paths::to_utf8(&root))
        }
        None => Dirs::system(),
    };
    update::recover_at_start(Path::new(&dirs.data));
    let recovery_notice = update::take_recovery_notice();
    if let Some(notice) = &recovery_notice {
        eprintln!("{notice}");
    }
    match args.first().map(String::as_str) {
        None => window::run(false, None, updated_from, recovery_notice)?,
        Some("--channel") if updated_from.is_some() && args.len() == 2 => {
            let channel = Channel::parse(&args[1]).ok_or("Expected stable or nightly")?;
            window::run(false, Some(channel), updated_from, recovery_notice)?;
        }
        Some("--version") if args.len() == 1 => {
            println!("{NAME} {} ({OWN_COMMIT})", env!("CARGO_PKG_VERSION"));
        }
        Some("--licenses") if args.len() == 1 => io::stdout()
            .lock()
            .write_all(NOTICES.as_bytes())
            .map_err(|error| error.to_string())?,
        Some("--self-check") if args.len() == 1 => cli::self_check()?,
        Some("--smoke-window") if args.len() == 1 => {
            window::run(true, None, updated_from, recovery_notice)?
        }
        Some("--headless-install") => return cli::install(&args),
        Some("--check-update" | "--self-update") if updated_from.is_none() => {
            return cli::launcher_update(&args, &dirs);
        }
        _ => {
            return Err(format!(
                "Usage: {NAME} [--version | --licenses | --self-check | --smoke-window | \
                 --headless-install --channel <stable|nightly> [--release <tag>] --game <dir> [--data-dir <dir>] | \
                 --check-update [--channel <stable|nightly>] [--release <tag>] | \
                 --self-update [--channel <stable|nightly>] [--restart]]"
            ));
        }
    }
    Ok(ExitCode::SUCCESS)
}

fn updated_from(args: &[String]) -> Result<(Vec<String>, Option<String>), String> {
    let mut args = args.iter();
    let mut old = None;
    let mut rest = Vec::new();
    while let Some(arg) = args.next() {
        if arg != "--updated-from" {
            rest.push(arg.clone());
            continue;
        }
        let commit = args
            .next()
            .filter(|commit| {
                commit.len() == 40
                    && commit
                        .bytes()
                        .all(|byte| byte.is_ascii_digit() || (b'a'..=b'f').contains(&byte))
            })
            .ok_or("--updated-from requires a full lowercase commit")?;
        if old.replace(commit.clone()).is_some() {
            return Err("--updated-from may be given only once".into());
        }
    }
    Ok((rest, old))
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn update_flags_take_a_data_dir_and_other_commands_keep_theirs() {
        let args = |list: &[&str]| list.iter().map(|a| a.to_string()).collect::<Vec<_>>();
        let (rest, root) = update_data_dir(args(&[
            "--check-update",
            "--data-dir",
            "/x",
            "--channel",
            "nightly",
        ]))
        .unwrap();
        assert_eq!(rest, args(&["--check-update", "--channel", "nightly"]));
        assert_eq!(root.as_deref(), Some("/x"));
        let install = args(&["--headless-install", "--data-dir", "/y"]);
        assert_eq!(update_data_dir(install.clone()).unwrap(), (install, None));
        assert!(update_data_dir(args(&["--self-update", "--data-dir"])).is_err());
    }

    #[test]
    fn updated_from_marks_restart_without_retaining_the_flag() {
        let old = "a".repeat(40);
        let args = [
            "--channel".into(),
            "nightly".into(),
            "--updated-from".into(),
            old.clone(),
        ];
        assert_eq!(
            updated_from(&args).unwrap(),
            (vec!["--channel".into(), "nightly".into()], Some(old))
        );
        assert!(updated_from(&args[..3]).is_err());
    }
}
