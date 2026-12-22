//! Owner: R1c (Python-compatible JSON output).
//!
//! py: json.dump (`Lib/json/encoder.py`): separators, `indent=1`, `ensure_ascii`, float repr.

use std::io::{self, Write};

use serde::Serialize;
use serde_json::ser::{CharEscape, Formatter};

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub enum Style {
    /// Python json.dump(value) with its default separators.
    Default,
    /// Python json.dump(value, indent=1).
    IndentOne,
}

pub fn to_writer<W: Write, T: Serialize + ?Sized>(
    writer: W,
    value: &T,
    style: Style,
) -> serde_json::Result<()> {
    let mut serializer = serde_json::Serializer::with_formatter(writer, PyFormatter::new(style));
    value.serialize(&mut serializer)
}

/// Serialise to a `String` (convenience for tests and small outputs).
pub fn to_string<T: Serialize + ?Sized>(value: &T, style: Style) -> serde_json::Result<String> {
    let mut out = Vec::new();
    to_writer(&mut out, value, style)?;
    // The writer only ever emits ASCII.
    Ok(String::from_utf8(out).expect("ensure_ascii output is ASCII"))
}

struct PyFormatter {
    indent: bool,
    depth: usize,
    has_value: bool,
}

impl PyFormatter {
    fn new(style: Style) -> Self {
        Self {
            indent: style == Style::IndentOne,
            depth: 0,
            has_value: false,
        }
    }

    fn newline<W: ?Sized + Write>(&self, w: &mut W) -> io::Result<()> {
        w.write_all(b"\n")?;
        for _ in 0..self.depth {
            w.write_all(b" ")?;
        }
        Ok(())
    }

    fn item_start<W: ?Sized + Write>(&mut self, w: &mut W, first: bool) -> io::Result<()> {
        if self.indent {
            // py: encoder.py `_iterencode_list/_dict`: item separator "," plus newline_indent
            if !first {
                w.write_all(b",")?;
            }
            self.newline(w)
        } else if first {
            Ok(())
        } else {
            // py: json.dump default item separator ", "
            w.write_all(b", ")
        }
    }

    fn open<W: ?Sized + Write>(&mut self, w: &mut W, bracket: &[u8]) -> io::Result<()> {
        self.depth += 1;
        self.has_value = false;
        w.write_all(bracket)
    }

    fn close<W: ?Sized + Write>(&mut self, w: &mut W, bracket: &[u8]) -> io::Result<()> {
        self.depth -= 1;
        // py: an empty container is "[]" / "{}" even with indent
        if self.indent && self.has_value {
            self.newline(w)?;
        }
        self.has_value = true;
        w.write_all(bracket)
    }
}

impl Formatter for PyFormatter {
    fn begin_array<W: ?Sized + Write>(&mut self, w: &mut W) -> io::Result<()> {
        self.open(w, b"[")
    }

    fn end_array<W: ?Sized + Write>(&mut self, w: &mut W) -> io::Result<()> {
        self.close(w, b"]")
    }

    fn begin_array_value<W: ?Sized + Write>(&mut self, w: &mut W, first: bool) -> io::Result<()> {
        self.item_start(w, first)
    }

    fn end_array_value<W: ?Sized + Write>(&mut self, _w: &mut W) -> io::Result<()> {
        self.has_value = true;
        Ok(())
    }

    fn begin_object<W: ?Sized + Write>(&mut self, w: &mut W) -> io::Result<()> {
        self.open(w, b"{")
    }

    fn end_object<W: ?Sized + Write>(&mut self, w: &mut W) -> io::Result<()> {
        self.close(w, b"}")
    }

    fn begin_object_key<W: ?Sized + Write>(&mut self, w: &mut W, first: bool) -> io::Result<()> {
        self.item_start(w, first)
    }

    fn begin_object_value<W: ?Sized + Write>(&mut self, w: &mut W) -> io::Result<()> {
        // py: key separator ": " in both styles
        w.write_all(b": ")
    }

    fn end_object_value<W: ?Sized + Write>(&mut self, _w: &mut W) -> io::Result<()> {
        self.has_value = true;
        Ok(())
    }

    fn write_string_fragment<W: ?Sized + Write>(
        &mut self,
        w: &mut W,
        fragment: &str,
    ) -> io::Result<()> {
        // py: ensure_ascii: ESCAPE_ASCII `[^ -~]` also catches DEL (0x7f)
        let mut start = 0;
        for (i, c) in fragment.char_indices() {
            if c < '\u{7f}' {
                continue;
            }
            w.write_all(&fragment.as_bytes()[start..i])?;
            let mut units = [0u16; 2];
            for unit in c.encode_utf16(&mut units) {
                write!(w, "\\u{unit:04x}")?;
            }
            start = i + c.len_utf8();
        }
        w.write_all(&fragment.as_bytes()[start..])
    }

    fn write_char_escape<W: ?Sized + Write>(
        &mut self,
        w: &mut W,
        escape: CharEscape,
    ) -> io::Result<()> {
        // py: ESCAPE_DCT uses lowercase hex for \u00XX.
        match escape {
            CharEscape::AsciiControl(byte) => write!(w, "\\u{byte:04x}"),
            CharEscape::Quote => w.write_all(b"\\\""),
            CharEscape::ReverseSolidus => w.write_all(b"\\\\"),
            CharEscape::Solidus => w.write_all(b"/"),
            CharEscape::Backspace => w.write_all(b"\\b"),
            CharEscape::FormFeed => w.write_all(b"\\f"),
            CharEscape::LineFeed => w.write_all(b"\\n"),
            CharEscape::CarriageReturn => w.write_all(b"\\r"),
            CharEscape::Tab => w.write_all(b"\\t"),
        }
    }

    fn write_f32<W: ?Sized + Write>(&mut self, w: &mut W, value: f32) -> io::Result<()> {
        // A Python float is a double: widen first.
        w.write_all(float_repr(f64::from(value)).as_bytes())
    }

    fn write_f64<W: ?Sized + Write>(&mut self, w: &mut W, value: f64) -> io::Result<()> {
        w.write_all(float_repr(value).as_bytes())
    }
}

/// Python `repr(float)` for a finite value (`float_repr_style == 'short'`).
///
/// py: Objects/floatobject.c via `PyOS_double_to_string(x, 'r', 0, Py_DTSF_ADD_DOT_0)`:
/// shortest round-trip digits; scientific form when the decimal exponent is below -4 or at least 16.
/// Non-finite values never reach here (serde_json writes `null` for them; Python would write
/// `NaN`/`Infinity`, which no lifter output contains).
pub fn float_repr(value: f64) -> String {
    if value == 0.0 {
        return if value.is_sign_negative() {
            "-0.0"
        } else {
            "0.0"
        }
        .to_owned();
    }
    let sci = format!("{:e}", value.abs());
    let (mantissa, exp) = sci.split_once('e').expect("LowerExp has an exponent");
    let exp: i32 = exp.parse().expect("exponent is an integer");
    let digits: String = mantissa.chars().filter(|c| *c != '.').collect();
    let sign = if value < 0.0 { "-" } else { "" };
    if !(-4..16).contains(&exp) {
        let mut out = format!("{sign}{}", &digits[..1]);
        if digits.len() > 1 {
            out.push('.');
            out.push_str(&digits[1..]);
        }
        let exp_sign = if exp < 0 { '-' } else { '+' };
        out.push_str(&format!("e{exp_sign}{:02}", exp.abs()));
        out
    } else if exp < 0 {
        format!("{sign}0.{}{digits}", "0".repeat((-exp - 1) as usize))
    } else {
        let int_len = exp as usize + 1;
        if digits.len() <= int_len {
            format!("{sign}{digits}{}.0", "0".repeat(int_len - digits.len()))
        } else {
            format!("{sign}{}.{}", &digits[..int_len], &digits[int_len..])
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::Value;

    #[test]
    fn fixtures_match_python() {
        let text = include_str!("../../fixtures/pyjson.json");
        let cases: Value = serde_json::from_str(text).unwrap();
        let cases = cases["cases"].as_array().unwrap();
        assert!(cases.len() > 20);
        for case in cases {
            let input: Value = serde_json::from_str(case["input"].as_str().unwrap()).unwrap();
            assert_eq!(
                to_string(&input, Style::Default).unwrap(),
                case["default"].as_str().unwrap(),
                "default: {}",
                case["input"]
            );
            assert_eq!(
                to_string(&input, Style::IndentOne).unwrap(),
                case["indent1"].as_str().unwrap(),
                "indent1: {}",
                case["input"]
            );
        }
    }

    #[test]
    fn float_repr_cases() {
        let text = include_str!("../../fixtures/pyjson.json");
        let cases: Value = serde_json::from_str(text).unwrap();
        for case in cases["floats"].as_array().unwrap() {
            let bits = u64::from_str_radix(case["bits"].as_str().unwrap(), 16).unwrap();
            assert_eq!(
                float_repr(f64::from_bits(bits)),
                case["repr"].as_str().unwrap()
            );
        }
    }

    #[test]
    fn empty_containers_and_tuple_like_lists() {
        assert_eq!(
            to_string(&Vec::<u8>::new(), Style::IndentOne).unwrap(),
            "[]"
        );
        assert_eq!(
            to_string(&vec![vec![1, 2], vec![]], Style::IndentOne).unwrap(),
            "[\n [\n  1,\n  2\n ],\n []\n]"
        );
        assert_eq!(to_string(&(1, 2, 3), Style::Default).unwrap(), "[1, 2, 3]");
    }
}
