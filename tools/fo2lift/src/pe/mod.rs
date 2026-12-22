//! Owner: R1b (PE32 parsing, views and relocation).

use std::collections::BTreeMap;
use std::ops::Range;
use std::path::Path;

use crate::Result;

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Section {
    pub name: [u8; 8],
    pub virtual_address: u32,
    pub virtual_size: u32,
    pub raw_offset: u32,
    pub raw_size: u32,
    pub characteristics: u32,
}

impl Section {
    pub fn is_code(&self) -> bool {
        todo!()
    }

    pub fn effective_size(&self) -> u32 {
        todo!()
    }
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Import {
    pub dll: Vec<u8>,
    pub name: Option<Vec<u8>>,
    pub ordinal: Option<u16>,
    pub iat_rva: u32,
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Export {
    pub name: Option<Vec<u8>>,
    pub ordinal: u32,
    pub rva: u32,
}

#[derive(Clone, Copy, Debug, Eq, PartialEq)]
pub struct Relocation {
    pub kind: u16,
    pub rva: u32,
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct RelocationBlock {
    pub page_rva: u32,
    pub block_size: u32,
    pub entries: Vec<Relocation>,
}

#[derive(Clone, Debug, Eq, PartialEq)]
pub struct Metadata {
    pub image_base: u32,
    pub entry_point_rva: u32,
    pub machine: u16,
    pub timestamp: u32,
    pub characteristics: u16,
    pub dll_characteristics: u16,
    pub subsystem: u16,
    pub section_alignment: u32,
    pub file_alignment: u32,
    pub size_of_image: u32,
    pub size_of_headers: u32,
    pub sections: Vec<Section>,
    pub imports: Vec<Import>,
    pub exports: Vec<Export>,
    pub relocations: Vec<RelocationBlock>,
}

impl Metadata {
    /// Patched pcrecomp catalog sweep range, distinct from raw code membership.
    pub fn catalog_code_range(&self) -> Option<Range<u32>> {
        todo!()
    }

    /// IAT slot VA -> (DLL, function name), as in pcrecomp.
    pub fn iat_map(&self) -> BTreeMap<u32, (String, String)> {
        todo!()
    }
}

pub struct Image {
    _private: (),
}

impl Image {
    pub fn open(_path: &Path) -> Result<Self> {
        todo!()
    }

    pub fn parse(_raw: Vec<u8>) -> Result<Self> {
        todo!()
    }

    pub fn metadata(&self) -> &Metadata {
        todo!()
    }

    pub fn file_view(&self) -> FileView<'_> {
        todo!()
    }

    pub fn mapped_view(&self) -> Result<MappedView> {
        todo!()
    }
}

pub struct FileView<'a> {
    _raw: &'a [u8],
}

impl<'a> FileView<'a> {
    /// May also be constructed from synthetic sections and a raw byte slice.
    pub fn new(_raw: &'a [u8], _image_base: u32, _sections: &'a [Section]) -> Self {
        todo!()
    }

    pub fn raw_bytes(&self) -> &'a [u8] {
        todo!()
    }

    pub fn image_base(&self) -> u32 {
        todo!()
    }

    pub fn sections(&self) -> &'a [Section] {
        todo!()
    }

    pub fn code_section_bounds(&self, _va: u32) -> Option<Range<u32>> {
        todo!()
    }

    pub fn file_offset(&self, _va: u32) -> Option<usize> {
        todo!()
    }

    pub fn read_bytes(&self, _va: u32, _len: usize) -> Option<&'a [u8]> {
        todo!()
    }
}

pub struct MappedView {
    _private: (),
}

impl MappedView {
    pub fn image_base(&self) -> u32 {
        todo!()
    }

    pub fn bytes(&self) -> &[u8] {
        todo!()
    }

    pub fn read_rva(&self, _rva: u32, _len: usize) -> Option<&[u8]> {
        todo!()
    }

    pub fn read_bytes(&self, _va: u32, _len: usize) -> Option<&[u8]> {
        todo!()
    }
}

/// Write a relocated copy and return the metadata and views of that reopened file.
pub fn relocate_write_reopen(_src: &Path, _base: u32, _dst: &Path) -> Result<Image> {
    todo!()
}
