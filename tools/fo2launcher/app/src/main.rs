mod cli;
mod view_model;
mod window;

use std::io::{self, Write};
use std::process::ExitCode;

const NAME: &str = "FlatOut2Recomp-Launcher";
const NOTICES: &str = include_str!("../../NOTICES-crates.md");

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
    match args.first().map(String::as_str) {
        None => window::run(false)?,
        Some("--version") if args.len() == 1 => {
            println!(
                "{NAME} {} ({})",
                env!("CARGO_PKG_VERSION"),
                env!("FO2LAUNCHER_GIT_COMMIT")
            );
        }
        Some("--licenses") if args.len() == 1 => io::stdout()
            .lock()
            .write_all(NOTICES.as_bytes())
            .map_err(|error| error.to_string())?,
        Some("--self-check") if args.len() == 1 => cli::self_check()?,
        Some("--smoke-window") if args.len() == 1 => window::run(true)?,
        Some("--headless-install") => return cli::install(args),
        _ => {
            return Err(format!(
                "Usage: {NAME} [--version | --licenses | --self-check | --smoke-window | \
                 --headless-install --channel <stable|nightly> [--release <tag>] --game <dir> [--data-dir <dir>]]"
            ));
        }
    }
    Ok(ExitCode::SUCCESS)
}
