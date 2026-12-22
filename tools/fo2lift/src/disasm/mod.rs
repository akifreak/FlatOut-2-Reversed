//! Owner: R5 (lazy file-view disassembly, function discovery and window traces).

use std::collections::{BTreeMap, BTreeSet};
use std::io::Write;
use std::ops::Range;

use indexmap::IndexMap;
use serde::Serialize;

use crate::pe::FileView;
use crate::Result;

#[derive(Clone, Copy, Debug, Eq, PartialEq, Serialize)]
#[serde(rename_all = "lowercase")]
pub enum EntryKind {
    Start,
    Alias,
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Block {
    pub start: u32,
    pub end: u32,
    pub successors: Vec<u32>,
    pub is_exit: bool,
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Function {
    pub address: u32,
    pub end: u32,
    pub size: u32,
    pub entry_kind: EntryKind,
    pub is_thunk: bool,
    pub jump_targets: BTreeSet<u32>,
    pub calls_to: BTreeSet<u32>,
    pub blocks: BTreeMap<u32, Block>,
}

#[derive(Clone, Debug, Eq, PartialEq, Serialize)]
pub struct WindowTrace {
    pub va: u32,
    pub requested: usize,
    pub available: Option<usize>,
    pub mode: crate::cs::Mode,
    pub sizes: Vec<u8>,
}

pub struct Disassembler<'a> {
    _view: FileView<'a>,
}

impl<'a> Disassembler<'a> {
    pub fn new(_view: FileView<'a>, _trace: Option<&'a mut dyn Write>) -> Result<Self> {
        todo!()
    }

    pub fn disassemble_function(&mut self, _start: u32) -> Result<Option<Function>> {
        todo!()
    }

    pub fn find_functions(
        &mut self,
        _range: Range<u32>,
        _seeds: &BTreeSet<u32>,
    ) -> Result<IndexMap<u32, Function>> {
        todo!()
    }
}
