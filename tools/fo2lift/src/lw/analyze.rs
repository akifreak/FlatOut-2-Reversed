//! `analyze.py`: x87 stack-depth analysis of the lifted C.

use std::collections::{BTreeMap, BTreeSet, HashMap};
use std::path::Path;

use indexmap::IndexMap;
use regex::Regex;

use super::{
    delta_digest, func_regex, glob_units, py_strip, read_text, write_info, write_passes, Info,
    PassRecord,
};

/// py: analyze.py:25 BAD.
const BAD: [&str; 6] = [
    "RECOMP_HOOK(",
    "CPUID",
    "RECOMP_UNIMPL",
    "__asm",
    "RECOMP_REGS_OUT()",
    "RECOMP_REGS_IN()",
];

/// py: analyze.py:80 `for it in range(20)`.
const MAX_PASSES: usize = 20;

struct Patterns {
    label: Regex,
    call: Regex,
    icall: Regex,
    itail: Regex,
    goto: Regex,
    rd: Regex,
}

impl Patterns {
    fn new() -> Self {
        let re = |p: &str| Regex::new(p).expect("static regex");
        Self {
            // py: analyze.py:17-24; `\d` is ASCII only here.
            label: re(r"^(L_[0-9A-F]{8}):"),
            call: re(r"RECOMP_CALL\((sub_[0-9A-F]{8})\)"),
            icall: re(r"RECOMP_ICALL(?:_LW\(-?[0-9]+, *|\()"),
            itail: re(r"RECOMP_ITAIL\(0x([0-9A-Fa-f]{8})u?\)"),
            goto: re(r"goto (L_[0-9A-F]{8});"),
            rd: re(r"(?:_st|g_st_i64)\[([0-9])\]|fp_xch\(([0-9])\)"),
        }
    }
}

/// A non-label statement with everything the analysis asks of its text, computed once.
struct Stmt {
    /// `CALL.finditer`, in order.
    calls: Vec<String>,
    icall: bool,
    /// `'RECOMP_ITAIL' in c`.
    itail: bool,
    /// `ITAILC.search(c)`: `'sub_' + group.upper()`.
    itail_target: Option<String>,
    /// `'default:' in c`.
    default_case: bool,
    /// `'RECOMP_RETURN()' in c`.
    ret: bool,
    /// `RECOMP_RETURN` in c (the `guess_icall` test, without the parentheses).
    return_word: bool,
    gotos: Vec<String>,
    starts_goto: bool,
    starts_return: bool,
    need: i64,
    dd: i64,
    /// `c[c.find('sub_'):][:12]`, for the guessed-call record.
    sub_name: String,
}

enum Item {
    Label(String),
    Stmt(Stmt),
}

/// Everything about one function that does not depend on the deltas.
struct Func {
    items: Vec<Item>,
    has_fp: bool,
    bad: Vec<&'static str>,
    /// py: `{d: i for i, (k, d) in enumerate(st) if k == 'label'}`: the last label of a name wins.
    labels: HashMap<String, usize>,
    icall_idx: Vec<usize>,
    /// py: `icd`, keyed like `icall_idx`.
    icd: HashMap<usize, i64>,
}

/// py: analyze.py:38-39 `code`: the text before the first `/*`.
fn code(t: &str) -> &str {
    t.find("/*").map_or(t, |i| &t[..i])
}

/// py: analyze.py:55-60 `ops`.
fn ops(c: &str, p: &Patterns) -> (i64, i64) {
    let mut need = 0;
    for m in p.rd.captures_iter(c) {
        let digit = m.get(1).or_else(|| m.get(2)).expect("one group");
        need = need.max(digit.as_str().parse::<i64>().expect("digit") + 1);
    }
    let pops = count(c, "fp_pop()");
    let pushes = count(c, "fp_push(") + count(c, "fp_push_i64(");
    (need.max(pops), pushes - pops)
}

fn count(text: &str, needle: &str) -> i64 {
    i64::try_from(text.matches(needle).count()).expect("small count")
}

fn make_stmt(c: &str, p: &Patterns) -> Stmt {
    let (need, dd) = ops(c, p);
    let gotos: Vec<String> = p.goto.captures_iter(c).map(|m| m[1].to_owned()).collect();
    Stmt {
        calls: p.call.captures_iter(c).map(|m| m[1].to_owned()).collect(),
        icall: p.icall.is_match(c),
        itail: c.contains("RECOMP_ITAIL"),
        itail_target: p
            .itail
            .captures(c)
            .map(|m| format!("sub_{}", m[1].to_ascii_uppercase())),
        default_case: c.contains("default:"),
        ret: c.contains("RECOMP_RETURN()"),
        return_word: c.contains("RECOMP_RETURN"),
        gotos,
        starts_goto: c.starts_with("goto "),
        starts_return: c.starts_with("return"),
        need,
        dd,
        sub_name: c
            .find("sub_")
            .map(|i| c[i..].chars().take(12).collect())
            .unwrap_or_default(),
    }
}

/// py: analyze.py:41-52 `parse`, plus the delta-independent preamble of `analyze`.
fn prepare(body: &str, p: &Patterns) -> Func {
    let mut items = Vec::new();
    for line in body.split('\n') {
        let mut t = py_strip(line);
        if let Some(m) = p.label.find(t) {
            items.push(Item::Label(m.as_str()[..m.as_str().len() - 1].to_owned()));
            t = py_strip(&t[m.end()..]);
        }
        let c = py_strip(code(t));
        if !c.is_empty() {
            items.push(Item::Stmt(make_stmt(c, p)));
        }
    }
    let has_fp = body.contains("fp_push") || body.contains("fp_pop()");
    let bad = BAD.iter().copied().filter(|b| body.contains(b)).collect();
    let mut labels = HashMap::new();
    let mut icall_idx = Vec::new();
    for (i, item) in items.iter().enumerate() {
        match item {
            Item::Label(name) => {
                labels.insert(name.clone(), i);
            }
            Item::Stmt(s) if s.icall => icall_idx.push(i),
            Item::Stmt(_) => {}
        }
    }
    let mut func = Func {
        items,
        has_fp,
        bad,
        labels,
        icall_idx,
        icd: HashMap::new(),
    };
    func.icd = func
        .icall_idx
        .iter()
        .map(|&i| (i, guess_icall(&func.items, i)))
        .collect();
    func
}

/// py: analyze.py:61-71 `guess_icall`.
fn guess_icall(items: &[Item], i: usize) -> i64 {
    let mut avail = 0;
    for item in &items[i + 1..] {
        let Item::Stmt(s) = item else { return 0 };
        if !s.calls.is_empty() || s.icall || s.itail || s.return_word {
            return 0;
        }
        if s.need > avail {
            return 1;
        }
        avail += s.dd;
        if s.starts_goto || !s.gotos.is_empty() {
            return 0;
        }
    }
    0
}

/// py: analyze.py:72-109 `analyze`.
fn analyze(f: &Func, deltas: &HashMap<String, i64>) -> Info {
    let st = &f.items;
    let mut depth: Vec<Option<i64>> = vec![None; st.len() + 1];
    let mut work: Vec<(usize, i64)> = vec![(0, 0)];
    let mut ret = BTreeSet::new();
    let mut err: Option<&str> = None;
    let (mut maxpush, mut minpop, mut maxacc) = (0i64, 0i64, -99i64);
    let mut unknown = false;
    let mut dyn_tail = false;
    let mut guessed: BTreeMap<usize, i64> = BTreeMap::new();
    while let Some((start, mut d)) = work.pop() {
        let mut i = start;
        while i < st.len() {
            if let Some(seen) = depth[i] {
                if seen != d {
                    err = Some("merge");
                }
                break;
            }
            depth[i] = Some(d);
            let Item::Stmt(s) = &st[i] else {
                i += 1;
                continue;
            };
            if s.itail {
                if let Some(target) = &s.itail_target {
                    match deltas.get(target) {
                        None => unknown = true,
                        Some(dl) => {
                            ret.insert(d + dl);
                        }
                    }
                } else if s.default_case {
                    // py: ndefault is counted but not used.
                } else {
                    dyn_tail = true;
                }
                for g in &s.gotos {
                    if let Some(&at) = f.labels.get(g) {
                        work.push((at, d));
                    }
                }
                break;
            }
            for callee in &s.calls {
                let dl = match deltas.get(callee) {
                    Some(&dl) => dl,
                    None => {
                        let g = guess_icall(st, i);
                        guessed.insert(i, g);
                        g
                    }
                };
                d += dl;
            }
            if let Some(&extra) = f.icd.get(&i) {
                d += extra;
            }
            maxacc = maxacc.max(s.need - d);
            d += s.dd;
            maxpush = maxpush.max(d);
            minpop = minpop.min(d);
            if s.ret {
                ret.insert(d);
                break;
            }
            for g in &s.gotos {
                match f.labels.get(g) {
                    Some(&at) => work.push((at, d)),
                    None => err = Some("goto outside"),
                }
            }
            if s.starts_goto || s.starts_return {
                break;
            }
            i += 1;
        }
    }
    let strict = !f.icall_idx.is_empty() || !guessed.is_empty();
    let mut shape =
        err.is_none() && !unknown && ret.len() <= 1 && maxpush <= 8 && minpop >= -8 && maxacc <= 8;
    if strict {
        shape = shape && minpop >= 0 && maxacc <= 0;
    }
    let ok = shape && f.bad.is_empty();
    let delta = if shape && !dyn_tail {
        Some(ret.iter().next().copied().unwrap_or(0))
    } else {
        None
    };
    let why = if f.bad.is_empty() {
        err.map_or_else(
            || {
                if unknown {
                    "unknown"
                } else if ret.len() > 1 {
                    "rets"
                } else if !shape {
                    "range"
                } else {
                    "ok"
                }
                .to_owned()
            },
            str::to_owned,
        )
    } else {
        format!("bad:{}", f.bad.join(","))
    };
    let stmt_of = |i: usize| match &st[i] {
        Item::Stmt(s) => s,
        Item::Label(_) => unreachable!("guessed sites are statements"),
    };
    Info {
        fp: f.has_fp,
        lw: ok && f.has_fp,
        delta,
        k: Some(if minpop >= 0 && maxacc <= 0 { 0 } else { 8 }),
        icd: f.icall_idx.iter().map(|i| f.icd[i]).collect(),
        cgs: guessed
            .iter()
            .map(|(&i, &g)| (stmt_of(i).sub_name.clone(), g))
            .collect(),
        why,
    }
}

/// The whole command: read the units, iterate to a fixpoint, write the info file.
pub(super) fn run(gen: &Path, info_path: &Path, digests: Option<&Path>) -> crate::Result<()> {
    let p = Patterns::new();
    let func_re = func_regex();
    let mut funcs: IndexMap<String, Func> = IndexMap::new();
    for file in glob_units(gen)? {
        let text = read_text(&file)?;
        let starts: Vec<_> = func_re.captures_iter(&text).collect();
        for (i, caps) in starts.iter().enumerate() {
            let whole = caps.get(0).expect("whole match");
            let end = starts
                .get(i + 1)
                .map_or(text.len(), |n| n.get(0).expect("whole match").start());
            funcs.insert(caps[1].to_owned(), prepare(&text[whole.end()..end], &p));
        }
    }
    let (info, passes) = fixpoint(&funcs);
    let info: Vec<(String, Info)> = info.into_iter().collect();
    for pass in &passes {
        eprintln!(
            "pass {} known deltas {} changed {}",
            pass.pass, pass.known, pass.changed
        );
    }
    if let Some(path) = digests {
        write_passes(path, &passes)?;
    }
    write_info(info_path, &info)?;
    eprintln!("{}", counter_repr(&info));
    Ok(())
}

fn fixpoint(funcs: &IndexMap<String, Func>) -> (IndexMap<String, Info>, Vec<PassRecord>) {
    let mut deltas: HashMap<String, i64> = HashMap::new();
    let mut info = IndexMap::new();
    let mut passes = Vec::new();
    for it in 0..MAX_PASSES {
        let mut changed = 0;
        for (name, f) in funcs {
            let r = analyze(f, &deltas);
            if let Some(delta) = r.delta {
                if deltas.get(name) != Some(&delta) {
                    deltas.insert(name.clone(), delta);
                    changed += 1;
                }
            }
            info.insert(name.clone(), r);
        }
        passes.push(PassRecord {
            pass: it,
            known: deltas.len(),
            changed,
            sha256: delta_digest(&deltas),
        });
        if changed == 0 {
            break;
        }
    }
    (info, passes)
}

/// py: analyze.py:119-125: `print(dict(collections.Counter))`, in the counter's insertion order.
fn counter_repr(info: &[(String, Info)]) -> String {
    let mut c: IndexMap<String, i64> = IndexMap::new();
    let mut bump = |key: &str| *c.entry(key.to_owned()).or_insert(0) += 1;
    for (_, r) in info {
        if r.fp {
            bump("fp");
            bump(if r.lw {
                "lw"
            } else {
                r.why.split(':').next().unwrap_or("")
            });
        }
        if r.lw && !r.icd.is_empty() {
            bump("lw with icall");
        }
        if r.lw && r.icd.iter().any(|&d| d != 0) {
            bump("lw with +1 icall");
        }
        if r.lw && !r.cgs.is_empty() {
            bump("lw with guessed direct calls");
        }
    }
    let body: Vec<String> = c.iter().map(|(k, v)| format!("'{k}': {v}")).collect();
    format!("{{{}}}", body.join(", "))
}

#[cfg(test)]
pub(super) fn analyze_source(source: &str) -> (IndexMap<String, Info>, Vec<PassRecord>) {
    let p = Patterns::new();
    let func_re = func_regex();
    let starts: Vec<_> = func_re.captures_iter(source).collect();
    let mut funcs = IndexMap::new();
    for (i, caps) in starts.iter().enumerate() {
        let whole = caps.get(0).expect("whole match");
        let end = starts
            .get(i + 1)
            .map_or(source.len(), |n| n.get(0).expect("whole match").start());
        funcs.insert(caps[1].to_owned(), prepare(&source[whole.end()..end], &p));
    }
    fixpoint(&funcs)
}
