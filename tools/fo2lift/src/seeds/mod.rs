//! Owner: R5 (seed merge and address parsing).

use std::collections::HashSet;
use std::ffi::OsString;
use std::fs::File;
use std::io::{BufReader, BufWriter, Write};
use std::path::Path;

use serde_json::Value;

use crate::cli::{self, CommandResult};
use crate::pyjson::{self, Style};
use crate::Result;

/// Read a catalog seed address from a scalar or from its `address` member.
pub fn address(seed: &Value) -> Result<u32> {
    // py: run_lift.py:53-55
    let value = if seed.is_object() {
        &seed["address"]
    } else {
        seed
    };
    match value {
        Value::String(text) => cli::address(text),
        Value::Bool(flag) => Ok(u32::from(*flag)),
        _ => value
            .as_u64()
            .and_then(|n| u32::try_from(n).ok())
            .ok_or_else(|| format!("invalid seed address: {value}").into()),
    }
}

fn merge(inputs: impl IntoIterator<Item = Vec<Value>>) -> Result<Vec<Value>> {
    let mut seen = HashSet::new();
    let mut merged = Vec::new();
    for seed in inputs.into_iter().flatten() {
        let address = seed.get("address").ok_or("seed is missing its address")?;
        // py: merge_seeds.py:13-15 -- compare literal keys, including Python's
        // equality between booleans and numbers. Keep the entire first object.
        if seen.insert(SeedKey::new(address)?) {
            merged.push(seed);
        }
    }
    Ok(merged)
}

#[derive(PartialEq, Eq, Hash)]
enum SeedKey {
    Null,
    String(String),
    Integer(i128),
    Float(u64),
}

impl SeedKey {
    fn new(value: &Value) -> Result<Self> {
        Ok(match value {
            Value::Null => Self::Null,
            Value::String(text) => Self::String(text.clone()),
            Value::Bool(flag) => Self::Integer(i128::from(*flag)),
            Value::Number(number) => {
                if let Some(n) = number.as_i64() {
                    Self::Integer(i128::from(n))
                } else if let Some(n) = number.as_u64() {
                    Self::Integer(i128::from(n))
                } else {
                    let n = number.as_f64().ok_or("seed number out of range")?;
                    if n.fract() == 0.0 && (-2f64.powi(63)..2f64.powi(64)).contains(&n) {
                        Self::Integer(n as i128)
                    } else {
                        Self::Float(n.to_bits())
                    }
                }
            }
            _ => return Err("unhashable seed address".into()),
        })
    }
}

pub(super) fn read<T: serde::de::DeserializeOwned>(path: &Path) -> Result<T> {
    let file = File::open(path).map_err(|error| format!("{}: {error}", path.display()))?;
    Ok(serde_json::from_reader(BufReader::new(file))?)
}

pub(super) fn write<T: serde::Serialize + ?Sized>(
    path: &Path,
    value: &T,
    style: Style,
) -> Result<()> {
    let mut writer = BufWriter::new(File::create(path)?);
    pyjson::to_writer(&mut writer, value, style)?;
    writer.flush()?;
    Ok(())
}

fn merge_dir(dir: &Path) -> Result<usize> {
    let mut inputs = Vec::new();
    // py: merge_seeds.py:7-15
    for name in ["vtable", "rtti", "jumptable", "reloc"] {
        match File::open(dir.join(format!("{name}_seeds.json"))) {
            Ok(file) => inputs.push(serde_json::from_reader(BufReader::new(file))?),
            Err(error) if error.kind() == std::io::ErrorKind::NotFound => {}
            Err(error) => return Err(error.into()),
        }
    }
    let merged = merge(inputs)?;
    write(&dir.join("seeds_all.json"), &merged, Style::Default)?;
    Ok(merged.len())
}

pub fn run(args: &[OsString]) -> CommandResult {
    cli::positionals(args, 1, 1, "usage: fo2lift merge-seeds <lift-dir>")?;
    println!("{}", merge_dir(cli::path(&args[0]))?);
    Ok(())
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::json;

    #[test]
    fn merge_keeps_first_object_and_distinguishes_text_from_numbers() {
        let a = json!({"address": 16, "source": "first"});
        let b = json!({"address": "0x10", "note": "string key"});
        let merged = merge([
            vec![a.clone(), b.clone()],
            vec![json!({"address": 16.0, "source": "later"})],
        ])
        .unwrap();
        assert_eq!(merged, [a, b]);
    }
}
