//! A DSPF file read as a stream (the rules of its blocks are in the doc of
//! `crate::dspf`). The file is read twice at the load, a line at a time
//! (module `lines`, which decodes as the parser does): once for the facts
//! that every block is classified with (the names of its `*|NET` blocks,
//! the ports of its first `.SUBCKT`, its header characters: module
//! `scan`), then block by block, each block held only until it ends
//! (`scan::Scanner`, module `classify`). What is kept of a block is its
//! [`DspfNet`]: its name, its totals, its pins, the nodes of the netlist
//! that it holds, and where it starts in the file, to read it again when a
//! query needs its lines ([`Source`]). Module `included` gives the parser
//! the text of an included DSPF without its parasitic lines.

mod classify;
mod included;
mod lines;
mod scan;

pub(crate) use included::{IncludedRead, read_included};
pub(crate) use lines::{LineStart, Lines};
pub(crate) use scan::{
    BLOCK_LIMIT, BlockLimit, Chars, FileFacts, ReadBlock, Scanner, Sink, Sum, is_dspf_file,
    rc_words, read_facts,
};

use std::{
    fs, io,
    path::{Path, PathBuf},
    time::SystemTime,
};

/// One `*|NET` block, as the load keeps it.
#[derive(Debug)]
pub(crate) struct DspfNet {
    /// The net name, as the DSPF writes it.
    pub(crate) name: String,
    /// Its net key (see [`crate::netkey`]), when the deck has the name.
    pub(crate) key: Option<u32>,
    pub(crate) total_cap: Option<f64>,
    /// Its parasitic R and C.
    pub(crate) r: Sum,
    pub(crate) c: Sum,
    /// Its `*|P` and `*|I` records.
    pub(crate) pins: u32,
    /// The net keys of its nodes that the deck has, sorted, each once.
    pub(crate) nodes: Vec<u32>,
    /// Its index in the file, and where its `*|NET` line starts.
    pub(crate) index: u32,
    pub(crate) at: LineStart,
    /// It was over the size that is held: its R and C were counted with no
    /// connectivity check.
    pub(crate) unchecked: bool,
}

/// The size and the modification time of a file.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) struct Stamp {
    len: u64,
    modified: Option<SystemTime>,
}

impl Stamp {
    pub(crate) fn of(path: &Path) -> io::Result<Stamp> {
        let meta = fs::metadata(path)?;
        Ok(Stamp {
            len: meta.len(),
            modified: meta.modified().ok(),
        })
    }
}

/// A DSPF file as the load read it, to read it again.
#[derive(Debug)]
pub(crate) struct Source {
    pub(crate) path: PathBuf,
    /// The file as the load read it.
    pub(crate) stamp: Stamp,
    pub(crate) facts: FileFacts,
}

/// Why a DSPF cannot be read again.
#[derive(Debug)]
pub(crate) enum Reread {
    /// The file is not the one that the load read (its size or its
    /// modification time).
    Changed,
    Io(io::Error),
}

impl Source {
    /// The lines of the file from `at`, when it is the file that the load
    /// read.
    pub(crate) fn lines_at(&self, at: LineStart) -> Result<Lines, Reread> {
        match Stamp::of(&self.path) {
            Ok(s) if s == self.stamp => {}
            Ok(_) => return Err(Reread::Changed),
            Err(e) => return Err(Reread::Io(e)),
        }
        Lines::open(&self.path, at).map_err(Reread::Io)
    }
}
