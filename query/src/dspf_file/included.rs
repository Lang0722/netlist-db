//! The read of a DSPF that the deck includes ([`read_included`]): the text
//! that the parser reads (the file without its parasitic lines, each line
//! mapped to its line in the file), and what is kept of each block.
//!
//! The parser reads every line but the parasitic R and C lines with their
//! `+` lines, and the comment and record lines of a block that follow a
//! line it does not read (a comment between a device and its `+` line is
//! kept). Line 1 is always read (it can be the title line). The first line
//! with a byte that is not UTF-8 and the first line that a lone CR ends are
//! in the text, blank when they are left out, so that the warnings name
//! them.

use super::{
    DspfNet, Source, Stamp,
    lines::{LineStart, Lines},
    scan::{
        BLOCK_LIMIT, BlockLimit, ReadBlock, RecordKind, Scanner, Sink, Words, add_prefixes,
        read_facts,
    },
};
use crate::{line_map::LineMap, names::FxMap, names::FxSet};
use netlist_db::parser::DecodedText;
use std::{io, path::Path};

/// One block of an included DSPF.
#[derive(Debug)]
pub(crate) struct IncludedBlock {
    pub(crate) net: DspfNet,
    /// The names (lowercase) of its nodes that can be nodes of the netlist:
    /// its `*|P` and `*|I` names, and the nodes that a line outside the
    /// blocks also names. The load keeps those that the deck has.
    pub(crate) node_names: Vec<Box<str>>,
    /// The line of the `.SUBCKT` that holds its first parasitic line (0:
    /// none), and whether it has one.
    pub(crate) def_line: u32,
    pub(crate) has_parasitic: bool,
}

/// What [`read_included`] keeps of a file.
#[derive(Debug)]
pub(crate) struct IncludedRead {
    pub(crate) source: Source,
    pub(crate) blocks: Vec<IncludedBlock>,
    /// The R and C lines in blocks that are devices, and the first one.
    pub(crate) stray: usize,
    pub(crate) stray_line: Option<u32>,
    /// By the line of a `.SUBCKT` (0: none): the prefixes of the names of
    /// its parasitic lines that end at the divider (see `crate::flat`),
    /// and the length of its longest parasitic element name.
    pub(crate) prefixes: FxMap<u32, FxSet<Box<str>>>,
    pub(crate) longest: FxMap<u32, usize>,
    /// The line of the file of each line of the text.
    pub(crate) lines: LineMap,
}

/// Reads the DSPF at `path` for the parser: the text it reads, and what
/// the load keeps.
pub(crate) fn read_included(path: &Path) -> io::Result<(DecodedText, IncludedRead)> {
    read_included_with(path, BlockLimit(BLOCK_LIMIT))
}

/// [`read_included`] with the block limit `limit`.
pub(crate) fn read_included_with(
    path: &Path,
    limit: BlockLimit,
) -> io::Result<(DecodedText, IncludedRead)> {
    let stamp = Stamp::of(path)?;
    let heads = read_facts(path, true)?;
    let sink = Keep {
        words: heads.words.unwrap_or_default(),
        divider: heads.facts.chars.divider,
        notes: [heads.notes.first_non_utf8, heads.notes.first_lone_cr],
        note_lines: [None, None],
        text: String::new(),
        lines: LineMap::default(),
        blocks: Vec::with_capacity(heads.names.len()),
        stray: 0,
        stray_line: None,
        prefixes: FxMap::default(),
        longest: FxMap::default(),
        seen: FxSet::default(),
        last_prefix: (0, String::new()),
    };
    let mut lines = Lines::open(path, LineStart::FILE)?;
    let mut k = Scanner::new(&heads.facts, sink, limit).run(&mut lines)?;
    k.lines.shrink();
    k.text.shrink_to_fit();
    let decoded = DecodedText {
        text: std::mem::take(&mut k.text),
        first_non_utf8: k.note_lines[0],
        lone_cr: k.note_lines[1].into_iter().collect(),
    };
    let read = IncludedRead {
        source: Source {
            path: path.to_path_buf(),
            stamp,
            facts: heads.facts,
        },
        blocks: k.blocks,
        stray: k.stray,
        stray_line: k.stray_line,
        prefixes: k.prefixes,
        longest: k.longest,
        lines: k.lines,
    };
    Ok((decoded, read))
}

/// The sink of [`read_included`].
struct Keep {
    /// The words of the lines that the parser reads (see `scan::Words`).
    words: Words,
    divider: char,
    /// The first line with a byte that is not UTF-8 and the first line
    /// that a lone CR ends, and their lines in the text.
    notes: [Option<u32>; 2],
    note_lines: [Option<u32>; 2],
    text: String,
    lines: LineMap,
    blocks: Vec<IncludedBlock>,
    stray: usize,
    stray_line: Option<u32>,
    prefixes: FxMap<u32, FxSet<Box<str>>>,
    longest: FxMap<u32, usize>,
    /// The node names of the block being kept, each once.
    seen: FxSet<Box<str>>,
    /// The definition line and the part before its last divider of the
    /// last name whose prefixes were added.
    last_prefix: (u32, String),
}

impl Keep {
    /// Adds the prefixes of `name` (lowercase) for definition line `def`.
    fn prefixes_of(&mut self, def: u32, name: &str) {
        let Some(p) = name.rfind(self.divider) else {
            return;
        };
        // the nodes of one net share their prefixes: once for each run
        if self.last_prefix.0 == def && self.last_prefix.1 == name[..p] {
            return;
        }
        self.last_prefix.0 = def;
        self.last_prefix.1.clear();
        self.last_prefix.1.push_str(&name[..p]);
        add_prefixes(name, self.divider, self.prefixes.entry(def).or_default());
    }

    /// Keeps `name` as a node of the block when the netlist can have it.
    fn node(&mut self, name: &str, always: bool) {
        if (always || self.words.may_hold(name)) && !self.seen.contains(name) {
            self.seen.insert(name.into());
        }
    }
}

impl Sink for Keep {
    const TEXT: bool = true;

    fn block(&mut self, rb: ReadBlock<'_, '_>) {
        let b = rb.buf;
        let mut net = DspfNet {
            name: b.name.clone(),
            key: None,
            total_cap: b.total_cap,
            r: b.tally.r,
            c: b.tally.c,
            pins: b.pins,
            nodes: Vec::new(),
            index: b.index,
            at: b.start.expect("a block starts at its `*|NET` line"),
            unchecked: b.unchecked,
        };
        let mut first_def = b.tally.def_line;
        self.seen.clear();
        // the nodes of its devices are nodes of the netlist
        for (l, pin) in b.rc.iter().zip(rb.pins) {
            if pin.is_none() {
                let [n0, n1] = b.rc_nodes(l);
                self.words.add_line(n0);
                self.words.add_line(n1);
            }
        }
        for r in &b.records {
            let name = b.record_name(r);
            self.node(name, r.kind != RecordKind::S);
        }
        for (l, pin) in b.rc.iter().zip(rb.pins) {
            let [n0, n1] = b.rc_nodes(l);
            let Some(pin) = pin else {
                // a device: its nodes are nodes of the netlist
                self.stray += 1;
                self.stray_line.get_or_insert(l.line);
                continue;
            };
            first_def.get_or_insert(l.def_line);
            let sum = if l.letter == 'r' {
                &mut net.r
            } else {
                &mut net.c
            };
            sum.add(l.value);
            let name = b.rc_name(l);
            let longest = self.longest.entry(l.def_line).or_default();
            *longest = (*longest).max(name.len());
            self.prefixes_of(l.def_line, name);
            for (k, n) in [n0, n1].into_iter().enumerate() {
                self.prefixes_of(l.def_line, n);
                if pin.holds(k) {
                    self.node(n, false);
                }
            }
        }
        if b.unchecked {
            let longest = self.longest.entry(first_def.unwrap_or(0)).or_default();
            *longest = (*longest).max(b.tally.longest);
        }
        let node_names: Vec<Box<str>> = self.seen.drain().collect();
        self.blocks.push(IncludedBlock {
            net,
            node_names,
            def_line: first_def.unwrap_or(0),
            has_parasitic: first_def.is_some(),
        });
    }

    fn line(&mut self, line: u32, full: &str, keep: bool) {
        let note = self.notes.iter().position(|&n| n == Some(line));
        if keep {
            self.text.push_str(full);
        } else if note.is_some() {
            self.text.push('\n');
        } else {
            return;
        }
        self.lines.push(line);
        if let Some(k) = note {
            self.note_lines[k] = Some(self.lines.lines());
        }
    }
}

#[cfg(test)]
mod tests {
    use super::{BlockLimit, read_included_with};

    /// The text that the parser reads, and a block over the limit.
    #[test]
    fn kept_text_and_a_block_too_large() {
        let dir = std::env::temp_dir().join(format!("dspf-included-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let path = dir.join("t.dspf");
        let text = "*|DSPF 1.0\n.SUBCKT t A B\n*|NET A 1e-15\n*|P (A I 0 0 0)\nR1 A A:1 10\n+ $ comment\nC1 A:1 0 1f\n*|NET B 2e-15\n*|P (B I 0 0 0)\nR2 B B:1 1\nR3 B:1 B:2 2\nRX B:2 A 5\nC2 B:2 0 1f\n* Instance Section\nM1 A B 0 0 n\n.ENDS\n";
        std::fs::write(&path, text).unwrap();
        let (kept, read) = read_included_with(&path, BlockLimit(1 << 20)).unwrap();
        // the records of the first block follow a line that the parser
        // reads; `RX` touches the net `A`: a device
        assert_eq!(
            kept.text,
            "*|DSPF 1.0\n.SUBCKT t A B\n*|NET A 1e-15\n*|P (A I 0 0 0)\nRX B:2 A 5\n* Instance Section\nM1 A B 0 0 n\n.ENDS\n"
        );
        let lines: Vec<u32> = (1..=8).map(|t| read.lines.file_line(t)).collect();
        assert_eq!(lines, [1, 2, 3, 4, 12, 14, 15, 16]);
        assert_eq!((read.stray, read.stray_line), (1, Some(12)));
        let b = &read.blocks[1].net;
        assert_eq!(
            (b.r.count, b.r.sum, b.c.count, b.unchecked),
            (2, 3.0, 1, false)
        );
        // over the limit: counted with no connectivity check, not held
        let (kept, read) = read_included_with(&path, BlockLimit(8)).unwrap();
        let b = &read.blocks[1].net;
        assert_eq!((b.r.count, b.c.count, b.unchecked), (2, 1, true));
        assert!(!kept.text.contains("R3 "), "{}", kept.text);
        assert!(kept.text.contains("RX B:2 A 5"), "{}", kept.text);
        std::fs::remove_dir_all(&dir).unwrap();
    }
}
