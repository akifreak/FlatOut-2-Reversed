//! Tolerant Steam VDF parser (Valve's text format: `libraryfolders.vdf`, `appmanifest_<id>.acf`).
//! Owner: L1a. Port of the VDF part of `launcher/src/detect.cpp`.
//!
//! `"key" "value"` pairs and `"key" { ... }` sections, `//` comments, `\\ \" \n \t` escapes, unquoted tokens
//! tolerated. Never panics and never fails hard: whatever was understood ends up in the root section.

/// Steam's app id of FlatOut 2 (`store.steampowered.com/app/2990`; `appmanifest_2990.acf`).
pub const STEAM_APP_ID: &str = "2990";
/// What Steam names the install folder when the manifest cannot be read.
pub const STEAM_DEFAULT_INSTALL_DIR: &str = "FlatOut 2";

/// Deepest section nesting that is parsed; deeper text is cut off and reported as malformed.
const MAX_DEPTH: usize = 32;

#[derive(Debug, Clone, Default, PartialEq, Eq)]
pub struct VdfNode {
    pub key: String,
    /// The value of a pair (empty for a section).
    pub value: String,
    pub section: bool,
    pub children: Vec<VdfNode>,
}

impl VdfNode {
    /// First child with this key, ASCII case-insensitive (Steam writes `LibraryFolders` and `libraryfolders`).
    pub fn find(&self, name: &str) -> Option<&VdfNode> {
        self.children
            .iter()
            .find(|child| child.key.eq_ignore_ascii_case(name))
    }
}

#[derive(PartialEq, Clone, Copy)]
enum Kind {
    End,
    Text,
    Open,
    Close,
}

struct Lexer<'a> {
    s: &'a [u8],
    i: usize,
    bad: bool,
    kind: Kind,
    text: Vec<u8>,
}

fn is_space(c: u8) -> bool {
    matches!(c, b' ' | b'\t' | b'\n' | b'\r' | 0x0b | 0x0c)
}

impl<'a> Lexer<'a> {
    fn new(s: &'a [u8]) -> Self {
        Lexer {
            s,
            i: 0,
            bad: false,
            kind: Kind::End,
            text: Vec::new(),
        }
    }

    fn text_string(&self) -> String {
        String::from_utf8_lossy(&self.text).into_owned()
    }

    fn next(&mut self) {
        loop {
            while self.i < self.s.len() && is_space(self.s[self.i]) {
                self.i += 1;
            }
            if self.i + 1 < self.s.len() && self.s[self.i] == b'/' && self.s[self.i + 1] == b'/' {
                while self.i < self.s.len() && self.s[self.i] != b'\n' {
                    self.i += 1;
                }
                continue;
            }
            break;
        }
        self.text.clear();
        if self.i >= self.s.len() {
            self.kind = Kind::End;
            return;
        }
        let c = self.s[self.i];
        if c == b'{' {
            self.i += 1;
            self.kind = Kind::Open;
            return;
        }
        if c == b'}' {
            self.i += 1;
            self.kind = Kind::Close;
            return;
        }
        self.kind = Kind::Text;
        if c == b'"' {
            self.i += 1;
            loop {
                if self.i >= self.s.len() {
                    self.bad = true; // unterminated: keep what there is
                    return;
                }
                let d = self.s[self.i];
                self.i += 1;
                if d == b'"' {
                    return;
                }
                if d == b'\\' && self.i < self.s.len() {
                    let e = self.s[self.i];
                    self.i += 1;
                    match e {
                        b'n' => self.text.push(b'\n'),
                        b't' => self.text.push(b'\t'),
                        b'\\' => self.text.push(b'\\'),
                        b'"' => self.text.push(b'"'),
                        _ => {
                            self.text.push(b'\\');
                            self.text.push(e);
                        }
                    }
                } else {
                    self.text.push(d);
                }
            }
        }
        while self.i < self.s.len() {
            let d = self.s[self.i];
            if is_space(d) || d == b'"' || d == b'{' || d == b'}' {
                break;
            }
            self.text.push(d);
            self.i += 1;
        }
    }
}

/// Entries of a section up to its closing brace (or the end of the text).
fn parse_section(lex: &mut Lexer, into: &mut VdfNode, depth: usize) {
    loop {
        lex.next();
        match lex.kind {
            Kind::End => return,
            Kind::Close => {
                if depth == 0 {
                    lex.bad = true; // a stray brace at the top: skip it, keep reading
                    continue;
                }
                return;
            }
            Kind::Open => {
                lex.bad = true; // a brace without a key
                continue;
            }
            Kind::Text => {}
        }
        let mut node = VdfNode {
            key: lex.text_string(),
            ..VdfNode::default()
        };
        lex.next();
        match lex.kind {
            Kind::Text => node.value = lex.text_string(),
            Kind::Open => {
                node.section = true;
                if depth >= MAX_DEPTH {
                    lex.bad = true;
                    lex.i = lex.s.len();
                } else {
                    parse_section(lex, &mut node, depth + 1);
                }
            }
            Kind::Close | Kind::End => {
                // a key at the end of the text, or `"key" }`
                lex.bad = true;
                into.children.push(node);
                if lex.kind == Kind::Close && depth > 0 {
                    return;
                }
                if lex.kind == Kind::End {
                    return;
                }
                continue;
            }
        }
        into.children.push(node);
    }
}

/// Parses `text`. The root is a section holding the top-level entries; the flag says whether the whole text was
/// well-formed.
pub fn parse_vdf(text: &str) -> (VdfNode, bool) {
    parse_vdf_bytes(text.as_bytes())
}

/// The same for raw bytes (a file that is not valid UTF-8 is read as far as it makes sense).
pub fn parse_vdf_bytes(text: &[u8]) -> (VdfNode, bool) {
    let mut root = VdfNode {
        section: true,
        ..VdfNode::default()
    };
    let mut lex = Lexer::new(text);
    parse_section(&mut lex, &mut root, 0);
    (root, !lex.bad)
}

/// Every library folder named by `libraryfolders.vdf`, both formats (the old `"1" "D:\\Lib"` lines and the new
/// numbered sections with `"path"`). Empty for text that holds none.
pub fn steam_library_paths(libraryfolders_text: &[u8]) -> Vec<String> {
    let (root, _) = parse_vdf_bytes(libraryfolders_text);
    let mut paths = Vec::new();
    let Some(folders) = root.find("libraryfolders").filter(|f| f.section) else {
        return paths;
    };
    for entry in &folders.children {
        if entry.key.is_empty() || !entry.key.bytes().all(|c| c.is_ascii_digit()) {
            continue; // contentstatsid, TimeNextStatsReport, ...
        }
        if !entry.section {
            if !entry.value.is_empty() {
                paths.push(entry.value.clone()); // old format: "1" "D:\\SteamLibrary"
            }
        } else if let Some(path) = entry.find("path") {
            if !path.section && !path.value.is_empty() {
                paths.push(path.value.clone());
            }
        }
    }
    paths
}

/// `installdir` of an appmanifest; empty if missing.
pub fn steam_install_dir(appmanifest_text: &[u8]) -> String {
    let (root, _) = parse_vdf_bytes(appmanifest_text);
    root.find("AppState")
        .filter(|state| state.section)
        .and_then(|state| state.find("installdir"))
        .filter(|dir| !dir.section)
        .map(|dir| dir.value.clone())
        .unwrap_or_default()
}
