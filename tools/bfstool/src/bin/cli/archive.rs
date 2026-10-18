use std::error::Error;
use std::fs;
use std::path::{Path, PathBuf};

use clap::Parser;
use indicatif::{ProgressBar, ProgressStyle};

use bfstool::formats::bfs2004b::{InputFile, write_archive};

use super::Format;

#[derive(Parser)]
pub struct Arguments {
    /// Directory whose contents become the archive root
    input: PathBuf,
    /// BFS archive file name to create
    archive: PathBuf,
    /// BFS archive format (only bfs2004b is supported for writing)
    #[clap(short, long)]
    format: Format,
    /// Store files uncompressed instead of zlib-compressing them
    #[clap(long)]
    store: bool,
    /// Print names of archived files
    #[clap(short, long)]
    verbose: bool,
}

/// Recursively collect every file below `root`, returning archive-relative paths.
fn collect_files(root: &Path, current: &Path, out: &mut Vec<(String, PathBuf)>) -> Result<(), Box<dyn Error>> {
    let mut entries: Vec<_> = fs::read_dir(current)?.collect::<Result<_, _>>()?;
    // Sort so archive creation is reproducible across filesystems.
    entries.sort_by_key(|entry| entry.file_name());
    for entry in entries {
        let path = entry.path();
        if path.is_dir() {
            collect_files(root, &path, out)?;
        } else {
            let relative = path
                .strip_prefix(root)?
                .to_string_lossy()
                .replace('\\', "/");
            out.push((relative, path));
        }
    }
    Ok(())
}

pub fn run(arguments: Arguments) -> Result<(), Box<dyn Error>> {
    if arguments.format != Format::Bfs2004b {
        return Err("writing is currently only implemented for bfs2004b".into());
    }

    let mut found = Vec::new();
    collect_files(&arguments.input, &arguments.input, &mut found)?;

    if found.is_empty() {
        return Err(format!("no files found under {}", arguments.input.display()).into());
    }

    let bar = ProgressBar::new(found.len() as u64);
    bar.set_style(
        ProgressStyle::default_bar()
            .template("[{elapsed}] {wide_bar} [{pos}/{len}]")
            .unwrap()
            .progress_chars("##-"),
    );

    let mut files = Vec::with_capacity(found.len());
    for (archive_path, source_path) in found {
        if arguments.verbose {
            bar.println(&archive_path);
        }
        files.push(InputFile {
            data: fs::read(&source_path)?,
            archive_path,
            compress: !arguments.store,
        });
        bar.inc(1);
    }
    bar.finish_and_clear();

    let file_count = files.len();
    let bytes = write_archive(files)?;
    fs::write(&arguments.archive, &bytes)?;

    println!(
        "Archived {} files into {} ({} bytes).",
        file_count,
        arguments.archive.display(),
        bytes.len()
    );
    Ok(())
}
