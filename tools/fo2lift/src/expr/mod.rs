//! Owner: R1c (lift-patch integer expressions).
//!
//! `lift_patches.py` evaluates `set` values and `{expression}` fields with Python's `eval`. This is the
//! subset the patch list uses.

use indexmap::IndexMap;

pub type Constants = IndexMap<String, i128>;

pub fn eval(text: &str, constants: &Constants) -> crate::Result<i128> {
    let mut parser = Parser {
        src: text.as_bytes(),
        pos: 0,
        constants,
    };
    let value = parser.sum()?;
    parser.skip_space();
    if parser.pos != parser.src.len() {
        return Err(format!("unexpected {:?} in expression {text:?}", parser.rest()).into());
    }
    Ok(value)
}

struct Parser<'a> {
    src: &'a [u8],
    pos: usize,
    constants: &'a Constants,
}

impl Parser<'_> {
    fn rest(&self) -> String {
        String::from_utf8_lossy(&self.src[self.pos..]).into_owned()
    }

    fn skip_space(&mut self) {
        // py: eval strips leading blanks; inner whitespace separates tokens
        while matches!(
            self.src.get(self.pos),
            Some(b' ' | b'\t' | b'\r' | b'\n' | b'\x0c')
        ) {
            self.pos += 1;
        }
    }

    fn peek(&mut self) -> Option<u8> {
        self.skip_space();
        self.src.get(self.pos).copied()
    }

    fn sum(&mut self) -> crate::Result<i128> {
        let mut value = self.product()?;
        while let Some(op @ (b'+' | b'-')) = self.peek() {
            self.pos += 1;
            let rhs = self.product()?;
            value = if op == b'+' {
                value.checked_add(rhs)
            } else {
                value.checked_sub(rhs)
            }
            .ok_or("integer overflow in expression")?;
        }
        Ok(value)
    }

    fn product(&mut self) -> crate::Result<i128> {
        let mut value = self.unary()?;
        loop {
            match self.peek() {
                Some(b'*') if self.src.get(self.pos + 1) != Some(&b'*') => {
                    self.pos += 1;
                    let rhs = self.unary()?;
                    value = value
                        .checked_mul(rhs)
                        .ok_or("integer overflow in expression")?;
                }
                Some(b'/') if self.src.get(self.pos + 1) == Some(&b'/') => {
                    self.pos += 2;
                    let rhs = self.unary()?;
                    value = floor_div(value, rhs)?;
                }
                _ => return Ok(value),
            }
        }
    }

    fn unary(&mut self) -> crate::Result<i128> {
        match self.peek() {
            Some(b'+') => {
                self.pos += 1;
                self.unary()
            }
            Some(b'-') => {
                self.pos += 1;
                let value = self.unary()?;
                value
                    .checked_neg()
                    .ok_or_else(|| "integer overflow in expression".into())
            }
            _ => self.atom(),
        }
    }

    fn atom(&mut self) -> crate::Result<i128> {
        match self.peek() {
            Some(b'(') => {
                self.pos += 1;
                let value = self.sum()?;
                if self.peek() != Some(b')') {
                    return Err("expected ')' in expression".into());
                }
                self.pos += 1;
                Ok(value)
            }
            Some(c) if c.is_ascii_digit() => self.number(),
            Some(c) if c.is_ascii_alphabetic() || c == b'_' => {
                let start = self.pos;
                while self
                    .src
                    .get(self.pos)
                    .is_some_and(|c| c.is_ascii_alphanumeric() || *c == b'_')
                {
                    self.pos += 1;
                }
                let name = std::str::from_utf8(&self.src[start..self.pos]).expect("ascii");
                self.constants
                    .get(name)
                    .copied()
                    .ok_or_else(|| format!("unknown name {name:?} in expression").into())
            }
            Some(_) => Err(format!("unexpected {:?} in expression", self.rest()).into()),
            None => Err("unexpected end of expression".into()),
        }
    }

    /// py: tokenizer number rules: `0x`/`0o`/`0b` prefixes, single `_` between digits, no leading zeros
    /// in a non-zero decimal literal.
    fn number(&mut self) -> crate::Result<i128> {
        let start = self.pos;
        let (radix, skip) = match (
            self.src[start],
            self.src.get(start + 1).map(u8::to_ascii_lowercase),
        ) {
            (b'0', Some(b'x')) => (16, 2),
            (b'0', Some(b'o')) => (8, 2),
            (b'0', Some(b'b')) => (2, 2),
            _ => (10, 0),
        };
        self.pos += skip;
        let mut digits = String::new();
        let mut last_underscore = skip == 2; // `0x_ff` is valid: an underscore may follow the prefix
        let mut first = true;
        while let Some(&c) = self.src.get(self.pos) {
            if c == b'_' {
                if last_underscore && !(first && skip == 2) {
                    return Err("invalid number in expression".into());
                }
                last_underscore = true;
            } else if (c as char).is_digit(radix) || (radix == 10 && c.is_ascii_digit()) {
                digits.push(c as char);
                last_underscore = false;
            } else {
                break;
            }
            first = false;
            self.pos += 1;
        }
        if digits.is_empty() || (last_underscore && self.src[self.pos - 1] == b'_') {
            return Err("invalid number in expression".into());
        }
        // a letter or digit right after the literal (`12ab`, `0b12`) is a syntax error in Python
        if self
            .src
            .get(self.pos)
            .is_some_and(|c| c.is_ascii_alphanumeric() || *c == b'.')
        {
            return Err(format!("invalid number {:?} in expression", self.rest()).into());
        }
        if radix == 10
            && digits.len() > 1
            && digits.starts_with('0')
            && digits.bytes().any(|c| c != b'0')
        {
            return Err("leading zeros in a decimal literal".into());
        }
        i128::from_str_radix(&digits, radix).map_err(|_| "integer literal too large".into())
    }
}

/// py: `a // b` floors toward negative infinity; division by zero is `ZeroDivisionError`.
fn floor_div(a: i128, b: i128) -> crate::Result<i128> {
    if b == 0 {
        return Err("division by zero in expression".into());
    }
    let q = a.checked_div(b).ok_or("integer overflow in expression")?;
    if a % b != 0 && ((a < 0) != (b < 0)) {
        Ok(q - 1)
    } else {
        Ok(q)
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use serde_json::Value;

    #[test]
    fn fixtures_match_python() {
        let cases: Value = serde_json::from_str(include_str!("../../fixtures/expr.json")).unwrap();
        let mut constants = Constants::new();
        for (name, value) in cases["constants"].as_object().unwrap() {
            constants.insert(name.clone(), value.as_str().unwrap().parse().unwrap());
        }
        let rows = cases["cases"].as_array().unwrap();
        assert!(rows.len() > 80);
        for row in rows {
            let text = row["expr"].as_str().unwrap();
            let got = eval(text, &constants);
            match row["value"].as_str() {
                Some(expected) => {
                    assert_eq!(
                        got.as_ref()
                            .map(ToString::to_string)
                            .unwrap_or_else(|e| e.to_string()),
                        expected,
                        "{text:?}"
                    );
                }
                None => assert!(got.is_err(), "{text:?} should fail, got {got:?}"),
            }
        }
    }

    #[test]
    fn overflow_is_an_error() {
        let none = Constants::new();
        assert!(eval("170141183460469231731687303715884105727 + 1", &none).is_err());
        assert!(eval("170141183460469231731687303715884105728", &none).is_err());
        assert!(eval("-170141183460469231731687303715884105727 - 2", &none).is_err());
        assert!(eval(
            "(0 - 170141183460469231731687303715884105727 - 1) // -1",
            &none
        )
        .is_err());
        assert_eq!(eval("-7 // 2", &none).unwrap(), -4);
        assert_eq!(eval("7 // -2", &none).unwrap(), -4);
        assert_eq!(eval("-7 // -2", &none).unwrap(), 3);
    }
}
