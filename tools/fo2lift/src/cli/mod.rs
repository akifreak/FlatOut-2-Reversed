//! Owner: R1c (shared command-line parsing).
//!
//! The Python scripts read `sys.argv` positionally (`lift_patches.py:main`, `run_lift.py`); there is no
//! option parser beyond a few literal flags. Exit codes: 0 success, 1 failed work, 2 usage.

use std::ffi::{OsStr, OsString};
use std::fmt;
use std::path::Path;

pub type CommandResult = std::result::Result<(), CommandError>;
pub type Command = fn(&[OsString]) -> CommandResult;

#[derive(Debug)]
pub enum CommandError {
    Usage(String),
    Failed(crate::Error),
}

impl From<crate::Error> for CommandError {
    fn from(error: crate::Error) -> Self {
        Self::Failed(error)
    }
}

/// Check the positional count after the command has processed its options.
pub fn positionals(args: &[OsString], min: usize, max: usize, usage: &str) -> CommandResult {
    if (min..=max).contains(&args.len()) {
        Ok(())
    } else {
        Err(CommandError::Usage(format!("usage: {usage}")))
    }
}

/// Convert an argument to a path without requiring UTF-8.
pub fn path(arg: &OsStr) -> &Path {
    Path::new(arg)
}

/// A command-line address that Python's `int(text, 0)` rejects, or that is not a PE32 address.
#[derive(Debug, Eq, PartialEq)]
pub struct AddressError(pub String);

impl fmt::Display for AddressError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        write!(f, "invalid address {:?}", self.0)
    }
}

impl std::error::Error for AddressError {}

/// Python `int(text, 0)` constrained to a PE32 address.
pub fn address(text: &str) -> crate::Result<u32> {
    let err = || AddressError(text.to_owned());
    let value = python_int_base0(text).ok_or_else(err)?;
    u32::try_from(value).map_err(|_| err().into())
}

/// `address` for a command's own arguments: a malformed address is a usage error.
pub fn address_arg(text: &str) -> Result<u32, CommandError> {
    address(text).map_err(|error| CommandError::Usage(error.to_string()))
}

/// Remove a leading literal flag (`lift-patches --dry-run`); returns whether it was present.
pub fn leading_flag<'a>(args: &'a [OsString], flag: &str) -> (bool, &'a [OsString]) {
    match args.split_first() {
        Some((first, rest)) if first == flag => (true, rest),
        _ => (false, args),
    }
}

/// Take `<name> <value>` out of `args` wherever it stands; the rest keeps its order.
/// A missing value is a usage error. The last occurrence wins.
pub fn take_option(
    args: &[OsString],
    name: &str,
) -> Result<(Option<OsString>, Vec<OsString>), CommandError> {
    let mut value = None;
    let mut rest = Vec::new();
    let mut iter = args.iter();
    while let Some(arg) = iter.next() {
        if arg == name {
            match iter.next() {
                Some(v) => value = Some(v.clone()),
                None => return Err(CommandError::Usage(format!("{name} needs a value"))),
            }
        } else {
            rest.push(arg.clone());
        }
    }
    Ok((value, rest))
}

/// `decode-digest`: exactly one of two flags. Returns the index of the one present (0 or 1) and the
/// remaining arguments; none, both or a repeated flag is a usage error.
pub fn exactly_one_flag(
    args: &[OsString],
    flags: [&str; 2],
) -> Result<(usize, Vec<OsString>), CommandError> {
    let mut found = [false; 2];
    let mut rest = Vec::new();
    for arg in args {
        match flags.iter().position(|flag| arg == flag) {
            Some(i) if !found[i] => found[i] = true,
            Some(_) => return Err(CommandError::Usage(format!("repeated {}", flags.join("|")))),
            None => rest.push(arg.clone()),
        }
    }
    match found {
        [true, false] => Ok((0, rest)),
        [false, true] => Ok((1, rest)),
        _ => Err(CommandError::Usage(format!(
            "give exactly one of {}",
            flags.join(" or ")
        ))),
    }
}

/// py: `int(text, 0)` for ASCII text: surrounding whitespace, optional sign, `0x`/`0o`/`0b` prefix,
/// single underscores between digits, no leading zeros in a non-zero decimal. (Unicode digits and
/// whitespace, which Python also accepts, are not.)
fn python_int_base0(text: &str) -> Option<i128> {
    let text = text.trim_matches(|c: char| matches!(c, ' ' | '\t' | '\n' | '\r' | '\x0b' | '\x0c'));
    let (negative, body) = match text.as_bytes().first()? {
        b'-' => (true, &text[1..]),
        b'+' => (false, &text[1..]),
        _ => (false, text),
    };
    let lower = body.to_ascii_lowercase();
    let (radix, digits) = if let Some(rest) = lower.strip_prefix("0x") {
        (16, rest)
    } else if let Some(rest) = lower.strip_prefix("0o") {
        (8, rest)
    } else if let Some(rest) = lower.strip_prefix("0b") {
        (2, rest)
    } else {
        (10, lower.as_str())
    };
    let prefixed = digits.len() != lower.len();
    // underscores: only between digits, or right after the prefix
    let mut clean = String::new();
    let mut previous_digit = prefixed;
    let mut after_prefix = prefixed;
    for c in digits.chars() {
        if c == '_' {
            if !previous_digit && !after_prefix {
                return None;
            }
            previous_digit = false;
            after_prefix = false;
        } else if c.is_digit(radix) {
            clean.push(c);
            previous_digit = true;
            after_prefix = false;
        } else {
            return None;
        }
    }
    if clean.is_empty() || (!previous_digit && digits.ends_with('_')) {
        return None;
    }
    if radix == 10 && clean.len() > 1 && clean.starts_with('0') && clean.bytes().any(|c| c != b'0')
    {
        return None;
    }
    let magnitude = i128::from_str_radix(&clean, radix).ok()?;
    Some(if negative { -magnitude } else { magnitude })
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::Value;

    fn os(items: &[&str]) -> Vec<OsString> {
        items.iter().map(OsString::from).collect()
    }

    #[test]
    fn address_matches_python() {
        let cases: Value = serde_json::from_str(include_str!("../../fixtures/cli.json")).unwrap();
        let rows = cases["address"].as_array().unwrap();
        assert!(rows.len() > 50);
        for row in rows {
            let text = row["text"].as_str().unwrap();
            let got = address(text);
            match row["value"].as_u64() {
                Some(expected) => assert_eq!(u64::from(got.unwrap()), expected, "{text:?}"),
                None => assert!(got.is_err(), "{text:?} should fail, got {got:?}"),
            }
        }
    }

    #[test]
    fn positional_counts() {
        assert!(positionals(&os(&["a", "b"]), 2, 3, "x").is_ok());
        assert!(
            matches!(positionals(&os(&["a"]), 2, 3, "x"), Err(CommandError::Usage(m)) if m == "usage: x")
        );
        assert!(positionals(&os(&["a", "b", "c", "d"]), 2, 3, "x").is_err());
    }

    #[test]
    fn flags_and_options() {
        let args = os(&["--dry-run", "list", "gen"]);
        let (dry, rest) = leading_flag(&args, "--dry-run");
        assert!(dry);
        assert_eq!(rest.len(), 2);
        // --dry-run is only a leading flag
        let args = os(&["list", "--dry-run"]);
        assert!(!leading_flag(&args, "--dry-run").0);

        let (value, rest) =
            take_option(&os(&["i", "--window-trace", "t", "s"]), "--window-trace").unwrap();
        assert_eq!(value, Some(OsString::from("t")));
        assert_eq!(rest, os(&["i", "s"]));
        assert!(take_option(&os(&["i", "--window-trace"]), "--window-trace").is_err());

        let flags = ["--file-view", "--mapped"];
        assert_eq!(
            exactly_one_flag(&os(&["x", "--mapped"]), flags).unwrap().0,
            1
        );
        assert!(exactly_one_flag(&os(&["x"]), flags).is_err());
        assert!(exactly_one_flag(&os(&["--file-view", "--mapped"]), flags).is_err());
        assert!(exactly_one_flag(&os(&["--mapped", "--mapped"]), flags).is_err());
    }

    #[test]
    fn bad_address_is_a_usage_error() {
        assert!(matches!(address_arg("zz"), Err(CommandError::Usage(_))));
        assert_eq!(address_arg("0x10000000").unwrap(), 0x1000_0000);
    }
}
