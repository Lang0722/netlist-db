//! The DSPF format and its reader: a file read as a stream (the rules,
//! the two passes and the sink's contract are told in the doc of
//! [`crate::dspf`]). The modules: `lines` (the lines of a file in chunks,
//! decoded as the parser decodes), `syntax` (the kind of a line, the
//! records, the words and value of an R or C line), `edges` (where a block
//! starts and ends: the one rule of both passes), `facts` (the first pass,
//! and the detection of a DSPF), `block` (a block while it is read),
//! `classify` (which R and C lines of a block are parasitics), `scanner`
//! (the second pass, and what it gives a [`Sink`]). Here: what the load
//! holds of a block ([`DspfNet`]) and of a file to read it again
//! ([`Source`], [`Stamp`]).

mod block;
mod classify;
mod edges;
mod facts;
mod lines;
mod scanner;
mod syntax;

#[cfg(test)]
pub(crate) use block::LOOKED_AT;
pub(crate) use block::{ReadBlock, Sum};
pub(crate) use edges::DefLine;
pub(crate) use facts::{FileFacts, WantWords, Words, is_dspf_file, read_facts};
pub(crate) use lines::{Ahead, DecodeNotes, LineStart, Lines};
pub(crate) use scanner::{BLOCK_LIMIT, BlockLimit, ParserReads, Scanner, Sink, StopAt};
pub(crate) use syntax::{Chars, NodeRecord, RcLetter, rc_words};

use std::{
    fs, io,
    path::{Path, PathBuf},
    time::SystemTime,
};

/// One `*|NET` block, as the load holds it.
#[derive(Debug, Clone)]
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
    /// Its `*|P`, `*|I` and `*|S` records that came once it was over that
    /// size: counted (in `pins`, but for `*|S`), not read.
    pub(crate) records_past_limit: u32,
}

impl DspfNet {
    /// What the load holds of the block `rb`: its name, totals, records,
    /// index and start (its key and its nodes are the load's to set).
    pub(crate) fn of(rb: &ReadBlock<'_, '_>) -> Self {
        let b = rb.buf;
        let sums = rb.sums();
        DspfNet {
            name: b.name.clone(),
            key: None,
            total_cap: b.total_cap,
            r: sums.r,
            c: sums.c,
            pins: b.pins,
            nodes: Vec::new(),
            index: b.index,
            at: b.start,
            unchecked: b.unchecked,
            records_past_limit: b.records_past_limit,
        }
    }
}

/// The size and the modification time of a file: what tells the reads of
/// a file apart from a later version of it (the two passes of the load,
/// and the reads again on demand, which use the places that the load
/// found). It does not see a rewrite of the same size within the
/// resolution of the file system's modification time (a second on some):
/// such a file is read as the one that the load read.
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

    /// The file at `path` is still the one of this stamp (a file that is
    /// gone changed).
    pub(crate) fn check(&self, path: &Path) -> Result<(), ReadError> {
        match Stamp::of(path) {
            Ok(s) if s == *self => Ok(()),
            Ok(_) => Err(ReadError::Changed),
            Err(e) if e.kind() == io::ErrorKind::NotFound => Err(ReadError::Changed),
            Err(e) => Err(ReadError::Io(e)),
        }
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

/// Why a read of a DSPF failed.
#[derive(Debug)]
pub(crate) enum ReadError {
    /// The file is not the one that the read started with, or that the
    /// load read (its size or its modification time: see [`Stamp`]).
    Changed,
    Io(io::Error),
}

impl From<io::Error> for ReadError {
    fn from(e: io::Error) -> Self {
        ReadError::Io(e)
    }
}

impl std::fmt::Display for ReadError {
    fn fmt(&self, f: &mut std::fmt::Formatter<'_>) -> std::fmt::Result {
        match self {
            ReadError::Changed => f.write_str(
                "the file changed while the loader read it (its size or its modification time)",
            ),
            ReadError::Io(e) => write!(f, "{e}"),
        }
    }
}

impl Source {
    /// The lines of the file from `at`, when it is the file that the load
    /// read.
    pub(crate) fn lines_at(&self, at: LineStart, ahead: Ahead) -> Result<Lines, ReadError> {
        self.stamp.check(&self.path)?;
        Ok(Lines::open(&self.path, at, ahead)?)
    }
}

#[cfg(test)]
mod tests {
    use super::{ReadError, Stamp};

    /// A stamp sees a file of another size.
    #[test]
    fn stamp_sees_another_size() {
        let dir = std::env::temp_dir().join(format!("dspf-stamp-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let path = dir.join("f.dspf");
        std::fs::write(&path, "*|DSPF\n").unwrap();
        let stamp = Stamp::of(&path).unwrap();
        assert!(stamp.check(&path).is_ok());
        std::fs::write(&path, "*|DSPF\n* more\n").unwrap();
        assert!(matches!(stamp.check(&path), Err(ReadError::Changed)));
        std::fs::remove_dir_all(&dir).unwrap();
    }
}
