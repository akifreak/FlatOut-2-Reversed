//! Owner: R1c (Python-compatible JSON output).

use std::io::Write;

use serde::Serialize;

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Style {
    /// Python json.dump(value) with its default separators.
    Default,
    /// Python json.dump(value, indent=1).
    IndentOne,
}

pub fn to_writer<W: Write, T: Serialize + ?Sized>(
    _writer: W,
    _value: &T,
    _style: Style,
) -> serde_json::Result<()> {
    todo!()
}
