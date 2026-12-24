use std::ffi::OsString;
use std::process::ExitCode;

use fo2lift::cli::{Command, CommandError, CommandResult};
use fo2lift::cs;

// Subcommand registry: append new entries here.
const COMMANDS: &[(&str, Command)] = &[
    ("--version", version),
    ("selftest", selftest),
    ("decode-digest", cs::decode_digest),
    ("merge-seeds", fo2lift::seeds::run),
    ("catalog", fo2lift::catalog::run),
    ("jump-table-seeds", fo2lift::jumptable::run),
    ("prepare-module", fo2lift::prepare::run),
    ("reachable-filter", fo2lift::reachable::run),
    ("lift-patches", fo2lift::lift_patches::run),
    ("lw", fo2lift::lw::run),
    ("reloc-seeds", fo2lift::reloc_seeds::run),
    ("exe-profile", fo2lift::exe_profile::run),
    ("text-tables", fo2lift::text_tables::run),
    ("rtti", fo2lift::rtti::run),
    ("vtable-scan", fo2lift::vtable::run),
    ("sled-seeds", fo2lift::sled::run),
    ("data-pointer-rescue", fo2lift::rescue::run),
    ("lift", fo2lift::lift::run),
];

fn version(args: &[OsString]) -> CommandResult {
    no_args(args, "--version")?;
    let capstone = cs::version().map_or_else(
        || "unavailable".to_owned(),
        |(major, minor, patch)| format!("{major}.{minor}.{patch}"),
    );
    println!(
        "fo2lift {} (git {}; capstone {capstone})",
        env!("CARGO_PKG_VERSION"),
        env!("FO2LIFT_GIT_COMMIT"),
    );
    Ok(())
}

fn selftest(args: &[OsString]) -> CommandResult {
    no_args(args, "selftest")?;
    cs::selftest(args)
}

fn no_args(args: &[OsString], command: &str) -> CommandResult {
    if args.is_empty() {
        Ok(())
    } else {
        Err(CommandError::Usage(format!("usage: fo2lift {command}")))
    }
}

fn run(args: &[OsString]) -> CommandResult {
    if let Some((name, tail)) = args.split_first() {
        if let Some((_, command)) = COMMANDS.iter().find(|(command, _)| name == *command) {
            return command(tail);
        }
        return Err(CommandError::Usage(format!(
            "unknown subcommand: {}",
            name.to_string_lossy()
        )));
    }
    let names = COMMANDS
        .iter()
        .map(|(name, _)| *name)
        .collect::<Vec<_>>()
        .join("|");
    Err(CommandError::Usage(format!("usage: fo2lift <{names}>")))
}

fn main() -> ExitCode {
    let args: Vec<_> = std::env::args_os().skip(1).collect();
    match run(&args) {
        Ok(()) => ExitCode::SUCCESS,
        Err(CommandError::Failed(error)) => {
            eprintln!("fo2lift: {error}");
            ExitCode::from(1)
        }
        Err(CommandError::Usage(message)) => {
            eprintln!("fo2lift: {message}");
            ExitCode::from(2)
        }
    }
}
