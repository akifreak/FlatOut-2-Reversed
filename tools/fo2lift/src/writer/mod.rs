//! Owner: R6. The unit writer of `run_lift.py` (units of 400 functions, `funcs.h`, dispatch, imports, stats). Called by `lift`.

use std::cmp::Reverse;
use std::collections::{BTreeMap, BTreeSet};
use std::fmt::Write as _;
use std::fs;
use std::io::ErrorKind;
use std::path::{Path, PathBuf};
use std::time::Instant;

use indexmap::IndexMap;
use serde::Serialize;

use crate::catalog::CatalogFunction;
use crate::pyjson::{self, Style};
use crate::Result;

pub(crate) type Imports = BTreeMap<u32, (String, String)>;

pub(crate) struct FunctionText {
    pub text: String,
    pub overridden: bool,
    pub excluded: bool,
    pub setjmp_rewrites: usize,
}

impl FunctionText {
    pub fn new(text: String) -> Self {
        Self { text, overridden: false, excluded: false, setjmp_rewrites: 0 }
    }
}

#[derive(Default, Serialize)]
struct Stats {
    functions: usize,
    files: usize,
    c_lines: usize,
    lift_failures: usize,
    failures: [(); 0],
    unimplemented_total: usize,
    unimplemented: serde_json::Map<String, serde_json::Value>,
    unimplemented_sites: serde_json::Map<String, serde_json::Value>,
    overridden: usize,
    excluded: usize,
    icall_sites: usize,
    itail_sites: usize,
    setjmp_rewrites: usize,
    seconds: u64,
}

#[derive(Default)]
struct Scan {
    /// Counts and example sites keep their first-seen order until serialization.
    unimplemented: IndexMap<String, (usize, Vec<String>)>,
    overridden: usize,
    excluded: usize,
    icall_sites: usize,
    itail_sites: usize,
    setjmp_rewrites: usize,
}

impl Scan {
    // py: run_lift.py:229-236
    fn record(&mut self, address: u32, function: &FunctionText) -> Result<()> {
        self.overridden += usize::from(function.overridden);
        self.excluded += usize::from(function.excluded);
        self.setjmp_rewrites += function.setjmp_rewrites;
        for line in function.text.lines() {
            if let Some((_, tail)) = line.split_once("RECOMP_UNIMPL(") {
                let key = if line.contains('"') {
                    tail.split('"')
                        .nth(1)
                        .and_then(|quoted| quoted.split_whitespace().next())
                        .ok_or("malformed unimplemented instruction diagnostic")?
                } else {
                    "?"
                };
                let (count, sites) = self.unimplemented.entry(key.to_owned()).or_default();
                *count += 1;
                if sites.len() < 10 {
                    sites.push(format!("{address:08X}"));
                }
            }
            self.icall_sites += usize::from(line.contains("RECOMP_ICALL("));
            self.itail_sites += usize::from(line.contains("RECOMP_ITAIL("));
        }
        Ok(())
    }
}

struct Output<'a> {
    path: &'a Path,
    prefix: &'a str,
    stale: BTreeSet<PathBuf>,
}

impl<'a> Output<'a> {
    fn new(path: &'a Path, prefix: &'a str) -> Result<Self> {
        fs::create_dir_all(path)?;
        let mut stale = BTreeSet::new();
        let recomp = format!("{prefix}recomp_");
        for entry in path.read_dir()? {
            let entry = entry?;
            let name = entry.file_name();
            let name = name.to_string_lossy();
            if name.starts_with(&recomp) && (name.ends_with(".c") || name.ends_with(".h")) {
                stale.insert(entry.path());
            }
        }
        Ok(Self { path, prefix, stale })
    }

    // py: run_lift.py:166-176
    fn write(&mut self, basename: &str, text: &str) -> Result<()> {
        let path = self.path.join(format!("{}{basename}", self.prefix));
        self.stale.remove(&path);
        match fs::read(&path) {
            Ok(bytes) if bytes == text.as_bytes() => return Ok(()),
            Ok(_) => {}
            Err(error) if error.kind() == ErrorKind::NotFound => {}
            Err(error) => return Err(error.into()),
        }
        fs::write(path, text)?;
        Ok(())
    }
}

// py: run_lift.py:178-197,239-272
pub(crate) fn write_lift(
    out: &Path,
    prefix: &str,
    module: &str,
    functions: &[CatalogFunction],
    iat: &Imports,
    mut lift: impl FnMut(&CatalogFunction) -> Result<FunctionText>,
) -> Result<()> {
    let mut output = Output::new(out, prefix)?;
    let start = Instant::now();
    let mut scan = Scan::default();
    let mut c_lines = 0;
    for (unit, chunk) in functions.chunks(400).enumerate() {
        let mut text = format!(
            "/* AUTO-GENERATED from {module} by run_lift.py (pcrecomp lift32). DO NOT EDIT, DO NOT COMMIT. */\n\
             #define RECOMP_GENERATED_CODE\n#include \"recomp_types.h\"\n#include \"{prefix}recomp_funcs.h\"\n\
             #include <math.h>\n#include <string.h>\n\n",
        );
        let body_start = text.len();
        for (index, function) in chunk.iter().enumerate() {
            let emitted = lift(function)?;
            scan.record(function.address, &emitted)?;
            if index != 0 {
                text.push_str("\n\n");
            }
            text.push_str(&emitted.text);
        }
        c_lines += text[body_start..].bytes().filter(|&b| b == b'\n').count();
        output.write(&format!("recomp_{unit:04}.c"), &text)?;
    }

    let mut declarations =
        String::from("/* AUTO-GENERATED. DO NOT EDIT. */\n#pragma once\n#include <stdint.h>\n");
    let mut dispatch = format!(
        "/* AUTO-GENERATED. DO NOT EDIT. */\n#include \"recomp_types.h\"\n#include \"{prefix}recomp_funcs.h\"\n\n\
         const recomp_dispatch_entry_t {prefix}recomp_dispatch_table[] = {{\n",
    );
    let mut entries = Vec::with_capacity(functions.len());
    for function in functions {
        let address = function.address;
        entries.push(address);
        writeln!(declarations, "void sub_{address:08X}(void);").unwrap();
    }
    entries.sort_unstable();
    for address in entries {
        writeln!(dispatch, "    {{ 0x{address:08X}u, sub_{address:08X} }},").unwrap();
    }
    writeln!(dispatch, "}};\nconst uint32_t {prefix}recomp_dispatch_count = {};", functions.len()).unwrap();

    let mut imports = format!(
        "/* AUTO-GENERATED: IAT slot -> import name, for diagnostics. */\n#include <stdint.h>\n\
         typedef struct {{ uint32_t slot; const char* name; }} nfs_import_name_t;\n\
         const nfs_import_name_t {prefix}nfs_import_names[] = {{\n",
    );
    for (slot, (dll, name)) in iat {
        writeln!(imports, "    {{ 0x{slot:08X}u, \"{dll}!{name}\" }},").unwrap();
    }
    imports.push_str("    { 0, 0 } };\n");
    output.write("recomp_funcs.h", &declarations)?;
    output.write("recomp_dispatch.c", &dispatch)?;
    output.write("recomp_imports.c", &imports)?;
    for path in &output.stale {
        fs::remove_file(path)?;
    }

    let mut most_common: Vec<_> = scan.unimplemented.iter().collect();
    most_common.sort_by_key(|(_, (count, _))| Reverse(*count));
    let stats = Stats {
        functions: functions.len(),
        files: functions.len().div_ceil(400),
        c_lines,
        unimplemented_total: most_common.iter().map(|(_, (count, _))| count).sum(),
        unimplemented: most_common.iter().map(|(key, (count, _))| ((*key).clone(), (*count).into())).collect(),
        unimplemented_sites: scan.unimplemented.iter()
            .map(|(key, (_, sites))| (key.clone(), sites.clone().into())).collect(),
        overridden: scan.overridden,
        excluded: scan.excluded,
        icall_sites: scan.icall_sites,
        itail_sites: scan.itail_sites,
        setjmp_rewrites: scan.setjmp_rewrites,
        seconds: start.elapsed().as_secs_f64().round_ties_even() as u64,
        ..Stats::default()
    };
    output.write("lift_stats.json", &pyjson::to_string(&stats, Style::IndentOne)?)?;
    println!("lift: {} functions, {} units", stats.functions, stats.files);
    Ok(())
}
