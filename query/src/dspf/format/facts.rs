//! The first pass over a file ([`read_facts`]): the facts that every block
//! is classified with (the names of its `*|NET` blocks, the ports of its
//! first `.SUBCKT`, its header characters), and the detection of a DSPF
//! ([`is_dspf_file`]).

use super::{
    edges::{BlockEdges, Edge},
    lines::{Ahead, DecodeNotes, LineStart, Lines},
    syntax::{Chars, Kind, RcWords, Record, is_subckt, ports_in},
};
use crate::{names::FxSet, netkey::GROUND as GROUND_NAMES};
use netlist_db::parser::decode_text;
use std::{hash::BuildHasher, io, io::Read, path::Path};

/// A file is a DSPF when one of its first lines starts with `*|DSPF`.
pub(crate) const DETECT_LINES: usize = 50;

/// What every block of a file is classified with: read by [`read_facts`]
/// before the blocks.
#[derive(Debug)]
pub(crate) struct FileFacts {
    /// The last `*|DIVIDER` and `*|DELIMITER` of the file.
    pub(crate) chars: Chars,
    /// The name of the first definition (`.SUBCKT` or `.MACRO`).
    pub(crate) subckt: Option<String>,
    /// The names of nets, in lowercase: the blocks, the ports of the first
    /// definition (also on its `+` lines), ground.
    pub(crate) nets: FxSet<Box<str>>,
}

/// What [`read_facts`] gives.
pub(crate) struct Heads {
    pub(crate) facts: FileFacts,
    /// The name of each block, as written, in order.
    pub(crate) names: Vec<String>,
    /// The hashes of the words of the lines outside the blocks (the devices
    /// of the instance section, the `.` lines), when asked for: a node of a
    /// block whose name is one of them can be a node of the netlist.
    pub(crate) words: Option<Words>,
    /// What the decoding found to report.
    pub(crate) notes: DecodeNotes,
}

/// A set of hashes of lowercase words. A hash can stand for two words, so
/// a hit says that a word can be one of the set.
#[derive(Debug, Default)]
pub(crate) struct Words(FxSet<u64>);

impl Words {
    fn hash(word: &str) -> u64 {
        let mut h = rustc_hash::FxBuildHasher.build_hasher();
        for b in word.bytes() {
            std::hash::Hasher::write_u8(&mut h, b.to_ascii_lowercase());
        }
        std::hash::Hasher::finish(&h)
    }

    /// Adds the words of `line` (split at white space, parentheses, `=`
    /// and quotes).
    pub(crate) fn add_line(&mut self, line: &str) {
        for w in line.split(|c: char| c.is_whitespace() || "()='\",".contains(c)) {
            if !w.is_empty() {
                self.0.insert(Self::hash(w));
            }
        }
    }

    /// `word` (lowercase) can be one of the set.
    pub(crate) fn may_hold(&self, word: &str) -> bool {
        self.0.contains(&Self::hash(word))
    }
}

fn starts_dspf(l: &str) -> bool {
    l.trim_start()
        .get(..6)
        .is_some_and(|h| h.eq_ignore_ascii_case("*|dspf"))
}

/// The file at `path` has a `*|DSPF` line in its first [`DETECT_LINES`]
/// lines (as the parser reads them).
pub(crate) fn is_dspf_file(path: &Path) -> io::Result<bool> {
    // the head of the file: its first lines, or 1 MiB (a netlist with
    // longer lines is no DSPF), read in steps so that a netlist costs a
    // small read
    let mut file = std::fs::File::open(path)?;
    let mut head = Vec::new();
    let mut step = 64 << 10;
    loop {
        let got = std::io::Read::by_ref(&mut file)
            .take(step as u64)
            .read_to_end(&mut head)?;
        let lines = head.iter().filter(|&&b| b == b'\n').count();
        if got == 0 || lines > DETECT_LINES || head.len() >= 1 << 20 {
            break;
        }
        step *= 2;
    }
    // whole lines only, so that the decoding reads them as the parser does
    if let Some(lf) = head.iter().rposition(|&b| b == b'\n') {
        head.truncate(lf + 1);
    }
    let text = decode_text(head).text;
    Ok(text.lines().take(DETECT_LINES).any(starts_dspf))
}

/// What the words of a line are, for [`Heads::words`].
#[derive(Clone, Copy, PartialEq, Eq)]
enum WordsOf {
    /// The line and its `+` lines are read by the parser: their words go
    /// in.
    Statement,
    /// A parasitic line and its `+` lines: not.
    Parasitic,
}

/// Which words [`read_facts`] collects.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub(crate) enum WantWords {
    /// The words of the lines outside the blocks ([`Heads::words`]).
    Yes,
    No,
}

/// Reads the facts of the file at `path` (see [`FileFacts`]), and with
/// [`WantWords::Yes`] the words of its lines outside the blocks.
pub(crate) fn read_facts(path: &Path, want: WantWords) -> io::Result<Heads> {
    let mut lines = Lines::open(path, LineStart::FILE, Ahead::Thread)?;
    let mut chars = Chars::default();
    let mut subckt = None;
    let mut ports = Vec::new();
    let mut names = Vec::new();
    let mut found = (want == WantWords::Yes).then(Words::default);
    let mut edges = BlockEdges::default();
    // the ports of the first definition go on on its `+` lines
    let mut more_ports = false;
    // the words of a `+` line go with the statement before it
    let mut plus = WordsOf::Statement;
    while let Some(line) = lines.next_line()? {
        let kind = Kind::of(line.body);
        let edge = edges.line(line.number, kind);
        if let Edge::Start { name, .. } = edge {
            names.push(name.to_owned());
        }
        match kind {
            Kind::Record(rec) => {
                more_ports = false;
                match Record::of(rec) {
                    Record::Delimiter(c) => chars.delimiter = c,
                    Record::Divider(c) => chars.divider = c,
                    _ => {}
                }
            }
            Kind::Dot(word, l) => {
                more_ports = false;
                if is_subckt(word) && subckt.is_none() {
                    let mut words = l.split_whitespace().skip(1);
                    subckt = words.next().map(str::to_owned);
                    more_ports = ports_in(words, &mut ports);
                }
                plus = WordsOf::Statement;
                if let Some(w) = &mut found {
                    w.add_line(l);
                }
            }
            Kind::Element(_, l) => {
                more_ports = false;
                let parasitic =
                    edge == Edge::Inside && kind.rc_letter().is_some() && RcWords::of(l).is_some();
                plus = if parasitic {
                    WordsOf::Parasitic
                } else {
                    WordsOf::Statement
                };
                if !parasitic && let Some(w) = &mut found {
                    w.add_line(l);
                }
            }
            Kind::Plus => {
                if more_ports {
                    let words = line.body.trim_start()[1..].split_whitespace();
                    more_ports = ports_in(words, &mut ports);
                }
                if plus == WordsOf::Statement
                    && let Some(w) = &mut found
                {
                    w.add_line(line.body);
                }
            }
            Kind::Blank | Kind::Comment { .. } | Kind::Dollar => {}
        }
    }
    let mut nets: FxSet<Box<str>> = names
        .iter()
        .map(|n| n.to_ascii_lowercase().into_boxed_str())
        .collect();
    nets.extend(ports.into_iter().map(String::into_boxed_str));
    nets.extend(GROUND_NAMES.iter().map(|&g| Box::from(g)));
    Ok(Heads {
        facts: FileFacts {
            chars,
            subckt,
            nets,
        },
        names,
        words: found,
        notes: lines.notes(),
    })
}
