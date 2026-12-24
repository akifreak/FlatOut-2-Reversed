mod cli;
mod view_model;
mod window;

use std::io::{self, Write};
use std::path::Path;
use std::process::ExitCode;

use fo2launcher_core::{flow::Channel, paths::Dirs, update};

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

fn run(args: &[String]) -> Result<ExitCode, String> {
    let (args, updated_from) = updated_from(args)?;
    let dirs = Dirs::system();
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
