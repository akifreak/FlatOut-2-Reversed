//! Parser for the builder's progress lines (`tools/release/fo2build.py`):
//!
//! ```text
//! [fo2build] <stage> <percent|-> <message>
//! ```
//!
//! The child's stdout arrives in arbitrary chunks. [`LineParser`] reassembles lines (LF or CRLF; a last line without a
//! newline is delivered by `finish`) and parses each one. Anything that is not a progress line is `Kind::Other` and
//! never an error: tools print other things, and the protocol must not break on them.
//! [`Tracker`] folds the parsed lines into the state the UI shows. Owner: L1b (port of `launcher/src/progress.cpp`
//! and the line handling of `runner.cpp`).

use crate::flow::{Outcome, RunResult};

const PREFIX: &[u8] = b"[fo2build] ";
/// A child tool must never make the launcher buffer without bound.
const MAX_LINE: usize = 1 << 20;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Kind {
    /// A stage with a percentage 0..=100.
    Progress,
    /// Percent is `-` and the message ends in `(running, N s)`.
    Heartbeat,
    /// Percent is `-` without a heartbeat marker (plan lines, stage notes).
    Info,
    /// Stage `done`.
    Done,
    /// Stage `failed`.
    Failed,
    /// Not a progress line (garbage, tool output, a malformed percentage).
    Other,
}

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct Line {
    pub kind: Kind,
    /// Empty for `Other`.
    pub stage: String,
    pub percent: Option<u8>,
    /// For `Other`: the raw line.
    pub message: String,
    pub heartbeat_seconds: Option<u32>,
}

impl Line {
    fn other(text: &[u8]) -> Line {
        Line {
            kind: Kind::Other,
            stage: String::new(),
            percent: None,
            message: String::from_utf8_lossy(text).into_owned(),
            heartbeat_seconds: None,
        }
    }

    /// The line the way the builder printed it (the parser does not keep the raw text).
    pub fn format(&self) -> String {
        if self.kind == Kind::Other {
            return self.message.clone();
        }
        let mut text = format!("[fo2build] {} ", self.stage);
        match self.percent {
            Some(p) => text.push_str(&p.to_string()),
            None => text.push('-'),
        }
        if !self.message.is_empty() {
            text.push(' ');
            text.push_str(&self.message);
        }
        text
    }
}

fn is_stage_char(c: u8, first: bool) -> bool {
    c.is_ascii_lowercase() || (!first && (c.is_ascii_digit() || c == b'-'))
}

/// `... (running, 42 s)` at the end of the message.
fn heartbeat_seconds(message: &[u8]) -> Option<u32> {
    const MARKER: &[u8] = b"(running, ";
    const TAIL: &[u8] = b" s)";
    if message.len() < MARKER.len() + 1 + TAIL.len() || !message.ends_with(TAIL) {
        return None;
    }
    let head = &message[..message.len() - TAIL.len()];
    let digits = head.iter().rev().take_while(|c| c.is_ascii_digit()).count();
    if digits == 0 || digits > 9 {
        return None;
    }
    let (head, number) = head.split_at(head.len() - digits);
    if !head.ends_with(MARKER) {
        return None;
    }
    Some(
        number
            .iter()
            .fold(0u32, |v, c| v * 10 + u32::from(c - b'0')),
    )
}

/// Parse one line without its terminator (a trailing CR is tolerated).
pub fn parse_line(text: &[u8]) -> Line {
    let text = text.strip_suffix(b"\r").unwrap_or(text);
    let Some(rest) = text.strip_prefix(PREFIX) else {
        return Line::other(text);
    };
    let mut i = 0;
    while i < rest.len() && is_stage_char(rest[i], i == 0) {
        i += 1;
    }
    if i == 0 || i >= rest.len() || rest[i] != b' ' {
        return Line::other(text);
    }
    let stage = String::from_utf8_lossy(&rest[..i]).into_owned();
    let rest = &rest[i + 1..];

    // percent: "-" or 1..3 digits, then a space or the end of the line
    let mut j = 0;
    if rest.first() == Some(&b'-') {
        j = 1;
    } else {
        while j < rest.len() && rest[j].is_ascii_digit() {
            j += 1;
        }
        if j == 0 || j > 3 {
            return Line::other(text);
        }
    }
    if j < rest.len() && rest[j] != b' ' {
        return Line::other(text);
    }
    let field = &rest[..j];
    let message_bytes: &[u8] = if j < rest.len() { &rest[j + 1..] } else { b"" };

    let mut percent = None;
    if field != b"-" {
        let value = field.iter().fold(0u32, |v, c| v * 10 + u32::from(c - b'0'));
        if value > 100 {
            return Line::other(text);
        }
        percent = Some(value as u8);
    }
    let mut line = Line {
        kind: Kind::Info,
        stage,
        percent,
        message: String::from_utf8_lossy(message_bytes).into_owned(),
        heartbeat_seconds: None,
    };
    line.kind = if line.stage == "failed" {
        Kind::Failed
    } else if line.stage == "done" {
        Kind::Done
    } else if line.percent.is_some() {
        Kind::Progress
    } else {
        line.heartbeat_seconds = heartbeat_seconds(message_bytes);
        if line.heartbeat_seconds.is_some() {
            Kind::Heartbeat
        } else {
            Kind::Info
        }
    };
    line
}

/// Reassembles lines from arbitrary chunks.
pub struct LineParser<F: FnMut(Line)> {
    sink: F,
    pending: Vec<u8>,
}

impl<F: FnMut(Line)> LineParser<F> {
    pub fn new(sink: F) -> Self {
        LineParser {
            sink,
            pending: Vec::new(),
        }
    }

    fn emit(&mut self, text: &[u8]) {
        (self.sink)(parse_line(text));
    }

    /// Feed bytes as read from the pipe. Complete lines go to the sink at once.
    pub fn feed(&mut self, mut chunk: &[u8]) {
        while !chunk.is_empty() {
            let Some(newline) = chunk.iter().position(|&c| c == b'\n') else {
                if self.pending.len() + chunk.len() > MAX_LINE {
                    // an endless line is not ours: hand it over as garbage and start again
                    let room = MAX_LINE.saturating_sub(self.pending.len());
                    self.pending
                        .extend_from_slice(&chunk[..room.min(chunk.len())]);
                    let full = std::mem::take(&mut self.pending);
                    self.emit(&full);
                } else {
                    self.pending.extend_from_slice(chunk);
                }
                return;
            };
            if self.pending.is_empty() {
                self.emit(&chunk[..newline]);
            } else {
                self.pending.extend_from_slice(&chunk[..newline]);
                let full = std::mem::take(&mut self.pending);
                self.emit(&full);
            }
            chunk = &chunk[newline + 1..];
        }
    }

    /// The pipe closed: a last line without a newline is delivered. Safe to call twice.
    pub fn finish(&mut self) {
        if self.pending.is_empty() {
            return;
        }
        let last = std::mem::take(&mut self.pending);
        self.emit(&last);
    }
}

// ---------------------------------------------------------------------------------------------------------------
// What the UI shows
// ---------------------------------------------------------------------------------------------------------------

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct StageInfo {
    pub name: String,
    /// Last percent seen.
    pub percent: Option<u8>,
    pub finished: bool,
}

/// Folds the lines of one run into stage, percent, message and log.
#[derive(Clone, Debug, Default)]
pub struct Tracker {
    pub stage: String,
    /// Of the current stage.
    pub percent: Option<u8>,
    /// Last non-heartbeat progress message.
    pub message: String,
    pub stages: Vec<StageInfo>,
    /// Every line, garbage included.
    pub log: Vec<String>,
    /// N of the last `(running, N s)`.
    pub heartbeat: Option<u32>,
    pub saw_done: bool,
    pub saw_failed: bool,
    failed_message: String,
    done_message: String,
}

impl Tracker {
    pub fn new() -> Self {
        Self::default()
    }

    pub fn apply(&mut self, line: &Line) {
        self.log.push(line.format());
        match line.kind {
            Kind::Other => return,
            Kind::Heartbeat => {
                self.heartbeat = line.heartbeat_seconds;
                return;
            }
            Kind::Done => {
                self.saw_done = true;
                self.stage = line.stage.clone();
                if line.percent.is_some() {
                    self.percent = line.percent;
                }
                self.done_message = line.message.clone();
                self.message = line.message.clone();
                return;
            }
            Kind::Failed => {
                self.saw_failed = true;
                self.failed_message = line.message.clone();
                self.message = line.message.clone();
                return;
            }
            Kind::Info | Kind::Progress => {}
        }
        // A stage seen for the first time ends the one before it.
        let index = match self.stages.iter().position(|s| s.name == line.stage) {
            Some(i) => i,
            None => {
                for s in &mut self.stages {
                    s.finished = true;
                }
                self.stages.push(StageInfo {
                    name: line.stage.clone(),
                    percent: None,
                    finished: false,
                });
                self.stages.len() - 1
            }
        };
        self.stage = line.stage.clone();
        if line.percent.is_some() {
            self.stages[index].percent = line.percent;
            self.percent = line.percent;
        } else if line.kind == Kind::Info
            && self.percent.is_some()
            && self.stages[index].percent.is_none()
        {
            self.percent = None;
        }
        if !line.message.is_empty() {
            self.message = line.message.clone();
        }
    }

    /// Judge the end of the run. `forced`: killed after the grace period. `cancelled`: a cancel was requested.
    /// `check`: a `--check-game` run (its success message is the last `validate` line).
    pub fn finish(&self, exit_code: i32, forced: bool, cancelled: bool, check: bool) -> RunResult {
        let (outcome, mut message) = if forced {
            (Outcome::Forced, "Stopped without a clean exit".to_string())
        } else if exit_code == 0 {
            let m = if self.done_message.is_empty() {
                "finished".to_string()
            } else {
                self.done_message.clone()
            };
            (Outcome::Success, m)
        } else if exit_code == 1 && self.saw_failed {
            (Outcome::Problem, self.failed_message.clone())
        } else if exit_code == 130 && (self.saw_failed || cancelled) {
            let m = if self.saw_failed {
                self.failed_message.clone()
            } else {
                "interrupted; run again to resume".to_string()
            };
            (Outcome::Interrupted, m)
        } else {
            (
                Outcome::Unexpected,
                format!("The builder stopped unexpectedly (exit code {exit_code})"),
            )
        };
        if check && outcome == Outcome::Success {
            message = self.message.clone();
        }
        RunResult {
            outcome,
            exit_code,
            message,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn run(chunks: &[&[u8]], finish: bool) -> Vec<Line> {
        let mut out = Vec::new();
        {
            let mut parser = LineParser::new(|l| out.push(l));
            for c in chunks {
                parser.feed(c);
            }
            if finish {
                parser.finish();
            }
        }
        out
    }

    fn p(text: &str) -> Line {
        parse_line(text.as_bytes())
    }

    #[test]
    fn valid_lines() {
        let l = p("[fo2build] validate 0 checking /games/FlatOut2");
        assert!(l.kind == Kind::Progress && l.stage == "validate" && l.percent == Some(0));
        assert_eq!(l.message, "checking /games/FlatOut2");
        let l = p("[fo2build] lift 100 done");
        assert!(l.kind == Kind::Progress && l.percent == Some(100));
        let l = p("[fo2build] compile 42 compiling 12/30");
        assert!(l.kind == Kind::Progress && l.stage == "compile" && l.percent == Some(42));
        let l = p("[fo2build] plan - validate: reads the game");
        assert!(
            l.kind == Kind::Info && l.percent.is_none() && l.message == "validate: reads the game"
        );
        let l = p("[fo2build] done 100 finished in 12 s; run /out/fo2.x86_64");
        assert!(l.kind == Kind::Done && l.percent == Some(100));
        let l = p("[fo2build] lift 7 ");
        assert!(l.kind == Kind::Progress && l.message.is_empty());
        let l = p("[fo2build] lift 7");
        assert!(l.kind == Kind::Progress && l.message.is_empty());
        let l = p("[fo2build] dll-lift 50 step");
        assert!(l.kind == Kind::Progress && l.stage == "dll-lift");
    }

    #[test]
    fn heartbeats() {
        let l = p("[fo2build] lift - lifting the exe (running, 30 s)");
        assert!(
            l.kind == Kind::Heartbeat && l.heartbeat_seconds == Some(30) && l.percent.is_none()
        );
        let l = p("[fo2build] compile - building (running, 3600 s)");
        assert!(l.kind == Kind::Heartbeat && l.heartbeat_seconds == Some(3600));
        assert_eq!(
            p("[fo2build] lift - (running, 5 s) is not at the end").kind,
            Kind::Info
        );
        let l = p("[fo2build] lift - waiting (running, x s)");
        assert!(l.kind == Kind::Info && l.heartbeat_seconds.is_none());
    }

    #[test]
    fn failed() {
        let l = p("[fo2build] failed - FlatOut2.exe is not version 2.1.0.9");
        assert!(l.kind == Kind::Failed && l.stage == "failed" && l.percent.is_none());
        assert_eq!(l.message, "FlatOut2.exe is not version 2.1.0.9");
        assert_eq!(
            p("[fo2build] failed - interrupted; run again to resume").kind,
            Kind::Failed
        );
    }

    #[test]
    fn garbage() {
        let bad = [
            "",
            "hello",
            "[fo2build]",
            "[fo2build] ",
            "[fo2build] lift",
            "[fo2build] lift 50x text",
            "[fo2build] lift 1000 text",
            "[fo2build] lift 101 text",
            "[fo2build] lift abc text",
            "[fo2build] Lift 5 text",
            "[fo2build]  lift 5 text",
            " [fo2build] lift 5 text",
            "[fo2build] 1lift 5 text",
            "[fo2build] lift -5 text",
            "[fo2build] lift --  text",
            "[FO2BUILD] lift 5 text",
            "ninja: [12/30] Building C object x.o",
        ];
        for text in bad {
            let l = p(text);
            assert_eq!(l.kind, Kind::Other, "{text:?}");
            assert_eq!(l.message, text);
            assert!(l.percent.is_none() && l.stage.is_empty());
        }
        assert_eq!(parse_line(b"[fo2build] lift 5 a\0b").kind, Kind::Progress); // NUL inside a message
        assert_eq!(
            parse_line(b"[fo2build] lift 5 \xff\xfe bytes").kind,
            Kind::Progress
        );
    }

    #[test]
    fn split_reads() {
        let text = "[fo2build] lift 10 one\n[fo2build] lift - two (running, 30 s)\n[fo2build] failed - three\n";
        let b = text.as_bytes();
        for cut in 0..=b.len() {
            let out = run(&[&b[..cut], &b[cut..]], true);
            assert_eq!(out.len(), 3, "cut {cut}");
            assert!(out[0].kind == Kind::Progress && out[0].message == "one");
            assert!(out[1].kind == Kind::Heartbeat && out[1].heartbeat_seconds == Some(30));
            assert!(out[2].kind == Kind::Failed && out[2].message == "three");
        }
        let singles: Vec<&[u8]> = b.chunks(1).collect();
        assert_eq!(run(&singles, true).len(), 3);
        // a line must not be delivered before its newline arrives
        assert!(run(&[b"[fo2build] lift 10 one"], false).is_empty());
        // several lines in one read, and empty reads
        let many = run(&[b"", b"a\n\nb\n", b""], true);
        assert!(many.len() == 3 && many[1].message.is_empty() && many[1].kind == Kind::Other);
    }

    #[test]
    fn crlf() {
        let out = run(
            &[
                b"[fo2build] lift 10 one\r\n[fo2build] lift 20 two\r",
                b"\n",
                b"plain\r\n",
            ],
            true,
        );
        assert_eq!(out.len(), 3);
        assert!(out[0].kind == Kind::Progress && out[0].message == "one");
        assert!(
            out[1].kind == Kind::Progress && out[1].message == "two" && out[1].percent == Some(20)
        );
        assert!(out[2].kind == Kind::Other && out[2].message == "plain");
        let last = run(&[b"[fo2build] done 100 ok\r"], true);
        assert!(last.len() == 1 && last[0].kind == Kind::Done && last[0].message == "ok");
    }

    #[test]
    fn missing_final_newline() {
        let out = run(
            &[b"[fo2build] lift 10 one\n[fo2build] failed - the end"],
            true,
        );
        assert_eq!(out.len(), 2);
        assert!(out[1].kind == Kind::Failed && out[1].message == "the end");
        let mut seen = Vec::new();
        {
            let mut parser = LineParser::new(|l| seen.push(l));
            parser.feed(b"[fo2build] done 100 x");
            parser.finish();
            parser.finish();
        }
        assert_eq!(seen.len(), 1);
        assert_eq!(run(&[b"[fo2build] lift 1 a\n"], true).len(), 1);
    }

    #[test]
    fn endless_line() {
        let mut out = Vec::new();
        {
            let mut parser = LineParser::new(|l| out.push(l));
            let chunk = vec![b'x'; 1 << 16];
            for _ in 0..40 {
                parser.feed(&chunk); // 2.5 MB without a newline
            }
            parser.feed(b"\n[fo2build] lift 5 ok\n");
        }
        assert!(!out.is_empty());
        let last = out.pop().unwrap();
        assert_eq!(last.kind, Kind::Progress);
        assert!(out.iter().all(|l| l.kind == Kind::Other));
    }

    #[test]
    fn tracker_stages_and_results() {
        let mut t = Tracker::new();
        for text in [
            "[fo2build] validate 0 checking",
            "[fo2build] validate 100 FlatOut2.exe 2.1.0.9",
            "[fo2build] lift 0 lifting",
            "[fo2build] lift - lifting (running, 30 s)",
            "noise",
            "[fo2build] done 100 finished in 1 s",
        ] {
            t.apply(&p(text));
        }
        assert_eq!(t.stages.len(), 2);
        assert!(t.stages[0].finished && !t.stages[1].finished);
        assert_eq!(t.heartbeat, Some(30));
        assert_eq!(t.log.len(), 6);
        assert_eq!(t.percent, Some(100));
        let r = t.finish(0, false, false, false);
        assert!(r.outcome == Outcome::Success && r.message.starts_with("finished"));
        assert_eq!(
            t.finish(3, false, false, false).outcome,
            Outcome::Unexpected
        );
        assert_eq!(
            t.finish(130, false, true, false).message,
            "interrupted; run again to resume"
        );
        assert_eq!(
            t.finish(130, false, false, false).outcome,
            Outcome::Unexpected
        );
        assert_eq!(t.finish(0, true, true, false).outcome, Outcome::Forced);
    }

    #[test]
    fn tracker_failed_and_check() {
        let mut t = Tracker::new();
        t.apply(&p(
            "[fo2build] validate 100 FlatOut2.exe 2.1.0.9, 1 archive(s)",
        ));
        let r = t.finish(0, false, false, true);
        assert!(r.outcome == Outcome::Success && r.message.starts_with("FlatOut2.exe 2.1.0.9"));
        t.apply(&p("[fo2build] failed - boom"));
        let r = t.finish(1, false, false, false);
        assert!(r.outcome == Outcome::Problem && r.message == "boom");
        assert_eq!(
            t.finish(130, false, false, false).outcome,
            Outcome::Interrupted
        );
        assert_eq!(
            Tracker::new().finish(1, false, false, false).outcome,
            Outcome::Unexpected
        );
    }
}
